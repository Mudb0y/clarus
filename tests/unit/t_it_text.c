/*
 * tests/unit/t_it_text.c -- Italian text analysis (lang/it/src: word.c, spell.c, num.c, phrase.c):
 * orthographic/grammatical rules and number formatting invariants. Language case files in
 * lang/itit/cases are also run by t_front_cases.c.
 */
#include "test.h"

#include "lang/lang.h"
#include "lang/langdata.h"
#include "../../lang/it/src/it.h"

static clarus_langdata L;

static void pron_is(const char *word, const char *want)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = it_word_pron((const uint8_t *)word, strlen(word), 0, &b);

    CHECK_EQ(rc, 0);
    CHECK(b.p != NULL && strcmp((const char *)b.p, want) == 0);
    if (b.p == NULL || strcmp((const char *)b.p, want) != 0)
        fprintf(stderr, "  %s: got %s, want %s\n", word, b.p != NULL ? (const char *)b.p : "(nothing)", want);
    clarus_buf_free(&b);
}

static void number_is(uint64_t v, const char *want)
{
    clarus_buf b = CLARUS_BUF_INIT;

    CHECK_EQ(it_number_text(&L, v, &b), 0);
    CHECK(b.p != NULL && strcmp((const char *)b.p, want) == 0);
    clarus_buf_free(&b);
}

static void ordinal_is(uint64_t v, bool fem, const char *want)
{
    clarus_buf b = CLARUS_BUF_INIT;

    CHECK_EQ(it_ordinal_text(&L, v, fem, &b), 0);
    CHECK(b.p != NULL && strcmp((const char *)b.p, want) == 0);
    clarus_buf_free(&b);
}

static bool spelled(const char *word, bool upper)
{
    return it_spelled_token(&L, (const uint8_t *)word, strlen(word), upper);
}

int main(void)
{
    const clarus_lang *lang = NULL;

    for (int i = 0; i < clarus_lang_count(); i++)
        if (strcmp(clarus_lang_at(i)->tag, "itit") == 0)
            lang = clarus_lang_at(i);
    if (lang == NULL) {
        printf("no Italian in this build\n");
        return 77;
    }
    CHECK_EQ(clarus_langdata_open(&L, lang->pack, *lang->pack_size, NULL, NULL), 0);

    /* the letters (serianni-1989, canepari-1999): c and g before e and i, the digraphs, the written accent */
    pron_is("chi", ".1ki");
    pron_is("quando", ".1kwan.0do");
    pron_is("palla", ".1pal.0la");
    pron_is("bont\xE0", ".0bon.1ta");
    pron_is("gil\xE8", ".0Ji.1lE");
    pron_is("gnu", ".1Nu");
    /* a y after a consonant at the end of a word is the vowel i (tools/it-text/conventions.txt FINAL_Y) */
    pron_is("lucy", ".1lu.0ki");
    pron_is("hey", ".1ey");

    /* A more specific spelling can override the next letter or the tail length. */
    pron_is("mente", ".1men.0te");
    pron_is("m'ente", ".1mEn.0te"); /* elided m is outside the spelling context */
    pron_is("dente", ".1dEn.0te");
    pron_is("metro", ".1mE.0tro");
    pron_is("ricchezza", ".0rik.1keT.0Ta");
    pron_is("forte", ".1fcr.0te");
    pron_is("borsa", ".1bor.0sa");
    pron_is("oro", ".1o.0ro");
    pron_is("dote", ".1dc.0te");
    /* Lexical and written choices take precedence over spelling context. */
    pron_is("treno", ".1trE.0no");
    pron_is("m\xE8nte", ".1mEn.0te");
    pron_is("eliminano", ".0e.1li.0mi.0na.0no");
    pron_is("pazzo", ".1paT.0To");
    pron_is("razzare", ".0raD.1Da.0re");
    /* A function word keeps closed e here, except after i. */
    CHECK_EQ(it_mid_quality((const uint8_t *)"esta", 4, 'f', 2, 2, false), 'E');
    CHECK_EQ(it_mid_quality((const uint8_t *)"esta", 4, 'f', 2, 2, true), 'e');
    CHECK_EQ(it_mid_quality((const uint8_t *)"esta", 4, 'i', 2, 2, true), 'E');

    /* the words of the numbers (the CLDR spell-out rules) and the ordinals (the same set of rules) */
    number_is(0, "zero");
    number_is(21, "ventuno");
    number_is(38, "trentotto");
    number_is(100, "cento");
    number_is(1000, "mille");
    ordinal_is(1, false, "primo");
    ordinal_is(3, true, "terza");
    ordinal_is(21, false, "ventunesimo");

    /* which tokens of letters are said letter by letter (lang/it/src/spell.c) */
    CHECK(spelled("trs", false));                     /* no vowel */
    CHECK(spelled("q", false));
    CHECK(!spelled("ciao", false));
    CHECK(!spelled("a", false));
    CHECK(spelled("pa", true));                       /* two capitals that are no word of the closed classes */
    CHECK(!spelled("se", true));                      /* ... but a conjunction is a word */
    CHECK(!spelled("rumo", true));                    /* capitals that Italian can say */
    CHECK(spelled("tdur", true));                     /* ... and those it cannot: td cannot open a syllable */
    CHECK(spelled("obn", true));
    CHECK(spelled("gfo", true));
    CHECK(it_pronounceable((const uint8_t *)"astor", 5));
    CHECK(!it_pronounceable((const uint8_t *)"ffo", 3));

    /* the names of the letters */
    {
        clarus_buf b = CLARUS_BUF_INIT;

        CHECK_EQ(it_letter_name(&L, 'B', &b), 1);
        CHECK(b.p != NULL && strcmp((const char *)b.p, "bi") == 0);
        clarus_buf_free(&b);
        CHECK_EQ(it_letter_name(&L, '!', &b), 0);
        clarus_buf_free(&b);
    }
    /* a letter with no plain form of its own is read as the nearest */
    CHECK_EQ(it_base_letter(0xDF), 's');
    CHECK_EQ(it_base_letter(0xC0), 'a');
    CHECK_EQ(it_base_letter('!'), 0);

    return clarus_test_end();
}
