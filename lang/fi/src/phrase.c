/*
 * lang/fi/src/phrase.c -- Finnish phrase-level prosody: phrase types and word accent levels.
 *
 * Uses closed-class tags from table/func (Iso suomen kielioppi; Karlsson 2018):
 *   - each closed class maps to weak, unaccented, or accented as listed in class_names;
 *   - nuclear accent lands on the last accentable word of the phrase (or the final word if none);
 *   - post-nuclear closed-class words and pre-nuclear accented words immediately before the nucleus
 *     step down to unaccented; hyphenated second parts stay unaccented; emphasis controls override.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fi.h"
#include "lang/langdata.h"
#include "pack/schema.h"

/* ---- the closed classes --------------------------------------------------------------------------- */

typedef enum {
    FC_CONTENT = 0, FC_PERS, FC_PERS_GEN, FC_DEM_NEAR, FC_DEM_FAR, FC_DEM_SE, FC_OLLA, FC_NEG, FC_REL,
    FC_CONJ_COORD, FC_CONJ_SUB, FC_N
} fi_class;

/* Closed-class accent properties for table/func tags (default level and nuclear eligibility). */
enum { LV_WEAK = 0, LV_ZERO, LV_ONE, LV_NUC };

static const struct { const char *name; fi_class cls; uint8_t level; bool nuclear; } class_names[] = {
    { "pers", FC_PERS, LV_WEAK, false }, { "pers-gen", FC_PERS_GEN, LV_ZERO, true },
    { "dem-near", FC_DEM_NEAR, LV_WEAK, false }, { "dem-far", FC_DEM_FAR, LV_ZERO, false },
    { "dem-se", FC_DEM_SE, LV_WEAK, false }, { "olla", FC_OLLA, LV_ZERO, false },
    { "neg", FC_NEG, LV_ZERO, false }, { "rel", FC_REL, LV_ZERO, true },
    { "conj-coord", FC_CONJ_COORD, LV_WEAK, false }, { "conj-sub", FC_CONJ_SUB, LV_ZERO, false }
};

static fi_class class_lookup(const clarus_langdata *d, const uint8_t *w, size_t n)
{
    size_t size, len = 0;
    const clarus_pk_table *t = fi_table(d, "func", &size);
    const uint8_t *c;
    int row;

    if (t == NULL || n == 0 || (row = clarus_pk_table_find(t, size, w, n)) < 0)
        return FC_CONTENT;
    c = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    if (c == NULL)
        return FC_CONTENT;
    for (unsigned i = 0; i < sizeof class_names / sizeof class_names[0]; i++)
        if (strlen(class_names[i].name) == len && memcmp(class_names[i].name, c, len) == 0)
            return class_names[i].cls;
    return FC_CONTENT;
}

static unsigned class_index(fi_class c)
{
    for (unsigned i = 0; i < sizeof class_names / sizeof class_names[0]; i++)
        if (class_names[i].cls == c)
            return i;
    return 0;
}

/* Forms of `olla` with an enclitic particle (-ko/-kö, -pa/-pä) stay in FC_OLLA; other words with
   clitics are treated as focused content words. */
static fi_class class_of(const clarus_langdata *d, const uint8_t *w, size_t n)
{
    static const char *const clitics[] = { "ko", "k\xF6", "pa", "p\xE4" };
    fi_class c;

    if (!fi_conv(3))
        return FC_CONTENT;
    if ((c = class_lookup(d, w, n)) != FC_CONTENT)
        return c;
    if (!fi_conv(8))
        return FC_CONTENT;
    for (unsigned i = 0; i < sizeof clitics / sizeof clitics[0]; i++) {
        size_t k = strlen(clitics[i]);

        if (n > k + 1 && memcmp(w + n - k, clitics[i], k) == 0) {
            c = class_lookup(d, w, n - k);
            if (c == FC_OLLA)
                return FC_OLLA;
        }
    }
    return FC_CONTENT;
}

/* ---- the plan's numbers, by name -------------------------------------------------------------------- */

typedef struct codes {
    int32_t acc_weak, acc_zero, acc_one, acc_nuc, acc_heavy, acc_vheavy;
    int32_t wt_plain, wt_rise, wt_after;
    int32_t ws_none, ws_step;
    int32_t we_none, we_emph, we_vheavy;
    int32_t wbrk;
    int32_t pt_statement, pt_comma, pt_semicolon, pt_question, pt_dquestion, pt_excl, pt_dexcl;
    int32_t pn_plain, pn_lifted, pp_low, pp_high, pb_low, pb_rising, pbk_phrase, pbk_sentence;
} codes;

static int get_codes(const clarus_langdata *d, codes *c)
{
    static const struct { const char *col, *name; size_t off; } map[] = {
        { "w_accent", "weak", offsetof(codes, acc_weak) }, { "w_accent", "unaccented", offsetof(codes, acc_zero) },
        { "w_accent", "accented", offsetof(codes, acc_one) }, { "w_accent", "nuclear", offsetof(codes, acc_nuc) },
        { "w_accent", "heavy", offsetof(codes, acc_heavy) }, { "w_accent", "very-heavy", offsetof(codes, acc_vheavy) },
        { "w_type", "plain", offsetof(codes, wt_plain) }, { "w_type", "rise", offsetof(codes, wt_rise) },
        { "w_type", "after-heavy", offsetof(codes, wt_after) },
        { "w_step", "none", offsetof(codes, ws_none) }, { "w_step", "stepped", offsetof(codes, ws_step) },
        { "w_emph", "none", offsetof(codes, we_none) }, { "w_emph", "emphasis", offsetof(codes, we_emph) },
        { "w_emph", "very-heavy", offsetof(codes, we_vheavy) }, { "w_break", "none", offsetof(codes, wbrk) },
        { "p_type", "statement", offsetof(codes, pt_statement) }, { "p_type", "comma", offsetof(codes, pt_comma) },
        { "p_type", "semicolon", offsetof(codes, pt_semicolon) }, { "p_type", "question", offsetof(codes, pt_question) },
        { "p_type", "double-question", offsetof(codes, pt_dquestion) }, { "p_type", "exclamation", offsetof(codes, pt_excl) },
        { "p_type", "double-exclam", offsetof(codes, pt_dexcl) },
        { "p_nuclear", "plain", offsetof(codes, pn_plain) }, { "p_nuclear", "lifted", offsetof(codes, pn_lifted) },
        { "p_phrase", "low", offsetof(codes, pp_low) }, { "p_phrase", "high", offsetof(codes, pp_high) },
        { "p_boundary", "low", offsetof(codes, pb_low) }, { "p_boundary", "rising", offsetof(codes, pb_rising) },
        { "p_break", "phrase", offsetof(codes, pbk_phrase) }, { "p_break", "sentence", offsetof(codes, pbk_sentence) }
    };

    for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++)
        if (clarus_langdata_code(d, map[i].col, map[i].name, (int32_t *)(void *)((char *)c + map[i].off)) != 0)
            return CLARUS_E_DATA;
    return 0;
}

/* ---- the kind of a phrase from its mark ----------------------------------------------------------------- */

typedef enum { PK_STATEMENT = 0, PK_COMMA, PK_SEMI, PK_ELLIPSIS, PK_QUESTION, PK_DQUESTION, PK_EXCL, PK_DEXCL } phrase_kind;

static phrase_kind kind_of(const clarus_stretch *u, uint32_t last)
{
    const uint8_t *m = u->word[last].after;
    size_t n = strlen((const char *)m);
    bool q = false, x = false;

    if (n == 0) {
        for (uint32_t b = 0; b < u->nbrk; b++)
            if (u->brk[b].after_word == last) {
                if (u->brk[b].kind == CLARUS_BK_SEMICOLON)
                    return PK_SEMI;
                if (u->brk[b].kind == CLARUS_BK_COMMA)
                    return PK_COMMA;
            }
        return PK_STATEMENT;
    }
    for (size_t i = 0; i < n; i++) {
        q = q || m[i] == '?';
        x = x || m[i] == '!';
    }
    if (q && x)
        return PK_DQUESTION;
    if (q)
        return n >= 2 && m[0] == '?' && m[1] == '?' ? PK_DQUESTION : PK_QUESTION;
    if (x)
        return n >= 2 && m[0] == '!' && m[1] == '!' ? PK_DEXCL : PK_EXCL;
    if (m[0] == ',')
        return PK_COMMA;
    if (m[0] == ';')
        return PK_SEMI;
    if (strstr((const char *)m, "...") != NULL)
        return PK_ELLIPSIS;
    return PK_STATEMENT;
}

/* ---- the levels of a phrase --------------------------------------------------------------------------- */

typedef struct pw {
    const uint8_t *s;
    size_t   n;
    fi_class cls;
    uint8_t  skip;          /* the second part of a hyphenated word: counts with the first */
    uint8_t  name;          /* a capitalised word that does not begin the unit                */
    uint8_t  cap0;          /* a capitalised word that begins the unit                        */
    uint8_t  mid;           /* a word inside a number said in several words                   */
    uint8_t  num;           /* a word of a number                                             */
    int8_t   emph;          /* an emphasis annotation's level, or -2 for none                   */
    uint8_t  lv;            /* LV_* */
} pw;

/* Can this class take the nuclear accent at the end of a phrase? A class that cannot leaves it to the
   word before (class_names). */
static bool can_take(fi_class c)
{
    return c == FC_CONTENT || class_names[class_index(c)].nuclear;
}

static uint8_t class_level(fi_class c)
{
    return c == FC_CONTENT ? LV_ONE : class_names[class_index(c)].level;
}

static void levels(pw *w, uint32_t n)
{
    int nuc = -1;

    for (int i = (int)n - 1; i >= 0; i--) {
        if (w[i].skip)
            continue;
        if (can_take(w[i].cls) || w[i].emph >= 0) {
            nuc = i;
            break;
        }
    }
    if (nuc < 0)
        for (int i = (int)n - 1; i >= 0; i--)
            if (!w[i].skip) {
                nuc = i;
                break;
            }
    if (nuc < 0)
        return;
    for (uint32_t i = 0; i < n; i++) {
        if (w[i].skip) {
            w[i].lv = LV_ZERO;
            continue;
        }
        w[i].lv = class_level(w[i].cls);
        if (w[i].name)
            w[i].lv = LV_ONE;
        if (w[i].mid)
            w[i].lv = LV_ZERO;
        if ((int)i > nuc && w[i].cls != FC_CONTENT && !can_take(w[i].cls))
            w[i].lv = LV_ZERO;          /* post-nuclear pronoun deaccents */
    }
    w[nuc].lv = LV_NUC;
    /* Deaccent an immediately pre-nuclear content word when preceded by another accented word,
       at phrase start with >= 3 syllables, or after a weak word when ending in -t. */
    {
        int p = nuc - 1;

        while (p >= 0 && w[p].skip)
            p--;
        if (fi_conv(2) && p >= 0 && w[p].lv == LV_ONE && w[p].cls == FC_CONTENT && !w[p].name && !w[p].num) {
            int q = p - 1;

            while (q >= 0 && w[q].skip)
                q--;
            if (q >= 0 && w[q].lv == LV_ONE)
                w[p].lv = LV_ZERO;
            else if (q < 0 && fi_nsyl(w[p].s, w[p].n, 0) >= 3)
                w[p].lv = LV_ZERO;
            else if (q >= 0 && w[q].lv != LV_ONE && w[p].n > 1 && w[p].s[w[p].n - 1] == 't')
                w[p].lv = LV_ZERO;
        }
    }
}

/* ---- the emphasis that governs a word -------------------------------------------------------------- */

static int8_t emphasis_of(const clarus_stretch *u, uint32_t w)
{
    int8_t e = -2;
    const clarus_word *x = &u->word[w];

    for (uint32_t i = 0; i < x->nctl && (uint32_t)x->ctl0 + i < u->nctl; i++) {
        const clarus_ctl *c = &u->ctl[x->ctl0 + i];

        if (c->kind == CLARUS_C_EMPHASIS && c->value >= -1 && c->value <= 4)
            e = (int8_t)c->value;
    }
    return e;
}

int fi_phrase(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const fi_unit *un = fi_unit_of(fe);
    clarus_arena *a = clarus_front_arena(fe);
    codes c;
    pw *w;
    int rc;

    if (u == NULL || d == NULL || a == NULL)
        return CLARUS_E_ARG;
    if (u->nword == 0)
        return 0;
    if ((rc = get_codes(d, &c)) != 0)
        return rc;
    w = clarus_arena_alloc(a, sizeof *w * u->nword, _Alignof(pw));
    if (w == NULL)
        return CLARUS_E_NOMEM;
    memset(w, 0, sizeof *w * u->nword);
    for (uint32_t i = 0; i < u->nword; i++) {
        const uint8_t *s = NULL;
        size_t n = 0;
        bool cap = false;

        if (clarus_front_word_text(fe, i, &s, &n, &cap) != 0) {
            n = 0;
            cap = false;
        }
        w[i].s = s;
        w[i].n = n;
        w[i].cls = class_of(d, s, n);
        w[i].skip = un != NULL && i < FI_MAX_WORDS && (un->flags[i] & FI_WF_HYPHEN2) != 0;
        w[i].name = cap && i != 0;
        w[i].cap0 = cap && i == 0;
        w[i].emph = emphasis_of(u, i);
        w[i].num = un != NULL && i < FI_MAX_WORDS && (un->flags[i] & FI_WF_NUMBER) != 0;
        w[i].mid = un != NULL && i < FI_MAX_WORDS && (un->flags[i] & (FI_WF_NUMBER | FI_WF_SPELL)) != 0 &&
                   (un->flags[i] & (FI_WF_NUM_FIRST | FI_WF_NUM_LAST)) == 0;
    }
    for (uint32_t k = 0; k < u->nphrase; k++) {
        clarus_phrase *ph = &u->phrase[k];
        uint32_t w0 = ph->word0, n = ph->nword, last;
        phrase_kind pk;
        bool after_heavy = false;

        if (n == 0 || w0 + n > u->nword)
            return CLARUS_E_INTERNAL;
        last = w0 + n - 1;
        levels(w + w0, n);
        pk = kind_of(u, last);
        ph->type = (int16_t)(pk == PK_STATEMENT ? c.pt_statement : pk == PK_COMMA || pk == PK_ELLIPSIS ? c.pt_comma :
                             pk == PK_SEMI ? c.pt_semicolon : pk == PK_QUESTION ? c.pt_question :
                             pk == PK_DQUESTION ? c.pt_dquestion : pk == PK_EXCL ? c.pt_excl : c.pt_dexcl);
        ph->nuclear = (int16_t)(pk == PK_COMMA || pk == PK_ELLIPSIS || pk == PK_EXCL || pk == PK_DEXCL ? c.pn_lifted : c.pn_plain);
        ph->tone = (int16_t)(pk == PK_COMMA ? c.pp_high : c.pp_low);
        ph->boundary = (int16_t)(pk == PK_ELLIPSIS ? c.pb_rising : c.pb_low);
        ph->brk = (int16_t)(pk == PK_COMMA || pk == PK_SEMI || pk == PK_ELLIPSIS ? c.pbk_phrase : c.pbk_sentence);
        for (uint32_t i = w0; i < w0 + n; i++) {
            clarus_word *x = &u->word[i];
            int8_t em = w[i].emph;
            int32_t acc;

            switch (w[i].lv) {
            case LV_WEAK: acc = c.acc_weak; break;
            case LV_ZERO: acc = c.acc_zero; break;
            case LV_ONE:  acc = c.acc_one; break;
            default:      acc = c.acc_nuc; break;
            }
            x->type = (int16_t)c.wt_plain;
            x->step = (int16_t)c.ws_none;
            x->emph = (int16_t)c.we_none;
            x->brk = (int16_t)c.wbrk;
            x->level = (int8_t)(w[i].lv == LV_WEAK ? -1 : w[i].lv == LV_ZERO ? 0 : w[i].lv == LV_ONE ? 1 : 2);
            if (em != -2 && em != 2) {
                x->emph = (int16_t)(em == 4 ? c.we_vheavy : c.we_emph);
                if (em == -1) { acc = c.acc_weak; x->level = -1; }
                else if (em == 0) { acc = c.acc_zero; x->level = 0; }
                else if (em == 1) { acc = c.acc_one; x->level = 1; }
                else if (em == 3) { acc = c.acc_heavy; x->level = 3; x->step = (int16_t)c.ws_step; }
                else { acc = c.acc_vheavy; x->level = 4; x->step = (int16_t)c.ws_step; x->type = (int16_t)c.wt_rise; }
            }
            /* Rising word-accent type on nuclear words of comma/exclamation phrases, sentence-internal
               capitalized words, and capitalized weak sentence-initial words. */
            if (em == -2 && w[i].lv == LV_NUC && (pk == PK_COMMA || pk == PK_EXCL) && fi_conv(14))
                x->type = (int16_t)c.wt_rise;
            if (em == -2 && !w[i].num && fi_conv(15) && (w[i].name || (w[i].cap0 && w[i].lv == LV_WEAK)))
                x->type = (int16_t)c.wt_rise;
            if (after_heavy && em == -2) {
                acc = c.acc_zero;
                x->level = 0;
            }
            if (em == 3 || em == 4)
                after_heavy = true;
            x->accent = (int16_t)acc;
            if (n == 1 && w[i].lv == LV_NUC && em == -2)
                x->level = 1;           /* the report prints no mark on the only word of a phrase */
        }
        if (after_heavy)
            u->word[last].type = (int16_t)c.wt_after;
    }
#ifndef __KERNEL__                     /* no environment and no stderr in the kernel */
    if (getenv("CLARUS_FI_TRACE") != NULL)
        for (uint32_t i = 0; i < u->nword; i++)
            fprintf(stderr, "T\t%u\t%.*s\t%u\t%d\n", i, (int)w[i].n, w[i].s ? (const char *)w[i].s : "", un ? un->flags[i] : 0, u->word[i].level);
#endif
    return 0;
}

int fi_sandhi(clarus_front *fe, clarus_stretch *u)
{
    (void)fe; (void)u;
    return 0;
}
