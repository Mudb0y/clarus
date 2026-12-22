/*
 * lang/fr/src/phrase.c -- French phrase-level prosody: phrase types, word accent levels, accent
 * shapes, and word-boundary sandhi.
 *
 * Phrases terminate on punctuation or brackets and map to prosody codes via codes.tsv
 * (clarus_front_code) using the dialect KIND tables (frfr and frca): statements, commas, semicolons,
 * ellipses, yes/no and wh- questions, `ou` questions, doubled `!`/`?`, parenthetical asides,
 * tag questions, and vocatives.
 *
 * Accent levels (-1, 0, 1, 2):
 *   - weak function words (table/func) take -1;
 *   - phrase-final words take 2, except weak pronouns or `ne` which remain -1;
 *   - non-final content words take 1, or 0 under rhythmic deaccenting (FL_C_RHY);
 *   - emphasis annotations (`0..`4, `00) override word levels directly;
 *   - fl_word_classes (class.c) assigns POS classes to every word afterward.
 */
#include <stddef.h>
#include <string.h>

#include "base/arena.h"
#include "fr.h"
#include "lang/langdata.h"

/* ---- the plan's numbers, by name ------------------------------------------------------------ */

typedef struct fl_codes {
    int32_t acc_weak, acc_zero, acc_minor, acc_nuclear;
    int32_t wt_unacc, wt_plain, wt_low, wt_rise, wt_fall;
    int32_t wstep_none, wstep_stepped, wemph_none, wbrk_none;
    int32_t pt_statement, pt_comma, pt_semicolon, pt_yesno, pt_dquestion, pt_excl, pt_dexcl, pt_or, pt_wh, pt_aside;
    int32_t pn_low, pn_statement, pn_excl, pn_report, pn_address, pn_tag, pn_pretag;
    int32_t pp_low, pp_high, pb_low, pb_high, brk_phrase, brk_sentence;
} fl_codes;

#define OFF(f) offsetof(fl_codes, f)

static const struct { const char *col, *name; size_t off; } CODE_ROWS[] = {
    { "w_accent", "weak", OFF(acc_weak) }, { "w_accent", "unaccented", OFF(acc_zero) },
    { "w_accent", "minor", OFF(acc_minor) }, { "w_accent", "nuclear", OFF(acc_nuclear) },
    { "w_type", "unaccented", OFF(wt_unacc) }, { "w_type", "plain", OFF(wt_plain) }, { "w_type", "low", OFF(wt_low) },
    { "w_type", "rise", OFF(wt_rise) }, { "w_type", "fall", OFF(wt_fall) },
    { "w_step", "none", OFF(wstep_none) }, { "w_step", "stepped", OFF(wstep_stepped) },
    { "w_emph", "none", OFF(wemph_none) }, { "w_break", "none", OFF(wbrk_none) },
    { "p_type", "statement", OFF(pt_statement) }, { "p_type", "comma", OFF(pt_comma) },
    { "p_type", "semicolon", OFF(pt_semicolon) }, { "p_type", "yes-no", OFF(pt_yesno) },
    { "p_type", "double-question", OFF(pt_dquestion) }, { "p_type", "exclamation", OFF(pt_excl) },
    { "p_type", "double-exclam", OFF(pt_dexcl) }, { "p_type", "or-question", OFF(pt_or) },
    { "p_type", "wh-question", OFF(pt_wh) }, { "p_type", "aside", OFF(pt_aside) },
    { "p_nuclear", "low", OFF(pn_low) }, { "p_nuclear", "statement", OFF(pn_statement) },
    { "p_nuclear", "exclamation", OFF(pn_excl) }, { "p_nuclear", "reporting", OFF(pn_report) },
    { "p_nuclear", "address", OFF(pn_address) }, { "p_nuclear", "tag", OFF(pn_tag) },
    { "p_nuclear", "before-tag", OFF(pn_pretag) },
    { "p_phrase", "low", OFF(pp_low) }, { "p_phrase", "high", OFF(pp_high) },
    { "p_boundary", "low", OFF(pb_low) }, { "p_boundary", "high", OFF(pb_high) },
    { "p_break", "phrase", OFF(brk_phrase) }, { "p_break", "sentence", OFF(brk_sentence) }
};

static int get_codes(const clarus_langdata *d, fl_codes *c)
{
    int bad = 0;

    for (size_t i = 0; i < sizeof CODE_ROWS / sizeof CODE_ROWS[0]; i++)
        bad |= clarus_langdata_code(d, CODE_ROWS[i].col, CODE_ROWS[i].name, (int32_t *)((char *)c + CODE_ROWS[i].off));
    return bad != 0 ? CLARUS_E_DATA : 0;
}

int fl_codes_ready(const clarus_langdata *d)
{
    fl_codes c;

    return d == NULL ? CLARUS_E_ARG : get_codes(d, &c);
}

/* ---- the kinds of phrase -------------------------------------------------------------------- */

typedef enum {
    K_STATEMENT, K_COMMA, K_ELLIPSIS, K_SEMI, K_YESNO, K_WH, K_OR, K_DQUEST, K_EXCL, K_DEXCL, K_ASIDE,
    K_VOCATIVE, K_TAGQ, K_REPORT, K_PRETAG, K_PRETAG_REPORT, K_COUNT
} fl_kind;

/* the category each field has, per kind and dialect; the names are those of codes.tsv */
typedef struct { const char *type, *nuc, *phr, *bnd, *brk, *last; } kind_row;

static const kind_row KIND[2][K_COUNT] = {
    { /* France */
        [K_STATEMENT]      = { "statement", "statement", "low",  "low",  "sentence", "fall" },
        [K_COMMA]          = { "comma", "low", "high", "high", "phrase", "low" },
        [K_ELLIPSIS]       = { "comma", "low", "low", "high", "phrase", "low" },
        [K_SEMI]           = { "semicolon", "statement", "low", "low", "phrase", "fall" },
        [K_YESNO]          = { "yes-no", "low", "high", "high", "sentence", "low" },
        [K_WH]             = { "wh-question", "low", "high", "low", "sentence", "low" },
        [K_OR]             = { "or-question", "statement", "low", "low", "sentence", "fall" },
        [K_DQUEST]         = { "double-question", "low", "high", "high", "sentence", "low" },
        [K_EXCL]           = { "exclamation", "exclamation", "low", "low", "sentence", "plain" },
        [K_DEXCL]          = { "double-exclam", "exclamation", "low", "low", "sentence", "plain" },
        [K_ASIDE]          = { "aside", "low", "low", "high", "phrase", "low" },
        [K_VOCATIVE]       = { "statement", "address", "low", "high", "sentence", "unaccented" },
        [K_TAGQ]           = { "yes-no", "tag", "low", "high", "sentence", "unaccented" },
        [K_REPORT]         = { "statement", "reporting", "low", "low", "sentence", "unaccented" },
        [K_PRETAG]         = { "statement", "before-tag", "high", "high", "phrase", "low" },
        [K_PRETAG_REPORT]  = { "statement", "before-tag", "high", "high", "phrase", "low" },
    },
    { /* Canada */
        [K_STATEMENT]      = { "statement", "statement", "low", "low", "sentence", "fall" },
        [K_COMMA]          = { "comma", "low", "high", "high", "phrase", "low" },
        [K_ELLIPSIS]       = { "comma", "low", "low", "high", "phrase", "plain" },
        [K_SEMI]           = { "semicolon", "statement", "low", "low", "phrase", "fall" },
        [K_YESNO]          = { "yes-no", "low", "high", "high", "sentence", "low" },
        [K_WH]             = { "wh-question", "statement", "low", "low", "sentence", "fall" },
        [K_OR]             = { "or-question", "statement", "low", "low", "sentence", "fall" },
        [K_DQUEST]         = { "double-question", "low", "high", "high", "sentence", "low" },
        [K_EXCL]           = { "exclamation", "exclamation", "low", "low", "sentence", "rise" },
        [K_DEXCL]          = { "double-exclam", "exclamation", "low", "low", "sentence", "rise" },
        [K_ASIDE]          = { "statement", "statement", "low", "low", "phrase", "fall" },
        [K_VOCATIVE]       = { "statement", "address", "low", "low", "sentence", "fall" },
        [K_TAGQ]           = { "yes-no", "tag", "low", "high", "sentence", "unaccented" },
        [K_REPORT]         = { "statement", "reporting", "low", "low", "sentence", "unaccented" },
        [K_PRETAG]         = { "statement", "before-tag", "high", "low", "phrase", "unaccented" },
        [K_PRETAG_REPORT]  = { "comma", "low", "high", "high", "phrase", "low" },
    }
};

static int32_t code_of(const clarus_langdata *d, const char *col, const char *name)
{
    int32_t v = 0;

    (void)clarus_langdata_code(d, col, name, &v);
    return v;
}

/* ---- reading a phrase ----------------------------------------------------------------------- */

/* The word that `expand` emitted for a group, without its elided clitic: what is after the last
   apostrophe, and without a trailing hyphen. */
static void main_part(const uint8_t *s, size_t n, const uint8_t **m, size_t *mn)
{
    size_t from = 0;

    for (size_t i = 0; i < n; i++)
        if (s[i] == '\'')
            from = i + 1;
    while (n > from && s[n - 1] == '-')
        n--;
    *m = s + from;
    *mn = n - from;
}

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

typedef struct wi {
    unsigned       fi;          /* FI_* bits of the word's main part */
    char           cls[16];
    bool           elided;      /* the group has an elided clitic before its main part */
    bool           clitic;      /* the word is an elided clitic: l', qu', jusqu' (a word of its own) */
    const uint8_t *s;           /* the whole group, and its main part */
    size_t         n;
    const uint8_t *m;
    size_t         mn;
} wi;

static bool cls_is(const wi *w, const char *c) { return strcmp(w->cls, c) == 0; }

static void word_info(clarus_front *fe, const clarus_langdata *d, uint32_t w, wi *out)
{
    memset(out, 0, sizeof *out);
    if (clarus_front_word_text(fe, w, &out->s, &out->n, NULL) != 0)
        return;
    main_part(out->s, out->n, &out->m, &out->mn);
    out->elided = out->m != out->s;
    out->clitic = out->n > 1 && out->s[out->n - 1] == '\'';
    if (out->mn > 0)
        out->fi = fl_func_info(d, out->m, out->mn, out->cls);
}

static bool starts_with(const uint8_t *s, size_t n, const char *p)
{
    size_t k = strlen(p);

    return n >= k && memcmp(s, p, k) == 0;
}

static bool is_question_word(const wi *w)
{
    if (cls_is(w, "wh"))
        return true;
    /* que, qui, quoi and quand begin a question as they begin a clause: asked only of a question's first words */
    if (w->elided && w->n >= 3 && starts_with(w->s, w->n, "qu'"))
        return true;
    return w->mn == 3 && starts_with(w->m, w->mn, "que") ? true : w->mn == 3 && starts_with(w->m, w->mn, "qui") ? true
           : w->mn == 5 && starts_with(w->m, w->mn, "quand");
}

static const clarus_break *break_after(const clarus_stretch *u, uint32_t word)
{
    for (uint32_t i = 0; i < u->nbrk; i++)
        if (u->brk[i].after_word == word)
            return &u->brk[i];
    return NULL;
}

static int count_of(const char *m, char c)
{
    int k = 0;

    for (; *m != 0; m++)
        k += *m == c;
    return k;
}

static bool brk_has(const clarus_break *b, const char *what)
{
    return b != NULL && strstr((const char *)b->text, what) != NULL;
}

/* is the phrase k a vocative, a tag or a reporting clause of the sentence it stands in */
static fl_kind short_tail(clarus_front *fe, const clarus_langdata *d, const clarus_stretch *u, uint32_t k)
{
    const clarus_phrase *ph = &u->phrase[k];
    const clarus_phrase *pv;
    wi first;
    uint32_t w0 = ph->word0;
    bool q = strchr((const char *)u->word[w0 + ph->nword - 1].after, '?') != NULL;

    if (k == 0 || ph->nword > 4)
        return K_COUNT;
    pv = &u->phrase[k - 1];
    if (strchr((const char *)u->word[pv->word0 + pv->nword - 1].after, ',') == NULL)
        return K_COUNT;
    word_info(fe, d, w0, &first);
    /* a tag question: the negation with a form of the copula, then ce and a word of negation or assent */
    if (q && ph->nword <= 3 && first.elided && cls_is(&first, "aux"))
        return K_TAGQ;
    /* vocative after a short answer: one content word after a phrase of one or two words */
    if (ph->nword == 1 && pv->nword <= 2 && !q && first.mn > 0 && first.fi == 0)
        return K_VOCATIVE;
    return K_COUNT;
}

static fl_kind phrase_kind(clarus_front *fe, const clarus_langdata *d, const clarus_stretch *u, uint32_t k)
{
    const clarus_phrase *ph = &u->phrase[k];
    const char *m = (const char *)u->word[ph->word0 + ph->nword - 1].after;
    const clarus_break *bb = break_after(u, ph->word0 + ph->nword - 1);
    const clarus_break *before = ph->word0 > 0 ? break_after(u, ph->word0 - 1) : NULL;
    fl_kind tail = short_tail(fe, d, u, k);

    if (tail != K_COUNT)
        return tail;
    if (strchr(m, '?') != NULL) {
        bool has_ou = false;

        if (strchr(m, '!') != NULL || count_of(m, '?') >= 2)
            return K_DQUEST;
        for (uint32_t j = 0; j < ph->nword; j++) {
            wi w;

            word_info(fe, d, ph->word0 + j, &w);
            if (w.mn == 2 && w.m[0] == 'o' && w.m[1] == 'u' && !w.elided)
                has_ou = true;
        }
        /* a question that begins with a question word, possibly after a preposition, has a melody of its own */
        for (uint32_t i = 0; i < ph->nword && i < 3; i++) {
            wi w;

            word_info(fe, d, ph->word0 + i, &w);
            if (is_question_word(&w))
                return K_WH;
            if (!((w.fi & FI_WEAK) != 0 && (cls_is(&w, "prep") || cls_is(&w, "prep-long"))))
                break;
        }
        return has_ou ? K_OR : K_YESNO;
    }
    if (strchr(m, '!') != NULL)
        return count_of(m, '!') >= 2 ? K_DEXCL : K_EXCL;
    if (strchr(m, ';') != NULL)
        return K_SEMI;
    if (strstr(m, "...") != NULL)
        return K_ELLIPSIS;
    if (brk_has(before, "(") && (brk_has(bb, ")") || m[0] == 0))
        return K_ASIDE;
    if (strchr(m, ',') != NULL || (m[0] == 0 && k + 1 < u->nphrase)) {
        /* the phrase before a vocative, a tag or a reporting clause */
        if (k + 1 < u->nphrase) {
            fl_kind nx = short_tail(fe, d, u, k + 1);

            if (nx != K_COUNT)
                return K_PRETAG;
        }
        return K_COMMA;
    }
    return K_STATEMENT;
}

/* ---- the plan -------------------------------------------------------------------------------- */

enum { FL_MAXWORDS = 1024 };

int fl_phrase(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const int dial = fl_dialect_of(d) == FL_CA ? 1 : 0;
    fl_codes c;
    wi *info;
    int *lvls;
    int rc;

    if (u == NULL || d == NULL)
        return CLARUS_E_ARG;
    if (u->nword == 0)
        return 0;
    if ((rc = get_codes(d, &c)) != 0)
        return rc;
    if (u->nword > FL_MAXWORDS)
        return CLARUS_E_LIMIT;
    info = clarus_arena_alloc(clarus_front_arena(fe), (size_t)u->nword * sizeof *info, 8);
    lvls = clarus_arena_alloc(clarus_front_arena(fe), (size_t)u->nword * sizeof *lvls, 8);
    if (info == NULL || lvls == NULL)
        return CLARUS_E_NOMEM;
    for (uint32_t w = 0; w < u->nword; w++)
        word_info(fe, d, w, &info[w]);
    for (uint32_t k = 0; k < u->nphrase; k++) {
        clarus_phrase *ph = &u->phrase[k];
        uint32_t w0 = ph->word0, nw = ph->nword;
        fl_kind kind = phrase_kind(fe, d, u, k);
        const kind_row *kr = &KIND[dial][kind];
        uint32_t nuc = nw - 1;

        /* the level of each word, from the last */
        for (uint32_t i = nw; i-- > 0;) {
            const wi *wd = &info[w0 + i];
            bool last = i + 1 == nw;
            int lvl;

            if (u->nword == 1) {
                lvl = 2;
            } else if (wd->clitic) {
                lvl = -1;
            } else if ((wd->fi & FI_WEAK) != 0) {
                /* A phrase-final pronoun carries stress in inversion
                   and after a preposition (allez-vous, pour vous). */
                lvl = last && !cls_is(wd, "neg") ? 2 : -1;
            } else if (last) {
                lvl = 2;
            } else if (cls_is(wd, "semiaux") && FL_CONV(FL_C_MODAL)) {
                lvl = dial == 1 ? -1 : 0;       /* the semi-auxiliaries: C-MODAL */
            } else {
                uint32_t j = i + 1;

                while (j + 1 < nw && info[w0 + j].clitic)
                    j++;                                    /* a clitic is no neighbour: the word it joins is */
                lvl = lvls[w0 + j] >= 1 && FL_CONV(FL_C_RHY) ? 0 : 1;      /* the rhythmic rule: C-RHY */
            }
            lvls[w0 + i] = lvl;
        }
        for (uint32_t i = 0; i < nw; i++) {
            clarus_word *x = &u->word[w0 + i];
            int a = lvls[w0 + i], lvl = a;
            int8_t emph = emphasis_of(u, w0 + i);
            int32_t type;

            if (emph != -2) {
                lvl = emph == 1 ? lvl : emph;
                a = lvl;
            }
            type = a >= 1 ? c.wt_plain : c.wt_unacc;
            if (i == nuc && emph == -2)
                type = code_of(d, "w_type", kr->last);
            x->level = (int8_t)lvl;
            x->accent = (int16_t)(a < 0 ? c.acc_weak : a == 0 ? c.acc_zero : a == 1 ? c.acc_minor : a == 2 ? c.acc_nuclear
                                  : code_of(d, "w_accent", a == 3 ? "heavy" : "very-heavy"));
            x->type = (int16_t)type;
            x->step = (int16_t)c.wstep_none;
            x->emph = (int16_t)c.wemph_none;
            x->brk = (int16_t)c.wbrk_none;
        }
        ph->type = (int16_t)code_of(d, "p_type", kr->type);
        ph->nuclear = (int16_t)code_of(d, "p_nuclear", kr->nuc);
        ph->tone = (int16_t)code_of(d, "p_phrase", kr->phr);
        ph->boundary = (int16_t)code_of(d, "p_boundary", kr->bnd);
        ph->brk = (int16_t)code_of(d, "p_break", kr->brk);
    }
    return fl_word_classes(fe, u);
}

int fl_sandhi(clarus_front *fe, clarus_stretch *u)
{
    return fl_sandhi_carry(fe, u);
}
