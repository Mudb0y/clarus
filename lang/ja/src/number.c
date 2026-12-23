/*
 * lang/ja/src/number.c -- Japanese numeral and counter phrase generation.
 *
 * Implements standard Japanese numeral reading (Martin 1975) using UniDic kanji numeral entries
 * (text-dict.tsv): 4-digit grouping (man, oku, chō), omitted `ichi` before hyaku/sen/jū,
 * euphonic sound changes (sanbyaku, roppyaku, happyaku, sanzen, hassen, itchō), leading-zero
 * digit-by-digit reading in pairs (long `2`/`5`), and decimals with `ten` (`rei` before `.`).
 * Up to 16 digits form grouped numerals; additional digits are spoken in pairs afterward.
 * Counters attach in one phrase with standard numeral/counter morphophonemic alternations, or
 * via lexicalized numeral+counter dictionary entries when present.
 */
#include <string.h>

#include "base/scratch.h"
#include "ja.h"

static const uint32_t KANJI_DIGIT[10] = { 0x96F6, 0x4E00, 0x4E8C, 0x4E09, 0x56DB, 0x4E94, 0x516D, 0x4E03, 0x516B, 0x4E5D };
enum { K_TEN = 0x5341, K_HUNDRED = 0x767E, K_THOUSAND = 0x5343, K_MAN = 0x4E07, K_OKU = 0x5104, K_CHO = 0x5146 };

/* Katakana as scalars, to build readings with. */
enum { KMAX = 48 };

typedef struct kbuf {
    uint16_t c[KMAX];
    int n;
} kbuf;

static void kput(kbuf *b, const char *utf8)
{
    const uint8_t *s = (const uint8_t *)utf8;
    while (*s && b->n < KMAX) {
        uint32_t c = *s;
        if (c >= 0xE0) {
            c = ((c & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
            s += 3;
        } else
            s++;
        b->c[b->n++] = (uint16_t)c;
    }
}

static void kput_reading(kbuf *b, const ja_morph *m)
{
    const uint8_t *s = m->pron;
    size_t n = m->npron;
    if (m->compact) {
        for (size_t i = 0; i < n && b->n < KMAX; i++)
            b->c[b->n++] = (uint16_t)(CLARUS_PK_KANA + s[i]);
        return;
    }
    for (size_t i = 0; i < n && b->n < KMAX;) {
        uint32_t c = s[i];
        if (c >= 0xE0 && i + 2 < n) {
            c = ((c & 0x0F) << 12) | ((uint32_t)(s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            i += 3;
        } else
            i++;
        b->c[b->n++] = (uint16_t)c;
    }
}

/* The dictionary's numeral word for a kanji: its kana into b and its accent type; *con, if
   given, receives the digit of its compound combination type (C1 to C5), or 0. */
static int numeral_c(const ja_dict *d, uint32_t kanji, kbuf *b, int *con)
{
    ja_morph m;
    if (con != NULL)
        *con = 0;
    if (ja_dict_best(d, &kanji, 1, &m) && m.pron != NULL) {
        kput_reading(b, &m);
        if (con != NULL && m.nacon >= 2 && m.acon[0] == 'C')
            *con = m.acon[1] - '0';
        return m.atype > 0 ? m.atype : 0;
    }
    return 0;
}

static int numeral(const ja_dict *d, uint32_t kanji, kbuf *b) { return numeral_c(d, kanji, b, NULL); }

static const char *const DIGIT_KANA[10] = { "ゼロ", "イチ", "ニ", "サン", "ヨン", "ゴ", "ロク", "ナナ", "ハチ", "キュー" };

static int kmorae(const ja_ids *ids, const kbuf *b, ja_mora *out, size_t cap)
{
    uint32_t c[KMAX];
    for (int i = 0; i < b->n; i++)
        c[i] = b->c[i];
    return ja_kana_morae(ids, c, (size_t)b->n, out, cap);
}

static int emit(const ja_ids *ids, const kbuf *b, int nucleus, ja_phrase *out, size_t cap, size_t *np,
                uint32_t text_end)
{
    if (*np >= cap)
        return CLARUS_E_LIMIT;
    ja_phrase *p = &out[(*np)++];
    memset(p, 0, sizeof *p);
    int k = kmorae(ids, b, p->mora, JA_MAX_MORA);
    if (k < 0)
        return k;
    p->nmora = k;
    p->nucleus = nucleus <= k ? nucleus : 0;
    p->text_end = text_end;
    return 0;
}

/* The reading of one group of up to four digits, each place value a piece: pieces[i] is a
   reading and its accent. Returns the number of pieces. */
typedef struct piece {
    kbuf k;
    int nucleus;
} piece;

static int group(const ja_dict *d, const int *dg, piece *pc)
{
    int n = 0;
    static const uint32_t place[4] = { K_THOUSAND, K_HUNDRED, K_TEN, 0 };
    for (int i = 0; i < 4; i++) {
        int v = dg[i];
        if (v == 0)
            continue;
        piece *p = &pc[n];
        memset(p, 0, sizeof *p);
        if (i == 3) {
            p->nucleus = numeral(d, KANJI_DIGIT[v], &p->k);
            n++;
            continue;
        }
        /* the multiplier and its sound changes before hyaku and sen */
        if (v != 1) {
            if (i == 1 && (v == 6 || v == 8)) kput(&p->k, v == 6 ? "ロッ" : "ハッ");
            else if (i == 0 && v == 8) kput(&p->k, "ハッ");
            else kput(&p->k, DIGIT_KANA[v]);
        }
        int m0 = p->k.n;
        kbuf w = {{0}, 0};
        int con;
        int acc = numeral_c(d, place[i], &w, &con);
        if (i == 1 && v == 3 && w.n > 0) w.c[0] = 0x30D3;                       /* hyaku: byaku */
        else if (i == 1 && (v == 6 || v == 8) && w.n > 0) w.c[0] = 0x30D4;     /* pyaku */
        else if (i == 0 && v == 3 && w.n > 0) w.c[0] = 0x30BC;                  /* sen: zen */
        for (int k = 0; k < w.n && p->k.n < KMAX; k++)
            p->k.c[p->k.n++] = w.c[k];
        /* the accent of a multiplied place word: the place word's compound type applied to the
           multiplier (one kana a mora: the multipliers and their sound changes are plain morae
           and small tsu); alone, its own */
        if (v == 1 || m0 == 0)
            p->nucleus = acc;
        else
            p->nucleus = con == 1 ? (acc > 0 ? m0 + acc : 0) : con == 2 ? m0 + 1 : con == 3 ? m0 :
                         con == 4 ? 0 : acc > 0 ? m0 + acc : 0;
        n++;
    }
    return n;
}

/* ja_number's large temporaries, on the scratch stack (base/scratch.h). */
struct number_tmp {
    int     digits[64];
    piece   pcs[16];
    piece   merged[16];
    ja_mora mo[JA_MAX_MORA];
};

static int number_with(const ja_ids *ids, const ja_dict *d, const ja_text *t, const ja_morph *m, size_t n,
                       size_t *used, ja_phrase *out, size_t cap, size_t *np, struct number_tmp *tmp)
{
    const ja_morph *w = &m[0];
    uint32_t b = w->b, e = w->e;
    *used = 1;
    int nd = (int)(e - b);
    if (nd > 64)
        nd = 64;
    for (int i = 0; i < nd; i++)
        tmp->digits[i] = (int)(t->cp[b + (uint32_t)i] - '0');
    int rc;
    /* a decimal point and digits after it */
    uint32_t frac_b = 0, frac_e = 0;
    if (n >= 3 && m[1].e - m[1].b == 1 && t->cp[m[1].b] == '.' && (m[2].flags & JA_DIGITS)) {
        frac_b = m[2].b;
        frac_e = m[2].e;
        *used = 3;
    }
    /* a counter after it */
    const ja_morph *counter = NULL;
    size_t ci = *used;
    if (ci < n && m[ci].tag[0] == 'S' && ja_feat_is(&m[ci], 2, "助数詞"))
        counter = &m[ci];
    bool minutes = ci < n && m[ci].e == m[ci].b + 1 && t->cp[m[ci].b] == 0x5206 && !frac_e;
    if (minutes)
        counter = &m[ci];
    if (nd > 1 && tmp->digits[0] == 0) {
        /* a digit string: two digits a phrase, two and five long */
        for (int i = 0; i < nd; i += 2) {
            kbuf k = {{0}, 0};
            for (int j = i; j < i + 2 && j < nd; j++) {
                int v = tmp->digits[j];
                kput(&k, v == 2 ? "ニー" : v == 5 ? "ゴー" : DIGIT_KANA[v]);
            }
            if ((rc = emit(ids, &k, 0, out, cap, np, e)) != 0)
                return rc;
        }
        return 0;
    }
    int rest = 0;                           /* digits past the sixteenth: read after the number */
    if (nd > 16) {
        rest = nd - 16;
        nd = 16;
    }
    int ngroups = (nd + 3) / 4;
    int npc = 0;
    static const uint32_t myriad[4] = { 0, K_MAN, K_OKU, K_CHO };
    for (int g = 0; g < ngroups; g++) {
        int dg[4] = { 0, 0, 0, 0 };
        int last = nd - 4 * (ngroups - 1 - g);
        for (int k = 0; k < 4; k++) {
            int idx = last - 4 + k;
            dg[k] = idx >= 0 ? tmp->digits[idx] : 0;
        }
        int before = npc;
        npc += group(d, dg, tmp->pcs + npc);
        int gi = ngroups - 1 - g;
        if (gi > 0 && npc > before) {
            /* the myriad word joins the group's last piece: one before it is said */
            kbuf my = {{0}, 0};
            numeral(d, myriad[gi], &my);
            piece *p = &tmp->pcs[npc - 1];
            if (gi == 3 && dg[3] == 1 && dg[2] == 0 && dg[1] == 0 && dg[0] == 0 && p->k.n > 0)
                p->k.c[p->k.n - 1] = 0x30C3;    /* itchō */
            for (int k = 0; k < my.n && p->k.n < KMAX; k++)
                p->k.c[p->k.n++] = my.c[k];
        }
    }
    if (npc == 0) {
        piece *p = &tmp->pcs[npc++];
        memset(p, 0, sizeof *p);
        kput(&p->k, frac_e ? "レー" : "ゼロ");
    }
    /* the tens and the units: one phrase where the tens word has no accent */
    int nm = 0;
    for (int i = 0; i < npc; i++) {
        if (nm > 0 && tmp->merged[nm - 1].nucleus == 0 && i == npc - 1 && npc >= 2 && tmp->pcs[i].k.n <= 4 &&
            tmp->merged[nm - 1].k.n >= 3 && tmp->merged[nm - 1].k.c[tmp->merged[nm - 1].k.n - 1] == 0x30FC) {
            piece *p = &tmp->merged[nm - 1];
            for (int k = 0; k < tmp->pcs[i].k.n && p->k.n < KMAX; k++)
                p->k.c[p->k.n++] = tmp->pcs[i].k.c[k];
            continue;
        }
        tmp->merged[nm++] = tmp->pcs[i];
    }
    /* the decimal: ten and its digits */
    if (frac_e) {
        piece *p = &tmp->merged[nm - 1];
        kput(&p->k, "テン");
        for (uint32_t i = frac_b; i < frac_e && p->k.n < KMAX - 4; i++)
            kput(&p->k, DIGIT_KANA[t->cp[i] - '0']);
        e = frac_e;
    }
    /* a numeral and counter that the dictionary has as one word (the native series hitotsu,
       the days futsuka, the persons hitori ...): that word whole, from the dictionary */
    const ja_morph *after = *used < n && m[*used].tag[0] == 'S' ? &m[*used] : NULL;
    if (after != NULL && !frac_e && !minutes && nd <= 2 && rest == 0) {
        const ja_morph *counter1 = after;
        int v = nd == 2 ? tmp->digits[0] * 10 + tmp->digits[1] : tmp->digits[0];
        uint32_t key[8];
        size_t kn = 0;
        if (v >= 1 && v <= 99) {
            if (v >= 20)
                key[kn++] = KANJI_DIGIT[v / 10];
            if (v >= 10)
                key[kn++] = K_TEN;
            if (v % 10)
                key[kn++] = KANJI_DIGIT[v % 10];
            for (uint32_t i = counter1->b; i < counter1->e && kn < 8; i++)
                key[kn++] = t->cp[i];
            ja_morph whole;
            if (ja_dict_best(d, key, kn, &whole) && whole.pron != NULL &&
                (strcmp(whole.tag, "N") == 0 || strcmp(whole.tag, "Nn") == 0)) {
                kbuf k = {{0}, 0};
                kput_reading(&k, &whole);
                (*used)++;
                return emit(ids, &k, whole.atype > 0 ? whole.atype : 0, out, cap, np, counter1->e);
            }
        }
    }
    /* 分 alternates fun / pun. One, six, eight and multiples of ten
       shorten the preceding numeral and geminate p, including in clocks. */
    if (minutes) {
        piece *p = &tmp->merged[nm - 1];
        int last = tmp->digits[nd - 1];
        bool cut = last == 1 || last == 6 || last == 8 || (last == 0 && nd >= 2 && tmp->digits[nd - 2]);
        if (cut && p->k.n > 0)
            p->k.c[p->k.n - 1] = 0x30C3;
        int len = kmorae(ids, &p->k, tmp->mo, JA_MAX_MORA);
        if (len < 0)
            return len;
        p->nucleus = len;
        while (p->nucleus && tmp->mo[p->nucleus - 1].kind != JA_MORA_PLAIN)
            p->nucleus--;
        kput(&p->k, cut || last == 3 || last == 4 || last == 0 ? "プン" : "フン");
        e = counter->e;
        (*used)++;
    } else if (counter != NULL) {
        piece *p = &tmp->merged[nm - 1];
        int L = 0;
        {
            int k = kmorae(ids, &p->k, tmp->mo, JA_MAX_MORA);
            L = k > 0 ? k : 0;
        }
        int last = tmp->digits[nd - 1];
        bool tens = nd >= 2 && tmp->digits[nd - 1] == 0 && tmp->digits[nd - 2] != 0;
        bool hund = nd >= 3 && tmp->digits[nd - 1] == 0 && tmp->digits[nd - 2] == 0;
        uint32_t c0 = 0;
        kbuf ck = {{0}, 0};
        if (counter->pron != NULL)
            kput_reading(&ck, counter);
        else
            for (uint32_t i = counter->b; i < counter->e && ck.n < KMAX; i++)
                ck.c[ck.n++] = (uint16_t)(t->cp[i] >= 0x3041 && t->cp[i] <= 0x3096 ? t->cp[i] + 0x60 : t->cp[i]);
        c0 = ck.n > 0 ? ck.c[0] : 0;
        bool hrow = c0 >= 0x30CF && c0 <= 0x30DD;                       /* h b p rows */
        bool ksrow = (c0 >= 0x30AB && c0 <= 0x30C9);                    /* k g s z t d rows */
        bool krow = c0 >= 0x30AB && c0 <= 0x30B4;
        bool geminate = false;
        if (hrow || ksrow) {
            if (!tens && !hund && (last == 1 || last == 8))
                geminate = true;
            if (!tens && !hund && last == 6 && (hrow || krow))
                geminate = true;
            if (tens || hund)
                geminate = true;
        }
        if (geminate && p->k.n > 0)
            p->k.c[p->k.n - 1] = 0x30C3;    /* the last mora (ku, chi, jū's long mark) becomes a small tsu */
        if (hrow) {
            /* the counter's first mora: p after a cut-short numeral, b after three, h otherwise */
            uint32_t base = c0 - (uint32_t)((c0 - 0x30CF) % 3);
            uint32_t want = geminate ? base + 2 : (!tens && !hund && last == 3) ? base + 1 : base;
            ck.c[0] = (uint16_t)want;
        }
        for (int k = 0; k < ck.n && p->k.n < KMAX; k++)
            p->k.c[p->k.n++] = ck.c[k];
        /* the accent: the counter's combination type on the numeral, else on the numeral */
        if (counter->nacon >= 2 && counter->acon[0] == 'C') {
            switch (counter->acon[1]) {
            case '1': p->nucleus = counter->atype > 0 ? L + counter->atype : 0; break;
            case '2': p->nucleus = L + 1; break;
            case '3': p->nucleus = L; break;
            case '4': p->nucleus = 0; break;
            default: break;
            }
        }
        e = counter->e;
        (*used)++;
    }
    for (int i = 0; i < nm; i++) {
        int nuc = tmp->merged[i].nucleus;
        if ((rc = emit(ids, &tmp->merged[i].k, nuc, out, cap, np, e)) != 0)
            return rc;
    }
    /* digits past the sixteenth are spoken in pairs */
    for (int i = 16; i < 16 + rest; i += 2) {
        kbuf k = {{0}, 0};
        for (int j = i; j < i + 2 && j < 16 + rest; j++)
            kput(&k, tmp->digits[j] == 2 ? "ニー" : tmp->digits[j] == 5 ? "ゴー" : DIGIT_KANA[tmp->digits[j]]);
        if ((rc = emit(ids, &k, 0, out, cap, np, e)) != 0)
            return rc;
    }
    return 0;
}

int ja_number(const ja_ids *ids, const ja_dict *d, const ja_text *t, const ja_morph *m, size_t n,
              size_t *used, ja_phrase *out, size_t cap, size_t *np)
{
    size_t mark = clarus_scratch_mark();
    struct number_tmp *tmp = CLARUS_SCRATCH_NEW(struct number_tmp, 1);
    int rc = tmp != NULL ? number_with(ids, d, t, m, n, used, out, cap, np, tmp) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}
