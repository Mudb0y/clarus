/*
 * Instance and default parameters: queries/mutations across parameter IDs -2..40, valid ranges,
 * previous-value return semantics, sample-rate transitions with and without output buffers,
 * speaking-state restrictions, and eciReset restoring from default parameter table.
 */
#include "api.h"

/* Parameters exposed per instance and in the default table, plus initial defaults. */
static int on_instance(int n) { return (n >= 0 && n <= 16 && n != 11) || (n >= 32 && n <= 35); }
static int has_default(int n) { return (n >= 0 && n <= 17) || (n >= 33 && n <= 35); }
static const int start[36] = { [3] = 1, [5] = 1, [10] = 1, [13] = 10, [14] = 2200, [16] = 2200,
                               [33] = 1, [34] = 1, [35] = 0 };

int main(void)
{
    ECIHand h = new_or_skip();
    ECILanguageDialect langs[64];
    int nl = languages(langs, 64);
    rec r;

    /* A new instance: each parameter at its default; 9 the first language; the rest -1. */
    for (int n = -2; n <= 40; n++) {
        int want = !on_instance(n) ? -1 : n == 9 ? (int)langs[0] : start[n];

        CHECK_EQ(eciGetParam(h, (ECIParam)n), want);
        CHECK_EQ(eciSetParam(h, (ECIParam)n, -5), -1);         /* out of every range */
        CHECK_EQ(eciGetParam(h, (ECIParam)n), want);           /* a failed set changes nothing */
    }
    /* Each set returns the previous value; 13 to 16 return 0 (9.2). */
    CHECK_EQ(eciSetParam(h, eciSynthMode, 1), 0);
    CHECK_EQ(eciSetParam(h, eciSynthMode, 0), 1);
    CHECK_EQ(eciSetParam(h, eciSynthMode, 2), -1);
    CHECK_EQ(eciSetParam(h, eciTextMode, 3), 0);
    CHECK_EQ(eciSetParam(h, eciTextMode, 4), -1);
    CHECK_EQ(eciSetParam(h, eciTextMode, 0), 3);
    CHECK_EQ(eciSetParam(h, eciDictionary, 0), 1);             /* inverted: the previous as seen */
    CHECK_EQ(eciSetParam(h, eciDictionary, 1), 0);
    CHECK_EQ(eciSetParam(h, (ECIParam)4, 100), 0);
    CHECK_EQ(eciSetParam(h, (ECIParam)4, 101), -1);
    CHECK_EQ(eciSetParam(h, (ECIParam)6, 77), 0);
    CHECK_EQ(eciSetParam(h, eciNumberMode, 0), 1);
    CHECK_EQ(eciSetParam(h, (ECIParam)11, 1), -1);
    CHECK_EQ(eciSetParam(h, eciAudioFormatA, 2), 0);
    CHECK_EQ(eciGetParam(h, eciAudioFormatA), 2);
    CHECK_EQ(eciSetParam(h, eciAudioFormatA, 1), -1);
    CHECK_EQ(eciSetParam(h, eciAudioFormatB, 219), -1);
    CHECK_EQ(eciSetParam(h, eciAudioFormatB, 220), 0);
    CHECK_EQ(eciSetParam(h, eciAudioFormatC, 0x7fffffff), 0);
    CHECK_EQ(eciSetParam(h, eciAudioFormatD, 5000), 0);
    CHECK_EQ(eciGetParam(h, eciAudioFormatD), 5000);
    CHECK_EQ(eciSetParam(h, (ECIParam)17, 1), -1);
    CHECK_EQ(eciSetParam(h, (ECIParam)18, 1), -1);
    CHECK_EQ(eciSetParam(h, eciWideband, 1), 0);
    CHECK_EQ(eciSetParam(h, eciPauseMode, 2), 1);
    CHECK_EQ(eciSetParam(h, eciPauseMode, 3), -1);
    CHECK_EQ(eciSetParam(h, eciBuiltInDict, 0), 1);
    CHECK_EQ(eciSetParam(h, eciClarity, 1), 0);
    CHECK_EQ(eciSetParam(h, eciClarity, 2), 1);
    CHECK_EQ(eciSetParam(h, eciClarity, 3), -1);
    CHECK_EQ(eciGetParam(h, eciClarity), 2);
    CHECK_EQ(eciSetParam(h, eciRomanizer, 1), 0);
    CHECK_EQ(eciSetParam(h, eciWantPhonemeIndices, 1), 0);
    CHECK_EQ(eciSetParam(h, eciRealWorldUnits, 1), 0);
    CHECK_EQ(eciSetParam(h, eciInputType, 1), 0);

    /* Sample rate acceptance without an output buffer ... */
    {
        static const int ok[] = { 0, 1, 2, 3, 4, 5, 6, 8000, 11025, 11026, 16000, 47999, 48000 };
        static const int bad[] = { -1, 7, 100, 7999, 8001, 9000, 11024, 48001, 1000000 };
        int pass;

        for (pass = 0; pass < 2; pass++) {
            for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
                CHECK_EQ(eciSetParam(h, eciSampleRate, bad[i]), -1);
            for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) {
                int prev = eciGetParam(h, eciSampleRate);

                CHECK_EQ(eciSetParam(h, eciSampleRate, ok[i]), prev);
                CHECK_EQ(eciGetParam(h, eciSampleRate), ok[i]);  /* as set, not normalised */
            }
            /* ... and again with a buffer registered */
            if (pass == 0)
                rec_init(&r, h, 512);
        }
    }
    /* The rate change keeps the buffer; "back to the device" puts the rate back to the default. */
    CHECK_EQ(eciSetParam(h, eciSampleRate, 2), 48000);
    CHECK_EQ(eciSetParam(h, eciInputType, 0), 1);
    say(h, "One two.");
    CHECK(r.n > 0);
    CHECK_EQ(eciSetOutputBuffer(h, 0, NULL), 1);
    CHECK_EQ(eciGetParam(h, eciSampleRate), 1);
    CHECK_EQ(eciSetOutputBuffer(h, 512, r.buf), 1);

    /* The rate cannot change while speaking (uncommitted mode-0 text is speaking: 8.1). */
    CHECK_EQ(eciAddText(h, "Not yet committed"), 1);
    CHECK_EQ(eciSpeaking(h), 1);
    CHECK_EQ(eciSetParam(h, eciSampleRate, 0), -1);
    CHECK_EQ(eciSetParam(h, eciAudioFormatA, 3), 0);           /* and 13 to 16 do not care */
    CHECK_EQ(eciStop(h), 1);
    CHECK_EQ(eciSetParam(h, eciSampleRate, 0), 1);

    /* ---- the default table (9.3) ---- */
    for (int n = -2; n <= 40; n++) {
        if (!has_default(n)) {
            CHECK_EQ(eciGetDefaultParam((ECIParam)n), -1);
            CHECK_EQ(eciSetDefaultParam((ECIParam)n, 0), -1);
        }
    }
    CHECK_EQ(eciGetDefaultParam(eciDictionary), 1);
    CHECK_EQ(eciGetDefaultParam((ECIParam)11), 0);
    CHECK_EQ(eciGetDefaultParam((ECIParam)17), 1);
    CHECK_EQ(eciGetDefaultParam(eciLanguageDialect), (int)langs[0]);
    CHECK_EQ(eciSetDefaultParam((ECIParam)17, 0), -1);         /* read-only parameter */
    CHECK_EQ(eciSetDefaultParam((ECIParam)17, 1), -1);
    CHECK_EQ(eciSetDefaultParam((ECIParam)11, 1), 0);          /* readable and writable here */
    CHECK_EQ(eciSetDefaultParam((ECIParam)11, 0), 1);
    CHECK_EQ(eciSetDefaultParam(eciAudioFormatA, 4), 10);      /* the previous value here */
    CHECK_EQ(eciSetDefaultParam(eciAudioFormatA, 10), 4);
    CHECK_EQ(eciSetDefaultParam(eciSampleRate, 9000), -1);     /* invalid sample rate */
    CHECK_EQ(eciSetDefaultParam(eciSampleRate, 7), -1);
    CHECK_EQ(eciSetDefaultParam(eciLanguageDialect, 0), -1);
    CHECK_EQ(eciSetDefaultParam(eciLanguageDialect, (int)langs[0] | 0x100), -1);  /* invalid flag */
    CHECK_EQ(eciSetDefaultParam(eciLanguageDialect, 0x00010002), -1);
    /* First successful change of the default language returns 0. */
    CHECK_EQ(eciSetDefaultParam(eciLanguageDialect, (int)langs[nl - 1]), 0);
    CHECK_EQ(eciSetDefaultParam(eciLanguageDialect, (int)langs[0]), (int)langs[nl - 1]);

    /* A default changes no instance until it is reset; then every parameter but 4 and 6 comes from
       the table, the language included. */
    CHECK_EQ(eciSetDefaultParam(eciTextMode, 2), 0);
    CHECK_EQ(eciSetDefaultParam((ECIParam)4, 9), 0);
    CHECK_EQ(eciSetDefaultParam(eciSampleRate, 3), 1);
    CHECK_EQ(eciGetParam(h, eciTextMode), 0);
    {
        ECIHand h2 = eciNew();

        CHECK(h2 != NULL);
        CHECK_EQ(eciGetParam(h2, eciTextMode), 2);
        CHECK_EQ(eciGetParam(h2, (ECIParam)4), 0);              /* never taken from the table */
        CHECK_EQ(eciGetParam(h2, eciSampleRate), 3);
        eciDelete(h2);
    }
    CHECK_EQ(eciGetParam(h, (ECIParam)4), 100);
    CHECK_EQ(eciGetParam(h, eciWideband), 1);
    if (nl > 1)
        CHECK_EQ(eciSetDefaultParam(eciLanguageDialect, (int)langs[1]), (int)langs[0]);
    CHECK_EQ(eciReset(h), 1);
    CHECK_EQ(eciGetParam(h, eciTextMode), 2);
    CHECK_EQ(eciGetParam(h, (ECIParam)4), 100);                 /* kept by a reset */
    CHECK_EQ(eciGetParam(h, (ECIParam)6), 77);
    CHECK_EQ(eciGetParam(h, eciWideband), 0);                   /* 32 back to 0 */
    CHECK_EQ(eciGetParam(h, eciPauseMode), 1);
    CHECK_EQ(eciGetParam(h, eciBuiltInDict), 1);
    CHECK_EQ(eciGetParam(h, eciClarity), 0);
    CHECK_EQ(eciGetParam(h, eciSampleRate), 3);
    CHECK_EQ(eciGetParam(h, eciLanguageDialect), (int)langs[nl > 1 ? 1 : 0]);
    /* After a reset the output is nowhere: text is refused until a buffer is registered again. */
    CHECK_EQ(eciAddText(h, "x"), 0);
    CHECK_EQ(eciSynthesize(h), 1);
    poll_idle(h);
    CHECK_EQ(eciSetOutputBuffer(h, 512, r.buf), 1);             /* the callback survived */

    CHECK_EQ(eciSetDefaultParam(eciTextMode, 0), 2);
    eciDelete(h);
    rec_free(&r);
    return finish("parameters and defaults ok");
}
