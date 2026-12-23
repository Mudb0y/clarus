/*
 * tests/unit/t_fi_word.c -- the word reader of Finnish (lang/fi/src/word.c) held to what the rules of
 * its header say: letter to sound, syllables, the primary stress, and the secondary stress at the seam
 * of a compound whose seams the caller gives (the parts of a number's word). The words are of our
 * own making; every expectation derives from the rule named beside it (Karlsson 2018, Suomi
 * and others 2008).
 */
#include <stdint.h>
#include <string.h>

#include "test.h"
#include "../../lang/fi/src/fi.h"

/* The group of the letters (bytes of the language's alphabet) with the seams given (bit k: a component
   begins at letter k), into out. */
static void group(const char *letters, uint64_t seams, char *out, size_t cap)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = fi_word_group((const uint8_t *)letters, strlen(letters), seams, &b);

    if (rc != 0 || b.len >= cap) {
        snprintf(out, cap, "(error %d)", rc);
    } else {
        memcpy(out, b.p, b.len);
        out[b.len] = 0;
    }
    clarus_buf_free(&b);
}

static void expect(const char *letters, uint64_t seams, const char *want)
{
    char got[160];

    group(letters, seams, got, sizeof got);
    clarus_test_checks++;
    if (strcmp(got, want) != 0) {
        clarus_test_failures++;
        fprintf(stderr, "%s:%d: '%s' read as %s, wanted %s\n", __FILE__, __LINE__, letters, got, want);
    }
}

int main(void)
{
    /* letters: a vowel letter is a vowel, a doubled one a long vowel, n before k the velar nasal and the k kept */
    expect("valopa", 0, ".1va.0lo.0pa");
    expect("kuuma", 0, ".1k'u:'.0ma");
    expect("kenkka", 0, ".1keGk.0ka");
    /* syllables divide before the last consonant of a cluster, and a closing vowel makes a diphthong */
    expect("kalsi", 0, ".1kal.0si");
    expect("kauno", 0, ".1kaU.0no");
    /* the secondary stress begins the syllable at a seam, and no sound runs across it: without the seam
       the last vowel of the first part and the first of the second make a diphthong */
    expect("kissayoko", 0, ".1kis.0saY.0o.0ko");
    expect("kissayoko", (uint64_t)1 << 5, ".1kis.0sa.2y.0o.0ko");
    /* a seam between two consonants keeps the first with its syllable */
    expect("lumikansi", (uint64_t)1 << 4, ".1lu.0mi.2kan.0si");
    /* the syllables of a word, as the rule for the third syllable counts them, with and without a seam */
    CHECK_EQ(fi_nsyl((const uint8_t *)"kissayoko", 9, 0), 4);
    CHECK_EQ(fi_nsyl((const uint8_t *)"kissayoko", 9, (uint64_t)1 << 5), 5);
    CHECK_EQ(fi_nsyl((const uint8_t *)"pk", 2, 0), 0);
    /* an ending of a case, as one writes it after a colon */
    CHECK(fi_case_ending(NULL, (const uint8_t *)"ssa", 3));
    CHECK(fi_case_ending(NULL, (const uint8_t *)"ss\xE4", 3));
    CHECK(fi_case_ending(NULL, (const uint8_t *)"STA", 3));
    CHECK(fi_case_ending(NULL, (const uint8_t *)"n", 1));
    CHECK(fi_case_ending(NULL, (const uint8_t *)"\xF6\xF6n", 3));
    CHECK(fi_case_ending(NULL, (const uint8_t *)"h\xE4n", 3));
    CHECK(fi_case_ending(NULL, (const uint8_t *)"tta", 3));
    CHECK(fi_case_ending(NULL, (const uint8_t *)"i\xE4", 2));
    CHECK(!fi_case_ending(NULL, (const uint8_t *)"aen", 3));
    CHECK(!fi_case_ending(NULL, (const uint8_t *)"h\0n", 3));
    CHECK(!fi_case_ending(NULL, (const uint8_t *)"ossa", 4));
    CHECK(!fi_case_ending(NULL, (const uint8_t *)"la", 2));
    CHECK(!fi_case_ending(NULL, (const uint8_t *)"xyz", 3));
    return clarus_test_end();
}
