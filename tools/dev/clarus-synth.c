/*
 * clarus-synth -- standalone frame player and test frame-file generator.
 *
 * Plays a frame file through the synthesiser (create; configure with the header settings;
 * set_volume with the header volume; then play each body line in order) and writes the delivered
 * samples.
 *
 *   clarus-synth [-o WAV] [--raw32 FILE] [--emit FILE] [--split] [--check] [-v] FRAMES
 *       -o, --output FILE   16-bit mono WAV at rate SR (low 16 bits of each sample, wrapped);
 *                           - is standard output
 *       --raw32 FILE        delivered samples as signed 32-bit little-endian, headerless
 *       --emit FILE         re-emit frame file with computed frame, offset, and length columns
 *       --split             with -o: start a new WAV at each `# utterance=' line after the first,
 *                           named FILE, then FILE with .2 before its extension, and so on
 *       --check             exit with status 4 if the input frame, offset, or length columns differ
 *                           from those computed in this run
 *       -v, --verbose       print a summary to standard error
 *       status              0 on success; 1 on I/O error; 2 on invalid CLI arguments or malformed
 *                           frame input / out-of-range synthesiser parameters (clarus-synth refuses
 *                           what the library clamps in clarus_synth_cfg_check and
 *                           clarus_synth_frame_check); 4 on --check mismatch. Nothing is written unless
 *                           the whole file plays cleanly.
 *       FRAMES              frame file; - reads standard input
 *
 *   clarus-synth --gen SEED[:PROFILE] [-n FRAMES] > FILE
 *       writes a deterministic synthetic frame file covering the synthesiser parameter domain,
 *       with configures, opens, closes, creates, and volume changes scattered throughout.
 *       PROFILE is speech, edge, wild, or slow (default chosen from SEED). Produces identical
 *       output on every machine and stamps `# clarus=1' as commentary.
 *
 * Implemented with its own strict parser rather than src/levels/ so --check and validation tests
 * strictly verify formatting and domain bounds without clamping, depending only on base, seam,
 * and synth (docs/DESIGN.md).
 *
 * Not installed.
 */
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/base.h"
#include "seam/frame.h"
#include "synth/synth.h"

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


#define PROG "clarus-synth"

enum { ST_OK = 0, ST_IO = 1, ST_USAGE = 2, ST_CHECK = 4 };

static const char *const setting_name[10] = {
    "SR", "NF", "RS", "GV", "GH", "GF", "G0", "OS", "time_scale", "volume"
};
static const char format_name[] = "clarus-frames/1";

/* ---- small things ---------------------------------------------------------------------------- */

typedef struct text {
    char  *p;
    size_t n, cap;
    bool   failed;
} text;

static void text_add(text *t, const char *s, size_t len)
{
    if (t->failed)
        return;
    if (t->n + len + 1 > t->cap) {
        size_t cap = t->cap ? t->cap : 4096;
        char *np;
        while (cap < t->n + len + 1)
            cap *= 2;
        np = realloc(t->p, cap);
        if (np == NULL) {
            t->failed = true;
            return;
        }
        t->p = np;
        t->cap = cap;
    }
    memcpy(t->p + t->n, s, len);
    t->n += len;
    t->p[t->n] = '\0';
}

static void text_printf(text *t, const char *fmt, ...)
{
    char tmp[128];
    va_list ap;
    int k;

    va_start(ap, fmt);
    k = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (k > 0)
        text_add(t, tmp, (size_t)k < sizeof tmp ? (size_t)k : sizeof tmp - 1);
}

static bool is_blank(const char *s, size_t len)
{
    for (size_t i = 0; i < len; i++)
        if (s[i] != ' ' && s[i] != '\t')
            return false;
    return true;
}

/* A whole decimal number that fits 32 bits: an optional `-', then digits and nothing else. */
static bool parse_i32(const char *s, size_t len, int32_t *out)
{
    bool neg = false;
    int64_t v = 0;
    size_t i = 0;

    if (len > 0 && s[0] == '-') {
        neg = true;
        i = 1;
    }
    if (i == len)
        return false;
    for (; i < len; i++) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        v = v * 10 + (s[i] - '0');
        if (v > (int64_t)INT32_MAX + 1)
            return false;
    }
    if (neg)
        v = -v;
    if (v < INT32_MIN || v > INT32_MAX)
        return false;
    *out = (int32_t)v;
    return true;
}

/* Digits only, fitting in signed 63-bit integer range (max 9223372036854775807). */
static bool parse_count(const char *s, size_t len, int64_t *out)
{
    int64_t v = 0;

    if (len == 0)
        return false;
    for (size_t i = 0; i < len; i++) {
        int d = s[i] - '0';
        if (d < 0 || d > 9 || v > (INT64_MAX - d) / 10)
            return false;
        v = v * 10 + d;
    }
    *out = v;
    return true;
}

static int setting_index(const char *s, size_t len)
{
    for (int i = 0; i < 10; i++)
        if (strlen(setting_name[i]) == len && memcmp(setting_name[i], s, len) == 0)
            return i;
    return -1;
}

static int32_t *cfg_slot(clarus_synth_cfg *c, int i)
{
    switch (i) {
    case 0: return &c->SR;
    case 1: return &c->NF;
    case 2: return &c->RS;
    case 3: return &c->GV;
    case 4: return &c->GH;
    case 5: return &c->GF;
    case 6: return &c->G0;
    case 7: return &c->OS;
    default: return &c->time_scale;
    }
}

/* ---- the player ------------------------------------------------------------------------------ */

typedef struct wave {
    size_t  start;              /* index of its first sample in the output                       */
    int32_t rate;               /* 0 until a sample has been delivered into it                   */
} wave;

typedef struct player {
    const char   *name;         /* the frame file, for messages                                  */
    long          line;
    int           ncols;        /* 62 or 65                                                      */
    bool          want_wave, split, check;

    clarus_synth    *syn;
    clarus_synth_cfg cfg;          /* the nine settings in force                                    */
    bool          configured;   /* false after `# create' until a configure naming all nine      */
    int64_t       frames, offset, since_open;

    int32_t      *out;          /* every delivered sample, in order                              */
    size_t        nout, cap;
    int32_t      *one;          /* one frame's samples                                           */
    size_t        one_cap;
    wave         *waves;
    size_t        nwaves, waves_cap;
    bool          seen_utterance;
    text          emit;

    long          creates, configures, opens;
    int64_t       largest, outside16;
} player;

static int refuse(const player *pl, const char *fmt, ...)
{
    va_list ap;

    if (pl->line >= 0)
        fprintf(stderr, PROG ": %s:%ld: ", pl->name, pl->line);
    else
        fprintf(stderr, PROG ": %s: ", pl->name);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    return ST_USAGE;
}

static int no_memory(void)
{
    fputs(PROG ": out of memory\n", stderr);
    return ST_IO;
}

/* Validate the nine synthesiser configuration settings against frame-format bounds. */
static int settings_check(const player *pl, const clarus_synth_cfg *c)
{
    static const char *const gain[4] = { "GV", "GH", "GF", "G0" };
    const int32_t g[4] = { c->GV, c->GH, c->GF, c->G0 };

    if (c->SR != 8000 && c->SR != 11025)
        return refuse(pl, "setting SR=%d: the sample rate must be 8000 or 11025", c->SR);
    if (c->NF < 1 || c->NF > 8)
        return refuse(pl, "setting NF=%d: the number of formants must be between 1 and 8", c->NF);
    if (c->RS < -32768 || c->RS > 32767)
        return refuse(pl, "setting RS=%d: the seed must lie in -32768..32767", c->RS);
    if (c->time_scale < 0 || c->time_scale > 100000)
        return refuse(pl, "setting time_scale=%d: must lie in 0..100000", c->time_scale);
    for (int i = 0; i < 4; i++)
        if (g[i] < -100000 || g[i] > 100000)
            return refuse(pl, "setting %s=%d: a gain must lie in -100000..100000", gain[i], g[i]);
    if (clarus_synth_cfg_check(c) != 0)
        return refuse(pl, "settings outside the synthesiser's domain");
    return ST_OK;
}

static int new_wave(player *pl)
{
    if (pl->nwaves == pl->waves_cap) {
        size_t cap = pl->waves_cap ? pl->waves_cap * 2 : 8;
        wave *nw = realloc(pl->waves, cap * sizeof *nw);
        if (nw == NULL)
            return no_memory();
        pl->waves = nw;
        pl->waves_cap = cap;
    }
    pl->waves[pl->nwaves].start = pl->nout;
    pl->waves[pl->nwaves].rate = 0;
    pl->nwaves++;
    return ST_OK;
}

static int do_configure(player *pl)
{
    int rc = settings_check(pl, &pl->cfg);

    if (rc != ST_OK)
        return rc;
    if (clarus_synth_configure(pl->syn, &pl->cfg) != 0)
        return refuse(pl, "internal: the synthesiser did not accept the configure");
    pl->configured = true;
    pl->configures++;
    return ST_OK;
}

/* `# configure NAME=VALUE ...': the settings named are replaced, then configure with all nine. */
static int line_configure(player *pl, const char *s, size_t len)
{
    bool named[9] = { false };
    size_t i = 0;

    while (i < len) {
        size_t start, eq;
        int idx;
        int32_t v;

        while (i < len && (s[i] == ' ' || s[i] == '\t'))
            i++;
        if (i == len)
            break;
        start = i;
        while (i < len && s[i] != ' ' && s[i] != '\t')
            i++;
        for (eq = start; eq < i && s[eq] != '='; eq++)
            ;
        if (eq == i)
            return refuse(pl, "configure: expected NAME=VALUE but found \"%.*s\"", (int)(i - start), s + start);
        idx = setting_index(s + start, eq - start);
        if (idx < 0 || idx > 8)
            return refuse(pl, "configure: unknown setting \"%.*s\"", (int)(eq - start), s + start);
        if (named[idx])
            return refuse(pl, "configure: setting %s appears more than once", setting_name[idx]);
        if (!parse_i32(s + eq + 1, i - eq - 1, &v))
            return refuse(pl, "configure: bad value \"%.*s\" for %s (a decimal integer of 32 bits is required)",
                          (int)(i - eq - 1), s + eq + 1, setting_name[idx]);
        named[idx] = true;
        *cfg_slot(&pl->cfg, idx) = v;
    }
    if (!pl->configured)
        for (int k = 0; k < 9; k++)
            if (!named[k])
                return refuse(pl, "configure: after create all nine settings must be given; %s is absent",
                              setting_name[k]);
    return do_configure(pl);
}

static int line_row(player *pl, const char *s, size_t len)
{
    int32_t par[CLARUS_FRAME_N];
    int64_t lead[3] = { 0, 0, 0 };
    static const char *const lead_name[3] = { "frame", "offset", "length" };
    size_t i = 0;
    int pos = -1, n;

    for (int col = 0; col < pl->ncols; col++) {
        size_t start = i;
        const char *what = col < pl->ncols - CLARUS_FRAME_N ? lead_name[col]
                                                         : clarus_frame_name[col - (pl->ncols - CLARUS_FRAME_N)];
        if (col > 0) {
            if (i >= len || s[i] != '\t')
                return refuse(pl, "row too short: %d field(s), %d required", col, pl->ncols);
            start = ++i;
        }
        while (i < len && s[i] != '\t')
            i++;
        if (col < pl->ncols - CLARUS_FRAME_N) {
            if (!parse_count(s + start, i - start, &lead[col]))
                return refuse(pl, "column %s: \"%.*s\" is not an unsigned decimal integer", what, (int)(i - start), s + start);
        } else if (!parse_i32(s + start, i - start, &par[col - (pl->ncols - CLARUS_FRAME_N)])) {
            return refuse(pl, "column %s: \"%.*s\" is not a decimal integer of 32 bits", what,
                          (int)(i - start), s + start);
        }
    }
    /* One tab at the very end of a row is let pass, and nothing else (found by trying). */
    if (i < len && !(i + 1 == len && s[i] == '\t'))
        return refuse(pl, "row too long: more than %d fields", pl->ncols);

    if (!clarus_synth_is_open(pl->syn))
        return refuse(pl, "frame row while the synthesiser is closed (no open is in force)");
    if (clarus_synth_frame_check(&pl->cfg, par, pl->since_open, &pos) != 0) {
        int32_t v = par[pos];
        switch (pos) {
        case CLARUS_P_UI:
            if (v < 0)
                return refuse(pl, "UI=%d is outside the domain: negative", v);
            return refuse(pl, "UI=%d is outside the domain: UI*time_scale*SR exceeds 2147483647", v);
        case CLARUS_P_F0:
            return refuse(pl, "F0=%d is outside the domain: must be 0 or 20..10000", v);
        case CLARUS_P_OQ: case CLARUS_P_DI:
            return refuse(pl, "%s=%d is outside the domain: must be 0..100", clarus_frame_name[pos], v);
        case CLARUS_P_TL:
            return refuse(pl, "TL=%d is outside the domain: negative", v);
        case CLARUS_P_FL:
            if (v < 0 || v > 32767)
                return refuse(pl, "FL=%d is outside the domain: must be 0..32767", v);
            return refuse(pl, "FL=%d is outside the domain: flutter is defined only while at most 821217 samples "
                              "of the run precede the row, and %" PRId64 " do", v, pl->since_open);
        default:
            return refuse(pl, "%s=%d is outside the domain: an amplitude must lie in -100000..100000", clarus_frame_name[pos], v);
        }
    }

    n = clarus_synth_frame(pl->syn, par, pl->one, pl->one_cap);
    if (n < 0)
        return refuse(pl, "internal: frame not synthesised (%s)", clarus_err_name(n));
    if (n != clarus_synth_frame_len(&pl->cfg, par[CLARUS_P_UI]))
        return refuse(pl, "internal: %d samples delivered where %d were due",
                      n, clarus_synth_frame_len(&pl->cfg, par[CLARUS_P_UI]));

    if (pl->check && (lead[0] != pl->frames || lead[1] != pl->offset || lead[2] != n)) {
        fprintf(stderr, PROG ": %s:%ld: --check: the row's leading columns are frame=%" PRId64 " offset=%" PRId64
                        " length=%" PRId64 ", and playing gives frame=%" PRId64 " offset=%" PRId64 " length=%d\n",
                pl->name, pl->line, lead[0], lead[1], lead[2], pl->frames, pl->offset, n);
        return ST_CHECK;
    }

    if (n > 0) {
        wave *w = &pl->waves[pl->nwaves - 1];
        if (w->rate == 0)
            w->rate = pl->cfg.SR;
        else if (w->rate != pl->cfg.SR && pl->want_wave)
            return refuse(pl, "one wave cannot hold samples at two rates (%d Hz, then %d Hz): ask for --raw32, "
                              "or for --split when the rate changes between utterances", w->rate, pl->cfg.SR);
        if (pl->nout + (size_t)n > pl->cap) {
            size_t cap = pl->cap ? pl->cap : 65536;
            int32_t *np;
            while (cap < pl->nout + (size_t)n)
                cap *= 2;
            np = realloc(pl->out, cap * sizeof *np);
            if (np == NULL)
                return no_memory();
            pl->out = np;
            pl->cap = cap;
        }
        memcpy(pl->out + pl->nout, pl->one, (size_t)n * sizeof *pl->one);
        pl->nout += (size_t)n;
        for (int k = 0; k < n; k++) {
            int64_t mag = pl->one[k] < 0 ? -(int64_t)pl->one[k] : (int64_t)pl->one[k];
            if (mag > pl->largest)
                pl->largest = mag;
            if (pl->one[k] < -32768 || pl->one[k] > 32767)
                pl->outside16++;
        }
    }

    text_printf(&pl->emit, "%" PRId64 "\t%" PRId64 "\t%d", pl->frames, pl->offset, n);
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        text_printf(&pl->emit, "\t%d", par[p]);
    text_add(&pl->emit, "\n", 1);

    pl->frames++;
    pl->offset += n;
    pl->since_open += n;
    return ST_OK;
}

/* A body line that begins with `#'. */
static int line_call(player *pl, const char *s, size_t len)
{
    size_t i = 1;
    const char *w;
    size_t wl;

    if (len >= 2 && s[1] == '#')
        return ST_OK;                                   /* `## anything': a comment */
    while (i < len && (s[i] == ' ' || s[i] == '\t'))
        i++;
    w = s + i;
    wl = len - i;

    if (wl == 4 && memcmp(w, "open", 4) == 0) {
        if (clarus_synth_is_open(pl->syn))
            return refuse(pl, "open while the synthesiser is already open");
        if (!pl->configured)
            return refuse(pl, "open before the new synthesiser (create) has had its configure");
        if (clarus_synth_open(pl->syn) != 0)
            return refuse(pl, "internal: the synthesiser did not accept the open");
        pl->opens++;
        pl->since_open = 0;
        return ST_OK;
    }
    if (wl == 5 && memcmp(w, "close", 5) == 0) {
        (void)clarus_synth_close(pl->syn);                 /* closing a closed synthesiser is let pass */
        return ST_OK;
    }
    if (wl == 6 && memcmp(w, "create", 6) == 0) {
        clarus_synth *fresh = NULL;
        if (clarus_synth_create(&fresh) != 0)
            return no_memory();
        clarus_synth_destroy(pl->syn);
        pl->syn = fresh;
        pl->configured = false;
        pl->creates++;
        return ST_OK;
    }
    if (wl >= 7 && memcmp(w, "volume=", 7) == 0) {
        int32_t v;
        if (!parse_i32(w + 7, wl - 7, &v))
            return refuse(pl, "volume: \"%.*s\" is not a decimal integer of 32 bits", (int)(wl - 7), w + 7);
        clarus_synth_set_volume(pl->syn, v);
        return ST_OK;
    }
    if (wl >= 10 && memcmp(w, "utterance=", 10) == 0) {
        size_t e = 10;
        int64_t k = 0;
        while (e < wl && w[e] != ' ' && w[e] != '\t')
            e++;
        if (!parse_count(w + 10, e - 10, &k) || k < 1 || k > INT32_MAX)
            return refuse(pl, "utterance: \"%.*s\" is not a number in 1..2147483647", (int)(e - 10), w + 10);
        if (pl->split && pl->seen_utterance) {
            int rc = new_wave(pl);
            if (rc != ST_OK)
                return rc;
        }
        pl->seen_utterance = true;
        return ST_OK;
    }
    if (wl >= 9 && memcmp(w, "configure", 9) == 0 && (wl == 9 || w[9] == ' ' || w[9] == '\t'))
        return line_configure(pl, w + 9, wl - 9);

    return refuse(pl, "unrecognised line \"%.*s\" (the body allows # open, # close, # create, # volume=N, "
                      "# configure [NAME=VALUE ...], # utterance=K and ## comments)",
                  (int)len, s);
}

/* The header row: the 62 names in order, with or without frame, offset and length before them. */
static int header_columns(const char *s, size_t len)
{
    static const char *const lead[3] = { "frame", "offset", "length" };
    size_t i = 0;
    int col = 0, skip = 0;

    for (;;) {
        size_t start = i;
        const char *want;

        while (i < len && s[i] != '\t')
            i++;
        if (col == 0 && i - start == 5 && memcmp(s, "frame", 5) == 0)
            skip = 3;
        if (col >= skip + CLARUS_FRAME_N)
            return -1;
        want = col < skip ? lead[col] : clarus_frame_name[col - skip];
        if (strlen(want) != i - start || memcmp(want, s + start, i - start) != 0)
            return -1;
        col++;
        if (i == len)
            break;
        i++;
    }
    return col == skip + CLARUS_FRAME_N ? col : -1;
}

static int play(player *pl, const char *data, size_t size)
{
    bool in_head = true, have[10] = { false };
    int32_t head[10] = { 0 };
    size_t at = 0;
    int rc;

    pl->line = 0;
    if ((rc = new_wave(pl)) != ST_OK)
        return rc;
    while (at < size) {
        const char *s = data + at;
        const char *nl = memchr(s, '\n', size - at);
        size_t len = nl != NULL ? (size_t)(nl - s) : size - at;

        at += len + (nl != NULL ? 1 : 0);
        if (len > 0 && s[len - 1] == '\r')
            len--;
        pl->line++;

        if (is_blank(s, len)) {
            text_add(&pl->emit, s, len);
            text_add(&pl->emit, "\n", 1);
            continue;
        }
        if (in_head && s[0] == '#') {
            /* `# NAME=VALUE': one of the ten settings, the format's name, or commentary. */
            size_t i = 1, eq;
            while (i < len && (s[i] == ' ' || s[i] == '\t'))
                i++;
            for (eq = i; eq < len && s[eq] != '='; eq++)
                ;
            if (eq < len) {
                int idx = setting_index(s + i, eq - i);
                if (idx >= 0) {
                    if (have[idx])
                        return refuse(pl, "head: setting %s appears more than once", setting_name[idx]);
                    if (!parse_i32(s + eq + 1, len - eq - 1, &head[idx]))
                        return refuse(pl, "head: bad value \"%.*s\" for %s (a decimal integer of 32 bits is required)",
                                      (int)(len - eq - 1), s + eq + 1, setting_name[idx]);
                    have[idx] = true;
                } else if (eq - i == 6 && memcmp(s + i, "format", 6) == 0) {
                    if (len - eq - 1 != strlen(format_name) || memcmp(s + eq + 1, format_name, len - eq - 1) != 0)
                        return refuse(pl, "head: format \"%.*s\" is not supported (expected %s)",
                                      (int)(len - eq - 1), s + eq + 1, format_name);
                }
            }
            text_add(&pl->emit, s, len);
            text_add(&pl->emit, "\n", 1);
            continue;
        }
        if (in_head) {
            long row_line = pl->line;

            pl->ncols = header_columns(s, len);
            if (pl->ncols < 0)
                return refuse(pl, "bad header row: expected the 62 parameter names in their order, separated "
                                  "by tabs, optionally preceded by frame, offset, length");
            pl->line = -1;
            for (int i = 0; i < 10; i++)
                if (!have[i])
                    return refuse(pl, "head: %s is missing (the head must give the nine settings and volume)",
                                      setting_name[i]);
            if (pl->check && pl->ncols == CLARUS_FRAME_N)
                return refuse(pl, "--check needs the frame, offset and length columns, and this file has none");
            for (int i = 0; i < 9; i++)
                *cfg_slot(&pl->cfg, i) = head[i];
            pl->line = 0;
            if ((rc = do_configure(pl)) != ST_OK)
                return rc;
            clarus_synth_set_volume(pl->syn, head[9]);
            pl->line = row_line;
            if (pl->ncols == CLARUS_FRAME_N)
                text_add(&pl->emit, "frame\toffset\tlength\t", 20);
            text_add(&pl->emit, s, len);
            text_add(&pl->emit, "\n", 1);
            in_head = false;
            continue;
        }
        if (s[0] == '#') {
            if ((rc = line_call(pl, s, len)) != ST_OK)
                return rc;
            text_add(&pl->emit, s, len);
            text_add(&pl->emit, "\n", 1);
            continue;
        }
        if ((rc = line_row(pl, s, len)) != ST_OK)
            return rc;
    }
    if (in_head) {
        pl->line = -1;
        return refuse(pl, "no header row found");
    }
    if (pl->emit.failed)
        return no_memory();
    return ST_OK;
}

/* ---- output ---------------------------------------------------------------------------------- */

static void put_le(unsigned char *b, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        b[i] = (unsigned char)(v >> (8 * i));
}

static FILE *out_open(const char *path)
{
    if (strcmp(path, "-") == 0) {
        binary_stream(stdout);
        return stdout;
    }
    return fopen(path, "wb");
}

static int out_close(FILE *f, const char *path)
{
    int bad = ferror(f);

    if (f == stdout)
        bad |= fflush(f) != 0;
    else
        bad |= fclose(f) != 0;
    if (bad) {
        fprintf(stderr, PROG ": cannot write %s\n", path);
        return ST_IO;
    }
    return ST_OK;
}

static int cannot_write(const char *path)
{
    fprintf(stderr, PROG ": cannot write %s\n", path);
    return ST_IO;
}

/* A canonical 44-byte header and the low sixteen bits of each value, little-endian. */
static int write_wave(const char *path, const int32_t *v, size_t n, int32_t rate)
{
    unsigned char h[44], b[2];
    FILE *f = out_open(path);

    if (f == NULL)
        return cannot_write(path);
    memcpy(h, "RIFF", 4);
    put_le(h + 4, (uint32_t)(36 + 2 * n), 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le(h + 16, 16, 4);
    put_le(h + 20, 1, 2);
    put_le(h + 22, 1, 2);
    put_le(h + 24, (uint32_t)rate, 4);
    put_le(h + 28, (uint32_t)rate * 2, 4);
    put_le(h + 32, 2, 2);
    put_le(h + 34, 16, 2);
    memcpy(h + 36, "data", 4);
    put_le(h + 40, (uint32_t)(2 * n), 4);
    fwrite(h, 1, sizeof h, f);
    for (size_t i = 0; i < n; i++) {
        put_le(b, (uint16_t)clarus_wrap16(v[i]), 2);
        fwrite(b, 1, 2, f);
    }
    return out_close(f, path);
}

static int write_raw32(const char *path, const int32_t *v, size_t n)
{
    unsigned char b[4];
    FILE *f = out_open(path);

    if (f == NULL)
        return cannot_write(path);
    for (size_t i = 0; i < n; i++) {
        put_le(b, (uint32_t)v[i], 4);
        fwrite(b, 1, 4, f);
    }
    return out_close(f, path);
}

/* The name of wave k (from 1) of a split run: FILE, then .k before the extension of its last
   component; a name that only begins with a dot has no extension (found by trying). */
static char *split_name(const char *path, size_t k)
{
    size_t len = strlen(path);
    char *out = malloc(len + 32);
    const char *base = strrchr(path, '/');
    const char *dot;

    if (out == NULL)
        return NULL;
    base = base != NULL ? base + 1 : path;
    dot = strrchr(base, '.');
    if (k <= 1)
        memcpy(out, path, len + 1);
    else if (dot == NULL || dot == base)
        snprintf(out, len + 32, "%s.%zu", path, k);
    else
        snprintf(out, len + 32, "%.*s.%zu%s", (int)(dot - path), path, k, dot);
    return out;
}

/* ---- the writer of frame files (--gen) ------------------------------------------------------- */

typedef struct rng {
    uint64_t s;
} rng;

static uint64_t rng_next(rng *r)                /* splitmix64 */
{
    uint64_t z = (r->s += UINT64_C(0x9E3779B97F4A7C15));

    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

/* A whole number from lo to hi, both included. */
static int32_t rnd(rng *r, int64_t lo, int64_t hi)
{
    uint64_t span = (uint64_t)(hi - lo) + 1;

    return (int32_t)(lo + (int64_t)(rng_next(r) % span));
}

static bool chance(rng *r, int per_thousand)
{
    return (int)(rng_next(r) % 1000) < per_thousand;
}

#define PICK(r, set) ((set)[rng_next(r) % CLARUS_COUNT(set)])

typedef enum profile { PR_SPEECH = 0, PR_EDGE, PR_WILD, PR_SLOW, PR_N } profile;
static const char *const profile_name[PR_N] = { "speech", "edge", "wild", "slow" };

typedef enum seg_kind {
    K_VOICED = 0, K_BREATHY, K_ASPIRATED, K_FRICATIVE, K_VOICED_FRIC, K_SILENT, K_NO_PITCH, K_NO_AV,
    K_MIXED, K_N
} seg_kind;

typedef struct gen {
    rng           r;
    profile       pr;
    clarus_synth_cfg cfg;
    int32_t       volume;
    int32_t       f[CLARUS_FRAME_N];
    int           seg_left;
    seg_kind      kind;
    bool          nasal_off, trach_off;
    bool          one_ms;               /* a file of one-millisecond frames throughout           */
    bool          lead;                 /* write the three leading columns                       */
    bool          open;
    int64_t       frames, offset, since_open;
    int           utterance;
} gen;

static const int32_t odd32[] = { INT32_MIN, INT32_MIN + 1, -100001, -32769, -1, 0, 1, 32768, 100001, INT32_MAX - 1, INT32_MAX };

static int32_t gen_freq(gen *g, int k)          /* k: 0..7 a formant, 8 the nasal pair, 9 the tracheal */
{
    static const int32_t lo[10] = { 180, 500, 1300, 2400, 3300, 4000, 4300, 4600, 200, 300 };
    static const int32_t hi[10] = { 1000, 2600, 3600, 4500, 5000, 5000, 5000, 5000, 3000, 3000 };
    static const int32_t edges[] = { -1, 0, 1, 9, 10, 11, 100, 540, 1434, 2000, 2566, 3992, 3999, 4000, 4001,
                                     4008, 4999, 5000, 5001, 9999 };
    rng *r = &g->r;

    switch (g->pr) {
    case PR_SPEECH: case PR_SLOW:
        return chance(r, 30) ? rnd(r, -200, 6000) : rnd(r, lo[k], hi[k]);
    case PR_EDGE:
        return chance(r, 500) ? PICK(r, edges) : chance(r, 200) ? PICK(r, odd32) : rnd(r, 0, 5200);
    default:
        return chance(r, 600) ? rnd(r, -100, 5500) : chance(r, 500) ? rnd(r, INT32_MIN, INT32_MAX) : PICK(r, edges);
    }
}

static int32_t gen_bw(gen *g, bool parallel)
{
    static const int32_t edges[] = { -1, 0, 1, 9, 10, 11, 60, 716, 2554, 3999, 4000, 4001, 9999 };
    rng *r = &g->r;

    switch (g->pr) {
    case PR_SPEECH: case PR_SLOW:
        return chance(r, 30) ? rnd(r, -100, 4500) : parallel ? rnd(r, 50, 600) : rnd(r, 30, 400);
    case PR_EDGE:
        return chance(r, 500) ? PICK(r, edges) : chance(r, 200) ? PICK(r, odd32) : rnd(r, 0, 4200);
    default:
        return chance(r, 600) ? rnd(r, -100, 4500) : chance(r, 500) ? rnd(r, INT32_MIN, INT32_MAX) : PICK(r, edges);
    }
}

/* A level that is not nought. `typ_lo..typ_hi` is where speech has it. */
static int32_t gen_level(gen *g, int32_t typ_lo, int32_t typ_hi)
{
    static const int32_t edges[] = { -100000, -121, -50, -1, 1, 2, 20, 40, 55, 56, 58, 59, 60, 65, 78, 79, 80,
                                     99, 100, 120, 121, 122, 200, 100000 };
    rng *r = &g->r;
    int32_t v;

    switch (g->pr) {
    case PR_SPEECH: case PR_SLOW:
        v = chance(r, 40) ? rnd(r, -20, 140) : rnd(r, typ_lo, typ_hi);
        break;
    case PR_EDGE:
        v = chance(r, 500) ? PICK(r, edges) : rnd(r, -10, 135);
        break;
    default:
        v = chance(r, 700) ? rnd(r, -30, 150) : chance(r, 500) ? rnd(r, -100000, 100000) : PICK(r, edges);
        break;
    }
    return v != 0 ? v : 1;
}

static int32_t gen_f0(gen *g)
{
    static const int32_t edges[] = { 20, 21, 35, 100, 413, 500, 733, 1000, 1044, 1325, 2500, 4525, 5000, 9999, 10000 };
    rng *r = &g->r;

    switch (g->pr) {
    case PR_SPEECH:
        return chance(r, 30) ? rnd(r, 20, 10000) : rnd(r, 500, 3500);
    case PR_SLOW:
        return chance(r, 100) ? rnd(r, 20, 10000) : rnd(r, 20, 700);
    case PR_EDGE:
        return chance(r, 500) ? PICK(r, edges) : rnd(r, 20, 10000);
    default:
        return chance(r, 500) ? rnd(r, 20, 1500) : chance(r, 800) ? rnd(r, 20, 10000) : PICK(r, edges);
    }
}

static int32_t gen_oq(gen *g)
{
    static const int32_t edges[] = { 0, 1, 2, 18, 50, 56, 98, 99, 100 };
    rng *r = &g->r;

    if (g->pr == PR_SPEECH || g->pr == PR_SLOW)
        return chance(r, 50) ? rnd(r, 0, 100) : rnd(r, 18, 100);
    return chance(r, 400) ? PICK(r, edges) : rnd(r, 0, 100);
}

static int32_t gen_tl(gen *g)
{
    static const int32_t edges[] = { 0, 0, 0, 1, 2, 12, 13, 15, 16, 20, 21, 23, 25, 32, 33, 34, 35, 36, 41, 50, 70,
                                     1000000, INT32_MAX };
    rng *r = &g->r;

    if (g->pr == PR_SPEECH || g->pr == PR_SLOW)
        return chance(r, 300) ? 0 : chance(r, 50) ? PICK(r, edges) : rnd(r, 1, 35);
    return chance(r, 400) ? PICK(r, edges) : chance(r, 300) ? 0 : rnd(r, 0, 40);
}

static int32_t gen_fl(gen *g)
{
    static const int32_t edges[] = { 1, 2, 50, 100, 5000, 10000, 16384, 32766, 32767 };
    rng *r = &g->r;

    if (g->pr == PR_SPEECH)
        return chance(r, 900) ? 0 : rnd(r, 1, 10000);
    return chance(r, 500) ? 0 : chance(r, 400) ? PICK(r, edges) : rnd(r, 0, 32767);
}

static int32_t gen_di(gen *g)
{
    static const int32_t edges[] = { 0, 0, 1, 40, 50, 99, 100, 100 };
    rng *r = &g->r;

    if (g->pr == PR_SPEECH)
        return chance(r, 750) ? 0 : chance(r, 500) ? 100 : rnd(r, 1, 99);
    return chance(r, 400) ? 0 : chance(r, 400) ? PICK(r, edges) : rnd(r, 0, 100);
}

/* The longest UI the settings allow: UI x time_scale x SR has to stay under 2^31. */
static int32_t gen_ui_max(const gen *g)
{
    int64_t per = (int64_t)g->cfg.time_scale * g->cfg.SR;

    return per == 0 ? INT32_MAX : (int32_t)(INT32_MAX / per);
}

static int32_t gen_ui(gen *g)
{
    static const int32_t edges[] = { 0, 1, 2, 3, 4, 5, 10, 18, 19, 20, 37, 40 };
    rng *r = &g->r;
    int32_t max = gen_ui_max(g), ui;

    if (g->one_ms)
        ui = chance(r, 15) ? rnd(r, 0, 5) : 1;
    else if (chance(r, 2))
        ui = max > 2000 ? 2000 : max;                   /* the longest allowed, or two seconds */
    else if (g->pr == PR_SPEECH)
        ui = chance(r, 900) ? 5 : chance(r, 800) ? rnd(r, 1, 4) : rnd(r, 0, 40);
    else if (g->pr == PR_SLOW)
        ui = chance(r, 500) ? rnd(r, 18, 40) : chance(r, 500) ? 5 : rnd(r, 0, 40);
    else
        ui = chance(r, 400) ? PICK(r, edges) : chance(r, 500) ? 5 : rnd(r, 0, 40);
    return ui > max ? max : ui;
}

static void gen_settings(gen *g)
{
    static const int32_t seeds[] = { 8, 8, 8, 0, 1, -1, 32767, -32768, 12345, -4321 };
    static const int32_t selectors[] = { 1, 1, -1, 2, 12345, INT32_MIN, INT32_MAX };
    static const int32_t scales[] = { 37, 250, 1, 0, 99, 101, 200, 50, 1000, 7, 100000, 12345 };
    static const int32_t volumes[] = { 0, 1, -1, 57, 99, 101, 185, 202, 270, 300, -150, -100, 1000, 65536,
                                       INT32_MIN, INT32_MAX };
    rng *r = &g->r;
    bool plain = g->pr == PR_SPEECH || g->pr == PR_SLOW;

    g->cfg.SR = chance(r, 500) ? 11025 : 8000;
    if (plain && chance(r, 700))
        g->cfg.NF = g->cfg.SR == 11025 ? rnd(r, 4, 5) : rnd(r, 3, 4);
    else
        g->cfg.NF = rnd(r, 1, 8);
    g->cfg.RS = plain && chance(r, 800) ? 8 : chance(r, 500) ? PICK(r, seeds) : rnd(r, -32768, 32767);
    if (plain) {
        g->cfg.GV = chance(r, 500) ? -5 : -3;
        g->cfg.GH = 6;
        g->cfg.GF = chance(r, 500) ? 0 : -7;
        g->cfg.G0 = chance(r, 700) ? rnd(r, 3, 7) : rnd(r, -21, 5);
    } else {
        int32_t *gain[4] = { &g->cfg.GV, &g->cfg.GH, &g->cfg.GF, &g->cfg.G0 };
        for (int i = 0; i < 4; i++)
            *gain[i] = chance(r, 600) ? rnd(r, -10, 10) : chance(r, 850) ? rnd(r, -60, 60)
                     : chance(r, 500) ? rnd(r, -100000, 100000) : (chance(r, 500) ? 100000 : -100000);
    }
    g->cfg.OS = chance(r, plain ? 950 : 880) ? 0 : PICK(r, selectors);
    g->cfg.time_scale = chance(r, plain ? 850 : 600) ? 100 : chance(r, 700) ? PICK(r, scales) : rnd(r, 0, 300);
    if (plain)
        g->volume = chance(r, 400) ? 100 : chance(r, 500) ? rnd(r, 0, 270) : PICK(r, volumes);
    else
        g->volume = chance(r, 300) ? 100 : chance(r, 500) ? rnd(r, -150, 300) : PICK(r, volumes);
}

static void gen_print_configure(const gen *g, unsigned mask)
{
    const clarus_synth_cfg *c = &g->cfg;
    const int32_t v[9] = { c->SR, c->NF, c->RS, c->GV, c->GH, c->GF, c->G0, c->OS, c->time_scale };

    fputs("# configure", stdout);
    for (int i = 0; i < 9; i++)
        if (mask & (1u << i))
            printf(" %s=%d", setting_name[i], v[i]);
    putchar('\n');
}

/* The pole and zero of a pair: equal (the pair is off) or not. */
static void gen_pair(gen *g, bool off, int fp, int bp, int fz, int bz, int k)
{
    rng *r = &g->r;

    g->f[fp] = gen_freq(g, k);
    g->f[bp] = gen_bw(g, false);
    if (off) {
        g->f[fz] = g->f[fp];
        g->f[bz] = g->f[bp];
    } else {
        /* equal frequencies and unequal bandwidths is the case speech has at 8,000 Hz */
        g->f[fz] = chance(r, 300) ? g->f[fp] : gen_freq(g, k);
        g->f[bz] = gen_bw(g, false);
    }
}

static void gen_tract(gen *g, int per_thousand)
{
    static const uint8_t fpos[8] = { CLARUS_P_F1, CLARUS_P_F2, CLARUS_P_F3, CLARUS_P_F4, CLARUS_P_F5, CLARUS_P_F6, CLARUS_P_F7, CLARUS_P_F8 };
    static const uint8_t bpos[8] = { CLARUS_P_B1, CLARUS_P_B2, CLARUS_P_B3, CLARUS_P_B4, CLARUS_P_B5, CLARUS_P_B6, CLARUS_P_B7, CLARUS_P_B8 };
    static const uint8_t ignored[12] = { CLARUS_P_DF1, CLARUS_P_DB1, CLARUS_P_ANV, CLARUS_P_A1V, CLARUS_P_A2V, CLARUS_P_A3V,
                                         CLARUS_P_A4V, CLARUS_P_A5V, CLARUS_P_A6V, CLARUS_P_A7V, CLARUS_P_A8V, CLARUS_P_ATV };
    rng *r = &g->r;

    for (int k = 0; k < 8; k++) {
        if (chance(r, per_thousand))
            g->f[fpos[k]] = gen_freq(g, k);
        if (chance(r, per_thousand))
            g->f[bpos[k]] = gen_bw(g, false);
        if (chance(r, per_thousand / 2))
            g->f[CLARUS_P_B1F + k] = gen_bw(g, true);
    }
    if (chance(r, per_thousand))
        gen_pair(g, g->nasal_off, CLARUS_P_FNP, CLARUS_P_BNP, CLARUS_P_FNZ, CLARUS_P_BNZ, 8);
    if (chance(r, per_thousand / 2))
        gen_pair(g, g->trach_off, CLARUS_P_FTP, CLARUS_P_BTP, CLARUS_P_FTZ, CLARUS_P_BTZ, 9);
    if (g->pr != PR_SPEECH)
        for (int i = 0; i < 12; i++)
            if (chance(r, per_thousand / 4))
                g->f[ignored[i]] = chance(r, 500) ? rnd(r, -100, 100) : rnd(r, INT32_MIN, INT32_MAX);
}

/* The amplitudes of the parallel branch for a stretch with (or without) frication. */
static void gen_frication(gen *g, bool on)
{
    rng *r = &g->r;

    g->f[CLARUS_P_AF] = on ? gen_level(g, 30, 70) : 0;
    for (int k = 0; k < 8; k++) {
        if (on)
            g->f[CLARUS_P_A1F + k] = chance(r, 550) ? gen_level(g, 20, 76) : 0;
        else if (chance(r, 600))
            g->f[CLARUS_P_A1F + k] = chance(r, 700) ? 0 : gen_level(g, 20, 76);   /* AF = 0 with AkF left standing */
    }
    if (on)
        g->f[CLARUS_P_AB] = chance(r, 500) ? gen_level(g, 20, 70) : 0;
    else if (chance(r, 600))
        g->f[CLARUS_P_AB] = chance(r, 700) ? 0 : gen_level(g, 20, 70);
}

static void gen_segment(gen *g)
{
    static const uint8_t weights[PR_N][K_N] = {
        /* voiced breathy asp fric vfric silent nopitch noav mixed */
        { 30, 10, 8, 14, 6, 22, 2, 4, 4 },
        { 16, 10, 8, 12, 10, 16, 8, 8, 12 },
        { 12, 10, 8, 12, 10, 10, 8, 8, 22 },
        { 30, 12, 6, 10, 8, 24, 2, 4, 4 }
    };
    static const int len_lo[PR_N] = { 2, 1, 1, 3 }, len_hi[PR_N] = { 30, 12, 6, 60 };
    rng *r = &g->r;
    int pickw = (int)(rng_next(r) % 100), k = 0;
    bool voiced, pitch, asp, fric;

    while (k < K_N - 1 && pickw >= weights[g->pr][k]) {
        pickw -= weights[g->pr][k];
        k++;
    }
    g->kind = (seg_kind)k;
    g->seg_left = rnd(r, len_lo[g->pr], len_hi[g->pr]);
    if (g->one_ms)
        g->seg_left *= 5;

    switch (g->kind) {
    case K_VOICED:      voiced = true;  pitch = true;  asp = false; fric = false; break;
    case K_BREATHY:     voiced = true;  pitch = true;  asp = true;  fric = false; break;
    case K_ASPIRATED:   voiced = false; pitch = chance(r, 700); asp = true; fric = false; break;
    case K_FRICATIVE:   voiced = false; pitch = chance(r, 700); asp = chance(r, 200); fric = true; break;
    case K_VOICED_FRIC: voiced = true;  pitch = true;  asp = chance(r, 300); fric = true; break;
    case K_SILENT:      voiced = false; pitch = chance(r, 700); asp = false; fric = false; break;
    case K_NO_PITCH:    voiced = true;  pitch = false; asp = chance(r, 500); fric = chance(r, 500); break;
    case K_NO_AV:       voiced = false; pitch = true;  asp = chance(r, 300); fric = chance(r, 300); break;
    default:            voiced = chance(r, 500); pitch = chance(r, 700); asp = chance(r, 500); fric = chance(r, 500); break;
    }

    if (!pitch)
        g->f[CLARUS_P_F0] = 0;
    else if (g->f[CLARUS_P_F0] == 0 || chance(r, g->pr == PR_SPEECH ? 300 : 700))
        g->f[CLARUS_P_F0] = gen_f0(g);
    g->f[CLARUS_P_AV] = voiced ? gen_level(g, 35, 62) : 0;
    g->f[CLARUS_P_AH] = asp ? gen_level(g, 20, 56) : 0;
    gen_frication(g, fric);
    if (chance(r, 600))
        g->f[CLARUS_P_OQ] = gen_oq(g);
    if (chance(r, 600))
        g->f[CLARUS_P_TL] = gen_tl(g);
    if (chance(r, 500))
        g->f[CLARUS_P_FL] = gen_fl(g);
    if (chance(r, 500))
        g->f[CLARUS_P_DI] = gen_di(g);
    if (chance(r, 300)) {
        g->nasal_off = chance(r, 550);
        gen_pair(g, g->nasal_off, CLARUS_P_FNP, CLARUS_P_BNP, CLARUS_P_FNZ, CLARUS_P_BNZ, 8);
    }
    if (chance(r, 150)) {
        g->trach_off = chance(r, 700);
        gen_pair(g, g->trach_off, CLARUS_P_FTP, CLARUS_P_BTP, CLARUS_P_FTZ, CLARUS_P_BTZ, 9);
    }
    gen_tract(g, g->pr == PR_SPEECH || g->pr == PR_SLOW ? 500 : 700);
}

/* What moves inside a segment, frame by frame. */
static void gen_step(gen *g)
{
    static const int moving[PR_N] = { 250, 300, 600, 120 };
    rng *r = &g->r;
    int32_t *f = g->f;
    int p = moving[g->pr];

    if (f[CLARUS_P_F0] != 0 && chance(r, 600)) {
        int32_t v = f[CLARUS_P_F0] + rnd(r, -40, 40);
        f[CLARUS_P_F0] = v < 20 ? 20 : v > 10000 ? 10000 : v;
    }
    if (f[CLARUS_P_F0] != 0 && chance(r, p / 5))
        f[CLARUS_P_F0] = gen_f0(g);
    if (f[CLARUS_P_AV] != 0 && chance(r, p)) {
        int32_t v = f[CLARUS_P_AV] + rnd(r, -3, 3);
        f[CLARUS_P_AV] = v == 0 ? 1 : v < -100000 ? -100000 : v > 100000 ? 100000 : v;
    }
    if (f[CLARUS_P_AH] != 0 && chance(r, p)) {
        int32_t v = f[CLARUS_P_AH] + rnd(r, -3, 3);
        f[CLARUS_P_AH] = v == 0 ? 1 : v < -100000 ? -100000 : v > 100000 ? 100000 : v;
    }
    if (f[CLARUS_P_AF] != 0 && chance(r, p)) {
        int32_t v = f[CLARUS_P_AF] + rnd(r, -3, 3);
        f[CLARUS_P_AF] = v == 0 ? 1 : v < -100000 ? -100000 : v > 100000 ? 100000 : v;
    }
    /* an amplitude of the parallel branch dropping to nought, or coming up, while AF stays */
    if (chance(r, p / 4)) {
        int k = rnd(r, 0, 8);
        int pos = k < 8 ? CLARUS_P_A1F + k : CLARUS_P_AB;
        f[pos] = f[pos] != 0 && chance(r, 600) ? 0 : gen_level(g, 20, 76);
    }
    if (chance(r, p / 2))
        f[CLARUS_P_OQ] = chance(r, 600) ? rnd(r, f[CLARUS_P_OQ] > 5 ? f[CLARUS_P_OQ] - 5 : 0, f[CLARUS_P_OQ] < 95 ? f[CLARUS_P_OQ] + 5 : 100)
                                     : gen_oq(g);
    if (chance(r, p / 2))
        f[CLARUS_P_TL] = gen_tl(g);
    if (chance(r, p / 3))
        f[CLARUS_P_FL] = gen_fl(g);
    if (f[CLARUS_P_DI] != 0 && chance(r, 400))
        f[CLARUS_P_DI] = f[CLARUS_P_DI] > 25 ? f[CLARUS_P_DI] - rnd(r, 0, 25) : 0;      /* falling to nought over a few frames */
    else if (chance(r, p / 4))
        f[CLARUS_P_DI] = gen_di(g);
    gen_tract(g, g->pr == PR_WILD ? 500 : g->pr == PR_EDGE ? 200 : 120);
    /* gentle formant glides matching natural speech transitions */
    if (g->pr == PR_SPEECH || g->pr == PR_SLOW) {
        static const uint8_t fpos[5] = { CLARUS_P_F1, CLARUS_P_F2, CLARUS_P_F3, CLARUS_P_F4, CLARUS_P_F5 };
        for (int k = 0; k < 5; k++)
            if (chance(r, 500))
                f[fpos[k]] += rnd(r, -60, 60);
    }
    /* keep a pair that is off, off */
    if (g->nasal_off) {
        f[CLARUS_P_FNZ] = f[CLARUS_P_FNP];
        f[CLARUS_P_BNZ] = f[CLARUS_P_BNP];
    }
    if (g->trach_off) {
        f[CLARUS_P_FTZ] = f[CLARUS_P_FTP];
        f[CLARUS_P_BTZ] = f[CLARUS_P_BTP];
    }
}

static void gen_open(gen *g)
{
    puts("# open");
    g->open = true;
    g->since_open = 0;
}

/* Something between two rows: the other calls of the format, in every order the player allows. */
static void gen_event(gen *g)
{
    rng *r = &g->r;
    int what = rnd(r, 0, 99);

    if (what < 22) {                                    /* close and open again */
        puts("# close");
        if (chance(r, 100))
            puts("# close");
        gen_open(g);
    } else if (what < 40) {                             /* the volume */
        static const int32_t volumes[] = { 0, 1, 50, 57, 99, 100, 100, 101, 185, 202, 300, -150, -1, 100000 };
        g->volume = chance(r, 600) ? rnd(r, -150, 300) : PICK(r, volumes);
        printf("# volume=%d\n", g->volume);
    } else if (what < 58) {                             /* configure again, the same or another */
        unsigned mask = 0;
        if (chance(r, 300)) {
            mask = 0;                                   /* a bare `# configure' */
        } else if (chance(r, 500)) {
            gen_settings(g);
            mask = 0x1ff;
        } else {                                        /* one or two settings change */
            gen ng = *g;
            gen_settings(&ng);
            g->r = ng.r;
            for (int n = rnd(r, 1, 2); n > 0; n--) {
                int i = rnd(r, 0, 8);
                *cfg_slot(&g->cfg, i) = *cfg_slot(&ng.cfg, i);
                mask |= 1u << i;
            }
        }
        if (chance(r, 500))
            puts("# close");
        gen_print_configure(g, mask);
        if (chance(r, 300)) {
            static const int32_t volumes[] = { 0, 57, 100, 100, 202, 300 };
            g->volume = PICK(r, volumes);
            printf("# volume=%d\n", g->volume);
        }
        gen_open(g);
    } else if (what < 68) {                             /* a new synthesiser */
        if (chance(r, 500))
            puts("# close");
        puts("# create");
        if (chance(r, 600))
            gen_settings(g);
        gen_print_configure(g, 0x1ff);
        if (chance(r, 900))
            printf("# volume=%d\n", g->volume);
        else
            g->volume = 0;                              /* a synthesiser whose volume was never set */
        gen_open(g);
    } else if (what < 80) {                             /* an utterance line */
        bool reopen = chance(r, 700);
        if (reopen)
            puts("# close");
        printf("# utterance=%d wave_rate=%d wave_samples=0 wave=direct\n", ++g->utterance, g->cfg.SR);
        if (reopen)
            gen_open(g);
    } else if (what < 90) {
        puts("## a comment");
    } else {
        putchar('\n');
    }
}

static void gen_row(gen *g)
{
    int32_t n;

    if (g->seg_left <= 0)
        gen_segment(g);
    else
        gen_step(g);
    g->seg_left--;
    g->f[CLARUS_P_UI] = gen_ui(g);
    if (g->f[CLARUS_P_UI] > gen_ui_max(g))
        g->f[CLARUS_P_UI] = gen_ui_max(g);
    n = clarus_synth_frame_len(&g->cfg, g->f[CLARUS_P_UI]);
    /* Flutter is specified for the first 821,217 samples of a run and no further. */
    if (g->since_open > 821217)
        g->f[CLARUS_P_FL] = 0;
    if (g->lead)
        printf("%" PRId64 "\t%" PRId64 "\t%d\t", g->frames, g->offset, n);
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        printf("%d%c", g->f[p], p == CLARUS_FRAME_N - 1 ? '\n' : '\t');
    g->frames++;
    g->offset += n;
    g->since_open += n;
}

static int generate(const char *arg, long nframes)
{
    static gen g;
    char *end = NULL;
    unsigned long long seed;
    const char *colon = strchr(arg, ':');
    int prof = -1;

    binary_stream(stdout); /* the frame file goes out as it would to a file */
    errno = 0;
    seed = strtoull(arg, &end, 10);
    if (errno != 0 || end == arg || (*end != '\0' && *end != ':')) {
        fprintf(stderr, PROG ": --gen wants SEED or SEED:PROFILE, not `%s'\n", arg);
        return ST_USAGE;
    }
    if (colon != NULL) {
        for (int i = 0; i < PR_N; i++)
            if (strcmp(colon + 1, profile_name[i]) == 0)
                prof = i;
        if (prof < 0) {
            fprintf(stderr, PROG ": the profiles are speech, edge, wild and slow, not `%s'\n", colon + 1);
            return ST_USAGE;
        }
    }

    memset(&g, 0, sizeof g);
    g.r.s = (uint64_t)seed * UINT64_C(0x2545F4914F6CDD1D) + 1;
    (void)rng_next(&g.r);
    g.pr = prof >= 0 ? (profile)prof : (profile)(seed % PR_N);
    g.one_ms = chance(&g.r, g.pr == PR_SLOW ? 300 : 80);
    g.lead = !chance(&g.r, 125);
    g.nasal_off = g.trach_off = true;
    gen_settings(&g);
    if (g.one_ms && g.cfg.time_scale != 100 && chance(&g.r, 800))
        g.cfg.time_scale = 100;                         /* one-millisecond frames as two languages send them */

    printf("# format=%s\n# clarus=1\n## " PROG " --gen %llu:%s -n %ld\n", format_name, seed, profile_name[g.pr], nframes);
    {
        const clarus_synth_cfg *c = &g.cfg;
        const int32_t v[10] = { c->SR, c->NF, c->RS, c->GV, c->GH, c->GF, c->G0, c->OS, c->time_scale, g.volume };
        for (int i = 0; i < 10; i++)
            printf("# %s=%d\n", setting_name[i], v[i]);
    }
    if (g.lead)
        fputs("frame\toffset\tlength\t", stdout);
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        printf("%s%c", clarus_frame_name[p], p == CLARUS_FRAME_N - 1 ? '\n' : '\t');

    /* a first frame to move from: a neutral vowel, both pairs off */
    {
        static const int32_t f0[8] = { 500, 1500, 2500, 3500, 4500, 4990, 4990, 4990 };
        static const uint8_t fpos[8] = { CLARUS_P_F1, CLARUS_P_F2, CLARUS_P_F3, CLARUS_P_F4, CLARUS_P_F5, CLARUS_P_F6, CLARUS_P_F7, CLARUS_P_F8 };
        static const uint8_t bpos[8] = { CLARUS_P_B1, CLARUS_P_B2, CLARUS_P_B3, CLARUS_P_B4, CLARUS_P_B5, CLARUS_P_B6, CLARUS_P_B7, CLARUS_P_B8 };
        for (int k = 0; k < 8; k++) {
            g.f[fpos[k]] = f0[k];
            g.f[bpos[k]] = 100 + 50 * k;
            g.f[CLARUS_P_B1F + k] = 150 + 50 * k;
        }
        g.f[CLARUS_P_OQ] = 56;
        g.f[CLARUS_P_FNP] = g.f[CLARUS_P_FNZ] = 290;
        g.f[CLARUS_P_BNP] = g.f[CLARUS_P_BNZ] = 120;
        g.f[CLARUS_P_FTP] = g.f[CLARUS_P_FTZ] = 2100;
        g.f[CLARUS_P_BTP] = g.f[CLARUS_P_BTZ] = 200;
    }

    if (chance(&g.r, 700))
        printf("# utterance=%d wave_rate=%d wave_samples=0 wave=direct\n", ++g.utterance, g.cfg.SR);
    if (chance(&g.r, 500))
        gen_print_configure(&g, 0x1ff);                 /* as a captured file repeats the head */
    gen_open(&g);
    if (chance(&g.r, 500))
        printf("# volume=%d\n", g.volume);
    for (long i = 0; i < nframes; i++) {
        if (chance(&g.r, g.pr == PR_SPEECH ? 12 : 30))
            gen_event(&g);
        gen_row(&g);
    }
    if (chance(&g.r, 900))
        puts("# close");
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fputs(PROG ": cannot write the frame file\n", stderr);
        return ST_IO;
    }
    return ST_OK;
}

/* ---- the command line ------------------------------------------------------------------------ */

static void usage(FILE *f)
{
    fputs("usage: " PROG " [-o WAV] [--raw32 FILE] [--emit FILE] [--split] [--check] [-v] FRAMES\n"
          "       " PROG " --gen SEED[:PROFILE] [-n ROWS] > FRAMES\n"
          "\n"
          "The first form reads the frame file FRAMES (- for standard input) and plays it on a\n"
          "synthesiser made for the purpose: create, configure and set_volume from the head,\n"
          "then each body line in turn. Outputs, any of:\n"
          "\n"
          "  -o, --output FILE   a 16-bit mono little-endian wave at the rate SR; every sample is\n"
          "                      the delivered value wrapped to sixteen bits (- for standard output)\n"
          "      --raw32 FILE    the delivered values themselves, 32-bit little-endian, headerless\n"
          "      --emit FILE     the input again, each row with frame, offset and length columns\n"
          "                      computed by this run\n"
          "      --split         (with -o) one wave per `# utterance=' line: FILE, then FILE with\n"
          "                      .2, .3, ... put before its extension\n"
          "      --check         compare the input's own frame, offset and length columns with\n"
          "                      this run's; exit 4 at the first row that disagrees\n"
          "  -v, --verbose       print counts of rows, samples and calls on standard error\n"
          "  -h, --help          print this text\n"
          "\n"
          "The second form writes a seeded pseudo-random frame file on standard output:\n"
          "\n"
          "      --gen SEED[:PROFILE]   PROFILE is speech, edge, wild or slow (default: by seed)\n"
          "  -n ROWS                    number of rows (default 400)\n"
          "\n"
          "Exit status: 0 success; 1 input or output error; 2 bad command line, or a frame file\n"
          "that is malformed or leaves the synthesiser's domain; 4 --check disagreement.\n", f);
}

/* Takes the value of an option given as `--name VALUE', `--name=VALUE', `-x VALUE' or `-xVALUE'.
   Returns 1 and the value if argv[*i] is that option, 0 if it is not, -1 if the value is missing. */
static int option_value(int argc, char **argv, int *i, const char *shortn, const char *longn, const char **value)
{
    const char *a = argv[*i];
    size_t ll = longn != NULL ? strlen(longn) : 0;

    if (longn != NULL && strncmp(a, longn, ll) == 0 && (a[ll] == '\0' || a[ll] == '=')) {
        if (a[ll] == '=') {
            *value = a + ll + 1;
            return 1;
        }
    } else if (shortn != NULL && strncmp(a, shortn, 2) == 0) {
        if (a[2] != '\0') {
            *value = a + 2;
            return 1;
        }
    } else {
        return 0;
    }
    if (*i + 1 >= argc) {
        fprintf(stderr, PROG ": option %s needs a value\n", a);
        return -1;
    }
    *value = argv[++*i];
    return 1;
}

static char *read_all(FILE *f, size_t *size)
{
    size_t n = 0, cap = 1 << 16;
    char *p = malloc(cap);

    while (p != NULL) {
        size_t got = fread(p + n, 1, cap - n, f);
        n += got;
        if (got == 0)
            break;
        if (n == cap) {
            char *np = realloc(p, cap *= 2);
            if (np == NULL) {
                free(p);
                p = NULL;
            } else {
                p = np;
            }
        }
    }
    if (p != NULL && ferror(f)) {
        free(p);
        p = NULL;
    }
    *size = n;
    return p;
}

int main(int argc, char **argv)
{
    const char *wav = NULL, *raw32 = NULL, *emit = NULL, *frames = NULL, *gen_arg = NULL, *count = NULL;
    bool split = false, check = false, verbose = false, options = true;
    long gen_frames = 400;
    static player pl;
    char *data;
    size_t size = 0;
    FILE *in;
    int rc, to_stdout;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int k;

        if (!options || a[0] != '-' || a[1] == '\0') {
            if (frames != NULL) {
                usage(stderr);
                return ST_USAGE;
            }
            frames = a;
            continue;
        }
        if (strcmp(a, "--") == 0) {
            options = false;
            continue;
        }
        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            usage(stdout);
            return ST_OK;
        }
        if (strcmp(a, "--split") == 0) { split = true; continue; }
        if (strcmp(a, "--check") == 0) { check = true; continue; }
        if (strcmp(a, "-v") == 0 || strcmp(a, "--verbose") == 0) { verbose = true; continue; }
        if ((k = option_value(argc, argv, &i, "-o", "--output", &wav)) != 0 ||
            (k = option_value(argc, argv, &i, NULL, "--raw32", &raw32)) != 0 ||
            (k = option_value(argc, argv, &i, NULL, "--emit", &emit)) != 0 ||
            (k = option_value(argc, argv, &i, NULL, "--gen", &gen_arg)) != 0 ||
            (k = option_value(argc, argv, &i, "-n", NULL, &count)) != 0) {
            if (k < 0) {
                usage(stderr);
                return ST_USAGE;
            }
            continue;
        }
        fprintf(stderr, PROG ": unknown option %s\n", a);
        usage(stderr);
        return ST_USAGE;
    }

    if (gen_arg != NULL) {
        if (frames != NULL || wav != NULL || raw32 != NULL || emit != NULL || split || check) {
            fputs(PROG ": --gen writes a frame file and takes only -n\n", stderr);
            return ST_USAGE;
        }
        if (count != NULL) {
            char *end = NULL;
            errno = 0;
            gen_frames = strtol(count, &end, 10);
            if (errno != 0 || end == count || *end != '\0' || gen_frames < 0 || gen_frames > 10000000) {
                fprintf(stderr, PROG ": -n wants a number of rows, not `%s'\n", count);
                return ST_USAGE;
            }
        }
        return generate(gen_arg, gen_frames);
    }

    if (frames == NULL || count != NULL) {
        usage(stderr);
        return ST_USAGE;
    }
    if (wav == NULL && raw32 == NULL && emit == NULL && !check) {
        fputs(PROG ": no output requested (use -o, --raw32, --emit or --check)\n", stderr);
        return ST_USAGE;
    }
    if (split && wav == NULL) {
        fputs(PROG ": --split requires -o\n", stderr);
        return ST_USAGE;
    }
    if (split && strcmp(wav, "-") == 0) {
        fputs(PROG ": --split cannot write to standard output\n", stderr);
        return ST_USAGE;
    }
    to_stdout = (wav != NULL && strcmp(wav, "-") == 0) + (raw32 != NULL && strcmp(raw32, "-") == 0) +
                (emit != NULL && strcmp(emit, "-") == 0);
    if (to_stdout > 1) {
        fputs(PROG ": at most one of -o, --raw32 and --emit may be `-'\n", stderr);
        return ST_USAGE;
    }

    if (strcmp(frames, "-") == 0)
        binary_stream(stdin);
    in = strcmp(frames, "-") == 0 ? stdin : fopen(frames, "rb");
    data = in != NULL ? read_all(in, &size) : NULL;
    if (in != NULL && in != stdin)
        fclose(in);
    if (data == NULL) {
        fprintf(stderr, PROG ": %s: cannot be read\n", frames);
        return ST_IO;
    }

    pl.name = frames;
    pl.want_wave = wav != NULL;
    pl.split = split;
    pl.check = check;
    pl.one_cap = (size_t)(INT32_MAX / 100000) + 1;      /* the longest frame there is */
    pl.one = malloc(pl.one_cap * sizeof *pl.one);
    if (pl.one == NULL || clarus_synth_create(&pl.syn) != 0)
        return no_memory();
    pl.creates = 1;

    rc = play(&pl, data, size);

    if (rc == ST_OK && wav != NULL) {
        for (size_t w = 0; w < pl.nwaves && rc == ST_OK; w++) {
            size_t end = w + 1 < pl.nwaves ? pl.waves[w + 1].start : pl.nout;
            char *name = split_name(wav, w + 1);
            /* A wave into which nothing was delivered has the rate in force at the end. */
            int32_t rate = pl.waves[w].rate != 0 ? pl.waves[w].rate : pl.cfg.SR;
            rc = name == NULL ? no_memory()
                              : write_wave(name, pl.out + pl.waves[w].start, end - pl.waves[w].start, rate);
            free(name);
        }
    }
    if (rc == ST_OK && raw32 != NULL)
        rc = write_raw32(raw32, pl.out, pl.nout);
    if (rc == ST_OK && emit != NULL) {
        FILE *f = out_open(emit);
        if (f == NULL) {
            rc = cannot_write(emit);
        } else {
            fwrite(pl.emit.p, 1, pl.emit.n, f);
            rc = out_close(f, emit);
        }
    }
    if (rc == ST_OK && verbose) {
        fprintf(stderr, PROG ": rows=%" PRId64 " samples=%zu create=%ld configure=%ld open=%ld waves=%zu "
                        "peak=%" PRId64 " beyond16=%" PRId64 "\n",
                pl.frames, pl.nout, pl.creates, pl.configures, pl.opens, pl.nwaves, pl.largest, pl.outside16);
        if (check)
            fputs(PROG ": --check: every row's leading columns agree\n", stderr);
    }

    clarus_synth_destroy(pl.syn);
    free(pl.out);
    free(pl.one);
    free(pl.waves);
    free(pl.emit.p);
    free(data);
    return rc;
}
