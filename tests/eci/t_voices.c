/*
 * Voice slots and voice parameters: read-only presets (1..8) vs. writable custom voices (9..16),
 * preset names, new-instance defaults, copying, parameter ranges, real-world units, 30-byte name
 * truncation, unimplemented voice registration stub behavior, language switch preservation, and
 * voice parameter completeness (explicitly setting all 8 parameters matches copying a preset).
 */
#include <stdbool.h>
#include "api.h"

static const char *const preset_name[8] = {
    "Adult Male 1", "Adult Female 1", "Child 1", "Adult Male 2",
    "Adult Male 3", "Adult Female 2", "Elderly Female 1", "Elderly Male 1"
};

/* Exercise the reader and the generated waveform. Reading the parameter
   back alone cannot detect voice commands lost by a language front end. */
static void check_word_navigation(ECILanguageDialect lang)
{
    const char *phrase = NULL;
    const char *words[2];
    static const int rates[] = { 35, 50, 80, 110 };
    size_t previous = 0;
    rec r;

    switch (lang) {
    case eciMandarinChinese:
        phrase = "\xB1\xA3\xB4\xE6\xCE\xC4\xBC\xFE\xA1\xA3"; /* 保存文件。 */
        words[0] = "\xC4\xE3"; words[1] = "\xCE\xD2"; /* 你, 我 */
        break;
    case eciTaiwaneseMandarin:
        phrase = "\xAB\x4F\xA6\x73\xA4\xE5\xA5\xF3\xA1\x43";
        words[0] = "\xA7\x41"; words[1] = "\xA7\xDA";
        break;
    case eciStandardFrench: words[0] = "vous"; words[1] = "quatre"; break;
    case eciCanadianFrench: words[0] = "vous"; words[1] = "quelques"; break;
    case eciStandardJapanese:
        words[0] = "\x82\xF1"; words[1] = "\x82\xBB\x82\xA4"; /* ん, そう */
        break;
    default: return;
    }
    ECIHand h = eciNewEx(lang);
    CHECK(h != NULL);
    if (h == NULL)
        return;
    rec_init(&r, h, 1024);
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        size_t active = 0;
        rec_clear(&r);
        say(h, words[i]);
        /* Unvoiced consonants alone can clear the silence threshold. */
        for (size_t j = 0; j < r.n; j++)
            if (r.pcm[j] > 1200 || r.pcm[j] < -1200)
                active++;
        CHECK(active > 400);
    }
    for (size_t i = 0; phrase && i < sizeof rates / sizeof rates[0]; i++) {
        rec_clear(&r);
        CHECK(eciSetVoiceParam(h, 0, eciSpeed, rates[i]) >= 0);
        say(h, phrase);
        CHECK(r.n > 0);
        if (i > 0)
            CHECK(r.n < previous);
        previous = r.n;
    }
    eciDelete(h);
    rec_free(&r);
}

int main(void)
{
    ECIHand h = new_reading_or_skip();
    ECILanguageDialect langs[64];
    int nl = languages(langs, 64);
    char name[64];
    int preset[9][8];

    /* A new instance: voice 0 is preset 1 by name and numbers; 9 to 16 are presets 1 to 8 named
       User-Defined. */
    for (int v = 1; v <= 8; v++) {
        CHECK_EQ(eciGetVoiceName(h, v, name), 1);
        CHECK(strcmp(name, preset_name[v - 1]) == 0);
        for (int k = 0; k < 8; k++) {
            preset[v][k] = eciGetVoiceParam(h, v, (ECIVoiceParam)k);
            CHECK(preset[v][k] >= 0 && preset[v][k] <= (k == 0 ? 1 : k == 6 ? 250 : 100));
            CHECK_EQ(eciGetVoiceParam(h, 8 + v, (ECIVoiceParam)k), preset[v][k]);
        }
        CHECK_EQ(eciGetVoiceName(h, 8 + v, name), 1);
        CHECK(strcmp(name, "User-Defined") == 0);
    }
    CHECK_EQ(eciGetVoiceName(h, 0, name), 1);
    CHECK(strcmp(name, "Adult Male 1") == 0);
    for (int k = 0; k < 8; k++)
        CHECK_EQ(eciGetVoiceParam(h, 0, (ECIVoiceParam)k), preset[1][k]);

    /* Out of range. */
    CHECK_EQ(eciGetVoiceParam(h, 17, eciSpeed), -1);
    CHECK_EQ(eciGetVoiceParam(h, -1, eciSpeed), -1);
    CHECK_EQ(eciGetVoiceParam(h, 0, (ECIVoiceParam)8), -1);
    CHECK_EQ(eciGetVoiceName(h, 17, name), 0);

    /* Copying: from 0..16 to 0 or 9..16; any other destination refused whatever the source. */
    for (int to = -1; to <= 18; to++)
        CHECK_EQ(eciCopyVoice(h, 3, to), to == 0 || (to >= 9 && to <= 16));
    CHECK_EQ(eciCopyVoice(h, 17, 0), 0);
    CHECK_EQ(eciCopyVoice(h, -1, 9), 0);
    CHECK_EQ(eciCopyVoice(h, 0, 0), 1);
    CHECK_EQ(eciGetVoiceName(h, 0, name), 1);
    CHECK(strcmp(name, "Child 1") == 0);                        /* a copy copies the name */
    for (int k = 0; k < 8; k++)
        CHECK_EQ(eciGetVoiceParam(h, 12, (ECIVoiceParam)k), preset[3][k]);

    /* Setting: voice 0 and 9..16 only; the ranges of 11.2; the previous value back. */
    CHECK_EQ(eciCopyVoice(h, 1, 0), 1);
    for (int v = 1; v <= 8; v++)
        CHECK_EQ(eciSetVoiceParam(h, v, eciSpeed, 50), -1);
    CHECK_EQ(eciSetVoiceParam(h, 17, eciSpeed, 50), -1);
    CHECK_EQ(eciSetVoiceParam(h, 0, (ECIVoiceParam)8, 50), -1);
    CHECK_EQ(eciSetVoiceParam(h, 0, eciSpeed, 250), preset[1][6]);
    CHECK_EQ(eciSetVoiceParam(h, 0, eciSpeed, 251), -1);
    CHECK_EQ(eciSetVoiceParam(h, 0, eciSpeed, 101), 250);
    CHECK_EQ(eciSetVoiceParam(h, 0, eciGender, 2), -1);
    CHECK_EQ(eciSetVoiceParam(h, 0, eciGender, 1), preset[1][0]);
    CHECK_EQ(eciSetVoiceParam(h, 0, eciVolume, 101), -1);
    CHECK_EQ(eciSetVoiceParam(h, 9, eciHeadSize, -1), -1);
    CHECK_EQ(eciSetVoiceParam(h, 9, eciHeadSize, 0), preset[3][1]);   /* 9 got preset 3 above */
    CHECK_EQ(eciGetVoiceParam(h, 9, eciHeadSize), 0);

    /* Real-world units (11.4): the forward maps at the printed check values ... */
    {
        static const int speed[][2] = { { 0, 70 }, { 50, 176 }, { 100, 351 }, { 250, 1297 } };
        static const int volume[][2] = { { 0, 1 }, { 1, 655 }, { 99, 64845 }, { 100, 65535 } };
        static const int pitch[][2] = { { 0, 40 }, { 4, 40 }, { 5, 41 }, { 25, 49 }, { 50, 78 },
                                        { 65, 118 }, { 75, 164 }, { 81, 203 }, { 93, 320 },
                                        { 100, 422 } };

        for (size_t i = 0; i < sizeof speed / sizeof speed[0]; i++) {
            CHECK(eciSetParam(h, eciRealWorldUnits, 0) >= 0);
            CHECK(eciSetVoiceParam(h, 10, eciSpeed, speed[i][0]) >= 0);
            CHECK_EQ(eciSetParam(h, eciRealWorldUnits, 1), 0);
            CHECK_EQ(eciGetVoiceParam(h, 10, eciSpeed), speed[i][1]);
        }
        for (size_t i = 0; i < sizeof volume / sizeof volume[0]; i++) {
            CHECK(eciSetParam(h, eciRealWorldUnits, 0) >= 0);
            CHECK(eciSetVoiceParam(h, 10, eciVolume, volume[i][0]) >= 0);
            CHECK_EQ(eciSetParam(h, eciRealWorldUnits, 1), 0);
            CHECK_EQ(eciGetVoiceParam(h, 10, eciVolume), volume[i][1]);
        }
        for (size_t i = 0; i < sizeof pitch / sizeof pitch[0]; i++) {
            CHECK(eciSetParam(h, eciRealWorldUnits, 0) >= 0);
            CHECK(eciSetVoiceParam(h, 10, eciPitchBaseline, pitch[i][0]) >= 0);
            CHECK_EQ(eciSetParam(h, eciRealWorldUnits, 1), 0);
            CHECK_EQ(eciGetVoiceParam(h, 10, eciPitchBaseline), pitch[i][1]);
        }
    }
    /* ... the inverse, with the caller's number kept as given (200 wpm is engine 58, which maps
       forward to 199), and ties going to the largest engine value (40 Hz is 4) ... */
    CHECK_EQ(eciGetParam(h, eciRealWorldUnits), 1);
    CHECK(eciSetVoiceParam(h, 11, eciSpeed, 200) >= 0);
    CHECK_EQ(eciGetVoiceParam(h, 11, eciSpeed), 200);
    CHECK(eciSetVoiceParam(h, 11, eciPitchBaseline, 40) >= 0);
    CHECK_EQ(eciSetParam(h, eciRealWorldUnits, 0), 1);
    CHECK_EQ(eciGetVoiceParam(h, 11, eciSpeed), 58);
    CHECK_EQ(eciGetVoiceParam(h, 11, eciPitchBaseline), 4);
    /* ... and the ranges of that mode, 0 refused for 1, 3, 4 and 5. */
    CHECK_EQ(eciSetParam(h, eciRealWorldUnits, 1), 0);
    CHECK_EQ(eciSetVoiceParam(h, 11, eciPitchBaseline, 39), -1);
    CHECK_EQ(eciSetVoiceParam(h, 11, eciPitchBaseline, 423), -1);
    CHECK_EQ(eciSetVoiceParam(h, 11, eciSpeed, 69), -1);
    CHECK_EQ(eciSetVoiceParam(h, 11, eciSpeed, 1298), -1);
    CHECK_EQ(eciSetVoiceParam(h, 11, eciVolume, 0), -1);
    CHECK_EQ(eciSetVoiceParam(h, 11, eciVolume, 65536), -1);
    CHECK_EQ(eciSetVoiceParam(h, 11, eciHeadSize, 0), -1);
    CHECK_EQ(eciSetVoiceParam(h, 11, eciBreathiness, 0), -1);
    CHECK(eciSetVoiceParam(h, 11, eciSpeed, 1297) == 200);      /* the previous, in this unit */
    CHECK_EQ(eciSetParam(h, eciRealWorldUnits, 0), 1);

    /* Names: at most 30 bytes kept; preset or out-of-range voice index returns 1 unchanged. */
    memset(name, 'x', 40);
    name[40] = 0;
    CHECK_EQ(eciSetVoiceName(h, 13, name), 1);
    memset(name, 0, sizeof name);
    CHECK_EQ(eciGetVoiceName(h, 13, name), 1);
    CHECK_EQ(strlen(name), 30);
    CHECK_EQ(eciSetVoiceName(h, 2, "Renamed"), 1);
    CHECK_EQ(eciSetVoiceName(h, 99, "Renamed"), 1);
    CHECK_EQ(eciGetVoiceName(h, 2, name), 1);
    CHECK(strcmp(name, preset_name[1]) == 0);

    /* Unimplemented voice-registration calls return 1 (failure) safely. */
    {
        ECIVoiceAttrib a = { 1, eciGeneralAmericanEnglish };
        void *data = &a;

        CHECK_EQ(eciRegisterVoice(h, 9, &a, &a), 1);
        CHECK_EQ(eciRegisterVoice(h, 0, NULL, NULL), 1);
        CHECK_EQ(eciUnregisterVoice(h, 9, &a, &data), 1);
        CHECK(data == &a);
    }

    /* A change of language: voices 1..8 follow it, voice 0 and 9..16 do not (10.4). */
    if (nl > 1) {
        int v0[8], v9[8];

        for (int k = 0; k < 8; k++) {
            v0[k] = eciGetVoiceParam(h, 0, (ECIVoiceParam)k);
            v9[k] = eciGetVoiceParam(h, 9, (ECIVoiceParam)k);
        }
        CHECK_EQ(eciSetParam(h, eciLanguageDialect, (int)langs[1]), (int)langs[0]);
        {
            ECIHand g = eciNewEx(langs[1]);
            int differs = 0;

            CHECK(g != NULL);
            for (int v = 1; v <= 8; v++)
                for (int k = 0; k < 8; k++) {
                    int p = eciGetVoiceParam(h, v, (ECIVoiceParam)k);

                    CHECK_EQ(p, eciGetVoiceParam(g, v, (ECIVoiceParam)k));
                    differs |= p != preset[v][k];
                }
            (void)differs;      /* presets may coincide between languages; nothing to require */
            eciDelete(g);
        }
        for (int k = 0; k < 8; k++) {
            CHECK_EQ(eciGetVoiceParam(h, 0, (ECIVoiceParam)k), v0[k]);
            CHECK_EQ(eciGetVoiceParam(h, 9, (ECIVoiceParam)k), v9[k]);
        }
        CHECK_EQ(eciSetParam(h, eciLanguageDialect, (int)langs[0]), (int)langs[1]);
    }
    eciDelete(h);

    /* Eight numbers are the whole of a voice (11.3): preset 3 copied onto voice 0 sounds exactly
       as its eight numbers set one by one. Both on new instances, so both are first utterances. */
    {
        ECIHand a = new_reading_or_skip(), b = new_reading_or_skip();
        rec ra, rb;

        rec_init(&ra, a, 1024);
        rec_init(&rb, b, 1024);
        CHECK_EQ(eciCopyVoice(a, 3, 0), 1);
        for (int k = 0; k < 8; k++)
            CHECK(eciSetVoiceParam(b, 0, (ECIVoiceParam)k, preset[3][k]) >= 0);
        say(a, sentence);
        say(b, sentence);
        CHECK(ra.n > 0);
        CHECK(same_pcm(&ra, &rb));
        eciDelete(a);
        eciDelete(b);
        rec_free(&ra);
        rec_free(&rb);
    }
    for (int i = 0; i < nl; i++)
        check_word_navigation(langs[i]);
    return finish("voices and parameters ok");
}
