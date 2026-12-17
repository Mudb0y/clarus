/*
 * lang/it/src/phrase.c -- Italian phrase-level prosody (it_phrase) and weak-word de-stressing (it_sandhi).
 *
 * Uses closed-class tags from table/func (Serianni 1989) and prosody codes looked up by name from
 * codes.tsv. The phrase-final word receives nuclear accent (2); preceding articles, simple/articulated
 * prepositions, clitics, monosyllabic conjunctions, and optionally possessives/demonstratives/
 * interrogatives/auxiliaries (controlled by it_phrase_off) are reduced (-1) and have syllable stress
 * zeroed in it_sandhi. In rising questions, the immediately pre-nuclear content word lowers to 0.
 */
#include <string.h>

#include "it.h"
#include "lang/langdata.h"
#include "pack/schema.h"

typedef enum { C_CONTENT = 0, C_ART, C_PREP, C_APREP, C_CONJ, C_DISJ, C_CLIT, C_POSS, C_DEM, C_INDEF, C_INTERR,
               C_SUBJ, C_AUX, C_NEG, C_N } cls_t;

static const char *const cls_name[C_N] = {
    "content", "art", "prep", "aprep", "conj", "disj", "clit", "poss", "dem", "indef", "interr", "subj", "aux", "neg" };

unsigned it_phrase_off;

/* The number of vowel letters of s[0..n). */
static unsigned vowels(const uint8_t *s, size_t n)
{
    unsigned k = 0;

    for (size_t i = 0; i < n; i++) {
        uint8_t b = it_base_letter(s[i]);

        k += b == 'a' || b == 'e' || b == 'i' || b == 'o' || b == 'u';
    }
    return k;
}

/* Is a word of class cl unstressed by the grammar (serianni-1989, the chapter on stress): an article, a simple or
   articulated preposition, an unstressed pronoun, or a conjunction of one syllable? */
static bool unstressed(cls_t cl, const uint8_t *s, size_t n)
{
    return cl == C_ART || cl == C_PREP || cl == C_APREP || cl == C_CLIT ||
           ((cl == C_CONJ || cl == C_DISJ) && vowels(s, n) == 1);
}

/* Returns true if `cl` is reduced phrase-medially (subject to it_phrase_off flags). */
static bool conv_reduced(cls_t cl)
{
    return (cl == C_POSS && !(it_phrase_off & IT_P_POSS_REDUCED)) || (cl == C_DEM && !(it_phrase_off & IT_P_DEM_REDUCED)) ||
           (cl == C_INTERR && !(it_phrase_off & IT_P_INTERR_REDUCED)) || (cl == C_AUX && !(it_phrase_off & IT_P_AUX_REDUCED));
}

static const clarus_pk_table *func_table(const clarus_langdata *d, size_t *size)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/func") : NULL;

    if (e == NULL)
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
}

static cls_t class_of(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    size_t size = 0, len = 0;
    const clarus_pk_table *t = func_table(d, &size);
    const uint8_t *f;
    int row;

    while (n > 0 && s[n - 1] == '\'')
        n--;
    for (size_t k = n; k > 0; k--)
        if (s[k - 1] == '\'') {              /* an elided word: the class of the word after the apostrophe */
            s += k;
            n -= k;
            break;
        }
    if (t == NULL || n == 0 || (row = clarus_pk_table_find(t, size, s, n)) < 0)
        return C_CONTENT;
    f = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    if (f == NULL)
        return C_CONTENT;
    for (int c = 1; c < C_N; c++)
        if (strlen(cls_name[c]) == len && memcmp(cls_name[c], f, len) == 0)
            return (cls_t)c;
    return C_CONTENT;
}

bool it_function_word(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    return class_of(d, s, n) != C_CONTENT;
}

int it_pros_ready(const clarus_langdata *d)
{
    size_t size = 0;
    int32_t v;

    if (func_table(d, &size) == NULL || clarus_langdata_code(d, "w_accent", "nuclear", &v) != 0)
        return CLARUS_E_DATA;
    return 0;
}

/* The plan's numbers by our names. */
typedef struct codes {
    int32_t reduced, unacc, acc, nuclear;
    int32_t wt_plain, wt_low, wt_step, wt_fall;
    int32_t step_none, emph_none, wbrk;
    int32_t pt_statement, pt_comma, pt_semi, pt_q, pt_qq, pt_ex, pt_exex, pt_orq;
    int32_t pn_comma, pn_q, pn_ex, pn_final;
    int32_t ph_low, ph_high, pb_low, pb_rising;
    int32_t brk_phrase, brk_sentence;
} codes;

static int get_codes(const clarus_langdata *d, codes *c)
{
    /* each code's place in *c: a table of constants, not one of pointers made on the stack */
    static const struct { const char *col, *name; size_t off; } T[] = {
        { "w_accent", "reduced", offsetof(codes, reduced) },
        { "w_accent", "unaccented", offsetof(codes, unacc) },
        { "w_accent", "accented", offsetof(codes, acc) }, { "w_accent", "nuclear", offsetof(codes, nuclear) },
        { "w_type", "plain", offsetof(codes, wt_plain) }, { "w_type", "low", offsetof(codes, wt_low) },
        { "w_type", "step-low", offsetof(codes, wt_step) }, { "w_type", "fall", offsetof(codes, wt_fall) },
        { "w_step", "none", offsetof(codes, step_none) }, { "w_emph", "none", offsetof(codes, emph_none) },
        { "w_break", "none", offsetof(codes, wbrk) },
        { "p_type", "statement", offsetof(codes, pt_statement) },
        { "p_type", "comma", offsetof(codes, pt_comma) }, { "p_type", "semicolon", offsetof(codes, pt_semi) },
        { "p_type", "question", offsetof(codes, pt_q) },
        { "p_type", "double-question", offsetof(codes, pt_qq) },
        { "p_type", "exclamation", offsetof(codes, pt_ex) },
        { "p_type", "double-exclam", offsetof(codes, pt_exex) },
        { "p_type", "or-question", offsetof(codes, pt_orq) },
        { "p_nuclear", "comma", offsetof(codes, pn_comma) },
        { "p_nuclear", "question", offsetof(codes, pn_q) },
        { "p_nuclear", "exclamation", offsetof(codes, pn_ex) },
        { "p_nuclear", "final", offsetof(codes, pn_final) }, { "p_phrase", "low", offsetof(codes, ph_low) },
        { "p_phrase", "high", offsetof(codes, ph_high) }, { "p_boundary", "low", offsetof(codes, pb_low) },
        { "p_boundary", "rising", offsetof(codes, pb_rising) },
        { "p_break", "phrase", offsetof(codes, brk_phrase) },
        { "p_break", "sentence", offsetof(codes, brk_sentence) }
    };

    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (clarus_langdata_code(d, T[i].col, T[i].name, (int32_t *)(void *)((char *)c + T[i].off)) != 0)
            return CLARUS_E_DATA;
    return 0;
}

static bool has(const uint8_t *m, char c) { return c != 0 && strchr((const char *)m, c) != NULL; }

static unsigned count(const uint8_t *m, char c)
{
    unsigned n = 0;

    for (; *m != 0; m++)
        n += *m == (uint8_t)c;
    return n;
}

/* Does the phrase offer two things joined by a disjunctive conjunction (class disj of text-func.tsv) that stands
   between two other words? */
static bool offers_two(clarus_front *fe, const clarus_langdata *d, const clarus_stretch *u, uint32_t w0, uint32_t last)
{
    for (uint32_t i = w0 + 1; i < last; i++) {
        const uint8_t *s = NULL;
        size_t n = 0;

        if (clarus_front_word_text(fe, i, &s, &n, NULL) == 0 && n != 0 && !(u->word[i].flags & CLARUS_W_LETTER) &&
            class_of(d, s, n) == C_DISJ)
            return true;
    }
    return false;
}

int it_phrase(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    codes c;
    int rc;

    if (u == NULL || d == NULL)
        return CLARUS_E_ARG;
    if (u->nword == 0)
        return 0;
    if ((rc = get_codes(d, &c)) != 0)
        return rc;
    for (uint32_t k = 0; k < u->nphrase; k++) {
        clarus_phrase *ph = &u->phrase[k];
        uint32_t w0 = ph->word0, last = w0 + ph->nword - 1;
        const uint8_t *mark;
        unsigned nq, nx;
        bool final_phrase = k + 1 == u->nphrase, question = false;

        if (ph->nword == 0 || last >= u->nword)
            return CLARUS_E_INTERNAL;
        mark = u->word[last].after;
        nq = count(mark, '?');
        nx = count(mark, '!');
        ph->tone = (int16_t)c.ph_low;
        ph->boundary = (int16_t)c.pb_low;
        ph->brk = (int16_t)c.brk_sentence;
        ph->nuclear = (int16_t)c.pn_final;
        ph->type = (int16_t)c.pt_statement;
        if (nq != 0 && nx != 0) {
            ph->type = (int16_t)c.pt_qq, ph->nuclear = (int16_t)c.pn_q, ph->tone = (int16_t)c.ph_high;
            ph->boundary = (int16_t)c.pb_rising;
            question = true;
        } else if (nq != 0) {
            ph->type = (int16_t)c.pt_q, ph->nuclear = (int16_t)c.pn_q, ph->tone = (int16_t)c.ph_high;
            ph->boundary = (int16_t)c.pb_rising;
            question = true;
            if (offers_two(fe, d, u, w0, last)) {   /* alternative question joined by `o` */
                ph->type = (int16_t)c.pt_orq;
                ph->nuclear = (int16_t)c.pn_comma;
                question = false;
            }
        } else if (nx != 0) {
            ph->type = nx >= 2 ? (int16_t)c.pt_exex : (int16_t)c.pt_ex;
            ph->nuclear = (int16_t)c.pn_ex;
        } else if (has(mark, ';')) {
            ph->type = (int16_t)c.pt_semi;
            ph->brk = (int16_t)c.brk_phrase;
        } else if (has(mark, ',') || strstr((const char *)mark, "...") != NULL || (mark[0] == 0 && !final_phrase)) {
            ph->type = (int16_t)c.pt_comma;
            ph->nuclear = (int16_t)c.pn_comma;
            ph->tone = strstr((const char *)mark, "...") != NULL ? (int16_t)c.ph_low : (int16_t)c.ph_high;
            ph->boundary = (int16_t)c.pb_rising;
            ph->brk = (int16_t)c.brk_phrase;
        }
        for (uint32_t i = w0; i <= last; i++) {
            clarus_word *x = &u->word[i];
            const uint8_t *s = NULL;
            size_t n = 0;
            cls_t cl = C_CONTENT;

            if (clarus_front_word_text(fe, i, &s, &n, NULL) == 0 && n != 0 && !(x->flags & CLARUS_W_LETTER))
                cl = class_of(d, s, n);
            x->type = (int16_t)c.wt_plain;
            x->step = (int16_t)c.step_none;
            x->emph = (int16_t)c.emph_none;
            x->brk = (int16_t)c.wbrk;
            if (i == last) {
                x->accent = (int16_t)c.nuclear;
                x->level = ph->nword > 1 ? 2 : 1;
                x->type = ph->type == c.pt_q ? (int16_t)c.wt_step
                          : (ph->type == c.pt_statement || ph->type == c.pt_ex || ph->type == c.pt_exex) ? (int16_t)c.wt_fall
                          : (int16_t)c.wt_low;
            } else if (cl != C_CONTENT && (unstressed(cl, s, n) || conv_reduced(cl))) {
                x->accent = (int16_t)c.reduced;
                x->level = -1;
            } else {
                x->accent = (int16_t)c.acc;
                x->level = 1;
            }
        }
        if (question && ph->nword >= 2 && last > w0) {      /* the word before the main accent is lowered */
            clarus_word *x = &u->word[last - 1];

            if (x->accent == c.acc) {
                x->accent = (int16_t)c.unacc;
                x->level = 0;
            }
        }
    }
    return 0;
}

/* Clears syllable stress digits on reduced (level -1) function words. */
int it_sandhi(clarus_front *fe, clarus_stretch *u)
{
    (void)fe;
    for (uint32_t w = 0; w < u->nword; w++) {
        const clarus_word *x = &u->word[w];

        if (x->level != -1)
            continue;
        for (uint32_t s = 0; s < x->nsyl && (uint32_t)x->syl0 + s < u->nsyl; s++)
            u->syl[x->syl0 + s].stress = 0;
    }
    return 0;
}
