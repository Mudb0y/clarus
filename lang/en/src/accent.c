/* lang/en/src/accent.c -- English word-accent and prosodic phrase rules. Contract: accent.h. */
#include "accent.h"

#include <string.h>

const char *const en_class_name[EN_C_TABLE_N] = {
    "content", "art", "be-sg", "be", "have", "do", "modal", "prep", "prep-long", "particle",
    "coord", "sub", "that", "pro-subj", "pro-it", "pro-obj", "her", "poss", "poss-pro", "refl",
    "dem", "wh", "quant", "there", "not", "light"
};

int en_class_of_name(const uint8_t *name, size_t n)
{
    for (int c = 0; c < EN_C_TABLE_N; c++)
        if (strlen(en_class_name[c]) == n && memcmp(en_class_name[c], name, n) == 0)
            return c;
    return -1;
}

/* Base accent level of a function word. A word gets `reduced` when spoken in its weak form, and
   `weak` (full vowel) otherwise. Weak-form eligibility comes from roach-2009 ch. 12 (`EN_A_WEAK`)
   or a lexicon entry with a reduced vowel (`EN_A_LEXWEAK`). EN_A_FULL keeps the full vowel
   even when the lexicon has a reduced variant. */
static uint8_t base_level(int c, uint16_t attr)
{
    static const struct { uint8_t cls, need; } R[] = {
        { EN_C_ART,      0 },
        { EN_C_BE_SG,    0 },
        { EN_C_HAVE,     0 },               /* the perfect's auxiliary          */
        { EN_C_THAT,     0 },               /* the conjunction and the relative */
        { EN_C_PRO_IT,   0 },
        { EN_C_POSS,     EN_A_NONPERS },
        { EN_C_PREP,     0 },
        { EN_C_PREP_LONG, 0 },
        { EN_C_MODAL,    0 },
        { EN_C_COORD,    0 },
        { EN_C_PRO_OBJ,  0 },
        { EN_C_QUANT,    0 },
    };

    if ((attr & EN_A_FULL) || !(attr & (EN_A_WEAK | EN_A_LEXWEAK)))
        return EN_ACC_WEAK;
    for (unsigned i = 0; i < sizeof R / sizeof R[0]; i++)
        if (R[i].cls == c && (attr & R[i].need) == R[i].need)
            return EN_ACC_REDUCED;
    return EN_ACC_WEAK;
}

static bool eq(const en_pw *w, const char *s)
{
    size_t n = strlen(s);
    return w->n == n && memcmp(w->s, s, n) == 0;
}

static bool ends_in(const en_pw *w, const char *s)
{
    size_t n = strlen(s);
    return w->n >= n && memcmp(w->s + w->n - n, s, n) == 0;
}

static bool content_like(const en_pw *w)    /* accented unless a rule says otherwise */
{
    int c = w->cls;

    if (c == EN_C_QUANT && (w->attr & EN_A_WEAK))
        return false;                   /* a quantifier with a weak form is a function word */
    if (c == EN_C_PREP_LONG && (w->attr & EN_A_LEXWEAK))
        return false;                   /* a long preposition with a weak form (into) likewise */
    return c == EN_C_CONTENT || c == EN_C_QUANT || c == EN_C_PREP_LONG || c == EN_C_POSS_PRO ||
           c == EN_C_NOT || c == EN_C_MAIN_DO || c == EN_C_PARTICLE;
}

static bool accentable(const en_pw *w)      /* may take the nuclear accent */
{
    return content_like(w) || w->cls == EN_C_VERB || w->cls == EN_C_LIGHT || w->cls == EN_C_NEG ||
           w->cls == EN_C_WH;
}

static bool verbal_fn(int c)           /* takes the nuclear accent when nothing follows to lean on */
{
    return c == EN_C_BE_SG || c == EN_C_BE || c == EN_C_MODAL || c == EN_C_HAVE || c == EN_C_MAIN_HAVE ||
           c == EN_C_NEG ||
           c == EN_C_BE_NEG || c == EN_C_CONTR;
}

static bool leaning(int c)             /* what may follow such a word and leave it the accent */
{
    return c == EN_C_PRO_IT || c == EN_C_PRO_OBJ || c == EN_C_HER || c == EN_C_THAT ||
           c == EN_C_DEM || c == EN_C_PRO_SUBJ;
}

/* The class a word has before context: the table's, or what its apostrophe says. */
static void lex(en_func_lookup look, const void *ctx, en_pw *w)
{
    uint8_t c = EN_C_CONTENT;
    uint16_t a = 0;
    const uint8_t *ap;

    w->cls = EN_C_CONTENT;
    w->attr = 0;
    w->vowel = 0;
    if (w->letter)
        return;
    if (look(ctx, w->s, w->n, &c, &a, NULL)) {
        (void)look(ctx, w->s, w->n, &c, &a, &w->vowel);
        w->cls = c;
        w->attr = a;
        if (c == EN_C_LIGHT && ends_in(w, "ing"))
            w->cls = EN_C_CONTENT;      /* treat -ing forms of light verbs as full content verbs */
        return;
    }
    if (eq(w, "'em")) {
        w->cls = EN_C_PRO_OBJ;
        w->attr = EN_A_WEAK;
        return;
    }
    ap = w->n != 0 ? memchr(w->s, '\'', w->n) : NULL;
    if (ap != NULL) {
        size_t nb = (size_t)(ap - w->s), ne = w->n - nb - 1;
        uint8_t bc = 0;
        uint16_t ba = 0;
        bool known = nb != 0 && look(ctx, w->s, nb, &bc, &ba, NULL);

        if ((ne == 1 && ap[1] == 't') || (ne == 4 && memcmp(ap, "'t've", 5) == 0)) {
            /* the contracted negative n't / n't've (quirk-1985 ch. 3) on an operator; on a form
               of be (the operator's letters less the n of n't are a word of the classes be-sg or
               be) it is the negative of be */
            uint8_t oc = 0;
            uint16_t oa = 0;
            w->cls = EN_C_NEG;
            if (nb >= 2 && w->s[nb - 1] == 'n' && look(ctx, w->s, nb - 1, &oc, &oa, NULL) &&
                (oc == EN_C_BE_SG || oc == EN_C_BE))
                w->cls = EN_C_BE_NEG;
            else if (nb >= 2 && w->s[nb - 1] == 'n' && look(ctx, w->s, nb - 1, &oc, &oa, NULL) &&
                     oc == EN_C_HAVE)
                w->cls = EN_C_CONTR;    /* negative of auxiliary have behaves as a function word */
        } else if (known && bc == EN_C_WH) {
            w->cls = EN_C_WH;
        } else if (!known || bc == EN_C_CONTENT || bc == EN_C_LIGHT ||
                   (ne == 1 && ap[1] == 's' &&
                    (bc == EN_C_PARTICLE || bc == EN_C_PREP || bc == EN_C_PREP_LONG)) ||
                   ne == 0) {
            w->cls = EN_C_CONTENT;      /* -s' possessive, -in', text-func possessive, or
                                           content-word contraction */
        } else {
            w->cls = EN_C_CONTR;            /* a contraction has the weak form of its first word */
            w->attr = ba & EN_A_WEAK;
            if (known && bc == EN_C_THERE)  /* of existential there, which is unstressed
                                               (quirk-1985 ch. 18): unaccented */
                w->attr |= EN_A_STEP;
            (void)look(ctx, w->s, w->n, &bc, &ba, &w->vowel);
        }
    }
}

/* What stands before a pronoun that is then its object rather than a subject. */
static bool object_before(int c)
{
    return c == EN_C_CONTENT || c == EN_C_VERB || c == EN_C_LIGHT || c == EN_C_PREP ||
           c == EN_C_PREP_LONG || c == EN_C_PARTICLE;
}

static bool in_list(const en_pw *w, const char *const *list)
{
    for (size_t i = 0; list[i] != NULL; i++)
        if (eq(w, list[i]))
            return true;
    return false;
}

static bool is_aux_op(int c)
{
    return c == EN_C_BE_SG || c == EN_C_BE || c == EN_C_BE_NEG || c == EN_C_MODAL ||
           c == EN_C_HAVE || c == EN_C_DO || c == EN_C_NEG;
}

static bool is_deictic_adv(const en_pw *w)
{
    return (w->attr & EN_A_STEP) != 0 && w->cls == EN_C_CONTENT &&
           !eq(w, "someone") && !eq(w, "somebody") && !eq(w, "something");
}

static bool is_plural_noun_word(const en_pw *w)
{
    static const char *const irreg[] = { "people", "children", "men", "women", "police", NULL };
    static const char *const excl[] = { "news", "always", "perhaps", "yes", NULL };
    static const char *const bad_suf[] = { "ss", "us", "is", "as", "os", NULL };

    if (in_list(w, irreg))
        return true;
    if (w->n < 2 || w->s[w->n - 1] != 's' || in_list(w, excl))
        return false;
    for (size_t i = 0; bad_suf[i] != NULL; i++)
        if (ends_in(w, bad_suf[i]))
            return false;
    return true;
}

static bool is_plural_quant(const en_pw *w)
{
    static const char *const pq[] = {
        "all", "both", "many", "few", "several", "most", "some", "any", NULL
    };

    return in_list(w, pq);
}

/* What may begin a noun phrase (the complement a preposition takes). */
static bool np_start(const en_pw *prep, const en_pw *nx)
{
    int c = nx->cls;

    /* deictic time/place adverbs do not block spatial particles ("sign up today") */
    if (is_deictic_adv(nx) && !(prep->attr & EN_A_OPENER) && !eq(prep, "by"))
        return false;
    return c == EN_C_CONTENT || c == EN_C_ART || c == EN_C_POSS || c == EN_C_HER || c == EN_C_DEM ||
           c == EN_C_THAT || c == EN_C_QUANT || c == EN_C_PRO_OBJ || c == EN_C_PRO_IT ||
           c == EN_C_PRO_SUBJ || c == EN_C_WH || c == EN_C_REFL || c == EN_C_POSS_PRO ||
           c == EN_C_LIGHT || c == EN_C_THERE;
}

static bool is_irreg_past(const en_pw *w)
{
    static const char *const irreg_past[] = {
        "ate", "began", "blew", "bought", "broke", "brought", "built", "caught",
        "chose", "drank", "drove", "fell", "flew", "forgot", "fought", "found", "froze",
        "hid", "knew", "laid", "led", "left", "lost", "meant", "met", "paid",
        "ran", "rode", "rose", "sang", "sank", "sat", "saw", "sent", "shook",
        "slept", "sold", "sought", "spent", "spoke", "stole", "stood", "swam",
        "swept", "taught", "thought", "threw", "understood", "won", "wore", "wrote",
        NULL
    };

    return in_list(w, irreg_past);
}

/* True if a clause-internal verb follows `nx` within `[from .. end)` (for `do`). */
static bool has_verb_after(const en_pw *w, uint32_t from, uint32_t end, bool allow_like)
{
    for (uint32_t j = from; j < end; j++) {
        int c = w[j].cls;

        if (c == EN_C_WH || c == EN_C_SUB || c == EN_C_THAT || c == EN_C_COORD)
            break;
        if (is_aux_op(c) || c == EN_C_VERB || c == EN_C_LIGHT)
            return true;
        if (allow_like && eq(&w[j], "like"))
            return true;
        if (c == EN_C_CONTENT && !(w[j].attr & EN_A_STEP) && !w[j].cap &&
            (allow_like || ends_in(&w[j], "ed") || (ends_in(&w[j], "s") && !ends_in(&w[j], "ss"))))
            return true;
    }
    return false;
}

/* True if a finite verb of a complement clause follows `that + nx` within `[from .. end)`.
   Unlike `has_verb_after`, this does not treat bare singular nouns ("open that text file"),
   infinitives ("click that button to check your email"), or prepositional noun objects
   ("he fixed that bug in minutes") as finite verbs. */
static bool that_has_finite_verb(const en_pw *w, uint32_t from, uint32_t end, bool pl_subj)
{
    bool in_pp = false;

    for (uint32_t j = from; j < end; j++) {
        int c = w[j].cls;

        if (c == EN_C_WH || c == EN_C_SUB || c == EN_C_THAT || c == EN_C_COORD)
            break;
        if (is_aux_op(c))
            return true;
        if (!in_pp && pl_subj && eq(&w[j], "like"))
            return true;
        if (c == EN_C_PREP || c == EN_C_PREP_LONG) {
            in_pp = true;
            continue;
        }
        if (in_pp)
            continue;
        if (c == EN_C_VERB || c == EN_C_LIGHT)
            return true;
        if (c == EN_C_CONTENT && !(w[j].attr & EN_A_STEP) && !w[j].cap &&
            (pl_subj || ends_in(&w[j], "ed") ||
             (ends_in(&w[j], "s") && !ends_in(&w[j], "ss")) || is_irreg_past(&w[j])))
            return true;
    }
    return false;
}

static bool is_sg_det(const en_pw *w)
{
    static const char *const sg_quant[] = {
        "no", "any", "every", "each", "either", "neither", NULL
    };

    return w->cls == EN_C_ART || w->cls == EN_C_POSS || w->cls == EN_C_HER ||
           (w->cls == EN_C_DEM && (eq(w, "this") || eq(w, "that"))) ||
           (w->cls == EN_C_QUANT && in_list(w, sg_quant));
}

static bool can_be_light_noun(const en_pw *w)
{
    static const char *const non_noun[] = {
        "appear", "appears", "became", "become", "becomes", "came", "come", "comes",
        "fell", "felt", "gave", "get", "gets", "give", "gives", "got", "gotten", "grew",
        "grow", "grows", "kept", "made", "remain", "remains", "said", "seem", "seems",
        "smelt", "told", "took", "went", NULL
    };

    return !ends_in(w, "ed") && !ends_in(w, "en") && !ends_in(w, "ing") && !in_list(w, non_noun);
}

/* True if a light-table word at `w[w0 + k]` acts as a noun ("a loud sound", "the right answer",
   "no reply", "Sound effects made it better"). */
static bool demote_light_noun(const en_pw *w, uint32_t w0, uint32_t k, uint32_t n)
{
    const en_pw *x = &w[w0 + k];
    const en_pw *nx = k + 1 < n ? &w[w0 + k + 1] : NULL;
    const en_pw *pv = k > 0 ? &w[w0 + k - 1] : NULL;

    if (!can_be_light_noun(x))
        return false;
    if (nx != NULL && (eq(nx, "of") || is_aux_op(nx->cls)))
        return true;
    if (pv != NULL) {
        if ((is_sg_det(pv) && !(pv->cls == EN_C_DEM && ends_in(x, "s"))) ||
            (pv->cls == EN_C_PREP && !eq(pv, "to")) || pv->cls == EN_C_PREP_LONG)
            return true;
        if (!ends_in(x, "s") && pv->cls == EN_C_CONTENT && !is_plural_noun_word(pv)) {
            int64_t j = (int64_t)k - 1;
            while (j >= 0 && w[w0 + j].cls == EN_C_CONTENT && !is_plural_noun_word(&w[w0 + j]))
                j--;
            if (j >= 0 && is_sg_det(&w[w0 + j]))
                return true;
        }
    }
    if ((pv == NULL || pv->cls == EN_C_ART || pv->cls == EN_C_POSS || pv->cls == EN_C_HER ||
         pv->cls == EN_C_PREP || pv->cls == EN_C_PREP_LONG) &&
        nx != NULL && nx->cls == EN_C_CONTENT && !nx->cap && !(nx->attr & EN_A_STEP) &&
        k + 2 < n) {
        const en_pw *v2 = &w[w0 + k + 2];

        if (is_aux_op(v2->cls) || v2->cls == EN_C_LIGHT ||
            (v2->cls == EN_C_CONTENT && ends_in(v2, "ed")))
            return true;
    }
    return false;
}

/* True if "like" at `w[w0 + k]` follows a plural noun/quantifier subject rather than a verb/prep. */
static bool like_verb_subject(const en_pw *w, uint32_t w0, uint32_t k)
{
    const en_pw *pv = k > 0 ? &w[w0 + k - 1] : NULL;
    int p2;

    if (pv == NULL)
        return false;
    if (!((pv->cls == EN_C_CONTENT &&
           (is_plural_noun_word(pv) || (pv->cap && k >= 2 && w[w0 + k - 2].cls == EN_C_COORD))) ||
          (pv->cls == EN_C_QUANT && is_plural_quant(pv))))
        return false;
    if (k == 1)
        return true;
    p2 = w[w0 + k - 2].cls;
    return p2 == EN_C_ART || p2 == EN_C_POSS || p2 == EN_C_HER || p2 == EN_C_DEM ||
           p2 == EN_C_QUANT || p2 == EN_C_THAT || p2 == EN_C_WH || p2 == EN_C_SUB ||
           p2 == EN_C_COORD || p2 == EN_C_DO;
}

/* Context inside the phrase: do, that, there, light nouns, and content words standing where a verb
   stands. In order, so that a word looks at the word before as already settled and at the word
   after as the table has it. */
static void settle(en_pw *w, uint32_t w0, uint32_t n, bool us)
{
    for (uint32_t k = 0; k < n; k++) {
        en_pw *x = &w[w0 + k];
        const en_pw *nx = k + 1 < n ? &w[w0 + k + 1] : NULL;
        const en_pw *pv = k > 0 ? &w[w0 + k - 1] : NULL;

        switch (x->cls) {
        case EN_C_DO:           /* do is auxiliary before a subject pronoun or verb (and in
                                   subject-aux inversion before an NP/quantifier subject + verb);
                                   otherwise after to, a modal, or a negative, or with no following
                                   verb, it acts as main verb do */
            if (nx == NULL ||
                (pv != NULL && (eq(pv, "to") || pv->cls == EN_C_MODAL || pv->cls == EN_C_NEG))) {
                x->cls = EN_C_MAIN_DO;
                break;
            }
            if (!nx->cap && (nx->cls == EN_C_PRO_IT || nx->cls == EN_C_THAT || nx->cls == EN_C_DEM ||
                             nx->cls == EN_C_CONTENT || nx->cls == EN_C_LIGHT || nx->cls == EN_C_QUANT)) {
                bool inv = k == 0 || pv->cls == EN_C_WH || pv->cls == EN_C_COORD || pv->cls == EN_C_SUB;
                bool imp_sg = eq(x, "do") &&
                              (nx->cls == EN_C_PRO_IT || nx->cls == EN_C_THAT ||
                               eq(nx, "this") ||
                               ((nx->cls == EN_C_CONTENT || nx->cls == EN_C_QUANT) &&
                                !is_plural_noun_word(nx) && !is_plural_quant(nx)));
                if (!(inv && !imp_sg && has_verb_after(w, w0 + k + 2, w0 + n, true)))
                    x->cls = EN_C_MAIN_DO;
            }
            break;
        case EN_C_THAT: {
            /* demonstrative stands alone, first, after prep/do, before prep/particle/coord/not,
               or before be/noun without a clause antecedent or following verb; relative and
               complementizer `that` keep weak vowel */
            bool ant = pv != NULL &&
                       ((pv->cls == EN_C_CONTENT && !is_deictic_adv(pv)) ||
                        pv->cls == EN_C_QUANT || pv->cls == EN_C_DEM || pv->cls == EN_C_POSS_PRO);
            bool be_nx = nx != NULL &&
                         (nx->cls == EN_C_BE_SG || nx->cls == EN_C_BE || nx->cls == EN_C_BE_NEG);
            bool dem = nx == NULL || k == 0 || pv->cls == EN_C_PREP || pv->cls == EN_C_PREP_LONG ||
                       pv->cls == EN_C_DO || pv->cls == EN_C_MAIN_DO ||
                       nx->cls == EN_C_PREP || nx->cls == EN_C_PREP_LONG || nx->cls == EN_C_PARTICLE ||
                       nx->cls == EN_C_COORD || nx->cls == EN_C_NOT;

            if (!dem && be_nx && !ant)
                dem = true;
            if (!dem && (nx->cls == EN_C_CONTENT || nx->cls == EN_C_LIGHT) && !nx->cap) {
                bool clause_op = pv->cls == EN_C_MODAL || pv->cls == EN_C_HAVE ||
                                 pv->cls == EN_C_BE_SG || pv->cls == EN_C_BE ||
                                 pv->cls == EN_C_BE_NEG || pv->cls == EN_C_NEG;
                bool has_v = that_has_finite_verb(w, w0 + k + 2, w0 + n,
                                                  is_plural_noun_word(nx));
                bool nx_verb = nx->cls == EN_C_LIGHT || ends_in(nx, "ed") ||
                               (ends_in(nx, "s") && !ends_in(nx, "ss")) ||
                               is_irreg_past(nx);
                bool pl_ant = pv->cls == EN_C_CONTENT && is_plural_noun_word(pv) &&
                              !(k >= 2 && w[w0 + k - 2].cls == EN_C_CONTENT &&
                                !is_plural_noun_word(&w[w0 + k - 2]));

                if (clause_op || (!has_v && (!ant || (!nx_verb && !pl_ant))))
                    dem = true;
            }
            if (dem)
                x->cls = EN_C_DEM, x->attr |= EN_A_THAT;
            break;
        }
        case EN_C_HAVE:
            /* the perfect's auxiliary stands before a past participle (a verb's -ed or -en, or
               been) or an adverb in -ly; otherwise have is the main verb (have to among them) */
            if (!(nx != NULL && !nx->cap &&
                  ((nx->cls == EN_C_BE && ends_in(nx, "een")) ||
                   ((nx->cls == EN_C_CONTENT || nx->cls == EN_C_LIGHT) &&
                    (ends_in(nx, "ed") || ends_in(nx, "en") || ends_in(nx, "wn") || ends_in(nx, "ne") ||
                     ends_in(nx, "ly"))))))
                x->cls = EN_C_MAIN_HAVE;
            break;
        case EN_C_THERE:        /* existential before a verb of being; else the adverb */
            if (!(nx != NULL && (nx->cls == EN_C_BE_SG || nx->cls == EN_C_BE || nx->cls == EN_C_MODAL ||
                                 nx->cls == EN_C_CONTR || nx->cls == EN_C_BE_NEG)))
                x->cls = EN_C_CONTENT;
            break;
        case EN_C_LIGHT:
            if (demote_light_noun(w, w0, k, n))
                x->cls = EN_C_CONTENT, x->attr &= (uint16_t)~EN_A_REPORT;
            break;
        case EN_C_CONTENT:
            if (pv == NULL)
                break;
            if (pv->cls == EN_C_PRO_SUBJ || pv->cls == EN_C_MODAL || pv->cls == EN_C_NEG || pv->cls == EN_C_CONTR)
                x->cls = EN_C_VERB;
            else if (pv->cls == EN_C_CONTENT && pv->cap && !x->cap &&
                     (ends_in(x, "ed") || (ends_in(x, "s") && !ends_in(x, "ss"))))
                x->cls = EN_C_VERB;                     /* a name, then a verb's ending */
            else if (eq(pv, "to") && k >= 2 &&
                     (w[w0 + k - 2].cls == EN_C_CONTENT || w[w0 + k - 2].cls == EN_C_VERB ||
                      w[w0 + k - 2].cls == EN_C_LIGHT))
                x->cls = EN_C_VERB;                     /* an infinitive after a verb or adjective */
            break;
        case EN_C_PREP: case EN_C_PREP_LONG:
            /* no preposition follows a subject, a modal or a negative: a verb spelt as one (like);
               but a word with a weak form is a function word. One that can be a particle is one
               when no noun phrase follows it */
            if (us && (eq(x, "down") || eq(x, "out") || eq(x, "off")))
                x->cls = EN_C_PARTICLE;
            else if (us && (eq(x, "in") || eq(x, "on")) && nx != NULL && np_start(x, nx))
                break;                       /* she is in the garden, you're on the list */
            else if (pv != NULL && !(x->attr & (EN_A_WEAK | EN_A_FULL)) &&
                (pv->cls == EN_C_MODAL || pv->cls == EN_C_NEG || pv->cls == EN_C_CONTR ||
                 (pv->cls == EN_C_PRO_SUBJ && (k == 1 || !object_before(w[w0 + k - 2].cls))) ||
                 (eq(x, "like") && nx != NULL && like_verb_subject(w, w0, k))))
                x->cls = EN_C_VERB;
            else if ((x->attr & EN_A_PARTICLE) && (nx == NULL || !np_start(x, nx)))
                x->cls = EN_C_PARTICLE;
            break;
        default:
            break;
        }
    }
}

static bool mark_has(const en_pp *p, char c) { return c != 0 && strchr(p->mark, c) != NULL; }

static unsigned mark_count(const en_pp *p, char c)
{
    unsigned k = 0;
    for (const char *s = p->mark; *s != 0; s++)
        k += *s == c;
    return k;
}

static bool sentence_mark(const en_pp *p)
{
    return mark_has(p, '.') || mark_has(p, '?') || mark_has(p, '!') || mark_has(p, ';') || mark_has(p, ':');
}

/* The first word of a run of words that is not a preposition or a conjunction, or -1. */
static int64_t first_open(const en_pw *w, uint32_t a, uint32_t b)
{
    for (uint32_t i = a; i < b; i++)
        if (w[i].cls != EN_C_PREP && w[i].cls != EN_C_PREP_LONG && w[i].cls != EN_C_COORD)
            return i;
    return -1;
}

/* Short noun phrases in a reporting clause: a pronoun, a name or a
   determiner and up to three words. Stop at a verb or a preposition,
   so "she said she was tired" retains its own pitch movement. */
static bool report_np(const en_pw *s, uint32_t n)
{
    if (n == 0 || n > 4)
        return false;
    if (n == 1)
        return s->cls == EN_C_PRO_SUBJ || s->cls == EN_C_PRO_IT || s->cls == EN_C_PRO_OBJ ||
               s->cls == EN_C_REFL || s->cls == EN_C_HER || s->cls == EN_C_CONTENT;
    if (s->cls == EN_C_ART || s->cls == EN_C_POSS || s->cls == EN_C_HER) {
        /* Only allow light modifiers. Keep a full accent on descriptive
           groups such as "the white rabbit" or "the king of England". */
        static const char *const modifiers[] = { "old", "little", "small", "big", "tall", "very", NULL };
        for (uint32_t j = 1; j + 1 < n; j++)
            if (!in_list(&s[j], modifiers))
                return false;
        return s[n - 1].cls == EN_C_CONTENT;
    }
    return n == 2 && s->cap && s->cls == EN_C_CONTENT && s[1].cap && s[1].cls == EN_C_CONTENT;
}

/* US dialogue can end in "said the old man", "Anna said quietly" or
   "she said to him". An intervening comma starts a new accent group. */
static bool us_report(const en_pw *s, uint32_t n)
{
    if (n < 2 || n > 5)
        return false;
    /* A name can also end in -ly ("said Emily"). */
    if (n > 2 && ((!s[n - 1].cap && ends_in(&s[n - 1], "ly")) || eq(&s[n - 1], "again"))) {
        n--;
        if (n > 1 && eq(&s[n - 1], "very"))
            n--;
    }
    if (n < 2)
        return false;
    if ((s->attr & EN_A_REPORT) && (eq(s, "said") || ends_in(s, "ed"))) {
        if (n >= 4 && eq(&s[2], "to"))
            return report_np(s + 1, 1) && report_np(s + 3, n - 3);
        return report_np(s + 1, n - 1);
    }
    for (uint32_t j = 1; j < n; j++) {
        if (!eq(&s[j], "said") && !eq(&s[j], "asked") && !eq(&s[j], "say"))
            continue;
        if (!report_np(s, j))
            return false;
        if (j + 1 == n)
            return true;
        return eq(&s[j + 1], "to") && report_np(s + j + 2, n - j - 2);
    }
    return false;
}

/* True if `ph` is a short reporting clause ("she said", "said John", "she told him", "she said
   softly"). `after_qx` is true when the preceding phrase ended in `?` or `!` rather than `,`. */
static bool is_report_phrase(const en_pw *w, const en_pp *ph, bool after_qx)
{
    const en_pw *fw, *v;

    if (ph->n < 2 || ph->n > 3)
        return false;
    if (mark_has(ph, '?') || mark_has(ph, '!') || mark_has(ph, ';') || mark_has(ph, ':') ||
        strstr(ph->mark, "...") != NULL)
        return false;
    fw = &w[ph->w0];
    if ((fw->attr & EN_A_REPORT) && !ends_in(fw, "ing") &&
        !eq(fw, "say") && !eq(fw, "tell") && !eq(fw, "ask") && !eq(fw, "reply") && !eq(fw, "answer")) {
        /* inverted reporting clause: "said John", "asked she", "said the girl", "said Mr. Brown" */
        const en_pw *s1 = &w[ph->w0 + 1];

        if (after_qx && fw->cap)
            return false;
        if (ph->n == 2)
            return s1->cls == EN_C_PRO_SUBJ || s1->cls == EN_C_PRO_IT ||
                   (s1->cap && s1->cls == EN_C_CONTENT);
        return (s1->cls == EN_C_ART && w[ph->w0 + 2].cls == EN_C_CONTENT) ||
               (s1->cap && s1->cls == EN_C_CONTENT &&
                w[ph->w0 + 2].cap && w[ph->w0 + 2].cls == EN_C_CONTENT);
    }
    v = &w[ph->w0 + 1];
    if (!(v->attr & EN_A_REPORT) || ends_in(v, "ing"))
        return false;
    if (!(fw->cls == EN_C_PRO_SUBJ || fw->cls == EN_C_PRO_IT ||
          (fw->cap && fw->cls == EN_C_CONTENT)))
        return false;
    if (after_qx && fw->cls == EN_C_PRO_SUBJ && !eq(fw, "i") && fw->cap)
        return false;
    if (ph->n == 2)
        return true;
    {
        const en_pw *t = &w[ph->w0 + 2];

        if (t->cls == EN_C_CONTENT && ends_in(t, "ly"))
            return true;
        return !eq(v, "tell") && !eq(v, "ask") && !eq(v, "say") &&
               (t->cls == EN_C_PRO_OBJ || t->cls == EN_C_HER || t->cls == EN_C_PRO_IT ||
                (t->cls == EN_C_PRO_SUBJ && (t->attr & EN_A_OBJ)));
    }
}

/* The phrase codes of the phrases p[a .. b), one sentence. Returns the word that is a question's
   question word, or -1. */
static int64_t sentence_codes(const en_pw *w, en_pp *p, uint32_t a, uint32_t b, bool us)
{
    const en_pp *qph = NULL;
    bool whq = false, orq = false;
    int64_t first = -1;

    for (uint32_t k = a; k < b; k++)
        if (mark_has(&p[k], '?'))
            qph = &p[k];
    if (qph != NULL) {
        first = first_open(w, p[a].w0, qph->w0 + qph->n);
        if (first >= 0 && w[first].cls == EN_C_WH) {
            whq = true;
        } else {                /* an opening the question phrase follows: `Well, when was it?` */
            int64_t f2 = first_open(w, qph->w0, qph->w0 + qph->n);
            if (f2 >= 0 && w[f2].cls == EN_C_WH)
                whq = true, first = f2;
        }
        for (uint32_t i = p[a].w0; i < qph->w0 + qph->n; i++)
            if (eq(&w[i], "or"))
                orq = true;
    }
    for (uint32_t k = a; k < b; k++) {
        en_pp *ph = &p[k];
        const en_pw *fw = &w[ph->w0];
        bool last = k == b - 1;
        unsigned nq = mark_count(ph, '?'), nx = mark_count(ph, '!');

        if (nq + nx >= 2 && nq >= 1)
            ph->type = EN_PT_DOUBLE_QUESTION;
        else if (nq == 1)
            ph->type = whq ? EN_PT_WH_QUESTION : orq ? EN_PT_OR_QUESTION : EN_PT_YES_NO;
        else if (nx >= 2)
            ph->type = EN_PT_DOUBLE_EXCLAMATION;
        else if (nx == 1)
            ph->type = EN_PT_EXCLAMATION;
        else if (mark_has(ph, ';'))
            ph->type = EN_PT_SEMICOLON;
        else if (last || mark_has(ph, ':'))
            ph->type = EN_PT_STATEMENT;
        else
            ph->type = EN_PT_COMMA;
        if (ph->type == EN_PT_YES_NO || ph->type == EN_PT_DOUBLE_QUESTION)
            ph->nuc = EN_PN_LOW, ph->tone_ph = 1, ph->bnd = 1;
        else
            ph->nuc = EN_PN_HIGH, ph->tone_ph = 0, ph->bnd = 0;
        /* rising boundary tone after an opening subordinate phrase */
        if (k == a && ph->type == EN_PT_COMMA && mark_has(ph, ',') && ph->n > 1 &&
            ((fw->attr & EN_A_OPENER) || fw->cls == EN_C_PREP || fw->cls == EN_C_PREP_LONG ||
             fw->cls == EN_C_SUB ||
             ((fw->cls == EN_C_CONTENT || fw->cls == EN_C_LIGHT) && ends_in(fw, "ing"))))
            ph->bnd = 1;
        /* an ellipsis is a comma's phrase with the small rise */
        if (strstr(ph->mark, "...") != NULL && (ph->type == EN_PT_STATEMENT || ph->type == EN_PT_COMMA))
            ph->type = EN_PT_COMMA, ph->nuc = EN_PN_HIGH, ph->tone_ph = 0, ph->bnd = 1;
        /* reporting clause after comma, `?`, or `!` (final or mid-sentence) */
        if (k > a) {
            bool after_comma = mark_has(&p[k - 1], ',') && p[k - 1].nuc != EN_PN_TAG;
            bool after_qx = mark_has(&p[k - 1], '?') || mark_has(&p[k - 1], '!');

            bool report = us && after_comma ? last && us_report(fw, ph->n) :
                          (after_comma || after_qx) && is_report_phrase(w, ph, after_qx);
            if (report)
                ph->nuc = EN_PN_TAG, ph->bnd = 1;
        }
        ph->brk = ((last || mark_has(ph, '.') || mark_has(ph, ':')) &&
                   ph->type != EN_PT_COMMA && ph->type != EN_PT_SEMICOLON) ? EN_PB_SENTENCE : EN_PB_PHRASE;
        /* apply explicit phrase-final tone control annotations */
        switch (ph->tone) {
        case 1: ph->bnd = 1; if (ph->tone_ph == 1 && ph->nuc == EN_PN_LOW) ph->tone_ph = 0; break;
        case 2: ph->nuc = EN_PN_LOW, ph->tone_ph = 0, ph->bnd = 1; break;
        case 3: ph->tone_ph = 1, ph->bnd = 0; break;
        case 4: ph->brk = EN_PB_SLASH; break;
        default: break;
        }
    }
    return whq ? first : -1;
}

/* What may stand inside a subject's noun phrase before its last word, two subjects joined by a
   coordinator among them. */
static bool np_inner(int c)
{
    return c == EN_C_CONTENT || c == EN_C_ART || c == EN_C_POSS || c == EN_C_HER || c == EN_C_DEM ||
           c == EN_C_QUANT || c == EN_C_COORD;
}

/* What stands where a clause's verb begins: an auxiliary, a form of be, a modal, a negative
   contraction of an operator, or a word the rules took for a verb. */
static bool finite_op(int c)
{
    return c == EN_C_BE_SG || c == EN_C_BE || c == EN_C_MODAL || c == EN_C_HAVE || c == EN_C_MAIN_HAVE ||
           c == EN_C_DO || c == EN_C_NEG || c == EN_C_BE_NEG || c == EN_C_VERB;
}

/* Mark candidate internal phrase breaks (`w_break`) on accented words within a phrase: before a
   clause opener (wh-word, subordinator, or non-verb followed by a subject-only pronoun), or at the
   end of a prepositional/`that`-introduced subject before its verb with at least two remaining
   non-`be` words in the phrase. */
static void break_marks(en_pw *w, uint32_t a, uint32_t b)
{
    for (uint32_t i = a; i + 1 < b; i++) {
        en_pw *x = &w[i];
        const en_pw *nx = &w[i + 1];

        if ((x->acc != EN_ACC_ACCENTED && x->acc != EN_ACC_MINOR) || x->n < 2)
            continue;                   /* (a word of one letter is a letter spelt out) */
        if (nx->cls == EN_C_WH || nx->cls == EN_C_SUB ||
            (nx->cls == EN_C_PRO_SUBJ && !(nx->attr & EN_A_OBJ) && x->cls == EN_C_CONTENT)) {
            if (i >= a + 2 && i + 3 < b)     /* two words before it and three after, at least */
                x->brk = EN_WB_CLAUSE;
            continue;
        }
        if (x->acc != EN_ACC_ACCENTED || x->cls != EN_C_CONTENT || !finite_op(nx->cls))
            continue;
        {
            int64_t j = (int64_t)i - 1;
            unsigned after = 0;

            while (j >= (int64_t)a && np_inner(w[j].cls))
                j--;
            if (j < (int64_t)a || !(w[j].cls == EN_C_THAT || w[j].cls == EN_C_PREP ||
                                    w[j].cls == EN_C_PREP_LONG))
                continue;
            for (uint32_t k = i + 1; k < b; k++)
                after += w[k].cls != EN_C_BE_SG && w[k].cls != EN_C_BE;
            if (after >= 2)
                x->brk = EN_WB_SUBJECT;
        }
    }
}

static void word_levels(en_pw *w, en_pp *ph, int64_t qword, bool opens, bool us)
{
    const uint32_t a = ph->w0, b = ph->w0 + ph->n;
    bool full = false;                  /* the last accent earlier in the clause was a full one */
    int64_t cand_last = -1, cand_prev = -1, nuc = -1, forced = -1;

    settle(w, a, ph->n, us);
    for (uint32_t i = a; i < b; i++) {
        en_pw *x = &w[i];
        int c = x->cls;

        if (c == EN_C_PRO_SUBJ || c == EN_C_SUB || c == EN_C_WH || c == EN_C_THAT)
            full = false;               /* a clause begins */
        if ((c == EN_C_CONTENT || c == EN_C_LIGHT || c == EN_C_VERB) && eq(x, "going") && i + 1 < b && eq(&w[i + 1], "to"))
            x->cls = c = EN_C_GOING;
        if (c == EN_C_LIGHT && i + 1 < b && w[i + 1].cls == EN_C_CONTENT && !(w[i + 1].attr & EN_A_STEP)) {
            x->acc = EN_ACC_UNACCENTED; /* a light verb before its complement (item 3) */
        } else if (c == EN_C_VERB || c == EN_C_LIGHT) {
            if (full && !(c == EN_C_VERB && i > a && w[i - 1].cls == EN_C_MODAL)) {
                x->acc = c == EN_C_LIGHT ? EN_ACC_UNACCENTED : EN_ACC_MINOR;
                full = false;
            } else {
                x->acc = EN_ACC_ACCENTED;
                full = true;
            }
        } else if (c == EN_C_NEG) {
            /* after a full accent, or after the question word, it gives up its own; the verb after
               it is then a verb after a full accent, as any other (item 3) */
            if (full || (i > a && w[i - 1].cls == EN_C_WH)) {
                x->acc = EN_ACC_WEAK;
                full = false;
            } else {
                x->acc = EN_ACC_ACCENTED;
                full = true;
            }
        } else if (c == EN_C_CONTR && (x->attr & EN_A_STEP)) {
            x->acc = EN_ACC_UNACCENTED;     /* the contraction of existential there */
        } else if (c == EN_C_DEM && i == a && opens && !(x->attr & EN_A_THAT)) {
            /* A subject before be ("this is") has less prominence than a
               determiner ("this computer"). */
            x->acc = us && i + 1 < b && (w[i + 1].cls == EN_C_BE_SG || w[i + 1].cls == EN_C_BE)
                     ? EN_ACC_UNACCENTED : EN_ACC_ACCENTED;
            full = true;
        } else if ((c == EN_C_SUB || c == EN_C_BE) && x->vowel == 0 && x->n > 0) {
            x->acc = EN_ACC_UNACCENTED;     /* a subordinator or a form of be of more than one
                                               syllable (because, whether, unless; being) */
        } else if (us && eq(x, "just") && i + 1 < b && (i == a || w[i - 1].cls != EN_C_ART)) {
            x->acc = EN_ACC_WEAK;         /* just a moment, I just saw it */
        } else if (us && (eq(x, "might") || eq(x, "about"))) {
            x->acc = EN_ACC_UNACCENTED;
        } else if (us && eq(x, "then") && i + 1 < b) {
            x->acc = EN_ACC_ACCENTED;
            full = true;
        } else if (content_like(x) && (x->attr & EN_A_STEP) && i + 1 < b) {
            x->acc = EN_ACC_UNACCENTED;     /* a deictic adverb inside its phrase */
        } else if (content_like(x)) {
            x->acc = EN_ACC_ACCENTED;
            full = true;
        } else {
            x->acc = base_level(c, x->attr);
            /* Keep the preposition's full vowel at a phrase opening (as, at)
               or after an unstressed function word (it in, was in). */
            if (us && c == EN_C_PREP && ((i == a && (eq(x, "as") || eq(x, "at"))) ||
                (i > a && eq(x, "in") && w[i - 1].acc <= EN_ACC_WEAK)))
                x->acc = EN_ACC_WEAK;
            /* stranded phrase-final preposition stays unaccented in its full form */
            if (i == b - 1 && b - a > 1 && (c == EN_C_PREP || c == EN_C_PREP_LONG))
                x->acc = EN_ACC_UNACCENTED;
            /* pronominal "some" keeps its full vowel when phrase-final or before a verb/deictic */
            if (c == EN_C_QUANT && (x->attr & EN_A_WEAK) &&
                (i == b - 1 ? b - a > 1 :
                 (is_aux_op(w[i + 1].cls) || w[i + 1].cls == EN_C_MAIN_DO ||
                  is_deictic_adv(&w[i + 1]))))
                x->acc = EN_ACC_UNACCENTED;
            /* phrase-initial coordinator preserves its full vowel */
            if (i == a && c == EN_C_COORD && x->acc == EN_ACC_REDUCED)
                x->acc = EN_ACC_WEAK;
        }
    }
    /* How usually leads into the next accent. Keep its question contour
       even when the word itself is weak. What also opens exclamations. */
    if (qword >= a && qword < b) {
        if (!us || !eq(&w[qword], "how") || (qword + 1 < b &&
            (eq(&w[qword + 1], "many") || eq(&w[qword + 1], "much"))))
            w[qword].acc = EN_ACC_ACCENTED;
    } else if (us && opens && eq(&w[a], "what")) {
        w[a].acc = EN_ACC_ACCENTED;
    }
    /* explicit emphasis annotations override default word accent levels */
    for (uint32_t i = a; i < b; i++) {
        en_pw *x = &w[i];
        if (x->emph == EN_EMPH_NONE)
            continue;
        switch (x->emph) {
        case -1: x->acc = EN_ACC_WEAK; break;
        case 0:  x->acc = EN_ACC_UNACCENTED; break;
        case 2: case 3: case 4: forced = i; break;
        default: break;
        }
    }
    /* nuclear accent falls on the last accentable word (skipping trailing deictic adverbs unless
       stranded, or picking up phrase-final auxiliaries/copulas) */
    for (uint32_t i = a; i < b; i++)
        if (w[i].acc >= EN_ACC_UNACCENTED && accentable(&w[i]) &&
            !(w[i].emph == -1 || w[i].emph == 0)) {
            cand_prev = cand_last;
            cand_last = i;
        }
    if (w[b - 1].cls == EN_C_REFL && w[b - 1].emph == EN_EMPH_NONE)
        cand_prev = cand_last, cand_last = b - 1;
    {
        int64_t t = -1;
        for (uint32_t i = a; i < b; i++)
            if (verbal_fn(w[i].cls))
                t = i;
        /* In a wh-question a content word before the final copula
           carries the fall: "what TIME is it?", but "what IS it?". */
        if (us && ph->type == EN_PT_WH_QUESTION && t > cand_last && cand_last > qword &&
            w[t].emph == EN_EMPH_NONE &&
            (w[t].cls == EN_C_BE_SG || w[t].cls == EN_C_BE) && t + 2 == b &&
            leaning(w[t + 1].cls) && !eq(&w[cand_last], "one") && !eq(&w[cand_last], "much"))
            t = -1;
        if (t >= 0 && t > cand_last) {
            bool lean = true;
            for (uint32_t j = (uint32_t)t + 1; j < b; j++)
                lean = lean && leaning(w[j].cls);
            if (lean && w[t].emph == EN_EMPH_NONE)
                cand_prev = cand_last, cand_last = t;
        }
    }
    /* Direct questions ending in a demonstrative focus it ("what is
       THAT?"). A preceding noun keeps that role in "what COLOR is that?". */
    if (us && qword >= a && qword < b && ph->type == EN_PT_WH_QUESTION &&
        b == qword + 3 && (w[b - 2].cls == EN_C_BE_SG || w[b - 2].cls == EN_C_BE) &&
        (w[b - 1].cls == EN_C_DEM || (eq(&w[qword], "how") && eq(&w[b - 1], "you"))) &&
        w[b - 1].emph == EN_EMPH_NONE)
        cand_last = b - 1;
    /* standalone question tag (quirk-1985 ch. 11): after a negative operator or do, accent falls on
       the pronoun and the operator stays weak */
    if (b - a == 2 && w[a].emph == EN_EMPH_NONE && w[a + 1].emph == EN_EMPH_NONE &&
        (((w[a].cls == EN_C_NEG || w[a].cls == EN_C_BE_NEG) &&
          (w[a + 1].cls == EN_C_PRO_SUBJ || w[a + 1].cls == EN_C_PRO_IT)) ||
         (w[a].cls == EN_C_DO && w[a + 1].cls == EN_C_PRO_SUBJ))) {
        w[a].acc = EN_ACC_WEAK;
        cand_prev = -1, cand_last = a + 1;
    }
    if (cand_last < 0) {
        for (uint32_t i = a; i < b; i++)
            if (!(w[i].emph == -1 || w[i].emph == 0))
                cand_last = i;
        if (cand_last < 0 && b > a)
            cand_last = b - 1;
    }
    if (ph->nuc == EN_PN_ADDRESS || ph->nuc == EN_PN_TAG) {
        /* a tag has no nuclear accent; an adverb tag and a reporting clause none at all */
        if (ph->nuc == EN_PN_TAG)
            for (uint32_t i = a; i < b; i++)
                if (w[i].acc >= EN_ACC_MINOR)
                    w[i].acc = EN_ACC_UNACCENTED;
    } else if (forced >= 0) {
        nuc = forced;
    } else if (cand_last >= 0) {
        nuc = cand_last;
        /* Again trails a content word ("start again") but carries the
           accent after a pronoun or try ("try again", "play it again"). */
        bool trailing = us && cand_prev >= 0 &&
                        cand_prev == nuc - 1 &&
                        ((eq(&w[nuc], "about") && w[cand_prev].cls != EN_C_WH) ||
                         (eq(&w[nuc], "again") &&
                          !eq(&w[cand_prev], "try") && !eq(&w[cand_prev], "tried")));
        if (((w[nuc].attr & EN_A_STEP) || trailing) && cand_prev >= 0) {
            w[nuc].acc = EN_ACC_UNACCENTED;
            nuc = cand_prev;
        }
    }
    if (nuc >= 0) {
        en_pw *x = &w[nuc];
        x->acc = x->emph == 3 ? EN_ACC_HEAVY : x->emph == 4 ? EN_ACC_VERY_HEAVY : EN_ACC_NUCLEAR;
        if (x->emph == 3 || x->emph == 4) {         /* the accented word before it loses its accent */
            for (int64_t j = nuc - 1; j >= a; j--)
                if (w[j].acc >= EN_ACC_MINOR) {
                    w[j].acc = EN_ACC_UNACCENTED;
                    break;
                }
        }
    }
    /* rising questions deaccent the accented word immediately preceding the nucleus */
    if ((ph->type == EN_PT_YES_NO || ph->type == EN_PT_DOUBLE_QUESTION) && nuc >= 0) {
        for (int64_t j = nuc - 1; j >= a; j--) {
            /* In US questions only an adjacent accent competes with the
               rise. Keep "see" prominent in "did you see the dog?". */
            if (us && w[j].acc <= EN_ACC_WEAK)
                break;
            if (w[j].acc >= EN_ACC_MINOR) {
                w[j].acc = EN_ACC_UNACCENTED;
                break;
            }
        }
    }
    /* single-word phrases retain nuclear w_accent internally without emitting a nuclear accent mark */
    bool bare = ph->n == 1 && w[a].acc == EN_ACC_NUCLEAR && w[a].emph == EN_EMPH_NONE;

    for (uint32_t i = a; i < b; i++) {
        en_pw *x = &w[i];

        x->wtype = EN_WT_PLAIN, x->step = 0, x->wemph = EN_WE_NONE, x->brk = EN_WB_NONE;
        if ((int64_t)i == nuc && ph->nuc == EN_PN_LOW && x->acc == EN_ACC_NUCLEAR)
            x->wtype = EN_WT_LOW;                   /* the nuclear word of a low nuclear tone */
        if (x->emph != EN_EMPH_NONE) {
            x->wemph = x->emph == 4 ? EN_WE_VERY_HEAVY : EN_WE_EMPHASIS;
            if (x->emph == 3 || x->emph == 4)
                x->step = 1;
            if (x->emph == 4)
                x->wtype = EN_WT_RISE;
        }
        if (x->shape != 0) {                        /* accent shape annotation */
            x->wemph = EN_WE_SHAPE;
            switch (x->shape) {
            case 'l': x->wtype = EN_WT_LOW; break;
            case 's': x->wtype = EN_WT_STEP_LOW; x->step = 1; break;
            case 'r': x->wtype = EN_WT_RISE; x->step = 1; break;
            case 'f': x->wtype = EN_WT_FALL; x->step = 1; break;
            case 'd': x->step = 1; break;
            default: break;
            }
        }
        switch (x->acc) {
        case EN_ACC_REDUCED: case EN_ACC_WEAK: x->level = -1; break;
        case EN_ACC_UNACCENTED:                x->level = 0; break;
        case EN_ACC_NUCLEAR:                   x->level = bare ? 1 : 2; break;
        case EN_ACC_HEAVY:                     x->level = 3; break;
        case EN_ACC_VERY_HEAVY:                x->level = 4; break;
        default:                               x->level = 1; break;
        }
    }
    break_marks(w, a, b);
}

int en_pros_plan(en_func_lookup look, const void *ctx, en_pw *w, uint32_t nw, en_pp *p, uint32_t np, bool us)
{
    uint32_t next = 0, s0 = 0;

    if (look == NULL || (nw != 0 && w == NULL) || (np != 0 && p == NULL))
        return -1;
    for (uint32_t k = 0; k < np; k++) {             /* the phrases cover the words in order */
        if (p[k].w0 != next || p[k].n == 0 || p[k].n > nw - next)
            return -1;
        next += p[k].n;
        p[k].mark[sizeof p[k].mark - 1] = 0;
    }
    if (next != nw)
        return -1;
    for (uint32_t i = 0; i < nw; i++)
        lex(look, ctx, &w[i]);
    for (uint32_t k = 0; k < np; k++) {
        bool qx_report = !mark_has(&p[k], '.') && !mark_has(&p[k], ';') && !mark_has(&p[k], ':') &&
                         (mark_has(&p[k], '?') || mark_has(&p[k], '!')) &&
                         k + 1 < np && is_report_phrase(w, &p[k + 1], true);

        if ((sentence_mark(&p[k]) && !qx_report) || k == np - 1) {
            int64_t qword = sentence_codes(w, p, s0, k + 1, us);

            for (uint32_t j = s0; j <= k; j++)
                word_levels(w, &p[j], qword, j == s0, us);
            s0 = k + 1;
        }
    }
    return 0;
}
