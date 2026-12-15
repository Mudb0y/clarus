/*
 * Null-handle safety checks across every public API entry point: verifies expected error codes
 * and ensures no call faults on NULL_ECI_HAND. Black-box test using eci.h only.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eci.h"

static int failures;

#define EXPECT_INT(call, want) do { \
        long long g = (long long)(intptr_t)(call); \
        if (g != (long long)(intptr_t)(want)) { \
            failures++; \
            fprintf(stderr, "%s returned %lld, expected %lld\n", #call, g, (long long)(intptr_t)(want)); \
        } \
    } while (0)

#define EXPECT_NULL(call) do { \
        if ((call) != NULL) { failures++; fprintf(stderr, "%s did not return null\n", #call); } \
    } while (0)

int main(void)
{
    ECIHand h = NULL_ECI_HAND;
    char name[64];
    ECIInputText k = "k", t = "t";
    ECIPartOfSpeech pos = eciUndefinedPOS;
    int ival = 0;
    char *out = NULL;
    void *data = NULL;
    ECIFilterAttribute attr;
    char marked[32];

    memset(&attr, 0, sizeof attr);

    /* 0 */
    EXPECT_INT(eciSpeaking(h), 0);
    EXPECT_INT(eciStop(h), 0);
    EXPECT_INT(eciSynchronize(h), 0);
    EXPECT_INT(eciPause(h, 1), 0);
    EXPECT_INT(eciReset(h), 0);
    EXPECT_INT(eciClearInput(h), 0);
    EXPECT_INT(eciGetIndex(h), 0);
    EXPECT_INT(eciCopyVoice(h, 1, 0), 0);
    EXPECT_INT(eciSetOutputBuffer(h, 0, NULL), 0);
    EXPECT_INT(eciSetOutputDevice(h, 0), 0);
    EXPECT_INT(eciGeneratePhonemes(h, 64, name), 0);
    EXPECT_INT(eciTestPhrase(h), 0);
    EXPECT_INT(eciDeleteFilter(h, NULL), 0);
    EXPECT_INT(eciGetFilteredText(h, NULL, "x", &out), 0);

    /* 1 (for the two voice-registration calls 1 is the failure value) */
    EXPECT_INT(eciInsertIndex(h, 7), 1);
    EXPECT_INT(eciRegisterVoice(h, 1, NULL, NULL), 1);
    EXPECT_INT(eciUnregisterVoice(h, 1, NULL, &data), 1);

    /* -1 */
    EXPECT_INT(eciGetParam(h, eciSampleRate), -1);
    EXPECT_INT(eciSetParam(h, eciSampleRate, 1), -1);
    EXPECT_INT(eciGetVoiceParam(h, 0, eciSpeed), -1);

    /* null */
    EXPECT_NULL(eciDelete(h));
    EXPECT_NULL(eciNewDict(h));
    EXPECT_NULL(eciGetDict(h));
    EXPECT_NULL(eciDeleteDict(h, NULL));
    EXPECT_NULL(eciNewFilter(h, 0, 1));
    EXPECT_NULL(eciDictLookup(h, NULL, eciMainDict, "x"));

    /* 6 */
    EXPECT_INT(eciSetDict(h, NULL), 6);
    EXPECT_INT(eciLoadDict(h, NULL, eciMainDict, "/nonexistent"), 6);
    EXPECT_INT(eciSaveDict(h, NULL, eciMainDict, "/nonexistent"), 6);
    EXPECT_INT(eciUpdateDict(h, NULL, eciMainDict, "k", "t"), 6);
    EXPECT_INT(eciUpdateDictA(h, NULL, eciMainDict, "k", "t", 0), 6);
    EXPECT_INT(eciRegisterFilter(h, 0, NULL, &attr, 1), 6);
    EXPECT_INT(eciUnregisterFilter(h, 0, &attr), 6);
    EXPECT_INT(eciActivateFilter(h, NULL), 6);
    EXPECT_INT(eciDeactivateFilter(h, NULL), 6);

    /* 4 */
    EXPECT_INT(eciSetFilter(h, NULL), 4);
    EXPECT_INT(eciUpdateFilter(h, NULL, "a", "b"), 4);
    EXPECT_INT(eciDictLookupA(h, NULL, eciMainDict, "x", &t, &pos), 4);

    /* Calls with no valid return value use ordinary failure return codes */
    EXPECT_INT(eciAddText(h, "text"), 0);
    EXPECT_INT(eciSynthesize(h), 0);
    EXPECT_INT(eciGetVoiceName(h, 1, name), 0);
    EXPECT_INT(eciSetVoiceName(h, 9, "x"), 0);
    EXPECT_INT(eciSetVoiceParam(h, 0, eciSpeed, 50), -1);
    EXPECT_INT(eciDictFindFirst(h, NULL, eciMainDict, &k, &t), 6);
    EXPECT_INT(eciDictFindNext(h, NULL, eciMainDict, &k, &t), 6);
    EXPECT_INT(eciDictFindFirstA(h, NULL, eciMainDict, &k, &t, &pos), 6);
    EXPECT_INT(eciDictFindNextA(h, NULL, eciMainDict, &k, &t, &pos), 6);

    /* nothing, and no effect */
    eciRegisterCallback(h, NULL, NULL);
    eciVersion(NULL);
    eciSynchronizeSynth(h);
    eciClearErrors(h);

    /* Inert calls return fixed values without modifying buffers */
    memset(marked, 0x5A, sizeof marked);
    eciErrorMessage(h, marked);
    EXPECT_INT(eciProgStatus(h), 0);
    EXPECT_INT(eciIsBeingReentered(h), 0);
    EXPECT_INT(eciRequestLicense(h), 0);
    eciStartLogging(0);
    eciStopLogging(0);
    EXPECT_INT(eciGetLog(marked), 0);
    ival = 1234;
    EXPECT_INT(eciGetIntLog(0, &ival), 0);
    EXPECT_INT(ival, 1234);
    EXPECT_INT(eciDialogBox(h, NULL, 0, NULL, NULL), 1);
    EXPECT_INT(eciSetOutputFilename(h, "x.wav"), 0);
    EXPECT_INT(eciSynthesizeFile(h, "x.txt"), 0);
    EXPECT_INT(eciGetAvailableFilters(h, 0, NULL, NULL), 0);
    EXPECT_INT(eciGetFilterDescription(h, 0, 0, marked), 0);
    for (size_t i = 0; i < sizeof marked; i++)
        if (marked[i] != 0x5A) {
            failures++;
            fprintf(stderr, "an inert call wrote to its buffer at byte %zu\n", i);
            break;
        }

    /* the one-shot calls speak nothing and return 0 */
    EXPECT_INT(eciSpeakText("Hello.", 0), 0);
    EXPECT_INT(eciSpeakTextEx("Hello.", 0, eciGeneralAmericanEnglish), 0);

    if (failures != 0) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    puts("null-handle table holds");
    return 0;
}
