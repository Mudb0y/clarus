/* lang/en/src/caps.c -- acronym/initialism vs. word classification and camel-case splitting.
   Contract: en.h.

   Decides phonotactically whether a letter run is pronounced as a word or spelled letter-by-letter
   (vowelless tokens and tokens starting with illegal English onset clusters are spelled; tokens
   forming plausible syllables pass to word pronunciation or lexicon lookup). Orthographic onset
   and coda cluster tables follow standard English phonotactics. */
#include "abbrev_int.h"
#include "pack/schema.h"
#include "text/lex.h"

/* ---- the letters of clusters ---------------------------------------------------------------- */

/* Permitted orthographic onset and coda consonant clusters for pronouncing uppercase tokens as words. */
static const char *const ONSET2[] = {
    "bh", "bl", "br", "ch", "cl", "cr", "cz", "dh", "dj", "dr", "dw", "fl", "fr", "gh", "gl", "gn", "gr", "gw",
    "kh", "kl", "kn", "kr", "kv", "ll", "mc", "mn", "ph", "pl", "pn", "pr", "ps", "pt", "qw", "rh", "sc", "sh",
    "sk", "sl", "sm", "sn", "sp", "sq", "sr", "st", "sv", "sw", "th", "tr", "ts", "tw", "tz", "vr", "wh", "wr",
    "zh", NULL
};
static const char *const ONSET3[] = {
    "chl", "chr", "phl", "phr", "psp", "sch", "scl", "scr", "shl", "shm", "shr", "shw", "skr", "sph", "spl",
    "spr", "str", "thr", "thw", NULL
};
static const char *const ONSET4[] = {
    "schl", "schn", "schw", NULL
};
/* Additional Slavic, Germanic, and loanword onsets permitted for non-all-caps words so foreign
   names (e.g. szczecin, dzerzhinsky, szechuan, pfennig) are not split into spelled letters while
   keeping all-caps acronym classification strict (e.g. VLAN, ZLIB). */
static const char *const ONSET2_EXT[] = {
    "cs", "dz", "gd", "kw", "pf", "rz", "sz", "vl", "zb", "zd", "zl", "zn", "zs", "zv", NULL
};
static const char *const ONSET3_EXT[] = {
    "chm", "dzw", "krz", "pfl", "pfr", "prz", "szk", "szl", "szm", "szn", "szp", "szt", "szw",
    "trz", "zdr", NULL
};
static const char *const ONSET4_EXT[] = {
    "schm", "schp", "schr", "scht", "szcz", "tsch", NULL
};
static const char *const CODA2[] = {
    "bb", "bs", "cc", "ch", "ck", "cs", "ct", "dd", "dr", "ds", "ff", "fs", "ft", "gg", "gh", "gn", "gs", "hh",
    "hl", "hm", "hn", "hr", "hs", "ht", "kk", "ks", "ld", "lf", "lk", "ll", "lm", "lp", "ls", "lt", "lz", "mb",
    "mm", "mn", "mp", "ms", "nc", "nd", "ng", "nh", "nk", "nn", "ns", "nt", "nx", "ph", "pp", "ps", "pt", "rb",
    "rc", "rd", "rf", "rg", "rk", "rl", "rm", "rn", "rp", "rr", "rs", "rt", "rz", "sc", "sh", "sk", "sm", "sp",
    "ss", "st", "th", "ts", "tt", "tz", "vs", "vv", "wd", "wk", "wl", "wn", "ws", "ww", "xt", "xx", "zs", "zz",
    NULL
};
static const char *const CODA3[] = {
    "tch", "nch", "dge", "ngs", "ght", "nth", "rth", "lth", "mph", "lch", "rch", "rsh", "lsh", "thm", "cts",
    "xts", "ths", "ngth", "nths", "ghts", "rtz", NULL
};

static bool all_upper(const clarus_langdata *d, const uint8_t *s, size_t n);

static bool in_list(const char *const *list, const uint8_t *s, size_t n)
{
    for (; *list != NULL; list++)
        if (strlen(*list) == n && memcmp(*list, s, n) == 0)
            return true;
    return false;
}

/* Letters are looked at as small unaccented letters. */
static size_t fold(const clarus_langdata *d, const uint8_t *s, size_t n, uint8_t *out, size_t cap)
{
    size_t k = 0;

    for (size_t i = 0; i < n && k < cap; i++)
        out[k++] = ab_base(d, ab_lower(d, s[i]));
    return k;
}

static bool is_vowel(const uint8_t *s, size_t n, size_t i) { return ab_vowel_letter(s, n, i); }

static bool onset_ok(const uint8_t *c, size_t n, const uint8_t *after, bool strict_caps)
{
    if (n == 0)
        return true;
    if (n == 1)
        return c[0] != 'q' || (after != NULL && after[0] == 'u');
    if (n == 2)
        return in_list(ONSET2, c, 2) || (!strict_caps && in_list(ONSET2_EXT, c, 2)) ||
               (c[0] == 's' && c[1] == 'q' && after != NULL && after[0] == 'u');
    if (n == 3)
        return in_list(ONSET3, c, 3) || (!strict_caps && in_list(ONSET3_EXT, c, 3)) ||
               (c[0] == 'm' && c[1] == 'c') ||
               (c[0] == 's' && c[1] == 'q' && after != NULL && after[0] == 'u');
    if (n == 4)
        return in_list(ONSET4, c, 4) || (!strict_caps && in_list(ONSET4_EXT, c, 4));
    return false;
}

/* Whether a consonant stretch is a legal syllable coda. Outside-lexicon checks use the strict
   CODA2/CODA3 lists; general words allow any plausible English ending without q or j (so real
   lexicon words like "doubt" or "debts" are not mistakenly spelled out). */
static bool coda_ok(const uint8_t *c, size_t n, bool measured)
{
    if (n == 0)
        return true;
    if (n == 1)
        return c[0] != 'q' && c[0] != 'j';
    if (n == 2)
        return measured ? in_list(CODA2, c, 2)
                        : (memchr(c, 'q', 2) == NULL && memchr(c, 'j', 2) == NULL && (c[1] != 'x' || c[0] == 'n' || c[0] == 'l'));
    if (measured && in_list(CODA3, c, n))
        return true;
    if (n >= 3 && n <= 5 && strchr("stdh", c[n - 1]) != NULL)
        return coda_ok(c, n - 1, measured);
    return !measured && n == 3 && memchr(c, 'q', 3) == NULL && memchr(c, 'j', 3) == NULL;
}

static bool cluster_ok(const uint8_t *c, size_t n, const uint8_t *after, bool measured, bool strict_caps)
{
    bool ok = false;

    if (n <= 2)
        ok = c[0] != 'j' && (measured || c[n > 1 ? 1 : 0] != 'q');     /* short medial cluster check */
    for (size_t cut = 0; cut <= n && !ok; cut++)
        ok = coda_ok(c, cut, measured) && onset_ok(c + cut, n - cut, after, strict_caps);
    return ok;
}

bool caps_sayable(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t f[160];
    size_t k;

    if (n == 0 || n > sizeof f)
        return n > sizeof f;
    k = fold(d, s, n, f, sizeof f);
    for (size_t i = 0; i < k; i++)
        if (is_vowel(f, k, i))
            return true;
    return false;
}

bool caps_sayable_strict(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t f[160];
    size_t k, i = 0, j;
    bool upper, measured;

    if (n == 0 || n > sizeof f)
        return n > sizeof f;
    k = fold(d, s, n, f, sizeof f);
    /* use strict coda table for all-uppercase tokens and words absent from the lexicon */
    upper = all_upper(d, s, n);
    measured = upper || (clarus_lex_words(d) > 0 && !clarus_lex_has(d, f, k));
    while (i < k && !is_vowel(f, k, i))
        i++;
    if (i == k || !onset_ok(f, i, f + i, upper))
        return false;
    for (;;) {
        while (i < k && is_vowel(f, k, i))
            i++;
        for (j = i; j < k && !is_vowel(f, k, j); j++)
            ;
        if (j == k)
            return coda_ok(f + i, k - i, measured);                   /* the end */
        if (!cluster_ok(f + i, j - i, f + j, measured, upper))
            return false;
        i = j;
    }
}

/* ---- letters ------------------------------------------------------------------------------- */

static size_t run_of_letters(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    size_t i = 0;

    while (i < n && ab_is_letter(d, s[i]))
        i++;
    return i;
}

/* The plural or possessive ending of a token of capitals, which goes onto the last letter. */
static size_t ending_len(const uint8_t *s, size_t n, bool *possessive)
{
    *possessive = false;
    if (n >= 3 && s[n - 2] == '\'' && (s[n - 1] == 's' || s[n - 1] == 'S')) {
        *possessive = true;
        return 2;
    }
    if (n >= 3 && s[n - 1] == 's')
        return 1;
    return 0;
}

static bool all_upper(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!ab_is_letter(d, s[i]) || !ab_is_upper(d, s[i]))
            return false;
    return n != 0;
}

/* Spell s[0..n) letter by letter, attaching plural or possessive `ending` onto the final letter. */
static int spell_with_ending(clarus_front *fe, const uint8_t *s, size_t n, const uint8_t *end, size_t en)
{
    int rc = 0;

    for (size_t i = 0; i + 1 < n && rc >= 0; i++)
        rc = ab_say_letter(fe, s[i]);
    if (rc < 0 || n == 0)
        return rc;
    if (en == 0)
        return ab_say_letter(fe, s[n - 1]);
    {
        uint8_t w[8];
        size_t k = 0;

        w[k++] = ab_lower(clarus_front_data(fe), s[n - 1]);
        if (en >= 2 && end[0] == '\'') {                   /* the possessive: D's */
            for (size_t i = 0; i < en && k < sizeof w; i++)
                w[k++] = ab_lower(clarus_front_data(fe), end[i]);
        } else {                                            /* a plural of a letter is written D's */
            w[k++] = '\'';
            w[k++] = 's';
        }
        return clarus_front_emit_word(fe, w, k, CLARUS_EW_LETTER);
    }
}

bool caps_is_dotted_degree(const clarus_langdata *d, const clarus_tok *tok)
{
    const uint8_t *s;
    size_t n, k = 0, pieces = 0;
    bool has_single = false, has_two = false;

    if (tok == NULL || tok->len <= tok->body || tok->s[tok->body] != '.')
        return false;
    s = tok->s;
    n = tok->body;
    if (n < 4)
        return false;
    while (k < n) {
        size_t rl = 0;

        while (k + rl < n && ab_is_letter(d, s[k + rl]))
            rl++;
        if (rl == 1) {
            if (!ab_is_upper(d, s[k]))
                return false;
            has_single = true;
        } else if (rl == 2) {
            bool title = ab_is_upper(d, s[k]) && !ab_is_upper(d, s[k + 1]);
            bool lead_ll = pieces == 0 && s[k] == 'L' && s[k + 1] == 'L';

            if (!title && !lead_ll)
                return false;
            has_two = true;
        } else {
            return false;
        }
        pieces++;
        k += rl;
        if (k < n) {
            if (s[k] != '.' || k + 1 == n)
                return false;
            k++;
        }
    }
    return pieces >= 2 && has_single && has_two;
}

/* Dotted letter runs (K.D.O, k.d.o, Ph.D., Pl.Gr): dots in initialisms and dotted degrees stay
   silent, while dots after multi-letter pieces in other runs are spoken as "dot". Returns 1 if
   matched, 0 otherwise. */
static int dotted(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, i = 0, pieces = 0;
    bool degree;

    if (n < 3)
        return 0;
    while (i < n) {
        size_t r = run_of_letters(d, s + i, n - i);

        if (r == 0)
            return 0;
        pieces++;
        i += r;
        if (i == n)
            break;
        if (s[i] != '.')
            return 0;
        i++;
        if (i == n)
            return 0;                                       /* (a stop at the end is not in the body) */
    }
    if (pieces < 2)
        return 0;
    degree = caps_is_dotted_degree(d, tok);
    i = 0;
    for (size_t p = 0; p < pieces; p++) {
        size_t r = run_of_letters(d, s + i, n - i);
        int rc;

        if (r == 1)
            rc = ab_say_letter(fe, s[i]);
        else
            rc = ab_say_part(fe, s + i, r) >= 0 ? 0 : CLARUS_E_INTERNAL;
        if (rc < 0)
            return rc;
        i += r;
        if (i < n) {
            if (r > 1 && !degree && (rc = ab_say_text(fe, "dot", 0)) < 0)
                return rc;
            i++;
        }
    }
    return 1;
}

/* Return true if s[0..n) should be spelled letter by letter: vowelless runs, 2- to 3-letter
   uppercase tokens absent from the lexicon, or uppercase runs failing phonotactic syllable
   structure or lacking any consonant. */
static bool letters_not_word(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t f[160];
    size_t k;
    bool consonant = false;

    if (n < 2)
        return false;
    if (!caps_sayable(d, s, n)) {
        bool some_upper = false;

        for (size_t i = 0; i < n && !some_upper; i++)
            if (ab_is_upper(d, s[i]))
                some_upper = true;
        if (!some_upper && n >= 3 && n <= sizeof f && clarus_lex_words(d) > 0) {
            k = fold(d, s, n, f, sizeof f);
            if (clarus_lex_has(d, f, k))
                return false;
        }
        return true;
    }
    if (!all_upper(d, s, n))
        return false;
    if (n > sizeof f)
        return false;
    k = fold(d, s, n, f, sizeof f);
    if (k <= 3 && clarus_lex_words(d) > 0 && !clarus_lex_has(d, f, k))
        return true;
    /* 4+ letter uppercase words already in the lexicon (JSON, YAML, TOML, SCSI, DEBT, DOUBT, etc.)
       pass to lexicon_spells / word lookup instead of being rejected by orthographic onset/coda tables. */
    if (k >= 4 && clarus_lex_words(d) > 0 && clarus_lex_has(d, f, k))
        return false;
    for (size_t i = 0; i < k; i++)
        if (!ab_vowel_letter(f, k, i))
            consonant = true;
    if (!consonant && clarus_lex_words(d) > 0 && clarus_lex_has(d, f, k))
        return false;
    return !consonant || !caps_sayable_strict(d, s, n);
}

/* The phonemes of a lexicon entry (the notation of text/pron.h, without the brackets) without its stress
   digits and syllable dots. */
static size_t bare_phonemes(const clarus_buf *b, uint8_t *out, size_t cap)
{
    size_t k = 0;

    for (size_t i = 0; i < b->len && k < cap; i++)
        if (b->p[i] != '.' && !(b->p[i] >= '0' && b->p[i] <= '9'))
            out[k++] = b->p[i];
    return k;
}

/* Can got[pos..ng) be the names of the letters low[idx..n) one after the other, each by one of its entries? */
static bool names_match(const clarus_langdata *d, const uint8_t *low, size_t n, size_t idx, const uint8_t *got,
                        size_t ng, size_t pos, int depth)
{
    int cnt;

    if (idx == n)
        return pos == ng;
    if (depth > 8)
        return false;
    {
        clarus_buf c0 = CLARUS_BUF_INIT;

        cnt = clarus_lex_lookup(d, &low[idx], 1, 0, &c0, NULL);
        clarus_buf_free(&c0);
    }
    for (int w = 0; w < cnt; w++) {
        clarus_buf b = CLARUS_BUF_INIT;
        uint8_t nm[24];
        size_t m;
        bool ok = false;

        if (clarus_lex_lookup(d, &low[idx], 1, w, &b, NULL) > 0) {
            m = bare_phonemes(&b, nm, sizeof nm);
            ok = m > 0 && pos + m <= ng && memcmp(nm, got + pos, m) == 0 &&
                 names_match(d, low, n, idx + 1, got, ng, pos + m, depth + 1);
        }
        clarus_buf_free(&b);
        if (ok)
            return true;
    }
    return false;
}

/* A token of capitals the open lexicon spells: one of its entries is the names of its letters one after the
   other (the dictionary the lexicon comes from writes the acronyms it knows out that way), the
   names being the lexicon's own entries of the single letters. A property of the token and the published
   lexicon, not a list of tokens. */
static bool lex_spells_token(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t low[8], got[96];
    int cnt;

    if (n < 2 || n > 6 || !all_upper(d, s, n))     /* 2- to 6-letter uppercase tokens */
        return false;
    fold(d, s, n, low, sizeof low);
    {
        clarus_buf c0 = CLARUS_BUF_INIT;

        cnt = clarus_lex_lookup(d, low, n, 0, &c0, NULL);
        clarus_buf_free(&c0);
    }
    for (int w = 0; w < cnt; w++) {
        clarus_buf b = CLARUS_BUF_INIT;
        bool ok = false;

        if (clarus_lex_lookup(d, low, n, w, &b, NULL) > 0)
            ok = names_match(d, low, n, 0, got, bare_phonemes(&b, got, sizeof got), 0, 0);
        clarus_buf_free(&b);
        if (ok)
            return true;
    }
    return false;
}

static const uint8_t *pack_table_cell(const clarus_langdata *d, const char *name, const uint8_t *k, size_t kn,
                                      size_t *cn)
{
    const clarus_pk_dirent *e = clarus_pack_find(&d->pack, name);
    const uint8_t *tab;
    int row;

    *cn = 0;
    if (e == NULL || e->size < sizeof(clarus_pk_table))
        return NULL;
    tab = clarus_pack_data(&d->pack, e);
    if (tab == NULL)
        return NULL;
    row = clarus_pk_table_find((const clarus_pk_table *)(const void *)tab, e->size, k, kn);
    if (row < 0)
        return NULL;
    return clarus_pk_table_cell((const clarus_pk_table *)(const void *)tab, e->size, (uint32_t)row, 1, cn);
}

static bool cell_eq(const uint8_t *c, size_t cn, const char *w)
{
    size_t l = strlen(w);

    return c != NULL && cn == l && memcmp(c, w, l) == 0;
}

/* An all-caps neighbor word (not itself an initialism) indicating an all-caps phrase. */
static bool upper_prose_neighbor(const clarus_langdata *d, const clarus_tok *tok)
{
    return tok->body >= 2 && all_upper(d, tok->s, tok->body) &&
           !letters_not_word(d, tok->s, tok->body) && !lex_spells_token(d, tok->s, tok->body);
}

/* True only when all-caps "US" functions grammatically as the object pronoun "us" (e.g. "JOIN US",
   "FOR US ALL"), keeping country-modifier headings/phrases ("US GOVERNMENT", "THE US ECONOMY",
   "IN US HISTORY", "FOR US CITIZENS") spelled as "U S". */
static bool us_is_pronoun(clarus_front *fe, const clarus_langdata *d, const clarus_tok *tok)
{
    clarus_tok pt, nt;
    bool has_prev, has_next, prev_prose, next_prose;
    uint8_t plow[32], nlow[32];
    const uint8_t *pfc, *pvc, *nfc, *nvc;
    size_t pfcn = 0, pvcn = 0, nfcn = 0, nvcn = 0;
    bool prev_prep, prev_verb;

    memset(&pt, 0, sizeof pt);
    memset(&nt, 0, sizeof nt);
    has_prev = clarus_front_peek(fe, -1, &pt) == 1 && pt.len == pt.body;
    has_next = tok->len == tok->body && clarus_front_peek(fe, 1, &nt) == 1;
    prev_prose = has_prev && upper_prose_neighbor(d, &pt);
    next_prose = has_next && upper_prose_neighbor(d, &nt);
    if (!prev_prose)
        return false;
    if (pt.body > sizeof plow)
        return false;
    fold(d, pt.s, pt.body, plow, sizeof plow);
    pfc = pack_table_cell(d, "table/func", plow, pt.body, &pfcn);
    pvc = pack_table_cell(d, "table/verbs", plow, pt.body, &pvcn);
    prev_prep = cell_eq(pfc, pfcn, "prep") || cell_eq(pfc, pfcn, "prep-long");
    prev_verb = pvc != NULL || cell_eq(pfc, pfcn, "light") || cell_eq(pfc, pfcn, "saying") ||
                cell_eq(pfc, pfcn, "do") || cell_eq(pfc, pfcn, "have");
    if (!prev_prep && !prev_verb)
        return false;
    if (!next_prose)
        return true;
    if (nt.body > sizeof nlow)
        return false;
    fold(d, nt.s, nt.body, nlow, sizeof nlow);
    nfc = pack_table_cell(d, "table/func", nlow, nt.body, &nfcn);
    if (nfc != NULL)
        return true;
    if (prev_verb) {
        nvc = pack_table_cell(d, "table/verbs", nlow, nt.body, &nvcn);
        if (cell_eq(nvc, nvcn, "verb"))
            return true;
    }
    return false;
}

static bool lexicon_spells(clarus_front *fe, const clarus_tok *tok, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);

    if (!lex_spells_token(d, s, n))
        return false;
    if (n == 2) {
        uint8_t low[2];

        fold(d, s, 2, low, sizeof low);
        if (memcmp(low, "us", 2) == 0)
            return !us_is_pronoun(fe, d, tok);
        if (memcmp(low, "am", 2) == 0) {
            clarus_tok pt, nt;
            bool has_prev, has_next;

            memset(&pt, 0, sizeof pt);
            memset(&nt, 0, sizeof nt);
            has_prev = clarus_front_peek(fe, -1, &pt) == 1 && pt.len == pt.body;
            has_next = tok->len == tok->body && clarus_front_peek(fe, 1, &nt) == 1;
            /* Keep "I AM HERE" as a word while spelling standalone/mixed-case "AM". */
            if ((has_prev && pt.body == 1 && pt.s[0] == 'I') ||
                (has_next && nt.body == 1 && nt.s[0] == 'I') ||
                (has_prev && upper_prose_neighbor(d, &pt)) || (has_next && upper_prose_neighbor(d, &nt)))
                return false;
        }
    }
    return true;
}

/* Spell sentence-initial capital "A" as letter "ay" when followed by a finite verb, coordinator,
   unambiguous preposition, operator, or single uppercase letter (not indefinite article "a"). */
static bool spell_initial_a(const clarus_langdata *d, const clarus_tok *nt)
{
    static const char *const W[] = {
        "is", "was", "are", "were", "has", "had", "have", "does", "did",
        "could", "should", "would", "shall", "might",
        "isn't", "wasn't", "aren't", "weren't", "hasn't", "hadn't", "doesn't", "didn't",
        "and", "or", "but", "nor", "vs", "versus",
        "of", "in", "to", "for", "with", "by", "from", "at", "on", "into", "onto", "upon",
        "via", "among", "between", "against", "without", "within", "above", "below",
        "under", "before", "after", "during", "toward", "towards",
        "equals", "implies", "denotes", "represents", "exceeds", "satisfies",
        "precedes", "contains", "means"
    };
    uint8_t low[24];
    size_t bn;

    if (nt->len > 0 && strchr("=+-<>!&|:*/%", nt->s[0]) != NULL)
        return true;
    if (nt->body == 1 && ab_is_upper(d, nt->s[0]) && nt->s[0] != 'I')
        return true;
    bn = nt->body;
    if (bn == 0 || bn > sizeof low)
        return false;
    fold(d, nt->s, bn, low, sizeof low);
    for (size_t i = 0; i < sizeof W / sizeof W[0]; i++)
        if (strlen(W[i]) == bn && memcmp(low, W[i], bn) == 0)
            return true;
    return false;
}

/* A short option names its letter (including -a). For bundles like -la,
   -abc and -cftuvSUX, use the same spelling tests as for capitals. Leave
   pronounceable fragments such as -ing and -word to the hyphen reader. */
static bool short_options(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t upper[3];

    if (n == 0 || run_of_letters(d, s, n) != n)
        return false;
    if (n <= 2 || !caps_sayable_strict(d, s, n))
        return true;
    if (n > sizeof upper)
        return false;
    for (size_t i = 0; i < n; i++)
        upper[i] = s[i] >= 'a' && s[i] <= 'z' ? (uint8_t)(s[i] - 'a' + 'A') : s[i];
    return letters_not_word(d, upper, n) || lex_spells_token(d, upper, n);
}

int caps_try(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, r;
    int rc;

    if (n == 0)
        return 0;
    if (s[0] == '-' && short_options(d, s + 1, n - 1)) {
        rc = ab_say_text(fe, "dash", AB_SKIP(CLARUS_DICT_MAIN) | AB_SKIP(CLARUS_DICT_ABBV));
        if (rc >= 0)
            rc = ab_say_spelled(fe, s + 1, n - 1);
        return rc < 0 ? rc : 1;
    }
    if ((rc = dotted(fe, tok)) != 0)
        return rc;
    r = run_of_letters(d, s, n);
    if (r == 0)
        return 0;
    if (r == n && n == 1) {
        uint8_t c = ab_lower(d, s[0]);

        if (c == 'i')
            return 0;                                       /* the pronoun, which sounds as the name */
        if (c == 'a') {
            clarus_tok nt;
            if (!ab_is_upper(d, s[0]) ||
                ((tok->flags & CLARUS_TK_FIRST) != 0 && tok->len == tok->body &&
                 clarus_front_peek(fe, 1, &nt) == 1 && !spell_initial_a(d, &nt)))
                return 0;                                   /* the article */
        }
        return (rc = ab_say_letter(fe, s[0])) < 0 ? rc : 1;
    }
    /* a word of letters, a plural of letters (KDOs), the possessive of one (the KDO's) */
    {
        size_t base = r, en = 0;

        if (r == n && n >= 3 && s[n - 1] == 's' && all_upper(d, s, n - 1)) {
            base = n - 1;
            en = 1;
        } else if (r != n) {
            bool poss;

            en = ending_len(s, n, &poss);
            if (!poss || n - en != r)
                return 0;                                   /* letters and something else: not ours */
        }
        if (!letters_not_word(d, s, base) && !lexicon_spells(fe, tok, s, base))
            return 0;
        rc = spell_with_ending(fe, s, base, s + base, en);
        return rc < 0 ? rc : 1;
    }
}

/* ---- camel-case splitting and unpronounceable fallbacks ------------------------------------ */

/* "A surname with a prefix": the token begins with a particle of the table and a capital follows it. */
static bool surname_prefix(const clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    ab_tab t = ab_table(d, "affix");

    if (t.t == NULL)
        return false;
    for (size_t k = 1; k + 1 <= n && k <= 8; k++)
        if (ab_find(&t, s, k) >= 0 && k < n && ab_is_upper(d, s[k]))
            return true;
    return false;
}

/* Locate camel-case word boundaries inside mixed-case token s[0..n). */
static int division_points(const clarus_langdata *d, const uint8_t *s, size_t n, size_t *at, size_t cap)
{
    int np = 0;

    for (size_t i = 1; i < n; i++) {
        bool up = s[i] < 0x80 && ab_is_letter(d, s[i]) && ab_is_upper(d, s[i]);
        bool before_small = s[i - 1] < 0x80 && ab_is_letter(d, s[i - 1]) && !ab_is_upper(d, s[i - 1]);
        bool before_cap = s[i - 1] < 0x80 && ab_is_letter(d, s[i - 1]) && ab_is_upper(d, s[i - 1]);
        bool hit = false;

        if (!up)
            continue;
        if (before_small) {
            hit = true;
        } else if (before_cap && i + 1 < n && s[i + 1] < 0x80 && ab_is_letter(d, s[i + 1]) && !ab_is_upper(d, s[i + 1])) {
            size_t j = i + 1;

            while (j < n && s[j] < 0x80 && ab_is_letter(d, s[j]) && !ab_is_upper(d, s[j]))
                j++;
            /* not merely a single s that ends the token or stands before an apostrophe */
            hit = !((j - (i + 1)) == 1 && s[i + 1] == 's' && (j == n || s[j] == '\''));
        }
        if (hit && (size_t)np < cap)
            at[np++] = i;
    }
    return np;
}

/* Is the root volume answering for s (the token in small letters, or without a final s or 's)? */
static bool root_holds(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint8_t low[128];
    size_t k = 0;
    clarus_buf out = CLARUS_BUF_INIT;
    bool hit = false;

    if (n == 0 || n > sizeof low)
        return false;
    for (size_t i = 0; i < n; i++)
        low[k++] = ab_base(d, ab_lower(d, s[i]));
    if (clarus_front_root(fe, low, k, &out) > 0)
        hit = true;
    clarus_buf_clear(&out);
    if (!hit && k > 2 && low[k - 1] == 's' && clarus_front_root(fe, low, k - 1, &out) > 0)
        hit = true;
    clarus_buf_clear(&out);
    if (!hit && k > 3 && low[k - 1] == 's' && low[k - 2] == '\'' && clarus_front_root(fe, low, k - 2, &out) > 0)
        hit = true;
    clarus_buf_free(&out);
    if (!hit && clarus_lex_words(d) > 0) {
        if (clarus_lex_has(d, low, k))
            hit = true;
        else if (k > 2 && low[k - 1] == 's' && clarus_lex_has(d, low, k - 1))
            hit = true;
        else if (k > 3 && low[k - 1] == 's' && low[k - 2] == '\'' && clarus_lex_has(d, low, k - 2))
            hit = true;
    }
    return hit;
}

static bool find_bad_medial_cluster(const uint8_t *f, size_t start, size_t e, size_t *ci_out, size_t *cj_out)
{
    size_t i = start, j;

    while (i < e && !is_vowel(f, e, i))
        i++;
    for (;;) {
        while (i < e && is_vowel(f, e, i))
            i++;
        for (j = i; j < e && !is_vowel(f, e, j); j++)
            ;
        if (j == e)
            return false;
        if (!cluster_ok(f + i, j - i, f + j, true, false)) {
            *ci_out = i;
            *cj_out = j;
            return true;
        }
        i = j;
    }
}

static bool sayable_chunk(const clarus_langdata *d, const uint8_t *f, size_t start, size_t end)
{
    size_t len = end > start ? end - start : 0;

    return len >= 4 || (len == 3 && clarus_lex_words(d) > 0 && clarus_lex_has(d, f + start, 3));
}

static int caps_cut_depth(clarus_front *fe, const uint8_t *s, size_t n, int depth)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint8_t f[160];
    size_t k, i = 0, start = 0, v0, e, v, ci = 0, cj = 0;

    if (n == 0)
        return 1;
    if (depth >= 8 || n <= 2 || n > sizeof f)
        return ab_say_spelled(fe, s, n) < 0 ? CLARUS_E_INTERNAL : 1;
    k = fold(d, s, n, f, sizeof f);
    /* the letters before the first stretch that can open a word */
    while (i < k && !is_vowel(f, k, i))
        i++;
    v0 = i;
    if (v0 == k)
        return ab_say_spelled(fe, s, n) < 0 ? CLARUS_E_INTERNAL : 1;
    {
        size_t keep = v0;

        while (keep > 0 && !onset_ok(f + (v0 - keep), keep, f + v0, false))
            keep--;
        start = v0 - keep;
    }
    /* the end: the longest stretch of consonants at the end that a syllable can hold */
    v = k;
    while (v > start && !is_vowel(f, k, v - 1))
        v--;
    e = v;
    for (size_t c = v; c <= k; c++)
        if (coda_ok(f + v, c - v, true))
            e = c;
    /* When peeling leading consonants from an illegal onset (e.g. vscode -> v + scode),
       prefer peeling further if that exposes a real lexicon word (e.g. v s + code, l s + mod). */
    if (start > 0 && start < v0 && clarus_lex_words(d) > 0 && !clarus_lex_has(d, f + start, e - start)) {
        for (size_t st2 = start + 1; st2 <= v0; st2++) {
            if (e - st2 >= 3 && onset_ok(f + st2, v0 - st2, f + v0, false) &&
                clarus_lex_has(d, f + st2, e - st2)) {
                start = st2;
                break;
            }
        }
    }
    if ((start > 0 || e < k) && !sayable_chunk(d, f, start, e))
        return ab_say_spelled(fe, s, n) < 0 ? CLARUS_E_INTERNAL : 1;
    if (e - start > 3 && find_bad_medial_cluster(f, start, e, &ci, &cj)) {
        size_t split = 0;

        for (size_t cut = cj - ci + 1; cut-- > 0;) {
            if (coda_ok(f + ci, cut, true) && sayable_chunk(d, f, start, ci + cut)) {
                if (ci + cut - start == 3 && clarus_lex_has(d, f + start, 3)) {
                    split = ci + cut;
                    break;
                }
                if (split == 0)
                    split = ci + cut;
            }
        }
        if (split == 0) {
            size_t keep = cj - ci;

            while (keep > 0 && !onset_ok(f + (cj - keep), keep, f + cj, false))
                keep--;
            if (cj - keep > start) {
                for (size_t t = 0; t < cj - keep; t++)
                    if (ab_say_letter(fe, s[t]) < 0)
                        return CLARUS_E_INTERNAL;
                return caps_cut_depth(fe, s + (cj - keep), k - (cj - keep), depth + 1);
            }
            return ab_say_spelled(fe, s, n) < 0 ? CLARUS_E_INTERNAL : 1;
        }
        for (size_t t = 0; t < start; t++)
            if (ab_say_letter(fe, s[t]) < 0)
                return CLARUS_E_INTERNAL;
        if (caps_cut_depth(fe, s + start, split - start, depth + 1) < 0)
            return CLARUS_E_INTERNAL;
        return caps_cut_depth(fe, s + split, k - split, depth + 1);
    }
    for (size_t t = 0; t < start; t++)
        if (ab_say_letter(fe, s[t]) < 0)
            return CLARUS_E_INTERNAL;
    if (e > start && ab_say_part(fe, s + start, e - start) < 0)
        return CLARUS_E_INTERNAL;
    for (size_t t = e; t < k; t++)
        if (ab_say_letter(fe, s[t]) < 0)
            return CLARUS_E_INTERNAL;
    return 1;
}

/* Split unpronounceable lowercase strings into pronounceable substrings and spelled letters. */
int caps_cut(clarus_front *fe, const uint8_t *s, size_t n)
{
    return caps_cut_depth(fe, s, n, 0);
}

static bool is_active_abbr(clarus_front *fe, const clarus_langdata *d, const clarus_text_state *ts,
                           const clarus_tok *tok, const uint8_t *s, size_t n)
{
    ab_tab t;
    int row;
    const uint8_t *cls, *a, *nt;
    size_t cn = 0, an = 0, nn = 0;

    if (ts == NULL || ts->abbreviations == 0)
        return false;
    t = ab_table(d, "abbr");
    row = ab_find(&t, s, n);
    if (row < 0)
        return false;
    cls = ab_cell(&t, row, 1, &cn);
    if (cls == NULL)
        return false;
    if ((cn == 8 && memcmp(cls, "courtesy", 8) == 0) || (cn == 3 && memcmp(cls, "pos", 3) == 0))
        return true;
    if ((cn == 3 && memcmp(cls, "num", 3) == 0) || (cn == 5 && memcmp(cls, "month", 5) == 0))
        return clarus_front_next_token(fe, &nt, &nn) == 0 && nt != NULL && nn > 0 && ab_is_digit(nt[0]);
    if (ts->builtin_dict != 0) {
        bool dot_ok = tok != NULL && tok->len > tok->body && tok->s[tok->body] == '.';

        if ((cn == 5 && (memcmp(cls, "plain", 5) == 0 || memcmp(cls, "title", 5) == 0)) ||
            (dot_ok && cn == 9 && (memcmp(cls, "plain-dot", 9) == 0 || memcmp(cls, "title-dot", 9) == 0))) {
            a = ab_cell(&t, row, 2, &an);
            return a != NULL && !(an == 1 && a[0] == '-');
        }
    }
    return false;
}

int caps_fallback(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const clarus_text_state *ts = clarus_front_state(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, r;

    if (n < 2 || ts == NULL || ts->builtin_dict == 0)
        return 0;
    r = run_of_letters(d, s, n);
    if (r == 0 || (r != n && !(n - r == 2 && s[r] == '\'' && (s[n - 1] == 's' || s[n - 1] == 'S'))))
        return 0;                                           /* a token of letters, and nothing else */
    {
        size_t at[16];
        int np = division_points(d, s, r, at, 16);

        if (np > 0) {
            size_t prev = 0;

            /* a token of capitals ending in S, X or Z with s or es: the plural of an abbreviation */
            if (r >= 4 && s[r - 1] == 's') {
                size_t u = r - 1;

                if (u >= 2 && s[u - 1] == 'e' && u >= 3)
                    u--;
                if (u >= 3 && all_upper(d, s, u) && (s[u - 1] == 'S' || s[u - 1] == 'X' || s[u - 1] == 'Z')) {
                    return spell_with_ending(fe, s, u, s + u, r - u) < 0 ? CLARUS_E_INTERNAL : 1;
                }
            }
            if (surname_prefix(fe, s, r) || root_holds(fe, s, r))
                return 0;
            for (int p = 0; p <= np; p++) {
                size_t end = p < np ? at[p] : n;

                if (end > prev && ab_say_part(fe, s + prev, end - prev) < 0)
                    return CLARUS_E_INTERNAL;
                prev = end;
            }
            return 1;
        }
    }
    /* a token of letters only, in small letters or in capitals: could it be one word? */
    if (r != n || r < 2 || root_holds(fe, s, r))
        return 0;
    for (size_t i = 0; i < r; i++)
        if (ab_is_upper(d, s[i]))
            return 0;
    if (is_active_abbr(fe, d, ts, tok, s, r))
        return 0;
    if (r == 2)
        return ab_say_spelled(fe, s, 2) < 0 ? CLARUS_E_INTERNAL : 1;
    if (caps_sayable_strict(d, s, r))
        return 0;
    return caps_cut(fe, s, r);
}
