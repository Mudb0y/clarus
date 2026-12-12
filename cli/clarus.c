/*
 * clarus -- text to a wave file or a pipe, over libclarus (include/clarus.h) and nothing else.
 *
 * Text is UTF-8. Input that is not well-formed UTF-8 is taken to be Windows-1252 and converted,
 * so that a legacy text file still reads as written.
 *
 * Exit status: 0 done, 1 the engine or a file refused, 2 the command line was wrong.
 */
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clarus.h"

#ifdef _WIN32
#  include <fcntl.h>
#  include <io.h>
#  define is_terminal(f) _isatty(_fileno(f))
#else
#  include <unistd.h>
#  define is_terminal(f) isatty(fileno(f))
#endif

static const char *prog = "clarus";

static void usage(FILE *f)
{
    fputs("usage: clarus [options] [text ...]\n"
          "  -o FILE   write a wave file (default: standard output when it is not a terminal)\n"
          "  -f FILE   read the text from FILE (- is standard input)\n"
          "  -L TAG    language, a BCP 47 tag such as en-US or pt-BR; -L list lists them\n"
          "  -v VOICE  voice: 1 to 8, or a voice's id or name (-l lists them)\n"
          "  -s N      rate, 0 to 250\n"
          "  -p N      pitch, 0 to 100\n"
          "  -P N      pitch range, 0 to 100\n"
          "  -V N      volume, 0 to 100\n"
          "  -R HZ     sample rate in hertz: 8000, or 11025 to 48000 (default 11025)\n"
          "  -W        wideband: add the high band at sample rates above 11025\n"
          "  -C N      consonant clarity: 0 normal, 1 crisp consonants, 2 full clarity\n"
          "  -A        obey annotations in the text\n"
          "  -S        the text is an SSML document\n"
          "  -e FILE   also write the events (marks, phonemes, the end), one a line\n"
          "  -t        print the phonetic transcription instead of speaking\n"
          "  -l        print the voices of the language\n"
          "  -h        this text\n"
          "  --help    this text\n"
          "  --version the library's version\n"
          "Text is taken from the arguments, else from -f, else from standard input.\n"
          "Options may stand anywhere among the words; -- ends them.\n", f);
}

/* ---- small things -------------------------------------------------------------------------------- */

static int whole_number(const char *s, int32_t *out)
{
    char *end;
    long v;

    if (s == NULL || *s < '0' || *s > '9')
        return 0;
    errno = 0;
    v = strtol(s, &end, 10);
    if (errno != 0 || *end != '\0' || v > INT32_MAX)
        return 0;
    *out = (int32_t)v;
    return 1;
}

static int utf8_valid(const unsigned char *s, size_t n)
{
    size_t i = 0;

    while (i < n) {
        unsigned char b = s[i];
        size_t len;
        unsigned char lo = 0x80, hi = 0xBF;

        if (b < 0x80) { i++; continue; }
        if (b >= 0xC2 && b <= 0xDF) len = 2;
        else if (b >= 0xE0 && b <= 0xEF) { len = 3; if (b == 0xE0) lo = 0xA0; if (b == 0xED) hi = 0x9F; }
        else if (b >= 0xF0 && b <= 0xF4) { len = 4; if (b == 0xF0) lo = 0x90; if (b == 0xF4) hi = 0x8F; }
        else return 0;
        if (i + len > n || s[i + 1] < lo || s[i + 1] > hi)
            return 0;
        for (size_t k = 2; k < len; k++)
            if (s[i + k] < 0x80 || s[i + k] > 0xBF)
                return 0;
        i += len;
    }
    return 1;
}

/* Windows-1252 to UTF-8, malloc'ed. 0x80 to 0x9F are the code page's; its five holes are U+FFFD. */
static char *cp1252_to_utf8(const unsigned char *s, size_t n, size_t *out_len)
{
    static const uint16_t hi[32] = {
        0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
        0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD, 0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
        0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178 };
    char *out = malloc(n * 3 + 1);
    size_t o = 0;

    if (out == NULL)
        return NULL;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = s[i] >= 0x80 && s[i] <= 0x9F ? hi[s[i] - 0x80] : s[i];

        if (c < 0x80) {
            out[o++] = (char)c;
        } else if (c < 0x800) {
            out[o++] = (char)(0xC0 | c >> 6);
            out[o++] = (char)(0x80 | (c & 0x3F));
        } else {
            out[o++] = (char)(0xE0 | c >> 12);
            out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (c & 0x3F));
        }
    }
    out[o] = '\0';
    *out_len = o;
    return out;
}

/* The whole of a stream, malloc'ed and NUL-terminated; NULL on failure. */
static char *slurp(FILE *f, size_t *len)
{
    size_t cap = 4096, n = 0;
    char *b = malloc(cap);

    if (b == NULL)
        return NULL;
    for (;;) {
        n += fread(b + n, 1, cap - n - 1, f);
        if (n < cap - 1)
            break;
        char *nb = realloc(b, cap * 2);
        if (nb == NULL) { free(b); return NULL; }
        b = nb;
        cap *= 2;
    }
    if (ferror(f)) { free(b); return NULL; }
    b[n] = '\0';
    *len = n;
    return b;
}

static char *slurp_file(const char *path, size_t *len)
{
    FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "rb");
    char *b;

    if (f == NULL)
        return NULL;
    b = slurp(f, len);
    if (f != stdin)
        fclose(f);
    return b;
}

/* A text field of an event line: backslash, tab, line feed, carriage return and the other
   control characters escaped; everything else (UTF-8 included) as it is. */
static void put_field(FILE *f, const char *s)
{
    for (; *s != '\0'; s++) {
        unsigned char c = (unsigned char)*s;

        switch (c) {
        case '\\': fputs("\\\\", f); break;
        case '\t': fputs("\\t", f); break;
        case '\n': fputs("\\n", f); break;
        case '\r': fputs("\\r", f); break;
        default:
            if (c < 0x20 || c == 0x7F) fprintf(f, "\\x%02x", c);
            else fputc(c, f);
        }
    }
}

/* ---- the wave ------------------------------------------------------------------------------------- */

typedef struct {
    int16_t *s;
    size_t   n, cap;
    uint32_t rate;
    FILE    *events;
    int      failed;
} take;

static int on_event(void *user, const clarus_event *ev)
{
    take *t = user;

    switch (ev->type) {
    case CLARUS_EVENT_AUDIO:
        if (t->n + ev->sample_count > t->cap) {
            size_t cap = t->cap != 0 ? t->cap : 65536;
            int16_t *ns;

            while (cap < t->n + ev->sample_count)
                cap *= 2;
            ns = realloc(t->s, cap * sizeof *ns);
            if (ns == NULL) {
                t->failed = 1;
                return CLARUS_STOP;
            }
            t->s = ns;
            t->cap = cap;
        }
        memcpy(t->s + t->n, ev->samples, ev->sample_count * sizeof *t->s);
        t->n += ev->sample_count;
        break;
    case CLARUS_EVENT_MARK:
        if (t->events != NULL) {
            fprintf(t->events, "%llu\tmark\t", (unsigned long long)ev->offset);
            if (ev->name != NULL) put_field(t->events, ev->name);
            else fprintf(t->events, "%ld", (long)ev->id);
            fputc('\n', t->events);
        }
        break;
    case CLARUS_EVENT_PHONEME:
        if (t->events != NULL) {
            const clarus_mouth *m = &ev->mouth;

            fprintf(t->events, "%llu\tphoneme\t", (unsigned long long)ev->offset);
            put_field(t->events, ev->name);
            fprintf(t->events, "\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", m->height, m->width, m->upturn, m->jaw_open,
                    m->teeth_upper, m->teeth_lower, m->tongue, m->lip_tension);
        }
        break;
    case CLARUS_EVENT_SOUND:
        if (t->events != NULL) {
            fprintf(t->events, "%llu\tsound\t", (unsigned long long)ev->offset);
            put_field(t->events, ev->name);
            fputc('\n', t->events);
        }
        break;
    case CLARUS_EVENT_END:
        t->rate = ev->sample_rate;
        if (t->events != NULL)
            fprintf(t->events, "%llu\tend\t%u\n", (unsigned long long)ev->offset, (unsigned)ev->sample_rate);
        break;
    }
    return CLARUS_CONTINUE;
}

static void put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

/* A canonical 44-byte header, then the samples as signed sixteen-bit little endian. */
static int write_wav(FILE *f, const take *t)
{
    unsigned char h[44];
    uint32_t bytes = (uint32_t)(t->n * 2);

    memcpy(h, "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\0\0\0\0\0\0\0\0\x02\0\x10\0data\0\0\0", 44);
    put32(h + 4, 36 + bytes);
    put32(h + 24, t->rate);
    put32(h + 28, t->rate * 2);
    put32(h + 40, bytes);
    if (fwrite(h, 1, 44, f) != 44)
        return 0;
    for (size_t i = 0; i < t->n; i++) {
        unsigned char b[2];

        b[0] = (unsigned char)(t->s[i] & 0xFF);
        b[1] = (unsigned char)((uint16_t)t->s[i] >> 8);
        if (fwrite(b, 1, 2, f) != 2)
            return 0;
    }
    return fflush(f) == 0;
}

static FILE *open_out(const char *path)
{
    if (path == NULL || strcmp(path, "-") == 0) {
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        return stdout;
    }
    return fopen(path, "wb");
}

/* ---- listings -------------------------------------------------------------------------------------- */

/* -L list: one line a language, tab separated: tag, English name, own name, voices. */
static int list_languages(void)
{
    for (size_t i = 0; i < clarus_language_count(); i++) {
        const clarus_language *l = clarus_language_get(i);

        printf("%s\t%s\t%s\t%zu\n", l->tag, l->name, l->native_name, l->voice_count);
    }
    return 0;
}

/* -l: the voices of the language, one a line, tab separated, after a header line. */
static int list_voices(const clarus_language *l)
{
    puts("voice\tid\tname\tgender\thead_size\tpitch\tpitch_range\troughness\tbreathiness\trate\tvolume");
    for (size_t i = 0; i < l->voice_count; i++) {
        const clarus_voice *v = clarus_language_voice(l, i);

        printf("%zu\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n", i + 1, v->id, v->name, (int)v->gender,
               (int)v->head_size, (int)v->pitch, (int)v->pitch_range, (int)v->roughness, (int)v->breathiness,
               (int)v->rate, (int)v->volume);
    }
    return 0;
}

/* ---- the command line ------------------------------------------------------------------------------- */

typedef struct {
    clarus_param param;
    char         option;
    int32_t      value;
    int          given;
} setting;

static char *g_text;                        /* what atexit gives back: every way out frees it */
static void free_text(void) { free(g_text); }

int main(int argc, char **argv)
{
    setting set[] = {
        { CLARUS_PARAM_RATE, 's', 0, 0 },        { CLARUS_PARAM_PITCH, 'p', 0, 0 },
        { CLARUS_PARAM_PITCH_RANGE, 'P', 0, 0 }, { CLARUS_PARAM_VOLUME, 'V', 0, 0 },
        { CLARUS_PARAM_SAMPLE_RATE, 'R', 0, 0 }, { CLARUS_PARAM_CLARITY, 'C', 0, 0 },
    };
    const int nset = (int)(sizeof set / sizeof set[0]);
    const char *outpath = NULL, *infile = NULL, *evpath = NULL, *language = NULL, *voice_arg = NULL;
    int want_voices = 0, transcribe = 0, wideband = 0, dashdash = 0, nwords = 0;
    unsigned flags = 0;
    const clarus_language *lang;
    const clarus_voice *voice = NULL;
    clarus_engine *e = NULL;
    clarus_status st;
    take t;
    char *text;
    size_t len = 0;
    int rc = 1;

    atexit(free_text);
    for (int i = 1; i < argc; i++)
        len += strlen(argv[i]) + 1;
    if ((text = malloc(len + 1)) == NULL)
        return 1;
    g_text = text;
    len = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int k;

        if (dashdash || a[0] != '-' || a[1] == '\0') {      /* a word: the words joined by spaces */
            if (nwords++ != 0)
                text[len++] = ' ';
            memcpy(text + len, a, strlen(a));
            len += strlen(a);
            continue;
        }
        if (strcmp(a, "--") == 0) { dashdash = 1; continue; }
        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) { usage(stdout); return 0; }
        if (strcmp(a, "--version") == 0) { printf("clarus %s\n", clarus_version_string()); return 0; }
        if (a[2] != '\0') {
            fprintf(stderr, "%s: unknown option %s (-h lists them)\n", prog, a);
            return 2;
        }
        switch (a[1]) {
        case 'A': flags |= CLARUS_INPUT_ANNOTATIONS; continue;
        case 'S': flags |= CLARUS_INPUT_SSML; continue;
        case 'l': want_voices = 1; continue;
        case 't': transcribe = 1; continue;
        case 'W': wideband = 1; continue;
        case 'o': case 'f': case 'e': case 'L': case 'v':
        case 's': case 'p': case 'P': case 'V': case 'R': case 'C':
            break;
        default:
            fprintf(stderr, "%s: unknown option %s (-h lists them)\n", prog, a);
            return 2;
        }
        if (i + 1 >= argc) {
            fprintf(stderr, "%s: option %s needs a value\n", prog, a);
            return 2;
        }
        a = argv[++i];
        switch (argv[i - 1][1]) {
        case 'o': outpath = a; continue;
        case 'f': infile = a; continue;
        case 'e': evpath = a; continue;
        case 'L':
            if (strcmp(a, "list") == 0)
                return list_languages();
            language = a;
            continue;
        case 'v': voice_arg = a; continue;
        default: break;
        }
        for (k = 0; k < nset && set[k].option != argv[i - 1][1]; k++)
            ;
        {
            int32_t lo = 0, hi = 0;

            (void)clarus_param_range(set[k].param, &lo, &hi);
            if (!whole_number(a, &set[k].value) || set[k].value < lo || set[k].value > hi ||
                (set[k].param == CLARUS_PARAM_SAMPLE_RATE && set[k].value != 8000 && set[k].value < 11025)) {
                if (set[k].param == CLARUS_PARAM_SAMPLE_RATE)
                    fprintf(stderr, "%s: -R wants a rate in hertz: 8000, or 11025 to 48000\n", prog);
                else
                    fprintf(stderr, "%s: -%c wants a whole number from %ld to %ld, not '%s'\n", prog, set[k].option,
                            (long)lo, (long)hi, a);
                return 2;
            }
            set[k].given = 1;
        }
    }
    if ((flags & CLARUS_INPUT_ANNOTATIONS) && (flags & CLARUS_INPUT_SSML)) {
        fprintf(stderr, "%s: -A and -S do not go together\n", prog);
        return 2;
    }

    lang = clarus_language_find(language);
    if (lang == NULL) {
        fprintf(stderr, "%s: no language %s in this build (-L list lists them)\n", prog, language);
        return 2;
    }
    if (voice_arg != NULL) {
        int32_t n;

        voice = whole_number(voice_arg, &n) ? (n >= 1 && (size_t)n <= lang->voice_count
                                               ? clarus_language_voice(lang, (size_t)n - 1) : NULL)
                                            : clarus_language_find_voice(lang, voice_arg);
        if (voice == NULL) {
            fprintf(stderr, "%s: no voice %s in %s (-l lists them)\n", prog, voice_arg, lang->tag);
            return 2;
        }
    }
    if (want_voices)
        return list_voices(lang);
    if (!transcribe && outpath == NULL && is_terminal(stdout)) {
        fprintf(stderr, "%s: standard output is a terminal; give -o FILE\n", prog);
        return 2;
    }

    /* the text: words, else a file, else standard input */
    if (nwords == 0 || infile != NULL) {
        free(text);
        g_text = text = infile != NULL ? slurp_file(infile, &len) : slurp(stdin, &len);
        if (text == NULL) {
            fprintf(stderr, "%s: cannot read %s\n", prog, infile != NULL ? infile : "standard input");
            return 1;
        }
    }
    text[len] = '\0';
    if (!utf8_valid((const unsigned char *)text, len)) {
        char *u = cp1252_to_utf8((const unsigned char *)text, len, &len);

        if (u == NULL)
            return 1;
        free(text);
        g_text = text = u;
    }

    memset(&t, 0, sizeof t);
    t.rate = 11025;
    st = clarus_engine_new(lang->tag, &e);
    if (st == CLARUS_OK && voice != NULL)
        st = clarus_engine_set_voice(e, voice);
    for (int k = 0; st == CLARUS_OK && k < nset; k++)
        if (set[k].given)
            st = clarus_engine_set_param(e, set[k].param, set[k].value);
    if (st == CLARUS_OK && wideband)
        st = clarus_engine_set_param(e, CLARUS_PARAM_WIDEBAND, 1);
    if (st != CLARUS_OK) {
        fprintf(stderr, "%s: %s\n", prog, clarus_status_string(st));
        goto done;
    }
    if (evpath != NULL) {
        t.events = strcmp(evpath, "-") == 0 ? stdout : fopen(evpath, "wb");
        if (t.events == NULL) {
            fprintf(stderr, "%s: cannot write %s\n", prog, evpath);
            goto done;
        }
        (void)clarus_engine_set_param(e, CLARUS_PARAM_PHONEME_EVENTS, 1);
    }
    (void)clarus_engine_set_handler(e, on_event, &t);

    if (transcribe) {
        char *ph = NULL;

        st = clarus_engine_phonemize(e, text, len, flags, &ph);
        if (st != CLARUS_OK) {
            fprintf(stderr, "%s: %s\n", prog, clarus_status_string(st));
            goto done;
        }
        puts(ph);
        clarus_free(ph);
        rc = 0;
        goto done;
    }

    st = clarus_engine_speak(e, text, len, flags);
    if (t.failed) {
        fprintf(stderr, "%s: out of memory\n", prog);
        goto done;
    }
    if (st != CLARUS_OK) {
        /* CLARUS_ERR_SYNTHESIS: the engine kept no sound for text it was given: no empty wave
           and no success */
        fprintf(stderr, "%s: %s\n", prog, clarus_status_string(st));
        goto done;
    }
    {
        FILE *f = open_out(outpath);
        int ok;

        if (f == NULL) {
            fprintf(stderr, "%s: cannot write %s\n", prog, outpath);
            goto done;
        }
        ok = write_wav(f, &t);
        if (f != stdout)
            ok = fclose(f) == 0 && ok;
        if (!ok) {
            fprintf(stderr, "%s: cannot write the wave\n", prog);
            goto done;
        }
    }
    rc = 0;
done:
    if (t.events != NULL && t.events != stdout && fclose(t.events) != 0 && rc == 0) {
        fprintf(stderr, "%s: cannot write %s\n", prog, evpath);
        rc = 1;
    }
    clarus_engine_free(e);
    free(t.s);
    return rc;
}
