/*
 * Language discovery and switching: eciGetAvailableLanguages table, eciNewEx validation, default
 * language, switching languages on live instances (preserving parameters and starting fresh in the
 * new language), charset bit encoding, inline language-switch annotations (`l`), and unknown
 * language annotations ignored cleanly.
 */
#include "api.h"

/* `before`, then the language changed by `how`, then `after`, on a new instance of langs[0]. */
static void switched(rec *r, ECILanguageDialect from, ECILanguageDialect to, const char *before,
                     const char *after, int by_annotation)
{
    ECIHand h = eciNewEx(from);
    char text[256];

    CHECK(h != NULL);
    rec_init(r, h, 1024);
    CHECK_EQ(eciSetParam(h, eciInputType, 1), 0);
    if (by_annotation) {
        snprintf(text, sizeof text, "%s `l%u.%u %s", before, (unsigned)to >> 16, (unsigned)to & 0xFF, after);
        CHECK_EQ(eciAddText(h, text), 1);
        CHECK_EQ(eciGetParam(h, eciLanguageDialect), (int)to);   /* the record follows at once */
    } else {
        CHECK_EQ(eciAddText(h, before), 1);
        CHECK_EQ(eciSetParam(h, eciLanguageDialect, (int)to), (int)from);
        CHECK_EQ(eciAddText(h, after), 1);
    }
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    eciDelete(h);
}

int main(void)
{
    ECIHand h = new_or_skip();
    ECILanguageDialect langs[64], few[2];
    int nl, n;
    rec a, b;

    /* ---- eciGetAvailableLanguages (4.2) ---- */
    n = 0;
    CHECK_EQ(eciGetAvailableLanguages(NULL, &n), 0);
    nl = n;
    CHECK(nl >= 1);
    n = 0;
    few[0] = (ECILanguageDialect)0x5A5A;
    CHECK_EQ(eciGetAvailableLanguages(few, &n), 0);
    CHECK_EQ(n, nl);
    CHECK_EQ(few[0], 0x5A5A);                           /* nothing written */
    n = 1;
    CHECK_EQ(eciGetAvailableLanguages(few, &n), 0);
    CHECK_EQ(n, 1);
    n = 64;
    CHECK_EQ(eciGetAvailableLanguages(langs, &n), 0);
    CHECK_EQ(n, nl);
    CHECK_EQ(few[0], langs[0]);
    n = 3;
    CHECK_EQ(eciGetAvailableLanguages(NULL, &n), 128);
    CHECK_EQ(n, 3);
    n = -1;
    CHECK_EQ(eciGetAvailableLanguages(langs, &n), 128);

    /* ---- eciNewEx: exactly a listed value, or 0 for the first (4.1) ---- */
    for (int i = 0; i < nl; i++) {
        ECIHand g = eciNewEx(langs[i]);

        CHECK(g != NULL);
        CHECK_EQ(eciGetParam(g, eciLanguageDialect), (int)langs[i]);
        eciDelete(g);
        CHECK(eciNewEx((ECILanguageDialect)(langs[i] | 0x800)) == NULL);
        CHECK(eciNewEx((ECILanguageDialect)(langs[i] | 0x100)) == NULL);
    }
    CHECK(eciNewEx((ECILanguageDialect)0x00010002) == NULL);
    CHECK(eciNewEx((ECILanguageDialect)0x007F0000) == NULL);
    CHECK_EQ(eciGetParam(h, eciLanguageDialect), (int)langs[0]);

    /* ---- the default language (9.3) ---- */
    if (nl > 1) {
        ECIHand g;

        CHECK_EQ(eciSetDefaultParam(eciLanguageDialect, (int)langs[1]), 0);
        g = eciNew();
        CHECK(g != NULL && eciGetParam(g, eciLanguageDialect) == (int)langs[1]);
        eciDelete(g);
        g = eciNewEx(NODEFINEDCODESET);                 /* 0 is the first, whatever the default */
        CHECK(g != NULL && eciGetParam(g, eciLanguageDialect) == (int)langs[0]);
        eciDelete(g);
        CHECK_EQ(eciSetDefaultParam(eciLanguageDialect, (int)langs[0]), (int)langs[1]);
    }

    /* ---- a change on a live instance (10.4) ---- */
    CHECK_EQ(eciSetParam(h, eciLanguageDialect, 0x00010002), -1);
    CHECK_EQ(eciSetParam(h, eciLanguageDialect, 0), -1);
    CHECK_EQ(eciSetParam(h, eciLanguageDialect, (int)langs[0] | 0x100), -1);   /* no romaniser */
    if (nl > 1) {
        int params[] = { eciTextMode, eciNumberMode, eciDictionary, eciPauseMode, eciAudioFormatB };
        int before[5];

        CHECK(eciSetParam(h, eciTextMode, 2) >= 0);
        CHECK(eciSetParam(h, eciNumberMode, 0) >= 0);
        CHECK(eciSetParam(h, eciAudioFormatB, 999) >= 0);
        for (int i = 0; i < 5; i++)
            before[i] = eciGetParam(h, (ECIParam)params[i]);
        CHECK_EQ(eciSetParam(h, eciLanguageDialect, (int)langs[1]), (int)langs[0]);
        for (int i = 0; i < 5; i++)
            CHECK_EQ(eciGetParam(h, (ECIParam)params[i]), before[i]);
        CHECK_EQ(eciSetParam(h, eciLanguageDialect, (int)langs[0]), (int)langs[1]);

        /* The first utterance in the new language is a new instance's, given the same voice
           numbers: after something spoken in the old one. */
        {
            ECIHand x = eciNewEx(langs[0]), y = eciNewEx(langs[1]);
            int v0[8];

            rec_init(&a, x, 1024);
            rec_init(&b, y, 1024);
            say(x, "Spoken first in the language the instance was made in.");
            for (int k = 0; k < 8; k++)
                v0[k] = eciGetVoiceParam(x, 0, (ECIVoiceParam)k);
            CHECK_EQ(eciSetParam(x, eciLanguageDialect, (int)langs[1]), (int)langs[0]);
            for (int k = 0; k < 8; k++)
                CHECK(eciSetVoiceParam(y, 0, (ECIVoiceParam)k, v0[k]) >= 0);
            rec_clear(&a);
            say(x, sentence);
            say(y, sentence);
            CHECK(a.n > 0);
            CHECK(same_pcm(&a, &b));
            /* and back again: a new instance of the first language's first utterance */
            CHECK_EQ(eciSetParam(x, eciLanguageDialect, (int)langs[0]), (int)langs[1]);
            {
                ECIHand z = eciNewEx(langs[0]);
                rec c;

                rec_init(&c, z, 1024);
                rec_clear(&a);
                say(x, sentence);
                say(z, sentence);
                CHECK(same_pcm(&a, &c));
                eciDelete(z);
                rec_free(&c);
            }
            eciDelete(x);
            eciDelete(y);
            rec_free(&a);
            rec_free(&b);
        }

        /* Language annotation: produces identical samples to splitting text and setting
           eciLanguageDialect. Only families <= 18 are addressable inline; higher fixture tags
           (such as lang/zz, family 0x7FFE) are skipped. */
        if (((uint32_t)langs[1] >> 16) <= 18) {
            switched(&a, langs[0], langs[1], "One two", "drei vier.", 1);
            switched(&b, langs[0], langs[1], "One two", "drei vier.", 0);
            CHECK(a.n > 0);
            CHECK(same_pcm(&a, &b));
            rec_free(&a);
            rec_free(&b);
        }
    }

    /* Unknown language annotations are ignored cleanly without altering language or output. */
    {
        ECIHand x = eciNewEx(langs[0]), y = eciNewEx(langs[0]);

        rec_init(&a, x, 1024);
        rec_init(&b, y, 1024);
        CHECK_EQ(eciSetParam(x, eciInputType, 1), 0);
        CHECK_EQ(eciSetParam(y, eciInputType, 1), 0);
        say(x, "One `l99.0 two.");
        say(y, "One two.");
        CHECK(same_pcm(&a, &b));
        CHECK_EQ(eciGetParam(x, eciLanguageDialect), (int)langs[0]);
        eciDelete(x);
        eciDelete(y);
        rec_free(&a);
        rec_free(&b);
    }
    eciDelete(h);
    return finish("languages and dialect switching ok");
}
