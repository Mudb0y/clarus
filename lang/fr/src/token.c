/*
 * lang/fr/src/token.c -- French non-plain token handling: single letters, acronyms, dotted
 * initialisms, Roman numerals, email/web addresses, and file paths.
 *
 *   - addresses (emails, URLs, www.*, paths, extensions): split at delimiters (spoken via table/sym),
 *     pronouncing segments with vowels when phonotactically valid and spelling others;
 *   - dotted initialisms (S.N.C.F., J.-C.): spelled letter by letter;
 *   - single letters: named via table/letters plus diacritic name if accented;
 *   - uppercase tokens (>= 2 letters): pronounced when valid French phonotactics permit (vowel
 *     present, no 3-consonant cluster, valid French onset), otherwise spelled; Roman numerals < 30
 *     are spoken as cardinals.
 */
#include <string.h>

#include "base/arena.h"
#include "fr.h"
#include "fr_chars.h"

enum { TK_SKIP = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV) };

/* ---- what is emitted -------------------------------------------------------------------------- */

static const clarus_pk_table *table_find(const clarus_langdata *d, const char *name, size_t *size)
{
    const clarus_pk_dirent *ent = d != NULL ? clarus_pack_find(&d->pack, name) : NULL;

    if (ent == NULL || ent->size < sizeof(clarus_pk_table))
        return NULL;
    *size = ent->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, ent);
}

int fl_emit_text(clarus_front *fe, const char *text)
{
    int rc = clarus_front_emit_text(fe, (const uint8_t *)text, strlen(text), TK_SKIP);

    return rc < 0 ? rc : 0;
}

/* A word given by the group of a report: its sounds are the table's, not the rules'. */
static int emit_group(clarus_front *fe, const uint8_t *g, size_t n)
{
    clarus_pron p;
    int rc = clarus_pron_parse_as(clarus_front_data(fe), CLARUS_PRON_REPORT, g, n, &p, clarus_front_arena(fe));

    if (rc <= 0)
        return rc == 0 ? CLARUS_E_INTERNAL : rc;
    return clarus_front_emit_pron(fe, &p) < 0 ? CLARUS_E_NOMEM : 0;
}

/* The base letter of a letter with an accent, and the words that name the accent. */
static uint8_t base_letter(uint8_t c, const char **accent)
{
    *accent = NULL;
    switch (c) {
    case 0xE0: case 0xE2: case 0xE4: *accent = c == 0xE0 ? "accent grave" : c == 0xE2 ? "accent circonflexe" : "tr\xE9ma"; return 'a';
    case 0xE7: *accent = "c\xE9" "dille"; return 'c';
    case 0xE9: *accent = "accent aigu"; return 'e';
    case 0xE8: *accent = "accent grave"; return 'e';
    case 0xEA: *accent = "accent circonflexe"; return 'e';
    case 0xEB: *accent = "tr\xE9ma"; return 'e';
    case 0xEE: *accent = "accent circonflexe"; return 'i';
    case 0xEF: *accent = "tr\xE9ma"; return 'i';
    case 0xF4: *accent = "accent circonflexe"; return 'o';
    case 0xF6: *accent = "tr\xE9ma"; return 'o';
    case 0xF9: *accent = "accent grave"; return 'u';
    case 0xFB: *accent = "accent circonflexe"; return 'u';
    case 0xFC: *accent = "tr\xE9ma"; return 'u';
    case 0xFF: *accent = "tr\xE9ma"; return 'y';
    case 0xF1: *accent = "tilde"; return 'n';
    default: return c;
    }
}

/* One letter said by its name. */
int fl_emit_letter(clarus_front *fe, uint8_t ch)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t size = 0, len = 0;
    const clarus_pk_table *t = table_find(d, "table/letters", &size);
    const char *accent;
    uint8_t b = base_letter(lower_of(d, ch), &accent);
    const uint8_t *g;
    int row, rc;

    if (ch == 0xE6 || ch == 0x9C) {                 /* the ligatures: the two letters */
        if ((rc = fl_emit_letter(fe, ch == 0xE6 ? 'a' : 'o')) != 0)
            return rc;
        return fl_emit_letter(fe, 'e');
    }
    if (t == NULL || (row = clarus_pk_table_find(t, size, &b, 1)) < 0 || (g = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len)) == NULL)
        return 0;
    for (size_t at = 0; at < len;) {                    /* a name of two words is two groups, apart by a space */
        size_t e = at;

        while (e < len && g[e] != ' ')
            e++;
        if (e > at && (rc = emit_group(fe, g + at, e - at)) != 0)
            return rc;
        at = e + 1;
    }
    return accent != NULL ? fl_emit_text(fe, accent) : 0;
}

/* The characters of s one by one: a letter by its name, a digit as a number, anything else by the name
   of the mark. */
int fl_spell(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    int rc;

    for (size_t i = 0; i < n; i++) {
        if (is_letter(d, s[i])) {
            if ((rc = fl_emit_letter(fe, s[i])) != 0)
                return rc;
        } else if (is_digit(d, s[i])) {
            if ((rc = fl_number(fe, s + i, 1, NULL, 0, false)) != 0)
                return rc;
        } else if (s[i] == '\'' || s[i] == '-' || is_dquote(s[i]) || s[i] == ' ') {
            continue;
        } else {
            clarus_buf b = CLARUS_BUF_INIT;

            rc = fl_char_name(fe, s[i], 0, &b);
            if (rc == 0 && b.len != 0)
                rc = clarus_front_emit_text(fe, b.p, b.len, TK_SKIP);
            clarus_buf_free(&b);
            if (rc < 0)
                return rc;
        }
    }
    return 0;
}

/* ---- can a token be said as a word -------------------------------------------------------------- */

static bool vowel_letter(uint8_t c)
{
    return fl_vowel_letter(c) || c == 0x9C || c == 0xE6;
}

/* Does the cluster a b begin a French word? An obstruent and a liquid, s and a voiceless stop, or a
   digraph that is one sound; the first two letters of s[0..n) are what is asked. */
static bool opening_ok(const uint8_t *s, size_t n)
{
    uint8_t a = s[0], b = n > 1 ? s[1] : 0;

    if (n < 2 || vowel_letter(a) || vowel_letter(b))
        return true;
    if ((a == 'c' || a == 'p' || a == 't' || a == 's') && b == 'h')
        return true;
    if (a == 'g' && b == 'n')
        return true;
    if ((a == 'b' || a == 'c' || a == 'd' || a == 'f' || a == 'g' || a == 'p' || a == 't' || a == 'v') && (b == 'l' || b == 'r'))
        return !(b == 'l' && (a == 'd' || a == 't' || a == 'v'));
    if (a == 's' && (b == 'c' || b == 'k' || b == 'p' || b == 't' || b == 'm' || b == 'n'))
        return true;
    return false;
}

/* Small letters s[0..n): could a French speaker say them as a word? A vowel letter, no run of three
   consonants, and an opening French can say. */
static bool sayable(const uint8_t *s, size_t n)
{
    size_t run = 0;
    bool any = false;

    /* a word does not end in two consonants of which the second is no liquid unless the first is a
       sonorant or an s (ADN is not one) */
    if (n >= 3 && !vowel_letter(s[n - 1]) && !vowel_letter(s[n - 2])) {
        uint8_t a = s[n - 2], b = s[n - 1];

        if (!((b == 'r' || b == 'l') || a == 'r' || a == 'l' || a == 's' || a == 'n' || a == 'm'))
            return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (vowel_letter(s[i])) {
            any = true;
            run = 0;
        } else if (++run >= 3) {
            return false;
        }
    }
    return any && opening_ok(s, n);
}

/* ---- Roman numerals ---------------------------------------------------------------------------- */

/* The French reader also accepts repeated fives and spellings
   such as IVI. Keep its bounded, ordered groups distinct from the
   strict grammar used by the other languages. */
unsigned fl_roman_value(const uint8_t *s, size_t n)
{
    static const struct { char r[3]; uint16_t v; } T[] = {
        { "M", 1000 }, { "CM", 900 }, { "D", 500 }, { "CD", 400 }, { "C", 100 }, { "XC", 90 }, { "L", 50 },
        { "XL", 40 }, { "X", 10 }, { "IX", 9 }, { "V", 5 }, { "IV", 4 }, { "I", 1 }
    };
    unsigned v = 0;
    size_t at = 0;

    for (size_t k = 0; k < sizeof T / sizeof T[0] && at < n; k++) {
        size_t m = strlen(T[k].r);
        int rep = 0;

        while (at + m <= n && memcmp(s + at, T[k].r, m) == 0 && rep < 3) {
            v += T[k].v;
            at += m;
            rep++;
            if (m == 2)
                break;
        }
    }
    return at == n ? v : 0;
}

/* ---- the token ----------------------------------------------------------------------------------- */

static bool all_caps(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!is_letter(d, s[i]) || !is_upper(d, s[i]))
            return false;
    return n > 0;
}

/* S.N.C.F or J.-C: letters one by one with stops or hyphens between, at least two letters. */
static bool initialism(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    size_t letters = 0;
    bool sep = false;

    if (n < 3 || !is_letter(d, s[0]))
        return false;
    for (size_t i = 0; i < n; i++) {
        if (is_letter(d, s[i])) {
            if (i > 0 && is_letter(d, s[i - 1]))
                return false;
            letters++;
        } else if (s[i] == '.' || s[i] == '-') {
            sep = true;
        } else {
            return false;
        }
    }
    return sep && letters >= 2;
}

static int emit_word_of(clarus_front *fe, const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t buf[96];
    size_t m = 0;

    for (size_t i = 0; i < n && m + 1 < sizeof buf; i++)
        if (is_letter(d, s[i]))
            buf[m++] = lower_of(d, s[i]);
    return m != 0 && clarus_front_emit_word(fe, buf, m, 0) < 0 ? CLARUS_E_NOMEM : 0;
}

/* A run of letters and digits of an address: a word, the letters, or a number. */
static int address_run(clarus_front *fe, const clarus_langdata *d, const uint8_t *s, size_t n, bool last_label)
{
    size_t nl = 0, nd = 0;
    bool upper = false;
    uint8_t low[96];

    for (size_t i = 0; i < n && i < sizeof low; i++) {
        nl += is_letter(d, s[i]);
        nd += is_digit(d, s[i]);
        upper = upper || (is_letter(d, s[i]) && is_upper(d, s[i]));
        low[i] = lower_of(d, s[i]);
    }
    if (nl == 0)
        return fl_number(fe, s, n, NULL, 0, false);
    if (nd != 0)
        return fl_spell(fe, s, n);
    if ((n == 4 && memcmp(low, "http", 4) == 0) || (n == 5 && memcmp(low, "https", 5) == 0) || (n == 3 && memcmp(low, "www", 3) == 0) ||
        (n == 3 && memcmp(low, "ftp", 3) == 0))
        return fl_spell(fe, s, n);
    if (last_label && (n == 2 || !sayable(low, n)))
        return fl_spell(fe, s, n);
    if (!sayable(low, n))
        return fl_spell(fe, s, n);
    (void)upper;
    return emit_word_of(fe, d, s, n);
}

static bool addressy(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    bool at = false, dot = false, slash = false;
    size_t letters = 0;

    for (size_t i = 0; i < n; i++) {
        letters += is_letter(d, s[i]);
        at = at || (s[i] == '@' && i > 0 && i + 1 < n);
        dot = dot || (s[i] == '.' && i > 0 && i + 1 < n && is_alnum(d, s[i - 1]) && is_alnum(d, s[i + 1]));
        slash = slash || ((s[i] == '/' || s[i] == '\\') && i + 1 < n);
    }
    if (at)
        return true;
    for (size_t i = 0; i + 2 < n; i++)
        if (s[i] == ':' && s[i + 1] == '/' && s[i + 2] == '/')
            return true;
    if (n > 4 && lower_of(d, s[0]) == 'w' && lower_of(d, s[1]) == 'w' && lower_of(d, s[2]) == 'w' && s[3] == '.')
        return true;
    if (slash && n > 3 && letters > 0)
        return true;
    /* a file name: lower-case letters, a dot, an extension of two to four letters with a letter in it */
    if (dot && !is_upper(d, s[0]) && is_letter(d, s[0])) {
        size_t k = n;

        while (k > 0 && s[k - 1] != '.')
            k--;
        bool ext_letter = false;

        for (size_t q = k; q < n; q++)
            ext_letter = ext_letter || is_letter(d, s[q]);
        if (n - k >= 2 && n - k <= 4 && k > 1 && ext_letter) {
            for (size_t i = 0; i < n; i++)
                if (is_upper(d, s[i]) && i > 0)
                    return false;
            return true;
        }
    }
    return false;
}

static int emit_address(clarus_front *fe, const clarus_langdata *d, const uint8_t *s, size_t n)
{
    size_t i = 0, last_dot = n;
    int rc;

    for (size_t k = 0; k < n; k++)
        if (s[k] == '.')
            last_dot = k;
    while (i < n) {
        size_t j = i;

        if (is_alnum(d, s[i])) {
            while (j < n && is_alnum(d, s[j]))
                j++;
            rc = address_run(fe, d, s + i, j - i, last_dot != n && i > last_dot && !memchr(s + i, '/', j - i));
            if (rc != 0)
                return rc;
            i = j;
            continue;
        }
        {
            clarus_buf b = CLARUS_BUF_INIT;

            rc = fl_char_name(fe, s[i], 0, &b);
            if (rc == 0 && b.len != 0)
                rc = clarus_front_emit_text(fe, b.p, b.len, TK_SKIP);
            clarus_buf_free(&b);
            if (rc < 0)
                return rc;
        }
        i++;
    }
    return 0;
}

int fl_special(clarus_front *fe, const clarus_tok *tok, const uint8_t *c, uint32_t n, bool can_join, unsigned *consumed, bool *handled)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint8_t low[64];
    size_t letters = 0;

    *handled = true;
    *consumed = 0;
    if (addressy(d, c, n))
        return emit_address(fe, d, c, n);
    for (uint32_t i = 0; i < n; i++)
        if (is_digit(d, c[i])) {
            return fl_digits(fe, tok, c, n, can_join, consumed, handled);
        }
    if (initialism(d, c, n))
        return fl_spell(fe, c, n);
    /* an emoticon says nothing: eyes, perhaps a nose, a mouth */
    if (n >= 2 && n <= 3 && (c[0] == ':' || c[0] == ';' || c[0] == '=') && (c[n - 1] == ')' || c[n - 1] == '(' || c[n - 1] == 'D' ||
                                                                              c[n - 1] == 'P' || c[n - 1] == 'p' || c[n - 1] == '|') &&
        (n == 2 || c[1] == '-' || c[1] == 'o'))
        return 0;
    for (uint32_t i = 0; i < n; i++)
        letters += is_letter(d, c[i]);
    if (letters == 1 && n == 1) {
        uint8_t l = lower_of(d, c[0]);

        if (l == 'a' || l == 0xE0 || l == 'y' || l == 0xF4)
            *handled = false;                                   /* a, à, y: the words that are one letter */
        else
            return fl_emit_letter(fe, c[0]);
        return 0;
    }
    if (n >= 2 && n < sizeof low && all_caps(d, c, n)) {
        unsigned v;

        for (uint32_t i = 0; i < n; i++)
            low[i] = lower_of(d, c[i]);
        if (n >= 2 && (v = fl_roman_value(c, n)) != 0 && v < 30 && !(n == 2 && v <= 6 && v != 2)) {   /* IV and VI are words */
            uint8_t dig[8];
            int m = 0;

            for (unsigned t = v; t != 0 && m < 3; t /= 10)
                dig[m++] = (uint8_t)('0' + t % 10);
            for (int a = 0, b = m - 1; a < b; a++, b--) {
                uint8_t t = dig[a];

                dig[a] = dig[b];
                dig[b] = t;
            }
            return fl_number(fe, dig, (size_t)m, NULL, 0, false);
        }
        if ((n >= 3 && sayable(low, n)) || (n == 2 && !vowel_letter(low[0]) && vowel_letter(low[1])))
            return emit_word_of(fe, d, low, n) < 0 ? CLARUS_E_NOMEM : 0;
        return fl_spell(fe, c, n);
    }
    /* lowercase tokens with no vowel letter are spelled letter by letter */
    if (n >= 2 && n < sizeof low) {
        bool alpha = true, vowel = false;

        for (uint32_t i = 0; i < n; i++) {
            if (!is_letter(d, c[i]))
                alpha = false;
            else if (vowel_letter(lower_of(d, c[i])))
                vowel = true;
        }
        if (alpha && !vowel)
            return fl_spell(fe, c, n);
    }
    *handled = false;
    return 0;
}
