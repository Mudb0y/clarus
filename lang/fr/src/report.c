/*
 * lang/fr/src/report.c -- French language operations wrapper with report-format liaison rewriting.
 *
 * In the utterance stretch, carried liaison consonants (CLARUS_PH_LATENT) sit at the start of the
 * next word's first syllable; in report formatting they are moved onto a trailing syllable ending
 * in '_' on the preceding word, and the next word's group opens without its leading dot.
 */
#include <string.h>

#include "base/arena.h"
#include "fr.h"
#include "text/front.h"

static int fl_open(const clarus_lang *lang, const clarus_langdata *data, const clarus_lang_env *env, clarus_lang_state **out)
{
    return clarus_front_lang_ops.open(lang, data, env, out);
}

static void fl_close(clarus_lang_state *st) { clarus_front_lang_ops.close(st); }
static void fl_forget(clarus_lang_state *st) { clarus_front_lang_ops.forget(st); }

static int fl_next(clarus_lang_state *st, const clarus_unit_in *in, clarus_arena *a, clarus_unit_out *out)
{
    return clarus_front_lang_ops.next_unit(st, in, a, out);
}

static int fl_report(clarus_lang_state *st, const clarus_stretch *s, clarus_buf *out)
{
    clarus_stretch t = *s;
    clarus_word *w;
    clarus_syl *y;
    clarus_phone *p;
    uint32_t ns = 0, np = 0;
    const clarus_langdata *d;

    d = clarus_front_data((const clarus_front *)st);
    if (s->nword == 0 || s->arena == NULL)
        return clarus_report_write(d, s, out);
    w = clarus_arena_alloc(s->arena, ((size_t)s->nword + 1) * sizeof *w, 8);
    y = clarus_arena_alloc(s->arena, ((size_t)s->nsyl + s->nword + 1) * sizeof *y, 8);
    p = clarus_arena_alloc(s->arena, ((size_t)s->nphone + 1) * sizeof *p, 8);
    if (w == NULL || y == NULL || p == NULL)
        return CLARUS_E_NOMEM;
    memcpy(w, s->word, (size_t)s->nword * sizeof *w);
    for (uint32_t k = 0; k < s->nword; k++) {
        const clarus_word *src = &s->word[k];
        uint32_t first = ns;

        for (uint32_t q = 0; q < src->nsyl; q++) {
            const clarus_syl *sy = &s->syl[src->syl0 + q];
            uint32_t from = sy->phone0, count = sy->nphone;

            if (q == 0)
                while (count > 1 && s->phone[from].reserved[0] == 1) {
                    from++;                                 /* a carried consonant: it belongs to the word before */
                    count--;
                }
            y[ns] = *sy;
            y[ns].phone0 = (uint16_t)np;
            y[ns].nphone = (uint16_t)count;
            for (uint32_t i = 0; i < count; i++) {
                p[np] = s->phone[from + i];
                p[np].flags = (uint8_t)(p[np].flags & ~CLARUS_PH_LATENT);
                if (p[np].reserved[0] == 1)
                    p[np].reserved[0] = 0;
                p[np].syl = (uint16_t)ns;
                np++;
            }
            ns++;
        }
        if (k + 1 < s->nword && s->word[k + 1].nsyl != 0) {
            const clarus_word *nx = &s->word[k + 1];
            const clarus_syl *sy0 = &s->syl[nx->syl0];
            uint32_t nc = 0;

            while (nc + 1 < sy0->nphone && s->phone[sy0->phone0 + nc].reserved[0] == 1)
                nc++;
            if (nc > 0) {
                y[ns].word = (uint16_t)k;
                y[ns].phone0 = (uint16_t)np;
                y[ns].nphone = (uint16_t)nc;
                y[ns].stress = 0;
                y[ns].tone = 0;
                for (uint32_t i = 0; i < nc; i++) {
                    p[np] = s->phone[sy0->phone0 + i];
                    p[np].reserved[0] = 0;
                    p[np].syl = (uint16_t)ns;
                    np++;
                }
                ns++;
            }
        }
        w[k].syl0 = (uint16_t)first;
        w[k].nsyl = (uint16_t)(ns - first);
    }
    /* an elided clitic and the word it is written with are one group of the report: the clitic's
       syllables are put at the head of the next word's, and its own group, now empty, is dropped
       from the text below (the sounds of a clitic that stay in the group are marked 2) */
    for (uint32_t k = 0; k + 1 < s->nword; k++) {
        const clarus_word *nx = &s->word[k + 1];

        if (nx->nsyl != 0 && w[k].nsyl != 0 && s->phone[s->syl[nx->syl0].phone0].reserved[0] == 2) {
            w[k + 1].syl0 = w[k].syl0;
            w[k + 1].nsyl = (uint16_t)(w[k].nsyl + w[k + 1].nsyl);
            w[k].nsyl = 0;
            w[k].level = 1;
        } else if (nx->nsyl != 0 && w[k].nsyl == 0 && s->phone[s->syl[nx->syl0].phone0].reserved[0] == 2) {
            w[k].level = 1;
        }
    }
    {
        size_t start = out->len, rd, wr;
        int rc;

        t.word = w;
        t.syl = y;
        t.nsyl = ns;
        t.phone = p;
        t.nphone = np;
        if ((rc = clarus_report_write(d, &t, out)) != 0)
            return rc;
        for (rd = wr = start; rd < out->len; rd++) {
            if (rd + 2 < out->len + 0 && out->p[rd] == '`' && out->p[rd + 1] == '[' && out->p[rd + 2] == ']') {
                rd += 2;
                continue;
            }
            out->p[wr++] = out->p[rd];
        }
        out->len = wr;
        return 0;
    }
}

const clarus_lang_ops fl_lang_ops = { fl_open, fl_close, fl_forget, fl_next, fl_report };
