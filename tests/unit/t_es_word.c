/*
 * tests/unit/t_es_word.c -- the letters-to-sound rules of Spanish (lang/es/src/word.c), held
 * against what the orthography requires: the values of the letters, the division of syllables,
 * diphthongs and hiatus, stress by the ending and by the written accent, and the two dialects.
 * The words are constructed test shapes chosen to isolate individual rules.
 */
#include "test.h"
#include "../../lang/es/src/es.h"

static void say(es_dialect dia, const char *w, const char *want)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = es_word_pron(dia, (const uint8_t *)w, strlen(w), &b);

    CHECK_EQ(rc, 0);
    if (rc == 0) {
        clarus_buf_putc(&b, 0);
        CHECK_STR((const char *)b.p, want);
    }
    clarus_buf_free(&b);
}

int main(void)
{
    /* stress: the last syllable but one after a vowel, n or s; the last after another letter */
    say(ES_CASTILIAN, "tabulo", ".0ta.1bu.0lo");
    say(ES_CASTILIAN, "tabulan", ".0ta.1bu.0lan");
    say(ES_CASTILIAN, "tabular", ".0ta.0bu.1lar");
    say(ES_CASTILIAN, "tabulaps", ".0ta.0bu.1laps");
    /* a written accent decides */
    say(ES_CASTILIAN, "t\xe1" "bulo", ".1ta.0bu.0lo");
    say(ES_CASTILIAN, "tabul\xe1" "n", ".0ta.0bu.1lan");
    /* diphthongs and hiatus */
    say(ES_CASTILIAN, "baipa", ".1bay.0pa");
    say(ES_CASTILIAN, "taeta", ".0ta.1e.0ta");
    say(ES_CASTILIAN, "ba\xedna", ".0ba.1i.0na");
    say(ES_CASTILIAN, "ahupa", ".0a.1u.0pa");
    /* letters */
    say(ES_CASTILIAN, "quepo", ".1ke.0po");
    say(ES_CASTILIAN, "g\xfc" "epo", ".1gwe.0po");
    say(ES_CASTILIAN, "gepo", ".1je.0po");
    say(ES_CASTILIAN, "chapo", ".1Ca.0po");
    say(ES_CASTILIAN, "carro", ".1ka.0Ro");
    say(ES_CASTILIAN, "arapo", ".0a.1ra.0po");
    /* syllables */
    say(ES_CASTILIAN, "tapra", ".1ta.0pra");
    say(ES_CASTILIAN, "tapta", ".1tap.0ta");
    say(ES_CASTILIAN, "atlo", ".1at.0lo");
    say(ES_CASTILIAN, "contrasto", ".0kon.1tras.0to");
    /* the two dialects */
    say(ES_CASTILIAN, "cepo", ".1Te.0po");
    say(ES_LATAM, "cepo", ".1se.0po");
    say(ES_CASTILIAN, "tayo", ".1ta.0Yo");
    say(ES_LATAM, "tayo", ".1ta.0yo");
    say(ES_CASTILIAN, "yapo", ".1La.0po");
    say(ES_LATAM, "yapo", ".1ya.0po");
    say(ES_CASTILIAN, "tabulaz", ".0ta.0bu.1laT");
    say(ES_LATAM, "tabulaz", ".0ta.0bu.1las");
    {
        clarus_buf b = CLARUS_BUF_INIT;

        CHECK_EQ(es_word_pron(ES_CASTILIAN, (const uint8_t *)"bcd", 3, &b), CLARUS_E_DATA);
        clarus_buf_free(&b);
    }
    return clarus_test_end();
}
