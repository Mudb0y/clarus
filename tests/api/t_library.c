/*
 * Instance-free public API queries: library version string, available language list, phoneme
 * record layout (`ECIMouthData`), and public symbol declarations in `eci.h`.
 * Black-box test: accesses the library strictly through eci.h.
 */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "eci.h"

static int failures;

/* Callback matching the public ECICallback signature. */
static ECICallbackReturn shipped_callback(ECIHand h, ECIMessage msg, long lparam, void *data)
{
    (void)h; (void)data;
    return (msg == eciIndexReply && lparam == -5L) ? eciDataProcessed : eciDataAbort;
}

#define EXPECT(cond) do { \
        if (!(cond)) { failures++; fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

int main(void)
{
    char version[20];
    unsigned int langs[64];
    int count;

    /* eciVersion writes exactly "7.0.0.0" and a terminator. */
    memset(version, 0x5A, sizeof version);
    eciVersion(version);
    EXPECT(memcmp(version, "7.0.0.0", 8) == 0);
    EXPECT(version[8] == 0x5A);

    /* The table of 4.2. */
    count = 0;
    EXPECT(eciGetAvailableLanguages(NULL, &count) == 0);
    int have = count;
    EXPECT(have >= 1 && have <= 64);

    count = 0;
    langs[0] = 0xDEADBEEFu;
    EXPECT(eciGetAvailableLanguages(langs, &count) == 0);
    EXPECT(count == have);
    EXPECT(langs[0] == 0xDEADBEEFu);            /* nothing written when the count was 0 */

    count = 64;
    EXPECT(eciGetAvailableLanguages(langs, &count) == 0);
    EXPECT(count == have);
    for (int i = 0; i < count; i++)
        EXPECT((langs[i] & 0x0000FF00u) == 0);  /* no code-set bits in the list */

    count = 1;
    langs[1] = 0xDEADBEEFu;
    EXPECT(eciGetAvailableLanguages(langs, &count) == 0);
    EXPECT(count == 1);
    EXPECT(langs[1] == 0xDEADBEEFu);

    count = 3;
    EXPECT(eciGetAvailableLanguages(NULL, &count) == 128);
    EXPECT(count == 3);                         /* untouched */

    count = -1;
    EXPECT(eciGetAvailableLanguages(langs, &count) == 128);

    /* ECIMouthData layout: 22 bytes packed (name[10], language at 10, mouth bytes 14..21). */
    EXPECT(sizeof(ECIMouthData) == 22);
    EXPECT(offsetof(ECIMouthData, phoneme) == 0);
    EXPECT(sizeof(((ECIMouthData *)0)->phoneme) == 10);
    EXPECT(sizeof(((ECIMouthData *)0)->phoneme.sz) == eciPhonemeLength + 1);
    EXPECT(sizeof(((ECIMouthData *)0)->phoneme.wsz) == 2 * (eciPhonemeLength + 1));
    EXPECT(offsetof(ECIMouthData, eciLanguageDialect) == 10);
    EXPECT(offsetof(ECIMouthData, mouthHeight) == 14);
    EXPECT(offsetof(ECIMouthData, mouthWidth) == 15);
    EXPECT(offsetof(ECIMouthData, mouthUpturn) == 16);
    EXPECT(offsetof(ECIMouthData, jawOpen) == 17);
    EXPECT(offsetof(ECIMouthData, teethUpperVisible) == 18);
    EXPECT(offsetof(ECIMouthData, teethLowerVisible) == 19);
    EXPECT(offsetof(ECIMouthData, tonguePosn) == 20);
    EXPECT(offsetof(ECIMouthData, lipTension) == 21);
    EXPECT(sizeof(int) == 4);
    EXPECT(sizeof(ECIint32) == 4);
    EXPECT(sizeof(ECIHand) == sizeof(void *));

    /* Public typedef/enum names declared in eci.h (including both `T` and `enum T`). */
    {
        ECIParam p = eciSynthMode;
        enum ECIParam p2 = eciNumParams;
        ECIVoiceParam vp = eciNumVoiceParams;
        ECIMessage m = eciReserved01;
        ECICallbackReturn r = eciDataProcessed;
        ECIDictVolume dv = eciMainDictExt;
        ECIDictError de = DictInvalidVolume;
        ECIVoiceError ve = VoiceInvalidFileFormatError;
        ECIFilterError fe = FilterSystemError;
        ECIPartOfSpeech pos = eciMingCi;
        ECILanguageDialect ld = eciStandardJapaneseUCS;
        ECIFilterAttrib fa;
        ECIFilterAttribute fa2;
        ECIVoiceAttrib va;
        ECICallback cb = shipped_callback;
        ECIInputText text = "x";
        Boolean b = ECITrue;

        EXPECT(p == 0 && p2 == 17 && vp == 8 && m == 7 && r == 1 && dv == 3);
        EXPECT(de == 7 && de == eciDictInvalidVolume && DictNoError == eciDictNoError);
        EXPECT(ve == 3 && fe == 6 && pos == 4);
        EXPECT(ld == 0x00080800 && eciStandardThai == 0x00110000 && eciStandardPolish == 0x00110000);
        EXPECT(eciWantWordIndex == 12 && eciRomanizer == 12);
        EXPECT(eciNumDeviceBlocks == 13 && eciAudioFormatA == 13);
        EXPECT(eciSizePrerollDeviceBlocks == 16 && eciAudioFormatD == 16);
        EXPECT(eciWideband == 32 && eciPauseMode == 33 && eciBuiltInDict == 34 && eciClarity == 35);
        EXPECT(ECI_PRESET_VOICES == 8 && ECI_USER_DEFINED_VOICES == 8 && ECI_VOICE_NAME_LENGTH == 30);
        EXPECT(ECI_NOERROR == 0 && ECI_SYNTHESIZING == 0x2000 && ECI_REENTRANTCALL == 0x800);
        EXPECT(sizeof fa == 84 && sizeof fa2 == sizeof fa && offsetof(ECIFilterAttrib, language) == 80);
        EXPECT(sizeof va.eciSampleRate == 4 && sizeof va.languageID == 4);
        EXPECT(cb(NULL_ECI_HAND, eciIndexReply, -5L, NULL) == eciDataProcessed);
        EXPECT(text != NULL && b == 1 && ECIFalse == 0);
        EXPECT(NULL_DICT_HAND == 0 && NULL_FILTER_HAND == 0);
    }

    if (failures != 0) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    printf("version 7.0.0.0, %d language(s)\n", have);
    return 0;
}
