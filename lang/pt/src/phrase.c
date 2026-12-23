/*
 * lang/pt/src/phrase.c -- Brazilian Portuguese prosodic phrasing, word accent levels, and
 * across-word sandhi.
 *
 * Word accent levels depend on closed grammatical classes (table/func, lang/ptbr/data/text-func.tsv)
 * and syllable counts; the final word of each phrase receives the nuclear accent. Phrase type,
 * nuclear/phrase/boundary tones, and break index come from boundary punctuation, using symbolic code
 * IDs looked up from codes.tsv.
 */
#include <stddef.h>
#include <string.h>

#include "lang/langdata.h"
#include "pack/schema.h"
#include "pt.h"
#include "pt_int.h"

/* ---- the table of the closed classes ---------------------------------------------------------- */

static const struct { const char *name; int cls; } CLASS_NAME[] = {
    { "art", PT_C_ART }, { "prep", PT_C_PREP }, { "prep-contr", PT_C_PREP_CONTR },
    { "conj-coord", PT_C_CONJ_COORD }, { "conj-sub", PT_C_CONJ_SUB }, { "pron-subj", PT_C_PRON_SUBJ },
    { "pron-clit", PT_C_PRON_CLIT }, { "pron-tonic", PT_C_PRON_TONIC }, { "poss", PT_C_POSS },
    { "dem", PT_C_DEM }, { "neg", PT_C_NEG }, { "wh", PT_C_WH }, { "degree", PT_C_DEGREE },
    { "place", PT_C_PLACE }, { "time", PT_C_TIME }, { "aux", PT_C_AUX }, { "aux-nf", PT_C_AUX_NF }
};

static const clarus_pk_table *func_table(const clarus_langdata *d, size_t *size)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/func") : NULL;

    if (e == NULL || e->size < sizeof(clarus_pk_table))
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
}

int pt_func_class(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    size_t size = 0, len = 0;
    const clarus_pk_table *t = func_table(d, &size);
    const uint8_t *f;
    int row;

    if (t == NULL || n == 0 || (row = clarus_pk_table_find(t, size, s, n)) < 0)
        return PT_C_NONE;
    f = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    if (f == NULL)
        return PT_C_NONE;
    for (unsigned i = 0; i < sizeof CLASS_NAME / sizeof CLASS_NAME[0]; i++)
        if (strlen(CLASS_NAME[i].name) == len && memcmp(CLASS_NAME[i].name, f, len) == 0)
            return CLASS_NAME[i].cls;
    return PT_C_NONE;
}

/* ---- the codes ---------------------------------------------------------------------------------- */

typedef struct pt_codes {
    int32_t acc_weak, acc_zero, acc_minor, acc_nuc;
    int32_t wt_plain, wt_fall, wt_low, wt_rise;
    int32_t ws_none, ws_stepped, we_none, we_emph, we_very, wb_none, acc_heavy, acc_very;
    int32_t pt_stmt, pt_comma, pt_semi, pt_yn, pt_dq, pt_excl, pt_dexcl, pt_or, pt_wh;
    int32_t pn_stmt, pn_low, pn_excl;
    int32_t tone_lo, tone_hi, bnd_lo, bnd_hi, brk_phrase, brk_sent;
} pt_codes;

static int codes(const clarus_langdata *d, pt_codes *c)
{
    static const clarus_code_field T[] = {
        { "w_accent", "weak", offsetof(pt_codes, acc_weak) }, { "w_accent", "unaccented", offsetof(pt_codes, acc_zero) },
        { "w_accent", "minor", offsetof(pt_codes, acc_minor) }, { "w_accent", "nuclear", offsetof(pt_codes, acc_nuc) },
        { "w_type", "plain", offsetof(pt_codes, wt_plain) }, { "w_type", "fall", offsetof(pt_codes, wt_fall) }, { "w_type", "low", offsetof(pt_codes, wt_low) },
        { "w_type", "rise", offsetof(pt_codes, wt_rise) }, { "w_step", "none", offsetof(pt_codes, ws_none) }, { "w_step", "stepped", offsetof(pt_codes, ws_stepped) },
        { "w_emph", "none", offsetof(pt_codes, we_none) }, { "w_emph", "emphasis", offsetof(pt_codes, we_emph) }, { "w_emph", "very-heavy", offsetof(pt_codes, we_very) },
        { "w_accent", "heavy", offsetof(pt_codes, acc_heavy) }, { "w_accent", "very-heavy", offsetof(pt_codes, acc_very) },
        { "w_break", "none", offsetof(pt_codes, wb_none) },
        { "p_type", "statement", offsetof(pt_codes, pt_stmt) }, { "p_type", "comma", offsetof(pt_codes, pt_comma) },
        { "p_type", "semicolon", offsetof(pt_codes, pt_semi) }, { "p_type", "yes-no", offsetof(pt_codes, pt_yn) },
        { "p_type", "double-question", offsetof(pt_codes, pt_dq) }, { "p_type", "exclamation", offsetof(pt_codes, pt_excl) },
        { "p_type", "double-exclam", offsetof(pt_codes, pt_dexcl) }, { "p_type", "or-question", offsetof(pt_codes, pt_or) },
        { "p_type", "wh-question", offsetof(pt_codes, pt_wh) },
        { "p_nuclear", "statement", offsetof(pt_codes, pn_stmt) }, { "p_nuclear", "low", offsetof(pt_codes, pn_low) },
        { "p_nuclear", "exclamation", offsetof(pt_codes, pn_excl) },
        { "p_phrase", "low", offsetof(pt_codes, tone_lo) }, { "p_phrase", "high", offsetof(pt_codes, tone_hi) },
        { "p_boundary", "low", offsetof(pt_codes, bnd_lo) }, { "p_boundary", "high", offsetof(pt_codes, bnd_hi) },
        { "p_break", "phrase", offsetof(pt_codes, brk_phrase) }, { "p_break", "sentence", offsetof(pt_codes, brk_sent) }
    };
    return clarus_langdata_codes(d, T, CLARUS_COUNT(T), c, sizeof *c);
}

int pt_ready(const clarus_langdata *d)
{
    const clarus_pk_lang *facts = d != NULL ? d->inv.facts : NULL;
    pt_codes c;
    size_t size = 0;

    if (facts == NULL || (facts->id >> 16) != 7u)
        return CLARUS_E_DATA;
    if (func_table(d, &size) == NULL || codes(d, &c) != 0)
        return CLARUS_E_DATA;
    /* the tables the readers of tokens look in: the number words, the names of the letters and of the symbols, the currencies, the abbreviations
       the dictionary expands and the masculine nouns in -a */
    {
        static const char *const T[] = { "table/num", "table/letters", "table/cldr-annot", "table/cldr-currency", "table/abbr",
                                         "table/masc-a" };

        for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++)
            if (clarus_pack_find(&d->pack, T[i]) == NULL)
                return CLARUS_E_DATA;
    }
    return 0;
}

/* ---- the level of a word -------------------------------------------------------------------------- */

/* Pre-nuclear word accent level by closed class and syllable count: -1 weak, 0 unaccented, 1 minor.
   Function words are weak up to two syllables and 0 from three; finite auxiliaries are weak, and
   non-finite auxiliaries (infinitive, gerund, participle) are 0; content words default to 1. */
static int class_level(int cls, int nsyl)
{
    switch (cls) {
    case PT_C_ART: case PT_C_PREP: case PT_C_PREP_CONTR: case PT_C_CONJ_COORD: case PT_C_CONJ_SUB:
    case PT_C_PRON_SUBJ: case PT_C_PRON_CLIT: case PT_C_POSS: case PT_C_DEM: case PT_C_NEG:
        return nsyl <= 2 ? -1 : 0;
    case PT_C_AUX:
        return -1;
    case PT_C_AUX_NF:
        return 0;
    default:
        return 1;
    }
}

/* ---- phrasing and accents ------------------------------------------------------------------------- */

static bool marks_has(const uint8_t *m, char c) { return strchr((const char *)m, c) != NULL; }

static int count_marks(const uint8_t *m, char c)
{
    int n = 0;

    for (; *m != 0; m++)
        n += *m == (uint8_t)c;
    return n;
}

/* Does the phrase open with an interrogative: a word of the class, que, o que or por que? */
static bool wh_head(clarus_front *fe, const clarus_langdata *d, const clarus_stretch *u, const clarus_phrase *ph)
{
    const uint8_t *s, *t;
    size_t n, m;
    bool cap;

    if (clarus_front_word_text(fe, ph->word0, &s, &n, &cap) != 0)
        return false;
    if (pt_func_class(d, s, n) == PT_C_WH || (n == 3 && memcmp(s, "que", 3) == 0))
        return true;
    if (ph->nword >= 2 && clarus_front_word_text(fe, (uint32_t)ph->word0 + 1, &t, &m, &cap) == 0 && m == 3 &&
        memcmp(t, "que", 3) == 0 && ((n == 1 && s[0] == 'o') || (n == 3 && memcmp(s, "por", 3) == 0)))
        return true;
    (void)u;
    return false;
}

/* The emphasis annotation that governs word w (the last among the control items before it), or -2 for none. */
static int emphasis_of(const clarus_stretch *u, uint32_t w)
{
    int e = -2;
    const clarus_word *x = &u->word[w];

    for (uint32_t i = 0; i < x->nctl && (uint32_t)x->ctl0 + i < u->nctl; i++) {
        const clarus_ctl *k = &u->ctl[x->ctl0 + i];

        if (k->kind == CLARUS_C_EMPHASIS && k->value >= -1 && k->value <= 4)
            e = (int)k->value;
    }
    return e;
}

int pt_phrase(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    pt_codes c;
    int rc;

    if (u == NULL || d == NULL)
        return CLARUS_E_ARG;
    if (u->nword == 0)
        return 0;
    if ((rc = codes(d, &c)) != 0)
        return rc;
    for (uint32_t k = 0; k < u->nphrase; k++) {
        clarus_phrase *ph = &u->phrase[k];
        uint32_t last = (uint32_t)ph->word0 + ph->nword - 1;
        const uint8_t *m;
        int nq, nx;
        bool wh = false, orq = false;

        if (ph->nword == 0 || last >= u->nword)
            return CLARUS_E_INTERNAL;
        m = u->word[last].after;
        nq = count_marks(m, '?');
        nx = count_marks(m, '!');
        for (uint32_t i = ph->word0; i <= last; i++) {
            const uint8_t *s;
            size_t n;
            bool cap;

            if (clarus_front_word_text(fe, i, &s, &n, &cap) != 0)
                continue;
            if (i != ph->word0 && n == 2 && s[0] == 'o' && s[1] == 'u')
                orq = true;
        }
        wh = wh_head(fe, d, u, ph);
        ph->type = (int16_t)c.pt_stmt;
        ph->nuclear = 5;
        ph->tone = (int16_t)c.tone_lo;
        ph->boundary = (int16_t)c.bnd_lo;
        ph->brk = (int16_t)c.brk_sent;
        ph->nuclear = (int16_t)c.pn_stmt;
        if (nq != 0 && nx != 0) {
            ph->type = (int16_t)c.pt_dq;
            ph->nuclear = (int16_t)c.pn_low, ph->tone = (int16_t)c.tone_hi, ph->boundary = (int16_t)c.bnd_hi;
        } else if (nq >= 2) {
            ph->type = (int16_t)c.pt_dq;
            ph->nuclear = (int16_t)c.pn_low, ph->tone = (int16_t)c.tone_hi, ph->boundary = (int16_t)c.bnd_hi;
        } else if (nq == 1) {
            if (orq) {
                ph->type = (int16_t)c.pt_or;
            } else if (wh) {
                ph->type = (int16_t)c.pt_wh;
                ph->nuclear = (int16_t)c.pn_low, ph->tone = (int16_t)c.tone_hi, ph->boundary = (int16_t)c.bnd_hi;
            } else {
                ph->type = (int16_t)c.pt_yn;
                ph->nuclear = (int16_t)c.pn_low, ph->tone = (int16_t)c.tone_hi, ph->boundary = (int16_t)c.bnd_hi;
            }
        } else if (nx >= 2) {
            ph->type = (int16_t)c.pt_dexcl;
            ph->nuclear = (int16_t)c.pn_excl;
        } else if (nx == 1) {
            ph->type = (int16_t)c.pt_excl;
            ph->nuclear = (int16_t)c.pn_excl;
        } else if (marks_has(m, ';')) {
            ph->type = (int16_t)c.pt_semi;
            ph->brk = (int16_t)c.brk_phrase;
        } else if (marks_has(m, ',') || (m[0] == 0 && last + 1 < u->nword) || count_marks(m, '.') >= 2) {
            ph->type = (int16_t)c.pt_comma;
            ph->nuclear = (int16_t)c.pn_low, ph->tone = (int16_t)c.tone_hi, ph->boundary = (int16_t)c.bnd_hi;
            if (count_marks(m, '.') >= 2) {
                ph->tone = (int16_t)c.tone_lo;
            }
            ph->brk = (int16_t)c.brk_phrase;
        }
        ph->final_tone = 0;
    }
    /* the words */
    for (uint32_t i = 0; i < u->nword; i++) {
        clarus_word *x = &u->word[i];
        const uint8_t *s;
        size_t n;
        bool cap;
        int lvl = 1, cls = PT_C_NONE;

        x->type = (int16_t)c.wt_plain;
        x->step = (int16_t)c.ws_none;
        x->emph = (int16_t)c.we_none;
        x->brk = (int16_t)c.wb_none;
        if (clarus_front_word_text(fe, i, &s, &n, &cap) == 0) {
            cls = (x->flags & CLARUS_W_LETTER) != 0 ? PT_C_NONE : pt_func_class(d, s, n);
            lvl = class_level(cls, pt_word_syllables(s, n));
        }
        if ((cls == PT_C_WH || (n == 3 && memcmp(s, "que", 3) == 0)) && (x->flags & CLARUS_W_LETTER) == 0 && x->phrase < u->nphrase) {
            const clarus_phrase *ph = &u->phrase[x->phrase];
            const uint8_t *p;
            size_t pn;
            bool question = ph->type == c.pt_wh || ph->type == c.pt_yn || ph->type == c.pt_dq || ph->type == c.pt_or;
            bool head = i == ph->word0 ||
                        (clarus_front_word_text(fe, i - 1, &p, &pn, &cap) == 0 &&
                         ((pn == 3 && memcmp(p, "por", 3) == 0) || (pn == 1 && p[0] == 'o' && i - 1 == ph->word0)));

            /* an interrogative is accented where it opens a question, and weak elsewhere (convention A6) */
            lvl = head && (question || (n == 3 && ph->type != c.pt_stmt)) ? 1 : -1;
            if (lvl == 1 && question && i == ph->word0 && ph->type == c.pt_wh)
                x->type = (int16_t)c.wt_rise;               /* the question word of a question-word question */
        }
        x->level = (int8_t)lvl;
        x->accent = (int16_t)(lvl < 0 ? c.acc_weak : lvl == 0 ? c.acc_zero : c.acc_minor);
    }
    for (uint32_t k = 0; k < u->nphrase; k++) {
        const clarus_phrase *ph = &u->phrase[k];
        uint32_t last = (uint32_t)ph->word0 + ph->nword - 1;
        clarus_word *x;

        x = &u->word[last];
        x->accent = (int16_t)c.acc_nuc;
        x->level = 2;
        x->type = (int16_t)(ph->type == c.pt_excl || ph->type == c.pt_dexcl ? c.wt_rise :
                            ph->type == c.pt_stmt || ph->type == c.pt_semi || ph->type == c.pt_or ? c.wt_fall : c.wt_low);
    }
    /* deaccent a content word immediately before an infinitive or before the nuclear word of a phrase (up to 3 syllables) */
    for (uint32_t k = 0; k < u->nphrase; k++) {
        const clarus_phrase *ph = &u->phrase[k];
        uint32_t last = (uint32_t)ph->word0 + ph->nword - 1;

        for (uint32_t i = ph->word0; i < last; i++) {
            clarus_word *x = &u->word[i];
            const uint8_t *s, *t;
            size_t n, m;
            bool cap;

            if (x->level != 1 || (x->flags & CLARUS_W_LETTER) != 0 || clarus_front_word_text(fe, i, &s, &n, &cap) != 0 ||
                pt_func_class(d, s, n) != PT_C_NONE || clarus_front_word_text(fe, i + 1, &t, &m, &cap) != 0)
                continue;
            if ((m > 3 && t[m - 1] == 'r' && (t[m - 2] == 'a' || t[m - 2] == 'e' || t[m - 2] == 'i' || t[m - 2] == 'o')) ||
                (i + 1 == last && pt_word_syllables(s, n) <= 3)) {
                x->level = 0;
                x->accent = (int16_t)c.acc_zero;
            }
        }
    }
    /* an emphasis annotation: the word is given the level it asks for; at 2 or more it takes the nuclear accent and the other words of the
       phrase give up theirs (the weak ones that stand away from it keep theirs) */
    for (uint32_t k = 0; k < u->nphrase; k++) {
        const clarus_phrase *ph = &u->phrase[k];
        uint32_t last = (uint32_t)ph->word0 + ph->nword - 1;
        int heavy = -1;

        for (uint32_t i = ph->word0; i <= last; i++) {
            clarus_word *x = &u->word[i];
            int e = emphasis_of(u, i);

            if (e == -2)
                continue;
            x->emph = (int16_t)(e >= 3 ? c.we_very : c.we_emph);
            if (e <= 1) {
                x->level = (int8_t)e;
                x->accent = (int16_t)(e < 0 ? c.acc_weak : e == 0 ? c.acc_zero : c.acc_minor);
            } else if (heavy < 0) {
                heavy = (int)i;
            }
        }
        if (heavy >= 0) {
            int e = emphasis_of(u, (uint32_t)heavy);

            for (uint32_t i = ph->word0; i <= last; i++) {
                clarus_word *x = &u->word[i];

                if (x->level >= 0 || i + 1 == (uint32_t)heavy)
                    x->level = 0, x->accent = (int16_t)c.acc_zero, x->type = (int16_t)c.wt_plain;
            }
            u->word[heavy].level = (int8_t)(e == 2 ? 2 : e);
            u->word[heavy].accent = (int16_t)(e == 2 ? c.acc_nuc : e == 3 ? c.acc_heavy : c.acc_very);
            u->word[heavy].type = (int16_t)(e == 2 ? c.wt_fall : c.wt_rise);
            if (e >= 3)
                u->word[heavy].step = (int16_t)c.ws_stepped;
        }
    }
    /* the report prints the mark of a nuclear word unless it begins the stretch or the word before it is nuclear too */
    for (uint32_t i = 0; i < u->nword; i++)
        if (u->word[i].level == 2 && (i == 0 || u->word[i - 1].level == 2))
            u->word[i].level = 1;
    return 0;
}

/* ---- across-word sandhi --------------------------------------------------------------------------- */

static bool voiced_start(const clarus_langdata *d, const clarus_stretch *u, uint32_t word)
{
    const clarus_word *w = &u->word[word];
    const clarus_syl *sy;
    const char *sym;
    uint16_t id;

    if (w->nsyl == 0 || (uint32_t)w->syl0 >= u->nsyl)
        return false;
    sy = &u->syl[w->syl0];
    if (sy->nphone == 0 || (uint32_t)sy->phone0 >= u->nphone)
        return false;
    id = u->phone[sy->phone0].ph;
    if (id >= d->inv.nphoneme)
        return false;
    sym = d->inv.phoneme[id].sym;
    if (strcmp(sym, "p") == 0 || strcmp(sym, "t") == 0 || strcmp(sym, "k") == 0 || strcmp(sym, "f") == 0 ||
        strcmp(sym, "s") == 0 || strcmp(sym, "S") == 0 || strcmp(sym, "C") == 0 || strcmp(sym, "R") == 0)
        return false;
    return true;
}

int pt_sandhi(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    int zid = clarus_langdata_phoneme(d, (const uint8_t *)"z", 1);

    if (zid < 0)
        return 0;
    for (uint32_t i = 0; i + 1 < u->nword; i++) {
        const clarus_word *w = &u->word[i];
        const clarus_syl *sy;
        uint32_t p;
        uint16_t id;

        if (w->phrase != u->word[i + 1].phrase || w->after[0] != 0 || w->nsyl == 0 || u->word[i + 1].nbrk_before != 0)
            continue;
        sy = &u->syl[w->syl0 + w->nsyl - 1];
        if (sy->nphone == 0)
            continue;
        p = (uint32_t)sy->phone0 + sy->nphone - 1;
        if (p >= u->nphone)
            continue;
        id = u->phone[p].ph;
        if (id >= d->inv.nphoneme || strcmp(d->inv.phoneme[id].sym, "s") != 0)
            continue;
        if (voiced_start(d, u, i + 1))
            u->phone[p].ph = (uint16_t)zid;
    }
    return 0;
}
