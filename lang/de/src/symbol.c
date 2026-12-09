/*
 * lang/de/src/symbol.c -- letter, digit, and punctuation names, character-by-character spelling,
 * spelling modes, and word-boundary sandhi hook (no-op in German).
 *
 * Letter names come from table/letters, symbol/punctuation names from CLDR speech annotations
 * (table/cldr-annot), and digit names from table/num.
 */
#include <string.h>

#include "de.h"

/* ---- tables --------------------------------------------------------------------------------------- */

const uint8_t *de_cell(const clarus_langdata *L, const char *table, const void *key, size_t kn, uint32_t col,
                       size_t *len)
{
    char sec[40];
    const clarus_pk_dirent *e;
    const clarus_pk_table *t;
    int row;

    if (L == NULL || strlen(table) > 30)
        return NULL;
    strcpy(sec, "table/");
    strcat(sec, table);
    if ((e = clarus_pack_find(&L->pack, sec)) == NULL)
        return NULL;
    t = (const clarus_pk_table *)clarus_pack_data(&L->pack, e);
    if ((row = clarus_pk_table_find(t, e->size, key, kn)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, e->size, (uint32_t)row, col, len);
}

bool de_is_letter(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c != 0xD7 && c != 0xF7);
}

bool de_is_digit(int c)
{
    return c >= '0' && c <= '9';
}

/* Maps a Windows-1252 letter to its German base form (umlauts and sharp-s preserved; other accents stripped). */
int de_base_letter(int c)
{
    static const char base[] = "aaaaaaaceeeeiiiidnooooo_ouuuuyty";  /* 0xE0 to 0xFF, in order */

    c = de_lower(c);
    if (c == 0xE4 || c == 0xF6 || c == 0xFC || c == 0xDF)
        return c;
    if (c == 0xE6)
        return 0xE4;
    if (c == 0x9C || c == 0xFD)
        return c == 0xFD ? 0xFC : 0xF6;
    if (c >= 0xE0 && c <= 0xFF && base[c - 0xE0] != '_')
        return base[c - 0xE0];
    return c;
}

/* ---- names ----------------------------------------------------------------------------------------- */

bool de_letter_name(const clarus_langdata *L, int c, const uint8_t **name, size_t *n)
{
    uint8_t k = (uint8_t)de_base_letter(c);

    *name = de_cell(L, "letters", &k, 1, 1, n);
    return *name != NULL;
}

/* The name of a mark. The CLDR names the closing round bracket and not the opening one: that one is the
   closing one's name with the word for closing made the word for opening, as the square brackets' names
   are (the table has öffnende and schließende eckige Klammer). */
bool de_mark_name(const clarus_langdata *L, int c, const uint8_t **name, size_t *n)
{
    static uint8_t open_round[96];
    uint8_t k = (uint8_t)c;

    *name = de_cell(L, "cldr-annot", &k, 1, 1, n);
    if (*name == NULL && c == '(') {
        uint8_t close = ')';
        size_t cn, pre = 0;
        const uint8_t *cl = de_cell(L, "cldr-annot", &close, 1, 1, &cn);
        static const char from[] = "schlie\xDF" "ende";

        if (cl != NULL && cn > sizeof from - 1 && memcmp(cl, from, sizeof from - 1) == 0 && cn + 8 < sizeof open_round) {
            memcpy(open_round, "\xF6" "ffnende", 8);
            pre = 8;
            memcpy(open_round + pre, cl + sizeof from - 1, cn - (sizeof from - 1));
            *name = open_round;
            *n = pre + cn - (sizeof from - 1);
        }
    }
    return *name != NULL;
}

/* Says each word of text[0..n) as a word that is a letter's or digit's name: no look-up of its stem. */
static int say_words(clarus_front *fe, const uint8_t *s, size_t n, unsigned flags)
{
    size_t i = 0;

    while (i < n) {
        uint8_t w[48];
        size_t k = 0;
        int rc;

        while (i < n && s[i] == ' ')
            i++;
        w[k++] = '^';                       /* a name of a letter or a digit is a numeral, as the words of a number are (num.c) */
        while (i < n && s[i] != ' ' && k < sizeof w)
            w[k++] = (uint8_t)de_lower(s[i++]);
        if (k == 0)
            break;
        rc = clarus_front_emit_word(fe, w, k, flags);
        if (rc < 0)
            return rc;
    }
    return 0;
}

int de_say_letter(clarus_front *fe, int c)
{
    const uint8_t *nm;
    size_t n;

    if (!de_letter_name(clarus_front_data(fe), c, &nm, &n))
        return 0;
    return say_words(fe, nm, n, CLARUS_EW_LETTER | CLARUS_EW_NO_ROOT);
}

int de_say_digit(clarus_front *fe, int c)
{
    char k[3] = { 'c', (char)c, 0 };
    const uint8_t *nm;
    size_t n;

    nm = de_cell(clarus_front_data(fe), "num", k, 2, 1, &n);
    return nm == NULL ? 0 : say_words(fe, nm, n, CLARUS_EW_LETTER | CLARUS_EW_NO_ROOT);
}

/* Spells the letters and digits of s[0..n) by name; other bytes are skipped. */
int de_spell(clarus_front *fe, const uint8_t *s, size_t n)
{
    int rc = 0;

    for (size_t i = 0; i < n && rc >= 0; i++) {
        if (de_is_letter(s[i]))
            rc = de_say_letter(fe, s[i]);
        else if (de_is_digit(s[i]))
            rc = de_say_digit(fe, s[i]);
    }
    return rc < 0 ? rc : 0;
}

/* Says the name of a mark, as text; 0 if it has none (it is then silent). The degree sign is the name of the
   CLDR's unit of angle, which is the word a number is followed by (20 Grad), and not the annotation's name for
   the sign in a spirit (Grad Alkohol). */
int de_say_mark(clarus_front *fe, int c)
{
    const uint8_t *nm;
    size_t n;

    if (c == 0xB0) {
        nm = de_cell(clarus_front_data(fe), "cldr-units", "long:angle-degree:name", 22, 1, &n);
        if (nm != NULL)
            return clarus_front_emit_text(fe, nm, n, DE_SKIP_DICT) < 0 ? CLARUS_E_INTERNAL : 1;
    }
    if (!de_mark_name(clarus_front_data(fe), c, &nm, &n) || n == 0)
        return 0;
    return clarus_front_emit_text(fe, nm, n, DE_SKIP_DICT) < 0 ? CLARUS_E_INTERNAL : 1;
}

/* The words of a row of the table of the number reader (a mark's name the number reader also uses). */
int de_say_mark_key(clarus_front *fe, const char *key)
{
    const uint8_t *nm;
    size_t n;

    nm = de_cell(clarus_front_data(fe), "num", key, strlen(key), 1, &n);
    if (nm == NULL)
        return 0;
    return clarus_front_emit_text(fe, nm, n, DE_SKIP_DICT) < 0 ? CLARUS_E_INTERNAL : 0;
}

/* Character-by-character spelling hook: mode 1 names letters and digits, mode 2 adds punctuation,
   and mode 3 behaves like mode 1. */
int de_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out)
{
    const clarus_langdata *L = clarus_front_data(fe);
    const uint8_t *nm;
    size_t n;

    if (de_is_digit(ch)) {
        char k[3] = { 'c', (char)ch, 0 };

        nm = de_cell(L, "num", k, 2, 1, &n);
    } else if (de_is_letter(ch)) {
        if (!de_letter_name(L, ch, &nm, &n))
            return 0;
    } else if (mode == 2) {
        if (!de_mark_name(L, ch, &nm, &n))
            return 0;
    } else {
        return 0;
    }
    if (nm == NULL || n == 0)
        return 0;
    if (de_is_letter(ch) || de_is_digit(ch)) {
        /* each word of the name is marked as a name of a letter or a digit (the `^` of say_words) */
        for (size_t i = 0; i < n; i++) {
            if ((i == 0 || nm[i - 1] == ' ') && clarus_buf_append(out, "^", 1) != 0)
                return CLARUS_E_NOMEM;
            if (clarus_buf_append(out, nm + i, 1) != 0)
                return CLARUS_E_NOMEM;
        }
        return 0;
    }
    return clarus_buf_append(out, nm, n) == 0 ? 0 : CLARUS_E_NOMEM;
}

/* Word-boundary sandhi hook: German has no cross-word sound changes (final obstruents remain devoiced). */
int de_sandhi(clarus_front *fe, clarus_stretch *u)
{
    (void)fe;
    (void)u;
    return 0;
}
