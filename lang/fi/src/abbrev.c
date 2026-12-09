/*
 * lang/fi/src/abbrev.c -- Finnish abbreviations and email addresses.
 *
 * Expands abbreviated weekday names (from CLDR) and SI units of length, mass, and volume
 * (table/abbr-unit) standalone and after numbers (num.c); other short tokens follow reader.c
 * word-or-spelling rules. Email addresses spell plain local parts letter by letter and read dots
 * and `@` by name.
 */
#include <stdio.h>
#include <string.h>

#include "fi.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

enum { SKIP_ALL_VOLUMES = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV) };

static const uint8_t *cell_of(const clarus_langdata *d, const char *table, const uint8_t *key, size_t kn, uint32_t col, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = fi_table(d, table, &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, key, kn)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, col, len);
}

/* The name of a day, from the two-letter abbreviation of the table of days: the nominative the stand-alone
   form has. */
static const uint8_t *day_name(const clarus_langdata *d, const uint8_t *s, size_t n, size_t *len)
{
    char key[40];

    if (n != 2)
        return NULL;
    for (int i = 0; i < 7; i++) {
        size_t al = 0;
        const uint8_t *a;

        snprintf(key, sizeof key, "stand-alone:abbreviated:%d", i);
        a = cell_of(d, "cldr-days", (const uint8_t *)key, strlen(key), 1, &al);
        if (a != NULL && al == n && memcmp(a, s, n) == 0) {
            snprintf(key, sizeof key, "stand-alone:wide:%d", i);
            return cell_of(d, "cldr-days", (const uint8_t *)key, strlen(key), 1, len);
        }
    }
    return NULL;
}

/* The word for a character: its name as the table of symbols has it, up to the hyphen that joins its parts. */
static size_t name_head(const clarus_langdata *d, uint8_t ch, char *out, size_t cap)
{
    size_t n = 0, i;
    const uint8_t *nm = fi_sym_name(d, ch, &n);

    if (nm == NULL)
        return 0;
    for (i = 0; i < n && nm[i] != '-' && i + 1 < cap; i++)
        out[i] = (char)nm[i];
    out[i] = 0;
    return i;
}

static bool plain_word(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!fi_is_letter(d, s[i]))
            return false;
    return n > 0;
}

/* Appends the text of s[0..n) with the marks said by their names. */
static size_t put_text(const clarus_langdata *d, uint8_t *text, size_t m, size_t cap, const uint8_t *s, size_t n)
{
    char word[40];

    for (size_t i = 0; i < n && m + 40 < cap; i++) {
        if (s[i] == '.' || s[i] == '_' || s[i] == '-') {
            size_t k = name_head(d, s[i], word, sizeof word);

            text[m++] = ' ';
            memcpy(text + m, word, k);
            m += k;
            text[m++] = ' ';
        } else {
            text[m++] = s[i];
        }
    }
    return m;
}

/* An address of mail: the text it is read as, said as ordinary text. 1 if it was one. */
static int try_mail(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, at = 0, i;
    uint8_t text[512];
    size_t m = 0;
    char word[40];
    bool dot = false;

    while (at < n && s[at] != '@')
        at++;
    if (at == 0 || at + 1 >= n || n > 200)
        return 0;
    for (i = at + 1; i < n; i++) {
        if (s[i] == '@')
            return 0;
        if (s[i] == '.' && i > at + 1 && i + 1 < n)
            dot = true;
    }
    if (!dot)
        return 0;
    if (plain_word(d, s, at)) {                 /* one plain word is spelled, a letter to a word */
        int rc = fi_spell(fe, s, at);

        if (rc < 0)
            return rc;
    } else {
        m = put_text(d, text, m, sizeof text, s, at);
    }
    text[m++] = ',';
    text[m++] = ' ';
    i = name_head(d, '@', word, sizeof word);
    memcpy(text + m, word, i);
    m += i;
    text[m++] = ' ';
    m = put_text(d, text, m, sizeof text, s + at + 1, n - at - 1);
    return clarus_front_emit_text(fe, text, m, SKIP_ALL_VOLUMES) < 0 ? CLARUS_E_NOMEM : 1;
}

int fi_try_abbrev(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const clarus_text_state *ts = clarus_front_state(fe);
    fi_unit *un = fi_unit_of(fe);
    int rc;

    if (tok->body == 0 || (un != NULL && !un->whole))
        return 0;
    for (size_t i = 1; i + 1 < tok->body; i++)
        if (tok->s[i] == '@') {
            rc = try_mail(fe, tok);
            if (rc != 0)
                return rc;
            break;
        }
    if (ts->abbreviations != 0) {
        size_t wl = 0;
        const uint8_t *w = day_name(d, tok->s, tok->body, &wl);
        bool unit = false;

        if (w == NULL) {                        /* a unit alone is said as for any number but one */
            w = cell_of(d, "abbr-unit", tok->s, tok->body, 2, &wl);
            unit = w != NULL;
        }
        if (w != NULL) {
            rc = clarus_front_emit_word(fe, w, wl, CLARUS_EW_NO_ROOT);
            if (rc < 0)
                return rc;
            if (unit)
                fi_note(fe, rc, FI_WF_ABBR);
            return 1;
        }
    }
    return 0;
}
