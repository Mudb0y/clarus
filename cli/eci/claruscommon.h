/*
 * cli/claruscommon.h -- what clarus and clarus-events share: the option values, the language names, the
 * conversion of UTF-8 text to the language's bytes, the wave file. Header only, because every
 * each source in cli/ is a program of its own. Uses the published interface (include/eci.h) and nothing else.
 * (The Windows-1252 mapping of 0x80..0x9F follows the standard code page.)
 */
#ifndef CLARUSCOMMON_H
#define CLARUSCOMMON_H

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eci.h"

#ifdef _WIN32
#  include <io.h>
#  include <fcntl.h>
#  define clarus_isatty(f) _isatty(_fileno(f))
#else
#  include <unistd.h>
#  define clarus_isatty(f) isatty(fileno(f))
#endif

/* ---- the status of an instance --------------------------------------------------------------- */

/* Ask the library to track synthesis status: eciProgStatus returns 0 unless CLARUS_ECI_STATUS=1 is
 * set, in which case ECI_SYNTHESIZINGERROR is reported when an utterance yields no speakable unit
 * (see src/eci/api.c). Called before the first instance is created. */
static inline void clarus_want_status(void)
{
#if defined(_WIN32)
    (void)_putenv("CLARUS_ECI_STATUS=1");
#elif defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200112L
    (void)setenv("CLARUS_ECI_STATUS", "1", 1);
#endif                          /* (a test that includes this header without POSIX: nothing) */
}

/* ---- numbers -------------------------------------------------------------------------------- */

/* A whole non-negative decimal number, or false. */
static inline int clarus_number(const char *s, int *out)
{
    char *end;
    long v;
    if (s == NULL || *s < '0' || *s > '9')
        return 0;
    errno = 0;
    v = strtol(s, &end, 10);
    if (errno != 0 || *end != '\0' || v > INT_MAX)
        return 0;
    *out = (int)v;
    return 1;
}

/* ---- languages -------------------------------------------------------------------------------
 * Short tags are CLI shorthand; IDs and constant names are from include/eci.h.
 * eciGetAvailableLanguages reports which languages the current build provides. */

typedef struct { const char *tag; unsigned id; const char *name; const char *text; } clarus_lang;

static const clarus_lang clarus_langs[] = {
    { "enus", 0x00010000u, "eciGeneralAmericanEnglish", "US English" },
    { "engb", 0x00010001u, "eciBritishEnglish",         "British English" },
    { "dede", 0x00040000u, "eciStandardGerman",         "German" },
    { "eses", 0x00020000u, "eciCastilianSpanish",       "Castilian Spanish" },
    { "esus", 0x00020001u, "eciMexicanSpanish",         "Mexican Spanish" },
    { "frfr", 0x00030000u, "eciStandardFrench",         "French" },
    { "frca", 0x00030001u, "eciCanadianFrench",         "Canadian French" },
    { "itit", 0x00050000u, "eciStandardItalian",        "Italian" },
    { "plpl", 0x00110000u, "eciStandardPolish",         "Polish" },
    { "jajp", 0x00080000u, "eciStandardJapanese",       "Japanese" },
    { "fifi", 0x00090000u, "eciStandardFinnish",        "Finnish" },
    { "ptbr", 0x00070000u, "eciBrazilianPortuguese",    "Brazilian Portuguese" },
    { "kokr", 0x000A0000u, "eciStandardKorean",         "Korean" },
    { "zhcn", 0x00060000u, "eciMandarinChinese",        "Mandarin Chinese" },
    { "zhtw", 0x00060001u, "eciTaiwaneseMandarin",      "Taiwanese Mandarin" },
};
#define CLARUS_NLANGS ((int)(sizeof clarus_langs / sizeof clarus_langs[0]))

static inline const clarus_lang *clarus_lang_of_id(unsigned id)
{
    for (int i = 0; i < CLARUS_NLANGS; i++)
        if (clarus_langs[i].id == id)
            return &clarus_langs[i];
    return NULL;
}

/* A tag, a published constant's name, or a number (decimal or 0x hexadecimal). */
static inline int clarus_parse_lang(const char *s, unsigned *id)
{
    char *end;
    unsigned long v;
    for (int i = 0; i < CLARUS_NLANGS; i++)
        if (strcmp(s, clarus_langs[i].tag) == 0 || strcmp(s, clarus_langs[i].name) == 0) {
            *id = clarus_langs[i].id;
            return 1;
        }
    if (*s < '0' || *s > '9')
        return 0;
    errno = 0;
    v = strtoul(s, &end, 0);
    if (errno != 0 || *end != '\0' || v > 0xFFFFFFFFul)
        return 0;
    *id = (unsigned)v;
    return 1;
}

/* "-L list": one line a language of the library, in the library's order. */
static inline int clarus_list_languages(void)
{
    ECILanguageDialect ids[64];
    int n = 64;
    if (eciGetAvailableLanguages(ids, &n) != 0)
        return 1;
    for (int i = 0; i < n; i++) {
        const clarus_lang *l = clarus_lang_of_id((unsigned)ids[i]);
        if (l != NULL)
            printf("%s\t0x%08x\t%s\t%s\n", l->tag, (unsigned)ids[i], l->name, l->text);
        else
            printf("-\t0x%08x\t-\t-\n", (unsigned)ids[i]);
    }
    return 0;
}

/* ---- UTF-8 to native language bytes -------------------------------------------------------- */

/* Decode one well-formed UTF-8 sequence at s (n bytes left): its length, or 0 when it is not well
 * formed (overlong, surrogate, beyond U+10FFFF, truncated). */
static inline int clarus_utf8_decode(const unsigned char *s, size_t n, uint32_t *cp)
{
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    if (s[0] >= 0xC2 && s[0] <= 0xDF && n >= 2 && (s[1] & 0xC0) == 0x80) {
        *cp = (uint32_t)(s[0] & 0x1F) << 6 | (s[1] & 0x3F);
        return 2;
    }
    if (s[0] >= 0xE0 && s[0] <= 0xEF && n >= 3 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        uint32_t c = (uint32_t)(s[0] & 0x0F) << 12 | (uint32_t)(s[1] & 0x3F) << 6 | (s[2] & 0x3F);
        if (c < 0x800 || (c >= 0xD800 && c <= 0xDFFF))
            return 0;
        *cp = c;
        return 3;
    }
    if (s[0] >= 0xF0 && s[0] <= 0xF4 && n >= 4 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 &&
        (s[3] & 0xC0) == 0x80) {
        uint32_t c = (uint32_t)(s[0] & 0x07) << 18 | (uint32_t)(s[1] & 0x3F) << 12 |
                     (uint32_t)(s[2] & 0x3F) << 6 | (s[3] & 0x3F);
        if (c < 0x10000 || c > 0x10FFFF)
            return 0;
        *cp = c;
        return 4;
    }
    return 0;
}

/* Windows-1252 byte of a character, or -1. 0x80 to 0x9F are the published code page's. */
static inline int clarus_cp1252(uint32_t cp)
{
    static const uint16_t hi[32] = {
        0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039,
        0x0152, 0, 0x017D, 0, 0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC,
        0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178 };
    if (cp < 0x80 || (cp >= 0xA0 && cp <= 0xFF))
        return (int)cp;
    for (int i = 0; i < 32; i++)
        if (hi[i] != 0 && hi[i] == cp)
            return 0x80 + i;
    return -1;
}

/* Encoding conversion for a language: 1 Windows-1252; 0 pass-through. Polish uses UTF-8 natively
 * and Japanese uses Shift-JIS, so their input bytes are passed through untouched. */
static inline int clarus_lang_wants_cp1252(unsigned id)
{
    switch (id >> 16) {
    case 1: case 2: case 3: case 4: case 5: case 7: case 9: return 1;
    default: return 0;
    }
}

/* Map common non-CP1252 Unicode characters (dashes, Greek mu, bullets, English arrows/math) to
 * CP1252 bytes or spoken words. Returns 1 if mapped, 0 otherwise. */
static inline int clarus_unicode_map(uint32_t cp, unsigned lang, int *byte_out, const char **word_out)
{
    *byte_out = -1;
    *word_out = NULL;
    switch (cp) {
    case 0x2212: case 0x2010: case 0x2011: *byte_out = '-'; return 1;
    case 0x2012: *byte_out = 0x96; return 1;
    case 0x2015: *byte_out = 0x97; return 1;
    case 0x03BC: *byte_out = 0xB5; return 1;
    case 0x25E6: case 0x25AA: case 0x25AB: case 0x2023:
    case 0x25CF: case 0x25CB: case 0x25A0: case 0x25A1: *byte_out = 0x95; return 1;
    case 0x2007: case 0x2008: case 0x2009: case 0x200A: case 0x202F: *byte_out = ' '; return 1;
    default: break;
    }
    if ((lang >> 16) != 1)
        return 0;
    switch (cp) {
    case 0x2190: *word_out = "left arrow"; return 1;
    case 0x2191: *word_out = "up arrow"; return 1;
    case 0x2192: *word_out = "right arrow"; return 1;
    case 0x2193: *word_out = "down arrow"; return 1;
    case 0x21D2: *word_out = "implies"; return 1;
    case 0x2260: *word_out = "not equal to"; return 1;
    case 0x2264: *word_out = "less than or equal to"; return 1;
    case 0x2265: *word_out = "greater than or equal to"; return 1;
    case 0x2248: *word_out = "approximately"; return 1;
    case 0x221E: *word_out = "infinity"; return 1;
    default: return 0;
    }
}

static inline int clarus_out_put(char **out, size_t *o, size_t *cap, const char *p, size_t n)
{
    if (*o + n + 1 > *cap) {
        size_t ncap = *cap ? *cap : 64;
        char *nb;
        while (ncap < *o + n + 1)
            ncap *= 2;
        nb = realloc(*out, ncap);
        if (nb == NULL)
            return 0;
        *out = nb;
        *cap = ncap;
    }
    memcpy(*out + *o, p, n);
    *o += n;
    (*out)[*o] = '\0';
    return 1;
}

static inline char *clarus_copy_raw(const char *text, size_t len)
{
    char *out = malloc(len + 1);
    if (out == NULL)
        return NULL;
    memcpy(out, text, len);
    out[len] = '\0';
    return out;
}

static inline char *clarus_recode_impl(const char *text, size_t len, unsigned lang, int strict)
{
    size_t cap = len + 1, o = 0, i = 0;
    char *out;
    int ascii = 1;

    for (i = 0; i < len; i++)
        if ((unsigned char)text[i] >= 0x80) { ascii = 0; break; }
    if (ascii || !clarus_lang_wants_cp1252(lang))
        return clarus_copy_raw(text, len);
    out = malloc(cap);
    if (out == NULL)
        return NULL;
    out[0] = '\0';
    for (i = 0; i < len;) {
        uint32_t cp;
        int n, b;
        if ((unsigned char)text[i] < 0x80) {
            if (!clarus_out_put(&out, &o, &cap, text + i, 1)) { free(out); return NULL; }
            i++;
            continue;
        }
        n = clarus_utf8_decode((const unsigned char *)text + i, len - i, &cp);
        if (n == 0) {                   /* malformed UTF-8 or raw CP1252: pass through unchanged */
            free(out);
            return clarus_copy_raw(text, len);
        }
        b = clarus_cp1252(cp);
        if (b >= 0) {
            char c = (char)b;
            if (!clarus_out_put(&out, &o, &cap, &c, 1)) { free(out); return NULL; }
        } else {
            int mb = -1;
            const char *mw = NULL;
            if (clarus_unicode_map(cp, lang, &mb, &mw)) {
                if (mb >= 0) {
                    char c = (char)mb;
                    if (!clarus_out_put(&out, &o, &cap, &c, 1)) { free(out); return NULL; }
                } else if (mw != NULL) {
                    if (o > 0 && strchr(" \t\n\r([\"", out[o - 1]) == NULL)
                        if (!clarus_out_put(&out, &o, &cap, " ", 1)) { free(out); return NULL; }
                    if (!clarus_out_put(&out, &o, &cap, mw, strlen(mw))) { free(out); return NULL; }
                    if (i + (size_t)n < len && strchr(" \t\n\r.,;:!?)]\"", text[i + (size_t)n]) == NULL)
                        if (!clarus_out_put(&out, &o, &cap, " ", 1)) { free(out); return NULL; }
                }
            } else if (strict) {
                free(out);
                return clarus_copy_raw(text, len);
            } else {
                char sp = ' ';
                if (!clarus_out_put(&out, &o, &cap, &sp, 1)) { free(out); return NULL; }
            }
        }
        i += (size_t)n;
    }
    out[o] = '\0';
    return out;
}

/* The bytes to hand to eciAddText for text that is in the caller's encoding: text that is well
 * formed UTF-8 and wholly representable (after Unicode normalization) is converted, anything else
 * is passed through as it is. The result is malloc'ed. */
static inline char *clarus_recode(const char *text, size_t len, unsigned lang)
{
    return clarus_recode_impl(text, len, lang, 1);
}

/* Lossy CLI variant: well-formed UTF-8 never aborts into raw UTF-8 mojibake on unmapped
 * codepoints; unmapped valid codepoints fall back to spaces. Malformed/raw CP1252 passes through. */
static inline char *clarus_recode_text(const char *text, size_t len, unsigned lang)
{
    return clarus_recode_impl(text, len, lang, 0);
}

/* ---- text input ----------------------------------------------------------------------------- */

/* The whole of a stream, malloc'ed, length in *len; NULL on failure. */
static inline char *clarus_slurp(FILE *f, size_t *len)
{
    size_t cap = 4096, n = 0;
    char *b = malloc(cap);
    if (b == NULL)
        return NULL;
    for (;;) {
        size_t r = fread(b + n, 1, cap - n, f);
        n += r;
        if (n < cap)
            break;
        cap *= 2;
        {
            char *nb = realloc(b, cap);
            if (nb == NULL) { free(b); return NULL; }
            b = nb;
        }
    }
    if (ferror(f)) { free(b); return NULL; }
    b[n] = '\0';
    *len = n;
    return b;
}

static inline char *clarus_slurp_file(const char *path, size_t *len)
{
    FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "rb");
    char *b;
    if (f == NULL)
        return NULL;
    b = clarus_slurp(f, len);
    if (f != stdin)
        fclose(f);
    return b;
}

/* ---- the wave file -------------------------------------------------------------------------- */

typedef struct { short *s; size_t n, cap; } clarus_samples;

static inline int clarus_samples_add(clarus_samples *w, const short *p, size_t n)
{
    if (w->n + n > w->cap) {
        size_t cap = w->cap ? w->cap : 65536;
        short *ns;
        while (cap < w->n + n)
            cap *= 2;
        ns = realloc(w->s, cap * sizeof *ns);
        if (ns == NULL)
            return 0;
        w->s = ns;
        w->cap = cap;
    }
    memcpy(w->s + w->n, p, n * sizeof *p);
    w->n += n;
    return 1;
}

/* The rate the instance is at, in hertz: parameter 5 is an index 0 to 6 or hertz itself. */
static inline int clarus_rate_hz(int p)
{
    static const int hz[7] = { 8000, 11025, 22050, 16000, 32000, 44100, 48000 };
    return p >= 0 && p <= 6 ? hz[p] : p;
}

static inline void clarus_put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

/* A canonical 44-byte header, then the samples as signed sixteen-bit little endian. */
static inline int clarus_write_wav(FILE *f, const clarus_samples *w, int rate)
{
    unsigned char h[44];
    uint32_t bytes = (uint32_t)(w->n * 2);
    memcpy(h, "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\0\0\0\0\0\0\0\0\x02\0\x10\0data\0\0\0", 44);
    clarus_put32(h + 4, 36 + bytes);
    clarus_put32(h + 24, (uint32_t)rate);
    clarus_put32(h + 28, (uint32_t)rate * 2);
    clarus_put32(h + 40, bytes);
    if (fwrite(h, 1, 44, f) != 44)
        return 0;
    for (size_t i = 0; i < w->n; i++) {
        unsigned char b[2];
        b[0] = (unsigned char)(w->s[i] & 0xFF);
        b[1] = (unsigned char)((unsigned short)w->s[i] >> 8);
        if (fwrite(b, 1, 2, f) != 2)
            return 0;
    }
    return fflush(f) == 0;
}

/* Open the place the wave goes: a file, or standard output for "-" or no name. */
static inline FILE *clarus_open_out(const char *path)
{
    if (path == NULL || strcmp(path, "-") == 0) {
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        return stdout;
    }
    return fopen(path, "wb");
}

/* ---- the settings both programs take ---------------------------------------------------------- */

typedef struct {
    unsigned lang; int have_lang;
    int annot, real;
    int rate;                               /* -1: not given */
    int clarity;                            /* -1: not given, else 0..2 */
    int voice;                              /* 0: not given, else 1 to 8 */
    int vp[eciNumVoiceParams];              /* -1: not given */
} clarus_settings;

static inline void clarus_settings_init(clarus_settings *st)
{
    memset(st, 0, sizeof *st);
    st->rate = -1;
    st->clarity = -1;
    for (int k = 0; k < eciNumVoiceParams; k++)
        st->vp[k] = -1;
}

/* One of the options both programs take, if argv[*i] is one: 1 taken (and *i moved past its
 * argument), 0 not one of these, -1 a bad value (already reported on standard error). */
static inline int clarus_take_option(clarus_settings *st, const char *prog, int argc, char **argv, int *i)
{
    const char *a = argv[*i];
    int v;
    if (a[0] != '-' || a[1] == '\0' || a[2] != '\0')
        return 0;
    switch (a[1]) {
    case 'A': st->annot = 1; return 1;
    case 'r': st->real = 1; return 1;
    case 'L': case 'v': case 's': case 'p': case 'P': case 'V': case 'R': case 'C': break;
    default: return 0;
    }
    if (*i + 1 >= argc) {
        fprintf(stderr, "%s: option %s needs a value\n", prog, a);
        return -1;
    }
    {
        const char *arg = argv[++*i];
        if (a[1] == 'L') {
            if (!clarus_parse_lang(arg, &st->lang)) {
                fprintf(stderr, "%s: unknown language %s (-L list lists them)\n", prog, arg);
                return -1;
            }
            st->have_lang = 1;
            return 1;
        }
        if (!clarus_number(arg, &v)) {
            fprintf(stderr, "%s: option %s wants a whole number, not '%s'\n", prog, a, arg);
            return -1;
        }
        switch (a[1]) {
        case 'v':
            if (v < 1 || v > ECI_PRESET_VOICES) {
                fprintf(stderr, "%s: -v wants a preset from 1 to %d\n", prog, ECI_PRESET_VOICES);
                return -1;
            }
            st->voice = v;
            break;
        case 's': st->vp[eciSpeed] = v; break;
        case 'p': st->vp[eciPitchBaseline] = v; break;
        case 'P': st->vp[eciPitchFluctuation] = v; break;
        case 'V': st->vp[eciVolume] = v; break;
        case 'R': st->rate = v; break;
        case 'C':
            if (v < 0 || v > 2) {
                fprintf(stderr, "%s: -C wants a clarity level from 0 to 2\n", prog);
                return -1;
            }
            st->clarity = v;
            break;
        }
    }
    return 1;
}

/* Make the instance and apply the settings in canonical order: language, annotations, real-world
 * units, preset, then voice parameters in ascending index order.
 * Output buffer, callback, and sample rate are set by the caller afterwards. Returns NULL on error. */
static inline ECIHand clarus_make(const clarus_settings *st, const char *prog)
{
    ECIHand h = st->have_lang ? eciNewEx((ECILanguageDialect)st->lang) : eciNew();
    if (h == NULL_ECI_HAND) {
        if (st->have_lang)
            fprintf(stderr, "%s: the engine cannot speak language 0x%08x here\n", prog, st->lang);
        else
            fprintf(stderr, "%s: the engine cannot make an instance\n", prog);
        return NULL_ECI_HAND;
    }
    if (st->annot && eciSetParam(h, eciInputType, 1) < 0) goto refused;
    if (st->real && eciSetParam(h, eciRealWorldUnits, 1) < 0) goto refused;
    if (st->clarity >= 0 && eciSetParam(h, eciClarity, st->clarity) < 0) goto refused;
    if (st->voice && !eciCopyVoice(h, st->voice, 0)) goto refused;
    for (int k = 0; k < eciNumVoiceParams; k++)
        if (st->vp[k] >= 0 && eciSetVoiceParam(h, 0, (ECIVoiceParam)k, st->vp[k]) < 0) {
            fprintf(stderr, "%s: the engine refused voice parameter %d = %d\n", prog, k, st->vp[k]);
            eciDelete(h);
            return NULL_ECI_HAND;
        }
    return h;
refused:
    fprintf(stderr, "%s: the engine refused a setting\n", prog);
    eciDelete(h);
    return NULL_ECI_HAND;
}

/* The language the instance speaks, for the conversion of text. */
static inline unsigned clarus_lang_in_force(ECIHand h, const clarus_settings *st)
{
    if (st->have_lang)
        return st->lang;
    return (unsigned)eciGetParam(h, eciLanguageDialect) & 0xFFFF00FFu;
}

#endif /* CLARUSCOMMON_H */
