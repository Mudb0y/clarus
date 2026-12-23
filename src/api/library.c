/*
 * api/library.c -- what the library says about itself: its version, its status codes, and the
 * languages and built-in voices of the build (include/clarus.h).
 *
 * The table of languages holds every language of the registry (lang/lang.h) that has a pack, with
 * its tags and names, from the first time it is asked for. A language's pack is opened the first
 * time the language itself is wanted (found by tag, spoken, its voices read): opening one costs
 * from a few milliseconds to over half a second (the pack is decompressed and its models checked),
 * so a program that speaks one language pays for that one only. Whether a language can be spoken
 * at all (clarus_core_probe: a skeleton language registered before its models exist cannot) is
 * known only once it is opened, so the list of clarus_language_count / clarus_language_get opens
 * every language. Once opened a language stays open for the life of the process; the records are
 * static, so the pointers handed out stay valid.
 */
#include <stdlib.h>
#include <string.h>

#include "api/api_int.h"

#include "base/thread.h"

/* ---- version, status, memory ------------------------------------------------------------------ */

/* Not STR: the kernel's MIPS headers (asm/mipsregs.h) have one of their own. */
#define VERSION_TEXT2(x) #x
#define VERSION_TEXT(x) VERSION_TEXT2(x)

uint32_t clarus_version(void)
{
    return CLARUS_VERSION;
}

const char *clarus_version_string(void)
{
    return VERSION_TEXT(CLARUS_VERSION_MAJOR) "." VERSION_TEXT(CLARUS_VERSION_MINOR) "."
           VERSION_TEXT(CLARUS_VERSION_PATCH);
}

const char *clarus_status_string(clarus_status status)
{
    switch (status) {
    case CLARUS_OK:                   return "success";
    case CLARUS_ERR_INVALID_ARGUMENT: return "an argument is missing, out of range or malformed";
    case CLARUS_ERR_OUT_OF_MEMORY:    return "out of memory";
    case CLARUS_ERR_UNSUPPORTED:      return "not available in this build";
    case CLARUS_ERR_BUSY:             return "not allowed while an utterance is open or from the engine's own handler";
    case CLARUS_ERR_CANCELLED:        return "the utterance was cancelled";
    case CLARUS_ERR_NOT_FOUND:        return "no such entry";
    case CLARUS_ERR_IO:               return "a file could not be read or written";
    case CLARUS_ERR_SYNTHESIS:        return "no part of the text could be spoken";
    case CLARUS_ERR_INTERNAL:         return "internal error";
    }
    return "unknown status";
}

void clarus_free(void *ptr)
{
    free(ptr);
}

clarus_status api_status(int rc)
{
    switch (rc) {
    case CLARUS_E_OK:        return CLARUS_OK;
    case CLARUS_E_NOMEM:     return CLARUS_ERR_OUT_OF_MEMORY;
    case CLARUS_E_ARG:       return CLARUS_ERR_INVALID_ARGUMENT;
    case CLARUS_E_STATE:     return CLARUS_ERR_BUSY;
    case CLARUS_E_CANCELLED: return CLARUS_ERR_CANCELLED;
    case CLARUS_E_NOSYS:     return CLARUS_ERR_UNSUPPORTED;
    case CLARUS_E_IO:        return CLARUS_ERR_IO;
    case CLARUS_E_DATA:
    case CLARUS_E_LIMIT:     return CLARUS_ERR_SYNTHESIS;
    default:                 return rc > 0 ? CLARUS_OK : CLARUS_ERR_INTERNAL;
    }
}

/* ---- the table of languages ------------------------------------------------------------------- */

/* What a compact tag of the registry is called. A language missing here (one added to the build
   later) gets a tag made from its compact one ("xxyy" -> "xx-YY") and that tag for its names. */
static const struct meta {
    char compact[5], tag[6], name[32], native[32];
} META[] = {
    { "enus", "en-US", "English (United States)",  "English (United States)" },
    { "engb", "en-GB", "English (United Kingdom)", "English (United Kingdom)" },
    { "dede", "de-DE", "German (Germany)",         "Deutsch (Deutschland)" },
    { "eses", "es-ES", "Spanish (Spain)",          "Espa\xc3\xb1ol (Espa\xc3\xb1" "a)" },
    { "esus", "es-MX", "Spanish (Mexico)",         "Espa\xc3\xb1ol (M\xc3\xa9xico)" },
    { "frfr", "fr-FR", "French (France)",          "Fran\xc3\xa7" "ais (France)" },
    { "frca", "fr-CA", "French (Canada)",          "Fran\xc3\xa7" "ais (Canada)" },
    { "itit", "it-IT", "Italian (Italy)",          "Italiano (Italia)" },
    { "plpl", "pl-PL", "Polish (Poland)",          "Polski (Polska)" },
    { "jajp", "ja-JP", "Japanese (Japan)",         "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e (\xe6\x97\xa5\xe6\x9c\xac)" },
    { "fifi", "fi-FI", "Finnish (Finland)",        "Suomi (Suomi)" },
    { "ptbr", "pt-BR", "Portuguese (Brazil)",      "Portugu\xc3\xaas (Brasil)" },
    { "kokr", "ko-KR", "Korean (South Korea)",     "\xed\x95\x9c\xea\xb5\xad\xec\x96\xb4 (\xeb\x8c\x80\xed\x95\x9c\xeb\xaf\xbc\xea\xb5\xad)" },
    { "zhcn", "zh-CN", "Chinese (China)",          "\xe4\xb8\xad\xe6\x96\x87 (\xe4\xb8\xad\xe5\x9b\xbd)" },
    { "zhtw", "zh-TW", "Chinese (Taiwan)",         "\xe4\xb8\xad\xe6\x96\x87 (\xe5\x8f\xb0\xe7\x81\xa3)" },
};

/* The built-in voices: the same eight in every language, each with the language's own values. */
static const struct { char id[18], name[18]; } VOICES[API_VOICES] = {
    { "adult-male-1",     "Adult Male 1" },
    { "adult-female-1",   "Adult Female 1" },
    { "child-1",          "Child 1" },
    { "adult-male-2",     "Adult Male 2" },
    { "adult-male-3",     "Adult Male 3" },
    { "adult-female-2",   "Adult Female 2" },
    { "elderly-female-1", "Elderly Female 1" },
    { "elderly-male-1",   "Elderly Male 1" },
};

enum { MAX_LANGS = 64 };

static api_lang     g_lang[MAX_LANGS];      /* the registry's languages with a pack, in its order   */
static size_t       g_nlang;
static atomic_int   g_state[MAX_LANGS];     /* 0 not opened yet, 1 speakable, -1 not                */
static atomic_int   g_built;                /* g_lang is filled                                     */
static const api_lang *g_list[MAX_LANGS];   /* the speakable ones, once every one has been opened   */
static size_t       g_nlist;
static atomic_int   g_listed;
static clarus_mutex g_lock = CLARUS_MUTEX_INIT(g_lock);

/* What is known of a language without opening its pack: its tags and names. */
static void name(api_lang *l, const clarus_lang *lang)
{
    const struct meta *m = NULL;

    for (size_t i = 0; i < CLARUS_COUNT(META); i++)
        if (strcmp(META[i].compact, lang->tag) == 0)
            m = &META[i];
    l->lang = lang;
    l->id = lang->id;
    if (m != NULL) {
        l->pub.tag = m->tag;
        l->pub.name = m->name;
        l->pub.native_name = m->native;
    } else {
        size_t n = strlen(lang->tag);

        if (n > sizeof l->tag - 2)
            n = sizeof l->tag - 2;
        for (size_t i = 0, o = 0; i < n; i++) {
            char c = lang->tag[i];

            if (i == 2 && n > 2)
                l->tag[o++] = '-';
            l->tag[o++] = i >= 2 && c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
        }
        l->pub.tag = l->pub.name = l->pub.native_name = l->tag;
    }
    l->pub.voice_count = API_VOICES;
}

/* What the opened pack says: the lineage and the eight voices' values. */
static void fill(api_lang *l)
{
    l->later = (l->data.inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0;
    for (int k = 0; k < API_VOICES; k++) {
        clarus_voice *v = &l->voice[k];
        const int16_t *p = l->data.presets->reported[k].v;

        v->language = &l->pub;
        v->index = (size_t)k;
        v->id = VOICES[k].id;
        v->name = VOICES[k].name;
        v->gender = p[0];
        v->head_size = p[1];
        v->pitch = p[2];
        v->pitch_range = p[3];
        v->roughness = p[4];
        v->breathiness = p[5];
        v->rate = p[6];
        v->volume = p[7];
    }
}

static void build(void)
{
    if (atomic_load_explicit(&g_built, memory_order_acquire))
        return;
    clarus_mutex_lock(&g_lock);
    if (!atomic_load_explicit(&g_built, memory_order_relaxed)) {
        size_t n = 0;

        for (int i = 0; i < clarus_lang_count() && n < MAX_LANGS; i++) {
            const clarus_lang *lang = clarus_lang_at(i);

            if (lang == NULL || lang->pack == NULL || lang->pack_size == NULL)
                continue;
            name(&g_lang[n++], lang);
        }
        g_nlang = n;
        atomic_store_explicit(&g_built, 1, memory_order_release);
    }
    clarus_mutex_unlock(&g_lock);
}

/* Opens the language the first time it is wanted; true if it can be spoken. */
static bool ready(const api_lang *cl)
{
    size_t i = (size_t)(cl - g_lang);
    api_lang *l = &g_lang[i];
    int s = atomic_load_explicit(&g_state[i], memory_order_acquire);

    if (s != 0)
        return s > 0;
    clarus_mutex_lock(&g_lock);
    s = atomic_load_explicit(&g_state[i], memory_order_relaxed);
    if (s == 0) {
        s = clarus_core_probe(l->id) == 0 &&
            clarus_langdata_open(&l->data, l->lang->pack, *l->lang->pack_size, NULL, NULL) == 0 &&
            l->data.inv.facts != NULL && l->data.presets != NULL ? 1 : -1;
        if (s > 0)
            fill(l);
        atomic_store_explicit(&g_state[i], s, memory_order_release);
    }
    clarus_mutex_unlock(&g_lock);
    return s > 0;
}

/* Every language opened, and the list of the speakable ones made. */
static void list_all(void)
{
    if (atomic_load_explicit(&g_listed, memory_order_acquire))
        return;
    build();
    for (size_t i = 0; i < g_nlang; i++)
        (void)ready(&g_lang[i]);
    clarus_mutex_lock(&g_lock);
    if (!atomic_load_explicit(&g_listed, memory_order_relaxed)) {
        size_t n = 0;

        for (size_t i = 0; i < g_nlang; i++)
            if (atomic_load_explicit(&g_state[i], memory_order_relaxed) > 0)
                g_list[n++] = &g_lang[i];
        g_nlist = n;
        atomic_store_explicit(&g_listed, 1, memory_order_release);
    }
    clarus_mutex_unlock(&g_lock);
}

size_t api_lang_count(void)
{
    list_all();
    return g_nlist;
}

const api_lang *api_lang_at(size_t i)
{
    list_all();
    return i < g_nlist ? g_list[i] : NULL;
}

size_t api_lang_ids(uint32_t *ids, size_t cap)
{
    size_t n = 0;

    build();
    for (size_t i = 0; i < g_nlang && n < cap; i++)
        if (atomic_load_explicit(&g_state[i], memory_order_acquire) >= 0)
            ids[n++] = g_lang[i].id;
    return n;
}

const api_lang *api_lang_of(const clarus_language *pub)
{
    build();
    for (size_t i = 0; i < g_nlang; i++)
        if (&g_lang[i].pub == pub)
            return ready(&g_lang[i]) ? &g_lang[i] : NULL;
    return NULL;
}

const api_lang *api_lang_by_id(uint32_t id)
{
    build();
    id &= 0xFFFF00FFu;
    for (size_t i = 0; i < g_nlang; i++)
        if (g_lang[i].id == id)
            return ready(&g_lang[i]) ? &g_lang[i] : NULL;
    return NULL;
}

/* ---- finding a language by tag ---------------------------------------------------------------- */

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static bool ieq(const char *a, const char *b)
{
    while (*a != 0 && lower((unsigned char)*a) == lower((unsigned char)*b)) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

/* The first language whose tag is `tag`, ignoring case. */
static const api_lang *by_tag(const char *tag)
{
    for (size_t i = 0; i < g_nlang; i++)
        if ((ieq(g_lang[i].pub.tag, tag) || ieq(g_lang[i].lang->tag, tag)) && ready(&g_lang[i]))
            return &g_lang[i];
    return NULL;
}

/* The default language: the first of the build that can be spoken. */
static const api_lang *first(void)
{
    for (size_t i = 0; i < g_nlang; i++)
        if (ready(&g_lang[i]))
            return &g_lang[i];
    return NULL;
}

/* Regional variants and scripts that have a nearest relative in the build. */
static const struct { char from[8], to[6]; } RELATIVES[] = {
    { "en-AU", "en-GB" }, { "en-NZ", "en-GB" }, { "en-IE", "en-GB" }, { "en-IN", "en-GB" },
    { "en-ZA", "en-GB" }, { "en-UK", "en-GB" }, { "en-SG", "en-GB" }, { "en-HK", "en-GB" },
    { "en-CA", "en-US" },
    { "es-419", "es-MX" }, { "es-US", "es-MX" }, { "es-AR", "es-MX" }, { "es-CO", "es-MX" },
    { "es-CL", "es-MX" }, { "es-PE", "es-MX" }, { "es-VE", "es-MX" }, { "es-EC", "es-MX" },
    { "es-GT", "es-MX" }, { "es-CU", "es-MX" }, { "es-BO", "es-MX" }, { "es-DO", "es-MX" },
    { "es-HN", "es-MX" }, { "es-PY", "es-MX" }, { "es-SV", "es-MX" }, { "es-NI", "es-MX" },
    { "es-CR", "es-MX" }, { "es-PR", "es-MX" }, { "es-PA", "es-MX" }, { "es-UY", "es-MX" },
    { "fr-BE", "fr-FR" }, { "fr-CH", "fr-FR" }, { "fr-LU", "fr-FR" },
    { "de-AT", "de-DE" }, { "de-CH", "de-DE" }, { "de-LU", "de-DE" }, { "de-LI", "de-DE" },
    { "it-CH", "it-IT" }, { "pt-PT", "pt-BR" },
    { "zh-HK", "zh-TW" }, { "zh-MO", "zh-TW" }, { "zh-Hant", "zh-TW" }, { "zh-Hans", "zh-CN" },
    { "zh-SG", "zh-CN" }, { "cmn", "zh-CN" }, { "yue", "zh-TW" },
};

const api_lang *api_lang_find(const char *tag)
{
    char norm[32], primary[16];
    size_t n = 0, p = 0;
    const api_lang *l;

    build();
    if (tag == NULL || *tag == 0)
        return first();
    /* "de_DE.UTF-8@euro" -> "de-DE" */
    for (const char *c = tag; *c != 0 && *c != '.' && *c != '@'; c++) {
        if (n + 1 >= sizeof norm)
            return NULL;
        norm[n++] = *c == '_' ? '-' : *c;
    }
    norm[n] = 0;
    if (n == 0)
        return first();
    if ((l = by_tag(norm)) != NULL)
        return l;
    for (size_t i = 0; i < CLARUS_COUNT(RELATIVES); i++) {
        size_t fl = strlen(RELATIVES[i].from);

        /* "zh-Hant-HK" begins with "zh-Hant", which is enough */
        if (n >= fl && (norm[fl] == 0 || norm[fl] == '-')) {
            char head[32];

            memcpy(head, norm, fl);
            head[fl] = 0;
            if (ieq(head, RELATIVES[i].from) && (l = by_tag(RELATIVES[i].to)) != NULL)
                return l;
        }
    }
    while (norm[p] != 0 && norm[p] != '-' && p + 1 < sizeof primary) {
        primary[p] = norm[p];
        p++;
    }
    primary[p] = 0;
    if (p < 2)
        return NULL;
    for (size_t i = 0; i < g_nlang; i++) {
        const char *t = g_lang[i].pub.tag;
        char head[16];
        size_t k = 0;

        while (t[k] != 0 && t[k] != '-' && k + 1 < sizeof head) {
            head[k] = t[k];
            k++;
        }
        head[k] = 0;
        if (ieq(head, primary) && ready(&g_lang[i]))
            return &g_lang[i];
    }
    return NULL;
}

/* ---- the published functions ------------------------------------------------------------------ */

size_t clarus_language_count(void)
{
    return api_lang_count();
}

const clarus_language *clarus_language_get(size_t index)
{
    const api_lang *l = api_lang_at(index);

    return l != NULL ? &l->pub : NULL;
}

const clarus_language *clarus_language_find(const char *tag)
{
    const api_lang *l = api_lang_find(tag);

    return l != NULL ? &l->pub : NULL;
}

const clarus_voice *clarus_language_voice(const clarus_language *language, size_t index)
{
    const api_lang *l = api_lang_of(language);

    return l != NULL && index < API_VOICES ? &l->voice[index] : NULL;
}

const clarus_voice *clarus_language_find_voice(const clarus_language *language, const char *id_or_name)
{
    const api_lang *l = api_lang_of(language);

    if (l == NULL || id_or_name == NULL)
        return NULL;
    for (int k = 0; k < API_VOICES; k++)
        if (ieq(l->voice[k].id, id_or_name) || ieq(l->voice[k].name, id_or_name))
            return &l->voice[k];
    return NULL;
}

clarus_status clarus_param_range(clarus_param param, int32_t *min, int32_t *max)
{
    int32_t lo = 0, hi;

    switch (param) {
    case CLARUS_PARAM_GENDER:             hi = 1; break;
    case CLARUS_PARAM_HEAD_SIZE:
    case CLARUS_PARAM_PITCH:
    case CLARUS_PARAM_PITCH_RANGE:
    case CLARUS_PARAM_ROUGHNESS:
    case CLARUS_PARAM_BREATHINESS:
    case CLARUS_PARAM_VOLUME:             hi = 100; break;
    case CLARUS_PARAM_RATE:               hi = 250; break;
    case CLARUS_PARAM_TEXT_MODE:          hi = CLARUS_TEXT_PHONETIC; break;
    case CLARUS_PARAM_READ_YEARS:
    case CLARUS_PARAM_ABBREVIATIONS:
    case CLARUS_PARAM_BUILTIN_DICTIONARY:
    case CLARUS_PARAM_PHONEME_EVENTS:     hi = 1; break;
    case CLARUS_PARAM_CLARITY:            hi = 2; break;
    case CLARUS_PARAM_SAMPLE_RATE:        lo = 8000; hi = 48000; break;
    case CLARUS_PARAM_SAMPLE_FORMAT:      hi = CLARUS_FORMAT_F32; break;
    case CLARUS_PARAM_WIDEBAND:           hi = 1; break;
    default:                              return CLARUS_ERR_INVALID_ARGUMENT;
    }
    if (min != NULL)
        *min = lo;
    if (max != NULL)
        *max = hi;
    return CLARUS_OK;
}
