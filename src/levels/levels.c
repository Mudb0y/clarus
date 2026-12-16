/*
 * levels/levels.c -- reading and writing pipeline level files (L2..LE).
 * Contract: levels/levels.h; formats: docs/LEVELS.md.
 * Built into the level library clarusdev (build.zig) for developer tools and tests; never into libeci.
 *
 * Parsing is strictly lossless and non-coercive: malformed, truncated, or unexpected values are
 * rejected cleanly rather than guessed or rounded so round-trip checks stay exact.
 */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/scratch.h"
#include "engine/trace.h"
#include "levels/levels.h"

/* ---- lines, fields, numbers --------------------------------------------------------------------- */

enum { LV_MAXCOL = 72 };

/* One line without its end (a carriage return before the line feed is dropped).
   1, 0 at the end of the file, CLARUS_E_IO, CLARUS_E_NOMEM, CLARUS_E_DATA (a zero byte in the line). */
static int lv_getline(FILE *f, char **buf, size_t *cap, size_t *len)
{
    ssize_t n = getline(buf, cap, f);
    if (n < 0) {
        if (ferror(f))
            return CLARUS_E_IO;
        return feof(f) ? 0 : CLARUS_E_NOMEM;
    }
    if (n > 0 && (*buf)[n - 1] == '\n')
        n--;
    if (n > 0 && (*buf)[n - 1] == '\r')
        n--;
    (*buf)[n] = 0;
    if (strlen(*buf) != (size_t)n)
        return CLARUS_E_DATA;
    *len = (size_t)n;
    return 1;
}

/* Cuts a line at its tabs, in place. Returns the number of fields; max + 1 if there are more. */
static int lv_split(char *line, char **fld, int max)
{
    int n = 0;
    char *p = line;
    for (;;) {
        if (n == max)
            return max + 1;
        fld[n++] = p;
        char *t = strchr(p, '\t');
        if (t == NULL)
            return n;
        *t = 0;
        p = t + 1;
    }
}

/* A whole decimal number as the tools print one: digits, a leading '-' for a negative one, no
   sign otherwise, no leading nought, no "-0". */
static bool lv_int(const char *s, int64_t lo, int64_t hi, int64_t *out)
{
    bool neg = *s == '-';
    const char *d = s + (neg ? 1 : 0);
    size_t nd = strlen(d);
    if (nd == 0 || nd > 18 || (d[0] == '0' && (nd > 1 || neg)))
        return false;
    int64_t v = 0;
    for (size_t i = 0; i < nd; i++) {
        if (d[i] < '0' || d[i] > '9')
            return false;
        v = v * 10 + (d[i] - '0');
    }
    if (neg)
        v = -v;
    if (v < lo || v > hi)
        return false;
    *out = v;
    return true;
}

static bool lv_hyphen(const char *s) { return s[0] == '-' && s[1] == 0; }

/* A number with up to four decimal places and no trailing nought, as the segment tool prints the
   two fractional voice numbers of a later-lineage language; *out is the number times CLARUS_VW_FRAC. */
static bool lv_frac(const char *s, int64_t *out)
{
    const char *dot = strchr(s, '.');
    char whole[20];
    size_t nw = dot ? (size_t)(dot - s) : strlen(s);
    int64_t w, fr = 0;
    if (nw == 0 || nw >= sizeof whole)
        return false;
    memcpy(whole, s, nw);
    whole[nw] = 0;
    if (!lv_int(whole, 0, INT32_MAX / CLARUS_VW_FRAC - 1, &w))
        return false;
    if (dot) {
        size_t nf = strlen(dot + 1);
        if (nf == 0 || nf > 4 || dot[nf] == '0')
            return false;
        int scale = CLARUS_VW_FRAC;
        for (size_t i = 1; i <= nf; i++) {
            if (dot[i] < '0' || dot[i] > '9')
                return false;
            scale /= 10;
            fr += (dot[i] - '0') * scale;
        }
    }
    *out = w * CLARUS_VW_FRAC + fr;
    return true;
}

static void lv_put_frac(FILE *f, int32_t v)
{
    int32_t fr = v % CLARUS_VW_FRAC;
    if (v < 0 || fr == 0) {         /* never negative in a file of the tool's; printed whole if so */
        fprintf(f, "%" PRId32, v / CLARUS_VW_FRAC);
        return;
    }
    char d[8];
    snprintf(d, sizeof d, "%04d", (int)fr);
    for (int i = 3; i > 0 && d[i] == '0'; i--)
        d[i] = 0;
    fprintf(f, "%" PRId32 ".%s", v / CLARUS_VW_FRAC, d);
}

static int lv_hex(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Undoes the escapes of a field in place and returns its length in bytes, or -1 for an escape
   that is none. A segment or stream file has one escape, \x and two hexadecimal digits; an event
   file (`event` true) has five more: \\ \t \n \r \b. A zero byte cannot be held and is refused. */
static long lv_unescape(char *s, bool event)
{
    char *w = s;
    for (const char *r = s; *r; ) {
        if (*r != '\\') {
            *w++ = *r++;
            continue;
        }
        int hi, lo;
        if (r[1] == 'x' && (hi = lv_hex((unsigned char)r[2])) >= 0 &&
            (lo = lv_hex((unsigned char)r[3])) >= 0) {
            if (hi == 0 && lo == 0)
                return -1;
            *w++ = (char)(hi * 16 + lo);
            r += 4;
            continue;
        }
        if (!event)
            return -1;
        switch (r[1]) {
        case '\\': *w++ = '\\'; break;
        case 't':  *w++ = '\t'; break;
        case 'n':  *w++ = '\n'; break;
        case 'r':  *w++ = '\r'; break;
        case 'b':  *w++ = '\b'; break;
        default:   return -1;
        }
        r += 2;
    }
    *w = 0;
    return (long)(w - s);
}

/* Writes n bytes with the escapes of lv_unescape. */
static void lv_put_escaped(FILE *f, const uint8_t *s, size_t n, bool event)
{
    for (size_t i = 0; i < n; i++) {
        unsigned c = s[i];
        if (event && c == '\\')       fputs("\\\\", f);
        else if (event && c == '\t')  fputs("\\t", f);
        else if (event && c == '\n')  fputs("\\n", f);
        else if (event && c == '\r')  fputs("\\r", f);
        else if (event && c == '\b')  fputs("\\b", f);
        else if (c < 0x20 || c >= 0x7F || c == '\\')
            fprintf(f, "\\x%02x", c);
        else
            fputc((int)c, f);
    }
}

static int lv_io(FILE *f) { return ferror(f) ? CLARUS_E_IO : CLARUS_E_OK; }

/* ---- L3 + L4: the segment file ------------------------------------------------------------------- */

enum { LV_SEG_BASE = 31, LV_SEG_DETAIL = 47, LV_SEG_OURS = 48 };

static const char *const lv_seg_cols[LV_SEG_OURS] = {
    "utt", "stretch", "seg", "sound", "start_ms", "dur_ms", "lead_ms", "frame", "frames", "onset",
    "of", "stress", "syll", "syll_stress", "syll_pos", "word", "word_pos", "w_accent", "w_type",
    "w_step", "w_emph", "w_break", "phrase", "phrase_pos", "p_type", "p_nuclear", "p_phrase",
    "p_boundary", "p_break", "flush", "final",
    "pieces", "pause", "pause_ms", "pause_text", "chars", "chars_src", "v_gender", "v_head",
    "v_pitch", "v_range", "v_rough", "v_breath", "v_speed", "v_gain", "v_volume", "w_accent2",
    "clarus_carry"
};

/* Columns by name, counted from 0. */
enum {
    C_UTT, C_STRETCH, C_SEG, C_SOUND, C_START, C_DUR, C_LEAD, C_FRAME, C_FRAMES, C_ONSET, C_OF,
    C_STRESS, C_SYLL, C_SYLL_STRESS, C_SYLL_POS, C_WORD, C_WORD_POS, C_W_ACCENT, C_W_TYPE, C_W_STEP,
    C_W_EMPH, C_W_BREAK, C_PHRASE, C_PHRASE_POS, C_P_TYPE, C_P_NUCLEAR, C_P_PHRASE, C_P_BOUNDARY,
    C_P_BREAK, C_FLUSH, C_FINAL,
    C_PIECES, C_PAUSE, C_PAUSE_MS, C_PAUSE_TEXT, C_CHARS, C_CHARS_SRC, C_V_GENDER, C_V_HEAD,
    C_V_PITCH, C_V_RANGE, C_V_ROUGH, C_V_BREATH, C_V_SPEED, C_V_GAIN, C_V_VOLUME, C_W_ACCENT2,
    C_CLARUS_CARRY
};

static const char *const lv_pos_name[4] = { "only", "first", "mid", "last" };       /* CLARUS_POS_* */
static const char *const lv_pause_name[4] = { "-", "boundary", "annotation", "voice" };

int clarus_lv_segments_header(FILE *f)
{
    if (f == NULL)
        return CLARUS_E_ARG;
    for (int i = 0; i < LV_SEG_OURS; i++)
        fprintf(f, "%s%c", lv_seg_cols[i], i + 1 < LV_SEG_OURS ? '\t' : '\n');
    return lv_io(f);
}

static void lv_put_opt(FILE *f, int32_t v)      /* a count that may be CLARUS_NO_CHARS */
{
    if (v == CLARUS_NO_CHARS)
        fputs("\t-", f);
    else
        fprintf(f, "\t%" PRId32, v);
}

static void lv_put_hyphens(FILE *f, int n)
{
    for (int i = 0; i < n; i++)
        fputs("\t-", f);
}

/* A name of at most `cap` bytes that may lack its final zero (clarus_pk_phoneme.sym). */
static void lv_put_name(FILE *f, const char *name, size_t cap)
{
    size_t n = 0;
    while (n < cap && name[n] != 0)
        n++;
    lv_put_escaped(f, (const uint8_t *)name, n, false);
}

int clarus_lv_segments_row(FILE *f, const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                        uint32_t first_frame, uint32_t nframes)
{
    if (f == NULL || s == NULL || seg >= s->nseg)
        return CLARUS_E_ARG;
    const clarus_seg *g = &s->seg[seg];
    bool pause = g->kind != CLARUS_SEG_PHONE;
    const clarus_syl *sy = NULL;
    const clarus_word *wd = NULL;
    const clarus_phrase *ph = NULL;
    const clarus_break *bk = NULL;
    if (!pause) {
        if (g->syl >= s->nsyl || g->word >= s->nword || g->phrase >= s->nphrase)
            return CLARUS_E_ARG;
        sy = &s->syl[g->syl];
        wd = &s->word[g->word];
    } else if (g->brk != CLARUS_NONE) {
        if (g->brk >= s->nbrk)
            return CLARUS_E_ARG;
        bk = &s->brk[g->brk];
    }
    if (g->phrase != CLARUS_NONE) {
        if (g->phrase >= s->nphrase)
            return CLARUS_E_ARG;
        ph = &s->phrase[g->phrase];
    }
    if (g->syl_pos > CLARUS_POS_LAST || g->word_pos > CLARUS_POS_LAST || g->phrase_pos > CLARUS_POS_LAST ||
        g->onset > CLARUS_ONSET_HH || (bk && bk->pause > CLARUS_PAUSE_VOICE))
        return CLARUS_E_ARG;

    /* utt stretch seg sound */
    fprintf(f, "%" PRIu32 "\t%" PRIu32 "\t%" PRIu32 "\t", s->utt, s->index, s->first_seg + seg);
    if (pause)
        fputc('_', f);
    else if (L != NULL && L->inv.sound != NULL && g->sound < L->inv.nsound)
        lv_put_name(f, L->inv.sound[g->sound].name, sizeof L->inv.sound[0].name);
    else
        fprintf(f, "#%u", (unsigned)g->sound);
    /* start_ms dur_ms lead_ms frame frames */
    fprintf(f, "\t%" PRId32 "\t%" PRId32 "\t%" PRId32 "\t%" PRIu32 "\t%" PRIu32,
            g->start, g->dur, g->lead, first_frame, nframes);
    /* onset of */
    fputs(g->onset == CLARUS_ONSET_H ? "\th\t" : g->onset == CLARUS_ONSET_GLOTTAL ? "\tglottal\t" :
          g->onset == CLARUS_ONSET_HH ? "\thh\t" : "\t-\t", f);
    if (g->of == CLARUS_NONE)
        fputc('-', f);
    else if (g->of == CLARUS_OF_INSERTED)
        fputs("inserted", f);
    else if (L != NULL && L->inv.phoneme != NULL && g->of < L->inv.nphoneme)
        lv_put_name(f, L->inv.phoneme[g->of].sym, sizeof L->inv.phoneme[0].sym);
    else
        fprintf(f, "#%u", (unsigned)g->of);
    /* stress; syll syll_stress syll_pos; word word_pos w_accent w_type w_step w_emph w_break */
    if (pause) {
        lv_put_hyphens(f, 11);
    } else {
        fprintf(f, "\t%u\t%u\t%u\t%s", (unsigned)g->stress, (unsigned)g->syl, (unsigned)sy->stress,
                lv_pos_name[g->syl_pos]);
        fprintf(f, "\t%u\t%s\t%d\t%d\t%d\t%d\t%d", (unsigned)g->word, lv_pos_name[g->word_pos],
                wd->accent, wd->type, wd->step, wd->emph, wd->brk);
    }
    /* phrase phrase_pos p_type p_nuclear p_phrase p_boundary p_break */
    if (ph == NULL)
        lv_put_hyphens(f, 7);
    else
        fprintf(f, "\t%u\t%s\t%d\t%d\t%d\t%d\t%d", (unsigned)g->phrase, lv_pos_name[g->phrase_pos],
                ph->type, ph->nuclear, ph->tone, ph->boundary, ph->brk);
    /* flush final */
    fprintf(f, "\t%d\t%d\t", g->flush ? 1 : 0, g->final ? 1 : 0);
    /* pieces: the lead in one piece or two, then the sound's own span in one or two, or none
       when the segment is spent wholly in its lead */
    if (g->lead > 0) {
        if (g->fold > 0)
            fprintf(f, "%" PRId32 "+%" PRId32, g->fold, g->lead - g->fold);
        else
            fprintf(f, "%" PRId32, g->lead);
    }
    if (g->lead > 0 && g->dur == g->lead && g->tail == 0)
        ;
    else if (g->tail > 0)
        fprintf(f, "%s%" PRId32 "+%" PRId32, g->lead > 0 ? "+" : "", g->dur - g->lead - g->tail,
                g->tail);
    else
        fprintf(f, "%s%" PRId32, g->lead > 0 ? "+" : "", g->dur - g->lead);
    /* pause pause_ms pause_text chars chars_src */
    if (bk == NULL) {
        lv_put_hyphens(f, 3);
        lv_put_opt(f, wd ? wd->chars : CLARUS_NO_CHARS);
        lv_put_opt(f, wd ? wd->chars_src : CLARUS_NO_CHARS);
    } else {
        fprintf(f, "\t%s", lv_pause_name[bk->pause]);
        if (bk->pause == CLARUS_PAUSE_BOUNDARY || bk->pause == CLARUS_PAUSE_ANNOTATION)
            fprintf(f, "\t%" PRId32 "\t", bk->ms);
        else
            fputs("\t-\t", f);
        size_t n = strnlen((const char *)bk->text, sizeof bk->text);
        if (n == 0)
            fputc('-', f);
        else if (n == 1 && bk->text[0] == '-')
            fputs("\\x2d", f);
        else
            lv_put_escaped(f, bk->text, n, false);
        lv_put_opt(f, bk->chars);
        lv_put_opt(f, bk->chars_src);
    }
    /* the nine voice numbers; w_accent2; clarus_carry */
    if (pause || g->voice >= s->nvoice) {
        lv_put_hyphens(f, 9);
    } else {
        const clarus_voice_state *v = &s->voice[g->voice];
        bool frac = v->frac || (L != NULL && L->inv.facts != NULL &&
                                (L->inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0);
        for (int k = 0; k < CLARUS_VW_N; k++) {
            fputc('\t', f);
            if (frac && (k == CLARUS_VW_PITCH || k == CLARUS_VW_VOLUME))
                lv_put_frac(f, v->work[k]);
            else
                fprintf(f, "%" PRId32, v->work[k]);
        }
    }
    if (pause)
        fputs("\t-\t-\n", f);
    else if (wd->accent2 == 0 && (wd->flags & CLARUS_W_ACCENT2_ZERO) == 0)
        fprintf(f, "\t-\t%u\n", (unsigned)wd->carry);
    else
        fprintf(f, "\t%d\t%u\n", wd->accent2, (unsigned)wd->carry);
    return lv_io(f);
}

/* A name the file itself gave an id to. */
typedef struct lv_name { char s[8]; } lv_name;

struct clarus_lv_segfile {
    FILE    *f;
    char    *line;  size_t cap;
    bool     pending;               /* `line` holds a row that has not been taken yet         */
    int      ncol;                  /* 31, 47 or 48                                           */
    uint64_t lineno;
    char     where[160];
    /* the ids handed out for want of an inventory, and the same as an inventory */
    lv_name        *snd_name;  clarus_pk_sound   *snd;  uint32_t nsnd, cap_snd;
    lv_name        *ph_name;   clarus_pk_phoneme *ph;   uint32_t nph,  cap_ph;
    clarus_pk_lang     facts;
    clarus_langdata    lang;
    bool            saw_frac;       /* a row showed a voice number as a decimal fraction        */
    /* the columns of the last stretch that the stretch does not hold */
    uint32_t *seg_no, *frame, *frames;  uint32_t nrow, cap_row;
};

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static int lv_seg_fail(clarus_lv_segfile *sf, const char *fmt, ...)
{
    va_list ap;
    int n = snprintf(sf->where, sizeof sf->where, "line %" PRIu64 ": ", sf->lineno);
    va_start(ap, fmt);
    vsnprintf(sf->where + n, sizeof sf->where - (size_t)n, fmt, ap);
    va_end(ap);
    return CLARUS_E_DATA;
}

int clarus_lv_segments_open(FILE *f, clarus_lv_segfile **out)
{
    if (out == NULL)
        return CLARUS_E_ARG;
    *out = NULL;
    if (f == NULL)
        return CLARUS_E_ARG;
    clarus_lv_segfile *sf = calloc(1, sizeof *sf);
    if (sf == NULL)
        return CLARUS_E_NOMEM;
    sf->f = f;
    size_t len;
    int rc = lv_getline(f, &sf->line, &sf->cap, &len);
    if (rc == 1) {
        char *fld[LV_MAXCOL];
        int n = lv_split(sf->line, fld, LV_MAXCOL);
        rc = (n == LV_SEG_BASE || n == LV_SEG_DETAIL || n == LV_SEG_OURS) ? CLARUS_E_OK : CLARUS_E_DATA;
        for (int i = 0; rc == CLARUS_E_OK && i < n; i++)
            if (strcmp(fld[i], lv_seg_cols[i]) != 0)
                rc = CLARUS_E_DATA;
        sf->ncol = n;
        sf->lineno = 1;
    } else if (rc == 0) {
        rc = CLARUS_E_DATA;            /* not even a header row */
    }
    if (rc != CLARUS_E_OK) {
        free(sf->line);
        free(sf);
        return rc;
    }
    *out = sf;
    return CLARUS_E_OK;
}

void clarus_lv_segments_close(clarus_lv_segfile *sf)
{
    if (sf == NULL)
        return;
    free(sf->line);
    free(sf->snd_name); free(sf->snd);
    free(sf->ph_name);  free(sf->ph);
    free(sf->seg_no);   free(sf->frame);  free(sf->frames);
    free(sf);
}

const char *clarus_lv_segments_where(const clarus_lv_segfile *sf)
{
    return sf ? sf->where : "";
}

const char *clarus_lv_segments_name(const clarus_lv_segfile *sf, bool sound, uint32_t id)
{
    if (sf == NULL)
        return NULL;
    if (sound)
        return id < sf->nsnd ? sf->snd_name[id].s : NULL;
    return id < sf->nph ? sf->ph_name[id].s : NULL;
}

const clarus_langdata *clarus_lv_segments_lang(clarus_lv_segfile *sf)
{
    static const clarus_langdata none;
    if (sf == NULL)
        return &none;
    memset(&sf->lang, 0, sizeof sf->lang);
    sf->lang.inv.facts = &sf->facts;
    sf->lang.inv.sound = sf->snd;
    sf->lang.inv.nsound = sf->nsnd;
    sf->lang.inv.phoneme = sf->ph;
    sf->lang.inv.nphoneme = sf->nph;
    return &sf->lang;
}

int clarus_lv_segments_cols(const clarus_lv_segfile *sf, uint32_t seg, uint32_t *seg_no,
                         uint32_t *first_frame, uint32_t *nframes)
{
    if (sf == NULL || seg >= sf->nrow)
        return CLARUS_E_ARG;
    if (seg_no)      *seg_no = sf->seg_no[seg];
    if (first_frame) *first_frame = sf->frame[seg];
    if (nframes)     *nframes = sf->frames[seg];
    return CLARUS_E_OK;
}

/* The id the file gives a name of its own: the one it has, or the next free one. */
static int lv_own_id(clarus_lv_segfile *sf, bool sound, const char *name, size_t n, uint16_t *id)
{
    lv_name **names = sound ? &sf->snd_name : &sf->ph_name;
    uint32_t *count = sound ? &sf->nsnd : &sf->nph;
    uint32_t *cap   = sound ? &sf->cap_snd : &sf->cap_ph;
    size_t max = sound ? sizeof sf->snd[0].name - 1 : sizeof sf->ph[0].sym;
    if (n == 0 || n > max)
        return lv_seg_fail(sf, "a %s name of %zu bytes", sound ? "sound" : "phoneme", n);
    for (uint32_t i = 0; i < *count; i++)
        if (strcmp((*names)[i].s, name) == 0) {
            *id = (uint16_t)i;
            return CLARUS_E_OK;
        }
    if (*count >= CLARUS_NONE - 1u)
        return lv_seg_fail(sf, "too many names");
    if (*count == *cap) {
        uint32_t ncap = *cap ? *cap * 2 : 64;
        lv_name *nn = realloc(*names, ncap * sizeof **names);
        if (nn == NULL)
            return CLARUS_E_NOMEM;
        *names = nn;
        if (sound) {
            clarus_pk_sound *np = realloc(sf->snd, ncap * sizeof *sf->snd);
            if (np == NULL)
                return CLARUS_E_NOMEM;
            sf->snd = np;
        } else {
            clarus_pk_phoneme *np = realloc(sf->ph, ncap * sizeof *sf->ph);
            if (np == NULL)
                return CLARUS_E_NOMEM;
            sf->ph = np;
        }
        *cap = ncap;
    }
    uint32_t i = *count;
    memset(&(*names)[i], 0, sizeof **names);
    memcpy((*names)[i].s, name, n);
    if (sound) {
        memset(&sf->snd[i], 0, sizeof sf->snd[i]);
        memcpy(sf->snd[i].name, name, n);
    } else {
        memset(&sf->ph[i], 0, sizeof sf->ph[i]);
        memcpy(sf->ph[i].sym, name, n);
    }
    *id = (uint16_t)i;
    (*count)++;
    return CLARUS_E_OK;
}

/* What reading one stretch carries from row to row. */
typedef struct lv_rd {
    clarus_lv_segfile     *sf;
    const clarus_langdata *L;
    clarus_stretch        *s;
    bool inv_snd, inv_ph;       /* names are looked up in L                                     */
    int  lineage;               /* 1: later lineage; 0: not; -1: no facts, the rows decide      */
    int  voice;                 /* the voice state of the last row that had one, or -1          */
    int  pause_run;             /* the first break of the pauses standing before the next word  */
} lv_rd;

#define LV_NUM(col, lo, hi, dst) do { \
        int64_t lv_v; \
        if (!lv_int(fld[col], (lo), (hi), &lv_v)) \
            return lv_seg_fail(sf, "column `%s` holds `%.40s`", lv_seg_cols[col], fld[col]); \
        (dst) = lv_v; \
    } while (0)

static int lv_pos(clarus_lv_segfile *sf, int col, const char *field, uint8_t *out)
{
    for (int i = 0; i < 4; i++)
        if (strcmp(field, lv_pos_name[i]) == 0) {
            *out = (uint8_t)i;
            return CLARUS_E_OK;
        }
    return lv_seg_fail(sf, "column `%s` holds `%.40s`", lv_seg_cols[col], field);
}

/* A count that may be a hyphen. */
static int lv_opt(clarus_lv_segfile *sf, int col, const char *field, int32_t *out)
{
    int64_t v;
    if (lv_hyphen(field)) {
        *out = CLARUS_NO_CHARS;
        return CLARUS_E_OK;
    }
    if (!lv_int(field, 0, INT32_MAX, &v))
        return lv_seg_fail(sf, "column `%s` holds `%.40s`", lv_seg_cols[col], field);
    *out = (int32_t)v;
    return CLARUS_E_OK;
}

/* sound, of: the name as bytes, then its id. */
static int lv_names(lv_rd *rd, char **fld, bool pause, clarus_seg *g)
{
    clarus_lv_segfile *sf = rd->sf;
    if (pause) {
        g->sound = CLARUS_SOUND_PAUSE;
    } else {
        long n = lv_unescape(fld[C_SOUND], false);
        if (n <= 0)
            return lv_seg_fail(sf, "column `sound` holds what is no name");
        if (rd->inv_snd) {
            int id = clarus_langdata_sound(rd->L, (const uint8_t *)fld[C_SOUND], (size_t)n);
            if (id < 0)
                return lv_seg_fail(sf, "unknown sound `%.20s`", fld[C_SOUND]);
            if (id == CLARUS_SOUND_PAUSE)
                return lv_seg_fail(sf, "the pause under another name, `%.20s`", fld[C_SOUND]);
            g->sound = (uint16_t)id;
        } else {
            int rc = lv_own_id(sf, true, fld[C_SOUND], (size_t)n, &g->sound);
            if (rc != CLARUS_E_OK)
                return rc;
        }
    }
    if (lv_hyphen(fld[C_OF])) {
        g->of = CLARUS_NONE;
    } else if (strcmp(fld[C_OF], "inserted") == 0) {
        g->of = CLARUS_OF_INSERTED;
    } else {
        long n = lv_unescape(fld[C_OF], false);
        if (n <= 0)
            return lv_seg_fail(sf, "column `of` holds what is no name");
        if (rd->inv_ph) {
            /* In Canadian French `of` can contain `0` or `h` outside the typable phoneme inventory;
               treat unknown symbols in `of` as unset (CLARUS_NONE) just like `-`. */
            int id = clarus_langdata_phoneme(rd->L, (const uint8_t *)fld[C_OF], (size_t)n);
            g->of = id < 0 ? CLARUS_NONE : (uint16_t)id;
        } else {
            int rc = lv_own_id(sf, false, fld[C_OF], (size_t)n, &g->of);
            if (rc != CLARUS_E_OK)
                return rc;
        }
    }
    return CLARUS_E_OK;
}

/* pieces: lengths with `+` between pieces and `^` inside one. */
static int lv_pieces(clarus_lv_segfile *sf, char *field, clarus_seg *g)
{
    int64_t piece[4], total = 0;
    int n = 0;
    for (char *p = field; ; ) {
        if (n == 4)
            return lv_seg_fail(sf, "more than four pieces");
        char *plus = strchr(p, '+');
        if (plus)
            *plus = 0;
        int64_t sum = 0;
        for (char *q = p; ; ) {
            char *hat = strchr(q, '^');
            int64_t v;
            if (hat)
                *hat = 0;
            if (!lv_int(q, 0, INT32_MAX, &v))
                return lv_seg_fail(sf, "column `pieces` holds `%.20s` among its lengths", q);
            sum += v;
            if (!hat)
                break;
            q = hat + 1;
        }
        piece[n++] = sum;
        total += sum;
        if (!plus)
            break;
        p = plus + 1;
    }
    if (total != g->dur)
        return lv_seg_fail(sf, "the pieces add up to %" PRId64 ", not to dur_ms", total);
    int k = 0;                      /* how many pieces the lead is */
    if (g->lead > 0) {
        int64_t acc = 0;
        while (k < n && acc != g->lead)
            acc += piece[k++];
        if (acc != g->lead)
            return lv_seg_fail(sf, "no first pieces add up to lead_ms");
    }
    int own = n - k;
    /* A zero-length interior (dur_ms == lead_ms) occurs in French (`R`, `?`) and Castilian
       Spanish (`J`) with a single-piece lead. */
    if (k > 2 || own < (k == 1 ? 0 : 1) || own > 2)
        return lv_seg_fail(sf, "a lead of %d pieces and a span of %d", k, own);
    g->fold = k == 2 ? (clarus_ms)piece[0] : 0;
    g->tail = own == 2 ? (clarus_ms)piece[n - 1] : 0;
    /* A first piece of a lead of two, or a second piece of the span, that has no length cannot
       be told from one that is not there once it is in the stretch. */
    if ((k == 2 && g->fold == 0) || (own == 2 && g->tail == 0))
        return lv_seg_fail(sf, "a piece of no length");
    return CLARUS_E_OK;
}

/* The nine voice numbers of a sound's row: the voice state they are, new or the one in force. */
static int lv_voice(lv_rd *rd, char **fld)
{
    clarus_lv_segfile *sf = rd->sf;
    clarus_voice_state v;
    memset(&v, 0, sizeof v);
    const char *pitch = fld[C_V_PITCH], *vol = fld[C_V_VOLUME];
    bool frac;
    if (rd->lineage >= 0) {
        frac = rd->lineage == 1;
    } else {
        /* No facts to go by. A fraction shows as a point, or as a volume multiplier that is a
           ratio (1 or 2) where a percentage is 0 or at least 100. */
        int64_t iv;
        frac = sf->saw_frac || strchr(pitch, '.') != NULL || strchr(vol, '.') != NULL ||
               lv_int(vol, 1, 99, &iv);
        if (frac) {                 /* and the file's own facts say so from here on */
            sf->saw_frac = true;
            sf->facts.flags |= CLARUS_LF_LATER_LINEAGE;
        }
    }
    v.frac = frac ? 1 : 0;
    for (int k = 0; k < CLARUS_VW_N; k++) {
        const char *field = fld[C_V_GENDER + k];
        int64_t x;
        bool ok = (frac && (k == CLARUS_VW_PITCH || k == CLARUS_VW_VOLUME))
                      ? lv_frac(field, &x) : lv_int(field, INT32_MIN, INT32_MAX, &x);
        if (!ok)
            return lv_seg_fail(sf, "column `%s` holds `%.40s`", lv_seg_cols[C_V_GENDER + k], field);
        v.work[k] = (int32_t)x;
    }
    if (rd->voice >= 0) {
        const clarus_voice_state *cur = &rd->s->voice[rd->voice];
        if (cur->frac == v.frac && memcmp(cur->work, v.work, sizeof v.work) == 0)
            return CLARUS_E_OK;
    }
    int i = clarus_stretch_add_voice(rd->s, &v);
    if (i < 0)
        return i;
    rd->voice = i;
    return CLARUS_E_OK;
}

/* The five phrase columns of a row against the phrase they name, which the row may begin. */
static int lv_phrase(lv_rd *rd, char **fld, uint16_t *out)
{
    clarus_lv_segfile *sf = rd->sf;
    clarus_stretch *s = rd->s;
    int64_t p, type, nuclear, tone, boundary, brk;
    LV_NUM(C_PHRASE, 0, CLARUS_NONE - 2, p);
    LV_NUM(C_P_TYPE, INT16_MIN, INT16_MAX, type);
    LV_NUM(C_P_NUCLEAR, INT16_MIN, INT16_MAX, nuclear);
    LV_NUM(C_P_PHRASE, INT16_MIN, INT16_MAX, tone);
    LV_NUM(C_P_BOUNDARY, INT16_MIN, INT16_MAX, boundary);
    LV_NUM(C_P_BREAK, INT16_MIN, INT16_MAX, brk);
    if (p == s->nphrase) {
        int i = clarus_stretch_add_phrase(s);
        if (i < 0)
            return i;
        clarus_phrase *ph = &s->phrase[i];
        ph->word0 = (uint16_t)s->nword;
        ph->type = (int16_t)type;
        ph->nuclear = (int16_t)nuclear;
        ph->tone = (int16_t)tone;
        ph->boundary = (int16_t)boundary;
        ph->brk = (int16_t)brk;
    } else if (p + 1 == s->nphrase) {
        const clarus_phrase *ph = &s->phrase[p];
        if (ph->type != type || ph->nuclear != nuclear || ph->tone != tone ||
            ph->boundary != boundary || ph->brk != brk)
            return lv_seg_fail(sf, "the rows of phrase %" PRId64 " do not agree about it", p);
    } else {
        return lv_seg_fail(sf, "phrase %" PRId64 " after phrase %d", p, (int)s->nphrase - 1);
    }
    *out = (uint16_t)p;
    return CLARUS_E_OK;
}

/* The syllable and word columns of a sound's row, with the units the row may begin. */
static int lv_units(lv_rd *rd, char **fld, uint32_t seg, clarus_seg *g)
{
    clarus_lv_segfile *sf = rd->sf;
    clarus_stretch *s = rd->s;
    int64_t y, ystress, w, accent, type, step, emph, brk, accent2 = 0, carry = 0;
    bool accent2_zero = false;
    int32_t chars = CLARUS_NO_CHARS, chars_src = CLARUS_NO_CHARS;
    int rc;
    LV_NUM(C_SYLL, 0, CLARUS_NONE - 2, y);
    LV_NUM(C_SYLL_STRESS, 0, 3, ystress);
    LV_NUM(C_WORD, 0, CLARUS_NONE - 2, w);
    LV_NUM(C_W_ACCENT, INT16_MIN, INT16_MAX, accent);
    LV_NUM(C_W_TYPE, INT16_MIN, INT16_MAX, type);
    LV_NUM(C_W_STEP, INT16_MIN, INT16_MAX, step);
    LV_NUM(C_W_EMPH, INT16_MIN, INT16_MAX, emph);
    LV_NUM(C_W_BREAK, INT16_MIN, INT16_MAX, brk);
    if (sf->ncol >= LV_SEG_DETAIL) {
        if ((rc = lv_opt(sf, C_CHARS, fld[C_CHARS], &chars)) != CLARUS_E_OK ||
            (rc = lv_opt(sf, C_CHARS_SRC, fld[C_CHARS_SRC], &chars_src)) != CLARUS_E_OK)
            return rc;
        /* `-` means no second accent level; an explicit `0` (e.g. Japanese literal readout of a
           refused annotation) sets CLARUS_W_ACCENT2_ZERO to preserve formatting on round-trip. */
        if (!lv_hyphen(fld[C_W_ACCENT2])) {
            LV_NUM(C_W_ACCENT2, 0, INT16_MAX, accent2);
            accent2_zero = accent2 == 0;
        }
    }
    if (sf->ncol >= LV_SEG_OURS)
        LV_NUM(C_CLARUS_CARRY, 0, 255, carry);

    bool new_word = w == s->nword;
    if (new_word) {
        int i = clarus_stretch_add_word(s);
        if (i < 0)
            return i;
        clarus_word *wd = &s->word[i];
        wd->phrase = g->phrase;
        wd->syl0 = (uint16_t)s->nsyl;
        wd->accent = (int16_t)accent;
        wd->type = (int16_t)type;
        wd->step = (int16_t)step;
        wd->emph = (int16_t)emph;
        wd->brk = (int16_t)brk;
        wd->accent2 = (int16_t)accent2;
        wd->flags = accent2_zero ? CLARUS_W_ACCENT2_ZERO : 0;
        wd->chars = chars;
        wd->chars_src = chars_src;
        wd->carry = (uint8_t)carry;
        wd->voice = (uint16_t)(rd->voice < 0 ? 0 : rd->voice);
        /* the pauses standing before it, each a break of its own, in the file's order */
        if (rd->pause_run >= 0) {
            uint32_t run = s->nbrk - (uint32_t)rd->pause_run;
            if (run > UINT8_MAX)
                return lv_seg_fail(sf, "%u pauses before one word", (unsigned)run);
            s->word[i].brk_before = (uint16_t)rd->pause_run;
            s->word[i].nbrk_before = (uint8_t)run;
        }
        s->phrase[g->phrase].nword++;
    } else if (w + 1 == s->nword) {
        const clarus_word *wd = &s->word[w];
        if (wd->phrase != g->phrase || wd->accent != accent || wd->type != type ||
            wd->step != step || wd->emph != emph || wd->brk != brk || wd->accent2 != accent2 ||
            ((wd->flags & CLARUS_W_ACCENT2_ZERO) != 0) != accent2_zero ||
            wd->chars != chars || wd->chars_src != chars_src || wd->carry != carry)
            return lv_seg_fail(sf, "the rows of word %" PRId64 " do not agree about it", w);
    } else {
        return lv_seg_fail(sf, "word %" PRId64 " after word %d", w, (int)s->nword - 1);
    }

    if (y == s->nsyl) {
        int i = clarus_stretch_add_syl(s);
        if (i < 0)
            return i;
        s->syl[i].word = (uint16_t)w;
        s->syl[i].stress = (uint8_t)ystress;
        s->syl[i].seg0 = (uint16_t)seg;
        s->word[w].nsyl++;
    } else if (y + 1 == s->nsyl) {
        clarus_syl *sy = &s->syl[y];
        if (sy->stress != ystress || (uint32_t)sy->seg0 + sy->nseg != seg)
            return lv_seg_fail(sf, "the rows of syllable %" PRId64 " do not stand together", y);
        if (new_word) {
            /* The syllable runs on from the word before into this one: a word-final consonant
               carried over to the vowel that begins the next word (French: `Les amis` is the
               syllables l-e, z-a, m-i, the z a sound of the first word). The syllable is the
               word's in which it ends, and its sounds so far are the ones carried over
               (clarus_seg.link). The word they came from may be left with no syllable (`n'est`). */
            s->word[sy->word].nsyl--;
            sy->word = (uint16_t)w;
            s->word[w].syl0 = (uint16_t)y;
            s->word[w].nsyl++;
            for (uint32_t k = sy->seg0; k < seg; k++)
                s->seg[k].link = 1;
        } else if (sy->word != w) {
            return lv_seg_fail(sf, "the rows of syllable %" PRId64 " do not stand together", y);
        }
    } else {
        return lv_seg_fail(sf, "syllable %" PRId64 " after syllable %d", y, (int)s->nsyl - 1);
    }
    s->syl[y].nseg++;
    g->syl = (uint16_t)y;
    g->word = (uint16_t)w;
    rd->pause_run = -1;
    return CLARUS_E_OK;
}

/* A pause's row: its break. */
static int lv_pause(lv_rd *rd, char **fld, clarus_seg *g)
{
    clarus_lv_segfile *sf = rd->sf;
    clarus_stretch *s = rd->s;
    for (int c = C_STRESS; c <= C_W_BREAK; c++)
        if (!lv_hyphen(fld[c]))
            return lv_seg_fail(sf, "a pause with a `%s`", lv_seg_cols[c]);
    int b = clarus_stretch_add_break(s);
    if (b < 0)
        return b;
    clarus_break *bk = &s->brk[b];
    bk->in_phrase = g->phrase != CLARUS_NONE;
    bk->phrase = g->phrase;
    bk->after_word = (uint16_t)(s->nword ? s->nword - 1 : CLARUS_NONE);
    bk->ctl = CLARUS_NONE;
    bk->chars = CLARUS_NO_CHARS;
    if (sf->ncol >= LV_SEG_DETAIL) {
        int rc;
        for (int c = C_V_GENDER; c <= C_W_ACCENT2; c++)
            if (!lv_hyphen(fld[c]))
                return lv_seg_fail(sf, "a pause with a `%s`", lv_seg_cols[c]);
        if (sf->ncol >= LV_SEG_OURS && !lv_hyphen(fld[C_CLARUS_CARRY]))
            return lv_seg_fail(sf, "a pause with a carry");
        for (int k = 1; k <= CLARUS_PAUSE_VOICE; k++)
            if (strcmp(fld[C_PAUSE], lv_pause_name[k]) == 0)
                bk->pause = (uint8_t)k;
        if (bk->pause == 0)
            return lv_seg_fail(sf, "column `pause` holds `%.40s`", fld[C_PAUSE]);
        /* a length is printed for the two kinds that have one and for no other */
        if (bk->pause == CLARUS_PAUSE_VOICE) {
            if (!lv_hyphen(fld[C_PAUSE_MS]))
                return lv_seg_fail(sf, "a `voice` pause with a length");
        } else {
            int64_t ms;
            LV_NUM(C_PAUSE_MS, 0, INT32_MAX, ms);
            bk->ms = (int32_t)ms;
        }
        if (!lv_hyphen(fld[C_PAUSE_TEXT])) {
            long n = lv_unescape(fld[C_PAUSE_TEXT], false);
            if (n <= 0 || (size_t)n >= sizeof bk->text)
                return lv_seg_fail(sf, "column `pause_text` holds what the stretch cannot");
            memcpy(bk->text, fld[C_PAUSE_TEXT], (size_t)n);
        }
        if ((rc = lv_opt(sf, C_CHARS, fld[C_CHARS], &bk->chars)) != CLARUS_E_OK ||
            (rc = lv_opt(sf, C_CHARS_SRC, fld[C_CHARS_SRC], &bk->chars_src)) != CLARUS_E_OK)
            return rc;
    }
    g->syl = g->word = CLARUS_NONE;
    g->brk = (uint16_t)b;
    if (rd->pause_run < 0)
        rd->pause_run = b;
    return CLARUS_E_OK;
}

/* One row into the stretch. */
static int lv_row(lv_rd *rd, char **fld)
{
    clarus_lv_segfile *sf = rd->sf;
    clarus_stretch *s = rd->s;
    clarus_seg g;
    int64_t v;
    int rc;
    memset(&g, 0, sizeof g);
    bool pause = strcmp(fld[C_SOUND], "_") == 0;

    LV_NUM(C_START, 0, INT32_MAX, g.start);
    LV_NUM(C_DUR, 0, INT32_MAX, g.dur);
    LV_NUM(C_LEAD, 0, INT32_MAX, g.lead);
    if (g.lead > g.dur)
        return lv_seg_fail(sf, "a lead longer than its segment");
    LV_NUM(C_FLUSH, 0, 1, v);
    g.flush = (uint8_t)v;
    LV_NUM(C_FINAL, 0, 1, v);
    g.final = (uint8_t)v;
    if (lv_hyphen(fld[C_ONSET]))                        g.onset = CLARUS_ONSET_NONE;
    else if (strcmp(fld[C_ONSET], "h") == 0)            g.onset = CLARUS_ONSET_H;
    else if (strcmp(fld[C_ONSET], "glottal") == 0)      g.onset = CLARUS_ONSET_GLOTTAL;
    else if (strcmp(fld[C_ONSET], "hh") == 0)           g.onset = CLARUS_ONSET_HH;
    else return lv_seg_fail(sf, "column `onset` holds `%.40s`", fld[C_ONSET]);
    if ((rc = lv_names(rd, fld, pause, &g)) != CLARUS_E_OK)
        return rc;

    /* the phrase first: a word or a break that this row begins lies in it */
    g.phrase = CLARUS_NONE;
    if (!lv_hyphen(fld[C_PHRASE])) {
        if ((rc = lv_phrase(rd, fld, &g.phrase)) != CLARUS_E_OK ||
            (rc = lv_pos(sf, C_PHRASE_POS, fld[C_PHRASE_POS], &g.phrase_pos)) != CLARUS_E_OK)
            return rc;
    } else {
        if (!pause)
            return lv_seg_fail(sf, "a sound in no phrase");
        for (int c = C_PHRASE_POS; c <= C_P_BREAK; c++)
            if (!lv_hyphen(fld[c]))
                return lv_seg_fail(sf, "a `%s` and no phrase", lv_seg_cols[c]);
    }

    if (sf->ncol >= LV_SEG_DETAIL) {
        if ((rc = lv_pieces(sf, fld[C_PIECES], &g)) != CLARUS_E_OK)
            return rc;
        if (!pause) {
            for (int c = C_PAUSE; c <= C_PAUSE_TEXT; c++)
                if (!lv_hyphen(fld[c]))
                    return lv_seg_fail(sf, "a sound with a `%s`", lv_seg_cols[c]);
            if ((rc = lv_voice(rd, fld)) != CLARUS_E_OK)
                return rc;
        }
    }
    g.voice = (uint16_t)(rd->voice < 0 ? 0 : rd->voice);
    g.setup = CLARUS_NONE;
    g.timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET;

    if (pause) {
        g.kind = g.final ? CLARUS_SEG_CLOSING_PAUSE : CLARUS_SEG_PAUSE;
        if ((rc = lv_pause(rd, fld, &g)) != CLARUS_E_OK)
            return rc;
        if (g.final)
            s->brk_final = g.brk;
    } else {
        g.kind = CLARUS_SEG_PHONE;
        g.brk = CLARUS_NONE;
        LV_NUM(C_STRESS, 0, 3, v);
        g.stress = (uint8_t)v;
        if ((rc = lv_pos(sf, C_SYLL_POS, fld[C_SYLL_POS], &g.syl_pos)) != CLARUS_E_OK ||
            (rc = lv_pos(sf, C_WORD_POS, fld[C_WORD_POS], &g.word_pos)) != CLARUS_E_OK ||
            (rc = lv_units(rd, fld, s->nseg, &g)) != CLARUS_E_OK)
            return rc;
    }
    int i = clarus_stretch_add_seg(s);
    if (i < 0)
        return i;
    s->seg[i] = g;
    return CLARUS_E_OK;
}

/* clarus_lv_segments_next's field list, on the scratch stack (base/scratch.h). */
struct segments_tmp {
    char *fld[LV_MAXCOL];
};

static int segments_next_with(clarus_lv_segfile *sf, const clarus_langdata *L, clarus_arena *a,
                              clarus_stretch **out, struct segments_tmp *t)
{
    if (out == NULL)
        return CLARUS_E_ARG;
    *out = NULL;
    if (sf == NULL || a == NULL)
        return CLARUS_E_ARG;
    sf->where[0] = 0;
    sf->nrow = 0;

    lv_rd rd;
    memset(&rd, 0, sizeof rd);
    rd.sf = sf;
    rd.L = L;
    rd.inv_snd = L != NULL && L->inv.sound != NULL && L->inv.nsound != 0;
    rd.inv_ph = L != NULL && L->inv.phoneme != NULL && L->inv.nphoneme != 0;
    rd.lineage = (L != NULL && L->inv.facts != NULL)
                     ? ((L->inv.facts->flags & CLARUS_LF_LATER_LINEAGE) ? 1 : 0) : -1;
    rd.voice = -1;
    rd.pause_run = -1;
    memset(&sf->facts, 0, sizeof sf->facts);
    if (L != NULL && L->inv.facts != NULL)
        sf->facts = *L->inv.facts;
    else if (sf->saw_frac)
        sf->facts.flags |= CLARUS_LF_LATER_LINEAGE;
    if (!rd.inv_snd && sf->nsnd == 0) {
        uint16_t id;                /* the pause is sound 0 of the file's own ids */
        int rc = lv_own_id(sf, true, "_", 1, &id);
        if (rc != CLARUS_E_OK)
            return rc;
        sf->snd[0].klass = CLARUS_CL_PAUSE;
        sf->snd[0].flags = CLARUS_SNF_PAUSE;
    }

    for (;;) {
        if (!sf->pending) {
            size_t len;
            int rc = lv_getline(sf->f, &sf->line, &sf->cap, &len);
            if (rc == 0)
                break;
            sf->lineno++;
            if (rc < 0)
                return rc == CLARUS_E_DATA ? lv_seg_fail(sf, "a zero byte") : rc;
        }
        /* The stretch a row belongs to is its second field; look before the line is cut up. */
        {
            const char *t1 = strchr(sf->line, '\t');
            const char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
            char num[24];
            int64_t st;
            if (t2 == NULL || (size_t)(t2 - t1 - 1) >= sizeof num)
                return lv_seg_fail(sf, "not a row");
            memcpy(num, t1 + 1, (size_t)(t2 - t1 - 1));
            num[t2 - t1 - 1] = 0;
            if (!lv_int(num, 0, UINT32_MAX - 1, &st))
                return lv_seg_fail(sf, "column `stretch` holds `%.20s`", num);
            if (rd.s != NULL && (uint32_t)st != rd.s->index) {
                sf->pending = true;
                break;
            }
        }
        sf->pending = false;
        char **fld = t->fld;
        int n = lv_split(sf->line, fld, LV_MAXCOL);
        if (n != sf->ncol)
            return lv_seg_fail(sf, "a row that has not the header row's %d fields", sf->ncol);
        int64_t utt, st, seg, frame, frames;
        LV_NUM(C_UTT, 1, UINT32_MAX - 1, utt);
        LV_NUM(C_STRETCH, 0, UINT32_MAX - 1, st);
        LV_NUM(C_SEG, 0, UINT32_MAX - 1, seg);
        LV_NUM(C_FRAME, 0, UINT32_MAX - 1, frame);
        LV_NUM(C_FRAMES, 0, UINT32_MAX - 1, frames);
        if (rd.s == NULL) {
            int rc = clarus_stretch_new(a, &rd.s);
            if (rc != CLARUS_E_OK)
                return rc;
            rd.s->utt = (uint32_t)utt;
            rd.s->index = (uint32_t)st;
            rd.s->first_seg = (uint32_t)seg;
        } else if (utt != rd.s->utt || seg != (int64_t)rd.s->first_seg + rd.s->nseg) {
            return lv_seg_fail(sf, "the rows of stretch %" PRId64 " do not run on", st);
        }
        if (sf->nrow == sf->cap_row) {
            uint32_t ncap = sf->cap_row ? sf->cap_row * 2 : 64;
            uint32_t *p1 = realloc(sf->seg_no, ncap * sizeof *p1);
            if (p1) sf->seg_no = p1;
            uint32_t *p2 = realloc(sf->frame, ncap * sizeof *p2);
            if (p2) sf->frame = p2;
            uint32_t *p3 = realloc(sf->frames, ncap * sizeof *p3);
            if (p3) sf->frames = p3;
            if (!p1 || !p2 || !p3)
                return CLARUS_E_NOMEM;
            sf->cap_row = ncap;
        }
        int rc = lv_row(&rd, fld);
        if (rc != CLARUS_E_OK)
            return rc;
        sf->seg_no[sf->nrow] = (uint32_t)seg;
        sf->frame[sf->nrow] = (uint32_t)frame;
        sf->frames[sf->nrow] = (uint32_t)frames;
        sf->nrow++;
    }
    if (rd.s == NULL)
        return 0;
    *out = rd.s;
    return 1;
}

int clarus_lv_segments_next(clarus_lv_segfile *sf, const clarus_langdata *L, clarus_arena *a, clarus_stretch **out)
{
    size_t mark = clarus_scratch_mark();
    struct segments_tmp *t = CLARUS_SCRATCH_NEW(struct segments_tmp, 1);
    int rc = t != NULL ? segments_next_with(sf, L, a, out, t) : CLARUS_E_NOMEM;

    if (t == NULL && out != NULL)
        *out = NULL;
    clarus_scratch_release(mark);
    return rc;
}

/* ---- L5: the stream file --------------------------------------------------------------------------- */

static const char *const lv_pts_cols[10] = {
    "utt", "stretch", "point", "time_ms", "param", "value", "seg", "seg_at", "kind", "clarus_rule"
};
static const char *const lv_kind_name[3] = { "point", "hold", "refused" };          /* CLARUS_PT_* */

int clarus_lv_streams_header(FILE *f)
{
    if (f == NULL)
        return CLARUS_E_ARG;
    for (int i = 0; i < 10; i++)
        fprintf(f, "%s%c", lv_pts_cols[i], i < 9 ? '\t' : '\n');
    return lv_io(f);
}

uint32_t clarus_lv_seg_at(const clarus_stretch *s, clarus_ms t)
{
    if (s == NULL || s->nseg == 0 || t < 0)
        return CLARUS_NONE;
    if (t == 0)
        return 0;
    for (uint32_t i = 0; i < s->nseg; i++) {
        int64_t start = s->seg[i].start;
        if (start < t && t <= start + s->seg[i].dur)
            return i;
    }
    return CLARUS_NONE;
}

int clarus_lv_streams_row(FILE *f, const clarus_stretch *s, uint32_t point_no, const clarus_point *p,
                       uint32_t seg_at)
{
    if (f == NULL || s == NULL || p == NULL || p->track >= CLARUS_TRACK_N || p->kind > CLARUS_PT_REFUSED)
        return CLARUS_E_ARG;
    fprintf(f, "%" PRIu32 "\t%" PRIu32 "\t%" PRIu32 "\t%" PRId32 "\t%s\t%" PRId32 "\t",
            s->utt, s->index, point_no, p->t, clarus_frame_name[clarus_track_pos[p->track]], p->v);
    if (p->seg == CLARUS_NONE)
        fputs("-\t", f);
    else
        fprintf(f, "%" PRIu32 "\t", s->first_seg + p->seg);
    if (seg_at == CLARUS_NONE)
        fputs("-\t", f);
    else
        fprintf(f, "%" PRIu32 "\t", s->first_seg + seg_at);
    fprintf(f, "%s\t%" PRIu32 "\n", lv_kind_name[p->kind], p->rule);
    return lv_io(f);
}

int clarus_lv_streams_read(FILE *f, clarus_lv_streamrow **rows, size_t *n)
{
    return clarus_lv_streams_read_at(f, rows, n, NULL);
}

int clarus_lv_streams_read_at(FILE *f, clarus_lv_streamrow **rows, size_t *n, uint64_t *bad_line)
{
    if (rows == NULL || n == NULL)
        return CLARUS_E_ARG;
    *rows = NULL;
    *n = 0;
    if (bad_line)
        *bad_line = 0;
    if (f == NULL)
        return CLARUS_E_ARG;
    char *line = NULL, *fld[12];
    size_t cap = 0, len, count = 0, room = 0;
    uint64_t lineno = 1;
    clarus_lv_streamrow *out = NULL;
    int ncol = 0;
    int rc = lv_getline(f, &line, &cap, &len);
    if (rc == 1) {
        ncol = lv_split(line, fld, 11);
        rc = (ncol == 9 || ncol == 10) ? CLARUS_E_OK : CLARUS_E_DATA;
        for (int i = 0; rc == CLARUS_E_OK && i < ncol; i++)
            if (strcmp(fld[i], lv_pts_cols[i]) != 0)
                rc = CLARUS_E_DATA;
    } else if (rc == 0) {
        rc = CLARUS_E_DATA;
    }
    while (rc == CLARUS_E_OK) {
        int got = lv_getline(f, &line, &cap, &len);
        if (got == 0)
            break;
        lineno++;
        if (got < 0) {
            rc = got;
            break;
        }
        if (count == room) {
            size_t nroom = room ? room * 2 : 1024;
            clarus_lv_streamrow *p = realloc(out, nroom * sizeof *p);
            if (p == NULL) {
                rc = CLARUS_E_NOMEM;
                break;
            }
            out = p;
            room = nroom;
        }
        clarus_lv_streamrow *r = &out[count];
        int64_t utt, st, pt, t, v, seg = -1, seg_at = -1, rule = 0;
        memset(r, 0, sizeof *r);
        rc = CLARUS_E_DATA;
        if (lv_split(line, fld, 11) != ncol)
            break;
        int pos = clarus_frame_find(fld[4]);
        int track = pos < 0 ? -1 : clarus_frame_track(pos);
        int kind = -1;
        for (int k = 0; k < 3; k++)
            if (strcmp(fld[8], lv_kind_name[k]) == 0)
                kind = k;
        if (!lv_int(fld[0], 1, UINT32_MAX - 1, &utt) || !lv_int(fld[1], 0, UINT32_MAX - 1, &st) ||
            !lv_int(fld[2], 0, UINT32_MAX - 1, &pt) || !lv_int(fld[3], 0, INT32_MAX, &t) ||
            track < 0 || !lv_int(fld[5], INT32_MIN, INT32_MAX, &v) || kind < 0 ||
            (!lv_hyphen(fld[6]) && !lv_int(fld[6], 0, UINT32_MAX - 1, &seg)) ||
            (!lv_hyphen(fld[7]) && !lv_int(fld[7], 0, UINT32_MAX - 1, &seg_at)) ||
            (ncol == 10 && !lv_int(fld[9], 0, UINT32_MAX, &rule)))
            break;
        r->utt = (uint32_t)utt;
        r->stretch = (uint32_t)st;
        r->point = (uint32_t)pt;
        r->p.t = (clarus_ms)t;
        r->p.v = (int32_t)v;
        r->p.track = (uint8_t)track;
        r->p.kind = (uint8_t)kind;
        r->p.rule = (uint32_t)rule;
        r->seg = seg < 0 ? CLARUS_LV_NONE : (uint32_t)seg;
        r->seg_at = seg_at < 0 ? CLARUS_LV_NONE : (uint32_t)seg_at;
        r->p.seg = (seg < 0 || seg >= CLARUS_NONE) ? CLARUS_NONE : (uint16_t)seg;
        count++;
        rc = CLARUS_E_OK;
    }
    free(line);
    if (rc != CLARUS_E_OK) {
        free(out);
        if (bad_line)
            *bad_line = lineno;
        return rc;
    }
    *rows = out;
    *n = count;
    return CLARUS_E_OK;
}

/* ---- L6: the frame file ---------------------------------------------------------------------------- */

#define LV_FRAME_FORMAT CLARUS_LV_FRAMES_FORMAT

static const char *const lv_setting[10] = {
    "SR", "NF", "RS", "GV", "GH", "GF", "G0", "OS", "time_scale", "volume"
};

static int32_t *lv_setting_at(clarus_setup *su, int k)
{
    switch (k) {
    case 0: return &su->SR;
    case 1: return &su->NF;
    case 2: return &su->RS;
    case 3: return &su->GV;
    case 4: return &su->GH;
    case 5: return &su->GF;
    case 6: return &su->G0;
    case 7: return &su->OS;
    case 8: return &su->time_scale;
    default: return &su->volume;
    }
}

int clarus_lv_frames_head(FILE *f, const clarus_setup *first)
{
    if (f == NULL)
        return CLARUS_E_ARG;
    fputs("# format=" LV_FRAME_FORMAT "\n# clarus=1\n", f);
    if (first != NULL) {
        clarus_setup su = *first;
        for (int k = 0; k < 10; k++)
            fprintf(f, "# %s=%" PRId32 "\n", lv_setting[k], *lv_setting_at(&su, k));
    }
    fputs("frame\toffset\tlength", f);
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        fprintf(f, "\t%s", clarus_frame_name[p]);
    fputc('\n', f);
    return lv_io(f);
}

int clarus_lv_frames_utterance(FILE *f, uint32_t utt, int32_t wave_rate, int64_t wave_samples, bool direct)
{
    if (f == NULL)
        return CLARUS_E_ARG;
    fprintf(f, "# utterance=%" PRIu32 " wave_rate=%" PRId32 " wave_samples=%" PRId64 " wave=%s\n",
            utt, wave_rate, wave_samples, direct ? "direct" : "converted");
    return lv_io(f);
}

int clarus_lv_frames_call(FILE *f, int op, const clarus_setup *setup)
{
    if (f == NULL)
        return CLARUS_E_ARG;
    switch (op) {
    case CLARUS_OP_CREATE: fputs("# create\n", f); break;
    case CLARUS_OP_OPEN:   fputs("# open\n", f); break;
    case CLARUS_OP_CLOSE:  fputs("# close\n", f); break;
    case CLARUS_OP_VOLUME:
        if (setup == NULL)
            return CLARUS_E_ARG;
        fprintf(f, "# volume=%" PRId32 "\n", setup->volume);
        break;
    case CLARUS_OP_CONFIGURE: {
        if (setup == NULL)
            return CLARUS_E_ARG;
        clarus_setup su = *setup;
        fputs("# configure", f);
        for (int k = 0; k < 9; k++)
            fprintf(f, " %s=%" PRId32, lv_setting[k], *lv_setting_at(&su, k));
        fputc('\n', f);
        break;
    }
    default:
        return CLARUS_E_ARG;           /* a frame is a row: clarus_lv_frames_row */
    }
    return lv_io(f);
}

int clarus_lv_frames_row(FILE *f, uint32_t frame_no, int64_t offset, int32_t length,
                      const int32_t frame[CLARUS_FRAME_N])
{
    if (f == NULL || frame == NULL)
        return CLARUS_E_ARG;
    fprintf(f, "%" PRIu32 "\t%" PRId64 "\t%" PRId32, frame_no, offset, length);
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        fprintf(f, "\t%" PRId32, frame[p]);
    fputc('\n', f);
    return lv_io(f);
}

struct clarus_lv_framefile {
    FILE    *f;
    char    *line;  size_t cap;
    uint64_t lineno;
    bool     lead3;                 /* rows have the three leading columns */
    bool     has_settings;
    uint32_t rows;                  /* rows read so far */
    clarus_lv_frameinfo info;
    char     where[160];
};

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static int lv_frm_fail(clarus_lv_framefile *ff, const char *fmt, ...)
{
    va_list ap;
    int n = snprintf(ff->where, sizeof ff->where, "line %" PRIu64 ": ", ff->lineno);
    va_start(ap, fmt);
    vsnprintf(ff->where + n, sizeof ff->where - (size_t)n, fmt, ap);
    va_end(ap);
    return CLARUS_E_DATA;
}

/* "NAME=VALUE" with NAME one of the first `count` settings: its number, or -1. */
static int lv_setting_of(const char *tok, int count, int64_t *value)
{
    const char *eq = strchr(tok, '=');
    if (eq == NULL)
        return -1;
    for (int k = 0; k < count; k++)
        if (strlen(lv_setting[k]) == (size_t)(eq - tok) &&
            strncmp(tok, lv_setting[k], (size_t)(eq - tok)) == 0)
            return lv_int(eq + 1, INT32_MIN, INT32_MAX, value) ? k : -1;
    return -1;
}

int clarus_lv_frames_open(FILE *f, clarus_lv_framefile **out, clarus_setup *head)
{
    if (out == NULL)
        return CLARUS_E_ARG;
    *out = NULL;
    if (f == NULL || head == NULL)
        return CLARUS_E_ARG;
    clarus_lv_framefile *ff = calloc(1, sizeof *ff);
    if (ff == NULL)
        return CLARUS_E_NOMEM;
    ff->f = f;
    memset(head, 0, sizeof *head);
    unsigned seen = 0;
    int rc;
    for (;;) {
        size_t len;
        rc = lv_getline(f, &ff->line, &ff->cap, &len);
        if (rc <= 0) {
            if (rc == 0)
                rc = CLARUS_E_DATA;    /* no header row */
            break;
        }
        ff->lineno++;
        rc = CLARUS_E_OK;
        if (len == 0)
            continue;
        if (ff->line[0] != '#')
            break;                  /* the header row */
        /* a head line: "# NAME=VALUE" is a setting, the format, or commentary; anything else
           is commentary too */
        const char *tok = ff->line + 1;
        if (*tok == ' ')
            tok++;
        if (strncmp(tok, "format=", 7) == 0) {
            if (strcmp(tok + 7, LV_FRAME_FORMAT) != 0) {
                rc = CLARUS_E_DATA;
                break;
            }
            continue;
        }
        const char *eq = strchr(tok, '=');
        if (eq == NULL)
            continue;
        for (int k = 0; k < 10; k++) {
            if (strlen(lv_setting[k]) != (size_t)(eq - tok) ||
                strncmp(tok, lv_setting[k], (size_t)(eq - tok)) != 0)
                continue;
            int64_t v;
            if ((seen & (1u << k)) || lv_setting_of(tok, 10, &v) != k)
                rc = CLARUS_E_DATA;    /* a setting twice, or one that is no number */
            else
                *lv_setting_at(head, k) = (int32_t)v;
            seen |= 1u << k;
        }
        if (rc != CLARUS_E_OK)
            break;
    }
    if (rc == CLARUS_E_OK && seen != 0 && seen != 0x3FFu)
        rc = CLARUS_E_DATA;            /* some of the ten and not all */
    if (rc == CLARUS_E_OK) {
        char *fld[CLARUS_FRAME_N + 4];
        int n = lv_split(ff->line, fld, CLARUS_FRAME_N + 3);
        int skip = n == CLARUS_FRAME_N + 3 ? 3 : 0;
        if (n != CLARUS_FRAME_N + skip)
            rc = CLARUS_E_DATA;
        if (rc == CLARUS_E_OK && skip &&
            (strcmp(fld[0], "frame") != 0 || strcmp(fld[1], "offset") != 0 ||
             strcmp(fld[2], "length") != 0))
            rc = CLARUS_E_DATA;
        for (int p = 0; rc == CLARUS_E_OK && p < CLARUS_FRAME_N; p++)
            if (strcmp(fld[skip + p], clarus_frame_name[p]) != 0)
                rc = CLARUS_E_DATA;
        ff->lead3 = skip != 0;
    }
    if (rc != CLARUS_E_OK) {
        free(ff->line);
        free(ff);
        return rc;
    }
    ff->has_settings = seen != 0;
    *out = ff;
    return CLARUS_E_OK;
}

void clarus_lv_frames_close(clarus_lv_framefile *ff)
{
    if (ff == NULL)
        return;
    free(ff->line);
    free(ff);
}

bool clarus_lv_frames_has_settings(const clarus_lv_framefile *ff)
{
    return ff != NULL && ff->has_settings;
}

void clarus_lv_frames_info(const clarus_lv_framefile *ff, clarus_lv_frameinfo *out)
{
    if (out == NULL)
        return;
    if (ff == NULL)
        memset(out, 0, sizeof *out);
    else
        *out = ff->info;
}

const char *clarus_lv_frames_where(const clarus_lv_framefile *ff)
{
    return ff ? ff->where : "";
}

/* The words after "# configure" or "# utterance=...", one at a time. */
static char *lv_word(char **rest)
{
    char *p = *rest;
    while (*p == ' ')
        p++;
    if (*p == 0)
        return NULL;
    char *end = strchr(p, ' ');
    if (end) {
        *end = 0;
        *rest = end + 1;
    } else {
        *rest = p + strlen(p);
    }
    return p;
}

int clarus_lv_frames_next(clarus_lv_framefile *ff, int32_t frame[CLARUS_FRAME_N], clarus_setup *setup)
{
    if (ff == NULL || frame == NULL || setup == NULL)
        return CLARUS_E_ARG;
    ff->where[0] = 0;
    for (;;) {
        size_t len;
        int rc = lv_getline(ff->f, &ff->line, &ff->cap, &len);
        if (rc == 0)
            return CLARUS_FL_EOF;
        ff->lineno++;
        if (rc < 0)
            return rc == CLARUS_E_DATA ? lv_frm_fail(ff, "a zero byte") : rc;
        char *line = ff->line;
        if (len == 0 || (line[0] == '#' && line[1] == '#'))
            continue;
        memset(&ff->info, 0, sizeof ff->info);
        if (line[0] != '#') {
            char *fld[CLARUS_FRAME_N + 4];
            int want = CLARUS_FRAME_N + (ff->lead3 ? 3 : 0);
            int64_t v;
            if (lv_split(line, fld, CLARUS_FRAME_N + 3) != want)
                return lv_frm_fail(ff, "a row that has not %d values", want);
            ff->info.frame_no = ff->rows;
            ff->info.offset = -1;
            ff->info.length = -1;
            if (ff->lead3) {
                if (!lv_int(fld[0], 0, UINT32_MAX - 1, &v))
                    return lv_frm_fail(ff, "column `frame` holds `%.40s`", fld[0]);
                ff->info.frame_no = (uint32_t)v;
                if (!lv_int(fld[1], 0, INT64_MAX, &ff->info.offset))
                    return lv_frm_fail(ff, "column `offset` holds `%.40s`", fld[1]);
                if (!lv_int(fld[2], 0, INT32_MAX, &v))
                    return lv_frm_fail(ff, "column `length` holds `%.40s`", fld[2]);
                ff->info.length = (int32_t)v;
            }
            for (int p = 0; p < CLARUS_FRAME_N; p++) {
                const char *field = fld[p + (ff->lead3 ? 3 : 0)];
                if (!lv_int(field, INT32_MIN, INT32_MAX, &v))
                    return lv_frm_fail(ff, "column `%s` holds `%.40s`", clarus_frame_name[p], field);
                frame[p] = (int32_t)v;
            }
            ff->rows++;
            return CLARUS_FL_ROW;
        }
        if (strcmp(line, "# open") == 0)   return CLARUS_FL_OPEN;
        if (strcmp(line, "# close") == 0)  return CLARUS_FL_CLOSE;
        if (strcmp(line, "# create") == 0) return CLARUS_FL_CREATE;
        if (strncmp(line, "# volume=", 9) == 0) {
            int64_t v;
            if (!lv_int(line + 9, INT32_MIN, INT32_MAX, &v))
                return lv_frm_fail(ff, "a volume that is no number");
            setup->volume = (int32_t)v;
            return CLARUS_FL_VOLUME;
        }
        if (strncmp(line, "# configure", 11) == 0 && (line[11] == ' ' || line[11] == 0)) {
            char *rest = line + 11, *tok;
            while ((tok = lv_word(&rest)) != NULL) {
                int64_t v;
                int k = lv_setting_of(tok, 9, &v);
                if (k < 0)
                    return lv_frm_fail(ff, "configure with `%.40s`", tok);
                *lv_setting_at(setup, k) = (int32_t)v;
                ff->info.named |= 1u << k;
            }
            return CLARUS_FL_CONFIGURE;
        }
        if (strncmp(line, "# utterance=", 12) == 0) {
            char *rest = line + 2, *tok;
            while ((tok = lv_word(&rest)) != NULL) {
                int64_t v;
                if (strncmp(tok, "utterance=", 10) == 0 && lv_int(tok + 10, 1, UINT32_MAX - 1, &v))
                    ff->info.utt = (uint32_t)v;
                else if (strncmp(tok, "wave_rate=", 10) == 0 && lv_int(tok + 10, 0, INT32_MAX, &v))
                    ff->info.wave_rate = (int32_t)v;
                else if (strncmp(tok, "wave_samples=", 13) == 0 && lv_int(tok + 13, 0, INT64_MAX, &v))
                    ff->info.wave_samples = v;
                else if (strcmp(tok, "wave=direct") == 0)
                    ff->info.direct = true;
                else if (strcmp(tok, "wave=converted") == 0)
                    ff->info.direct = false;
                else
                    return lv_frm_fail(ff, "an utterance line with `%.40s`", tok);
            }
            return CLARUS_FL_UTTERANCE;
        }
        return lv_frm_fail(ff, "a `#` line that is none of the format's");
    }
}

/* ---- LE: the event lines ---------------------------------------------------------------------------- */

static const char *const lv_ev_name[CLARUS_LE_END + 1] = {
    NULL, "phoneme", "index", "string", "audio", "word", "phonemes", "waveform", "message",
    "filtered", "end"
};

int clarus_lv_event_line(FILE *f, const clarus_lv_evline *ln)
{
    if (f == NULL || ln == NULL || ln->kind < CLARUS_LE_PHONEME || ln->kind > CLARUS_LE_END ||
        (ln->ntext != 0 && ln->text == NULL))
        return CLARUS_E_ARG;
    fprintf(f, "%" PRId64 "\t%s\t", ln->samples, lv_ev_name[ln->kind]);
    switch (ln->kind) {
    case CLARUS_LE_PHONEME:
        lv_put_escaped(f, ln->text, ln->ntext, true);
        fprintf(f, "\t0x%08" PRIx32, ln->language);
        for (int i = 0; i < 8; i++)
            fprintf(f, "\t%u", (unsigned)ln->mouth[i]);
        break;
    case CLARUS_LE_STRING: case CLARUS_LE_AUDIO: case CLARUS_LE_PHONEMES: case CLARUS_LE_FILTERED:
        lv_put_escaped(f, ln->text, ln->ntext, true);
        break;
    case CLARUS_LE_INDEX: case CLARUS_LE_WORD: case CLARUS_LE_WAVEFORM:
        fprintf(f, "%" PRId64, ln->value);
        break;
    default:                        /* message, end */
        fprintf(f, "%" PRId64 "\t%" PRId64, ln->value, ln->value2);
        break;
    }
    fputc('\n', f);
    return lv_io(f);
}

int clarus_lv_event(FILE *f, int64_t samples_before, const clarus_core_event *ev, uint32_t language, bool waveform)
{
    if (f == NULL || ev == NULL)
        return CLARUS_E_ARG;
    clarus_lv_evline ln;
    memset(&ln, 0, sizeof ln);
    ln.samples = samples_before;
    switch (ev->kind) {
    case CLARUS_EV_SAMPLES:
        if (!waveform)
            return CLARUS_E_OK;
        ln.kind = CLARUS_LE_WAVEFORM;
        ln.value = (int64_t)ev->n;
        break;
    case CLARUS_EV_INDEX:
        ln.kind = CLARUS_LE_INDEX;
        ln.value = ev->value;
        break;
    case CLARUS_EV_PHONEME: {
        /* ECI phoneme callback record: 4-byte name [0..3], uint32 LE language [10..13],
           8 mouth bytes [14..21]. */
        if (ev->data == NULL || ev->n < 24)
            return CLARUS_E_ARG;
        ln.kind = CLARUS_LE_PHONEME;
        ln.text = ev->data;
        while (ln.ntext < 4 && ev->data[ln.ntext] != 0)
            ln.ntext++;
        ln.language = (uint32_t)ev->data[10] | (uint32_t)ev->data[11] << 8 |
                      (uint32_t)ev->data[12] << 16 | (uint32_t)ev->data[13] << 24;
        if (ln.language == 0)
            ln.language = language;
        memcpy(ln.mouth, ev->data + 14, 8);
        break;
    }
    case CLARUS_EV_STRING: case CLARUS_EV_AUDIO: case CLARUS_EV_REPORT:
        if (ev->n != 0 && ev->data == NULL)
            return CLARUS_E_ARG;
        ln.kind = ev->kind == CLARUS_EV_STRING ? CLARUS_LE_STRING
                : ev->kind == CLARUS_EV_AUDIO ? CLARUS_LE_AUDIO : CLARUS_LE_PHONEMES;
        ln.text = ev->data;
        ln.ntext = ev->n;
        break;
    case CLARUS_EV_CUT: case CLARUS_EV_DONE:
        return CLARUS_E_OK;
    default:
        return CLARUS_E_ARG;
    }
    return clarus_lv_event_line(f, &ln);
}

int clarus_lv_event_end(FILE *f, int64_t total_samples, uint32_t utt, int32_t rate_hz)
{
    clarus_lv_evline ln;
    memset(&ln, 0, sizeof ln);
    ln.samples = total_samples;
    ln.kind = CLARUS_LE_END;
    ln.value = utt;
    ln.value2 = rate_hz;
    return clarus_lv_event_line(f, &ln);
}

struct clarus_lv_evfile {
    FILE *f;
    char *line;  size_t cap;
};

int clarus_lv_events_open(FILE *f, clarus_lv_evfile **out)
{
    if (out == NULL)
        return CLARUS_E_ARG;
    *out = NULL;
    if (f == NULL)
        return CLARUS_E_ARG;
    clarus_lv_evfile *ef = calloc(1, sizeof *ef);
    if (ef == NULL)
        return CLARUS_E_NOMEM;
    ef->f = f;
    *out = ef;
    return CLARUS_E_OK;
}

void clarus_lv_events_close(clarus_lv_evfile *ef)
{
    if (ef == NULL)
        return;
    free(ef->line);
    free(ef);
}

int clarus_lv_events_next(clarus_lv_evfile *ef, clarus_lv_evline *out)
{
    if (ef == NULL || out == NULL)
        return CLARUS_E_ARG;
    memset(out, 0, sizeof *out);
    size_t len;
    int rc = lv_getline(ef->f, &ef->line, &ef->cap, &len);
    if (rc <= 0)
        return rc;
    char *fld[14];
    int n = lv_split(ef->line, fld, 13);
    if (n < 3 || !lv_int(fld[0], 0, INT64_MAX, &out->samples))
        return CLARUS_E_DATA;
    for (int k = CLARUS_LE_PHONEME; k <= CLARUS_LE_END; k++)
        if (strcmp(fld[1], lv_ev_name[k]) == 0)
            out->kind = k;
    long nt;
    int64_t v;
    switch (out->kind) {
    case CLARUS_LE_PHONEME:
        if (n != 12 || (nt = lv_unescape(fld[2], true)) < 0)
            return CLARUS_E_DATA;
        out->text = (const uint8_t *)fld[2];
        out->ntext = (size_t)nt;
        if (strlen(fld[3]) != 10 || fld[3][0] != '0' || fld[3][1] != 'x')
            return CLARUS_E_DATA;
        for (int i = 2; i < 10; i++) {
            int h = lv_hex((unsigned char)fld[3][i]);
            if (h < 0 || (fld[3][i] >= 'A' && fld[3][i] <= 'F'))
                return CLARUS_E_DATA;
            out->language = out->language << 4 | (uint32_t)h;
        }
        for (int i = 0; i < 8; i++) {
            if (!lv_int(fld[4 + i], 0, 255, &v))
                return CLARUS_E_DATA;
            out->mouth[i] = (uint8_t)v;
        }
        return 1;
    case CLARUS_LE_STRING: case CLARUS_LE_AUDIO: case CLARUS_LE_PHONEMES: case CLARUS_LE_FILTERED:
        if (n != 3 || (nt = lv_unescape(fld[2], true)) < 0)
            return CLARUS_E_DATA;
        out->text = (const uint8_t *)fld[2];
        out->ntext = (size_t)nt;
        return 1;
    case CLARUS_LE_INDEX: case CLARUS_LE_WORD: case CLARUS_LE_WAVEFORM:
        return (n == 3 && lv_int(fld[2], INT64_MIN + 1, INT64_MAX, &out->value)) ? 1 : CLARUS_E_DATA;
    case CLARUS_LE_MESSAGE: case CLARUS_LE_END:
        return (n == 4 && lv_int(fld[2], INT64_MIN + 1, INT64_MAX, &out->value) &&
                lv_int(fld[3], INT64_MIN + 1, INT64_MAX, &out->value2)) ? 1 : CLARUS_E_DATA;
    default:
        return CLARUS_E_DATA;
    }
}

/* ---- L7: samples -------------------------------------------------------------------------------------- */

static void lv_le(uint8_t *p, uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

int clarus_lv_wav_header(FILE *f, int32_t rate_hz, int64_t nsamples)
{
    if (f == NULL || rate_hz <= 0 || nsamples < 0 || nsamples > (int64_t)(UINT32_MAX - 36u) / 2)
        return CLARUS_E_ARG;
    uint8_t h[44];
    uint32_t bytes = (uint32_t)nsamples * 2u;
    memcpy(h, "RIFF", 4);
    lv_le(h + 4, bytes + 36u, 4);       /* the file's length less eight        */
    memcpy(h + 8, "WAVEfmt ", 8);
    lv_le(h + 16, 16, 4);               /* the format chunk's length           */
    lv_le(h + 20, 1, 2);                /* PCM                                 */
    lv_le(h + 22, 1, 2);                /* one channel                         */
    lv_le(h + 24, (uint32_t)rate_hz, 4);
    lv_le(h + 28, (uint32_t)rate_hz * 2u, 4);   /* bytes a second             */
    lv_le(h + 32, 2, 2);                /* bytes a block                       */
    lv_le(h + 34, 16, 2);               /* bits a sample                       */
    memcpy(h + 36, "data", 4);
    lv_le(h + 40, bytes, 4);
    if (fwrite(h, 1, sizeof h, f) != sizeof h)
        return CLARUS_E_IO;
    return lv_io(f);
}
