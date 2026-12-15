/*
 * tests/unit/t_levels_frames.c -- the frame file (level L6) and the wave header (L7): what we
 * write carries the stamp and is read back identically.
 *
 * A small file of every kind of line is written and checked against docs/LEVELS.md section 5;
 * read back line by line; then valid alternate forms the writer never produces (unstamped, no
 * leading columns, partial configure, comments, empty configure header) and malformed inputs.
 */
#include <stdlib.h>

#include "test.h"

#include "engine/trace.h"
#include "levels/levels.h"
#include "seam/frame.h"

static char *slurp(FILE *f)
{
    long n;
    char *buf;
    fflush(f);
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0)
        return NULL;
    rewind(f);
    buf = malloc((size_t)n + 1);
    if (buf != NULL && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        return NULL;
    }
    if (buf != NULL)
        buf[n] = 0;
    return buf;
}

static FILE *spit(const char *text)
{
    FILE *f = tmpfile();
    if (f != NULL) {
        fputs(text, f);
        rewind(f);
    }
    return f;
}

static char *swap(const char *text, const char *from, const char *to)
{
    const char *at = strstr(text, from);
    if (at == NULL)
        return NULL;
    char *out = malloc(strlen(text) + strlen(to) + 1);
    memcpy(out, text, (size_t)(at - text));
    strcpy(out + (at - text), to);
    strcat(out, at + strlen(from));
    return out;
}

/* The 62 names with tabs between, as a header row has them. */
static void names(char *out)
{
    out[0] = 0;
    for (int p = 0; p < CLARUS_FRAME_N; p++) {
        if (p)
            strcat(out, "\t");
        strcat(out, clarus_frame_name[p]);
    }
}

/* A frame whose every position holds another number. */
static void frame_of(int32_t f[CLARUS_FRAME_N], int32_t seed)
{
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        f[p] = seed + p * 7 - (p % 3 == 0 ? 2 * seed : 0);
    f[CLARUS_P_UI] = 5;
}

static void row_text(char *out, long frame_no, long offset, long length, const int32_t f[CLARUS_FRAME_N])
{
    int n = sprintf(out, "%ld\t%ld\t%ld", frame_no, offset, length);
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        n += sprintf(out + n, "\t%d", (int)f[p]);
    strcpy(out + n, "\n");
}

/* The text with one change: opening it, or reading its body, must be refused. */
static void refuse(const char *text, const char *from, const char *to, bool at_open)
{
    char *bad = swap(text, from, to);
    clarus_lv_framefile *ff = NULL;
    clarus_setup head, cur;
    int32_t fr[CLARUS_FRAME_N];
    CHECK(bad != NULL);
    if (bad == NULL) {
        fprintf(stderr, "refuse: `%s` is not in the text\n", from);
        return;
    }
    FILE *f = spit(bad);
    int rc = clarus_lv_frames_open(f, &ff, &head);
    if (at_open) {
        if (rc != CLARUS_E_DATA)
            fprintf(stderr, "refuse: `%s` was opened (%d)\n", to, rc);
        CHECK_EQ(rc, CLARUS_E_DATA);
        CHECK(ff == NULL);
    } else {
        CHECK_EQ(rc, CLARUS_E_OK);
        cur = head;
        int kind = 1;
        while (rc == CLARUS_E_OK && kind > 0)
            kind = clarus_lv_frames_next(ff, fr, &cur);
        if (kind != CLARUS_E_DATA)
            fprintf(stderr, "refuse: `%s` was read to its end (%d)\n", to, kind);
        CHECK_EQ(kind, CLARUS_E_DATA);
        if (ff != NULL)
            CHECK(strncmp(clarus_lv_frames_where(ff), "line ", 5) == 0);
    }
    clarus_lv_frames_close(ff);
    fclose(f);
    free(bad);
}

int main(void)
{
    static char cols[1024], expect[8192], r0[1024], r1[1024], r2[1024];
    clarus_setup su;
    int32_t f0[CLARUS_FRAME_N], f1[CLARUS_FRAME_N], f2[CLARUS_FRAME_N];
    memset(&su, 0, sizeof su);
    su.SR = 11025; su.NF = 5; su.RS = 8; su.GV = -5; su.GH = 6; su.GF = 0; su.G0 = 4; su.OS = 0;
    su.time_scale = 100;
    su.volume = 202;
    frame_of(f0, 100);
    frame_of(f1, -40);
    frame_of(f2, 3);
    f2[CLARUS_P_UI] = 3;
    names(cols);
    row_text(r0, 0, 0, 55, f0);
    row_text(r1, 1, 55, 55, f1);
    row_text(r2, 2, 110, 24, f2);

    /* ---- written ---- */
    FILE *o = tmpfile();
    CHECK(o != NULL);
    if (o == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_lv_frames_head(o, &su), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_utterance(o, 1, 11025, 110, true), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_CONFIGURE, &su), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_OPEN, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_VOLUME, &su), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_row(o, 0, 0, 55, f0), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_row(o, 1, 55, 55, f1), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_CLOSE, NULL), CLARUS_E_OK);
    clarus_setup su2 = su;
    su2.SR = 8000; su2.NF = 4; su2.G0 = -21; su2.volume = 0;
    CHECK_EQ(clarus_lv_frames_utterance(o, 2, 22050, 48, false), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_CREATE, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_CONFIGURE, &su2), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_OPEN, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_VOLUME, &su2), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_row(o, 2, 110, 24, f2), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_CLOSE, NULL), CLARUS_E_OK);
    /* a frame is a row, not a call; a configure and a volume need their numbers */
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_FRAME, &su), CLARUS_E_ARG);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_CONFIGURE, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_lv_frames_call(o, CLARUS_OP_VOLUME, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_lv_frames_call(o, 99, &su), CLARUS_E_ARG);
    CHECK_EQ(clarus_lv_frames_row(o, 0, 0, 0, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_lv_frames_head(NULL, &su), CLARUS_E_ARG);
    char *text = slurp(o);
    fclose(o);

    sprintf(expect,
            "# format=%s\n"
            "# clarus=1\n"
            "# SR=11025\n# NF=5\n# RS=8\n# GV=-5\n# GH=6\n# GF=0\n# G0=4\n# OS=0\n# time_scale=100\n"
            "# volume=202\n"
            "frame\toffset\tlength\t%s\n"
            "# utterance=1 wave_rate=11025 wave_samples=110 wave=direct\n"
            "# configure SR=11025 NF=5 RS=8 GV=-5 GH=6 GF=0 G0=4 OS=0 time_scale=100\n"
            "# open\n"
            "# volume=202\n"
            "%s%s"
            "# close\n"
            "# utterance=2 wave_rate=22050 wave_samples=48 wave=converted\n"
            "# create\n"
            "# configure SR=8000 NF=4 RS=8 GV=-5 GH=6 GF=0 G0=-21 OS=0 time_scale=100\n"
            "# open\n"
            "# volume=0\n"
            "%s"
            "# close\n",
            CLARUS_LV_FRAMES_FORMAT, cols, r0, r1, r2);
    CHECK_STR(text, expect);
    if (text == NULL)
        return clarus_test_end();
    CHECK(strstr(cols, "UI\tF0\tAV\tOQ\tTL\tFL\tDI\tAH\tAF\tF1\tB1\tDF1\tDB1\tF2\t") == cols);

    /* ---- read back, with and without the version stamp ---- */
    char *lab = swap(text, "# clarus=1\n", "");
    CHECK(lab != NULL);
    for (int pass = 0; pass < 2 && lab != NULL; pass++) {
        static const int want[] = {
            CLARUS_FL_UTTERANCE, CLARUS_FL_CONFIGURE, CLARUS_FL_OPEN, CLARUS_FL_VOLUME, CLARUS_FL_ROW, CLARUS_FL_ROW,
            CLARUS_FL_CLOSE, CLARUS_FL_UTTERANCE, CLARUS_FL_CREATE, CLARUS_FL_CONFIGURE, CLARUS_FL_OPEN,
            CLARUS_FL_VOLUME, CLARUS_FL_ROW, CLARUS_FL_CLOSE, CLARUS_FL_EOF
        };
        clarus_lv_framefile *ff = NULL;
        clarus_setup head, cur;
        clarus_lv_frameinfo info;
        int32_t fr[CLARUS_FRAME_N];
        FILE *f = spit(pass == 0 ? text : lab);
        CHECK_EQ(clarus_lv_frames_open(f, &ff, &head), CLARUS_E_OK);
        if (ff == NULL) {
            fclose(f);
            continue;
        }
        CHECK(clarus_lv_frames_has_settings(ff));
        CHECK(memcmp(&head, &su, sizeof su) == 0);
        cur = head;
        int rows = 0;
        for (size_t k = 0; k < CLARUS_COUNT(want); k++) {
            int kind = clarus_lv_frames_next(ff, fr, &cur);
            CHECK_EQ(kind, want[k]);
            clarus_lv_frames_info(ff, &info);
            if (kind == CLARUS_FL_ROW) {
                const int32_t *w = rows == 0 ? f0 : rows == 1 ? f1 : f2;
                CHECK(memcmp(fr, w, sizeof f0) == 0);
                CHECK_EQ(info.frame_no, rows);
                CHECK_EQ(info.offset, rows * 55);
                CHECK_EQ(info.length, rows == 2 ? 24 : 55);
                rows++;
            } else if (kind == CLARUS_FL_CONFIGURE) {
                CHECK_EQ(info.named, 0x1FF);
                CHECK_EQ(cur.SR, k < 8 ? 11025 : 8000);
                CHECK_EQ(cur.G0, k < 8 ? 4 : -21);
                CHECK_EQ(cur.volume, 202);          /* a configure does not touch the volume */
            } else if (kind == CLARUS_FL_VOLUME) {
                CHECK_EQ(cur.volume, k < 8 ? 202 : 0);
            } else if (kind == CLARUS_FL_UTTERANCE) {
                CHECK_EQ(info.utt, k < 7 ? 1 : 2);
                CHECK_EQ(info.wave_rate, k < 7 ? 11025 : 22050);
                CHECK_EQ(info.wave_samples, k < 7 ? 110 : 48);
                CHECK_EQ(info.direct, k < 7);
            }
        }
        CHECK_EQ(rows, 3);
        CHECK_EQ(clarus_lv_frames_next(ff, fr, &cur), CLARUS_FL_EOF);
        clarus_lv_frames_close(ff);
        fclose(f);
    }

    /* ---- the forms a hand-written file may have ---- */
    {
        /* no leading columns; a configure that names one setting, and one that names none;
           comments and blank lines; a carriage return before a line's end */
        static char hand[4096], v0[1024];
        int n = 0;
        for (int p = 0; p < CLARUS_FRAME_N; p++)
            n += sprintf(v0 + n, "%s%d", p ? "\t" : "", (int)f1[p]);
        sprintf(hand,
                "# format=%s\n# written by hand\n\n# SR=8000\n# NF=5\n# RS=8\n# GV=-3\n# GH=6\n# GF=-7\n"
                "# G0=5\n# OS=0\n# time_scale=100\n# volume=92\n# note=7\n%s\r\n"
                "## a comment\n\n# configure NF=4\n# configure\n# open\n%s\n# close\n",
                CLARUS_LV_FRAMES_FORMAT, cols, v0);
        clarus_lv_framefile *ff = NULL;
        clarus_setup head, cur;
        clarus_lv_frameinfo info;
        int32_t fr[CLARUS_FRAME_N];
        FILE *f = spit(hand);
        CHECK_EQ(clarus_lv_frames_open(f, &ff, &head), CLARUS_E_OK);
        if (ff != NULL) {
            CHECK_EQ(head.SR, 8000);
            CHECK_EQ(head.GF, -7);
            CHECK_EQ(head.volume, 92);
            cur = head;
            CHECK_EQ(clarus_lv_frames_next(ff, fr, &cur), CLARUS_FL_CONFIGURE);
            clarus_lv_frames_info(ff, &info);
            CHECK_EQ(info.named, 1u << 1);
            CHECK_EQ(cur.NF, 4);
            CHECK_EQ(cur.SR, 8000);
            CHECK_EQ(clarus_lv_frames_next(ff, fr, &cur), CLARUS_FL_CONFIGURE);
            clarus_lv_frames_info(ff, &info);
            CHECK_EQ(info.named, 0);
            CHECK_EQ(cur.NF, 4);
            CHECK_EQ(clarus_lv_frames_next(ff, fr, &cur), CLARUS_FL_OPEN);
            CHECK_EQ(clarus_lv_frames_next(ff, fr, &cur), CLARUS_FL_ROW);
            clarus_lv_frames_info(ff, &info);
            CHECK(memcmp(fr, f1, sizeof f1) == 0);
            CHECK_EQ(info.frame_no, 0);
            CHECK_EQ(info.offset, -1);
            CHECK_EQ(info.length, -1);
            CHECK_EQ(clarus_lv_frames_next(ff, fr, &cur), CLARUS_FL_CLOSE);
            CHECK_EQ(clarus_lv_frames_next(ff, fr, &cur), CLARUS_FL_EOF);
        }
        clarus_lv_frames_close(ff);
        fclose(f);

        /* a head with no setting: what is written for a run that handed over nothing */
        o = tmpfile();
        CHECK_EQ(clarus_lv_frames_head(o, NULL), CLARUS_E_OK);
        char *bare = slurp(o);
        fclose(o);
        sprintf(expect, "# format=%s\n# clarus=1\nframe\toffset\tlength\t%s\n", CLARUS_LV_FRAMES_FORMAT, cols);
        CHECK_STR(bare, expect);
        f = spit(bare ? bare : "");
        ff = NULL;
        CHECK_EQ(clarus_lv_frames_open(f, &ff, &head), CLARUS_E_OK);
        CHECK(!clarus_lv_frames_has_settings(ff));
        CHECK_EQ(head.SR, 0);
        if (ff != NULL)
            CHECK_EQ(clarus_lv_frames_next(ff, fr, &cur), CLARUS_FL_EOF);
        clarus_lv_frames_close(ff);
        fclose(f);
        free(bare);
    }

    /* ---- what is no frame file ---- */
    refuse(text, "# NF=5\n", "", true);                              /* some of the ten and not all */
    refuse(text, "# NF=5\n", "# NF=5\n# NF=5\n", true);              /* one twice */
    refuse(text, "# NF=5\n", "# NF=five\n", true);
    refuse(text, "/1\n", "/2\n", true);                              /* another format */
    refuse(text, "\tF0\tAV\t", "\tAV\tF0\t", true);                  /* the right names, the wrong order */
    refuse(text, "frame\toffset\tlength\t", "frame\tlength\toffset\t", true);
    refuse(text, "frame\toffset\tlength\t", "offset\tlength\t", true);
    refuse(text, "# open\n", "# opne\n", false);
    refuse(text, "# open\n", "#open\n", false);
    refuse(text, " NF=5 RS=8", " NF=5 XX=8", false);
    refuse(text, " NF=5 RS=8", " NF=5 volume=8", false);             /* the volume is no setting of configure */
    refuse(text, "# volume=202\n0\t0\t55\t", "# volume=loud\n0\t0\t55\t", false);
    refuse(text, "\n0\t0\t55\t5\t", "\n0\t0\t55\t", false);          /* a value short */
    refuse(text, "\n0\t0\t55\t5\t", "\n0\t0\t55\t5\t5\t", false);    /* a value over */
    refuse(text, "\n0\t0\t55\t5\t", "\n0\t0\t55\t5.0\t", false);
    refuse(text, "\n0\t0\t55\t5\t", "\n0\t-1\t55\t5\t", false);
    refuse(text, " wave=direct", " wave=both", false);
    {
        clarus_lv_framefile *ff = (clarus_lv_framefile *)1;
        clarus_setup head;
        FILE *f = spit("");
        CHECK_EQ(clarus_lv_frames_open(f, &ff, &head), CLARUS_E_DATA);
        CHECK(ff == NULL);
        fclose(f);
        CHECK_EQ(clarus_lv_frames_open(NULL, &ff, &head), CLARUS_E_ARG);
        CHECK(!clarus_lv_frames_has_settings(NULL));
        CHECK_STR(clarus_lv_frames_where(NULL), "");
    }

    /* ---- the wave header ---- */
    {
        static const uint8_t want[44] = {
            'R', 'I', 'F', 'F', 0x2A, 0x00, 0x00, 0x00, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ',
            16, 0, 0, 0, 1, 0, 1, 0, 0x11, 0x2B, 0x00, 0x00, 0x22, 0x56, 0x00, 0x00, 2, 0, 16, 0,
            'd', 'a', 't', 'a', 6, 0, 0, 0
        };
        uint8_t got[64];
        o = tmpfile();
        CHECK_EQ(clarus_lv_wav_header(o, 11025, 3), CLARUS_E_OK);
        rewind(o);
        CHECK_EQ(fread(got, 1, sizeof got, o), 44);
        CHECK(memcmp(got, want, 44) == 0);
        CHECK_EQ(clarus_lv_wav_header(o, 11025, -1), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_wav_header(o, 0, 3), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_wav_header(o, 11025, (int64_t)1 << 31), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_wav_header(NULL, 11025, 3), CLARUS_E_ARG);
        fclose(o);
    }

    free(lab);
    free(text);
    return clarus_test_end();
}
