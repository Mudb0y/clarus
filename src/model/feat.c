/* model/feat.c -- feature extraction, anchors and phrase-stress carry. Contract: model/feat.h;
   feature lists are model/feat_list.h.

   Conventions of every extractor below, which model/feat.h states as THE HORIZON:
     - a categorical feature beyond either end of the stretch is CLARUS_FEAT_EDGE; one whose input the
       schedule has not produced is CLARUS_FEAT_NOTYET; a segment, word or piece is "there" by the
       stretch's progress counters and settled flags and never by what the arrays hold;
     - an integer feature that is not settled, or that has nothing to measure, is
       CLARUS_FEAT_NOTYET_INT; a count of nothing is 0;
     - on a pause the word's fields take CLARUS_FEAT_EDGE (and 0 for a count): a pause is in no word,
       but a pause inside a phrase has the phrase's fields. */
#include <string.h>

#include "model/dur.h"
#include "model/feat.h"
#include "model/feat_list.h"
#include "model/pitch.h"

const int32_t clarus_feat_zero[CLARUS_FEAT_MAX] = { 0 };

#define FC(id, name, dom, tier) id,
#define FI(id, name, tier)      id,
enum { CLARUS_FL_REALISE(FC, FI) R_COUNT };
enum { CLARUS_FL_LOCAL(FC, FI)   L_COUNT };
enum { CLARUS_FL_DUR(FC, FI)     D_COUNT };
enum { CLARUS_FL_PAUSE(FC, FI)   Q_COUNT };
enum { CLARUS_FL_PITCH(FC, FI)   Y_COUNT };

/* The shared blocks stand at the same place in the lists that use them: the segment context at
   the head of two lists, and the word block and the voice block each as one run. */
_Static_assert((int)L_V_VOLUME == (int)D_V_VOLUME && (int)L_SND == (int)D_SND && (int)L_PAUSE_MS == (int)D_PAUSE_MS,
               "the segment context heads the local and dur lists");
_Static_assert(R_P_BREAK - R_W_TYPE == L_P_BREAK - L_W_TYPE && R_P_BREAK - R_W_TYPE == Y_P_BREAK - Y_W_TYPE,
               "the word block is one run in every list");
_Static_assert(L_V_VOLUME - L_V_GENDER == 8 && Q_V_VOLUME - Q_V_GENDER == 8 && Y_V_VOLUME - Y_V_GENDER == 8,
               "the voice block is one run in every list");
_Static_assert(Q_P_BREAK - Q_P_TYPE == 4, "the phrase fields of a pause are consecutive");

#define NONE16 ((uint32_t)CLARUS_NONE)

/* ---- small things ------------------------------------------------------------------------------ */

static bool is_speech(const clarus_seg *g)
{
    return g->kind == CLARUS_SEG_PHONE;
}

static uint32_t sound_class(const clarus_langdata *L, uint32_t sound)
{
    return sound < L->inv.nsound ? L->inv.sound[sound].klass : (uint32_t)CLARUS_CL_NONE;
}

static uint32_t sound_feat(const clarus_langdata *L, uint32_t sound)
{
    return sound < L->inv.nsound ? L->inv.sound[sound].feat : 0;
}

static uint32_t phoneme_class(const clarus_langdata *L, uint32_t ph)
{
    return ph < L->inv.nphoneme ? L->inv.phoneme[ph].klass : (uint32_t)CLARUS_CL_NONE;
}

static uint32_t phoneme_feat(const clarus_langdata *L, uint32_t ph)
{
    return ph < L->inv.nphoneme ? L->inv.phoneme[ph].feat : 0;
}

/* The first and last syllable of a phrase, by its words (a word may have none: French). *first is
   -1 when the phrase has no syllable. */
static void phrase_syls(const clarus_stretch *s, uint32_t p, int32_t *first, int32_t *last)
{
    *first = -1;
    *last = -1;
    if (p >= s->nphrase)
        return;
    for (uint32_t k = 0; k < s->phrase[p].nword && s->phrase[p].word0 + k < s->nword; k++) {
        const clarus_word *w = &s->word[s->phrase[p].word0 + k];

        if (w->nsyl == 0)
            continue;
        if (*first < 0)
            *first = (int32_t)w->syl0;
        *last = (int32_t)(w->syl0 + w->nsyl) - 1;
    }
}

/* The first and last phone of a word or phrase, -1 when it has none. */
static void word_phones(const clarus_stretch *s, uint32_t w, int32_t *first, int32_t *last)
{
    uint32_t y0, y1;

    *first = -1;
    *last = -1;
    if (w >= s->nword || s->word[w].nsyl == 0)
        return;
    y0 = s->word[w].syl0;
    y1 = y0 + s->word[w].nsyl - 1;
    if (y1 >= s->nsyl)
        return;
    *first = (int32_t)s->syl[y0].phone0;
    *last = (int32_t)(s->syl[y1].phone0 + s->syl[y1].nphone) - 1;
}

static void phrase_phones(const clarus_stretch *s, uint32_t p, int32_t *first, int32_t *last)
{
    *first = -1;
    *last = -1;
    if (p >= s->nphrase)
        return;
    for (uint32_t k = 0; k < s->phrase[p].nword; k++) {
        int32_t a, b;

        word_phones(s, s->phrase[p].word0 + k, &a, &b);
        if (a < 0)
            continue;
        if (*first < 0)
            *first = a;
        *last = b;
    }
}

static int32_t pos_of(int32_t i, int32_t first, int32_t last)
{
    if (first < 0 || i < first || i > last || first == last)
        return CLARUS_POS_ONLY;
    return i == first ? CLARUS_POS_FIRST : i == last ? CLARUS_POS_LAST : CLARUS_POS_MID;
}

/* ---- the word, phrase and voice blocks ---------------------------------------------------------- */

enum {                      /* the word block, in the order of CLARUS_FL_WORD */
    WB_TYPE = 0, WB_ACCENT, WB_STEP, WB_EMPH, WB_BREAK, WB_FIRST, WB_LAST, WB_NSYL, WB_SYL_IN_W,
    WB_SYL_FROM_END, WB_SYL_LAST, WB_SYL_TO_END, WB_W_TO_END, WB_P_TYPE, WB_P_NUCLEAR, WB_P_PHRASE,
    WB_P_BOUNDARY, WB_P_BREAK, WB_N
};
_Static_assert(WB_N == R_P_BREAK - R_W_TYPE + 1, "the word block, in the order of CLARUS_FL_WORD");

/* Fills a word block. w is the word, y the syllable (the word's syllables are counted from the
   syllable's own word), either may be CLARUS_NONE; ph is the phrase, CLARUS_NONE for none (taken from
   the word when there is one). */
static void fill_word(const clarus_stretch *s, uint32_t w, uint32_t y, uint32_t ph, int32_t *out)
{
    int32_t f, l;

    if (w >= s->nword)
        w = NONE16;
    if (y >= s->nsyl)
        y = NONE16;
    if (ph >= s->nphrase)
        ph = w != NONE16 ? s->word[w].phrase : NONE16;
    if (ph >= s->nphrase)
        ph = NONE16;
    for (int k = WB_TYPE; k <= WB_BREAK; k++)
        out[k] = CLARUS_FEAT_EDGE;
    out[WB_FIRST] = out[WB_LAST] = out[WB_SYL_LAST] = CLARUS_FEAT_EDGE;
    out[WB_NSYL] = out[WB_SYL_IN_W] = out[WB_SYL_FROM_END] = out[WB_SYL_TO_END] = out[WB_W_TO_END] = 0;
    if (w != NONE16) {
        const clarus_word *wd = &s->word[w];

        out[WB_TYPE] = wd->type;
        out[WB_ACCENT] = wd->accent;
        out[WB_STEP] = wd->step;
        out[WB_EMPH] = wd->emph;
        out[WB_BREAK] = wd->brk;
        out[WB_NSYL] = wd->nsyl;
        if (ph != NONE16) {
            out[WB_FIRST] = s->phrase[ph].word0 == w;
            out[WB_LAST] = (uint32_t)(s->phrase[ph].word0 + s->phrase[ph].nword - 1) == w;
            out[WB_W_TO_END] = (int32_t)(s->phrase[ph].word0 + s->phrase[ph].nword) - 1 - (int32_t)w;
        }
    }
    if (y != NONE16) {
        uint32_t wy = s->syl[y].word;

        if (wy < s->nword) {
            out[WB_SYL_IN_W] = (int32_t)y - (int32_t)s->word[wy].syl0;
            out[WB_SYL_FROM_END] = (int32_t)(s->word[wy].syl0 + s->word[wy].nsyl) - 1 - (int32_t)y;
        }
        if (ph != NONE16) {
            phrase_syls(s, ph, &f, &l);
            out[WB_SYL_LAST] = f >= 0 && (int32_t)y == l;
            out[WB_SYL_TO_END] = f >= 0 ? l - (int32_t)y : 0;
        }
    }
    if (ph != NONE16) {
        out[WB_P_TYPE] = s->phrase[ph].type;
        out[WB_P_NUCLEAR] = s->phrase[ph].nuclear;
        out[WB_P_PHRASE] = s->phrase[ph].tone;
        out[WB_P_BOUNDARY] = s->phrase[ph].boundary;
        out[WB_P_BREAK] = s->phrase[ph].brk;
    } else {
        out[WB_P_TYPE] = out[WB_P_NUCLEAR] = out[WB_P_PHRASE] = out[WB_P_BOUNDARY] = out[WB_P_BREAK] = CLARUS_FEAT_EDGE;
    }
}

/* `out` is the first entry of the voice block. */
static void fill_voice(const clarus_stretch *s, uint32_t voice, int32_t *out)
{
    for (int k = 0; k < CLARUS_VW_N; k++)
        out[k] = voice < s->nvoice ? s->voice[voice].work[k] : 0;
}

/* ---- segments: what is there, the syllable group, the nucleus ----------------------------------- */

/* Is segment i of the stretch produced yet? By the word it belongs to (a pause: by the word after
   it, the pauses after the last word and the closing pause with the last word). */
static bool seg_there(const clarus_stretch *s, uint32_t i)
{
    if (i >= s->nseg)
        return false;
    for (uint32_t j = i; j < s->nseg; j++) {
        uint32_t w = s->seg[j].word;

        if (w != NONE16)
            return w < s->words_realised;
    }
    return s->words_realised >= s->nword;
}

enum { NB_THERE = 0, NB_EDGE, NB_NOTYET };

/* Segment i of the stretch: there, beyond an end, or not yet. */
static int nb(const clarus_stretch *s, int64_t i)
{
    if (i < 0)
        return NB_EDGE;
    if (i >= (int64_t)s->nseg)
        return s->words_realised < s->nword ? NB_NOTYET : NB_EDGE;
    return seg_there(s, (uint32_t)i) ? NB_THERE : NB_NOTYET;
}

/* The segments of segment i's syllable, g0..g1; a pause is a group of its own. */
static void seg_group(const clarus_stretch *s, uint32_t i, uint32_t *g0, uint32_t *g1)
{
    const clarus_seg *g = &s->seg[i];

    *g0 = *g1 = i;
    if (g->syl < s->nsyl) {
        uint32_t a = s->syl[g->syl].seg0, n = s->syl[g->syl].nseg;

        if (n > 0 && i >= a && i < a + n && a + n <= s->nseg) {
            *g0 = a;
            *g1 = a + n - 1;
        }
    }
}

static bool seg_is_nucleus(const clarus_langdata *L, const clarus_seg *g)
{
    uint32_t c;

    if (!is_speech(g))
        return false;
    if (g->of < L->inv.nphoneme)
        return (L->inv.phoneme[g->of].flags & CLARUS_PHF_NUCLEUS) != 0;
    c = sound_class(L, g->sound);
    return c == CLARUS_CL_VOWEL || c == CLARUS_CL_DIPHTHONG || c == CLARUS_CL_SYLLABIC;
}

/* The nucleus of the group g0..g1: its first segment and the last of the run of segments of the
   same phoneme that goes on from it (a diphthong written as two sounds). False if it has none.
   Where a syllable holds two vowels as one nucleus (pack/schema.h, THE RULE OF THE NUCLEUS) it is
   the first vowel that is found, and the second, a phoneme of its own, is not part of the run. */
static bool nucleus_run(const clarus_langdata *L, const clarus_stretch *s, uint32_t g0, uint32_t g1,
                        uint32_t *a, uint32_t *b)
{
    for (uint32_t i = g0; i <= g1; i++)
        if (seg_is_nucleus(L, &s->seg[i])) {
            *a = *b = i;
            while (*b < g1 && seg_is_nucleus(L, &s->seg[*b + 1]) && s->seg[*b + 1].of == s->seg[i].of)
                (*b)++;
            return true;
        }
    return false;
}

/* Where the stage's pieces are settled (model/feat.h tier 4 and THE HORIZON). A segment is being
   worked on and its syllable's group ends at g1: the own span of a segment is visible when it is
   flagged settled and is not beyond the group; a lead one segment past the group is visible too
   (the lead of the first segment after the syllable is settled with it), and nothing beyond. */
typedef struct pc {
    const clarus_stretch *s;
    uint32_t g1;
} pc;

static int32_t pc_lead(const pc *p, int64_t i)
{
    if (i < 0 || i > (int64_t)p->g1 + 1 || i >= (int64_t)p->s->nseg)
        return CLARUS_FEAT_NOTYET_INT;
    return (p->s->seg[i].timed & CLARUS_SEG_LEAD_SET) ? p->s->seg[i].lead : CLARUS_FEAT_NOTYET_INT;
}

static int32_t pc_fold(const pc *p, int64_t i)
{
    return pc_lead(p, i) < 0 ? CLARUS_FEAT_NOTYET_INT : p->s->seg[i].fold;
}

static bool pc_span(const pc *p, int64_t i)
{
    return i >= 0 && i <= (int64_t)p->g1 && i < (int64_t)p->s->nseg &&
           (p->s->seg[i].timed & CLARUS_SEG_DUR_SET);
}

static int32_t pc_dur(const pc *p, int64_t i)
{
    return pc_span(p, i) ? p->s->seg[i].dur : CLARUS_FEAT_NOTYET_INT;
}

static int32_t pc_tail(const pc *p, int64_t i)
{
    return pc_span(p, i) ? p->s->seg[i].tail : CLARUS_FEAT_NOTYET_INT;
}

/* The sum of the own spans of segments a..b; NOTYET_INT if one is not settled. */
static int32_t pc_sum(const pc *p, int64_t a, int64_t b)
{
    int32_t sum = 0;

    for (int64_t i = a; i <= b; i++) {
        if (!pc_span(p, i))
            return CLARUS_FEAT_NOTYET_INT;
        sum += p->s->seg[i].dur;
    }
    return sum;
}

/* ---- the context shared by stages D and F -------------------------------------------------------- */

static int32_t ju_segs(const clarus_stretch *s, uint32_t a, uint32_t b)
{
    const clarus_seg *x = &s->seg[a], *y = &s->seg[b];

    if (!is_speech(x) || !is_speech(y))
        return CLARUS_JU_PAUSE;
    if (x->phrase != y->phrase)
        return CLARUS_JU_PHRASE;
    if (x->word != y->word)
        return CLARUS_JU_WORD;
    if (x->syl != y->syl)
        return CLARUS_JU_SYLLABLE;
    return CLARUS_JU_NONE;
}

/* The pause that follows segment i: its kind (0 none) and its nominal length (0 none), or not yet. */
static void pause_after(const clarus_stretch *s, uint32_t i, int32_t *kind, int32_t *ms)
{
    int n = nb(s, (int64_t)i + 1);

    *kind = 0;
    *ms = 0;
    if (n == NB_NOTYET) {
        *kind = CLARUS_FEAT_NOTYET;
        *ms = CLARUS_FEAT_NOTYET_INT;
    } else if (n == NB_THERE && !is_speech(&s->seg[i + 1])) {
        const clarus_seg *q = &s->seg[i + 1];

        if (q->brk < s->nbrk) {
            *kind = s->brk[q->brk].pause;
            *ms = s->brk[q->brk].ms == CLARUS_MS_MODEL ? CLARUS_FEAT_NOTYET_INT : s->brk[q->brk].ms;
        }
    }
}

/* The carry a segment has: its word's; a pause's is that of the next word, or what the stretch
   leaves when no word follows. */
static int32_t seg_carry(const clarus_stretch *s, uint32_t i)
{
    for (uint32_t j = i; j < s->nseg; j++)
        if (s->seg[j].word < s->nword)
            return s->word[s->seg[j].word].carry;
    return s->carry_out;
}

static int32_t sound_at(const clarus_stretch *s, int64_t i)
{
    int n = nb(s, i);

    return n == NB_THERE ? s->seg[i].sound : n == NB_EDGE ? CLARUS_FEAT_EDGE : CLARUS_FEAT_NOTYET;
}

static int32_t class_at(const clarus_langdata *L, const clarus_stretch *s, int64_t i)
{
    int n = nb(s, i);

    return n == NB_THERE ? (int32_t)sound_class(L, s->seg[i].sound) : n == NB_EDGE ? CLARUS_FEAT_EDGE : CLARUS_FEAT_NOTYET;
}

static int32_t same_syl(const clarus_stretch *s, uint32_t i, int64_t j)
{
    int n = nb(s, j);

    if (n == NB_NOTYET)
        return CLARUS_FEAT_NOTYET;
    return n == NB_THERE && s->seg[i].syl != NONE16 && s->seg[i].syl == s->seg[j].syl;
}

static int32_t same_word(const clarus_stretch *s, uint32_t i, int64_t j)
{
    int n = nb(s, j);

    if (n == NB_NOTYET)
        return CLARUS_FEAT_NOTYET;
    return n == NB_THERE && s->seg[i].word != NONE16 && s->seg[i].word == s->seg[j].word;
}

static int32_t ju_at(const clarus_stretch *s, uint32_t i, int64_t j)
{
    int n = nb(s, j);

    return n == NB_NOTYET ? CLARUS_FEAT_NOTYET : n == NB_EDGE ? CLARUS_JU_EDGE : ju_segs(s, i, (uint32_t)j);
}

/* The head of the local and dur lists: tiers 1 to 3 of segment i. */
static void fill_segctx(const clarus_langdata *L, const clarus_stretch *s, uint32_t i, int32_t *out)
{
    const clarus_seg *g = &s->seg[i];
    uint32_t g0, g1, na = 0, nbb = 0;
    bool nuc;
    int32_t kind, ms;
    int64_t ii = (int64_t)i;

    seg_group(s, i, &g0, &g1);
    nuc = g->syl < s->nsyl && nucleus_run(L, s, g0, g1, &na, &nbb) && i >= na && i <= nbb;
    out[L_SND] = g->sound;
    out[L_SND_PREV] = sound_at(s, ii - 1);
    out[L_SND_NEXT] = sound_at(s, ii + 1);
    out[L_CLS] = (int32_t)sound_class(L, g->sound);
    out[L_CLS_PREV] = class_at(L, s, ii - 1);
    out[L_CLS_NEXT] = class_at(L, s, ii + 1);
    out[L_STRESS] = g->stress;
    out[L_OF] = g->of;
    out[L_ONSET] = g->onset;
    out[L_JU_BEFORE] = ju_at(s, i, ii - 1);
    out[L_JU_AFTER] = ju_at(s, i, ii + 1);
    out[L_SND_PREV2] = sound_at(s, ii - 2);
    out[L_SND_NEXT2] = sound_at(s, ii + 2);
    out[L_SND_NEXT3] = sound_at(s, ii + 3);
    out[L_PLACE] = CLARUS_FT_PLACE(sound_feat(L, g->sound));
    out[L_VOICED] = (sound_feat(L, g->sound) & CLARUS_FT_VOICED) != 0;
    out[L_POS_SYL] = g->syl_pos;
    out[L_POS_WORD] = g->word_pos;
    out[L_POS_PHRASE] = g->phrase_pos;
    out[L_SAME_SYL_PREV] = same_syl(s, i, ii - 1);
    out[L_SAME_SYL_NEXT] = same_syl(s, i, ii + 1);
    out[L_SAME_WORD_PREV] = same_word(s, i, ii - 1);
    out[L_SAME_WORD_NEXT] = same_word(s, i, ii + 1);
    out[L_SYL_NSEG] = g->syl < s->nsyl ? (int32_t)s->syl[g->syl].nseg : 0;
    out[L_SEG_IN_SYL] = g->syl < s->nsyl ? (int32_t)(i - g0) : 0;
    out[L_NUCLEUS] = nuc;
    out[L_PAUSE] = !is_speech(g);
    out[L_CLOSING] = g->kind == CLARUS_SEG_CLOSING_PAUSE;
    fill_word(s, g->word, g->syl, g->phrase, out + L_W_TYPE);
    out[L_CARRY] = seg_carry(s, i);
    pause_after(s, i, &kind, &ms);
    out[L_PAUSE_AFTER] = kind;
    out[L_PAUSE_MS] = ms;
    fill_voice(s, g->voice, out + L_V_GENDER);
}

/* Does a pause that follows segment i close the stretch? The run of pauses after it is walked to
   its end; not yet where a member of the run is not there. A segment followed by speech, or by
   the end of the stretch with no closing pause, has 0. */
static int32_t closing_after(const clarus_stretch *s, uint32_t i)
{
    for (int64_t j = (int64_t)i + 1;; j++) {
        int n = nb(s, j);

        if (n == NB_NOTYET)
            return CLARUS_FEAT_NOTYET;
        if (n == NB_EDGE || is_speech(&s->seg[j]))
            return 0;
        if (s->seg[j].kind == CLARUS_SEG_CLOSING_PAUSE)
            return 1;
    }
}

/* Stage F's extra local features (model/feat_list.h): adjacent syllable stress from the
   stretch, and active voice formant count (5 at 11,025 Hz, 4 at 8,000 Hz, reduced by 1 when
   head size is small: male <= 30, female <= 40; rate_hz == 0 defaults to 11,025 Hz). */
static void fill_local_more(const clarus_stretch *s, uint32_t i, int32_t *out)
{
    const clarus_seg *g = &s->seg[i];
    int64_t ii = (int64_t)i;
    uint32_t y = g->syl;
    int n = nb(s, ii + 1);

    out[L_STRESS_PREV] = y < s->nsyl && y > 0 ? s->syl[y - 1].stress : CLARUS_FEAT_EDGE;
    out[L_STRESS_NEXT] = y + 1 < s->nsyl ? s->syl[y + 1].stress : CLARUS_FEAT_EDGE;
    out[L_ONSET_NEXT] = n == NB_THERE ? s->seg[i + 1].onset : n == NB_EDGE ? CLARUS_FEAT_EDGE : CLARUS_FEAT_NOTYET;
    out[L_SAME_SYL_NEXT2] = same_syl(s, i, ii + 2);
    out[L_SAME_WORD_NEXT2] = same_word(s, i, ii + 2);
    out[L_CLOSING_NEXT] = closing_after(s, i);
    if (g->voice < s->nvoice) {
        const clarus_voice_state *v = &s->voice[g->voice];
        bool r8 = v->rate_hz == 8000;
        bool small = v->work[CLARUS_VW_GENDER] ? v->work[CLARUS_VW_HEAD] <= 40 : v->work[CLARUS_VW_HEAD] <= 30;

        out[L_V_NF] = (r8 ? 4 : 5) - (small ? 1 : 0);
        out[L_V_RATE8K] = r8;
        /* Voice class: 0 male, 1 female, 2 small female (head < 30), 3 female whisper */
        out[L_V_CLASS] = v->work[CLARUS_VW_GENDER] == 0 ? 0 : v->work[CLARUS_VW_HEAD] < 30 ? 2
                       : v->work[CLARUS_VW_BREATH] == 100 ? 3 : 1;
    } else {
        out[L_V_NF] = 0;
        out[L_V_RATE8K] = 0;
        out[L_V_CLASS] = 0;
    }
}

void clarus_feat_local(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg, int32_t *out)
{
    uint32_t g0, g1;
    pc p;

    if (seg >= s->nseg)
        return;
    fill_segctx(L, s, seg, out);
    fill_local_more(s, seg, out);
    seg_group(s, seg, &g0, &g1);
    p.s = s;
    p.g1 = g1;
    out[L_LEAD] = pc_lead(&p, seg);
    out[L_FOLD] = pc_fold(&p, seg);
    out[L_DUR] = pc_dur(&p, seg);
    out[L_TAIL] = pc_tail(&p, seg);
    out[L_PREV_DUR] = pc_dur(&p, (int64_t)seg - 1);
    out[L_NEXT_LEAD] = pc_lead(&p, (int64_t)seg + 1);
    out[L_NEXT_DUR] = pc_dur(&p, (int64_t)seg + 1);
    /* Segment interior: span minus lead, when both are settled. */
    out[L_INTERIOR] = out[L_DUR] >= 0 && out[L_LEAD] >= 0 ? out[L_DUR] - out[L_LEAD]
                                                          : CLARUS_FEAT_NOTYET_INT;
}

/* The stress of the syllable `by` places from segment seg's own in the stretch, or
   CLARUS_FEAT_EDGE where there is none (beyond either end; seg a pause). */
static int32_t syl_stress(const clarus_stretch *s, uint32_t seg, int by)
{
    int64_t y = s->seg[seg].syl;

    if (y >= (int64_t)s->nsyl)
        return CLARUS_FEAT_EDGE;
    y += by;
    return y >= 0 && y < (int64_t)s->nsyl ? (int32_t)s->syl[y].stress : CLARUS_FEAT_EDGE;
}

static int32_t syl_tone(const clarus_stretch *s, uint32_t seg, int by)
{
    int64_t y = s->seg[seg].syl;

    if (y >= (int64_t)s->nsyl)
        return CLARUS_FEAT_EDGE;
    y += by;
    return y >= 0 && y < (int64_t)s->nsyl ? (int32_t)s->syl[y].tone : CLARUS_FEAT_EDGE;
}

void clarus_feat_dur(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                  const struct clarus_dur_state *st, int32_t *out)
{
    uint32_t g0, g1;
    pc p;

    (void)st;
    if (seg >= s->nseg)
        return;
    fill_segctx(L, s, seg, out);
    seg_group(s, seg, &g0, &g1);
    p.s = s;
    p.g1 = g1;
    /* Accent of the preceding word in the stretch (CLARUS_FEAT_EDGE at stretch start or after a
       pause). The preceding word is already realised when this segment is timed. */
    out[D_W_ACCENT_PREV] = CLARUS_FEAT_EDGE;
    if (seg > 0 && is_speech(&s->seg[seg - 1]) && s->seg[seg - 1].word < s->nword)
        out[D_W_ACCENT_PREV] = s->word[s->seg[seg - 1].word].accent;
    /* Stress of the syllables one and two before and after this segment's own syllable (pauses
       yield CLARUS_FEAT_EDGE). Syllables across the stretch are settled prior to stage C. */
    out[D_STRESS_PREV] = syl_stress(s, seg, -1);
    out[D_STRESS_NEXT] = syl_stress(s, seg, 1);
    out[D_STRESS_PREV2] = syl_stress(s, seg, -2);
    out[D_STRESS_NEXT2] = syl_stress(s, seg, 2);
    out[D_LEAD] = pc_lead(&p, seg);
    out[D_FOLD] = pc_fold(&p, seg);
    out[D_PREV_LEAD] = pc_lead(&p, (int64_t)seg - 1);
    out[D_PREV_DUR] = pc_dur(&p, (int64_t)seg - 1);
    out[D_NEXT_LEAD] = pc_lead(&p, (int64_t)seg + 1);
    out[D_NEXT_DUR] = pc_dur(&p, (int64_t)seg + 1);
    out[D_SYL_PRE] = seg == g0 ? 0 : pc_sum(&p, g0, (int64_t)seg - 1);
    out[D_SYL_POST] = seg == g1 ? 0 : pc_sum(&p, (int64_t)seg + 1, g1);
    out[D_TONE] = syl_tone(s, seg, 0);
    out[D_TONE_PREV] = syl_tone(s, seg, -1);
    out[D_TONE_NEXT] = syl_tone(s, seg, 1);
}

/* ---- stage D's pauses -------------------------------------------------------------------------- */

void clarus_feat_pause(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                    const struct clarus_dur_state *st, int32_t *out)
{
    const clarus_seg *g;
    const clarus_break *b = NULL;
    int64_t prev;
    uint32_t ph = NONE16, run = 0;
    int32_t f, l, blk[WB_N];
    int n;

    (void)st;
    if (seg >= s->nseg)
        return;
    g = &s->seg[seg];
    if (g->brk < s->nbrk)
        b = &s->brk[g->brk];
    for (prev = (int64_t)seg - 1; prev >= 0 && !is_speech(&s->seg[prev]); prev--)
        run++;                                      /* prev: the sound segment before the pause, or -1 */
    out[Q_KIND] = b != NULL ? b->pause : 0;
    out[Q_IN_PHRASE] = b != NULL ? b->in_phrase : 0;
    out[Q_PREV_SND] = seg > 0 ? s->seg[seg - 1].sound : CLARUS_FEAT_EDGE;
    out[Q_PREV_CLS] = seg > 0 ? (int32_t)sound_class(L, s->seg[seg - 1].sound) : CLARUS_FEAT_EDGE;
    out[Q_NEXT_SND] = sound_at(s, (int64_t)seg + 1);
    out[Q_MARK] = b != NULL ? b->text[0] : 0;
    out[Q_MARK_LEN] = b != NULL ? (int32_t)strnlen((const char *)b->text, CLARUS_PAUSE_TEXT_N) : 0;
    out[Q_FOLLOWS_PAUSE] = seg > 0 && !is_speech(&s->seg[seg - 1]);
    n = nb(s, (int64_t)seg + 1);
    out[Q_PRECEDES_PAUSE] = n == NB_NOTYET ? CLARUS_FEAT_NOTYET : (n == NB_THERE && !is_speech(&s->seg[seg + 1]));
    out[Q_RUN_INDEX] = (int32_t)run;
    out[Q_CLOSING] = g->kind == CLARUS_SEG_CLOSING_PAUSE;
    out[Q_AT_START] = prev < 0;
    out[Q_PREV_STRESS] = prev >= 0 ? s->seg[prev].stress : CLARUS_FEAT_EDGE;
    out[Q_MARK2] = b != NULL && b->text[0] != 0 ? b->text[1] : 0;
    out[Q_MS_IN] = b == NULL || b->ms == CLARUS_MS_MODEL ? CLARUS_FEAT_NOTYET_INT : b->ms;
    /* the phrase it closes (or lies in): an in-phrase pause names its phrase, any other pause
       closes the phrase of the sound before it */
    if (b != NULL && b->in_phrase && b->phrase < s->nphrase)
        ph = b->phrase;
    else if (prev >= 0 && s->seg[prev].phrase < s->nphrase)
        ph = s->seg[prev].phrase;
    fill_word(s, NONE16, NONE16, ph, blk);
    out[Q_P_TYPE] = blk[WB_P_TYPE];
    out[Q_P_NUCLEAR] = blk[WB_P_NUCLEAR];
    out[Q_P_PHRASE] = blk[WB_P_PHRASE];
    out[Q_P_BOUNDARY] = blk[WB_P_BOUNDARY];
    out[Q_P_BREAK] = blk[WB_P_BREAK];
    if (ph != NONE16) {
        phrase_syls(s, ph, &f, &l);
        out[Q_P_NWORD] = s->phrase[ph].nword;
        out[Q_P_NSYL] = f >= 0 ? l - f + 1 : 0;
        out[Q_P_INDEX] = (int32_t)ph;
        out[Q_P_LAST] = ph + 1 == s->nphrase;
    } else {
        out[Q_P_NWORD] = out[Q_P_NSYL] = out[Q_P_INDEX] = 0;
        out[Q_P_LAST] = CLARUS_FEAT_EDGE;
    }
    out[Q_W_ACCENT] = prev >= 0 && s->seg[prev].word < s->nword ? s->word[s->seg[prev].word].accent : CLARUS_FEAT_EDGE;
    out[Q_CARRY] = seg_carry(s, seg);
    fill_voice(s, g->voice, out + Q_V_GENDER);
    out[Q_LEAD] = (g->timed & CLARUS_SEG_LEAD_SET) ? g->lead : CLARUS_FEAT_NOTYET_INT;
    out[Q_PREV_DUR] = seg > 0 && (s->seg[seg - 1].timed & CLARUS_SEG_DUR_SET) ? s->seg[seg - 1].dur : CLARUS_FEAT_NOTYET_INT;
}

/* ---- stage C: phones ---------------------------------------------------------------------------- */

static bool pause_due_before(const clarus_stretch *s, uint32_t w)
{
    if (w >= s->nword)
        return false;
    for (uint32_t k = 0; k < s->word[w].nbrk_before && s->word[w].brk_before + k < s->nbrk; k++)
        if (!s->brk[s->word[w].brk_before + k].voided)
            return true;
    return false;
}

static int32_t ju_phones(const clarus_stretch *s, int64_t a, int64_t b)
{
    uint32_t wa, wb;

    if (a < 0 || b < 0 || a >= (int64_t)s->nphone || b >= (int64_t)s->nphone)
        return CLARUS_JU_EDGE;
    if (s->phone[a].syl == s->phone[b].syl)
        return CLARUS_JU_NONE;
    wa = s->syl[s->phone[a].syl].word;
    wb = s->syl[s->phone[b].syl].word;
    if (wa == wb)
        return CLARUS_JU_SYLLABLE;
    if (pause_due_before(s, wb))
        return CLARUS_JU_PAUSE;
    if (wa < s->nword && wb < s->nword && s->word[wa].phrase != s->word[wb].phrase)
        return CLARUS_JU_PHRASE;
    return CLARUS_JU_WORD;
}

static int32_t phone_at(const clarus_stretch *s, int64_t i)
{
    return i >= 0 && i < (int64_t)s->nphone ? s->phone[i].ph : CLARUS_FEAT_EDGE;
}

static int32_t phone_class_at(const clarus_langdata *L, const clarus_stretch *s, int64_t i)
{
    return i >= 0 && i < (int64_t)s->nphone ? (int32_t)phoneme_class(L, s->phone[i].ph) : CLARUS_FEAT_EDGE;
}

static int32_t same_syl_ph(const clarus_stretch *s, uint32_t i, int64_t j)
{
    return j >= 0 && j < (int64_t)s->nphone && s->phone[j].syl == s->phone[i].syl;
}

static int32_t same_word_ph(const clarus_stretch *s, uint32_t i, int64_t j)
{
    return j >= 0 && j < (int64_t)s->nphone && s->syl[s->phone[j].syl].word == s->syl[s->phone[i].syl].word;
}

/* Is phone `phone` the nucleus of its syllable? The syllable's first vowel is, and the second half
   of a two-vowel nucleus is not (pack/schema.h, THE RULE OF THE NUCLEUS), so the role of each phone
   is read from the syllable's first phone on. */
static bool phone_is_nucleus(const clarus_langdata *L, const clarus_stretch *s, uint32_t phone)
{
    int role = CLARUS_NUC_NONE;

    for (uint32_t k = s->syl[s->phone[phone].syl].phone0; k <= phone; k++)
        role = clarus_nucleus_role(&L->inv, s->phone[k].ph, role);
    return role == CLARUS_NUC_HEAD;
}

void clarus_feat_realise(const clarus_langdata *L, const clarus_stretch *s, uint32_t phone, int32_t *out)
{
    int64_t i = phone;
    uint32_t y, w, ph;
    int32_t f, l;
    const clarus_syl *sy;

    if (phone >= s->nphone || s->phone[phone].syl >= s->nsyl)
        return;
    y = s->phone[phone].syl;
    sy = &s->syl[y];
    w = sy->word < s->nword ? sy->word : NONE16;
    ph = w != NONE16 ? s->word[w].phrase : NONE16;
    out[R_PH] = s->phone[phone].ph;
    out[R_PH_PREV] = phone_at(s, i - 1);
    out[R_PH_NEXT] = phone_at(s, i + 1);
    out[R_CLS] = (int32_t)phoneme_class(L, s->phone[phone].ph);
    out[R_CLS_PREV] = phone_class_at(L, s, i - 1);
    out[R_CLS_NEXT] = phone_class_at(L, s, i + 1);
    out[R_STRESS] = sy->stress;
    out[R_JU_BEFORE] = ju_phones(s, i - 1, i);
    out[R_JU_AFTER] = ju_phones(s, i, i + 1);
    out[R_PH_PREV2] = phone_at(s, i - 2);
    out[R_PH_NEXT2] = phone_at(s, i + 2);
    out[R_PH_NEXT3] = phone_at(s, i + 3);
    out[R_PLACE] = CLARUS_FT_PLACE(phoneme_feat(L, s->phone[phone].ph));
    out[R_VOICED] = (phoneme_feat(L, s->phone[phone].ph) & CLARUS_FT_VOICED) != 0;
    out[R_POS_SYL] = pos_of((int32_t)phone, (int32_t)sy->phone0, (int32_t)(sy->phone0 + sy->nphone) - 1);
    word_phones(s, w, &f, &l);
    out[R_POS_WORD] = pos_of((int32_t)phone, f, l);
    phrase_phones(s, ph, &f, &l);
    out[R_POS_PHRASE] = pos_of((int32_t)phone, f, l);
    out[R_SAME_SYL_PREV] = same_syl_ph(s, phone, i - 1);
    out[R_SAME_SYL_NEXT] = same_syl_ph(s, phone, i + 1);
    out[R_SAME_WORD_PREV] = same_word_ph(s, phone, i - 1);
    out[R_SAME_WORD_NEXT] = same_word_ph(s, phone, i + 1);
    out[R_SYL_NPH] = sy->nphone;
    out[R_PH_IN_SYL] = (int32_t)phone - (int32_t)sy->phone0;
    out[R_NUCLEUS] = phone_is_nucleus(L, s, phone);
    out[R_STRESS_PREV] = y > 0 ? s->syl[y - 1].stress : CLARUS_FEAT_EDGE;
    out[R_STRESS_NEXT] = y + 1 < s->nsyl ? s->syl[y + 1].stress : CLARUS_FEAT_EDGE;
    fill_word(s, w, y, ph, out + R_W_TYPE);
}

/* ---- stage E: syllables ------------------------------------------------------------------------- */

static int32_t accent_of(const clarus_stretch *s, int64_t w)
{
    return w >= 0 && w < (int64_t)s->nword ? s->word[w].accent : CLARUS_FEAT_EDGE;
}

void clarus_feat_pitch(const clarus_langdata *L, const clarus_stretch *s, uint32_t syl,
                    const struct clarus_pitch_state *st, int32_t *out)
{
    const clarus_syl *sy;
    uint32_t w, ph, na = 0, nbb = 0, g0, g1;
    int32_t f, l, kind = 0, ms = 0;

    if (syl >= s->nsyl)
        return;
    sy = &s->syl[syl];
    w = sy->word < s->nword ? sy->word : NONE16;
    ph = w != NONE16 ? s->word[w].phrase : NONE16;
    out[Y_STRESS] = sy->stress;
    out[Y_TONE] = sy->tone;
    out[Y_NSEG] = sy->nseg;
    out[Y_POS_WORD] = w != NONE16 ? pos_of((int32_t)syl, (int32_t)s->word[w].syl0,
                                           (int32_t)(s->word[w].syl0 + s->word[w].nsyl) - 1) : CLARUS_POS_ONLY;
    out[Y_STRESS_PREV] = syl > 0 ? s->syl[syl - 1].stress : CLARUS_FEAT_EDGE;
    out[Y_STRESS_NEXT] = syl + 1 < s->nsyl ? s->syl[syl + 1].stress : CLARUS_FEAT_EDGE;
    fill_word(s, w, syl, ph, out + Y_W_TYPE);
    out[Y_W_ACCENT2] = w != NONE16 ? s->word[w].accent2 : CLARUS_FEAT_EDGE;
    /* a word whose class nobody knows reads as a content word: the commonest class, and the one the
       replay gives a plan word it cannot line up (tools/pitch/replay.py) */
    out[Y_W_CLASS] = w != NONE16 && s->word[w].wclass != CLARUS_WC_NONE ? s->word[w].wclass : CLARUS_WC_CONTENT;
    out[Y_TONE_PREV] = syl > 0 ? s->syl[syl - 1].tone : CLARUS_FEAT_EDGE;
    out[Y_TONE_NEXT] = syl + 1 < s->nsyl ? s->syl[syl + 1].tone : CLARUS_FEAT_EDGE;
    out[Y_ACCENT_PREV] = w != NONE16 ? accent_of(s, (int64_t)w - 1) : CLARUS_FEAT_EDGE;
    out[Y_ACCENT_NEXT] = w != NONE16 ? accent_of(s, (int64_t)w + 1) : CLARUS_FEAT_EDGE;
    phrase_syls(s, ph, &f, &l);
    /* ahead in the phrase: the levels of the next three syllables where they are primary-stressed,
       and how far the next stressed syllable is (0 none) */
    for (int k = 0; k < 3; k++) {
        int64_t y = (int64_t)syl + 1 + k;

        out[Y_ACC_SYL1 + k] = CLARUS_FEAT_EDGE;
        if (f >= 0 && y <= l && s->syl[y].stress == 1 && s->syl[y].word < s->nword)
            out[Y_ACC_SYL1 + k] = s->word[s->syl[y].word].accent;
    }
    out[Y_SYL_TO_STRESS] = 0;
    for (int32_t y = (int32_t)syl + 1; f >= 0 && y <= l; y++)
        if (s->syl[y].stress != 0) {
            out[Y_SYL_TO_STRESS] = y - (int32_t)syl;
            break;
        }
    /* how far the next accented syllable is (0 none in the phrase), and how many accented
       syllables follow in the phrase: an accented syllable is the primary-stressed syllable of a
       word whose level is at least the language's accent-min (pack/schema.h). A language that has
       not said which levels count has both features not yet. */
    {
        int32_t accent_min = 0;
        bool have = clarus_langdata_code(L, "w_accent", CLARUS_CODE_ACCENT_MIN, &accent_min) == CLARUS_E_OK;

        out[Y_SYL_TO_ACCENT] = have ? 0 : CLARUS_FEAT_NOTYET_INT;
        out[Y_ACC_TO_COME] = have ? 0 : CLARUS_FEAT_NOTYET_INT;
        for (int32_t y = (int32_t)syl + 1; have && f >= 0 && y <= l; y++)
            if (s->syl[y].stress == 1 && s->syl[y].word < s->nword && s->word[s->syl[y].word].accent >= accent_min) {
                if (out[Y_SYL_TO_ACCENT] == 0)
                    out[Y_SYL_TO_ACCENT] = y - (int32_t)syl;
                out[Y_ACC_TO_COME]++;   /* how many accented syllables are still to come */
            }
    }
    out[Y_SYL_IN_P] = f >= 0 ? (int32_t)syl - f : 0;
    out[Y_W_IN_P] = ph != NONE16 && w != NONE16 ? (int32_t)w - (int32_t)s->phrase[ph].word0 : 0;
    out[Y_P_NSYL] = f >= 0 ? l - f + 1 : 0;
    out[Y_P_NWORD] = ph != NONE16 ? s->phrase[ph].nword : 0;
    out[Y_P_INDEX] = ph != NONE16 ? (int32_t)ph : 0;
    out[Y_P_LAST] = ph != NONE16 ? ph + 1 == s->nphrase : CLARUS_FEAT_EDGE;
    fill_voice(s, w != NONE16 ? s->word[w].voice : 0, out + Y_V_GENDER);

    /* the syllable's segments and what follows its last one */
    out[Y_NUC_SND] = out[Y_NUC_CLS] = CLARUS_FEAT_NOTYET;
    out[Y_ONSET_CLS] = out[Y_PREV_CLS] = out[Y_CODA_CLS] = out[Y_NEXT_CLS] = CLARUS_FEAT_NOTYET;
    out[Y_ONSET_N] = CLARUS_FEAT_NOTYET_INT;
    out[Y_PAUSE_AFTER] = CLARUS_FEAT_NOTYET;
    out[Y_PAUSE_MS] = CLARUS_FEAT_NOTYET_INT;
    out[Y_SYL_DUR] = out[Y_NUC_DUR] = out[Y_PRE_DUR] = CLARUS_FEAT_NOTYET_INT;
    if (sy->nseg > 0 && sy->seg0 + sy->nseg <= s->nseg) {
        pc p;

        g0 = sy->seg0;
        g1 = sy->seg0 + sy->nseg - 1;
        p.s = s;
        p.g1 = g1;
        pause_after(s, g1, &kind, &ms);
        out[Y_PAUSE_AFTER] = kind;
        out[Y_PAUSE_MS] = ms;
        /* the segment before the syllable and the one after it (a pause or the edge as such) */
        out[Y_PREV_CLS] = class_at(L, s, (int64_t)g0 - 1);
        out[Y_NEXT_CLS] = class_at(L, s, (int64_t)g1 + 1);
        if (nucleus_run(L, s, g0, g1, &na, &nbb)) {
            out[Y_NUC_SND] = s->seg[na].sound;
            out[Y_NUC_CLS] = (int32_t)sound_class(L, s->seg[na].sound);
            out[Y_NUC_DUR] = pc_sum(&p, na, nbb);
            out[Y_PRE_DUR] = na == g0 ? 0 : pc_sum(&p, g0, (int64_t)na - 1);
            /* the last segment before the nucleus and the first after it, in the syllable; none
               (the edge's value) where the syllable begins or ends with its nucleus */
            out[Y_ONSET_N] = (int32_t)(na - g0);
            out[Y_ONSET_CLS] = na > g0 ? (int32_t)sound_class(L, s->seg[na - 1].sound) : CLARUS_FEAT_EDGE;
            out[Y_CODA_CLS] = nbb < g1 ? (int32_t)sound_class(L, s->seg[nbb + 1].sound) : CLARUS_FEAT_EDGE;
        } else {
            out[Y_NUC_SND] = out[Y_NUC_CLS] = CLARUS_FEAT_EDGE;
            out[Y_ONSET_N] = (int32_t)sy->nseg;
            out[Y_ONSET_CLS] = out[Y_CODA_CLS] = CLARUS_FEAT_EDGE;
        }
        out[Y_SYL_DUR] = pc_sum(&p, g0, g1);
    }
    /* the stage's own state */
    out[Y_LAST_DT] = out[Y_LAST_V] = out[Y_LAST_CLASS] = CLARUS_FEAT_NOTYET_INT;
    out[Y_ACCENTS] = 0;
    out[Y_SAME_PHRASE] = CLARUS_FEAT_NOTYET;
    out[Y_LAST_H] = out[Y_LAST_HIGH] = CLARUS_FEAT_NOTYET_INT;
    out[Y_H_NEXT] = CLARUS_FEAT_NOTYET_INT;    /* stage E writes it, target by target (model/pitch.c) */
    /* stage E writes these too: the kind the law gives the target (pitch.h CLARUS_LAW_FEAT) and how
       many targets the item writes, once its count is decided (PITCH-3, round 2) */
    out[Y_LAW_KIND] = out[Y_ITEM_COUNT] = CLARUS_FEAT_NOTYET_INT;
    if (st != NULL) {
        out[Y_SAME_PHRASE] = st->last_t >= 0 && ph != NONE16 && st->phrase == ph;
        out[Y_ACCENTS] = ph != NONE16 && st->phrase == ph ? st->accents_in_phrase : 0;
        /* the heights of the phrase's last target and last high, none where the phrase has not
           had one or its height is not known; a height below 0 is given as 0 */
        if (st->last_t >= 0 && ph != NONE16 && st->last_h != CLARUS_PITCH_H_NONE && st->last_h_phrase == ph)
            out[Y_LAST_H] = st->last_h > 0 ? st->last_h : 0;
        if (st->last_t >= 0 && ph != NONE16 && st->last_high != CLARUS_PITCH_H_NONE && st->last_high_phrase == ph)
            out[Y_LAST_HIGH] = st->last_high > 0 ? st->last_high : 0;
        if (st->last_t >= 0) {
            out[Y_LAST_V] = st->last_v;
            out[Y_LAST_CLASS] = st->last_class;
            if (sy->nseg > 0 && sy->seg0 < s->nseg && (s->seg[sy->seg0].timed & CLARUS_SEG_DUR_SET))
                out[Y_LAST_DT] = s->seg[sy->seg0].start > st->last_t ? s->seg[sy->seg0].start - st->last_t : 0;
        }
    }
}

/* ---- anchors ------------------------------------------------------------------------------------ */

static bool a_dset(const clarus_stretch *s, int64_t i)
{
    return i >= 0 && i < (int64_t)s->nseg && (s->seg[i].timed & CLARUS_SEG_DUR_SET);
}

static bool a_lfin(const clarus_stretch *s, int64_t i)
{
    return i >= 0 && i < (int64_t)s->nseg &&
           (s->seg[i].timed & (CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL)) == (CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL);
}

typedef struct anc {
    const clarus_stretch *s;
    uint32_t g0, g1;
} anc;

/* A segment's start: its own member when its span is settled; for the segment after the group,
   the end of the group's last (its own start is not written until its syllable is timed). */
static int32_t a_start(const anc *a, int64_t i)
{
    const clarus_stretch *s = a->s;

    if (i < 0 || i >= (int64_t)s->nseg || i > (int64_t)a->g1 + 1)
        return CLARUS_ANCHOR_UNSET;
    if (i == (int64_t)a->g1 + 1)
        return a_dset(s, a->g1) ? s->seg[a->g1].start + s->seg[a->g1].dur : CLARUS_ANCHOR_UNSET;
    return a_dset(s, i) ? s->seg[i].start : CLARUS_ANCHOR_UNSET;
}

/* The end of a segment's transition piece (which 0), or where the piece is divided (which 1): the
   lead has to be final, and a segment beyond the group's first successor is not settled. */
static int32_t a_trans(const anc *a, int64_t i, int which)
{
    int32_t st = a_start(a, i);

    if (st == CLARUS_ANCHOR_UNSET || !a_lfin(a->s, i))
        return CLARUS_ANCHOR_UNSET;
    if (which == 1)
        return a->s->seg[i].fold > 0 ? st + a->s->seg[i].fold : st;
    return st + a->s->seg[i].lead;
}

/* The end of segment i (which 0), or the start of its release (1): only inside the group. */
static int32_t a_end(const anc *a, int64_t i, int which)
{
    const clarus_seg *g;

    if (i < 0 || i > (int64_t)a->g1 || !a_dset(a->s, i))
        return CLARUS_ANCHOR_UNSET;
    g = &a->s->seg[i];
    return which == 0 ? g->start + g->dur : g->start + g->dur - g->tail;
}

void clarus_feat_anchors(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                      int32_t an[CLARUS_AN_N])
{
    anc a;
    int64_t c = seg;
    uint32_t na, nbb, k;

    for (int i = 0; i < CLARUS_AN_N; i++)
        an[i] = CLARUS_ANCHOR_UNSET;
    if (seg >= s->nseg)
        return;
    a.s = s;
    seg_group(s, seg, &a.g0, &a.g1);
    an[CLARUS_AN_S] = a_start(&a, c);
    an[CLARUS_AN_A] = a_trans(&a, c, 0);
    an[CLARUS_AN_F] = a_trans(&a, c, 1);
    an[CLARUS_AN_R] = a_end(&a, c, 1);
    an[CLARUS_AN_B] = a_end(&a, c, 0);
    if (an[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_B] != CLARUS_ANCHOR_UNSET)
        an[CLARUS_AN_M] = an[CLARUS_AN_S] + (an[CLARUS_AN_B] - an[CLARUS_AN_S]) / 2;
    an[CLARUS_AN_PA] = a_trans(&a, c - 1, 0);
    an[CLARUS_AN_NA] = a_trans(&a, c + 1, 0);
    an[CLARUS_AN_NF] = a_trans(&a, c + 1, 1);
    an[CLARUS_AN_NB] = a_end(&a, c + 1, 0);
    an[CLARUS_AN_N2A] = a_trans(&a, c + 2, 0);
    an[CLARUS_AN_N2B] = a_end(&a, c + 2, 0);
    an[CLARUS_AN_N3A] = a_trans(&a, c + 3, 0);
    an[CLARUS_AN_YNA] = a_trans(&a, (int64_t)a.g1 + 1, 0);
    an[CLARUS_AN_YS] = a_start(&a, a.g0);
    an[CLARUS_AN_YB] = a_end(&a, a.g1, 0);
    if (nucleus_run(L, s, a.g0, a.g1, &na, &nbb)) {
        an[CLARUS_AN_NUS] = a_start(&a, na);
        an[CLARUS_AN_NUA] = a_trans(&a, na, 0);
        an[CLARUS_AN_NUB] = a_end(&a, nbb, 0);
    }
    /* the word and the phrase: the start is behind us; the end of the word is known only when the
       word ends inside this syllable's group */
    if (s->seg[seg].word < s->nword) {
        uint32_t w = s->seg[seg].word, j = seg;

        while (j > 0 && s->seg[j - 1].word == w)
            j--;
        an[CLARUS_AN_WS] = a_start(&a, j);
        k = seg;
        while (k + 1 < s->nseg && s->seg[k + 1].word == w)
            k++;
        if (k <= a.g1)
            an[CLARUS_AN_WB] = a_end(&a, k, 0);
    }
    if (s->seg[seg].phrase < s->nphrase) {
        uint32_t p = s->seg[seg].phrase, j = seg;

        while (j > 0 && s->seg[j - 1].phrase == p)
            j--;
        an[CLARUS_AN_HS] = a_start(&a, j);
    }
}

/* ---- the carry ---------------------------------------------------------------------------------- */

/* Position of syllable y relative to the nuclear syllable of its phrase: the nuclear word is
   the last word at or above nuclear_min with a primary-stressed syllable (its first one). */
static int carry_of(const clarus_stretch *s, int32_t nuclear_min, uint32_t y)
{
    uint32_t w, ph;
    int32_t nuc = -1;

    if (y >= s->nsyl || s->syl[y].word >= s->nword)
        return CLARUS_CARRY_BEFORE;
    w = s->syl[y].word;
    ph = s->word[w].phrase;
    if (ph >= s->nphrase)
        return CLARUS_CARRY_BEFORE;
    for (uint32_t k = s->phrase[ph].nword; k > 0 && nuc < 0; k--) {
        uint32_t wi = s->phrase[ph].word0 + k - 1;

        if (wi >= s->nword || s->word[wi].accent < nuclear_min)
            continue;
        for (uint32_t j = 0; j < s->word[wi].nsyl && s->word[wi].syl0 + j < s->nsyl; j++)
            if (s->syl[s->word[wi].syl0 + j].stress == 1) {
                nuc = (int32_t)(s->word[wi].syl0 + j);
                break;
            }
    }
    if (nuc < 0 || (int32_t)y < nuc)
        return CLARUS_CARRY_BEFORE;
    if ((int32_t)y == nuc)
        return CLARUS_CARRY_ON;
    return (int32_t)y == nuc + 1 ? CLARUS_CARRY_AFTER1 : CLARUS_CARRY_AFTER2;
}

int clarus_feat_carry(const clarus_langdata *L, clarus_stretch *s, int in)
{
    int32_t nuclear_min = 0;
    int pos = in;

    if (clarus_langdata_code(L, "w_accent", CLARUS_CODE_NUCLEAR_MIN, &nuclear_min) != CLARUS_E_OK)
        return CLARUS_E_DATA;
    if (in < CLARUS_CARRY_BEFORE || in > CLARUS_CARRY_AFTER2)
        return CLARUS_E_ARG;
    s->carry_in = (uint8_t)in;
    for (uint32_t w = 0; w < s->nword; w++) {
        s->word[w].carry = (uint8_t)pos;
        /* what the word's last syllable leaves, for the word after it; a word with no syllable of
           its own leaves what it found */
        if (s->word[w].nsyl > 0 && s->word[w].syl0 + s->word[w].nsyl <= s->nsyl)
            pos = carry_of(s, nuclear_min, s->word[w].syl0 + s->word[w].nsyl - 1);
    }
    s->carry_out = (uint8_t)pos;
    return pos;
}

int clarus_feat_ready(void)
{
    static const struct { clarus_featset set; int count; } want[] = {
        { CLARUS_FS_REALISE, R_COUNT }, { CLARUS_FS_LOCAL, L_COUNT }, { CLARUS_FS_DUR, D_COUNT },
        { CLARUS_FS_PAUSE, Q_COUNT }, { CLARUS_FS_PITCH, Y_COUNT }
    };

    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        int n = 0;

        clarus_feat_schema(want[i].set, &n);
        if (n != want[i].count)
            return CLARUS_E_INTERNAL;
    }
    return 0;
}
