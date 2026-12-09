/*
 * lang/pl/src/pl_phrase.c -- Polish prosodic phrase categories and prominence marks.
 *
 * Contract: pl.h. Rules:
 *   - a phrase is what stands between two marks that break; its last word is its nuclear word
 *     (cite gussmann-2007: the accent of a Polish phrase falls on its last word), every other word
 *     has a minor accent, and the words of the closed class of unaccented words (text-func.tsv:
 *     the one-syllable prepositions, i, a, się, nie) are weak, the last word of a phrase excepted;
 *   - in a question the word before the last is flattened to the unaccented level;
 *   - the mark that ended the phrase chooses its type, its melody codes and its break;
 *   - an emphasis annotation (`0 to `4, `00) acts on the word after it, `2 moving the nucleus to
 *     it and `3 and `4 taking it away, and an accent shape (`ah `al `as `ar `af) sets the word's
 *     contour; a `/ makes the break of the phrase a slash.
 * The categories are named; the numbers come from the language's codes table (text/front.h
 * clarus_front_code) and are nowhere in this file.
 */
#include <string.h>

#include "lang/langdata.h"
#include "pack/schema.h"
#include "pl.h"

/* ---- the closed class of unaccented words -------------------------------------------------------- */

bool pl_is_weak_word(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    size_t size, len = 0;
    const clarus_pk_table *t = pl_table(d, "table/func", &size);
    int row;
    const uint8_t *cls;

    if (t == NULL || n == 0 || (row = clarus_pk_table_find(t, size, s, n)) < 0)
        return false;
    cls = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    if (cls == NULL)
        return false;
    if (len == 4 && memcmp(cls, "prep", 4) == 0)               /* only the one-syllable ones */
        return pl_count_syllables(s, n) <= 1;
    return true;
}

/* ---- the categories ------------------------------------------------------------------------------- */

typedef struct pl_codes {
    int32_t acc_weak, acc_zero, acc_minor, acc_nuclear, acc_heavy, acc_very;
    int32_t wt_plain, wt_low, wt_steplow, wt_rise, wt_fall;
    int32_t ws_none, ws_stepped;
    int32_t we_none, we_emph, we_shape, we_very;
    int32_t wb_none;
    int32_t pt_statement, pt_comma, pt_semi, pt_question, pt_dquestion, pt_excl, pt_dexcl;
    int32_t pn_none, pn_comma, pn_question, pn_excl, pn_statement;
    int32_t pp_low, pp_high, pb_low, pb_rising;
    int32_t pk_phrase, pk_sentence, pk_slash;
} pl_codes;

static int code(const clarus_langdata *d, const char *col, const char *name, int32_t *out)
{
    return clarus_langdata_code(d, col, name, out);
}

static int load_codes(const clarus_langdata *d, pl_codes *c)
{
    return (code(d, "w_accent", "weak", &c->acc_weak) || code(d, "w_accent", "unaccented", &c->acc_zero) ||
            code(d, "w_accent", "minor", &c->acc_minor) || code(d, "w_accent", "nuclear", &c->acc_nuclear) ||
            code(d, "w_accent", "heavy", &c->acc_heavy) || code(d, "w_accent", "very-heavy", &c->acc_very) ||
            code(d, "w_type", "plain", &c->wt_plain) || code(d, "w_type", "low", &c->wt_low) ||
            code(d, "w_type", "step-low", &c->wt_steplow) || code(d, "w_type", "rise", &c->wt_rise) ||
            code(d, "w_type", "fall", &c->wt_fall) ||
            code(d, "w_step", "none", &c->ws_none) || code(d, "w_step", "stepped", &c->ws_stepped) ||
            code(d, "w_emph", "none", &c->we_none) || code(d, "w_emph", "emphasis", &c->we_emph) ||
            code(d, "w_emph", "shape", &c->we_shape) || code(d, "w_emph", "very-heavy", &c->we_very) ||
            code(d, "w_break", "none", &c->wb_none) ||
            code(d, "p_type", "statement", &c->pt_statement) || code(d, "p_type", "comma", &c->pt_comma) ||
            code(d, "p_type", "semicolon", &c->pt_semi) || code(d, "p_type", "question", &c->pt_question) ||
            code(d, "p_type", "double-question", &c->pt_dquestion) || code(d, "p_type", "exclamation", &c->pt_excl) ||
            code(d, "p_type", "double-exclam", &c->pt_dexcl) ||
            code(d, "p_nuclear", "none", &c->pn_none) || code(d, "p_nuclear", "comma", &c->pn_comma) ||
            code(d, "p_nuclear", "question", &c->pn_question) || code(d, "p_nuclear", "exclamation", &c->pn_excl) ||
            code(d, "p_nuclear", "statement", &c->pn_statement) ||
            code(d, "p_phrase", "low", &c->pp_low) || code(d, "p_phrase", "high", &c->pp_high) ||
            code(d, "p_boundary", "low", &c->pb_low) || code(d, "p_boundary", "rising", &c->pb_rising) ||
            code(d, "p_break", "phrase", &c->pk_phrase) || code(d, "p_break", "sentence", &c->pk_sentence) ||
            code(d, "p_break", "slash", &c->pk_slash)) ? CLARUS_E_DATA : 0;
}

/* What ended a phrase. */
typedef enum { K_STATEMENT, K_COMMA, K_ELLIPSIS, K_SEMICOLON, K_EXCL, K_DEXCL, K_QUESTION, K_DQUESTION } pk;

static pk kind_of(const clarus_stretch *u, uint32_t last, bool *inside)
{
    const clarus_word *w = &u->word[last];
    const uint8_t *m = w->after;
    size_t n = strlen((const char *)m);
    bool q = memchr(m, '?', n) != NULL, x = memchr(m, '!', n) != NULL, brk = false;
    int bkind = 0;

    for (uint32_t i = 0; i < u->nbrk; i++)
        if (u->brk[i].after_word == last && u->brk[i].in_phrase == 0 && u->brk[i].pause == CLARUS_PAUSE_BOUNDARY) {
            brk = true;
            bkind = u->brk[i].kind;
            break;
        }
    *inside = brk && (bkind == CLARUS_BK_COMMA);
    if (q) {
        size_t nq = 0;

        for (size_t i = 0; i < n; i++)
            nq += m[i] == '?' || m[i] == '!';
        return nq >= 2 ? K_DQUESTION : K_QUESTION;
    }
    if (x)
        return n >= 2 && m[0] == '!' && m[1] == '!' ? K_DEXCL : K_EXCL;
    if (bkind == CLARUS_BK_SEMICOLON || (n == 1 && m[0] == ';'))
        return K_SEMICOLON;
    if (n >= 2 && m[0] == '.' && m[1] == '.' && n >= 3)
        return K_ELLIPSIS;
    if (n >= 3 && memcmp(m, "...", 3) == 0)
        return K_ELLIPSIS;
    if (bkind == CLARUS_BK_COMMA)
        return K_COMMA;                                 /* a comma, a bracket, a dash */
    return K_STATEMENT;
}

/* The emphasis annotation that governs word w (the last among the items before it), or -2 for none. */
static int emphasis_of(const clarus_stretch *u, uint32_t w)
{
    int e = -2;
    const clarus_word *x = &u->word[w];

    for (uint32_t i = 0; i < x->nctl && (uint32_t)x->ctl0 + i < u->nctl; i++) {
        const clarus_ctl *c = &u->ctl[x->ctl0 + i];

        if (c->kind == CLARUS_C_EMPHASIS && c->value >= -1 && c->value <= 4)
            e = c->value;
    }
    return e;
}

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
    return u->word[w].after[0] != 0 || true ? t : 0;
}

int pl_phrase(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    pl_codes c;
    int rc;

    if (u == NULL || d == NULL)
        return CLARUS_E_ARG;
    if (u->nword == 0)
        return 0;
    if ((rc = load_codes(d, &c)) != 0)
        return rc;
    for (uint32_t k = 0; k < u->nphrase; k++) {
        clarus_phrase *ph = &u->phrase[k];
        uint32_t w0 = ph->word0, nw = ph->nword, last = w0 + nw - 1;
        bool inside;
        pk kind;
        int32_t last_type;
        int nucleus = -1, nuc_none = 0;

        if (nw == 0 || last >= u->nword)
            return CLARUS_E_INTERNAL;
        kind = kind_of(u, last, &inside);
        ph->final_tone = tone_after(u, last);
        switch (kind) {
        case K_STATEMENT:  ph->type = (int16_t)c.pt_statement; ph->nuclear = (int16_t)c.pn_statement; ph->tone = (int16_t)c.pp_low;
                           ph->boundary = (int16_t)c.pb_low; last_type = c.wt_fall; break;
        case K_COMMA:      ph->type = (int16_t)c.pt_comma; ph->nuclear = (int16_t)c.pn_comma; ph->tone = (int16_t)c.pp_high;
                           ph->boundary = (int16_t)c.pb_rising; last_type = c.wt_low; break;
        case K_ELLIPSIS:   ph->type = (int16_t)c.pt_comma; ph->nuclear = (int16_t)c.pn_comma; ph->tone = (int16_t)c.pp_low;
                           ph->boundary = (int16_t)c.pb_rising; last_type = c.wt_low; break;
        case K_SEMICOLON:  ph->type = (int16_t)c.pt_semi; ph->nuclear = (int16_t)c.pn_statement; ph->tone = (int16_t)c.pp_low;
                           ph->boundary = (int16_t)c.pb_low; last_type = c.wt_fall; break;
        case K_EXCL:       ph->type = (int16_t)c.pt_excl; ph->nuclear = (int16_t)c.pn_excl; ph->tone = (int16_t)c.pp_low;
                           ph->boundary = (int16_t)c.pb_low; last_type = c.wt_rise; break;
        case K_DEXCL:      ph->type = (int16_t)c.pt_dexcl; ph->nuclear = (int16_t)c.pn_excl; ph->tone = (int16_t)c.pp_low;
                           ph->boundary = (int16_t)c.pb_low; last_type = c.wt_rise; break;
        case K_QUESTION:   ph->type = (int16_t)c.pt_question; ph->nuclear = (int16_t)c.pn_question; ph->tone = (int16_t)c.pp_high;
                           ph->boundary = (int16_t)c.pb_rising; last_type = c.wt_steplow; break;
        default:           ph->type = (int16_t)c.pt_dquestion; ph->nuclear = (int16_t)c.pn_question; ph->tone = (int16_t)c.pp_high;
                           ph->boundary = (int16_t)c.pb_rising; last_type = c.wt_steplow; break;
        }
        /* the break: a sentence's, or a phrase's inside it; the end of a sentence mark before a small letter
           is a phrase's */
        ph->brk = (int16_t)((kind == K_COMMA || kind == K_ELLIPSIS || kind == K_SEMICOLON || inside) ? c.pk_phrase
                                                                                                      : c.pk_sentence);
        if (ph->final_tone == 4)
            ph->brk = (int16_t)c.pk_slash;

        /* the words */
        for (uint32_t i = w0; i <= last; i++) {
            clarus_word *x = &u->word[i];
            const uint8_t *s;
            size_t n;
            bool cap;
            int e = emphasis_of(u, i);

            x->accent = (int16_t)c.acc_minor;
            x->type = (int16_t)c.wt_plain;
            x->step = (int16_t)c.ws_none;
            x->emph = (int16_t)c.we_none;
            x->brk = (int16_t)c.wb_none;
            x->level = 1;
            if (!(x->flags & CLARUS_W_PRON) && i != last && clarus_front_word_text(fe, i, &s, &n, &cap) == 0 &&
                n != 0 && pl_is_weak_word(d, s, n)) {
                x->accent = (int16_t)c.acc_weak;
                x->level = -1;
            }
            if (e != -2) {
                x->emph = (int16_t)c.we_emph;
                switch (e) {
                case -1: x->accent = (int16_t)c.acc_weak; x->level = -1; break;
                case 0:  x->accent = (int16_t)c.acc_zero; x->level = 0; break;
                case 1:  x->accent = (int16_t)c.acc_minor; x->level = 1; break;
                case 2:  nucleus = (int)i; x->level = 2; break;
                case 3:  x->accent = (int16_t)c.acc_heavy; x->step = (int16_t)c.ws_stepped; x->level = 3; nuc_none = 1; break;
                default: x->accent = (int16_t)c.acc_very; x->type = (int16_t)c.wt_rise; x->step = (int16_t)c.ws_stepped;
                         x->emph = (int16_t)c.we_very; x->level = 4; nuc_none = 1; break;
                }
            }
            if (x->shape != 0) {
                char sh = (char)(x->shape >= 'A' && x->shape <= 'Z' ? x->shape + 32 : x->shape);

                x->emph = (int16_t)c.we_shape;
                switch (sh) {
                case 'l': x->type = (int16_t)c.wt_low; break;
                case 's': x->type = (int16_t)c.wt_steplow; x->step = (int16_t)c.ws_stepped; break;
                case 'r': x->type = (int16_t)c.wt_rise; x->step = (int16_t)c.ws_stepped; break;
                case 'f': x->type = (int16_t)c.wt_fall; x->step = (int16_t)c.ws_stepped; break;
                default: break;
                }
            }
        }

        /* the nuclear word: the last, or the one marked `2; none where `3 or `4 took it away */
        if (nucleus < 0 && !nuc_none)
            nucleus = (int)last;
        if (nuc_none)
            ph->nuclear = (int16_t)c.pn_none;
        if (nucleus >= 0) {
            clarus_word *x = &u->word[nucleus];

            x->accent = (int16_t)c.acc_nuclear;
            x->type = (int16_t)last_type;
            if (nw > 1 && nucleus == (int)last && emphasis_of(u, (uint32_t)nucleus) == -2)
                x->level = 2;                           /* a phrase of several words reports its nuclear word */
            else if (emphasis_of(u, (uint32_t)nucleus) == 2)
                x->level = 2;
            else
                x->level = nw > 1 ? 2 : 1;
        }
        /* a question flattens the word before its last; `3 and `4 flatten the word before them */
        if ((kind == K_QUESTION || kind == K_DQUESTION) && nw >= 2) {
            clarus_word *x = &u->word[last - 1];

            if (x->accent == (int16_t)c.acc_minor && emphasis_of(u, last - 1) == -2) {
                x->accent = (int16_t)c.acc_zero;
                x->level = 0;
            }
        }
        for (uint32_t i = w0 + 1; i <= last; i++) {
            int e = emphasis_of(u, i);

            if (e >= 3) {
                clarus_word *x = &u->word[i - 1];

                if (x->accent != (int16_t)c.acc_weak || true) {
                    x->accent = (int16_t)c.acc_zero;
                    x->level = 0;
                }
            }
        }
        /* a word marked `2 takes the phrase's nucleus: the last word, if it is not that, is minor again */
        if (nucleus >= 0 && nucleus != (int)last) {
            clarus_word *x = &u->word[last];

            x->accent = (int16_t)c.acc_minor;
            x->type = (int16_t)c.wt_plain;
            x->level = 1;
        }
    }
    return 0;
}
