/*
 * eci/api.c -- the 72 exported ECI C API entry points (symbol list in src/eci/exports.txt).
 *
 * Almost every call on an instance shares the same guard wrapper:
 *
 *   null     return value when given a NULL handle
 *   refused  return value when another call is active on the instance (e.g. re-entered from a
 *            callback or concurrently on a second thread); in_call is non-blocking
 *   speaking whether calls fail immediately while speaking
 *
 * Getters (eciGetParam, eciGetVoiceParam, eciGetVoiceName, eciGetIndex) bypass in_call and
 * lock only the getter mutex so they never block or fail during callbacks.
 */
#include <stdlib.h>
#include <string.h>

#include "eci/eci_int.h"

/* Disable convenience macros from include/eci.h so the exported function bodies compile. */
#undef eciDictFindFirst
#undef eciDictFindNext

#define WHEN_SPEAKING 1
#define ANY_TIME      0

/* A call on an instance. `h` is the handle in every parameter list. */
#define ECI_CALL(ret, name, params, null, refused, speaking, work) \
    ret ECICALL name params \
    { \
        eci_inst *in = (eci_inst *)h; \
        ret answer; \
        if (in == NULL) \
            return null; \
        if (atomic_flag_test_and_set(&in->in_call)) \
            return refused; \
        if (speaking && eci_is_speaking(in)) \
            answer = refused; \
        else \
            answer = work; \
        atomic_flag_clear(&in->in_call); \
        return answer; \
    }

/* A getter: never refused. */
#define ECI_GET(ret, name, params, null, work) \
    ret ECICALL name params \
    { \
        eci_inst *in = (eci_inst *)h; \
        if (in == NULL) \
            return null; \
        return work; \
    }

/* ---- the work that is too small for a file of its own ------------------------------------------ */

static int set_output_buffer(eci_inst *in, int samples, short *buffer)
{
    if (samples < 0)
        return 0;               /* reject negative buffer sizes cleanly */
    if (samples == 0 || buffer == NULL) {
        /* "Back to the device": nowhere, and the sample rate returns to its default. */
        in->out = NULL;
        in->out_cap = 0;
        clarus_mutex_lock(&in->get_lock);
        in->param[eciSampleRate] = eci_default_get(eciSampleRate);
        clarus_mutex_unlock(&in->get_lock);
        return 1;
    }
    if (in->cb == NULL)
        return 0;               /* a buffer needs a callback to be delivered through */
    in->out = buffer;
    in->out_cap = samples;
    return 1;
}

static int set_output_device(eci_inst *in)
{
    in->out = NULL;             /* there are no devices: a registered buffer is dropped */
    in->out_cap = 0;
    return 1;
}

static int register_callback(eci_inst *in, ECICallback callback, void *data)
{
    in->cb = callback;          /* a null callback is allowed: everything is then discarded */
    in->cb_data = data;
    return 0;
}

static int get_index(eci_inst *in)
{
    int v;

    clarus_mutex_lock(&in->get_lock);
    v = in->last_index;
    clarus_mutex_unlock(&in->get_lock);
    return v;
}

/* ---- instance lifecycle ------------------------------------------------------------------------ */

ECIHand ECICALL eciNew(void)
{
    uint32_t language = eci_default_language();

    if (!eci_lang_usable(language, false))
        return NULL_ECI_HAND;
    return (ECIHand)eci_inst_new(language);
}

ECIHand ECICALL eciNewEx(ECILanguageDialect language)
{
    uint32_t word = (uint32_t)language;

    /* Exactly a value eciGetAvailableLanguages reports, or 0 for the first language of the build
       whatever the default language is. A code-set byte is never taken here. */
    if (word == 0)
        (void)eci_usable_languages(&word, 1);
    if (!eci_lang_usable(word, false))
        return NULL_ECI_HAND;
    return (ECIHand)eci_inst_new(word);
}

ECIHand ECICALL eciDelete(ECIHand h)
{
    eci_inst *in = (eci_inst *)h;

    /* Refused while a call is in progress, so an instance cannot be destroyed from inside its
       own callback; it then stays alive. Allowed while speaking. Always answers null. */
    if (in != NULL && !atomic_flag_test_and_set(&in->in_call))
        eci_inst_delete(in);
    return NULL_ECI_HAND;
}

ECI_CALL(Boolean, eciReset, (ECIHand h), 0, 0, ANY_TIME, eci_do_reset(in))

/* ---- library metadata -------------------------------------------------------------------------- */

void ECICALL eciVersion(char *buffer)
{
    if (buffer != NULL)
        memcpy(buffer, "7.0.0.0", 8);
}

int ECICALL eciGetAvailableLanguages(ECILanguageDialect *languages, int *count)
{
    uint32_t ids[64];
    int have = eci_usable_languages(ids, 64), n;

    if (have > 64)
        have = 64;
    if (count == NULL || *count < 0)
        return 128;
    if (*count == 0) {
        *count = have;
        return 0;
    }
    if (languages == NULL)
        return 128;
    n = *count < have ? *count : have;
    for (int i = 0; i < n; i++)
        languages[i] = (ECILanguageDialect)ids[i];
    *count = n;
    return 0;
}

/* ---- output routing ---------------------------------------------------------------------------- */

void ECICALL eciRegisterCallback(ECIHand h, ECICallback callback, void *data)
{
    eci_inst *in = (eci_inst *)h;

    if (in == NULL || atomic_flag_test_and_set(&in->in_call))
        return;                 /* silently nothing if null or refused */
    (void)register_callback(in, callback, data);
    atomic_flag_clear(&in->in_call);
}

ECI_CALL(Boolean, eciSetOutputBuffer, (ECIHand h, int samples, short *buffer),
         0, 0, WHEN_SPEAKING, set_output_buffer(in, samples, buffer))
ECI_CALL(Boolean, eciSetOutputDevice, (ECIHand h, int device),
         0, 0, WHEN_SPEAKING, ((void)device, set_output_device(in)))

/* ---- text input -------------------------------------------------------------------------------- */

ECI_CALL(Boolean, eciAddText, (ECIHand h, ECIInputText text), 0, 0, ANY_TIME, eci_do_add_text(in, text))
ECI_CALL(Boolean, eciInsertIndex, (ECIHand h, int index),
         1 /* null handle returns 1 for historical ECI compatibility */, 0, ANY_TIME, eci_do_insert_index(in, index))
ECI_CALL(Boolean, eciSynthesize, (ECIHand h), 0, 0, ANY_TIME, eci_do_synthesize(in))
ECI_CALL(Boolean, eciClearInput, (ECIHand h), 0, 0, ANY_TIME, eci_do_clear_input(in))

/* ---- progress and playback control ------------------------------------------------------------- */

ECI_CALL(Boolean, eciSpeaking, (ECIHand h), 0, 0, ANY_TIME, eci_do_speaking(in))
ECI_CALL(Boolean, eciSynchronize, (ECIHand h), 0, 0, ANY_TIME, eci_do_synchronize(in))
ECI_CALL(Boolean, eciStop, (ECIHand h), 0, 0, ANY_TIME, eci_do_stop_call(in))
ECI_CALL(Boolean, eciPause, (ECIHand h, Boolean pause), 0, 0, ANY_TIME, eci_do_pause(in, pause))
ECI_GET(int, eciGetIndex, (ECIHand h), 0, get_index(in))

/* ---- engine parameters ------------------------------------------------------------------------- */

ECI_GET(int, eciGetParam, (ECIHand h, ECIParam parameter), -1, eci_do_get_param(in, parameter))
ECI_CALL(int, eciSetParam, (ECIHand h, ECIParam parameter, int value),
         -1, -1, ANY_TIME, eci_do_set_param(in, parameter, value))

int ECICALL eciGetDefaultParam(ECIParam parameter)
{
    return eci_default_get(parameter);
}

int ECICALL eciSetDefaultParam(ECIParam parameter, int value)
{
    return eci_default_set(parameter, value);
}

/* ---- voices ------------------------------------------------------------------------------------ */

ECI_CALL(Boolean, eciCopyVoice, (ECIHand h, int from, int to),
         0, 0, ANY_TIME, eci_do_copy_voice(in, from, to))
ECI_GET(int, eciGetVoiceParam, (ECIHand h, int voice, ECIVoiceParam parameter),
        -1, eci_do_get_voice_param(in, voice, parameter))
ECI_CALL(int, eciSetVoiceParam, (ECIHand h, int voice, ECIVoiceParam parameter, int value),
         -1, -1, ANY_TIME, eci_do_set_voice_param(in, voice, parameter, value))
ECI_GET(Boolean, eciGetVoiceName, (ECIHand h, int voice, void *name),
        0, eci_do_get_voice_name(in, voice, name))
ECI_CALL(Boolean, eciSetVoiceName, (ECIHand h, int voice, const void *name),
         0, 0, ANY_TIME, eci_do_set_voice_name(in, voice, name))

/* ---- dictionaries ------------------------------------------------------------------------------ */

ECI_CALL(ECIDictHand, eciNewDict, (ECIHand h),
         NULL_DICT_HAND, NULL_DICT_HAND, WHEN_SPEAKING, eci_do_new_dict(in))
ECI_CALL(ECIDictHand, eciGetDict, (ECIHand h),
         NULL_DICT_HAND, NULL_DICT_HAND, ANY_TIME, eci_do_get_dict(in))
ECI_CALL(ECIDictError, eciSetDict, (ECIHand h, ECIDictHand dict),
         eciDictAccessError, eciDictAccessError, ANY_TIME, eci_do_set_dict(in, dict))
ECI_CALL(ECIDictHand, eciDeleteDict, (ECIHand h, ECIDictHand dict),
         NULL_DICT_HAND, NULL_DICT_HAND, ANY_TIME, eci_do_delete_dict(in, dict))
ECI_CALL(ECIDictError, eciLoadDict, (ECIHand h, ECIDictHand dict, ECIDictVolume volume, ECIInputText filename),
         eciDictAccessError, eciDictAccessError, WHEN_SPEAKING,
         eci_do_load_dict(in, dict, volume, filename))
ECI_CALL(ECIDictError, eciSaveDict, (ECIHand h, ECIDictHand dict, ECIDictVolume volume, ECIInputText filename),
         eciDictAccessError, eciDictAccessError, WHEN_SPEAKING,
         eci_do_save_dict(in, dict, volume, filename))
ECI_CALL(ECIInputText, eciDictLookup, (ECIHand h, ECIDictHand dict, ECIDictVolume volume, ECIInputText key),
         NULL, NULL, ANY_TIME, eci_do_dict_lookup(in, dict, volume, key))
ECI_CALL(ECIDictError, eciDictLookupA, (ECIHand h, ECIDictHand dict, ECIDictVolume volume, ECIInputText key,
                                        ECIInputText *translation, ECIPartOfSpeech *partOfSpeech),
         eciDictNoEntry, eciDictNoEntry, ANY_TIME,
         eci_do_dict_lookup_a(in, dict, volume, key, translation, partOfSpeech))
ECI_CALL(ECIDictError, eciDictFindFirst, (ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                          ECIInputText *key, ECIInputText *translation),
         eciDictAccessError, eciDictAccessError, ANY_TIME,
         eci_do_dict_find(in, dict, volume, key, translation, true))
ECI_CALL(ECIDictError, eciDictFindNext, (ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                         ECIInputText *key, ECIInputText *translation),
         eciDictAccessError, eciDictAccessError, ANY_TIME,
         eci_do_dict_find(in, dict, volume, key, translation, false))
/* Part-of-speech metadata applies only to volume 3; on other volumes leave caller variable intact. */
ECI_CALL(ECIDictError, eciDictFindFirstA, (ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                           ECIInputText *key, ECIInputText *translation,
                                           ECIPartOfSpeech *partOfSpeech),
         eciDictAccessError, eciDictAccessError, ANY_TIME,
         ((void)partOfSpeech, eci_do_dict_find(in, dict, volume, key, translation, true)))
ECI_CALL(ECIDictError, eciDictFindNextA, (ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                          ECIInputText *key, ECIInputText *translation,
                                          ECIPartOfSpeech *partOfSpeech),
         eciDictAccessError, eciDictAccessError, ANY_TIME,
         ((void)partOfSpeech, eci_do_dict_find(in, dict, volume, key, translation, false)))
ECI_CALL(ECIDictError, eciUpdateDict, (ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                       ECIInputText key, ECIInputText translation),
         eciDictAccessError, eciDictAccessError, ANY_TIME,
         eci_do_update_dict(in, dict, volume, key, translation))
ECI_CALL(ECIDictError, eciUpdateDictA, (ECIHand h, ECIDictHand dict, ECIDictVolume volume,
                                        ECIInputText key, ECIInputText translation,
                                        ECIPartOfSpeech partOfSpeech),
         eciDictAccessError, eciDictAccessError, ANY_TIME,
         ((void)partOfSpeech, eci_do_update_dict(in, dict, volume, key, translation)))

/* ---- phonemes and one-shot calls --------------------------------------------------------------- */

ECI_CALL(Boolean, eciGeneratePhonemes, (ECIHand h, int room, void *buffer),
         0, 0, WHEN_SPEAKING, eci_do_generate_phonemes(in, room, buffer))
ECI_CALL(Boolean, eciTestPhrase, (ECIHand h), 0, 0, ANY_TIME, eci_do_test_phrase(in))

/* One-shot calls cannot output audio without a callback or buffer; return 0 without allocating. */
Boolean ECICALL eciSpeakText(ECIInputText text, Boolean annotations)
{
    (void)text; (void)annotations;
    return 0;
}

Boolean ECICALL eciSpeakTextEx(ECIInputText text, Boolean annotations, ECILanguageDialect language)
{
    (void)text; (void)annotations; (void)language;
    return 0;
}

/* ---- text filters ------------------------------------------------------------------------------ */

ECI_CALL(ECIFilterError, eciRegisterFilter, (ECIHand h, unsigned int id, PGETFILTEROBJECT *entry,
                                            ECIFilterAttrib *attribute, Boolean autoload),
         6, 6, ANY_TIME, eci_do_register_filter(in, id, entry, attribute, autoload))
ECI_CALL(ECIFilterError, eciUnregisterFilter, (ECIHand h, unsigned int id, ECIFilterAttrib *attribute),
         6, 6, ANY_TIME, eci_do_unregister_filter(in, id, attribute))
ECI_CALL(ECIFilterHand, eciNewFilter, (ECIHand h, unsigned int id, Boolean language),
         NULL, NULL, WHEN_SPEAKING, eci_do_new_filter(in, id, language))
/* Typed per include/eci.h: filter handle slot (returns NULL on failure/deletion). */
ECI_CALL(ECIFilterHand, eciDeleteFilter, (ECIHand h, ECIFilterHand filter),
         NULL_FILTER_HAND, NULL_FILTER_HAND, ANY_TIME,
         ((void)eci_do_delete_filter(in, filter), (ECIFilterHand)NULL))
ECI_CALL(ECIFilterError, eciActivateFilter, (ECIHand h, ECIFilterHand filter),
         6, 6, ANY_TIME, eci_do_activate_filter(in, filter, true))
ECI_CALL(ECIFilterError, eciDeactivateFilter, (ECIHand h, ECIFilterHand filter),
         6, 6, ANY_TIME, eci_do_activate_filter(in, filter, false))
ECI_CALL(int, eciSetFilter, (ECIHand h, ECIFilterHand filter),
         4, 4, ANY_TIME, eci_do_set_filter(in, filter))
ECI_CALL(ECIFilterError, eciUpdateFilter, (ECIHand h, ECIFilterHand filter, ECIInputText a, ECIInputText b),
         4, 4, ANY_TIME, ((void)a, (void)b, eci_do_update_filter(in, filter)))
ECI_CALL(int, eciGetFilteredText, (ECIHand h, ECIFilterHand filter, const void *text, char **out),
         0, 0, ANY_TIME, eci_do_get_filtered_text(in, filter, text, out))

/* ---- instance error status --------------------------------------------------------------------- */

/* By default eciProgStatus returns 0 and eciErrorMessage leaves its buffer untouched for ABI
   compatibility. Setting CLARUS_ECI_STATUS to a non-empty value other than "0" causes eciProgStatus
   to report ECI_SYNTHESIZINGERROR when a committed utterance produces no speakable unit, and
   eciErrorMessage to populate the caller buffer. eciClearErrors resets the status unconditionally. */
static bool status_live(void)
{
    const char *v = getenv("CLARUS_ECI_STATUS");

    return v != NULL && v[0] != '\0' && strcmp(v, "0") != 0;
}

static int32_t status_of(eci_inst *in)
{
    int32_t s;

    clarus_mutex_lock(&in->q_lock);
    s = in->status;
    clarus_mutex_unlock(&in->q_lock);
    return s;
}

int ECICALL eciProgStatus(ECIHand h)
{
    eci_inst *in = (eci_inst *)h;

    return in != NULL && status_live() ? (int)status_of(in) : 0;
}

void ECICALL eciClearErrors(ECIHand h)
{
    eci_inst *in = (eci_inst *)h;

    if (in == NULL)
        return;
    clarus_mutex_lock(&in->q_lock);
    in->status = 0;
    clarus_mutex_unlock(&in->q_lock);
}

void ECICALL eciErrorMessage(ECIHand h, void *buffer)
{
    static const char text[] = "the text could not be spoken";
    eci_inst *in = (eci_inst *)h;

    if (in != NULL && buffer != NULL && status_live() && (status_of(in) & ECI_SYNTHESIZINGERROR) != 0)
        memcpy(buffer, text, sizeof text);
}

/* ---- legacy stub entry points ------------------------------------------------------------------ */

/* Stubbed entry points preserved for ABI linkage; they do not modify caller buffers. */
#define ECI_INERT(ret, name, params, value) \
    ret ECICALL name params { return value; }
#define ECI_INERT_VOID(name, params) \
    void ECICALL name params { }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
ECI_INERT_VOID(eciSynchronizeSynth, (ECIHand h))
ECI_INERT(int, eciIsBeingReentered, (ECIHand h), 0)
ECI_INERT(int, eciRequestLicense, (ECIHand h), 0)
ECI_INERT_VOID(eciStartLogging, (int what))
ECI_INERT_VOID(eciStopLogging, (int what))
ECI_INERT(int, eciGetLog, (void *buffer), 0)
ECI_INERT(int, eciGetIntLog, (int which, int *value), 0)
ECI_INERT(int, eciDialogBox, (ECIHand h, void *parent, int which, void *a, void *b), 1)
ECI_INERT(Boolean, eciSetOutputFilename, (ECIHand h, ECIInputText filename), 0)
ECI_INERT(Boolean, eciSynthesizeFile, (ECIHand h, ECIInputText filename), 0)
ECI_INERT(int, eciGetAvailableFilters, (ECIHand h, int language, unsigned int *ids, unsigned int *count), 0)
ECI_INERT(int, eciGetFilterDescription, (ECIHand h, int language, unsigned int id, char *out), 0)
ECI_INERT(ECIVoiceError, eciRegisterVoice, (ECIHand h, int voice, void *data, ECIVoiceAttrib *attribute), 1)
ECI_INERT(ECIVoiceError, eciUnregisterVoice, (ECIHand h, int voice, ECIVoiceAttrib *attribute, void **data), 1)
#pragma GCC diagnostic pop
