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
        w->n++;
    }
    return true;
}

static uint8_t last_ph(const en_wp *w) { return w->n > 0 ? w->ph[w->n - 1] : 0; }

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

typedef struct ending {
    const char *spelt;      /* the letters                                                       */
    const char *sound;      /* its phonemes, unstressed, for kind 0                              */
    int         kind;       /* 0 plain, 1 -s, 2 -'s, 3 -ed, 4 an apostrophe alone                */
} ending;

/* The commonest endings of English (any grammar of English; e.g. Quirk et al. 1985, appendix I),
   longest first where one ends another. */
static const ending endings[] = {
    { "'s", "", 2 }, { "'", "", 4 }, { "s'", "", 1 }, { "in'", "Xn", 0 },
    { "nesses", "nXsXz", 0 }, { "ments", "mXnts", 0 }, { "ness", "nXs", 0 }, { "ment", "mXnt", 0 },
    { "fully", "fxli", 0 }, { "ally", "xli", 0 }, { "ably", "xbli", 0 }, { "ibly", "Xbli", 0 },
    { "ful", "fxl", 0 }, { "less", "lXs", 0 }, { "ings", "IGz", 0 },
    { "ing", "IG", 0 }, { "ers", "Rz", 0 }, { "er", "R", 0 }, { "est", "Xst", 0 },
    { "ly", "li", 0 }, { "ish", "XS", 0 }, { "able", "xbxl", 0 }, { "ed", "", 3 },
    { "es", "", 1 }, { "s", "", 1 },
};

static int stem_word(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off, en_wp *w,
                     int depth, bool compound_ok);

/* The stems a word may have under an ending of `ns` letters: as written; with the e the ending
   took away; with a doubled consonant single; with y where the ending has i. */
static int try_stems(const clarus_langdata *L, const uint8_t *k, size_t n, size_t ns, unsigned off,
                     en_wp *w, int depth, bool compound_ok)
{
    uint8_t s[KEY_MAX + 2];
    size_t m = n - ns;
    int rc;

    if (m < 2 || m > KEY_MAX) return 0;
    memcpy(s, k, m);
    if (ns > 0 && strchr("aeiouy", k[m]) != NULL) {
        bool vce_first = (s[m - 1] == 's') ||
                         (ns == 2 && k[m] == 'e' && k[m + 1] == 's' && s[m - 1] == 'h') ||
                         (m >= 2 && strchr("aeiouy", s[m - 1]) == NULL && strchr("wxy", s[m - 1]) == NULL &&
                          strchr("aeiou", s[m - 2]) != NULL && (m < 3 || strchr("aeiouy", s[m - 3]) == NULL));

        if (vce_first) {
            s[m] = 'e';
            if ((rc = stem_word(L, s, m + 1, off, w, depth, compound_ok)) != 0) return rc;
            if ((rc = stem_word(L, s, m, off, w, depth, compound_ok)) != 0) return rc;
        } else {
            if ((rc = stem_word(L, s, m, off, w, depth, compound_ok)) != 0) return rc;
            s[m] = 'e';
            if ((rc = stem_word(L, s, m + 1, off, w, depth, compound_ok)) != 0) return rc;
        }
        if (m >= 3 && s[m - 1] == s[m - 2] && strchr("aeiou", s[m - 1]) == NULL &&
            (rc = stem_word(L, s, m - 1, off, w, depth, compound_ok)) != 0) return rc;
        if (m >= 3 && s[m - 2] == 'c' && s[m - 1] == 'k' &&
            (rc = stem_word(L, s, m - 1, off, w, depth, compound_ok)) != 0) return rc;
    } else {
        if ((rc = stem_word(L, s, m, off, w, depth, compound_ok)) != 0) return rc;
    }
    if (s[m - 1] == 'i') {
        s[m - 1] = 'y';
        if ((rc = stem_word(L, s, m, off, w, depth, compound_ok)) != 0) return rc;
    }
    return 0;
}

static int by_ending(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off, en_wp *w,
                     int depth, bool compound_ok)
{
    for (size_t e = 0; e < sizeof endings / sizeof endings[0]; e++) {
        const ending *x = &endings[e];
        size_t ns = strlen(x->spelt);
        int rc;

        if (n <= ns + 1 || memcmp(k + n - ns, x->spelt, ns) != 0) continue;
        if (x->kind == 4 && k[n - 2] != 's') continue;
        if (x->kind == 1 && ns == 1 && strchr("sxz", k[n - 2]) != NULL) continue;
        /* -es only after a hissing letter (or y written i); otherwise the e is the stem's */
        if (x->kind == 1 && ns == 2 && x->spelt[0] == 'e' && strchr("sxzhi", k[n - 3]) == NULL)
            continue;
        rc = try_stems(L, k, n, ns, off, w, depth, compound_ok);
        if (rc < 0) return rc;
        if (rc == 0) continue;
        switch (x->kind) {
        case 0: if (!app(w, x->sound, NULL, false)) return 0; break;
        case 1: if (!add_s(w, false)) return 0; break;
        case 2: if (!add_s(w, true)) return 0; break;
        case 3: if (!add_ed(w)) return 0; break;
        default: break;
        }
        return 1;
    }
    return 0;
}

typedef struct prefix { const char *spelt, *sound; const uint8_t *stress; } prefix;

static const uint8_t st2[] = { 2, 2, 2, 2 }, st20[] = { 2, 0, 0, 0, 0 }, st020[] = { 0, 2, 0, 0, 0 };

/* Common prefixes of English, each with its full vowel and secondary stress. */
static const prefix prefixes[] = {
    { "under", "HndR", st20 }, { "over", "ovR", st20 }, { "inter", "IntR", st20 },
    { "super", "supR", st020 }, { "anti", "Anti", st20 }, { "semi", "sEmi", st020 },
    { "multi", "mHlti", st020 }, { "auto", "cFo", st20 }, { "non", "nan", st2 }, { "dis", "dIs", st2 },
    { "mis", "mIs", st2 }, { "pre", "pri", st2 }, { "out", "Wt", st2 }, { "sub", "sHb", st2 },
    { "un", "Hn", st2 }, { "re", "ri", st2 }, { "de", "di", st2 }, { "co", "ko", st2 },
};

static int by_prefix(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off, en_wp *w,
                     int depth)
{
    for (size_t p = 0; p < sizeof prefixes / sizeof prefixes[0]; p++) {
        size_t np = strlen(prefixes[p].spelt);
        en_wp t;
        int rc;

        if (n < np + 3 || memcmp(k, prefixes[p].spelt, np) != 0) continue;
        rc = stem_word(L, k + np, n - np, off, &t, depth + 1, true);
        if (rc < 0) return rc;
        if (rc == 0) continue;
        memset(w, 0, sizeof *w);
        if (!app(w, prefixes[p].sound, prefixes[p].stress, false) || !app_wp(w, &t, true, false))
            return 0;
        return 1;
    }
    return 0;
}

/* Two words of the lexicon, each of three letters at least: the division that leaves the shorter
   part longest, and of two such the one with the shorter first part (avoiding digraph splits and
   preferring unsuffixed stems on ties). */
static int by_compound(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off, en_wp *w)
{
    size_t best = 0, bestmin = 0;

    if (memchr(k, '\'', n) != NULL)
        return 0;
    for (size_t i = 3; i + 3 <= n; i++) {
        if (((k[i - 1] == 's' || k[i - 1] == 'p' || k[i - 1] == 't' || k[i - 1] == 'c' || k[i - 1] == 'w') && k[i] == 'h') ||
            (k[i - 1] == 'c' && k[i] == 'k') || (k[i - 1] == 'q' && k[i] == 'u') || (k[i - 1] == 's' && k[i] == 's'))
            continue;
        size_t mn = i < n - i ? i : n - i;
        if ((mn > bestmin || (mn == bestmin && best != 0 && k[best - 1] == 's' && k[i - 1] != 's')) &&
            clarus_lex_has(L, k, i) && clarus_lex_has(L, k + i, n - i)) {
            best = i;
            bestmin = mn;
        }
    }
    if (best != 0) {
        en_wp a, b;
        if (lex_word(L, k, best, off, &a) == 1 && lex_word(L, k + best, n - best, off, &b) == 1) {
            memset(w, 0, sizeof *w);
            if (app_wp(w, &a, false, false) && app_wp(w, &b, true, true))
                return 1;
        }
    }
    return 0;
}

static int stem_word(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off, en_wp *w,
                     int depth, bool derived_ok)
{
    int rc = lex_word(L, k, n, off, w);

    if (rc != 0 || depth >= 1 || !derived_ok) return rc;
    if ((rc = by_prefix(L, k, n, off, w, depth)) != 0) return rc;
    return by_compound(L, k, n, off, w);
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

static int by_rules(const clarus_langdata *L, const uint8_t *k, size_t n, unsigned off, en_wp *w)
{
    clarus_buf b = CLARUS_BUF_INIT;
    size_t at[KEY_MAX + 1];
    int rc;

    if (clarus_lts_rulesets(L) <= 0) return 0;
    rc = clarus_lts_run_at(L, 0, k, n, 0, &b, at);
    if (rc == 0 && !(off & EN_CV_VRV))
        rc = vowel_before_r(k, n, &b, at);
    if (rc == 0 && !out_has_nucleus(&b))
        rc = give_nucleus(L, k, n, &b, at);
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
    }
    clarus_buf_free(&b);
    return rc;
}

/* ---- the whole ---------------------------------------------------------------------------------- */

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
        for (size_t i = 0; i < n && m < KEY_MAX; i++) {
            uint8_t c = letters[i];
            if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
            if ((c >= 'a' && c <= 'z') || (c == '\'' && m > 0))
                k[m++] = c;
        }
        while (m > 0 && k[m - 1] == '\'' && !(m >= 2 && k[m - 2] == 's')) {
            if (m >= 3 && ((clarus_lex_words(L) > 0 && clarus_lex_has(L, k, m)) ||
                           (m >= 4 && memcmp(k + m - 3, "in'", 3) == 0)))
                break;
            m--;
        }
    }
    if (m == 0) return CLARUS_E_DATA;
    if (dia == EN_GB && !(off & EN_CV_GB_RAW))
        off |= EN_CV_GB_OFF;
    if (!(mode & EN_WM_NO_LEXICON)) {
        if ((rc = lex_word(L, k, m, off, &w)) != 0) src = EN_WS_LEXICON;
        else if ((rc = by_ending(L, k, m, off, &w, 0, false)) != 0) src = EN_WS_ENDING;
        else if ((rc = by_prefix(L, k, m, off, &w, 0)) != 0) src = EN_WS_PREFIX;
        else if ((rc = by_compound(L, k, m, off, &w)) != 0) src = EN_WS_COMPOUND;
        else if ((rc = by_ending(L, k, m, off, &w, 0, true)) != 0) src = EN_WS_ENDING;
        if (rc < 0) return rc;
    }
    if (src == EN_WS_NONE) {
        if ((rc = by_rules(L, k, m, off, &w)) < 0) return rc;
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

/* True if the preceding word in the same phrase ends in vowel + t/d (flap environment for en_sandhi). */
static bool after_flap(const clarus_langdata *L, const clarus_stretch *u, uint32_t word)
{
    const clarus_word *pv;
    uint32_t p1;
    uint8_t a, b;

    if (word == 0 || word >= u->nword || u->word[word - 1].phrase != u->word[word].phrase)
        return false;
    pv = &u->word[word - 1];
    if (pv->nsyl == 0 || (uint32_t)pv->syl0 + pv->nsyl > u->nsyl)
        return false;
    p1 = (uint32_t)u->syl[pv->syl0 + pv->nsyl - 1].phone0 + u->syl[pv->syl0 + pv->nsyl - 1].nphone;
    if (p1 < 2 || p1 > u->nphone || u->phone[p1 - 1].ph >= L->inv.nphoneme ||
        u->phone[p1 - 2].ph >= L->inv.nphoneme)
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
    for (size_t i = 0; i < n && m < KEY_MAX; i++) {
        uint8_t c = letters[i];
        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || c == '\'')
            k[m++] = c;
    }
    if (m == 0 || en_full_reading(L, k, m, &w) != 1)
        return 0;
    en_wp_stress(&w);
    en_wp_rules(&w, en_dialect_of(fe), k, m, 0);
    if (en_dialect_of(fe) == EN_US && after_flap(L, u, word) && w.n >= 2 && w.ph[0] == 'h' &&
        en_is_nucleus(w.ph[1]) && en_func_lookup_pack(L, k, m, &cls, &attr, NULL) &&
        !(cls == EN_C_HAVE && u->word[word].accent != reduced)) {
        /* drop initial /h/ in a reduced/weak function word after word-final t/d so en_sandhi can flap */
        memmove(w.ph, w.ph + 1, (size_t)(w.n - 1));
        memmove(w.st, w.st + 1, (size_t)(w.n - 1));
        memmove(w.part, w.part + 1, (size_t)(w.n - 1));
        w.n--;
        w.syl[0] = 1;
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
    size_t n, m = 0;
    bool cap;

    if (clarus_front_word_text(fe, i, &s, &n, &cap) != 0)
        return 0;
    for (size_t j = 0; j < n && m < KEY_MAX; j++) {
        uint8_t c = s[j];
        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || c == '\'')
            k[m++] = c;
    }
    return m;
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

static int find_ph_reading(const en_wp *r, int nr, uint8_t ph)
{
    for (int i = 0; i < nr; i++)
        for (int j = 0; j < r[i].n; j++)
            if (r[i].ph[j] == ph)
                return i;
    return -1;
}

/* Match s/z voice-alternating noun/verb readings (quirk-1985 appendix I). */
static void match_sz(const en_wp *r, int nr, int *noun, int *verb)
{
    for (int i = 0; i < nr; i++)
        for (int j = 0; j < nr; j++)
            if (*noun < 0 && r[i].n == r[j].n && r[i].n > 1 && r[i].ph[r[i].n - 1] == 's' &&
                r[j].ph[r[j].n - 1] == 'z' && memcmp(r[i].ph, r[j].ph, (size_t)r[i].n - 1) == 0)
                *noun = i, *verb = j;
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

static bool prev2_is_det(const clarus_langdata *L, const clarus_front *fe, uint32_t i)
{
    uint8_t k[KEY_MAX], cls = 0;
    uint16_t attr = 0;
    size_t n = word_key(fe, i, k);

    return n != 0 && en_func_lookup_pack(L, k, n, &cls, &attr, NULL) &&
           (cls == EN_C_ART || cls == EN_C_POSS || cls == EN_C_HER || cls == EN_C_DEM ||
            cls == EN_C_QUANT || cls == EN_C_PREP || cls == EN_C_PREP_LONG);
}

static bool live_adj_prev(const clarus_langdata *L, const uint8_t *pk, size_t np, size_t nn)
{
    uint8_t pc = 0;
    uint16_t pa = 0;

    if (en_func_lookup_pack(L, pk, np, &pc, &pa, NULL) &&
        (pc == EN_C_ART || pc == EN_C_POSS || pc == EN_C_HER || pc == EN_C_DEM ||
         pc == EN_C_PREP || pc == EN_C_PREP_LONG || pc == EN_C_LIGHT))
        return true;
    if (key_ends(pk, np, "'s"))
        return true;
    return nn == 0 && (key_is(pk, np, "not") || key_ends(pk, np, "ed"));
}

static bool is_up_down(const uint8_t *nk, size_t nn)
{
    return nn != 0 && (key_is(nk, nn, "up") || key_is(nk, nn, "down"));
}

/* Select reading index for one of the 8 closed segmental homograph pairs, or -1 for default. */
static int pick_segmental(int id, const clarus_front *fe, const clarus_stretch *u, uint32_t word,
                          const uint8_t *pk, size_t np, const uint8_t *nk, size_t nn, en_hg hg,
                          bool inv_aux, const en_wp *r, int nr)
{
    enum { SEG_BOW, SEG_LEAD, SEG_LIVE, SEG_READ, SEG_SOW, SEG_TEAR, SEG_WIND, SEG_WOUND };
    static const uint8_t noun_v[] = { 'o', 'i', 'Y', 'i', 'W', 'I', 'I', 'u' };
    static const uint8_t verb_v[] = { 'W', 'i', 'I', 'i', 'o', 'E', 'Y', 'u' };
    const clarus_langdata *L = clarus_front_data(fe);
    uint8_t pc = 0, nc = 0;
    uint16_t pa = 0, na = 0;

    switch (id) {
    case SEG_LEAD:
        if ((np != 0 && (key_is(pk, np, "heavy") || key_is(pk, np, "molten") ||
                         key_is(pk, np, "solid") || key_is(pk, np, "pure"))) ||
            (nn != 0 && (key_is(nk, nn, "pipe") || key_is(nk, nn, "pipes") ||
                         key_is(nk, nn, "poisoning") || key_is(nk, nn, "paint") ||
                         key_is(nk, nn, "weight") || key_is(nk, nn, "weights") ||
                         key_is(nk, nn, "bullet") || key_is(nk, nn, "bullets"))))
            return find_ph_reading(r, nr, 'E');
        return find_ph_reading(r, nr, 'i');
    case SEG_READ:
        if (!inv_aux && (hg == EN_HG_PAST || key_is(pk, np, "he") || key_is(pk, np, "she") ||
                         key_is(pk, np, "it")))
            return find_ph_reading(r, nr, 'E');
        if (!inv_aux && hg == EN_HG_NOUN && np != 0 && nn != 0 && memchr(pk, '\'', np) == NULL &&
            (!en_func_lookup_pack(L, pk, np, &pc, &pa, NULL) || key_is(pk, np, "someone") ||
             key_is(pk, np, "somebody")) &&
            en_func_lookup_pack(L, nk, nn, &nc, &na, NULL) &&
            (nc == EN_C_ART || nc == EN_C_POSS || nc == EN_C_HER || nc == EN_C_DEM ||
             nc == EN_C_PRO_IT || nc == EN_C_PRO_OBJ || nc == EN_C_REFL) &&
            (word < 2 || u->word[word - 2].phrase != u->word[word].phrase ||
             !prev2_is_det(L, fe, word - 2)))
            return find_ph_reading(r, nr, 'E');
        return find_ph_reading(r, nr, 'i');
    case SEG_LIVE:
        if (hg == EN_HG_VERB)
            return find_ph_reading(r, nr, 'I');
        if (hg == EN_HG_PAST || (np != 0 && live_adj_prev(L, pk, np, nn)))
            return find_ph_reading(r, nr, 'Y');
        if (nn == 0 || en_func_lookup_pack(L, nk, nn, &nc, &na, NULL))
            return find_ph_reading(r, nr, 'I');
        return find_ph_reading(r, nr, 'Y');
    case SEG_WIND:
        return find_ph_reading(r, nr, (hg == EN_HG_VERB || is_up_down(nk, nn)) ? 'Y' : 'I');
    case SEG_WOUND:
        if (hg == EN_HG_PAST || is_up_down(nk, nn) ||
            (!inv_aux && nn != 0 &&
             (key_is(pk, np, "he") || key_is(pk, np, "she") || key_is(pk, np, "it") ||
              key_is(pk, np, "they") || key_is(pk, np, "we") || key_is(pk, np, "i"))))
            return find_ph_reading(r, nr, 'W');
        return find_ph_reading(r, nr, 'u');
    default:
        if (hg == EN_HG_NONE)
            return -1;
        return find_ph_reading(r, nr, hg == EN_HG_VERB ? verb_v[id] : noun_v[id]);
    }
}

/* Select context-appropriate reading of a noun/verb homograph (s/z voice pairs, 8 segmental pairs,
   47 two-syllable stress-shift words, and 20 -ate pairs) via `en_homograph`. Returns 1 if matched,
   else 0. */
static int homograph(clarus_front *fe, const clarus_stretch *u, uint32_t word, const uint8_t *k, size_t m,
                     en_wp *w)
{
    static const char *const seg_names[] = {
        "bow", "lead", "live", "read", "sow", "tear", "wind", "wound"
    };
    static const char *const stress_shift_words[] = {
        "accent", "address", "combine", "compact", "compound", "conduct", "conflict", "console",
        "contract", "contrast", "convert", "convict", "defect", "desert", "digest", "escort",
        "extract", "impact", "import", "increase", "insert", "insult", "object", "permit",
        "present", "produce", "progress", "project", "protest", "rebel", "recall", "recess",
        "record", "refill", "refund", "refuse", "reject", "research", "segment", "subject",
        "survey", "suspect", "transfer", "transport", "update", "upgrade", "upset"
    };
    static const char *const ate_words[] = {
        "advocate", "alternate", "animate", "appropriate", "approximate",
        "articulate", "associate", "consummate", "coordinate", "degenerate",
        "delegate", "deliberate", "desolate", "duplicate", "elaborate",
        "estimate", "graduate", "intimate", "moderate", "separate"
    };
    enum { NR = 8 };
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_buf b = CLARUS_BUF_INIT;
    en_wp r[NR];
    int nv = clarus_lex_lookup(L, k, m, 0, &b, NULL), nr = 0, noun = -1, verb = -1, seg_id;
    uint8_t pk[KEY_MAX], nk[KEY_MAX], pk2[KEY_MAX];
    size_t np = 0, nn = 0, np2 = 0;
    en_hg hg;
    bool inv_aux = false;

    for (int i = 0; i < nv && nr < NR; i++) {
        b.len = 0;
        if (clarus_lex_lookup(L, k, m, i, &b, NULL) > 0 && en_wp_parse(&r[nr], b.p, b.len) == 0)
            nr++;
    }
    clarus_buf_free(&b);
    if (nr < 2)
        return 0;
    if (word > 0 && u->word[word - 1].phrase == u->word[word].phrase)
        np = word_key(fe, word - 1, pk);
    if (word + 1 < u->nword && u->word[word + 1].phrase == u->word[word].phrase)
        nn = word_key(fe, word + 1, nk);
    hg = en_homograph(L, pk, np, nk, nn, np == 0);
    if (np != 0 && word >= 2 && u->word[word - 2].phrase == u->word[word].phrase) {
        np2 = word_key(fe, word - 2, pk2);
        if (key_is(pk, np, "not")) {
            en_hg hg2 = en_homograph(L, pk2, np2, nk, nn, word == 2);
            if (hg2 == EN_HG_PAST || hg2 == EN_HG_VERB)
                hg = hg2;
        } else if (is_inv_aux(L, pk2, np2)) {
            inv_aux = true;
            if (key_is(pk, np, "he") || key_is(pk, np, "she") || key_is(pk, np, "it"))
                hg = EN_HG_VERB;
        }
    }
    seg_id = find_sorted(k, m, seg_names, sizeof seg_names / sizeof seg_names[0]);
    if (seg_id >= 0) {
        int pick = pick_segmental(seg_id, fe, u, word, pk, np, nk, nn, hg, inv_aux, r, nr);
        if (pick < 0)
            return 0;
        *w = r[pick];
        return 1;
    }
    match_sz(r, nr, &noun, &verb);
    if ((noun < 0 || verb < 0) &&
        (find_sorted(k, m, stress_shift_words,
                     sizeof stress_shift_words / sizeof stress_shift_words[0]) >= 0 ||
         (m > 3 && k[m - 1] == 's' &&
          find_sorted(k, m - 1, stress_shift_words,
                      sizeof stress_shift_words / sizeof stress_shift_words[0]) >= 0)))
        match_stress_shift(r, nr, &noun, &verb);
    if ((noun < 0 || verb < 0) &&
        find_sorted(k, m, ate_words, sizeof ate_words / sizeof ate_words[0]) >= 0)
        match_ate(r, nr, &noun, &verb);
    if (hg == EN_HG_PAST)
        hg = EN_HG_NOUN;
    if (noun < 0 || verb < 0 || (hg != EN_HG_NOUN && hg != EN_HG_VERB))
        return 0;
    *w = r[hg == EN_HG_NOUN ? noun : verb];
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
            size_t m = 0;
            en_wp w;

            for (size_t i = 0; i < n && m < KEY_MAX; i++) {
                uint8_t c = letters[i];
                if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
                if ((c >= 'a' && c <= 'z') || c == '\'')
                    k[m++] = c;
            }
            if (m != 0 && homograph(fe, u, word, k, m, &w) == 1) {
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
