/*
 * clarus-stage -- developer driver for synchronous stage-by-stage engine execution and trace export
 * (docs/DESIGN.md; engine/trace.h).
 *
 *     clarus-stage [-L TAG] [--period MS] [--out-rate HZ] [--wideband] [--phonemes 0|1]
 *               --force L3=SEGMENTS --force L5=STREAMS --force L6=FRAMES --force LE=EVENTS
 *               [--emit L6=FILE] [--emit LE=FILE] [--emit holds=FILE] [--emit segs=FILE]
 *               [--emit cuts=FILE]
 *     clarus-stage [-L TAG] [SESSION OPTIONS...] [--force C=SEGMENTS | --force D=SEGMENTS] ...
 *     clarus-stage [-L TAG] [--session FILE | SESSION OPTIONS... [-- TEXT...]] [-o EVENTS] [-w WAVE]
 *
 * In forced mode, pipeline levels are supplied from trace files:
 *
 *   L3  segment file (--detail format): plan and timing via clarus_force.plan
 *       (levels/levels.h; sound IDs as defined in the segment file)
 *   L5  stream file: target/F0 control points attached per segment via clarus_force.f0 and .targets
 *   L6  frame file: synthesiser setup per request via clarus_force.setup (each body volume line
 *       supplies one request's parameters using the active configure settings and first-frame
 *       constants of its flushing span)
 *   LE  event/message file (with phoneme indices): segment reply flags and records
 *       (clarus_force.reply) and mark positions across requests (clarus_force.marks)
 *
 * Mark placement: marks are placed before the first segment answered after them, or before an
 * intervening pause nearest the reported sample position (engine/trace.h).
 *
 * Emitted files match standard trace formats (--emit L6/LE, plus holds/segs/cuts TSV columns:
 * holds records stretch, time, parameter, value; segs records segment index, first frame, frame
 * count, flush flag; cuts records utterance and sample offsets at mark cuts).
 * --emit phones=FILE records each input and VM answer before segment timing.
 *
 * Development tool only; not part of the library.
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
#include "levels/unit.h"
#include "model/feat.h"
#include "model/pitch.h"
#include "model/realise.h"
#include "model/feat_schema.h"
#include "text/annot.h"
#include "text/dict.h"
#include "units/units.h"
#include "utt/ctl.h"
#include "seam/frame.h"
#include "utt/utt.h"

#ifdef _WIN32
#  include <fcntl.h>
#  include <io.h>
#endif

static const char *prog = "clarus-stage";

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

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n != 0 ? n : 1);
    if (p == NULL)
        die("out of memory");
    return p;
}

#define GROW(arr, n, cap) do { \
        if ((n) == (cap)) { \
            (cap) = (cap) != 0 ? (cap) * 2 : 256; \
            (arr) = xrealloc((arr), (cap) * sizeof *(arr)); \
        } \
    } while (0)

/* Opens a file or dies. The files written are opened in binary, so that what is written is the
   same bytes on every system: a Windows C library would otherwise end each line with a carriage
   return too, and the outputs are held to hashes recorded elsewhere. */
static FILE *xopen(const char *path, const char *mode)
{
    FILE *f = fopen(path, mode);
    if (f == NULL)
        die("%s: %s", path, strerror(errno));
    return f;
}

/* The directory for temporary files: $TMPDIR as POSIX names it, else %TEMP% as Windows does, else
   /tmp. */
static const char *temp_dir(void)
{
    const char *dir = getenv("TMPDIR");
    if (dir == NULL || *dir == 0)
        dir = getenv("TEMP");
    return dir != NULL && *dir != 0 ? dir : "/tmp";
}

static char *next_line(FILE *f)
{
    static char  *buf;
    static size_t cap;
    ssize_t n = getline(&buf, &cap, f);
    if (n < 0)
        return NULL;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = 0;
    return buf;
}

enum { MAX_FIELDS = 80 };

static int split(char *line, char **field)
{
    int n = 0;
    field[n++] = line;
    for (char *c = line; *c != 0; c++)
        if (*c == '\t') {
            *c = 0;
            if (n == MAX_FIELDS)
                die("a line has more than %d fields", MAX_FIELDS);
            field[n++] = c + 1;
        }
    return n;
}

static long number(const char *s, const char *what)
{
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != 0)
        die("%s: \"%s\" is not a whole number", what, s);
    return v;
}

static long number_or_none(const char *s, const char *what)
{
    return strcmp(s, "-") == 0 ? -1 : number(s, what);
}

static int column(char **name, int n, const char *want, const char *file)
{
    for (int i = 0; i < n; i++)
        if (strcmp(name[i], want) == 0)
            return i;
    die("%s: no column named %s", file, want);
    return -1;
}

static long long ceil_div(long long a, long long b) { return (a + b - 1) / b; }

/* ---- forced stage input files ---------------------------------------------------------------- */

typedef struct rseg {
    long      utt, stretch;
    char      sound[32];
    long      start, dur, frame;
    long      word;                 /* -1: a pause */
    int       flush, final, first;
    int       reply;                /* a phoneme line of the event file answers it */
    uint8_t   rec[24];              /* that line's record */
    clarus_setup setup;
} rseg;

typedef struct point {
    long      seg;                  /* over the run; -1: after its stretch's last request */
    clarus_point p;
} point;

typedef struct lmark {              /* a mark of the session that is not a phoneme reply */
    long      utt, before;          /* the segment it stands before; -1: after the utterance */
    long long at;                   /* reported sample position */
    clarus_ctl   c;
    uint8_t  *name;
} lmark;

typedef struct frow { long long offset; int32_t konst[CLARUS_FRAME_N]; } frow;

static rseg   *segs;    static size_t nseg, cap_seg;
static point  *points;  static size_t npoint, cap_point;
static size_t *pt_seg;  /* pt_seg[k]: the first point of segment k; pt_seg[nseg] == npoint */
static lmark  *lmarks;  static size_t nlmark, cap_lmark;
static frow   *rows;    static size_t nrow, cap_row;
static size_t *utt_row; static size_t nutt_row, cap_utt_row;
static long long file_samples;
static long    nutt;
static int32_t period;  /* --period; 0: the language's own (5 ms, or 1 ms in the later lineage) */
static long    out_rate;
static int     wideband;

static const char *const nine_name[9] = { "SR", "NF", "RS", "GV", "GH", "GF", "G0", "OS", "time_scale" };

static int32_t *nine_of(clarus_setup *su, int i)
{
    int32_t *p[9] = { &su->SR, &su->NF, &su->RS, &su->GV, &su->GH, &su->GF, &su->G0, &su->OS, &su->time_scale };
    return p[i];
}

static bool wide(void) { return wideband && out_rate > 11025; }

static long long to_output(long long n)
{
    return out_rate <= 11025 ? n : ceil_div(n * out_rate, wide() ? 22050 : 11025);
}

static void read_segments(const char *path)
{
    FILE *f = xopen(path, "r");
    char *line = next_line(f), *fld[MAX_FIELDS];
    if (line == NULL)
        die("%s: empty", path);
    int n = split(line, fld);
    int c_utt = column(fld, n, "utt", path), c_stretch = column(fld, n, "stretch", path),
        c_seg = column(fld, n, "seg", path), c_sound = column(fld, n, "sound", path),
        c_start = column(fld, n, "start_ms", path), c_dur = column(fld, n, "dur_ms", path),
        c_frame = column(fld, n, "frame", path), c_word = column(fld, n, "word", path),
        c_flush = column(fld, n, "flush", path), c_final = column(fld, n, "final", path);
    int ncol = n;
    while ((line = next_line(f)) != NULL) {
        if (*line == 0)
            continue;
        if (split(line, fld) != ncol)
            die("%s: a row has not %d fields", path, ncol);
        GROW(segs, nseg, cap_seg);
        rseg *s = &segs[nseg];
        memset(s, 0, sizeof *s);
        s->utt = number(fld[c_utt], "utt");
        s->stretch = number(fld[c_stretch], "stretch");
        if (number(fld[c_seg], "seg") != (long)nseg)
            die("%s: segment %s is row %zu", path, fld[c_seg], nseg);
        snprintf(s->sound, sizeof s->sound, "%s", fld[c_sound]);
        s->start = number(fld[c_start], "start_ms");
        s->dur = number(fld[c_dur], "dur_ms");
        s->frame = number(fld[c_frame], "frame");
        s->word = number_or_none(fld[c_word], "word");
        s->flush = (int)number(fld[c_flush], "flush");
        s->final = (int)number(fld[c_final], "final");
        s->first = nseg == 0 || segs[nseg - 1].stretch != s->stretch;
        nseg++;
    }
    fclose(f);
}

static void read_streams(const char *path)
{
    FILE *f = xopen(path, "r");
    char *line = next_line(f), *fld[MAX_FIELDS];
    if (line == NULL)
        die("%s: empty", path);
    int n = split(line, fld);
    int c_time = column(fld, n, "time_ms", path), c_param = column(fld, n, "param", path),
        c_value = column(fld, n, "value", path), c_seg = column(fld, n, "seg", path),
        c_kind = column(fld, n, "kind", path);
    int ncol = n;
    while ((line = next_line(f)) != NULL) {
        if (*line == 0)
            continue;
        if (split(line, fld) != ncol)
            die("%s: a row has not %d fields", path, ncol);
        if (strcmp(fld[c_kind], "hold") == 0)
            continue;                   /* the generator makes its own */
        GROW(points, npoint, cap_point);
        point *p = &points[npoint++];
        memset(p, 0, sizeof *p);
        p->seg = number_or_none(fld[c_seg], "seg");
        p->p.t = (clarus_ms)number(fld[c_time], "time_ms");
        p->p.v = (int32_t)number(fld[c_value], "value");
        int tr = clarus_frame_track(clarus_frame_find(fld[c_param]));
        if (tr < 0)
            die("%s: %s is not a driven parameter", path, fld[c_param]);
        p->p.track = (uint8_t)tr;
        if (strcmp(fld[c_kind], "point") == 0)
            p->p.kind = CLARUS_PT_POINT;
        else if (strcmp(fld[c_kind], "refused") == 0)
            p->p.kind = CLARUS_PT_REFUSED;
        else
            die("%s: a point of kind %s", path, fld[c_kind]);
    }
    fclose(f);
}

/* Which points belong before which segment: those stamped with it, and after a stretch's final
   segment those stamped "-", which were written after its last request. */
static void index_points(void)
{
    pt_seg = xrealloc(NULL, (nseg + 1) * sizeof *pt_seg);
    size_t j = 0;
    for (size_t k = 0; k <= nseg; k++) {
        pt_seg[k] = j;
        while (j < npoint && points[j].seg == (long)k)
            j++;
        if (k < nseg && segs[k].final)
            while (j < npoint && points[j].seg < 0)
                j++;
    }
    if (j != npoint)
        die("point %zu (stamped %ld) is out of the order of the segments", j, points[j].seg);
}

static void read_frames(const char *path)
{
    FILE *f = xopen(path, "r");
    char *line, *fld[MAX_FIELDS];
    clarus_setup cur;
    bool in_body = false;
    size_t nvol = 0;
    memset(&cur, 0, sizeof cur);
    while ((line = next_line(f)) != NULL) {
        if (*line == 0 || strncmp(line, "##", 2) == 0)
            continue;
        if (*line != '#') {
            if (!in_body) {
                in_body = true;
                continue;
            }
            if (split(line, fld) != CLARUS_FRAME_N + 3)
                die("%s: a row of the wrong width", path);
            GROW(rows, nrow, cap_row);
            frow *w = &rows[nrow++];
            w->offset = number(fld[1], "offset");
            file_samples = w->offset + number(fld[2], "length");
            for (int pos = 0; pos < CLARUS_FRAME_N; pos++)
                w->konst[pos] = pos != CLARUS_P_UI && clarus_frame_track(pos) < 0
                                    ? (int32_t)number(fld[pos + 3], "a frame value") : 0;
            continue;
        }
        char *s = line + 1;
        while (*s == ' ')
            s++;
        if (strncmp(s, "utterance=", 10) == 0) {
            nutt = strtol(s + 10, NULL, 10);
            GROW(utt_row, nutt_row, cap_utt_row);
            utt_row[nutt_row++] = nrow;
        } else if (strncmp(s, "volume=", 7) == 0 && in_body) {
            if (nvol == nseg)
                die("%s: more volume lines than segments", path);
            segs[nvol].setup = cur;
            segs[nvol].setup.volume = (int32_t)number(s + 7, "volume");
            nvol++;
        } else if (strncmp(s, "configure", 9) == 0 && in_body) {
            char *save = NULL;
            for (char *w = strtok_r(s + 9, " ", &save); w != NULL; w = strtok_r(NULL, " ", &save)) {
                char *eq = strchr(w, '=');
                int i;
                if (eq == NULL)
                    die("%s: configure %s", path, w);
                *eq = 0;
                for (i = 0; i < 9 && strcmp(w, nine_name[i]) != 0; i++)
                    ;
                if (i == 9)
                    die("%s: configure names %s", path, w);
                *nine_of(&cur, i) = (int32_t)number(eq + 1, w);
            }
        } else if (strncmp(s, "create", 6) == 0) {
            die("%s: a change of language (# create) is not forced by this delivery", path);
        }
    }
    fclose(f);
    if (nvol != nseg)
        die("%s: %zu volume lines for %zu segments", path, nvol, nseg);
}

/* The 33 constants of the span that begins at segment a: those of the first frame it produced,
   which is the next frame of the run (tools/seam/replay.c, span_constants, where it is argued). */
static void span_constants(size_t a, long next_frame)
{
    size_t b = a + 1;
    while (b < nseg && !segs[b].first && !(segs[b].flush & 1))
        b++;
    static const int32_t none[CLARUS_FRAME_N];
    const int32_t *konst = next_frame >= 0 && (size_t)next_frame < nrow ? rows[next_frame].konst
                         : a != 0 ? segs[a - 1].setup.konst : none;
    int32_t tag = segs[a].first ? 0 : segs[a - 1].setup.konst[CLARUS_P_UI];
    for (size_t k = a; k < b; k++) {
        memcpy(segs[k].setup.konst, konst, sizeof segs[k].setup.konst);
        segs[k].setup.konst[CLARUS_P_UI] = tag;
    }
    /* A flush is marked here, so the set-up must differ: where nothing a frame shows differs, the
       difference goes where no frame carries it. */
    if (!segs[a].first && clarus_setup_equal(&segs[a].setup, &segs[a - 1].setup))
        for (size_t k = a; k < b; k++)
            segs[k].setup.konst[CLARUS_P_UI] = tag + 1;
}

/* Compute segment c start sample offset relative to its utterance from forced frame offsets. */
static long long seg_start_sample(size_t c)
{
    const rseg *s = &segs[c];
    size_t u = (size_t)s->utt - 1;
    long long base = u < nutt_row && utt_row[u] < nrow ? rows[utt_row[u]].offset : file_samples;
    size_t f = (size_t)s->frame;
    size_t a = c, next = c + 1;
    while (!segs[a].first)
        a--;
    while (next < nseg && !segs[next].first)
        next++;
    if (f >= nrow || (next < nseg && s->frame >= segs[next].frame))
        return (f < nrow ? rows[f].offset : file_samples) - base;
    size_t anchor = a;
    for (size_t k = a + 1; k < next; k++)
        if ((segs[k].flush & 1) && segs[k].frame <= s->frame)
            anchor = k;
    long t = segs[anchor].start + (s->frame - segs[anchor].frame) * period;
    long ahead = t > s->start ? t - s->start : 0;
    return rows[f].offset - (long long)ahead * s->setup.SR / 1000 - base;
}

/* Does this phoneme line answer this segment? The closing pause is answered under the single
   byte 0xA4; no other pause is answered. */
static bool answers(const rseg *s, const clarus_lv_evline *ln)
{
    if (strcmp(s->sound, "_") == 0)
        return s->final && ln->ntext == 1 && ln->text[0] == 0xA4;
    return strlen(s->sound) == ln->ntext && memcmp(s->sound, ln->text, ln->ntext) == 0;
}

static void read_events(const char *path)
{
    FILE *f = xopen(path, "r");
    clarus_lv_evfile *ef;
    if (clarus_lv_events_open(f, &ef) != 0)
        die("%s: cannot be read", path);
    clarus_lv_evline ln;
    long utt = 1;
    size_t j = 0, pending = nlmark;
    int rc;
    while ((rc = clarus_lv_events_next(ef, &ln)) == 1) {
        if (ln.kind == CLARUS_LE_END) {
            for (; pending < nlmark; pending++)
                lmarks[pending].before = -1;
            utt++;
            while (j < nseg && segs[j].utt < utt)
                j++;
        } else if (ln.kind == CLARUS_LE_PHONEME) {
            size_t k = j;
            while (k < nseg && segs[k].utt == utt && !answers(&segs[k], &ln))
                k++;
            if (k == nseg || segs[k].utt != utt)
                die("%s: no segment of utterance %ld is left for a reply", path, utt);
            segs[k].reply = 1;
            memset(segs[k].rec, 0, sizeof segs[k].rec);
            memcpy(segs[k].rec, ln.text, ln.ntext < 4 ? ln.ntext : 4);
            for (int b = 0; b < 4; b++)
                segs[k].rec[10 + b] = (uint8_t)(ln.language >> (8 * b));
            memcpy(segs[k].rec + 14, ln.mouth, 8);
            size_t w = k;
            while (w > j && segs[w - 1].word >= 0 && segs[w - 1].word == segs[k].word &&
                   segs[w - 1].stretch == segs[k].stretch)
                w--;
            for (; pending < nlmark; pending++) {
                size_t place = w;
                long long nearest = -1;
                for (size_t c = j; c <= w; c++) {
                    if (c != w && strcmp(segs[c].sound, "_") != 0)
                        continue;
                    long long far = to_output(seg_start_sample(c) * (wide() ? 2 : 1)) - lmarks[pending].at;
                    if (far < 0)
                        far = -far;
                    if (nearest < 0 || far <= nearest) {
                        nearest = far;
                        place = c;
                    }
                }
                lmarks[pending].before = (long)place;
            }
            j = k + 1;
        } else if (ln.kind == CLARUS_LE_INDEX || ln.kind == CLARUS_LE_STRING || ln.kind == CLARUS_LE_AUDIO) {
            GROW(lmarks, nlmark, cap_lmark);
            lmark *m = &lmarks[nlmark++];
            memset(m, 0, sizeof *m);
            m->utt = utt;
            m->before = -1;
            m->at = ln.samples;
            m->c.kind = ln.kind == CLARUS_LE_INDEX ? CLARUS_C_MARK_INDEX
                      : ln.kind == CLARUS_LE_STRING ? CLARUS_C_MARK_STRING : CLARUS_C_MARK_AUDIO;
            m->c.value = (int32_t)ln.value;
            if (ln.kind != CLARUS_LE_INDEX) {
                m->name = xrealloc(NULL, ln.ntext);
                memcpy(m->name, ln.text, ln.ntext);
                m->c.ptr = m->name;
                m->c.len = (uint32_t)ln.ntext;
            }
        } else if (ln.kind != CLARUS_LE_WAVEFORM) {
            die("%s: a line this delivery does not force (kind %d)", path, ln.kind);
        }
    }
    if (rc < 0)
        die("%s: a line that cannot be read", path);
    clarus_lv_events_close(ef);
    fclose(f);
}

/* ---- the plan and the units ------------------------------------------------------------------- */

static clarus_stretch **plans;
static size_t        nplan, next_plan;
static uint32_t     *plan_first;    /* the file's number of each stretch's first segment */

static void keep_plan(clarus_stretch *s, size_t *cap)
{
    if (nplan == *cap) {
        *cap = *cap != 0 ? *cap * 2 : 16;
        plans = xrealloc(plans, *cap * sizeof *plans);
        plan_first = xrealloc(plan_first, *cap * sizeof *plan_first);
    }
    plans[nplan] = s;
    plan_first[nplan] = s->first_seg;
    nplan++;
}

/* --classes FILE: the word classes and syllable tones of a forced plan (utt/utt.h
   clarus_word.wclass and clarus_syl.tone). FILE holds `STRETCH<tab>WORD<tab>CLASS` rows for words and
   `T<tab>STRETCH<tab>SYL<tab>TONE` rows for syllable tones (tools/pitch/replay.py,
   tools/conform/closeness.py). Unlisted entries keep class 0 / tone 0. */
static void read_classes(const char *path)
{
    FILE *f = xopen(path, "r");
    char line[256];

    while (fgets(line, sizeof line, f) != NULL) {
        unsigned st, x, v;

        if (line[0] == '\0' || line[0] == '\n')
            continue;
        if (line[0] == 'T' && (line[1] == '\t' || line[1] == ' ')) {
            if (sscanf(line + 1, "%u %u %u", &st, &x, &v) != 3)
                die("%s: invalid tone row", path);
            if (v > 4)
                die("%s: tone %u is out of range", path, v);
            for (size_t k = 0; k < nplan; k++)
                if (plans[k]->index == st && x < plans[k]->nsyl)
                    plans[k]->syl[x].tone = (uint8_t)v;
        } else {
            if (sscanf(line, "%u %u %u", &st, &x, &v) != 3)
                die("%s: not rows of three numbers", path);
            if (v >= CLARUS_WC_N)
                die("%s: class %u is out of range", path, v);
            for (size_t k = 0; k < nplan; k++)
                if (plans[k]->index == st && x < plans[k]->nword)
                    plans[k]->word[x].wclass = (uint8_t)v;
        }
    }
    fclose(f);
}

/* With the language's data the sounds are the inventory's (the stages read them); without it,
   ids of the file's own giving, which only a run with every stage forced can speak. */
static void read_plans(const char *path, const clarus_langdata *L, clarus_arena *a)
{
    FILE *f = xopen(path, "r");
    clarus_lv_segfile *sf;
    if (clarus_lv_segments_open(f, &sf) != 0)
        die("%s: the segment file's header cannot be read", path);
    size_t cap = 0;
    clarus_stretch *s;
    int rc;
    while ((rc = clarus_lv_segments_next(sf, L, a, &s)) == 1)
        keep_plan(s, &cap);
    if (rc < 0)
        die("%s: %s", path, clarus_lv_segments_where(sf));
    clarus_lv_segments_close(sf);
    fclose(f);
}

/* The stretches before realisation, from the report and the segment file (levels/unit.h). */
static void read_units(const char *seg_path, const char *rep_path, const clarus_langdata *L, clarus_arena *a)
{
    FILE *f = xopen(seg_path, "r"), *r = xopen(rep_path, "r");
    clarus_lv_segfile *sf;
    clarus_lv_unitsrc *us;
    if (clarus_lv_segments_open(f, &sf) != 0)
        die("%s: the segment file's header cannot be read", seg_path);
    if (clarus_lv_unit_open(sf, r, &us) != 0)
        die("%s: cannot be read with %s", rep_path, seg_path);
    size_t cap = 0;
    clarus_stretch *s;
    int rc;
    while ((rc = clarus_lv_unit_next(us, L, a, &s)) == 1)
        keep_plan(s, &cap);
    if (rc < 0)
        die("%s: %s", rep_path, clarus_lv_unit_where(us));
    clarus_lv_unit_close(us);
    clarus_lv_segments_close(sf);
    fclose(f);
    fclose(r);
}

/* ---- the run ---------------------------------------------------------------------------------- */

/* What the synthesiser was given in one utterance, kept until the frame file is written at the
   end of the run: the file gives the run's first settings before everything, and each utterance's
   line, with its totals, before its calls and rows, so neither can be written as it happens. */
typedef struct frames_rec {
    int op;                         /* the call, or CLARUS_OP_FRAME for a row                    */
    union {
        clarus_setup setup;         /* a call's settings                                         */
        struct {
            uint32_t no;
            int64_t  offset;
            int32_t  length;
            int32_t  v[CLARUS_FRAME_N];
        } row;
    } u;
} frames_rec;

typedef struct frames_utt {
    uint32_t    utt;
    int32_t     wave_rate;
    int64_t     wave_samples;
    bool        direct;
    frames_rec *rec;
    size_t      nrec, cap;
} frames_utt;

typedef struct run {
    long      frames;               /* frames the engine has made: the next frame's number      */
    long long synth_samples;        /* synthesiser samples over the run (the frame file's offset) */
    uint32_t  utt;                  /* the utterance in hand, from 1                             */
    long long out_n;                /* samples the sink has had in the utterance                 */
    long long last_cut;
    int32_t   last_sr;
    bool      have_head;
    clarus_setup head;
    frames_utt *futt;               /* the frame file's utterances, the last the one in hand    */
    size_t    nfutt, cap_futt;
    FILE     *events, *holds, *segrep, *cuts, *segfile, *streams, *feats, *heights, *phones, *wave;
    const char *wave_path;
    uint32_t  point_no;
    bool      open;                 /* an utterance's files are open                              */
    bool      forced_files;         /* the run's segments are the file's: global() checks them   */
    const clarus_langdata *L;          /* the language's data, for the segment writer               */
} run;

static run R;

/* A record of the utterance in hand. A call made while no utterance is open is not kept, as the
   frame writers once refused it for want of a stream. */
static frames_rec *frames_add(int op)
{
    if (!R.open || R.nfutt == 0)
        return NULL;
    frames_utt *u = &R.futt[R.nfutt - 1];
    if (u->nrec == u->cap) {
        size_t cap = u->cap ? 2 * u->cap : 256;
        frames_rec *rec = realloc(u->rec, cap * sizeof *rec);
        if (rec == NULL)
            die("out of memory");
        u->rec = rec;
        u->cap = cap;
    }
    frames_rec *r = &u->rec[u->nrec++];
    r->op = op;
    return r;
}

/* Starts the records of utterance `utt`. */
static void frames_begin(uint32_t utt)
{
    if (R.nfutt == R.cap_futt) {
        size_t cap = R.cap_futt ? 2 * R.cap_futt : 16;
        frames_utt *futt = realloc(R.futt, cap * sizeof *futt);
        if (futt == NULL)
            die("out of memory");
        R.futt = futt;
        R.cap_futt = cap;
    }
    R.futt[R.nfutt++] = (frames_utt){ .utt = utt };
}

/* Writes the frame file, head first, and lets the records go. */
static void frames_write(FILE *f)
{
    if (f != NULL)
        clarus_lv_frames_head(f, R.have_head ? &R.head : NULL);
    for (size_t i = 0; i < R.nfutt; i++) {
        frames_utt *u = &R.futt[i];
        if (f != NULL) {
            clarus_lv_frames_utterance(f, u->utt, u->wave_rate, u->wave_samples, u->direct);
            for (size_t k = 0; k < u->nrec; k++) {
                const frames_rec *r = &u->rec[k];
                if (r->op == CLARUS_OP_FRAME)
                    clarus_lv_frames_row(f, r->u.row.no, r->u.row.offset, r->u.row.length, r->u.row.v);
                else
                    clarus_lv_frames_call(f, r->op, &r->u.setup);
            }
        }
        free(u->rec);
    }
    free(R.futt);
    R.futt = NULL;
    R.nfutt = R.cap_futt = 0;
}

/* The segment's number over the run, which the engine and the file must agree on. */
static size_t global(const clarus_stretch *s, uint32_t seg)
{
    if (s->index >= nplan || plan_first[s->index] != s->first_seg)
        die("stretch %u: the engine numbers its first segment %u, the file %u", s->index, s->first_seg,
            s->index < nplan ? plan_first[s->index] : 0);
    return (size_t)s->first_seg + seg;
}

/* ---- the forces ------------------------------------------------------------------------------- */

static int f_plan(void *ctx, uint32_t utt, clarus_arena *a, clarus_stretch **out)
{
    (void)ctx; (void)a;             /* the stretches were read into an arena of this program's */
    if (next_plan < nplan && plans[next_plan]->utt == utt) {
        *out = plans[next_plan++];
        return 1;
    }
    return 0;
}

/* which: 0 the F0 track, 1 the others. After the final request the driver asks the F0 hook alone,
   which then hands over every forced track's points (with F0 left free, none: a stage measured
   alone is not told what stands after the last request, which no frame shows). */
static bool force_f0, force_targets;

static int f_points(const clarus_stretch *s, uint32_t seg, clarus_point *out, int cap, int *n, int which)
{
    bool after = seg >= s->nseg;
    size_t k = global(s, after ? s->nseg - 1 : seg);
    *n = 0;
    for (size_t j = pt_seg[k]; j < pt_seg[k + 1]; j++) {
        const point *p = &points[j];
        if ((p->seg < 0) != after)
            continue;
        bool f0 = p->p.track == CLARUS_T_F0;
        if (!after && (which == 0) != f0)
            continue;
        if (after && !(f0 ? force_f0 : force_targets))
            continue;               /* after the last request the F0 hook alone is asked */
        if (*n == cap)
            return CLARUS_E_LIMIT;
        out[(*n)++] = p->p;
    }
    return 1;
}

static int f_f0(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_point *out, int cap, int *n)
{
    (void)ctx;
    return f_points(s, seg, out, cap, n, 0);
}

static int f_targets(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_point *out, int cap, int *n)
{
    (void)ctx;
    return f_points(s, seg, out, cap, n, 1);
}

static int f_setup(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_setup *out)
{
    (void)ctx;
    size_t k = global(s, seg);
    if (segs[k].first || (segs[k].flush & 1))
        span_constants(k, R.frames);
    *out = segs[k].setup;
    return 1;
}

static int f_marks(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_ctl *out, int cap, int *n)
{
    (void)ctx;
    long want = s == NULL ? -1 : seg < s->nseg ? (long)global(s, seg) : -2;
    *n = 0;
    for (size_t i = 0; i < nlmark; i++) {
        if (lmarks[i].utt != (long)R.utt || lmarks[i].before != want)
            continue;
        if (*n == cap)
            return CLARUS_E_LIMIT;
        out[(*n)++] = lmarks[i].c;
    }
    return 1;
}

static int f_reply(void *ctx, const clarus_stretch *s, uint32_t seg, uint8_t rec[24])
{
    (void)ctx;
    size_t k = global(s, seg);
    if (!segs[k].reply)
        return 0;
    memcpy(rec, segs[k].rec, 24);
    return 1;
}

/* ---- the taps and the sink -------------------------------------------------------------------- */

static void t_synth(void *ctx, clarus_synth_op op, const clarus_setup *su, const int32_t *frame, clarus_ms t,
                    uint32_t delivered)
{
    (void)ctx; (void)t;
    if (op == CLARUS_OP_FRAME) {
        frames_rec *r = frames_add(CLARUS_OP_FRAME);
        if (r != NULL) {
            r->u.row.no = (uint32_t)R.frames;
            r->u.row.offset = R.synth_samples;
            r->u.row.length = (int32_t)delivered;
            memcpy(r->u.row.v, frame, sizeof r->u.row.v);
        }
        R.frames++;
        R.synth_samples += delivered;
        return;
    }
    if (op == CLARUS_OP_CONFIGURE && su != NULL) {
        if (!R.have_head) {
            R.head = *su;
            R.head.volume = -1;
            R.have_head = true;
        }
        R.last_sr = su->SR;
    }
    if (op == CLARUS_OP_VOLUME && su != NULL && R.have_head && R.head.volume == -1)
        R.head.volume = su->volume;
    frames_rec *r = frames_add(op);
    /* The set-up is the engine's to give only with CONFIGURE and VOLUME (engine/trace.h); a close
       of an abandoned stretch comes without one. */
    if (r != NULL) {
        if (su != NULL)
            r->u.setup = *su;
        else
            memset(&r->u.setup, 0, sizeof r->u.setup);
    }
}

static void t_point(void *ctx, const clarus_stretch *s, const clarus_point *p)
{
    (void)ctx;
    if (p->kind == CLARUS_PT_HOLD && R.holds != NULL)
        fprintf(R.holds, "%u\t%d\t%s\t%d\n", s->index, p->t, clarus_frame_name[clarus_track_pos[p->track]], p->v);
}

static void t_segment(void *ctx, const clarus_langdata *L, const clarus_stretch *s, uint32_t seg, bool after,
                      uint32_t first_frame, uint32_t nframes)
{
    (void)ctx;
    if (!after)
        return;
    if (R.segrep != NULL)
        fprintf(R.segrep, "%u\t%u\t%u\t%d\n", s->first_seg + seg, first_frame, nframes, s->seg[seg].flush);
    if (R.segfile != NULL && clarus_lv_segments_row(R.segfile, L != NULL && L->inv.sound != NULL ? L : NULL,
                                                 s, seg, first_frame, nframes) != 0)
        die("segment %u: cannot be written", s->first_seg + seg);
    if (R.streams != NULL && seg + 1 == s->nseg) {      /* the stretch has closed: its points */
        for (uint32_t k = 0; k < s->nlog; k++) {
            const clarus_point *p = &s->log[k];
            if (clarus_lv_streams_row(R.streams, s, R.point_no++, p, clarus_lv_seg_at(s, p->t)) != 0)
                die("a point of stretch %u cannot be written", s->index);
        }
    }
}

/* clarus-feat's rows: the set, the utterance, the stretch, the item over the run where it is a
   segment (a phone or a syllable: within its stretch), then the values (model/feat_schema.h). */
static void t_features(void *ctx, const clarus_stretch *s, int set, uint32_t item, const int32_t *vec, int n)
{
    (void)ctx;
    if (R.feats == NULL)
        return;
    bool per_seg = set == CLARUS_FS_LOCAL || set == CLARUS_FS_DUR || set == CLARUS_FS_PAUSE || set == CLARUS_FEAT_ANCHORS;
    fprintf(R.feats, "%s\t%u\t%u\t%u", set == CLARUS_FEAT_ANCHORS ? "anchors" : clarus_featset_name(set), s->utt,
            s->index, per_seg ? s->first_seg + item : item);
    for (int k = 0; k < n; k++)
        fprintf(R.feats, "\t%d", vec[k]);
    fputc('\n', R.feats);
}

static void feature_header(FILE *f)
{
    for (int set = 0; set < CLARUS_FS_N; set++) {
        int n = 0;
        const clarus_featdef *d = clarus_feat_schema((clarus_featset)set, &n);
        fprintf(f, "#\t%s\tutt\tstretch\titem", clarus_featset_name(set));
        for (int k = 0; k < n && d != NULL; k++)
            fprintf(f, "\t%s", d[k].name);
        fputc('\n', f);
    }
    fprintf(f, "#\tanchors\tutt\tstretch\tseg\t(%d anchors, model/feat.h)\n", CLARUS_AN_N);
}

#ifdef CLARUS_TRACE_SEGMENTS
/* Keep the rule's source and link flags, before any word carry adjustment.
   Use the same one-based clause or byte offset as --explain segments/seg. */
void clarus_trace_phone(const clarus_stretch *s, uint32_t phone, bool scoped, unsigned clause,
                        const int16_t *record, const int32_t *vec)
{
    FILE *f = R.phones;
    if (f == NULL)
        return;
    int n = 0;
    (void)clarus_feat_schema(CLARUS_FS_REALISE, &n);
    fprintf(f, "%u\t%u\t%u\t%u\t%s\t%u\t%d", s->utt, s->index, phone, s->first_seg + s->nseg,
            scoped ? "instruction" : "clause", scoped ? clause : clause + 1, record[0]);
    for (int i = 1; i <= 3 * record[0]; i++)
        fprintf(f, ",%d", record[i]);
    for (int i = 0; i < n; i++)
        fprintf(f, "\t%d", vec[i]);
    fputc('\n', f);
}
#endif

/* The old features file keeps the common syllable inputs. This optional stream adds the
   inputs seen by each height program, including any later accent override. The compiler
   selects the matching layout of the two attribute arrays for each accent table. */
static void height_header(FILE *f)
{
    int n = 0;
    const clarus_featdef *d = clarus_feat_schema(CLARUS_FS_PITCH, &n);
    fprintf(f, "utt\tstretch\tseg\trank\theight\tsource");
    for (int k = 0; k < n; k++)
        fprintf(f, "\t%s", d[k].name);
    fputc('\n', f);
}

void clarus_trace_height(const clarus_stretch *s, uint32_t seg, int rank, int32_t h,
                         const int32_t *vec, int n, const clarus_pitch_law_target *accent)
{
    FILE *f = R.heights;
    if (f == NULL)
        return;
    fprintf(f, "%u\t%u\t%u\t%d\t%d\t%s", s->utt, s->index, s->first_seg + seg, rank, h,
            accent == NULL ? "ranked" : clarus_pitch_law_table(accent->kind));
    if (accent != NULL) {
        for (int i = 0; i < CLARUS_LAW_ATTRS_V1; i++)
            fprintf(f, "\t%d", accent->v1[i]);
        for (int i = 0; i < CLARUS_LAW_ATTRS; i++)
            fprintf(f, "\t%d", accent->attr[i]);
    } else {
        for (int i = 0; i < n; i++)
            fprintf(f, "\t%d", vec[i]);
    }
    fputc('\n', f);
}

static char *wave_name(uint32_t utt)
{
    static char buf[4096];
    if (utt <= 1) {
        snprintf(buf, sizeof buf, "%s", R.wave_path);
        return buf;
    }
    const char *dot = strrchr(R.wave_path, '.'), *slash = strrchr(R.wave_path, '/');
    if (dot == NULL || (slash != NULL && dot < slash))
        snprintf(buf, sizeof buf, "%s.%u", R.wave_path, utt);
    else
        snprintf(buf, sizeof buf, "%.*s.%u%s", (int)(dot - R.wave_path), R.wave_path, utt, dot);
    return buf;
}

static void begin_utterance(void)
{
    R.open = true;
    frames_begin(R.utt);
    R.out_n = 0;
    R.last_cut = -1;
    if (R.wave_path != NULL) {
        R.wave = xopen(wave_name(R.utt), "wb");
        clarus_lv_wav_header(R.wave, 11025, 0);
    }
}

static int sink(void *ctx, const clarus_core_event *ev)
{
    (void)ctx;
    if (ev->kind == CLARUS_EV_SAMPLES) {
        R.out_n += (long long)ev->n;
        if (R.wave != NULL && fwrite(ev->pcm, sizeof *ev->pcm, ev->n, R.wave) != ev->n)
            die("%s: cannot be written", wave_name(R.utt));
        return 0;
    }
    if (ev->kind == CLARUS_EV_DONE) {
        int32_t rate = out_rate > 11025 ? (int32_t)out_rate : R.last_sr != 0 ? R.last_sr : 11025;
        if (R.events != NULL)
            clarus_lv_event_end(R.events, R.out_n, R.utt, rate);
        frames_utt *u = &R.futt[R.nfutt - 1];
        u->utt = R.utt;
        u->wave_rate = rate;
        u->wave_samples = R.out_n;
        u->direct = out_rate <= 11025;
        R.open = false;
        if (R.wave != NULL) {
            rewind(R.wave);
            clarus_lv_wav_header(R.wave, rate, R.out_n);
            fclose(R.wave);
            R.wave = NULL;
        }
        return 0;
    }
    if (ev->kind == CLARUS_EV_REPORT)
        return 0;
    if (R.cuts != NULL && R.out_n != R.last_cut)
        fprintf(R.cuts, "%u\t%lld\n", R.utt, R.out_n);
    R.last_cut = R.out_n;
    if (R.events != NULL && ev->kind != CLARUS_EV_CUT)
        clarus_lv_event(R.events, R.out_n, ev, 0, false);
    return 0;
}

/* ---- main ------------------------------------------------------------------------------------- */

static uint32_t language_of(const char *tag)
{
    for (int i = 0; i < clarus_lang_count(); i++)
        if (strcmp(clarus_lang_at(i)->tag, tag) == 0)
            return clarus_lang_at(i)->id;
    return 0;                       /* a forced plan needs no language of the build */
}

static void put(clarus_core *e, int kind, int32_t value)
{
    clarus_ctl c;
    memset(&c, 0, sizeof c);
    c.kind = (uint16_t)kind;
    c.value = value;
    int rc = clarus_core_put_ctl(e, &c);
    if (rc != 0)
        die("setting %d to %d: %s", kind, value, clarus_err_name(rc));
}

/* ---- free run: ECI-equivalent instance state tracking ------------------------------------------
 *
 * Plays a session file using the same parameter/voice state machine as the ECI layer, syncing
 * changed settings via clarus_annot_resend after instance creation, reset, copy onto voice 0, stop,
 * or language switch, and emitting only changed settings otherwise.
 *
 * Inline annotations update getters and sync state identically (so e.g. `vs150` followed by
 * `vset speed 50` keeps mirrored absolute state).
 *
 * Limits:
 *   - `ssml` is unsupported (exit 77);
 *   - `set synth-mode 1` is accepted as a no-op (audio is identical and commits at `then`);
 *   - `buffer` is accepted as a no-op (event output omits waveform buffer callbacks).
 */

enum { NPARAM = 36, NVOICE = 17 };

typedef struct free_state {
    clarus_langdata L;                     /* the language in force                                  */
    bool         have_L;
    uint32_t     language;              /* parameter 9                                            */
    int32_t      p[NPARAM];             /* current ECI parameter values                           */
    int32_t      def[NPARAM];           /* default parameter table (`default` items)              */
    bool         def_lang;              /* a default language was given                           */
    int32_t      voice[NVOICE][8];      /* engine units                                           */
    int32_t      preset;                /* the preset voice 0 was last copied from                */
    bool         force;                 /* everything goes with the next input                    */
    bool         known;                 /* the record holds what the engine was told              */
    uint32_t     sent_lang;
    clarus_resend   sent;
    clarus_dictset *dict;                  /* dictionary set for `dict` and `dict-entry` items       */
    bool         dict_written, dict_in_force;
    int          pending;               /* texts and marks since the last `then`                  */
} free_state;

/* Initial parameter values on a new instance. */
static void param_table(int32_t *p, uint32_t first_language)
{
    for (int i = 0; i < NPARAM; i++)
        p[i] = -1;
    p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 1; p[4] = 0; p[5] = 1; p[6] = 0; p[7] = 0; p[8] = 0;
    p[9] = (int32_t)first_language; p[10] = 1; p[11] = 0; p[12] = 0;
    p[13] = 10; p[14] = 2200; p[15] = 0; p[16] = 2200; p[32] = 0; p[33] = 1; p[34] = 1; p[35] = 0;
}

static bool later_lineage(const free_state *fs)
{
    return fs->have_L && fs->L.inv.facts != NULL && (fs->L.inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0;
}

/* Switch active language pack and reload presets 1..8. */
static void open_language(free_state *fs, uint32_t language)
{
    const clarus_lang *lg = clarus_lang_find(language);  /* the dialect byte is part of the language */
    fs->language = language;
    fs->p[9] = (int32_t)language;
    fs->have_L = lg != NULL && clarus_langdata_open(&fs->L, lg->pack, *lg->pack_size, clarus_feat_schema_at, NULL) == 0;
    if (fs->have_L && fs->L.presets != NULL)
        for (int n = 1; n <= 8; n++)
            for (int k = 0; k < 8; k++)
                fs->voice[n][k] = fs->L.presets->reported[n - 1].v[k];
}

/* Reset synced-state record: unknown initially, except later-lineage languages which implicitly
   begin at preset 1 and 11,025 Hz and only receive deltas from that state. */
static void record_begin(free_state *fs)
{
    memset(&fs->sent, 0, sizeof fs->sent);
    fs->sent_lang = fs->language;
    fs->known = false;
    if (later_lineage(fs) && fs->L.presets != NULL) {
        fs->sent.preset = 1;
        for (int k = 0; k < 8; k++)
            fs->sent.voice[k] = fs->L.presets->reported[0].v[k];
        fs->sent.rate_hz = 11025;
        fs->sent.text_mode = CLARUS_DEF_TEXT_MODE;
        fs->sent.number_mode = CLARUS_DEF_NUMBER_MODE;
        fs->sent.abbreviations = CLARUS_DEF_ABBREVIATIONS;
        fs->sent.phrase_prediction = CLARUS_DEF_PHRASE_PRED;
        fs->sent.builtin_dict = CLARUS_DEF_BUILTIN_DICT;
        fs->sent.pause_mode = CLARUS_DEF_PAUSE_MODE;
        fs->sent.want_phonemes = CLARUS_DEF_WANT_PHONEMES;
        fs->sent.romaniser = CLARUS_DEF_ROMANISER;
        fs->sent.clarity = CLARUS_DEF_CLARITY;
        fs->known = true;
    }
}

/* A new instance, or what eciReset makes of one: the default table (parameters 4 and 6 are not
   taken from it), voice 0 a copy of preset 1, voices 9 to 16 copies of presets 1 to 8. */
static void free_fresh(free_state *fs, uint32_t language, bool reset)
{
    int32_t p4 = fs->p[4], p6 = fs->p[6];
    memcpy(fs->p, fs->def, sizeof fs->p);
    fs->p[4] = reset ? p4 : 0;
    fs->p[6] = reset ? p6 : 0;
    fs->p[32] = 0;
    open_language(fs, language);
    memcpy(fs->voice[0], fs->voice[1], sizeof fs->voice[0]);
    for (int n = 9; n <= 16; n++)
        memcpy(fs->voice[n], fs->voice[n - 8], sizeof fs->voice[n]);
    fs->preset = 1;
    fs->force = true;
    record_begin(fs);
}

static void free_current(const free_state *fs, clarus_resend *r)
{
    memset(r, 0, sizeof *r);
    r->preset = fs->preset;
    memcpy(r->voice, fs->voice[0], sizeof r->voice);
    int32_t hz = clarus_units_rate_hz(fs->p[5]);
    r->rate_hz = hz > 0 ? hz : 11025;
    r->wideband = (uint8_t)(fs->p[32] != 0);
    r->text_mode = (uint8_t)fs->p[2];
    r->number_mode = (uint8_t)fs->p[10];
    r->abbreviations = (uint8_t)(fs->p[3] == 0);    /* the parameter is inverted */
    r->phrase_prediction = (uint8_t)(fs->p[11] != 0);
    r->builtin_dict = (uint8_t)fs->p[34];
    r->pause_mode = (uint8_t)fs->p[33];
    r->want_phonemes = (uint8_t)fs->p[7];
    r->romaniser = (uint8_t)fs->p[12];
    r->clarity = (uint8_t)fs->p[35];
}

static void send_one(clarus_core *e, int kind, int32_t value)
{
    clarus_ctl c;
    memset(&c, 0, sizeof c);
    c.kind = (uint16_t)kind;
    c.form = CLARUS_F_ABS;
    c.value = value;
    c.src_len = clarus_annot_setting_len(kind, CLARUS_F_ABS, value);
    int rc = clarus_core_put_ctl(e, &c);
    if (rc != 0)
        die("setting %d to %d: %s", kind, value, clarus_err_name(rc));
}

/* Before a text or a mark: what the interface sends ahead of it. */
static void free_send(clarus_core *e, free_state *fs)
{
    if (!R.open)                        /* a unit may be spoken as soon as it is complete */
        begin_utterance();
    if (fs->language != fs->sent_lang) {
        send_one(e, CLARUS_C_LANGUAGE, (int32_t)fs->language);
        record_begin(fs);
        fs->force = true;
    }
    clarus_resend cur;
    free_current(fs, &cur);
    out_rate = cur.rate_hz;
    wideband = cur.wideband;
    if (!later_lineage(fs) && (fs->force || !fs->known)) {
        clarus_ctl items[64];
        int n = fs->have_L ? clarus_annot_resend(&fs->L, &cur, items, 64) : 0;
        if (n < 0)
            die("the settings cannot be sent: %s", clarus_err_name(n));
        for (int i = 0; i < n; i++) {
            int rc = clarus_core_put_ctl(e, &items[i]);
            if (rc != 0)
                die("setting %d: %s", items[i].kind, clarus_err_name(rc));
        }
    } else {
        /* Each setting whose value differs from the record, in the interface's order (the preset
           only ever goes with the whole sequence). */
        static const int vkind[8] = { CLARUS_C_GENDER, CLARUS_C_HEAD, CLARUS_C_PITCH, CLARUS_C_FLUCT,
                                      CLARUS_C_ROUGH, CLARUS_C_BREATH, CLARUS_C_SPEED, CLARUS_C_VOLUME };
        const clarus_resend *s = &fs->sent;
        if (cur.rate_hz != s->rate_hz) send_one(e, CLARUS_C_RATE, cur.rate_hz);
        if (cur.wideband != s->wideband) send_one(e, CLARUS_C_WIDEBAND, cur.wideband);
        for (int k = 0; k < 8; k++)
            if (cur.voice[k] != s->voice[k])
                send_one(e, vkind[k], cur.voice[k]);
        if (cur.text_mode != s->text_mode) send_one(e, CLARUS_C_TEXT_MODE, cur.text_mode);
        if (cur.number_mode != s->number_mode) send_one(e, CLARUS_C_NUMBER_MODE, cur.number_mode);
        if (cur.abbreviations != s->abbreviations) send_one(e, CLARUS_C_ABBREV, cur.abbreviations);
        if (cur.phrase_prediction != s->phrase_prediction)
            send_one(e, CLARUS_C_PHRASE_PRED, cur.phrase_prediction);
        if (cur.builtin_dict != s->builtin_dict) send_one(e, CLARUS_C_BUILTIN_DICT, cur.builtin_dict);
        if (cur.pause_mode != s->pause_mode) send_one(e, CLARUS_C_PAUSE_MODE, cur.pause_mode);
        if (cur.want_phonemes != s->want_phonemes) send_one(e, CLARUS_C_WANT_PHONEMES, cur.want_phonemes);
        if (cur.romaniser != s->romaniser) send_one(e, CLARUS_C_ROMANISER, cur.romaniser);
        if (cur.clarity != s->clarity) send_one(e, CLARUS_C_CLARITY, cur.clarity);
        cur.preset = s->preset;
    }
    fs->sent = cur;
    fs->known = true;
    fs->force = false;
}

/* Apply eciSetDict once before the first non-dictionary item or utterance end. */
static void dict_in_force(clarus_core *e, free_state *fs)
{
    if (fs->dict_written && !fs->dict_in_force) {
        if (clarus_core_set_dict(e, clarus_dictset_language(fs->dict), fs->dict) != 0)
            die("the dictionary set cannot be put in force");
        fs->dict_in_force = true;
    }
}

static unsigned free_flags(const free_state *fs)
{
    return (fs->p[1] != 0 ? CLARUS_TX_ANNOT : 0u) | (fs->p[8] != 0 ? CLARUS_TX_REAL : 0u);
}

/* Apply an inline annotation change to mirrored parameter getters and synced state. */
typedef struct mirror_ctx {
    free_state *fs;
    uint32_t    language;               /* a change of language met, or 0 */
} mirror_ctx;

static void mirror_seen(void *ctx, const clarus_ctl *c)
{
    static const int32_t eng_max[8] = { 1, 100, 100, 100, 100, 100, 250, 100 };
    static const int32_t real_max[8] = { 1, 100, 422, 100, 100, 100, 1297, 65535 };
    mirror_ctx *mc = ctx;
    free_state *fs = mc->fs;
    int k;
    switch (c->kind) {
    case CLARUS_C_GENDER: k = CLARUS_VP_GENDER; break;
    case CLARUS_C_HEAD:   k = CLARUS_VP_HEAD;   break;
    case CLARUS_C_PITCH:  k = CLARUS_VP_PITCH;  break;
    case CLARUS_C_FLUCT:  k = CLARUS_VP_FLUCT;  break;
    case CLARUS_C_ROUGH:  k = CLARUS_VP_ROUGH;  break;
    case CLARUS_C_BREATH: k = CLARUS_VP_BREATH; break;
    case CLARUS_C_SPEED:  k = CLARUS_VP_SPEED;  break;
    case CLARUS_C_VOLUME: k = CLARUS_VP_VOLUME; break;
    case CLARUS_C_TEXT_MODE:   fs->p[2] = c->value; fs->sent.text_mode = (uint8_t)c->value; return;
    case CLARUS_C_NUMBER_MODE: fs->p[10] = c->value; fs->sent.number_mode = (uint8_t)c->value; return;
    case CLARUS_C_ABBREV:      fs->p[3] = c->value == 0; fs->sent.abbreviations = c->value != 0; return;
    case CLARUS_C_PHRASE_PRED: fs->p[11] = c->value != 0; fs->sent.phrase_prediction = c->value != 0; return;
    case CLARUS_C_LANGUAGE:
        if (clarus_core_probe((uint32_t)c->value) == 0)
            mc->language = (uint32_t)c->value;
        return;
    default:
        return;
    }
    if (c->form != CLARUS_F_ABS && c->form != CLARUS_F_REAL)
        return;                         /* relative and named forms are not mirrored */
    bool real = c->form == CLARUS_F_REAL;
    int32_t v = c->value > (real ? real_max : eng_max)[k] ? (real ? real_max : eng_max)[k] : c->value;
    if (!(real ? clarus_units_real_ok(k, v) : clarus_units_engine_ok(k, v)))
        return;
    fs->voice[0][k] = fs->sent.voice[k] = real ? clarus_units_to_engine(k, v) : v;
}

static void free_mirror(free_state *fs, const uint8_t *t, size_t n)
{
    size_t off = 0;
    while (off < n && fs->have_L) {
        clarus_annot_env env = { &fs->L, fs->p[8] != 0 };
        mirror_ctx mc = { fs, 0 };
        size_t used = clarus_annot_observe(&env, t + off, n - off, mirror_seen, &mc);
        if (used == 0 || mc.language == 0)
            return;
        open_language(fs, mc.language); /* the engine switches at the annotation (01 10.4) */
        fs->sent_lang = mc.language;
        off += used;
    }
}

static void free_text(clarus_core *e, free_state *fs, const uint8_t *t, size_t n)
{
    free_send(e, fs);
    unsigned flags = free_flags(fs);
    int rc = clarus_core_put_text(e, t, n, flags);
    if (rc != 0 && rc != CLARUS_E_CANCELLED)
        die("text: %s", clarus_err_name(rc));
    if ((flags & CLARUS_TX_ANNOT) != 0)
        free_mirror(fs, t, n);
    fs->pending++;
}

static void free_index(clarus_core *e, free_state *fs, int32_t value)
{
    free_send(e, fs);
    clarus_ctl c;
    memset(&c, 0, sizeof c);
    c.kind = CLARUS_C_MARK_INDEX;
    c.value = value;
    int rc = clarus_core_put_ctl(e, &c);
    if (rc != 0)
        die("index: %s", clarus_err_name(rc));
    fs->pending++;
}

static void free_commit(clarus_core *e, free_state *fs)
{
    free_send(e, fs);
    int rc = clarus_core_commit(e, 0);
    if (rc != 0)
        die("utterance %u: %s", R.utt, clarus_err_name(rc));
    R.utt++;
    fs->pending = 0;
}

/* Decode session backslash escapes: \t \n \r \\ \xHH. */
static size_t unescape(char *s)
{
    char *o = s;
    for (char *c = s; *c != 0; c++) {
        if (*c != '\\' || c[1] == 0) {
            *o++ = *c;
            continue;
        }
        c++;
        switch (*c) {
        case 't': *o++ = '\t'; break;
        case 'n': *o++ = '\n'; break;
        case 'r': *o++ = '\r'; break;
        case 'x':
            if (c[1] != 0 && c[2] != 0) {
                char h[3] = { c[1], c[2], 0 };
                *o++ = (char)strtol(h, NULL, 16);
                c += 2;
            }
            break;
        default: *o++ = *c; break;
        }
    }
    return (size_t)(o - s);
}

/* ---- parameter names and numeric ranges ---- */

/* Lower case, letters and digits only, a leading "eci" dropped. */
static void squash(const char *s, char *out, size_t cap)
{
    size_t n = 0;
    for (; *s != 0 && n + 1 < cap; s++)
        if ((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9'))
            out[n++] = *s;
        else if (*s >= 'A' && *s <= 'Z')
            out[n++] = (char)(*s - 'A' + 'a');
    out[n] = 0;
    if (strncmp(out, "eci", 3) == 0)
        memmove(out, out + 3, n - 2);
}

static long whole(const char *s, const char *what)
{
    char *end;
    errno = 0;
    long v = strtol(s, &end, 0);
    if (errno != 0 || end == s || *end != 0)
        die("%s: \"%s\" is not a whole number", what, s);
    return v;
}

static int param_number(const char *name)
{
    static const struct { const char *name; int no; } names[] = {
        { "synthmode", 0 }, { "inputtype", 1 }, { "annotations", 1 }, { "textmode", 2 },
        { "dictionary", 3 }, { "samplerate", 5 }, { "rate", 5 }, { "wantphonemeindices", 7 },
        { "realworldunits", 8 }, { "languagedialect", 9 }, { "language", 9 },
        { "numbermode", 10 }, { "phraseprediction", 11 }, { "romanizer", 12 },
        { "audioformata", 13 }, { "audioformatb", 14 }, { "audioformatc", 15 },
        { "audioformatd", 16 }, { "wideband", 32 }, { "pausemode", 33 }, { "builtindict", 34 },
        { "clarity", 35 },
    };
    char sq[64];
    if (name[0] >= '0' && name[0] <= '9')
        return (int)whole(name, "parameter");
    squash(name, sq, sizeof sq);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (strcmp(sq, names[i].name) == 0)
            return names[i].no;
    die("not an engine parameter: %s", name);
    return -1;
}

static int vparam_number(const char *name)
{
    static const char *const names[] = { "gender", "headsize", "pitchbaseline", "pitchfluctuation",
                                         "roughness", "breathiness", "speed", "volume" };
    char sq[64];
    if (name[0] >= '0' && name[0] <= '9') {
        long k = whole(name, "voice parameter");
        if (k < 0 || k > 7)
            die("not a voice parameter: %s", name);
        return (int)k;
    }
    squash(name, sq, sizeof sq);
    if (strcmp(sq, "pitch") == 0) return CLARUS_VP_PITCH;
    if (strcmp(sq, "fluctuation") == 0) return CLARUS_VP_FLUCT;
    for (int k = 0; k < 8; k++)
        if (strcmp(sq, names[k]) == 0)
            return k;
    die("not a voice parameter: %s", name);
    return -1;
}

static int32_t language_value(const char *s)
{
    uint32_t id = language_of(s);
    if (id == 0 && !(s[0] >= '0' && s[0] <= '9'))
        die("the language %s is refused: it is not in this build", s);
    return id != 0 ? (int32_t)id : (int32_t)whole(s, "language");
}

/* Check parameter value bounds for eciSetDefaultParam (`dflt`) or eciSetParam. */
static bool param_ok(int n, int32_t v, bool dflt)
{
    switch (n) {
    case 0: case 1: case 3: case 7: case 8: case 10: case 12: case 34: return v == 0 || v == 1;
    case 2: return v >= 0 && v <= 3;
    case 4: case 6: return v >= 0 && v <= 100;
    case 5: return clarus_units_rate_hz(v) > 0;
    case 9: return v != 0 && (v & 0xFF) == 0 && clarus_core_probe((uint32_t)v) == 0;
    case 11: return dflt && (v == 0 || v == 1);
    case 13: return v >= 2;
    case 14: case 16: return v >= 220;
    case 15: return v >= 0;
    case 32: return !dflt && (v == 0 || v == 1);
    case 33: case 35: return v >= 0 && v <= 2;
    default: return false;
    }
}

/* eciSetParam: parameter 5 (sample rate) is refused while speech items are pending. */
static void set_param(free_state *fs, const char *name, const char *value)
{
    int n = param_number(name);
    int32_t v = n == 9 ? language_value(value) : (int32_t)whole(value, name);
    if (n < 0 || n >= NPARAM || !param_ok(n, v, false) || (n == 5 && fs->pending != 0))
        die("eciSetParam(%s, %s) is refused", name, value);
    if (n == 9) {
        if ((uint32_t)v != fs->language)
            open_language(fs, (uint32_t)v);
        return;
    }
    fs->p[n] = v;
}

/* eciSetVoiceParam on voice 0, using real or engine units as selected by parameter 8. */
static void set_vparam(free_state *fs, const char *name, const char *value)
{
    int k = vparam_number(name);
    long v = whole(value, name);
    bool real = fs->p[8] != 0;
    if (v < 0 || v > 65535 || !(real ? clarus_units_real_ok(k, (int32_t)v) : clarus_units_engine_ok(k, (int32_t)v)))
        die("eciSetVoiceParam(0, %s, %s) is refused", name, value);
    fs->voice[0][k] = real ? clarus_units_to_engine(k, (int32_t)v) : (int32_t)v;
}

/* eciCopyVoice(n, 0): force all settings with the next input; copying 0 onto 0 is a no-op.
   Copying user voice 9..16 preserves the last preset recorded for parameter 17. */
static void copy_voice(free_state *fs, const char *value)
{
    long n = whole(value, "voice");
    if (n < 0 || n > 16)
        die("eciCopyVoice(%s, 0) is refused", value);
    if (n == 0)
        return;
    memcpy(fs->voice[0], fs->voice[n], sizeof fs->voice[0]);
    if (n <= 8)
        fs->preset = (int32_t)n;
    fs->force = true;
}

static int volume_number(const char *s)
{
    if (strcmp(s, "main") == 0) return CLARUS_DICT_MAIN;
    if (strcmp(s, "root") == 0) return CLARUS_DICT_ROOT;
    if (strcmp(s, "abbv") == 0) return CLARUS_DICT_ABBV;
    return (int)whole(s, "volume");
}

/* `dict` (eciLoadDict) and `dict-entry` (eciUpdateDict) into the instance's active dictionary set. */
static void dict_step(free_state *fs, bool load, const char *volume, const uint8_t *a, size_t an,
                      const uint8_t *b, size_t bn, bool path_given)
{
    if (fs->dict == NULL) {
        fs->dict = clarus_dictset_new(fs->language & ~0xFFu);
        if (fs->dict == NULL)
            die("eciNewDict: no memory");
    }
    int vol = volume_number(volume);
    unsigned volumes = fs->have_L ? fs->L.inv.facts->dict_volumes : 0;
    int rc;
    if (load) {
        if (fs->pending != 0 && fs->p[0] == 0)      /* refused once input has been added */
            die("eciLoadDict: refused with text or a mark added (answer %d)", CLARUS_DICT_ACCESS);
        char tmp[4096];
        const char *path = (const char *)a;
        int fd = -1;
        if (!path_given) {
            if (snprintf(tmp, sizeof tmp, "%s/clarus-stage-dict-XXXXXX", temp_dir()) >= (int)sizeof tmp)
                die("the directory for temporary files has too long a name");
            fd = mkstemp(tmp);
            FILE *f = fd >= 0 ? fdopen(fd, "wb") : NULL;
            if (f == NULL || fwrite(a, 1, an, f) != an || fclose(f) != 0)
                die("a dictionary file cannot be written");
            path = tmp;
        }
        rc = clarus_dictset_load(fs->dict, vol, volumes, path, fs->have_L ? fs->L.charset : NULL);
        if (!path_given)
            remove(tmp);
    } else {
        rc = clarus_dictset_update(fs->dict, vol, volumes, a, an, b, bn);
    }
    if (rc != CLARUS_DICT_OK)
        die("%s: answer %d", load ? "eciLoadDict" : "eciUpdateDict", rc);
    fs->dict_written = true;
}

/* ---- the session ---- */

/* One item: a session file's line, or an option of the command line made into one. A line's
   argument is escaped as session.py writes it; an option's is as given (`literal`). */
typedef struct sitem {
    char *word, *arg;
    bool  literal;
} sitem;

static sitem  *items;
static size_t  nitems, cap_items;

static void add_item(const char *word, const char *arg, bool literal)
{
    if (nitems == cap_items) {
        cap_items = cap_items != 0 ? 2 * cap_items : 32;
        items = xrealloc(items, cap_items * sizeof *items);
    }
    sitem *it = &items[nitems++];
    it->word = strdup(word);
    it->arg = arg != NULL ? strdup(arg) : NULL;
    it->literal = literal;
    if (it->word == NULL || (arg != NULL && it->arg == NULL))
        die("no memory");
}

static void read_session(const char *path)
{
    FILE *f = xopen(path, "r");
    char *line;
    while ((line = next_line(f)) != NULL) {
        if (*line == 0 || *line == '#')
            continue;
        char *arg = strchr(line, ' ');
        if (arg != NULL)
            *arg++ = 0;
        add_item(line, arg, false);
    }
    fclose(f);
}

static bool is_step(const char *w)
{
    static const char *const steps[] = { "text", "index", "set", "vset", "copy-voice", "dict-entry",
                                         "dict", "then", "stop", "reset" };
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++)
        if (strcmp(w, steps[i]) == 0)
            return true;
    return false;
}

/* "NAME VALUE" of a line or "NAME=VALUE" of an option: split in place. */
static char *pair(sitem *it)
{
    char *sep = it->arg != NULL ? strchr(it->arg, it->literal ? '=' : ' ') : NULL;
    if (sep == NULL)
        die("%s: wants NAME and VALUE", it->word);
    *sep = 0;
    return sep + 1;
}

/* The settings of a session made once, before any text. False for an item that is not one. */
static bool fixed_item(free_state *fs, sitem *it)
{
    const char *w = it->word;
    if (strcmp(w, "annotations") == 0) fs->p[1] = 1;
    else if (strcmp(w, "real-world") == 0) fs->p[8] = 1;
    else if (strcmp(w, "voice") == 0 && it->arg != NULL) copy_voice(fs, it->arg);
    else if (strcmp(w, "vparam") == 0) { char *v = pair(it); set_vparam(fs, it->arg, v); }
    else if (strcmp(w, "buffer") == 0 && it->arg != NULL) {
        if (whole(it->arg, "buffer") <= 0)
            die("eciSetOutputBuffer(%s) is refused", it->arg);
    }
    else if (strcmp(w, "rate") == 0 && it->arg != NULL) set_param(fs, "5", it->arg);
    else if (strcmp(w, "wideband") == 0) fs->p[32] = 1;
    else if (strcmp(w, "clarity") == 0 && it->arg != NULL) set_param(fs, "35", it->arg);
    else if (strcmp(w, "ssml") == 0) {
        fprintf(stderr, "%s: \"ssml\" is not implemented yet in this driver\n", prog);
        exit(77);
    }
    else return false;
    return true;
}

/* The defaults of a session (eciSetDefaultParam), into the table a new instance is made from. */
static void default_item(free_state *fs, sitem *it)
{
    char *value = pair(it);
    int n = param_number(it->arg);
    int32_t v = n == 9 ? language_value(value) : (int32_t)whole(value, it->arg);
    if (n < 0 || (n > 17 && n != 33 && n != 34 && n != 35))
        die("eciSetDefaultParam(%s) is refused", it->arg);
    if (n == 17 || !param_ok(n, v, true))
        die("eciSetDefaultParam(%s, %s) is refused", it->arg, value);
    fs->def[n] = v;
    if (n == 9)
        fs->def_lang = true;
}

/* A session played free: the defaults; the instance (`lang`, else the default language, else the
   build's first); the settings made once; then what is said, in order. */
static void run_items(clarus_core **pe, clarus_core_cfg *cfg, int phonemes)
{
    static free_state fs;
    memset(&fs, 0, sizeof fs);
    uint32_t first = clarus_lang_count() > 0 ? clarus_lang_at(0)->id : 0;
    param_table(fs.def, first);
    size_t i = 0;
    bool have_lang = false;
    for (; i < nitems; i++) {
        sitem *it = &items[i];
        if (strcmp(it->word, "lang") == 0 && it->arg != NULL && !have_lang) {
            cfg->language = language_of(it->arg);
            if (cfg->language == 0)
                die("language %s is not in this build", it->arg);
            have_lang = true;
        } else if (strcmp(it->word, "default") == 0) {
            default_item(&fs, it);
        } else {
            break;
        }
    }
    if (!have_lang)
        cfg->language = (uint32_t)fs.def[9];
    clarus_core *e = NULL;
    int rc = clarus_core_create(cfg, &e);
    if (rc != 0)
        die("clarus_core_create: %s", clarus_err_name(rc));
    *pe = e;
    free_fresh(&fs, cfg->language, false);
    fs.p[7] = phonemes != 0;            /* enable phoneme callbacks when requested */
    if (out_rate > 11025 && fs.p[5] == 1)   /* --out-rate, the driver's own spelling of `rate` */
        fs.p[5] = (int32_t)out_rate;
    if (wideband)
        fs.p[32] = 1;
    bool stepping = false, ended = false;
    for (; i < nitems; i++) {
        sitem *it = &items[i];
        const char *w = it->word;
        if (!stepping && !is_step(w)) {
            if (!fixed_item(&fs, it)) {
                fprintf(stderr, "%s: \"%s\" is not an item of a session here\n", prog, w);
                exit(2);
            }
            continue;
        }
        stepping = true;
        ended = strcmp(w, "then") == 0;
        bool dict = strcmp(w, "dict") == 0 || strcmp(w, "dict-entry") == 0;
        if (!dict)
            dict_in_force(e, &fs);
        if (strcmp(w, "text") == 0) {
            const char *t = it->arg != NULL ? it->arg : "";
            size_t n = it->arg == NULL ? 0 : it->literal ? strlen(it->arg) : unescape(it->arg);
            free_text(e, &fs, (const uint8_t *)t, n);
        } else if (strcmp(w, "index") == 0 && it->arg != NULL) {
            free_index(e, &fs, (int32_t)whole(it->arg, "index"));
        } else if (strcmp(w, "set") == 0) {
            char *v = pair(it);
            set_param(&fs, it->arg, v);
        } else if (strcmp(w, "vset") == 0) {
            char *v = pair(it);
            set_vparam(&fs, it->arg, v);
        } else if (strcmp(w, "copy-voice") == 0 && it->arg != NULL) {
            copy_voice(&fs, it->arg);
        } else if (strcmp(w, "dict-entry") == 0 && it->arg != NULL) {
            /* a line: VOLUME KEY=TRANSLATION (both escaped); an option: VOLUME=KEY=TRANSLATION */
            char *vol = it->arg, *rest = strchr(vol, it->literal ? '=' : ' ');
            char *eq = rest != NULL ? strchr(rest + 1, '=') : NULL;
            if (eq == NULL)
                die("dict-entry: wants VOLUME KEY=TRANSLATION");
            *rest++ = 0;
            *eq++ = 0;
            size_t kn = it->literal ? strlen(rest) : unescape(rest);
            size_t tn = it->literal ? strlen(eq) : unescape(eq);
            dict_step(&fs, false, vol, (const uint8_t *)rest, kn, (const uint8_t *)eq, tn, false);
        } else if (strcmp(w, "dict") == 0 && it->arg != NULL) {
            /* a line: VOLUME CONTENTS (escaped); an option: VOLUME=FILE */
            char *vol = it->arg, *rest = strchr(vol, it->literal ? '=' : ' ');
            if (rest == NULL)
                die("dict: wants VOLUME and the dictionary");
            *rest++ = 0;
            size_t n = it->literal ? strlen(rest) : unescape(rest);
            dict_step(&fs, true, vol, (const uint8_t *)rest, n, NULL, 0, it->literal);
        } else if (strcmp(w, "then") == 0) {
            free_commit(e, &fs);
        } else if (strcmp(w, "stop") == 0 || strcmp(w, "reset") == 0) {
            if (fs.pending != 0) {
                fprintf(stderr, "%s: \"%s\" stands where the instance is not idle\n", prog, w);
                exit(2);
            }
            clarus_core_forget(e);               /* eciStop on the idle instance; a reset stops first */
            fs.force = true;
            if (w[0] == 'r') {
                uint32_t lang = (uint32_t)fs.def[9];
                if ((rc = clarus_core_renew(e, lang)) != 0)
                    die("eciReset: %s", clarus_err_name(rc));
                free_fresh(&fs, lang, true);
            }
        } else {
            fprintf(stderr, "%s: \"%s\" is not implemented yet in this driver\n", prog, w);
            exit(77);
        }
    }
    if (!ended) {             /* implicitly finalize the last utterance as if by `then` */
        dict_in_force(e, &fs);
        free_commit(e, &fs);
    }
    clarus_dictset_release(fs.dict);
}

static void usage(void)
{
    fprintf(stderr,
            "usage: %s [-L TAG] [--period MS] [--out-rate HZ] [--wideband] [--phonemes 0|1]\n"
            "       [--session FILE | SESSION OPTIONS... [-A] [-- TEXT...]]     a free run\n"
            "       [--force L2=REPORT] [--force L3=SEGMENTS] [--free D]     forced stage inputs\n"
            "       [--force L5=STREAMS | --force E=STREAMS | --force F=STREAMS]\n"
            "       [--force L6=FRAMES] [--force LE=EVENTS] [--classes FILE]\n"
            "       [-o EVENTS] [-w WAVE] [--emit L3|L5|L6|LE|features|phones|heights|holds|segs|cuts=FILE]\n"
            "  --session FILE   replay a session file (e.g. from tests/corpus/) in free-run mode\n"
            "  SESSION OPTIONS  session controls: -D -A -r -v -g -H -p -P\n"
            "                   --roughness --breathiness -s -V --vparam -B -R -W, and in order -t -i\n"
            "                   -S --vset --copy-voice --dict --dict-entry -n --stop --reset; the\n"
            "                   settings made once also apply to a forced run\n"
            "  --force L2       stage B from the report and the segment file (L3 then gives only that)\n"
            "  --free D         with a forced plan: its lengths left out, stage D gives them\n"
            "  --classes FILE   with a forced plan: each word's class (rows STRETCH WORD CLASS)\n"
            "  C / D            the plan's stages by name: C=SEGMENTS is L3 with --free D (stages B\n"
            "                   and C from the file, D ours), D=SEGMENTS is L3 (B, C and D)\n"
            "  E / F            the F0 points, or the points of the other tracks, alone\n", prog);
    exit(2);
}

/* Parse a CLI session option and queue items in evaluation order: defaults, persistent settings
   (with voice parameters in ascending index order), then sequenced actions. Returns true if
   `a` matched an option (advancing *i past its argument). */
static sitem *opt_fixed[8], *opt_vparam[8];
static size_t nopt_default, nopt_steps;
static char  **opt_default, **opt_steps_word, **opt_steps_arg;

static void opt_step(const char *word, const char *arg)
{
    opt_steps_word = xrealloc(opt_steps_word, (nopt_steps + 1) * sizeof *opt_steps_word);
    opt_steps_arg = xrealloc(opt_steps_arg, (nopt_steps + 1) * sizeof *opt_steps_arg);
    opt_steps_word[nopt_steps] = (char *)word;
    opt_steps_arg[nopt_steps] = (char *)arg;
    nopt_steps++;
}

static sitem *opt_item(const char *word, const char *arg)
{
    sitem *it = xrealloc(NULL, sizeof *it);
    it->word = (char *)word;
    it->arg = arg != NULL ? strdup(arg) : NULL;
    it->literal = true;
    return it;
}

static bool session_option(int argc, char **argv, int *i)
{
    static const struct { const char *s, *l; int k; } vopt[] = {
        { "-g", "--gender", 0 }, { "-H", "--head-size", 1 }, { "-p", "--pitch", 2 },
        { "-P", "--fluctuation", 3 }, { NULL, "--roughness", 4 }, { NULL, "--breathiness", 5 },
        { "-s", "--speed", 6 }, { "-V", "--volume", 7 },
    };
    static const char *const vnames[8] = { "gender", "head-size", "pitch-baseline",
        "pitch-fluctuation", "roughness", "breathiness", "speed", "volume" };
    static const struct { const char *s, *l, *word; int slot; bool value; } fixed[] = {
        { "-A", "--annotations", "annotations", 0, false }, { "-r", "--real-world", "real-world", 1, false },
        { "-v", "--voice", "voice", 2, true }, { "-B", "--buffer", "buffer", 3, true },
        { "-R", "--rate", "rate", 4, true }, { "-W", NULL, "wideband", 5, false },
    };
    static const struct { const char *s, *l, *word; bool value; } steps[] = {
        { "-t", "--text", "text", true }, { "-i", "--index", "index", true },
        { "-S", "--set", "set", true }, { NULL, "--vset", "vset", true },
        { NULL, "--copy-voice", "copy-voice", true }, { NULL, "--dict", "dict", true },
        { NULL, "--dict-entry", "dict-entry", true }, { "-n", "--then", "then", false },
        { NULL, "--stop", "stop", false }, { NULL, "--reset", "reset", false },
    };
    const char *a = argv[*i], *v = *i + 1 < argc ? argv[*i + 1] : NULL;
#define IS(o) ((o) != NULL && strcmp(a, (o)) == 0)
    if (IS("-D") || IS("--default")) {
        if (v == NULL) usage();
        opt_default = xrealloc(opt_default, (nopt_default + 1) * sizeof *opt_default);
        opt_default[nopt_default++] = (char *)v;
        ++*i;
        return true;
    }
    for (size_t k = 0; k < sizeof vopt / sizeof vopt[0]; k++)
        if (IS(vopt[k].s) || IS(vopt[k].l)) {
            if (v == NULL) usage();
            char buf[64];
            snprintf(buf, sizeof buf, "%s=%s", vnames[vopt[k].k], v);
            opt_vparam[vopt[k].k] = opt_item("vparam", buf);
            ++*i;
            return true;
        }
    if (IS("--vparam")) {
        if (v == NULL) usage();
        sitem *it = opt_item("vparam", v);
        char *eq = strchr(it->arg, '=');
        if (eq == NULL) usage();
        *eq = 0;
        int k = vparam_number(it->arg);
        *eq = '=';
        opt_vparam[k] = it;
        ++*i;
        return true;
    }
    for (size_t k = 0; k < sizeof fixed / sizeof fixed[0]; k++)
        if (IS(fixed[k].s) || IS(fixed[k].l)) {
            if (fixed[k].value && v == NULL) usage();
            opt_fixed[fixed[k].slot] = opt_item(fixed[k].word, fixed[k].value ? v : NULL);
            *i += fixed[k].value;
            return true;
        }
    if (IS("--ssml") || strncmp(a, "--ssml=", 7) == 0) {
        opt_fixed[6] = opt_item("ssml", a[6] == '=' ? a + 7 : "convert");
        return true;
    }
    for (size_t k = 0; k < sizeof steps / sizeof steps[0]; k++)
        if (IS(steps[k].s) || IS(steps[k].l)) {
            if (steps[k].value && v == NULL) usage();
            opt_step(steps[k].word, steps[k].value ? v : NULL);
            *i += steps[k].value;
            return true;
        }
#undef IS
    return false;
}

/* Emit queued CLI session options as ordered session items. */
static void options_to_items(const char *tag)
{
    if (tag != NULL)
        add_item("lang", tag, true);
    for (size_t k = 0; k < nopt_default; k++)
        add_item("default", opt_default[k], true);
    for (int s = 0; s < 3; s++)                 /* -A, -r, -v */
        if (opt_fixed[s] != NULL)
            add_item(opt_fixed[s]->word, opt_fixed[s]->arg, true);
    for (int k = 0; k < 8; k++)
        if (opt_vparam[k] != NULL)
            add_item("vparam", opt_vparam[k]->arg, true);
    for (int s = 3; s < 7; s++)                 /* -B, -R, -W, --ssml */
        if (opt_fixed[s] != NULL)
            add_item(opt_fixed[s]->word, opt_fixed[s]->arg, true);
    for (size_t k = 0; k < nopt_steps; k++)
        add_item(opt_steps_word[k], opt_steps_arg[k], true);
}

/* A forced run takes the settings made once: what a new instance with them sends first. */
static void forced_settings(clarus_core *e, uint32_t language, int phonemes)
{
    static free_state fs;
    memset(&fs, 0, sizeof fs);
    uint32_t first = clarus_lang_count() > 0 ? clarus_lang_at(0)->id : 0;
    param_table(fs.def, first);
    size_t i = 0;
    for (; i < nitems && (strcmp(items[i].word, "lang") == 0 || strcmp(items[i].word, "default") == 0); i++)
        if (items[i].word[0] == 'd')
            default_item(&fs, &items[i]);
    free_fresh(&fs, language != 0 ? language : (uint32_t)fs.def[9], false);
    fs.p[7] = phonemes != 0;
    if (out_rate > 11025)
        fs.p[5] = (int32_t)out_rate;
    if (wideband)
        fs.p[32] = 1;
    for (; i < nitems; i++)
        if (is_step(items[i].word) || !fixed_item(&fs, &items[i]))
            die("a forced run takes no text: \"%s\"", items[i].word);
    clarus_resend cur;
    free_current(&fs, &cur);
    out_rate = cur.rate_hz;
    wideband = cur.wideband;
    clarus_ctl it[64];
    int n = fs.have_L ? clarus_annot_resend(&fs.L, &cur, it, 64) : 0;
    if (n < 0)
        die("the settings cannot be sent: %s", clarus_err_name(n));
    if (n == 0) {                               /* told only what it is not told unasked */
        put(e, CLARUS_C_RATE, cur.rate_hz);
        put(e, CLARUS_C_WIDEBAND, cur.wideband);
        put(e, CLARUS_C_WANT_PHONEMES, cur.want_phonemes);
    }
    if (later_lineage(&fs)) {
        /* Later-lineage engines start at preset 1 and only receive voice parameters that differ
           from preset 1, matching free-run synchronization. */
        static const int vkind[8] = { CLARUS_C_GENDER, CLARUS_C_HEAD, CLARUS_C_PITCH, CLARUS_C_FLUCT,
                                      CLARUS_C_ROUGH, CLARUS_C_BREATH, CLARUS_C_SPEED, CLARUS_C_VOLUME };
        for (int k = 0; k < 8; k++)
            if (cur.voice[k] != fs.sent.voice[k])
                send_one(e, vkind[k], cur.voice[k]);
    }
    for (int k = 0; k < n; k++)
        if (clarus_core_put_ctl(e, &it[k]) != 0)
            die("setting %d: refused", it[k].kind);
}

#ifndef CLARUS_STAGE_FEATURES
#define CLARUS_STAGE_FEATURES 0
#endif

int main(int argc, char **argv)
{
    const char *tag = NULL, *f_seg = NULL, *f_pts = NULL, *f_frm = NULL, *f_ev = NULL, *f_rep = NULL;
    const char *o_frm = NULL, *o_ev = NULL, *o_hold = NULL, *o_seg = NULL, *o_cut = NULL;
    const char *o_l3 = NULL, *o_l5 = NULL, *o_feat = NULL, *o_height = NULL, *o_phones = NULL, *o_wave = NULL, *session = NULL;
    const char *f_cls = NULL;
    int phonemes = 1, which_pts = 0;    /* 0 both, 1 F0 alone, 2 the others alone */
    bool free_d = false;
    char *text = NULL;
    size_t ntext = 0;

    if (CLARUS_STAGE_FEATURES)
        prog = "clarus-feat";
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) usage();
        if (v != NULL && strcmp(a, "-L") == 0) { tag = v; i++; continue; }
        if (v != NULL && strcmp(a, "--period") == 0) { period = (int32_t)number(v, a); i++; continue; }
        if (v != NULL && strcmp(a, "--out-rate") == 0) { out_rate = number(v, a); i++; continue; }
        if (strcmp(a, "--wideband") == 0) { wideband = 1; continue; }
        if (v != NULL && strcmp(a, "--phonemes") == 0) { phonemes = (int)number(v, a); i++; continue; }
        if (v != NULL && strcmp(a, "--session") == 0) { session = v; i++; continue; }
        if (v != NULL && strcmp(a, "-o") == 0) { o_ev = v; i++; continue; }
        if (v != NULL && strcmp(a, "-w") == 0) { o_wave = v; i++; continue; }
        if (v != NULL && strcmp(a, "--classes") == 0) { f_cls = v; i++; continue; }
        if (session_option(argc, argv, &i)) continue;
        if (v != NULL && strcmp(a, "--free") == 0) {
            if (strcmp(v, "D") != 0)
                die("--free %s: only D can be left free in a forced plan", v);
            free_d = true;
            i++;
            continue;
        }
        if (a[0] != '-' || strcmp(a, "--") == 0) {     /* the text */
            int j = a[0] == '-' ? i + 1 : i;
            for (; j < argc; j++) {
                size_t n = strlen(argv[j]);
                text = xrealloc(text, ntext + n + 2);
                if (ntext != 0)
                    text[ntext++] = ' ';
                memcpy(text + ntext, argv[j], n);
                ntext += n;
                text[ntext] = 0;
            }
            break;
        }
        if (v == NULL || (strcmp(a, "--force") != 0 && strcmp(a, "--emit") != 0))
            usage();
        const char *eq = strchr(v, '=');
        if (eq == NULL)
            usage();
        size_t n = (size_t)(eq - v);
        bool force = a[2] == 'f';
        const char **dst = NULL;
#define IS(name) (n == strlen(name) && strncmp(v, name, n) == 0)
        if (force && IS("L2")) dst = &f_rep;
        else if (force && (IS("L3") || IS("D"))) dst = &f_seg;
        else if (force && IS("C")) { dst = &f_seg; free_d = true; }
        else if (force && IS("L5")) { dst = &f_pts; which_pts = 0; }
        else if (force && IS("E")) { dst = &f_pts; which_pts = 1; }
        else if (force && IS("F")) { dst = &f_pts; which_pts = 2; }
        else if (force && IS("L6")) dst = &f_frm;
        else if (force && IS("LE")) dst = &f_ev;
        else if (!force && IS("L3")) dst = &o_l3;
        else if (!force && IS("L5")) dst = &o_l5;
        else if (!force && IS("L6")) dst = &o_frm;
        else if (!force && IS("LE")) dst = &o_ev;
        else if (!force && IS("features")) dst = &o_feat;
        else if (!force && IS("phones")) dst = &o_phones;
        else if (!force && IS("heights")) dst = &o_height;
        else if (!force && IS("holds")) dst = &o_hold;
        else if (!force && IS("segs")) dst = &o_seg;
        else if (!force && IS("cuts")) dst = &o_cut;
#undef IS
        if (dst == NULL)
            die("%s %s: not a level this program %s", a, v, force ? "forces" : "emits");
        *dst = eq + 1;
        i++;
    }
    bool forced = f_seg != NULL;
    if (o_phones != NULL && forced)
        die("--emit phones requires a live segment plan");
#ifndef CLARUS_TRACE_SEGMENTS
    if (o_phones != NULL)
        die("--emit phones requires a rule VM stage build");
#endif
    if (CLARUS_STAGE_FEATURES) {
        if (f_seg == NULL || f_pts == NULL)
            die("the features are made from a forced run: --force L3=SEGMENTS --force L5=STREAMS");
        if (o_feat == NULL)
            o_feat = "-";
    }
    if (!forced && f_cls != NULL)
        die("--classes gives the words of a forced plan their class (--force L3)");
    if (!forced && (f_pts != NULL || f_frm != NULL || f_ev != NULL || f_rep != NULL || free_d))
        die("a level after L3 is forced only with the plan's segment file (--force L3)");
    if (f_rep != NULL && (f_pts != NULL || f_frm != NULL || f_ev != NULL || free_d))
        die("--force L2 runs realisation natively and cannot be combined with forced later levels");
    if (forced && (session != NULL || text != NULL || nopt_steps != 0))
        die("a forced run takes no text");
    if (session != NULL) {
        options_to_items(NULL);
        if (nitems != 0)
            die("a session is given by a file or by options, not both");
        read_session(session);
    } else {
        options_to_items(tag);
        if (text != NULL)
            add_item("text", text, true);
    }

    clarus_arena *a;
    /* At most 4 GiB, or 1 GiB where a size_t has 32 bits (a shift by 32 would be undefined). */
    if (clarus_arena_create(&a, (size_t)1 << 20, (size_t)1 << (sizeof(size_t) > 4 ? 32 : 30)) != 0)
        die("no arena");
    clarus_langdata L;
    memset(&L, 0, sizeof L);
    uint32_t language = tag != NULL ? language_of(tag) : 0;
    if (language != 0) {
        const clarus_lang *lg = clarus_lang_find(language);
        if (clarus_langdata_open(&L, lg->pack, *lg->pack_size, clarus_feat_schema_at, NULL) != 0)
            die("%s: the language's data cannot be opened", tag);
        R.L = &L;
    }
    /* Default to the language's own frame period (5 ms standard, 1 ms for later-lineage languages)
       so forced 1 ms frame traces are not sampled every fifth row. */
    if (period <= 0)
        period = L.inv.facts != NULL && L.inv.facts->period_ms != 0 ? L.inv.facts->period_ms : 5;
    clarus_force force;
    memset(&force, 0, sizeof force);
    force.period_ms = period;
    if (forced) {
        read_segments(f_seg);
        if (f_pts != NULL) {
            read_streams(f_pts);
            index_points();
        }
        if (f_frm != NULL)
            read_frames(f_frm);
        if (f_ev != NULL)
            read_events(f_ev);
        if (f_frm == NULL)
            for (size_t k = 0; k < nseg; k++)
                if (segs[k].utt > nutt)
                    nutt = segs[k].utt;
        if (f_rep != NULL) {
            if (language == 0)
                die("--force L2 needs the language (-L TAG): phonemes are read by their symbols");
            read_units(f_seg, f_rep, &L, a);
            force.unit = f_plan;
        } else {
            read_plans(f_seg, language != 0 ? &L : NULL, a);
            force.plan = f_plan;
            R.forced_files = true;
        }
        if (f_cls != NULL)
            read_classes(f_cls);
        force_f0 =f_pts != NULL && which_pts != 2;
        force_targets = f_pts != NULL && which_pts != 1;
        if (force_f0)
            force.f0 = f_f0;
        if (force_targets)
            force.targets = f_targets;
        if (f_frm != NULL)
            force.setup = f_setup;
        if (f_ev != NULL) {
            force.marks = f_marks;
            force.reply = f_reply;
        }
        if (free_d)
            force.free |= CLARUS_FREE_TIMING;
    }
    clarus_tap tap;
    memset(&tap, 0, sizeof tap);
    tap.synth = t_synth;
    tap.point = t_point;
    tap.segment = t_segment;
    if (o_feat != NULL || o_height != NULL || o_phones != NULL)
        tap.features = t_features;

    R.events = o_ev != NULL ? xopen(o_ev, "wb") : NULL;
    R.holds = o_hold != NULL ? xopen(o_hold, "wb") : NULL;
    R.segrep = o_seg != NULL ? xopen(o_seg, "wb") : NULL;
    R.cuts = o_cut != NULL ? xopen(o_cut, "wb") : NULL;
    R.segfile = o_l3 != NULL ? xopen(o_l3, "wb") : NULL;
    R.streams = o_l5 != NULL ? xopen(o_l5, "wb") : NULL;
    R.feats = o_feat == NULL ? NULL : strcmp(o_feat, "-") == 0 ? stdout : xopen(o_feat, "wb");
    if (o_phones != NULL) {
        int n = 0;
        const clarus_featdef *d = clarus_feat_schema(CLARUS_FS_REALISE, &n);
        R.phones = xopen(o_phones, "wb");
        fputs("utt\tstretch\tphone\tfirst_seg\tkind\tdecision\trecord", R.phones);
        for (int k = 0; k < n; k++)
            fprintf(R.phones, "\t%s", d[k].name);
        fputc('\n', R.phones);
    }
    R.heights = o_height == NULL ? NULL : xopen(o_height, "wb");
#ifdef _WIN32
    if (R.feats == stdout)
        _setmode(_fileno(stdout), _O_BINARY); /* as the files are written: byte for byte */
#endif
    R.wave_path = o_wave;
    if (R.segfile != NULL)
        clarus_lv_segments_header(R.segfile);
    if (R.streams != NULL)
        clarus_lv_streams_header(R.streams);
    if (R.feats != NULL)
        feature_header(R.feats);
    if (R.heights != NULL)
        height_header(R.heights);

    clarus_core_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.language = language;
    cfg.sink = sink;
    cfg.force = forced ? &force : NULL;
    cfg.tap = &tap;
    clarus_core *e = NULL;
    int rc;
    if (forced) {
        if ((rc = clarus_core_create(&cfg, &e)) != 0)
            die("clarus_core_create: %s", clarus_err_name(rc));
        if (nitems > (tag != NULL ? 1u : 0u)) {
            forced_settings(e, language, phonemes);
        } else {
            put(e, CLARUS_C_RATE, out_rate > 11025 ? (int32_t)out_rate : 11025);
            put(e, CLARUS_C_WIDEBAND, wideband);
            put(e, CLARUS_C_WANT_PHONEMES, phonemes);
        }
        for (R.utt = 1; R.utt <= (uint32_t)(nutt > 0 ? nutt : 1); R.utt++) {
            begin_utterance();
            if ((rc = clarus_core_commit(e, 0)) != 0)
                die("utterance %u: %s", R.utt, clarus_err_name(rc));
        }
        if (next_plan != nplan)
            die("%zu stretches of the file were never asked for", nplan - next_plan);
    } else {
        R.utt = 1;
        run_items(&e, &cfg, phonemes);
    }
    clarus_core_destroy(e);

    if (o_frm != NULL) {
        FILE *f = xopen(o_frm, "wb");
        frames_write(f);
        fclose(f);
    } else {
        frames_write(NULL);
    }
    free(text);
    if (R.events != NULL) fclose(R.events);
    if (R.holds != NULL) fclose(R.holds);
    if (R.segrep != NULL) fclose(R.segrep);
    if (R.cuts != NULL) fclose(R.cuts);
    if (R.segfile != NULL) fclose(R.segfile);
    if (R.streams != NULL) fclose(R.streams);
    if (R.feats != NULL && R.feats != stdout) fclose(R.feats);
    if (R.phones != NULL) fclose(R.phones);
    if (R.heights != NULL) fclose(R.heights);
    if (R.feats == stdout) fflush(stdout);
    clarus_arena_destroy(a);
    return 0;
}
