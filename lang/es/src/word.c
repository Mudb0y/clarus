/*
 * lang/es/src/word.c -- Spanish grapheme-to-phoneme conversion, syllabification, and lexical stress.
 *
 * Implements standard Spanish orthography and phonology: grapheme values, onset-first syllabification
 * (single consonant to next syllable; stop/f + l/r kept together), hiatus vs. diphthong resolution
 * (strong+strong or accented weak vowel forms hiatus), and stress placement (written accent, or
 * penultimate before final vowel/n/s and final otherwise).
 */
#include <string.h>

#include "base/scratch.h"
#include "es.h"

enum { MAXSEG = 96, MAXSYL = 48 };

/* the kind of a segment */
enum { K_C = 0, K_S = 1, K_W = 2, K_A = 3, K_Y = 4 };
/* K_S a strong vowel (a e o); K_W a weak one (i u) that may become a glide; K_A a weak vowel with a
   written accent (never a glide); K_Y the y that ends a diphthong after a vowel */

typedef struct seg {
    uint8_t ph;         /* the phoneme's symbol                                      */
    uint8_t kind;
    uint8_t acc;        /* the vowel carried a written accent                        */
    uint8_t hbar;       /* a silent h stood before it: no diphthong with the vowel before */
} seg;

typedef struct grp {    /* one nucleus with its glides */
    int pre, nuc, post; /* segment indices, -1 for none                              */
    int first, last;    /* the span of the group, inclusive                          */
    int onset;          /* the segment where its syllable's onset begins             */
    int coda_end;       /* one past the last segment of its syllable                 */
} grp;

/* a letter's base: the unaccented small letter, and whether the byte carried a written (acute)
   accent. Other marks (grave, circumflex ...) are not Spanish accents and are read as the base. */
static uint8_t base_letter(uint8_t b, bool *acute, bool *diaer)
{
    *acute = false;
    *diaer = false;
    switch (b) {
    case 0xE1: *acute = true; return 'a';
    case 0xE9: *acute = true; return 'e';
    case 0xED: *acute = true; return 'i';
    case 0xF3: *acute = true; return 'o';
    case 0xFA: *acute = true; return 'u';
    case 0xFC: *diaer = true; return 'u';
    case 0xE0: case 0xE2: case 0xE3: case 0xE4: case 0xE5: case 0xE6: return 'a';
    case 0xE8: case 0xEA: case 0xEB: return 'e';
    case 0xEC: case 0xEE: case 0xEF: return 'i';
    case 0xF2: case 0xF4: case 0xF5: case 0xF6: case 0xF8: case 0x9C: return 'o';
    case 0xF9: case 0xFB: return 'u';
    case 0xFD: case 0xFF: return 'y';
    case 0xE7: return 'c';
    case 0xF0: return 'd';
    case 0xDF: case 0x9A: return 's';
    case 0xF1: return 0xF1;
    default: return b;
    }
}

static bool is_vowel_letter(uint8_t b)
{
    bool a, d;

    switch (base_letter(b, &a, &d)) {
    case 'a': case 'e': case 'i': case 'o': case 'u': return true;
    default: return false;
    }
}

static bool front_vowel(uint8_t b)      /* e or i, accented or not */
{
    bool a, d;
    uint8_t c = base_letter(b, &a, &d);

    return c == 'e' || c == 'i';
}

static uint8_t at(const uint8_t *s, size_t n, long i)
{
    bool a, d;

    return i >= 0 && (size_t)i < n ? base_letter(s[i], &a, &d) : 0;
}

static uint8_t raw(const uint8_t *s, size_t n, long i)
{
    return i >= 0 && (size_t)i < n ? s[i] : 0;
}

typedef struct wbuf {
    seg  s[MAXSEG];
    int  n;
    bool hpend;
} wbuf;

static void put(wbuf *w, uint8_t ph, int kind, bool acc)
{
    if (w->n >= MAXSEG)
        return;
    w->s[w->n].ph = ph;
    w->s[w->n].kind = (uint8_t)kind;
    w->s[w->n].acc = acc;
    w->s[w->n].hbar = (uint8_t)(w->hpend && kind != K_C);
    w->hpend = false;
    w->n++;
}

static bool prev_is_vowel(const wbuf *w)
{
    return w->n > 0 && w->s[w->n - 1].kind != K_C;
}

/* letters into segments */
static void letters_to_segs(es_dialect dia, const uint8_t *s, size_t n, wbuf *w)
{
    const bool la = dia == ES_LATAM;
    const uint8_t theta = la ? 's' : 'T';
    long i = 0;

    memset(w, 0, sizeof *w);
    while ((size_t)i < n && w->n < MAXSEG - 4) {
        bool acute, diaer;
        uint8_t raw_b = s[i];
        uint8_t b = base_letter(raw_b, &acute, &diaer);
        uint8_t nx = at(s, n, i + 1), pv = at(s, n, i - 1);

        switch (b) {
        case 'a': case 'e': case 'o':
            put(w, b, K_S, acute);
            break;
        case 'i': case 'u':
            put(w, b, acute ? K_A : K_W, acute);
            break;
        case 'y':
            if (is_vowel_letter(raw(s, n, i + 1))) {
                bool intervocalic = prev_is_vowel(w);
                put(w, la ? 'y' : (intervocalic ? 'Y' : 'L'), K_C, false);
            } else if (prev_is_vowel(w) && !w->hpend) {
                put(w, 'y', K_Y, false);
            } else {
                put(w, 'i', K_W, false);
            }
            break;
        case 'h':
            if (prev_is_vowel(w))
                w->hpend = true;
            break;
        case 'c':
            if (nx == 'h') {
                put(w, 'C', K_C, false);
                i++;
            } else if (nx == 'c') {
                put(w, 'k', K_C, false);
                if (front_vowel(raw(s, n, i + 2)))
                    put(w, theta, K_C, false);
                i++;
            } else if (raw_b == 0xE7 || front_vowel(raw(s, n, i + 1))) {
                put(w, theta, K_C, false);
            } else {
                put(w, 'k', K_C, false);
            }
            break;
        case 'q':
            put(w, 'k', K_C, false);
            if (nx == 'u' && front_vowel(raw(s, n, i + 2)))
                i++;
            break;
        case 'g':
            if (front_vowel(raw(s, n, i + 1))) {
                put(w, 'j', K_C, false);
            } else {
                put(w, 'g', K_C, false);
                if (nx == 'u' && raw(s, n, i + 1) == 'u' && front_vowel(raw(s, n, i + 2)))
                    i++;
            }
            break;
        case 'j':
            put(w, 'j', K_C, false);
            break;
        case 'k': case 'f': case 'm': case 't': case 'd': case 'p': case 'b': case 'v': case 'l': case 'n': {
            uint8_t ph = b == 'v' ? 'b' : b;

            if (b == 'l' && nx == 'l') {
                put(w, 'L', K_C, false);
                i++;
            } else if (b == 'p' && nx == 'h') {
                put(w, la ? 'f' : 'p', K_C, false);
                i++;
            } else if (b == 'p' && i == 0 && nx == 's') {
                /* a p before s at the start of a word is not said */
            } else if (nx == b && b != 'n' && !((b == 'b' || b == 'd') && !la)) {
                /* a doubled consonant is one sound; a doubled n is two, the end of a prefix and the start of a
                   stem (NGLE, Fonetica y fonologia, ch. 1-3) */
                put(w, ph, K_C, false);
                i++;
            } else {
                put(w, ph, K_C, false);
            }
            break;
        }
        case 0xF1:
            put(w, 'N', K_C, false);
            break;
        case 'r':
            if (nx == 'r') {
                put(w, 'R', K_C, false);
                i++;
            } else if (i == 0 || pv == 'n' || pv == 'l' || pv == 's') {
                put(w, 'R', K_C, false);
            } else {
                put(w, 'r', K_C, false);
            }
            break;
        case 's':
            if (raw_b == 0xDF || raw_b == 0x9A)
                put(w, 's', K_C, false), la ? put(w, 's', K_C, false) : (void)0;
            else if (nx == 's')
                i++, put(w, 's', K_C, false);
            else if (la && nx == 'c' && front_vowel(raw(s, n, i + 2)))
                break;                  /* the s and the c before e or i are one sound where the two are said alike */
            else if (nx == 'l' || nx == 'm' || nx == 'n' || nx == 'd')
                put(w, 'z', K_C, false);
            else
                put(w, 's', K_C, false);
            break;
        case 'w':
            put(w, 'w', K_C, false);
            break;
        case 'x':
            if (i == 0) {
                if (nx == 'i') put(w, 's', K_C, false);
                else put(w, 'k', K_C, false), put(w, 's', K_C, false);
            } else if (la && nx == 'c') {
                put(w, 'k', K_C, false);
            } else {
                put(w, 'k', K_C, false);
                put(w, 's', K_C, false);
            }
            break;
        case 'z':
            put(w, theta, K_C, false);
            if (nx == 'z')
                i++;
            break;
        default:
            if (raw_b == 0xFE)
                put(w, theta, K_C, false);
            break;
        }
        (void)diaer;
        i++;
    }
}

static bool stop_f(uint8_t c) { return c == 'p' || c == 'b' || c == 'k' || c == 'g' || c == 'f' || c == 't' || c == 'd'; }
static bool liquid(uint8_t c) { return c == 'l' || c == 'r'; }

/* two consonants that begin a syllable together: a stop or f, then l or r (tl and dl are divided) */
static bool onset_pair(uint8_t a, uint8_t b)
{
    if (!stop_f(a) || !liquid(b))
        return false;
    return !((a == 't' || a == 'd') && b == 'l');
}

/* how many of the k consonants between two nuclei belong to the syllable before */
static int coda_count(const seg *c, int k)
{
    if (k <= 1)
        return 0;
    /* The timing model treats /s/ plus a voiceless stop as one
       onset, including the liquid in words such as nuestro. */
    int start = onset_pair(c[k - 2].ph, c[k - 1].ph) ? k - 2 : k - 1;
    if (start > 0 && c[start - 1].ph == 's' &&
        (c[start].ph == 'p' || c[start].ph == 't' || c[start].ph == 'k'))
        start--;
    return start;
}

/* vowels into nuclei */
static int find_groups(wbuf *w, grp *g)
{
    int ng = 0, i = 0;

    while (i < w->n) {
        int run0, run1;

        if (w->s[i].kind == K_C) {
            i++;
            continue;
        }
        run0 = i;
        run1 = i + 1;
        while (run1 < w->n && w->s[run1].kind != K_C && !w->s[run1].hbar)
            run1++;
        for (int k = run0; k < run1 && ng < MAXSYL; ) {
            grp *x = &g[ng];
            int j;

            x->pre = x->post = -1;
            x->first = k;
            if (w->s[k].kind == K_Y) {          /* alone (after a h, say): a vowel */
                w->s[k].ph = 'i';
                w->s[k].kind = K_W;
            }
            if (w->s[k].kind == K_W && k + 1 < run1 && w->s[k + 1].kind != K_Y) {
                x->pre = k;
                w->s[k].ph = w->s[k].ph == 'i' ? 'y' : 'w';
                k++;
            }
            x->nuc = k;
            j = k + 1;
            if (j < run1 && w->s[j].kind == K_Y) {
                x->post = j;
                j++;
            } else if (j < run1 && w->s[j].kind == K_W && w->s[k].kind != K_A &&
                       (j + 1 >= run1 || w->s[j + 1].kind == K_W || w->s[j + 1].kind == K_Y)) {
                w->s[j].ph = w->s[j].ph == 'i' ? 'y' : 'w';
                x->post = j;
                j++;
            }
            x->last = j - 1;
            k = j;
            ng++;
        }
        i = run1;
    }
    return ng;
}

static int stress_of(const wbuf *w, const grp *g, int ng, const uint8_t *s, size_t n, bool *two, int *second)
{
    int accent = -1;
    uint8_t last = 0;

    *two = false;
    *second = -1;
    for (int k = 0; k < ng; k++)
        for (int j = g[k].first; j <= g[k].last; j++)
            if (w->s[j].acc && accent < 0)
                accent = k;
    (void)w;
    /* the last letter that is not a silent h */
    for (size_t j = n; j > 0; j--)
        if (at(s, n, (long)j - 1) != 'h') {
            last = at(s, n, (long)j - 1);
            break;
        }
    if (n > 8 && ng >= 4 && memcmp(s + n - 5, "mente", 5) == 0) {
        /* an adverb in -mente has the stress of its adjective and the suffix's own */
        int bg = ng - 2, st = -1;
        uint8_t bl = at(s, n, (long)n - 6);

        for (int k = 0; k < bg; k++)
            for (int j = g[k].first; j <= g[k].last; j++)
                if (w->s[j].acc && st < 0)
                    st = k;
        if (st < 0) {
            bool open_end = bl == 'a' || bl == 'e' || bl == 'i' || bl == 'o' || bl == 'u' || bl == 'n' || bl == 's';
            st = bg == 1 ? 0 : (open_end ? bg - 2 : bg - 1);
        }
        *two = true;
        *second = ng - 2;
        return st;
    }
    if (accent >= 0)
        return accent;
    if (ng == 1)
        return 0;
    if (last == 'a' || last == 'e' || last == 'i' || last == 'o' || last == 'u')
        return ng - 2;
    if (last == 'y')            /* after a consonant y acts as vowel i; after a vowel it is consonantal */
        return ES_CONV(ES_CV_D2) && n >= 2 && !is_vowel_letter(s[n - 2]) ? ng - 2 : ng - 1;
    if (last == 'n' || last == 's') {   /* a final n or s ends the word as a vowel does, but not after another consonant */
        size_t j = n - 1;

        while (j > 0 && at(s, n, (long)j - 1) == 'h')
            j--;
        return j >= 1 && is_vowel_letter(s[j - 1]) ? ng - 2 : ng - 1;
    }
    return ng - 1;
}

/* A word's segments and groups, on the scratch stack (base/scratch.h) */
typedef struct word_tmp {
    wbuf w;
    grp  g[MAXSYL];
} word_tmp;

static int word_pron_with(es_dialect dia, const uint8_t *s, size_t n, clarus_buf *out, word_tmp *tm)
{
    wbuf *w = &tm->w;
    grp *g = tm->g;
    int ng, st, second;
    bool two;
    int prev_end = 0;

    letters_to_segs(dia, s, n, w);
    ng = find_groups(w, g);
    if (ng == 0)
        return CLARUS_E_DATA;
    for (int k = 0; k < ng; k++) {
        int next_first = k + 1 < ng ? g[k + 1].first : w->n;
        int nc = next_first - g[k].last - 1;

        g[k].onset = prev_end;
        if (k + 1 < ng) {
            int coda = coda_count(&w->s[g[k].last + 1], nc);

            g[k].coda_end = g[k].last + 1 + coda;
            prev_end = g[k].coda_end;
        } else {
            g[k].coda_end = w->n;
        }
    }
    st = stress_of(w, g, ng, s, n, &two, &second);
    for (int k = 0; k < ng; k++) {
        char d[3] = { '.', (char)(k == st || (two && k == second) ? '1' : '0'), 0 };

        if (clarus_buf_append(out, d, 2) != 0)
            return CLARUS_E_NOMEM;
        for (int j = g[k].onset; j < g[k].coda_end; j++)
            if (clarus_buf_putc(out, w->s[j].ph) != 0)
                return CLARUS_E_NOMEM;
    }
    return 0;
}

int es_word_pron(es_dialect dia, const uint8_t *s, size_t n, clarus_buf *out)
{
    size_t mark = clarus_scratch_mark();
    word_tmp *tm = CLARUS_SCRATCH_NEW(word_tmp, 1);
    int rc = tm != NULL ? word_pron_with(dia, s, n, out, tm) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* ---- the hook --------------------------------------------------------------------------------- */

static int set_from_text(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *s, size_t n)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_pron p;
    int rc = clarus_pron_parse_as(L, CLARUS_PRON_REPORT, s, n, &p, clarus_front_arena(fe));

    if (rc < 0)
        return rc;
    if (rc == 0)
        return CLARUS_E_INTERNAL;
    return clarus_front_set_pron(fe, u, word, &p);
}

int es_words_ready(const clarus_langdata *d)
{
    return d == NULL ? CLARUS_E_ARG : 0;
}

/* Completes an annotation that left boundaries or stress unwritten: the phones it wrote are kept and
   syllabified here by the rules of the language. Its segments and groups are tm, on the scratch stack. */
static int given_with(clarus_front *fe, clarus_stretch *u, uint32_t word, const clarus_pron *given,
                      word_tmp *tm)
{
    const clarus_langdata *L = clarus_front_data(fe);
    wbuf *w = &tm->w;
    grp *g = tm->g;
    int ng, st = -1, prev_end = 0, rc;
    clarus_buf t = CLARUS_BUF_INIT;

    memset(w, 0, sizeof *w);
    for (uint16_t k = 0; k < given->nsyl; k++)
        for (uint16_t j = 0; j < given->syl[k].nphone && w->n < MAXSEG; j++) {
            uint16_t id = given->phone[given->syl[k].phone0 + j];
            uint8_t c = id < L->inv.nphoneme ? (uint8_t)L->inv.phoneme[id].sym[0] : '?';
            int kind = K_C;

            if (c == 'a' || c == 'e' || c == 'o')
                kind = K_S;
            else if (c == 'i' || c == 'u')
                kind = K_S;      /* written as a nucleus: a nucleus */
            w->s[w->n].ph = c;
            w->s[w->n].kind = (uint8_t)kind;
            w->n++;
        }
    ng = find_groups(w, g);
    if (ng == 0)
        return 0;
    for (int k = 0; k < ng; k++) {
        int next_first = k + 1 < ng ? g[k + 1].first : w->n;
        int nc = next_first - g[k].last - 1;

        g[k].onset = prev_end;
        if (k + 1 < ng) {
            g[k].coda_end = g[k].last + 1 + coda_count(&w->s[g[k].last + 1], nc);
            prev_end = g[k].coda_end;
        } else {
            g[k].coda_end = w->n;
        }
    }
    if (given->marked) {
        for (int k = 0; k < ng && st < 0; k++) {
            int idx = g[k].nuc;
            int pos = 0;

            for (uint16_t sy = 0, c = 0; sy < given->nsyl; sy++)
                for (uint16_t j = 0; j < given->syl[sy].nphone; j++, c++)
                    if (c == idx)
                        pos = given->mark != NULL ? given->mark[given->syl[sy].phone0 + j] : CLARUS_PRON_UNMARKED;
            if (pos == 1)
                st = k;
        }
    }
    if (st < 0)
        st = ng == 1 ? 0 : ng - 2;
    for (int k = 0; k < ng; k++) {
        char d[3] = { '.', (char)(k == st ? '1' : '0'), 0 };

        clarus_buf_append(&t, d, 2);
        for (int j = g[k].onset; j < g[k].coda_end; j++)
            clarus_buf_putc(&t, w->s[j].ph);
    }
    rc = t.len > 0 ? set_from_text(fe, u, word, t.p, t.len) : 0;
    clarus_buf_free(&t);
    return rc;
}

int es_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;

    if (given != NULL) {
        size_t mark = clarus_scratch_mark();
        word_tmp *tm = CLARUS_SCRATCH_NEW(word_tmp, 1);

        rc = tm != NULL ? given_with(fe, u, word, given, tm) : CLARUS_E_NOMEM;
        clarus_scratch_release(mark);
        return rc;
    }
    rc = es_word_pron(es_dialect_of(L), letters, n, &b);
    if (rc == 0 && b.len > 0)
        rc = set_from_text(fe, u, word, b.p, b.len);
    else if (rc == CLARUS_E_DATA)
        rc = 0;                         /* a word nothing can read is left with no phones */
    clarus_buf_free(&b);
    return rc;
}
