/*
 * levels/unit.c -- reconstruct pre-realisation clarus_stretch units from L2 report + L3 segment files.
 * Contract: levels/unit.h. Built into the level library clarusdev for tools and tests; never into libeci.
 *
 * The segment file gives phrase/word/syllable structure and breaks while the phoneme report gives
 * phoneme symbols. The k-th group of an utterance's report corresponds to the k-th word of the
 * utterance across stretches, with two language-specific alignments handled explicitly:
 *   - French liaison / elided single-consonant words (`[.l0e.z_]` -> z carried to next word's
 *     first syllable, or combined groups via `group_words`), and Canadian French `t` before
 *     affricated `s` (`merge_coda`);
 *   - Finnish word-initial `/h/` written before the first syllable mark (`[h.0...]`), which joins
 *     the word's first syllable (`onset = h`).
 * Mismatches return CLARUS_E_DATA naming the utterance and word.
 */
#include <stdlib.h>
#include <string.h>

#include "levels/unit.h"
#include "text/pron.h"

struct clarus_lv_unitsrc {
    clarus_lv_segfile *sf;
    char          **line;           /* one report line for each utterance */
    size_t         *len;
    size_t          nline;
    uint32_t        utt;            /* the utterance being read, from 1; 0 before the first */
    size_t          pos;            /* where in that line */
    clarus_report_item pending;        /* an item read ahead */
    int             have_pending;
    char            where[160];
};

int clarus_lv_unit_open(clarus_lv_segfile *sf, FILE *report, clarus_lv_unitsrc **out)
{
    if (sf == NULL || report == NULL || out == NULL) return CLARUS_E_ARG;
    clarus_lv_unitsrc *us = calloc(1, sizeof *us);
    if (us == NULL) return CLARUS_E_NOMEM;
    us->sf = sf;
    size_t cap = 0, n = 0;
    int c = 0;
    for (;;) {
        size_t lcap = 256, ln = 0;
        char *b = malloc(lcap);
        if (b == NULL) { clarus_lv_unit_close(us); return CLARUS_E_NOMEM; }
        while ((c = fgetc(report)) != EOF && c != '\n') {
            if (ln + 1 >= lcap) {
                char *nb = realloc(b, lcap *= 2);
                if (nb == NULL) { free(b); clarus_lv_unit_close(us); return CLARUS_E_NOMEM; }
                b = nb;
            }
            b[ln++] = (char)c;
        }
        if (c == EOF && ln == 0) { free(b); break; }
        if (n == cap) {
            size_t nc = cap ? cap * 2 : 8;
            char **nl = realloc(us->line, nc * sizeof *nl);
            size_t *nlen = realloc(us->len, nc * sizeof *nlen);
            if (nl != NULL) us->line = nl;
            if (nlen != NULL) us->len = nlen;
            if (nl == NULL || nlen == NULL) { free(b); clarus_lv_unit_close(us); return CLARUS_E_NOMEM; }
            cap = nc;
        }
        us->line[n] = b;
        us->len[n++] = ln;
        us->nline = n;
        if (c == EOF) break;
    }
    *out = us;
    return 0;
}

void clarus_lv_unit_close(clarus_lv_unitsrc *us)
{
    if (us == NULL) return;
    for (size_t i = 0; i < us->nline; i++) free(us->line[i]);
    free(us->line);
    free(us->len);
    free(us);
}

/* The next word of the report line, with the punctuation printed after it (empty if none). */
static int next_word(clarus_lv_unitsrc *us, clarus_report_item *word, uint8_t after[16])
{
    const uint8_t *line = (const uint8_t *)us->line[us->utt - 1];
    size_t n = us->len[us->utt - 1];
    clarus_report_item it;
    int have = 0;

    after[0] = 0;
    for (;;) {
        int rc;
        if (us->have_pending) { it = us->pending; us->have_pending = 0; rc = 1; }
        else rc = clarus_report_next(line, n, &us->pos, &it);
        if (rc < 0) return rc;
        if (rc == 0) return have;
        if (it.kind == CLARUS_RK_WORD) {
            if (have) { us->pending = it; us->have_pending = 1; return 1; }
            *word = it;
            have = 1;
        } else if (it.kind == CLARUS_RK_PUNCT && have) {
            if (it.len > 15) return CLARUS_E_DATA;
            memcpy(after, it.text, it.len);
            after[it.len] = 0;
        }
    }
}

const char *clarus_lv_unit_where(const clarus_lv_unitsrc *us) { return us != NULL ? us->where : ""; }

static bool has_nucleus(const clarus_langdata *L, const clarus_pron *p, const clarus_pron_syl *y)
{
    for (uint32_t i = 0; i < y->nphone; i++)
        if (L->inv.phoneme[p->phone[y->phone0 + i]].flags & CLARUS_PHF_NUCLEUS) return true;
    return false;
}

/* The words of the stretch, from word `w` on, that one report group of `g` syllables stands for.
 * A group is one word, or several where the segment file made several of what the report writes
 * as one: a word that is only a consonant, carried into the next word's syllable, has no syllable
 * of its own (the elided pronoun of French), so it leads the group of the word that takes it in.
 * A run takes words until their syllables add up to what the group has, and a word with none
 * does not end a run short of it. Three ways the group's syllables can add up:
 *   - all of them are the words' (the usual);
 *   - the last has no nucleus: it is a consonant carried into the next word, and the words have
 *     one syllable fewer (`*carry_out`; there must be a word after the run);
 *   - the first has no nucleus: it is read as the head of the second (Finnish; `*lead_in`).
 * The shortest run of the ways that fit is the group's, which is what keeps a trailing word with
 * no syllable of its own out of a group whose own last syllable already holds the consonant.
 * Returns whether any way fits. */
static bool group_words(const clarus_stretch *s, uint32_t w, uint32_t g, const clarus_pron *pr,
                        const clarus_langdata *L, uint32_t *nrun, bool *carry_out, uint32_t *lead_in)
{
    bool found = false;
    for (int way = 0; way < 3; way++) {
        uint32_t target = way == 0 ? g : g - 1;
        if (way == 1 && !(g >= 1 && !has_nucleus(L, pr, &pr->syl[g - 1]))) continue;
        if (way == 2 && !(g >= 2 && !has_nucleus(L, pr, &pr->syl[0]))) continue;
        uint32_t j = w, sum = 0;
        do { sum += s->word[j].nsyl; j++; } while (j < s->nword && sum < target);
        if (sum != target) continue;
        if (way == 1 && j >= s->nword) continue;
        if (!found || j - w < *nrun) {
            found = true;
            *nrun = j - w;
            *carry_out = way == 1;
            *lead_in = way == 2 ? 1u : 0u;
        }
    }
    return found;
}

/* Two groups read as one, for the plan whose second group opens with a consonant that the
 * segment file puts at the end of the first group's last syllable (Canadian French `t` before an
 * affricated `s`: the report writes `[.k0'@E'][t.s0y]` and the plan has the t in the syllable of
 * the vowel before it). The report writes that consonant as a syllable of its own at the head of
 * its group, which here is only a way of writing it; the syllables of the two together are the
 * first group's, the consonant on the last of them, and the second group's others. False if the
 * two do not stand so. */
static bool merge_coda(clarus_arena *a, const clarus_langdata *L, const clarus_pron *x, const clarus_pron *y,
                       clarus_pron *out)
{
    if (x->nsyl == 0 || y->nsyl < 2 || has_nucleus(L, y, &y->syl[0]) ||
        !has_nucleus(L, x, &x->syl[x->nsyl - 1]))
        return false;
    const uint32_t np = (uint32_t)x->nphone + y->nphone, ns = (uint32_t)x->nsyl + y->nsyl - 1;
    uint16_t *ph = clarus_arena_alloc(a, np * sizeof *ph, _Alignof(uint16_t));
    clarus_pron_syl *sy = clarus_arena_alloc(a, ns * sizeof *sy, _Alignof(clarus_pron_syl));
    if (ph == NULL || sy == NULL) return false;
    memcpy(ph, x->phone, x->nphone * sizeof *ph);
    memcpy(ph + x->nphone, y->phone, y->nphone * sizeof *ph);
    memcpy(sy, x->syl, x->nsyl * sizeof *sy);
    sy[x->nsyl - 1].nphone = (uint16_t)(sy[x->nsyl - 1].nphone + y->syl[0].nphone);
    for (uint32_t k = 1; k < y->nsyl; k++) {
        sy[x->nsyl - 1 + k] = y->syl[k];
        sy[x->nsyl - 1 + k].phone0 = (uint16_t)(y->syl[k].phone0 + x->nphone);
    }
    memset(out, 0, sizeof *out);
    out->phone = ph;
    out->syl = sy;
    out->nphone = (uint16_t)np;
    out->nsyl = (uint16_t)ns;
    out->latent = y->latent;
    return true;
}

static int fail(clarus_lv_unitsrc *us, uint32_t utt, uint32_t word, const char *why)
{
    snprintf(us->where, sizeof us->where, "utterance %u, word %u: %s", utt, word, why);
    return CLARUS_E_DATA;
}

int clarus_lv_unit_next(clarus_lv_unitsrc *us, const clarus_langdata *L, clarus_arena *a, clarus_stretch **out)
{
    if (us == NULL || L == NULL || a == NULL || out == NULL) return CLARUS_E_ARG;
    if (L->inv.phoneme == NULL) return CLARUS_E_DATA;

    clarus_stretch *s;
    int rc = clarus_lv_segments_next(us->sf, L, a, &s);
    if (rc < 0) return rc;
    if (rc == 0) {
        clarus_report_item rest;
        uint8_t junk[16];
        if (us->utt != 0 && next_word(us, &rest, junk) > 0)
            return fail(us, us->utt, 0, "the report has more words than the segment file");
        return 0;
    }

    if (s->utt != us->utt) {
        clarus_report_item rest;
        uint8_t junk[16];
        if (us->utt != 0 && next_word(us, &rest, junk) > 0)
            return fail(us, us->utt, 0, "the report has more words than the segment file");
        if (s->utt == 0 || s->utt > us->nline) return fail(us, s->utt, 0, "the report has no line for it");
        us->utt = s->utt;
        us->pos = 0;
        us->have_pending = 0;
    }

    /* the phones that stood alone at the end of the last word, waiting for the next */
    const uint16_t *carry = NULL;
    uint32_t ncarry = 0;
    uint8_t carry_latent = 0;
    uint16_t carry_buf[16];

    for (uint32_t w = 0; w < s->nword;) {
        clarus_report_item it;
        uint8_t after[16];
        rc = next_word(us, &it, after);
        if (rc < 0) return fail(us, s->utt, w, "the report is malformed");
        if (rc == 0) return fail(us, s->utt, w, "the report has fewer words than the segment file");

        clarus_pron pr;
        rc = clarus_pron_parse_as(L, CLARUS_PRON_REPORT, it.text, it.len, &pr, a);
        if (rc != 1) return fail(us, s->utt, w, "a group the notation does not read");

        /* which of the segment file's words the group is, and how its syllables are shared out */
        uint32_t g = pr.nsyl;
        uint32_t nrun = 0, lead_in = 0;
        bool carry_out = false;
        int8_t level_rest = it.level;   /* the level of the run's words after the first */
        if (g == 0) return fail(us, s->utt, w, "its syllables are not the segment file's");
        if (!group_words(s, w, g, &pr, L, &nrun, &carry_out, &lead_in)) {
            /* or it is two groups, the second's head consonant being the first's coda */
            const size_t save_pos = us->pos;
            const clarus_report_item save_item = us->pending;
            const int save_have = us->have_pending;
            clarus_report_item it2;
            uint8_t after2[16];
            clarus_pron pr2, merged;
            bool ok = after[0] == 0 && next_word(us, &it2, after2) > 0 &&
                      clarus_pron_parse_as(L, CLARUS_PRON_REPORT, it2.text, it2.len, &pr2, a) == 1 &&
                      merge_coda(a, L, &pr, &pr2, &merged) &&
                      group_words(s, w, merged.nsyl, &merged, L, &nrun, &carry_out, &lead_in) && nrun >= 2;
            if (!ok) {
                us->pos = save_pos;
                us->pending = save_item;
                us->have_pending = save_have;
                return fail(us, s->utt, w, "its syllables are not the segment file's");
            }
            pr = merged;
            g = pr.nsyl;
            level_rest = it2.level;
            memcpy(after, after2, sizeof after);
        }
        const uint32_t emit_syl = carry_out ? g - 1 : g - lead_in;
        uint32_t syl_base = 0;          /* the stretch's syllable that the group's first one is */
        for (uint32_t j = w; j < w + nrun; j++)
            if (s->word[j].nsyl != 0) { syl_base = s->word[j].syl0; break; }

        for (uint32_t j = w; j < w + nrun; j++) {
            s->word[j].level = j == w ? it.level : level_rest;
            if (j + 1 == w + nrun) memcpy(s->word[j].after, after, sizeof s->word[j].after);
        }

        for (uint32_t y = 0; y < emit_syl; y++) {
            clarus_syl *sy = &s->syl[syl_base + y];
            const uint32_t first = (uint32_t)s->nphone;
            sy->phone0 = (uint16_t)first;
            sy->tone = pr.syl[y + lead_in].tone;
            if (y == 0 && ncarry != 0) {
                for (uint32_t i = 0; i < ncarry; i++) {
                    int p = clarus_stretch_add_phone(s);
                    if (p < 0) return p;
                    s->phone[p].ph = carry[i];
                    s->phone[p].syl = (uint16_t)syl_base;
                    if (i + 1 == ncarry && carry_latent) s->phone[p].flags |= CLARUS_PH_LATENT;
                }
            }
            for (uint32_t k = (y == 0 ? 0 : y + lead_in); k <= y + lead_in; k++) {
                const clarus_pron_syl *ws = &pr.syl[k];
                for (uint32_t i = 0; i < ws->nphone; i++) {
                    int p = clarus_stretch_add_phone(s);
                    if (p < 0) return p;
                    s->phone[p].ph = pr.phone[ws->phone0 + i];
                    s->phone[p].syl = (uint16_t)(syl_base + y);
                    if (pr.latent && k == g - 1 && i + 1 == ws->nphone) s->phone[p].flags |= CLARUS_PH_LATENT;
                }
            }
            sy->nphone = (uint16_t)((uint32_t)s->nphone - first);
        }
        if (emit_syl == 0 && ncarry != 0) return fail(us, s->utt, w, "a carried consonant before a word with no syllable");
        ncarry = 0;
        carry_latent = 0;
        if (carry_out) {
            const clarus_pron_syl *ws = &pr.syl[g - 1];
            if (ws->nphone > CLARUS_COUNT(carry_buf)) return fail(us, s->utt, w, "a carried syllable too long");
            for (uint32_t i = 0; i < ws->nphone; i++) carry_buf[i] = pr.phone[ws->phone0 + i];
            ncarry = ws->nphone;
            carry = carry_buf;
            carry_latent = pr.latent;
        }
        w += nrun;
    }
    if (ncarry != 0) return fail(us, s->utt, s->nword, "a carried consonant at the end of the stretch");
    *out = s;
    return 1;
}
