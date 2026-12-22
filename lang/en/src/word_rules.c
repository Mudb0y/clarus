/*
 * lang/en/src/word_rules.c -- English syllabification, stress repair, and dialect allophony (word.h).
 *
 * Syllables divide by maximal onset (Kahn 1976; Giegerich 1992 ch. 6), respecting prefix and
 * compound boundaries and EN_CV_* adjustments. US English applies intervocalic/post-r t/d flapping
 * to F and syllabic /n/ coalescence (didn't -> .1dI.0dNt) with glottalization of preceding /t/.
 * Final schwa + l stays two phones (simple -> .1sIm.0pxl).
 */
#include <string.h>

#include "word.h"

bool en_is_nucleus(uint8_t c)
{
    return c != 0 && strchr("iIeEAacoUuHxXRYWONML@", c) != NULL;
}

static bool full_vowel(uint8_t c) { return en_is_nucleus(c) && strchr("xXRNM", c) == NULL; }

int en_wp_parse(en_wp *w, const uint8_t *s, size_t n)
{
    int digit = -1, cur_st = -1;
    bool brk = true, nuc = false;
    uint8_t last = 0;                           /* the nucleus just before, while no consonant has come between */

    memset(w, 0, sizeof *w);
    for (size_t i = 0; i < n; i++) {
        uint8_t c = s[i];

        if (c == '.') { brk = true; nuc = false; continue; }
        if (c >= '0' && c <= '2') { digit = c - '0'; continue; }
        if (c == '\'' || c == ' ') continue;
        if (w->n >= EN_W_MAX) return -1;
        w->ph[w->n] = c;
        w->syl[w->n] = brk;
        if (brk && w->n > 0 && !en_is_nucleus(w->ph[w->n - 1]) && w->ph[w->n - 1] != 'G' &&
            (en_is_nucleus(c) ||
             ((cur_st == 1 || cur_st == 2) && (digit == 1 || digit == 2) &&
              !(w->ph[w->n - 1] == 'n' && c == 'y' && !(i + 1 < n && s[i + 1] == 'u')))))
            w->part[w->n] = 1;
        brk = false;
        if (en_is_nucleus(c)) {
            w->st[w->n] = (uint8_t)(digit < 0 ? 0 : digit);
            cur_st = w->st[w->n];
            digit = -1;
            /* the second vowel of a centring diphthong (Ix, Ex, Ux, Yx, Wx): the schwa that follows
               one of the vowels that such a diphthong begins with, in the written syllable */
            if (nuc && !w->syl[w->n] && c == 'x' && last != 0 && strchr("IEUYW", last) != NULL)
                w->join[w->n] = 1;
            nuc = true;
            last = c;
        } else {
            w->st[w->n] = EN_W_CONS;
            nuc = false;                        /* a consonant between: the next vowel is a syllable's own */
        }
        w->n++;
    }
    return w->n > 0 ? 0 : -1;
}

/* ---- syllables --------------------------------------------------------------------------------- */

/* The legal onsets of English, in our symbols (two and three consonants; any single consonant but
   G begins a syllable). */
static const char *const onset2[] = {
    "pr", "br", "tr", "dr", "kr", "gr", "fr", "Tr", "Sr",
    "pl", "bl", "kl", "gl", "fl", "sl",
    "tw", "dw", "kw", "gw", "sw", "Tw", "hw",
    "py", "by", "ky", "gy", "fy", "vy", "my", "hy",
    "sp", "st", "sk", "sm", "sn", "sf", NULL
};
static const char *const onset3[] = { "spr", "str", "skr", "spl", "skw", "spy", "sky", NULL };

static bool in_list(const char *const *l, const uint8_t *s, int k)
{
    for (int i = 0; l[i] != NULL; i++)
        if ((int)strlen(l[i]) == k && memcmp(l[i], s, (size_t)k) == 0)
            return true;
    return false;
}

static bool onset_ok(const uint8_t *s, int k, unsigned off)
{
    if (k == 1)
        return s[0] != 'G';
    if (k == 2) {
        if (!(off & EN_CV_ONSET_NY) && s[0] == 'n' && s[1] == 'y') return true;
        if (!(off & EN_CV_NO_SM) && s[0] == 's' && s[1] == 'm') return false;
        return in_list(onset2, s, 2);
    }
    if (k == 3)
        return in_list(onset3, s, 3);
    return false;
}

void en_wp_syllabify(en_wp *w, unsigned off)
{
    int prev = -1;

    for (int i = 0; i < w->n; i++)
        w->syl[i] = 0;
    for (int i = 0; i < w->n; i++) {
        int k, start = -1;

        if (!en_is_nucleus(w->ph[i]))
            continue;
        if (w->join[i] && prev >= 0) {          /* the second vowel of a centring diphthong */
            prev = i;
            continue;
        }
        if (prev < 0) {
            w->syl[0] = 1;
            prev = i;
            continue;
        }
        for (int j = prev + 1; j <= i; j++)
            if (w->part[j]) { start = j; break; }
        if (start < 0) {
            int nc = i - prev - 1;

            for (k = nc; k > 0; k--)
                if (onset_ok(w->ph + i - k, k, off))
                    break;
            if (!(off & EN_CV_LR_CODA) && nc == 1 && k == 1 && (w->ph[i - 1] == 'l' || w->ph[i - 1] == 'r') &&
                (w->st[prev] == 1 || w->st[prev] == 2) && w->st[i] == 0 &&
                (w->ph[i - 1] == 'r' || strchr("xXIR", w->ph[i]) != NULL))
                k = 0;
            start = i - k;
        }
        w->syl[start] = 1;
        prev = i;
    }
    if (w->n > 0)
        w->syl[0] = 1;
}

/* ---- editing ----------------------------------------------------------------------------------- */

static void del(en_wp *w, int i)
{
    memmove(w->ph + i, w->ph + i + 1, (size_t)(w->n - i - 1));
    memmove(w->st + i, w->st + i + 1, (size_t)(w->n - i - 1));
    memmove(w->syl + i, w->syl + i + 1, (size_t)(w->n - i - 1));
    memmove(w->part + i, w->part + i + 1, (size_t)(w->n - i - 1));
    memmove(w->join + i, w->join + i + 1, (size_t)(w->n - i - 1));
    w->n--;
}

static bool ins(en_wp *w, int i, uint8_t c, uint8_t st)
{
    if (w->n >= EN_W_MAX) return false;
    memmove(w->ph + i + 1, w->ph + i, (size_t)(w->n - i));
    memmove(w->st + i + 1, w->st + i, (size_t)(w->n - i));
    memmove(w->syl + i + 1, w->syl + i, (size_t)(w->n - i));
    memmove(w->part + i + 1, w->part + i, (size_t)(w->n - i));
    memmove(w->join + i + 1, w->join + i, (size_t)(w->n - i));
    w->join[i] = 0;
    w->ph[i] = c;
    w->st[i] = st;
    w->syl[i] = 0;
    w->part[i] = 0;
    w->n++;
    return true;
}

static bool is_vr(uint8_t c) { return en_is_nucleus(c); }

/* ---- the rules ----------------------------------------------------------------------------------- */

/* Whether a nucleus stands before the word's first primary stress. */
static bool before_primary(const en_wp *w, int i)
{
    for (int j = i + 1; j < w->n; j++)
        if (w->st[j] == 1) return true;
    return false;
}

/* Whether the letters hold s. */
static bool spelt(const uint8_t *letters, size_t n, const char *s)
{
    size_t k = strlen(s);
    for (size_t i = 0; i + k <= n; i++)
        if (memcmp(letters + i, s, k) == 0) return true;
    return false;
}

static bool ends(const uint8_t *letters, size_t n, const char *s)
{
    size_t k = strlen(s);
    return n >= k && memcmp(letters + n - k, s, k) == 0;
}

static bool starts(const uint8_t *letters, size_t n, const char *s)
{
    size_t k = strlen(s);
    return n >= k && memcmp(letters, s, k) == 0;
}

static bool is_schwa(uint8_t c) { return c == 'x' || c == 'X'; }

/* Set an explicit morpheme boundary at idx, overriding any earlier boundary that en_wp_parse
   inferred inside the same intervocalic consonant cluster from lexicon syllable dots. */
static void set_part(en_wp *w, int idx)
{
    for (int j = idx - 1; j > 0 && !en_is_nucleus(w->ph[j]); j--)
        w->part[j] = 0;
    w->part[idx] = 1;
}

/* Preserve transparent morpheme boundaries on lexicon entries (where en_wp_parse did not set
   w->part[] before unstressed consonant-initial suffixes, -over compounds, or stressed prefixes)
   so maximal-onset syllabification and US flapping never smear across morphemes. */
static void mark_morpheme_parts(en_wp *w, const uint8_t *letters, size_t n)
{
    int m = w->n;

    /* consonant-initial suffixes: -less*, -ness*, -ful*, -worthy*, -ward*, -sly/-sely, -like, -wise */
    if (ends(letters, n, "lessnesses") && n >= 12 && m >= 9 &&
        w->ph[m - 8] == 'l' && is_schwa(w->ph[m - 7]) && w->st[m - 7] == 0 && w->ph[m - 6] == 's' &&
        w->ph[m - 5] == 'n' && is_schwa(w->ph[m - 4]) && w->st[m - 4] == 0 && w->ph[m - 3] == 's') {
        set_part(w, m - 8);
        set_part(w, m - 5);
    } else if (ends(letters, n, "lessness") && n >= 10 && m >= 7 &&
               w->ph[m - 6] == 'l' && is_schwa(w->ph[m - 5]) && w->st[m - 5] == 0 && w->ph[m - 4] == 's' &&
               w->ph[m - 3] == 'n' && is_schwa(w->ph[m - 2]) && w->st[m - 2] == 0 && w->ph[m - 1] == 's') {
        set_part(w, m - 6);
        set_part(w, m - 3);
    } else if (ends(letters, n, "lessly") && n >= 8 && m >= 6 &&
               w->ph[m - 5] == 'l' && is_schwa(w->ph[m - 4]) && w->st[m - 4] == 0 && w->ph[m - 3] == 's' &&
               w->ph[m - 2] == 'l' && w->ph[m - 1] == 'i' && w->st[m - 1] == 0) {
        set_part(w, m - 5);
        set_part(w, m - 2);
    } else if (ends(letters, n, "lesses") && n >= 8 && m >= 6 &&
               w->ph[m - 5] == 'l' && is_schwa(w->ph[m - 4]) && w->st[m - 4] == 0 && w->ph[m - 3] == 's' &&
               is_schwa(w->ph[m - 2]) && w->ph[m - 1] == 'z') {
        set_part(w, m - 5);
    } else if (ends(letters, n, "less") && n >= 6 && m >= 4 &&
               w->ph[m - 3] == 'l' && is_schwa(w->ph[m - 2]) && w->st[m - 2] == 0 && w->ph[m - 1] == 's') {
        set_part(w, m - 3);
    } else if (ends(letters, n, "fulness") && n >= 9 && m >= 7 &&
               w->ph[m - 6] == 'f' && (is_schwa(w->ph[m - 5]) || w->ph[m - 5] == 'U') && w->st[m - 5] == 0 &&
               w->ph[m - 4] == 'l' && w->ph[m - 3] == 'n' && is_schwa(w->ph[m - 2]) && w->st[m - 2] == 0 &&
               w->ph[m - 1] == 's') {
        set_part(w, m - 6);
        set_part(w, m - 3);
    } else if (ends(letters, n, "worthiness") && n >= 12 && m >= 8 &&
               w->ph[m - 7] == 'w' && (w->ph[m - 6] == 'R' || w->ph[m - 6] == 'x') && w->ph[m - 5] == 'D' &&
               w->ph[m - 4] == 'i' && w->ph[m - 3] == 'n' && is_schwa(w->ph[m - 2]) && w->ph[m - 1] == 's') {
        set_part(w, m - 7);
        set_part(w, m - 3);
    } else if (ends(letters, n, "nesses") && n >= 8 && m >= 6 &&
               w->ph[m - 5] == 'n' && is_schwa(w->ph[m - 4]) && w->st[m - 4] == 0 && w->ph[m - 3] == 's' &&
               is_schwa(w->ph[m - 2]) && w->ph[m - 1] == 'z') {
        set_part(w, m - 5);
    } else if (ends(letters, n, "ness") && n >= 6 && m >= 4 &&
               w->ph[m - 3] == 'n' && is_schwa(w->ph[m - 2]) && w->st[m - 2] == 0 && w->ph[m - 1] == 's') {
        set_part(w, m - 3);
    } else if (ends(letters, n, "fully") && n >= 7) {
        if (m >= 6 && w->ph[m - 5] == 'f' && (is_schwa(w->ph[m - 4]) || w->ph[m - 4] == 'U') &&
            w->st[m - 4] == 0 && w->ph[m - 3] == 'l' && w->ph[m - 2] == 'l' && w->ph[m - 1] == 'i' && w->st[m - 1] == 0)
            set_part(w, m - 5);
        else if (m >= 5 && w->ph[m - 4] == 'f' && (is_schwa(w->ph[m - 3]) || w->ph[m - 3] == 'U') &&
                 w->st[m - 3] == 0 && w->ph[m - 2] == 'l' && w->ph[m - 1] == 'i' && w->st[m - 1] == 0)
            set_part(w, m - 4);
    } else if (ends(letters, n, "fuls") && n >= 6 && m >= 5 &&
               w->ph[m - 4] == 'f' && (is_schwa(w->ph[m - 3]) || w->ph[m - 3] == 'U') && w->st[m - 3] == 0 &&
               w->ph[m - 2] == 'l' && w->ph[m - 1] == 'z') {
        set_part(w, m - 4);
    } else if (ends(letters, n, "ful") && n >= 5 && m >= 4 &&
               w->ph[m - 3] == 'f' && (is_schwa(w->ph[m - 2]) || w->ph[m - 2] == 'U') && w->st[m - 2] == 0 &&
               w->ph[m - 1] == 'l') {
        set_part(w, m - 3);
    } else if (ends(letters, n, "worthy") && n >= 8 && m >= 5 &&
               w->ph[m - 4] == 'w' && (w->ph[m - 3] == 'R' || w->ph[m - 3] == 'x') &&
               w->ph[m - 2] == 'D' && w->ph[m - 1] == 'i') {
        set_part(w, m - 4);
    } else if ((ends(letters, n, "wards") && n >= 7) || (ends(letters, n, "ward") && n >= 6)) {
        static const char *const skip[] = {
            "awkward", "steward", "toward", "forward", "reward",
            "edward", "howard", "coward", "leeward", "windward", NULL
        };
        size_t base = ends(letters, n, "wards") ? n - 1 : n;
        bool ok = true;
        for (int i = 0; skip[i] != NULL; i++)
            if (strlen(skip[i]) == base && memcmp(letters, skip[i], base) == 0) { ok = false; break; }
        if (ok) {
            int off = ends(letters, n, "wards") ? 4 : 3;
            if (m > off && w->ph[m - off] == 'w' &&
                (w->ph[m - off + 1] == 'R' || w->ph[m - off + 1] == 'x') &&
                w->st[m - off + 1] == 0 && w->ph[m - off + 2] == 'd' &&
                (off == 3 || w->ph[m - 1] == 'z'))
                set_part(w, m - off);
        }
    } else if ((ends(letters, n, "sly") || ends(letters, n, "sely")) && n >= 6 && m >= 4 &&
               w->ph[m - 3] == 's' && w->ph[m - 2] == 'l' && w->ph[m - 1] == 'i' && w->st[m - 1] == 0) {
        set_part(w, m - 2);
    } else if (ends(letters, n, "like") && n >= 7 && m >= 4 &&
               w->ph[m - 3] == 'l' && w->ph[m - 2] == 'Y' && w->st[m - 2] == 2 && w->ph[m - 1] == 'k') {
        set_part(w, m - 3);
    } else if (ends(letters, n, "wise") && n >= 7 && m >= 4 &&
               w->ph[m - 3] == 'w' && w->ph[m - 2] == 'Y' && w->st[m - 2] != 1 && w->ph[m - 1] == 'z') {
        set_part(w, m - 3);
    } else if (ends(letters, n, "over") && !ends(letters, n, "rover") && n >= 7 && m >= 4 &&
               !en_is_nucleus(w->ph[m - 4]) && w->ph[m - 4] != 'y' && w->ph[m - 4] != 'w' &&
               w->ph[m - 3] == 'o' && w->st[m - 3] == 2 &&
               w->ph[m - 2] == 'v' && (w->ph[m - 1] == 'R' || w->ph[m - 1] == 'x') && w->st[m - 1] == 0) {
        set_part(w, m - 3);
    } else if (ends(letters, n, "overs") && !ends(letters, n, "rovers") && n >= 8 && m >= 5 &&
               !en_is_nucleus(w->ph[m - 5]) && w->ph[m - 5] != 'y' && w->ph[m - 5] != 'w' &&
               w->ph[m - 4] == 'o' && w->st[m - 4] == 2 &&
               w->ph[m - 3] == 'v' && (w->ph[m - 2] == 'R' || w->ph[m - 2] == 'x') && w->st[m - 2] == 0 &&
               w->ph[m - 1] == 'z') {
        set_part(w, m - 4);
    }

    /* secondary-stressed prefixes re-/pre-/de-/co- before stem-initial d/t + unstressed vowel */
    if (n >= 6 && m >= 4 && (letters[2] == 'd' || letters[2] == 't') &&
        ((starts(letters, n, "re") && w->ph[0] == 'r' && w->ph[1] == 'i' && w->st[1] == 2) ||
         (starts(letters, n, "de") && w->ph[0] == 'd' && w->ph[1] == 'i' && w->st[1] == 2) ||
         (starts(letters, n, "co") && w->ph[0] == 'k' && w->ph[1] == 'o' && w->st[1] == 2)) &&
        (w->ph[2] == 'd' || w->ph[2] == 't') && en_is_nucleus(w->ph[3]) && w->st[3] == 0 &&
        before_primary(w, 3)) {
        set_part(w, 2);
    } else if (n >= 7 && m >= 5 && starts(letters, n, "pre") && (letters[3] == 'd' || letters[3] == 't') &&
               w->ph[0] == 'p' && w->ph[1] == 'r' && w->ph[2] == 'i' && w->st[2] == 2 &&
               (w->ph[3] == 'd' || w->ph[3] == 't') && en_is_nucleus(w->ph[4]) && w->st[4] == 0 &&
               before_primary(w, 4)) {
        set_part(w, 3);
    }
}

/* Rules that change how many syllables a word has or where their nuclei are, before syllables are
   made. */
static void rules_structure(en_wp *w, const uint8_t *letters, size_t n, unsigned off)
{
    mark_morpheme_parts(w, letters, n);
    if (!(off & EN_CV_UN) && n > 4 && letters[0] == 'u' && letters[1] == 'n' &&
        !(n == 5 && memcmp(letters, "until", 5) == 0) &&
        !(n == 6 && memcmp(letters, "unless", 6) == 0) &&
        w->n > 2 && w->ph[0] == 'x' && w->st[0] == 0 && w->ph[1] == 'n') {
        int nn = 0;
        for (int i = 0; i < w->n; i++) nn += en_is_nucleus(w->ph[i]);
        if (nn >= 2) {
            w->ph[0] = 'H';
            w->st[0] = 2;
            if (w->n > 2) w->part[2] = 1;
        }
    }
    for (int i = 0; i < w->n; i++) {
        if (w->ph[i] != 'R' || w->st[i] != 0)
            continue;
        if (!(off & EN_CV_R_V) && i + 1 < w->n && !w->part[i + 1] && is_vr(w->ph[i + 1]) && before_primary(w, i)) {
            w->ph[i] = 'x';
            if (ins(w, i + 1, 'r', EN_W_CONS)) i++;
            continue;
        }
        if (!(off & EN_CV_VR) && i > 0 && w->ph[i - 1] == 'Y' && spelt(letters, n, "ire") &&
            (i + 1 == w->n || !en_is_nucleus(w->ph[i + 1]))) {
            w->ph[i] = 'r';
            w->st[i] = EN_W_CONS;
        }
    }
}

/* The vowel letters of a word, each run of a, e, i, o, u and y (a y or a w that begins the word is a
   consonant), against the nuclei of its reading: where the word has as many runs as nuclei and no
   apostrophe, the k-th nucleus is spelled by the k-th run. *a and *e are the run's first letter and
   one past its last; false where the two do not match, and the rules that read the spelling then
   leave the word alone. */
enum { ALIGN_MAX = 24 };

typedef struct align {
    uint16_t a[ALIGN_MAX], e[ALIGN_MAX];
    int      nuc[ALIGN_MAX];            /* the index in w->ph of the k-th nucleus */
    int      k;                         /* how many                                                  */
} align;

static bool vowel_letter(uint8_t c) { return c != 0 && strchr("aeiouy", c) != NULL; }

static bool align_word(const en_wp *w, const uint8_t *letters, size_t n, align *al)
{
    int runs = 0;

    al->k = 0;
    for (int i = 0; i < w->n; i++)
        if (en_is_nucleus(w->ph[i])) {
            if (al->k >= ALIGN_MAX) return false;
            al->nuc[al->k++] = i;
        }
    for (size_t i = 0; i < n; i++) {
        size_t j;

        if (letters[i] == '\'') return false;
        if (!vowel_letter(letters[i]) || (i == 0 && letters[i] == 'y' && n > 1 && vowel_letter(letters[1])))
            continue;
        for (j = i; j < n && vowel_letter(letters[j]); j++)
            ;
        if (runs >= ALIGN_MAX) return false;
        al->a[runs] = (uint16_t)i;
        al->e[runs] = (uint16_t)j;
        runs++;
        i = j - 1;
    }
    return runs == al->k;
}

static bool run_is(const uint8_t *letters, const align *al, int k, const char *s)
{
    size_t m = strlen(s);

    return (size_t)(al->e[k] - al->a[k]) == m && memcmp(letters + al->a[k], s, m) == 0;
}

/* The Latinate prefixes of English whose vowel reduces before the stress that follows (EN_CV_PREFIX_RED):
   the word begins with one and a consonant letter follows it. */
static bool latinate_prefix(const uint8_t *letters, size_t n)
{
    static const char *const pre[] = { "in", "im", "en", "em", "ex", "de", "re", "pre", "ad", "ac", "ab", NULL };

    for (int p = 0; pre[p] != NULL; p++) {
        size_t m = strlen(pre[p]);

        if (n > m + 1 && memcmp(letters, pre[p], m) == 0 && !vowel_letter(letters[m]) && letters[m] != '\'')
            return true;
    }
    return false;
}

/* Rules on vowels once the syllables are known. */
static void rules_vowels(en_wp *w, const uint8_t *letters, size_t n, unsigned off)
{
    for (int i = 0; i < w->n; i++) {
        uint8_t c = w->ph[i], st = w->st[i];
        bool next_r = i + 1 < w->n && w->ph[i + 1] == 'r';

        if (!(off & EN_CV_ER_E) && c == 'E' && (st == 1 || st == 2) && next_r)
            w->ph[i] = 'e';
        else if (!(off & EN_CV_IR_I) && c == 'I' && (st == 1 || st == 2) && next_r)
            w->ph[i] = 'i';
        else if (!(off & EN_CV_ING) && c == 'X' && st == 0 && i + 1 < w->n && w->ph[i + 1] == 'G')
            w->ph[i] = 'I';
        else if (c == 'x' && st == 0 && !(off & EN_CV_X_CLOSED) && i + 1 < w->n &&
                 !w->syl[i + 1] && !en_is_nucleus(w->ph[i + 1])) {
            /* coronal closure: n, t, d, J, z, s (excluding final -us, plural -as, and vowel + possessive -'s -> Xz) */
            uint8_t k = w->ph[i + 1];
            bool final = i + 2 == w->n;
            bool vowel_s = (ends(letters, n, "'s") && i > 0 && strchr("szSZCJ", w->ph[i - 1]) == NULL) ||
                           (n > 3 && ends(letters, n, "as") && !ends(letters, n, "was") && !ends(letters, n, "has")) ||
                           (n > 4 && ends(letters, n, "as'"));
            bool ous_suf = i + 2 < w->n && w->syl[i + 2] &&
                           ((ends(letters, n, "ously") && i + 4 == w->n && w->ph[i + 2] == 'l' && w->ph[i + 3] == 'i') ||
                            (ends(letters, n, "ousness") && i + 5 == w->n && w->ph[i + 2] == 'n') ||
                            (ends(letters, n, "ousnesses") && i + 7 == w->n && w->ph[i + 2] == 'n'));
            if ((strchr("ntdJ", k) != NULL || (k == 'z' && !(final && vowel_s)) ||
                 (k == 's' && !(final && ends(letters, n, "us")) && !ous_suf)))
                w->ph[i] = 'X';
        }
    }
    {
        align al;
        bool ok = (!(off & EN_CV_X_SPELLED) || !(off & EN_CV_AO_SPELLED)) && align_word(w, letters, n, &al);

        for (int k = 0; ok && k < al.k; k++) {
            int i = al.nuc[k];
            uint8_t nx = al.e[k] < n ? letters[al.e[k]] : 0;
            uint8_t nx2 = (size_t)al.e[k] + 1 < n ? letters[al.e[k] + 1] : 0;

            if (!(off & EN_CV_X_SPELLED) && w->ph[i] == 'x' && w->st[i] == 0 && k + 1 < al.k &&
                ((run_is(letters, &al, k, "e") && nx != 'r' && nx != 'l' && !(i + 1 < w->n && w->ph[i + 1] == 'l')) ||
                 run_is(letters, &al, k, "y") ||
                 (run_is(letters, &al, k, "i") && k > 0)))
                w->ph[i] = 'X';
            if (!(off & EN_CV_AO_SPELLED) && w->ph[i] == 'a' && (w->st[i] == 1 || w->st[i] == 2) &&
                (run_is(letters, &al, k, "au") ||
                 (run_is(letters, &al, k, "a") && nx == 'w' && !(i + 1 < w->n && w->ph[i + 1] == 'w')) ||
                 (run_is(letters, &al, k, "ou") && nx == 'g' && nx2 == 'h') ||
                 (run_is(letters, &al, k, "o") && nx == 'f' && (nx2 == 'f' || nx2 == 't'))))
                w->ph[i] = 'c';
        }
    }
    if (!(off & EN_CV_PREFIX_RED)) {
        int a = -1, b = -1;
        for (int i = 0; i < w->n; i++)
            if (en_is_nucleus(w->ph[i])) {
                if (a < 0) a = i;
                else { b = i; break; }
            }
        bool pre_part = false;
        if (a >= 0 && b >= 0 && starts(letters, n, "pre"))
            for (int j = a + 1; j <= b; j++)
                if (w->part[j]) { pre_part = true; break; }
        if (a >= 0 && b >= 0 && w->st[a] != 1 && strchr("IiEA", w->ph[a]) != NULL && w->st[b] == 1 &&
            !w->part[a] && !pre_part && latinate_prefix(letters, n)) {
            w->ph[a] = w->ph[a] == 'A' ? 'x' : 'X';
            w->st[a] = 0;
        }
    }
    if (!(off & EN_CV_INIT_2)) {
        int a = -1, b = -1;
        for (int i = 0; i < w->n; i++)
            if (en_is_nucleus(w->ph[i])) {
                if (a < 0) a = i;
                else { b = i; break; }
            }
        if (a >= 0 && b >= 0 && w->st[a] == 0 && full_vowel(w->ph[a]) && w->st[b] == 1)
            w->st[a] = 2;
    }
}

/* US English intervocalic/post-r t/d flapping and syllabic /n/ glottalization. */
static void rules_us_stops(en_wp *w, const uint8_t *letters, size_t n, unsigned off)
{
    bool seen_prim = false;

    for (int i = 0; i + 1 < w->n; i++) {
        uint8_t c = w->ph[i];
        int p = i - 1;
        bool stressed_prev, unstressed_prev;

        if (en_is_nucleus(c) && w->st[i] == 1)
            seen_prim = true;
        if (i == 0 || (c != 't' && c != 'd'))
            continue;
        if (w->ph[p] == 'r' && p > 0) p--;
        if (!en_is_nucleus(w->ph[p]) || w->ph[p] == 'N' || w->ph[p] == 'M')
            continue;
        stressed_prev = w->st[p] == 1 || w->st[p] == 2;
        /* Post-tonic unstressed-vowel flapping (Eloquence / General American: university,
           security, quality, digital, capital, hospital, monitor), guarding against double
           flapping across a single unstressed vowel (editor, competitor, validity, repetitive). */
        unstressed_prev = w->st[p] == 0 && seen_prim && !(p >= 1 && w->ph[p - 1] == 'F');
        if (!stressed_prev && !unstressed_prev)
            continue;
        /* Syllabic n after t or in a negative contraction (didn't, shouldn't've).
           Elsewhere d flaps before the vowel (garden, sudden). Clarity modes keep
           crisp tXn/dXn in both cases. */
        if (stressed_prev && i + 2 < w->n && (w->ph[i + 1] == 'x' || w->ph[i + 1] == 'X') && w->st[i + 1] == 0 &&
            w->ph[i + 2] == 'n' && (i + 3 == w->n || !en_is_nucleus(w->ph[i + 3])) &&
            !w->part[i + 1] && !w->part[i + 2] &&
            !(i + 3 == w->n && ends(letters, n, "in'"))) {
            if (off & EN_CV_US_GLOTTAL)
                continue;
            if (c == 't' || ends(letters, n, "dn't") || ends(letters, n, "dn't've") ||
                ends(letters, n, "dnt")) {
                w->ph[i + 1] = 'N';
                del(w, i + 2);
                if (c == 't') w->ph[i] = '?';
                continue;
            }
        }
        /* the flap: t or d alone between the vowel (or its r) and an unstressed flappable nucleus
           (reduced x/X/R, -ing / open I, or open/inflected i/o — never full vowels like -tel/-tEk/-tUrd
           or closed full syllables like -tIlz/-ton/-tin) */
        if (!(off & EN_CV_US_FLAP) &&
            w->syl[i] && !w->part[i] && en_is_nucleus(w->ph[i + 1]) && w->st[i + 1] == 0) {
            uint8_t v = w->ph[i + 1];
            bool open_syl = i + 2 == w->n || w->syl[i + 2];
            bool infl_zd = i + 3 == w->n && (w->ph[i + 2] == 'z' || w->ph[i + 2] == 'd');
            bool flappable = (v == 'x' || v == 'X' || v == 'R') ||
                             (v == 'I' && (open_syl || (i + 2 < w->n && w->ph[i + 2] == 'G'))) ||
                             ((v == 'i' || v == 'o') && (open_syl || infl_zd));
            if (flappable)
                w->ph[i] = 'F';
        }
        /* t or d that ends the first part of a compound flaps before the vowel that begins the
           next part, stressed or not (setup .1sE.2FHp, startup, cutoff, readout), as it does
           before a word that begins with a vowel (en_sandhi). The flap opens that vowel's
           syllable: closing the one before, it is released like a t, with a gap before the
           voicing of a stressed vowel. */
        if (!(off & EN_CV_US_FLAP) && !w->syl[i] && w->syl[i + 1] && en_is_nucleus(w->ph[i + 1])) {
            w->ph[i] = 'F';
            w->part[i] = 1;             /* en_wp_syllabify, after this, starts the syllable there */
            w->part[i + 1] = 0;
        }
    }
}

/* The word is written with alt or ault (salt, fault, Walter). The all- of alltime and smalltalk has two
   l's, and altogether is all and together. */
static bool spelt_alt(const uint8_t *letters, size_t n)
{
    if (starts(letters, n, "altogether"))
        return false;
    for (size_t i = 0; i + 2 < n; i++) {
        size_t l = letters[i + 1] == 'u' ? i + 2 : i + 1;

        if (letters[i] == 'a' && l + 1 < n && letters[l] == 'l' && letters[l + 1] == 't')
            return true;
    }
    return false;
}

/* British English has no r-coloured vowel but the stressed one of "bird": the r-coloured vowel of
   an ending or a prefix (-er, under-) is the schwa. Before l and t the vowel written a or au is the
   one of "bot" (fault, salted, alter), not the one of "fall", and so is the one of false and its
   family (falsify, falsetto). */
static void rules_gb(en_wp *w, const uint8_t *letters, size_t n)
{
    bool alt = spelt_alt(letters, n), fals = spelt(letters, n, "fals");

    for (int i = 0; i < w->n; i++) {
        if (w->ph[i] == 'R' && w->st[i] == 0)
            w->ph[i] = 'x';
        if (w->ph[i] == 'c' && i + 2 < w->n && w->ph[i + 1] == 'l' &&
            ((alt && w->ph[i + 2] == 't') || (fals && w->ph[i + 2] == 's')))
            w->ph[i] = '@';
        if (i == 0 || w->st[i] != 0)
            continue;
        /* One centring diphthong in fire, require, tired and their
           inflections. Keep hiatus in words such as via and science. */
        if (w->ph[i] == 'x' && w->ph[i - 1] == 'Y' &&
            (ends(letters, n, "ire") || ends(letters, n, "ires") || ends(letters, n, "ired") ||
             ends(letters, n, "irely") || ends(letters, n, "ireless")))
            w->join[i] = 1;
        if (w->ph[i] == 'X' && w->ph[i - 1] == 'v' && i + 2 == w->n &&
            w->ph[i + 1] == 'n' && ends(letters, n, "ven"))
            w->ph[i] = 'x';
        /* Inflected sibilants: images, changes, messages. */
        if (w->ph[i] == 'x' && i + 2 == w->n && w->ph[i + 1] == 'z' &&
            (w->ph[i - 1] == 'J' || w->ph[i - 1] == 'C' || w->ph[i - 1] == 'S') &&
            ends(letters, n, "es"))
            w->ph[i] = 'X';
    }
}

void en_wp_rules(en_wp *w, en_dialect dia, const uint8_t *letters, size_t n, unsigned off)
{
    if (dia == EN_GB && !(off & EN_CV_GB_RAW))      /* every caller, the weak forms of the phrase stage too */
        off |= EN_CV_GB_OFF;
    if (dia == EN_GB)
        rules_gb(w, letters, n);
    if (dia == EN_US)                           /* US English has no centring diphthongs: two */
        memset(w->join, 0, sizeof w->join);     /* vowels the rules put together are two syllables */
    rules_structure(w, letters, n, off);
    en_wp_syllabify(w, off);
    rules_vowels(w, letters, n, off);
    if (dia == EN_US) {
        /* Mc- has the higher reduced vowel even when there is no written vowel.
           In a consonant + -son ending, the schwa stays low despite the final n
           (Jackson, Anderson, persons, but not lesson or bison). */
        if (w->n >= 2 && starts(letters, n, "mc") && w->ph[0] == 'm' &&
            w->ph[1] == 'x' && w->st[1] == 0)
            w->ph[1] = 'X';
        size_t stem = n - (ends(letters, n, "sons") ? 1u : ends(letters, n, "son's") ? 2u : 0u);
        int end = w->n - (w->n && w->ph[w->n - 1] == 'z');
        if (stem > 3 && ends(letters, stem, "son") && !vowel_letter(letters[stem - 4]) &&
            letters[stem - 4] != 's' && end >= 3 && w->ph[end - 3] == 's' &&
            w->ph[end - 2] == 'X' && w->st[end - 2] == 0 && w->ph[end - 1] == 'n')
            w->ph[end - 2] = 'x';
        rules_us_stops(w, letters, n, off);
        en_wp_syllabify(w, off);
    }
}

void en_wp_stress(en_wp *w)
{
    int first = -1, two_full = -1, two = -1, full = -1, pick = -1;
    bool seen1 = false;

    for (int i = 0; i < w->n; i++) {
        if (!en_is_nucleus(w->ph[i])) continue;
        if (w->st[i] == 1) {
            if (seen1) w->st[i] = 2;
            seen1 = true;
            continue;
        }
        if (first < 0) first = i;
        if (two < 0 && w->st[i] == 2) two = i;
        if (two_full < 0 && w->st[i] == 2 && (full_vowel(w->ph[i]) || w->ph[i] == 'R')) two_full = i;
        if (full < 0 && full_vowel(w->ph[i])) full = i;
    }
    if (seen1) return;
    if (two_full >= 0) pick = two_full;
    else if (full >= 0) pick = full;
    else if (two >= 0) pick = two;
    else pick = first;
    if (pick >= 0) {
        /* promote a reduced vowel carrying primary stress to its full counterpart */
        w->st[pick] = 1;
        if (w->ph[pick] == 'x') w->ph[pick] = 'H';
        else if (w->ph[pick] == 'X') w->ph[pick] = 'I';
    }
}

int en_wp_print(const en_wp *w, clarus_buf *out)
{
    int rc = 0;

    for (int i = 0; i < w->n && rc == 0; i++) {
        if (w->syl[i] || i == 0) {
            int d = 0;
            for (int j = i; j < w->n && (j == i || !w->syl[j]); j++)
                if (en_is_nucleus(w->ph[j])) { d = w->st[j]; break; }
            rc = clarus_buf_putc(out, '.');
            if (rc == 0) rc = clarus_buf_putc(out, '0' + d);
        }
        if (rc == 0) rc = clarus_buf_putc(out, w->ph[i]);
    }
    return rc;
}
