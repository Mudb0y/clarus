/*
 * tests/unit/t_enpros_wclass.c -- the word class the English front end gives every word
 * (lang/en/src/phrase.c en_word_class; utt/utt.h clarus_word.wclass), held to its rule, with US
 * English's own pack.
 *
 * The rule: a verb form from the verb table (table/verbs, lang/en/verbs.rules,
 * from Open English WordNet) is a verb when syntax places it where a verb stands or the table
 * gives it no noun reading; a closed-class word that is not a verb is a function word; any other
 * word is a content word; a pack with no verb table classifies every word as unknown. Two verb
 * forms are drawn directly from the table rows, alongside a non-English test string.
 */
#include <stdlib.h>

#include "test.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "../../lang/en/src/phrase.h"

static uint8_t cls_of(const clarus_langdata *d, const uint8_t *s, size_t n, int cls)
{
    en_pw w;

    memset(&w, 0, sizeof w);
    w.s = s;
    w.n = (uint32_t)n;
    w.cls = (uint8_t)cls;
    return en_word_class(d, &w);
}

int main(int argc, char **argv)
{
    const clarus_lang *lg = NULL;
    const clarus_pk_dirent *e;
    const clarus_pk_table *t;
    const uint8_t *verb = NULL, *noun = NULL, *f;
    size_t nverb = 0, nnoun = 0, len;
    static const uint8_t none[] = "qzxqj";
    clarus_langdata d;

    (void)argc;
    (void)argv;
    for (int c = 0; c < EN_C_TABLE_N; c++) {
        const char *name = en_class_name[c];
        CHECK(memchr(name, 0, sizeof en_class_name[c]) != NULL);
        CHECK_EQ(en_class_of_name((const uint8_t *)name, strlen(name)), c);
    }
    for (int i = 0; i < clarus_lang_count(); i++)
        if (strcmp(clarus_lang_at(i)->tag, "enus") == 0)
            lg = clarus_lang_at(i);
    if (lg == NULL) {
        printf("US English is not in this build: no word class to hold\n");
        return 0;
    }
    CHECK(clarus_langdata_open(&d, lg->pack, *lg->pack_size, NULL, NULL) == 0);
    e = clarus_pack_find(&d.pack, "table/verbs");
    CHECK(e != NULL);
    if (e == NULL)
        return clarus_test_end();
    t = (const clarus_pk_table *)clarus_pack_data(&d.pack, e);
    CHECK(t->nrow > 1000);
    for (uint32_t r = 0; r < t->nrow && (verb == NULL || noun == NULL); r++) {
        const uint8_t *k = clarus_pk_table_cell(t, e->size, r, 1, &len);
        size_t kn = 0;
        const uint8_t *w = clarus_pk_table_cell(t, e->size, r, 0, &kn);

        if (k != NULL && len == 4 && memcmp(k, "verb", 4) == 0 && verb == NULL)
            verb = w, nverb = kn;
        else if (k != NULL && len == 9 && memcmp(k, "verb-noun", 9) == 0 && noun == NULL)
            noun = w, nnoun = kn;
    }
    CHECK(verb != NULL && noun != NULL);
    if (verb == NULL || noun == NULL)
        return clarus_test_end();
    f = none;
    CHECK(clarus_pk_table_find(t, e->size, f, sizeof none - 1) < 0);

    /* a verb form with no noun reading is a verb wherever it stands */
    CHECK_EQ(cls_of(&d, verb, nverb, EN_C_CONTENT), CLARUS_WC_VERB);
    CHECK_EQ(cls_of(&d, verb, nverb, EN_C_VERB), CLARUS_WC_VERB);
    /* one that can be a noun is a verb only where the rules put a verb */
    CHECK_EQ(cls_of(&d, noun, nnoun, EN_C_CONTENT), CLARUS_WC_CONTENT);
    CHECK_EQ(cls_of(&d, noun, nnoun, EN_C_VERB), CLARUS_WC_VERB);
    CHECK_EQ(cls_of(&d, noun, nnoun, EN_C_LIGHT), CLARUS_WC_VERB);
    CHECK_EQ(cls_of(&d, noun, nnoun, EN_C_MAIN_DO), CLARUS_WC_VERB);
    CHECK_EQ(cls_of(&d, noun, nnoun, EN_C_MAIN_HAVE), CLARUS_WC_VERB);
    CHECK_EQ(cls_of(&d, noun, nnoun, EN_C_GOING), CLARUS_WC_VERB);
    /* no verb form: where the rules put a verb it is a content word, a closed class a function
       word */
    CHECK_EQ(cls_of(&d, none, sizeof none - 1, EN_C_VERB), CLARUS_WC_CONTENT);
    CHECK_EQ(cls_of(&d, none, sizeof none - 1, EN_C_CONTENT), CLARUS_WC_CONTENT);
    CHECK_EQ(cls_of(&d, none, sizeof none - 1, EN_C_ART), CLARUS_WC_FUNCTION);
    CHECK_EQ(cls_of(&d, none, sizeof none - 1, EN_C_PREP), CLARUS_WC_FUNCTION);
    CHECK_EQ(cls_of(&d, none, sizeof none - 1, EN_C_NEG), CLARUS_WC_FUNCTION);
    /* a closed-class word that is a verb form but not placed as a verb stays a function word */
    CHECK_EQ(cls_of(&d, noun, nnoun, EN_C_PREP), CLARUS_WC_FUNCTION);
    /* no verb table: nothing known */
    CHECK_EQ(cls_of(NULL, verb, nverb, EN_C_CONTENT), CLARUS_WC_NONE);
    return clarus_test_end();
}
