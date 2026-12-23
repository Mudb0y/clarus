/*
 * tests/unit/t_fr_class.c -- the class the French front end gives every word (lang/fr/src/class.c;
 * utt/utt.h clarus_word.wclass), held to its rules, with France's French own pack.
 *
 * No word is written here. The words tried are taken from the pack's own tables (the first row of a
 * kind in table/kind, the first row of table/lex with a given set of readings), and the words the
 * lexicon cannot hold are strings of no French spelling, checked to be absent. What is held:
 *   - a word of a closed kind gets that kind;
 *   - a word the lexicon does not have is read by its ending (-ment an adverb, -ir a verb,
 *     e-acute a participle, anything else a noun);
 *   - a word with several readings: an infinitive that can be a noun is a verb, a past
 *     participle that can be a noun or adjective is a participle, a noun or adjective that
 *     can be an adverb is an adverb, and a noun or adjective that can be a verb form is a
 *     noun.
 */
#include <stdlib.h>

#include "test.h"
#include "engine/engine.h"
#include "engine/trace.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "utt/utt.h"
#include "../../lang/fr/src/fr.h"

enum { MAXW = 32 };
static uint8_t got[MAXW];
static uint32_t ngot;

static int sink(void *ctx, const clarus_core_event *ev)
{
    (void)ctx;
    (void)ev;
    return 0;
}

static void on_unit(void *ctx, const clarus_langdata *L, const clarus_stretch *s)
{
    (void)ctx;
    (void)L;
    for (uint32_t w = 0; w < s->nword && ngot < MAXW; w++)
        got[ngot++] = s->word[w].wclass;
}

/* The classes of the words of one text, spoken by a new engine of the language. */
static uint32_t classes(const clarus_lang *lg, const char *text)
{
    clarus_core_cfg cfg;
    clarus_core *e = NULL;
    clarus_tap tap;

    memset(&tap, 0, sizeof tap);
    tap.unit = on_unit;
    memset(&cfg, 0, sizeof cfg);
    cfg.language = lg->id;
    cfg.sink = sink;
    cfg.tap = &tap;
    ngot = 0;
    CHECK_EQ(clarus_core_create(&cfg, &e), 0);
    if (e == NULL)
        return 0;
    CHECK_EQ(clarus_core_put_text(e, (const uint8_t *)text, strlen(text), 0), 0);
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    clarus_core_destroy(e);
    return ngot;
}

static const clarus_pk_table *tab(const clarus_langdata *d, const char *name, size_t *size)
{
    const clarus_pk_dirent *e = clarus_pack_find(&d->pack, name);

    if (e == NULL)
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
}

/* The first row of a table whose second cell is `want`, copied zero-terminated into out. */
static bool first_row(const clarus_langdata *d, const char *name, const char *want, char *out, size_t cap)
{
    size_t size = 0, kl = 0, vl = 0;
    const clarus_pk_table *t = tab(d, name, &size);

    for (uint32_t r = 0; t != NULL && r < t->nrow; r++) {
        const uint8_t *k = clarus_pk_table_cell(t, size, r, 0, &kl);
        const uint8_t *v = clarus_pk_table_cell(t, size, r, 1, &vl);

        if (k != NULL && v != NULL && vl == strlen(want) && memcmp(v, want, vl) == 0 && kl + 1 < cap &&
            memchr(k, '\'', kl) == NULL && memchr(k, '-', kl) == NULL) {
            memcpy(out, k, kl);
            out[kl] = 0;
            return true;
        }
    }
    return false;
}

static bool absent(const clarus_langdata *d, const char *w)
{
    size_t size = 0;
    const clarus_pk_table *t = tab(d, "table/lex", &size);

    return t != NULL && clarus_pk_table_find(t, size, w, strlen(w)) < 0;
}

int main(int argc, char **argv)
{
    const clarus_lang *lg = NULL;
    clarus_langdata d;
    char de[32], ni[64], np[64], na[64], nv[64], text[512];
    static const char *const made[] = { "zorvu", "zorvement", "zorvir", "zorv\xE9" };

    (void)argc;
    (void)argv;
    for (int i = 0; i < clarus_lang_count(); i++)
        if (strcmp(clarus_lang_at(i)->tag, "frfr") == 0)
            lg = clarus_lang_at(i);
    if (lg == NULL) {
        printf("France's French is not in this build: no word class to hold\n");
        return 0;
    }
    CHECK(clarus_langdata_open(&d, lg->pack, *lg->pack_size, NULL, NULL) == 0);
    /* A clitic before an apostrophe must have a reading of its own.
       Match the entire spelling, including the final qu. */
    CHECK(fl_is_clitic((const uint8_t *)"l", 1));
    CHECK(fl_is_clitic((const uint8_t *)"qu", 2));
    CHECK(fl_is_clitic((const uint8_t *)"quelqu", 6));
    CHECK(!fl_is_clitic((const uint8_t *)"quelqu", 4));
    CHECK(!fl_is_clitic((const uint8_t *)"quand", 5));
    CHECK(first_row(&d, "table/kind", "de", de, sizeof de));
    CHECK(first_row(&d, "table/lex", "ni", ni, sizeof ni));
    CHECK(first_row(&d, "table/lex", "np", np, sizeof np));
    CHECK(first_row(&d, "table/lex", "na", na, sizeof na));
    CHECK(first_row(&d, "table/lex", "nvw", nv, sizeof nv));
    for (size_t k = 0; k < sizeof made / sizeof made[0]; k++)
        CHECK(absent(&d, made[k]));

    /* a closed kind, then the readings by ending of words the lexicon does not have */
    snprintf(text, sizeof text, "%s %s %s %s %s.", de, made[0], made[1], made[2], made[3]);
    CHECK_EQ(classes(lg, text), 5);
    CHECK_EQ(got[0], FL_WC_DE);
    CHECK_EQ(got[1], FL_WC_NOUN);
    CHECK_EQ(got[2], FL_WC_ADV);
    CHECK_EQ(got[3], FL_WC_VERB);
    CHECK_EQ(got[4], FL_WC_PART);

    /* words with several readings, each after a word of no reading of its own */
    snprintf(text, sizeof text, "%s %s %s %s %s.", made[0], ni, np, na, nv);
    CHECK_EQ(classes(lg, text), 5);
    CHECK_EQ(got[1], FL_WC_VERB);
    CHECK_EQ(got[2], FL_WC_PART);
    CHECK_EQ(got[3], FL_WC_ADV);
    CHECK_EQ(got[4], FL_WC_NOUN);
    /* French permits these ordered groups in addition to strict numerals. */
    CHECK_EQ(fl_roman_value((const uint8_t *)"VV", 2), 10);
    CHECK_EQ(fl_roman_value((const uint8_t *)"IVI", 3), 5);
    CHECK_EQ(fl_roman_value((const uint8_t *)"IIII", 4), 0);
    return clarus_test_end();
}
