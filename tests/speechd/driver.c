/*
 * driver.c -- plays Speech Dispatcher's side of the output-module protocol against sd_clarus, with no
 * server and no sound device, and holds what the module says against what the clarus command says for
 * the same text and settings. Run by t_module.zig (and packaging/t_linux_module.zig) as
 *     driver MODULE CLARUS WORKDIR
 * The protocol is the one in Speech Dispatcher's published documentation ("Communication Protocol
 * for Output Modules"): commands on the module's standard input, replies and events on its standard
 * output, audio as 705 events whose data is HDLC-escaped (0x7D, then the byte with bit 5 inverted,
 * for a line feed or 0x7D). Nothing of Speech Dispatcher is used by this program. Own code, MIT.
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static const char *g_module, *g_clarus, *g_work;
static int g_fail;
static const char *g_name = "";

#define FAIL(...) do { g_fail++; fprintf(stderr, "FAIL %s: ", g_name); fprintf(stderr, __VA_ARGS__); \
                       fputc('\n', stderr); } while (0)
#define CHECK(c, ...) do { if (!(c)) { FAIL(__VA_ARGS__); return; } } while (0)

/* The test's clock, in milliseconds. CLARUS_TEST_TIME_SCALE=N (default 1) runs it N times slower, so
 * that every time limit of the test is N times as long, for a module much slower than a native one;
 * the times it reports are on this clock. */
static int64_t now_ms(void)
{
    static int64_t scale;
    struct timespec t;
    if (scale == 0) {
        const char *s = getenv("CLARUS_TEST_TIME_SCALE");
        scale = s != NULL && atoi(s) > 1 ? atoi(s) : 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &t);
    return ((int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000) / scale;
}

/* ---- samples ---------------------------------------------------------------------------------- */

typedef struct { short *s; size_t n, cap; } pcm;

static void pcm_add(pcm *p, const short *s, size_t n)
{
    if (p->n + n > p->cap) {
        p->cap = (p->n + n) * 2 + 4096;
        p->s = realloc(p->s, p->cap * sizeof *p->s);
        if (p->s == NULL) { perror("realloc"); exit(2); }
    }
    memcpy(p->s + p->n, s, n * sizeof *s);
    p->n += n;
}

static int pcm_equal(const pcm *a, const pcm *b) { return a->n == b->n && memcmp(a->s, b->s, a->n * sizeof *a->s) == 0; }

/* ---- the module as a child process ---------------------------------------------------------------- */

typedef struct {
    pid_t pid;
    int in, out;
    unsigned char *rb;                  /* bytes read and not yet taken as lines */
    size_t rn, rcap;
    pcm audio;                          /* every sample of every 705 event so far */
    int rate;                           /* the rate the last audio event said */
    int a_bits, a_chan, a_rate, a_num, a_big;
    char mark[256];
    int in_mark, in_audio;
    unsigned char *adata;               /* the data of the 705 event being read */
    size_t an;
} mod;

enum { EV_LINE, EV_BEGIN, EV_END, EV_STOP, EV_PAUSE, EV_MARK, EV_AUDIO, EV_TIMEOUT, EV_EOF };
typedef struct { int kind; char text[512]; size_t samples; } event;

static int mod_start(mod *m, const char *conf)
{
    int to[2], from[2];
    memset(m, 0, sizeof *m);
    if (pipe(to) != 0 || pipe(from) != 0)
        return 0;
    m->pid = fork();
    if (m->pid < 0)
        return 0;
    if (m->pid == 0) {
        dup2(to[0], 0);
        dup2(from[1], 1);
        close(to[0]); close(to[1]); close(from[0]); close(from[1]);
        execl(g_module, g_module, conf, (char *)NULL);
        _exit(127);
    }
    close(to[0]);
    close(from[1]);
    m->in = to[1];
    m->out = from[0];
    return 1;
}

static void mod_send(mod *m, const char *s)
{
    size_t n = strlen(s);
    while (n > 0) {
        ssize_t w = write(m->in, s, n);
        if (w < 0) { if (errno == EINTR) continue; return; }
        s += w;
        n -= (size_t)w;
    }
}

static int mod_fill(mod *m, int timeout_ms)
{
    struct pollfd p = { m->out, POLLIN, 0 };
    int r = poll(&p, 1, timeout_ms);
    ssize_t n;
    if (r <= 0)
        return r < 0 ? -1 : 0;
    if (m->rn == m->rcap) {
        m->rcap = m->rcap ? 2 * m->rcap : 65536;
        m->rb = realloc(m->rb, m->rcap);
        if (m->rb == NULL) { perror("realloc"); exit(2); }
    }
    n = read(m->out, m->rb + m->rn, m->rcap - m->rn);
    if (n <= 0)
        return -1;
    m->rn += (size_t)n;
    return 1;
}

/* The next event within timeout_ms, parsed from the lines the module wrote. */
static event mod_next(mod *m, int timeout_ms)
{
    int64_t end = now_ms() + timeout_ms;
    event ev;
    memset(&ev, 0, sizeof ev);
    for (;;) {
        unsigned char *nl = m->rn ? memchr(m->rb, '\n', m->rn) : NULL;
        if (nl != NULL) {
            size_t len = (size_t)(nl - m->rb);
            unsigned char *line = m->rb;
            if (len >= 10 && memcmp(line, "705-AUDIO", 9) == 0 && line[9] == 0) {
                short *s;
                size_t k = 0, nb = 0;
                unsigned char *dec = malloc(len);
                for (size_t i = 10; i < len; i++) {
                    unsigned char c = line[i];
                    if (c == 0x7D && i + 1 < len)
                        c = line[++i] ^ 0x20;
                    dec[nb++] = c;
                }
                s = malloc(nb + 2);
                memcpy(s, dec, nb);
                k = nb / 2;
                pcm_add(&m->audio, s, k);
                free(s);
                free(dec);
                m->a_num = (int)k;
                m->in_audio = 1;
            } else {
                char buf[512];
                size_t c = len < sizeof buf - 1 ? len : sizeof buf - 1;
                memcpy(buf, line, c);
                buf[c] = '\0';
                if (strncmp(buf, "705-bits=", 9) == 0) m->a_bits = atoi(buf + 9);
                else if (strncmp(buf, "705-num_channels=", 17) == 0) m->a_chan = atoi(buf + 17);
                else if (strncmp(buf, "705-sample_rate=", 16) == 0) m->a_rate = atoi(buf + 16);
                else if (strncmp(buf, "705-num_samples=", 16) == 0) { /* the count of the event; the data decides */ }
                else if (strncmp(buf, "705-big_endian=", 15) == 0) m->a_big = atoi(buf + 15);
                else if (strcmp(buf, "705 AUDIO") == 0) {
                    ev.kind = EV_AUDIO;
                    ev.samples = (size_t)m->a_num;
                    m->rate = m->a_rate;
                } else if (strncmp(buf, "700-", 4) == 0) {
                    snprintf(m->mark, sizeof m->mark, "%.255s", buf + 4);
                } else if (strcmp(buf, "700 INDEX MARK") == 0) {
                    ev.kind = EV_MARK;
                    snprintf(ev.text, sizeof ev.text, "%.511s", m->mark);
                } else if (strcmp(buf, "701 BEGIN") == 0) ev.kind = EV_BEGIN;
                else if (strcmp(buf, "702 END") == 0) ev.kind = EV_END;
                else if (strcmp(buf, "703 STOP") == 0) ev.kind = EV_STOP;
                else if (strcmp(buf, "704 PAUSE") == 0) ev.kind = EV_PAUSE;
                else {
                    ev.kind = EV_LINE;
                    snprintf(ev.text, sizeof ev.text, "%.511s", buf);
                }
            }
            memmove(m->rb, m->rb + len + 1, m->rn - len - 1);
            m->rn -= len + 1;
            if (ev.kind != 0 || ev.text[0] != '\0')
                return ev;
            if (m->in_audio == 0 && len == 0)
                continue;
            continue;
        }
        {
            int64_t left = end - now_ms();
            int r;
            if (left < 0)
                left = 0;
            r = mod_fill(m, (int)left);
            if (r < 0) { ev.kind = EV_EOF; return ev; }
            if (r == 0 && now_ms() >= end) { ev.kind = EV_TIMEOUT; return ev; }
        }
    }
}

/* Read events until one is a line; false if the time runs out. Other events are dropped. */
static int mod_line(mod *m, char *out, size_t cap, int timeout_ms)
{
    int64_t end = now_ms() + timeout_ms;
    for (;;) {
        event e = mod_next(m, (int)(end - now_ms() > 0 ? end - now_ms() : 0));
        if (e.kind == EV_LINE) { snprintf(out, cap, "%s", e.text); return 1; }
        if (e.kind == EV_TIMEOUT || e.kind == EV_EOF) return 0;
    }
}

static void mod_end(mod *m)
{
    int status;
    close(m->in);
    close(m->out);
    waitpid(m->pid, &status, 0);
    free(m->rb);
    free(m->audio.s);
}

/* ---- clarus ---------------------------------------------------------------------------------------- */

/* Run clarus with the arguments and read the wave it wrote. */
static int clarus_run(pcm *out, int nargs, const char *const *args)
{
    char wav[512];
    const char *argv[40];
    pid_t pid;
    int status, na = 0;
    FILE *f;
    unsigned char *d;
    long size;
    int n = snprintf(wav, sizeof wav, "%s/clarus-%ld.wav", g_work, (long)getpid());
    if (n < 0 || (size_t)n >= sizeof wav)
        return 0;
    argv[na++] = g_clarus;
    argv[na++] = "-o";
    argv[na++] = wav;
    for (int i = 0; i < nargs && na < 38; i++)
        argv[na++] = args[i];
    argv[na] = NULL;
    pid = fork();
    if (pid == 0) {
        execv(g_clarus, (char *const *)argv);
        _exit(127);
    }
    if (pid < 0 || waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return 0;
    f = fopen(wav, "rb");
    if (f == NULL)
        return 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = malloc((size_t)size);
    if (fread(d, 1, (size_t)size, f) != (size_t)size) { fclose(f); free(d); return 0; }
    fclose(f);
    if (size >= 44)
        pcm_add(out, (const short *)(const void *)(d + 44), (size_t)(size - 44) / 2);
    free(d);
    return 1;
}

/* Preset p's numbers of the engine (clarus -l): the eight parameters, in the order of the interface. */
static int preset_numbers(int p, int v[8])
{
    char cmd[512], line[512];
    FILE *f;
    int found = 0;
    snprintf(cmd, sizeof cmd, "%s -l", g_clarus);
    f = popen(cmd, "r");
    if (f == NULL)
        return 0;
    while (fgets(line, sizeof line, f) != NULL) {       /* number, id, name, then the eight */
        int n;
        int got = sscanf(line, "%d\t%*[^\t]\t%*[^\t]\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d", &n, &v[0], &v[1], &v[2], &v[3],
                         &v[4], &v[5], &v[6], &v[7]);
        if (got == 9 && n == p) { found = 1; break; }
    }
    pclose(f);
    return found;
}

/* ---- a session -------------------------------------------------------------------------------------- */

static const char *const defaults =
    "SET\nrate=0\npitch=0\npitch_range=0\nvolume=100\nlanguage=en-US\nvoice=male1\nsynthesis_voice=NULL\n"
    "punctuation_mode=none\nspelling_mode=off\ncap_let_recogn=none\n.\n";

static int expect_prefix(mod *m, const char *prefix, int timeout_ms)
{
    char line[512];
    if (!mod_line(m, line, sizeof line, timeout_ms)) {
        FAIL("no line (wanted \"%s\")", prefix);
        return 0;
    }
    if (strncmp(line, prefix, strlen(prefix)) != 0) {
        FAIL("got \"%s\", wanted \"%s\"", line, prefix);
        return 0;
    }
    return 1;
}

enum { MODULE_LOAD_MS = 20000 };

static int open_session(mod *m, const char *conf)
{
    if (!mod_start(m, conf)) { FAIL("cannot start %s", g_module); return 0; }
    mod_send(m, "INIT\n");
    if (!expect_prefix(m, "299-", MODULE_LOAD_MS) || !expect_prefix(m, "299 OK LOADED SUCCESSFULLY", 2000))
        return 0;
    mod_send(m, "AUDIO\naudio_output_method=server\n.\n");
    if (!expect_prefix(m, "207 ", 2000) || !expect_prefix(m, "203 OK AUDIO INITIALIZED", 2000))
        return 0;
    mod_send(m, defaults);
    if (!expect_prefix(m, "203 OK RECEIVING SETTINGS", 2000) || !expect_prefix(m, "203 OK SETTINGS RECEIVED", 2000))
        return 0;
    return 1;
}

/* SPEAK (or CHAR, KEY) and the message; true if the server's two replies came. */
static int send_message(mod *m, const char *cmd, const char *text)
{
    /* Send the command and its data together, including the terminating line. */
    size_t size = strlen(cmd) + strlen(text) + sizeof "\n\n.\n";
    char *message = malloc(size);
    if (message == NULL) { perror("malloc"); exit(2); }
    snprintf(message, size, "%s\n%s\n.\n", cmd, text);
    mod_send(m, message);
    free(message);
    return expect_prefix(m, "202 ", 2000) && expect_prefix(m, "200 OK SPEAKING", 5000);
}

typedef struct {
    int began, ended, stopped, paused;
    int nmarks;
    char marks[16][64];
    size_t at_mark[16];                 /* samples received before each mark */
    size_t total;
    int order_ok;                       /* BEGIN first, one terminal event last */
} outcome;

/* Collect events to the terminal one (END, STOP or PAUSE). */
static outcome run_message(mod *m, int timeout_ms)
{
    outcome o;
    int64_t end = now_ms() + timeout_ms;
    memset(&o, 0, sizeof o);
    o.order_ok = 1;
    for (;;) {
        event e = mod_next(m, (int)(end - now_ms() > 0 ? end - now_ms() : 0));
        if (e.kind == EV_TIMEOUT || e.kind == EV_EOF) { o.order_ok = 0; break; }
        if (e.kind == EV_BEGIN) { if (o.began || o.nmarks || m->audio.n) o.order_ok = 0; o.began = 1; }
        else if (e.kind == EV_MARK && o.nmarks < 16) {
            snprintf(o.marks[o.nmarks], sizeof o.marks[0], "%.63s", e.text);
            o.at_mark[o.nmarks++] = m->audio.n;
        } else if (e.kind == EV_END) { o.ended = 1; break; }
        else if (e.kind == EV_STOP) { o.stopped = 1; break; }
        else if (e.kind == EV_PAUSE) { o.paused = 1; break; }
        if (!o.began && e.kind != EV_LINE) o.order_ok = 0;
    }
    o.total = m->audio.n;
    return o;
}

/* Compare what the module sent (all of m->audio) with clarus's wave for the arguments. */
static void same_as_clarus(mod *m, int nargs, const char *const *args, const char *what)
{
    pcm ref = { 0 };
    if (!clarus_run(&ref, nargs, args)) { FAIL("%s: clarus failed", what); free(ref.s); return; }
    if (ref.n == 0) { FAIL("%s: clarus spoke nothing", what); free(ref.s); return; }
    if (!pcm_equal(&m->audio, &ref))
        FAIL("%s: the module sent %zu samples, clarus makes %zu, and they are not the same", what, m->audio.n, ref.n);
    free(ref.s);
}

static void quit_session(mod *m)
{
    char line[256];
    mod_send(m, "QUIT\n");
    if (!mod_line(m, line, sizeof line, 3000) || strncmp(line, "210 OK QUIT", 11) != 0)
        FAIL("QUIT was answered \"%s\"", line);
    mod_end(m);
}


/* One message in a session of its own, with the server's settings first (a SET block, or NULL), held against
   clarus's wave for the arguments: the engine's second utterance is not its first, so a comparison with clarus is
   always made on a first one. */
static outcome speak_once(const char *settings, const char *cmd, const char *text, int nargs, const char *const *args,
                          const char *what)
{
    mod m;
    outcome o;
    memset(&o, 0, sizeof o);
    if (!open_session(&m, "/nonexistent/clarus.conf")) { mod_end(&m); return o; }
    if (settings != NULL) {
        mod_send(&m, settings);
        if (!expect_prefix(&m, "203 ", 2000) || !expect_prefix(&m, "203 ", 2000)) { mod_end(&m); return o; }
    }
    if (!send_message(&m, cmd, text)) { mod_end(&m); return o; }
    o = run_message(&m, 20000);
    if (!o.ended) FAIL("%s: no END (began %d stopped %d)", what, o.began, o.stopped);
    else same_as_clarus(&m, nargs, args, what);
    quit_session(&m);
    return o;
}

/* ---- scenarios ----------------------------------------------------------------------------------------- */

static void t_handshake_and_named_voice(void)
{
    mod m;
    outcome o;
    const char *args[] = { "-A", "-v", "7", "Good morning to you." };
    char line[512];
    int voices = 0, ok = 0;
    int wait_ms = 3000;
#if defined(CLARUS_SANITIZE_THREAD)
    /* LIST VOICES opens and checks every remaining language pack before the first
       reply. Under TSan give that initial load the same budget as INIT. */
    wait_ms = MODULE_LOAD_MS;
#endif
    g_name = "handshake";
    if (!open_session(&m, "/nonexistent/clarus.conf")) { mod_end(&m); return; }   /* the file is optional */
    mod_send(&m, "LIST VOICES\n");
    while (mod_line(&m, line, sizeof line, wait_ms)) {
        wait_ms = 3000;
        if (strncmp(line, "200-", 4) == 0) {
            int tabs = 0;
            for (char *c = line; *c; c++) tabs += *c == '\t';
            if (tabs != 2) FAIL("a voice line without three fields: \"%s\"", line);
            voices++;
        } else if (strcmp(line, "200 OK VOICE LIST SENT") == 0) { ok = 1; break; }
        else { FAIL("in the voice list: \"%s\"", line); break; }
    }
    if (!ok || voices < 8) FAIL("the voice list holds %d voices (ok %d)", voices, ok);

    /* Select a voice from the list in the same session. Listing opened the packs
       but left the first utterance for the sample comparison with clarus. */
    g_name = "named voice";
    mod_send(&m, "SET\nsynthesis_voice=en-us-elderly-female-1\n.\n");
    if (!expect_prefix(&m, "203 ", 2000) || !expect_prefix(&m, "203 ", 2000)) { mod_end(&m); return; }
    if (!send_message(&m, "SPEAK", "<speak>Good morning to you.</speak>")) { mod_end(&m); return; }
    o = run_message(&m, 20000);
    CHECK(o.ended, "no END");
    same_as_clarus(&m, 4, args, "the voice en-us-elderly-female-1 is preset 7");
    quit_session(&m);
}

static void t_marks(void)
{
    mod m;
    outcome o;
    const char *args[] = { "-A", "Hello world, this is a test. Again." };
    g_name = "marks";
    if (!open_session(&m, "/nonexistent/clarus.conf")) { mod_end(&m); return; }
    if (!send_message(&m, "SPEAK", "<speak>Hello <mark name=\"m1\"/>world, this is a test. <mark name=\"m2\"/>Again.</speak>")) {
        mod_end(&m);
        return;
    }
    o = run_message(&m, 20000);
    CHECK(o.began && o.ended && o.order_ok, "BEGIN %d END %d order %d", o.began, o.ended, o.order_ok);
    CHECK(o.nmarks == 2 && strcmp(o.marks[0], "m1") == 0 && strcmp(o.marks[1], "m2") == 0, "marks: %d", o.nmarks);
    CHECK(o.at_mark[0] > 0 && o.at_mark[0] < o.at_mark[1] && o.at_mark[1] < o.total,
          "marks at %zu and %zu of %zu samples", o.at_mark[0], o.at_mark[1], o.total);
    CHECK(m.rate == 11025, "rate %d", m.rate);
    same_as_clarus(&m, 2, args, "text with marks");
    quit_session(&m);
    {   /* the entities of the markup are text */
        const char *a2[] = { "-A", "Fish & chips <3 \"x\"." };
        speak_once(NULL, "SPEAK", "<speak>Fish &amp; chips &lt;3 &quot;x&quot;.</speak>", 2, a2, "entities");
    }
}

static void t_stop(void)
{
    mod m;
    outcome o;
    event e;
    int64_t t0;
    size_t full = 0, at_stop;
    const char *text =
        "This is the first of several sentences. Here is the second one, a little longer than the first. "
        "And a third, so that there is plenty to stop in the middle of. A fourth. A fifth sentence ends it.";
    char msg[1024];
    pcm ref = { 0 };
    const char *args[] = { "-A", text };
    g_name = "stop";
    if (!clarus_run(&ref, 2, args)) { FAIL("clarus failed"); return; }
    full = ref.n;
    free(ref.s);
    if (!open_session(&m, "/nonexistent/clarus.conf")) { mod_end(&m); return; }
    snprintf(msg, sizeof msg, "<speak>%s</speak>", text);
    if (!send_message(&m, "SPEAK", msg)) { mod_end(&m); return; }
    do e = mod_next(&m, 20000); while (e.kind != EV_AUDIO && e.kind != EV_TIMEOUT && e.kind != EV_EOF);
    CHECK(e.kind == EV_AUDIO, "no audio before the stop");
    t0 = now_ms();
    mod_send(&m, "STOP\n");
    do e = mod_next(&m, 3000); while (e.kind == EV_AUDIO || e.kind == EV_MARK);
    CHECK(e.kind == EV_STOP, "after STOP came event %d, not 703", e.kind);
    CHECK(now_ms() - t0 < 500, "STOP took %lld ms", (long long)(now_ms() - t0));
    at_stop = m.audio.n;
    e = mod_next(&m, 400);
    CHECK(e.kind == EV_TIMEOUT, "an event (%d) after the stop event", e.kind);
    CHECK(at_stop < full / 2, "%zu samples of %zu were sent before the stop took hold", at_stop, full);
    /* the module is ready for the next message, which is whole */
    free(m.audio.s);
    m.audio.s = NULL; m.audio.n = m.audio.cap = 0;
    CHECK(send_message(&m, "SPEAK", "<speak>Hello there.</speak>"), "no reply to a message after a stop");
    o = run_message(&m, 20000);
    CHECK(o.began && o.ended && o.total > 5000, "the message after a stop: began %d ended %d samples %zu", o.began, o.ended, o.total);
    /* STOP with nothing to stop is not an error and says nothing */
    mod_send(&m, "STOP\n");
    e = mod_next(&m, 300);
    CHECK(e.kind == EV_TIMEOUT, "an event (%d) for a STOP while idle", e.kind);
    quit_session(&m);
}

static void t_pause(void)
{
    mod m;
    outcome o;
    event e;
    g_name = "pause";
    if (!open_session(&m, "/nonexistent/clarus.conf")) { mod_end(&m); return; }
    if (!send_message(&m, "SPEAK",
                      "<speak><mark name=\"__spd_id_1\"/>The first sentence is here. <mark name=\"__spd_id_2\"/>The second sentence is here. "
                      "<mark name=\"__spd_id_3\"/>The third sentence is here. <mark name=\"__spd_id_4\"/>The fourth sentence is here. "
                      "<mark name=\"__spd_id_5\"/>The fifth sentence is here.</speak>")) {
        mod_end(&m);
        return;
    }
    do e = mod_next(&m, 20000); while (e.kind != EV_AUDIO && e.kind != EV_TIMEOUT && e.kind != EV_EOF);
    CHECK(e.kind == EV_AUDIO, "no audio before the pause");
    mod_send(&m, "PAUSE\n");
    o = run_message(&m, 20000);
    CHECK(o.paused, "no 704 PAUSE (END %d STOP %d)", o.ended, o.stopped);
    CHECK(o.nmarks >= 1, "no mark of the server's own was reported");
    e = mod_next(&m, 400);
    CHECK(e.kind == EV_TIMEOUT, "an event (%d) after the pause event", e.kind);
    quit_session(&m);
}

/* The numbers clarus is given for the server's settings (docs/speech-dispatcher.md has the maps). */
static int about(int base, int top, int v) { return v >= 0 ? base + (top - base) * v / 100 : base + base * v / 100; }

static void t_voice_rate(void)
{
    mod m;
    outcome o;
    int pv[8], sp, pb, fl, vol;
    char a_p[16], a_P[16], a_s[16], a_V[16];
    const char *args[] = { "-A", "-v", "2", "-p", a_p, "-P", a_P, "-s", a_s, "-V", a_V, "Hello world, how are you today." };
    g_name = "voice and rate";
    if (!preset_numbers(2, pv)) { FAIL("cannot read preset 2 from clarus -l"); return; }
    pb = about(pv[2], 100, -20);
    fl = about(pv[3], 100, 30);
    sp = about(pv[6], 200, 50);
    vol = pv[7] * (60 + 100) / 200;
    snprintf(a_p, sizeof a_p, "%d", pb); snprintf(a_P, sizeof a_P, "%d", fl);
    snprintf(a_s, sizeof a_s, "%d", sp); snprintf(a_V, sizeof a_V, "%d", vol);
    if (!open_session(&m, "/nonexistent/clarus.conf")) { mod_end(&m); return; }
    mod_send(&m, "SET\nrate=50\npitch=-20\npitch_range=30\nvolume=60\nvoice=female1\n.\n");
    if (!expect_prefix(&m, "203 ", 2000) || !expect_prefix(&m, "203 ", 2000)) { mod_end(&m); return; }
    if (!send_message(&m, "SPEAK", "<speak>Hello world, how are you today.</speak>")) { mod_end(&m); return; }
    o = run_message(&m, 20000);
    CHECK(o.ended, "no END");
    same_as_clarus(&m, 12, args, "female1, rate 50, pitch -20, range 30, volume 60");
    quit_session(&m);
}

static void t_language(void)
{
    mod m;
    outcome o;
    char line[256];
    const char *args[] = { "-A", "Good evening." };
    g_name = "unknown language";
    if (!open_session(&m, "/nonexistent/clarus.conf")) { mod_end(&m); return; }
    mod_send(&m, "SET\nlanguage=xx\n.\n");
    if (!expect_prefix(&m, "203 ", 2000) || !expect_prefix(&m, "203 ", 2000)) { mod_end(&m); return; }
    mod_send(&m, "SPEAK\nGood evening.\n.\n");
    if (!expect_prefix(&m, "202 ", 2000)) { mod_end(&m); return; }
    CHECK(mod_line(&m, line, sizeof line, 5000) && strncmp(line, "301 ", 4) == 0, "an unknown language was answered \"%s\", not 301", line);
    CHECK(m.audio.n == 0, "audio for an unknown language");
    /* the module goes on: a language the build has, in another spelling of it, then speaks */
    mod_send(&m, "SET\nlanguage=en_US.UTF-8\n.\n");
    if (!expect_prefix(&m, "203 ", 2000) || !expect_prefix(&m, "203 ", 2000)) { mod_end(&m); return; }
    if (!send_message(&m, "SPEAK", "Good evening.")) { mod_end(&m); return; }     /* plain text, not SSML */
    o = run_message(&m, 20000);
    CHECK(o.ended, "no END after the language was set right");
    same_as_clarus(&m, 2, args, "plain text after an unknown language");
    mod_send(&m, "SET\nlanguage=en\n.\n");
    if (!expect_prefix(&m, "203 ", 2000) || !expect_prefix(&m, "203 ", 2000)) { mod_end(&m); return; }
    quit_session(&m);
}

static void t_char_key(void)
{
    mod m;
    outcome o;
    pcm first = { 0 };
    const char *args[] = { "-A", " `ts1 a `ts0 " };
    const char *digit_args[] = { "-A", " `ts1 5 `ts0 " };
    g_name = "character and key";
    if (!open_session(&m, "/nonexistent/clarus.conf")) { mod_end(&m); return; }
    if (!send_message(&m, "CHAR", "a")) { mod_end(&m); return; }
    o = run_message(&m, 20000);
    CHECK(o.began && o.ended && o.total > 1000, "CHAR a: began %d ended %d samples %zu", o.began, o.ended, o.total);
    same_as_clarus(&m, 2, args, "a character is spelled as a letter");
    first = m.audio;
    m.audio.s = NULL; m.audio.n = m.audio.cap = 0;
    if (!send_message(&m, "KEY", "control_a")) { free(first.s); mod_end(&m); return; }
    o = run_message(&m, 20000);
    CHECK(o.began && o.ended && o.total > first.n, "KEY control_a: began %d ended %d samples %zu (a letter %zu)", o.began, o.ended, o.total, first.n);
    free(first.s);
    if (!send_message(&m, "CHAR", "space")) { mod_end(&m); return; }
    o = run_message(&m, 20000);
    CHECK(o.ended && o.total > first.n / 2, "CHAR space said nothing");
    quit_session(&m);
    speak_once(NULL, "CHAR", "5", 2, digit_args, "a digit character is spoken in spell mode");
}

static void t_modes(void)
{
    const char *spelled[] = { "-A", "`ts1 cat" };
    const char *named[] = { "-A", "a  `ts2 , `ts0  b" };
    const char *pa[] = { "-A", "a, b" };
    pcm plain = { 0 };
    g_name = "spelling and punctuation";
    speak_once("SET\nspelling_mode=on\n.\n", "SPEAK", "<speak>cat</speak>", 2, spelled,
               "spelling mode is the engine's text mode 1");
    speak_once("SET\npunctuation_mode=all\n.\n", "SPEAK", "<speak>a, b</speak>", 2, named,
               "punctuation mode all names the comma");
    if (!clarus_run(&plain, 2, pa)) { FAIL("clarus failed"); return; }
    {
        pcm named_pcm = { 0 };
        if (clarus_run(&named_pcm, 2, named) && named_pcm.n <= plain.n + 2000)
            FAIL("naming the comma added no speech: %zu samples against %zu", named_pcm.n, plain.n);
        free(named_pcm.s);
    }
    free(plain.s);
}

static void t_config(void)
{
    mod m;
    outcome o;
    char conf[600];
    FILE *f;
    const char *args[] = { "-A", "-R", "22050", "Hello world." };
    g_name = "configuration file";
    snprintf(conf, sizeof conf, "%s/clarus.conf", g_work);
    f = fopen(conf, "w");
    if (f == NULL) { FAIL("cannot write %s", conf); return; }
    fputs("# the whole of the configuration is optional\nSampleRate 2\n", f);
    fclose(f);
    if (!open_session(&m, conf)) { mod_end(&m); return; }
    if (!send_message(&m, "SPEAK", "<speak>Hello world.</speak>")) { mod_end(&m); return; }
    o = run_message(&m, 20000);
    CHECK(o.ended, "no END");
    CHECK(m.rate == 22050, "the sample rate is %d", m.rate);
    same_as_clarus(&m, 4, args, "SampleRate 2 (22050 Hz)");
    quit_session(&m);
}

static void t_unicode_and_keys(void)
{
    static const struct { const char *label, *ch, *clarus_arg; } syms[] = {
        { "CHAR em-dash", "\xE2\x80\x94", " `ts2 \x97 `ts0 " },
        { "CHAR en-dash", "\xE2\x80\x93", " `ts2 \x96 `ts0 " },
        { "CHAR ellipsis", "\xE2\x80\xA6", " `ts2 \x85 `ts0 " },
        { "CHAR lquote", "\xE2\x80\x9C", " `ts2 \x93 `ts0 " },
        { "CHAR bullet", "\xE2\x80\xA2", " `ts2 \x95 `ts0 " },
        { "CHAR euro", "\xE2\x82\xAC", " `ts2 \x80 `ts0 " },
        { "CHAR pound", "\xC2\xA3", " `ts2 \xA3 `ts0 " },
        { "CHAR degree", "\xC2\xB0", " `ts2 \xB0 `ts0 " },
        { "CHAR plus-minus", "\xC2\xB1", " `ts2 \xB1 `ts0 " },
        { "CHAR multiply", "\xC3\x97", " `ts2 \xD7 `ts0 " },
        { "CHAR divide", "\xC3\xB7", " `ts2 \xF7 `ts0 " },
        { "CHAR copyright", "\xC2\xA9", " `ts2 \xA9 `ts0 " },
        { "CHAR arrow", "\xE2\x86\x92", "right arrow " },
        { "CHAR minus", "\xE2\x88\x92", " `ts2 - `ts0 " },
        { "CHAR mu", "\xCE\xBC", " `ts2 \xB5 `ts0 " },
    };
    g_name = "unicode and keys";
    for (size_t i = 0; i < sizeof syms / sizeof syms[0]; i++) {
        const char *args[] = { "-A", syms[i].clarus_arg };
        outcome o = speak_once(NULL, "CHAR", syms[i].ch, 2, args, syms[i].label);
        CHECK(o.ended && o.total > 0, "%s produced no audio", syms[i].label);
    }
    {
        const char *a_sp[] = { "-A", "space" };
        const char *a_sh[] = { "-A", " shift  `ts2 _ `ts0 " };
        const char *a_ca[] = { "-A", "capital  `ts1 A `ts0 " };
        const char *a_eu[] = { "-A", " `ts2 \x80 `ts0 " };
        speak_once(NULL, "KEY", " ", 2, a_sp, "KEY literal space");
        speak_once(NULL, "KEY", "shift_", 2, a_sh, "KEY shift_");
        speak_once("SET\ncap_let_recogn=spell\n.\n", "KEY", "A", 2, a_ca, "KEY A with cap_let_recogn=spell");
        speak_once(NULL, "KEY", "\xE2\x82\xAC", 2, a_eu, "KEY euro");
    }
    {
        const char *a_em[] = { "-A", "a `ts2 \x97 `ts0 b" };
        const char *a_ap[] = { "-A", "caf\xE9's" };
        const char *a_un[] = { "-A", "--", "-5 and 5 \xB5m and x right arrow y" };
        const char *a_ss[] = { "-A", "<speaker>hi</speaker>" };
        speak_once("SET\npunctuation_mode=all\n.\n", "SPEAK", "<speak>a\xE2\x80\x94" "b</speak>", 2, a_em,
                   "em-dash in punctuation_mode=all");
        speak_once("SET\npunctuation_mode=all\n.\n", "SPEAK", "<speak>caf\xC3\xA9's</speak>", 2, a_ap,
                   "multibyte UTF-8 apostrophe in punctuation_mode=all");
        speak_once(NULL, "SPEAK", "<speak>\xE2\x88\x92" "5 and 5 \xCE\xBCm and x \xE2\x86\x92 y</speak>", 3, a_un,
                   "Unicode math, mu, arrow normalization");
        speak_once(NULL, "SPEAK", "<speaker>hi</speaker>", 2, a_ss,
                   "strict <speak SSML check ignores <speaker>");
    }
}

static void t_speedmax_floor(void)
{
    mod m;
    outcome o0, o1;
    char conf[600];
    FILE *f;
    g_name = "SpeedMax floor";
    snprintf(conf, sizeof conf, "%s/speedmax.conf", g_work);
    f = fopen(conf, "w");
    if (f == NULL) { FAIL("cannot write %s", conf); return; }
    fputs("SpeedMax 50\n", f);
    fclose(f);
    if (!open_session(&m, conf)) { mod_end(&m); return; }
    mod_send(&m, "SET\nvoice=male3\nrate=0\n.\n");
    if (!expect_prefix(&m, "203 ", 2000) || !expect_prefix(&m, "203 ", 2000)) { mod_end(&m); return; }
    if (!send_message(&m, "SPEAK", "<speak>Hello world.</speak>")) { mod_end(&m); return; }
    o0 = run_message(&m, 20000);
    m.audio.n = 0;
    mod_send(&m, "SET\nvoice=male3\nrate=100\n.\n");
    if (!expect_prefix(&m, "203 ", 2000) || !expect_prefix(&m, "203 ", 2000)) { mod_end(&m); return; }
    if (!send_message(&m, "SPEAK", "<speak>Hello world.</speak>")) { mod_end(&m); return; }
    o1 = run_message(&m, 20000);
    CHECK(o0.ended && o1.ended && o0.total > 0 && o1.total <= o0.total + 500,
          "SpeedMax 50 inverted male3 speed: rate=0 %zu samples, rate=100 %zu samples", o0.total, o1.total);
    quit_session(&m);
}

static void t_clarity_config(void)
{
    mod m;
    outcome o;
    char conf[600];
    FILE *f;
    const char *args[] = { "-A", "-C", "1", "It is important to look at him." };
    g_name = "Clarity config";
    snprintf(conf, sizeof conf, "%s/clarity.conf", g_work);
    f = fopen(conf, "w");
    if (f == NULL) { FAIL("cannot write %s", conf); return; }
    fputs("Clarity 1\n", f);
    fclose(f);
    if (!open_session(&m, conf)) { mod_end(&m); return; }
    if (!send_message(&m, "SPEAK", "<speak>It is important to look at him.</speak>")) { mod_end(&m); return; }
    o = run_message(&m, 20000);
    if (!o.ended) FAIL("Clarity 1: no END (began %d stopped %d)", o.began, o.stopped);
    else same_as_clarus(&m, 4, args, "Clarity 1 config");
    quit_session(&m);
}

int main(int argc, char **argv)
{
    pid_t keys;
    int status;

    if (argc != 4) { fprintf(stderr, "usage: driver MODULE CLARUS WORKDIR\n"); return 2; }
    g_module = argv[1];
    g_clarus = argv[2];
    g_work = argv[3];
    signal(SIGPIPE, SIG_IGN);
    /* Each comparison starts a new module and CLI so both speak their first
       utterance. Under TSan loading the packs each time dominates the test.
       Run the independent Unicode cases alongside the rest, with their own WAV. */
    keys = fork();
    if (keys < 0) { perror("fork"); return 2; }
    if (keys == 0) {
        t_unicode_and_keys();
        return g_fail != 0;
    }
    t_handshake_and_named_voice();
    t_marks();
    t_stop();
    t_pause();
    t_voice_rate();
    t_language();
    t_char_key();
    t_modes();
    t_config();
    t_speedmax_floor();
    t_clarity_config();
    if (waitpid(keys, &status, 0) != keys || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        g_name = "unicode and keys";
        FAIL("the Unicode and key checks failed");
    }
    if (g_fail) { fprintf(stderr, "%d checks failed\n", g_fail); return 1; }
    printf("the Speech Dispatcher module speaks as clarus does, and stops, pauses and reports marks\n");
    return 0;
}
