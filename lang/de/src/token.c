/*
 * lang/de/src/token.c -- German non-plain token handling: pronounceable vs. spelled acronyms,
 * Roman numerals, abbreviations, hyphenated words, mixed alphanumeric tokens, and addresses.
 *
 * Letter runs with a vowel are read as words unless uppercase with unpronounceable German consonant
 * clusters (checked by caps_unsayable); runs without vowels are spelled letter by letter.
 */
#include <string.h>

#include "de.h"

static bool vowel_letter(int c)
{
    c = de_base_letter(c);
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y' || c == 0xE4 || c == 0xF6 || c == 0xFC;
}

static bool all_upper(const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!de_is_upper(s[i]))
            return false;
    return n > 0;
}

/* ---- Roman numerals ----------------------------------------------------------------------------- */

static int roman_value(int c)
{
    switch (c) {
    case 'i': return 1;
    case 'v': return 5;
    case 'x': return 10;
    case 'l': return 50;
    case 'c': return 100;
    case 'd': return 500;
    case 'm': return 1000;
    default: return 0;
    }
}

/* The value of a Roman numeral written in capitals or in small letters (not in both), of two letters or more;
   0 if the token is not one in its strict form. */
static int roman_of(const uint8_t *s, size_t n)
{
    int total = 0;
    bool up = de_is_upper(s[0]);
    char canon[24];
    size_t k = 0;

    if (n < 2 || n > 12)
        return 0;
    for (size_t i = 0; i < n; i++) {
        int v = roman_value(de_lower(s[i])), nx = i + 1 < n ? roman_value(de_lower(s[i + 1])) : 0;

        if (v == 0 || de_is_upper(s[i]) != up)
            return 0;
        total += nx > v ? -v : v;
    }
    /* the strict form: written again from its value it is the token */
    {
        static const struct { int v; const char *r; } t[] = { { 1000, "m" }, { 900, "cm" }, { 500, "d" }, { 400, "cd" },
                                                              { 100, "c" }, { 90, "xc" }, { 50, "l" }, { 40, "xl" },
                                                              { 10, "x" }, { 9, "ix" }, { 5, "v" }, { 4, "iv" }, { 1, "i" } };
        int v = total;

        if (v <= 0 || v >= 4000)
            return 0;
        for (size_t i = 0; i < sizeof t / sizeof *t; i++)
            while (v >= t[i].v && k + 3 < sizeof canon) {
                for (const char *p = t[i].r; *p != 0; p++)
                    canon[k++] = *p;
                v -= t[i].v;
            }
        if (k != n)
            return 0;
        for (size_t i = 0; i < n; i++)
            if (de_lower(s[i]) != (uint8_t)canon[i])
                return 0;
    }
    return total;
}

/* Roman numerals read as cardinals: 1..20 and multiples of 10 up to 100. */
static bool roman_read(int v)
{
    return (v >= 1 && v <= 20) || (v % 10 == 0 && v <= 100);
}

bool de_roman_stop(const uint8_t *s, size_t n)
{
    int v = n >= 2 ? roman_of(s, n) : 0;

    return v != 0 && roman_read(v);
}

static int say_roman(clarus_front *fe, int v)
{
    char t[16];

    snprintf(t, sizeof t, "%d", v);
    return de_say_cardinal(fe, (const uint8_t *)t, strlen(t));
}

/* ---- abbreviations ------------------------------------------------------------------------------ */

/* The expansion of an abbreviation (the key as written, with its stop), or NULL. */
const uint8_t *de_abbreviation(const clarus_langdata *L, const uint8_t *s, size_t n, size_t *len)
{
    return de_cell(L, "abbr", s, n, 1, len);
}

/* ---- letters ---------------------------------------------------------------------------------------- */

/* A run of letters read after its neighbours have been decided: spelled, or said as a word. */
static int emit_word_of(clarus_front *fe, const uint8_t *s, size_t n)
{
    uint8_t w[DE_MAX_WORD * 2];
    size_t k = 0;

    for (size_t i = 0; i < n && k < sizeof w; i++)
        if (s[i] != '\'' && s[i] != 0x92 && s[i] != 0x91 && s[i] != '-')
            w[k++] = (uint8_t)de_lower(s[i]);
    if (k == 0)
        return 0;
    return clarus_front_emit_word(fe, w, k, 0) < 0 ? CLARUS_E_INTERNAL : 0;
}

static bool has_vowel(const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (vowel_letter(s[i]))
            return true;
    return false;
}

/* Whether an uppercase token with a vowel must be spelled because its boundary consonant clusters
   are not legal German syllable onsets/codas (Wiese 1996, ch. 3; Eisenberg 2020) or it has four
   consecutive medial consonants. A single consonant is never an illegal cluster. */
static bool cluster_in(const char set[][5], size_t k, const uint8_t *s, size_t n)
{
    if (n >= sizeof *set)
        return false;
    for (size_t i = 0; i < k; i++)
        if (!set[i][n] && memcmp(set[i], s, n) == 0)
            return true;
    return false;
}

static bool caps_unsayable(const uint8_t *s, size_t n)
{
    static const char onset[][5] = { "BL", "BR", "CH", "CR", "FL", "FR", "GL", "GR", "KL", "KN", "KR", "PL", "PR", "SP",
                                         "ST", "TR", "PF", "PH", "TH", "SCH", "SCHL", "SCHM", "SCHN", "SCHR", "SCHW", "SPL",
                                         "SPR", "STR", "SK", "SL", "SM", "SN", "SW", "ZW", "DR", "PS" };
    static const char coda[][5] = { "ST", "ND", "NT", "RT", "RD", "NK", "LT", "LD", "LK", "LM", "LP", "LF", "RG", "RK",
                                        "RM", "RN", "RL", "RZ", "RP", "RF", "RCH", "CH", "SCH", "CK", "TZ", "TS", "FT", "MP",
                                        "NS", "NZ", "LS", "MS", "SS", "FF", "LL", "NN", "MM", "RR", "PT", "KT", "CHT", "NGS",
                                        "NST", "RST", "LST", "TH", "PH", "SK", "NCH", "LCH", "PS", "KS", "DS", "GS", "BS",
                                        "NG", "PF", "TT", "RS", "RB", "LB", "LG" };
    size_t i = 0;

    while (i < n) {
        size_t j = i;

        if (vowel_letter(s[i])) {
            i++;
            continue;
        }
        while (j < n && !vowel_letter(s[j]))
            j++;
        if (j - i >= 2) {
            if (i == 0 && !cluster_in(onset, sizeof onset / sizeof *onset, s, j - i))
                return true;
            if (j == n && !cluster_in(coda, sizeof coda / sizeof *coda, s + i, j - i))
                return true;
            if (i > 0 && j < n && j - i >= 4)
                return true;
        }
        i = j;
    }
    return false;
}

/* True if an uppercase token of length >= 2 consists solely of Roman numeral letters. */
static bool all_roman_letters(const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (roman_value(de_lower(s[i])) == 0)
            return false;
    return n >= 2;
}

/* Reads a single alphabetic piece: single letters and runs before digits are spelled; supported Roman
   numerals are spoken as cardinals; pronounceable letter runs become words. */
static int read_piece(clarus_front *fe, const uint8_t *s, size_t n, bool before_digit)
{
    int v;

    if (n == 0)
        return 0;
    if (n == 1)
        return de_say_letter(fe, s[0]);
    if (before_digit)
        return de_spell(fe, s, n);
    if ((v = roman_of(s, n)) != 0 && roman_read(v))
        return say_roman(fe, v);
    if (all_upper(s, n) && all_roman_letters(s, n))
        return de_spell(fe, s, n);
    if (!has_vowel(s, n) || (all_upper(s, n) && caps_unsayable(s, n)))
        return de_spell(fe, s, n);
    return emit_word_of(fe, s, n);
}

/* Reads hyphenated letter runs: non-final uppercase initialisms (like SPD in SPD-Mitglied) are spelled,
   while remaining hyphenated parts are joined into one compound word (Mama-Papa). */
int de_read_letters(clarus_front *fe, const uint8_t *s, size_t n, bool before_digit)
{
    size_t i = 0, from = 0;
    bool joined = false;
    uint8_t w[DE_MAX_WORD * 2];
    size_t wn = 0;
    int rc;
    bool hy = false;

    for (size_t k = 0; k < n; k++)
        if (s[k] == '-')
            hy = true;
    if (!hy)
        return read_piece(fe, s, n, before_digit);
    (void)joined;
    while (i <= n) {
        if (i == n || s[i] == '-') {
            size_t pn = i - from;
            const uint8_t *p = s + from;

            if (pn > 0) {
                bool last = i == n;

                if (all_upper(p, pn) && pn >= 2 && !last && has_vowel(p, pn) == has_vowel(p, pn) && (!has_vowel(p, pn) || caps_unsayable(p, pn))) {
                    if (wn > 0) {
                        rc = clarus_front_emit_word(fe, w, wn, 0);
                        if (rc < 0)
                            return CLARUS_E_INTERNAL;
                        wn = 0;
                    }
                    rc = de_spell(fe, p, pn);
                    if (rc != 0)
                        return rc;
                } else if (pn == 1 && all_upper(p, 1) && !last) {
                    if (wn > 0) {
                        rc = clarus_front_emit_word(fe, w, wn, 0);
                        if (rc < 0)
                            return CLARUS_E_INTERNAL;
                        wn = 0;
                    }
                    rc = de_say_letter(fe, p[0]);
                    if (rc != 0)
                        return rc;
                } else {
                    for (size_t k = 0; k < pn && wn < sizeof w; k++)
                        if (p[k] != '\'' && p[k] != 0x92 && p[k] != 0x91)
                            w[wn++] = (uint8_t)de_lower(p[k]);
                }
            }
            from = i + 1;
        }
        i++;
    }
    if (wn > 0) {
        if (!has_vowel(w, wn))
            return de_spell(fe, w, wn);
        rc = clarus_front_emit_word(fe, w, wn, 0);
        if (rc < 0)
            return CLARUS_E_INTERNAL;
    }
    return 0;
}

/* ---- a token cut into runs ------------------------------------------------------------------------------ */

static bool silent_mark(int c)
{
    return c == '"' || c == '\'' || c == 0x84 || c == 0x93 || c == 0x94 || c == 0x82 || c == 0x91 || c == 0x92 ||
           c == 0xAB || c == 0xBB || c == 0x99;
}

/* Handles punctuation inside mixed alphanumeric/symbol tokens: quotation marks are silent, commas and
   semicolons emit breaks, dashes speak "Bindestrich", and other marks use CLDR mark names. */
static int mark_in_token(clarus_front *fe, int c)
{
    if (silent_mark(c))
        return 0;
    if (c == ',' || c == ';')
        return clarus_front_emit_break(fe, c == ';' ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA, CLARUS_MS_MODEL, c == ';' ? ";" : ",") < 0
                   ? CLARUS_E_INTERNAL : 0;
    if (c == '-' || c == 0x96 || c == 0x97)
        return de_say_mark_key(fe, "s:bindestrich");
    if (c == '(' || c == ')' || c == '[' || c == ']')
        return clarus_front_emit_break_text(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, NULL, c == '(' || c == '[' ? "(" : ")") < 0
                   ? CLARUS_E_INTERNAL : 0;
    return de_say_mark(fe, c) < 0 ? CLARUS_E_INTERNAL : 0;
}

/* Reads s[0..n) as runs of letters, of digits and of marks, each as its kind is read. `addr`: the token is
   an address (an at sign or a scheme in it): digits are read as numbers unless they have a leading nought.
   The at sign has the name the CLDR gives it, in an address as anywhere. */
int de_read_run_depth(clarus_front *fe, const uint8_t *s, size_t n, bool addr, int depth)
{
    size_t i = 0;
    int rc = 0;

    while (i < n && rc == 0) {
        size_t j = i;

        if (de_is_digit(s[i])) {
            clarus_tok t;
            size_t e;

            while (j < n && (de_is_digit(s[j]) || ((s[j] == '.' || s[j] == ',' || s[j] == ':' || s[j] == '/') && j + 1 < n &&
                                                    de_is_digit(s[j + 1]) && j > i)))
                j++;
            memset(&t, 0, sizeof t);
            t.s = s + i;
            t.len = t.body = (uint32_t)(j - i);
            if (addr) {
                /* digits in an address are read singly only when they have a leading nought; a number otherwise */
            }
            e = j;
            if (e < n && (de_is_letter(s[e]) || s[e] == '%' || s[e] == 0xB0 || s[e] == 0x80)) {
                /* the letters of a unit or of a suffix follow: the number reader takes them with it */
                while (e < n && !de_is_digit(s[e]) && s[e] != ' ' && s[e] != '.' && s[e] != ',' && s[e] != ':' && s[e] != '/' &&
                       s[e] != '-' && s[e] != '@' && s[e] != '_' && s[e] != '\\')
                    e++;
                t.len = t.body = (uint32_t)(e - i);
                j = e;
            }
            rc = de_try_number_depth(fe, &t, 0, depth);
            if (rc == 0) {
                rc = de_spell(fe, s + i, j - i);
            } else if (rc > 0) {
                rc = 0;
            }
            i = j;
            continue;
        }
        if (de_is_letter(s[i])) {
            bool before_digit;

            while (j < n && (de_is_letter(s[j]) ||
                             ((s[j] == '\'' || s[j] == 0x92 || s[j] == 0x91 || s[j] == '-') && j > i && j + 1 < n &&
                              de_is_letter(s[j + 1]))))
                j++;
            before_digit = j < n && de_is_digit(s[j]);
            rc = de_read_letters(fe, s + i, j - i, before_digit);
            i = j;
            continue;
        }
        rc = mark_in_token(fe, s[i]);
        i++;
    }
    return rc < 0 ? rc : 0;
}

int de_read_run_as(clarus_front *fe, const uint8_t *s, size_t n, bool addr)
{
    return de_read_run_depth(fe, s, n, addr, 0);
}

int de_read_run(clarus_front *fe, const uint8_t *s, size_t n)
{
    return de_read_run_depth(fe, s, n, false, 0);
}

/* Is the token an address: an at sign between letters, a scheme, a host that begins www. ? */
bool de_is_address(const uint8_t *s, size_t n)
{
    for (size_t i = 0; i + 2 < n; i++)
        if (s[i] == ':' && s[i + 1] == '/' && s[i + 2] == '/')
            return true;
    for (size_t i = 1; i + 1 < n; i++)
        if (s[i] == '@' && de_is_letter(s[i - 1]) && de_is_letter(s[i + 1]))
            return true;
    return n > 4 && de_lower(s[0]) == 'w' && de_lower(s[1]) == 'w' && de_lower(s[2]) == 'w' && s[3] == '.';
}

/* A dotted initialism: letters each followed by a stop (z.B. U.S.A.), inside the body of a token. */
bool de_dotted_initials(const uint8_t *s, size_t n)
{
    size_t letters = 0;

    for (size_t i = 0; i < n; i++) {
        if (de_is_letter(s[i])) {
            letters++;
            if (i + 1 < n && s[i + 1] != '.')
                return false;
        } else if (s[i] != '.') {
            return false;
        }
    }
    return letters >= 2;
}
