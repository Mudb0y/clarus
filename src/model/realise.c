/*
 * model/realise.c -- stage C: from phones to segments. Contract: model/realise.h.
 *
 * The stage is a model and a little bookkeeping. The language's "realise" model answers, for
 * the feature vector of a phone (model/feat.h), which segments the phone gives; the bookkeeping
 * is everything that follows from where the segments come to stand: the pauses due before a word,
 * the syllable, word and phrase of each segment and its place in them, the voice, and the closing
 * pause.
 *
 * Language packs run segment rules. The small fixture packs can also
 * supply these two outputs through the model container (pack/clm.h).
 *
 *   seg    an ordered map from the realise features to records of a plain pool
 *              n, then for each of the phone's n segments: sound, of, onset
 *          sound is a sound id of the language (never the pause); of is a phoneme id, -1 for
 *          "nothing was noted", -2 for "the sound stands for no phoneme" (CLARUS_OF_INSERTED) or -3
 *          for "ask the `flap` output"; onset holds in its two low bits CLARUS_ONSET_* and in the
 *          next bit the `link` of utt.h (the sound is carried into a later word's syllable).
 *          n is 0 for a phone that has no segment of its own: an /h/, which is folded into the
 *          lead of the sound after it and noted there, on that sound, by its onset.
 *   flap   an optional integer output over the same features, predicting whether a flap
 *          originates from /t/ or /d/ based on context when the segment `of` record holds -3.
 *
 * WHAT THE STAGE DOES NOT DO. It sets no time (that is stage D), no set-up (the driver's), no
 * point (stage F). A sound's `word` is the word being realised and its `syl` the syllable of its
 * phone; where a language carries a sound over into the syllable of a later word, the model's
 * `link` bit says so and the invariants of utt.h accept the pair. Which phones a word has to
 * realise is what its syllables hold (word.syl0 and nsyl), determined by the language's text
 * analysis.
 *
 * Layer 4.
 */
#include "model/realise.h"

#include <string.h>

#include "model/feat_schema.h"
#include "model/segment_rule.h"
#ifdef CLARUS_PROCEDURAL

static const uint8_t *direct_map(const clarus_langdata *L)
{
    if (L->has_model[CLARUS_MODEL_REALISE])
        return NULL;
    const clarus_pk_dirent *d = clarus_pack_find(&L->pack, SEG_RULE_SECTION);

    if (!d || d->schema != CLARUS_PK_LAYOUT || d->count != L->inv.nphoneme ||
        d->count > 64 || d->size != d->count * 2u)
        return NULL;
    return clarus_pack_data(&L->pack, d);
}
#endif

enum { OF_NONE = -1, OF_INSERTED = -2 };
enum { MAX_SEGS_A_PHONE = 4 };

static const clarus_clm *model_of(const clarus_langdata *L)
{
    return &L->model[CLARUS_MODEL_REALISE];
}

int clarus_realise_ready(const clarus_langdata *L)
{
    if (L == NULL)
        return CLARUS_E_ARG;
    if (L->inv.phoneme == NULL || L->inv.sound == NULL || L->inv.nphoneme == 0 || L->inv.nsound < 2)
        return CLARUS_E_DATA;
#ifdef CLARUS_RULE_VM
    if (L->segments.spelling)
        return 0;
#endif
#ifdef CLARUS_PROCEDURAL
    if (direct_map(L))
        return 0;
#endif
    if (!L->has_model[CLARUS_MODEL_REALISE] || clarus_clm_find(model_of(L), "seg") < 0)
        return CLARUS_E_DATA;
    return 0;
}

static uint8_t pos_of(bool before, bool after)
{
    if (before)
        return after ? CLARUS_POS_MID : CLARUS_POS_LAST;
    return after ? CLARUS_POS_FIRST : CLARUS_POS_ONLY;
}

/* The breaks that follow the last word: from the end of the last word's run to the closing one. */
static uint32_t tail_start(const clarus_stretch *s)
{
    uint32_t n = 0;

    for (uint32_t w = 0; w < s->nword; w++)
        n += s->word[w].nbrk_before;
    return n;
}

/* The phrase of the segment that will come after word `w`'s own segments, which is what the last
   of them needs to know to say whether it ends its phrase: the first pause after the word that is
   not voided, in its phrase if it lies in one, else the next word's first sound. CLARUS_NONE where
   nothing comes after or what comes lies in no phrase. */
static uint16_t phrase_after_word(const clarus_stretch *s, uint32_t w)
{
    uint32_t b0, n;

    if (w + 1 < s->nword) {
        b0 = s->word[w + 1].brk_before;
        n = s->word[w + 1].nbrk_before;
    } else {
        b0 = tail_start(s);
        n = s->nbrk > b0 ? s->nbrk - b0 : 0;
    }
    for (uint32_t k = 0; k < n && b0 + k < s->nbrk; k++) {
        const clarus_break *b = &s->brk[b0 + k];

        if (!b->voided)
            return b->in_phrase ? b->phrase : CLARUS_NONE;
    }
    return w + 1 < s->nword ? s->word[w + 1].phrase : CLARUS_NONE;
}

/* The voice a pause is given: that of the last sound before it, or the first word's. */
static uint16_t pause_voice(const clarus_stretch *s)
{
    for (uint32_t i = s->nseg; i > 0; i--)
        if (s->seg[i - 1].kind == CLARUS_SEG_PHONE)
            return s->seg[i - 1].voice;
    return s->nword > 0 ? s->word[0].voice : 0;
}

static int add_pause(clarus_stretch *s, uint32_t brk, bool closing)
{
    int i = clarus_stretch_add_seg(s);
    clarus_seg *g;

    if (i < 0)
        return i;
    g = &s->seg[i];
    g->sound = CLARUS_SOUND_PAUSE;
    g->of = CLARUS_NONE;
    g->kind = closing ? CLARUS_SEG_CLOSING_PAUSE : CLARUS_SEG_PAUSE;
    g->syl = g->word = CLARUS_NONE;
    g->phrase = s->brk[brk].phrase;
    g->brk = (uint16_t)brk;
    g->voice = pause_voice(s);
    g->final = closing ? 1 : 0;
    return i;
}

/* Fills syl_pos, word_pos and phrase_pos of segments first..nseg-1 from their neighbours;
   `after` is the phrase of what follows the last of them (CLARUS_NONE: nothing, or no phrase). The
   sound before the first is the one already in the stretch. What follows a segment inside its own
   syllable and word is only ever another segment of the run: whatever stands after the run is
   another word's, or a pause, or nothing. */
static void set_positions(clarus_stretch *s, uint32_t first, uint16_t after)
{
    for (uint32_t i = first; i < s->nseg; i++) {
        clarus_seg *g = &s->seg[i];
        const clarus_seg *b = i > 0 ? &s->seg[i - 1] : NULL;
        const clarus_seg *a = i + 1 < s->nseg ? &s->seg[i + 1] : NULL;

        if (g->kind == CLARUS_SEG_PHONE) {
            g->syl_pos = pos_of(b && b->syl == g->syl, a && a->syl == g->syl);
            g->word_pos = pos_of(b && b->word == g->word, a && a->word == g->word);
        }
        if (g->phrase != CLARUS_NONE)
            g->phrase_pos = pos_of(b && b->phrase == g->phrase, a ? a->phrase == g->phrase : after == g->phrase);
    }
}

/* One phone's feature vector and, unless rec is NULL, the model's answer. */
static int answer(const clarus_langdata *L, const clarus_stretch *s, uint32_t phone, const clarus_feat_watch *watch,
                  int32_t *vec, const int16_t **rec, int *width)
{
    int nf = 0;

    (void)clarus_feat_schema(CLARUS_FS_REALISE, &nf);
    memset(vec, 0, sizeof(int32_t) * CLARUS_FEAT_MAX);
    clarus_feat_realise(L, s, phone, vec);
    if (watch != NULL && watch->vector != NULL)
        watch->vector(watch->ctx, s, CLARUS_FS_REALISE, phone, vec, nf);
    if (rec == NULL)
        return 0;
    *rec = clarus_clm_record(model_of(L), clarus_clm_find(model_of(L), "seg"), vec, width, NULL);
    if (*rec == NULL || *width < 1 || (*rec)[0] < 0 || (*rec)[0] > MAX_SEGS_A_PHONE || *width != 1 + 3 * (*rec)[0])
        return CLARUS_E_DATA;
    return 0;
}

static bool seg_is(const clarus_langdata *L, const clarus_seg *g, char symbol)
{
    const char *name = g->kind == CLARUS_SEG_PHONE && g->sound < L->inv.nsound ? L->inv.sound[g->sound].name : "";

    return name[0] == symbol && name[1] == '\0';
}

/* US English starts "only", "each", "early" and "eight" afresh, with a glottal onset, after the few
   sounds not measured to run into them. The voiced th of with and the zh of garage are among those,
   though v and z run on, and the onset leaves 65 ms of silence that sounds like the end of a phrase.
   Returns whether segment i, a vowel that begins a word, runs on from one of the two. */
static bool enus_runs_on(const clarus_langdata *L, const clarus_stretch *s, uint32_t i)
{
    const clarus_seg *g = &s->seg[i], *pv;

    if (L->inv.facts == NULL || L->inv.facts->id != 0x00010000u || i == 0)
        return false;
    pv = g - 1;
    if (pv->word == g->word || pv->phrase != g->phrase)
        return false;
    /* not the affricate of edge, whose zh follows a d */
    return seg_is(L, pv, 'D') || (seg_is(L, pv, 'Z') && !(i > 1 && seg_is(L, pv - 1, 'd')));
}

/* British English puts an sh or zh between a t or d and the r or y after it in the same word (train,
   dry, tune, duty). Some leaves put one before other sounds too, as after a syllabic l and a d
   before p, f or n: "untitled Notepad" ended like edge. Returns whether element k of the record of
   `phone` is such an sh or zh with neither r nor y after it, or with the t or d in the word before. */
static bool engb_stray_sibilant(const clarus_langdata *L, const clarus_stretch *s, uint32_t word,
                                uint32_t phone, const int16_t *rec, int k)
{
    const clarus_word *w = &s->word[word];
    const char *name = L->inv.sound[rec[1 + 3 * k]].name, *next;

    if (L->inv.facts == NULL || L->inv.facts->id != 0x00010001u || rec[2 + 3 * k] != OF_INSERTED ||
        (name[0] != 'S' && name[0] != 'Z') || name[1] != '\0' || w->nsyl == 0)
        return false;
    if (k + 1 < rec[0]) {
        int sound = rec[1 + 3 * (k + 1)];

        if (sound <= 0 || (uint32_t)sound >= L->inv.nsound || (k == 0 && phone == s->syl[w->syl0].phone0))
            return true;
        next = L->inv.sound[sound].name;
    } else {
        const clarus_syl *last = &s->syl[w->syl0 + w->nsyl - 1];

        if (phone + 1 >= (uint32_t)last->phone0 + last->nphone || s->phone[phone + 1].ph >= L->inv.nphoneme)
            return true;
        next = L->inv.phoneme[s->phone[phone + 1].ph].sym;
    }
    return (next[0] != 'r' && next[0] != 'y') || next[1] != '\0';
}

static int append_segments(const clarus_langdata *L, clarus_stretch *s, uint32_t word, uint32_t phone,
                           const int16_t *rec, const int32_t *vec)
{
    uint32_t y = s->phone[phone].syl;

    for (int k = 0; k < rec[0]; k++) {
        int sound = rec[1 + 3 * k], of = rec[2 + 3 * k], onset = rec[3 + 3 * k];
        int i;
        clarus_seg *g;

        if (sound <= 0 || (uint32_t)sound >= L->inv.nsound || (onset & 3) > CLARUS_ONSET_HH)
            return CLARUS_E_DATA;
        if (engb_stray_sibilant(L, s, word, phone, rec, k))
            continue;
        if (of == SEG_OF_FLAP) {
            int32_t v = OF_NONE;
            int out = clarus_clm_find(model_of(L), "flap");

            if (out < 0 || clarus_clm_int(model_of(L), out, vec, &v, NULL) != 0)
                return CLARUS_E_DATA;
            of = v;
        }
        if (of != OF_NONE && of != OF_INSERTED && (of < 0 || (uint32_t)of >= L->inv.nphoneme))
            return CLARUS_E_DATA;
        if ((i = clarus_stretch_add_seg(s)) < 0)
            return i;
        g = &s->seg[i];
        g->sound = (uint16_t)sound;
        g->of = of == OF_NONE ? CLARUS_NONE : of == OF_INSERTED ? CLARUS_OF_INSERTED : (uint16_t)of;
        g->onset = (uint8_t)(onset & 3);
        g->link = (uint8_t)((onset >> 2) & 1);
        g->kind = CLARUS_SEG_PHONE;
        if (L != NULL && L->inv.facts != NULL && (L->inv.facts->flags & CLARUS_LF_NO_DIGITS) != 0)
            g->stress = (y + 1 == (uint32_t)s->word[word].syl0 + s->word[word].nsyl &&
                         s->syl[y].stress == 1) ? 1 : 0;
        else
            g->stress = s->syl[y].stress;
        g->syl = (uint16_t)y;
        g->word = (uint16_t)word;
        /* Sounds carried from the preceding word (elided form consonants, utt phone.reserved[0]
           == 2) stay attached to the originating word (`link` == 1 keeps them with their source
           word rather than the receiving syllable's word). */
        if (word > 0 && s->phone[phone].reserved[0] == 2) {
            g->word = (uint16_t)(word - 1);
            g->link = 1;
        }
        g->phrase = s->word[word].phrase;
        g->brk = CLARUS_NONE;
        g->voice = s->word[word].voice;
        if (g->onset == CLARUS_ONSET_GLOTTAL && enus_runs_on(L, s, (uint32_t)i))
            g->onset = CLARUS_ONSET_NONE;
        if (s->syl[y].nseg == 0)
            s->syl[y].seg0 = (uint16_t)i;
        s->syl[y].nseg++;
    }
    return 0;
}

int clarus_realise_word(const clarus_langdata *L, clarus_stretch *s, uint32_t word, const clarus_feat_watch *watch)
{
    int rc;
    uint32_t first;
    int32_t vec[CLARUS_FEAT_MAX];

    if (L == NULL || s == NULL)
        return CLARUS_E_ARG;
    if ((rc = clarus_realise_ready(L)) != 0)
        return rc;
    if (word != s->words_realised || word >= s->nword)
        return CLARUS_E_STATE;
#ifdef CLARUS_PROCEDURAL
    const uint8_t *map = direct_map(L);
#endif
    first = s->nseg;
    for (uint32_t k = 0; k < s->word[word].nbrk_before; k++) {
        uint32_t b = s->word[word].brk_before + k;

        if (b >= s->nbrk)
            return CLARUS_E_INTERNAL;
        if (s->brk[b].voided)
            continue;
        if ((rc = add_pause(s, b, false)) < 0)
            return rc;
    }
    for (uint32_t k = 0; k < s->word[word].nsyl; k++) {
        uint32_t y = s->word[word].syl0 + k;

        if (y >= s->nsyl)
            return CLARUS_E_INTERNAL;
        for (uint32_t p = 0; p < s->syl[y].nphone; p++) {
            const int16_t *rec = NULL;
            int width = 0;
            uint32_t phone = s->syl[y].phone0 + p;

            if (phone >= s->nphone)
                return CLARUS_E_INTERNAL;
#if defined(CLARUS_PROCEDURAL) || defined(CLARUS_RULE_VM)
            int16_t result[1 + 3 * MAX_SEGS_A_PHONE];
#endif
#ifdef CLARUS_RULE_VM
            if (L->segments.spelling) {
                (void)answer(L, s, phone, watch, vec, NULL, NULL);
                unsigned *selected = NULL;
#ifdef CLARUS_TRACE_SEGMENTS
                unsigned clause = 0;
                selected = &clause;
#endif
                if (!clarus_run_segments(&L->segments, vec, result, selected))
                    return CLARUS_E_DATA;
#ifdef CLARUS_TRACE_SEGMENTS
                if (watch != NULL)
                    clarus_trace_phone(s, phone, L->segments.offsets != NULL, clause, result, vec);
#endif
                rec = result;
            } else
#endif
#ifdef CLARUS_PROCEDURAL
            if (map) {
                (void)answer(L, s, phone, watch, vec, NULL, NULL);
                if (!clarus_segment_rule(map, L->inv.nphoneme, vec, result))
                    return CLARUS_E_DATA;
                rec = result;
            } else
#endif
            if ((rc = answer(L, s, phone, watch, vec, &rec, &width)) != 0)
                return rc;
            if ((rc = append_segments(L, s, word, phone, rec, vec)) != 0)
                return rc;
        }
    }
    set_positions(s, first, phrase_after_word(s, word));
    s->words_realised = word + 1;
    return 0;
}

int clarus_realise_features(const clarus_langdata *L, const clarus_stretch *s, uint32_t word, const clarus_feat_watch *watch)
{
    int32_t vec[CLARUS_FEAT_MAX];

    if (L == NULL || s == NULL)
        return CLARUS_E_ARG;
    if (word >= s->nword)
        return CLARUS_E_STATE;
    for (uint32_t k = 0; k < s->word[word].nsyl && s->word[word].syl0 + k < s->nsyl; k++) {
        const clarus_syl *y = &s->syl[s->word[word].syl0 + k];

        for (uint32_t p = 0; p < y->nphone && y->phone0 + p < s->nphone; p++)
            (void)answer(L, s, y->phone0 + p, watch, vec, NULL, NULL);
    }
    return 0;
}

int clarus_realise_close(const clarus_langdata *L, clarus_stretch *s)
{
    int rc;
    uint32_t first, b0;

    if (L == NULL || s == NULL)
        return CLARUS_E_ARG;
    if (s->words_realised < s->nword || s->nbrk == 0)
        return CLARUS_E_STATE;
    if (s->nseg > 0 && s->seg[s->nseg - 1].kind == CLARUS_SEG_CLOSING_PAUSE)
        return CLARUS_E_STATE;
    first = s->nseg;
    b0 = tail_start(s);
    for (uint32_t b = b0; b < s->nbrk; b++) {
        if (s->brk[b].voided)
            continue;
        if ((rc = add_pause(s, b, b == s->brk_final)) < 0)
            return rc;
    }
    if (s->nseg == first || s->seg[s->nseg - 1].kind != CLARUS_SEG_CLOSING_PAUSE)
        return CLARUS_E_STATE;
    set_positions(s, first, CLARUS_NONE);
    return 0;
}
