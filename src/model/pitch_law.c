/*
 * model/pitch_law.c -- stage E: shared multi-language intonation accent and timing rules.
 * Contract: model/pitch.h.
 *
 * Implements structural accent-law feature extraction, target placement, span construction, and
 * table evaluation across Romance, Germanic, and French accent-law models (`law.kinds`,
 * `law-TABLE`, `time-TABLE`). Numeric heights, spans, and shares live strictly in each language's
 * compiled pitch CLM section.
 */
#include <stdio.h>
#include <string.h>

#include "base/scratch.h"
#include "model/pitch.h"
#include "pack/schema.h"

static const char *const kind_names[CLARUS_LAW_KINDS] = {
    "i0", "i1", "i1c", "early", "lc", "l", "hsame", "hnext", "fb", "pl", "plx", "plx2", "pls", "plw",
    "end", "i0w"
};

/* The height table a kind reads: the two openings of the second target share one, the two
   placements of an accent's high share one, and so do the three placements of the low after a
   high (in all its five placements). The opening on an accented first word reads the openings'
   table, its start (attribute 3) being 0. */
static const char *const kind_tables[CLARUS_LAW_KINDS] = {
    "law-i0", "law-i1", "law-i1", "law-early", "law-lc", "law-l", "law-h", "law-h", "law-fb",
    "law-pl", "law-pl", "law-pl", "law-pl", "law-pl", "law-end", "law-i0"
};

const char *clarus_pitch_law_kind_name(int kind)
{
    return kind >= 0 && kind < CLARUS_LAW_KINDS ? kind_names[kind] : NULL;
}

const char *clarus_pitch_law_table(int kind)
{
    return kind >= 0 && kind < CLARUS_LAW_KINDS ? kind_tables[kind] : NULL;
}

/* ---- a phrase as the law sees it ------------------------------------------------------------- */

enum { MAXW = 192 };

typedef struct lword {
    uint32_t w;             /* the word in the stretch                                    */
    int32_t  level;         /* w_accent                                                   */
    int32_t  y0, ny;        /* its syllables                                              */
    int32_t  ys;            /* its primary-stressed syllable, -1 when it has none         */
} lword;

typedef struct lphrase {
    int     nw;
    lword   w[MAXW];
    int     main;           /* index in w of the main accent                              */
    int     nacc;           /* the accents before it                                      */
    int     acc[MAXW];      /* their indexes in w, in order                               */
    int32_t first_y;        /* the phrase's first syllable                                */
    int32_t last_y;         /* its last                                                   */
    int32_t p;              /* the phrase                                                 */
    int32_t amin;           /* the accented level                                         */
} lphrase;

static uint32_t sound_klass(const clarus_langdata *L, const clarus_seg *g, uint32_t *feat)
{
    if (g->kind != CLARUS_SEG_PHONE || g->sound >= L->inv.nsound) {
        *feat = 0;
        return CLARUS_CL_NONE;
    }
    *feat = L->inv.sound[g->sound].feat;
    return L->inv.sound[g->sound].klass;
}

static bool is_vowel(uint32_t c)
{
    return c == CLARUS_CL_VOWEL || c == CLARUS_CL_DIPHTHONG || c == CLARUS_CL_SYLLABIC;
}

static bool seg_vowel(const clarus_langdata *L, const clarus_seg *g)
{
    uint32_t f;

    return is_vowel(sound_klass(L, g, &f));
}

/* Classify word onset sound: 0 vowel, 1 glide, 2 lateral, 3 voiced palatal fricative/affricate,
   4 voiceless consonant, 5 other consonant. */
static int16_t onset_class(const clarus_langdata *L, const clarus_stretch *s, int32_t y)
{
    uint32_t f, c;

    if (y < 0 || (uint32_t)y >= s->nsyl || s->syl[y].nseg == 0 || s->syl[y].seg0 >= s->nseg)
        return 5;
    c = sound_klass(L, &s->seg[s->syl[y].seg0], &f);
    if (is_vowel(c))
        return 0;
    if (c == CLARUS_CL_GLIDE)
        return 1;
    if (c == CLARUS_CL_LIQUID && (f & CLARUS_FT_LATERAL))
        return 2;
    if ((c == CLARUS_CL_FRICATIVE || c == CLARUS_CL_AFFRICATE) && CLARUS_FT_PLACE(f) == CLARUS_PL_PALATAL &&
        (f & CLARUS_FT_VOICED))
        return 3;
    if (!(f & CLARUS_FT_VOICED))
        return 4;
    return 5;
}

/* Does syllable y end in a consonant? */
static bool closed(const clarus_langdata *L, const clarus_stretch *s, int32_t y)
{
    const clarus_syl *sy = &s->syl[y];

    if (sy->nseg == 0 || sy->seg0 + sy->nseg > s->nseg)
        return false;
    return !seg_vowel(L, &s->seg[sy->seg0 + sy->nseg - 1]);
}

/* The sounds of syllable y before its first vowel (0 when it begins with one). */
static int32_t sounds_before_vowel(const clarus_langdata *L, const clarus_stretch *s, int32_t y)
{
    const clarus_syl *sy = &s->syl[y];
    int32_t k = 0;

    while (k < sy->nseg && sy->seg0 + (uint32_t)k < s->nseg && !seg_vowel(L, &s->seg[sy->seg0 + k]))
        k++;
    return k < sy->nseg ? k : 0;
}

/* Extract accent-law phrase structure; returns false if the law does not apply (word with > 1
   primary stress, accented word with no primary stress, no main accent, or > CLARUS_LAW_WORDS). */
static bool read_phrase(const clarus_langdata *L, const clarus_stretch *s, uint32_t p, lphrase *ph)
{
    int32_t nuc = 2, amin = 1;

    if (p >= s->nphrase)
        return false;
    (void)clarus_langdata_code(L, "w_accent", CLARUS_CODE_NUCLEAR_MIN, &nuc);
    if (clarus_langdata_code(L, "w_accent", CLARUS_CODE_ACCENT_MIN, &amin) != CLARUS_E_OK)
        amin = 1;
    ph->nw = 0;
    ph->main = -1;
    ph->nacc = 0;
    ph->first_y = ph->last_y = -1;
    ph->p = (int32_t)p;
    ph->amin = amin;
    for (uint32_t k = 0; k < s->phrase[p].nword && s->phrase[p].word0 + k < s->nword; k++) {
        const clarus_word *wd = &s->word[s->phrase[p].word0 + k];
        lword *lw;
        int nstress = 0;

        if (wd->nsyl == 0)
            continue;
        if (ph->nw == MAXW)
            return false;
        lw = &ph->w[ph->nw++];
        lw->w = s->phrase[p].word0 + k;
        lw->level = wd->accent;
        lw->y0 = wd->syl0;
        lw->ny = wd->nsyl;
        lw->ys = -1;
        for (int32_t y = lw->y0; y < lw->y0 + lw->ny && (uint32_t)y < s->nsyl; y++)
            if (s->syl[y].stress == 1) {
                nstress++;
                lw->ys = y;
            }
        if (nstress > 1 && lw->level >= amin)
            return false;
        if (lw->level >= amin && lw->ys < 0)
            return false;
        if (ph->first_y < 0)
            ph->first_y = lw->y0;
        ph->last_y = lw->y0 + lw->ny - 1;
    }
    for (int i = ph->nw - 1; i >= 0; i--)
        if (ph->w[i].level >= nuc) {
            ph->main = i;
            break;
        }
    if (ph->main < 0)
        return false;
    for (int i = 0; i < ph->main; i++)
        if (ph->w[i].level >= amin)
            ph->acc[ph->nacc++] = i;
    return true;
}

/* Words at level 0 or above following word i in the phrase, clamped to 2. */
static int16_t to_come(const lphrase *ph, int i)
{
    int n = 0;

    for (int k = i + 1; k < ph->nw && n < 2; k++)
        if (ph->w[k].level >= 0)
            n++;
    return (int16_t)n;
}

/* Whether the syllable preceding y in the phrase is primary-stressed (stress clash). */
static int16_t clash(const clarus_stretch *s, const lphrase *ph, int32_t y)
{
    return y - 1 >= ph->first_y && s->syl[y - 1].stress == 1;
}

/* Series index (0..4) for pre-nuclear accent j (accents 5+ alternate 3 and 4). */
static int16_t series(int j)
{
    return (int16_t)(j <= 4 ? j : 3 + (j + 1) % 2);
}

/* Inter-accent distance metric between stressed syllables a and b (a < b): W counts intervening
   syllables (stressed = 2, unstressed = 1); V is W - 1 if a's word has trailing syllables.
   Returns 0 (W=0), 1 (W=1), 2 (W>=2, V<=1), or 3 (W>=2, V>=2). */
static int16_t between(const clarus_stretch *s, const lword *wa, int32_t b)
{
    int32_t W = 0, V;

    for (int32_t y = wa->ys + 1; y < b; y++)
        W += s->syl[y].stress != 0 ? 2 : 1;
    V = W - (wa->ys < wa->y0 + wa->ny - 1 ? 1 : 0);
    return W == 0 ? 0 : W == 1 ? 1 : V <= 1 ? 2 : 3;
}

/* Whether the segment carrying the first accent's low is the phrase's first segment: US mode skips
   liquids/glides back to the last non-liquid/non-glide before the vowel (else first consonant or
   vowel); German mode checks the sound directly before the vowel (else vowel). */
static int16_t low_first(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t y,
                         bool any)
{
    const clarus_syl *sy = &s->syl[y];
    int32_t nb = sounds_before_vowel(L, s, y), at = 0;
    uint32_t first = s->syl[ph->first_y].seg0, f;

    if (nb > 0) {
        at = nb - 1;
        if (!any) {
            int32_t k = nb - 1;
            uint32_t c;

            while (k >= 0 && ((c = sound_klass(L, &s->seg[sy->seg0 + k], &f)) == CLARUS_CL_LIQUID ||
                              c == CLARUS_CL_GLIDE))
                k--;
            at = k >= 0 ? k : 0;
        }
    }
    return sy->seg0 + (uint32_t)at == first;
}

/* Verb placement attribute: 0 non-verb; 1 stretch-initial; 2 later phrase-initial; 3 after
   closed-class word; 4 after any other word. */
static int16_t verb_place(const clarus_stretch *s, const lphrase *ph, int i)
{
    uint32_t w = ph->w[i].w;

    if (s->word[w].wclass != CLARUS_WC_VERB)
        return 0;
    if (i == 0)
        return ph->p == 0 ? 1 : 2;
    return s->word[ph->w[i - 1].w].wclass == CLARUS_WC_FUNCTION ? 3 : 4;
}

static void time_attrs(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t S, int wi,
                       int kind, int16_t *t);

/* Does syllable y hold a vowel? */
static bool has_vowel(const clarus_langdata *L, const clarus_stretch *s, int32_t y)
{
    const clarus_syl *sy = &s->syl[y];

    for (uint32_t g = sy->seg0; g < sy->seg0 + sy->nseg && g < s->nseg; g++)
        if (seg_vowel(L, &s->seg[g]))
            return true;
    return false;
}

/* Link attributes (pitch.h CLARUS_LAW_LINK; French high linking): a[16] word class; a[17] next
   audible word class (B), or 0; a[18] intervening separator class + 1, or 0; a[19] B's level or
   -1; a[20] vowel syllables after word's stress through B (clamped to 3); a[21] class of audible
   word immediately after B when adjacent, or 0; a[22] previous word class or 0; a[23] previous
   word level or -2; a[24] previous phrase type or -1; a[25] phrase-initial flag; a[26] phrase's
   p_phrase; a[27] word's w_type; a[28] stress position from 1, capped at 3;
   a[29] syllables after stress, capped at 2 (a[30..31] unused). */
static void link_attrs(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int i, int16_t *a)
{
    const lword *A = &ph->w[i];
    const clarus_word *wa = &s->word[A->w];
    int b = -1, d = 0;
    int32_t ys = A->ys >= 0 ? A->ys : A->y0, yb;

    for (int k = i + 1; k < ph->nw; k++)
        if (ph->w[k].level >= 0) {
            b = k;
            break;
        }
    a[CLARUS_LAW_LINK + 0] = wa->wclass;
    a[CLARUS_LAW_LINK + 1] = b >= 0 ? s->word[ph->w[b].w].wclass : 0;
    a[CLARUS_LAW_LINK + 2] = b > i + 1 ? 1 + s->word[ph->w[i + 1].w].wclass : 0;
    a[CLARUS_LAW_LINK + 3] = b >= 0 ? (int16_t)ph->w[b].level : -1;
    if (b >= 0) {
        yb = ph->w[b].ys >= 0 ? ph->w[b].ys : ph->w[b].y0;
        for (int32_t y = ys + 1; y <= yb && d < 3; y++)
            d += has_vowel(L, s, y);
    }
    a[CLARUS_LAW_LINK + 4] = (int16_t)d;
    a[CLARUS_LAW_LINK + 5] = b >= 0 && b + 1 < ph->nw && ph->w[b + 1].level >= 0 ? s->word[ph->w[b + 1].w].wclass : 0;
    a[CLARUS_LAW_LINK + 6] = i > 0 ? s->word[ph->w[i - 1].w].wclass : 0;
    a[CLARUS_LAW_LINK + 7] = i > 0 ? (int16_t)ph->w[i - 1].level : -2;
    a[CLARUS_LAW_LINK + 8] = ph->p > 0 ? s->phrase[ph->p - 1].type : -1;
    a[CLARUS_LAW_LINK + 9] = i == 0;
    a[CLARUS_LAW_LINK + 10] = s->phrase[ph->p].tone;
    a[CLARUS_LAW_LINK + 11] = wa->type;
    a[CLARUS_LAW_LINK + 12] = (int16_t)(ys - A->y0 + 1 >= 3 ? 3 : ys - A->y0 + 1);
    a[CLARUS_LAW_LINK + 13] = (int16_t)(A->y0 + A->ny - 1 - ys >= 2 ? 2 : A->y0 + A->ny - 1 - ys);
}

/* Puts a target; S is the syllable its time is reckoned from (the accent's stressed syllable, the
   main accent's, or the phrase's first) and wi that syllable's word, as an index into ph. */
static void put(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t S, int wi,
                clarus_pitch_law_target *out, int cap, int *n, int kind, bool optional, const int16_t *a)
{
    if (*n < cap) {
        out[*n].kind = kind;
        out[*n].optional = optional;
        memcpy(out[*n].attr, a, sizeof out[*n].attr);
        memcpy(out[*n].v1, a, sizeof out[*n].v1);
        out[*n].at_syl = S;
        out[*n].at_word = wi;
        time_attrs(L, s, ph, S, wi, kind, out[*n].tattr);
        if (kind == CLARUS_LAW_END)
            out[*n].tattr[2] = a[0];
    }
    (*n)++;
}

/* The attributes the first layout of the tables gave accent j's targets (CLARUS_LAW_ATTRS_V1;
   PITCH-3 round 1): [it is the phrase's first accent; the words still to come; a clash; the
   phrase is its stretch's first; the phrase's type] for a low, its copy and its fall-back; the
   same with the third and fourth exchanged for a high and the low after it. Set on the target put
   last. */
static void set_v1(const clarus_stretch *s, const lphrase *ph, int j, bool high,
                   clarus_pitch_law_target *out, int cap, int n)
{
    const lword *lw = &ph->w[ph->acc[j]];
    int16_t *v;

    if (n < 1 || n > cap)
        return;
    v = out[n - 1].v1;
    memset(v, 0, sizeof out[n - 1].v1);
    v[0] = j == 0;
    v[1] = to_come(ph, ph->acc[j]);
    v[2] = high ? ph->p == 0 : clash(s, ph, lw->ys);
    v[3] = high ? clash(s, ph, lw->ys) : ph->p == 0;
    v[4] = s->phrase[ph->p].type;
}

/* The attributes of accent j, by what they are; laid out per kind of target below. */
enum {
    AC_K, AC_COME, AC_CLASH, AC_BETWEEN, AC_PREV1, AC_FS_ANY, AC_FS_SKIP, AC_PFIRST, AC_TYPE,
    AC_LEVEL, AC_BRK, AC_VERB, AC_BEFORE_MAIN, AC_N
};

static const uint8_t order_low[]  = { AC_K, AC_COME, AC_CLASH, AC_BETWEEN, AC_PREV1, AC_FS_SKIP,
                                      AC_FS_ANY, AC_PFIRST, AC_TYPE, AC_LEVEL, AC_BRK, AC_VERB,
                                      AC_BEFORE_MAIN };
static const uint8_t order_high[] = { AC_K, AC_LEVEL, AC_COME, AC_PFIRST, AC_VERB, AC_BEFORE_MAIN,
                                      AC_TYPE, AC_BRK, AC_CLASH, AC_BETWEEN, AC_PREV1, AC_FS_SKIP,
                                      AC_FS_ANY };
static const uint8_t order_pl[]   = { AC_K, AC_PFIRST, AC_CLASH, AC_COME, AC_BRK, AC_TYPE,
                                      AC_LEVEL, AC_BETWEEN, AC_PREV1, AC_VERB, AC_BEFORE_MAIN,
                                      AC_FS_SKIP, AC_FS_ANY };

static void accent_attrs(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int j,
                         const uint8_t *order, int16_t *a)
{
    int i = ph->acc[j];
    const lword *lw = &ph->w[i];
    int16_t v[AC_N];

    v[AC_K] = series(j);
    v[AC_COME] = to_come(ph, i);
    v[AC_CLASH] = clash(s, ph, lw->ys);
    v[AC_BETWEEN] = j == 0 ? 4 : between(s, &ph->w[ph->acc[j - 1]], lw->ys);
    v[AC_PREV1] = j > 0 && ph->w[ph->acc[j - 1]].level == ph->amin;
    v[AC_FS_ANY] = j == 0 && low_first(L, s, ph, lw->ys, true);
    v[AC_FS_SKIP] = j == 0 && low_first(L, s, ph, lw->ys, false);
    v[AC_PFIRST] = ph->p == 0;
    v[AC_TYPE] = s->phrase[ph->p].type;
    v[AC_LEVEL] = (int16_t)lw->level;
    v[AC_BRK] = s->word[lw->w].brk;
    v[AC_VERB] = verb_place(s, ph, i);
    v[AC_BEFORE_MAIN] = i + 1 == ph->main;
    memset(a, 0, CLARUS_LAW_ATTRS * sizeof *a);
    for (int k = 0; k < AC_N; k++)
        a[k] = v[order[k]];
    link_attrs(L, s, ph, i, a);
}

/* Main accent and phrase-end targets (`CLARUS_LAW_END`): indexed by slot relative to main stress,
   item count/rank, phrase codes, and main-word shape. */
static void end_attrs(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t y, int16_t *a)
{
    const lword *mw = &ph->w[ph->main];
    const clarus_phrase *pp = &s->phrase[ph->p];
    int32_t after = ph->last_y - mw->ys, before = mw->ys - mw->y0;
    int16_t slot, lead = 0, acc = ph->nacc > 0 ? 2 : ph->main > 0 ? 1 : 0;

    if (y == mw->ys)
        slot = y == ph->last_y ? 4 : 0;
    else if (y == ph->last_y)
        slot = 3;
    else
        slot = y == mw->ys + 1 ? 1 : 2;
    /* Main-accented initial word starting with stressed vowel: encode onset flag (1 + onset). */
    if (ph->main == 0 && mw->ys == mw->y0 && sounds_before_vowel(L, s, mw->ys) == 0 &&
        s->syl[mw->ys].seg0 < s->nseg)
        lead = (int16_t)(1 + s->seg[s->syl[mw->ys].seg0].onset);
    memset(a, 0, CLARUS_LAW_ATTRS * sizeof *a);
    a[0] = slot;
    a[CLARUS_LAW_END_COUNT] = 0;
    a[CLARUS_LAW_END_RANK] = 0;
    a[3] = pp->nuclear;
    a[4] = pp->type;
    a[5] = pp->tone;
    a[6] = pp->boundary;
    a[7] = (int16_t)(after >= 3 ? 3 : after);
    a[8] = (int16_t)(before >= 2 ? 2 : before);
    a[9] = (int16_t)sounds_before_vowel(L, s, mw->ys);
    a[10] = acc;
    a[11] = ph->main + 1 < ph->nw;
    a[12] = ph->p + 1 < (int32_t)s->nphrase ? s->phrase[ph->p + 1].nuclear : -1;
    a[13] = lead;
    a[14] = ph->nacc > 0 ? between(s, &ph->w[ph->acc[ph->nacc - 1]], mw->ys) : 4;
    if (a[9] > 2)
        a[9] = 2;
    link_attrs(L, s, ph, ph->main, a);
}

/* clarus_pitch_law_targets with its phrase (an lphrase is some 4.5 KiB) on the scratch stack
   (base/scratch.h). */
static int targets_with(const clarus_langdata *L, const clarus_stretch *s, uint32_t syl,
                        clarus_pitch_law_target *out, int cap, lphrase *ph)
{
    const lword *mw, *fw, *aw;
    int32_t y = (int32_t)syl;
    int n = 0;
    int16_t a[CLARUS_LAW_ATTRS];

    if (L == NULL || s == NULL || cap < 0 || (out == NULL && cap > 0))
        return CLARUS_E_ARG;
    if (syl >= s->nsyl || s->syl[syl].word >= s->nword)
        return CLARUS_E_ARG;
    if (!read_phrase(L, s, s->word[s->syl[syl].word].phrase, ph))
        return CLARUS_PITCH_LAW_SILENT;
    mw = &ph->w[ph->main];
    if (y >= mw->ys) {                           /* the main accent and the end */
        int32_t tS = mw->ys;
        int twi = ph->main;

        end_attrs(L, s, ph, y, a);
        put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_END, false, a);
        return n;
    }
    fw = &ph->w[0];
    /* the first accented word: the first accent, or the main accent when there is none */
    int awi = ph->nacc > 0 ? ph->acc[0] : ph->main;
    aw = &ph->w[awi];

    /* 1. Phrase openings (`CLARUS_LAW_I0`, `I1`, `I1C`, `I0W`, `EARLY`). */
    if (y == ph->first_y) {
        int16_t pfirst = ph->p == 0, type = s->phrase[ph->p].type;
        int32_t tS = ph->first_y;
        int twi = 0;

        if (aw != fw) {
            int32_t start = aw->y0 - ph->first_y;
            bool later = false;

            /* True when the phrase's first word is primary-stressed after its first syllable. */
            for (int32_t q = fw->y0 + 1; q < fw->y0 + fw->ny && q < aw->y0; q++)
                if (s->syl[q].stress == 1)
                    later = true;
            memset(a, 0, sizeof a);
            a[0] = pfirst;
            a[1] = type;
            a[2] = ph->nacc == 0;
            a[3] = start >= 2 ? 2 : (int16_t)start;
            a[4] = onset_class(L, s, aw->y0);
            a[5] = aw->ys == aw->y0;
            a[6] = later;
            link_attrs(L, s, ph, awi, a);
            put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_I0, false, a);
            /* I1 reorders start length and onset class ahead of phrase type. */
            a[1] = a[3];
            a[2] = a[4];
            a[3] = type;
            a[4] = ph->nacc == 0;
            put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_I1, false, a);
            /* I1C omitted after a late-stressed start or 1-syl start before glide / stressed
               lateral or vowel. */
            if (!later && !(start == 1 && (a[2] == 1 || ((a[2] == 2 || a[2] == 0) && a[5]))))
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_I1C, false, a);
        } else {
            /* Word-initial accent with pre-stress syllables (used e.g. for French phrase openings). */
            if (fw->ys > fw->y0) {
                memset(a, 0, sizeof a);
                a[0] = pfirst;
                a[1] = type;
                a[2] = ph->nacc == 0;
                a[4] = onset_class(L, s, fw->y0);
                link_attrs(L, s, ph, awi, a);
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_I0W, false, a);
            }
            if (fw->ys - fw->y0 >= 2) {
                memset(a, 0, sizeof a);
                a[0] = pfirst;
                a[1] = ph->main == 0;
                a[2] = type;
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_EARLY, false, a);
            }
        }
    }

    /* 2. Fall-back target on first syllable of next word when current accented word doesn't end on
          its stress and next word isn't an initially-stressed accented word. */
    for (int j = 0; j < ph->nacc; j++) {
        int i = ph->acc[j];
        const lword *lw = &ph->w[i], *nx = i + 1 < ph->nw ? &ph->w[i + 1] : NULL;
        bool next_acc = nx != NULL && (i + 1 == ph->main || (j + 1 < ph->nacc && ph->acc[j + 1] == i + 1));

        if (nx == NULL || nx->y0 != y || lw->ys == lw->y0 + lw->ny - 1)
            continue;
        if (next_acc && nx->ys == nx->y0)
            continue;
        int32_t tS = lw->ys;
        int twi = i;

        accent_attrs(L, s, ph, j, order_low, a);
        put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_FB, false, a);
        set_v1(s, ph, j, false, out, cap, n);
    }

    /* 3. Prenuclear accent lows/highs on stressed syllable and following word syllables. */
    for (int j = 0; j < ph->nacc; j++) {
        int i = ph->acc[j];
        const lword *lw = &ph->w[i], *nx = i + 1 < ph->nw ? &ph->w[i + 1] : NULL;
        int32_t after = lw->y0 + lw->ny - 1 - lw->ys;          /* syllables after the stress */
        bool final = after == 0;
        int32_t tS = lw->ys;
        int twi = i;

        if (y == lw->ys) {
            /* Optional low when accented word opens with its stressed vowel immediately after an
               accented word. */
            bool maybe = j > 0 && ph->acc[j - 1] == i - 1 && lw->ys == lw->y0 &&
                         sounds_before_vowel(L, s, lw->ys) == 0;

            accent_attrs(L, s, ph, j, order_low, a);
            if (lw->ys > lw->y0)
                {
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_LC, false, a);
                set_v1(s, ph, j, false, out, cap, n);
            }
            put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_L, maybe, a);
            set_v1(s, ph, j, false, out, cap, n);
            accent_attrs(L, s, ph, j, order_high, a);
            put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_HSAME, false, a);
            set_v1(s, ph, j, true, out, cap, n);
            if (final)
                {
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_HNEXT, false, a);
                set_v1(s, ph, j, true, out, cap, n);
            }
            /* Optional post-high low on the stressed syllable (or syllable +1 when word-final). */
            if (y < (j + 1 < ph->nacc ? ph->w[ph->acc[j + 1]].ys : mw->ys) - 1) {
                accent_attrs(L, s, ph, j, order_pl, a);
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_PLS, true, a);
                if (final)
                    put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_PLW, true, a);
            }
            /* the fall-back of a word that ends on a stressed syllable with a final consonant,
               unless the next word begins with a vowel */
            if (final && closed(L, s, lw->ys) && nx != NULL && onset_class(L, s, nx->y0) != 0) {
                accent_attrs(L, s, ph, j, order_low, a);
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_FB, false, a);
                set_v1(s, ph, j, false, out, cap, n);
            }
        } else if (y == lw->ys + 1 && !final) {
            accent_attrs(L, s, ph, j, order_high, a);
            if (after == 1)
                {
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_HNEXT, false, a);
                set_v1(s, ph, j, true, out, cap, n);
            }
            accent_attrs(L, s, ph, j, order_pl, a);
            put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_PL, false, a);
            set_v1(s, ph, j, true, out, cap, n);
            if (y < (j + 1 < ph->nacc ? ph->w[ph->acc[j + 1]].ys : mw->ys))
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_PLW, true, a);
        } else if (y == lw->ys + 2 && after >= 2) {
            /* Word stressed >= 3 syllables from the end places HNEXT two syllables after stress. */
            accent_attrs(L, s, ph, j, order_high, a);
            {
                put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_HNEXT, false, a);
                set_v1(s, ph, j, true, out, cap, n);
            }
        }
    }
    /* 4. Optional post-high low one or two syllables after stress before the next accent. */
    for (int j = 0; j < ph->nacc; j++) {
        const lword *lw = &ph->w[ph->acc[j]];
        int32_t next = j + 1 < ph->nacc ? ph->w[ph->acc[j + 1]].ys : mw->ys;
        int32_t tS = lw->ys;
        int twi = ph->acc[j];

        if (y == lw->ys + 1 && y < next) {
            accent_attrs(L, s, ph, j, order_pl, a);
            put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_PLX, true, a);
        }
        if (y == lw->ys + 2 && y < next) {
            accent_attrs(L, s, ph, j, order_pl, a);
            put(L, s, ph, tS, twi, out, cap, &n, CLARUS_LAW_PLX2, true, a);
        }
    }

    return n;
}

int clarus_pitch_law_targets(const clarus_langdata *L, const clarus_stretch *s, uint32_t syl,
                          clarus_pitch_law_target *out, int cap)
{
    size_t mark = clarus_scratch_mark();
    lphrase *ph = CLARUS_SCRATCH_NEW(lphrase, 1);
    int rc = ph != NULL ? targets_with(L, s, syl, out, cap, ph) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

int clarus_pitch_law_align(const clarus_pitch_law_target *all, int n, uint32_t kinds, int count,
                        clarus_pitch_law_target *out, int cap)
{
    int req = 0, opt = 0, k = 0;
    bool keep_opt;

    if (n < 0)
        return CLARUS_PITCH_LAW_SILENT;
    for (int i = 0; i < n; i++)         /* an end syllable of a language whose law has no end */
        if (all[i].kind == CLARUS_LAW_END && !(kinds & (1u << CLARUS_LAW_END)))
            return CLARUS_PITCH_LAW_SILENT;
    for (int i = 0; i < n; i++)
        if (kinds & (1u << all[i].kind)) {
            if (all[i].kind == CLARUS_LAW_END) {
                /* the end: every target of the syllable, the count being the trees' */
                if (n != 1 || count < 0 || count > cap)
                    return CLARUS_PITCH_LAW_SILENT;
                for (int r = 0; r < count; r++) {
                    out[r] = all[i];
                    out[r].attr[CLARUS_LAW_END_COUNT] = (int16_t)count;
                    out[r].attr[CLARUS_LAW_END_RANK] = (int16_t)r;
                    out[r].tattr[0] = (int16_t)r;
                    out[r].tattr[1] = (int16_t)count;
                }
                return count;
            }
            if (all[i].optional)
                opt++;
            else
                req++;
        }
    /* the optional targets are all there or none is; with a count, the count says which */
    if (count < 0)
        keep_opt = opt == 0;
    else if (count == req + opt)
        keep_opt = true;
    else if (count == req)
        keep_opt = false;
    else
        return CLARUS_PITCH_LAW_SILENT;
    if (count < 0 && opt > 0)
        return CLARUS_PITCH_LAW_SILENT;
    for (int i = 0; i < n; i++)
        if ((kinds & (1u << all[i].kind)) && (keep_opt || !all[i].optional)) {
            if (k == cap)
                return CLARUS_PITCH_LAW_SILENT;
            out[k++] = all[i];
        }
    return k;
}

/* ---- heights --------------------------------------------------------------------------------- */

/* The height of a target of `kind` with attributes a, from the language's table for the kind:
   a record [A, then rows of A attributes and a height], A <= CLARUS_LAW_ATTRS, the most specific
   rows first, CLARUS_LAW_ANY matching anything. The first row that matches answers, and a row whose
   height is CLARUS_LAW_TREES answers that the trees decide. */
#ifdef CLARUS_RULE_VM
_Static_assert(CLARUS_LAW_TREES == CLARUS_MATCH_DEFER, "fallback code");
_Static_assert(CLARUS_LAW_ATTRS >= CLARUS_MATCH_FIELDS && CLARUS_LAW_TATTRS >= CLARUS_MATCH_FIELDS,
               "attribute arrays must cover the largest match layout");
#endif

int clarus_pitch_law_height(const clarus_langdata *L, const clarus_pitch_law_target *t, int32_t *h)
{
    static const int32_t zero[CLARUS_FEAT_MAX];
    const clarus_clm *m;
    const int16_t *rec, *a;
    int o, width = 0, na, kind;

    if (L == NULL || t == NULL || h == NULL || t->kind < 0 || t->kind >= CLARUS_LAW_KINDS)
        return CLARUS_E_ARG;
    kind = t->kind;
    if (!L->has_model[CLARUS_MODEL_PITCH])
        return CLARUS_E_DATA;
    m = &L->model[CLARUS_MODEL_PITCH];
    if ((o = clarus_clm_find(m, kind_tables[kind])) < 0)
        return CLARUS_E_DATA;
#ifdef CLARUS_RULE_VM
    clarus_match program;
    if (clarus_clm_program(m, o, false, &program)) {
        a = program.code[0] == CLARUS_LAW_ATTRS_V1 ? t->v1 : t->attr;
        int32_t v = clarus_match_run(&program, a, NULL);
        if (v == CLARUS_LAW_TREES)
            return CLARUS_E_DATA;
        *h = v;
        return CLARUS_E_OK;
    }
#endif
    if ((rec = clarus_clm_record(m, o, zero, &width, NULL)) == NULL || width < 1 ||
        rec[0] < 1 || rec[0] > CLARUS_LAW_ATTRS)
        return CLARUS_E_DATA;
    na = rec[0];
    a = na == CLARUS_LAW_ATTRS_V1 ? t->v1 : t->attr;      /* the table says its layout */
    for (int r = 1; r + na < width; r += na + 1) {
        int k = 0;

        while (k < na && (rec[r + k] == CLARUS_LAW_ANY || rec[r + k] == a[k]))
            k++;
        if (k == na) {
            if (rec[r + na] == CLARUS_LAW_TREES)
                return CLARUS_E_DATA;              /* there the trees decide */
            *h = rec[r + na];
            return CLARUS_E_OK;
        }
    }
    return CLARUS_E_DATA;
}

int clarus_pitch_law_layout(const clarus_langdata *L)
{
    static const int32_t zero[CLARUS_FEAT_MAX];
    const clarus_clm *m;
    const int16_t *rec;
    int o, width = 0;

    if (L == NULL || !L->has_model[CLARUS_MODEL_PITCH])
        return 0;
    m = &L->model[CLARUS_MODEL_PITCH];
    for (int i = 0; i < CLARUS_LAW_KINDS; i++) {
        int k = i == 0 ? CLARUS_LAW_L : i == CLARUS_LAW_L ? 0 : i;      /* the low's table first */

        if ((o = clarus_clm_find(m, kind_tables[k])) < 0)
            continue;
#ifdef CLARUS_RULE_VM
        clarus_match program;
        if (clarus_clm_program(m, o, false, &program))
            return program.code[0];
#endif
        if ((rec = clarus_clm_record(m, o, zero, &width, NULL)) != NULL && width >= 1)
            return rec[0];
    }
    return 0;
}

/* ---- times ----------------------------------------------------------------------------------- */

/* The syllables of the phrase around S that a time is reckoned on (CLARUS_LAW_SPANS). */
enum { TA_S, TA_PREV, TA_NEXT, TA_NEXT2, TA_FIRST, TA_LAST, TA_WORDLAST, TA_NEXTWORD, TA_N };

static bool is_glide_or_l(const clarus_langdata *L, const clarus_seg *g)
{
    uint32_t f, c = sound_klass(L, g, &f);

    return c == CLARUS_CL_GLIDE || (c == CLARUS_CL_LIQUID && (f & CLARUS_FT_LATERAL));
}

/* The timing attributes of a target (pitch.h clarus_pitch_law_target.tattr). */
static void germanic_attrs(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t S,
                           int wi, int kind, int16_t *t);

static void time_attrs(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t S, int wi,
                       int kind, int16_t *t)
{
    const lword *w = &ph->w[wi];
    const clarus_phrase *pp = &s->phrase[ph->p];
    int32_t after = w->y0 + w->ny - 1 - S, before = S - w->y0, nb = sounds_before_vowel(L, s, S);

    memset(t, 0, CLARUS_LAW_TATTRS * sizeof *t);
    /* t[0] rank and t[1] count of an end target: clarus_pitch_law_align fills them in */
    /* t[2], an end target's slot: put fills it in */
    t[3] = pp->nuclear;
    t[4] = pp->type;
    t[5] = closed(L, s, S);
    t[6] = after == 0;
    t[7] = (int16_t)(after >= 2 ? 2 : after);
    t[8] = (int16_t)(before >= 2 ? 2 : before);
    t[9] = (int16_t)(nb >= 2 ? 2 : nb);
    t[10] = S - 1 >= ph->first_y ? onset_class(L, s, S - 1) : 6;
    t[11] = S == ph->last_y;
    /* Phrase-final vs. word-final closure */
    t[12] = kind <= CLARUS_LAW_EARLY || kind == CLARUS_LAW_END ? closed(L, s, ph->last_y)
                                                          : closed(L, s, w->y0 + w->ny - 1);
    t[13] = closed(L, s, ph->first_y);
    /* Openings check initial stress on multi-syllable first words; others check next-word vowel
       onset. */
    if (kind <= CLARUS_LAW_EARLY)
        t[14] = ph->w[0].ys == ph->w[0].y0 && ph->w[0].ny >= 2;
    else
        t[14] = wi + 1 < ph->nw && onset_class(L, s, ph->w[wi + 1].y0) == 0;
    /* Pre-vocalic glide or /l/ in the preceding syllable */
    if (S - 1 >= ph->first_y) {
        int32_t k = sounds_before_vowel(L, s, S - 1);

        t[15] = k > 0 && is_glide_or_l(L, &s->seg[s->syl[S - 1].seg0 + (uint32_t)k - 1]);
    }
    if (kind == CLARUS_LAW_END)
        t[7] = (int16_t)(ph->last_y - S >= 3 ? 3 : ph->last_y - S);   /* after, in the phrase */
    germanic_attrs(L, s, ph, S, wi, kind, t);
}

static void span_none(int32_t *sp)
{
    sp[0] = sp[1] = -1;
}

static void span_set(int32_t *sp, int32_t a, int32_t b)
{
    sp[0] = a;
    sp[1] = b >= a ? b : a;
}

/* The first vowel segment of syllable y, or -1. */
static int32_t vowel_seg(const clarus_langdata *L, const clarus_stretch *s, int32_t y)
{
    const clarus_syl *sy = &s->syl[y];

    for (uint32_t g = sy->seg0; g < sy->seg0 + sy->nseg && g < s->nseg; g++)
        if (seg_vowel(L, &s->seg[g]))
            return (int32_t)g;
    return -1;
}

static bool settled(const clarus_seg *q, int what);

/* Does a pause (or the stretch's start) come just before segment g? */
static bool pause_before(const clarus_stretch *s, uint32_t g)
{
    return g == 0 || s->seg[g - 1].kind != CLARUS_SEG_PHONE;
}

/* Start timestamp of segment g (derived from previous segment's end when already settled). */
static int32_t seg_start(const clarus_stretch *s, uint32_t g)
{
    const clarus_seg *p = g > 0 ? &s->seg[g - 1] : NULL;

    if (p != NULL && (p->timed & CLARUS_SEG_DUR_SET))
        return p->start + p->dur;
    return s->seg[g].start;
}

/* Is segment g a nasalised vowel? */
static bool seg_nasal_vowel(const clarus_langdata *L, const clarus_seg *g)
{
    uint32_t f;

    return is_vowel(sound_klass(L, g, &f)) && (f & CLARUS_FT_NASALISED) != 0;
}

static void vowel_span_as(const clarus_langdata *L, const clarus_stretch *s, int32_t y, bool over_glide,
                          bool over_nasal, int32_t *sp);

/* Base vowel span of syllable y (includes trailing glide, excludes trailing nasal). */
static void vowel_span(const clarus_langdata *L, const clarus_stretch *s, int32_t y, int32_t *sp)
{
    vowel_span_as(L, s, y, true, false, sp);
}

/* Parameterised vowel span of syllable y: `over_glide` extends over a same-syllable glide;
   `over_nasal` extends over a nasal directly following a nasalised vowel. */
static void vowel_span_as(const clarus_langdata *L, const clarus_stretch *s, int32_t y, bool over_glide,
                          bool over_nasal, int32_t *sp)
{
    int32_t v = vowel_seg(L, s, y), a, b;
    const clarus_seg *g, *n;
    uint32_t e;

    if (v < 0) {
        span_none(sp);
        return;
    }
    g = &s->seg[v];
    if (!settled(g, 0)) {
        span_none(sp);
        return;
    }
    a = seg_start(s, (uint32_t)v);
    if (g->lead <= 1 && pause_before(s, (uint32_t)v))
        a += g->lead;                   /* exclude 1 ms post-pause / stretch-start lead */
    else if (g->fold > 0)
        a += g->fold;
    else if (v > 0 && s->seg[v - 1].kind == CLARUS_SEG_PHONE && seg_vowel(L, &s->seg[v - 1]))
        a += g->lead / 2;
    /* the end: at the sound after the vowel, or after a glide that follows it in its syllable, or
       after a nasal that follows a nasalised vowel (the settings) */
    e = (uint32_t)v;
    if (over_glide && e + 1 < s->nseg && s->seg[e + 1].kind == CLARUS_SEG_PHONE &&
        s->seg[e + 1].syl == s->seg[e].syl && sound_klass(L, &s->seg[e + 1], &(uint32_t){ 0 }) == CLARUS_CL_GLIDE)
        e++;
    if (over_nasal && seg_nasal_vowel(L, g) && e + 1 < s->nseg && s->seg[e + 1].kind == CLARUS_SEG_PHONE &&
        sound_klass(L, &s->seg[e + 1], &(uint32_t){ 0 }) == CLARUS_CL_NASAL)
        e++;
    if (!settled(&s->seg[e], 0)) {
        span_none(sp);
        return;
    }
    if (e + 1 >= s->nseg || s->seg[e + 1].kind != CLARUS_SEG_PHONE) {
        b = seg_start(s, e) + s->seg[e].dur;
    } else {
        n = &s->seg[e + 1];
        if (!settled(n, n->fold > 0 || seg_vowel(L, n) ? 2 : 3)) {
            span_none(sp);
            return;
        }
        b = seg_start(s, e + 1);
        if (n->fold > 0)
            b += n->fold;
        else if (seg_vowel(L, n))
            b += n->lead / 2;
        else
            b += n->lead;
    }
    span_set(sp, a, b);
}

/* Are segment g's lead (what = 2, 3; its division with it) or its whole timing settled? A span on
   a segment the engine has not timed yet is no span. */
static bool settled(const clarus_seg *q, int what)
{
    unsigned need = what >= 2 ? CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL
                              : CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET;

    return (q->timed & need) == need;
}

static void seg_span(const clarus_stretch *s, int64_t g, int what, int32_t *sp)
{
    const clarus_seg *q;

    if (g < 0 || (uint64_t)g >= s->nseg || s->seg[g].kind != CLARUS_SEG_PHONE || !settled(&s->seg[g], what)) {
        span_none(sp);
        return;
    }
    q = &s->seg[g];
    int32_t st = seg_start(s, (uint32_t)g);
    switch (what) {
    case 0: span_set(sp, st + q->lead, st + q->dur); break;                 /* own span */
    case 1: span_set(sp, st, st + q->dur); break;                           /* whole segment */
    case 2: span_set(sp, st, st + (q->fold > 0 ? q->fold : q->lead)); break;   /* lead, or its first piece */
    default: span_set(sp, st, st + q->lead); break;                         /* the whole lead */
    }
}

/* The anchor syllable a of target t, or -1. */
static int32_t anchor_syl(const clarus_stretch *s, const lphrase *ph, const clarus_pitch_law_target *t, int a)
{
    int32_t S = t->at_syl, y;
    const lword *w = &ph->w[t->at_word];

    switch (a) {
    case TA_S: y = S; break;
    case TA_PREV: y = S - 1; break;
    case TA_NEXT: y = S + 1; break;
    case TA_NEXT2: y = S + 2; break;
    case TA_FIRST: y = ph->first_y; break;
    case TA_LAST: y = ph->last_y; break;
    case TA_WORDLAST: y = w->y0 + w->ny - 1; break;
    default: y = t->at_word + 1 < ph->nw ? ph->w[t->at_word + 1].y0 : -1; break;
    }
    (void)s;
    return y >= ph->first_y && y <= ph->last_y ? y : -1;
}

/* ---- Germanic nuclei and pre-vowel spans ------------------------------------------------------ */

static bool seg_nasal(const clarus_langdata *L, const clarus_seg *g)
{
    uint32_t f;

    return sound_klass(L, g, &f) == CLARUS_CL_NASAL;
}

static bool seg_liquid_glide(const clarus_langdata *L, const clarus_seg *g)
{
    uint32_t f, c = sound_klass(L, g, &f);

    return c == CLARUS_CL_LIQUID || c == CLARUS_CL_GLIDE;
}

/* Obstruent: any non-vowel consonant that is not a nasal, liquid, or glide. */
static bool seg_obstruent(const clarus_langdata *L, const clarus_seg *g)
{
    return g->kind == CLARUS_SEG_PHONE && !seg_vowel(L, g) && !seg_nasal(L, g) && !seg_liquid_glide(L, g);
}

static bool seg_voiceless_stop(const clarus_langdata *L, const clarus_seg *g)
{
    uint32_t f;

    return sound_klass(L, g, &f) == CLARUS_CL_STOP && !(f & CLARUS_FT_VOICED);
}

/* Base vowel segment for syllable y: first vowel, else final segment. */
static int32_t vowel706(const clarus_langdata *L, const clarus_stretch *s, int32_t y)
{
    int32_t v = vowel_seg(L, s, y);

    return v >= 0 || s->syl[y].nseg == 0 ? v : (int32_t)(s->syl[y].seg0 + s->syl[y].nseg - 1);
}

/* Syllable nucleus span (German or English rules; English includes a second vowel and stops
   before a trailing vowel whose lead is split). */
static void nucleus(const clarus_langdata *L, const clarus_stretch *s, int32_t y, bool english, int32_t *sp)
{
    int32_t v = vowel706(L, s, y), a, b;
    uint32_t e, end = s->syl[y].seg0 + s->syl[y].nseg;
    const clarus_seg *g, *n;

    if (v < 0 || !settled(&s->seg[v], 0)) {
        span_none(sp);
        return;
    }
    g = &s->seg[v];
    a = seg_start(s, (uint32_t)v);
    if (g->onset == CLARUS_ONSET_H || g->onset == CLARUS_ONSET_GLOTTAL ||
        ((uint32_t)v == (uint32_t)s->syl[y].seg0 + 1u && seg_voiceless_stop(L, &s->seg[v - 1])) ||
        (g->lead <= 1 && pause_before(s, (uint32_t)v)))
        a += g->lead;                   /* the lead left out */
    else if (g->fold > 0)
        a += g->fold;
    /* the nasals, liquids and glides after the vowel in its syllable, and in English a second
       vowel, belong to the nucleus */
    e = (uint32_t)v;
    while (e + 1 < end && e + 1 < s->nseg && (seg_nasal(L, &s->seg[e + 1]) || seg_liquid_glide(L, &s->seg[e + 1]) ||
                                              (english && seg_vowel(L, &s->seg[e + 1]))))
        e++;
    if (!settled(&s->seg[e], 0)) {
        span_none(sp);
        return;
    }
    if (e + 1 >= s->nseg || s->seg[e + 1].kind != CLARUS_SEG_PHONE) {
        b = seg_start(s, e) + s->seg[e].dur;
    } else {
        n = &s->seg[e + 1];
        if (!settled(n, 2)) {
            span_none(sp);
            return;
        }
        b = seg_start(s, e + 1);
        if (e > (uint32_t)v && seg_nasal(L, &s->seg[e]))
            ;                           /* a nasal last: the next segment's lead is left out */
        else if (english && e > (uint32_t)v && seg_liquid_glide(L, &s->seg[e]) && seg_vowel(L, n) &&
                 n->fold == 0)
            ;                           /* trailing vowel with single-piece lead included */
        else if (seg_vowel(L, n) && (n->onset == CLARUS_ONSET_H || n->onset == CLARUS_ONSET_GLOTTAL || n->fold == 0))
            ;
        else
            b += n->fold > 0 ? n->fold : n->lead;
    }
    span_set(sp, a, b);
}

/* Pre-nuclear low anchor sound for stressed syllable S: German selects the segment directly before
   the vowel; US skips trailing syllable-initial liquids/glides back to the last non-liquid/
   non-glide (falling back to the first consonant or preceding phrase segment). Returns -1 if none. */
static int64_t low_sound(const clarus_langdata *L, const clarus_stretch *s, int32_t S, bool us)
{
    int32_t v = vowel706(L, s, S), nb;
    const clarus_syl *sy = &s->syl[S];

    if (v <= 0)
        return -1;
    nb = v - (int32_t)sy->seg0;
    if (us && nb > 0) {
        for (int32_t g = v - 1; g >= (int32_t)sy->seg0; g--)
            if (!seg_liquid_glide(L, &s->seg[g]))
                return g;
        return sy->seg0;
    }
    return s->seg[v - 1].kind == CLARUS_SEG_PHONE ? v - 1 : -1;
}

/* The menu of sounds by rule (CLARUS_LAW_SPAN_MENU, src/model/pitch.h): a sound before S's first
   vowel, chosen by four settings that belong to no one language, so that the fitter, not the
   code, says which rule a language's low takes. The window is where to look: from the vowel back
   to the start of S (0), of S's word (1), of the phrase (2), or of the phrase when two or more
   sounds stand before S's vowel and of S otherwise (3); a window ends early at a vowel or a pause.
   What to pass over: nothing (0); liquids and glides (1); nasals, liquids and glides (2). Which
   to take: the first sound left in the window (0) or the last (1). When every sound is passed
   over: the last one the scan reached (0) or S's first sound (1). An empty window gives none,
   except S's own (0), which then takes the sound just before the vowel. -1 where there is none. */
static int64_t menu_sound(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t S,
                          int wi, int win, int skip, int pick, int fall)
{
    const clarus_syl *sy = &s->syl[S];
    int32_t v = vowel_seg(L, s, S), from, g, step, end;

    if (v < 0)
        return -1;
    switch (win) {
    case 0:  from = (int32_t)sy->seg0; break;
    case 1:  from = (int32_t)s->syl[ph->w[wi].y0].seg0; break;
    case 2:  from = (int32_t)s->syl[ph->first_y].seg0; break;
    default: from = sounds_before_vowel(L, s, S) >= 2 ? (int32_t)s->syl[ph->first_y].seg0 : (int32_t)sy->seg0; break;
    }
    for (g = v - 1; g >= from; g--)
        if (seg_vowel(L, &s->seg[g]) || s->seg[g].kind != CLARUS_SEG_PHONE) {
            from = g + 1;
            break;
        }
    if (from >= v)
        return win == 0 && v > 0 && s->seg[v - 1].kind == CLARUS_SEG_PHONE ? v - 1 : -1;
    step = pick == 0 ? 1 : -1;
    g = pick == 0 ? from : v - 1;
    end = pick == 0 ? v - 1 : from;
    for (;; g += step) {
        uint32_t f, c = sound_klass(L, &s->seg[g], &f);
        bool over = (skip >= 1 && (c == CLARUS_CL_LIQUID || c == CLARUS_CL_GLIDE)) || (skip == 2 && c == CLARUS_CL_NASAL);

        if (!over)
            return g;
        if (g == end)
            break;
    }
    if (fall == 0)
        return end;
    return sy->seg0 < (uint32_t)v ? (int64_t)sy->seg0 : -1;
}

/* The first obstruent after S's vowel in S, or -1. */
static int64_t obstruent_after(const clarus_langdata *L, const clarus_stretch *s, int32_t S)
{
    int32_t v = vowel706(L, s, S);
    uint32_t end = s->syl[S].seg0 + s->syl[S].nseg;

    for (uint32_t g = v < 0 ? end : (uint32_t)v + 1; g < end && g < s->nseg; g++)
        if (seg_obstruent(L, &s->seg[g]))
            return g;
    return -1;
}

/* Classification of low anchor sound: 0 consonant, 1 vowel, 2 S's vowel with folded /h/. */
static int16_t low_sound_class(const clarus_langdata *L, const clarus_stretch *s, int32_t S, bool us)
{
    int32_t v = vowel706(L, s, S);
    int64_t g = low_sound(L, s, S, us);

    if (v >= 0 && s->seg[v].onset == CLARUS_ONSET_H)
        return 2;
    return g >= 0 && seg_vowel(L, &s->seg[g]) ? 1 : 0;
}

/* Additional timing attributes for later US English highs:
   t[24]: syllables after S in its word (clamped to 3);
   t[25]: syllables in unaccented words between S's word and next accented word (clamped to 2);
   t[26]: post-high low position (1 at syl+1, 2 at syl+2, 0 if none);
   t[27]: whether sound right before that syllable's vowel is liquid or glide;
   t[28]: pre-word accents in phrase before S's word (clamped to 2). */
static void enus_attrs(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t S,
                       int wi, int16_t *t)
{
    const lword *w = &ph->w[wi];
    int32_t after = w->y0 + w->ny - 1 - S, B = 0, next_ys = -1, y1 = S + 1, y;

    t[24] = (int16_t)(after >= 3 ? 3 : after);
    for (int k = wi + 1; k < ph->nw; k++) {
        if (ph->w[k].level >= ph->amin) {
            next_ys = ph->w[k].ys;
            break;
        }
        B += ph->w[k].ny;
    }
    t[25] = (int16_t)(B >= 2 ? 2 : B);
    for (int k = 0; k < ph->nacc && ph->acc[k] < wi; k++)
        t[28] = (int16_t)(t[28] < 2 ? t[28] + 1 : 2);
    if (y1 > ph->last_y)
        return;
    if (s->syl[y1].stress != 0 || y1 == ph->last_y || y1 + 1 == next_ys || s->syl[y1 + 1].stress == 1)
        t[26] = 1;
    else
        t[26] = 2;
    y = y1 + (t[26] == 2 ? 1 : 0);
    {
        int32_t v = vowel706(L, s, y);

        t[27] = v > (int32_t)s->syl[y].seg0 && seg_liquid_glide(L, &s->seg[v - 1]);
    }
}

/* Additional timing attributes (e.g. French):
   t[29]: next syllable is primary-stressed on a word at/above accented level;
   t[30]: previous syllable is in S's word and receives a law target;
   t[31]: S is closed (ignoring a nasal immediately after a nasalised vowel). */
static void link_time_attrs(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t S,
                            int wi, int16_t *t)
{
    const clarus_syl *sy = &s->syl[S];

    for (int k = 0; k < ph->nw; k++)
        if (ph->w[k].ys == S + 1 && ph->w[k].level >= ph->amin)
            t[29] = 1;
    if (S - 1 >= ph->w[wi].y0 && clarus_pitch_law_targets(L, s, (uint32_t)(S - 1), NULL, 0) > 0)
        t[30] = 1;
    if (sy->nseg > 0 && sy->seg0 + sy->nseg <= s->nseg) {
        uint32_t g = sy->seg0 + sy->nseg - 1;

        t[31] = !seg_vowel(L, &s->seg[g]) &&
                !(g > sy->seg0 && sound_klass(L, &s->seg[g], &(uint32_t){ 0 }) == CLARUS_CL_NASAL &&
                  seg_nasal_vowel(L, &s->seg[g - 1]));
    }
}

static void germanic_attrs(const clarus_langdata *L, const clarus_stretch *s, const lphrase *ph, int32_t S,
                           int wi, int kind, int16_t *t)
{
    int32_t v = vowel706(L, s, S);
    uint32_t end = s->syl[S].seg0 + s->syl[S].nseg, f0 = s->syl[ph->first_y].seg0;

    (void)wi;
    if (kind == CLARUS_LAW_END)
        t[16] = (int16_t)((ph->main + 1 < ph->nw ? 1 : 0) + (ph->main == 0 ? 2 : 0));
    for (uint32_t g = v < 0 ? end : (uint32_t)v + 1; g < end && g < s->nseg; g++)
        t[17] = seg_obstruent(L, &s->seg[g]) ? 2 : t[17] ? t[17] : 1;
    if (S + 1 <= ph->last_y) {
        const clarus_seg *g = &s->seg[s->syl[S + 1].seg0];

        t[18] = seg_vowel(L, g) ? 1 : seg_nasal(L, g) ? 2 : 3;
    }
    if (S + 2 <= ph->last_y) {
        uint32_t f;

        t[19] = sound_klass(L, &s->seg[s->syl[S + 2].seg0], &f) == CLARUS_CL_GLIDE;
    }
    t[20] = low_sound_class(L, s, S, false);
    t[21] = low_sound_class(L, s, S, true);
    if (f0 < s->nseg && seg_vowel(L, &s->seg[f0]))
        t[22] = s->seg[f0].onset == CLARUS_ONSET_H ? 2 : s->seg[f0].onset == CLARUS_ONSET_GLOTTAL ? 3 : 1;
    t[23] = clash(s, ph, S);
    enus_attrs(L, s, ph, S, wi, t);
    link_time_attrs(L, s, ph, S, wi, t);
}

/* clarus_pitch_law_spans with its phrase on the scratch stack (base/scratch.h). */
static int spans_with(const clarus_langdata *L, const clarus_stretch *s, const clarus_pitch_law_target *t,
                      int32_t sp[CLARUS_LAW_SPANS][2], lphrase *ph)
{

    if (L == NULL || s == NULL || t == NULL || t->at_syl < 0 || (uint32_t)t->at_syl >= s->nsyl)
        return CLARUS_E_ARG;
    for (int k = 0; k < CLARUS_LAW_SPANS; k++)
        span_none(sp[k]);
    if (!read_phrase(L, s, s->word[s->syl[t->at_syl].word].phrase, ph) || t->at_word < 0 || t->at_word >= ph->nw)
        return CLARUS_E_DATA;
    for (int a = 0; a < TA_N; a++) {
        int32_t y = anchor_syl(s, ph, t, a), v, *base = sp[a * CLARUS_LAW_SPANS_PER];
        const clarus_syl *sy;

        if (y < 0)
            continue;
        sy = &s->syl[y];
        v = vowel_seg(L, s, y);
        vowel_span(L, s, y, &base[0]);                                          /* 0 vowel span */
        seg_span(s, sy->seg0, 0, &base[2]);                                     /* 1 first sound, own */
        seg_span(s, sy->seg0, 1, &base[4]);                                     /* 2 first sound, whole */
        seg_span(s, sy->seg0, 2, &base[6]);                                     /* 3 first sound, lead */
        if (sy->nseg > 0 && !seg_vowel(L, &s->seg[sy->seg0 + sy->nseg - 1]))
            seg_span(s, sy->seg0 + sy->nseg - 1, 0, &base[8]);                  /* 4 last consonant, own */
        if (v > (int32_t)sy->seg0) {
            seg_span(s, v - 1, 0, &base[10]);                                   /* 5 sound before the vowel, own */
            seg_span(s, v - 1, 1, &base[16]);                                   /* 8 the same, whole */
        }
        if (v >= 0)
            seg_span(s, v, 1, &base[12]);                                       /* 6 the vowel, whole */
        seg_span(s, (int64_t)sy->seg0 + sy->nseg, 2, &base[14]);                /* 7 the sound after, lead */
        seg_span(s, sy->seg0, 3, &base[18]);                                    /* 9 first sound, whole lead */
    }
    for (int a = 0; a < TA_N; a++) {
        int32_t y = anchor_syl(s, ph, t, a);

        if (y < 0)
            continue;
        nucleus(L, s, y, false, sp[CLARUS_LAW_SPAN_NUC_DE + a]);
        nucleus(L, s, y, true, sp[CLARUS_LAW_SPAN_NUC_EN + a]);
    }
    {
        int64_t g = low_sound(L, s, t->at_syl, false);

        seg_span(s, g, 0, sp[CLARUS_LAW_SPAN_LOWS_DE]);
        seg_span(s, g, 1, sp[CLARUS_LAW_SPAN_LOWS_DE + 1]);
        g = low_sound(L, s, t->at_syl, true);
        seg_span(s, g, 0, sp[CLARUS_LAW_SPAN_LOWS_DE + 2]);
        seg_span(s, g, 1, sp[CLARUS_LAW_SPAN_LOWS_DE + 3]);
        seg_span(s, obstruent_after(L, s, t->at_syl), 0, sp[CLARUS_LAW_SPAN_OBS_AFTER]);
    }
    for (int m = 0; m < CLARUS_LAW_MENU_N; m++) {
        int win = m / 10, r = m % 10, skip, pick, fall;

        if (r < 2) {
            skip = 0, pick = r, fall = 0;
        } else {
            skip = 1 + (r - 2) / 4, pick = (r - 2) % 4 / 2, fall = (r - 2) % 2;
        }
        seg_span(s, menu_sound(L, s, ph, t->at_syl, t->at_word, win, skip, pick, fall), 0, sp[CLARUS_LAW_SPAN_MENU + m]);
    }
    /* Parameterised vowel-span modes per anchor: v 0 excludes both, v 1 includes post-nasalised-vowel
       nasal (French), v 2 includes both (standard vowel span also includes trailing glide). */
    for (int an = 0; an < TA_N; an++) {
        int32_t y = anchor_syl(s, ph, t, an);

        if (y < 0)
            continue;
        vowel_span_as(L, s, y, false, false, sp[CLARUS_LAW_SPAN_VS + 3 * an + 0]);
        vowel_span_as(L, s, y, false, true, sp[CLARUS_LAW_SPAN_VS + 3 * an + 1]);
        vowel_span_as(L, s, y, true, true, sp[CLARUS_LAW_SPAN_VS + 3 * an + 2]);
    }
    /* the own span of the phrase's last segment, whatever sound it is */
    {
        const clarus_syl *ly = &s->syl[ph->last_y];

        if (ly->nseg > 0)
            seg_span(s, (int64_t)ly->seg0 + ly->nseg - 1, 0, sp[CLARUS_LAW_SPAN_LASTSEG]);
    }
    return CLARUS_E_OK;
}

int clarus_pitch_law_spans(const clarus_langdata *L, const clarus_stretch *s, const clarus_pitch_law_target *t,
                        int32_t sp[CLARUS_LAW_SPANS][2])
{
    size_t mark = clarus_scratch_mark();
    lphrase *ph = CLARUS_SCRATCH_NEW(lphrase, 1);
    int rc = ph != NULL ? spans_with(L, s, t, sp, ph) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* The spans clarus_pitch_law_time reads, on the scratch stack (base/scratch.h). */
struct time_tmp {
    int32_t sp[CLARUS_LAW_SPANS][2];
};

/* The time `share` per cent of the way through span `span` of target t: 0 and *ms, or
   CLARUS_E_DATA when the span is not there (CLARUS_E_NOMEM when the scratch stack is full). */
static int time_in_span(const clarus_langdata *L, const clarus_stretch *s, const clarus_pitch_law_target *t,
                        int span, int share, clarus_ms *ms)
{
    size_t mark = clarus_scratch_mark();
    struct time_tmp *tmp = CLARUS_SCRATCH_NEW(struct time_tmp, 1);
    int rc = CLARUS_E_NOMEM;

    if (tmp != NULL) {
        int32_t (*sp)[2] = tmp->sp;

        if (clarus_pitch_law_spans(L, s, t, sp) != CLARUS_E_OK || sp[span][0] < 0) {
            rc = CLARUS_E_DATA;
        } else {
            *ms = sp[span][0] + (clarus_ms)clarus_sdiv64((int64_t)(sp[span][1] - sp[span][0]) * share, 100);
            rc = CLARUS_E_OK;
        }
    }
    clarus_scratch_release(mark);
    return rc;
}

/* The time of target t from the language's time table for its kind: 0 and *ms, or CLARUS_E_DATA when
   there is no table, no row matches, the row says the trees decide, or its span is not there. A
   row is [16 attributes, span, share]; the time is A + floor((B - A) share / 100). */
int clarus_pitch_law_time(const clarus_langdata *L, const clarus_stretch *s, const clarus_pitch_law_target *t, clarus_ms *ms)
{
    static const int32_t zero[CLARUS_FEAT_MAX];
    char name[24];
    const clarus_clm *m;
    const int16_t *rec;
    int o, width = 0, na;

    if (L == NULL || s == NULL || t == NULL || ms == NULL || t->kind < 0 || t->kind >= CLARUS_LAW_KINDS)
        return CLARUS_E_ARG;
    if (!L->has_model[CLARUS_MODEL_PITCH])
        return CLARUS_E_DATA;
    m = &L->model[CLARUS_MODEL_PITCH];
    snprintf(name, sizeof name, "time-%s", kind_tables[t->kind] + 4);
    if ((o = clarus_clm_find(m, name)) < 0)
        return CLARUS_E_DATA;
#ifdef CLARUS_RULE_VM
    clarus_match program;
    if (clarus_clm_program(m, o, true, &program)) {
        int32_t result = clarus_match_run(&program, t->tattr, NULL);
        if (result == CLARUS_LAW_TREES || (result & 255) >= CLARUS_LAW_SPANS)
            return CLARUS_E_DATA;
        return time_in_span(L, s, t, result & 255, result >> 8, ms);
    }
#endif
    if ((rec = clarus_clm_record(m, o, zero, &width, NULL)) == NULL ||
        width < 1 || rec[0] < 1 || rec[0] > CLARUS_LAW_TATTRS)
        return CLARUS_E_DATA;
    na = rec[0];
    for (int r = 1; r + na + 1 < width; r += na + 2) {
        int k = 0;

        while (k < na && (rec[r + k] == CLARUS_LAW_ANY || rec[r + k] == t->tattr[k]))
            k++;
        if (k == na) {
            int span = rec[r + na], share = rec[r + na + 1];

            if (span == CLARUS_LAW_TREES || span < 0 || span >= CLARUS_LAW_SPANS || share < 0 || share > 100)
                return CLARUS_E_DATA;
            return time_in_span(L, s, t, span, share, ms);
        }
    }
    return CLARUS_E_DATA;
}
