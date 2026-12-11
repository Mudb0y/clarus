/*
 * sd_clarus -- an output module of Speech Dispatcher over this engine's published interface.
 *
 * Speech Dispatcher starts the program as `sd_clarus CONFIGFILE` and speaks to it on standard input
 * and output (its module protocol); this file supplies what that module library asks of a module
 * (module_init, module_speak_sync, module_stop ...) and nothing of the engine's insides: it calls
 * include/eci.h and libeci, as cli/ does. The samples go back to the server as audio events of the
 * protocol (module_tts_output_server), never to a sound device.
 *
 * One engine instance lives from module_init to module_close. A message is spoken synchronously:
 * module_speak_sync adds the text and the marks, then polls eciSpeaking, which delivers the
 * engine's callbacks on this thread, and between polls calls module_process so that a STOP or PAUSE
 * is seen within a millisecond or two. Nothing here runs on a second thread.
 *
 * Settings of the server (rate, pitch ...) are read when a message starts. How they map onto the
 * engine is in docs/speech-dispatcher.md; the maps are the functions scale_* below.
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include <spd_module_main.h>        /* the installed header of Speech Dispatcher's module library */

#include "eci.h"

#define NAME_LEN 64
#define MAXLANG 16

/* ---- the tables of this file ----------------------------------------------------------------- */

/* The engine's languages as the server names them (RFC 1766 tags), in the order the engine's own
   list uses; the library's list says which of them this build holds. */
static const struct { const char *tag; unsigned id; } lang_tags[] = {
    { "en-US", 0x00010000u }, { "en-GB", 0x00010001u }, { "de-DE", 0x00040000u },
    { "es-ES", 0x00020000u }, { "es-MX", 0x00020001u }, { "fr-FR", 0x00030000u },
    { "fr-CA", 0x00030001u }, { "it-IT", 0x00050000u }, { "pl-PL", 0x00110000u },
    { "ja-JP", 0x00080000u }, { "fi-FI", 0x00090000u }, { "pt-BR", 0x00070000u },
    { "ko-KR", 0x000A0000u }, { "zh-CN", 0x00060000u }, { "zh-TW", 0x00060001u },
};
#define NTAGS ((int)(sizeof lang_tags / sizeof lang_tags[0]))

/* The preset voices' names slugged for the voice list (matching the 8 ECI presets), and the preset
   each of the server's voice types stands for. */
static const char *const preset_slug[ECI_PRESET_VOICES] = {
    "adult-male-1", "adult-female-1", "child-1", "adult-male-2",
    "adult-male-3", "adult-female-2", "elderly-female-1", "elderly-male-1",
};
static const struct { const char *name; int preset; } voice_types[] = {
    { "male1", 1 }, { "male2", 4 }, { "male3", 5 }, { "female1", 2 }, { "female2", 6 },
    { "female3", 7 }, { "child_male", 3 }, { "child_female", 3 },
};

/* The two words the module itself has to say, by the language's primary subtag. */
static const struct { const char *lang, *capital, *space; } words[] = {
    { "en", "capital", "space" }, { "de", "gross", "Leerzeichen" }, { "fr", "majuscule", "espace" },
    { "es", "mayuscula", "espacio" }, { "it", "maiuscola", "spazio" }, { "pt", "maiuscula", "espaco" },
    { "pl", "wielka", "spacja" }, { "fi", "iso", "valilyonti" },
};

/* ---- state ------------------------------------------------------------------------------------- */

typedef struct { char *text; int mark; } item;      /* text, or (text == NULL) the mark of that number */

typedef struct {
    item *it;
    int n, cap;
    char **names;           /* mark k (1-based) is names[k - 1] */
    int nnames;
    int spd_left;           /* marks of the server's own ("__spd_") not yet reached */
} plan;

static struct {
    ECIHand h;
    short *buf;
    int rate_hz;
    unsigned avail[MAXLANG];
    int navail;
    unsigned cur_lang;
    SPDVoice **voices;
    char **voice_names;     /* the slugs the list was made with, owned here */
    /* configuration file */
    int cfg_rate, cfg_speed_max, cfg_wideband, cfg_clarity;
    /* what the server last set */
    int rate, pitch, range, volume;
    int punct, spelling, caps;      /* 0 none, then 1 some, 2 most, 3 all; spelling 0/1; caps 0 none, 1 spell */
    int vtype;                      /* preset number */
    char *voice_name, *language;
    /* the message being spoken */
    int stop_req, pause_req, speaking, delivered, hit_spd, closed;
    plan *cur;
} S = { .cfg_rate = -1, .cfg_speed_max = 200, .vtype = 1, .volume = 100 };

/* ---- text conversion -------------------------------------------------------------------------- */

typedef struct { char *s; size_t n, cap; } buf;

static int buf_put(buf *b, const char *p, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        char *ns;
        while (cap < b->n + n + 1)
            cap *= 2;
        ns = realloc(b->s, cap);
        if (ns == NULL)
            return 0;
        b->s = ns;
        b->cap = cap;
    }
    memcpy(b->s + b->n, p, n);
    b->n += n;
    b->s[b->n] = '\0';
    return 1;
}

static int buf_str(buf *b, const char *s) { return buf_put(b, s, strlen(s)); }

/* One well-formed UTF-8 sequence: its length, or 0 (the byte is then taken as it stands). */
static int utf8_decode(const unsigned char *s, size_t n, uint32_t *cp)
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

/* Windows-1252 byte of a character, or -1 (the published code page). */
static int cp1252(uint32_t cp)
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

/* Input encoding for a language: 1 Windows-1252, 2 UTF-8, 0 pass-through. */
static int encoding_of(unsigned lang)
{
    switch (lang >> 16) {
    case 1: case 2: case 3: case 4: case 5: case 7: case 9: return 1;
    case 0x11: return 2;
    default: return 0;
    }
}

static int is_upper(uint32_t cp)
{
    return (cp >= 'A' && cp <= 'Z') || (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) ||
           cp == 0x0160 || cp == 0x0152 || cp == 0x017D || cp == 0x0178;
}

static int is_cp1252_alnum(uint32_t cp)
{
    return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
           (cp >= 0xC0 && cp <= 0xFF && cp != 0xD7 && cp != 0xF7) ||
           cp == 0x0160 || cp == 0x0152 || cp == 0x017D || cp == 0x0161 ||
           cp == 0x0153 || cp == 0x017E || cp == 0x0178 || cp == 0x0192;
}

static int is_word_cp(uint32_t cp, int enc)
{
    if (is_cp1252_alnum(cp))
        return 1;
    return enc == 2 && cp >= 0x80 && cp != 0xFFFD && !(cp >= 0x2000 && cp <= 0x27FF);
}

/* Normalize common non-CP1252 Unicode characters (dashes, Greek mu, bullets, English arrows/math)
   to CP1252 bytes or spoken words. Returns 1 if mapped, 0 otherwise. */
static int unicode_norm(uint32_t cp, unsigned lang, int *byte_out, const char **word_out)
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

static const char *tag_of(unsigned id)
{
    for (int i = 0; i < NTAGS; i++)
        if (lang_tags[i].id == id)
            return lang_tags[i].tag;
    return "en-US";
}

static const char *word_for(unsigned lang, int space)
{
    const char *tag = tag_of(lang);
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        if (strncmp(tag, words[i].lang, 2) == 0)
            return space ? words[i].space : words[i].capital;
    return space ? "space" : "capital";
}

/* Which characters the punctuation mode names (the server's "all", "most", "some").
   For enc == 1 (CP1252), c may be a CP1252 punctuation byte >= 0x80. */
static int punct_named(int mode, int c, int enc)
{
    if (mode <= 0)
        return 0;
    if (c < 0x80) {
        if (!ispunct(c))
            return 0;
        if (mode >= 3)
            return 1;
        if (mode == 2)
            return strchr(".,;:!?'\"", c) == NULL;
        return strchr("@#$%^&*+=<>|\\~", c) != NULL;
    }
    if (enc != 1)
        return 0;
    if (c == 0x95 || c == 0x96 || c == 0x97 || c == 0xA7 || c == 0xB6)
        return mode >= 2;
    if (c == 0x85 || (c >= 0x91 && c <= 0x94) || c == 0xA1 || c == 0xAB || c == 0xBB || c == 0xBF)
        return mode >= 3;
    return 0;
}

/* The engine's text mode for the whole message: 1 spells, 2 spells and names every punctuation
   mark (eciTextMode). */
static int base_text_mode(void)
{
    if (!S.spelling)
        return 0;
    return S.punct >= 3 ? 2 : 1;
}

/* Render UTF-8 text as the bytes the language reads, with inline annotations for backquotes
   (eciInputType = 1), named punctuation marks, and capital prefixes in spelling mode. */
static int render(buf *out, const char *s, size_t n, unsigned lang, int base)
{
    int enc = encoding_of(lang);
    char tail[16];
    uint32_t prev_cp = 0;

    snprintf(tail, sizeof tail, " `ts%d ", base);
    for (size_t i = 0; i < n;) {
        uint32_t cp, next_cp = 0;
        int len = utf8_decode((const unsigned char *)s + i, n - i, &cp);
        int b = -1, norm_b = -1, pkey;
        const char *norm_w = NULL;
        if (len == 0) {                         /* not UTF-8: one byte, as it stands */
            cp = (unsigned char)s[i];
            len = 1;
            if (cp >= 0x80)
                cp = 0xFFFD;
        }
        i += (size_t)len;
        if (i < n) {
            int nlen = utf8_decode((const unsigned char *)s + i, n - i, &next_cp);
            if (nlen == 0)
                next_cp = (unsigned char)s[i] < 0x80 ? (unsigned char)s[i] : 0;
        }
        if (cp == '`') {                        /* never the start of an annotation */
            if (!buf_str(out, "` "))
                return 0;
            prev_cp = '`';
            continue;
        }
        if (cp < 0x20 && cp != '\n' && cp != '\t' && cp != '\r')
            cp = ' ';
        if (enc == 1) {
            if (unicode_norm(cp, lang, &norm_b, &norm_w)) {
                if (norm_w != NULL) {
                    int ok = 1;
                    if (base != 0)
                        ok = buf_str(out, " `ts0 ") && buf_str(out, norm_w) && buf_str(out, tail);
                    else {
                        if (out->n > 0 && strchr(" \t\n\r([\"", out->s[out->n - 1]) == NULL)
                            ok = buf_str(out, " ");
                        ok = ok && buf_str(out, norm_w);
                        if (ok && i < n && strchr(" \t\n\r.,;:!?)]\"", s[i]) == NULL)
                            ok = buf_str(out, " ");
                    }
                    if (!ok)
                        return 0;
                    prev_cp = ' ';
                    continue;
                }
                b = norm_b;
                if (b == '-')
                    cp = '-';
            } else {
                b = cp1252(cp);
            }
        }
        pkey = (enc == 1 && b >= 0) ? b : (cp < 0x80 ? (int)cp : -1);
        if (pkey >= 0 && punct_named(S.punct, pkey, enc) && !base_text_mode()) {
            /* inside a word or a number a mark that is part of it is not named */
            int in_word = ((pkey < 0x80 && strchr(".,'-:/", pkey) != NULL) || pkey == 0x92) &&
                          is_word_cp(prev_cp, enc) && is_word_cp(next_cp, enc);
            if (!in_word) {
                char a[24];
                snprintf(a, sizeof a, " `ts2 %c%s", (unsigned char)pkey, tail);
                if (!buf_str(out, a))
                    return 0;
                prev_cp = cp;
                continue;
            }
        }
        if (S.caps == 1 && base != 0 && is_upper(cp)) {
            char a[96];
            snprintf(a, sizeof a, " `ts0 %s `ts%d ", word_for(lang, 0), base);
            if (!buf_str(out, a))
                return 0;
        }
        if (enc == 1) {
            char c = (char)(b < 0 ? ' ' : b);
            if (!buf_put(out, &c, 1))
                return 0;
        } else {
            if (!buf_put(out, s + i - (size_t)len, (size_t)len))
                return 0;
        }
        prev_cp = cp;
    }
    return 1;
}

/* ---- the plan of a message ---------------------------------------------------------------------- */

static void plan_free(plan *p)
{
    for (int i = 0; i < p->n; i++)
        free(p->it[i].text);
    for (int i = 0; i < p->nnames; i++)
        free(p->names[i]);
    free(p->it);
    free(p->names);
    memset(p, 0, sizeof *p);
}

static item *plan_item(plan *p)
{
    if (p->n == p->cap) {
        int cap = p->cap ? p->cap * 2 : 16;
        item *ni = realloc(p->it, (size_t)cap * sizeof *ni);
        if (ni == NULL)
            return NULL;
        p->it = ni;
        p->cap = cap;
    }
    return &p->it[p->n++];
}

static int plan_text(plan *p, char *text)           /* takes ownership */
{
    item *it = plan_item(p);
    if (it == NULL) { free(text); return 0; }
    it->text = text;
    it->mark = 0;
    return 1;
}

static int plan_mark(plan *p, const char *name)
{
    item *it;
    char **nn, *copy = strdup(name);
    if (copy == NULL)
        return 0;
    nn = realloc(p->names, (size_t)(p->nnames + 1) * sizeof *nn);
    if (nn == NULL) { free(copy); return 0; }
    p->names = nn;
    nn[p->nnames++] = copy;
    if (strncmp(name, "__spd_", 6) == 0)
        p->spd_left++;
    it = plan_item(p);
    if (it == NULL)
        return 0;
    it->text = NULL;
    it->mark = p->nnames;
    return 1;
}

/* A run of UTF-8 text becomes one item. */
static int plan_run(plan *p, buf *run, unsigned lang, int base)
{
    buf out = { 0 };
    if (run->n == 0)
        return 1;
    if (!render(&out, run->s, run->n, lang, base)) { free(out.s); return 0; }
    run->n = 0;
    run->s[0] = '\0';
    if (out.s == NULL)
        return 1;
    return plan_text(p, out.s);
}

/* The value of attribute NAME of the tag text [tag, end), or NULL; malloc'ed, entities decoded. */
static int decode_entity(const char *s, size_t n, buf *b);

static char *tag_attr(const char *tag, const char *end, const char *name)
{
    size_t nl = strlen(name);
    for (const char *q = tag; q + nl < end; q++) {
        char quote;
        const char *v, *e;
        buf b = { 0 };
        if (strncasecmp(q, name, nl) != 0 || (q > tag && !isspace((unsigned char)q[-1])))
            continue;
        v = q + nl;
        while (v < end && isspace((unsigned char)*v))
            v++;
        if (v >= end || *v != '=')
            continue;
        v++;
        while (v < end && isspace((unsigned char)*v))
            v++;
        if (v >= end || (*v != '"' && *v != '\''))
            continue;
        quote = *v++;
        for (e = v; e < end && *e != quote; e++)
            ;
        for (const char *c = v; c < e;) {
            if (*c == '&') {
                const char *semi = memchr(c, ';', (size_t)(e - c));
                if (semi != NULL && decode_entity(c + 1, (size_t)(semi - c - 1), &b)) {
                    c = semi + 1;
                    continue;
                }
            }
            if (!buf_put(&b, c, 1)) { free(b.s); return NULL; }
            c++;
        }
        if (b.s == NULL)
            return strdup("");
        return b.s;
    }
    return NULL;
}

static void put_utf8(buf *b, uint32_t c)
{
    char o[4];
    int n;
    if (c < 0x80) { o[0] = (char)c; n = 1; }
    else if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 0x3F)); n = 2; }
    else if (c < 0x10000) {
        o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | ((c >> 6) & 0x3F)); o[2] = (char)(0x80 | (c & 0x3F));
        n = 3;
    } else {
        o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | ((c >> 12) & 0x3F));
        o[2] = (char)(0x80 | ((c >> 6) & 0x3F)); o[3] = (char)(0x80 | (c & 0x3F));
        n = 4;
    }
    buf_put(b, o, (size_t)n);
}

/* The text of an XML entity (between "&" and ";") added to b; false if it is not one. */
static int decode_entity(const char *s, size_t n, buf *b)
{
    if (n == 2 && strncmp(s, "lt", 2) == 0) return buf_put(b, "<", 1);
    if (n == 2 && strncmp(s, "gt", 2) == 0) return buf_put(b, ">", 1);
    if (n == 3 && strncmp(s, "amp", 3) == 0) return buf_put(b, "&", 1);
    if (n == 4 && strncmp(s, "quot", 4) == 0) return buf_put(b, "\"", 1);
    if (n == 4 && strncmp(s, "apos", 4) == 0) return buf_put(b, "'", 1);
    if (n >= 2 && s[0] == '#' && n < 12) {
        char t[16];
        char *end;
        unsigned long v;
        memcpy(t, s + 1, n - 1);
        t[n - 1] = '\0';
        v = strtoul(t[0] == 'x' || t[0] == 'X' ? t + 1 : t, &end, t[0] == 'x' || t[0] == 'X' ? 16 : 10);
        if (*end == '\0' && v > 0 && v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF)) {
            put_utf8(b, (uint32_t)v);
            return 1;
        }
    }
    return 0;
}

/* A time such as "250ms", "1.5s" or "300", in milliseconds, or -1. */
static int parse_ms(const char *s)
{
    char *end;
    double v = strtod(s, &end);
    if (end == s || v < 0)
        return -1;
    if (strcasecmp(end, "s") == 0)
        v *= 1000;
    else if (*end != '\0' && strcasecmp(end, "ms") != 0)
        return -1;
    return v > 30000 ? 30000 : (int)(v + 0.5);
}

static int break_ms(const char *tag, const char *end)
{
    char *t = tag_attr(tag, end, "time"), *st;
    int ms = -1;
    if (t != NULL) {
        ms = parse_ms(t);
        free(t);
    }
    if (ms >= 0)
        return ms;
    st = tag_attr(tag, end, "strength");
    ms = 200;
    if (st != NULL) {
        if (strcmp(st, "none") == 0) ms = 0;
        else if (strcmp(st, "x-weak") == 0) ms = 50;
        else if (strcmp(st, "weak") == 0) ms = 100;
        else if (strcmp(st, "strong") == 0) ms = 400;
        else if (strcmp(st, "x-strong") == 0) ms = 800;
        free(st);
    }
    return ms;
}

/* The server hands over SSML (a message that starts with <speak>); anything else is plain text. */
static int plan_ssml(plan *p, const char *data, size_t n, unsigned lang, int base)
{
    buf run = { 0 };
    int ok = 1;
    for (size_t i = 0; i < n && ok;) {
        if (data[i] == '<') {
            const char *gt = memchr(data + i, '>', n - i);
            const char *name, *e;
            size_t nl;
            if (gt == NULL)
                break;
            name = data + i + 1;
            if (strncmp(data + i, "<!--", 4) == 0) {            /* a comment to its end */
                const char *c = data + i + 4, *stop = NULL;
                for (; c + 2 < data + n; c++)
                    if (c[0] == '-' && c[1] == '-' && c[2] == '>') { stop = c + 2; break; }
                i = stop != NULL ? (size_t)(stop - data) + 1 : n;
                continue;
            }
            if (*name == '/')
                name++;
            for (e = name; e < gt && !isspace((unsigned char)*e) && *e != '/'; e++)
                ;
            nl = (size_t)(e - name);
            if (nl == 4 && strncasecmp(name, "mark", 4) == 0 && name[-1] != '/') {
                char *mn = tag_attr(name, gt, "name");
                ok = plan_run(p, &run, lang, base) && plan_mark(p, mn != NULL ? mn : "");
                free(mn);
            } else if (nl == 5 && strncasecmp(name, "break", 5) == 0) {
                int ms = break_ms(name, gt);
                ok = plan_run(p, &run, lang, base);
                if (ok && ms > 0) {
                    char a[32];
                    snprintf(a, sizeof a, " `p%d ", ms);
                    ok = plan_text(p, strdup(a));
                }
            } else if (nl == 1 && (*name == 'p' || *name == 's')) {  /* a paragraph or a sentence ends */
                ok = buf_str(&run, " ");
            }
            i = (size_t)(gt - data) + 1;
            continue;
        }
        if (data[i] == '&') {
            const char *semi = memchr(data + i, ';', n - i < 12 ? n - i : 12);
            if (semi != NULL && decode_entity(data + i + 1, (size_t)(semi - data - (long)i - 1), &run)) {
                i = (size_t)(semi - data) + 1;
                continue;
            }
        }
        ok = buf_put(&run, data + i, 1);
        i++;
    }
    if (ok)
        ok = plan_run(p, &run, lang, base);
    free(run.s);
    return ok;
}

/* Append one character (letter, digit, punctuation, symbol, or whitespace) to `out`. */
static int append_spoken_char(buf *out, const char *ch, size_t chlen, uint32_t cp, unsigned lang)
{
    int enc = encoding_of(lang);
    int norm_b = -1, b = -1, ts_mode;
    const char *norm_w = NULL;
    char a[80];

    if (cp == ' ' || cp == '\t' || cp == 0xA0) {
        if (out->n > 0 && !buf_str(out, " "))
            return 0;
        return buf_str(out, word_for(lang, 1)) && buf_str(out, out->n > 0 ? " " : "");
    }
    if (enc == 1 && unicode_norm(cp, lang, &norm_b, &norm_w) && norm_w != NULL) {
        if (out->n > 0 && !buf_str(out, " "))
            return 0;
        return buf_str(out, norm_w) && buf_str(out, " ");
    }
    if (enc == 1)
        b = norm_b >= 0 ? norm_b : cp1252(cp);
    if (S.caps == 1 && is_upper(cp)) {
        snprintf(a, sizeof a, "%s%s ", out->n > 0 ? " " : "", word_for(lang, 0));
        if (!buf_str(out, a))
            return 0;
    }
    if (enc == 1)
        ts_mode = (b >= 0 && is_cp1252_alnum((uint32_t)b)) || is_cp1252_alnum(cp) ? 1 : 2;
    else
        ts_mode = cp < 0x80 && ispunct((int)cp) ? 2 : 1;
    snprintf(a, sizeof a, " `ts%d ", ts_mode);
    if (!buf_str(out, a))
        return 0;
    if (cp == '`') {
        if (!buf_str(out, "` "))
            return 0;
    } else if (enc == 1) {
        char c = (char)(b < 0 ? ' ' : b);
        if (!buf_put(out, &c, 1))
            return 0;
    } else {
        if (!buf_put(out, ch, chlen))
            return 0;
    }
    return buf_str(out, " `ts0 ");
}

/* A character: said by name, a letter or a digit as the engine spells it (eciTextMode 1 or 2). */
static int plan_char(plan *p, const char *data, size_t n, unsigned lang)
{
    buf out = { 0 };
    uint32_t cp = 0;
    int len = n > 0 ? utf8_decode((const unsigned char *)data, n, &cp) : 0;
    int ok;

    if (len == 0)                       /* nothing, or not UTF-8: nothing to say */
        return 1;
    if (strcmp(data, "space") == 0)
        ok = buf_str(&out, word_for(lang, 1));
    else
        ok = append_spoken_char(&out, data, (size_t)len, cp, lang);
    if (!ok) { free(out.s); return 0; }
    return plan_text(p, out.s);
}

/* A key name: "control_alt_f3", "shift_a", "page_down", "double-quote". */
static int plan_key(plan *p, const char *data, size_t n, unsigned lang)
{
    buf out = { 0 };
    int ok = 1;
    size_t i = 0;
    while (i < n && ok) {
        size_t j = i;
        uint32_t cp = 0;
        int len;
        while (j < n && data[j] != '_')
            j++;
        len = i < j ? utf8_decode((const unsigned char *)data + i, j - i, &cp) : 0;
        if (j == i) {                           /* "_" alone, or two together: the key is the underscore */
            ok = buf_str(&out, " `ts2 _ `ts0 ");
        } else if (len > 0 && (size_t)len == j - i) {   /* one character: a letter, a digit or a mark */
            ok = append_spoken_char(&out, data + i, j - i, cp, lang);
        } else {                                /* a name: its words */
            buf name = { 0 }, body = { 0 };
            for (size_t k = i; k < j; k++) {
                char c = data[k] == '-' ? ' ' : data[k];
                if (!buf_put(&name, &c, 1)) { ok = 0; break; }
            }
            ok = ok && render(&body, name.s, name.n, lang, 0) && buf_str(&out, " ") &&
                 buf_str(&out, body.s != NULL ? body.s : "") && buf_str(&out, " ");
            free(name.s);
            free(body.s);
        }
        i = j + 1;
    }
    if (ok && n >= 2 && data[n - 1] == '_' && data[n - 2] != '_')
        ok = buf_str(&out, " `ts2 _ `ts0 ");
    if (!ok) { free(out.s); return 0; }
    return out.s != NULL ? plan_text(p, out.s) : 1;
}

/* ---- settings and voices ------------------------------------------------------------------------ */

/* The engine value of a server value v in -100..100 about the voice's own number `base`, reaching
   `top` at +100 and 0 at -100. */
static int scale_about(int base, int top, int v)
{
    if (v > 100) v = 100;
    if (v < -100) v = -100;
    return v >= 0 ? base + (top - base) * v / 100 : base + base * v / 100;
}

/* Volume: the server's default of 100 is the voice's own level, 0 half of it, -100 none. */
static int scale_volume(int base, int v)
{
    if (v > 100) v = 100;
    if (v < -100) v = -100;
    return base * (v + 100) / 200;
}

static int tag_matches(const char *want, const char *tag)
{
    return strcasecmp(want, tag) == 0;
}

/* A language of the server's naming ("en", "en_US", "de-DE.UTF-8", "fr-CA") as an engine language
   this build holds; 0 if there is none. */
static unsigned resolve_language(const char *lang)
{
    char norm[NAME_LEN], primary[NAME_LEN], *dot, *dash;
    const char *region;
    if (lang == NULL || *lang == '\0' || strcasecmp(lang, "NULL") == 0 || strcasecmp(lang, "none") == 0)
        return S.navail > 0 ? S.avail[0] : 0;
    snprintf(norm, sizeof norm, "%s", lang);
    for (char *c = norm; *c; c++)
        if (*c == '_')
            *c = '-';
    if ((dot = strchr(norm, '.')) != NULL) *dot = '\0';
    if ((dot = strchr(norm, '@')) != NULL) *dot = '\0';
    snprintf(primary, sizeof primary, "%s", norm);
    if ((dash = strchr(primary, '-')) != NULL)
        *dash = '\0';
    region = strchr(norm, '-') != NULL ? strchr(norm, '-') + 1 : "";
    for (int a = 0; a < S.navail; a++)                  /* the whole tag */
        for (int i = 0; i < NTAGS; i++)
            if (lang_tags[i].id == S.avail[a] && tag_matches(norm, lang_tags[i].tag))
                return S.avail[a];
    if (strcasecmp(primary, "es") == 0 && *region && strcasecmp(region, "ES") != 0)
        for (int a = 0; a < S.navail; a++)              /* a Spanish of the Americas */
            if (S.avail[a] == 0x00020001u)
                return S.avail[a];
    if (strcasecmp(primary, "en") == 0 && (strcasecmp(region, "AU") == 0 || strcasecmp(region, "NZ") == 0 ||
                                           strcasecmp(region, "IE") == 0 || strcasecmp(region, "IN") == 0 ||
                                           strcasecmp(region, "ZA") == 0))
        for (int a = 0; a < S.navail; a++)
            if (S.avail[a] == 0x00010001u)
                return S.avail[a];
    for (int a = 0; a < S.navail; a++)                  /* any language of the family */
        for (int i = 0; i < NTAGS; i++)
            if (lang_tags[i].id == S.avail[a] && strncasecmp(primary, lang_tags[i].tag, strlen(primary)) == 0 &&
                lang_tags[i].tag[strlen(primary)] == '-' && strlen(primary) >= 2)
                return S.avail[a];
    return 0;
}

static void slug_name(char *out, size_t cap, unsigned lang, int preset)
{
    snprintf(out, cap, "%s-%s", tag_of(lang), preset_slug[preset - 1]);
    for (char *c = out; *c && *c != '-'; c++)
        *c = (char)tolower((unsigned char)*c);
}

/* A voice named as the list names them: its language and preset; false if it is none of them. */
static int resolve_voice(const char *name, unsigned *lang, int *preset)
{
    for (int a = 0; a < S.navail; a++)
        for (int p = 1; p <= ECI_PRESET_VOICES; p++) {
            char v[NAME_LEN];
            slug_name(v, sizeof v, S.avail[a], p);
            if (strcasecmp(v, name) == 0) {
                *lang = S.avail[a];
                *preset = p;
                return 1;
            }
        }
    return 0;
}

/* Language and preset for the next message, from the settings. 0 if the language is not held. */
static int choose_voice(unsigned *lang, int *preset)
{
    *preset = S.vtype;
    if (S.voice_name != NULL && resolve_voice(S.voice_name, lang, preset))
        return 1;
    *lang = resolve_language(S.language);
    return *lang != 0;
}

/* Set the engine up for a message: language, the preset copied onto voice 0, then the server's
   rate, pitch, pitch range and volume as the voice's own numbers, in the order the command-line
   program applies them (the eight in increasing order) so that the same numbers give the same
   audio. */
static int apply_voice(unsigned lang, int preset)
{
    static const int order[4] = { eciPitchBaseline, eciPitchFluctuation, eciSpeed, eciVolume };
    int want[eciNumVoiceParams];

    if (lang != S.cur_lang) {
        if (eciSetParam(S.h, eciLanguageDialect, (int)lang) < 0)
            return 0;
        S.cur_lang = lang;
    }
    if (!eciCopyVoice(S.h, preset, 0))
        return 0;
    for (int k = 0; k < eciNumVoiceParams; k++)
        want[k] = eciGetVoiceParam(S.h, 0, (ECIVoiceParam)k);
    {
        int base[eciNumVoiceParams], speed_top;
        memcpy(base, want, sizeof base);
        speed_top = S.cfg_speed_max < base[eciSpeed] ? base[eciSpeed] : S.cfg_speed_max;
        want[eciPitchBaseline] = scale_about(base[eciPitchBaseline], 100, S.pitch);
        want[eciPitchFluctuation] = scale_about(base[eciPitchFluctuation], 100, S.range);
        want[eciSpeed] = scale_about(base[eciSpeed], speed_top, S.rate);
        want[eciVolume] = scale_volume(base[eciVolume], S.volume);
        for (int i = 0; i < 4; i++) {
            int k = order[i];
            if (want[k] != base[k] && eciSetVoiceParam(S.h, 0, (ECIVoiceParam)k, want[k]) < 0)
                return 0;
        }
    }
    return eciSetParam(S.h, eciTextMode, base_text_mode()) >= 0;
}

/* ---- the engine's callback ---------------------------------------------------------------------- */

static ECICallbackReturn ECICALLBACKCONV on_message(ECIHand h, ECIMessage msg, long param, void *data)
{
    (void)h; (void)data;
    if (msg == eciWaveformBuffer && param > 0) {
        AudioTrack t;
        const union { uint16_t u; unsigned char c[2]; } probe = { 1 };
        t.bits = 16;
        t.num_channels = 1;
        t.sample_rate = S.rate_hz;
        t.num_samples = (int)param;
        t.samples = S.buf;
        module_tts_output_server(&t, probe.c[0] == 1 ? SPD_AUDIO_LE : SPD_AUDIO_BE);
        S.delivered = 1;
    } else if (msg == eciIndexReply && S.cur != NULL) {
        long k = param;
        if (k >= 1 && k <= S.cur->nnames) {
            const char *name = S.cur->names[k - 1];
            module_report_index_mark(name);
            if (strncmp(name, "__spd_", 6) == 0) {
                S.cur->spd_left--;
                S.hit_spd = 1;
            }
        }
        S.delivered = 1;
    }
    return eciDataProcessed;
}

static void nap(void)
{
    struct timespec t = { 0, 1000000L };
    nanosleep(&t, NULL);
}

/* ---- what the module library asks of a module ---------------------------------------------------- */

static void parse_setting(const char *line, const char *key, int *to)
{
    size_t kl = strlen(key);
    if (strncasecmp(line, key, kl) == 0 && isspace((unsigned char)line[kl])) {
        const char *v = line + kl;
        while (isspace((unsigned char)*v) || *v == '"')
            v++;
        *to = atoi(v);
    }
}

int module_config(const char *configfile)
{
    FILE *f = configfile != NULL ? fopen(configfile, "r") : NULL;
    char line[256];
    if (f == NULL)                      /* the file is optional */
        return 0;
    while (fgets(line, sizeof line, f) != NULL) {
        const char *l = line;
        while (isspace((unsigned char)*l))
            l++;
        if (*l == '#' || *l == '\0')
            continue;
        parse_setting(l, "SampleRate", &S.cfg_rate);
        parse_setting(l, "SpeedMax", &S.cfg_speed_max);
        parse_setting(l, "Wideband", &S.cfg_wideband);
        parse_setting(l, "Clarity", &S.cfg_clarity);
    }
    fclose(f);
    if (S.cfg_speed_max < 50 || S.cfg_speed_max > 250)
        S.cfg_speed_max = 200;
    return 0;
}

int module_init(char **msg)
{
    ECILanguageDialect ids[MAXLANG];
    int n = MAXLANG;

    module_audio_set_server();          /* the audio goes to the server as events (module_tts_output_server) */
    S.buf = malloc(2048 * sizeof *S.buf);
    S.h = eciNew();
    if (S.buf == NULL || S.h == NULL_ECI_HAND) {
        *msg = strdup("The engine cannot make an instance.");
        return -1;
    }
    if (eciGetAvailableLanguages(ids, &n) != 0 || n < 1) {
        *msg = strdup("The engine reports no language.");
        return -1;
    }
    for (int i = 0; i < n && S.navail < MAXLANG; i++)
        S.avail[S.navail++] = (unsigned)ids[i];
    S.cur_lang = (unsigned)eciGetParam(S.h, eciLanguageDialect) & 0xFFFF00FFu;
    eciRegisterCallback(S.h, on_message, NULL);
    if (!eciSetOutputBuffer(S.h, 2048, S.buf) || eciSetParam(S.h, eciInputType, 1) < 0) {
        *msg = strdup("The engine refused its output buffer.");
        return -1;
    }
    if (S.cfg_rate >= 0 && eciSetParam(S.h, eciSampleRate, S.cfg_rate) < 0)
        fprintf(stderr, "sd_clarus: the engine refused the sample rate %d\n", S.cfg_rate);
    if (S.cfg_wideband && eciSetParam(S.h, eciWideband, 1) < 0)
        fprintf(stderr, "sd_clarus: this engine has no wideband\n");
    if (S.cfg_clarity > 0 && eciSetParam(S.h, eciClarity, S.cfg_clarity) < 0)
        fprintf(stderr, "sd_clarus: the engine refused clarity %d\n", S.cfg_clarity);
    {
        static const int hz[7] = { 8000, 11025, 22050, 16000, 32000, 44100, 48000 };
        int p = eciGetParam(S.h, eciSampleRate);
        S.rate_hz = p >= 0 && p <= 6 ? hz[p] : p;
    }
    *msg = strdup("The engine is ready.");
    return *msg != NULL ? 0 : -1;
}

SPDVoice **module_list_voices(void)
{
    if (S.voices == NULL) {
        int nv = S.navail * ECI_PRESET_VOICES;
        SPDVoice *v = calloc((size_t)nv, sizeof *v);
        S.voices = calloc((size_t)nv + 1, sizeof *S.voices);
        S.voice_names = calloc((size_t)nv * 2, sizeof *S.voice_names);
        if (v == NULL || S.voices == NULL || S.voice_names == NULL)
            return NULL;
        for (int a = 0, k = 0; a < S.navail; a++)
            for (int p = 1; p <= ECI_PRESET_VOICES; p++, k++) {
                char name[NAME_LEN];
                slug_name(name, sizeof name, S.avail[a], p);
                S.voice_names[2 * k] = strdup(name);
                S.voice_names[2 * k + 1] = strdup(tag_of(S.avail[a]));
                v[k].name = S.voice_names[2 * k];
                v[k].language = S.voice_names[2 * k + 1];
                v[k].variant = (char *)"none";
                S.voices[k] = &v[k];
            }
    }
    return S.voices;
}

static void set_str(char **to, const char *val)
{
    free(*to);
    *to = (val == NULL || strcasecmp(val, "NULL") == 0 || *val == '\0') ? NULL : strdup(val);
}

int module_set(const char *var, const char *val)
{
    if (var == NULL || val == NULL)
        return -1;
    if (strcmp(var, "rate") == 0) S.rate = atoi(val);
    else if (strcmp(var, "pitch") == 0) S.pitch = atoi(val);
    else if (strcmp(var, "pitch_range") == 0) S.range = atoi(val);
    else if (strcmp(var, "volume") == 0) S.volume = atoi(val);
    else if (strcmp(var, "punctuation_mode") == 0)
        S.punct = strcasecmp(val, "all") == 0 ? 3 : strcasecmp(val, "most") == 0 ? 2 :
                  strcasecmp(val, "some") == 0 ? 1 : 0;
    else if (strcmp(var, "spelling_mode") == 0) S.spelling = strcasecmp(val, "on") == 0;
    else if (strcmp(var, "cap_let_recogn") == 0) S.caps = strcasecmp(val, "spell") == 0;
    else if (strcmp(var, "voice") == 0) {
        for (size_t i = 0; i < sizeof voice_types / sizeof voice_types[0]; i++)
            if (strcasecmp(val, voice_types[i].name) == 0)
                S.vtype = voice_types[i].preset;
    } else if (strcmp(var, "synthesis_voice") == 0) set_str(&S.voice_name, val);
    else if (strcmp(var, "language") == 0) set_str(&S.language, val);
    return 0;                           /* anything else the server sends is not this module's */
}

int module_audio_set(const char *var, const char *val)
{
    (void)var; (void)val;               /* the audio always goes to the server */
    return 0;
}

int module_audio_init(char **status_info)
{
    (void)status_info;
    return 0;
}

int module_loglevel_set(const char *var, const char *val)
{
    (void)var; (void)val;
    return 0;
}

int module_debug(int enable, const char *file)
{
    (void)enable; (void)file;
    return 0;
}

int module_loop(void)
{
    return module_process(STDIN_FILENO, 1);
}

int module_stop(void)
{
    if (S.speaking)
        S.stop_req = 1;
    return 0;
}

size_t module_pause(void)
{
    if (S.speaking)
        S.pause_req = 1;
    return 0;
}

void module_speak_sync(const char *data, size_t bytes, SPDMessageType msgtype)
{
    plan p = { 0 };
    unsigned lang;
    int preset, ok = 1, base;
    const char *d = data;

    S.stop_req = S.pause_req = S.hit_spd = 0;
    if (!choose_voice(&lang, &preset)) {
        fprintf(stderr, "sd_clarus: no voice for language %s\n", S.language != NULL ? S.language : "(none)");
        module_speak_error();
        return;
    }
    base = msgtype == SPD_MSGTYPE_TEXT || msgtype == SPD_MSGTYPE_SPELL ? base_text_mode() : 0;
    switch (msgtype) {
    case SPD_MSGTYPE_CHAR: ok = plan_char(&p, data, bytes, lang); break;
    case SPD_MSGTYPE_KEY: ok = plan_key(&p, data, bytes, lang); break;
    case SPD_MSGTYPE_SOUND_ICON: ok = plan_key(&p, data, bytes, lang); break;   /* no sounds here: its name */
    default:
        while (bytes > 0 && isspace((unsigned char)*d)) { d++; bytes--; }
        if (bytes > 6 && strncasecmp(d, "<speak", 6) == 0 && (isspace((unsigned char)d[6]) || d[6] == '>')) {
            ok = plan_ssml(&p, d, bytes, lang, base);
        } else {
            buf run = { 0 };
            ok = buf_put(&run, d, bytes) && plan_run(&p, &run, lang, base);
            free(run.s);
        }
    }
    if (!ok || !apply_voice(lang, preset)) {
        plan_free(&p);
        module_speak_error();
        return;
    }
    for (int i = 0; i < p.n && ok; i++)
        ok = p.it[i].text != NULL ? eciAddText(S.h, p.it[i].text) : eciInsertIndex(S.h, p.it[i].mark);
    if (ok)
        ok = eciSynthesize(S.h);
    if (!ok) {
        eciStop(S.h);
        plan_free(&p);
        module_speak_error();
        return;
    }
    S.cur = &p;
    S.speaking = 1;
    module_speak_ok();                  /* from here the server may stop us */
    module_report_event_begin();

    for (;;) {
        int outcome = 0;                /* 1 end, 2 stop, 3 pause */
        module_process(STDIN_FILENO, 0);        /* a STOP or PAUSE of the server is seen here */
        if (S.closed) {                 /* QUIT came in the middle of the message: the engine is gone */
            S.speaking = 0;
            S.cur = NULL;
            break;
        }
        if (S.stop_req) {
            outcome = 2;
        } else {
            S.delivered = 0;
            S.hit_spd = 0;
            if (!eciSpeaking(S.h))          /* delivers at most one message to on_message */
                outcome = 1;
            else if (S.pause_req && S.hit_spd)
                outcome = 3;                /* just after a mark of the server's own */
            else if (S.pause_req && p.spd_left <= 0)
                outcome = 2;                /* no such mark to come: the same as a stop */
            else if (!S.delivered)
                nap();
        }
        if (outcome == 0)
            continue;
        if (outcome != 1)
            eciStop(S.h);
        S.speaking = 0;
        S.cur = NULL;
        if (outcome == 1) module_report_event_end();
        else if (outcome == 2) module_report_event_stop();
        else module_report_event_pause();
        break;
    }
    plan_free(&p);
}

int module_close(void)
{
    S.closed = 1;
    if (S.h != NULL_ECI_HAND)
        eciDelete(S.h);
    S.h = NULL_ECI_HAND;
    free(S.buf);
    S.buf = NULL;
    free(S.voice_name);
    free(S.language);
    S.voice_name = S.language = NULL;
    if (S.voices != NULL) {
        free(S.voices[0]);
        free(S.voices);
        S.voices = NULL;
    }
    if (S.voice_names != NULL) {
        for (int i = 0; i < S.navail * ECI_PRESET_VOICES * 2; i++)
            free(S.voice_names[i]);
        free(S.voice_names);
        S.voice_names = NULL;
    }
    return 0;
}
