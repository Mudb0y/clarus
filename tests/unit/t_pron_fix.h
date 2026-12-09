/*
 * tests/unit/t_pron_fix.h -- what the tests of the notation share: a language made by hand, a
 * stretch built by hand, a pronunciation read into arrays of the test's own, and text written
 * into a fixed buffer. None of it needs an arena, a buffer, a pack or a stretch builder, so
 * these tests hold the notation whatever else of the engine is written.
 *
 * Not a test itself (the build runs tests/unit/t_*.c).
 */
#ifndef CLARUS_T_PRON_FIX_H
#define CLARUS_T_PRON_FIX_H

#include <stdio.h>
#include <string.h>

#include "test.h"
#include "text/pron.h"
#include "text/pron_int.h"
#include "notations.h"
#include "phones_tsv.h"

/* ---- text out --------------------------------------------------------------------------------- */

typedef struct fx_out {
    char   z[4096];             /* always zero-terminated */
    size_t n;
} fx_out;

static inline int fx_put(void *ctx, const void *bytes, size_t n)
{
    fx_out *o = ctx;
    if (o->n + n >= sizeof o->z) return CLARUS_E_LIMIT;
    memcpy(o->z + o->n, bytes, n);
    o->n += n;
    o->z[o->n] = 0;
    return 0;
}

static inline void fx_clear(fx_out *o) { o->n = 0; o->z[0] = 0; }

/* ---- a language made by hand ------------------------------------------------------------------ */

typedef struct fx_lang {
    clarus_pk_lang    facts;
    clarus_pk_phoneme phoneme[96];
    uint32_t       nphoneme;
    clarus_langdata   L;
} fx_lang;

/* The notation of language `tag` (tools/pron/notations.h) and no symbol yet. */
static inline void fx_lang_begin(fx_lang *f, const char *tag)
{
    memset(f, 0, sizeof *f);
    const clarus_notation *n = clarus_notation_find(tag);
    CHECK(n != NULL);
    if (n != NULL) clarus_notation_facts(n, &f->facts);
    f->L.inv.facts = &f->facts;
    f->L.inv.phoneme = f->phoneme;
}

static inline void fx_lang_symbol(fx_lang *f, const char *sym, unsigned flags)
{
    size_t n = strlen(sym);
    CHECK(n >= 1 && n <= sizeof f->phoneme[0].sym && f->nphoneme < CLARUS_COUNT(f->phoneme));
    if (n < 1 || n > sizeof f->phoneme[0].sym || f->nphoneme >= CLARUS_COUNT(f->phoneme)) return;
    clarus_pk_phoneme *p = &f->phoneme[f->nphoneme++];
    memcpy(p->sym, sym, n);
    p->flags = (uint8_t)flags;
    f->L.inv.nphoneme = f->nphoneme;
}

/* Consonants and vowels, each a space-separated list of symbols; all typable. */
static inline void fx_lang_symbols(fx_lang *f, const char *consonants, const char *vowels)
{
    for (int pass = 0; pass < 2; pass++) {
        char buf[256];
        const char *list = pass == 0 ? consonants : vowels;
        CHECK(strlen(list) < sizeof buf);
        if (strlen(list) >= sizeof buf) return;
        strcpy(buf, list);
        for (char *w = strtok(buf, " "); w != NULL; w = strtok(NULL, " "))
            fx_lang_symbol(f, w, CLARUS_PHF_TYPABLE | (pass == 1 ? CLARUS_PHF_NUCLEUS : 0u));
    }
}

/* ---- a pronunciation read into the test's own arrays ------------------------------------------ */

typedef struct fx_pron {
    clarus_pron     p;
    uint16_t     phone[128];
    uint8_t      mark[128];
    clarus_pron_syl syl[128];
} fx_pron;

static inline int fx_scan(const clarus_langdata *L, int how, const char *body, fx_pron *out)
{
    clarus_pron_store st = { out->phone, out->mark, CLARUS_COUNT(out->phone), out->syl, CLARUS_COUNT(out->syl) };
    memset(&out->p, 0, sizeof out->p);
    return clarus_pron_scan(L, how, (const uint8_t *)body, strlen(body), &st, &out->p);
}

/*
 * What was read, in one line, for comparison in a test: the phonemes by their symbols (a
 * multi-character one between apostrophes), a full stop between written syllables, the digit of
 * each marked nucleus before it, and then " +b" if a boundary was written, " +t" for a trailing
 * stop, " +l" for a latent last consonant. `[1ta0ta] shows as "t1at0a"; `[.1ta.0ta.] as
 * "t1a.t0a +b +t".
 */
static inline const char *fx_show(const clarus_langdata *L, const clarus_pron *p, fx_out *o)
{
    bool ts_mode = L->inv.facts != NULL && (L->inv.facts->flags & CLARUS_LF_TONE_STRESS) != 0;
    fx_clear(o);
    for (uint32_t y = 0; y < p->nsyl; y++) {
        if (y != 0) fx_put(o, ".", 1);
        if (ts_mode) {
            char ts[2] = { (char)('0' + p->syl[y].tone), (char)('0' + p->syl[y].stress) };
            fx_put(o, ts, 2);
        }
        for (uint32_t i = 0; i < p->syl[y].nphone; i++) {
            uint32_t at = p->syl[y].phone0 + i;
            const clarus_pk_phoneme *def = &L->inv.phoneme[p->phone[at]];
            size_t n = strnlen(def->sym, sizeof def->sym);
            if (!ts_mode && p->mark[at] != CLARUS_PRON_UNMARKED) {
                char d = (char)('0' + p->mark[at]);
                fx_put(o, &d, 1);
            }
            if (n > 1) fx_put(o, "'", 1);
            fx_put(o, def->sym, n);
            if (n > 1) fx_put(o, "'", 1);
        }
    }
    if (p->bounded) fx_put(o, " +b", 3);
    if (p->trailing_stop) fx_put(o, " +t", 3);
    if (p->latent) fx_put(o, " +l", 3);
    return o->z;
}

/* ---- a stretch built by hand ------------------------------------------------------------------ */

typedef struct fx_stretch {
    clarus_stretch s;
    clarus_phrase  phrase[8];
    clarus_word    word[48];
    clarus_syl     syl[160];
    clarus_phone   phone[480];
    clarus_break   brk[16];
    clarus_ctl     ctl[24];
    uint32_t    claimed;        /* control items already given to a word */
} fx_stretch;

/* An empty stretch with one phrase open. */
static inline void fx_begin(fx_stretch *f)
{
    memset(f, 0, sizeof *f);
    f->s.phrase = f->phrase;
    f->s.word = f->word;
    f->s.syl = f->syl;
    f->s.phone = f->phone;
    f->s.brk = f->brk;
    f->s.ctl = f->ctl;
    f->s.cap_phrase = CLARUS_COUNT(f->phrase);
    f->s.cap_word = CLARUS_COUNT(f->word);
    f->s.cap_syl = CLARUS_COUNT(f->syl);
    f->s.cap_phone = CLARUS_COUNT(f->phone);
    f->s.cap_brk = CLARUS_COUNT(f->brk);
    f->s.cap_ctl = CLARUS_COUNT(f->ctl);
    f->s.nphrase = 1;
    f->s.brk_final = CLARUS_NONE;
}

/* The words from here on are in a new phrase. */
static inline void fx_phrase(fx_stretch *f)
{
    if (f->s.nphrase >= f->s.cap_phrase) { CHECK(!"fixture: too many phrases"); return; }
    f->phrase[f->s.nphrase].word0 = (uint16_t)f->s.nword;
    f->s.nphrase++;
}

/* A control item at this place in the text: it belongs to the next word, or to the tail. */
static inline uint16_t fx_ctl(fx_stretch *f, int kind, int32_t value)
{
    if (f->s.nctl >= f->s.cap_ctl) { CHECK(!"fixture: too many control items"); return CLARUS_NONE; }
    clarus_ctl *c = &f->ctl[f->s.nctl];
    c->kind = (uint16_t)kind;
    c->value = value;
    return (uint16_t)f->s.nctl++;
}

/* A new word: the mark the report prints before it (1: none) and what it prints after it. */
static inline void fx_word(fx_stretch *f, int level, const char *after)
{
    if (f->s.nword >= f->s.cap_word || strlen(after) >= sizeof f->word[0].after) {
        CHECK(!"fixture: too many words, or punctuation too long");
        return;
    }
    clarus_word *w = &f->word[f->s.nword++];
    w->phrase = (uint16_t)(f->s.nphrase - 1);
    w->syl0 = (uint16_t)f->s.nsyl;
    w->level = (int8_t)level;
    strcpy((char *)w->after, after);
    w->ctl0 = (uint16_t)f->claimed;
    w->nctl = (uint16_t)(f->s.nctl - f->claimed);
    w->brk_before = CLARUS_NONE;
    f->claimed = f->s.nctl;
    f->phrase[w->phrase].nword++;
}

/* A new syllable of the word in hand. */
static inline void fx_syl(fx_stretch *f, int stress)
{
    if (f->s.nsyl >= f->s.cap_syl || f->s.nword == 0) { CHECK(!"fixture: too many syllables"); return; }
    clarus_syl *y = &f->syl[f->s.nsyl++];
    y->word = (uint16_t)(f->s.nword - 1);
    y->phone0 = (uint16_t)f->s.nphone;
    y->stress = (uint8_t)stress;
    f->word[f->s.nword - 1].nsyl++;
}

/* The phones of the syllable in hand: symbols of L separated by spaces; one ending in an
   underscore is a latent consonant. */
static inline void fx_phones(fx_stretch *f, const clarus_langdata *L, const char *symbols)
{
    char buf[128];
    if (strlen(symbols) >= sizeof buf || f->s.nsyl == 0) { CHECK(!"fixture: phones"); return; }
    strcpy(buf, symbols);
    for (char *w = strtok(buf, " "); w != NULL; w = strtok(NULL, " ")) {
        size_t n = strlen(w);
        unsigned flags = 0;
        if (n > 1 && w[n - 1] == '_') { flags = CLARUS_PH_LATENT; n--; }
        int id = clarus_pron_symbol(L, (const uint8_t *)w, n);
        if (id < 0 || f->s.nphone >= f->s.cap_phone) {
            fprintf(stderr, "fixture: no symbol \"%s\" in the language\n", w);
            CHECK(!"fixture: unknown symbol, or too many phones");
            return;
        }
        clarus_phone *p = &f->phone[f->s.nphone++];
        p->ph = (uint16_t)id;
        p->syl = (uint16_t)(f->s.nsyl - 1);
        p->flags = (uint8_t)flags;
        f->syl[f->s.nsyl - 1].nphone++;
    }
}

/* A pause after the word in hand (or at the start of the stretch). */
static inline void fx_break(fx_stretch *f, int pause, int in_phrase, uint16_t ctl)
{
    if (f->s.nbrk >= f->s.cap_brk) { CHECK(!"fixture: too many breaks"); return; }
    clarus_break *b = &f->brk[f->s.nbrk++];
    b->pause = (uint8_t)pause;
    b->in_phrase = (uint8_t)in_phrase;
    b->phrase = in_phrase ? (uint16_t)(f->s.nphrase - 1) : CLARUS_NONE;
    b->after_word = f->s.nword ? (uint16_t)(f->s.nword - 1) : CLARUS_NONE;
    b->ctl = ctl;
}

/* The end: control items not yet claimed stand after the last word. */
static inline void fx_end(fx_stretch *f)
{
    f->s.tail_ctl0 = (uint16_t)f->claimed;
    f->s.ntail_ctl = (uint16_t)(f->s.nctl - f->claimed);
    f->claimed = f->s.nctl;
}

/* A word made of a pronunciation that was read: its written syllables become the word's, an
   unmarked one unstressed. For reading a group and printing it again. */
static inline void fx_word_of(fx_stretch *f, const clarus_pron *p, int level, const char *after)
{
    fx_word(f, level, after);
    for (uint32_t y = 0; y < p->nsyl; y++) {
        fx_syl(f, p->syl[y].stress == CLARUS_PRON_UNMARKED ? 0 : p->syl[y].stress);
        f->syl[f->s.nsyl - 1].tone = p->syl[y].tone;
        for (uint32_t i = 0; i < p->syl[y].nphone; i++) {
            if (f->s.nphone >= f->s.cap_phone) { CHECK(!"fixture: too many phones"); return; }
            clarus_phone *ph = &f->phone[f->s.nphone++];
            ph->ph = p->phone[p->syl[y].phone0 + i];
            ph->syl = (uint16_t)(f->s.nsyl - 1);
            ph->flags = 0;
            f->syl[f->s.nsyl - 1].nphone++;
        }
    }
    if (p->latent && f->s.nphone != 0) f->phone[f->s.nphone - 1].flags |= CLARUS_PH_LATENT;
}

static inline const char *fx_report(const clarus_langdata *L, const fx_stretch *f, fx_out *o)
{
    fx_clear(o);
    int rc = clarus_report_write_to(L, &f->s, fx_put, o);
    CHECK_EQ(rc, 0);
    return o->z;
}

#endif /* CLARUS_T_PRON_FIX_H */
