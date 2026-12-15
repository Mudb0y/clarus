/*
 * Public dictionary API: creating/assigning dictionary sets per language, one active set per
 * language, tracking language changes, updates and lookup edge cases, iteration/walk, 128/512
 * byte entry limits, file load/save (including final line without LF), refusals while speaking,
 * and verifying main volume translations take effect only when a set for the active language is set.
 */
#include <unistd.h>

#include "api.h"

int main(int argc, char **argv)
{
    ECIHand h = new_reading_or_skip();
    ECILanguageDialect langs[64];
    int nl = languages(langs, 64);
    ECIDictHand d, e;
    ECIInputText k, t;
    ECIPartOfSpeech pos = eciMingCi;
    char path[256], big[700];
    rec r;

    rec_init(&r, h, 1024);
    CHECK(eciGetDict(h) == NULL);
    d = eciNewDict(h);
    CHECK(d != NULL);
    CHECK(eciGetDict(h) == NULL);                       /* made, not in force */
    CHECK_EQ(eciSetDict(h, d), 0);
    CHECK(eciGetDict(h) == d);

    /* update and lookup (14.3) */
    CHECK_EQ(eciUpdateDict(h, d, eciMainDict, "zork", "cheese"), 0);
    CHECK_EQ(eciUpdateDict(h, d, eciMainDict, "", "x"), 6);
    CHECK_EQ(eciUpdateDict(h, d, eciMainDict, "k", ""), 6);
    CHECK_EQ(eciUpdateDict(h, d, (ECIDictVolume)4, "k", "x"), 6);
    CHECK_EQ(eciUpdateDict(h, d, eciMainDictExt, "k", "x"), 7);  /* a volume this language lacks */
    CHECK_EQ(eciUpdateDict(h, d, eciMainDict, "with space, Caps 9", "kept"), 0);
    CHECK(eciDictLookup(h, d, eciMainDict, "zork") != NULL
          && strcmp(eciDictLookup(h, d, eciMainDict, "zork"), "cheese") == 0);
    CHECK(eciDictLookup(h, d, eciMainDict, "Zork") == NULL);     /* exactly, case included */
    CHECK(eciDictLookup(h, d, eciMainDict, "") == NULL);
    CHECK(eciDictLookup(h, d, eciRootDict, "zork") == NULL);
    CHECK(eciDictLookup(h, d, eciMainDictExt, "zork") == NULL);
    CHECK_EQ(eciUpdateDict(h, d, eciMainDict, "zork", "bread"), 0);   /* replaced */
    CHECK(strcmp(eciDictLookup(h, d, eciMainDict, "zork"), "bread") == 0);
    CHECK_EQ(eciUpdateDict(h, d, eciMainDict, "nothing", NULL), 0);   /* delete: 0 either way */
    /* eciDictLookupA's codes */
    t = NULL;
    CHECK_EQ(eciDictLookupA(h, d, eciMainDict, "zork", &t, &pos), 0);
    CHECK(t != NULL && strcmp(t, "bread") == 0);
    CHECK_EQ(pos, eciMingCi);                           /* not written for volumes 0 to 2 */
    CHECK_EQ(eciDictLookupA(h, d, eciMainDict, "absent", &t, &pos), 4);
    t = "not null";
    CHECK_EQ(eciDictLookupA(h, d, eciMainDictExt, "zork", &t, &pos), 7);
    CHECK(t != NULL && strcmp(t, "not null") == 0);
    t = NULL;
    CHECK_EQ(eciDictLookupA(h, d, eciMainDictExt, "zork", &t, &pos), 4);
    t = "x";
    CHECK_EQ(eciDictLookupA(h, d, (ECIDictVolume)9, "zork", &t, &pos), 4);
    CHECK(t == NULL);
    /* limits: a key cut at 128 bytes, a translation at 512 */
    memset(big, 'k', 200);
    big[200] = 0;
    CHECK_EQ(eciUpdateDict(h, d, eciRootDict, big, "long"), 0);
    big[128] = 0;
    CHECK(eciDictLookup(h, d, eciRootDict, big) != NULL);
    memset(big, 't', 600);
    big[600] = 0;
    CHECK_EQ(eciUpdateDict(h, d, eciAbbvDict, "qx", big), 0);
    CHECK_EQ(strlen(eciDictLookup(h, d, eciAbbvDict, "qx")), 512);

    /* the walk: every entry once, then 4; an empty volume 4 at once */
    {
        int n = 0, rc;
        char *ck = NULL, *ct = NULL;

        for (rc = eciDictFindFirst(h, d, eciMainDict, &k, &t); rc == 0;
             rc = eciDictFindNext(h, d, eciMainDict, &k, &t))
            n++;
        CHECK_EQ(rc, 4);
        CHECK_EQ(n, 2);
        e = eciNewDict(h);
        CHECK(e != NULL);
        CHECK_EQ(eciDictFindFirst(h, e, eciMainDict, &ck, &ct), 4);  /* the shipped macro's form */
        CHECK_EQ(eciDictFindFirstA(h, e, eciRootDict, &k, &t, &pos), 4);
        CHECK_EQ(eciDictFindFirst(h, d, (ECIDictVolume)5, &k, &t), 6);
    }

    /* files: saved and loaded back; CR LF and a last line without a line feed (14.5) */
    /* In the build directory's tests/tmp, which every system has (the test's one argument). */
    snprintf(path, sizeof path, "%s/tests/tmp/clarus-t_dicts-%ld.dict", argc > 1 ? argv[1] : ".",
             (long)getpid());
    CHECK_EQ(eciSaveDict(h, d, eciMainDict, path), 0);
    CHECK_EQ(eciLoadDict(h, e, eciMainDict, path), 0);
    CHECK(eciDictLookup(h, e, eciMainDict, "zork") != NULL
          && strcmp(eciDictLookup(h, e, eciMainDict, "zork"), "bread") == 0);
    {
        FILE *f = fopen(path, "wb");

        CHECK(f != NULL);
        if (f != NULL) {
            fputs("  blick \t\t cherry\r\nno tab here\n\nlast\tline", f);
            fclose(f);
        }
    }
    CHECK_EQ(eciLoadDict(h, e, eciRootDict, path), 0);
    CHECK(eciDictLookup(h, e, eciRootDict, "blick") != NULL
          && strcmp(eciDictLookup(h, e, eciRootDict, "blick"), "cherry") == 0);
    CHECK(eciDictLookup(h, e, eciRootDict, "last") != NULL);
    CHECK_EQ(eciSaveDict(h, e, eciMainDictExt, path), 6);      /* 6 here, not 7 */
    CHECK_EQ(eciLoadDict(h, e, eciMainDict, "/nonexistent/clarus/dict"), 6);
    unlink(path);

    /* refused while speaking: making a set and loading one (14.4); updating is accepted */
    CHECK_EQ(eciAddText(h, "Not committed yet"), 1);
    CHECK(eciNewDict(h) == NULL);
    CHECK_EQ(eciLoadDict(h, e, eciMainDict, path), 6);
    CHECK_EQ(eciUpdateDict(h, d, eciMainDict, "during", "speech"), 0);
    CHECK_EQ(eciSetDict(h, d), 0);
    CHECK_EQ(eciStop(h), 1);

    /* an entry in force changes what is said; out of force it does not. Each on a new instance,
       so that all three are first utterances. */
    {
        static const char said[] = "A zork in the text.";
        rec q[3];

        for (int i = 0; i < 3; i++) {
            ECIHand p = new_reading_or_skip();

            rec_init(&q[i], p, 1024);
            if (i > 0) {
                ECIDictHand x = eciNewDict(p);

                CHECK_EQ(eciUpdateDict(p, x, eciMainDict, "zork", "bread and butter"), 0);
                if (i == 2)
                    CHECK_EQ(eciSetDict(p, x), 0);
            }
            say(p, said);
            eciDelete(p);
        }
        CHECK(same_pcm(&q[0], &q[1]));
        CHECK(!same_pcm(&q[0], &q[2]));
        for (int i = 0; i < 3; i++)
            rec_free(&q[i]);
    }

    /* one set a language, and the set follows the language (14.2) */
    if (nl > 1) {
        ECIDictHand g;

        CHECK_EQ(eciSetParam(h, eciLanguageDialect, (int)langs[1]), (int)langs[0]);
        CHECK(eciGetDict(h) == NULL);
        g = eciNewDict(h);
        CHECK(g != NULL);
        CHECK_EQ(eciSetDict(h, g), 0);
        CHECK(eciGetDict(h) == g);
        CHECK_EQ(eciUpdateDict(h, d, eciMainDict, "later", "added"), 0);
        CHECK_EQ(eciSetParam(h, eciLanguageDialect, (int)langs[0]), (int)langs[1]);
        CHECK(eciGetDict(h) == d);
        CHECK(eciDictLookup(h, d, eciMainDict, "later") != NULL);
        CHECK_EQ(eciSetDict(h, e), 0);                  /* a second set for the language replaces */
        CHECK(eciGetDict(h) == e);
        CHECK(eciDeleteDict(h, g) == NULL);
    }
    /* a reset leaves the sets as they were, in force or not */
    CHECK_EQ(eciReset(h), 1);
    CHECK(eciGetDict(h) == (nl > 1 ? e : d));
    CHECK(eciDeleteDict(h, d) == NULL);
    CHECK(eciDeleteDict(h, e) == NULL);
    CHECK(eciGetDict(h) == NULL);
    CHECK(eciDeleteDict(h, (ECIDictHand)&r) == NULL);   /* not a handle: nothing, and no fault */
    CHECK_EQ(eciSetDict(h, (ECIDictHand)&r), 6);
    eciDelete(h);
    rec_free(&r);
    return finish("dictionary API ok");
}
