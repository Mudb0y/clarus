/*
 * lang/fr/src/class.c -- French word-class assignment (clarus_word.wclass) for prosody and pitch.
 *
 * Assigns an FL_WC_* class to each word from closed-class tables (text-kind.tsv, text-func.tsv;
 * Riegel, Pellat, and Rioul 2016) and open-class lexical categories (table/lex from Wikidata
 * lexemes, CC0 1.0):
 *   1. Cardinal number words >= 2 (table/num) are FL_WC_NUM.
 *   2. Non-initial capitalized words are proper nouns (FL_WC_NOUN when FL_C_CAP is enabled).
 *   3. Out-of-vocabulary words fall back to suffix rules (-ment -> ADV, -er/-ir -> VERB, -é* -> PART).
 *   4. Ambiguous infinitives/nouns select VERB (FL_C_INF); ambiguous participles/nouns select PART (FL_C_PART).
 *   5. Unambiguous prepositions select PREP.
 *   6. Ambiguous noun/adj vs. adverb select ADV (FL_C_ADV).
 *   7. Otherwise prefer NOUN/ADJ, then VERB, then ADV.
 * Forms of être/avoir that are only past participles (été, eu) map to FL_WC_PART.
 * Returns CLARUS_WC_NONE when table/lex is absent.
 */
#include <string.h>

#include "fr.h"
#include "lang/langdata.h"
#include "pack/schema.h"

/* the readings of text-lex.tsv, as bits */
enum { R_N = 1, R_V = 2, R_W = 4, R_I = 8, R_P = 16, R_A = 32, R_R = 64, R_M = 128 };
enum { R_VERB = R_V | R_W | R_I | R_P };

static const clarus_pk_table *table(const clarus_langdata *d, const char *section, size_t *size)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, section) : NULL;

    if (e == NULL || e->size < sizeof(clarus_pk_table))
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
}

/* The second cell of the row of w in a table, or NULL. */
static const uint8_t *cell1(const clarus_langdata *d, const char *section, const uint8_t *w, size_t n, size_t *len)
{
    size_t size = 0;
    const clarus_pk_table *t = table(d, section, &size);
    int row;

    if (t == NULL || n == 0 || (row = clarus_pk_table_find(t, size, w, n)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

static bool is(const uint8_t *c, size_t n, const char *s)
{
    return c != NULL && n == strlen(s) && memcmp(c, s, n) == 0;
}

/* The closed kind of w, or 0: text-kind.tsv first, then the class of text-func.tsv. */
static uint8_t closed_kind(const clarus_langdata *d, const uint8_t *w, size_t n)
{
    static const struct { const char *name; uint8_t kind; } KIND[] = {
        { "de", FL_WC_DE }, { "de-art", FL_WC_DE_ART }, { "a", FL_WC_A }, { "a-art", FL_WC_A_ART },
        { "art", FL_WC_ART }, { "det", FL_WC_DET }, { "pron", FL_WC_PRON }, { "prep", FL_WC_PREP },
        { "conj", FL_WC_CONJ }, { "neg", FL_WC_NEG },
    };
    static const struct { const char *name; uint8_t kind; } FUNC[] = {
        { "art", FL_WC_ART }, { "poss", FL_WC_DET }, { "dem", FL_WC_DET }, { "pron-subj", FL_WC_PRON },
        { "pron-obj", FL_WC_PRON }, { "pron-rel", FL_WC_PRON }, { "prep", FL_WC_PREP },
        { "prep-long", FL_WC_PREP }, { "conj", FL_WC_CONJ }, { "conj-lia", FL_WC_CONJ }, { "aux", FL_WC_AUX },
        { "neg", FL_WC_NEG }, { "wh", FL_WC_FUNC },
    };
    size_t len = 0;
    const uint8_t *c = cell1(d, "table/kind", w, n, &len);
    char cls[16];

    if (c != NULL) {
        for (size_t i = 0; i < sizeof KIND / sizeof KIND[0]; i++)
            if (is(c, len, KIND[i].name))
                return KIND[i].kind;
        return FL_WC_FUNC;
    }
    if (fl_func_info(d, w, n, cls) == 0)
        return 0;
    for (size_t i = 0; i < sizeof FUNC / sizeof FUNC[0]; i++)
        if (strcmp(cls, FUNC[i].name) == 0)
            return FUNC[i].kind;
    return 0;                       /* adj-pre, adv-lia, num, semiaux: read as any other word */
}

/* A cardinal word from two upward: a word of table/num whose key is a number of 2 or more (a
   plural s after one of 20 or more, quatre-vingts). */
static bool numeral(const clarus_langdata *d, const uint8_t *w, size_t n)
{
    size_t size = 0, kl = 0, vl = 0;
    const clarus_pk_table *t = table(d, "table/num", &size);

    if (t == NULL)
        return false;
    for (uint32_t r = 0; r < t->nrow; r++) {
        const uint8_t *k = clarus_pk_table_cell(t, size, r, 0, &kl);
        const uint8_t *v = clarus_pk_table_cell(t, size, r, 1, &vl);
        long key = 0;
        size_t i;

        if (k == NULL || v == NULL || kl == 0 || kl > 10)
            continue;
        for (i = 0; i < kl && k[i] >= '0' && k[i] <= '9'; i++)
            key = key * 10 + (k[i] - '0');
        if (i != kl || key < 2)
            continue;
        if ((vl == n && memcmp(v, w, n) == 0) || (key >= 20 && vl + 1 == n && memcmp(v, w, vl) == 0 && w[vl] == 's'))
            return true;
    }
    return false;
}

static unsigned readings(const clarus_langdata *d, const uint8_t *w, size_t n, bool *known)
{
    size_t len = 0;
    const uint8_t *c = cell1(d, "table/lex", w, n, &len);
    unsigned r = 0;

    *known = c != NULL;
    for (size_t i = 0; c != NULL && i < len; i++)
        switch (c[i]) {
        case 'n': r |= R_N; break;
        case 'v': r |= R_V; break;
        case 'w': r |= R_W; break;
        case 'i': r |= R_I; break;
        case 'p': r |= R_P; break;
        case 'a': r |= R_A; break;
        case 'r': r |= R_R; break;
        case 'm': r |= R_M; break;
        default: break;
        }
    return r;
}

static bool ends(const uint8_t *w, size_t n, const char *s)
{
    size_t k = strlen(s);

    return n >= k && memcmp(w + n - k, s, k) == 0;
}

/* Fallback POS by suffix for words absent from table/lex (cp1252: 0xE9 = é). */
static uint8_t by_ending(const uint8_t *w, size_t n)
{
    if (ends(w, n, "ment"))
        return FL_WC_ADV;
    if (ends(w, n, "er") || ends(w, n, "ir"))
        return FL_WC_VERB;
    if (ends(w, n, "\xE9") || ends(w, n, "\xE9s") || ends(w, n, "\xE9" "e") || ends(w, n, "\xE9" "es"))
        return FL_WC_PART;
    return FL_WC_NOUN;
}

/* The reading of an open-class word w[0..n); first: it is its stretch's first word. */
static uint8_t open_reading(const clarus_langdata *d, const uint8_t *w, size_t n, bool cap, bool first)
{
    bool known;
    unsigned r;

    if (numeral(d, w, n))
        return FL_WC_NUM;
    if (cap && !first && FL_CONV(FL_C_CAP))
        return FL_WC_NOUN;
    r = readings(d, w, n, &known);
    if (!known)
        return by_ending(w, n);
    if ((r & R_I) != 0 && ((r & R_N) == 0 || FL_CONV(FL_C_INF)))
        return FL_WC_VERB;
    if ((r & R_P) != 0 && ((r & R_N) == 0 || FL_CONV(FL_C_PART)))
        return FL_WC_PART;
    if (r == R_R)
        return FL_WC_PREP;
    if ((r & R_M) != 0 && (r & ~(unsigned)R_M) == 0)
        return FL_WC_NUM;
    if ((r & R_N) != 0 && (r & R_A) != 0)
        return FL_CONV(FL_C_ADV) ? FL_WC_ADV : FL_WC_NOUN;
    if ((r & R_N) != 0)
        return FL_WC_NOUN;
    if ((r & R_VERB) != 0)
        return (r & (R_V | R_W)) == 0 && (r & R_P) != 0 ? FL_WC_PART : FL_WC_VERB;
    if ((r & R_A) != 0)
        return FL_WC_ADV;
    return FL_WC_NOUN;
}

int fl_word_classes(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t size = 0;

    if (table(d, "table/lex", &size) == NULL)
        return 0;
    for (uint32_t w = 0; w < u->nword; w++) {
        const uint8_t *s = NULL, *m;
        size_t n = 0, mn;
        bool cap = false;
        uint8_t k;

        if (clarus_front_word_text(fe, w, &s, &n, &cap) != 0 || n == 0) {
            u->word[w].wclass = FL_WC_NOUN;         /* a word given by its sounds alone */
            continue;
        }
        m = s;                                      /* the main part, after an elided clitic */
        for (size_t i = 0; i < n; i++)
            if (s[i] == '\'' && i + 1 < n)
                m = s + i + 1;
        mn = n - (size_t)(m - s);
        while (mn > 0 && m[mn - 1] == '-')
            mn--;
        k = mn == 0 ? 0 : closed_kind(d, m, mn);
        if (k == 0 && mn > 0 && m[mn - 1] == '\'')
            k = FL_WC_FUNC;                         /* an elided form no table names */
        if (k == FL_WC_AUX) {
            bool known = false;
            unsigned r = readings(d, m, mn, &known);

            if ((r & R_P) != 0 && (r & (R_V | R_W | R_I)) == 0)
                k = FL_WC_PART;                     /* ete, eu: the participles of etre and avoir */
        } else if (k == 0) {
            k = mn == 0 ? FL_WC_NOUN : open_reading(d, m, mn, cap, w == 0);
        }
        u->word[w].wclass = k;
    }
    return 0;
}
