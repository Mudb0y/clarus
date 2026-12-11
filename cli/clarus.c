/*
 * clarus -- text to a wave file or a pipe.
 *
 * Uses only the published interface (include/eci.h). Well-formed UTF-8 text is converted to the
 * language's native encoding on the caller's side; anything else is passed through unchanged.
 *
 * Exit status: 0 done, 1 the engine or a file refused, 2 the command line was wrong.
 */
#include "claruscommon.h"      /* the programs' own header, in this directory */

static void usage(FILE *f)
{
    fputs("usage: clarus [options] [text ...]\n"
          "  -o FILE   write a wave file (default: standard output when it is not a terminal)\n"
          "  -f FILE   read the text from FILE (- is standard input)\n"
          "  -v N      preset voice, 1 to 8\n"
          "  -s N      speed\n"
          "  -p N      pitch baseline\n"
          "  -P N      pitch fluctuation\n"
          "  -V N      volume\n"
          "  -R N      sample rate: 0 to 6, or hertz\n"
          "  -C N      consonant clarity: 0 normal, 1 crisp consonants, 2 full clarity\n"
          "  -A        obey annotations in the text\n"
          "  -r        speed, pitch and volume in real-world units\n"
          "  -L ID     language (tag or number); -L list lists the languages\n"
          "  -l        print the voices of the language\n"
          "  -h        this text\n"
          "  --help    this text\n"
          "Text is taken from the arguments, else from -f, else from standard input.\n"
          "Options may stand anywhere among the words; -- ends them.\n", f);
}

typedef struct { ECIHand h; short *buf; clarus_samples out; int failed; } sink;

static ECICallbackReturn ECICALLBACKCONV on_message(ECIHand h, ECIMessage msg, long param, void *data)
{
    sink *k = data;
    (void)h;
    if (msg == eciWaveformBuffer && param > 0 && !k->failed)
        if (!clarus_samples_add(&k->out, k->buf, (size_t)param))
            k->failed = 1;
    return eciDataProcessed;
}

/* -l: the eight presets of the language, one a line, tab separated. */
static int print_voices(const clarus_settings *st)
{
    ECIHand h = clarus_make(st, "clarus");
    if (h == NULL_ECI_HAND)
        return 1;
    puts("voice\tname\tgender\thead_size\tpitch_baseline\tpitch_fluctuation\troughness\tbreathiness\tspeed\tvolume");
    for (int v = 1; v <= ECI_PRESET_VOICES; v++) {
        char name[ECI_VOICE_NAME_LENGTH + 2] = "";
        eciGetVoiceName(h, v, name);
        printf("%d\t%s", v, name);
        for (int k = 0; k < eciNumVoiceParams; k++)
            printf("\t%d", eciGetVoiceParam(h, v, (ECIVoiceParam)k));
        putchar('\n');
    }
    eciDelete(h);
    return 0;
}

static char *g_text;                        /* what atexit gives back: every way out frees it */
static void free_text(void) { free(g_text); }

int main(int argc, char **argv)
{
    clarus_settings st;
    const char *outpath = NULL, *infile = NULL;
    int list_voices = 0, dashdash = 0, nwords = 0;
    char *text = NULL;
    size_t len = 0;
    int rc = 1;

    clarus_settings_init(&st);
    atexit(free_text);
    clarus_want_status();                      /* eciProgStatus answers (claruscommon.h) */
    text = malloc(1);                       /* the words, joined by single spaces */
    for (int i = 1; i < argc; i++)
        len += strlen(argv[i]) + 1;
    if (text == NULL || (text = realloc(text, len + 1)) == NULL) return 1;
    g_text = text;
    len = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int t;
        if (dashdash || a[0] != '-' || a[1] == '\0') {
            if (nwords++) text[len++] = ' ';
            memcpy(text + len, a, strlen(a));
            len += strlen(a);
            continue;
        }
        if (strcmp(a, "--") == 0) { dashdash = 1; continue; }
        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) { usage(stdout); return 0; }
        if (strcmp(a, "-l") == 0) { list_voices = 1; continue; }
        if (strcmp(a, "-L") == 0 && i + 1 < argc && strcmp(argv[i + 1], "list") == 0)
            return clarus_list_languages();
        if (strcmp(a, "-o") == 0 || strcmp(a, "-f") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "clarus: option %s needs a value\n", a); return 2; }
            if (a[1] == 'o') outpath = argv[++i]; else infile = argv[++i];
            continue;
        }
        t = clarus_take_option(&st, "clarus", argc, argv, &i);
        if (t < 0) return 2;
        if (t == 0) { fprintf(stderr, "clarus: unknown option %s (-h lists them)\n", a); return 2; }
    }
    if (list_voices)
        return print_voices(&st);
    if (!outpath && clarus_isatty(stdout)) {
        fputs("clarus: standard output is a terminal; give -o FILE\n", stderr);
        return 2;
    }

    /* the text: words, else a file, else standard input */
    if (nwords == 0 || infile != NULL) {
        free(text);
        g_text = text = NULL;
        text = infile != NULL ? clarus_slurp_file(infile, &len) : clarus_slurp(stdin, &len);
        g_text = text;
        if (text == NULL) { fprintf(stderr, "clarus: cannot read %s\n", infile ? infile : "standard input"); return 1; }
    } else
        text[len] = '\0';

    {
        sink k;
        ECIHand h;
        char *bytes;
        FILE *f;
        int ok;
        memset(&k, 0, sizeof k);
        k.buf = malloc(2048 * sizeof(short));
        h = clarus_make(&st, "clarus");
        if (h == NULL_ECI_HAND || k.buf == NULL) { free(k.buf); return 1; }
        k.h = h;
        eciRegisterCallback(h, on_message, &k);
        if (!eciSetOutputBuffer(h, 2048, k.buf)) { fputs("clarus: the engine refused its output buffer\n", stderr); goto done; }
        if (st.rate >= 0 && eciSetParam(h, eciSampleRate, st.rate) < 0) {
            fprintf(stderr, "clarus: the engine refused the sample rate %d\n", st.rate);
            goto done;
        }
        bytes = clarus_recode_text(text, len, clarus_lang_in_force(h, &st));
        if (bytes == NULL) goto done;
        ok = eciAddText(h, bytes) && eciSynthesize(h);
        free(bytes);
        if (!ok) { fputs("clarus: the engine refused the text\n", stderr); goto done; }
        eciSynchronize(h);
        if (k.failed) { fputs("clarus: out of memory\n", stderr); goto done; }
        if (eciProgStatus(h) & ECI_SYNTHESIZINGERROR) {
            /* the engine kept no sound for text it was given (engine.h, clarus_engine_commit): no
               empty wave and no success */
            fputs("clarus: the engine could not speak the text\n", stderr);
            goto done;
        }
        f = clarus_open_out(outpath);
        if (f == NULL) { fprintf(stderr, "clarus: cannot write %s\n", outpath); goto done; }
        ok = clarus_write_wav(f, &k.out, clarus_rate_hz(eciGetParam(h, eciSampleRate)));
        if (f != stdout) ok = (fclose(f) == 0) && ok;
        if (!ok) { fputs("clarus: cannot write the wave\n", stderr); goto done; }
        rc = 0;
done:
        eciDelete(h);
        free(k.buf);
        free(k.out.s);
    }
    return rc;
}
