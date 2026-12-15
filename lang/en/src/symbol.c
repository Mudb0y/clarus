/* lang/en/src/symbol.c -- symbols and spoken character names (modes 1 to 3).
   Contract: en.h.

   Reads symbol/character expansions from table "sym" (text-sym.tsv) across normal, spell, and
   all-punctuation modes plus fallback base-letter spellings for accented letters, and ICAO names
   from table "radio" for mode 3. */
#include "abbrev_int.h"

int sym_name(const clarus_langdata *d, uint8_t c, int mode, const uint8_t **name, size_t *n)
{
    ab_tab t = ab_table(d, "sym");
    int row = ab_find(&t, &c, 1);
    size_t len = 0;
    const uint8_t *cell;

    if (row < 0 || mode < 0 || mode > 2)
        return 0;
    cell = ab_cell(&t, row, (uint32_t)mode + 1u, &len);
    if (cell == NULL)
        return 0;
    if (len == 1 && cell[0] == '-') {
        *name = cell;
        *n = 0;
        return 1;
    }
    *name = cell;
    *n = len;
    return 1;
}

bool sym_is_symbol(const clarus_langdata *d, uint8_t c)
{
    const uint8_t *nm;
    size_t n;

    if (c == '\'' || c == '-' || c == '.' || c == ',')
        return false;                                       /* in a word, a number or a name: not a symbol there */
    if (ab_is_letter(d, c) || ab_is_digit(c))
        return false;
    return sym_name(d, c, 0, &nm, &n) != 0;
}

int en_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *nm;
    size_t n = 0;

    if (mode == 3) {
        ab_tab t = ab_table(d, "radio");
        uint8_t key = ab_is_letter(d, ch) ? ab_base(d, ab_lower(d, ch)) : ch;
        int row = (ab_is_letter(d, ch) || ab_is_digit(ch)) ? ab_find(&t, &key, 1) : -1;

        if (row >= 0 && (nm = ab_cell(&t, row, 1, &n)) != NULL)
            return clarus_buf_append(out, nm, n) == 0 ? 0 : CLARUS_E_NOMEM;
        mode = 2;                                           /* the other marks are named as in mode 2 */
    }
    if (mode < 0 || mode > 2)
        mode = 0;
    if (!sym_name(d, ch, mode, &nm, &n))
        return 0;                                           /* no name: the front end does what it does */
    if (n == 0)
        return 0;
    return clarus_buf_append(out, nm, n) == 0 ? 0 : CLARUS_E_NOMEM;
}

/* Match multi-character programming/math operators before falling back to single-character
   symbol lookup (`!=`, `->`, `::`, etc.). */
static int match_code_op(const uint8_t *s, size_t n, size_t i, size_t *oplen, const char **say)
{
    static const struct { const char *op, *say; size_t len; } ops[] = {
        { "!==", "strict not equal", 3 },
        { "===", "triple equals", 3 },
        { "!=",  "not equal", 2 },
        { "<=",  "less than or equal to", 2 },
        { ">=",  "greater than or equal to", 2 },
        { "==",  "double equals", 2 },
        { "->",  "arrow", 2 },
        { "=>",  "fat arrow", 2 },
        { "::",  "double colon", 2 },
        { "&&",  "logical and", 2 },
        { "||",  "logical or", 2 },
        { "-=",  "minus equals", 2 },
    };

    for (size_t k = 0; k < sizeof ops / sizeof ops[0]; k++) {
        if (i + ops[k].len <= n && memcmp(s + i, ops[k].op, ops[k].len) == 0) {
            if (ops[k].op[0] == '-' && ops[k].op[1] == '>' && i > 0 && s[i - 1] == '-')
                continue;
            *oplen = ops[k].len;
            *say = ops[k].say;
            return 1;
        }
    }
    return 0;
}

/* Split a symbol-containing token into named symbols, multi-char operators, and alphanumeric
   sub-tokens (quotes/brackets are handled by reader.c). Returns 1 if any spoken symbol was
   emitted, 0 otherwise. */
int sym_try(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, i = 0;
    bool any = false;
    unsigned skip = AB_SKIP(CLARUS_DICT_MAIN) | AB_SKIP(CLARUS_DICT_ABBV);

    if (n == 2 && s[1] == '#' &&
        ((s[0] >= 'A' && s[0] <= 'G') || s[0] == 'c' || s[0] == 'f')) {
        int rc = ab_say_letter(fe, s[0]);

        if (rc < 0)
            return rc;
        rc = ab_say_text(fe, "sharp", skip);
        return rc < 0 ? rc : 1;
    }
    while (i < n) {
        size_t oplen = 0;
        const char *say = NULL;

        if (match_code_op(s, n, i, &oplen, &say)) {
            any = true;
            i += oplen;
            continue;
        }
        if (sym_is_symbol(d, s[i])) {
            const uint8_t *nm;
            size_t k;

            if (sym_name(d, s[i], 0, &nm, &k) && k != 0)
                any = true;
        }
        i++;
    }
    if (!any)
        return 0;
    i = 0;
    if (s[0] == '-' && n >= 2 && !match_code_op(s, n, 0, &(size_t){ 0 }, &(const char *){ NULL })) {
        bool lead_dash = s[1] == '-';

        if (!lead_dash) {
            for (size_t k = 1; k < n && !lead_dash; k++)
                if (!ab_is_letter(d, s[k]) || ab_is_upper(d, s[k]))
                    lead_dash = true;
        }
        if (lead_dash) {
            while (i < n && s[i] == '-') {
                int rc = ab_say_text(fe, "dash", skip);

                if (rc < 0)
                    return rc;
                i++;
            }
        }
    }
    while (i < n) {
        size_t j = i, oplen = 0;
        const char *say = NULL;
        int rc;

        if (match_code_op(s, n, i, &oplen, &say)) {
            rc = ab_say_text(fe, say, skip);
            if (rc < 0)
                return rc;
            i += oplen;
            continue;
        }
        if (sym_is_symbol(d, s[i])) {
            const uint8_t *nm;
            size_t k;

            if (sym_name(d, s[i], 0, &nm, &k) && k != 0) {
                rc = ab_say_bytes(fe, nm, k, skip);
                if (rc < 0)
                    return rc;
            } else if (s[i] == ':' && i > 0 && i + 1 < n && (ab_is_digit(s[i + 1]) || ab_is_letter(d, s[i + 1]))) {
                rc = ab_say_text(fe, "colon", skip);
                if (rc < 0)
                    return rc;
            }
            i++;
            continue;
        }
        while (j < n && !sym_is_symbol(d, s[j]) && !match_code_op(s, n, j, &oplen, &say))
            j++;
        if (j - i == n)
            return 0;
        rc = ab_say_part(fe, s + i, j - i);
        if (rc < 0)
            return rc;
        i = j;
    }
    return 1;
}

/* ---- accented letters ------------------------------------------------------------------------- */

/* Map accented Latin character `c` to its fallback ASCII letters via column 4 of table "sym"
   (canonical base letter, sharp s -> ss, ae/oe ligatures); returns NULL if absent. */
static const uint8_t *plain_of(const clarus_langdata *d, uint8_t c, size_t *n)
{
    ab_tab t = ab_table(d, "sym");
    const uint8_t *cell = ab_cell(&t, ab_find(&t, &c, 1), 4, n);

    if (cell == NULL || (*n == 1 && cell[0] == '-') || *n > 4) {
        *n = 0;
        return NULL;
    }
    return cell;
}

static bool is_accented(const clarus_langdata *d, uint8_t c)
{
    return c >= 0x80 && ab_is_letter(d, c) && ab_base(d, c) != c;
}

/* A token with an accented letter in it. Alone, the letter is named with its accent after it (a
   table row); in a word it is the plain letter or letters, and the token is read again as that word.
   Returns 1, or 0 when the token has no accented letter. */
int accent_try(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->len, i;
    bool any = false, upper_word = true, some_upper = false;
    uint8_t out[256];
    size_t m = 0;

    for (i = 0; i < n; i++) {
        if (is_accented(d, s[i]))
            any = true;
        if (ab_is_upper(d, s[i]))
            some_upper = true;
        else if (ab_is_letter(d, s[i]) && !is_accented(d, s[i]))
            upper_word = false;       /* a small letter of its own: not one of capitals */
    }
    upper_word = upper_word && some_upper;
    if (!any || n * 4 > sizeof out)
        return 0;
    if (tok->body == 1 && is_accented(d, s[0])) {
        const uint8_t *nm;
        size_t k;
        int rc;

        if (!sym_name(d, s[0], 0, &nm, &k) || k == 0)
            return 0;
        rc = 0;
        for (size_t a = 0, b; a < k && rc >= 0; a = b + 1) {      /* a letter of the name is said as a letter */
            for (b = a; b < k && nm[b] != ' '; b++)
                ;
            rc = b - a == 1 ? ab_say_letter(fe, nm[a]) : ab_say_bytes(fe, nm + a, b - a, 0);
        }
        return rc < 0 ? rc : 1;
    }
    for (i = 0; i < n; i++) {
        const uint8_t *two;
        size_t k2 = 0;

        if (!is_accented(d, s[i])) {
            out[m++] = s[i];
            continue;
        }
        two = plain_of(d, s[i], &k2);
        if (two == NULL) {
            uint8_t b = ab_base(d, s[i]);

            out[m++] = upper_word && b >= 'a' && b <= 'z' ? (uint8_t)(b - 32) : b;     /* PL\xD4F is PLOF */
            continue;
        }
        for (size_t k = 0; k < k2; k++) {
            uint8_t ch = two[k];
            bool up = upper_word || (k == 0 && ab_is_upper(d, s[i]));

            out[m++] = up && ch >= 'a' && ch <= 'z' ? (uint8_t)(ch - 32) : ch;
        }
    }
    {
        int rc = ab_say_bytes(fe, out, m, 0);

        return rc < 0 ? rc : 1;
    }
}
