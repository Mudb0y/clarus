/*
 * lang/en/src/word.c -- English word pronunciation lookup, morphology, and LTS fallback (en.h).
 *
 * Resolution order:
 *  1. user and pack root dictionaries (`clarus_front_root`);
 *  2. lexicon (lang/enus/data/lexicon.tsv / lang/engb/data/lexicon.tsv): first primary-stressed
 *     entry, function-word reduction at weak/reduced accent levels, or homograph disambiguation;
 *  3. inflected/derived lexicon stem (-s, -'s, -s', -ed, -ing, common derivational suffixes with
 *     orthographic e-drop, consonant doubling, y -> i);
 *  4. prefixed lexicon stem (un-, re-, dis-, ... with secondary stress);
 *  5. two-word closed compound split from lexicon entries (second stress demoted to secondary);
 *  6. letter-to-sound decision trees (`lts.tsv`), falling back to `nucleus` vowel assignment or
 *     letter-by-letter spelling so every word receives at least one syllable.
 * Syllabification and dialect rules are then applied in word_rules.c.
 */
#include <string.h>

#include "text/lex.h"
#include "word.h"
#include "phrase.h"

enum { KEY_MAX = 64 };

/* ---- the lexicon ------------------------------------------------------------------------------ */

/* The word's reading from the lexicon into *w: 1, 0 if it has none, or an error. The reading is the
   first that has a primary stress, the first of all if none has one: the open lexicon lists the
   reduced reading of some function words first, and a word said alone, or with an accent, is said
   in its full form, its strong form (roach-2009 ch. 12: the weak form is the unstressed one). */
static int full_reading(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off, en_wp *w);

static int lex_word(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off, en_wp *w)
{
    return full_reading(L, k, n, off, w);
}

/* ---- building words of parts ------------------------------------------------------------------- */

static bool app(en_wp *w, const char *ph, const uint8_t *st, bool part)
{
    size_t k = strlen(ph);

    if (w->n + (int)k > EN_W_MAX) return false;
    for (size_t i = 0; i < k; i++) {
        w->ph[w->n] = (uint8_t)ph[i];
        w->st[w->n] = en_is_nucleus((uint8_t)ph[i]) ? (st != NULL ? st[i] : 0) : EN_W_CONS;
        w->syl[w->n] = 0;
        w->part[w->n] = (uint8_t)(part && i == 0);
        w->join[w->n] = 0;
        w->n++;
    }
    return true;
}

/* Append phoneme string `s` containing optional inline stress digits '0'..'2' and '.' part marks. */
static bool app_marked(en_wp *w, const char *s, bool part, bool promote2)
{
    int d = 0;
    bool next_part = part, had_digit = false;
    uint8_t prev_nuc = 0;

    for (const char *p = s; *p != 0; p++) {
        uint8_t c = (uint8_t)*p;

        if (c == '.') {
            next_part = true;
            prev_nuc = 0;
            continue;
        }
        if (c >= '0' && c <= '2') {
            d = c - '0';
            had_digit = true;
            continue;
        }
        if (w->n >= EN_W_MAX) return false;
        w->ph[w->n] = c;
        w->syl[w->n] = 0;
        w->part[w->n] = (uint8_t)next_part;
        w->join[w->n] = 0;
        if (en_is_nucleus(c)) {
            if (!had_digit && c == 'x' && prev_nuc != 0 && strchr("IEUYW", prev_nuc) != NULL)
                w->join[w->n] = 1;
            if (promote2 && d == 2) d = 1;
            w->st[w->n] = (uint8_t)d;
            d = 0;
            had_digit = false;
            prev_nuc = c;
        } else {
            w->st[w->n] = EN_W_CONS;
            prev_nuc = 0;
        }
        next_part = false;
        w->n++;
    }
    return true;
}

static bool app_wp(en_wp *w, const en_wp *x, bool part, bool demote)
{
    if (w->n + x->n > EN_W_MAX) return false;
    for (int i = 0; i < x->n; i++) {
        uint8_t st = x->st[i];
        if (demote && st == 1) st = 2;
        else if (demote && st == 2) st = 0;
        w->ph[w->n] = x->ph[i];
        w->st[w->n] = st;
        w->syl[w->n] = 0;
        w->part[w->n] = (uint8_t)(i == 0 ? part : x->part[i]);
        w->join[w->n] = x->join[i];
        w->n++;
    }
    return true;
}

static int wp_nsyl(const en_wp *w)
{
    int n = 0;

    for (int i = 0; i < w->n; i++)
        if (en_is_nucleus(w->ph[i]) && !w->join[i]) n++;
    return n;
}

static bool wp_first_primary(const en_wp *w)
{
    for (int i = 0; i < w->n; i++)
        if (en_is_nucleus(w->ph[i]))
            return w->st[i] == 1;
    return false;
}

static uint8_t last_ph(const en_wp *w) { return w->n > 0 ? w->ph[w->n - 1] : 0; }

/* Demote primary stress before a stressed suffix. If `imm_stress` is true (the suffix begins
   directly with primary stress, like -ation), an immediately pre-tonic primary after an earlier
   stressed syllable reduces to 0 to avoid stress clash (underrepresent+ation -> ...2rE.0prX.0zEn.1te). */
static void demote_primary_for(en_wp *w, bool imm_stress)
{
    int last_nuc = -1, prim = -1;
    bool earlier_st = false;

    for (int i = 0; i < w->n; i++)
        if (en_is_nucleus(w->ph[i]) && !w->join[i]) {
            if (w->st[i] == 1 && prim < 0) prim = i;
            else if (prim < 0 && w->st[i] == 2) earlier_st = true;
            last_nuc = i;
        }
    for (int i = 0; i < w->n; i++) {
        if (w->st[i] == 1)
            w->st[i] = (imm_stress && i == last_nuc && earlier_st) ? 0 : 2;
        else if (prim >= 0 && i > prim && w->st[i] == 2)
            w->st[i] = 0;
    }
}

static void demote_primary(en_wp *w) { demote_primary_for(w, false); }

/* Shift primary stress onto the final syllable of stem `w` (for pre-stressed suffixes like -ic,
   -ity, -ian, -tion, -sion, or heavy-penult -al/-ous). Un-reduces a promoted schwa/kit vowel from
   the stem spelling and resolves adjacent pre-tonic stress clash (1 before 1 -> 0). */
static void shift_stress_pre(en_wp *w, en_dialect dia, const uint8_t *stem, size_t sn, bool heavy_only)
{
    int last = -1, prev = -1;

    for (int i = 0; i < w->n; i++)
        if (en_is_nucleus(w->ph[i]) && !w->join[i]) {
            prev = last;
            last = i;
        }
    if (last < 0) return;
    if (heavy_only && w->n - 1 - last < 2) return;
    if (w->st[last] == 1) return;
    for (int i = 0; i < last; i++) {
        if (w->st[i] == 1)
            w->st[i] = (i == prev) ? 0 : 2;
        else if (w->st[i] == 2 && i == prev)
            w->st[i] = 0;
    }
    w->st[last] = 1;
    if (w->ph[last] == 'x' || w->ph[last] == 'X' || w->ph[last] == 'R') {
        size_t lim = sn;
        uint8_t vl = 0;

        if (lim >= 2 && stem[lim - 1] == 'e') {
            for (size_t i = 0; i + 1 < lim; i++)
                if (strchr("aeiouy", stem[i]) != NULL) { lim--; break; }
        }
        if (w->ph[last] == 'R') {
            while (lim > 0 && stem[lim - 1] != 'r') lim--;
            if (lim > 0) lim--;
        }
        for (size_t i = lim; i > 0; i--)
            if (strchr("aeiouy", stem[i - 1]) != NULL) { vl = stem[i - 1]; break; }
        if (w->ph[last] == 'R') {
            if ((vl == 'a' || vl == 'e' || vl == 'o') && w->n < EN_W_MAX) {
                w->ph[last] = (vl == 'o') ? 'c' : 'E';
                memmove(w->ph + last + 2, w->ph + last + 1, (size_t)(w->n - last - 1));
                memmove(w->st + last + 2, w->st + last + 1, (size_t)(w->n - last - 1));
                memmove(w->syl + last + 2, w->syl + last + 1, (size_t)(w->n - last - 1));
                memmove(w->part + last + 2, w->part + last + 1, (size_t)(w->n - last - 1));
                memmove(w->join + last + 2, w->join + last + 1, (size_t)(w->n - last - 1));
                w->ph[last + 1] = 'r';
                w->st[last + 1] = EN_W_CONS;
                w->syl[last + 1] = 0;
                w->part[last + 1] = 0;
                w->join[last + 1] = 0;
                w->n++;
            }
        } else {
            switch (vl) {
            case 'a': w->ph[last] = 'A'; break;
            case 'e': w->ph[last] = 'E'; break;
            case 'i': case 'y': w->ph[last] = 'I'; break;
            case 'o': w->ph[last] = (dia == EN_GB) ? '@' : 'a'; break;
            case 'u': w->ph[last] = 'H'; break;
            default: w->ph[last] = (w->ph[last] == 'X') ? 'I' : 'H'; break;
            }
        }
    }
}

static int cmp_key(const uint8_t *k, size_t m, const char *w)
{
    size_t n = strlen(w), l = m < n ? m : n;
    int c = memcmp(k, w, l);

    return c != 0 ? c : (m > n) - (m < n);
}

/* Binary-search sorted ASCII string table `tbl` of length `n` for `k[0..m)`. */
static int find_sorted(const uint8_t *k, size_t m, const char *const *tbl, size_t n)
{
    size_t lo = 0, hi = n;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = cmp_key(k, m, tbl[mid]);

        if (c == 0) return (int)mid;
        if (c < 0) hi = mid;
        else lo = mid + 1;
    }
    return -1;
}

/* Suffix -s / -'s: Xz after sibilants, s after voiceless stops/fricatives, z otherwise. */
static bool add_s(en_wp *w, bool possessive)
{
    uint8_t c = last_ph(w);

    (void)possessive;
    if (c != 0 && strchr("szSZCJ", c) != NULL)
        return app(w, "Xz", NULL, false);
    if (c != 0 && strchr("ptkfT", c) != NULL) return app(w, "s", NULL, false);
    return app(w, "z", NULL, false);
}

/* The regular past: Xd after t or d, t after another voiceless consonant, d after a voiced sound. */
static bool add_ed(en_wp *w)
{
    uint8_t c = last_ph(w);

    if (c == 't' || c == 'd') return app(w, "Xd", NULL, false);
    if (c != 0 && strchr("pkfTsSC", c) != NULL) return app(w, "t", NULL, false);
    return app(w, "d", NULL, false);
}

/* Clitic -'d: Xd after t or d, xd after another voiceless consonant, d after a vowel or voiced sound. */
static bool add_apos_d(en_wp *w)
{
    uint8_t c = last_ph(w);

    if (c == 't' || c == 'd') return app(w, "Xd", NULL, false);
    if (c != 0 && strchr("pkfTsSC", c) != NULL) return app(w, "xd", NULL, false);
    return app(w, "d", NULL, false);
}

/* Clitic -'ve / -'m: reduced vowel before coda after a consonant, bare coda after a vowel. */
static bool add_apos_clitic(en_wp *w, const char *vform, const char *cform)
{
    uint8_t c = last_ph(w);

    return app(w, (c != 0 && en_is_nucleus(c)) ? vform : cform, NULL, false);
}

enum {
    END_STRESS_KEEP  = 0,  /* stress-neutral */
    END_STRESS_DEMOTE = 1, /* suffix carries primary stress; demote stem primary */
    END_STRESS_PRE   = 2,  /* shift primary stress onto final stem syllable */
    END_STRESS_HEAVY = 3,  /* shift primary onto final stem syllable only if closed by 2+ cons */
};

typedef struct ending {
    const char *spelt;     /* suffix letters                                                   */
    const char *sound;     /* inline-stressed phonemes for kind 0 (US, and GB if gb == NULL)   */
    const char *gb;        /* optional GB override (NULL = same as sound)                      */
    uint8_t     kind;      /* 0 plain, 1 -s, 2 -'s, 3 -ed, 4 s', 5 -'d, 6 've, 7 'm, 8 'll     */
    uint8_t     min_stem;  /* minimum stem length before suffix                                */
    uint8_t     stress_op; /* END_STRESS_*                                                     */
    bool        part;      /* true where sound starts a new syllabic morpheme boundary         */
} ending;

/* Productive English suffixes (Quirk et al. 1985 appendix I; Roach 2009 ch. 11).
   Indices 0..7 are apostrophe clitics shared with by_rules(). Longest first where one ends
   another, except `-ly` precedes `-ally` which precedes `-ically` so -al and -ic stems match first. */
static const ending endings[] = {
    /* 0..7: apostrophe clitics (order relied upon by by_rules) */
    { "'s",       "",             NULL,            2, 1, END_STRESS_KEEP,   false },
    { "'d",       "",             NULL,            5, 1, END_STRESS_KEEP,   false },
    { "'ll",      "",             NULL,            8, 1, END_STRESS_KEEP,   false },
    { "'ve",      "",             NULL,            6, 1, END_STRESS_KEEP,   false },
    { "'re",      "0R",           NULL,            0, 1, END_STRESS_KEEP,   false },
    { "'m",       "",             NULL,            7, 1, END_STRESS_KEEP,   false },
    { "'",        "",             NULL,            4, 2, END_STRESS_KEEP,   false },
    { "s'",       "",             NULL,            1, 2, END_STRESS_KEEP,   false },
    { "in'",      "0Xn",          NULL,            0, 2, END_STRESS_KEEP,   false },
    /* multi-syllable stress-carrying suffixes */
    { "ification",  "0X0fX1ke0SXn", NULL,          0, 3, END_STRESS_DEMOTE, false },
    { "ologically", "0x1la0JX0kli", "0x1l@0JX0kli", 0, 3, END_STRESS_DEMOTE, false },
    { "ological",   "0x1la0JX0kxl", "0x1l@0JX0kxl", 0, 3, END_STRESS_DEMOTE, false },
    { "ographic",   "0x1grA0fXk",   NULL,          0, 3, END_STRESS_DEMOTE, false },
    { "ographer",   "1a0grx0fR",    "1@0grx0fR",   0, 3, END_STRESS_DEMOTE, false },
    { "ography",    "1a0grx0fi",    "1@0grx0fi",   0, 3, END_STRESS_DEMOTE, false },
    { "ization",    "0X1ze0SXn",    NULL,          0, 3, END_STRESS_DEMOTE, false },
    { "ability",    "0x1bI0lX0ti",  NULL,          0, 3, END_STRESS_DEMOTE, false },
    { "ibility",    "0X1bI0lX0ti",  NULL,          0, 3, END_STRESS_DEMOTE, false },
    { "ologist",    "1a0lx0JXst",   "1@0lx0JXst",  0, 3, END_STRESS_DEMOTE, false },
    { "ology",      "1a0lx0Ji",     "1@0lx0Ji",    0, 3, END_STRESS_DEMOTE, false },
    { "ometry",     "1a0mx0tri",    "1@0mx0tri",   0, 3, END_STRESS_DEMOTE, false },
    { "ometer",     "1a0mX0tR",     "1@0mX0tR",    0, 3, END_STRESS_DEMOTE, false },
    /* compound-like and productive stress-neutral suffixes */
    { "worthiness", "2wR0Di.0nXs",  NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "lessness",   "0lXs.0nXs",    NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "fulness",    "0fxl.0nXs",    NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "lessly",     "0lXs.0li",     NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "worthy",     "2wR0Di",       NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "nesses",     "0nX0sXz",      NULL,          0, 2, END_STRESS_KEEP,   true  },
    { "ments",      "0mXnts",       NULL,          0, 2, END_STRESS_KEEP,   true  },
    { "wards",      "0wRdz",        NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "ships",      "0SXps",        NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "hoods",      "2hUdz",        NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "proof",      "2pruf",        NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "based",      "2best",        NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "fully",      "0fx0li",       NULL,          0, 2, END_STRESS_KEEP,   true  },
    { "ness",       "0nXs",         NULL,          0, 2, END_STRESS_KEEP,   true  },
    { "ment",       "0mXnt",        NULL,          0, 2, END_STRESS_KEEP,   true  },
    { "ward",       "0wRd",         NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "ship",       "0SXp",         NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "hood",       "2hUd",         NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "free",       "2fri",         NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "like",       "2lYk",         NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "wise",       "2wYz",         NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "doms",       "0dxmz",        NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "dom",        "0dxm",         NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "ize",        "2Yz",          NULL,          0, 3, END_STRESS_KEEP,   false },
    { "ify",        "0X2fY",        NULL,          0, 3, END_STRESS_KEEP,   false },
    { "ist",        "0Xst",         NULL,          0, 3, END_STRESS_KEEP,   false },
    { "ism",        "2I0zxm",       NULL,          0, 3, END_STRESS_KEEP,   true  },
    { "ably",       "0x0bli",       NULL,          0, 2, END_STRESS_KEEP,   false },
    { "ibly",       "0X0bli",       NULL,          0, 2, END_STRESS_KEEP,   false },
    { "ful",        "0fxl",         NULL,          0, 2, END_STRESS_KEEP,   true  },
    { "less",       "0lXs",         NULL,          0, 2, END_STRESS_KEEP,   true  },
    { "ings",       "0IGz",         NULL,          0, 2, END_STRESS_KEEP,   false },
    { "ing",        "0IG",          NULL,          0, 2, END_STRESS_KEEP,   false },
    { "ers",        "0Rz",          NULL,          0, 2, END_STRESS_KEEP,   false },
    { "er",         "0R",           NULL,          0, 2, END_STRESS_KEEP,   false },
    { "est",        "0Xst",         NULL,          0, 2, END_STRESS_KEEP,   false },
    { "ally",       "0li",          NULL,          0, 3, END_STRESS_KEEP,   false },
    { "ically",     "0X0kli",       NULL,          0, 3, END_STRESS_PRE,    false },
    { "ly",         "0li",          NULL,          0, 2, END_STRESS_KEEP,   true  },
    { "ish",        "0XS",          NULL,          0, 2, END_STRESS_KEEP,   false },
    { "able",       "0x0bxl",       NULL,          0, 2, END_STRESS_KEEP,   false },
    { "ible",       "0X0bxl",       NULL,          0, 2, END_STRESS_KEEP,   false },
    /* stress-shifting neoclassical & Latinate suffixes */
    { "grapher",    "0grx0fR",      NULL,          0, 3, END_STRESS_PRE,    false },
    { "graphy",     "0grx0fi",      NULL,          0, 3, END_STRESS_PRE,    false },
    { "logist",     "0lx0JXst",     NULL,          0, 3, END_STRESS_PRE,    false },
    { "logy",       "0lx0Ji",       NULL,          0, 3, END_STRESS_PRE,    false },
    { "metry",      "0mx0tri",      NULL,          0, 3, END_STRESS_PRE,    false },
    { "meter",      "0mX0tR",       NULL,          0, 3, END_STRESS_PRE,    false },
    { "ical",       "0X0kxl",       NULL,          0, 3, END_STRESS_PRE,    false },
    { "ation",      "1e0SXn",       NULL,          0, 3, END_STRESS_DEMOTE, false },
    { "tion",       "0SXn",         NULL,          0, 3, END_STRESS_PRE,    false },
    { "sion",       "0ZXn",         NULL,          0, 3, END_STRESS_PRE,    false },
    { "ious",       "0i0xs",        NULL,          0, 3, END_STRESS_PRE,    false },
    { "ity",        "0X0ti",        NULL,          0, 3, END_STRESS_PRE,    false },
    { "ian",        "0i0Xn",        NULL,          0, 3, END_STRESS_PRE,    false },
    { "ial",        "0i0xl",        NULL,          0, 3, END_STRESS_PRE,    false },
    { "ous",        "0xs",          NULL,          0, 3, END_STRESS_HEAVY,  false },
    { "ic",         "0Xk",          NULL,          0, 3, END_STRESS_PRE,    false },
    { "al",         "0xl",          NULL,          0, 3, END_STRESS_HEAVY,  false },
    /* core inflections */
    { "ed",         "",             NULL,          3, 2, END_STRESS_KEEP,   false },
    { "es",         "",             NULL,          1, 2, END_STRESS_KEEP,   false },
    { "s",          "",             NULL,          1, 2, END_STRESS_KEEP,   false },
};

enum { MORPH_MAX_DEPTH = 3 };

static int stem_word(const clarus_langdata *L, en_dialect dia, const uint8_t *k, size_t n, unsigned off,
                     en_wp *w, int depth, bool derived_ok);
static int by_letters(const clarus_langdata *L, const uint8_t *k, size_t n, en_wp *w);

static bool is_spelled_reading(const clarus_langdata *L, const uint8_t *k, size_t n, const en_wp *w)
{
    en_wp sp;

    if (n == 0 || n > 8 || by_letters(L, k, n, &sp) != 1)
        return false;
    return w->n == sp.n && memcmp(w->ph, sp.ph, (size_t)w->n) == 0;
}

static bool marked_starts_vowel(const char *s)
{
    while (*s == '.' || (*s >= '0' && *s <= '2'))
        s++;
    return *s != '\0' && en_is_nucleus((uint8_t)*s);
}

static bool apply_ending_kind(en_wp *w, en_dialect dia, const ending *x, const uint8_t *k, size_t n)
{
    size_t ns = strlen(x->spelt);
    size_t m = n >= ns ? n - ns : 0;

    switch (x->kind) {
    case 0: {
        const char *snd = (dia == EN_GB && x->gb != NULL) ? x->gb : x->sound;
        bool gb_link_r = (dia == EN_GB && m > 0 && k[m - 1] == 'r' && w->n >= 1 &&
                          strchr("xcaR", last_ph(w)) != NULL && marked_starts_vowel(snd));

        /* -ity after -ic: velar softening k -> s (plastic -> plasticity) */
        if (ns == 3 && memcmp(x->spelt, "ity", 3) == 0 && m > 0 && k[m - 1] == 'c' && last_ph(w) == 'k')
            w->ph[w->n - 1] = 's';
        /* -ian after -ic: palatalization k -> S + Xn (music -> musician) */
        if (ns == 3 && memcmp(x->spelt, "ian", 3) == 0 && m > 0 && k[m - 1] == 'c' && last_ph(w) == 'k') {
            w->ph[w->n - 1] = 'S';
            snd = "0Xn";
        } else if ((ns == 3 && (memcmp(x->spelt, "ian", 3) == 0 || memcmp(x->spelt, "ial", 3) == 0)) ||
                   (ns == 4 && memcmp(x->spelt, "ious", 4) == 0)) {
            if (last_ph(w) == 'i')
                snd = (ns == 4) ? "0xs" : (x->spelt[2] == 'l' ? "0xl" : "0Xn");
        }
        /* -ize / -ify after stem-final /i/ (fantasy -> fantasize, pretty -> prettify): elide /i/ */
        if ((ns >= 3 && memcmp(x->spelt, "iz", 2) == 0) ||
            (ns >= 3 && memcmp(x->spelt, "if", 2) == 0 && x->spelt[2] == 'y')) {
            if (w->n >= 2 && last_ph(w) == 'i') w->n--;
        }
        /* Restore pronounced initial /h/ on Latinate derivatives of "herb" (herbology -> hR...). */
        if (m == 4 && memcmp(k, "herb", 4) == 0 && w->n >= 1 && w->ph[0] == 'R' && w->n < EN_W_MAX) {
            memmove(w->ph + 1, w->ph, (size_t)w->n);
            memmove(w->st + 1, w->st, (size_t)w->n);
            memmove(w->syl + 1, w->syl, (size_t)w->n);
            memmove(w->part + 1, w->part, (size_t)w->n);
            memmove(w->join + 1, w->join, (size_t)w->n);
            w->ph[0] = 'h';
            w->st[0] = EN_W_CONS;
            w->syl[0] = 0;
            w->part[0] = 0;
            w->join[0] = 0;
            w->n++;
        }
        if (x->stress_op == END_STRESS_DEMOTE)
            demote_primary_for(w, snd[0] == '1');
        else if (x->stress_op == END_STRESS_PRE)
            shift_stress_pre(w, dia, k, m, false);
        else if (x->stress_op == END_STRESS_HEAVY)
            shift_stress_pre(w, dia, k, m, true);
        /* GB non-rhotic stems ending in orthographic -r/-re restore linking /r/ before vowel suffixes. */
        if (gb_link_r && last_ph(w) != 'r' && !app(w, "r", NULL, false))
            return false;
        return app_marked(w, snd, x->part, false);
    }
    case 1: return add_s(w, false);
    case 2: return add_s(w, true);
    case 3: return add_ed(w);
    case 4:
        if (n >= 4 && k[n - 2] == 's' && strchr("saiou", k[n - 3]) != NULL && last_ph(w) == 's')
            return add_s(w, true);
        return true;
    case 5: return add_apos_d(w);
    case 6: return add_apos_clitic(w, "v", "xv");
    case 7: return add_apos_clitic(w, "m", "xm");
    case 8: return add_apos_clitic(w, "l", "xl");
    default: return true;
    }
}

/* The stems a word may have under an ending of `ns` letters: as written; with the e the ending
   took away; optionally with absorbed final -y (for -ify/-ize: pretty -> prettify); with a
   doubled consonant single; with y where the ending has i. */
static int try_stems(const clarus_langdata *L, en_dialect dia, const uint8_t *k, size_t n, size_t ns,
                     unsigned off, en_wp *w, int depth, bool compound_ok, bool allow_spelled,
                     bool try_y)
{
    uint8_t s[KEY_MAX + 2];
    size_t m = n - ns;
    int rc;

    if (m < 2 || m > KEY_MAX) return 0;
    memcpy(s, k, m);
    if (ns > 0 && strchr("aeiouy", k[m]) != NULL) {
        bool skip_vce = (ns == 4 && memcmp(k + m, "ally", 4) == 0) || k[m] == 'o';
        bool th_stem = m >= 3 && s[m - 2] == 't' && s[m - 1] == 'h' &&
                       !(m == 4 && memcmp(s, "with", 4) == 0);
        bool vce_first = (s[m - 1] == 's' && (m < 2 || s[m - 2] != 's')) ||
                         th_stem ||
                         (m >= 2 && strchr("aeiouy", s[m - 1]) == NULL && strchr("wxy", s[m - 1]) == NULL &&
                          strchr("aeiou", s[m - 2]) != NULL && (m < 3 || strchr("aeiouy", s[m - 3]) == NULL));

        if (skip_vce) {
            if ((rc = stem_word(L, dia, s, m, off, w, depth, compound_ok)) != 0 &&
                (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m, w))) return rc;
        } else if (vce_first) {
            s[m] = 'e';
            if ((rc = stem_word(L, dia, s, m + 1, off, w, depth, compound_ok)) != 0 &&
                (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m + 1, w))) return rc;
            if ((rc = stem_word(L, dia, s, m, off, w, depth, compound_ok)) != 0 &&
                (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m, w))) return rc;
        } else {
            if ((rc = stem_word(L, dia, s, m, off, w, depth, compound_ok)) != 0 &&
                (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m, w))) return rc;
            s[m] = 'e';
            if ((rc = stem_word(L, dia, s, m + 1, off, w, depth, compound_ok)) != 0 &&
                (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m + 1, w))) return rc;
        }
        if (try_y && m + 1 <= KEY_MAX) {
            s[m] = 'y';
            if ((rc = stem_word(L, dia, s, m + 1, off, w, depth, compound_ok)) != 0 &&
                (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m + 1, w))) return rc;
        }
        if (m >= 3 && s[m - 1] == s[m - 2] && strchr("aeiou", s[m - 1]) == NULL &&
            (rc = stem_word(L, dia, s, m - 1, off, w, depth, compound_ok)) != 0 &&
            (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m - 1, w))) return rc;
        if (m >= 3 && s[m - 2] == 'c' && s[m - 1] == 'k' &&
            (rc = stem_word(L, dia, s, m - 1, off, w, depth, compound_ok)) != 0 &&
            (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m - 1, w))) return rc;
    } else {
        if ((rc = stem_word(L, dia, s, m, off, w, depth, compound_ok)) != 0 &&
            (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m, w))) return rc;
    }
    if (s[m - 1] == 'i') {
        s[m - 1] = 'y';
        if ((rc = stem_word(L, dia, s, m, off, w, depth, compound_ok)) != 0 &&
            (rc < 0 || allow_spelled || !is_spelled_reading(L, s, m, w))) return rc;
    }
    return 0;
}

static int by_ending(const clarus_langdata *L, en_dialect dia, const uint8_t *k, size_t n, unsigned off,
                     en_wp *w, int depth, bool compound_ok)
{
    /* Special -ble + -ity -> -bility (operable -> operability, observable -> observability). */
    if (n >= 9 && memcmp(k + n - 6, "bility", 6) == 0 && n - 3 <= KEY_MAX) {
        uint8_t bl[KEY_MAX + 1];
        size_t m = n - 6;
        int rc;

        memcpy(bl, k, m);
        memcpy(bl + m, "ble", 3);
        rc = stem_word(L, dia, bl, m + 3, off, w, depth, compound_ok);
        if (rc < 0) return rc;
        if (rc == 1 &&
            ((w->n >= 3 && w->ph[w->n - 1] == 'l' &&
              (w->ph[w->n - 2] == 'x' || w->ph[w->n - 2] == 'X') && w->ph[w->n - 3] == 'b') ||
             (w->n >= 2 && w->ph[w->n - 1] == 'L' && w->ph[w->n - 2] == 'b'))) {
            int drop = w->ph[w->n - 1] == 'L' ? 1 : 2;
            /* Reduce initial Latinate prefix (e.g. extendable .2Ek.1stEn -> .0Xk.1stEn) before demoting */
            if (dia == EN_US && !(off & EN_CV_PREFIX_RED) && m >= 3 &&
                ((bl[0] == 'e' && bl[1] == 'x') || (bl[0] == 'i' && (bl[1] == 'n' || bl[1] == 'm')) ||
                 (bl[0] == 'e' && (bl[1] == 'n' || bl[1] == 'm'))) &&
                strchr("aeiouy'", bl[2]) == NULL) {
                int a = -1, b = -1;
                for (int i = 0; i < w->n; i++)
                    if (en_is_nucleus(w->ph[i])) {
                        if (a < 0) a = i;
                        else { b = i; break; }
                    }
                if (a >= 0 && b >= 0 && w->st[a] != 1 && strchr("IE", w->ph[a]) != NULL && w->st[b] == 1) {
                    w->ph[a] = 'X';
                    w->st[a] = 0;
                }
            }
            w->n -= drop;
            demote_primary(w);
            return app_marked(w, "1I0lX0ti", false, false) ? 1 : 0;
        }
    }
    for (size_t e = 0; e < sizeof endings / sizeof endings[0]; e++) {
        const ending *x = &endings[e];
        size_t ns = strlen(x->spelt), m;
        bool allow_spelled = x->kind != 0;
        bool latin_shift = x->stress_op != END_STRESS_KEEP;
        /* Stress-shifting Latinate suffixes attach to direct lexicon (or prefixed) stems, never to
           closed compounds or deeply chained Latinate suffixes (prevents sag+ace+ious, rein+ity+al+ization). */
        int sub_depth = latin_shift ? MORPH_MAX_DEPTH : depth;
        bool sub_comp = latin_shift ? false : compound_ok;
        int rc;

        if (n < ns + x->min_stem || memcmp(k + n - ns, x->spelt, ns) != 0) continue;
        m = n - ns;
        if (x->kind == 4 && k[n - 2] != 's') continue;
        if (x->kind == 1 && ns == 1 && strchr("sxz", k[n - 2]) != NULL) continue;
        /* -es only after a hissing letter (or y written i); otherwise the e is the stem's */
        if (x->kind == 1 && ns == 2 && x->spelt[0] == 'e' && strchr("sxzhi", k[n - 3]) == NULL)
            continue;
        if (ns == 4 && memcmp(x->spelt, "ally", 4) == 0 && (m < 2 || k[m - 2] != 'i' || k[m - 1] != 'c'))
            continue;
        /* Avoid hijacking *size compounds/prefixes (resize, undersize, kingsize) as <plural-s> + ize. */
        if (ns == 3 && memcmp(x->spelt, "ize", 3) == 0 && k[m - 1] == 's')
            continue;
        /* -tial/-cial palatalize to /Sxl/; avoid unpalatalized /t.i.xl/ or /k.i.xl/. */
        if (ns == 3 && memcmp(x->spelt, "ial", 3) == 0 && (k[m - 1] == 't' || k[m - 1] == 'c'))
            continue;
        if (ns == 7 && memcmp(x->spelt, "ologist", 7) == 0 && m + 5 <= KEY_MAX) {
            uint8_t ob[KEY_MAX + 1];
            memcpy(ob, k, m);
            memcpy(ob + m, "ology", 5);
            rc = lex_word(L, ob, m + 5, off, w);
            if (rc < 0) return rc;
            if (rc == 1 && w->n >= 2 && last_ph(w) == 'i') {
                w->n--;
                return app_marked(w, "0Xst", false, false) ? 1 : 0;
            }
        }
        if (ns == 8 && memcmp(x->spelt, "ographer", 8) == 0 && m + 7 <= KEY_MAX) {
            uint8_t og[KEY_MAX + 1];
            memcpy(og, k, m);
            memcpy(og + m, "ography", 7);
            rc = lex_word(L, og, m + 7, off, w);
            if (rc < 0) return rc;
            if (rc == 1 && w->n >= 2 && last_ph(w) == 'i') {
                w->n--;
                return app_marked(w, "0R", false, false) ? 1 : 0;
            }
        }
        /* -tion: stem + t / te (act -> action, connect -> connection, create -> creation). */
        if (ns == 4 && memcmp(x->spelt, "tion", 4) == 0 && m + 2 <= KEY_MAX) {
            uint8_t ts[KEY_MAX + 2];
            memcpy(ts, k, m);
            ts[m] = 't';
            rc = stem_word(L, dia, ts, m + 1, off, w, sub_depth, sub_comp);
            if (rc == 0) {
                ts[m + 1] = 'e';
                rc = stem_word(L, dia, ts, m + 2, off, w, sub_depth, sub_comp);
            }
            if (rc < 0) return rc;
            if (rc == 1 && w->n >= 2 && last_ph(w) == 't' && !is_spelled_reading(L, ts, m + 1, w)) {
                w->n--;
                shift_stress_pre(w, dia, ts, m + 1, false);
                return app_marked(w, "0SXn", false, false) ? 1 : 0;
            }
            continue;
        }
        /* -sion: stem + d/de/s/se/ss/t/te -> ZXn after vowel/r, SXn after consonant. */
        if (ns == 4 && memcmp(x->spelt, "sion", 4) == 0 && m + 2 <= KEY_MAX) {
            static const char *const tails[] = { "de", "se", "d", "s", "ss", "te", "t" };
            uint8_t ss[KEY_MAX + 3];
            rc = 0;
            for (size_t ti = 0; ti < sizeof tails / sizeof tails[0] && rc == 0; ti++) {
                size_t tl = strlen(tails[ti]);
                memcpy(ss, k, m);
                memcpy(ss + m, tails[ti], tl);
                rc = stem_word(L, dia, ss, m + tl, off, w, sub_depth, sub_comp);
                if (rc < 0) return rc;
                if (rc == 1 && w->n >= 2 && strchr("dszt", last_ph(w)) != NULL &&
                    !is_spelled_reading(L, ss, m + tl, w)) {
                    uint8_t prev;
                    w->n--;
                    prev = last_ph(w);
                    shift_stress_pre(w, dia, ss, m + tl, false);
                    return app_marked(w, (en_is_nucleus(prev) || prev == 'r') ? "0ZXn" : "0SXn",
                                      false, false) ? 1 : 0;
                }
                rc = 0;
            }
            continue;
        }
        rc = try_stems(L, dia, k, n, ns, off, w, sub_depth, sub_comp, allow_spelled,
                       ns == 3 && (memcmp(x->spelt, "ify", 3) == 0 || memcmp(x->spelt, "ize", 3) == 0));
        if (rc < 0) return rc;
        if (rc == 0 && ns == 5 && memcmp(x->spelt, "ation", 5) == 0 && m + 3 <= KEY_MAX) {
            uint8_t at[KEY_MAX + 1];
            memcpy(at, k, m);
            memcpy(at + m, "ate", 3);
            rc = stem_word(L, dia, at, m + 3, off, w, sub_depth, sub_comp);
            if (rc < 0) return rc;
            if (rc == 1 && w->n >= 3 && w->ph[w->n - 2] == 'e' && w->ph[w->n - 1] == 't') {
                w->n -= 2;
                demote_primary_for(w, true);
                return app_marked(w, "1e0SXn", false, false) ? 1 : 0;
            }
            rc = 0;
        }
        if (rc == 0 && ns == 7 && memcmp(x->spelt, "ization", 7) == 0 && m + 3 <= KEY_MAX) {
            uint8_t iz[KEY_MAX + 1];
            memcpy(iz, k, m);
            memcpy(iz + m, "ize", 3);
            rc = stem_word(L, dia, iz, m + 3, off, w, sub_depth, sub_comp);
            if (rc < 0) return rc;
            if (rc == 1 && w->n >= 3 && w->ph[w->n - 2] == 'Y' && w->ph[w->n - 1] == 'z') {
                w->n -= 2;
                demote_primary(w);
                return app_marked(w, "0X1ze0SXn", false, false) ? 1 : 0;
            }
            rc = 0;
        }
        if (rc == 0 && ns == 9 && memcmp(x->spelt, "ification", 9) == 0 && m + 3 <= KEY_MAX) {
            uint8_t ify[KEY_MAX + 1];
            memcpy(ify, k, m);
            memcpy(ify + m, "ify", 3);
            rc = stem_word(L, dia, ify, m + 3, off, w, sub_depth, sub_comp);
            if (rc < 0) return rc;
            if (rc == 1 && w->n >= 2 && last_ph(w) == 'Y') {
                w->n--;
                demote_primary(w);
                return app_marked(w, "0X1ke0SXn", false, false) ? 1 : 0;
            }
            rc = 0;
        }
        if (rc == 0) continue;
        return apply_ending_kind(w, dia, x, k, n) ? 1 : 0;
    }
    return 0;
}

enum { PRE_PLAIN = 0, PRE_COMB = 1, PRE_COUNTER = 2 };

typedef struct prefix {
    const char *spelt;
    const char *sound;      /* inline-stressed phonemes for US (and GB unless gb != NULL) */
    const char *gb;         /* optional GB override (rules_gb already maps 0R -> 0x)      */
    uint8_t     min_stem;   /* minimum stem length to prevent false short-root splits     */
    uint8_t     mode;       /* PRE_PLAIN: always 2+1; PRE_COMB: 1+2 on 1-syl head; PRE_COUNTER */
} prefix;

/* Productive English prefixes and neoclassical combining forms, longest-first where one starts
   another. Combining forms keep secondary stress before polysyllabic heads and take primary stress
   before monosyllabic heads (e.g. cybersecurity vs microbot/telehealth). */
static const prefix prefixes[] = {
    { "electro", "0X2lEk0tro", NULL,       3, PRE_COMB },
    { "counter", "2kWn0tR",    NULL,       3, PRE_COUNTER },
    { "pseudo",  "2su0do",     NULL,       3, PRE_PLAIN },
    { "thermo",  "2TR0mo",     NULL,       3, PRE_COMB },
    { "crypto",  "2krIp0to",   NULL,       3, PRE_COMB },
    { "techno",  "2tEk0no",    NULL,       3, PRE_COMB },
    { "under",   "2Hn0dR",     NULL,       3, PRE_PLAIN },
    { "trans",   "2trAnz",     NULL,       3, PRE_PLAIN },
    { "super",   "2su0pR",     NULL,       3, PRE_PLAIN },
    { "inter",   "2In0tR",     NULL,       3, PRE_PLAIN },
    { "multi",   "2mHl0ti",    NULL,       3, PRE_PLAIN },
    { "ultra",   "2Hl0trx",    NULL,       3, PRE_PLAIN },
    { "hyper",   "2hY0pR",     NULL,       3, PRE_PLAIN },
    { "cyber",   "2sY0bR",     NULL,       3, PRE_COMB },
    { "micro",   "2mY0kro",    NULL,       3, PRE_COMB },
    { "macro",   "2mA0kro",    NULL,       3, PRE_COMB },
    { "photo",   "2fo0to",     NULL,       3, PRE_COMB },
    { "neuro",   "2nU0ro",     "2nyUx0ro", 3, PRE_COMB },
    { "astro",   "2A0stro",    NULL,       3, PRE_COMB },
    { "hydro",   "2hY0dro",    NULL,       3, PRE_COMB },
    { "extra",   "2Ek0strx",   NULL,       3, PRE_PLAIN },
    { "intra",   "2In0trx",    NULL,       3, PRE_PLAIN },
    { "infra",   "2In0frx",    NULL,       3, PRE_PLAIN },
    { "proto",   "2pro0to",    NULL,       3, PRE_COMB },
    { "retro",   "2rE0tro",    NULL,       3, PRE_COMB },
    { "socio",   "2so0si0o",   NULL,       3, PRE_COMB },
    { "cross",   "2krcs",      "2kr@s",    3, PRE_COMB },
    { "over",    "2o0vR",      NULL,       3, PRE_PLAIN },
    { "anti",    "2An0ti",     NULL,       3, PRE_PLAIN },
    { "semi",    "2sE0mi",     NULL,       3, PRE_PLAIN },
    { "auto",    "2c0to",      NULL,       3, PRE_PLAIN },
    { "mono",    "2ma0no",     "2m@0no",   3, PRE_COMB },
    { "poly",    "2pa0li",     "2p@0li",   3, PRE_COMB },
    { "tele",    "2tE0lx",     NULL,       3, PRE_COMB },
    { "aero",    "2E0ro",      "2Ex0ro",   3, PRE_COMB },
    { "meta",    "2mE0tx",     NULL,       4, PRE_COMB },
    { "mega",    "2mE0gx",     NULL,       3, PRE_COMB },
    { "giga",    "2gI0gx",     NULL,       3, PRE_COMB },
    { "tera",    "2tE0rx",     NULL,       3, PRE_COMB },
    { "mini",    "2mI0ni",     NULL,       3, PRE_COMB },
    { "omni",    "2am0ni",     "2@m0ni",   4, PRE_COMB },
    { "para",    "2pE0rx",     "2pA0rx",   4, PRE_COMB },
    { "peri",    "2pE0ri",     NULL,       4, PRE_COMB },
    { "post",    "2post",      NULL,       3, PRE_COMB },
    { "self",    "2sElf",      NULL,       3, PRE_COMB },
    { "fore",    "2fcr",       "2fc",      4, PRE_PLAIN },
    { "non",     "2nan",       "2n@n",     3, PRE_PLAIN },
    { "dis",     "2dIs",       NULL,       3, PRE_PLAIN },
    { "mis",     "2mIs",       NULL,       3, PRE_PLAIN },
    { "pre",     "2pri",       NULL,       3, PRE_PLAIN },
    { "out",     "2Wt",        NULL,       3, PRE_PLAIN },
    { "sub",     "2sHb",       NULL,       3, PRE_PLAIN },
    { "bio",     "2bY0o",      NULL,       4, PRE_COMB },
    { "geo",     "2Ji0o",      NULL,       4, PRE_COMB },
    { "eco",     "2i0ko",      NULL,       4, PRE_COMB },
    { "neo",     "2ni0o",      NULL,       4, PRE_COMB },
    { "tri",     "2trY",       NULL,       4, PRE_COMB },
    { "uni",     "2yu0ni",     NULL,       4, PRE_COMB },
    { "mid",     "2mId",       NULL,       4, PRE_COMB },
    { "mal",     "2mAl",       NULL,       4, PRE_COMB },
    { "pro",     "2pro",       NULL,       4, PRE_PLAIN },
    { "un",      "2Hn",        NULL,       3, PRE_PLAIN },
    { "re",      "2ri",        NULL,       3, PRE_PLAIN },
    { "de",      "2di",        NULL,       3, PRE_PLAIN },
    { "co",      "2ko",        NULL,       3, PRE_PLAIN },
    { "up",      "2Hp",        NULL,       3, PRE_PLAIN },
    { "ex",      "2Eks",       NULL,       4, PRE_PLAIN },
};

/* Reduce an inner Latinate in-/im-/en-/em- syllable on a prefixed stem before its primary stress
   (e.g. counter+intuitive -> .2kWn.0tR.0Xn.1tu..., matching standalone EN_CV_PREFIX_RED). */
static void reduce_inner_prefix(en_wp *t, const uint8_t *s, size_t sn)
{
    int a = -1, b = -1;

    if (sn < 4 || !((s[0] == 'i' || s[0] == 'e') && (s[1] == 'n' || s[1] == 'm')) ||
        strchr("aeiouy'", s[2]) != NULL)
        return;
    for (int i = 0; i < t->n; i++)
        if (en_is_nucleus(t->ph[i])) {
            if (a < 0) a = i;
            else { b = i; break; }
        }
    if (a >= 0 && b >= 0 && t->st[a] != 1 && strchr("IE", t->ph[a]) != NULL && t->st[b] == 1 && !t->part[a]) {
        t->ph[a] = 'X';
        t->st[a] = 0;
    }
}

static int by_prefix(const clarus_langdata *L, en_dialect dia, const uint8_t *k, size_t n, unsigned off,
                     en_wp *w, int depth)
{
    if (memchr(k, '\'', n) != NULL)
        return 0;
    for (size_t p = 0; p < sizeof prefixes / sizeof prefixes[0]; p++) {
        size_t np = strlen(prefixes[p].spelt);
        const char *snd = (dia == EN_GB && prefixes[p].gb != NULL) ? prefixes[p].gb : prefixes[p].sound;
        en_wp t;
        bool pre_prim;
        int rc;

        if (n < np + prefixes[p].min_stem || memcmp(k, prefixes[p].spelt, np) != 0) continue;
        /* Never split Greek -otic(s) words as <prefix> + tic(s) (biotic, probiotic, microbiotic). */
        if ((n - np == 3 && memcmp(k + np, "tic", 3) == 0) ||
            (n - np == 4 && memcmp(k + np, "tics", 4) == 0))
            continue;
        /* Avoid splitting un+i... words as uni+... when un- matches a direct/suffixed stem (unironic). */
        if (np == 3 && memcmp(k, "uni", 3) == 0 &&
            stem_word(L, dia, k + 2, n - 2, off, &t, depth + 1, false) == 1 &&
            !is_spelled_reading(L, k + 2, n - 2, &t))
            continue;
        /* Avoid splitting code+/core+ compounds as co+de+/co+re+ (codeblock, codereview, corefile). */
        if (np == 2 && k[0] == 'c' && k[1] == 'o' && n >= 4 &&
            (memcmp(k, "code", 4) == 0 || memcmp(k, "core", 4) == 0))
            continue;
        /* Closed ex- ("former", 2Eks) attaches only at top level to direct lexicon stems, never
           inside derived Latinate words like extensible/extensibility (ex+tense+ible/ibility). */
        if (np == 2 && k[0] == 'e' && k[1] == 'x') {
            if (depth > 0) continue;
            rc = lex_word(L, k + np, n - np, off, &t);
        } else {
            rc = stem_word(L, dia, k + np, n - np, off, &t, depth + 1, np >= 3 || n - np >= 8);
        }
        if (rc < 0) return rc;
        if (rc == 0 || is_spelled_reading(L, k + np, n - np, &t)) continue;
        if (dia == EN_US && !(off & EN_CV_PREFIX_RED))
            reduce_inner_prefix(&t, k + np, n - np);
        pre_prim = (prefixes[p].mode == PRE_COMB && wp_nsyl(&t) == 1) ||
                   (prefixes[p].mode == PRE_COUNTER && wp_first_primary(&t));
        memset(w, 0, sizeof *w);
        if (!app_marked(w, snd, false, pre_prim) || !app_wp(w, &t, true, pre_prim))
            return 0;
        return 1;
    }
    return 0;
}

/* Productive 3-letter closed-compound roots (avoids fragment splits like bro+gue or cor+relational). */
static const char *const roots3[] = {
    "ace", "act", "add", "age", "aid", "aim", "air", "ale", "all", "amp", "ant", "any", "ape", "app",
    "arc", "arm", "art", "ash", "ass", "ate", "awe", "axe", "bad", "bag", "ban", "bar", "bat", "bay",
    "bed", "bee", "beg", "bet", "bib", "bid", "big", "bin", "bio", "bit", "boa", "bob", "bog", "boo",
    "bot", "bow", "box", "boy", "bud", "bug", "bum", "bun", "bus", "but", "buy", "cab", "cad", "cam",
    "can", "cap", "car", "cat", "cob", "cod", "cog", "con", "cop", "cot", "cow", "cox", "coy", "cry",
    "cub", "cud", "cue", "cup", "cur", "cut", "dab", "dad", "dam", "day", "den", "dew", "did", "die",
    "dig", "dim", "din", "dip", "doc", "doe", "dog", "don", "dot", "dry", "dub", "dud", "due", "dug",
    "dun", "duo", "dye", "ear", "eat", "ebb", "eco", "eel", "egg", "ego", "elf", "elk", "elm", "end",
    "era", "eve", "eye", "fab", "fad", "fan", "far", "fat", "fax", "fed", "fee", "fen", "few", "fib",
    "fig", "fin", "fir", "fit", "fix", "flu", "fly", "foe", "fog", "for", "fox", "fry", "fun", "fur",
    "gab", "gag", "gal", "gap", "gas", "gay", "gel", "gem", "get", "gig", "gin", "gob", "god", "got",
    "gum", "gun", "gut", "guy", "gym", "had", "hag", "ham", "has", "hat", "hay", "hem", "hen", "her",
    "hex", "hey", "hid", "him", "hip", "his", "hit", "hob", "hod", "hoe", "hog", "hop", "hot", "how",
    "hub", "hue", "hug", "huh", "hum", "hut", "ice", "icy", "ill", "imp", "ink", "inn", "ion", "ire",
    "irk", "ism", "ivy", "jab", "jag", "jam", "jar", "jaw", "jay", "jet", "jig", "job", "jog", "jot",
    "joy", "jug", "jut", "keg", "ken", "key", "kid", "kin", "kit", "lab", "lac", "lad", "lag", "lap",
    "law", "lax", "lay", "lea", "led", "leg", "let", "lid", "lie", "lip", "lit", "log", "loo", "lop",
    "lot", "low", "lug", "lye", "mad", "mag", "man", "map", "mar", "mat", "maw", "max", "may", "men",
    "met", "mid", "mix", "mob", "mod", "mom", "mop", "mow", "mud", "mug", "mum", "nab", "nag", "nap",
    "nay", "net", "new", "nib", "nil", "nip", "nit", "nod", "nor", "not", "now", "nub", "nun", "nut",
    "oaf", "oak", "oar", "oat", "odd", "ode", "off", "oft", "oil", "old", "one", "opt", "orb", "ore",
    "our", "out", "ova", "owe", "owl", "own", "pad", "pal", "pan", "pap", "par", "pat", "paw", "pay",
    "pea", "peg", "pen", "pep", "per", "pet", "pew", "pie", "pig", "pin", "pit", "ply", "pod", "pop",
    "pot", "pow", "pro", "pry", "pub", "pug", "pun", "pup", "put", "rad", "rag", "ram", "ran", "rap",
    "rat", "raw", "ray", "red", "ref", "rep", "rib", "rid", "rig", "rim", "rip", "rob", "rod", "roe",
    "rot", "row", "rub", "rue", "rug", "rum", "run", "rut", "rye", "sac", "sad", "sag", "sap", "sat",
    "saw", "say", "sea", "see", "set", "sew", "she", "shy", "sin", "sip", "sir", "sit", "six", "ski",
    "sky", "sly", "sob", "sod", "son", "sop", "sot", "sow", "soy", "spa", "spy", "sty", "sub", "sud",
    "sue", "sum", "sun", "sup", "tab", "tad", "tag", "tan", "tap", "tar", "tat", "tax", "tea", "ten",
    "the", "thy", "tie", "tin", "tip", "toe", "tog", "tom", "ton", "too", "top", "tor", "tot",
    "tow", "toy", "try", "tub", "tug", "tun", "two", "urn", "use", "van", "vat", "vet", "vex", "via",
    "vie", "vow", "wad", "wag", "wan", "war", "was", "wax", "way", "web", "wed", "wee", "wet", "who",
    "why", "wig", "win", "wit", "woe", "wok", "won", "woo", "wow", "wry", "yak", "yam", "yap", "yaw",
    "yea", "yen", "yes", "yet", "yew", "yin", "you", "yow", "zag", "zap", "zed", "zen", "zig", "zip",
    "zit", "zoo",
};

static bool compound_half_ok(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off,
                             bool rhs, en_wp *w)
{
    if (n == 3 && find_sorted(k, n, roots3, sizeof roots3 / sizeof roots3[0]) < 0)
        return false;
    /* Never split Greek -otics words as <stem> + tics (biotics, probiotics, microbiotics). */
    if (rhs && n == 4 && memcmp(k, "tics", 4) == 0)
        return false;
    if (lex_word(L, k, n, off, w) != 1 || is_spelled_reading(L, k, n, w))
        return false;
    /* Reject fragmented right halves starting with consonant cluster "sh" (e.g. shead -> monk+shead). */
    if (rhs && w->n >= 2 && w->ph[0] == 's' && w->ph[1] == 'h')
        return false;
    return true;
}

static bool compound_rhs_inflected(const clarus_langdata *L, en_dialect dia, const uint8_t *k, size_t n,
                                   unsigned off, en_wp *w)
{
    static const char *const infs[] = { "ing", "ers", "ed", "er", "es", "s" };
    bool has_inf = false;

    if (n < 5) return false;
    for (size_t i = 0; i < sizeof infs / sizeof infs[0]; i++) {
        size_t nl = strlen(infs[i]);
        if (n >= nl + 3 && memcmp(k + n - nl, infs[i], nl) == 0) { has_inf = true; break; }
    }
    if (!has_inf) return false;
    if (by_ending(L, dia, k, n, off, w, MORPH_MAX_DEPTH, false) != 1)
        return false;
    if (w->n >= 2 && w->ph[0] == 's' && w->ph[1] == 'h')
        return false;
    return true;
}

/* Clear any post-primary secondary stress on a compound's first element so appending a
   secondary-stressed second element does not create adjacent .2 .2 (e.g. shadow+banning). */
static void clear_post_primary_sec(en_wp *w)
{
    bool seen1 = false;

    for (int i = 0; i < w->n; i++) {
        if (w->st[i] == 1) seen1 = true;
        else if (seen1 && w->st[i] == 2) w->st[i] = 0;
    }
}

/* Two words of the lexicon, each of three letters at least (optionally allowing an inflected right
   half on a second pass): the division that leaves the shorter part longest, and of two such the
   one with the shorter first part (avoiding digraph splits, spelled initialisms, 3-letter fragments,
   and preferring unsuffixed stems). */
static int by_compound(const clarus_langdata *L, en_dialect dia, const uint8_t *k, size_t n,
                       unsigned off, en_wp *w)
{
    size_t best = 0, bestmin = 0;
    en_wp ba, bb;

    if (memchr(k, '\'', n) != NULL)
        return 0;
    for (int pass = 0; pass < 2 && best == 0; pass++) {
        for (size_t i = 3; i + 3 <= n; i++) {
            size_t mn = i < n - i ? i : n - i;
            bool sh_compound = k[i - 1] == 's' && k[i] == 'h' && i >= 4 &&
                               (k[i - 2] == 's' || strchr("aeiouyrl", k[i - 2]) == NULL);
            en_wp a, b;

            if ((((k[i - 1] == 'p' || k[i - 1] == 't' || k[i - 1] == 'c' || k[i - 1] == 'w') && k[i] == 'h') ||
                 (k[i - 1] == 's' && k[i] == 'h' && !sh_compound) ||
                 (k[i - 1] == 'c' && (k[i] == 'k' || strchr("eiy", k[i]) != NULL)) ||
                 (k[i - 1] == 'q' && k[i] == 'u') || (k[i - 1] == 's' && k[i] == 's')) ||
                (k[i - 1] == k[i] && (mn < 4 || (mn < 5 && strchr("sbdgfvz", k[i]) != NULL))) ||
                (k[i - 1] == 's' && i >= 4 && clarus_lex_has(L, k, i - 1) &&
                 (n - i == 3 || strchr("wlnpktc", k[i]) != NULL)))
                continue;
            if (!(mn > bestmin || (mn == bestmin && best != 0 && k[best - 1] == 's' && k[i - 1] != 's')))
                continue;
            if (!clarus_lex_has(L, k, i))
                continue;
            if (pass == 0 && !clarus_lex_has(L, k + i, n - i))
                continue;
            if (k[i - 1] == 's' && i >= 4 && clarus_lex_has(L, k, i - 1) &&
                compound_half_ok(L, k, i - 1, off, false, &a) &&
                (pass == 0 ? (clarus_lex_has(L, k + i - 1, n - i + 1) &&
                              compound_half_ok(L, k + i - 1, n - i + 1, off, true, &b))
                           : compound_rhs_inflected(L, dia, k + i - 1, n - i + 1, off, &b)))
                continue;
            if (!compound_half_ok(L, k, i, off, false, &a))
                continue;
            if (pass == 0) {
                if (!compound_half_ok(L, k + i, n - i, off, true, &b))
                    continue;
            } else {
                if (!compound_rhs_inflected(L, dia, k + i, n - i, off, &b))
                    continue;
            }
            /* Reject 3-letter left half + long unstressed-vowel-initial right half (cop+acetic, gal+adriel). */
            if (i == 3 && n - i >= 5 && b.n > 0 && en_is_nucleus(b.ph[0]) && b.st[0] == 0)
                continue;
            best = i;
            bestmin = mn;
            ba = a;
            bb = b;
        }
    }
    if (best != 0) {
        clear_post_primary_sec(&ba);
        memset(w, 0, sizeof *w);
        if (app_wp(w, &ba, false, false) && app_wp(w, &bb, true, true))
            return 1;
    }
    return 0;
}

static int stem_word(const clarus_langdata *L, en_dialect dia, const uint8_t *k, size_t n, unsigned off,
                     en_wp *w, int depth, bool derived_ok)
{
    int rc = lex_word(L, k, n, off, w);

    if (rc != 0 || depth >= MORPH_MAX_DEPTH) return rc;
    if ((rc = by_ending(L, dia, k, n, off, w, depth + 1, false)) != 0) return rc;
    if (!derived_ok) return 0;
    if ((rc = by_prefix(L, dia, k, n, off, w, depth)) != 0) return rc;
    if ((rc = by_compound(L, dia, k, n, off, w)) != 0) return rc;
    if (depth + 1 < MORPH_MAX_DEPTH)
        return by_ending(L, dia, k, n, off, w, depth + 1, true);
    return 0;
}

/* ---- letter-to-sound ---------------------------------------------------------------------------- */

static bool wp_has_nucleus(const en_wp *w)
{
    for (int i = 0; i < w->n; i++)
        if (en_is_nucleus(w->ph[i])) return true;
    return false;
}

static bool out_has_nucleus(const clarus_buf *b)
{
    for (size_t i = 0; i < b->len; i++)
        if (en_is_nucleus(b->p[i])) return true;
    return false;
}

/* Find the first vowel-letter run [*a, *e) in k[0..n) (`aeiouy`, treating initial `yV` as consonant).
   Returns false if no vowel letter exists. */
static bool first_vowel_run(const uint8_t *k, size_t n, size_t *a, size_t *e)
{
    for (size_t i = 0; i < n; i++) {
        if (strchr("aeiouy", k[i]) == NULL || (i == 0 && k[0] == 'y' && n > 1 && strchr("aeiouy", k[1]) != NULL))
            continue;
        *a = i;
        for (*e = i; *e < n && strchr("aeiouy", k[*e]) != NULL; (*e)++)
            ;
        return true;
    }
    return false;
}

/* What the rules wrote for letter i (b->p[at[i] .. at[i + 1])) replaced by rep[0..rn), and the
   offsets of the letters after it moved with it. 0 or CLARUS_E_NOMEM. */
static int respan(clarus_buf *b, size_t *at, size_t n, size_t i, const uint8_t *rep, size_t rn)
{
    clarus_buf r = CLARUS_BUF_INIT;
    size_t old = at[i + 1] - at[i];

    if (clarus_buf_append(&r, b->p, at[i]) != 0 || clarus_buf_append(&r, rep, rn) != 0 ||
        clarus_buf_append(&r, b->p + at[i + 1], b->len - at[i + 1]) != 0) {
        clarus_buf_free(&r);
        return CLARUS_E_NOMEM;
    }
    clarus_buf_free(b);
    *b = r;
    for (size_t j = i + 1; j <= n; j++)
        at[j] = at[j] - old + rn;
    return 0;
}

/* Fallback for LTS outputs lacking any vowel nucleus: re-run LTS ruleset `nucleus` on the first
   vowel-letter run so its leading letter receives a vowel and trailing vowel letters are silent.
   Preserves a preceding qu- glide `/w/` and restores coda `d` swallowed by `-ed` rules. */
static int give_nucleus(const clarus_langdata *L, const uint8_t *k, size_t n, clarus_buf *b, size_t *at)
{
    clarus_buf v = CLARUS_BUF_INIT;
    size_t a, e, at2[KEY_MAX + 1];
    int set = clarus_lts_ruleset(L, "nucleus"), rc;

    if (set < 0 || !first_vowel_run(k, n, &a, &e)) return 0;
    rc = clarus_lts_run_at(L, set, k, n, 0, &v, at2);
    if (rc == 0 && at2[a + 1] > at2[a]) {
        bool restore_d = (a + 1 == e && e < n && (k[e] == 'd' || k[e] == 'D') &&
                          at[e + 1] == at[e] && at[a + 1] > at[a] &&
                          (b->p[at[a]] == 't' || b->p[at[a]] == 'd'));
        bool keep_w = (a > 0 && (k[a - 1] == 'q' || k[a - 1] == 'Q') &&
                       (k[a] == 'u' || k[a] == 'U') && at[a + 1] - at[a] == 1 &&
                       b->p[at[a]] == 'w' && v.p[at2[a]] != 'w');
        size_t olen = at2[a + 1] - at2[a];
        uint8_t rep[EN_W_MAX + 4];
        const uint8_t *r = v.p + at2[a];
        size_t rn = olen;

        if (keep_w && olen + 1 <= sizeof rep) {
            rep[0] = 'w';
            memcpy(rep + 1, r, olen);
            r = rep;
            rn = olen + 1;
        }
        rc = respan(b, at, n, a, r, rn);
        for (size_t i = a + 1; i < e && rc == 0; i++)
            rc = respan(b, at, n, i, NULL, 0);
        if (rc == 0 && restore_d)
            rc = respan(b, at, n, e, (const uint8_t *)"d", 1);
    } else if (rc == CLARUS_E_LIMIT)
        rc = 0;
    clarus_buf_free(&v);
    return rc;
}

/* Intervocalic V + r + V adjustment for LTS outputs (General American wells-1982 vol. 1 sec. 2.2,
   vol. 3 sec. 6.1): stressed single vowel letters before rV map to e (a/e), i (i; or Y before
   silent final -e/-es/-ed), c (o), u (u); pre-tonic unstressed vowels map to schwa while post-tonic
   vowels keep their r-colored vowel. Returns 0 or CLARUS_E_NOMEM. */
static int vowel_before_r(const uint8_t *k, size_t n, clarus_buf *b, size_t *at)
{
    static const char from[] = "aeiou", to[] = "eeicu";

    /* which vowel is stressed is decided first, as en_wp_stress would decide it: where the rules
       wrote no primary, the first secondary, else the first full vowel, takes it */
    if (memchr(b->p, '1', b->len) == NULL) {
        uint8_t *two = memchr(b->p, '2', b->len);

        if (two != NULL)
            *two = '1';
        else
            for (size_t i = 1; i < b->len; i++)
                if (b->p[i - 1] == '0' && en_is_nucleus(b->p[i]) && strchr("xXRNM", b->p[i]) == NULL) {
                    b->p[i - 1] = '1';
                    break;
                }
    }

    for (size_t i = 0; i + 2 < n; i++) {
        const uint8_t *p;
        size_t m, v;
        uint8_t rep[EN_W_MAX + 4], d;
        int rc;

        if (strchr(from, k[i]) == NULL || (i > 0 && strchr("aeiouy", k[i - 1]) != NULL) || k[i + 1] != 'r' ||
            strchr("aeiouy", k[i + 2]) == NULL)
            continue;
        p = b->p + at[i];
        m = at[i + 1] - at[i];
        for (v = 0; v < m && !en_is_nucleus(p[v]); v++)
            ;
        if (v == m || v == 0 || p[v - 1] < '0' || p[v - 1] > '2' || v + 1 > sizeof rep - 2)
            continue;
        d = p[v - 1];
        if (d == '0' && memchr(b->p + at[i + 1], '1', b->len - at[i + 1]) == NULL)
            continue;                       /* unstressed after the primary: as the rules gave it */
        memcpy(rep, p, v);
        rep[v] = d == '0' ? 'x' : (uint8_t)to[strchr(from, k[i]) - from];
        bool final_e = k[i + 2] == 'e' && (i + 3 == n || (i + 4 == n && strchr("sd", k[i + 3]) != NULL));
        if (d != '0' && final_e && k[i] == 'i')
            rep[v] = 'Y';                   /* before a silent final e */
        if ((rc = respan(b, at, n, i, rep, v + 1)) != 0 || (rc = respan(b, at, n, i + 1, (const uint8_t *)"r", 1)) != 0 ||
            (final_e && d != '0' && (rc = respan(b, at, n, i + 2, NULL, 0)) != 0))
            return rc;
    }
    return 0;
}

/* Spell out vowel-less tokens letter by letter using lexicon letter names (secondary stress on
   earlier letters, primary on the final letter). Returns 1, or 0 if any letter lacks a name. */
static int by_letters(const clarus_langdata *L, const uint8_t *k, size_t n, en_wp *w)
{
    size_t last = n;

    while (last > 0 && k[last - 1] == '\'')
        last--;
    memset(w, 0, sizeof *w);
    for (size_t i = 0; i < last; i++) {
        en_wp t;

        if (k[i] == '\'')
            continue;
        if (full_reading(L, k + i, 1, 0, &t) != 1)
            return 0;
        for (int j = 0; j < t.n; j++)
            if (i + 1 < last && t.st[j] == 1) t.st[j] = 2;
        if (!app_wp(w, &t, w->n > 0, false))
            return 0;
    }
    return w->n > 0 ? 1 : 0;
}

static int by_rules(const clarus_langdata *L, en_dialect dia, const uint8_t *k, size_t n, unsigned off, en_wp *w)
{
    clarus_buf b = CLARUS_BUF_INIT;
    size_t at[KEY_MAX + 1], stem_n = n;
    const ending *clitic = NULL;
    int rc;

    if (clarus_lts_rulesets(L) <= 0) return 0;
    if (n > 3 && memchr(k, '\'', n) != NULL) {
        for (size_t e = 0; e < 8; e++) {
            size_t ns = strlen(endings[e].spelt);
            if (n > ns + 1 && memcmp(k + n - ns, endings[e].spelt, ns) == 0 &&
                !(endings[e].kind == 4 && (k[n - 2] != 's' || n < 4 || strchr("saiou", k[n - 3]) == NULL))) {
                clitic = &endings[e];
                stem_n = n - ns;
                break;
            }
        }
    }
    rc = clarus_lts_run_at(L, 0, k, stem_n, 0, &b, at);
    if (rc == 0 && !(off & EN_CV_VRV))
        rc = vowel_before_r(k, stem_n, &b, at);
    if (rc == 0 && !out_has_nucleus(&b))
        rc = give_nucleus(L, k, stem_n, &b, at);
    if (rc == 0)
        rc = b.len > 0 && en_wp_parse(w, b.p, b.len) == 0 ? 1 : 0;
    else if (rc == CLARUS_E_LIMIT)
        rc = 0;
    if (rc == 1) {
        /* Keep only the last primary stress emitted by per-letter LTS rules; demote earlier ones
           to secondary stress. */
        int last = -1;
        for (int i = 0; i < w->n; i++)
            if (w->st[i] == 1) last = i;
        for (int i = 0; i < w->n; i++)
            if (w->st[i] == 1 && i != last) w->st[i] = 2;
        if (clitic != NULL && !apply_ending_kind(w, dia, clitic, k, n))
            rc = 0;
    }
    clarus_buf_free(&b);
    return rc;
}

/* ---- the whole ---------------------------------------------------------------------------------- */

static size_t extract_word_key(const clarus_langdata *L, const uint8_t *letters, size_t n,
                               uint8_t *k, bool keep_final_apos)
{
    size_t m = 0;

    for (size_t i = 0; i < n && m < KEY_MAX; i++) {
        uint8_t c = letters[i];
        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || c == '\'')
            k[m++] = c;
    }
    while (m > 0 && k[0] == '\'') {
        if (m >= 2 && ((L != NULL && clarus_lex_words(L) > 0 && clarus_lex_has(L, k, m)) ||
                       (m == 3 && memcmp(k, "'em", 3) == 0) ||
                       (m == 6 && memcmp(k, "'cause", 6) == 0)))
            break;
        memmove(k, k + 1, --m);
    }
    if (!keep_final_apos) {
        while (m > 0 && k[m - 1] == '\'' && !(m >= 2 && k[m - 2] == 's')) {
            if (m >= 3 && ((L != NULL && clarus_lex_words(L) > 0 && clarus_lex_has(L, k, m)) ||
                           (m >= 4 && memcmp(k + m - 3, "in'", 3) == 0)))
                break;
            m--;
        }
    }
    return m;
}

int en_word_pron(const clarus_langdata *L, en_dialect dia, const uint8_t *letters, size_t n,
                 unsigned off, unsigned mode, clarus_buf *out, int *source)
{
    static const char *const digit_words[10] = {
        "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine"
    };
    uint8_t k[KEY_MAX];
    size_t m = 0;
    en_wp w;
    int rc = 0, src = EN_WS_NONE;

    if (n == 1 && letters[0] >= '0' && letters[0] <= '9') {
        const char *dw = digit_words[letters[0] - '0'];
        m = strlen(dw);
        memcpy(k, dw, m);
    } else {
        m = extract_word_key((mode & EN_WM_NO_LEXICON) ? NULL : L, letters, n, k, false);
    }
    if (m == 0) return CLARUS_E_DATA;
    if (dia == EN_GB && !(off & EN_CV_GB_RAW))
        off |= EN_CV_GB_OFF;
    if (!(mode & EN_WM_NO_LEXICON)) {
        if ((rc = lex_word(L, k, m, off, &w)) != 0) src = EN_WS_LEXICON;
        else if (m == 3 && memcmp(k, "'em", 3) == 0 && en_wp_parse(&w, (const uint8_t *)".0xm", 4) == 0)
            src = EN_WS_LEXICON;
        else if (m == 6 && memcmp(k, "'cause", 6) == 0 && en_wp_parse(&w, (const uint8_t *)".0kxz", 5) == 0)
            src = EN_WS_LEXICON;
        else if ((rc = by_ending(L, dia, k, m, off, &w, 1, false)) != 0) src = EN_WS_ENDING;
        else if ((rc = by_prefix(L, dia, k, m, off, &w, 0)) != 0) src = EN_WS_PREFIX;
        else if ((rc = by_compound(L, dia, k, m, off, &w)) != 0) src = EN_WS_COMPOUND;
        else if ((rc = by_ending(L, dia, k, m, off, &w, 1, true)) != 0) src = EN_WS_ENDING;
        if (rc < 0) return rc;
    }
    if (src == EN_WS_NONE) {
        if ((rc = by_rules(L, dia, k, m, off, &w)) < 0) return rc;
        src = EN_WS_RULES;
        if (rc == 0 || !wp_has_nucleus(&w)) {
            /* no spelling leaves the word stage without a vowel: one the rules could not give
               one is named letter by letter */
            if ((rc = by_letters(L, k, m, &w)) <= 0) return rc < 0 ? rc : CLARUS_E_DATA;
            src = EN_WS_LETTERS;
        }
    }
    en_wp_stress(&w);
    if (!(mode & EN_WM_NO_RULES))
        en_wp_rules(&w, dia, k, m, off);
    else
        en_wp_syllabify(&w, off);
    if (source != NULL) *source = src;
    return en_wp_print(&w, out);
}

/* ---- function words ----------------------------------------------------------------------------- */

/* Return true if `s` matches `f` with post-tonic reduced vowel syncope (Hooper 1978: schwa between
   consonant and liquid before unstressed vowel, excluding pre-/n/ and R before -ing) or final
   syllabic `-n't` reduction after vowel/r (quirk-1985 ch. 3). Elided `R` leaves consonant `r`. */
static bool syncopated(const en_wp *f, const en_wp *s, bool nt_written)
{
    int prim = -1;

    for (int i = 0; i < f->n && prim < 0; i++)
        if (en_is_nucleus(f->ph[i]) && f->st[i] == 1)
            prim = i;
    if (prim < 0)
        return false;
    for (int i = prim + 1; i < f->n; i++) {
        uint8_t c[EN_W_MAX];
        int m = 0;

        bool unst1 = i + 1 < f->n && en_is_nucleus(f->ph[i + 1]) && f->st[i + 1] == 0;
        bool unst2 = i + 2 < f->n && en_is_nucleus(f->ph[i + 2]) && f->st[i + 2] == 0;
        bool ing = i + 3 == f->n && f->ph[i + 2] == 'G';     /* the vowel after is -ing's */
        bool hooper = !en_is_nucleus(f->ph[i - 1]) &&
                      ((f->ph[i] == 'R' && unst1 && !ing) ||
                       (strchr("xX", f->ph[i]) != NULL && i + 1 < f->n &&
                        strchr("rl", f->ph[i + 1]) != NULL && unst2));
        bool nt = nt_written && strchr("xX", f->ph[i]) != NULL && i + 3 == f->n && f->ph[i + 1] == 'n' &&
                  f->ph[i + 2] == 't' && (f->ph[i - 1] == 'r' || en_is_nucleus(f->ph[i - 1]));

        if (!en_is_nucleus(f->ph[i]) || f->st[i] != 0 || !(hooper || nt))
            continue;
        for (int j = 0; j < f->n; j++)
            if (j != i) c[m++] = f->ph[j];
            else if (f->ph[j] == 'R') c[m++] = 'r';
        if (m == s->n && memcmp(c, s->ph, (size_t)m) == 0)
            return true;
    }
    return false;
}

/* Compare single-vowel-variant lexicon readings using systematic vowel preference pairs (`A` -> `e`
   before `r`, `x` -> `X` after dialect rules). Returns 1 if reading `b` is preferred over `a`, else 0. */
static int vowel_preferred(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off,
                           const en_wp *a, const en_wp *b)
{
    static const char pairs[][2] = {
        { 'A', 'e' }, { 'x', 'X' },
    };
    en_wp ra = *a, rb = *b;
    int at = -1;

    (void)L;
    en_wp_stress(&ra);
    en_wp_rules(&ra, EN_US, k, n, off);
    en_wp_stress(&rb);
    en_wp_rules(&rb, EN_US, k, n, off);
    if (ra.n != rb.n)
        return 0;
    for (int i = 0; i < ra.n; i++)
        if (ra.ph[i] != rb.ph[i]) {
            if (at >= 0 || !en_is_nucleus(ra.ph[i]) || !en_is_nucleus(rb.ph[i]))
                return 0;
            at = i;
        }
    if (at < 0)
        return 0;
    for (size_t p = 0; p < sizeof pairs / sizeof pairs[0]; p++)
        if (ra.ph[at] == (uint8_t)pairs[p][0] && rb.ph[at] == (uint8_t)pairs[p][1] &&
            (p != 0 || (at + 1 < ra.n && ra.ph[at + 1] == 'r')))
            return 1;
    return 0;
}

/* Select primary lexicon reading, applying syncope (EN_CV_SYNCOPE) and vowel preference
   (EN_CV_VARIANT) unless masked in `off`. */
static int full_reading(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off, en_wp *w)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int nv = clarus_lex_lookup(L, k, n, 0, &b, NULL), pick = -1;

    if (nv <= 0) {
        clarus_buf_free(&b);
        return 0;
    }
    for (int i = 0; i < nv && pick < 0; i++) {
        en_wp t;
        b.len = 0;
        if (clarus_lex_lookup(L, k, n, i, &b, NULL) <= 0 || en_wp_parse(&t, b.p, b.len) != 0)
            continue;
        for (int j = 0; j < t.n; j++)
            if (t.st[j] == 1) { pick = i; break; }
    }
    b.len = 0;
    if (clarus_lex_lookup(L, k, n, pick < 0 ? 0 : pick, &b, NULL) <= 0 || en_wp_parse(w, b.p, b.len) != 0) {
        clarus_buf_free(&b);
        return 0;
    }
    if (!(off & EN_CV_SYNCOPE))
        for (int i = 0; i < nv; i++) {
            en_wp t;
            b.len = 0;
            if (i == pick || clarus_lex_lookup(L, k, n, i, &b, NULL) <= 0 || en_wp_parse(&t, b.p, b.len) != 0)
                continue;
            if (syncopated(w, &t, n >= 3 && k[n - 3] == 'n' && k[n - 2] == '\'' && k[n - 1] == 't')) {
                *w = t;
                break;
            }
        }
    if (!(off & EN_CV_VARIANT) && nv >= 2)
        for (int i = 0; i < nv; i++) {
            en_wp t;
            b.len = 0;
            if (i == pick || clarus_lex_lookup(L, k, n, i, &b, NULL) <= 0 || en_wp_parse(&t, b.p, b.len) != 0)
                continue;
            if (vowel_preferred(L, k, n, off, w, &t))
                *w = t;
        }
    clarus_buf_free(&b);
    return 1;
}

int en_full_reading(const clarus_langdata *L, const uint8_t *k, size_t n, en_wp *w)
{
    return full_reading(L, k, n, 0, w);
}

bool en_lex_weak(const clarus_langdata *L, const uint8_t *k, size_t n)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int nv = clarus_lex_lookup(L, k, n, 0, &b, NULL);
    bool weak = false;

    for (int i = 0; i < nv && !weak; i++) {
        en_wp t;
        bool stressed = false, reduced = false;
        b.len = 0;
        if (clarus_lex_lookup(L, k, n, i, &b, NULL) <= 0 || en_wp_parse(&t, b.p, b.len) != 0)
            continue;
        for (int j = 0; j < t.n; j++)
            if (en_is_nucleus(t.ph[j])) {
                stressed = stressed || t.st[j] != 0;
                reduced = reduced || strchr("xXR", t.ph[j]) != NULL;
            }
        weak = reduced && !stressed;
    }
    clarus_buf_free(&b);
    return weak;
}

uint8_t en_wp_vowel(const en_wp *w)
{
    uint8_t v = 0;

    for (int i = 0; i < w->n; i++)
        if (en_is_nucleus(w->ph[i])) {
            if (v != 0) return 0;
            v = w->ph[i];
        }
    return v;
}

/* Convert a monosyllable's full reading to its weak form (roach-2009 ch. 12; Flemming & Johnson
   2007): vowel + r collapses to R, I reduces to X, other full vowels reduce to x. Stress and
   vowel-final sandhi (the, to, a) are handled later in en_sandhi. */
bool en_wp_weaken(en_wp *w)
{
    int v = -1;

    if (en_wp_vowel(w) == 0) return false;
    for (int i = 0; i < w->n; i++)
        if (en_is_nucleus(w->ph[i])) v = i;
    if (w->ph[v] == 'x' || w->ph[v] == 'X' || w->ph[v] == 'R') return true;
    if (v + 1 < w->n && w->ph[v + 1] == 'r') {
        w->ph[v] = 'R';
        memmove(w->ph + v + 1, w->ph + v + 2, (size_t)(w->n - v - 2));
        memmove(w->st + v + 1, w->st + v + 2, (size_t)(w->n - v - 2));
        memmove(w->syl + v + 1, w->syl + v + 2, (size_t)(w->n - v - 2));
        memmove(w->part + v + 1, w->part + v + 2, (size_t)(w->n - v - 2));
        memmove(w->join + v + 1, w->join + v + 2, (size_t)(w->n - v - 2));
        w->n--;
    } else {
        w->ph[v] = w->ph[v] == 'I' ? 'X' : 'x';
    }
    return true;
}

/* ---- the hook ----------------------------------------------------------------------------------- */

int en_words_ready(const clarus_langdata *d)
{
    if (d == NULL) return CLARUS_E_DATA;
    return clarus_lex_words(d) > 0 && clarus_lts_rulesets(d) > 0 ? 0 : CLARUS_E_DATA;
}

/* The symbols of a parsed pronunciation, as en_wp holds them. */
static int wp_of_pron(const clarus_langdata *L, const clarus_pron *p, en_wp *w)
{
    memset(w, 0, sizeof *w);
    for (uint16_t s = 0; s < p->nsyl; s++)
        for (uint16_t j = 0; j < p->syl[s].nphone; j++) {
            uint16_t id = p->phone[p->syl[s].phone0 + j];
            uint8_t c;

            if (id >= L->inv.nphoneme || w->n >= EN_W_MAX) return -1;
            c = (uint8_t)L->inv.phoneme[id].sym[0];
            w->ph[w->n] = c;
            w->syl[w->n] = (uint8_t)(j == 0);
            w->st[w->n] = EN_W_CONS;
            if (en_is_nucleus(c)) {
                uint8_t mk = p->mark != NULL ? p->mark[p->syl[s].phone0 + j] : CLARUS_PRON_UNMARKED;
                w->st[w->n] = mk == CLARUS_PRON_UNMARKED ? 0 : mk;
            }
            w->n++;
        }
    return w->n > 0 ? 0 : -1;
}

/* Normalize syllable boundaries on a user-supplied pronunciation annotation so every syllable holds
   exactly one vowel nucleus (joining vowelless syllables to neighbors and splitting multi-nucleus
   syllables before each extra nucleus). */
static void given_syllables(en_wp *w)
{
    bool has = false, seen = false;
    int start = 0;

    for (int i = 0; i < w->n; i++) {
        if (i == 0 || w->syl[i]) has = false;
        if (en_is_nucleus(w->ph[i])) {
            if (has) w->syl[i] = 1;                 /* a second nucleus begins a syllable */
            has = true;
        }
    }
    for (int i = 1; i <= w->n; i++) {
        bool nuc = false;

        if (i < w->n && !w->syl[i])
            continue;
        for (int j = start; j < i; j++)
            nuc = nuc || en_is_nucleus(w->ph[j]);
        if (!nuc && seen) {
            w->syl[start] = 0;                      /* joins the one before */
        } else if (!nuc && i < w->n) {
            w->syl[i] = 0;                          /* none before it: joins the one after */
            continue;
        }
        seen = seen || nuc;
        start = i;
    }
    if (w->n > 0) w->syl[0] = 1;
}

static int set_from_text(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *s, size_t n)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_pron p;
    int rc = clarus_pron_parse_as(L, CLARUS_PRON_REPORT, s, n, &p, clarus_front_arena(fe));

    if (rc < 0) return rc;
    if (rc == 0) return CLARUS_E_INTERNAL;
    return clarus_front_set_pron(fe, u, word, &p);
}

/* True if the preceding word in the same phrase ends in vowel + t/d (flap environment for en_sandhi),
   matching en_sandhi's pause, annotation, and double-flap guards. */
static bool after_flap(const clarus_langdata *L, const clarus_stretch *u, uint32_t word)
{
    const clarus_word *pv;
    uint32_t p0, p1;
    uint8_t a, b;

    if (word == 0 || word >= u->nword || u->word[word - 1].phrase != u->word[word].phrase ||
        u->word[word].nbrk_before != 0)
        return false;
    pv = &u->word[word - 1];
    if ((pv->flags & CLARUS_W_PRON) != 0 || pv->nsyl == 0 || (uint32_t)pv->syl0 + pv->nsyl > u->nsyl)
        return false;
    p0 = u->syl[pv->syl0].phone0;
    p1 = (uint32_t)u->syl[pv->syl0 + pv->nsyl - 1].phone0 + u->syl[pv->syl0 + pv->nsyl - 1].nphone;
    if (p1 < p0 + 2 || p1 > u->nphone || u->phone[p1 - 1].ph >= L->inv.nphoneme ||
        u->phone[p1 - 2].ph >= L->inv.nphoneme)
        return false;
    if (p1 >= p0 + 3 && u->phone[p1 - 3].ph < L->inv.nphoneme &&
        L->inv.phoneme[u->phone[p1 - 3].ph].sym[0] == 'F')
        return false;
    a = (uint8_t)L->inv.phoneme[u->phone[p1 - 2].ph].sym[0];
    b = (uint8_t)L->inv.phoneme[u->phone[p1 - 1].ph].sym[0];
    return en_is_nucleus(a) && strchr("NML", a) == NULL && (b == 't' || b == 'd');
}

/* Pronounce a closed-class word assigned `reduced` or `weak` level by en_phrase (full reading if
   `weak`, reduced weak form if `reduced`). Returns 1 if written to *out, 0 to fall through, or < 0. */
static int function_word(clarus_front *fe, const clarus_stretch *u, uint32_t word, const uint8_t *letters,
                         size_t n, clarus_buf *out)
{
    const clarus_langdata *L = clarus_front_data(fe);
    int32_t reduced = 0, weak = 0;
    uint8_t k[KEY_MAX], cls = 0;
    uint16_t attr = 0;
    size_t m = 0;
    en_wp w;

    if (word >= u->nword || (u->word[word].flags & CLARUS_W_LETTER) != 0 ||
        clarus_langdata_code(L, "w_accent", "reduced", &reduced) != 0 ||
        clarus_langdata_code(L, "w_accent", "weak", &weak) != 0)
        return 0;
    if (u->word[word].accent != reduced && u->word[word].accent != weak)
        return 0;
    m = extract_word_key(L, letters, n, k, true);
    if (m == 0)
        return 0;
    if (m == 3 && memcmp(k, "'em", 3) == 0) {
        if (en_wp_parse(&w, (const uint8_t *)".0xm", 4) != 0)
            return 0;
    } else if (m == 6 && memcmp(k, "'cause", 6) == 0) {
        if (en_full_reading(L, k, m, &w) != 1 &&
            en_wp_parse(&w, (const uint8_t *)".0kxz", 5) != 0)
            return 0;
    } else {
        if (en_full_reading(L, k, m, &w) != 1)
            return 0;
        en_wp_stress(&w);
    }
    en_wp_rules(&w, en_dialect_of(fe), k, m, 0);
    if (en_dialect_of(fe) == EN_US && after_flap(L, u, word) && w.n >= 2 && w.ph[0] == 'h' &&
        en_is_nucleus(w.ph[1]) && en_func_lookup_pack(L, k, m, &cls, &attr, NULL) &&
        (attr & EN_A_WEAK) != 0 &&
        (cls == EN_C_PRO_SUBJ || cls == EN_C_PRO_OBJ || cls == EN_C_HER || cls == EN_C_POSS ||
         (cls == EN_C_HAVE && u->word[word].accent == reduced))) {
        /* drop initial /h/ in a weak/reduced pronoun or reduced "have" after word-final t/d so en_sandhi can flap */
        memmove(w.ph, w.ph + 1, (size_t)(w.n - 1));
        memmove(w.st, w.st + 1, (size_t)(w.n - 1));
        memmove(w.syl, w.syl + 1, (size_t)(w.n - 1));
        memmove(w.part, w.part + 1, (size_t)(w.n - 1));
        memmove(w.join, w.join + 1, (size_t)(w.n - 1));
        w.n--;
        w.syl[0] = 1;
        w.join[0] = 0;
    }
    if (u->word[word].accent == reduced)
        (void)en_wp_weaken(&w);
    else if (w.n >= 3 && w.ph[w.n - 1] == 'd' && w.ph[w.n - 2] == 'n' && en_is_nucleus(w.ph[w.n - 3]) &&
             (word == 0 || u->word[word - 1].phrase != u->word[word].phrase))
        w.n--;      /* drop final /d/ on phrase-initial `and` (weak form, roach-2009 ch. 12) */
    return en_wp_print(&w, out) == 0 ? 1 : CLARUS_E_NOMEM;
}

/* The small letters of word i of the stretch into k (at most KEY_MAX), or 0 if there is none. */
static size_t word_key(const clarus_front *fe, uint32_t i, uint8_t *k)
{
    const uint8_t *s;
    size_t n;
    bool cap;

    if (clarus_front_word_text(fe, i, &s, &n, &cap) != 0)
        return 0;
    return extract_word_key(clarus_front_data(fe), s, n, k, true);
}

static bool key_is(const uint8_t *k, size_t m, const char *w)
{
    return strlen(w) == m && memcmp(k, w, m) == 0;
}

static bool key_ends(const uint8_t *k, size_t m, const char *suf)
{
    size_t n = strlen(suf);

    return m >= n && memcmp(k + m - n, suf, n) == 0;
}

static int find_ph_reading(const en_wp *r, int nr, uint8_t ph)
{
    for (int i = 0; i < nr; i++)
        for (int j = 0; j < r[i].n; j++)
            if (r[i].ph[j] == ph && r[i].st[j] == 1)
                return i;
    for (int i = 0; i < nr; i++)
        for (int j = 0; j < r[i].n; j++)
            if (r[i].ph[j] == ph)
                return i;
    return -1;
}

/* Match s/z voice-alternating noun/verb readings (quirk-1985 appendix I), including -sXz/-zXz plurals. */
static void match_sz(const en_wp *r, int nr, int *noun, int *verb)
{
    for (int i = 0; i < nr; i++)
        for (int j = 0; j < nr; j++)
            if (*noun < 0 && r[i].n == r[j].n && r[i].n > 1 && r[i].ph[r[i].n - 1] == 's' &&
                r[j].ph[r[j].n - 1] == 'z' && memcmp(r[i].ph, r[j].ph, (size_t)r[i].n - 1) == 0)
                *noun = i, *verb = j;
    if (*noun < 0) {
        for (int pass = 0; pass < 2 && *noun < 0; pass++) {
            uint8_t pref = pass == 0 ? 'X' : 'x';
            for (int i = 0; i < nr; i++)
                for (int j = 0; j < nr; j++)
                    if (*noun < 0 && r[i].n == r[j].n && r[i].n >= 4 &&
                        r[i].ph[r[i].n - 1] == 'z' && r[j].ph[r[j].n - 1] == 'z' &&
                        r[i].ph[r[i].n - 2] == pref && r[j].ph[r[j].n - 2] == pref &&
                        r[i].ph[r[i].n - 3] == 's' && r[j].ph[r[j].n - 3] == 'z' &&
                        memcmp(r[i].ph, r[j].ph, (size_t)r[i].n - 3) == 0)
                        *noun = i, *verb = j;
        }
    }
}

/* Match 2-syllable stress-shift readings: noun has primary stress on syllable 0; verb has primary
   stress ONLY on syllable 1 (`st[n0] != 1 && st[n1] == 1`). */
static void match_stress_shift(const en_wp *r, int nr, int *noun, int *verb)
{
    for (int i = 0; i < nr; i++) {
        int n0 = -1, n1 = -1;

        for (int j = 0; j < r[i].n; j++)
            if (en_is_nucleus(r[i].ph[j])) {
                if (n0 < 0) n0 = j;
                else { n1 = j; break; }
            }
        if (n1 < 0)
            continue;
        if (*noun < 0 && r[i].st[n0] == 1)
            *noun = i;
        if (*verb < 0 && r[i].st[n0] != 1 && r[i].st[n1] == 1)
            *verb = i;
    }
}

/* Match -ate noun/adj vs verb readings: noun/adj ends in unstressed x/X, verb ends in 2-stressed e. */
static void match_ate(const en_wp *r, int nr, int *noun, int *verb)
{
    for (int i = 0; i < nr; i++) {
        int last = -1;

        for (int j = 0; j < r[i].n; j++)
            if (en_is_nucleus(r[i].ph[j]))
                last = j;
        if (last < 0)
            continue;
        if (*noun < 0 && r[i].st[last] == 0 && (r[i].ph[last] == 'x' || r[i].ph[last] == 'X'))
            *noun = i;
        if (*verb < 0 && r[i].st[last] == 2 && r[i].ph[last] == 'e')
            *verb = i;
    }
}

/* True if word `k[0..m)` is an inverted subject-aux verb opener (do/modal/non-be-have *n't). */
static bool is_inv_aux(const clarus_langdata *L, const uint8_t *k, size_t m)
{
    static const char *const be_have_nt[] = {
        "aren't", "hadn't", "hasn't", "haven't", "isn't", "wasn't", "weren't"
    };
    uint8_t cls = 0;
    uint16_t attr = 0;

    if (m == 0)
        return false;
    if (en_func_lookup_pack(L, k, m, &cls, &attr, NULL))
        return cls == EN_C_DO || cls == EN_C_MODAL;
    return key_ends(k, m, "n't") &&
           find_sorted(k, m, be_have_nt, sizeof be_have_nt / sizeof be_have_nt[0]) < 0;
}

/* True if word `k[0..m)` is an inverted perfect/passive auxiliary (have/be or its -n't form). */
static bool is_inv_perf(const clarus_langdata *L, const uint8_t *k, size_t m)
{
    static const char *const be_have_nt[] = {
        "aren't", "hadn't", "hasn't", "haven't", "isn't", "wasn't", "weren't"
    };
    uint8_t cls = 0;
    uint16_t attr = 0;

    if (m == 0)
        return false;
    if (en_func_lookup_pack(L, k, m, &cls, &attr, NULL))
        return cls == EN_C_HAVE || cls == EN_C_BE || cls == EN_C_BE_SG;
    return find_sorted(k, m, be_have_nt, sizeof be_have_nt / sizeof be_have_nt[0]) >= 0;
}

static bool is_pure_verb(const clarus_langdata *L, const uint8_t *s, size_t n)
{
    const clarus_pk_dirent *e = L != NULL ? clarus_pack_find(&L->pack, "table/verbs") : NULL;
    const clarus_pk_table *t;
    const uint8_t *f;
    size_t len = 0;
    int row;

    if (e == NULL || n == 0)
        return false;
    t = (const clarus_pk_table *)clarus_pack_data(&L->pack, e);
    if (t == NULL)
        return false;
    row = clarus_pk_table_find(t, e->size, s, n);
    if (row < 0)
        return false;
    f = clarus_pk_table_cell(t, e->size, (uint32_t)row, 1, &len);
    return f != NULL && len == 4 && memcmp(f, "verb", 4) == 0;
}

static bool prev2_is_det(const clarus_langdata *L, const clarus_front *fe, uint32_t i)
{
    uint8_t k[KEY_MAX], cls = 0;
    uint16_t attr = 0;
    size_t n = word_key(fe, i, k);

    return n != 0 && en_func_lookup_pack(L, k, n, &cls, &attr, NULL) &&
           (cls == EN_C_ART || cls == EN_C_POSS || cls == EN_C_HER || cls == EN_C_DEM ||
            cls == EN_C_QUANT || cls == EN_C_PREP || cls == EN_C_PREP_LONG);
}

static bool is_plural_subj(const uint8_t *s, size_t n)
{
    static const char *const irreg[] = { "children", "men", "people", "police", "women" };

    if (find_sorted(s, n, irreg, sizeof irreg / sizeof irreg[0]) >= 0)
        return true;
    return n >= 3 && s[n - 1] == 's' && s[n - 2] != 's';
}

static bool is_indef_sg(const uint8_t *k, size_t m)
{
    static const char *const tbl[] = {
        "anybody", "anything", "everybody", "everyone", "nobody", "nothing", "somebody", "someone", "something"
    };

    return find_sorted(k, m, tbl, sizeof tbl / sizeof tbl[0]) >= 0;
}

static bool is_subj_pron(const uint8_t *k, size_t m)
{
    static const char *const tbl[] = { "he", "i", "it", "she", "they", "we", "you" };

    return find_sorted(k, m, tbl, sizeof tbl / sizeof tbl[0]) >= 0;
}

static bool live_adj_prev(const clarus_langdata *L, const uint8_t *pk, size_t np, size_t nn)
{
    uint8_t pc = 0;
    uint16_t pa = 0;

    if (en_func_lookup_pack(L, pk, np, &pc, &pa, NULL) &&
        (pc == EN_C_ART || pc == EN_C_POSS || pc == EN_C_HER || pc == EN_C_DEM ||
         pc == EN_C_PREP || pc == EN_C_PREP_LONG || pc == EN_C_LIGHT))
        return true;
    if (key_ends(pk, np, "'s") || key_is(pk, np, "went"))
        return true;
    return nn == 0 && (key_is(pk, np, "not") || key_is(pk, np, "quite") || key_is(pk, np, "still") ||
                       key_is(pk, np, "very") || key_ends(pk, np, "ed"));
}

static bool is_up_down(const uint8_t *nk, size_t nn)
{
    return nn != 0 && (key_is(nk, nn, "up") || key_is(nk, nn, "down"));
}

static bool has_past_cue(const clarus_front *fe, const clarus_stretch *u, uint32_t word)
{
    static const char *const time_units[] = {
        "friday", "monday", "month", "night", "saturday", "summer", "sunday",
        "thursday", "time", "tuesday", "wednesday", "week", "winter", "year"
    };
    uint32_t ph = u->word[word].phrase;

    for (uint32_t j = 0; j < u->nword; j++) {
        uint8_t wk[KEY_MAX];
        size_t nw;

        if (u->word[j].phrase != ph)
            continue;
        nw = word_key(fe, j, wk);
        if (key_is(wk, nw, "ago") || key_is(wk, nw, "already") ||
            key_is(wk, nw, "previously") || key_is(wk, nw, "yesterday"))
            return true;
        if (key_is(wk, nw, "last") && j + 1 < u->nword && u->word[j + 1].phrase == ph) {
            uint8_t nk2[KEY_MAX];
            size_t nn2 = word_key(fe, j + 1, nk2);
            if (find_sorted(nk2, nn2, time_units, sizeof time_units / sizeof time_units[0]) >= 0)
                return true;
        }
    }
    return false;
}

static bool read_adverb(const uint8_t *k, size_t m)
{
    static const char *const advs[] = {
        "already", "also", "earlier", "even", "first", "just", "later", "never", "once", "soon", "then"
    };

    return find_sorted(k, m, advs, sizeof advs / sizeof advs[0]) >= 0 || (m >= 4 && key_ends(k, m, "ly"));
}

/* Select reading index for one of the 11 closed segmental homograph families, or -1 for default. */
static int pick_segmental(int id, bool is_pl, const clarus_front *fe, const clarus_stretch *u, uint32_t word,
                          uint32_t pword, const uint8_t *pk, size_t np, const uint8_t *nk, size_t nn,
                          en_hg hg, bool inv_aux, const en_wp *r, int nr)
{
    enum { SEG_BASS, SEG_BOW, SEG_DOVE, SEG_LEAD, SEG_LIVE, SEG_READ, SEG_ROW, SEG_SOW, SEG_TEAR, SEG_WIND, SEG_WOUND };
    static const uint8_t noun_v[] = { 'A', 'o', 'H', 'i', 'Y', 'i', 'o', 'W', 'I', 'I', 'u' };
    static const uint8_t verb_v[] = { 'e', 'W', 'o', 'i', 'I', 'i', 'o', 'o', 'E', 'Y', 'u' };
    static const char *const bass_music[] = {
        "acoustic", "amp", "audio", "band", "baritone", "boost", "clef", "deep", "double", "drum",
        "drums", "electric", "guitar", "heavy", "jazz", "low", "notes", "play", "played", "playing",
        "plays", "rock", "singer", "solo", "speaker", "speakers", "tone", "tones", "treble",
        "upright", "voice", "voices"
    };
    static const char *const bass_fish[] = {
        "black", "catch", "catching", "dinner", "eat", "fish", "fishing", "freshwater", "grilled",
        "lake", "largemouth", "river", "sea", "smallmouth", "striped", "trout"
    };
    static const char *const lead_role[] = {
        "actor", "actress", "cast", "character", "guitarist", "part", "position", "role", "singer",
        "singers", "vocals"
    };
    static const char *const lead_metal[] = {
        "acid", "alloy", "alloys", "apron", "aprons", "ballast", "balloon", "balloons", "boots",
        "bullet", "bullets", "exposure", "foil", "glass", "level", "levels", "lined", "ore", "ores",
        "oxide", "paint", "paints", "pencil", "pencils", "pipe", "pipes", "piping", "plate", "plates",
        "poison", "poisoning", "sheeting", "shield", "shielding", "shot", "sinker", "sinkers",
        "smelting", "solder", "weight", "weights", "wire"
    };
    static const char *const bow_adj[] = {
        "curtain", "deep", "final", "formal", "graceful", "low", "polite", "quick", "short", "slight"
    };
    static const char *const row_bad[] = {
        "bitter", "blazing", "domestic", "family", "fierce", "heated", "huge", "loud", "terrible",
        "ugly", "violent"
    };
    static const char *const row_verbs[] = {
        "cause", "caused", "had", "have", "having", "made", "make", "pick", "picked", "start",
        "started", "what"
    };
    static const char *const dove_prep[] = {
        "back", "deep", "down", "for", "headfirst", "in", "into", "off", "out", "over", "through", "under"
    };
    static const char *const wound_det[] = {
        "a", "an", "around", "back", "down", "her", "his", "into", "it", "its", "my", "onto", "our",
        "the", "their", "them", "through", "up"
    };
    static const char *const wound_adj[] = {
        "bad", "bullet", "deep", "fatal", "gunshot", "knife", "old", "open", "stab"
    };
    const clarus_langdata *L = clarus_front_data(fe);
    uint8_t pc = 0, nc = 0;
    uint16_t pa = 0, na = 0;

    switch (id) {
    case SEG_BASS:
        if (find_sorted(pk, np, bass_fish, sizeof bass_fish / sizeof bass_fish[0]) >= 0 ||
            find_sorted(nk, nn, bass_fish, sizeof bass_fish / sizeof bass_fish[0]) >= 0)
            return find_ph_reading(r, nr, 'A');
        for (uint32_t j = word > 2 ? word - 2 : 0; j <= word + 2 && j < u->nword; j++) {
            uint8_t wk[KEY_MAX];
            size_t nw;
            if (j == word || u->word[j].phrase != u->word[word].phrase) continue;
            nw = word_key(fe, j, wk);
            if (find_sorted(wk, nw, bass_music, sizeof bass_music / sizeof bass_music[0]) >= 0)
                return find_ph_reading(r, nr, 'e');
        }
        return find_ph_reading(r, nr, 'A');
    case SEG_BOW:
        if (is_pl) {
            if (hg == EN_HG_VERB) return find_ph_reading(r, nr, 'W');
            if (hg == EN_HG_NOUN) return find_ph_reading(r, nr, 'o');
            return -1;
        }
        if (np != 0 && find_sorted(pk, np, bow_adj, sizeof bow_adj / sizeof bow_adj[0]) >= 0)
            return find_ph_reading(r, nr, 'W');
        if (key_is(pk, np, "a") && pword >= 2 && u->word[pword - 2].phrase == u->word[word].phrase) {
            uint8_t pk2[KEY_MAX];
            size_t np2 = word_key(fe, pword - 2, pk2);
            if ((key_is(pk2, np2, "took") || key_is(pk2, np2, "take") || key_is(pk2, np2, "made") ||
                 key_is(pk2, np2, "make") || key_is(pk2, np2, "gave")) && !key_is(nk, nn, "tie"))
                return find_ph_reading(r, nr, 'W');
        }
        if (key_is(nk, nn, "of") && word + 3 < u->nword && u->word[word + 3].phrase == u->word[word].phrase) {
            uint8_t nk2[KEY_MAX], nk3[KEY_MAX];
            size_t nn2 = word_key(fe, word + 2, nk2), nn3 = word_key(fe, word + 3, nk3);
            if ((key_is(nk2, nn2, "the") || key_is(nk2, nn2, "a")) &&
                (key_is(nk3, nn3, "boat") || key_is(nk3, nn3, "ship") || key_is(nk3, nn3, "vessel")))
                return find_ph_reading(r, nr, 'W');
        }
        return find_ph_reading(r, nr, hg == EN_HG_VERB ? 'W' : 'o');
    case SEG_DOVE:
        if (is_pl)
            return find_ph_reading(r, nr, 'H');
        if (hg == EN_HG_VERB)
            return find_ph_reading(r, nr, 'o');
        if (!inv_aux && hg == EN_HG_NOUN && np != 0 && nn != 0 &&
            (!en_func_lookup_pack(L, pk, np, &pc, &pa, NULL) || pc == EN_C_PRO_SUBJ) &&
            find_sorted(nk, nn, dove_prep, sizeof dove_prep / sizeof dove_prep[0]) >= 0 &&
            (pword < 2 || u->word[pword - 2].phrase != u->word[word].phrase ||
             !prev2_is_det(L, fe, pword - 2)))
            return find_ph_reading(r, nr, 'o');
        return find_ph_reading(r, nr, 'H');
    case SEG_LEAD:
        if (nn != 0 && find_sorted(nk, nn, lead_role, sizeof lead_role / sizeof lead_role[0]) >= 0)
            return find_ph_reading(r, nr, 'i');
        if ((np != 0 && (key_is(pk, np, "heavy") || key_is(pk, np, "molten") ||
                         key_is(pk, np, "solid") || key_is(pk, np, "pure") ||
                         key_is(pk, np, "sheet") || key_is(pk, np, "metallic"))) ||
            (nn != 0 && find_sorted(nk, nn, lead_metal, sizeof lead_metal / sizeof lead_metal[0]) >= 0) ||
            (nn == 0 && (key_is(pk, np, "of") || key_is(pk, np, "from"))))
            return find_ph_reading(r, nr, 'E');
        return find_ph_reading(r, nr, 'i');
    case SEG_READ:
        if (is_pl)
            return find_ph_reading(r, nr, 'i');
        if (!inv_aux && (hg == EN_HG_PAST || key_is(pk, np, "he") || key_is(pk, np, "she") ||
                         key_is(pk, np, "it")))
            return find_ph_reading(r, nr, 'E');
        if (!inv_aux && pword >= 2 && u->word[pword - 2].phrase == u->word[word].phrase &&
            read_adverb(pk, np)) {
            uint8_t pk2[KEY_MAX];
            size_t np2 = word_key(fe, pword - 2, pk2);
            bool blocked = pword >= 3 && u->word[pword - 3].phrase == u->word[word].phrase;
            if (blocked) {
                uint8_t pk3[KEY_MAX];
                size_t np3 = word_key(fe, pword - 3, pk3);
                blocked = is_inv_aux(L, pk3, np3) || key_is(pk3, np3, "to");
            }
            if (!blocked && (key_is(pk2, np2, "he") || key_is(pk2, np2, "she") || key_is(pk2, np2, "it") ||
                             key_is(pk, np, "already") || key_is(pk, np, "once")))
                return find_ph_reading(r, nr, 'E');
        }
        if (!inv_aux && key_is(pk, np, "who") && nn != 0 &&
            (pword <= 1 || u->word[pword - 2].phrase != u->word[word].phrase))
            return find_ph_reading(r, nr, 'E');
        if (!inv_aux && (hg == EN_HG_NOUN || (hg == EN_HG_VERB && !is_plural_subj(pk, np))) &&
            np != 0 && nn != 0 && memchr(pk, '\'', np) == NULL &&
            (!en_func_lookup_pack(L, pk, np, &pc, &pa, NULL) || is_indef_sg(pk, np)) &&
            en_func_lookup_pack(L, nk, nn, &nc, &na, NULL) &&
            (nc == EN_C_ART || nc == EN_C_POSS || nc == EN_C_HER || nc == EN_C_DEM ||
             nc == EN_C_PRO_IT || nc == EN_C_PRO_OBJ || nc == EN_C_REFL) &&
            (pword < 2 || u->word[pword - 2].phrase != u->word[word].phrase ||
             !prev2_is_det(L, fe, pword - 2)))
            return find_ph_reading(r, nr, 'E');
        if (!inv_aux && (hg == EN_HG_VERB || hg == EN_HG_NONE) && !key_is(pk, np, "to") &&
            !(np != 0 && en_func_lookup_pack(L, pk, np, &pc, &pa, NULL) &&
              (pc == EN_C_DO || pc == EN_C_MODAL)) &&
            has_past_cue(fe, u, word))
            return find_ph_reading(r, nr, 'E');
        return find_ph_reading(r, nr, 'i');
    case SEG_LIVE:
        if (is_pl) {
            if (hg == EN_HG_VERB) return find_ph_reading(r, nr, 'I');
            if (hg == EN_HG_NOUN && np != 0 && nn != 0 && !is_plural_subj(pk, np) &&
                !en_func_lookup_pack(L, pk, np, &pc, &pa, NULL) &&
                (key_is(nk, nn, "here") || key_is(nk, nn, "there") || key_is(nk, nn, "in") ||
                 key_is(nk, nn, "at") || key_is(nk, nn, "on") || key_is(nk, nn, "alone")))
                return find_ph_reading(r, nr, 'I');
            return find_ph_reading(r, nr, 'Y');
        }
        if (hg == EN_HG_VERB)
            return find_ph_reading(r, nr, 'I');
        if (hg == EN_HG_PAST || (np != 0 && live_adj_prev(L, pk, np, nn)) ||
            (key_is(pk, np, "went") && (nn == 0 || key_is(nk, nn, "on") || key_is(nk, nn, "now"))))
            return find_ph_reading(r, nr, 'Y');
        if (nn == 0 || en_func_lookup_pack(L, nk, nn, &nc, &na, NULL))
            return find_ph_reading(r, nr, 'I');
        return find_ph_reading(r, nr, 'Y');
    case SEG_ROW:
        if (is_pl)
            return find_ph_reading(r, nr, 'o');
        if (key_is(nk, nn, "of") || key_is(pk, np, "front") || key_is(pk, np, "back") ||
            key_is(pk, np, "first") || hg == EN_HG_VERB)
            return find_ph_reading(r, nr, 'o');
        if (find_sorted(pk, np, row_bad, sizeof row_bad / sizeof row_bad[0]) >= 0)
            return find_ph_reading(r, nr, 'W');
        if (key_is(pk, np, "a") && pword >= 2 && u->word[pword - 2].phrase == u->word[word].phrase) {
            uint8_t pk2[KEY_MAX];
            size_t np2 = word_key(fe, pword - 2, pk2);
            if (find_sorted(pk2, np2, row_verbs, sizeof row_verbs / sizeof row_verbs[0]) >= 0)
                return find_ph_reading(r, nr, 'W');
        }
        if (pword >= 3 && u->word[pword - 3].phrase == u->word[word].phrase) {
            uint8_t pk2[KEY_MAX], pk3[KEY_MAX];
            size_t np2 = word_key(fe, pword - 2, pk2), np3 = word_key(fe, pword - 3, pk3);
            if (key_is(pk2, np2, "a") && find_sorted(pk3, np3, row_verbs, sizeof row_verbs / sizeof row_verbs[0]) >= 0)
                return find_ph_reading(r, nr, 'W');
        }
        return find_ph_reading(r, nr, 'o');
    case SEG_WIND:
        return find_ph_reading(r, nr, (hg == EN_HG_VERB || is_up_down(nk, nn)) ? 'Y' : 'I');
    case SEG_WOUND:
        if (is_pl)
            return find_ph_reading(r, nr, 'u');
        if (hg == EN_HG_PAST || hg == EN_HG_VERB || is_up_down(nk, nn))
            return find_ph_reading(r, nr, 'W');
        if (!inv_aux && nn != 0 && is_subj_pron(pk, np))
            return find_ph_reading(r, nr, 'W');
        if (!inv_aux && nn != 0 &&
            find_sorted(nk, nn, wound_det, sizeof wound_det / sizeof wound_det[0]) >= 0 &&
            find_sorted(pk, np, wound_adj, sizeof wound_adj / sizeof wound_adj[0]) < 0 &&
            !(np != 0 && en_func_lookup_pack(L, pk, np, &pc, &pa, NULL) &&
              (pc == EN_C_ART || pc == EN_C_POSS || pc == EN_C_HER || pc == EN_C_DEM ||
               pc == EN_C_PREP || pc == EN_C_PREP_LONG || pc == EN_C_QUANT)))
            return find_ph_reading(r, nr, 'W');
        return find_ph_reading(r, nr, 'u');
    default:
        if (hg == EN_HG_NONE)
            return -1;
        return find_ph_reading(r, nr, hg == EN_HG_VERB ? verb_v[id] : noun_v[id]);
    }
}

static int pick_polish(const clarus_stretch *u, uint32_t word, uint32_t pword, const uint8_t *pk,
                       size_t np, const uint8_t *nk, size_t nn, bool cap, const en_wp *r, int nr)
{
    static const char *const imp_obj[] = {
        "a", "all", "an", "her", "his", "it", "its", "my", "off", "our", "out", "some", "that",
        "the", "their", "them", "this", "up", "your"
    };
    (void)u;
    (void)word;
    (void)pk;
    if (!cap)
        return find_ph_reading(r, nr, 'a');
    if (np == 0 && pword == 0 && nn != 0 &&
        find_sorted(nk, nn, imp_obj, sizeof imp_obj / sizeof imp_obj[0]) >= 0)
        return find_ph_reading(r, nr, 'a');
    return find_ph_reading(r, nr, 'o');
}

static int pick_adj_shift(const clarus_langdata *L, const uint8_t *k, size_t m, const uint8_t *pk,
                          size_t np, const uint8_t *nk, size_t nn, en_hg hg, int noun, int verb)
{
    static const char *const min_nums[] = {
        "any", "each", "eight", "every", "five", "four", "last", "next", "nine", "one", "per",
        "second", "seven", "six", "ten", "that", "third", "this", "three", "two"
    };
    static const char *const min_nouns[] = {
        "ago", "before", "break", "call", "count", "drive", "hand", "later", "limit", "mark",
        "notice", "pause", "ride", "silence", "time", "timer", "wait", "walk", "warning"
    };
    static const char *const deg_adv[] = {
        "completely", "exceedingly", "extremely", "perfectly", "quite", "remarkably", "so",
        "still", "too", "totally", "very", "wholly"
    };
    uint8_t pc = 0, nc = 0;
    uint16_t pa = 0, na = 0;
    bool pk_f = np != 0 && en_func_lookup_pack(L, pk, np, &pc, &pa, NULL);
    bool nk_f = nn != 0 && en_func_lookup_pack(L, nk, nn, &nc, &na, NULL);
    bool pred = (hg == EN_HG_PAST && !(pk_f && pc == EN_C_HAVE)) ||
                (np != 0 && find_sorted(pk, np, deg_adv, sizeof deg_adv / sizeof deg_adv[0]) >= 0);

    if (key_is(k, m, "content")) {
        if (pred || hg == EN_HG_VERB)
            return verb;
        if ((key_is(nk, nn, "with") || key_is(nk, nn, "to")) &&
            (np == 0 || pc == EN_C_BE || pc == EN_C_BE_SG || pc == EN_C_LIGHT || pc == EN_C_COORD))
            return verb;
        return noun;
    }
    if (key_is(k, m, "contents"))
        return hg == EN_HG_VERB ? verb : noun;
    if (key_is(k, m, "invalid")) {
        if (pred)
            return verb;
        if (nn != 0 && !nk_f && !is_pure_verb(L, nk, nn))
            return verb;
        return noun;
    }
    if (key_is(k, m, "minute")) {
        if (pred)
            return verb;
        if (nn == 0 || find_sorted(pk, np, min_nums, sizeof min_nums / sizeof min_nums[0]) >= 0 ||
            nk_f || find_sorted(nk, nn, min_nouns, sizeof min_nouns / sizeof min_nouns[0]) >= 0 ||
            is_pure_verb(L, nk, nn))
            return noun;
        if (key_is(pk, np, "in") || key_is(pk, np, "of") || key_is(pk, np, "with") ||
            key_is(pk, np, "a") || key_is(pk, np, "an") || !pk_f)
            return verb;
        return noun;
    }
    return -1;
}

static int load_readings(const clarus_langdata *L, const uint8_t *k, size_t m, en_wp *r, int maxr)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int nv = clarus_lex_lookup(L, k, m, 0, &b, NULL), nr = 0;

    for (int i = 0; i < nv && nr < maxr; i++) {
        b.len = 0;
        if (clarus_lex_lookup(L, k, m, i, &b, NULL) > 0 && en_wp_parse(&r[nr], b.p, b.len) == 0)
            nr++;
    }
    clarus_buf_free(&b);
    return nr;
}

static bool strip_s_base(const uint8_t *k, size_t m, bool try_es, size_t *bm)
{
    if (m <= 3 || k[m - 1] != 's')
        return false;
    if (try_es) {
        size_t x = m - 2;
        if (x >= 3 && k[m - 2] == 'e' &&
            (k[x - 1] == 's' || k[x - 1] == 'x' || k[x - 1] == 'z' ||
             (x >= 2 && k[x - 1] == 'h' && (k[x - 2] == 'c' || k[x - 2] == 's')))) {
            *bm = x;
            return true;
        }
        return false;
    }
    if (k[m - 2] == 's')
        return false;
    *bm = m - 1;
    return true;
}

/* Select context-appropriate reading of a noun/verb homograph (s/z voice pairs, segmental pairs,
   Polish/cap, adj-shift words, two-syllable stress-shift words, and -ate pairs) via `en_homograph`
   with `-s`/`-es` and hyphenated `re-` awareness. Returns 1 if matched, else 0. */
static int homograph(clarus_front *fe, const clarus_stretch *u, uint32_t word, const uint8_t *k, size_t m,
                     bool cap, en_wp *w)
{
    static const char *const seg_names[] = {
        "bass", "bow", "dove", "lead", "live", "read", "row", "sow", "tear", "wind", "wound"
    };
    static const char *const stress_shift_words[] = {
        "accent", "address", "attribute", "combine", "compact", "compound", "conduct", "conflict",
        "console", "construct", "contest", "contract", "contrast", "converse", "convert", "convict",
        "decrease", "defect", "desert", "digest", "discharge", "discount", "entrance", "escort",
        "export", "extract", "frequent", "impact", "import", "increase", "insert", "insult",
        "object", "perfect", "permit", "present", "produce", "progress", "project", "protest",
        "rebel", "recall", "recess", "record", "recount", "refill", "refund", "refuse", "reject",
        "relay", "research", "resume", "segment", "subject", "survey", "suspect", "torment",
        "transfer", "transport", "update", "upgrade", "upset"
    };
    static const char *const ate_words[] = {
        "advocate", "alternate", "animate", "appropriate", "approximate",
        "articulate", "associate", "consummate", "coordinate", "degenerate",
        "delegate", "deliberate", "desolate", "duplicate", "elaborate",
        "estimate", "graduate", "intimate", "moderate", "separate"
    };
    enum { NR = 8 };
    const clarus_langdata *L = clarus_front_data(fe);
    en_wp r[NR];
    int nr = load_readings(L, k, m, r, NR), noun = -1, verb = -1, seg_id = -1;
    bool from_base = false, is_pl = false;
    size_t sm = m;
    uint32_t pword = word;
    uint8_t pk[KEY_MAX], nk[KEY_MAX], pk2[KEY_MAX], nk2[KEY_MAX];
    size_t np = 0, nn = 0, np2 = 0, nn2 = 0;
    en_hg hg;
    bool inv_aux = false;

    if (nr < 2) {
        for (int pass = 0; pass < 2 && nr < 2; pass++) {
            size_t bm = 0;
            if (!strip_s_base(k, m, pass == 0, &bm))
                continue;
            if (find_sorted(k, bm, stress_shift_words,
                            sizeof stress_shift_words / sizeof stress_shift_words[0]) >= 0 ||
                find_sorted(k, bm, ate_words, sizeof ate_words / sizeof ate_words[0]) >= 0 ||
                load_readings(L, k, bm, r, NR) >= 2) {
                int bnr = load_readings(L, k, bm, r, NR);
                int bn = -1, bv = -1;
                match_sz(r, bnr, &bn, &bv);
                if (bn >= 0 && bv >= 0) {
                    nr = bnr; sm = bm; from_base = true; is_pl = true; break;
                }
                if (find_sorted(k, bm, stress_shift_words,
                                sizeof stress_shift_words / sizeof stress_shift_words[0]) >= 0 &&
                    bnr >= 2) {
                    nr = bnr; sm = bm; from_base = true; is_pl = true; break;
                }
                if (find_sorted(k, bm, ate_words, sizeof ate_words / sizeof ate_words[0]) >= 0 &&
                    bnr >= 2) {
                    nr = bnr; sm = bm; from_base = true; is_pl = true; break;
                }
                nr = 0;
            }
        }
        if (nr < 2)
            return 0;
    }

    if (pword > 0 && u->word[pword - 1].phrase == u->word[word].phrase) {
        np = word_key(fe, pword - 1, pk);
        if (key_is(pk, np, "re")) {
            pword--;
            np = 0;
            if (pword > 0 && u->word[pword - 1].phrase == u->word[word].phrase)
                np = word_key(fe, pword - 1, pk);
        }
    }
    if (word + 1 < u->nword && u->word[word + 1].phrase == u->word[word].phrase)
        nn = word_key(fe, word + 1, nk);
    hg = en_homograph(L, pk, np, nk, nn, np == 0);
    if (np != 0 && pword >= 2 && u->word[pword - 2].phrase == u->word[word].phrase) {
        np2 = word_key(fe, pword - 2, pk2);
        if (key_is(pk, np, "not")) {
            en_hg hg2 = en_homograph(L, pk2, np2, nk, nn, pword == 2);
            if (hg2 == EN_HG_PAST || hg2 == EN_HG_VERB)
                hg = hg2;
        } else if (is_inv_aux(L, pk2, np2)) {
            inv_aux = true;
            if (key_is(pk, np, "he") || key_is(pk, np, "she") || key_is(pk, np, "it"))
                hg = EN_HG_VERB;
        } else if (is_inv_perf(L, pk2, np2) && is_subj_pron(pk, np)) {
            hg = EN_HG_PAST;
        }
    }
    if (m >= 3 && k[m - 1] == 's' && k[m - 2] != 's' && hg == EN_HG_VERB && nn == 0 &&
        pword >= 2 && u->word[pword - 2].phrase == u->word[word].phrase &&
        np >= 2 && pk[np - 1] == 's' && pk[np - 2] != 's' &&
        !en_func_lookup_pack(L, pk, np, &(uint8_t){0}, &(uint16_t){0}, NULL) &&
        !prev2_is_det(L, fe, pword - 2))
        hg = EN_HG_NOUN;
    if (m >= 3 && k[m - 1] == 's' && k[m - 2] != 's' && hg != EN_HG_VERB && nn != 0) {
        uint8_t pc = 0, nc = 0;
        uint16_t pa = 0, na = 0;
        bool pk_f = np != 0 && en_func_lookup_pack(L, pk, np, &pc, &pa, NULL);
        bool nk_f = en_func_lookup_pack(L, nk, nn, &nc, &na, NULL);
        if (((pk_f && pc == EN_C_THAT) || is_indef_sg(pk, np)) &&
            nk_f && (nc == EN_C_PREP || nc == EN_C_PREP_LONG || nc == EN_C_ART || nc == EN_C_POSS ||
                     nc == EN_C_HER || nc == EN_C_DEM || nc == EN_C_PRO_OBJ || nc == EN_C_PRO_IT ||
                     nc == EN_C_QUANT))
            hg = EN_HG_VERB;
        else if (hg == EN_HG_NOUN && np != 0 && !pk_f && !is_plural_subj(pk, np) &&
                 !key_ends(pk, np, "'s") &&
                 ((nk_f && (nc == EN_C_ART || nc == EN_C_POSS || nc == EN_C_HER || nc == EN_C_DEM ||
                            nc == EN_C_THAT || nc == EN_C_PRO_OBJ || nc == EN_C_PRO_IT ||
                            nc == EN_C_REFL || nc == EN_C_QUANT)) ||
                  (nn >= 4 && key_ends(nk, nn, "ly")) ||
                  (pword == 1 && !nk_f && !is_pure_verb(L, nk, nn) &&
                   (word + 2 >= u->nword || u->word[word + 2].phrase != u->word[word].phrase))))
            hg = EN_HG_VERB;
    }
    if (hg == EN_HG_NOUN && np != 0 && nn != 0) {
        uint8_t pc = 0, nc = 0, nc2 = 0;
        uint16_t pa = 0, na = 0, na2 = 0;
        bool pk_f = en_func_lookup_pack(L, pk, np, &pc, &pa, NULL);
        if (!pk_f && en_func_lookup_pack(L, nk, nn, &nc, &na, NULL) && nc == EN_C_HER) {
            if (word + 2 < u->nword && u->word[word + 2].phrase == u->word[word].phrase)
                nn2 = word_key(fe, word + 2, nk2);
            if (nn2 == 0 || (en_func_lookup_pack(L, nk2, nn2, &nc2, &na2, NULL) &&
                             (nc2 == EN_C_PREP || nc2 == EN_C_PREP_LONG || nc2 == EN_C_ART ||
                              nc2 == EN_C_DEM || nc2 == EN_C_COORD || nc2 == EN_C_PARTICLE ||
                              nc2 == EN_C_REFL)))
                hg = EN_HG_VERB;
        }
    }
    if (key_is(k, m, "polish")) {
        int pick = pick_polish(u, word, pword, pk, np, nk, nn, cap, r, nr);
        if (pick < 0) return 0;
        *w = r[pick];
        return 1;
    }

    if (!from_base) {
        seg_id = find_sorted(k, m, seg_names, sizeof seg_names / sizeof seg_names[0]);
        if (seg_id < 0 && m > 3 && k[m - 1] == 's' && k[m - 2] != 's') {
            seg_id = find_sorted(k, m - 1, seg_names, sizeof seg_names / sizeof seg_names[0]);
            if (seg_id >= 0) { sm = m - 1; is_pl = true; }
        }
        if (seg_id < 0 && m >= 5 && memcmp(k, "re", 2) == 0) {
            seg_id = find_sorted(k + 2, m - 2, seg_names, sizeof seg_names / sizeof seg_names[0]);
            if (seg_id >= 0) sm = m - 2;
        }
    }
    if (seg_id >= 0) {
        int pick = pick_segmental(seg_id, is_pl, fe, u, word, pword, pk, np, nk, nn, hg, inv_aux, r, nr);
        if (pick < 0)
            return 0;
        *w = r[pick];
        if (from_base && !add_s(w, false))
            return 0;
        return 1;
    }
    match_sz(r, nr, &noun, &verb);
    if ((noun < 0 || verb < 0) &&
        (key_is(k, m, "content") || key_is(k, m, "contents") ||
         key_is(k, m, "invalid") || key_is(k, m, "minute"))) {
        match_stress_shift(r, nr, &noun, &verb);
        if (noun >= 0 && verb >= 0) {
            int pick = pick_adj_shift(L, k, m, pk, np, nk, nn, hg, noun, verb);
            if (pick < 0) return 0;
            *w = r[pick];
            return 1;
        }
    }
    if ((noun < 0 || verb < 0) &&
        (find_sorted(k, sm, stress_shift_words,
                     sizeof stress_shift_words / sizeof stress_shift_words[0]) >= 0 ||
         (sm > 3 && k[sm - 1] == 's' &&
          find_sorted(k, sm - 1, stress_shift_words,
                      sizeof stress_shift_words / sizeof stress_shift_words[0]) >= 0) ||
         (sm > 4 && k[sm - 1] == 's' && k[sm - 2] == 'e' &&
          strip_s_base(k, sm, true, &sm) &&
          find_sorted(k, sm, stress_shift_words,
                      sizeof stress_shift_words / sizeof stress_shift_words[0]) >= 0)))
        match_stress_shift(r, nr, &noun, &verb);
    if ((noun < 0 || verb < 0) &&
        (find_sorted(k, sm, ate_words, sizeof ate_words / sizeof ate_words[0]) >= 0 ||
         (sm > 3 && k[sm - 1] == 's' && k[sm - 2] != 's' &&
          find_sorted(k, sm - 1, ate_words, sizeof ate_words / sizeof ate_words[0]) >= 0))) {
        match_ate(r, nr, &noun, &verb);
        if (hg == EN_HG_NONE && noun >= 0 && verb >= 0 && !is_pl && np == 0 && nn != 0 &&
            !en_func_lookup_pack(L, nk, nn, &(uint8_t){0}, &(uint16_t){0}, NULL) &&
            is_plural_subj(nk, nn))
            hg = EN_HG_NOUN;
    }
    if (hg == EN_HG_PAST)
        hg = key_is(k, m, "upset") ? EN_HG_VERB : EN_HG_NOUN;
    if (noun < 0 || verb < 0 || (hg != EN_HG_NOUN && hg != EN_HG_VERB))
        return 0;
    *w = r[hg == EN_HG_NOUN ? noun : verb];
    if (from_base && !add_s(w, false))
        return 0;
    return 1;
}

int en_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given)
{
    const clarus_langdata *L = clarus_front_data(fe);
    en_dialect dia = en_dialect_of(fe);
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;

    if (given != NULL) {
        /* An annotation that left boundaries or stress unwritten: what it wrote is kept, the
           syllables are made where it made none, and a word with no primary gets one. */
        en_wp w;
        if (wp_of_pron(L, given, &w) != 0) return CLARUS_E_INTERNAL;
        if (!given->bounded) en_wp_syllabify(&w, 0);
        else given_syllables(&w);
        en_wp_stress(&w);
        rc = en_wp_print(&w, &b);
    } else {
        rc = clarus_front_root(fe, letters, n, &b);
        if (rc == 1 && b.len > 2 && b.p[0] == '`' && b.p[1] == '[') {
            size_t e = 2;
            while (e < b.len && b.p[e] != ']') e++;
            rc = set_from_text(fe, u, word, b.p + 2, e - 2);
            clarus_buf_free(&b);
            return rc;
        }
        if (rc == 1) {
            clarus_buf t = CLARUS_BUF_INIT;
            rc = en_word_pron(L, dia, b.p, b.len, 0, 0, &t, NULL);
            clarus_buf_free(&b);
            b = t;
        } else if (rc == 0 && (rc = function_word(fe, u, word, letters, n, &b)) == 0) {
            uint8_t k[KEY_MAX];
            const uint8_t *ws = NULL;
            size_t wn = 0, m = extract_word_key(L, letters, n, k, true);
            bool cap = n > 0 && letters[0] >= 'A' && letters[0] <= 'Z', wcap = false;
            en_wp w;

            if (clarus_front_word_text(fe, word, &ws, &wn, &wcap) == 0)
                cap = cap || wcap;
            if (m != 0 && homograph(fe, u, word, k, m, cap, &w) == 1) {
                en_wp_stress(&w);
                en_wp_rules(&w, dia, k, m, 0);
                rc = en_wp_print(&w, &b) == 0 ? 0 : CLARUS_E_NOMEM;
            } else {
                rc = en_word_pron(L, dia, letters, n, 0, 0, &b, NULL);
            }
        } else if (rc == 1)
            rc = 0;
    }
    if (rc == 0 && b.len > 0)
        rc = set_from_text(fe, u, word, b.p, b.len);
    else if (rc == CLARUS_E_DATA)
        rc = 0;                     /* a word nothing can read is left with no phones */
    clarus_buf_free(&b);
    return rc;
}
