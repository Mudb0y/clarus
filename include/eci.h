/*
 * eci.h -- the published ECI-compatible C programming interface.
 *
 * This is the only header a calling program includes. It declares the types, constants, and
 * 72 exported functions of the ECI interface so programs written against standard ECI headers
 * compile and link cleanly.
 *
 * Compatibility aliases are provided where historic ECI header revisions differ in spelling
 * (`ECICALL`/`ECIFNDECLARE`, `ECIFilterAttribute`/`ECIFilterAttrib`, `eciDictNoError`/
 * `DictNoError`, `eciRomanizer`/`eciWantWordIndex`, `eciAudioFormatA`..`D`/`eciNumDeviceBlocks`..,
 * `eciNumDictVolumes`, `eciUnicodeCodeSet`).
 *
 * ABI contracts:
 *   eciNumParams          17 (matches classic ECI headers; eciNumParams and 18 both answer -1).
 *   ECICallback           returns ECICallbackReturn and takes (ECIHand, ECIMessage, long, void *).
 *                         Index parameters are sign-extended and address parameters are zero-
 *                         extended from a low-4-GiB pool so callers declaring `int` read the
 *                         same value.
 *   ECIint32              32-bit signed integer on all platforms (`int` rather than `long` so
 *                         it remains 32-bit on LP64 platforms).
 *   ECIMouthData          1-byte packed (`#pragma pack(push, 1)`), 22 bytes total; the library
 *                         keeps 24 readable bytes at the returned address (last 2 bytes zero).
 *   Filter prototypes     eciDeleteFilter returns ECIFilterHand (always NULL); eciNewFilter takes
 *                         a Boolean as its final argument.
 *
 * tests/api/t_shipped_header.c verifies source compatibility for callers using classic ECI types.
 */
#ifndef ECI_H
#define ECI_H

#ifdef __cplusplus
extern "C" {
#endif

/* Calling convention: __stdcall on 32-bit Windows, every argument 4 bytes wide; the platform's
   default C convention everywhere else. All 72 symbols are exported undecorated on every
   platform. ECIFNDECLARE and ECICALL are equivalent compatibility aliases. */
#ifndef ECIFNDECLARE
#  if defined(_WIN32)
#    define ECIFNDECLARE __stdcall
#  else
#    define ECIFNDECLARE
#  endif
#endif
#define ECICALL ECIFNDECLARE

#if defined(_WIN32)
#  if defined(ECI_BUILDING_LIBRARY)
#    define ECIEXPORT __declspec(dllexport)
#  else
#    define ECIEXPORT __declspec(dllimport)
#  endif
#else
#  if defined(ECI_BUILDING_LIBRARY)
#    define ECIEXPORT __attribute__((visibility("default")))
#  else
#    define ECIEXPORT
#  endif
#endif

/* ---- scalar types, handles and constants ------------------------------------------------------- */

#ifndef __ECI_DEFINE_BOOLEAN
typedef int Boolean;            /* defined unless the program has defined __ECI_DEFINE_BOOLEAN */
#endif
#define ECITrue  1
#define ECIFalse 0

typedef const void *ECIInputText;   /* text, a dictionary key, a translation, a file name */
typedef int         ECIint32;       /* 32 bits on every platform (see the head of this file) */
typedef char        ECIsystemChar;

typedef void *ECIHand;          /* an engine instance; pointer-sized, opaque */
typedef void *ECIDictHand;      /* a dictionary set; pointer-sized, opaque   */
typedef void *ECIFilterHand;    /* a text filter; pointer-sized, opaque      */

#ifndef NULL_ECI_HAND
#  define NULL_ECI_HAND   0
#endif
#define NULL_DICT_HAND    0
#define NULL_FILTER_HAND  0

/* Voice numbers: 0 is the active voice; 1..8 are the language's eight read-only presets;
   9..16 are eight caller-defined voices. A name is at most 30 bytes plus terminator. */
#define ECI_PRESET_VOICES        8
#define ECI_USER_DEFINED_VOICES  8
#define ECI_VOICE_NAME_LENGTH    30

#define eciPhonemeLength 4

/* Status bits defined by the ECI interface (eciProgStatus reports 0 unless CLARUS_ECI_STATUS=1). */
#define ECI_NOERROR            0x00000000
#define ECI_SYSTEMERROR        0x00000001
#define ECI_MEMORYERROR        0x00000002
#define ECI_MODULELOADERROR    0x00000004
#define ECI_DELTAERROR         0x00000008
#define ECI_SYNTHERROR         0x00000010
#define ECI_DEVICEERROR        0x00000020
#define ECI_DICTERROR          0x00000040
#define ECI_PARAMETERERROR     0x00000080
#define ECI_SYNTHESIZINGERROR  0x00000100
#define ECI_DEVICEBUSY         0x00000200
#define ECI_SYNTHESISPAUSED    0x00000400
#define ECI_REENTRANTCALL      0x00000800
#define ECI_ROMANIZERERROR     0x00001000
#define ECI_SYNTHESIZING       0x00002000

/* ---- enumerations ------------------------------------------------------------------------------ */

/* Every enumeration crosses the interface as an int. Each is declared with a tag and a typedef of
   the same name so callers can write either `ECIParam p;` or `enum ECIParam p;`. */

/* Messages the callback receives (its second argument). */
typedef enum ECIMessage {
    eciWaveformBuffer    = 0,   /* param: samples now in the caller's sample buffer            */
    eciPhonemeBuffer     = 1,   /* param: bytes now in the caller's phoneme buffer             */
    eciIndexReply        = 2,   /* param: the number given to eciInsertIndex                   */
    eciPhonemeIndexReply = 3,   /* param: low 32 bits of the address of an ECIMouthData record */
    eciWordIndexReply    = 4,   /* never sent by this engine                                   */
    eciStringIndexReply  = 5,   /* param: low 32 bits of the address of a zero-terminated name */
    eciAudioIndexReply   = 6,   /* param: low 32 bits of the address of a zero-terminated name */
    eciReserved01        = 7    /* reserved; never sent                                        */
} ECIMessage;

/* What the callback answers. Any other value is treated as eciDataProcessed. */
typedef enum ECICallbackReturn {
    eciDataNotProcessed = 0,    /* offer the same message again in about 30 ms */
    eciDataProcessed    = 1,    /* taken; go on                                */
    eciDataAbort        = 2     /* stop, as eciStop                            */
} ECICallbackReturn;

/* The callback. For messages 3, 5 and 6 the third argument is the low 32 bits of an address the
   library keeps below 4 GiB; the caller zero-extends it. An index (message 2) arrives
   sign-extended. On 32-bit Windows ECICALLBACKCONV is __cdecl; the library invokes callbacks
   through a stack-preserving thunk so both __cdecl and __stdcall callbacks work safely. */
#if defined(_WIN32) && !defined(_WIN64)
#  define ECICALLBACKCONV __cdecl
#else
#  define ECICALLBACKCONV
#endif
typedef ECICallbackReturn (ECICALLBACKCONV *ECICallback)(ECIHand engine, ECIMessage message,
                                                         long param, void *data);

/* Engine parameters (eciGetParam, eciSetParam, eciGetDefaultParam, eciSetDefaultParam). */
typedef enum ECIParam {
    eciSynthMode          = 0,  /* 0: input goes to the engine at once; 1: queued until eciSynthesize */
    eciInputType          = 1,  /* 0: plain text; 1: backquote annotations are obeyed                */
    eciTextMode           = 2,  /* 0 normal, 1 spell, 2 spell with punctuation, 3 radio alphabet     */
    eciDictionary         = 3,  /* INVERTED: 0 abbreviation dictionary on, 1 off (the default)       */
    /* 4: unnamed, stored, no effect */
    eciSampleRate         = 5,  /* 0..6 = 8000, 11025, 22050, 16000, 32000, 44100, 48000; or hertz   */
    /* 6: unnamed, stored, no effect */
    eciWantPhonemeIndices = 7,  /* 1: send eciPhonemeIndexReply at each phoneme                      */
    eciRealWorldUnits     = 8,  /* 1: pitch in hertz, speed in words a minute, volume 1..65535       */
    eciLanguageDialect    = 9,  /* an available language value                                        */
    eciNumberMode         = 10, /* 1: a four-digit number that could be a year is read as one        */
    /* 11: phrase prediction; a default only, not readable or writable on an instance */
    eciWantWordIndex      = 12, /* compatibility aliases for parameter 12                    */
    eciRomanizer          = 12,
    eciNumDeviceBlocks           = 13,  /* 13..16 are stored and have no effect; set returns 0 on    */
    eciSizeDeviceBlocks          = 14,  /* success (classic and modern header alias pairs)           */
    eciNumPrerollDeviceBlocks    = 15,
    eciSizePrerollDeviceBlocks   = 16,
    eciAudioFormatA       = 13,
    eciAudioFormatB       = 14,
    eciAudioFormatC       = 15,
    eciAudioFormatD       = 16,
    eciNumParams          = 17, /* parameter count constant                                  */
    eciWideband           = 32, /* 32..35: Clarus / extended ECI parameters                 */
    eciPauseMode          = 33,
    eciBuiltInDict        = 34,
    eciClarity            = 35  /* 0 normal, 1 crisp consonants (no ?N, cross-word flap,    */
                                /*   or /h/-drop), 2 full clarity (no internal flapping)    */
} ECIParam;

/* Voice parameters (eciGetVoiceParam, eciSetVoiceParam), in engine units unless eciRealWorldUnits. */
typedef enum ECIVoiceParam {
    eciGender           = 0,    /* 0 male, 1 female */
    eciHeadSize         = 1,    /* 0..100           */
    eciPitchBaseline    = 2,    /* 0..100           */
    eciPitchFluctuation = 3,    /* 0..100           */
    eciRoughness        = 4,    /* 0..100           */
    eciBreathiness      = 5,    /* 0..100           */
    eciSpeed            = 6,    /* 0..250           */
    eciVolume           = 7,    /* 0..100           */
    eciNumVoiceParams   = 8
} ECIVoiceParam;

/* Languages: (family << 16) | (codeSet << 8) | dialect. eciGetAvailableLanguages is the
   authority on which languages a given build provides. */
typedef enum ECILanguageDialect {
    NODEFINEDCODESET          = 0x00000000,
    eciGeneralAmericanEnglish = 0x00010000,
    eciBritishEnglish         = 0x00010001,
    eciCastilianSpanish       = 0x00020000,
    eciMexicanSpanish         = 0x00020001,
    eciStandardFrench         = 0x00030000,
    eciCanadianFrench         = 0x00030001,
    eciStandardGerman         = 0x00040000,
    eciStandardItalian        = 0x00050000,
    eciMandarinChinese        = 0x00060000,
    eciMandarinChineseGB      = eciMandarinChinese,
    eciMandarinChinesePinYin  = 0x00060100,
    eciMandarinChineseUCS     = 0x00060800,
    eciTaiwaneseMandarin      = 0x00060001,
    eciTaiwaneseMandarinBig5  = eciTaiwaneseMandarin,
    eciTaiwaneseMandarinZhuYin = 0x00060101,
    eciTaiwaneseMandarinPinYin = 0x00060201,
    eciTaiwaneseMandarinUCS   = 0x00060801,
    eciBrazilianPortuguese    = 0x00070000,
    eciStandardJapanese       = 0x00080000,
    eciStandardJapaneseSJIS   = eciStandardJapanese,
    eciStandardJapaneseUCS    = 0x00080800,
    eciStandardFinnish        = 0x00090000,
    eciStandardKorean         = 0x000A0000,
    eciStandardKoreanUHC      = eciStandardKorean,
    eciStandardKoreanUCS      = 0x000A0800,
    eciStandardCantonese      = 0x000B0000,
    eciStandardCantoneseGB    = eciStandardCantonese,
    eciStandardCantoneseUCS   = 0x000B0800,
    eciHongKongCantonese      = 0x000B0001,
    eciHongKongCantoneseBig5  = eciHongKongCantonese,
    eciHongKongCantoneseUCS   = 0x000B0801,
    eciStandardDutch          = 0x000C0000,
    eciStandardNorwegian      = 0x000D0000,
    eciStandardSwedish        = 0x000E0000,
    eciStandardDanish         = 0x000F0000,
    eciStandardReserved       = 0x00100000,
    eciStandardThai           = 0x00110000,
    eciStandardThaiTIS        = eciStandardThai,
    eciStandardPolish         = 0x00110000  /* family 17 is Polish in this engine (some headers
                                               assign 0x00110000 to Thai)                           */
} ECILanguageDialect;

#define eciUnicodeCodeSet 0x00000800    /* code-set value 8 in bits 8..15 */

/* Dictionary volumes and result codes. */
typedef enum ECIDictVolume {
    eciMainDict       = 0,
    eciRootDict       = 1,
    eciAbbvDict       = 2,
    eciMainDictExt    = 3,
    eciNumDictVolumes = 4
} ECIDictVolume;

typedef enum ECIDictError {
    DictNoError       = 0,      /* standard names ... */
    DictFileNotFound  = 1,
    DictOutOfMemory   = 2,
    DictInternalError = 3,
    DictNoEntry       = 4,
    DictErrLookUpKey  = 5,
    DictAccessError   = 6,
    DictInvalidVolume = 7,
    eciDictNoError       = 0,   /* ... and prefixed compatibility aliases */
    eciDictFileNotFound  = 1,
    eciDictOutOfMemory   = 2,
    eciDictInternalError = 3,
    eciDictNoEntry       = 4,
    eciDictErrLookUpKey  = 5,
    eciDictAccessError   = 6,
    eciDictInvalidVolume = 7
} ECIDictError;

typedef enum ECIVoiceError {
    VoiceNoError                = 0,
    VoiceSystemError            = 1,
    VoiceNotRegisteredError     = 2,
    VoiceInvalidFileFormatError = 3
} ECIVoiceError;

typedef enum ECIFilterError {
    FilterNoError            = 0,
    FilterFileNotFound       = 1,
    FilterOutOfMemory        = 2,
    FilterInternalError      = 3,
    FilterAccessError        = 4,
    FilterNotRegisteredError = 5,
    FilterSystemError        = 6
} ECIFilterError;

typedef enum ECIPartOfSpeech {
    eciUndefinedPOS = 0,
    eciFutsuuMeishi = 1,
    eciKoyuuMeishi  = 2,
    eciSahenMeishi  = 3,
    eciMingCi       = 4
} ECIPartOfSpeech;

#if defined(_WIN32) || defined(_Windows)
typedef enum ECIDialogBox {
    eciGeneralDB        = 0,
    eciAboutDB          = 1,
    eciVoicesDB         = 2,
    eciReadingDB        = 3,
    eciMainDictionaryDB = 4,
    eciRootDictionaryDB = 5,
    eciNumDialogBoxes   = 6
} ECIDialogBox;
#endif

/* ---- structures -------------------------------------------------------------------------------- */

/* The record an eciPhonemeIndexReply addresses: 22 bytes under one-byte packing on every
   platform. The library keeps 24 bytes readable at the address and the last two are zero, so a
   caller that copies either size is served. */
#pragma pack(push, 1)
typedef struct {
    union {
        unsigned char  sz[eciPhonemeLength + 1];    /* single-byte code sets: up to four characters */
        unsigned short wsz[eciPhonemeLength + 1];   /* the two-byte code set (declared; never seen)  */
    } phoneme;                                      /* offset 0, 10 bytes: the phoneme's name        */
    ECILanguageDialect eciLanguageDialect;          /* offset 10, unaligned: the language value      */
    unsigned char mouthHeight;                      /* offset 14                                     */
    unsigned char mouthWidth;
    unsigned char mouthUpturn;
    unsigned char jawOpen;
    unsigned char teethUpperVisible;
    unsigned char teethLowerVisible;
    unsigned char tonguePosn;
    unsigned char lipTension;                       /* offset 21                                     */
} ECIMouthData;
#pragma pack(pop)

typedef struct ECIVoiceAttrib {
    int                eciSampleRate;
    ECILanguageDialect languageID;
} ECIVoiceAttrib;

/* Text filters. ECIFilterAttrib and ECIFilterAttribute are compatibility aliases. */
typedef struct ECIFilterAttrib {
    char     eciFilterName[80];
    ECIint32 language;
} ECIFilterAttrib;
typedef ECIFilterAttrib ECIFilterAttribute;

/* Text filter factory entry point type. */
typedef Boolean (ECIFNDECLARE *PGETFILTEROBJECT)(unsigned long interfaceId, void **object);

/* ---- making and ending instances -------------------------------------------------------------- */

ECIEXPORT ECIHand ECICALL eciNew(void);
ECIEXPORT ECIHand ECICALL eciNewEx(ECILanguageDialect language);
ECIEXPORT ECIHand ECICALL eciDelete(ECIHand h);
ECIEXPORT Boolean ECICALL eciReset(ECIHand h);

/* ---- about the library ------------------------------------------------------------------------ */

ECIEXPORT void ECICALL eciVersion(char *buffer);      /* writes "7.0.0.0"; at least 20 bytes */
ECIEXPORT int  ECICALL eciGetAvailableLanguages(ECILanguageDialect *languages, int *count);

/* ---- where the samples go --------------------------------------------------------------------- */

ECIEXPORT void    ECICALL eciRegisterCallback(ECIHand h, ECICallback callback, void *data);
ECIEXPORT Boolean ECICALL eciSetOutputBuffer(ECIHand h, int samples, short *buffer);
ECIEXPORT Boolean ECICALL eciSetOutputDevice(ECIHand h, int device);
ECIEXPORT Boolean ECICALL eciSetOutputFilename(ECIHand h, ECIInputText filename);
ECIEXPORT Boolean ECICALL eciSynthesizeFile(ECIHand h, ECIInputText filename);

/* ---- text in ---------------------------------------------------------------------------------- */

ECIEXPORT Boolean ECICALL eciAddText(ECIHand h, ECIInputText text);
ECIEXPORT Boolean ECICALL eciInsertIndex(ECIHand h, int index);
ECIEXPORT Boolean ECICALL eciSynthesize(ECIHand h);
ECIEXPORT Boolean ECICALL eciClearInput(ECIHand h);

/* ---- progress and control --------------------------------------------------------------------- */

ECIEXPORT Boolean ECICALL eciSpeaking(ECIHand h);
ECIEXPORT Boolean ECICALL eciSynchronize(ECIHand h);
ECIEXPORT void    ECICALL eciSynchronizeSynth(ECIHand h);    /* extended export */
ECIEXPORT Boolean ECICALL eciStop(ECIHand h);
ECIEXPORT Boolean ECICALL eciPause(ECIHand h, Boolean pause);
ECIEXPORT int     ECICALL eciGetIndex(ECIHand h);

/* ---- engine parameters ------------------------------------------------------------------------ */

ECIEXPORT int ECICALL eciGetParam(ECIHand h, ECIParam parameter);
ECIEXPORT int ECICALL eciSetParam(ECIHand h, ECIParam parameter, int value);
ECIEXPORT int ECICALL eciGetDefaultParam(ECIParam parameter);
ECIEXPORT int ECICALL eciSetDefaultParam(ECIParam parameter, int value);

/* ---- voices ----------------------------------------------------------------------------------- */

ECIEXPORT Boolean       ECICALL eciCopyVoice(ECIHand h, int from, int to);
ECIEXPORT int           ECICALL eciGetVoiceParam(ECIHand h, int voice, ECIVoiceParam parameter);
ECIEXPORT int           ECICALL eciSetVoiceParam(ECIHand h, int voice, ECIVoiceParam parameter,
                                                 int value);
ECIEXPORT Boolean       ECICALL eciGetVoiceName(ECIHand h, int voice, void *name);
ECIEXPORT Boolean       ECICALL eciSetVoiceName(ECIHand h, int voice, const void *name);
ECIEXPORT ECIVoiceError ECICALL eciRegisterVoice(ECIHand h, int voice, void *data,
                                                 ECIVoiceAttrib *attribute);
ECIEXPORT ECIVoiceError ECICALL eciUnregisterVoice(ECIHand h, int voice,
                                                   ECIVoiceAttrib *attribute, void **data);

/* ---- dictionaries ----------------------------------------------------------------------------- */

ECIEXPORT ECIDictHand  ECICALL eciNewDict(ECIHand h);
ECIEXPORT ECIDictHand  ECICALL eciGetDict(ECIHand h);
ECIEXPORT ECIDictError ECICALL eciSetDict(ECIHand h, ECIDictHand dict);
ECIEXPORT ECIDictHand  ECICALL eciDeleteDict(ECIHand h, ECIDictHand dict);
ECIEXPORT ECIDictError ECICALL eciLoadDict(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                           ECIInputText filename);
ECIEXPORT ECIDictError ECICALL eciSaveDict(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                           ECIInputText filename);
ECIEXPORT ECIInputText ECICALL eciDictLookup(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                             ECIInputText key);
ECIEXPORT ECIDictError ECICALL eciDictLookupA(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                              ECIInputText key, ECIInputText *translation,
                                              ECIPartOfSpeech *partOfSpeech);
ECIEXPORT ECIDictError ECICALL eciDictFindFirst(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                                ECIInputText *key, ECIInputText *translation);
ECIEXPORT ECIDictError ECICALL eciDictFindNext(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                               ECIInputText *key, ECIInputText *translation);
ECIEXPORT ECIDictError ECICALL eciDictFindFirstA(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                                 ECIInputText *key, ECIInputText *translation,
                                                 ECIPartOfSpeech *partOfSpeech);
ECIEXPORT ECIDictError ECICALL eciDictFindNextA(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                                ECIInputText *key, ECIInputText *translation,
                                                ECIPartOfSpeech *partOfSpeech);
ECIEXPORT ECIDictError ECICALL eciUpdateDict(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                             ECIInputText key, ECIInputText translation);
ECIEXPORT ECIDictError ECICALL eciUpdateDictA(ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                              ECIInputText key, ECIInputText translation,
                                              ECIPartOfSpeech partOfSpeech);

/* ---- phonemes instead of sound, and the one-shot calls ---------------------------------------- */

ECIEXPORT Boolean ECICALL eciGeneratePhonemes(ECIHand h, int room, void *buffer);
ECIEXPORT Boolean ECICALL eciTestPhrase(ECIHand h);
ECIEXPORT Boolean ECICALL eciSpeakText(ECIInputText text, Boolean annotations);
ECIEXPORT Boolean ECICALL eciSpeakTextEx(ECIInputText text, Boolean annotations,
                                         ECILanguageDialect language);

/* ---- ABI stub exports (no-ops preserved for link compatibility) ------------------------------- */

ECIEXPORT void ECICALL eciClearErrors(ECIHand h);
ECIEXPORT void ECICALL eciErrorMessage(ECIHand h, void *buffer);
ECIEXPORT int  ECICALL eciProgStatus(ECIHand h);
ECIEXPORT int  ECICALL eciIsBeingReentered(ECIHand h);
ECIEXPORT int  ECICALL eciRequestLicense(ECIHand h);                    /* extended export */
ECIEXPORT void ECICALL eciStartLogging(int what);                             /* extended export */
ECIEXPORT void ECICALL eciStopLogging(int what);                              /* extended export */
ECIEXPORT int  ECICALL eciGetLog(void *buffer);                               /* extended export */
ECIEXPORT int  ECICALL eciGetIntLog(int which, int *language);                   /* extended export */
ECIEXPORT int  ECICALL eciDialogBox(ECIHand h, void *parent, int which, void *a, void *b);
                                                                              /* extended export */
ECIEXPORT int  ECICALL eciGetAvailableFilters(ECIHand h, int language, unsigned int *ids,
                                              unsigned int *count);           /* extended export */
ECIEXPORT int  ECICALL eciGetFilterDescription(ECIHand h, int language, unsigned int id,
                                               char *out);                    /* extended export */

/* ---- text filters, the SSML reader ------------------------------------------------------------ */

ECIEXPORT int            ECICALL ssmlFilterGetObject(unsigned int interface_id, void **out);
                                                                              /* extended export */
ECIEXPORT ECIFilterError ECICALL eciRegisterFilter(ECIHand h, unsigned int id,
                                                   PGETFILTEROBJECT *entry,
                                                   ECIFilterAttrib *attribute, Boolean autoload);
ECIEXPORT ECIFilterError ECICALL eciUnregisterFilter(ECIHand h, unsigned int id,
                                                     ECIFilterAttrib *attribute);
ECIEXPORT ECIFilterHand  ECICALL eciNewFilter(ECIHand h, unsigned int id, Boolean language);
ECIEXPORT ECIFilterHand  ECICALL eciDeleteFilter(ECIHand h, ECIFilterHand filter);
ECIEXPORT ECIFilterError ECICALL eciActivateFilter(ECIHand h, ECIFilterHand filter);
ECIEXPORT ECIFilterError ECICALL eciDeactivateFilter(ECIHand h, ECIFilterHand filter);
ECIEXPORT int            ECICALL eciSetFilter(ECIHand h, ECIFilterHand filter);
                                                                              /* extended export */
ECIEXPORT ECIFilterError ECICALL eciUpdateFilter(ECIHand h, ECIFilterHand filter,
                                                 ECIInputText a, ECIInputText b);
ECIEXPORT int            ECICALL eciGetFilteredText(ECIHand h, ECIFilterHand filter,
                                                    const void *text, char **out);

/* Five-argument macros casting the last two parameters to ECIInputText * so callers may pass
   char ** without casts. */
#define eciDictFindFirst(h, d, v, k, t) eciDictFindFirst((h), (d), (v), (ECIInputText *)(k), (ECIInputText *)(t))
#define eciDictFindNext(h, d, v, k, t)  eciDictFindNext((h), (d), (v), (ECIInputText *)(k), (ECIInputText *)(t))

#ifdef __cplusplus
}
#endif

#endif /* ECI_H */
