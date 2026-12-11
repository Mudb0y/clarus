/*
 * eci/param.c -- ECI instance parameters, process-wide defaults, and language usability lookup.
 *
 * The default parameter table is statically initialised atomics (docs/DESIGN.md) requiring no
 * startup constructor or mutex. Instance and default tables share identical sample-rate
 * validation via clarus_units_rate_hz.
 */
#include <string.h>

#include "eci/eci_int.h"

#include "units/units.h"

/* ---- languages --------------------------------------------------------------------------------- */

/* What eci_lang_info answers is a pure function of a pack compiled into the library, and opening a
   pack checks every model in it (pack/clm.h), which costs milliseconds once the stage models are
   in: so the answer is remembered per language, the first time it is a success. This holds no
   state that could differ between instances or calls, only the same record made once. An entry is
   claimed (1), written, then published (2) with release ordering; a reader that finds it not yet
   published makes its own record, as before. */
enum { LANGINFO_MEMO = 32 };
static struct { atomic_int state; eci_langinfo info; } langinfo_memo[LANGINFO_MEMO];

static int memo_slot(const clarus_lang *lang)
{
    for (int i = 0; i < LANGINFO_MEMO; i++)
        if (clarus_lang_at(i) == lang)
            return i;
    return -1;
}

int eci_lang_info(uint32_t word, eci_langinfo *out)
{
    const clarus_lang *lang = clarus_lang_find(word);
    int rc, slot, free_ = 0;

    if (lang == NULL || lang->pack == NULL || lang->pack_size == NULL)
        return CLARUS_E_ARG;
    slot = memo_slot(lang);
    if (slot >= 0 && atomic_load_explicit(&langinfo_memo[slot].state, memory_order_acquire) == 2) {
        *out = langinfo_memo[slot].info;
        return 0;
    }
    rc = clarus_langdata_open(&out->d, lang->pack, *lang->pack_size, NULL, NULL);
    if (rc != 0)
        return rc;
    if (out->d.inv.facts == NULL || out->d.presets == NULL)
        return CLARUS_E_DATA;      /* a language without facts or presets cannot be instantiated */
    out->lang = lang;
    if (slot >= 0 && atomic_compare_exchange_strong_explicit(&langinfo_memo[slot].state, &free_, 1,
                                                             memory_order_acq_rel, memory_order_relaxed)) {
        langinfo_memo[slot].info = *out;
        atomic_store_explicit(&langinfo_memo[slot].state, 2, memory_order_release);
    }
    return 0;
}

int eci_lang_index(uint32_t word)
{
    word &= 0xFFFF00FFu;
    for (int i = 0; i < clarus_lang_count(); i++)
        if (clarus_lang_at(i)->id == word)
            return i;
    return -1;
}

bool eci_lang_usable(uint32_t word, bool allow_code_set)
{
    uint32_t code_set = (word >> 8) & 0xFFu;
    eci_langinfo li;

    if (word == 0 || eci_lang_info(word, &li) != 0)
        return false;
    if (code_set != 0) {
        uint32_t base = word & 0xFFFF00FFu;
        /* Script-converter languages accept code sets 1..4; two-byte code set 8 is unsupported. */
        if (!allow_code_set || (li.d.inv.facts->flags & CLARUS_LF_ROMANISER) == 0 || code_set > 4)
            return false;
        if (base == 0x000A0000u)
            return false;                                   /* kokr: CP949 default only */
        if (base == 0x00060000u && code_set > 2)
            return false;                                   /* zhcn: 1 Big5, 2 Pinyin */
        if (base == 0x00060001u && code_set > 1)
            return false;                                   /* zhtw: 1 Pinyin */
    }
    return clarus_engine_probe(word) == 0;
}

/* The registered languages an engine can be made for, in the registry's order: the ones
   eciGetAvailableLanguages lists. A language registered before its models exist (a skeleton) is
   registered and not listed. Fills out[] up to cap and answers how many there are. */
int eci_usable_languages(uint32_t *out, int cap)
{
    int n = 0;

    for (int i = 0; i < clarus_lang_count(); i++) {
        uint32_t id = clarus_lang_at(i)->id;

        if (!eci_lang_usable(id, false))
            continue;
        if (out != NULL && n < cap)
            out[n] = id;
        n++;
    }
    return n;
}

bool eci_lang_later(uint32_t word)
{
    eci_langinfo li;

    return eci_lang_info(word, &li) == 0 && (li.d.inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0;
}

/* ---- the table of parameters ------------------------------------------------------------------- */

static bool on_instance(int n)  /* readable and writable per instance */
{
    return (n >= 0 && n <= 16 && n != 11) || (n >= 32 && n <= 35);
}

static bool has_default(int n)
{
    return (n >= 0 && n <= 17) || (n >= 33 && n <= 35);
}

/* The one validity rule, for an instance's parameter and for its default. Language (9) and the
   internal 17 are not judged here. */
static bool value_ok(int n, int v)
{
    switch (n) {
    case eciSynthMode: case eciInputType: case eciDictionary: case eciWantPhonemeIndices:
    case eciRealWorldUnits: case eciNumberMode: case 11: case eciRomanizer:
    case eciWideband: case eciBuiltInDict:
        return v == 0 || v == 1;
    case eciTextMode:        return v >= 0 && v <= 3;
    case 4: case 6:          return v >= 0 && v <= 100;
    case eciSampleRate:      return clarus_units_rate_hz(v) > 0;
    case eciAudioFormatA:    return v >= 2;
    case eciAudioFormatB:    return v >= 220;
    case eciAudioFormatC:    return v >= 0;
    case eciAudioFormatD:    return v >= 220;
    case eciPauseMode:       return v >= 0 && v <= 2;
    case eciClarity:         return v >= 0 && v <= 2;
    default:                 return false;
    }
}

/* ---- the default table ------------------------------------------------------------------------- */

static _Atomic int32_t default_value[ECI_PARAMS] = {
    [eciSynthMode] = 0, [eciInputType] = 0, [eciTextMode] = 0,
    [eciDictionary] = 1,        /* inverted: 1 is "abbreviations off" */
    [eciSampleRate] = 1,
    [eciNumberMode] = 1,
    [eciAudioFormatA] = 10, [eciAudioFormatB] = 2200, [eciAudioFormatC] = 0,
    [eciAudioFormatD] = 2200,
    [17] = 1,
    [eciPauseMode] = 1, [eciBuiltInDict] = 1, [eciClarity] = CLARUS_DEF_CLARITY
};
static _Atomic int default_language_set;    /* true once eciSetDefaultParam sets language */

/* The first language of the build that an engine can be made for, or 0. */
static uint32_t eci_first_language(void)
{
    for (int i = 0; i < clarus_lang_count(); i++) {
        uint32_t id = clarus_lang_at(i)->id;

        if (eci_lang_usable(id, false))
            return id;
    }
    return 0;
}

uint32_t eci_default_language(void)
{
    if (atomic_load(&default_language_set))
        return (uint32_t)atomic_load(&default_value[eciLanguageDialect]);
    return eci_first_language();
}

int eci_default_get(int n)
{
    if (!has_default(n))
        return -1;
    if (n == eciLanguageDialect)
        return (int)eci_default_language();
    return atomic_load(&default_value[n]);
}

int eci_default_set(int n, int v)
{
    if (!has_default(n) || n == 17)
        return -1;              /* parameter 17 (preset tracking) is read-only */
    if (n == eciLanguageDialect) {
        int prev;

        /* Unencoded language dialect ID only (no code-set byte). Until explicitly set, queries
           return the build's first usable language while the first set returns 0 as previous. */
        if (!eci_lang_usable((uint32_t)v, false))
            return -1;
        prev = atomic_exchange(&default_value[n], v);
        if (!atomic_exchange(&default_language_set, 1))
            prev = 0;
        return prev;
    }
    if (!value_ok(n, v))
        return -1;
    return atomic_exchange(&default_value[n], v);
}

/* ---- an instance's parameters ------------------------------------------------------------------ */

void eci_params_init(eci_inst *in, bool reset)
{
    for (int n = 0; n < ECI_PARAMS; n++) {
        if (n == eciLanguageDialect || !on_instance(n))
            continue;
        if (n == 4 || n == 6) { /* never taken from the table: 0 on a new instance, kept by a reset */
            if (!reset)
                in->param[n] = 0;
            continue;
        }
        in->param[n] = n == eciWideband ? 0 : atomic_load(&default_value[n]);
    }
    in->phrase_pred = atomic_load(&default_value[11]);
}

int eci_do_get_param(eci_inst *in, int n)
{
    int v;

    if (!on_instance(n))
        return -1;
    clarus_mutex_lock(&in->get_lock);
    v = in->param[n];
    clarus_mutex_unlock(&in->get_lock);
    return v;
}

int eci_set_language(eci_inst *in, uint32_t word)
{
    eci_langinfo li;

    if (eci_lang_info(word, &li) != 0)
        return -1;
    clarus_mutex_lock(&in->get_lock);
    in->param[eciLanguageDialect] = (int32_t)word;
    in->cur = li;               /* the presets voices 1 to 8 answer with follow the language */
    clarus_mutex_unlock(&in->get_lock);
    return 0;
}

int eci_do_set_param(eci_inst *in, int n, int v)
{
    int prev;

    if (!on_instance(n))
        return -1;
    prev = in->param[n];
    if (n == eciLanguageDialect) {
        /* Voice 0, user voices, parameters, and dictionary sets persist; the engine receives the
           language switch ahead of the next text item. */
        if (!eci_lang_usable((uint32_t)v, true) || eci_set_language(in, (uint32_t)v) != 0)
            return -1;
        return prev;
    }
    if (!value_ok(n, v))
        return -1;
    if (n == eciSampleRate && eci_is_speaking(in))
        return -1;              /* the rate cannot change while speaking; the buffer is kept */
    clarus_mutex_lock(&in->get_lock);
    in->param[n] = v;
    clarus_mutex_unlock(&in->get_lock);
    return n >= eciAudioFormatA && n <= eciAudioFormatD ? 0 : prev;
}
