/*
 * lang/es/src/phrase.c -- Spanish phrase-level prosody and cross-word sandhi: word accent levels,
 * phrase types, boundary tones, and reduction/allophony of unstressed words.
 *
 * Numeric prosody codes are looked up by name from codes.tsv via clarus_front_code. Closed-class word
 * tags come from table/func (Riegel et al. / Spanish grammar categories).
 */
#include <string.h>

#include "es.h"
#include "lang/langdata.h"
#include "pack/schema.h"

enum {                                  /* the classes of table/func, as bits */
    CL_ART = 1u << 0, CL_PREP = 1u << 1, CL_CONJ = 1u << 2, CL_SUB = 1u << 3, CL_CLITIC = 1u << 4,
    CL_POSS = 1u << 5, CL_DEM = 1u << 6, CL_PRON = 1u << 7, CL_WH = 1u << 8, CL_AUX = 1u << 9,
    CL_PPRON = 1u << 10, CL_NEG = 1u << 11, CL_DEG = 1u << 12, CL_COP = 1u << 13
};

static const struct { const char *name; unsigned bit; } CLASS_NAME[] = {
    { "art", CL_ART }, { "prep", CL_PREP }, { "conj", CL_CONJ }, { "sub", CL_SUB }, { "clitic", CL_CLITIC },
    { "poss", CL_POSS }, { "dem", CL_DEM }, { "pron", CL_PRON }, { "wh", CL_WH }, { "aux", CL_AUX },
    { "ppron", CL_PPRON }, { "cop", CL_COP }, { "neg", CL_NEG }, { "deg", CL_DEG }
};

/* Base accent levels by closed class (-1 unaccented weak, 0 deaccented, 1 accented). */
#define LEVELS_WEAK (CL_ART | CL_PREP | CL_CONJ | CL_SUB | CL_CLITIC | CL_POSS | CL_NEG | CL_DEG)
#define LEVELS_ZERO (CL_AUX | CL_COP | CL_DEM)

typedef struct es_codes {
    int32_t acc_weak, acc_zero, acc_minor, acc_nuclear, acc_heavy, acc_vheavy;
    int32_t wtype_plain, wtype_low, wtype_rise, wtype_step_low, wtype_fall, wtype_after;
    int32_t wstep_none, wstep_stepped, wemph_none, wemph_emph, wemph_shape, wemph_vheavy, wbrk_none;
    int32_t pt_statement, pt_comma, pt_semicolon, pt_yesno, pt_dquestion, pt_excl, pt_dexcl, pt_or, pt_wh;
    int32_t pn_flat, pn_final, pn_excl, pn_address, pn_tag;
    int32_t pp_low, pp_high, pb_low, pb_high, brk_phrase, brk_sentence;
} es_codes;

static int get_codes(const clarus_langdata *d, es_codes *c)
{
    static const struct { const char *col, *name; size_t off; } R[] = {
        { "w_accent", "weak", offsetof(es_codes, acc_weak) }, { "w_accent", "unaccented", offsetof(es_codes, acc_zero) },
        { "w_accent", "minor", offsetof(es_codes, acc_minor) }, { "w_accent", "nuclear", offsetof(es_codes, acc_nuclear) },
        { "w_accent", "heavy", offsetof(es_codes, acc_heavy) }, { "w_accent", "very-heavy", offsetof(es_codes, acc_vheavy) },
        { "w_type", "plain", offsetof(es_codes, wtype_plain) }, { "w_type", "low", offsetof(es_codes, wtype_low) },
        { "w_type", "rise", offsetof(es_codes, wtype_rise) }, { "w_type", "step-low", offsetof(es_codes, wtype_step_low) },
        { "w_type", "fall", offsetof(es_codes, wtype_fall) }, { "w_type", "after-emphasis", offsetof(es_codes, wtype_after) },
        { "w_step", "none", offsetof(es_codes, wstep_none) }, { "w_step", "stepped", offsetof(es_codes, wstep_stepped) },
        { "w_emph", "none", offsetof(es_codes, wemph_none) }, { "w_emph", "emphasis", offsetof(es_codes, wemph_emph) },
        { "w_emph", "shape", offsetof(es_codes, wemph_shape) }, { "w_emph", "very-heavy", offsetof(es_codes, wemph_vheavy) },
        { "w_break", "none", offsetof(es_codes, wbrk_none) },
        { "p_type", "statement", offsetof(es_codes, pt_statement) }, { "p_type", "comma", offsetof(es_codes, pt_comma) },
        { "p_type", "semicolon", offsetof(es_codes, pt_semicolon) }, { "p_type", "yes-no", offsetof(es_codes, pt_yesno) },
        { "p_type", "double-question", offsetof(es_codes, pt_dquestion) },
        { "p_type", "exclamation", offsetof(es_codes, pt_excl) }, { "p_type", "double-exclam", offsetof(es_codes, pt_dexcl) },
        { "p_type", "or-question", offsetof(es_codes, pt_or) }, { "p_type", "wh-question", offsetof(es_codes, pt_wh) },
        { "p_nuclear", "flat", offsetof(es_codes, pn_flat) }, { "p_nuclear", "final", offsetof(es_codes, pn_final) },
        { "p_nuclear", "exclamation", offsetof(es_codes, pn_excl) }, { "p_nuclear", "address", offsetof(es_codes, pn_address) },
        { "p_nuclear", "tag", offsetof(es_codes, pn_tag) },
        { "p_phrase", "low", offsetof(es_codes, pp_low) }, { "p_phrase", "high", offsetof(es_codes, pp_high) },
        { "p_boundary", "low", offsetof(es_codes, pb_low) }, { "p_boundary", "high", offsetof(es_codes, pb_high) },
        { "p_break", "phrase", offsetof(es_codes, brk_phrase) }, { "p_break", "sentence", offsetof(es_codes, brk_sentence) }
    };
    int bad = 0;

    for (size_t i = 0; i < sizeof R / sizeof R[0]; i++)
        bad |= clarus_langdata_code(d, R[i].col, R[i].name, (int32_t *)((char *)c + R[i].off));
    return bad != 0 ? CLARUS_E_DATA : 0;
}

static const clarus_pk_table *func_table(const clarus_langdata *d, size_t *size)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/func") : NULL;

    if (e == NULL || e->size < sizeof(clarus_pk_table))
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
}

int es_pros_ready(const clarus_langdata *d)
{
    es_codes c;
    size_t size;

    if (d == NULL)
        return CLARUS_E_ARG;
    if (func_table(d, &size) == NULL)
        return CLARUS_E_DATA;
    return get_codes(d, &c);
}

/* the classes of a written form in the table of the grammar's closed classes */
static unsigned classes_of(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    size_t size, len = 0;
    const clarus_pk_table *t = func_table(d, &size);
    const uint8_t *f;
    int row;
    unsigned bits = 0;

    if (t == NULL || n == 0 || (row = clarus_pk_table_find(t, size, s, n)) < 0)
        return 0;
    f = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    while (f != NULL && len != 0) {
        size_t k = 0;

        while (k < len && f[k] != ',')
            k++;
        for (size_t i = 0; i < sizeof CLASS_NAME / sizeof CLASS_NAME[0]; i++)
            if (strlen(CLASS_NAME[i].name) == k && memcmp(CLASS_NAME[i].name, f, k) == 0)
                bits |= CLASS_NAME[i].bit;
        if (k == len)
            break;
        f += k + 1;
        len -= k + 1;
    }
    return bits;
}

/* ---- the plan ---------------------------------------------------------------------------------- */

typedef struct pw {
    unsigned cls;
    int      base;          /* -1, 0, 1: what the class gives */
    int      acc;           /* the level the word gets in its phrase */
} pw;

static int base_level(unsigned cls)
{
    if (ES_CONV(ES_CV_A1) && (cls & LEVELS_WEAK) != 0)
        return -1;
    if (ES_CONV(ES_CV_A2) && (cls & LEVELS_ZERO) != 0)
        return 0;
    return 1;
}

static int count_of(const char *m, char c)
{
    int k = 0;

    for (; *m != 0; m++)
        k += *m == c;
    return k;
}

/* Phrase kind inferred from trailing punctuation, opening words, and disjunctive `o`. */
typedef enum { K_STATEMENT, K_COMMA, K_SEMI, K_YESNO, K_DQUEST, K_EXCL, K_DEXCL, K_OR, K_WH } kind_t;

static bool is_word(const uint8_t *s, size_t n, const char *w)
{
    return strlen(w) == n && memcmp(s, w, n) == 0;
}

static kind_t phrase_kind(clarus_front *fe, const clarus_stretch *u, uint32_t k)
{
    const clarus_phrase *ph = &u->phrase[k];
    const char *m = (const char *)u->word[ph->word0 + ph->nword - 1].after;
    const clarus_langdata *d = clarus_front_data(fe);

    if (strchr(m, '?') != NULL) {
        bool has_o = false;

        if (strchr(m, '!') != NULL || count_of(m, '?') >= 2)
            return K_DQUEST;
        for (uint32_t j = 0; j < ph->nword; j++) {
            const uint8_t *s;
            size_t n;
            bool cap;

            if (clarus_front_word_text(fe, ph->word0 + j, &s, &n, &cap) == 0 && is_word(s, n, "o"))
                has_o = true;
        }
        if (has_o)
            return K_OR;
        if (ph->nword < 2)
            return K_YESNO;
        /* leading short function words, then an interrogative that carries its accent */
        for (uint32_t i = 0; i < ph->nword; i++) {
            const uint8_t *s;
            size_t n;
            bool cap;
            unsigned cl;

            if (clarus_front_word_text(fe, ph->word0 + i, &s, &n, &cap) != 0)
                break;
            cl = classes_of(d, s, n);
            if ((cl & CL_WH) != 0)
                return K_WH;
            if (!((cl & CL_CONJ) != 0 || ((cl & CL_PREP) != 0 && n <= 3)))
                break;
        }
        return K_YESNO;
    }
    if (strchr(m, '!') != NULL)
        return count_of(m, '!') >= 2 ? K_DEXCL : K_EXCL;
    if (strchr(m, ';') != NULL)
        return K_SEMI;
    if (strchr(m, ',') != NULL || strstr(m, "...") != NULL)
        return K_COMMA;
    if (m[0] == 0 && k + 1 < u->nphrase)
        return K_COMMA;                 /* a bracket, a dash or an inverted mark ended it */
    return K_STATEMENT;
}

/* The emphasis annotation that governs word i (the last among the items before it), or -2 for none. */
static int emphasis_of(const clarus_stretch *u, uint32_t i)
{
    const clarus_word *x = &u->word[i];
    int e = -2;

    for (uint32_t k = 0; k < x->nctl && (uint32_t)x->ctl0 + k < u->nctl; k++) {
        const clarus_ctl *c = &u->ctl[x->ctl0 + k];

        if (c->kind == CLARUS_C_EMPHASIS && c->value >= -1 && c->value <= 4)
            e = (int)c->value;
    }
    return e;
}

/* A phrase-final tone annotation standing after the phrase's last word and before the next word:
   it acts only when a mark ends the phrase. */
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

/* is the word the name of a letter (the Ortografia's closed class, table/letters)? */
static bool is_letter_name(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/letters") : NULL;
    const clarus_pk_table *t;

    if (e == NULL || e->size < sizeof(clarus_pk_table))
        return false;
    t = (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
    for (uint32_t r = 0; r < t->nrow; r++) {
        size_t len = 0;
        const uint8_t *name = clarus_pk_table_cell(t, e->size, r, 1, &len);

        if (name != NULL && len == n && memcmp(name, s, n) == 0)
            return true;
    }
    return false;
}

/* an adverb of manner in -mente, by its ending: a word of five letters or more */
static bool is_mente(const uint8_t *s, size_t n)
{
    return n >= 8 && memcmp(s + n - 5, "mente", 5) == 0;
}

int es_phrase(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    es_codes c;
    const bool la = es_dialect_of(d) == ES_LATAM;
    pw *w;
    int *emph;
    const bool spelling = clarus_front_state(fe) != NULL && (clarus_front_state(fe)->text_mode == 1 || clarus_front_state(fe)->text_mode == 2);
    int rc;

    if (u == NULL || d == NULL)
        return CLARUS_E_ARG;
    if (u->nword == 0)
        return 0;
    if ((rc = get_codes(d, &c)) != 0)
        return rc;
    w = clarus_arena_alloc(clarus_front_arena(fe), sizeof *w * u->nword, _Alignof(pw));
    emph = clarus_arena_alloc(clarus_front_arena(fe), sizeof *emph * u->nword, _Alignof(int));
    if (w == NULL || emph == NULL)
        return CLARUS_E_NOMEM;
    for (uint32_t i = 0; i < u->nword; i++) {
        const uint8_t *s = NULL;
        size_t n = 0;
        bool cap = false;

        if (clarus_front_word_text(fe, i, &s, &n, &cap) != 0)
            n = 0;
        /* a letter said by its name is no word of the closed classes (`de`, `e`, `o` the letters) */
        w[i].cls = ES_CONV(ES_CV_F3) && (u->word[i].flags & CLARUS_W_LETTER) != 0 ? 0 : classes_of(d, s, n);
        if (ES_CONV(ES_CV_F3) && w[i].cls != 0 && spelling && is_letter_name(d, s, n)) {
            const uint8_t *t2 = NULL;
            size_t n2 = 0;
            bool cap2;

            /* in the spelling modes a name that is not the start of "con tilde" or "con diéresis" is a letter, not a word */
            if (!(i + 1 < u->nword && clarus_front_word_text(fe, i + 1, &t2, &n2, &cap2) == 0 && n2 == 3 &&
                  memcmp(t2, "con", 3) == 0))
                w[i].cls = 0;
        }
        w[i].base = base_level(w[i].cls);
        w[i].acc = w[i].base;
        emph[i] = ES_CONV(ES_CV_F1) ? emphasis_of(u, i) : -2;
        if (emph[i] == -1)
            w[i].base = -1;
        else if (emph[i] == 0)
            w[i].base = 0;
        else if (emph[i] >= 1)
            w[i].base = 1;
    }
    /* phrase-initial copula takes an accent (ES_CV_A3) */
    for (uint32_t k = 0; ES_CONV(ES_CV_A3) && k < u->nphrase; k++) {
        uint32_t w0 = u->phrase[k].word0;

        if (emph[w0] == -2 && (w[w0].cls & CL_COP) != 0)
            w[w0].base = 1;
    }
    for (uint32_t k = 0; k < u->nphrase; k++) {
        clarus_phrase *ph = &u->phrase[k];
        kind_t kind = phrase_kind(fe, u, k);
        uint32_t w0 = ph->word0, nw = ph->nword, nuc = nw - 1;
        bool last_zero, forced_early = false;
        int forced = -1;
        int32_t type, nuclear, tone, bnd, brk;
        int32_t wtype_nuc;

        /* the nuclear word: the last that has an accent of its own, else the last that has none denied,
           else the last */
        {
            bool found = false;

            for (uint32_t i = nw; i > 0 && !found; i--)
                if (w[w0 + i - 1].base >= 1)
                    nuc = i - 1, found = true;
            for (uint32_t i = nw; i > 0 && !found; i--)
                if (w[w0 + i - 1].base == 0 && emph[w0 + i - 1] != 0)
                    nuc = i - 1, found = true;
            for (uint32_t i = 0; i < nw; i++)
                if (emph[w0 + i] >= 2)
                    forced = (int)i;
        }
        if (forced >= 0) {                      /* emphasis levels 2..4 force the phrase nuclear accent */
            nuc = (uint32_t)forced;
            forced_early = nuc + 1 < nw;
        }
        for (uint32_t i = 0; i < nw; i++)
            w[w0 + i].acc = i == nuc ? 2 : w[w0 + i].base;
        if (forced >= 0) {
            int e = emph[w0 + nuc];

            w[w0 + nuc].acc = e == 3 ? 3 : e == 4 ? 4 : 2;
            if (e >= 3)                         /* the nearest word before it that has an accent gives it up */
                for (int j = (int)nuc - 1; j >= 0; j--)
                    if (w[w0 + j].acc >= 1) {
                        w[w0 + j].acc = 0;
                        break;
                    }
            for (uint32_t i = nuc + 1; i < nw; i++)     /* after it nothing is accented */
                if (w[w0 + i].acc >= 0)
                    w[w0 + i].acc = 0;
        }
        /* in a question that asks yes or no, the word before the nuclear one gives its accent up */
        if (ES_CONV(ES_CV_B1) && kind == K_YESNO && forced < 0 && nuc >= 1 && w[w0 + nuc - 1].base == 1)
            w[w0 + nuc - 1].acc = 0;
        last_zero = w[w0 + nw - 1].base == 0;

        brk = c.brk_sentence;
        tone = c.pp_low;
        bnd = c.pb_low;
        nuclear = c.pn_flat;
        wtype_nuc = c.wtype_plain;
        switch (kind) {
        case K_COMMA:
            type = c.pt_comma, brk = c.brk_phrase, nuclear = c.pn_final, tone = c.pp_high;
            wtype_nuc = c.wtype_low;
            /* in Castilian, a comma before a coordinator or subordinator stays low (ES_CV_B2) */
            if (ES_CONV(ES_CV_B2) && !la && k + 1 < u->nphrase && (w[u->phrase[k + 1].word0].cls & (CL_CONJ | CL_SUB)) != 0)
                tone = c.pp_low;
            if (strstr((const char *)u->word[w0 + nw - 1].after, "...") != NULL)
                bnd = c.pb_high, tone = c.pp_low;
            break;
        case K_SEMI:
            type = c.pt_semicolon, brk = c.brk_phrase;
            nuclear = la || nw < 2 || last_zero ? c.pn_flat : c.pn_final;
            wtype_nuc = la ? c.wtype_plain : c.wtype_low;
            break;
        case K_YESNO:
        case K_DQUEST:
            type = kind == K_YESNO ? c.pt_yesno : c.pt_dquestion;
            nuclear = c.pn_final, tone = c.pp_high, bnd = c.pb_high, wtype_nuc = c.wtype_low;
            break;
        case K_OR:
            type = c.pt_or;
            nuclear = la || nw < 2 || last_zero ? c.pn_flat : c.pn_final;
            wtype_nuc = la ? c.wtype_plain : c.wtype_low;
            break;
        case K_WH:
            type = c.pt_wh;
            nuclear = la || nw < 2 || last_zero ? c.pn_flat : c.pn_final;
            tone = la ? c.pp_low : c.pp_high, bnd = la ? c.pb_low : c.pb_high;
            wtype_nuc = la ? c.wtype_plain : c.wtype_low;
            break;
        case K_EXCL:
        case K_DEXCL:
            type = kind == K_EXCL ? c.pt_excl : c.pt_dexcl;
            nuclear = c.pn_excl, wtype_nuc = c.wtype_rise;
            break;
        default:
            type = c.pt_statement;
            nuclear = la || nw < 2 || last_zero ? c.pn_flat : c.pn_final;
            wtype_nuc = la || nw < 2 || last_zero ? c.wtype_plain : c.wtype_low;
            break;
        }
        if (forced_early && (kind == K_STATEMENT || kind == K_COMMA || kind == K_SEMI || kind == K_OR || kind == K_WH)) {
            nuclear = c.pn_flat;                /* the accent is not on the last word: no falling nuclear tone */
            wtype_nuc = c.wtype_plain;
        }
        /* in Castilian, a comma before a final single -mente adverb stays low (ES_CV_B3) */
        if (ES_CONV(ES_CV_B3) && kind == K_COMMA && !la && k + 2 == u->nphrase && u->phrase[k + 1].nword == 1) {
            const uint8_t *s = NULL;
            size_t n = 0;
            bool cap;

            if (clarus_front_word_text(fe, u->phrase[k + 1].word0, &s, &n, &cap) == 0 && is_mente(s, n) &&
                emph[u->phrase[k + 1].word0] == -2)
                tone = c.pp_low;
        }
        ph->type = (int16_t)type;
        ph->nuclear = (int16_t)nuclear;
        ph->tone = (int16_t)tone;
        ph->boundary = (int16_t)bnd;
        ph->brk = (int16_t)brk;
        ph->final_tone = tone_after(u, w0 + nw - 1);
        {
            bool bare = nw == 1 && w[w0].acc == 2 && emph[w0] == -2;

            for (uint32_t i = 0; i < nw; i++) {
                clarus_word *x = &u->word[w0 + i];
                int a = w[w0 + i].acc;
                int e = emph[w0 + i];
                uint8_t sh = x->shape;

                x->accent = (int16_t)(a == 4 ? c.acc_vheavy : a == 3 ? c.acc_heavy : a == 2 ? c.acc_nuclear
                                    : a == 1 ? c.acc_minor : a == 0 ? c.acc_zero : c.acc_weak);
                x->type = (int16_t)(i == nuc ? wtype_nuc : c.wtype_plain);
                if (forced >= 0 && i > nuc && a >= 0)
                    x->type = (int16_t)c.wtype_after;
                x->step = (int16_t)c.wstep_none;
                x->emph = (int16_t)c.wemph_none;
                x->brk = (int16_t)c.wbrk_none;
                if (e != -2) {
                    x->emph = (int16_t)(e == 4 ? c.wemph_vheavy : c.wemph_emph);
                    if (e >= 3)
                        x->step = (int16_t)c.wstep_stepped;
                    if (e == 4)
                        x->type = (int16_t)c.wtype_rise;
                    else if (e >= 0 && e != 2 && i == nuc && a < 3)
                        x->type = (int16_t)(i == nuc ? wtype_nuc : c.wtype_plain);
                }
                if (sh >= 'A' && sh <= 'Z')
                    sh = (uint8_t)(sh + 32);
                if (sh != 0) {                  /* explicit emphasis accent shapes */
                    x->emph = (int16_t)c.wemph_shape;
                    switch (sh) {
                    case 'l': x->type = (int16_t)c.wtype_low; break;
                    case 's': x->type = (int16_t)c.wtype_step_low, x->step = (int16_t)c.wstep_stepped; break;
                    case 'r': x->type = (int16_t)c.wtype_rise, x->step = (int16_t)c.wstep_stepped; break;
                    case 'f': x->type = (int16_t)c.wtype_fall, x->step = (int16_t)c.wstep_stepped; break;
                    case 'd': x->step = (int16_t)c.wstep_stepped; break;
                    default: break;
                    }
                }
                x->level = (int8_t)(a == 2 && bare ? 1 : a);
            }
        }
    }
    return 0;
}

/* the id of the phoneme written `sym` in the language's inventory, or -1 */
static int phoneme_id(const clarus_langdata *d, char sym)
{
    for (uint32_t i = 0; i < d->inv.nphoneme; i++)
        if (d->inv.phoneme[i].sym[0] == sym && d->inv.phoneme[i].sym[1] == 0)
            return (int)i;
    return -1;
}

/* Post-lexical sandhi: unstressed monosyllables lose lexical stress, and initial `y` after a
   vowel-final word (with no break) takes the intervocalic palatal realization. */
int es_sandhi(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    int ph_L = phoneme_id(d, 'L'), ph_Y = phoneme_id(d, 'Y');

    if (u == NULL)
        return 0;
    for (uint32_t i = 0; i < u->nword; i++) {
        uint32_t count = 0, only = 0, first_syl = 0;
        bool have_first = false;

        for (uint32_t s = 0; s < u->nsyl; s++)
            if (u->syl[s].word == i) {
                count++, only = s;
                if (!have_first)
                    first_syl = s, have_first = true;
            }
        if (ES_CONV(ES_CV_C1) && u->word[i].level == -1 && count == 1)
            u->syl[only].stress = 0;
        if (ES_CONV(ES_CV_C2) && es_dialect_of(d) == ES_CASTILIAN && i > 0 && have_first && ph_L >= 0 && ph_Y >= 0 &&
            u->word[i].nbrk_before == 0 && u->word[i].phrase == u->word[i - 1].phrase) {
            const uint8_t *s = NULL;
            size_t n = 0;
            bool cap;
            uint32_t p0 = u->syl[first_syl].phone0, pe = 0;
            bool prev_vowel = false;

            if (clarus_front_word_text(fe, i, &s, &n, &cap) == 0 && n > 0 && s[0] == 'y' &&
                u->phone[p0].ph == (uint16_t)ph_L) {
                for (uint32_t t = 0; t < u->nsyl; t++)
                    if (u->syl[t].word == i - 1)
                        pe = u->syl[t].phone0 + u->syl[t].nphone;
                if (pe > 0) {
                    char c = d->inv.phoneme[u->phone[pe - 1].ph].sym[0];

                    prev_vowel = c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u';
                }
                if (prev_vowel)
                    u->phone[p0].ph = (uint16_t)ph_Y;
            }
        }
    }
    return 0;
}
