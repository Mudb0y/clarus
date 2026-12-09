/*
 * tests/unit/t_de_text.c -- the parts of German's text analysis that are tables and small classes
 * (lang/de/src/symbol.c, token.c, phrase.c): the module is ready, the names of the letters and of the marks
 * are the tables', an opening round bracket has the name of the closing one with the word for opening,
 * the abbreviations of the dictionary are the CLDR's, and the Roman numerals that are read as numbers are
 * the set of values the class gives. All test inputs are synthetic.
 */
#include "test.h"

#include "lang/lang.h"
#include "lang/langdata.h"
#include "../../lang/de/src/de.h"

static clarus_langdata data;

static void name_is(bool (*f)(const clarus_langdata *, int, const uint8_t **, size_t *), int c, const char *want)
{
    const uint8_t *nm = NULL;
    size_t n = 0;

    CHECK(f(&data, c, &nm, &n));
    if (nm != NULL && (n != strlen(want) || memcmp(nm, want, n) != 0))
        fprintf(stderr, "name of %d: got %.*s want %s\n", c, (int)n, (const char *)nm, want);
    CHECK(nm != NULL && n == strlen(want) && memcmp(nm, want, n) == 0);
}

int main(void)
{
    const clarus_lang *lg = clarus_lang_find(0x00040000u);
    const uint8_t *ex;
    size_t n;

    CHECK(lg != NULL);
    if (lg == NULL || clarus_langdata_open(&data, lg->pack, *lg->pack_size, NULL, NULL) != 0)
        return clarus_test_end();
    CHECK_EQ(de_ready(&data), 0);                       /* every table the analysis reads is in the pack */
    name_is(de_letter_name, 'c', "ze");                 /* the names of the letters */
    name_is(de_letter_name, 'C', "ze");
    name_is(de_letter_name, 'x', "iks");
    name_is(de_letter_name, 0xFC, "\xFC");              /* an umlaut is named by its own sound */
    name_is(de_letter_name, 0xDF, "ess zett");
    name_is(de_letter_name, 0xE9, "e");                 /* accented vowel yields its base letter */
    name_is(de_mark_name, '.', "Punkt");                /* the CLDR's names of the marks */
    name_is(de_mark_name, ')', "schlie\xDF" "ende runde Klammer");
    name_is(de_mark_name, '(', "\xF6" "ffnende runde Klammer");
    ex = de_abbreviation(&data, (const uint8_t *)"Jan.", 4, &n);       /* the abbreviations of the CLDR */
    CHECK(ex != NULL && n == 6 && memcmp(ex, "Januar", 6) == 0);
    CHECK(de_abbreviation(&data, (const uint8_t *)"Hr.", 3, &n) == NULL);
    CHECK(de_roman_stop((const uint8_t *)"XVI", 3));    /* a Roman numeral of the set read as a number */
    CHECK(de_roman_stop((const uint8_t *)"lx", 2));
    CHECK(!de_roman_stop((const uint8_t *)"XXIII", 5)); /* outside the set: spelled */
    CHECK(!de_roman_stop((const uint8_t *)"Dix", 3));   /* a word, not a numeral */
    CHECK(de_dotted_initials((const uint8_t *)"d.h", 3));
    CHECK(!de_dotted_initials((const uint8_t *)"dh", 2));
    CHECK(de_is_address((const uint8_t *)"a@b.de", 6));
    CHECK(de_is_address((const uint8_t *)"www.x.de", 8));
    CHECK(!de_is_address((const uint8_t *)"n.m", 3));
    CHECK(de_base_letter(0xE0) == 'a');
    CHECK(de_base_letter(0xE6) == 0xE4);                /* ae ligature is the umlaut */
    CHECK(de_base_letter(0xFD) == 0xFC);                /* y acute is the u umlaut */
    return clarus_test_end();
}
