/*
 * lang/de/src/phrase.c -- German phrase-level prosody: word accent levels, phrase types, boundary
 * tones, and breaks.
 *
 * Closed-class words (articles, pronouns, prepositions, conjunctions, auxiliaries, modals, and
 * particles) come from table/func (Eisenberg 2013). Other lowercase words with finite/infinitive
 * verb endings not preceded by an article, possessive, or preposition are treated as verbs;
 * remaining open-class words are content words. Accent levels follow four grades:
 *   function words           weak (-1)
 *   deaccented verbs / time  unaccented (0)
 *   other content words      minor (1)
 *   nuclear word             nuclear (2): last content word, or final verb if no post-verbal object
 *
 * All numeric codes written to the utterance stretch are looked up by name in codes.tsv.
 */
#include <string.h>

#include "de.h"

/* ---- the codes, by our names -------------------------------------------------------------------- */

typedef struct codes {
    int32_t weak, unacc, minor, nuclear;
    int32_t wplain, wlow, waside, wnone, wbreak, snone, estep;
    int32_t pt[9];              /* statement comma semicolon yes-no double-question exclamation
                                   double-exclam or-question wh-question                        */
    int32_t nuc_high, nuc_low, tone_low, tone_high, bnd_low, bnd_rise, pb_phrase, pb_sentence;
} codes;

static int look(const clarus_langdata *d, const char *col, const char *name, int32_t *out)
{
    return clarus_langdata_code(d, col, name, out) == 0 ? 0 : CLARUS_E_DATA;
}

static int get_codes(const clarus_langdata *d, codes *c)
{
    static const char *const pt[9] = { "statement", "comma", "semicolon", "yes-no", "double-question",
                                       "exclamation", "double-exclam", "or-question", "wh-question" };
    int rc = 0;

    rc |= look(d, "w_accent", "weak", &c->weak);
    rc |= look(d, "w_accent", "unaccented", &c->unacc);
    rc |= look(d, "w_accent", "minor", &c->minor);
    rc |= look(d, "w_accent", "nuclear", &c->nuclear);
    rc |= look(d, "w_type", "plain", &c->wplain);
    rc |= look(d, "w_type", "low", &c->wlow);
    rc |= look(d, "w_type", "aside", &c->waside);
    rc |= look(d, "w_step", "none", &c->snone);
    rc |= look(d, "w_emph", "none", &c->estep);
    rc |= look(d, "w_break", "none", &c->wbreak);
    for (int i = 0; i < 9; i++)
        rc |= look(d, "p_type", pt[i], &c->pt[i]);
    rc |= look(d, "p_nuclear", "high", &c->nuc_high);
    rc |= look(d, "p_nuclear", "low", &c->nuc_low);
    rc |= look(d, "p_phrase", "low", &c->tone_low);
    rc |= look(d, "p_phrase", "high", &c->tone_high);
    rc |= look(d, "p_boundary", "low", &c->bnd_low);
    rc |= look(d, "p_boundary", "rising", &c->bnd_rise);
    rc |= look(d, "p_break", "phrase", &c->pb_phrase);
    rc |= look(d, "p_break", "sentence", &c->pb_sentence);
    c->wnone = c->wbreak;
    return rc;
}

/* ---- the closed classes ---------------------------------------------------------------------------- */

enum {
    K_NONE = 0, K_ART, K_PERS, K_REFL, K_POSS, K_DEM, K_PREP, K_PREPART, K_CONJ, K_SUB, K_AUX, K_MODAL,
    K_PART, K_WH, K_INDEF, K_TIME, K_QTY
};

static int class_of_name(const uint8_t *s, size_t n)
{
    static const struct { const char *name; int k; } map[] = {
        { "art", K_ART }, { "pers", K_PERS }, { "refl", K_REFL }, { "poss", K_POSS }, { "dem", K_DEM },
        { "prep", K_PREP }, { "prepart", K_PREPART }, { "conj", K_CONJ }, { "sub", K_SUB }, { "aux", K_AUX },
        { "modal", K_MODAL }, { "part", K_PART }, { "wh", K_WH }, { "indef", K_INDEF }, { "time", K_TIME }, { "qty", K_QTY }
    };

    for (size_t i = 0; i < sizeof map / sizeof *map; i++)
        if (strlen(map[i].name) == n && memcmp(map[i].name, s, n) == 0)
            return map[i].k;
    return K_NONE;
}

/* The classes of a word: the first in *k, a second class in *k2 (0 if none). */
static bool func_class(const clarus_langdata *d, const uint8_t *s, size_t n, int *k, int *k2)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/func") : NULL;
    const clarus_pk_table *t;
    size_t size, len;
    int row;
    const uint8_t *f;

    *k = *k2 = K_NONE;
    if (e == NULL || n == 0)
        return false;
    t = (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
    size = e->size;
    if ((row = clarus_pk_table_find(t, size, s, n)) < 0)
        return false;
    f = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    if (f != NULL)
        *k = class_of_name(f, len);
    f = clarus_pk_table_cell(t, size, (uint32_t)row, 2, &len);
    if (f != NULL && len > 0 && f[0] != '-') {
        size_t c = 0;

        while (c < len && f[c] != ',')
            c++;
        *k2 = class_of_name(f, c);
    }
    return *k != K_NONE;
}

bool de_is_function(const clarus_langdata *L, const uint8_t *s, size_t n)
{
    int k, k2;

    return func_class(L, s, n, &k, &k2) && k != K_TIME;
}

/* Sentence-opening closed classes: articles, pronouns, determiners, conjunctions, prepositions,
   interrogatives, indefinites, and temporal adverbs. */
bool de_is_opener(const clarus_langdata *L, const uint8_t *s, size_t n)
{
    int k, k2;

    if (!func_class(L, s, n, &k, &k2))
        return false;
    return k != K_AUX && k != K_MODAL && k != K_REFL && k != K_PART;
}

bool de_is_preposition(const clarus_langdata *L, const uint8_t *s, size_t n)
{
    int k, k2;

    return func_class(L, s, n, &k, &k2) && k == K_PREP;
}

bool de_is_function_word(const clarus_langdata *L, const uint8_t *s, size_t n)
{
    int k, k2;

    return func_class(L, s, n, &k, &k2) && k != K_TIME;
}

int de_ready(const clarus_langdata *d)
{
    const clarus_pk_lang *facts = d != NULL ? d->inv.facts : NULL;
    codes c;

    if (facts == NULL || (facts->id >> 16) != 4u)
        return CLARUS_E_DATA;
    static const char *const tables[] = { "table/func", "table/word-morph", "table/num", "table/letters",
                                          "table/abbr", "table/cldr-annot", "table/cldr-currency", "table/cldr-units" };

    for (size_t i = 0; i < sizeof tables / sizeof *tables; i++)
        if (clarus_pack_find(&d->pack, tables[i]) == NULL)
            return CLARUS_E_DATA;
    if (get_codes(d, &c) != 0)
        return CLARUS_E_DATA;
    return 0;
}

/* ---- the classes of the words of a phrase -------------------------------------------------------- */

enum { W_FUNC = 0, W_VERB, W_TIME, W_CONTENT, W_QTY };

typedef struct pw {
    const uint8_t *s;
    size_t         n;
    bool           cap;
    int            k;           /* closed class, or K_NONE */
    int            k2;          /* a second closed class, or K_NONE */
    int            kind;        /* W_* */
    int            level;       /* -1, 0, 1, 2 */
    bool           aside;
    bool           weak_auxlike;
    bool           cap_next;    /* the word after it begins with a capital letter */
    bool           next_small;  /* the word after it begins with a small letter (a letter) */
} pw;

static bool ends(const pw *w, const char *e)
{
    size_t k = strlen(e);

    return w->n >= k && memcmp(w->s + w->n - k, e, k) == 0;
}

/* A lower-case word with the ending of a verb form that is not after a determiner or a preposition. */
static bool verb_like(const pw *w, const pw *prev)
{
    if (w->cap || w->n < 4)
        return false;
    if (prev != NULL && (prev->k == K_ART || prev->k == K_POSS || prev->k == K_DEM || prev->k == K_PREP ||
                         prev->k == K_PREPART) && !ends(w, "t"))
        return false;
    if (ends(w, "en") || ends(w, "st"))
        return true;
    if (ends(w, "t") && w->n >= 5)
        return true;
    return false;
}

static bool sentence_initial(const pw *w, const pw *first)
{
    return w == first;
}

/* ---- one phrase ---------------------------------------------------------------------------------- */

static void level_phrase(pw *w, uint32_t n, bool question_wh, bool yes_no)
{
    int last_obj = -1, last_t = -1, last_q = -1, last_v = -1, first_v = -1, last_c, nuc = -1;
    uint32_t i;

    for (i = 0; i < n; i++) {
        if (w[i].kind == W_CONTENT)
            last_obj = (int)i;
        if (w[i].kind == W_TIME)
            last_t = (int)i;
        if (w[i].kind == W_QTY)
            last_q = (int)i;
        if (w[i].kind == W_VERB)
            last_v = (int)i;
        if (first_v < 0 && (w[i].kind == W_VERB || w[i].k == K_AUX || w[i].k == K_MODAL))
            first_v = (int)i;
    }
    last_c = last_obj > last_t ? last_obj : last_t;
    if (last_q > last_c)
        last_c = last_q;
    if (last_v > last_c) {
        /* Clause-final verbs step aside when a noun, adjective, or manner adverb follows an earlier finite
           verb (acting as an object/complement), but keep nuclear accent after time adverbs, quantifiers,
           or a subject. */
        /* Content words following a finite verb act as objects or complements and take nuclear stress,
           while trailing verbs are deaccented. */
        if (last_obj > last_t && last_obj > last_q && first_v >= 0 && first_v < last_obj) {
            nuc = last_obj;
            for (i = 0; i < n; i++)
                if (w[i].kind == W_VERB && (int)i > nuc)
                    w[i].aside = true;
        } else {
            nuc = last_v;
        }
    } else if (last_c >= 0) {
        nuc = last_c;
    } else if (last_v >= 0) {
        nuc = last_v;
    } else {
        /* only function words: the last that is not a modal verb (a full verb sein or haben), else the last */
        for (i = 0; i < n; i++)
            if (w[i].k != K_MODAL && (w[i].k == K_AUX || nuc < 0))
                nuc = (int)i;
        if (nuc < 0 && n > 0)
            nuc = (int)n - 1;
    }
    for (i = 0; i < n; i++) {
        pw *x = &w[i];

        if (x->kind == W_FUNC)
            x->level = -1;
        else if (x->kind == W_TIME)
            x->level = 0;                               /* time adverbs are unaccented unless nuclear */
        else if (x->kind == W_VERB)
            x->level = (int)i < nuc || x->aside || (int)i > nuc ? 0 : 1;
        else
            x->level = 1;
    }
    if (nuc >= 0) {
        w[nuc].level = 2;
        w[nuc].aside = false;
    }
    for (i = 0; i + 1 < n; i++)
        if (w[i].n == 2 && w[i].s[0] == 'z' && w[i].s[1] == 'u' && !w[i + 1].cap && w[i + 1].n > 3 &&
            w[i + 1].s[w[i + 1].n - 2] == 'e' && w[i + 1].s[w[i + 1].n - 1] == 'n' && w[i + 1].kind == W_VERB)
            w[i].level = 0;                             /* the zu before an infinitive is not weak */
    if (question_wh && n > 0 && w[0].k == K_WH)
        w[0].level = -1;
    (void)yes_no;
}

/* An interrogative word, alone or as the second class of a word (wo is a particle and a question word). */
static bool is_wh(const pw *x)
{
    return x->k == K_WH || x->k2 == K_WH;
}

/* Determines whether the phrase following a comma triggers a rising continuation boundary: true for
   subordinating conjunctions, wh-words, relative pronouns (article forms before a lowercase word),
   and (with DE_C_COMMA_MORE) prepositions, reflexives, demonstratives, and oblique personal pronouns. */
static bool comma_rises(const clarus_langdata *d, const pw *x)
{
    static const char *const oblique[] = { "mich", "dich", "ihn", "ihm", "uns", "euch", "mir", "dir", "ihnen" };
    bool more = (de_conv_off & DE_C_COMMA_MORE) == 0;

    if (is_wh(x) || x->k == K_SUB)
        return true;
    if (more && (x->k == K_PREP || x->k == K_PREPART || x->k == K_REFL || x->k == K_DEM))
        return true;
    if (x->k == K_ART)
        return !x->cap_next && x->next_small;
    if (more && x->k == K_PERS) {
        for (size_t i = 0; i < sizeof oblique / sizeof *oblique; i++)
            if (strlen(oblique[i]) == x->n && memcmp(oblique[i], x->s, x->n) == 0)
                return true;
    }
    (void)d;
    return false;
}

int de_phrase(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    clarus_arena *a = clarus_front_arena(fe);
    codes c;
    pw *w;
    int rc;
    bool wh_question;

    if (u == NULL || d == NULL || a == NULL)
        return CLARUS_E_ARG;
    if (u->nword == 0)
        return 0;
    if ((rc = get_codes(d, &c)) != 0)
        return rc;
    w = clarus_arena_alloc(a, sizeof *w * u->nword, _Alignof(pw));
    if (w == NULL)
        return clarus_arena_capped(a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
    memset(w, 0, sizeof *w * u->nword);
    for (uint32_t i = 0; i < u->nword; i++) {
        int k2;

        if (clarus_front_word_text(fe, i, &w[i].s, &w[i].n, &w[i].cap) != 0)
            return CLARUS_E_INTERNAL;
        func_class(d, w[i].s, w[i].n, &w[i].k, &k2);
        w[i].k2 = k2;
        if (i + 1 < u->nword) {
            const uint8_t *ns;
            size_t nn;
            bool nc = false;

            if (clarus_front_word_text(fe, i + 1, &ns, &nn, &nc) == 0) {
                w[i].cap_next = nc;
                w[i].next_small = nn > 0 && !nc && ns[0] != '^';
            }
        }
        w[i].weak_auxlike = k2 != K_NONE;
    }
    for (uint32_t k = 0; k < u->nphrase; k++) {
        const clarus_phrase *ph = &u->phrase[k];
        uint32_t w0 = ph->word0, nw = ph->nword, last = w0 + nw - 1;

        if (nw == 0 || last >= u->nword)
            return CLARUS_E_INTERNAL;
        for (uint32_t i = w0; i < w0 + nw; i++) {
            pw *x = &w[i];
            const pw *prev = i > w0 ? &w[i - 1] : NULL;

            if (x->n > 0 && x->s[0] == '^')
                x->kind = W_CONTENT;                /* a word of a number, a letter said by its name */
            else if (x->k == K_TIME)
                x->kind = W_TIME;
            else if (x->k == K_QTY)
                x->kind = W_QTY;
            else if (x->k != K_NONE && x->k != K_WH)
                x->kind = W_FUNC;
            else if (x->k == K_WH)
                x->kind = W_FUNC;
            else if (verb_like(x, prev) && !sentence_initial(x, &w[w0]))
                x->kind = W_VERB;
            else
                x->kind = W_CONTENT;
        }
        {
            const uint8_t *mk = u->word[last].after;
            bool q = mk[0] == '?';

            level_phrase(&w[w0], nw, q && w[w0].k == K_WH, q && w[w0].k != K_WH);
        }
    }
    for (uint32_t i = 0; i < u->nword; i++) {
        clarus_word *x = &u->word[i];

        x->accent = (int16_t)(w[i].level == -1 ? c.weak : w[i].level == 0 ? c.unacc : w[i].level == 1 ? c.minor
                                                                                                      : c.nuclear);
        x->type = (int16_t)(w[i].aside ? c.waside : c.wplain);
        x->step = (int16_t)c.snone;
        x->emph = (int16_t)c.estep;
        x->brk = (int16_t)c.wbreak;
        x->level = (int8_t)w[i].level;
    }
    {
        /* A wh-question opening with an interrogative word (optionally preceded by a conjunction or
           preposition) and containing additional words falls; yes/no questions rise. */
        const clarus_phrase *f = &u->phrase[0];
        uint32_t i0 = f->word0;

        if (i0 < u->nword && f->nword > 1 && (w[i0].k == K_CONJ || w[i0].k == K_PREP || w[i0].k == K_PREPART) && f->nword > 2)
            i0++;
        wh_question = i0 < u->nword && is_wh(&w[i0]) && u->nword > 1 && (f->nword > 1 || u->nphrase > 1);
    }
    for (uint32_t k = 0; k < u->nphrase; k++) {
        clarus_phrase *ph = &u->phrase[k];
        uint32_t last = (uint32_t)ph->word0 + ph->nword - 1;
        const uint8_t *mk = u->word[last].after;
        int t = 0;
        bool q = false, rise = false, bnd = false;

        if (mk[0] == 0) {
            /* an unmarked break (such as a dash or parenthesis) is treated like a comma break */
            for (uint32_t b = 0; b < u->nbrk; b++)
                if (u->brk[b].after_word == last && !u->brk[b].in_phrase && u->brk[b].kind == CLARUS_BK_COMMA)
                    t = 1;
        } else if (mk[0] == ',')
            t = 1;
        else if (mk[0] == ';')
            t = 2;
        else if (mk[0] == '.' && mk[1] == '.')
            t = 1, bnd = true;
        else if (mk[0] == '?' && (mk[1] == '?' || mk[1] == '!'))
            t = 4, q = true;
        else if (mk[0] == '?')
            t = 3, q = true;
        else if (mk[0] == '!' && mk[1] == '!')
            t = 6;
        else if (mk[0] == '!')
            t = 5;
        if (q) {
            bool or_q = false;

            for (uint32_t i = ph->word0; i <= last; i++)
                if (w[i].n == 4 && memcmp(w[i].s, "oder", 4) == 0)
                    or_q = true;
            if (or_q) {
                t = 7;                              /* a question that offers two things: a statement's fall */
            } else if (wh_question) {
                t = 8;
                rise = false;
            } else {
                rise = true;
                bnd = true;
            }
        }
        ph->type = (int16_t)c.pt[t];
        ph->nuclear = (int16_t)(rise ? c.nuc_low : c.nuc_high);
        ph->tone = (int16_t)(rise ? c.tone_high : c.tone_low);
        ph->boundary = (int16_t)(bnd ? c.bnd_rise : c.bnd_low);
        ph->brk = (int16_t)(t == 1 || t == 2 ? c.pb_phrase : c.pb_sentence);
        if (k + 1 < u->nphrase && (t == 1 || t == 2) && mk[0] != '.' && comma_rises(d, &w[u->phrase[k + 1].word0]))
            ph->boundary = (int16_t)c.bnd_rise;
        ph->final_tone = 0;
        if (rise) {
            uint32_t nucw = ph->word0;

            for (uint32_t i = ph->word0; i <= last; i++)
                if (w[i].level == 2)
                    nucw = i;
            u->word[nucw].type = (int16_t)c.wlow;
        }
    }
    return 0;
}
