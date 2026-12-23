/*
 * lang/ja/src/lattice.c -- Japanese morphological segmentation via minimum-cost Viterbi lattice search.
 *
 * Follows Kudo, Yamamoto, and Matsumoto (EMNLP 2004, section 2) over UniDic-derived tables in the
 * pack (table/dict, table/class, table/conn, table/unk, table/chars): builds a word lattice of
 * dictionary matches and character-class unknown-word spans, and selects the lowest-cost path
 * combining lexical emission costs and left-right transition costs.
 */
#include <stdlib.h>
#include <string.h>

#include "ja.h"

enum { MAXLEN = 24, MAXTEXT = 1024, MAXNODE = 65536 };

static const clarus_pk_table *table(const clarus_langdata *L, const char *name, size_t *size)
{
    const clarus_pk_dirent *e = clarus_pack_find(&L->pack, name);
    if (e == NULL)
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&L->pack, e);
}

int ja_dict_open(const clarus_langdata *L, ja_dict *d)
{
    memset(d, 0, sizeof *d);
    d->dict = table(L, "table/dict", &d->dict_n);
    d->cls = table(L, "table/class", &d->cls_n);
    d->conn = table(L, "table/conn", &d->conn_n);
    d->unk = table(L, "table/unk", &d->unk_n);
    d->chars = table(L, "table/chars", &d->chars_n);
    if (d->dict == NULL || d->cls == NULL || d->conn == NULL || d->unk == NULL || d->chars == NULL)
        return CLARUS_E_DATA;
    size_t n;
    if (clarus_pk_table_cell(d->conn, d->conn_n, 0, 1, &n) == NULL)
        return CLARUS_E_DATA;
    if (d->conn->cells == CLARUS_PK_TABLE_V2) {
        const uint8_t *cols = (const uint8_t *)d->conn + d->conn->pool;
        d->binary_costs = cols[sizeof(clarus_pk_col)] == CLARUS_PK_COL_COSTS;
    }
    unsigned width = d->binary_costs ? 2 : 3;
    if ((uint32_t)n % width)
        return CLARUS_E_DATA;
    d->nleft = (uint32_t)n / width;
    if (!clarus_pk_table_cell(d->dict, d->dict_n, 0, 1, &n))
        return CLARUS_E_DATA;
    if (d->dict->cells == CLARUS_PK_TABLE_V2) {
        const uint8_t *base = (const uint8_t *)d->dict;
        clarus_pk_col c;
        memcpy(&c, base + d->dict->pool + sizeof c, sizeof c);
        if (c.mode == CLARUS_PK_COL_ANALYSES) {
            /* The cell lookup checked the block index and data bounds. */
            size_t end = (size_t)c.data_off + c.pool_off;
            size_t offsets = 2u * (c.nuniq + 1u);
            if (!c.nuniq || offsets > d->dict_n - end)
                return CLARUS_E_DATA;
            d->accents = base + end;
            d->naccents = c.nuniq;
            d->accent_bytes = d->dict_n - end - offsets;
        }
    }
    return 0;
}

static const uint8_t *cell(const clarus_pk_table *t, size_t size, uint32_t row, uint32_t col, size_t *n)
{
    return clarus_pk_table_cell(t, size, row, col, n);
}

static int cmpkey(const uint8_t *a, size_t an, const uint8_t *b, size_t bn)
{
    size_t k = an < bn ? an : bn;
    int c = memcmp(a, b, k);
    return c != 0 ? c : (an < bn ? -1 : an > bn ? 1 : 0);
}

/* The first row whose key is not below key[0..n). */
static uint32_t lower(const clarus_pk_table *t, size_t size, const uint8_t *key, size_t n)
{
    uint32_t lo = 0, hi = t->nrow;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        size_t kn;
        const uint8_t *k = cell(t, size, mid, 0, &kn);
        if (k != NULL && cmpkey(k, kn, key, n) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* ---- the classes of characters ---------------------------------------------------------------- */

typedef struct chclass {
    const uint8_t *name;
    size_t nname;
    int invoke, group, length;
} chclass;

static int num(const uint8_t *s, size_t n, int base)
{
    int v = 0, sign = 1;
    size_t i = 0;
    if (n > 0 && s[0] == '-') {
        sign = -1;
        i = 1;
    }
    for (; i < n; i++) {
        int c = s[i], dv;
        if (c >= '0' && c <= '9') dv = c - '0';
        else if (c >= 'A' && c <= 'F') dv = c - 'A' + 10;
        else if (c >= 'a' && c <= 'f') dv = c - 'a' + 10;
        else break;
        v = v * base + dv;
    }
    return sign * v;
}

static void class_row(const ja_dict *d, uint32_t row, chclass *c)
{
    size_t n;
    const uint8_t *s;
    c->name = cell(d->chars, d->chars_n, row, 2, &c->nname);
    s = cell(d->chars, d->chars_n, row, 3, &n); c->invoke = s ? num(s, n, 10) : 0;
    s = cell(d->chars, d->chars_n, row, 4, &n); c->group = s ? num(s, n, 10) : 1;
    s = cell(d->chars, d->chars_n, row, 5, &n); c->length = s ? num(s, n, 10) : 0;
}

static void char_class(const ja_dict *d, uint32_t cp, chclass *c)
{
    uint8_t key[5];
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 3; i >= 0; i--) {
        key[i] = (uint8_t)hex[cp & 15];
        cp >>= 4;
    }
    uint32_t want = 0;
    for (int i = 0; i < 4; i++)
        want = want * 16 + (uint32_t)(key[i] <= '9' ? key[i] - '0' : key[i] - 'A' + 10);
    if (want > 0xFFFF)
        want = 0xFFFF;
    /* the last run that starts at or before the character */
    uint32_t r = lower(d->chars, d->chars_n, key, 4);
    size_t kn;
    const uint8_t *k = r < d->chars->nrow ? cell(d->chars, d->chars_n, r, 0, &kn) : NULL;
    if (k == NULL || cmpkey(k, kn, key, 4) != 0)
        r = r > 0 ? r - 1 : 0;
    k = cell(d->chars, d->chars_n, r, 0, &kn);
    size_t en;
    const uint8_t *end = cell(d->chars, d->chars_n, r, 1, &en);
    if (k != NULL && kn == 4 && end != NULL && en == 4 && (uint32_t)num(k, 4, 16) <= want &&
        want <= (uint32_t)num(end, 4, 16)) {
        class_row(d, r, c);
        return;
    }
    class_row(d, 0, c);                     /* the row of DEFAULT, keyed `-`, sorts first */
}

/* ---- entries ---------------------------------------------------------------------------------- */

static unsigned word(const uint8_t *s)
{
    return s[0] | ((unsigned)s[1] << 8);
}

/* Read one analysis and advance to the next, preserving cost order.
   Unknown words and standalone dictionaries use all seven text fields.
   Compact entries share their final three fields in the accent pool. */
static bool next_entry(const ja_dict *d, const uint8_t **cursor, const uint8_t *end,
                       bool unknown, ja_morph *m)
{
    const uint8_t *s = *cursor;
    size_t n = (size_t)(end - s);
    const uint8_t *f[7];
    size_t fn[7];
    int k = 0;

    m->compact = !unknown && d->accents;
    if (m->compact) {
        if (n < CLARUS_PK_ANALYSIS)
            return false;
        unsigned cls = word(s), accent = word(s + 4);
        size_t len = cls >> CLARUS_PK_CLASS_BITS;
        if (len > n - CLARUS_PK_ANALYSIS || accent >= d->naccents)
            return false;
        m->lc = m->rc = (uint16_t)(cls & ((1u << CLARUS_PK_CLASS_BITS) - 1u));
        m->cost = (int16_t)word(s + 2);
        m->pron = len ? s + CLARUS_PK_ANALYSIS : NULL;
        m->npron = len;
        s += CLARUS_PK_ANALYSIS + len;
        *cursor = s == end ? NULL : s;
        const uint8_t *pair = d->accents + 2u * accent;
        unsigned lo = word(pair), hi = word(pair + 2);
        if (lo > hi || hi > d->accent_bytes)
            return false;
        s = d->accents + 2u * (d->naccents + 1u) + lo;
        n = hi - lo;
        k = 4;
    } else {
        const uint8_t *semi = memchr(s, ';', n);
        *cursor = semi ? semi + 1 : NULL;
        if (semi)
            n = (size_t)(semi - s);
    }
    size_t start = 0;
    for (size_t i = 0; i <= n && k < 7; i++) {
        if (i == n || s[i] == '|') {
            f[k] = s + start;
            fn[k] = i - start;
            k++;
            start = i + 1;
        }
    }
    for (; k < 7; k++) {
        f[k] = s + n;
        fn[k] = 0;
    }
    if (!m->compact) {
        m->lc = (uint16_t)num(f[0], fn[0], 10);
        m->rc = (uint16_t)num(f[1], fn[1], 10);
        m->cost = num(f[2], fn[2], 10);
        m->pron = fn[3] ? f[3] : NULL;
        m->npron = fn[3];
    }
    m->atype = fn[4] ? num(f[4], fn[4], 10) : -1;
    m->acon = f[5];
    m->nacon = fn[5];
    m->amod = f[6];
    m->namod = fn[6];
    /* the part-of-speech tag and features of its left class */
    char key[8];
    key[0] = 'L';
    for (int i = 5, v = m->lc; i >= 1; i--, v /= 10)
        key[i] = (char)('0' + v % 10);
    int row = clarus_pk_table_find(d->cls, d->cls_n, key, 6);
    memset(m->tag, 0, sizeof m->tag);
    m->feat = NULL;
    m->nfeat = 0;
    if (row >= 0) {
        size_t tn;
        const uint8_t *t = cell(d->cls, d->cls_n, (uint32_t)row, 1, &tn);
        if (t != NULL)
            memcpy(m->tag, t, tn < 3 ? tn : 3);
        m->feat = cell(d->cls, d->cls_n, (uint32_t)row, 2, &m->nfeat);
    }
    return true;
}

bool ja_feat_field(const uint8_t *feat, size_t n, int k, const uint8_t **f, size_t *fn)
{
    size_t start = 0;
    int idx = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || feat[i] == ',') {
            if (idx == k) {
                *f = feat + start;
                *fn = i - start;
                return true;
            }
            idx++;
            start = i + 1;
        }
    }
    return false;
}

bool ja_feat_is(const ja_morph *m, int k, const char *s)
{
    const uint8_t *f;
    size_t fn;
    if (m->feat == NULL || !ja_feat_field(m->feat, m->nfeat, k, &f, &fn))
        return false;
    size_t sn = strlen(s);
    return fn >= sn && memcmp(f, s, sn) == 0;
}

static size_t utf8(const uint32_t *cp, size_t n, uint8_t *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = cp[i];
        if (o + 4 > cap)
            return (size_t)-1;
        if (c < 0x80) out[o++] = (uint8_t)c;
        else if (c < 0x800) {
            out[o++] = (uint8_t)(0xC0 | (c >> 6));
            out[o++] = (uint8_t)(0x80 | (c & 63));
        } else if (c < 0x10000) {
            out[o++] = (uint8_t)(0xE0 | (c >> 12));
            out[o++] = (uint8_t)(0x80 | ((c >> 6) & 63));
            out[o++] = (uint8_t)(0x80 | (c & 63));
        } else {
            out[o++] = (uint8_t)(0xF0 | (c >> 18));
            out[o++] = (uint8_t)(0x80 | ((c >> 12) & 63));
            out[o++] = (uint8_t)(0x80 | ((c >> 6) & 63));
            out[o++] = (uint8_t)(0x80 | (c & 63));
        }
    }
    return o;
}

/* The cheapest entry of the written form cp[0..n), alone: what a character is read as when it is
   part of a word the dictionary lacks. */
bool ja_dict_best(const ja_dict *d, const uint32_t *cp, size_t n, ja_morph *out)
{
    uint8_t key[MAXLEN * 4];
    size_t kn = utf8(cp, n, key, sizeof key);
    if (kn == (size_t)-1)
        return false;
    int row = clarus_pk_table_find(d->dict, d->dict_n, key, kn);
    if (row < 0)
        return false;
    size_t vn;
    const uint8_t *v = cell(d->dict, d->dict_n, (uint32_t)row, 1, &vn);
    if (v == NULL)
        return false;
    /* the entries are in order of cost; the first with a pronunciation of its own, else the first */
    const uint8_t *cur = v;
    do {
        ja_morph m = { 0 };
        bool first = cur == v;
        if (!next_entry(d, &cur, v + vn, false, &m))
            return false;
        if (first || (m.pron && m.tag[0] != 'Y'))
            *out = m;
        if (m.pron && m.tag[0] != 'Y')
            break;
    } while (cur);
    out->flags = 0;
    return true;
}

/* ---- the search -------------------------------------------------------------------------------- */

typedef struct node {
    ja_morph m;
    int64_t  total;         /* the cheapest path to its end                                      */
    int32_t  prev;          /* the node before it on that path, or -1 for the start              */
    int32_t  next_end;      /* the next node that ends where it ends                             */
} node;

static int conn(const ja_dict *d, uint32_t right, uint32_t left)
{
    if (d->binary_costs) {
        size_t n;
        const uint8_t *row = cell(d->conn, d->conn_n, right, 1, &n);
        if (!row || left >= n / 2)
            return 0;
        return (row[2 * left] | (row[2 * left + 1] << 8)) - 32768;
    }
    char key[6];
    for (int i = 4; i >= 0; i--, right /= 10)
        key[i] = (char)('0' + right % 10);
    int row = clarus_pk_table_find(d->conn, d->conn_n, key, 5);
    if (row < 0 || left >= d->nleft)
        return 0;
    size_t n;
    const uint8_t *s = cell(d->conn, d->conn_n, (uint32_t)row, 1, &n);
    if (s == NULL || n < 3 * (size_t)left + 3)
        return 0;
    static const char code[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz+/";
    int v = 0;
    for (int i = 0; i < 3; i++) {
        const char *p = memchr(code, s[3 * left + i], 64);
        v = v * 64 + (p ? (int)(p - code) : 0);
    }
    return v - 32768;
}

typedef struct search {
    const ja_dict *d;
    node    *nodes;
    size_t   nnode, cap;
    int32_t *ends;          /* the first node ending at each position, or -1                     */
    clarus_arena *a;
} search;

static int add_node(search *s, const ja_morph *m, size_t b)
{
    if (s->nnode == s->cap) {
        if (s->cap >= MAXNODE)
            return CLARUS_E_LIMIT;
        size_t cap = s->cap ? s->cap * 2 : 1024;
        node *nn = clarus_arena_alloc(s->a, cap * sizeof *nn, 8);
        if (nn == NULL)
            return CLARUS_E_NOMEM;
        if (s->nnode)
            memcpy(nn, s->nodes, s->nnode * sizeof *nn);
        s->nodes = nn;
        s->cap = cap;
    }
    /* the cheapest node that ends where this one begins */
    int64_t best = INT64_MAX;
    int32_t bp = -2;
    if (b == 0) {
        best = conn(s->d, 0, m->lc);
        bp = -1;
    } else {
        for (int32_t k = s->ends[b]; k >= 0; k = s->nodes[k].next_end) {
            int64_t c = s->nodes[k].total + conn(s->d, s->nodes[k].m.rc, m->lc);
            if (c < best) {
                best = c;
                bp = k;
            }
        }
    }
    if (bp == -2)
        return 0;                           /* nothing ends here: no path reaches it */
    node *nd = &s->nodes[s->nnode];
    nd->m = *m;
    nd->total = best + m->cost;
    nd->prev = bp;
    nd->next_end = s->ends[m->e];
    s->ends[m->e] = (int32_t)s->nnode;
    s->nnode++;
    return 0;
}

static int add_row(search *s, const uint8_t *v, size_t vn, size_t b, size_t e, uint8_t flags)
{
    const uint8_t *cur = v;
    do {
        ja_morph m;
        if (!next_entry(s->d, &cur, v + vn, (flags & JA_UNKNOWN) != 0, &m))
            return CLARUS_E_DATA;
        m.b = (uint32_t)b;
        m.e = (uint32_t)e;
        m.flags = flags;
        int rc = add_node(s, &m, b);
        if (rc != 0)
            return rc;
    } while (cur);
    return 0;
}

int ja_lattice(const ja_dict *d, const ja_text *t, size_t b, size_t e, clarus_arena *a, ja_morph **out, size_t *nout)
{
    size_t n = e - b;
    *nout = 0;
    if (n == 0)
        return 0;
    if (n > MAXTEXT)
        return CLARUS_E_LIMIT;
    search s;
    memset(&s, 0, sizeof s);
    s.d = d;
    s.a = a;
    s.ends = clarus_arena_alloc(a, (n + 1) * sizeof *s.ends, 4);
    if (s.ends == NULL)
        return CLARUS_E_NOMEM;
    for (size_t i = 0; i <= n; i++)
        s.ends[i] = -1;
    const uint32_t *cp = t->cp + b;
    uint8_t key[MAXLEN * 4];
    size_t run_until = 0;                   /* the end of the last run of digits or letters */
    for (size_t i = 0; i < n; i++) {
        if (i > 0 && s.ends[i] < 0)
            continue;
        bool found = false;
        int rc;
        /* a run of digits or of Latin letters is one word of its class, read by number.c or latin.c */
        uint32_t c0 = cp[i] | 0x20;
        bool runword = (cp[i] >= '0' && cp[i] <= '9') || (c0 >= 'a' && c0 <= 'z');
        for (size_t len = 1; !runword && len <= MAXLEN && i + len <= n; len++) {
            size_t kn = utf8(cp + i, len, key, sizeof key);
            if (kn == (size_t)-1)
                break;
            uint32_t r = lower(d->dict, d->dict_n, key, kn);
            if (r >= d->dict->nrow)
                break;
            size_t rn;
            const uint8_t *rk = cell(d->dict, d->dict_n, r, 0, &rn);
            if (rk == NULL || rn < kn || memcmp(rk, key, kn) != 0)
                break;                      /* no longer word begins this way */
            if (rn == kn) {
                size_t vn;
                const uint8_t *v = cell(d->dict, d->dict_n, r, 1, &vn);
                if (v != NULL && (rc = add_row(&s, v, vn, i, i + len, 0)) != 0)
                    return rc;
                found = true;
            }
        }
        chclass c;
        char_class(d, cp[i], &c);
        if (runword && i < run_until)
            continue;                       /* inside a run: only the whole run is a word */
        if (c.invoke || !found) {
            size_t run = 1;
            while (i + run < n && run < MAXLEN) {
                if (runword) {
                    /* a run of ASCII digits, or of ASCII letters, and nothing else of the class */
                    uint32_t x = cp[i + run], xl = x | 0x20;
                    bool dig = cp[i] >= '0' && cp[i] <= '9';
                    if (dig ? !(x >= '0' && x <= '9') : !(xl >= 'a' && xl <= 'z'))
                        break;
                    run++;
                    continue;
                }
                chclass c2;
                char_class(d, cp[i + run], &c2);
                if (c2.nname != c.nname || memcmp(c2.name, c.name, c.nname) != 0)
                    break;
                run++;
            }
            int r = clarus_pk_table_find(d->unk, d->unk_n, c.name, c.nname);
            if (r < 0)
                r = clarus_pk_table_find(d->unk, d->unk_n, "DEFAULT", 7);
            size_t vn;
            const uint8_t *v = r >= 0 ? cell(d->unk, d->unk_n, (uint32_t)r, 1, &vn) : NULL;
            if (v != NULL) {
                bool did[MAXLEN + 1];
                memset(did, 0, sizeof did);
                uint8_t fl = JA_UNKNOWN;
                if (runword)
                    fl |= (cp[i] >= '0' && cp[i] <= '9') ? JA_DIGITS : JA_LATIN;
                if (runword)
                    run_until = i + run;
                if (c.group || runword) {
                    did[run] = true;
                    if ((rc = add_row(&s, v, vn, i, i + run, fl)) != 0)
                        return rc;
                }
                for (int len = 1; !runword && len <= c.length && (size_t)len <= run; len++)
                    if (!did[len]) {
                        did[len] = true;
                        if ((rc = add_row(&s, v, vn, i, i + (size_t)len, fl)) != 0)
                            return rc;
                    }
                if (!c.group && c.length == 0 && (rc = add_row(&s, v, vn, i, i + 1, fl)) != 0)
                    return rc;
            }
        }
    }
    /* the end */
    int64_t best = INT64_MAX;
    int32_t bp = -1;
    for (int32_t k = s.ends[n]; k >= 0; k = s.nodes[k].next_end) {
        int64_t c = s.nodes[k].total + conn(d, s.nodes[k].m.rc, 0);
        if (c < best) {
            best = c;
            bp = k;
        }
    }
    if (bp < 0)
        return CLARUS_E_INTERNAL;
    size_t cnt = 0;
    for (int32_t k = bp; k >= 0; k = s.nodes[k].prev)
        cnt++;
    ja_morph *m = clarus_arena_alloc(a, cnt * sizeof *m, 8);
    if (m == NULL)
        return CLARUS_E_NOMEM;
    size_t i = cnt;
    for (int32_t k = bp; k >= 0; k = s.nodes[k].prev) {
        m[--i] = s.nodes[k].m;
        m[i].b += (uint32_t)b;
        m[i].e += (uint32_t)b;
    }
    *out = m;
    *nout = cnt;
    return 0;
}
