/*
 * clarus-events -- prints every callback event delivered by the engine, one per line with sample
 * offset, or with -G prints the generated phonemes as text. Uses only the published interface.
 *
 * A line is tab separated: the count of samples, what the line is, then
 *   phoneme    name, language as 0x and eight hexadecimal digits, the eight mouth numbers
 *   index      the number given to eciInsertIndex
 *   string     the name of a mark (` ui"name")           audio   the name of a mark (` aud"name")
 *   word       the message's parameter                    message  the message number and its parameter
 *   phonemes   what -G reports (the phoneme buffer)       waveform the samples of a buffer (--waveform)
 *   end        the utterance's number (1) and the rate in hertz; its count is the whole utterance
 * A backslash, tab, line feed, carriage return, backspace and every byte outside printing ASCII
 * in a text field is written \\ \t \n \r \b and \xHH.
 */
#include "claruscommon.h"      /* the programs' own header, in this directory */

static void usage(FILE *f)
{
    fputs("usage: clarus-events [options] [--] [text ...]\n"
          "  -t TEXT   add text            -i N   insert index mark N      -f FILE  add the text of FILE\n"
          "  (those three, and bare words, are acted on in the order given)\n"
          "  -o FILE   write the lines there (default standard output)\n"
          "  -w FILE   also write the wave, as clarus would\n"
          "  -N        do not ask for phoneme records (index marks only)\n"
          "  -G        ask for the phonemes as text instead of speaking\n"
          "  --waveform  also a line for every waveform buffer\n"
          "  -v N -s N -p N -P N -V N -R N -C N -A -r -L ID   as clarus; -L list lists the languages\n"
          "  --session FILE  play a session file (.cls) from tests/corpus: event lines go to -o,\n"
          "            lines go to -o, utterance k's samples to -w (k > 1: before the extension .k)\n"
          "  -h        this text\n"
          "  --help    this text\n", f);
}

typedef struct {
    ECIHand h;
    short *buf;
    FILE *lines;
    clarus_samples wav;
    int want_wav, waveform_lines, failed;
    long delivered;
} state;

static void put_escaped(FILE *f, const unsigned char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char c = s[i];
        switch (c) {
        case '\\': fputs("\\\\", f); break;
        case '\t': fputs("\\t", f); break;
        case '\n': fputs("\\n", f); break;
        case '\r': fputs("\\r", f); break;
        case '\b': fputs("\\b", f); break;
        default:
            if (c < 0x20 || c >= 0x7F) fprintf(f, "\\x%02x", c);
            else fputc(c, f);
        }
    }
}

/* The messages whose parameter is the low 32 bits of an address the library keeps below 4 GiB. */
static const void *low_address(long param) { return (const void *)(uintptr_t)(uint32_t)param; }

static ECICallbackReturn ECICALLBACKCONV on_message(ECIHand h, ECIMessage msg, long param, void *data)
{
    state *s = data;
    (void)h;
    switch (msg) {
    case eciWaveformBuffer:
        if (param > 0) {
            if (s->want_wav && !clarus_samples_add(&s->wav, s->buf, (size_t)param)) s->failed = 1;
            if (s->waveform_lines) fprintf(s->lines, "%ld\twaveform\t%ld\n", s->delivered, param);
            s->delivered += param;
        }
        break;
    case eciPhonemeBuffer:
        /* -G only: the bytes are in the buffer given to eciGeneratePhonemes, which is s->buf */
        fprintf(s->lines, "%ld\tphonemes\t", s->delivered);
        put_escaped(s->lines, (const unsigned char *)s->buf, strnlen((const char *)s->buf, (size_t)param));
        fputc('\n', s->lines);
        break;
    case eciIndexReply:
        fprintf(s->lines, "%ld\tindex\t%d\n", s->delivered, (int)param);
        break;
    case eciPhonemeIndexReply: {
        ECIMouthData m;
        memcpy(&m, low_address(param), sizeof m);
        fprintf(s->lines, "%ld\tphoneme\t", s->delivered);
        put_escaped(s->lines, m.phoneme.sz, strnlen((const char *)m.phoneme.sz, eciPhonemeLength));
        fprintf(s->lines, "\t0x%08x\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n", (unsigned)m.eciLanguageDialect,
                m.mouthHeight, m.mouthWidth, m.mouthUpturn, m.jawOpen, m.teethUpperVisible,
                m.teethLowerVisible, m.tonguePosn, m.lipTension);
        break;
    }
    case eciStringIndexReply:
    case eciAudioIndexReply: {
        const char *name = low_address(param);
        fprintf(s->lines, "%ld\t%s\t", s->delivered, msg == eciStringIndexReply ? "string" : "audio");
        put_escaped(s->lines, (const unsigned char *)name, strlen(name));
        fputc('\n', s->lines);
        break;
    }
    case eciWordIndexReply:
        fprintf(s->lines, "%ld\tword\t%ld\n", s->delivered, param);
        break;
    default:
        fprintf(s->lines, "%ld\tmessage\t%d\t%ld\n", s->delivered, (int)msg, param);
    }
    return eciDataProcessed;
}

/* ---- a session (.cls files in tests/corpus) ----------------------------------------------------
 * Plays defaults, creates the instance, applies one-shot settings (callback, buffer, rate,
 * wideband, SSML filter, dictionaries), and then runs steps in order. Utterance k ends with
 * `end k RATE` with sample offsets starting at 0; waves go to wavpath (or wavpath with `.k`
 * before the extension for k > 1). Exit status 77 if the session's language or an item is
 * unsupported in this build. */

static int sess_unescape(char *s)       /* in place C-style escapes; returns new length */
{
    char *o = s, *i = s;
    while (*i) {
        if (*i != '\\') { *o++ = *i++; continue; }
        i++;
        switch (*i) {
        case '\\': *o++ = '\\'; i++; break;
        case 't': *o++ = '\t'; i++; break;
        case 'n': *o++ = '\n'; i++; break;
        case 'r': *o++ = '\r'; i++; break;
        case 'b': *o++ = '\b'; i++; break;
        case 'x': {
            unsigned v;
            if (sscanf(i + 1, "%2x", &v) == 1 && i[1] && i[2]) { *o++ = (char)v; i += 3; break; }
            *o++ = '\\';
            break;
        }
        default: *o++ = '\\'; break;
        }
    }
    *o = '\0';
    return (int)(o - s);
}

static const struct { const char *name; int num; } sess_params[] = {
    { "synth-mode", 0 }, { "input-type", 1 }, { "annotations", 1 }, { "text-mode", 2 },
    { "dictionary", 3 }, { "sample-rate", 5 }, { "rate", 5 }, { "want-phoneme-indices", 7 },
    { "real-world-units", 8 }, { "language-dialect", 9 }, { "language", 9 }, { "number-mode", 10 },
    { "phrase-prediction", 11 }, { "romanizer", 12 }, { "wideband", 32 }, { "pause-mode", 33 },
    { "built-in-dict", 34 }, { "clarity", 35 },
};
static const char *const sess_vnames[] = { "gender", "head-size", "pitch-baseline",
    "pitch-fluctuation", "roughness", "breathiness", "speed", "volume" };

static int sess_param(const char *n)
{
    int v;
    if (clarus_number(n, &v)) return v;
    for (size_t i = 0; i < sizeof sess_params / sizeof sess_params[0]; i++)
        if (strcmp(n, sess_params[i].name) == 0) return sess_params[i].num;
    return -1;
}

static int sess_vparam(const char *n)
{
    int v;
    if (clarus_number(n, &v)) return v;
    if (strcmp(n, "pitch") == 0) return eciPitchBaseline;
    if (strcmp(n, "fluctuation") == 0) return eciPitchFluctuation;
    for (int i = 0; i < eciNumVoiceParams; i++)
        if (strcmp(n, sess_vnames[i]) == 0) return i;
    return -1;
}

static int sess_value(int param, const char *v, int *out)
{
    unsigned id;
    if (param == eciLanguageDialect && clarus_parse_lang(v, &id)) { *out = (int)id; return 1; }
    return clarus_number(v, out);
}

typedef struct { char *word, *arg; } sitem;

static void wave_name(char *buf, size_t n, const char *base, int utt)
{
    const char *dot = strrchr(base, '.'), *slash = strrchr(base, '/');
    if (utt <= 1) snprintf(buf, n, "%s", base);
    else if (dot == NULL || (slash != NULL && dot < slash)) snprintf(buf, n, "%s.%d", base, utt);
    else snprintf(buf, n, "%.*s.%d%s", (int)(dot - base), base, utt, dot);
}

static int is_step(const char *w)
{
    static const char *const steps[] = { "text", "index", "set", "vset", "copy-voice", "dict-entry",
                                         "dict", "then", "stop", "reset" };
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++)
        if (strcmp(w, steps[i]) == 0) return 1;
    return 0;
}

static int dict_volume(const char *v)
{
    int n;
    if (strcmp(v, "main") == 0) return 0;
    if (strcmp(v, "root") == 0) return 1;
    if (strcmp(v, "abbv") == 0) return 2;
    return clarus_number(v, &n) ? n : -1;
}

/* The status the engine keeps for the utterance that has just ended: it could not speak the text
   it was given (eciProgStatus, ECI_SYNTHESIZINGERROR; engine.h, clarus_core_commit). Said on the
   standard error and answered with the exit status, never with silence and success. The status is
   cleared, so that the next utterance of a session is judged by itself. */
static int could_not_speak(ECIHand h)
{
    if ((eciProgStatus(h) & ECI_SYNTHESIZINGERROR) == 0)
        return 0;
    eciClearErrors(h);
    fputs("clarus-events: the engine could not speak the text\n", stderr);
    return 1;
}

static int play_session(const char *path, const char *outpath, const char *wavpath, int no_phonemes,
                        int waveform_lines, state *s)
{
    FILE *f = fopen(path, "rb");
    sitem *it = NULL;
    size_t nit = 0, cap = 0, k = 0;
    char *line = NULL;
    size_t lcap = 0;
    ssize_t len;
    int rc = 1, unspoken = 0, utt = 1, pending = 0, set_dict = 0, stepping = 0, ended = 0, have_dict = 0;
    int bufsize = 2048, rate = -1, wide = 0, clarity = -1, annot = 0, real = 0, voice = 0, vp[eciNumVoiceParams];
    const char *lang = NULL, *ssml = NULL;
    unsigned lid = 0;
    ECIHand h = NULL_ECI_HAND;
    ECIDictHand dict = NULL;
    ECIFilterHand filt = NULL;
    int sleft = 0;
    char nm[4096];                      /* a wave file's name: one buffer for both places that make
                                           one, as clang at -O0 gives each block its own */

    if (f == NULL) { fprintf(stderr, "clarus-events: cannot read %s\n", path); return 1; }
    while ((len = getline(&line, &lcap, f)) >= 0) {
        char *sp;
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len == 0 || line[0] == '#') continue;
        if (nit == cap) { cap = cap ? 2 * cap : 32; it = realloc(it, cap * sizeof *it); if (!it) return 1; }
        sp = strchr(line, ' ');
        if (sp) *sp++ = '\0';
        it[nit].word = strdup(line);
        it[nit].arg = sp ? strdup(sp) : NULL;
        nit++;
    }
    free(line);
    fclose(f);
    for (int j = 0; j < eciNumVoiceParams; j++) vp[j] = -1;

    /* the defaults, the language, the settings made once */
    for (; k < nit; k++) {
        sitem *x = &it[k];
        if (strcmp(x->word, "lang") == 0 && x->arg) { lang = x->arg; continue; }
        if (strcmp(x->word, "default") == 0 && x->arg) {
            char *v = strchr(x->arg, ' ');
            int p, val;
            if (!v) { fprintf(stderr, "clarus-events: default wants NAME VALUE\n"); goto out; }
            *v++ = '\0';
            p = sess_param(x->arg);
            if (p < 0 || !sess_value(p, v, &val) || eciSetDefaultParam((ECIParam)p, val) < 0) {
                fprintf(stderr, "clarus-events: eciSetDefaultParam(%s, %s) is refused\n", x->arg, v);
                goto out;
            }
            continue;
        }
        if (is_step(x->word)) break;
        if (strcmp(x->word, "annotations") == 0) annot = 1;
        else if (strcmp(x->word, "real-world") == 0) real = 1;
        else if (strcmp(x->word, "voice") == 0 && x->arg) voice = atoi(x->arg);
        else if (strcmp(x->word, "vparam") == 0 && x->arg) {
            char *v = strchr(x->arg, ' ');
            int p, val;
            if (!v) goto out;
            *v++ = '\0';
            p = sess_vparam(x->arg);
            if (p < 0 || p >= eciNumVoiceParams || !clarus_number(v, &val)) goto out;
            vp[p] = val;
        }
        else if (strcmp(x->word, "buffer") == 0 && x->arg) bufsize = atoi(x->arg);
        else if (strcmp(x->word, "rate") == 0 && x->arg) rate = atoi(x->arg);
        else if (strcmp(x->word, "wideband") == 0) wide = 1;
        else if (strcmp(x->word, "clarity") == 0 && x->arg) clarity = atoi(x->arg);
        else if (strcmp(x->word, "ssml") == 0 && x->arg) ssml = x->arg;
        else {
            fprintf(stderr, "clarus-events: \"%s\" is not an item of a session here: is not implemented yet\n", x->word);
            rc = 77;
            goto out;
        }
    }
    if (lang) {
        if (!clarus_parse_lang(lang, &lid)) { fprintf(stderr, "clarus-events: unknown language %s\n", lang); goto out; }
        h = eciNewEx((ECILanguageDialect)lid);
    } else {
        h = eciNew();
    }
    if (h == NULL_ECI_HAND) {
        fprintf(stderr, "clarus-events: the engine cannot make an instance (language %s) here: is not implemented yet\n",
                lang ? lang : "default");
        rc = 77;
        goto out;
    }
    if (bufsize < 1) bufsize = 2048;
    s->buf = malloc((size_t)bufsize * sizeof(short) > 8192 ? (size_t)bufsize * sizeof(short) : 8192);
    s->lines = outpath ? fopen(outpath, "wb") : stdout;
    if (s->buf == NULL || s->lines == NULL) { fprintf(stderr, "clarus-events: cannot write %s\n", outpath); goto out; }
    s->want_wav = wavpath != NULL;
    s->waveform_lines = waveform_lines;
    s->h = h;
#define NEED(call, what) do { if ((call) < 0) { fprintf(stderr, "clarus-events: the engine refused %s\n", what); goto out; } } while (0)
    if (annot) NEED(eciSetParam(h, eciInputType, 1), "annotations");
    if (real) NEED(eciSetParam(h, eciRealWorldUnits, 1), "real-world units");
    if (!no_phonemes) NEED(eciSetParam(h, eciWantPhonemeIndices, 1), "phoneme indices");
    if (voice && !eciCopyVoice(h, voice, 0)) { fputs("clarus-events: the engine refused the preset voice\n", stderr); goto out; }
    for (int j = 0; j < eciNumVoiceParams; j++)
        if (vp[j] >= 0) NEED(eciSetVoiceParam(h, 0, (ECIVoiceParam)j, vp[j]), "a voice parameter");
    eciRegisterCallback(h, on_message, s);
    if (!eciSetOutputBuffer(h, bufsize, s->buf)) { fputs("clarus-events: the engine refused its output buffer\n", stderr); goto out; }
    if (rate >= 0) NEED(eciSetParam(h, eciSampleRate, rate), "the sample rate");
    if (wide) NEED(eciSetParam(h, eciWideband, 1), "wideband");
    if (clarity >= 0) NEED(eciSetParam(h, eciClarity, clarity), "clarity");
    if (ssml) {
        int how = strcmp(ssml, "auto") == 0 ? 2 : strcmp(ssml, "activate") == 0 ? 1 : 0;
        PGETFILTEROBJECT entry;
        ECIFilterAttrib attr;
        int (ECICALL *reader)(unsigned int, void **) = ssmlFilterGetObject;
        memcpy(&entry, &reader, sizeof entry);
        if (how == 0 || how == 1 || how == 2) {
            if (eciRegisterFilter(h, 0, &entry, &attr, how == 2) != 0) { fputs("clarus-events: the engine refused the SSML reader\n", stderr); goto out; }
            if (how < 2) {
                filt = eciNewFilter(h, 0, 1);
                if (filt == NULL) { fputs("clarus-events: the engine refused a new filter\n", stderr); goto out; }
                if (how == 1 && eciActivateFilter(h, filt) != 0) { fputs("clarus-events: the engine refused to activate the filter\n", stderr); goto out; }
            }
        }
        if (how == 0) sleft = 1;       /* convert */
    }
    for (size_t j = k; j < nit; j++)
        if (strcmp(it[j].word, "dict") == 0 || strcmp(it[j].word, "dict-entry") == 0) have_dict = 1;
    if (have_dict && (dict = eciNewDict(h)) == NULL) { fputs("clarus-events: the engine refused a new dictionary set\n", stderr); goto out; }

    for (; k < nit; k++) {
        sitem *x = &it[k];
        const char *w = x->word;
        int isdict = strcmp(w, "dict") == 0 || strcmp(w, "dict-entry") == 0;
        stepping = 1;
        ended = strcmp(w, "then") == 0;
        if (!isdict && set_dict) {
            if (eciSetDict(h, dict) != 0) { fputs("clarus-events: eciSetDict is refused\n", stderr); goto out; }
            set_dict = 0;
        }
        if (strcmp(w, "text") == 0) {
            char *t = x->arg ? x->arg : (char *)"";
            char *conv = NULL;
            if (x->arg) sess_unescape(t);
            if (sleft) {
                if (eciGetFilteredText(h, filt, t, &conv) < 0 || conv == NULL) { fputs("clarus-events: the engine refused to filter\n", stderr); goto out; }
                fprintf(s->lines, "%ld\tfiltered\t", s->delivered);
                put_escaped(s->lines, (const unsigned char *)conv, strlen(conv));
                fputc('\n', s->lines);
                t = conv;
            }
            if (!eciAddText(h, t)) { fputs("clarus-events: the engine refused the text\n", stderr); goto out; }
            pending++;
        } else if (strcmp(w, "index") == 0 && x->arg) {
            if (!eciInsertIndex(h, atoi(x->arg))) { fputs("clarus-events: the engine refused the index\n", stderr); goto out; }
            pending++;
        } else if (strcmp(w, "set") == 0 && x->arg) {
            char *v = strchr(x->arg, ' ');
            int p, val;
            if (!v) goto out;
            *v++ = '\0';
            p = sess_param(x->arg);
            if (p < 0 || !sess_value(p, v, &val)) goto out;
            if (eciSetParam(h, (ECIParam)p, val) < 0) {
                fprintf(stderr, "clarus-events: the engine refused %s%s\n", x->arg,
                        p == eciLanguageDialect ? " (a language this build lacks: is not implemented yet)" : "");
                if (p == eciLanguageDialect) rc = 77;
                goto out;
            }
        } else if (strcmp(w, "vset") == 0 && x->arg) {
            char *v = strchr(x->arg, ' ');
            int p, val;
            if (!v) goto out;
            *v++ = '\0';
            p = sess_vparam(x->arg);
            if (p < 0 || p >= eciNumVoiceParams || !clarus_number(v, &val)) goto out;
            NEED(eciSetVoiceParam(h, 0, (ECIVoiceParam)p, val), x->arg);
        } else if (strcmp(w, "copy-voice") == 0 && x->arg) {
            if (!eciCopyVoice(h, atoi(x->arg), 0)) { fputs("clarus-events: the engine refused the voice copy\n", stderr); goto out; }
        } else if (strcmp(w, "dict-entry") == 0 && x->arg) {
            char *key = strchr(x->arg, ' '), *eq;
            int vol;
            if (!key) goto out;
            *key++ = '\0';
            eq = strchr(key, '=');
            if (!eq) goto out;
            *eq++ = '\0';
            sess_unescape(key); sess_unescape(eq);
            vol = dict_volume(x->arg);
            if (vol < 0 || eciUpdateDict(h, dict, (ECIDictVolume)vol, key, eq) != 0) { fputs("clarus-events: eciUpdateDict is refused\n", stderr); goto out; }
            set_dict = 1;
        } else if (strcmp(w, "dict") == 0 && x->arg) {
            char *body = strchr(x->arg, ' '), name[] = "clarus-events-dict.XXXXXX";
            /* $TMPDIR, else %TEMP% (Windows has no /tmp), else /tmp. */
            const char *tmp = getenv("TMPDIR");
            if (tmp == NULL || *tmp == 0)
                tmp = getenv("TEMP");
            if (tmp != NULL && *tmp == 0)
                tmp = NULL;
            char *path2;
            int fd, vol, n, ok;
            if (!body) goto out;
            *body++ = '\0';
            n = sess_unescape(body);
            path2 = malloc(strlen(tmp ? tmp : "/tmp") + sizeof name + 2);
            if (!path2) goto out;
            sprintf(path2, "%s/%s", tmp ? tmp : "/tmp", name);
            fd = mkstemp(path2);
            if (fd < 0) { free(path2); goto out; }
            ok = write(fd, body, (size_t)n) == n;
            close(fd);
            vol = dict_volume(x->arg);
            ok = ok && vol >= 0 && eciLoadDict(h, dict, (ECIDictVolume)vol, path2) == 0;
            remove(path2);
            free(path2);
            if (!ok) { fputs("clarus-events: eciLoadDict is refused\n", stderr); goto out; }
            set_dict = 1;
        } else if (ended) {
            int hz;
            if (!eciSynthesize(h) && pending) { fputs("clarus-events: the engine refused to synthesise\n", stderr); goto out; }
            eciSynchronize(h);
            if (s->failed) { fputs("clarus-events: out of memory\n", stderr); goto out; }
            if (could_not_speak(h)) unspoken = 1;
            hz = clarus_rate_hz(eciGetParam(h, eciSampleRate));
            fprintf(s->lines, "%ld\tend\t%d\t%d\n", s->delivered, utt, hz);
            if (wavpath) {
                FILE *wf;
                int ok;
                wave_name(nm, sizeof nm, wavpath, utt);
                wf = fopen(nm, "wb");
                ok = wf != NULL && clarus_write_wav(wf, &s->wav, hz);
                if (wf != NULL) ok = (fclose(wf) == 0) && ok;
                if (!ok) { fprintf(stderr, "clarus-events: cannot write %s\n", nm); goto out; }
            }
            s->wav.n = 0;
            s->delivered = 0;
            pending = 0;
            utt++;
        } else if (strcmp(w, "stop") == 0 || strcmp(w, "reset") == 0) {
            if (pending) { fprintf(stderr, "clarus-events: \"%s\" stands where the instance is not idle\n", w); rc = 2; goto out; }
            if (w[0] == 's') eciStop(h);
            else {
                if (!eciReset(h)) { fputs("clarus-events: the engine refused the reset\n", stderr); goto out; }
                if (!eciSetOutputBuffer(h, bufsize, s->buf)) { fputs("clarus-events: the engine refused its output buffer\n", stderr); goto out; }
            }
        } else {
            fprintf(stderr, "clarus-events: \"%s\" is not an item of a session here\n", w);
            rc = 2;
            goto out;
        }
    }
    (void)stepping;
    if (!ended) {                       /* the last utterance is ended as if by `then` */
        int hz;
        if (set_dict && eciSetDict(h, dict) != 0) { fputs("clarus-events: eciSetDict is refused\n", stderr); goto out; }
        if (!eciSynthesize(h) && pending) { fputs("clarus-events: the engine refused to synthesise\n", stderr); goto out; }
        eciSynchronize(h);
        if (could_not_speak(h)) unspoken = 1;
        hz = clarus_rate_hz(eciGetParam(h, eciSampleRate));
        fprintf(s->lines, "%ld\tend\t%d\t%d\n", s->delivered, utt, hz);
        if (wavpath) {
            FILE *wf;
            wave_name(nm, sizeof nm, wavpath, utt);
            wf = fopen(nm, "wb");
            if (wf == NULL || !clarus_write_wav(wf, &s->wav, hz)) { fprintf(stderr, "clarus-events: cannot write %s\n", nm); goto out; }
            fclose(wf);
        }
    }
    rc = unspoken ? 1 : 0;
out:
    if (s->lines && s->lines != stdout) fclose(s->lines); else fflush(stdout);
    s->lines = NULL;
    if (h != NULL_ECI_HAND) eciDelete(h);
    for (size_t j = 0; j < nit; j++) { free(it[j].word); free(it[j].arg); }
    free(it);
    return rc;
}

/* One piece of the input, in order: text, or an index mark. */
typedef struct { int is_index; int number; char *text; size_t len; } piece;

static piece *g_pc;                         /* freed on every way out */
static int g_np;
static state *g_state;
static void cleanup(void)
{
    for (int i = 0; i < g_np; i++) free(g_pc[i].text);
    free(g_pc);
    if (g_state) { free(g_state->buf); free(g_state->wav.s); }
}

int main(int argc, char **argv)
{
    clarus_settings st;
    piece *pc = calloc((size_t)argc + 1, sizeof *pc);
    int np = 0, dashdash = 0, nowords_start = -1;
    const char *outpath = NULL, *wavpath = NULL, *session = NULL;
    int no_phonemes = 0, generate = 0, unspoken = 0;
    static state s;
    ECIHand h;
    int rc = 1;

    if (pc == NULL) return 1;
    clarus_want_status();                  /* eciProgStatus answers (claruscommon.h) */
    g_pc = pc;
    memset(&s, 0, sizeof s);
    g_state = &s;
    atexit(cleanup);
    clarus_settings_init(&st);
    g_np = argc + 1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int t;
        if (dashdash || a[0] != '-' || a[1] == '\0') {      /* bare words: one text where the first stood */
            if (nowords_start < 0) { nowords_start = np; pc[np].text = calloc(1, 1); pc[np++].len = 0; }
            piece *w = &pc[nowords_start];
            w->text = realloc(w->text, w->len + strlen(a) + 2);
            if (w->len) w->text[w->len++] = ' ';
            memcpy(w->text + w->len, a, strlen(a) + 1);
            w->len += strlen(a);
            continue;
        }
        if (strcmp(a, "--") == 0) { dashdash = 1; continue; }
        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) { usage(stdout); return 0; }
        if (strcmp(a, "-N") == 0) { no_phonemes = 1; continue; }
        if (strcmp(a, "-G") == 0) { generate = 1; continue; }
        if (strcmp(a, "--waveform") == 0) { s.waveform_lines = 1; continue; }
        if (strcmp(a, "--session") == 0 && i + 1 < argc) { session = argv[++i]; continue; }
        if (strcmp(a, "-L") == 0 && i + 1 < argc && strcmp(argv[i + 1], "list") == 0)
            return clarus_list_languages();
        if (strcmp(a, "-o") == 0 || strcmp(a, "-w") == 0 || strcmp(a, "-t") == 0 ||
            strcmp(a, "-i") == 0 || strcmp(a, "-f") == 0) {
            const char *arg;
            if (i + 1 >= argc) { fprintf(stderr, "clarus-events: option %s needs a value\n", a); return 2; }
            arg = argv[++i];
            switch (a[1]) {
            case 'o': outpath = arg; break;
            case 'w': wavpath = arg; break;
            case 't': pc[np].text = strdup(arg); pc[np].len = strlen(arg); np++; break;
            case 'i':
                if (!clarus_number(arg, &pc[np].number)) { fprintf(stderr, "clarus-events: -i wants a whole number\n"); return 2; }
                pc[np++].is_index = 1;
                break;
            case 'f':
                pc[np].text = clarus_slurp_file(arg, &pc[np].len);
                if (pc[np].text == NULL) { fprintf(stderr, "clarus-events: cannot read %s\n", arg); return 1; }
                np++;
                break;
            }
            continue;
        }
        t = clarus_take_option(&st, "clarus-events", argc, argv, &i);
        if (t < 0) return 2;
        if (t == 0) { fprintf(stderr, "clarus-events: unknown option %s (-h lists them)\n", a); return 2; }
    }
    if (session != NULL) {
        if (np != 0 || generate || nowords_start >= 0) {
            fputs("clarus-events: --session takes no text and no -G\n", stderr);
            return 2;
        }
        return play_session(session, outpath, wavpath, no_phonemes, s.waveform_lines, &s);
    }
    if (generate && (wavpath || s.waveform_lines || st.rate >= 0)) {
        fputs("clarus-events: -G makes no samples: -w, -R and --waveform do not go with it\n", stderr);
        return 2;
    }
    if (np == 0) {                                  /* no text given: standard input */
        pc[0].text = clarus_slurp(stdin, &pc[0].len);
        if (pc[0].text == NULL) { fputs("clarus-events: cannot read standard input\n", stderr); return 1; }
        np = 1;
    }
    s.lines = outpath ? fopen(outpath, "wb") : stdout;
    if (s.lines == NULL) { fprintf(stderr, "clarus-events: cannot write %s\n", outpath); return 1; }
    s.want_wav = wavpath != NULL;
    s.buf = malloc(8192 > 2048 * sizeof(short) ? 8192 : 2048 * sizeof(short));
    h = clarus_make(&st, "clarus-events");
    if (h == NULL_ECI_HAND || s.buf == NULL) return 1;
    s.h = h;
    if (!generate && !no_phonemes && eciSetParam(h, eciWantPhonemeIndices, 1) < 0) goto done;
    eciRegisterCallback(h, on_message, &s);
    if (generate) {
        if (eciSetParam(h, eciSynthMode, 1) < 0) goto done;
    } else if (!eciSetOutputBuffer(h, 2048, s.buf)) {
        fputs("clarus-events: the engine refused its output buffer\n", stderr);
        goto done;
    }
    if (st.rate >= 0 && eciSetParam(h, eciSampleRate, st.rate) < 0) {
        fprintf(stderr, "clarus-events: the engine refused the sample rate %d\n", st.rate);
        goto done;
    }
    for (int i = 0; i < np; i++) {
        int ok;
        if (pc[i].is_index) {
            ok = eciInsertIndex(h, pc[i].number);
        } else {
            char *b = clarus_recode_text(pc[i].text, pc[i].len, clarus_lang_in_force(h, &st));
            ok = b != NULL && eciAddText(h, b);
            free(b);
        }
        if (!ok) { fputs("clarus-events: the engine refused the input\n", stderr); goto done; }
    }
    if (generate) {
        if (!eciGeneratePhonemes(h, 8192, s.buf)) { fputs("clarus-events: the engine refused to report the phonemes\n", stderr); goto done; }
    } else {
        if (!eciSynthesize(h)) { fputs("clarus-events: the engine refused to synthesise\n", stderr); goto done; }
        eciSynchronize(h);
    }
    if (s.failed) { fputs("clarus-events: out of memory\n", stderr); goto done; }
    unspoken = !generate && could_not_speak(h);
    fprintf(s.lines, "%ld\tend\t1\t%d\n", s.delivered, clarus_rate_hz(eciGetParam(h, eciSampleRate)));
    if (wavpath) {
        FILE *f = fopen(wavpath, "wb");
        int ok = f != NULL && clarus_write_wav(f, &s.wav, clarus_rate_hz(eciGetParam(h, eciSampleRate)));
        if (f != NULL) ok = (fclose(f) == 0) && ok;
        if (!ok) { fprintf(stderr, "clarus-events: cannot write %s\n", wavpath); goto done; }
    }
    rc = unspoken ? 1 : 0;
done:
    if (s.lines != stdout) fclose(s.lines); else fflush(stdout);
    eciDelete(h);
    return rc;
}
