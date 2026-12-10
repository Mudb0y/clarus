/*
 * lang/en/src/word_rules.c -- English syllabification, stress repair, and dialect allophony (word.h).
 *
 * Syllables divide by maximal onset (Kahn 1976; Giegerich 1992 ch. 6), respecting prefix and
 * compound boundaries and EN_CV_* adjustments. US English applies intervocalic/post-r t/d flapping
 * to F and syllabic /n/ coalescence (didn't -> .1dI.0dNt) with glottalization of preceding /t/.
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

/* Rules that change how many syllables a word has or where their nuclei are, before syllables are
   made. */
static void rules_structure(en_wp *w, const uint8_t *letters, size_t n, unsigned off)
{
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
        if (!(off & EN_CV_R_V) && i + 1 < w->n && is_vr(w->ph[i + 1]) && before_primary(w, i)) {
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
            if ((strchr("ntdJ", k) != NULL || (k == 'z' && !(final && vowel_s)) ||
                 (k == 's' && !(final && ends(letters, n, "us")))))
                w->ph[i] = 'X';
        }
    }
    {
        align al;
        bool ok = (!(off & EN_CV_X_SPELLED) || !(off & EN_CV_AO_SPELLED)) && align_word(w, letters, n, &al);

        for (int k = 0; ok && k < al.k; k++) {
            int i = al.nuc[k];
            uint8_t nx = al.e[k] < n ? letters[al.e[k]] : 0;

            if (!(off & EN_CV_X_SPELLED) && w->ph[i] == 'x' && w->st[i] == 0 && k + 1 < al.k &&
                ((run_is(letters, &al, k, "e") && nx != 'r' && nx != 'l') || (run_is(letters, &al, k, "u") && k > 0) || run_is(letters, &al, k, "y") ||
                 (run_is(letters, &al, k, "i") && k > 0)))
                w->ph[i] = 'X';
            if (!(off & EN_CV_AO_SPELLED) && w->ph[i] == 'a' && (w->st[i] == 1 || w->st[i] == 2) &&
                (run_is(letters, &al, k, "au") || (run_is(letters, &al, k, "a") && nx == 'w') ||
                 (run_is(letters, &al, k, "ou") && nx == 'g') || (run_is(letters, &al, k, "o") && nx == 'f')))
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
        if (a >= 0 && b >= 0 && n >= 3 && memcmp(letters, "pre", 3) == 0)
            for (int j = a + 1; j <= b; j++)
                if (w->part[j]) { pre_part = true; break; }
        if (a >= 0 && b >= 0 && w->st[a] != 1 && strchr("IieEA", w->ph[a]) != NULL && w->st[b] == 1 &&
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
static void rules_us_stops(en_wp *w, const uint8_t *letters, size_t n)
{
    for (int i = 1; i + 1 < w->n; i++) {
        uint8_t c = w->ph[i];
        int p = i - 1;
        bool after;

        if (c != 't' && c != 'd')
            continue;
        if (w->ph[p] == 'r' && p > 0) p--;
        after = en_is_nucleus(w->ph[p]) && w->ph[p] != 'N' && w->ph[p] != 'M' &&
                (w->st[p] == 1 || w->st[p] == 2);
        if (!after)
            continue;
        /* the syllabic n: t or d, schwa, n, then the end or a consonant */
        if (i + 2 < w->n && (w->ph[i + 1] == 'x' || w->ph[i + 1] == 'X') && w->st[i + 1] == 0 &&
            w->ph[i + 2] == 'n' && (i + 3 == w->n || !en_is_nucleus(w->ph[i + 3])) &&
            !w->part[i + 1] && !w->part[i + 2] &&
            !(i + 3 == w->n && ends(letters, n, "in'"))) {
            w->ph[i + 1] = 'N';
            del(w, i + 2);
            if (c == 't') w->ph[i] = '?';
            continue;
        }
        /* the flap: t or d alone between the vowel (or its r) and an unstressed nucleus */
        if (w->syl[i] && !w->part[i] && en_is_nucleus(w->ph[i + 1]) && w->st[i + 1] == 0)
            w->ph[i] = 'F';
    }
}

/* British English has no r-coloured vowel but the stressed one of "bird": the r-coloured vowel of
   an ending or a prefix (-er, under-) is the schwa. */
static void rules_gb(en_wp *w)
{
    for (int i = 0; i < w->n; i++)
        if (w->ph[i] == 'R' && w->st[i] == 0)
            w->ph[i] = 'x';
}

void en_wp_rules(en_wp *w, en_dialect dia, const uint8_t *letters, size_t n, unsigned off)
{
    if (dia == EN_GB && !(off & EN_CV_GB_RAW))      /* every caller, the weak forms of the phrase stage too */
        off |= EN_CV_GB_OFF;
    if (dia == EN_GB)
        rules_gb(w);
    if (dia == EN_US)                           /* US English has no centring diphthongs: two */
        memset(w->join, 0, sizeof w->join);     /* vowels the rules put together are two syllables */
    rules_structure(w, letters, n, off);
    en_wp_syllabify(w, off);
    rules_vowels(w, letters, n, off);
    if (dia == EN_US) {
        rules_us_stops(w, letters, n);
        en_wp_syllabify(w, off);
    }
}

void en_wp_stress(en_wp *w)
{
    int first = -1, two = -1, full = -1;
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
        if (full < 0 && full_vowel(w->ph[i])) full = i;
    }
    if (seen1) return;
    if (two >= 0) w->st[two] = 1;
    else if (full >= 0) w->st[full] = 1;
    else if (first >= 0) {
        /* promote a reduced vowel carrying primary stress to its full counterpart */
        w->st[first] = 1;
        if (w->ph[first] == 'x') w->ph[first] = 'H';
        else if (w->ph[first] == 'X') w->ph[first] = 'I';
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
