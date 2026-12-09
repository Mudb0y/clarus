/*
 * Public header ABI/API compatibility test against `include/eci.h`: verifies all exported macros,
 * enums (both typedef and tag forms), struct layouts/offsets, 56 typed function pointers, callback
 * typing, dictionary walk macros, and null-handle return values with strict compiler warnings.
 * Black-box test: includes standard C headers and `eci.h` only.
 */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "eci.h"

/* ---- public constants and structure layouts -------------------------------------------------- */

_Static_assert(ECITrue == 1 && ECIFalse == 0, "ECITrue, ECIFalse");
_Static_assert(sizeof(Boolean) == sizeof(int), "Boolean is int");
_Static_assert(sizeof(ECIint32) == 4, "ECIint32 is 32 bits on every platform");
_Static_assert(sizeof(ECIsystemChar) == 1, "ECIsystemChar is char");
_Static_assert(ECI_PRESET_VOICES == 8 && ECI_USER_DEFINED_VOICES == 8 && ECI_VOICE_NAME_LENGTH == 30,
               "voice counts");
_Static_assert(eciPhonemeLength == 4, "eciPhonemeLength");
_Static_assert(ECI_NOERROR == 0 && ECI_SYSTEMERROR == 0x1 && ECI_MEMORYERROR == 0x2
               && ECI_MODULELOADERROR == 0x4 && ECI_DELTAERROR == 0x8 && ECI_SYNTHERROR == 0x10
               && ECI_DEVICEERROR == 0x20 && ECI_DICTERROR == 0x40 && ECI_PARAMETERERROR == 0x80
               && ECI_SYNTHESIZINGERROR == 0x100 && ECI_DEVICEBUSY == 0x200
               && ECI_SYNTHESISPAUSED == 0x400 && ECI_REENTRANTCALL == 0x800
               && ECI_ROMANIZERERROR == 0x1000 && ECI_SYNTHESIZING == 0x2000, "status bits");

_Static_assert(eciSynthMode == 0 && eciInputType == 1 && eciTextMode == 2 && eciDictionary == 3
               && eciSampleRate == 5 && eciWantPhonemeIndices == 7 && eciRealWorldUnits == 8
               && eciLanguageDialect == 9 && eciNumberMode == 10 && eciWantWordIndex == 12
               && eciNumDeviceBlocks == 13 && eciSizeDeviceBlocks == 14
               && eciNumPrerollDeviceBlocks == 15 && eciSizePrerollDeviceBlocks == 16
               && eciNumParams == 17, "ECIParam");
_Static_assert(eciGender == 0 && eciHeadSize == 1 && eciPitchBaseline == 2 && eciPitchFluctuation == 3
               && eciRoughness == 4 && eciBreathiness == 5 && eciSpeed == 6 && eciVolume == 7
               && eciNumVoiceParams == 8, "ECIVoiceParam");
_Static_assert(eciWaveformBuffer == 0 && eciPhonemeBuffer == 1 && eciIndexReply == 2
               && eciPhonemeIndexReply == 3 && eciWordIndexReply == 4 && eciStringIndexReply == 5
               && eciAudioIndexReply == 6 && eciReserved01 == 7, "ECIMessage");
_Static_assert(eciDataNotProcessed == 0 && eciDataProcessed == 1 && eciDataAbort == 2,
               "ECICallbackReturn");
_Static_assert(eciMainDict == 0 && eciRootDict == 1 && eciAbbvDict == 2 && eciMainDictExt == 3,
               "ECIDictVolume");
_Static_assert(DictNoError == 0 && DictFileNotFound == 1 && DictOutOfMemory == 2
               && DictInternalError == 3 && DictNoEntry == 4 && DictErrLookUpKey == 5
               && DictAccessError == 6 && DictInvalidVolume == 7, "ECIDictError");
_Static_assert(VoiceNoError == 0 && VoiceSystemError == 1 && VoiceNotRegisteredError == 2
               && VoiceInvalidFileFormatError == 3, "ECIVoiceError");
_Static_assert(FilterNoError == 0 && FilterFileNotFound == 1 && FilterOutOfMemory == 2
               && FilterInternalError == 3 && FilterAccessError == 4 && FilterNotRegisteredError == 5
               && FilterSystemError == 6, "ECIFilterError");
_Static_assert(eciUndefinedPOS == 0 && eciFutsuuMeishi == 1 && eciKoyuuMeishi == 2
               && eciSahenMeishi == 3 && eciMingCi == 4, "ECIPartOfSpeech");
#if defined(_WIN32) || defined(_Windows)
_Static_assert(eciGeneralDB == 0 && eciAboutDB == 1 && eciVoicesDB == 2 && eciReadingDB == 3
               && eciMainDictionaryDB == 4 && eciRootDictionaryDB == 5 && eciNumDialogBoxes == 6,
               "ECIDialogBox");
#endif

/* ECILanguageDialect: the twenty names of 10.1 but Polish, and the names 1.5 adds. */
_Static_assert(NODEFINEDCODESET == 0 && eciGeneralAmericanEnglish == 0x00010000
               && eciBritishEnglish == 0x00010001 && eciCastilianSpanish == 0x00020000
               && eciMexicanSpanish == 0x00020001 && eciStandardFrench == 0x00030000
               && eciCanadianFrench == 0x00030001 && eciStandardGerman == 0x00040000
               && eciStandardItalian == 0x00050000 && eciBrazilianPortuguese == 0x00070000
               && eciStandardJapanese == 0x00080000 && eciStandardFinnish == 0x00090000,
               "ECILanguageDialect: the languages of the build");
_Static_assert(eciMandarinChinese == 0x00060000 && eciTaiwaneseMandarin == 0x00060001
               && eciStandardKorean == 0x000a0000 && eciStandardCantonese == 0x000b0000
               && eciHongKongCantonese == 0x000b0001 && eciStandardDutch == 0x000c0000
               && eciStandardNorwegian == 0x000d0000 && eciStandardSwedish == 0x000e0000
               && eciStandardDanish == 0x000f0000, "ECILanguageDialect: the other families");
_Static_assert(eciMandarinChineseGB == eciMandarinChinese && eciMandarinChinesePinYin == 0x00060100
               && eciMandarinChineseUCS == 0x00060800
               && eciTaiwaneseMandarinBig5 == eciTaiwaneseMandarin
               && eciTaiwaneseMandarinZhuYin == 0x00060101
               && eciTaiwaneseMandarinPinYin == 0x00060201 && eciTaiwaneseMandarinUCS == 0x00060801
               && eciStandardJapaneseSJIS == eciStandardJapanese
               && eciStandardJapaneseUCS == 0x00080800 && eciStandardKoreanUHC == eciStandardKorean
               && eciStandardKoreanUCS == 0x000a0800
               && eciStandardCantoneseGB == eciStandardCantonese
               && eciStandardCantoneseUCS == 0x000b0800
               && eciHongKongCantoneseBig5 == eciHongKongCantonese
               && eciHongKongCantoneseUCS == 0x000b0801 && eciStandardReserved == 0x00100000
               && eciStandardThai == 0x00110000 && eciStandardThaiTIS == eciStandardThai,
               "ECILanguageDialect: the code-set names");

/* Structure members and packed offsets of ECIMouthData, ECIVoiceAttrib, and ECIFilterAttrib. */
_Static_assert(sizeof(ECIMouthData) == 22, "ECIMouthData is 22 bytes under one-byte packing");
_Static_assert(offsetof(ECIMouthData, phoneme) == 0 && offsetof(ECIMouthData, eciLanguageDialect) == 10
               && offsetof(ECIMouthData, mouthHeight) == 14 && offsetof(ECIMouthData, mouthWidth) == 15
               && offsetof(ECIMouthData, mouthUpturn) == 16 && offsetof(ECIMouthData, jawOpen) == 17
               && offsetof(ECIMouthData, teethUpperVisible) == 18
               && offsetof(ECIMouthData, teethLowerVisible) == 19
               && offsetof(ECIMouthData, tonguePosn) == 20 && offsetof(ECIMouthData, lipTension) == 21,
               "ECIMouthData offsets");
_Static_assert(sizeof(((ECIMouthData *)0)->phoneme.sz) == eciPhonemeLength + 1
               && sizeof(((ECIMouthData *)0)->phoneme.wsz) == 2 * (eciPhonemeLength + 1),
               "the phoneme union");
_Static_assert(offsetof(ECIVoiceAttrib, eciSampleRate) == 0
               && offsetof(ECIVoiceAttrib, languageID) == sizeof(int), "ECIVoiceAttrib");
_Static_assert(offsetof(ECIFilterAttrib, eciFilterName) == 0 && offsetof(ECIFilterAttrib, language) == 80
               && sizeof(((ECIFilterAttrib *)0)->eciFilterName) == 80 && sizeof(ECIFilterAttrib) == 84,
               "ECIFilterAttrib");

/* ---- exact public function pointer prototypes ------------------------------------------------ */

#define HOLD(type, name) type ECIFNDECLARE (*name##_p)
static HOLD(Boolean, reset)(ECIHand) = eciReset;
static HOLD(Boolean, testPhrase)(ECIHand) = eciTestPhrase;
static HOLD(Boolean, speakText)(ECIInputText, Boolean) = eciSpeakText;
static HOLD(Boolean, speakTextEx)(ECIInputText, Boolean, ECILanguageDialect) = eciSpeakTextEx;
static HOLD(Boolean, copyVoice)(ECIHand, int, int) = eciCopyVoice;
static HOLD(Boolean, getVoiceName)(ECIHand, int, void *) = eciGetVoiceName;
static HOLD(Boolean, setVoiceName)(ECIHand, int, const void *) = eciSetVoiceName;
static HOLD(Boolean, addText)(ECIHand, ECIInputText) = eciAddText;
static HOLD(Boolean, insertIndex)(ECIHand, int) = eciInsertIndex;
static HOLD(Boolean, synthesize)(ECIHand) = eciSynthesize;
static HOLD(Boolean, synthesizeFile)(ECIHand, ECIInputText) = eciSynthesizeFile;
static HOLD(Boolean, clearInput)(ECIHand) = eciClearInput;
static HOLD(Boolean, generatePhonemes)(ECIHand, int, void *) = eciGeneratePhonemes;
static HOLD(Boolean, stop)(ECIHand) = eciStop;
static HOLD(Boolean, speaking)(ECIHand) = eciSpeaking;
static HOLD(Boolean, synchronize)(ECIHand) = eciSynchronize;
static HOLD(Boolean, setOutputBuffer)(ECIHand, int, short *) = eciSetOutputBuffer;
static HOLD(Boolean, setOutputFilename)(ECIHand, ECIInputText) = eciSetOutputFilename;
static HOLD(Boolean, setOutputDevice)(ECIHand, int) = eciSetOutputDevice;
static HOLD(Boolean, pause)(ECIHand, Boolean) = eciPause;
static HOLD(int, getParam)(ECIHand, ECIParam) = eciGetParam;
static HOLD(int, setParam)(ECIHand, ECIParam, int) = eciSetParam;
static HOLD(int, getDefaultParam)(ECIParam) = eciGetDefaultParam;
static HOLD(int, setDefaultParam)(ECIParam, int) = eciSetDefaultParam;
static HOLD(int, getAvailableLanguages)(ECILanguageDialect *, int *) = eciGetAvailableLanguages;
static HOLD(int, getVoiceParam)(ECIHand, int, ECIVoiceParam) = eciGetVoiceParam;
static HOLD(int, setVoiceParam)(ECIHand, int, ECIVoiceParam, int) = eciSetVoiceParam;
static HOLD(int, getIndex)(ECIHand) = eciGetIndex;
static HOLD(void, version)(char *) = eciVersion;
static HOLD(void, registerCallback)(ECIHand, ECICallback, void *) = eciRegisterCallback;
static HOLD(ECIHand, new)(void) = eciNew;
static HOLD(ECIHand, newEx)(ECILanguageDialect) = eciNewEx;
static HOLD(ECIHand, delete)(ECIHand) = eciDelete;
static HOLD(ECIDictHand, newDict)(ECIHand) = eciNewDict;
static HOLD(ECIDictHand, getDict)(ECIHand) = eciGetDict;
static HOLD(ECIDictHand, deleteDict)(ECIHand, ECIDictHand) = eciDeleteDict;
static HOLD(ECIDictError, setDict)(ECIHand, ECIDictHand) = eciSetDict;
static HOLD(ECIDictError, loadDict)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText) = eciLoadDict;
static HOLD(ECIDictError, saveDict)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText) = eciSaveDict;
static HOLD(ECIDictError, updateDict)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText,
                                      ECIInputText) = eciUpdateDict;
static HOLD(ECIDictError, updateDictA)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText, ECIInputText,
                                       ECIPartOfSpeech) = eciUpdateDictA;
/* The plain walk calls are macros too; a parenthesised name is the function. */
static HOLD(ECIDictError, dictFindFirst)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText *,
                                         ECIInputText *) = (eciDictFindFirst);
static HOLD(ECIDictError, dictFindNext)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText *,
                                        ECIInputText *) = (eciDictFindNext);
static HOLD(ECIDictError, dictFindFirstA)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText *,
                                          ECIInputText *, ECIPartOfSpeech *) = eciDictFindFirstA;
static HOLD(ECIDictError, dictFindNextA)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText *,
                                         ECIInputText *, ECIPartOfSpeech *) = eciDictFindNextA;
static HOLD(ECIDictError, dictLookupA)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText, ECIInputText *,
                                       ECIPartOfSpeech *) = eciDictLookupA;
static HOLD(ECIInputText, dictLookup)(ECIHand, ECIDictHand, ECIDictVolume, ECIInputText) = eciDictLookup;
static HOLD(ECIFilterError, registerFilter)(ECIHand, unsigned int, PGETFILTEROBJECT *, ECIFilterAttrib *,
                                            Boolean) = eciRegisterFilter;
static HOLD(ECIFilterError, unregisterFilter)(ECIHand, unsigned int, ECIFilterAttrib *) = eciUnregisterFilter;
static HOLD(ECIFilterError, activateFilter)(ECIHand, ECIFilterHand) = eciActivateFilter;
static HOLD(ECIFilterError, deactivateFilter)(ECIHand, ECIFilterHand) = eciDeactivateFilter;
static HOLD(ECIFilterError, updateFilter)(ECIHand, ECIFilterHand, ECIInputText, ECIInputText) = eciUpdateFilter;
static HOLD(ECIFilterHand, newFilter)(ECIHand, unsigned int, Boolean) = eciNewFilter;
static HOLD(ECIFilterHand, deleteFilter)(ECIHand, ECIFilterHand) = eciDeleteFilter;
static HOLD(ECIVoiceError, registerVoice)(ECIHand, int, void *, ECIVoiceAttrib *) = eciRegisterVoice;
static HOLD(ECIVoiceError, unregisterVoice)(ECIHand, int, ECIVoiceAttrib *, void **) = eciUnregisterVoice;

/* A callback as the shipped header's type declares one. */
static ECICallbackReturn shipped_callback(ECIHand engine, ECIMessage message, long param, void *data)
{
    (void)engine; (void)message; (void)param; (void)data;
    return eciDataProcessed;
}

/* Text filter factory entry-point callback prototype. */
static Boolean ECIFNDECLARE entry_point(unsigned long interfaceId, void **object)
{
    (void)interfaceId;
    *object = NULL;
    return ECIFalse;
}

static int failures;

#define EXPECT(cond) do { \
        if (!(cond)) { failures++; fprintf(stderr, "failed: %s\n", #cond); } \
    } while (0)

int main(void)
{
    ECIHand h = NULL_ECI_HAND;
    ECIDictHand d = NULL_DICT_HAND;
    ECIFilterHand f = NULL_FILTER_HAND;
    ECICallback cb = shipped_callback;
    PGETFILTEROBJECT entry = entry_point;
    ECIParam p = eciSampleRate;
    enum ECIParam ep = eciLanguageDialect;
    ECIVoiceParam vp = eciSpeed;
    enum ECIVoiceParam evp = eciVolume;
    ECIMessage msg = eciWaveformBuffer;
    ECICallbackReturn ret = eciDataProcessed;
    ECIDictVolume vol = eciMainDict;
    ECIPartOfSpeech pos = eciUndefinedPOS;
    ECIDictError de;
    ECIFilterError fe;
    ECIVoiceError ve;
    ECIMouthData md;
    ECIVoiceAttrib va;
    ECIFilterAttrib fa;
    ECIInputText tr = NULL;
    char *key = NULL, *val = NULL;
    ECIint32 n32 = 0;
    ECIsystemChar sc = 0;
    char buffer[64];

    memset(&md, 0, sizeof md);
    memset(&va, 0, sizeof va);
    memset(&fa, 0, sizeof fa);
    md.phoneme.sz[0] = 'a';
    md.phoneme.wsz[1] = 0;
    md.eciLanguageDialect = eciGeneralAmericanEnglish;
    md.mouthHeight = md.mouthWidth = md.mouthUpturn = md.jawOpen = 1;
    md.teethUpperVisible = md.teethLowerVisible = md.tonguePosn = md.lipTension = 2;
    va.eciSampleRate = 1;
    va.languageID = eciStandardGerman;
    fa.eciFilterName[0] = 0;
    fa.language = n32;
    (void)msg; (void)ret; (void)sc; (void)ep; (void)evp;

    /* Call through the typed function pointers on a null handle to verify ABI linkage. */
    EXPECT(reset_p(h) == ECIFalse);
    EXPECT(testPhrase_p(h) == 0);
    EXPECT(speakText_p("x", ECIFalse) == 0);
    EXPECT(speakTextEx_p("x", ECITrue, eciGeneralAmericanEnglish) == 0);
    EXPECT(copyVoice_p(h, 1, 0) == 0);
    EXPECT(getVoiceName_p(h, 1, buffer) == 0);
    EXPECT(setVoiceName_p(h, 9, "x") == 0);
    EXPECT(addText_p(h, "x") == 0);
    EXPECT(insertIndex_p(h, 1) == 1);
    EXPECT(synthesize_p(h) == 0);
    EXPECT(synthesizeFile_p(h, "x") == 0);
    EXPECT(clearInput_p(h) == 0);
    EXPECT(generatePhonemes_p(h, 64, buffer) == 0);
    EXPECT(stop_p(h) == 0);
    EXPECT(speaking_p(h) == 0);
    EXPECT(synchronize_p(h) == 0);
    EXPECT(setOutputBuffer_p(h, 0, NULL) == 0);
    EXPECT(setOutputFilename_p(h, "x") == 0);
    EXPECT(setOutputDevice_p(h, 0) == 0);
    EXPECT(pause_p(h, ECITrue) == 0);
    EXPECT(getParam_p(h, p) == -1);
    EXPECT(setParam_p(h, p, 1) == -1);
    EXPECT(getDefaultParam_p((ECIParam)32) == -1);
    EXPECT(getDefaultParam_p(eciNumParams) == 1);
    EXPECT(setDefaultParam_p((ECIParam)18, 0) == -1);
    {
        int count = 0;

        EXPECT(getAvailableLanguages_p(NULL, &count) == 0 && count >= 1);
    }
    EXPECT(getVoiceParam_p(h, 0, vp) == -1);
    EXPECT(setVoiceParam_p(h, 0, vp, 50) == -1);
    EXPECT(getIndex_p(h) == 0);
    version_p(buffer);
    EXPECT(strcmp(buffer, "7.0.0.0") == 0);
    registerCallback_p(h, cb, NULL);
    eciRegisterCallback(h, shipped_callback, &md);
    EXPECT(delete_p(h) == NULL_ECI_HAND);
    EXPECT(newDict_p(h) == NULL_DICT_HAND);
    EXPECT(getDict_p(h) == NULL_DICT_HAND);
    EXPECT(deleteDict_p(h, d) == NULL_DICT_HAND);
    de = setDict_p(h, d);                       EXPECT(de == DictAccessError);
    de = loadDict_p(h, d, vol, "/nonexistent"); EXPECT(de == DictAccessError);
    de = saveDict_p(h, d, vol, "/nonexistent"); EXPECT(de == DictAccessError);
    de = updateDict_p(h, d, vol, "k", "t");     EXPECT(de == DictAccessError);
    de = updateDictA_p(h, d, eciMainDictExt, "k", "t", eciFutsuuMeishi);
    EXPECT(de == DictAccessError);
    de = dictFindFirst_p(h, d, vol, &tr, &tr);  EXPECT(de == DictAccessError);
    de = dictFindNext_p(h, d, vol, &tr, &tr);   EXPECT(de == DictAccessError);
    de = dictFindFirstA_p(h, d, vol, &tr, &tr, &pos);
    EXPECT(de == DictAccessError);
    de = dictFindNextA_p(h, d, vol, &tr, &tr, &pos);
    EXPECT(de == DictAccessError);
    de = dictLookupA_p(h, d, vol, "k", &tr, &pos);
    EXPECT(de == DictNoEntry);
    EXPECT(dictLookup_p(h, d, eciRootDict, "k") == NULL);
    /* The walk macros take the addresses of two char pointers. */
    de = eciDictFindFirst(h, d, eciAbbvDict, &key, &val);
    EXPECT(de == DictAccessError);
    de = eciDictFindNext(h, d, eciAbbvDict, &key, &val);
    EXPECT(de == DictAccessError);
    fe = registerFilter_p(h, 0, &entry, &fa, ECITrue);  EXPECT(fe == FilterSystemError);
    fe = unregisterFilter_p(h, 0, &fa);                 EXPECT(fe == FilterSystemError);
    fe = activateFilter_p(h, f);                        EXPECT(fe == FilterSystemError);
    fe = deactivateFilter_p(h, f);                      EXPECT(fe == FilterSystemError);
    fe = updateFilter_p(h, f, "a", "b");                EXPECT(fe == FilterAccessError);
    EXPECT(newFilter_p(h, 0, ECITrue) == NULL_FILTER_HAND);
    EXPECT(deleteFilter_p(h, f) == NULL_FILTER_HAND);
    ve = registerVoice_p(h, 1, NULL, &va);              EXPECT(ve == VoiceSystemError);
    ve = unregisterVoice_p(h, 1, &va, NULL);            EXPECT(ve == VoiceSystemError);

    /* And on an instance, where the build can make one: the shipped callback is registered and a
       buffer accepted, through the typed pointers. */
    h = new_p();
    if (h == NULL_ECI_HAND)
        h = newEx_p(NODEFINEDCODESET);
    if (h != NULL_ECI_HAND) {
        short samples[256];

        registerCallback_p(h, shipped_callback, NULL);
        EXPECT(setOutputBuffer_p(h, 256, samples) == ECITrue);
        EXPECT(getParam_p(h, eciSynthMode) == 0);
        EXPECT(delete_p(h) == NULL_ECI_HAND);
    }

    if (failures != 0) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    puts("a program written against the shipped header compiles and runs");
    return 0;
}
