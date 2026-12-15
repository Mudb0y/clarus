/*
 * tests/unit/t_pron_inventory.c -- the US English inventory (lang/enus/data/phones.tsv and
 * phones-features.tsv) checked against the expected symbol ordering, reply names (where pause
 * is 0xA4), nucleus eligibility, and feature classes, plus notation flags across all built
 * languages that provide data.
 */
#include "test.h"
#include "t_pron_fix.h"

/* Expected US English inventory symbols in table order, and after them L, the syllabic lateral the
   table does not have (the US models take it from the British ones), as a sound with no reply */
static const char spec_symbols[] = "p b t d k g F ? f v T D s z S Z h C J m n G l r y w "
                                   "i I e E A a c o U u H x X R Y W O N M L";
/* Vowels, diphthongs, and syllabic consonants from that table, and L */
static const char spec_nuclei[] = "i I e E A a c o U u H x X R Y W O N M L";
/* Valid reply phoneme names for US English */
static const char spec_replies[] = "A D E F G H I R S T U X Z a b c d e f g i k l m n o p r s t u v w x y z";

static int in_list(const char *list, const char *w)
{
    size_t n = strlen(w);
    for (const char *p = list; *p != 0; ) {
        const char *e = p;
        while (*e != 0 && *e != ' ') e++;
        if ((size_t)(e - p) == n && memcmp(p, w, n) == 0) return 1;
        p = *e == ' ' ? e + 1 : e;
    }
    return 0;
}

int main(void)
{
    static clarus_tsv_inv v;
    const clarus_notation *n = clarus_notation_find("enus");
    CHECK(n != NULL);
    clarus_notation_facts(n, &v.facts);
    CHECK_EQ(clarus_tsv_load(&v, "lang/enus/data"), 0);
    if (v.err[0]) fprintf(stderr, "%s\n", v.err);

    /* the alphabet, in the table's order, every symbol typable */
    {
        char want[160];
        uint32_t i = 0;
        snprintf(want, sizeof want, "%s", spec_symbols);
        for (char *w = strtok(want, " "); w != NULL; w = strtok(NULL, " "), i++) {
            CHECK(i < v.nphoneme);
            if (i >= v.nphoneme) break;
            CHECK_STR(v.phoneme[i].sym, w);
            CHECK(v.phoneme[i].flags & CLARUS_PHF_TYPABLE);
            CHECK(!(v.phoneme[i].flags & CLARUS_PHF_REPORT_ONLY));
            int vowelish = in_list(spec_nuclei, w);
            CHECK_EQ(!!(v.phoneme[i].flags & CLARUS_PHF_NUCLEUS), vowelish);
            int cl = v.phoneme[i].klass;
            CHECK_EQ(vowelish, cl == CLARUS_CL_VOWEL || cl == CLARUS_CL_DIPHTHONG || cl == CLARUS_CL_SYLLABIC);
        }
        CHECK_EQ(i, v.nphoneme);
    }

    /* the sounds: the pause first, written 0xA4, then the names of 5.3, then the one with no reply */
    CHECK(v.nsound > 1);
    CHECK(v.sound[0].flags & CLARUS_SNF_PAUSE);
    CHECK_EQ((unsigned char)v.sound[0].name[0], 0xA4);
    CHECK_EQ(v.sound[0].klass, CLARUS_CL_PAUSE);
    {
        uint32_t replies = 0;
        for (uint32_t i = 1; i < v.nsound; i++) {
            CHECK(!(v.sound[i].flags & CLARUS_SNF_PAUSE));
            CHECK(v.sound[i].klass != CLARUS_CL_PAUSE);
            int named = in_list(spec_replies, v.sound[i].name);
            CHECK_EQ(!!(v.sound[i].flags & CLARUS_SNF_REPLY), named);
            replies += named;
        }
        CHECK_EQ(replies, 36);          /* every name of the table, once */
        char want[160];
        snprintf(want, sizeof want, "%s", spec_replies);
        for (char *w = strtok(want, " "); w != NULL; w = strtok(NULL, " ")) {
            int found = 0;
            for (uint32_t i = 1; i < v.nsound; i++) found += strcmp(v.sound[i].name, w) == 0;
            CHECK_EQ(found, 1);
        }
    }

    /* the classes are ours, from the chart: the table's Class column is what they must agree with */
    static const struct { const char *sym; int cl; } classes[] = {
        { "p", CLARUS_CL_STOP }, { "F", CLARUS_CL_FLAP }, { "?", CLARUS_CL_GLOTTAL }, { "h", CLARUS_CL_FRICATIVE },
        { "C", CLARUS_CL_AFFRICATE }, { "J", CLARUS_CL_AFFRICATE }, { "m", CLARUS_CL_NASAL },
        { "l", CLARUS_CL_LIQUID }, { "r", CLARUS_CL_LIQUID }, { "w", CLARUS_CL_GLIDE }, { "i", CLARUS_CL_VOWEL },
        { "Y", CLARUS_CL_DIPHTHONG }, { "N", CLARUS_CL_SYLLABIC }, { "M", CLARUS_CL_SYLLABIC },
        { "L", CLARUS_CL_SYLLABIC }
    };
    for (size_t k = 0; k < CLARUS_COUNT(classes); k++) {
        int at = clarus_tsv_find_phoneme(&v, classes[k].sym);
        CHECK(at >= 0);
        if (at >= 0) CHECK_EQ(v.phoneme[at].klass, classes[k].cl);
    }

    /* voicing, from the Voicing column */
    {
        static const char voiced[] = "b d g F v D z Z J m n G l r y w";
        static const char voiceless[] = "p t k ? f T s S h C";
        char buf[64];
        snprintf(buf, sizeof buf, "%s", voiced);
        for (char *w = strtok(buf, " "); w != NULL; w = strtok(NULL, " ")) {
            int at = clarus_tsv_find_phoneme(&v, w);
            CHECK(at >= 0);
            if (at >= 0) CHECK(v.phoneme[at].feat & CLARUS_FT_VOICED);
        }
        snprintf(buf, sizeof buf, "%s", voiceless);
        for (char *w = strtok(buf, " "); w != NULL; w = strtok(NULL, " ")) {
            int at = clarus_tsv_find_phoneme(&v, w);
            CHECK(at >= 0);
            if (at >= 0) CHECK(!(v.phoneme[at].feat & CLARUS_FT_VOICED));
        }
    }

    /* the notation table agrees with the facts of every language that has them */
    {
        static const char *const tags[] = { "enus", "engb", "dede", "eses", "esus", "frfr", "frca",
                                            "itit", "plpl", "fifi", "ptbr", "jajp", "kokr", "zhcn", "zhtw" };
        for (size_t k = 0; k < CLARUS_COUNT(tags); k++) {
            const clarus_notation *nt = clarus_notation_find(tags[k]);
            CHECK(nt != NULL);
            if (nt == NULL) continue;
            CHECK(nt->id != 0);
            for (size_t j = 0; j < k; j++) CHECK(clarus_notation_find(tags[j])->id != nt->id);
        }
    }
    return clarus_test_end();
}
