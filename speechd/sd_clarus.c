/*
 * sd_clarus -- an output module of Speech Dispatcher over libclarus (include/clarus.h).
 *
 * Speech Dispatcher starts the program as `sd_clarus CONFIGFILE` and speaks to it on standard input
 * and output (its module protocol); this file supplies what that module library asks of a module
 * (module_init, module_speak_sync, module_stop ...) and nothing of the engine's insides: it calls
 * the public interface only, as cli/ does. The samples go back to the server as audio events of
 * the protocol (module_tts_output_server), never to a sound device.
 *
 * One engine lives from module_init to module_close. A message is spoken synchronously:
 * module_speak_sync pushes the text and the marks, and the engine calls on_event, on this thread,
 * with every piece of audio and every mark. After each event the handler calls module_process so
 * that a STOP or PAUSE of the server is seen within a few milliseconds, and answers CLARUS_STOP
 * to end the message early. Nothing here runs on a second thread.
 *
 * Settings of the server (rate, pitch ...) are read when a message starts. How they map onto the
 * engine is in docs/speech-dispatcher.md; the maps are the functions scale_* below.
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <spd_module_main.h>        /* the installed header of Speech Dispatcher's module library */

#include "clarus.h"

#define NAME_LEN 64

/* ---- the tables of this file ----------------------------------------------------------------- */

/* The built-in voice (its index in the language's list) each of the server's voice types stands for. */
static const struct { const char *name; size_t voice; } voice_types[] = {
    { "male1", 0 }, { "male2", 3 }, { "male3", 4 }, { "female1", 1 }, { "female2", 5 },
    { "female3", 6 }, { "child_male", 2 }, { "child_female", 2 },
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

enum { OUT_END, OUT_STOP, OUT_PAUSE };

static struct {
    clarus_engine *e;
    SPDVoice **voices;
    SPDVoice *voice_store;
    char **voice_names;     /* the names the list was made with, owned here */
    size_t nvoices;
    /* configuration file */
    int cfg_rate, cfg_speed_max, cfg_wideband, cfg_clarity;
    /* what the server last set */
    int rate, pitch, range, volume;
    int punct, spelling, caps;      /* 0 none, then 1 some, 2 most, 3 all; spelling 0/1; caps 0 none, 1 spell */
    size_t vtype;                   /* the voice type's index in a language's list */
    char *voice_name, *language;
    /* the message being spoken */
    int stop_req, pause_req, speaking, closed, outcome;
    plan *cur;
} S = { .cfg_rate = -1, .cfg_speed_max = 200, .volume = 100 };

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

static int put_utf8(buf *b, uint32_t c)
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
    return buf_put(b, o, (size_t)n);
}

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

/* The characters of Windows-1252's 0x80..0x9F (0: none), the code page the one-byte languages read. */
static const uint16_t cp1252_hi[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039,
    0x0152, 0, 0x017D, 0, 0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC,
    0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178 };

/* Windows-1252 byte of a character, or -1. */
static int cp1252(uint32_t cp)
{
    if (cp < 0x80 || (cp >= 0xA0 && cp <= 0xFF))
        return (int)cp;
    for (int i = 0; i < 32; i++)
        if (cp1252_hi[i] != 0 && cp1252_hi[i] == cp)
            return 0x80 + i;
    return -1;
}

/* The character of a Windows-1252 byte (one cp1252() gave). */
static uint32_t cp1252_char(int b) { return b >= 0x80 && b < 0xA0 ? cp1252_hi[b - 0x80] : (uint32_t)b; }

static int primary_is(const clarus_language *l, const char *p)
{
    size_t n = strlen(p);
    return strncasecmp(l->tag, p, n) == 0 && (l->tag[n] == '-' || l->tag[n] == '\0');
}

/* What a language reads: 1 the characters of Windows-1252, 2 Latin letters beyond it (Polish), 0 a
   script of its own (Japanese, Chinese, Korean). The text is UTF-8 for all of them. */
static int encoding_of(const clarus_language *l)
{
    static const char *const one_byte[] = { "en", "es", "fr", "de", "it", "pt", "fi" };
    for (size_t i = 0; i < sizeof one_byte / sizeof one_byte[0]; i++)
        if (primary_is(l, one_byte[i]))
            return 1;
    return primary_is(l, "pl") ? 2 : 0;
}

static int is_upper(uint32_t cp)
{
    return (cp >= 'A' && cp <= 'Z') || (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) ||
           cp == 0x0160 || cp == 0x0152 || cp == 0x017D || cp == 0x0178 ||
           cp == 0x0104 || cp == 0x0106 || cp == 0x0118 || cp == 0x0141 || cp == 0x0143 ||
           cp == 0x015A || cp == 0x0179 || cp == 0x017B;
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

/* Common characters a one-byte language cannot read (dashes, Greek mu, bullets, English arrows and
   maths) as Windows-1252 bytes or spoken words. 1 if mapped, 0 otherwise. */
static int unicode_norm(uint32_t cp, const clarus_language *l, int *byte_out, const char **word_out)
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
    if (!primary_is(l, "en"))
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

static const char *word_for(const clarus_language *l, int space)
{
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        if (primary_is(l, words[i].lang))
            return space ? words[i].space : words[i].capital;
    return space ? "space" : "capital";
}

/* Which characters the punctuation mode names (the server's "all", "most", "some").
   For enc == 1, c may be a Windows-1252 punctuation byte >= 0x80. */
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
   mark (CLARUS_PARAM_TEXT_MODE). */
static int base_text_mode(void)
{
    if (!S.spelling)
        return CLARUS_TEXT_NORMAL;
    return S.punct >= 3 ? CLARUS_TEXT_SPELL_ALL : CLARUS_TEXT_SPELL;
}

/* One character as the language reads it: a one-byte language gets its Windows-1252 character
   (b, or a space when it has none); the others get the character as it came. */
static int put_char(buf *out, int enc, int b, const char *orig, size_t len)
{
    if (enc == 1)
        return put_utf8(out, b < 0 ? ' ' : cp1252_char(b));
    return orig != NULL ? buf_put(out, orig, len) : buf_str(out, " ");
}

/* Render UTF-8 text as the engine is to read it (with CLARUS_INPUT_ANNOTATIONS): backquotes made
   literal, named punctuation marks and capital prefixes in spelling mode as annotations. */
static int render(buf *out, const char *s, size_t n, const clarus_language *l, int base)
{
    int enc = encoding_of(l);
    char tail[16];
    uint32_t prev_cp = 0;

    snprintf(tail, sizeof tail, " `ts%d ", base);
    for (size_t i = 0; i < n;) {
        uint32_t cp, next_cp = 0;
        int len = utf8_decode((const unsigned char *)s + i, n - i, &cp);
        int b = -1, norm_b = -1, pkey, valid = len > 0;
        const char *norm_w = NULL;
        if (len == 0) {                         /* not UTF-8: one byte, read as a space */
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
            if (unicode_norm(cp, l, &norm_b, &norm_w)) {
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
                if (!buf_str(out, " `ts2 ") || !put_utf8(out, enc == 1 ? cp1252_char(pkey) : (uint32_t)pkey) ||
                    !buf_str(out, tail))
                    return 0;
                prev_cp = cp;
                continue;
            }
        }
        if (S.caps == 1 && base != 0 && is_upper(cp)) {
            char a[96];
            snprintf(a, sizeof a, " `ts0 %s `ts%d ", word_for(l, 0), base);
            if (!buf_str(out, a))
                return 0;
        }
        /* a malformed byte or a control character is a space */
        if (!put_char(out, enc, b, valid && cp != ' ' ? s + i - (size_t)len : NULL, (size_t)len))
            return 0;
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
static int plan_run(plan *p, buf *run, const clarus_language *l, int base)
{
    buf out = { 0 };
    if (run->n == 0)
        return 1;
    if (!render(&out, run->s, run->n, l, base)) { free(out.s); return 0; }
    run->n = 0;
    run->s[0] = '\0';
    if (out.s == NULL)
        return 1;
    return plan_text(p, out.s);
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
        if (*end == '\0' && v > 0 && v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF))
            return put_utf8(b, (uint32_t)v);
    }
    return 0;
}

/* The value of attribute NAME of the tag text [tag, end), or NULL; malloc'ed, entities decoded. */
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

/* The server hands over SSML (a message that starts with <speak>); anything else is plain text.
   The module reads the markup itself, so that the text between the tags gets the server's
   punctuation and capital settings: marks become numbered marks, breaks pauses. */
static int plan_ssml(plan *p, const char *data, size_t n, const clarus_language *l, int base)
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
                ok = plan_run(p, &run, l, base) && plan_mark(p, mn != NULL ? mn : "");
                free(mn);
            } else if (nl == 5 && strncasecmp(name, "break", 5) == 0) {
                int ms = break_ms(name, gt);
                ok = plan_run(p, &run, l, base);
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
        ok = plan_run(p, &run, l, base);
    free(run.s);
    return ok;
}

/* Append one character (letter, digit, punctuation, symbol, or whitespace) to `out`. */
static int append_spoken_char(buf *out, const char *ch, size_t chlen, uint32_t cp, const clarus_language *l)
{
    int enc = encoding_of(l);
    int norm_b = -1, b = -1, ts_mode;
    const char *norm_w = NULL;
    char a[80];

    if (cp == ' ' || cp == '\t' || cp == 0xA0) {
        if (out->n > 0 && !buf_str(out, " "))
            return 0;
        return buf_str(out, word_for(l, 1)) && buf_str(out, out->n > 0 ? " " : "");
    }
    if (enc == 1 && unicode_norm(cp, l, &norm_b, &norm_w) && norm_w != NULL) {
        if (out->n > 0 && !buf_str(out, " "))
            return 0;
        return buf_str(out, norm_w) && buf_str(out, " ");
    }
    if (enc == 1)
        b = norm_b >= 0 ? norm_b : cp1252(cp);
    if (S.caps == 1 && is_upper(cp)) {
        snprintf(a, sizeof a, "%s%s ", out->n > 0 ? " " : "", word_for(l, 0));
        if (!buf_str(out, a))
            return 0;
    }
    if (enc == 1)
        ts_mode = (b >= 0 && is_cp1252_alnum(cp1252_char(b))) || is_cp1252_alnum(cp) ? 1 : 2;
    else
        ts_mode = cp < 0x80 && ispunct((int)cp) ? 2 : 1;
    snprintf(a, sizeof a, " `ts%d ", ts_mode);
    if (!buf_str(out, a))
        return 0;
    if (cp == '`') {
        if (!buf_str(out, "` "))
            return 0;
    } else if (!put_char(out, enc, b, ch, chlen))
        return 0;
    return buf_str(out, " `ts0 ");
}

/* A character: said by name, a letter or a digit as the engine spells it (text mode 1 or 2). */
static int plan_char(plan *p, const char *data, size_t n, const clarus_language *l)
{
    buf out = { 0 };
    uint32_t cp = 0;
    int len = n > 0 ? utf8_decode((const unsigned char *)data, n, &cp) : 0;
    int ok;

    if (len == 0)                       /* nothing, or not UTF-8: nothing to say */
        return 1;
    if (strcmp(data, "space") == 0)
        ok = buf_str(&out, word_for(l, 1));
    else
        ok = append_spoken_char(&out, data, (size_t)len, cp, l);
    if (!ok) { free(out.s); return 0; }
    return plan_text(p, out.s);
}

/* A key name: "control_alt_f3", "shift_a", "page_down", "double-quote". */
static int plan_key(plan *p, const char *data, size_t n, const clarus_language *l)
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
            ok = append_spoken_char(&out, data + i, j - i, cp, l);
        } else {                                /* a name: its words */
            buf name = { 0 }, body = { 0 };
            for (size_t k = i; k < j; k++) {
                char c = data[k] == '-' ? ' ' : data[k];
                if (!buf_put(&name, &c, 1)) { ok = 0; break; }
            }
            ok = ok && render(&body, name.s, name.n, l, 0) && buf_str(&out, " ") &&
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

/* A language of the server's naming ("en", "en_US", "de-DE.UTF-8", "fr-CA", "en-AU") as a language
   of the build, or NULL. The library's own matching does the work; no language named is the
   default one. */
static const clarus_language *resolve_language(const char *lang)
{
    if (lang == NULL || *lang == '\0' || strcasecmp(lang, "NULL") == 0 || strcasecmp(lang, "none") == 0)
        return clarus_language_find(NULL);
    return clarus_language_find(lang);
}

/* The name the voice list gives a voice: its language's tag and its id, "en-US-adult-female-1". */
static void voice_slug(char *out, size_t cap, const clarus_voice *v)
{
    snprintf(out, cap, "%s-%s", v->language->tag, v->id);
}

/* A voice named as the list names them, or NULL. */
static const clarus_voice *resolve_voice(const char *name)
{
    for (size_t a = 0; a < clarus_language_count(); a++) {
        const clarus_language *l = clarus_language_get(a);
        for (size_t k = 0; k < l->voice_count; k++) {
            const clarus_voice *v = clarus_language_voice(l, k);
            char slug[NAME_LEN * 2];
            voice_slug(slug, sizeof slug, v);
            if (strcasecmp(slug, name) == 0)
                return v;
        }
    }
    return NULL;
}

/* The voice for the next message, from the settings; NULL if the language is not in the build. */
static const clarus_voice *choose_voice(void)
{
    const clarus_language *l;
    const clarus_voice *v;
    if (S.voice_name != NULL && (v = resolve_voice(S.voice_name)) != NULL)
        return v;
    if ((l = resolve_language(S.language)) == NULL)
        return NULL;
    v = clarus_language_voice(l, S.vtype);
    return v != NULL ? v : clarus_language_voice(l, 0);
}

/* Set the engine up for a message: the voice (and with it its language), then the server's rate,
   pitch, pitch range and volume about the voice's own numbers, and the text mode. */
static int apply_voice(const clarus_voice *v)
{
    int speed_top = S.cfg_speed_max < v->rate ? v->rate : S.cfg_speed_max;
    return clarus_engine_set_voice(S.e, v) == CLARUS_OK &&
           clarus_engine_set_param(S.e, CLARUS_PARAM_PITCH, scale_about(v->pitch, 100, S.pitch)) == CLARUS_OK &&
           clarus_engine_set_param(S.e, CLARUS_PARAM_PITCH_RANGE, scale_about(v->pitch_range, 100, S.range)) == CLARUS_OK &&
           clarus_engine_set_param(S.e, CLARUS_PARAM_RATE, scale_about(v->rate, speed_top, S.rate)) == CLARUS_OK &&
           clarus_engine_set_param(S.e, CLARUS_PARAM_VOLUME, scale_volume(v->volume, S.volume)) == CLARUS_OK &&
           clarus_engine_set_param(S.e, CLARUS_PARAM_TEXT_MODE, base_text_mode()) == CLARUS_OK;
}

/* ---- the engine's events ------------------------------------------------------------------------ */

static int on_event(void *user, const clarus_event *ev)
{
    (void)user;
    if (ev->type == CLARUS_EVENT_AUDIO && ev->sample_count > 0) {
        AudioTrack t;
        const union { uint16_t u; unsigned char c[2]; } probe = { 1 };
        t.bits = 16;
        t.num_channels = 1;
        t.sample_rate = (int)ev->sample_rate;
        t.num_samples = (int)ev->sample_count;
        t.samples = (short *)(uintptr_t)ev->samples;    /* the module library only reads them */
        module_tts_output_server(&t, probe.c[0] == 1 ? SPD_AUDIO_LE : SPD_AUDIO_BE);
    } else if (ev->type == CLARUS_EVENT_MARK && S.cur != NULL && ev->id >= 1 && ev->id <= S.cur->nnames) {
        const char *name = S.cur->names[ev->id - 1];
        module_report_index_mark(name);
        if (strncmp(name, "__spd_", 6) == 0) {
            S.cur->spd_left--;
            if (S.pause_req) {          /* just after a mark of the server's own: the pause point */
                S.outcome = OUT_PAUSE;
                return CLARUS_STOP;
            }
        }
    } else if (ev->type == CLARUS_EVENT_END) {
        return CLARUS_CONTINUE;
    }
    module_process(STDIN_FILENO, 0);    /* a STOP, PAUSE or QUIT of the server is seen here */
    if (S.closed || S.stop_req) {
        S.outcome = OUT_STOP;
        return CLARUS_STOP;
    }
    if (S.pause_req && S.cur != NULL && S.cur->spd_left <= 0) {
        S.outcome = OUT_STOP;           /* no mark of the server's to pause at: the same as a stop */
        return CLARUS_STOP;
    }
    return CLARUS_CONTINUE;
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
    clarus_status st;

    module_audio_set_server();          /* the audio goes to the server as events (module_tts_output_server) */
    st = clarus_engine_new(NULL, &S.e);
    if (st != CLARUS_OK) {
        fprintf(stderr, "sd_clarus: %s\n", clarus_status_string(st));
        *msg = strdup("The engine cannot be made.");
        return -1;
    }
    clarus_engine_set_handler(S.e, on_event, NULL);
    if (S.cfg_rate >= 0) {
        /* the codes of the old interface (0 8000, 1 11025, 2 22050 ... 6 48000) or hertz */
        static const int hz[7] = { 8000, 11025, 22050, 16000, 32000, 44100, 48000 };
        int rate = S.cfg_rate <= 6 ? hz[S.cfg_rate] : S.cfg_rate;
        if (clarus_engine_set_param(S.e, CLARUS_PARAM_SAMPLE_RATE, rate) != CLARUS_OK)
            fprintf(stderr, "sd_clarus: the engine refused the sample rate %d\n", S.cfg_rate);
    }
    if (S.cfg_wideband && clarus_engine_set_param(S.e, CLARUS_PARAM_WIDEBAND, 1) != CLARUS_OK)
        fprintf(stderr, "sd_clarus: the engine refused wideband\n");
    if (S.cfg_clarity > 0 && clarus_engine_set_param(S.e, CLARUS_PARAM_CLARITY, S.cfg_clarity) != CLARUS_OK)
        fprintf(stderr, "sd_clarus: the engine refused clarity %d\n", S.cfg_clarity);
    *msg = strdup("The engine is ready.");
    return *msg != NULL ? 0 : -1;
}

SPDVoice **module_list_voices(void)
{
    if (S.voices == NULL) {
        size_t nv = 0, k = 0;
        for (size_t a = 0; a < clarus_language_count(); a++)
            nv += clarus_language_get(a)->voice_count;
        S.voice_store = calloc(nv, sizeof *S.voice_store);
        S.voices = calloc(nv + 1, sizeof *S.voices);
        S.voice_names = calloc(nv, sizeof *S.voice_names);
        if (S.voice_store == NULL || S.voices == NULL || S.voice_names == NULL)
            return NULL;
        S.nvoices = nv;
        for (size_t a = 0; a < clarus_language_count(); a++) {
            const clarus_language *l = clarus_language_get(a);
            for (size_t i = 0; i < l->voice_count && k < nv; i++, k++) {
                char name[NAME_LEN * 2];
                voice_slug(name, sizeof name, clarus_language_voice(l, i));
                S.voice_names[k] = strdup(name);
                S.voice_store[k].name = S.voice_names[k];
                S.voice_store[k].language = (char *)(uintptr_t)l->tag;
                S.voice_store[k].variant = (char *)(uintptr_t)"none";
                S.voices[k] = &S.voice_store[k];
            }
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
                S.vtype = voice_types[i].voice;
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

/* The message's items into the engine, then the end of the utterance. */
static clarus_status speak_plan(const plan *p)
{
    clarus_status st = CLARUS_OK;
    for (int i = 0; i < p->n && st == CLARUS_OK; i++)
        st = p->it[i].text != NULL
           ? clarus_engine_push_text(S.e, p->it[i].text, CLARUS_NUL_TERMINATED, CLARUS_INPUT_ANNOTATIONS)
           : clarus_engine_push_mark(S.e, p->it[i].mark);
    if (st == CLARUS_OK)
        return clarus_engine_finish(S.e);
    if (st != CLARUS_ERR_CANCELLED) {   /* close the utterance a push left open */
        clarus_engine_cancel(S.e);
        clarus_engine_finish(S.e);
    }
    return st;
}

void module_speak_sync(const char *data, size_t bytes, SPDMessageType msgtype)
{
    plan p = { 0 };
    const clarus_voice *v;
    const clarus_language *l;
    clarus_status st;
    int ok = 1, base;
    const char *d = data;

    if (S.speaking || S.e == NULL) {    /* never inside a message, nor after QUIT */
        module_speak_error();
        return;
    }
    S.stop_req = S.pause_req = 0;
    S.outcome = OUT_END;
    if ((v = choose_voice()) == NULL) {
        fprintf(stderr, "sd_clarus: no voice for language %s\n", S.language != NULL ? S.language : "(none)");
        module_speak_error();
        return;
    }
    l = v->language;
    base = msgtype == SPD_MSGTYPE_TEXT || msgtype == SPD_MSGTYPE_SPELL ? base_text_mode() : 0;
    switch (msgtype) {
    case SPD_MSGTYPE_CHAR: ok = plan_char(&p, data, bytes, l); break;
    case SPD_MSGTYPE_KEY: ok = plan_key(&p, data, bytes, l); break;
    case SPD_MSGTYPE_SOUND_ICON: ok = plan_key(&p, data, bytes, l); break;   /* no sounds here: its name */
    default:
        while (bytes > 0 && isspace((unsigned char)*d)) { d++; bytes--; }
        if (bytes > 6 && strncasecmp(d, "<speak", 6) == 0 && (isspace((unsigned char)d[6]) || d[6] == '>')) {
            ok = plan_ssml(&p, d, bytes, l, base);
        } else {
            buf run = { 0 };
            ok = buf_put(&run, d, bytes) && plan_run(&p, &run, l, base);
            free(run.s);
        }
    }
    if (!ok || !apply_voice(v)) {
        plan_free(&p);
        module_speak_error();
        return;
    }
    S.cur = &p;
    S.speaking = 1;
    module_speak_ok();                  /* from here the server may stop us */
    module_report_event_begin();
    st = speak_plan(&p);
    S.speaking = 0;
    S.cur = NULL;
    plan_free(&p);
    if (S.closed) {                     /* QUIT came in the middle of the message */
        clarus_engine_free(S.e);
        S.e = NULL;
        return;
    }
    if (st == CLARUS_ERR_CANCELLED && S.outcome == OUT_PAUSE)
        module_report_event_pause();
    else if (st == CLARUS_ERR_CANCELLED || (st != CLARUS_OK && st != CLARUS_ERR_SYNTHESIS))
        module_report_event_stop();
    else
        module_report_event_end();      /* CLARUS_ERR_SYNTHESIS: there was nothing to say */
}

int module_close(void)
{
    S.closed = 1;
    if (!S.speaking) {                  /* else module_speak_sync frees it when the engine returns */
        clarus_engine_free(S.e);
        S.e = NULL;
    }
    free(S.voice_name);
    free(S.language);
    S.voice_name = S.language = NULL;
    if (S.voices != NULL) {
        for (size_t i = 0; i < S.nvoices; i++)
            free(S.voice_names[i]);
        free(S.voice_names);
        free(S.voice_store);
        free(S.voices);
        S.voices = NULL;
        S.voice_names = NULL;
        S.voice_store = NULL;
    }
    return 0;
}
