/*
 * lang/es/src/abbrev.c -- Spanish non-plain letter tokens: named letters, pronounceable vs.
 * spelled acronyms, and dotted initials.
 *
 * Follows Spanish phonotactics (RAE-ASALE, Nueva gramática: Fonética y fonología, ch. 8; Hualde,
 * The Sounds of Spanish, 4.1): lowercase tokens without vowels are spelled; uppercase tokens
 * are pronounced as words when phonotactically valid (contain a vowel, not all vowels, legal
 * Spanish onset cluster, and do not end in two consonants or q/w) and spelled otherwise. Letter
 * names come from table/letters.
 */
#include <string.h>

#include "es.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

static bool vowel_letter(uint8_t b)
{
    switch (b) {
    case 'a': case 'e': case 'i': case 'o': case 'u': case 'y':
    case 0xE1: case 0xE9: case 0xED: case 0xF3: case 0xFA: case 0xFC:
        return true;
    default:
        return false;
    }
}

static bool strong_start(uint8_t a, uint8_t b)         /* a pair a consonant group of a word may begin with */
{
    return (a == 'p' || a == 'b' || a == 'f' || a == 'g' || a == 'c' || a == 't' || a == 'd') &&
           ((b == 'r') || (b == 'l' && a != 't' && a != 'd'));
}

/* say the letter s[0..n) by names, each as a word said by name */
static int spell(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const clarus_pk_dirent *ent = clarus_pack_find(&d->pack, "table/letters");
    const clarus_pk_table *t;
    size_t size;

    if (ent == NULL)
        return CLARUS_E_DATA;
    t = (const clarus_pk_table *)clarus_pack_data(&d->pack, ent);
    size = ent->size;
    for (size_t i = 0; i < n; i++) {
        uint8_t k = es_lower(d, s[i]), *low;
        size_t len = 0;
        int row = clarus_pk_table_find(t, size, &k, 1), rc;
        const uint8_t *name;

        if (row < 0)
            continue;
        name = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
        if (name == NULL || len == 0)
            continue;
        {                                       /* a name of two words (uve doble) is two words */
            size_t a = 0;

            while (a < len) {
                size_t b = a;

                while (b < len && name[b] != ' ')
                    b++;
                low = clarus_arena_alloc(clarus_front_arena(fe), b - a, 1);
                if (low == NULL)
                    return CLARUS_E_NOMEM;
                memcpy(low, name + a, b - a);
                rc = clarus_front_emit_word(fe, low, b - a, CLARUS_EW_LETTER);
                if (rc < 0)
                    return rc;
                a = b + 1;
            }
        }
    }
    return 0;
}

/* Could the capitals s[0..n) (two or more) be a Spanish word? */
static bool capitals_are_word(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t w[48];
    size_t vowels = 0;

    if (n > sizeof w)
        return true;
    for (size_t i = 0; i < n; i++) {
        w[i] = es_lower(d, s[i]);
        vowels += vowel_letter(w[i]) && w[i] != 'y';
    }
    if (vowels == 0 || vowels == n)
        return false;
    if (!vowel_letter(w[0]) || w[0] == 'y') {
        size_t c = 0;

        while (c < n && !vowel_letter(w[c]))
            c++;
        if (c >= 3)
            return false;
        if (c == 2 && !strong_start(w[0], w[1]) && !(w[0] == 'p' && w[1] == 's'))
            return false;
    }
    if (w[n - 1] == 'q' || w[n - 1] == 'w')
        return false;
    if (n >= 2 && !vowel_letter(w[n - 1]) && !vowel_letter(w[n - 2]) && w[n - 1] != 's')
        return false;
    return true;
}

int es_try_letters(clarus_front *fe, const uint8_t *s, size_t n, bool *spelled)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t vowels = 0, uppers = 0;

    *spelled = false;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = es_lower(d, s[i]);

        vowels += vowel_letter(b);
        uppers += es_is_upper(d, s[i]);
    }
    if (n == 1 && uppers == 1 && strchr("aeouy", es_lower(d, s[0])) == NULL)     /* A, E, O, U and Y are words of the language */
        goto spell_it;
    if (vowels == 0)
        goto spell_it;
    if (n >= 2 && uppers == n && !capitals_are_word(d, s, n))
        goto spell_it;
    return 0;
spell_it:
    *spelled = true;
    return spell(fe, s, n);
}

/* a dotted initialism (J.R.R., S.A.): letters and stops, beginning and ending with a letter */
bool es_is_initialism(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    if (n < 3 || (n & 1u) == 0)
        return false;
    for (size_t k = 0; k < n; k++)
        if ((k & 1u) != 0 ? s[k] != '.' : !es_is_letter(d, s[k]))
            return false;
    return true;
}

int es_read_initialism(clarus_front *fe, const uint8_t *s, size_t n)
{
    int rc = 0;

    for (size_t k = 0; k < n && rc >= 0; k += 2)
        rc = spell(fe, s + k, 1);
    return rc < 0 ? rc : 0;
}

/* the letters s[0..n) named one by one, whatever they are */
int es_spell_letters(clarus_front *fe, const uint8_t *s, size_t n)
{
    int rc = spell(fe, s, n);

    return rc < 0 ? rc : 1;
}

/* ---- the abbreviation dictionary ----------------------------------------------------------------- */

/* The entry of the table of abbreviations (text-abbr.tsv, from the CLDR's short names) for `kind` (m a month,
   d a day, u a unit, c a currency code) and the abbreviation written as it stands: the form for one and the
   form for other. */
static bool abbr_find(const clarus_langdata *d, char kind, const uint8_t *s, size_t n, const uint8_t **one, size_t *on,
                      const uint8_t **other, size_t *otn)
{
    const clarus_pk_dirent *ent = clarus_pack_find(&d->pack, "table/abbr");
    const clarus_pk_table *t;
    uint8_t key[40];
    int row;

    if (ent == NULL || ent->size < sizeof(clarus_pk_table) || n + 2 > sizeof key)
        return false;
    t = (const clarus_pk_table *)clarus_pack_data(&d->pack, ent);
    key[0] = (uint8_t)kind;
    key[1] = ':';
    memcpy(key + 2, s, n);
    row = clarus_pk_table_find(t, ent->size, key, n + 2);
    if (row < 0)
        return false;
    *one = clarus_pk_table_cell(t, ent->size, (uint32_t)row, 1, on);
    *other = clarus_pk_table_cell(t, ent->size, (uint32_t)row, 2, otn);
    return *one != NULL && *other != NULL;
}

/* the singular name of the unit written s[0..n), if the dictionary is on and the token is one */
const uint8_t *es_abbr_unit(clarus_front *fe, const uint8_t *s, size_t n, size_t *len)
{
    const clarus_text_state *ts = clarus_front_state(fe);
    const uint8_t *one, *other;
    size_t on, otn;

    if (ts == NULL || !ts->abbreviations || !abbr_find(clarus_front_data(fe), 'u', s, n, &one, &on, &other, &otn))
        return NULL;
    *len = on;
    return one;
}

/* is the token before the one being read a number, and is it a one: 1 yes, 0 no, -1 not a number */
static int number_before(clarus_front *fe)
{
    clarus_tok pt;
    uint32_t lead, cend;
    const clarus_langdata *d = clarus_front_data(fe);

    if (clarus_front_peek(fe, -1, &pt) != 1 || pt.len == 0)
        return -1;
    es_core(pt.s, pt.len, &lead, &cend);
    if (cend == lead || !es_is_digit(d, pt.s[cend - 1]))
        return -1;
    return cend - lead == 1 && pt.s[lead] == '1';
}

/* Reads s[0..n), small or capital letters as written, as an abbreviation the dictionary knows (the dictionary
   being on): a month or a day by its abbreviated name, a unit or a currency code after a number, in the
   form for the number. `adjacent_number` says a number was read in the same token, just before. 1 after
   emitting, 0 if it is none. */
int es_try_abbrev(clarus_front *fe, const uint8_t *s, size_t n, int adjacent_number)
{
    const clarus_text_state *ts = clarus_front_state(fe);
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *one, *other;
    size_t on, otn;
    int rc;

    if (ts == NULL || !ts->abbreviations || n == 0 || n > 24)
        return 0;
    if (abbr_find(d, 'm', s, n, &one, &on, &other, &otn) || abbr_find(d, 'd', s, n, &one, &on, &other, &otn)) {
        rc = clarus_front_emit_text(fe, one, on, (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV));
        return rc < 0 ? rc : 1;
    }
    {
        int nb = adjacent_number >= 0 ? adjacent_number : number_before(fe);

        if (nb < 0)
            return 0;
        if (abbr_find(d, 'u', s, n, &one, &on, &other, &otn) || abbr_find(d, 'c', s, n, &one, &on, &other, &otn)) {
            rc = nb == 1 ? clarus_front_emit_text(fe, one, on, (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV))
                         : clarus_front_emit_text(fe, other, otn, (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV));
            return rc < 0 ? rc : 1;
        }
    }
    return 0;
}

/* does the stop after s[0..n) belong to an abbreviation the dictionary expands (so that it ends no sentence
   before a word begun with a small letter or a digit)? */
bool es_abbr_has_stop(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_text_state *ts = clarus_front_state(fe);
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *one, *other;
    size_t on, otn;

    if (ts == NULL || !ts->abbreviations || n == 0 || n > 24)
        return false;
    return abbr_find(d, 'm', s, n, &one, &on, &other, &otn) || abbr_find(d, 'd', s, n, &one, &on, &other, &otn) ||
           (number_before(fe) >= 0 && (abbr_find(d, 'u', s, n, &one, &on, &other, &otn) || abbr_find(d, 'c', s, n, &one, &on, &other, &otn)));
}
