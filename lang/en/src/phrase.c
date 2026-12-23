/* lang/en/src/phrase.c -- English prosodic phrasing (`en_phrase` and `en_pros_ready`).
   Contract: en.h. Bridges front-end stretches to accent.c and maps symbolic categories to numeric
   IDs from codes.tsv. */
#include <string.h>

#include "phrase.h"
#include "word.h"

/* ---- the codes, by our names (lang/enus/data/codes.tsv) ------------------------------------ */

typedef char code_name[sizeof(((clarus_pk_code *)0)->name)];

static const code_name acc_name[EN_ACC_N] = {
    "reduced", "weak", "unaccented", "minor", "accented", "nuclear", "heavy", "very-heavy" };
static const code_name wtype_name[EN_WT_N] = { "plain", "low", "step-low", "rise", "fall" };
static const code_name step_name[2] = { "none", "stepped" };
static const code_name wemph_name[EN_WE_N] = { "none", "emphasis", "shape", "very-heavy" };
static const code_name ptype_name[EN_PT_N] = {
    "statement", "comma", "semicolon", "yes-no", "double-question", "exclamation",
    "double-exclam", "or-question", "wh-question" };
static const code_name pnuc_name[EN_PN_N] = { "high", "low", "address", "tag" };
static const code_name tone_name[2] = { "low", "high" };
static const code_name bnd_name[2] = { "low", "rising" };
static const code_name pbrk_name[EN_PB_N] = { "phrase", "sentence", "slash" };

static int look_all(const clarus_langdata *d, const char *col, const code_name *names, unsigned n, int32_t *out)
{
    for (unsigned i = 0; i < n; i++) {
        int rc = clarus_langdata_code(d, col, names[i], &out[i]);
        if (rc != 0)
            return rc;
    }
    return 0;
}

int en_pros_codes(const clarus_langdata *d, en_codes *c)
{
    static const code_name wbrk_name[EN_WB_N] = { "none", "clause", "subject" };

    if (look_all(d, "w_accent", acc_name, EN_ACC_N, c->acc) != 0 ||
        look_all(d, "w_type", wtype_name, EN_WT_N, c->wtype) != 0 ||
        look_all(d, "w_step", step_name, 2, c->step) != 0 ||
        look_all(d, "w_emph", wemph_name, EN_WE_N, c->wemph) != 0 ||
        look_all(d, "w_break", wbrk_name, 1, c->wbrk) != 0 ||
        look_all(d, "p_type", ptype_name, EN_PT_N, c->ptype) != 0 ||
        look_all(d, "p_nuclear", pnuc_name, EN_PN_N, c->pnuc) != 0 ||
        look_all(d, "p_phrase", tone_name, 2, c->tone) != 0 ||
        look_all(d, "p_boundary", bnd_name, 2, c->bnd) != 0 ||
        look_all(d, "p_break", pbrk_name, EN_PB_N, c->pbrk) != 0)
        return CLARUS_E_DATA;
    /* the break marks: a language whose codes name none of them prints none for every word */
    for (unsigned i = 1; i < EN_WB_N; i++)
        if (clarus_langdata_code(d, "w_break", wbrk_name[i], &c->wbrk[i]) != 0)
            c->wbrk[i] = c->wbrk[EN_WB_NONE];
    return 0;
}

/* ---- the function-word table ---------------------------------------------------------------- */

static const clarus_pk_table *func_table(const clarus_langdata *d, size_t *size)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/func") : NULL;

    if (e == NULL)
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
}

bool en_func_lookup_pack(const void *ctx, const uint8_t *s, size_t n, uint8_t *cls, uint16_t *attr,
                         uint8_t *vowel)
{
    static const struct { char name[9]; uint16_t bit; } A[] = {
        { "sub", EN_A_OPENER }, { "particle", EN_A_PARTICLE }, { "deictic", EN_A_STEP },
        { "weak", EN_A_WEAK }, { "nonpers", EN_A_NONPERS }, { "semi", EN_A_SEMI },
        { "obj", EN_A_OBJ }, { "full", EN_A_FULL } };
    size_t size = 0, len = 0;
    const clarus_pk_table *t = func_table((const clarus_langdata *)ctx, &size);
    int row, c;
    const uint8_t *f;

    if (vowel != NULL) {                        /* given for any word, in the table or not */
        en_wp w;
        *vowel = n != 0 && en_full_reading((const clarus_langdata *)ctx, s, n, &w) == 1 ? en_wp_vowel(&w) : 0;
    }
    if (t == NULL || n == 0 || (row = clarus_pk_table_find(t, size, s, n)) < 0)
        return false;
    f = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    if (f == NULL)
        return false;
    *attr = 0;
    if ((len == 7 && memcmp(f, "deictic", 7) == 0) ||   /* the classes that are a class of the */
        (len == 9 && memcmp(f, "assertive", 9) == 0))   /* rules with an attribute: deictic    */
        c = EN_C_CONTENT, *attr = EN_A_STEP;            /* adverbs and assertive pronouns step */
                                                        /* aside alike                         */
    else if (len == 6 && memcmp(f, "saying", 6) == 0)
        c = EN_C_LIGHT, *attr = EN_A_REPORT;
    else if ((c = en_class_of_name(f, len)) < 0)
        return false;
    *cls = (uint8_t)c;
    f = clarus_pk_table_cell(t, size, (uint32_t)row, 2, &len);
    while (f != NULL && len != 0) {             /* comma-separated attributes, or "-" */
        size_t k = 0;

        while (k < len && f[k] != ',')
            k++;
        for (unsigned i = 0; i < sizeof A / sizeof A[0]; i++)
            if (strlen(A[i].name) == k && memcmp(A[i].name, f, k) == 0)
                *attr |= A[i].bit;
        if (k == len)
            break;
        f += k + 1;
        len -= k + 1;
    }
    if (en_lex_weak((const clarus_langdata *)ctx, s, n))
        *attr |= EN_A_LEXWEAK;
    return true;
}

/* ---- the word's class (utt/utt.h clarus_word.wclass) ------------------------------------------- */

/* Verb forms from pack table "table/verbs" (lang/en/verbs.rules, Open English
   WordNet): returns 0 if absent, 1 if present (*kind: 0 non-verb, 1 verb-only, 2 verb-noun). */
static int verb_form(const clarus_langdata *d, const uint8_t *s, size_t n, int *kind)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/verbs") : NULL;
    const clarus_pk_table *t;
    const uint8_t *f;
    size_t len = 0;
    int row;

    *kind = 0;
    if (e == NULL)
        return 0;
    t = (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
    if (n == 0 || (row = clarus_pk_table_find(t, e->size, s, n)) < 0)
        return 1;
    f = clarus_pk_table_cell(t, e->size, (uint32_t)row, 1, &len);
    *kind = f != NULL && len == 9 && memcmp(f, "verb-noun", 9) == 0 ? 2 : 1;
    return 1;
}

/* Classify word for `clarus_word.wclass`: verb if listed in table/verbs and either placed in a verb
   slot by accent rules or an unambiguous content verb (not `verb-noun` and not closed-class);
   otherwise function word if closed-class, else content word (returns CLARUS_WC_NONE if
   table/verbs is absent). */
uint8_t en_word_class(const clarus_langdata *d, const en_pw *w)
{
    int kind;
    bool verbal = w->cls == EN_C_VERB || w->cls == EN_C_LIGHT || w->cls == EN_C_MAIN_DO ||
                  w->cls == EN_C_MAIN_HAVE || w->cls == EN_C_GOING;

    if (!verb_form(d, w->s, w->n, &kind))
        return CLARUS_WC_NONE;
    if (kind != 0 && (verbal || (w->cls == EN_C_CONTENT && kind == 1)))
        return CLARUS_WC_VERB;
    return verbal || w->cls == EN_C_CONTENT ? CLARUS_WC_CONTENT : CLARUS_WC_FUNCTION;
}

/* ---- the adapter (phrase.h) ----------------------------------------------------------------- */

int en_word_text(clarus_front *fe, const clarus_stretch *u, uint32_t word, const uint8_t **letters,
                 size_t *n, bool *cap)
{
    (void)u;
    return clarus_front_word_text(fe, word, letters, n, cap);
}

/* ---- readiness ------------------------------------------------------------------------------ */

int en_pros_ready(const clarus_langdata *d)
{
    en_codes c;
    size_t size = 0;

    if (d == NULL)
        return CLARUS_E_ARG;
    if (func_table(d, &size) == NULL || en_pros_codes(d, &c) != 0)
        return CLARUS_E_DATA;
    return 0;
}

/* ---- phrasing and accents ------------------------------------------------------------------- */

/* The emphasis annotation that governs word w (the last among the items before it), or none. */
static int8_t emphasis_of(const clarus_stretch *u, uint32_t w)
{
    int8_t e = EN_EMPH_NONE;
    const clarus_word *x = &u->word[w];

    for (uint32_t i = 0; i < x->nctl && (uint32_t)x->ctl0 + i < u->nctl; i++) {
        const clarus_ctl *c = &u->ctl[x->ctl0 + i];
        if (c->kind == CLARUS_C_EMPHASIS && c->value >= -1 && c->value <= 4)
            e = (int8_t)c->value;
    }
    return e;
}

/* Phrase-final tone annotation after word w and before the next word (applies at phrase end). */
static uint8_t tone_after(const clarus_stretch *u, uint32_t w)
{
    uint32_t c0, nc;
    uint8_t t = 0;

    if (w + 1 < u->nword)
        c0 = u->word[w + 1].ctl0, nc = u->word[w + 1].nctl;
    else
        c0 = u->tail_ctl0, nc = u->ntail_ctl;
    for (uint32_t i = 0; i < nc && c0 + i < u->nctl; i++)
        if (u->ctl[c0 + i].kind == CLARUS_C_PHRASE_TONE && u->ctl[c0 + i].value >= 1 && u->ctl[c0 + i].value <= 4)
            t = (uint8_t)u->ctl[c0 + i].value;
    return u->word[w].after[0] != 0 ? t : 0;
}

/* The words and phrases of a stretch for the core, settled by it: the arrays in the arena. */
static int gather(clarus_front *fe, clarus_stretch *u, en_pw **wp, en_pp **pp)
{
    const clarus_langdata *d = clarus_front_data(fe);
    clarus_arena *a = clarus_front_arena(fe);
    en_pw *w;
    en_pp *p;
    int rc;

    w = clarus_arena_alloc(a, sizeof *w * u->nword, _Alignof(en_pw));
    p = clarus_arena_alloc(a, sizeof *p * (u->nphrase != 0 ? u->nphrase : 1), _Alignof(en_pp));
    if (w == NULL || p == NULL)
        return clarus_arena_capped(a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
    memset(w, 0, sizeof *w * u->nword);
    memset(p, 0, sizeof *p * u->nphrase);
    for (uint32_t i = 0; i < u->nword; i++) {
        const uint8_t *s = NULL;
        size_t n = 0;
        bool cap = false;
        uint8_t sh = u->word[i].shape;

        if ((rc = en_word_text(fe, u, i, &s, &n, &cap)) != 0)
            return rc;
        w[i].s = s, w[i].n = (uint32_t)n, w[i].cap = cap;
        w[i].emph = emphasis_of(u, i);
        w[i].shape = sh >= 'A' && sh <= 'Z' ? (uint8_t)(sh + 32) : sh;
        w[i].letter = (u->word[i].flags & CLARUS_W_LETTER) != 0;
    }
    for (uint32_t k = 0; k < u->nphrase; k++) {
        const clarus_phrase *ph = &u->phrase[k];
        uint32_t last = (uint32_t)ph->word0 + ph->nword - 1;

        if (ph->nword == 0 || last >= u->nword)
            return CLARUS_E_INTERNAL;
        p[k].w0 = ph->word0, p[k].n = ph->nword;
        memcpy(p[k].mark, u->word[last].after, sizeof u->word[last].after);
        p[k].tone = tone_after(u, last);
    }
    if (en_pros_plan(en_func_lookup_pack, d, w, u->nword, p, u->nphrase, en_dialect_of(fe) == EN_US) != 0)
        return CLARUS_E_INTERNAL;
    *wp = w, *pp = p;
    return 0;
}

en_pw *en_pros_words(clarus_front *fe, clarus_stretch *u, int *rc)
{
    en_pw *w = NULL;
    en_pp *p = NULL;

    *rc = u == NULL || clarus_front_data(fe) == NULL || clarus_front_arena(fe) == NULL ? CLARUS_E_ARG : 0;
    if (*rc == 0 && u->nword != 0)
        *rc = gather(fe, u, &w, &p);
    return *rc == 0 ? w : NULL;
}

int en_phrase(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    en_codes c;
    en_pw *w = NULL;
    en_pp *p = NULL;
    int rc;

    if (u == NULL || d == NULL || clarus_front_arena(fe) == NULL)
        return CLARUS_E_ARG;
    if (u->nword == 0)
        return 0;
    if ((rc = en_pros_codes(d, &c)) != 0)
        return rc;
    if ((rc = gather(fe, u, &w, &p)) != 0)
        return rc;
    for (uint32_t i = 0; i < u->nword; i++) {
        clarus_word *x = &u->word[i];
        x->accent = (int16_t)c.acc[w[i].acc];
        x->type = (int16_t)c.wtype[w[i].wtype];
        x->step = (int16_t)c.step[w[i].step != 0];
        x->emph = (int16_t)c.wemph[w[i].wemph];
        x->brk = (int16_t)c.wbrk[w[i].brk < EN_WB_N ? w[i].brk : EN_WB_NONE];
        x->level = w[i].level;
        x->wclass = en_word_class(d, &w[i]);
    }
    for (uint32_t k = 0; k < u->nphrase; k++) {
        clarus_phrase *ph = &u->phrase[k];
        ph->type = (int16_t)c.ptype[p[k].type];
        ph->nuclear = (int16_t)c.pnuc[p[k].nuc];
        ph->tone = (int16_t)c.tone[p[k].tone_ph != 0];
        ph->boundary = (int16_t)c.bnd[p[k].bnd != 0];
        ph->brk = (int16_t)c.pbrk[p[k].brk];
        ph->final_tone = p[k].tone;
    }
    return 0;
}
