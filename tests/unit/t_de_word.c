/*
 * tests/unit/t_de_word.c -- the letter-to-sound rules of German (lang/de/src/word.c), held to the
 * readings the standard description of German spelling requires (Kohler 1999; Wiese 1996): final
 * devoicing, the ach- and ich-sounds, vowel length before one and two consonants, the diphthongs, the
 * stress of a stem after an unstressed prefix and the secondary stress of a later part of a compound.
 * All test words are synthetic.
 */
#include "test.h"

#include "lang/lang.h"
#include "lang/langdata.h"
#include "../../lang/de/src/de.h"

static const clarus_langdata *L;
static clarus_langdata data;

static void group(const char *w, const char *want)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = de_word_group(L, (const uint8_t *)w, strlen(w), 0, &b);

    CHECK_EQ(rc, 0);
    if (rc == 0 && (b.len != strlen(want) || memcmp(b.p, want, b.len) != 0))
        fprintf(stderr, "%s: got %.*s want %s\n", w, (int)b.len, (const char *)b.p, want);
    CHECK(rc == 0 && b.len == strlen(want) && memcmp(b.p, want, b.len) == 0);
    clarus_buf_free(&b);
}

int main(void)
{
    const clarus_lang *lg = clarus_lang_find(0x00040000u);

    CHECK(lg != NULL);
    if (lg == NULL || clarus_langdata_open(&data, lg->pack, *lg->pack_size, NULL, NULL) != 0)
        return clarus_test_end();
    L = &data;
    group("mund", ".1mUnt");                    /* final devoicing, a short vowel before two consonants */
    group("rad", ".1rat");                      /* devoicing, a long vowel before one */
    group("tage", ".1ta.0g@");                  /* voiced before a vowel, the final e a schwa */
    group("licht", ".1lIXt");                   /* the ich-sound after a front vowel, which is short before ch */
    group("tuch", ".1tux");                     /* the ach-sound after a back vowel */
    group("maus", ".1m'aw's");                  /* a diphthong */
    group("beruf", ".0b@.1ruf");                /* an unstressed prefix: the stress is on the stem */
    group("verglasen", ".0fEr.1gla.0z@n");      /* the stem begins with the cluster gl */
    group("entgehen", ".0Ent.1ge.0@n");         /* ent- is a prefix here, ge belongs to the stem */
    group("gehen", ".1ge.0@n");                 /* stripping the ending leaves no vowel after ge */
    group("ente", ".1En.0t@");                  /* the apparent ent- takes the stress */
    group("hausbau", ".1h'aw's.2b'aw'");        /* a compound: primary on the first part, secondary on the next */
    return clarus_test_end();
}
