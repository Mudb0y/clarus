/*
 * lang/it/src/spell.c -- Italian letter-by-letter spelling and phonotactic pronounceability check.
 *
 * Lowercase vowel-bearing tokens are pronounced as words; tokens without vowels are spelled;
 * two-letter uppercase tokens are spelled unless in table/func; >= 3-letter uppercase tokens are
 * pronounced when legal Italian syllable onsets and codas allow (Kramer 2009), else spelled.
 * Letter names come from table/letters.
 */
#include <string.h>

#include "it.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

enum { SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV) };

static const clarus_pk_table *letters_table(const clarus_langdata *d, size_t *size)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/letters") : NULL;

    if (e == NULL || e->size < sizeof(clarus_pk_table))
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
}

int it_letters_ready(const clarus_langdata *d)
{
    size_t size;

    return letters_table(d, &size) == NULL ? CLARUS_E_DATA : 0;
}

static bool vowel(uint8_t c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u'; }

/* The name of the letter c (any case, accents and all) appended to out; 0 if c is no letter that has one. */
int it_letter_name(const clarus_langdata *d, uint8_t c, clarus_buf *out)
{
    size_t size = 0, len = 0;
    const clarus_pk_table *t = letters_table(d, &size);
    uint8_t base = it_base_letter(c), key;
    const uint8_t *nm;
    int row;

    if (t == NULL || base == 0)
        return 0;
    key = base;
    if ((row = clarus_pk_table_find(t, size, &key, 1)) < 0)
        return 0;
    nm = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    if (nm == NULL)
        return 0;
    return clarus_buf_append(out, nm, len) == 0 ? 1 : CLARUS_E_NOMEM;
}

/* Said letter by letter: the letters and digits of s[0..n), each by its name (the rest of the bytes are passed
   over: the reader names marks itself). */
int it_spell(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = 0;

    for (size_t i = 0; i < n && rc >= 0; i++) {
        size_t before = b.len;

        if (s[i] >= '0' && s[i] <= '9')
            rc = it_number_text(d, (uint64_t)(s[i] - '0'), &b);
        else
            rc = it_letter_name(d, s[i], &b) < 0 ? CLARUS_E_NOMEM : 0;
        if (b.len != before && clarus_buf_putc(&b, ' ') != 0)
            rc = CLARUS_E_NOMEM;
    }
    for (size_t i = 0, e; rc >= 0 && i < b.len; i = e + 1) {      /* each word of a name a letter said by name, so that the closed class table does not find it */
        e = i;
        while (e < b.len && b.p[e] != ' ')
            e++;
        if (e > i)
            rc = clarus_front_emit_word(fe, b.p + i, e - i, CLARUS_EW_LETTER | CLARUS_EW_NO_ROOT);
    }
    clarus_buf_free(&b);
    return rc < 0 ? rc : 0;
}

/* ---- what Italian can say -------------------------------------------------------------------------- */

static bool onset2(uint8_t a, uint8_t b)
{
    if (strchr("pbtdkgfv", a) != NULL && (b == 'l' || b == 'r'))
        return true;
    if (a == 's')
        return strchr("ptkfbdgvmnlrcq", b) != NULL;
    return a == 'p' && (b == 's' || b == 'n');
}

/* A cluster of consonants that may open a syllable: one, two of the permitted kinds, or s and a stop and a liquid. */
static bool onset_ok(const uint8_t *c, int k)
{
    if (k == 0 || k == 1)
        return true;
    if (k == 2)
        return onset2(c[0], c[1]);
    return k == 3 && c[0] == 's' && strchr("ptkbdg", c[1]) != NULL && (c[2] == 'l' || c[2] == 'r');
}

/* The consonants of s[0..n) with the digraphs c+h, g+h, s+h, g+n, g+l, p+h, t+h, q+u counted as one. */
static int fold_cluster(const uint8_t *s, int n, uint8_t *out)
{
    int m = 0;

    for (int i = 0; i < n; i++) {
        if (i + 1 < n && s[i + 1] == 'h' && strchr("cgspt", s[i]) != NULL) {
            out[m++] = s[i];
            i++;
        } else if (i + 1 < n && ((s[i] == 'g' && (s[i + 1] == 'n' || s[i + 1] == 'l')) || (s[i] == 'q' && s[i + 1] == 'u'))) {
            out[m++] = s[i];
            i++;
        } else {
            out[m++] = s[i];
        }
    }
    return m;
}

/* May Italian say s[0..n) (small letters) as a word? It needs a vowel; the consonants before the first vowel must be
   able to open a syllable; between two vowels they must divide into a coda of nought or one consonant (a doubled one,
   or l m n r s) and such an opening; at the end at most one consonant, or l m n r s and one more. */
bool it_pronounceable(const uint8_t *s, size_t n)
{
    size_t i = 0;
    uint8_t cl[16];
    bool any = false;

    for (size_t k = 0; k < n; k++)
        any = any || vowel(s[k]) || s[k] == 'y';
    if (!any)
        return false;
    while (i < n) {
        size_t j = i;
        int m;

        while (j < n && !vowel(s[j]) && s[j] != 'y')
            j++;
        if (j - i > 15)
            return false;
        m = fold_cluster(s + i, (int)(j - i), cl);
        if (i == 0) {
            if (!onset_ok(cl, m))
                return false;
        } else if (j == n) {
            if (m > 2 || (m == 2 && strchr("lmnrs", cl[0]) == NULL))
                return false;
        } else if (m >= 2) {
            bool ok = false;

            for (int t = 0; t <= 1 && !ok; t++) {
                if (t == 1 && !(cl[0] == cl[1] || strchr("lmnrs", cl[0]) != NULL))
                    continue;
                ok = onset_ok(cl + t, m - t);
            }
            if (!ok)
                return false;
        }
        while (j < n && (vowel(s[j]) || s[j] == 'y'))
            j++;
        i = j;
    }
    return true;
}

/* Is s[0..n) a token of letters that is said letter by letter: no vowel, or capitals of the kinds above?
   plain: the small letters; upper: every letter was a capital. */
bool it_spelled_token(const clarus_langdata *d, const uint8_t *plain, size_t n, bool upper)
{
    bool any = false;

    for (size_t k = 0; k < n; k++)
        any = any || vowel(plain[k]);
    if (n == 0)
        return false;
    if (!any)
        return n > 1 || strchr("aeiou", plain[0]) == NULL;
    if (!upper || n == 1)
        return false;
    if (n == 2)
        return !it_function_word(d, plain, n);
    return !it_pronounceable(plain, n);
}
