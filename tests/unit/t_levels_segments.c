/*
 * tests/unit/t_levels_segments.c -- the segment file (levels L3 and L4): what we write carries the
 * stamp and is read back identically.
 *
 * The fixture stretch (t_utt_fixture.h) is written, read and written again: the two texts must be
 * the same bytes, and the stretch read must match the original across all serialised fields. Three
 * rows are checked directly against docs/LEVELS.md section 3. Then alternate column layouts are
 * tested: without the extra carry column (47 fields), without the detail columns (31), with `^`
 * inside a piece; a stretch numbered beyond sixteen bits; two stretches in one file; voice
 * fields; and invalid rows rejected by the reader.
 */
#include <stdlib.h>

#include "test.h"
#include "t_utt_fixture.h"

#include "base/arena.h"
#include "lang/langdata.h"
#include "levels/levels.h"
#include "utt/utt.h"

/* ---- helpers ------------------------------------------------------------------------------------ */

static char *slurp(FILE *f)
{
    long n;
    char *buf;
    fflush(f);
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0)
        return NULL;
    rewind(f);
    buf = malloc((size_t)n + 1);
    if (buf == NULL)
        return NULL;
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        return NULL;
    }
    buf[n] = 0;
    return buf;
}

static FILE *spit(const char *text)
{
    FILE *f = tmpfile();
    if (f == NULL)
        return NULL;
    fputs(text, f);
    rewind(f);
    return f;
}

/* The frames of a segment on an unbroken 5 ms grid: the frames whose time lies in it. */
static uint32_t grid(clarus_ms t) { return (uint32_t)((t + 4) / 5); }

/* Header row and every row of the stretch, as text. `frame0` is the number of its first frame. */
static char *write_stretch(const clarus_langdata *L, const clarus_stretch *s, bool header, uint32_t frame0)
{
    FILE *f = tmpfile();
    char *text;
    if (f == NULL)
        return NULL;
    if (header)
        CHECK_EQ(clarus_lv_segments_header(f), CLARUS_E_OK);
    for (uint32_t i = 0; i < s->nseg; i++) {
        uint32_t a = grid(s->seg[i].start), b = grid(s->seg[i].start + s->seg[i].dur);
        CHECK_EQ(clarus_lv_segments_row(f, L, s, i, frame0 + a, b - a), CLARUS_E_OK);
    }
    text = slurp(f);
    fclose(f);
    return text;
}

static bool starts(const char *text, const char *with)
{
    return text != NULL && strncmp(text, with, strlen(with)) == 0;
}

/* Line `n` (from 0) of a text, copied; NULL if there is none. */
static char *line_of(const char *text, int n)
{
    const char *p = text;
    while (n-- > 0) {
        p = strchr(p, '\n');
        if (p == NULL)
            return NULL;
        p++;
    }
    const char *e = strchr(p, '\n');
    if (e == NULL)
        return NULL;
    char *out = malloc((size_t)(e - p) + 1);
    if (out != NULL) {
        memcpy(out, p, (size_t)(e - p));
        out[e - p] = 0;
    }
    return out;
}

/* The text with every line cut to its first `keep` fields. */
static char *cut_columns(const char *text, int keep)
{
    char *out = malloc(strlen(text) + 1), *w = out;
    int field = 0;
    if (out == NULL)
        return NULL;
    for (const char *p = text; *p; p++) {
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
    *w = 0;
    return out;
}

/* The text with the first `from` replaced by `to`; NULL if `from` is not in it. */
static char *swap(const char *text, const char *from, const char *to)
{
    const char *at = strstr(text, from);
    if (at == NULL)
        return NULL;
    char *out = malloc(strlen(text) + strlen(to) + 1);
    if (out == NULL)
        return NULL;
    memcpy(out, text, (size_t)(at - text));
    strcpy(out + (at - text), to);
    strcat(out, at + strlen(from));
    return out;
}

/* The text with every `from` replaced by `to`; NULL if `from` is not in it. */
static char *swap_all(const char *text, const char *from, const char *to)
{
    char *cur = swap(text, from, to);
    while (cur != NULL) {
        char *next = NULL;
        const char *at = strstr(cur, from);
        if (at == NULL)
            break;
        next = swap(cur, from, to);
        free(cur);
        cur = next;
    }
    return cur;
}

/* Reads the one stretch of `text`. Returns clarus_lv_segments_next's answer; *sf stays open. */
static int read_one(const char *text, const clarus_langdata *L, clarus_arena *a, clarus_lv_segfile **sf,
                    clarus_stretch **out, FILE **keep)
{
    *out = NULL;
    *sf = NULL;
    *keep = spit(text);
    if (*keep == NULL)
        return CLARUS_E_IO;
    int rc = clarus_lv_segments_open(*keep, sf);
    if (rc != CLARUS_E_OK)
        return rc;
    return clarus_lv_segments_next(*sf, L, a, out);
}

static void done(clarus_lv_segfile *sf, FILE *f)
{
    clarus_lv_segments_close(sf);
    if (f != NULL)
        fclose(f);
}

/* The text with one change must be refused, and the reader must say on which line. */
static void refuse(const char *text, const char *from, const char *to, const clarus_langdata *L,
                   clarus_arena *a, const char *expect_in_where)
{
    char *bad = swap(text, from, to);
    clarus_lv_segfile *sf;
    clarus_stretch *s;
    FILE *f;
    CHECK(bad != NULL);
    if (bad == NULL) {
        fprintf(stderr, "refuse: `%s` is not in the text\n", from);
        return;
    }
    clarus_arena_reset(a);
    int rc = read_one(bad, L, a, &sf, &s, &f);
    if (rc != CLARUS_E_DATA)
        fprintf(stderr, "refuse: `%s` for `%s` was answered %d\n", to, from, rc);
    CHECK_EQ(rc, CLARUS_E_DATA);
    CHECK(s == NULL);
    if (sf != NULL) {
        const char *where = clarus_lv_segments_where(sf);
        if (strstr(where, expect_in_where) == NULL)
            fprintf(stderr, "refuse: `%s` for `%s` says \"%s\", not \"%s\"\n", to, from, where,
                    expect_in_where);
        CHECK(strncmp(where, "line ", 5) == 0);
        CHECK(strstr(where, expect_in_where) != NULL);
    }
    done(sf, f);
    free(bad);
}

/* The text with up to two changes must be read, and the stretch checked; with `again` the stretch
   written back must be the changed text. Returns segment `seg` of what was read (zeros on failure). */
static clarus_seg take(const char *text, const char *from, const char *to, const char *from2,
                    const char *to2, const clarus_langdata *L, clarus_arena *a, bool again, uint32_t seg)
{
    clarus_seg out;
    memset(&out, 0, sizeof out);
    char *one = swap(text, from, to);
    char *two = one && from2 ? swap(one, from2, to2) : one;
    CHECK(two != NULL);
    if (two == NULL) {
        fprintf(stderr, "take: `%s` or `%s` is not in the text\n", from, from2 ? from2 : "");
        free(one);
        return out;
    }
    clarus_lv_segfile *sf;
    clarus_stretch *s;
    FILE *f;
    const char *where = NULL;
    clarus_arena_reset(a);
    int rc = read_one(two, L, a, &sf, &s, &f);
    if (rc != 1)
        fprintf(stderr, "take: `%s` for `%s`: %s\n", to, from, sf ? clarus_lv_segments_where(sf) : "");
    CHECK_EQ(rc, 1);
    if (rc == 1) {
        CHECK_EQ(clarus_stretch_check(&L->inv, s, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
        if (again) {
            char *back = write_stretch(L, s, true, 0);
            if (back == NULL || strcmp(back, two) != 0)
                fprintf(stderr, "take: `%s` for `%s` is not written back as it was read\n", to, from);
            CHECK(back != NULL && strcmp(back, two) == 0);
            free(back);
        }
        if (seg < s->nseg)
            out = s->seg[seg];
    }
    done(sf, f);
    if (two != one)
        free(two);
    free(one);
    return out;
}

/* The members of two stretches that a segment file with the detail columns shows. */
static void same_plan(const clarus_stretch *x, const clarus_stretch *y)
{
    CHECK_EQ(y->utt, x->utt);
    CHECK_EQ(y->index, x->index);
    CHECK_EQ(y->first_seg, x->first_seg);
    CHECK_EQ(y->nseg, x->nseg);
    CHECK_EQ(y->nsyl, x->nsyl);
    CHECK_EQ(y->nword, x->nword);
    CHECK_EQ(y->nphrase, x->nphrase);
    CHECK_EQ(y->nbrk, x->nbrk);
    CHECK_EQ(y->nvoice, x->nvoice);
    CHECK_EQ(y->brk_final, x->brk_final);
    if (y->nseg != x->nseg || y->nsyl != x->nsyl || y->nword != x->nword ||
        y->nphrase != x->nphrase || y->nbrk != x->nbrk || y->nvoice != x->nvoice)
        return;
    for (uint32_t i = 0; i < x->nseg; i++) {
        const clarus_seg *g = &x->seg[i], *h = &y->seg[i];
        CHECK_EQ(h->sound, g->sound);
        CHECK_EQ(h->of, g->of);
        CHECK_EQ(h->onset, g->onset);
        CHECK_EQ(h->kind, g->kind);
        CHECK_EQ(h->stress, g->kind == CLARUS_SEG_PHONE ? g->stress : 0);
        CHECK_EQ(h->syl_pos, g->syl_pos);
        CHECK_EQ(h->word_pos, g->word_pos);
        CHECK_EQ(h->phrase_pos, g->phrase_pos);
        CHECK_EQ(h->syl, g->syl);
        CHECK_EQ(h->word, g->word);
        CHECK_EQ(h->phrase, g->phrase);
        CHECK_EQ(h->brk, g->brk);
        CHECK_EQ(h->voice, g->voice);
        CHECK_EQ(h->start, g->start);
        CHECK_EQ(h->dur, g->dur);
        CHECK_EQ(h->lead, g->lead);
        CHECK_EQ(h->fold, g->fold);
        CHECK_EQ(h->tail, g->tail);
        CHECK_EQ(h->flush, g->flush);
        CHECK_EQ(h->final, g->final);
        CHECK_EQ(h->timed, g->timed);
    }
    for (uint32_t i = 0; i < x->nsyl; i++) {
        CHECK_EQ(y->syl[i].word, x->syl[i].word);
        CHECK_EQ(y->syl[i].stress, x->syl[i].stress);
        CHECK_EQ(y->syl[i].seg0, x->syl[i].seg0);
        CHECK_EQ(y->syl[i].nseg, x->syl[i].nseg);
    }
    for (uint32_t i = 0; i < x->nword; i++) {
        const clarus_word *w = &x->word[i], *v = &y->word[i];
        CHECK_EQ(v->phrase, w->phrase);
        CHECK_EQ(v->syl0, w->syl0);
        CHECK_EQ(v->nsyl, w->nsyl);
        CHECK_EQ(v->accent, w->accent);
        CHECK_EQ(v->type, w->type);
        CHECK_EQ(v->step, w->step);
        CHECK_EQ(v->emph, w->emph);
        CHECK_EQ(v->brk, w->brk);
        CHECK_EQ(v->accent2, w->accent2);
        CHECK_EQ(v->chars, w->chars);
        CHECK_EQ(v->chars_src, w->chars_src);
        CHECK_EQ(v->voice, w->voice);
        CHECK_EQ(v->carry, w->carry);
        CHECK_EQ(v->nbrk_before, w->nbrk_before);
        if (w->nbrk_before != 0)
            CHECK_EQ(v->brk_before, w->brk_before);
    }
    for (uint32_t i = 0; i < x->nphrase; i++) {
        const clarus_phrase *p = &x->phrase[i], *q = &y->phrase[i];
        CHECK_EQ(q->word0, p->word0);
        CHECK_EQ(q->nword, p->nword);
        CHECK_EQ(q->type, p->type);
        CHECK_EQ(q->nuclear, p->nuclear);
        CHECK_EQ(q->tone, p->tone);
        CHECK_EQ(q->boundary, p->boundary);
        CHECK_EQ(q->brk, p->brk);
    }
    for (uint32_t i = 0; i < x->nbrk; i++) {
        const clarus_break *b = &x->brk[i], *c = &y->brk[i];
        CHECK_EQ(c->pause, b->pause);
        CHECK_EQ(c->in_phrase, b->in_phrase);
        CHECK_EQ(c->phrase, b->phrase);
        CHECK_EQ(c->after_word, b->after_word);
        CHECK_EQ(c->ms, b->ms);
        CHECK_EQ(c->chars, b->chars);
        CHECK_EQ(c->chars_src, b->chars_src);
        CHECK(memcmp(c->text, b->text, sizeof b->text) == 0);
        CHECK_EQ(c->kind, 0);                   /* ours, and not in the file */
        CHECK_EQ(c->ctl, CLARUS_NONE);
    }
    for (uint32_t i = 0; i < x->nvoice; i++) {
        CHECK(memcmp(y->voice[i].work, x->voice[i].work, sizeof x->voice[i].work) == 0);
        CHECK_EQ(y->voice[i].frac, x->voice[i].frac);
    }
}

/* ---- the three rows written out by hand --------------------------------------------------------- */

/* utt stretch seg sound start_ms dur_ms lead_ms frame frames onset of stress syll syll_stress
   syll_pos word word_pos w_accent w_type w_step w_emph w_break phrase phrase_pos p_type p_nuclear
   p_phrase p_boundary p_break flush final | pieces pause pause_ms pause_text chars chars_src
   v_gender v_head v_pitch v_range v_rough v_breath v_speed v_gain v_volume w_accent2 | clarus_carry */
static const char row0[] =      /* a stop with a release piece, first of everything */
    "1\t0\t0\tb\t0\t60\t0\t0\t12\t-\t-\t1\t0\t1\tfirst\t0\tfirst\t5\t1\t0\t0\t3\t0\tfirst\t1\t0\t0\t1\t1\t0\t0"
    "\t45+15\t-\t-\t-\t11\t-\t0\t50\t786\t30\t0\t0\t100\t62\t100\t-"
    "\t0";
static const char row7[] =      /* an annotation pause inside its phrase */
    "1\t0\t7\t_\t760\t231\t30\t152\t47\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t1\tmid\t0\t2\t1\t0\t2\t0\t0"
    "\t30+201\tannotation\t300\t`p300\t20\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-"
    "\t-";
static const char row9[] =      /* a lead of two pieces, the glottal onset, the changed voice, the flush */
    "1\t0\t9\ta\t1086\t88\t30\t218\t17\tglottal\t-\t0\t3\t0\tonly\t2\tonly\t3\t2\t0\t2\t1\t1\tmid\t0\t2\t1\t0\t2\t1\t0"
    "\t12+18+58\t-\t-\t-\t-\t-\t0\t60\t786\t30\t0\t0\t100\t62\t100\t-"
    "\t1";
static const char row12[] =     /* a sound that is part of a phoneme of two */
    "1\t0\t12\ta\t1242\t110\t20\t249\t22\t-\tai\t1\t4\t1\tmid\t3\tmid\t5\t1\t0\t0\t3\t1\tmid\t0\t2\t1\t0\t2\t0\t0"
    "\t20+90\t-\t-\t-\t33\t-\t0\t60\t786\t30\t0\t0\t100\t62\t100\t-"
    "\t3";
static const char row14[] =     /* the closing pause */
    "1\t0\t14\t_\t1422\t445\t45\t285\t89\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t0\t1"
    "\t45+400\tboundary\t400\t.\t33\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-"
    "\t-";

int main(void)
{
    clarus_arena *a = NULL;
    int rc = clarus_arena_create(&a, 1 << 16, 1 << 26);
    SKIP_IF_NOSYS(rc, "base/arena.c");
    CHECK_EQ(rc, CLARUS_E_OK);
    if (rc != CLARUS_E_OK)
        return clarus_test_end();

    clarus_langdata L;
    memset(&L, 0, sizeof L);
    L.inv = fx_inventory();
    const clarus_inventory inv = L.inv;

    clarus_stretch *s = NULL, *r = NULL;
    clarus_lv_segfile *sf = NULL;
    FILE *f = NULL;
    const char *where = NULL;
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TIMED, &where), CLARUS_E_OK);

    /* ---- written: the stamp, the count of fields, the rows written out by hand ---- */
    char *text = write_stretch(&L, s, true, 0);
    CHECK(text != NULL);
    if (text == NULL)
        return clarus_test_end();
    {
        char *head = line_of(text, 0);
        CHECK(head != NULL);
        if (head != NULL) {
            size_t n = strlen(head);
            CHECK(n > 13 && strcmp(head + n - 13, "\tclarus_carry") == 0);     /* the stamp */
            CHECK(starts(head, "utt\tstretch\tseg\tsound\tstart_ms\t"));
            int tabs = 0;
            for (const char *p = head; *p; p++)
                tabs += *p == '\t';
            CHECK_EQ(tabs, 47);
        }
        free(head);
        int lines = 0;
        for (const char *p = text; *p; p++)
            lines += *p == '\n';
        CHECK_EQ(lines, FX_NSEG + 1);
        static const struct { int seg; const char *row; } golden[] = {
            { 0, row0 }, { 7, row7 }, { 9, row9 }, { 12, row12 }, { 14, row14 }
        };
        for (size_t k = 0; k < CLARUS_COUNT(golden); k++) {
            char *got = line_of(text, golden[k].seg + 1);
            CHECK_STR(got, golden[k].row);
            free(got);
        }
    }

    /* ---- read back with the inventory: the same stretch, and the same text again ---- */
    clarus_arena *a2 = NULL;
    CHECK_EQ(clarus_arena_create(&a2, 1 << 16, 1 << 26), CLARUS_E_OK);
    rc = read_one(text, &L, a2, &sf, &r, &f);
    if (rc != 1 && sf != NULL)
        fprintf(stderr, "reading our own file: %s\n", clarus_lv_segments_where(sf));
    CHECK_EQ(rc, 1);
    if (rc == 1) {
        CHECK_EQ(clarus_stretch_check(&inv, r, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
        CHECK_STR(where, "");
        same_plan(s, r);
        CHECK_EQ(r->nphone, 0);
        uint32_t no = 99, fr = 99, nf = 99;
        CHECK_EQ(clarus_lv_segments_cols(sf, 9, &no, &fr, &nf), CLARUS_E_OK);
        CHECK_EQ(no, 9);
        CHECK_EQ(fr, 218);
        CHECK_EQ(nf, 17);
        CHECK_EQ(clarus_lv_segments_cols(sf, FX_NSEG, &no, &fr, &nf), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_segments_cols(sf, 0, NULL, NULL, NULL), CLARUS_E_OK);
        char *again = write_stretch(&L, r, true, 0);
        CHECK(again != NULL && strcmp(again, text) == 0);
        /* the comparison can fail: one millisecond moved from one segment to the next */
        r->seg[3].dur += 1;
        r->seg[4].start += 1;
        r->seg[4].dur -= 1;
        char *moved = write_stretch(&L, r, true, 0);
        CHECK(moved != NULL && strcmp(moved, text) != 0);
        free(moved);
        free(again);
        /* the end of the file, and again */
        clarus_stretch *none = s;
        CHECK_EQ(clarus_lv_segments_next(sf, &L, a2, &none), 0);
        CHECK(none == NULL);
        CHECK_EQ(clarus_lv_segments_next(sf, &L, a2, &none), 0);
    }
    done(sf, f);

    /* ---- read back with no inventory: ids of the file's own giving, written back by them ---- */
    clarus_arena_reset(a2);
    rc = read_one(text, NULL, a2, &sf, &r, &f);
    CHECK_EQ(rc, 1);
    if (rc == 1) {
        CHECK_EQ(clarus_stretch_check(NULL, r, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
        CHECK_EQ(r->seg[0].sound, 1);                   /* the first name met; the pause is 0 */
        CHECK_EQ(r->seg[4].sound, CLARUS_SOUND_PAUSE);
        CHECK_STR(clarus_lv_segments_name(sf, true, 0), "_");
        CHECK_STR(clarus_lv_segments_name(sf, true, r->seg[0].sound), "b");
        CHECK_STR(clarus_lv_segments_name(sf, true, r->seg[1].sound), "a");
        CHECK_EQ(r->seg[1].sound, r->seg[3].sound);     /* one name, one id */
        CHECK_EQ(r->seg[12].of, 0);                     /* the first phoneme name met */
        CHECK_STR(clarus_lv_segments_name(sf, false, 0), "ai");
        CHECK(clarus_lv_segments_name(sf, false, 1) == NULL);
        CHECK(clarus_lv_segments_name(sf, true, 99) == NULL);
        CHECK_EQ(r->seg[11].of, CLARUS_OF_INSERTED);
        CHECK_EQ(r->seg[0].of, CLARUS_NONE);
        const clarus_langdata *own = clarus_lv_segments_lang(sf);
        CHECK(own != NULL);
        char *again = write_stretch(own, r, true, 0);
        CHECK(again != NULL && strcmp(again, text) == 0);
        free(again);
        /* without a language table to look up names, ids format as `#N` */
        again = write_stretch(NULL, r, false, 0);
        CHECK(starts(again, "1\t0\t0\t#1\t0\t60\t"));
        free(again);
    }
    done(sf, f);

    /* ---- compact forms: 47 fields, `^` inside a piece, 31 fields ---- */
    {
        char *lab47 = cut_columns(text, 47);
        CHECK(lab47 != NULL);
        char *hat1 = lab47 ? swap(lab47, "\t45+15\t", "\t5^40+15\t") : NULL;
        char *hat2 = hat1 ? swap(hat1, "\t12+18+58\t", "\t12+18+6^43^9\t") : NULL;
        CHECK(hat2 != NULL);
        if (hat2 != NULL) {
            clarus_arena_reset(a2);
            rc = read_one(hat2, &L, a2, &sf, &r, &f);
            if (rc != 1 && sf != NULL)
                fprintf(stderr, "reading 47 fields: %s\n", clarus_lv_segments_where(sf));
            CHECK_EQ(rc, 1);
            if (rc == 1) {
                CHECK_EQ(clarus_stretch_check(&inv, r, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
                CHECK_EQ(r->seg[0].tail, 15);
                CHECK_EQ(r->seg[9].fold, 12);
                CHECK_EQ(r->seg[9].lead, 30);
                CHECK_EQ(r->word[1].carry, 0);          /* absent in 47-column form */
                char *again = write_stretch(&L, r, true, 0);
                char *again47 = again ? cut_columns(again, 47) : NULL;
                /* identical across the 47 shared columns, with `^` pieces summed */
                CHECK(again47 != NULL && strcmp(again47, lab47) == 0);
                free(again47);
                free(again);
            }
            done(sf, f);
        }
        free(hat2);
        free(hat1);

        char *lab31 = cut_columns(text, 31);
        CHECK(lab31 != NULL);
        if (lab31 != NULL) {
            clarus_arena_reset(a2);
            rc = read_one(lab31, &L, a2, &sf, &r, &f);
            CHECK_EQ(rc, 1);
            if (rc == 1) {
                CHECK_EQ(clarus_stretch_check(&inv, r, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
                CHECK_STR(where, "");
                CHECK_EQ(r->nvoice, 0);
                CHECK_EQ(r->nbrk, FX_NBRK);
                CHECK_EQ(r->brk[1].pause, 0);
                CHECK_EQ(r->seg[0].tail, 0);
                CHECK_EQ(r->seg[9].fold, 0);
                CHECK_EQ(r->seg[9].lead, 30);
                CHECK_EQ(r->word[2].nbrk_before, 2);
                CHECK_EQ(r->word[0].chars, CLARUS_NO_CHARS);
                char *again = write_stretch(&L, r, true, 0);
                char *again31 = again ? cut_columns(again, 31) : NULL;
                CHECK(again31 != NULL && strcmp(again31, lab31) == 0);
                free(again31);
                free(again);
            }
            done(sf, f);
            free(lab31);
        }

        /* another count of fields is no segment file; neither is a column under another name */
        char *lab40 = cut_columns(text, 40);
        if (lab40 != NULL) {
            f = spit(lab40);
            CHECK_EQ(clarus_lv_segments_open(f, &sf), CLARUS_E_DATA);
            CHECK(sf == NULL);
            fclose(f);
            free(lab40);
        }
        char *named = swap(text, "\tsyll_stress\t", "\tsyl_stress\t");
        if (named != NULL) {
            f = spit(named);
            CHECK_EQ(clarus_lv_segments_open(f, &sf), CLARUS_E_DATA);
            fclose(f);
            free(named);
        }
        char *work = lab47 ? swap(lab47, "\tw_accent2\n", "\tw_accent2\tw_work\n") : NULL;
        CHECK(work != NULL);
        if (work != NULL) {
            f = spit(work);
            CHECK_EQ(clarus_lv_segments_open(f, &sf), CLARUS_E_DATA);
            fclose(f);
            free(work);
        }
        f = spit("");
        CHECK_EQ(clarus_lv_segments_open(f, &sf), CLARUS_E_DATA);
        fclose(f);
        CHECK_EQ(clarus_lv_segments_open(NULL, &sf), CLARUS_E_ARG);
        free(lab47);
    }

    /* ---- numbered over the run, beyond what sixteen bits hold; two stretches in one file ---- */
    {
        s->utt = 3;
        s->index = 4000;
        s->first_seg = 70000;
        char *one = write_stretch(&L, s, true, 1000000);
        s->index = 4001;
        s->first_seg = 70000 + FX_NSEG;
        char *two = write_stretch(&L, s, false, 1000374);
        CHECK(one != NULL && two != NULL);
        if (one != NULL && two != NULL) {
            char *both = malloc(strlen(one) + strlen(two) + 1);
            strcpy(both, one);
            strcat(both, two);
            char *l1 = line_of(both, 1);
            CHECK(starts(l1, "3\t4000\t70000\tb\t0\t60\t0\t1000000\t12\t"));
            free(l1);
            clarus_arena_reset(a2);
            rc = read_one(both, &L, a2, &sf, &r, &f);
            CHECK_EQ(rc, 1);
            if (rc == 1) {
                CHECK_EQ(r->utt, 3);
                CHECK_EQ(r->index, 4000);
                CHECK_EQ(r->first_seg, 70000);
                CHECK_EQ(r->nseg, FX_NSEG);
                uint32_t no = 0, fr = 0;
                CHECK_EQ(clarus_lv_segments_cols(sf, 14, &no, &fr, NULL), CLARUS_E_OK);
                CHECK_EQ(no, 70014);
                CHECK_EQ(fr, 1000285);
                clarus_stretch *r2 = NULL;
                CHECK_EQ(clarus_lv_segments_next(sf, &L, a2, &r2), 1);
                CHECK(r2 != NULL);
                if (r2 != NULL) {
                    CHECK_EQ(r2->index, 4001);
                    CHECK_EQ(r2->first_seg, 70000 + FX_NSEG);
                    CHECK_EQ(r2->nseg, FX_NSEG);
                    CHECK_EQ(r2->nword, FX_NWORD);
                    CHECK_EQ(clarus_stretch_check(&inv, r2, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
                    CHECK_EQ(clarus_lv_segments_cols(sf, 0, &no, NULL, NULL), CLARUS_E_OK);
                    CHECK_EQ(no, 70000 + FX_NSEG);
                    char *again = write_stretch(&L, r2, false, 1000374);
                    CHECK(again != NULL && strcmp(again, two) == 0);
                    free(again);
                }
                CHECK_EQ(clarus_lv_segments_next(sf, &L, a2, &r2), 0);
            }
            done(sf, f);
            /* rows that do not run on are refused */
            refuse(both, "\n3\t4000\t70001\t", "\n3\t4000\t70002\t", &L, a2, "do not run on");
            free(both);
        }
        free(one);
        free(two);
        s->utt = 1;
        s->index = 0;
        s->first_seg = 0;
    }

    /* ---- a later-lineage voice: two of the nine numbers are fractions ---- */
    {
        clarus_langdata later = L;
        later.inv.facts = &fx_facts_later;
        for (uint32_t v = 0; v < s->nvoice; v++) {
            s->voice[v].work[CLARUS_VW_PITCH] = 11891500;      /* 1189.15 */
            s->voice[v].work[CLARUS_VW_VOLUME] = 20200;        /* 2.02    */
        }
        s->voice[1].work[CLARUS_VW_PITCH] = 19687621;          /* 1968.7621 */
        s->voice[1].work[CLARUS_VW_VOLUME] = 10000;            /* 1         */
        char *fr = write_stretch(&later, s, true, 0);
        CHECK(fr != NULL);
        if (fr != NULL) {
            CHECK(strstr(fr, "\t0\t50\t1189.15\t30\t0\t0\t100\t62\t2.02\t-\t") != NULL);
            CHECK(strstr(fr, "\t0\t60\t1968.7621\t30\t0\t0\t100\t62\t1\t-\t") != NULL);
            /* with the language's facts, and with none: the rows themselves say it */
            for (int pass = 0; pass < 2; pass++) {
                clarus_arena_reset(a2);
                rc = read_one(fr, pass == 0 ? &later : NULL, a2, &sf, &r, &f);
                CHECK_EQ(rc, 1);
                if (rc == 1) {
                    CHECK_EQ(r->nvoice, 2);
                    CHECK_EQ(r->voice[0].frac, 1);
                    CHECK_EQ(r->voice[0].work[CLARUS_VW_PITCH], 11891500);
                    CHECK_EQ(r->voice[0].work[CLARUS_VW_VOLUME], 20200);
                    CHECK_EQ(r->voice[1].work[CLARUS_VW_PITCH], 19687621);
                    CHECK_EQ(r->voice[1].work[CLARUS_VW_VOLUME], 10000);
                    char *again = write_stretch(pass == 0 ? &later : clarus_lv_segments_lang(sf), r, true, 0);
                    CHECK(again != NULL && strcmp(again, fr) == 0);
                    free(again);
                }
                done(sf, f);
            }
            /* a fraction in a language that has none, and one too fine to hold */
            refuse(fr, "\t1189.15\t", "\t1189.15\t", &L, a2, "v_pitch");
            refuse(fr, "\t1189.15\t", "\t1189.15001\t", &later, a2, "v_pitch");
            refuse(fr, "\t1189.15\t", "\t1189.150\t", &later, a2, "v_pitch");
            free(fr);
        }
        clarus_arena_reset(a);
        CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
    }

    /* ---- French-style liaison plans: a syllable starting in the previous word, and a word with
            no syllable of its own; `link` is derived from those two columns ---- */
    {
        clarus_stretch *fr = NULL;
        clarus_arena_reset(a);
        CHECK_EQ(fx_build_linked(a, &fr), CLARUS_E_OK);
        char *lk = fr ? write_stretch(&L, fr, true, 0) : NULL;
        CHECK(lk != NULL);
        if (lk != NULL) {
            char *l3 = line_of(lk, 3), *l5 = line_of(lk, 5);
            /* the k: syllable 1, word 0; the s: syllable 2, word 2, the only sound of its word */
            CHECK(starts(l3, "1\t0\t2\tk\t130\t60\t15\t26\t12\t-\t-\t0\t1\t0\tfirst\t0\tlast\t"));
            CHECK(starts(l5, "1\t0\t4\ts\t280\t70\t20\t56\t14\t-\t-\t0\t2\t0\tfirst\t2\tonly\t"));
            free(l3);
            free(l5);
            for (int cols = 31; cols <= 48; cols += cols == 31 ? 16 : 1) {
                char *form = cut_columns(lk, cols);
                clarus_arena_reset(a2);
                rc = read_one(form, &L, a2, &sf, &r, &f);
                if (rc != 1 && sf != NULL)
                    fprintf(stderr, "reading the linked shape: %s\n", clarus_lv_segments_where(sf));
                CHECK_EQ(rc, 1);
                if (rc == 1) {
                    CHECK_EQ(clarus_stretch_check(&inv, r, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
                    CHECK_STR(where, "");
                    CHECK_EQ(r->nword, FXL_NWORD);
                    CHECK_EQ(r->nsyl, FXL_NSYL);
                    for (uint32_t i = 0; i < r->nseg && i < fr->nseg; i++) {
                        CHECK_EQ(r->seg[i].link, fr->seg[i].link);
                        CHECK_EQ(r->seg[i].syl, fr->seg[i].syl);
                        CHECK_EQ(r->seg[i].word, fr->seg[i].word);
                    }
                    for (uint32_t w = 0; w < r->nword && w < fr->nword; w++) {
                        CHECK_EQ(r->word[w].syl0, fr->word[w].syl0);
                        CHECK_EQ(r->word[w].nsyl, fr->word[w].nsyl);
                    }
                    for (uint32_t y = 0; y < r->nsyl && y < fr->nsyl; y++)
                        CHECK_EQ(r->syl[y].word, fr->syl[y].word);
                    char *again = write_stretch(&L, r, true, 0);
                    char *again_cut = again ? cut_columns(again, cols) : NULL;
                    CHECK(again_cut != NULL && strcmp(again_cut, form) == 0);
                    free(again_cut);
                    free(again);
                }
                done(sf, f);
                free(form);
            }
            free(lk);
        }
        clarus_arena_reset(a);
        CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
    }

    /* ---- edge cases: a segment whose entire duration is spent in its lead (e.g. French `R`/`?`,
            Castilian `J`), the Finnish onset `hh`, and an `of` name not in the phoneme table read
            as CLARUS_NONE ---- */
    {
        clarus_seg g = take(text, "\t1242\t110\t20\t", "\t1242\t110\t110\t", "\t20+90\t", "\t110\t",
                         &L, a2, true, 12);
        CHECK_EQ(g.dur, 110);
        CHECK_EQ(g.lead, 110);
        CHECK_EQ(g.fold, 0);
        CHECK_EQ(g.tail, 0);
        g = take(text, "\tglottal\t", "\thh\t", NULL, NULL, &L, a2, true, 9);
        CHECK_EQ(g.onset, CLARUS_ONSET_HH);
        g = take(text, "\tai\t", "\t0\t", NULL, NULL, &L, a2, false, 12);
        CHECK_EQ(g.of, CLARUS_NONE);
        CHECK_EQ(g.dur, 110);
    }

    /* ---- a 0 in w_accent2 (Japanese: a word read out from a refused annotation) is a value of
            its own: held as 0 with the word flagged, written back as the 0 it was, while a hyphen
            stays "none" (made-up rows: the fixture with every hyphen of that column swapped for 0) ---- */
    {
        const char *plain = "\t62\t100\t-\t0\n";
        const char *zero = "\t62\t100\t0\t0\n";
        char *changed = swap_all(text, plain, zero);
        CHECK(changed != NULL && strcmp(changed, text) != 0);
        if (changed != NULL) {
            clarus_lv_segfile *zsf;
            clarus_stretch *zs;
            FILE *zf;
            clarus_arena_reset(a2);
            int zrc = read_one(changed, &L, a2, &zsf, &zs, &zf);
            CHECK_EQ(zrc, 1);
            if (zrc == 1) {
                uint32_t flagged = 0;
                for (uint32_t i = 0; i < zs->nword; i++) {
                    CHECK_EQ(zs->word[i].accent2, 0);
                    if (zs->word[i].flags & CLARUS_W_ACCENT2_ZERO)
                        flagged++;
                }
                CHECK(flagged > 0);
                char *back = write_stretch(&L, zs, true, 0);
                CHECK(back != NULL && strcmp(back, changed) == 0);
                free(back);
                /* the same row with the hyphen is not flagged and is written back with it */
                done(zsf, zf);
                clarus_arena_reset(a2);
                zrc = read_one(text, &L, a2, &zsf, &zs, &zf);
                CHECK_EQ(zrc, 1);
                if (zrc == 1) {
                    for (uint32_t i = 0; i < zs->nword; i++)
                        CHECK((zs->word[i].flags & CLARUS_W_ACCENT2_ZERO) == 0);
                }
            }
            done(zsf, zf);
            free(changed);
        }
    }

    /* ---- what the stretch cannot hold stops the reader ---- */
    refuse(text, "\tb\t0\t60\t", "\tzz\t0\t60\t", &L, a2, "unknown sound");
    refuse(text, "\tglottal\t", "\tcreak\t", &L, a2, "onset");
    refuse(text, "\tglottal\t", "\thhh\t", &L, a2, "onset");
    refuse(text, "\t20+90\t", "\t20\t", &L, a2, "pieces");    /* a lead alone that is not dur_ms */
    refuse(text, "\t0\t60\t0\t0\t12\t", "\t0\t60\t60\t0\t12\t", &L, a2, "a lead of 2 pieces and a span of 0");
    refuse(text, "\tfirst\t0\tfirst\t", "\tfirst\t0\tinitial\t", &L, a2, "word_pos");
    refuse(text, "\t45+15\t", "\t45+14\t", &L, a2, "pieces");
    refuse(text, "\t45+15\t", "\t45+15+0\t", &L, a2, "pieces");
    refuse(text, "\t45+15\t", "\t60+0\t", &L, a2, "no length");
    refuse(text, "\t45+15\t", "\t45+x\t", &L, a2, "pieces");
    refuse(text, "\t12+18+58\t", "\t12+17+59\t", &L, a2, "lead_ms");
    refuse(text, "\t12+18+58\t", "\t10+2+18+58\t", &L, a2, "a lead of 3 pieces");
    refuse(text, "\tannotation\t300\t", "\tbreath\t300\t", &L, a2, "pause");
    refuse(text, "\tvoice\t-\t`vh60\t", "\tvoice\t50\t`vh60\t", &L, a2, "voice");
    refuse(text, "\tboundary\t150\t,\t", "\tboundary\t-\t,\t", &L, a2, "pause_ms");
    refuse(text, "1\t0\t7\t_\t760\t231\t30\t152\t47\t-\t-\t-\t-", "1\t0\t7\t_\t760\t231\t30\t152\t47\t-\t-\t1\t-",
           &L, a2, "a pause with");
    refuse(text, "\t1\t0\t1\tfirst\t0\tfirst\t5\t", "\t1\t0\t1\tfirst\t0\tfirst\t4\t", &L, a2, "do not agree");
    refuse(text, "1\t0\t1\ta\t60\t100\t30\t12\t20\t-\t-\t1\t0\t1\tlast",
           "1\t0\t1\ta\t60\t100\t30\t12\t20\t-\t-\t1\t2\t1\tlast", &L, a2, "syllable");
    refuse(text, "\t760\t231\t30\t", "\t760\t231\t300\t", &L, a2, "lead");
    refuse(text, "\n1\t0\t3\t", "\n1\t0\t3\t\t", &L, a2, "fields");
    refuse(text, "\t0\t60\t0\t0\t12\t", "\t0\t060\t0\t0\t12\t", &L, a2, "dur_ms");
    refuse(text, "\t62\t100\t-\t0\n", "\t62\t100\t00\t0\n", &L, a2, "w_accent2");
    refuse(text, "\t62\t100\t-\t0\n", "\t62\t100\t-1\t0\n", &L, a2, "w_accent2");
    refuse(text, "\t-\t0\n", "\t-\t-\n", &L, a2, "clarus_carry");
    {
        /* a pause text the stretch has no room for is not cut short */
        char longer[64] = "\tannotation\t300\t`p";
        strcat(longer, "300000000000000000000000000\t");
        refuse(text, "\tannotation\t300\t`p300\t", longer, &L, a2, "pause_text");
    }

    /* ---- stress and syll_stress 3 (Mandarin) round-trip; 4 is refused ---- */
    {
        char *s3 = swap(text, "\t1\t0\t1\tfirst\t", "\t3\t0\t3\tfirst\t");
        char *s3b = s3 ? swap(s3, "\t1\t0\t1\tlast\t", "\t3\t0\t3\tlast\t") : NULL;
        free(s3);
        CHECK(s3b != NULL);
        if (s3b != NULL) {
            clarus_arena_reset(a2);
            rc = read_one(s3b, &L, a2, &sf, &r, &f);
            CHECK_EQ(rc, 1);
            if (rc == 1) {
                CHECK_EQ(r->syl[0].stress, 3);
                CHECK_EQ(r->seg[0].stress, 3);
                char *again = write_stretch(&L, r, true, 0);
                CHECK(again != NULL && strcmp(again, s3b) == 0);
                free(again);
            }
            done(sf, f);
            refuse(s3b, "\t3\t0\t3\tfirst\t", "\t4\t0\t3\tfirst\t", &L, a2, "stress");
            refuse(s3b, "\t3\t0\t3\tfirst\t", "\t3\t0\t4\tfirst\t", &L, a2, "syll_stress");
            free(s3b);
        }
    }

    /* ---- the writer's own refusals ---- */
    {
        FILE *o = tmpfile();
        CHECK_EQ(clarus_lv_segments_row(o, &L, s, FX_NSEG, 0, 0), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_segments_row(NULL, &L, s, 0, 0, 0), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_segments_row(o, &L, NULL, 0, 0, 0), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_segments_header(NULL), CLARUS_E_ARG);
        s->seg[0].word = 77;
        CHECK_EQ(clarus_lv_segments_row(o, &L, s, 0, 0, 0), CLARUS_E_ARG);
        fclose(o);
    }

    free(text);
    clarus_arena_destroy(a2);
    clarus_arena_destroy(a);
    return clarus_test_end();
}
