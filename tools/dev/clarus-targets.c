/*
 * clarus-targets -- stage F forced runner: feeds segment plans into the engine and prints
 * either the local feature vectors computed by stage F or the evaluated target points.
 *
 *     clarus-targets features [-L TAG]            < SESSIONS > OUT
 *     clarus-targets eval [-L TAG] [--pack FILE]  < SESSIONS > OUT
 *
 * SESSIONS is a stream of L3/L4 segment files delimited by "@@ NUMBER BYTES [RATE]", where
 * NUMBER identifies the session and optional RATE (8000 or 11025 Hz) sets the synthesiser rate
 * for every voice in that session (read by v_rate8k and v_nf). In eval mode, points are adjusted
 * via clarus_targets_segment (applying clarus_voice_adjust to the default voice); only sessions using the
 * language's fresh preset 1 voice at that rate are spoken. Each session runs a fresh engine with
 * clarus_force.plan (stages B to D forced), zero F0, fixed setup, and a stage F hook invoked at the
 * exact free-run schedule point with the stretch state available at runtime (engine/trace.h,
 * model/feat.h).
 *
 *   features  per segment: local feature vector (model/feat_schema.h, set "local") and anchors
 *             (clarus_feat_anchors) as passed to clarus_targets_features
 *   eval      per segment: points returned by clarus_targets_default (in the default voice where
 *             targets are represented). --pack loads pack data from FILE via clarus_core_cfg.pack_override
 *
 * OUT begins with a text header ending in "@@data", followed by little-endian int32 records:
 *   features  [session, seg, vector..., anchors...]             (2 + features + anchors values)
 *   eval      [session, seg, track, t, v, entry]
 *   either    [session, -1, error, 0, ...] when a session could not be spoken
 *   eval      [session, seg, -1, error, 0, 0] when the stage refused a segment
 * `seg` is the 0-based segment index across the session. The header describes features (name,
 * kind, domain, tier), anchors, sounds, and phonemes by ID so readers do not depend on the engine.
 */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/arena.h"
#include "engine/engine.h"
#include "engine/trace.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "levels/levels.h"
#include "model/feat.h"
#include "model/feat_schema.h"
#include "model/targets.h"
#include "model/voice.h"
#include "model/vstate.h"
#include "seam/frame.h"
#include "utt/utt.h"

#ifdef _WIN32
#  include <fcntl.h>
#  include <io.h>
#endif

/* Byte for byte on a standard stream, as in a file opened "rb" or "wb" (Windows' are text). */
static void binary_stream(FILE *f)
{
#ifdef _WIN32
    _setmode(_fileno(f), _O_BINARY);
#else
    (void)f;
#endif
}


static const char *prog = "clarus-targets";

static void die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%s: ", prog);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

enum { MODE_FEATURES, MODE_EVAL };

typedef struct run {
    int            mode;
    int32_t        session;
    clarus_langdata   L;
    int            nfeat;
    clarus_stretch  **plans;
    size_t         nplan, next_plan, cap_plan;
    int            err;                 /* the first error a hook met                         */
    int32_t       *vec;                 /* the last vector the watch was handed               */
    int32_t        anchors[CLARUS_AN_N];
    bool           have_vec, have_anchors;
    int32_t        rate_hz;             /* the session's rate, 0 where the line gives none    */
} run;

static run R;

static void put32(int32_t v)
{
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    fwrite(b, 1, 4, stdout);
}

static void watch_vector(void *ctx, const clarus_stretch *s, int set, uint32_t item, const int32_t *vec, int n)
{
    (void)ctx; (void)s; (void)item;
    if (set == CLARUS_FEAT_ANCHORS && n == CLARUS_AN_N) {
        memcpy(R.anchors, vec, sizeof R.anchors);
        R.have_anchors = true;
    } else if (set == CLARUS_FS_LOCAL && n == R.nfeat) {
        memcpy(R.vec, vec, (size_t)n * sizeof *vec);
        R.have_vec = true;
    }
}

/* ---- the forces ------------------------------------------------------------------------------- */

static int f_plan(void *ctx, uint32_t utt, clarus_arena *a, clarus_stretch **out)
{
    (void)ctx; (void)a;
    if (R.next_plan < R.nplan && R.plans[R.next_plan]->utt == utt) {
        *out = R.plans[R.next_plan++];
        return 1;
    }
    return 0;
}

static int f_f0(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_point *out, int cap, int *n)
{
    (void)ctx; (void)s; (void)seg; (void)out; (void)cap;
    *n = 0;
    return 1;
}

static int f_targets(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_point *out, int cap, int *n)
{
    (void)ctx;
    *n = 0;
    if (seg >= s->nseg)
        return 1;
    int32_t g = (int32_t)(s->first_seg + seg);
    if (R.mode == MODE_FEATURES) {
        clarus_feat_watch w = { NULL, watch_vector };
        R.have_vec = R.have_anchors = false;
        int rc = clarus_targets_features(&R.L, s, seg, &w);
        if (rc < 0 || !R.have_vec || !R.have_anchors) {
            if (R.err == 0)
                R.err = rc < 0 ? rc : CLARUS_E_INTERNAL;
            return 1;
        }
        put32(R.session);
        put32(g);
        for (int i = 0; i < R.nfeat; i++)
            put32(R.vec[i]);
        for (int i = 0; i < CLARUS_AN_N; i++)
            put32(R.anchors[i]);
        return 1;
    }
    int k = clarus_targets_default(&R.L, s, seg, out, cap, NULL);
    if (k >= 0 && R.rate_hz != 0)
        k = clarus_voice_adjust(&R.L, &s->voice[s->seg[seg].voice], out, k, cap);
    if (k < 0) {
        /* The stage refused this segment (a shape that reads an anchor not yet settled, say):
           recorded against the segment, and the session goes on with no points for it. */
        put32(R.session); put32(g); put32(-1); put32(k); put32(0); put32(0);
        return 1;
    }
    for (int i = 0; i < k; i++) {
        put32(R.session); put32(g); put32(out[i].track); put32(out[i].t); put32(out[i].v);
        put32((int32_t)out[i].rule);
    }
    *n = k;
    return 1;
}

static int f_setup(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_setup *out)
{
    (void)ctx; (void)s; (void)seg;
    /* Stage F does not depend on the set-up; any set-up in the synthesiser's domain will do. */
    memset(out, 0, sizeof *out);
    out->SR = 11025;
    out->NF = 5;
    out->time_scale = 100;
    out->volume = 100;
    return 1;
}

static int sink(void *ctx, const clarus_core_event *ev)
{
    (void)ctx; (void)ev;
    return 0;
}

/* ---- one session ------------------------------------------------------------------------------ */

/* Every voice of the plan at the session's rate; in eval, with the engine units of the fresh voice
   (clarus_voice_adjust reads them), which must be the voice the file printed. 1, or an error. */
static int rate_voices(clarus_stretch *s)
{
    clarus_voice_state fresh;
    int rc = clarus_vstate_init(&R.L, R.rate_hz, &fresh);

    if (rc != 0)
        return rc;
    for (uint32_t i = 0; i < s->nvoice; i++) {
        clarus_voice_state *v = &s->voice[i];

        v->rate_hz = fresh.rate_hz;
        if (R.mode == MODE_EVAL) {
            /* Compare every working voice field except pitch: later-lineage instances start at
               the engine baseline pitch rather than the reported preset pitch, and neither target
               evaluation nor voice adjustment reads pitch here. */
            for (size_t j = 0; j < CLARUS_COUNT(v->work); j++)
                if (j != CLARUS_VW_PITCH && v->work[j] != fresh.work[j])
                    return CLARUS_E_ARG;
            memcpy(v->v, fresh.v, sizeof v->v);
        }
    }
    return 1;
}

static void speak(uint32_t language, const char *pack, size_t npack, const char *text, size_t n)
{
    clarus_arena *a = NULL;
    int rc = 0;
    R.nplan = R.next_plan = 0;
    R.err = 0;
    if (clarus_arena_create(&a, (size_t)1 << 20, (size_t)1 << 30) != 0)
        die("no arena");
    FILE *f = fmemopen((void *)text, n, "r");
    if (f == NULL)
        die("fmemopen: %s", strerror(errno));
    clarus_lv_segfile *sf = NULL;
    clarus_stretch *s;
    uint32_t nutt = 0;
    if ((rc = clarus_lv_segments_open(f, &sf)) == 0) {
        while ((rc = clarus_lv_segments_next(sf, &R.L, a, &s)) == 1) {
            if (R.nplan == R.cap_plan) {
                R.cap_plan = R.cap_plan ? 2 * R.cap_plan : 16;
                R.plans = realloc(R.plans, R.cap_plan * sizeof *R.plans);
                if (R.plans == NULL)
                    die("out of memory");
            }
            R.plans[R.nplan++] = s;
            if (R.rate_hz != 0 && rc == 1)
                rc = rate_voices(s);
            if (rc < 0)
                break;
            if (s->utt > nutt)
                nutt = s->utt;
        }
        if (rc < 0)
            fprintf(stderr, "%s: session %d: %s\n", prog, R.session, clarus_lv_segments_where(sf));
    }
    if (rc == 0) {
        clarus_force force;
        memset(&force, 0, sizeof force);
        force.plan = f_plan;
        force.f0 = f_f0;
        force.targets = f_targets;
        force.setup = f_setup;
        /* Language frame period: 5 ms standard, or 1 ms for later-lineage languages. */
        force.period_ms = R.L.inv.facts != NULL && R.L.inv.facts->period_ms > 0
                        ? R.L.inv.facts->period_ms : 5;
        clarus_core_cfg cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.language = language;
        cfg.sink = sink;
        cfg.force = &force;
        cfg.pack_override = pack;
        cfg.pack_override_size = npack;
        clarus_core *e = NULL;
        rc = clarus_core_create(&cfg, &e);
        /* The driver speaks a forced stretch in the engine's own voice, its rate included
           (engine/drive.c): the session's rate is the engine's, set as the interface sets it. */
        if (rc == 0 && R.rate_hz != 0 && R.rate_hz != 11025) {
            clarus_ctl c;
            memset(&c, 0, sizeof c);
            c.kind = CLARUS_C_RATE;
            c.form = CLARUS_F_ABS;
            c.value = R.rate_hz;
            rc = clarus_core_put_ctl(e, &c);
        }
        for (uint32_t u = 1; rc == 0 && u <= (nutt ? nutt : 1); u++)
            rc = clarus_core_commit(e, 0);
        clarus_core_destroy(e);
        if (rc == 0 && R.next_plan != R.nplan)
            rc = CLARUS_E_STATE;
        if (rc == 0 && R.err != 0)
            rc = R.err;
    }
    if (rc != 0) {
        if (getenv("TARGETS_RUN_DEBUG") != NULL)
            fprintf(stderr, "%s: session %d: %s (create/commit) first hook error %s\n", prog,
                    R.session, clarus_err_name(rc), clarus_err_name(R.err));
        int w = R.mode == MODE_FEATURES ? 2 + R.nfeat + CLARUS_AN_N : 6;
        put32(R.session); put32(-1); put32(rc);
        for (int i = 3; i < w; i++)
            put32(0);
    }
    if (sf != NULL)
        clarus_lv_segments_close(sf);
    fclose(f);
    clarus_arena_destroy(a);
}

/* ---- main ------------------------------------------------------------------------------------- */

static char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL)
        die("%s: %s", path, strerror(errno));
    size_t cap = 1 << 20, len = 0;
    char *b = malloc(cap);
    size_t k;
    while (b != NULL && (k = fread(b + len, 1, cap - len, f)) > 0) {
        len += k;
        if (len == cap)
            b = realloc(b, cap *= 2);
    }
    if (b == NULL)
        die("out of memory");
    fclose(f);
    *n = len;
    return b;
}

static void head(void)
{
    int n = 0;
    const clarus_featdef *d = clarus_feat_schema(CLARUS_FS_LOCAL, &n);
    printf("mode %s\n", R.mode == MODE_FEATURES ? "features" : "eval");
    for (int i = 0; i < n; i++)
        printf("feat %s %d %s %d\n", d[i].name, d[i].kind,
               d[i].kind == CLARUS_FK_CAT ? clarus_feat_domain_name(d[i].domain) : "-", d[i].tier);
    for (int i = 0; i < CLARUS_AN_N; i++)
        if (clarus_clm_anchor_name(i) != NULL)
            printf("anchor %d %s\n", i, clarus_clm_anchor_name(i));
    for (uint32_t i = 0; i < R.L.inv.nsound; i++)
        printf("sound %u %s %u %u\n", i, R.L.inv.sound[i].name, R.L.inv.sound[i].klass,
               R.L.inv.sound[i].feat);
    for (uint32_t i = 0; i < R.L.inv.nphoneme; i++)
        printf("phoneme %u %s\n", i, R.L.inv.phoneme[i].sym);
    printf("@@data\n");
    R.nfeat = n;
}

int main(int argc, char **argv)
{
    const char *tag = "enus", *pack_path = NULL;
    if (argc < 2)
        die("usage: %s features|eval [-L TAG] [--pack FILE] < SESSIONS", prog);
    if (strcmp(argv[1], "features") == 0)
        R.mode = MODE_FEATURES;
    else if (strcmp(argv[1], "eval") == 0)
        R.mode = MODE_EVAL;
    else
        die("not a mode: %s", argv[1]);
    for (int i = 2; i < argc; i++) {
        if (i + 1 < argc && strcmp(argv[i], "-L") == 0)
            tag = argv[++i];
        else if (i + 1 < argc && strcmp(argv[i], "--pack") == 0)
            pack_path = argv[++i];
        else
            die("unknown option %s", argv[i]);
    }
    const clarus_lang *lang = NULL;
    for (int i = 0; i < clarus_lang_count(); i++)
        if (strcmp(clarus_lang_at(i)->tag, tag) == 0)
            lang = clarus_lang_at(i);
    if (lang == NULL)
        die("no language %s in this build", tag);
    const char *pack = (const char *)lang->pack;
    size_t npack = *lang->pack_size;
    if (pack_path != NULL)
        pack = slurp(pack_path, &npack);
    int rc = clarus_langdata_open(&R.L, pack, npack, clarus_feat_schema_at, NULL);
    if (rc != 0)
        die("%s: the pack does not open: %s", tag, clarus_err_name(rc));
    R.vec = calloc(CLARUS_FEAT_MAX, sizeof *R.vec);
    binary_stream(stdin);  /* a session is so many bytes */
    binary_stream(stdout); /* the records after @@data are int32 */
    head();

    char line[128];
    size_t cap = 0;
    char *buf = NULL;
    while (fgets(line, sizeof line, stdin) != NULL) {
        long num, rate = 0;
        size_t len;
        if (sscanf(line, "@@ %ld %zu %ld", &num, &len, &rate) < 2)
            die("a line that is not a session's: %s", line);
        if (len + 1 > cap)
            buf = realloc(buf, cap = len + 1);
        if (buf == NULL || fread(buf, 1, len, stdin) != len)
            die("session %ld: short", num);
        R.session = (int32_t)num;
        R.rate_hz = (int32_t)rate;
        speak(lang->id, pack_path != NULL ? pack : NULL, pack_path != NULL ? npack : 0, buf, len);
    }
    fflush(stdout);
    free(buf);
    free(R.plans);
    free(R.vec);
    if (pack_path != NULL)
        free((void *)pack);
    return 0;
}
