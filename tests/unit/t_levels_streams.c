/*
 * tests/unit/t_levels_streams.c -- the stream file (level L5): what we write carries the stamp and
 * is read back identically; a point's `seg` and `seg_at` are numbered over the run from the
 * stretch's first_seg, also beyond what sixteen bits hold.
 *
 * The points of the fixture stretch (t_utt_fixture.h) are written with the segment holding each
 * time, checked against docs/LEVELS.md section 4, read back, and compared field by field. Also
 * covers the 9-column form, runs numbered beyond 16 bits, and invalid input refusal.
 */
#include <stdlib.h>

#include "test.h"
#include "t_utt_fixture.h"

#include "base/arena.h"
#include "levels/levels.h"
#include "utt/utt.h"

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

static char *write_points(const clarus_stretch *s, uint32_t point0)
{
    FILE *f = tmpfile();
    if (f == NULL)
        return NULL;
    CHECK_EQ(clarus_lv_streams_header(f), CLARUS_E_OK);
    for (uint32_t i = 0; i < s->nlog; i++)
        CHECK_EQ(clarus_lv_streams_row(f, s, point0 + i, &s->log[i], clarus_lv_seg_at(s, s->log[i].t)), CLARUS_E_OK);
    char *text = slurp(f);
    fclose(f);
    return text;
}

static char *cut_columns(const char *text, int keep)
{
    char *out = malloc(strlen(text) + 1), *w = out;
    int field = 0;
    for (const char *p = text; out != NULL && *p; p++) {
        if (*p == '\n') {
            field = 0;
            *w++ = *p;
        } else {
            if (*p == '\t')
                field++;
            if (field < keep)
                *w++ = *p;
        }
    }
    if (out != NULL)
        *w = 0;
    return out;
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

/* The text with one change is refused, on the line named. */
static void refuse(const char *text, const char *from, const char *to, uint64_t line)
{
    char *bad = swap(text, from, to);
    clarus_lv_streamrow *rows = (clarus_lv_streamrow *)1;
    size_t n = 99;
    uint64_t at = 0;
    CHECK(bad != NULL);
    if (bad == NULL)
        return;
    FILE *f = spit(bad);
    int rc = clarus_lv_streams_read_at(f, &rows, &n, &at);
    if (rc != CLARUS_E_DATA || at != line)
        fprintf(stderr, "refuse: `%s` was answered %d on line %llu\n", to, rc, (unsigned long long)at);
    CHECK_EQ(rc, CLARUS_E_DATA);
    CHECK_EQ(at, line);
    CHECK(rows == NULL);
    CHECK_EQ(n, 0);
    fclose(f);
    free(bad);
}

/* utt stretch point time_ms param value seg seg_at kind | clarus_rule */
static const char golden[] =
    "utt\tstretch\tpoint\ttime_ms\tparam\tvalue\tseg\tseg_at\tkind\tclarus_rule\n"
    "1\t0\t100\t0\tAV\t0\t0\t0\tpoint\t0\n"
    "1\t0\t101\t60\tAV\t51\t0\t0\tpoint\t3\n"            /* on a boundary: the segment that ends there */
    "1\t0\t102\t45\tF0\t1044\t1\t0\tpoint\t17\n"
    "1\t0\t103\t160\tF2\t1650\t1\t1\tpoint\t0\n"
    "1\t0\t104\t1086\tAV\t47\t9\t8\thold\t0\n"           /* a hold stands where the flushed segment starts */
    "1\t0\t105\t1000\tAB\t-3\t9\t8\trefused\t4000000000\n"
    "1\t0\t106\t1783\tAV\t0\t-\t14\tpoint\t1\n";         /* appended when nothing more was to be requested */

int main(void)
{
    clarus_arena *a = NULL;
    int rc = clarus_arena_create(&a, 1 << 16, 1 << 24);
    SKIP_IF_NOSYS(rc, "base/arena.c");
    CHECK_EQ(rc, CLARUS_E_OK);
    if (rc != CLARUS_E_OK)
        return clarus_test_end();
    clarus_stretch *s = NULL;
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);

    /* the segment that holds a time */
    CHECK_EQ(clarus_lv_seg_at(s, 0), 0);
    CHECK_EQ(clarus_lv_seg_at(s, 1), 0);
    CHECK_EQ(clarus_lv_seg_at(s, 60), 0);
    CHECK_EQ(clarus_lv_seg_at(s, 61), 1);
    CHECK_EQ(clarus_lv_seg_at(s, 1086), 8);
    CHECK_EQ(clarus_lv_seg_at(s, 1087), 9);
    CHECK_EQ(clarus_lv_seg_at(s, 1867), FX_NSEG - 1);
    CHECK_EQ(clarus_lv_seg_at(s, 1868), CLARUS_NONE);
    CHECK_EQ(clarus_lv_seg_at(s, -1), CLARUS_NONE);
    CHECK_EQ(clarus_lv_seg_at(NULL, 5), CLARUS_NONE);
    {
        clarus_stretch empty;
        memset(&empty, 0, sizeof empty);
        CHECK_EQ(clarus_lv_seg_at(&empty, 0), CLARUS_NONE);
    }

    /* written: the text, the stamp */
    char *text = write_points(s, 100);
    CHECK_STR(text, golden);
    if (text == NULL)
        return clarus_test_end();

    /* read back: every member */
    {
        clarus_lv_streamrow *rows = NULL;
        size_t n = 0;
        FILE *f = spit(text);
        CHECK_EQ(clarus_lv_streams_read(f, &rows, &n), CLARUS_E_OK);
        fclose(f);
        CHECK_EQ(n, s->nlog);
        for (size_t i = 0; i < n && i < s->nlog; i++) {
            const clarus_point *p = &s->log[i];
            uint32_t at = clarus_lv_seg_at(s, p->t);
            CHECK_EQ(rows[i].utt, 1);
            CHECK_EQ(rows[i].stretch, 0);
            CHECK_EQ(rows[i].point, 100 + i);
            CHECK_EQ(rows[i].p.t, p->t);
            CHECK_EQ(rows[i].p.v, p->v);
            CHECK_EQ(rows[i].p.track, p->track);
            CHECK_EQ(rows[i].p.kind, p->kind);
            CHECK_EQ(rows[i].p.rule, p->rule);
            CHECK_EQ(rows[i].p.seg, p->seg);
            CHECK_EQ(rows[i].seg, p->seg == CLARUS_NONE ? CLARUS_LV_NONE : p->seg);
            CHECK_EQ(rows[i].seg_at, at == CLARUS_NONE ? CLARUS_LV_NONE : at);
        }
        free(rows);
    }

    /* the 9-column form omits rule/source provenance fields; reader defaults them to zero */
    {
        char *lab = cut_columns(text, 9);
        clarus_lv_streamrow *rows = NULL;
        size_t n = 0;
        FILE *f = spit(lab);
        CHECK_EQ(clarus_lv_streams_read(f, &rows, &n), CLARUS_E_OK);
        fclose(f);
        CHECK_EQ(n, s->nlog);
        if (n == s->nlog) {
            CHECK_EQ(rows[5].p.rule, 0);
            CHECK_EQ(rows[5].p.v, -3);
            CHECK_EQ(rows[5].p.kind, CLARUS_PT_REFUSED);
            CHECK_EQ(rows[4].p.kind, CLARUS_PT_HOLD);
            CHECK_EQ(rows[6].seg, CLARUS_LV_NONE);
        }
        free(rows);
        free(lab);
    }

    /* numbered over the run, beyond what sixteen bits hold */
    {
        s->utt = 2;
        s->index = 4000;
        s->first_seg = 70000;
        char *far = write_points(s, 3000000000u);
        CHECK(far != NULL && strstr(far, "\n2\t4000\t3000000004\t1086\tAV\t47\t70009\t70008\thold\t0\n") != NULL);
        CHECK(far != NULL && strstr(far, "\n2\t4000\t3000000006\t1783\tAV\t0\t-\t70014\tpoint\t1\n") != NULL);
        clarus_lv_streamrow *rows = NULL;
        size_t n = 0;
        FILE *f = spit(far);
        CHECK_EQ(clarus_lv_streams_read(f, &rows, &n), CLARUS_E_OK);
        fclose(f);
        CHECK_EQ(n, s->nlog);
        if (n == s->nlog) {
            CHECK_EQ(rows[4].point, 3000000004u);
            CHECK_EQ(rows[4].stretch, 4000);
            CHECK_EQ(rows[4].seg, 70009);
            CHECK_EQ(rows[4].seg_at, 70008);
            CHECK_EQ(rows[4].p.seg, CLARUS_NONE);      /* sixteen bits do not hold it: read `seg` */
            CHECK_EQ(rows[6].seg, CLARUS_LV_NONE);
            CHECK_EQ(rows[6].seg_at, 70014);
            /* and written back from what was read, by the stretch's base and the index */
            FILE *o = tmpfile();
            clarus_lv_streams_header(o);
            for (size_t i = 0; i < n; i++) {
                clarus_point p = rows[i].p;
                p.seg = rows[i].seg == CLARUS_LV_NONE ? CLARUS_NONE : (uint16_t)(rows[i].seg - s->first_seg);
                uint32_t at = rows[i].seg_at == CLARUS_LV_NONE ? CLARUS_NONE : rows[i].seg_at - s->first_seg;
                CHECK_EQ(clarus_lv_streams_row(o, s, rows[i].point, &p, at), CLARUS_E_OK);
            }
            char *again = slurp(o);
            fclose(o);
            CHECK(again != NULL && strcmp(again, far) == 0);
            free(again);
        }
        free(rows);
        free(far);
        s->utt = 1;
        s->index = 0;
        s->first_seg = 0;
    }

    /* what is no stream file, and where */
    refuse(text, "\tAV\t51\t", "\tAX\t51\t", 3);
    refuse(text, "\thold\t", "\theld\t", 6);
    refuse(text, "\t1044\t1\t0\t", "\t1044\t1\t", 4);
    refuse(text, "\t-3\t", "\t-03\t", 7);
    refuse(text, "\t-\t14\t", "\t\t14\t", 8);
    refuse(text, "time_ms", "time", 1);
    refuse(text, "1\t0\t100\t0\tAV", "0\t0\t100\t0\tAV", 2);
    {
        /* a parameter no track drives is no row either */
        char *bad = swap(text, "\tAV\t51\t", "\tUI\t51\t");
        clarus_lv_streamrow *rows = NULL;
        size_t n = 0;
        uint64_t at = 0;
        FILE *f = spit(bad);
        CHECK_EQ(clarus_lv_streams_read_at(f, &rows, &n, &at), CLARUS_E_DATA);
        CHECK_EQ(at, 3);
        fclose(f);
        free(bad);
        f = spit("");
        CHECK_EQ(clarus_lv_streams_read(f, &rows, &n), CLARUS_E_DATA);
        fclose(f);
        CHECK_EQ(clarus_lv_streams_read(NULL, &rows, &n), CLARUS_E_ARG);
    }

    /* the writer's own refusals */
    {
        FILE *o = tmpfile();
        clarus_point p = s->log[0];
        p.track = CLARUS_TRACK_N;
        CHECK_EQ(clarus_lv_streams_row(o, s, 0, &p, 0), CLARUS_E_ARG);
        p = s->log[0];
        p.kind = CLARUS_PT_REFUSED + 1;
        CHECK_EQ(clarus_lv_streams_row(o, s, 0, &p, 0), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_streams_row(NULL, s, 0, &s->log[0], 0), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_streams_row(o, NULL, 0, &s->log[0], 0), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_streams_header(NULL), CLARUS_E_ARG);
        char *nothing = slurp(o);
        CHECK_STR(nothing, "");
        free(nothing);
        fclose(o);
    }

    free(text);
    clarus_arena_destroy(a);
    return clarus_test_end();
}
