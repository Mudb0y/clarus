/*
 * lang/ja/src/unit.c -- Japanese utterance-unit segmentation, pause prediction, and stretch output.
 *
 *   - Units terminate on sentence-ending stops (`。`, `．`, non-decimal/non-Latin `.`), `？`,
 *     text items not ending in whitespace, closing voice/control settings, or end of input.
 *   - Full-width `!`, commas, brackets, and spaces between Japanese characters emit comma pauses
 *     (adjacent pauses collapse).
 *   - Predicted pauses insert after conjunctions, after `wa`/`de` before >= 3 independent phrases
 *     (or full particle list when JA_CV_PAUSES is off), and after `wa` before a sentence-final noun.
 *   - `accent2` encodes phrase dependency (`dep-on`/`dep-end`) and early vs. late/flat accent
 *     (`acc-`/`flat-`); ja_report omits tone on final-syllable accents.
 */
#include <stdlib.h>
#include <string.h>

#include "base/scratch.h"
#include "ja.h"
#include "text/pron.h"

enum { MAXCH = 4096, WINDOW = 1000, MAXPH = 1024, MAXCTL = 256 };

struct clarus_lang_state {
    const clarus_langdata *L;
    ja_dict d;
    ja_ids  ids;
    int32_t acc_plain, a2[7], wt0, ws0, we0, wb0, pt_join, pt_pause, pt_q, pn0, pnq, pp0, pp1, pb0, pb1, pbp, pbs;
    /* the phrases of the last unit, in its arena, for a tool that measures (ja_last_phrases) */
    const ja_phrase *last_ph;
    size_t           last_nph;
};

void ja_conventions_off(clarus_lang_state *st, unsigned mask) { st->d.off = mask; }

const ja_phrase *ja_last_phrases(const clarus_lang_state *st, size_t *n)
{
    *n = st->last_nph;
    return st->last_ph;
}

enum { A2_READOUT, A2_DEP_ON, A2_FLAT_END, A2_FLAT_ON, A2_ACC_END, A2_ACC_ON, A2_DEP_END };

static int code(const clarus_langdata *L, const char *col, const char *name, int32_t *out)
{
    return clarus_langdata_code(L, col, name, out);
}

int ja_open(const clarus_lang *lang, const clarus_langdata *data, const clarus_lang_env *env, clarus_lang_state **out)
{
    (void)lang;
    (void)env;
    *out = NULL;
    clarus_lang_state *st = calloc(1, sizeof *st);
    if (st == NULL)
        return CLARUS_E_NOMEM;
    st->L = data;
    int rc = ja_dict_open(data, &st->d);
    if (rc == 0) rc = ja_ids_open(data, &st->ids);
    static const char *const a2[7] = { "readout", "dep-on", "flat-end", "flat-on", "acc-end", "acc-on", "dep-end" };
    for (int i = 0; i < 7 && rc == 0; i++)
        rc = code(data, "w_accent2", a2[i], &st->a2[i]);
    if (rc == 0) rc = code(data, "w_accent", "plain", &st->acc_plain);
    if (rc == 0) rc = code(data, "w_type", "plain", &st->wt0);
    if (rc == 0) rc = code(data, "w_step", "none", &st->ws0);
    if (rc == 0) rc = code(data, "w_emph", "none", &st->we0);
    if (rc == 0) rc = code(data, "w_break", "none", &st->wb0);
    if (rc == 0) rc = code(data, "p_type", "joined", &st->pt_join);
    if (rc == 0) rc = code(data, "p_type", "pause", &st->pt_pause);
    if (rc == 0) rc = code(data, "p_type", "question", &st->pt_q);
    if (rc == 0) rc = code(data, "p_nuclear", "plain", &st->pn0);
    if (rc == 0) rc = code(data, "p_nuclear", "question", &st->pnq);
    if (rc == 0) rc = code(data, "p_phrase", "low", &st->pp0);
    if (rc == 0) rc = code(data, "p_phrase", "high", &st->pp1);
    if (rc == 0) rc = code(data, "p_boundary", "low", &st->pb0);
    if (rc == 0) rc = code(data, "p_boundary", "rising", &st->pb1);
    if (rc == 0) rc = code(data, "p_break", "phrase", &st->pbp);
    if (rc == 0) rc = code(data, "p_break", "sentence", &st->pbs);
    if (rc != 0) {
        free(st);
        return rc;
    }
    *out = st;
    return 0;
}

void ja_close(clarus_lang_state *st) { free(st); }

void ja_forget(clarus_lang_state *st) { (void)st; }

/* ---- characters ------------------------------------------------------------------------------- */

enum { CH_TEXT = 0, CH_END, CH_QUESTION, CH_EXCLAIM, CH_COMMA, CH_SPACE, CH_SILENT };

static bool latin(uint32_t c) { return (c | 0x20) >= 'a' && (c | 0x20) <= 'z'; }
static bool digit(uint32_t c) { return c >= '0' && c <= '9'; }
static bool japanese(uint32_t c) { return ja_is_kana(c) || ja_is_kanji(c) || (c >= 0x3000 && c <= 0x30FF); }

/* What a character is to the unit reader, in its place. */
static int kind(const ja_text *t, size_t i)
{
    uint32_t c = t->cp[i];
    uint32_t p = i > 0 ? t->cp[i - 1] : 0, n = i + 1 < t->n ? t->cp[i + 1] : 0;
    switch (c) {
    case 0x3002: case 0xFF0E: return CH_END;
    case 0xFF1F: return CH_QUESTION;
    case 0xFF01: return CH_EXCLAIM;
    case '%': case 0xFF05: return digit(p) ? CH_TEXT : CH_COMMA;
    case '.':
        if (digit(p) && digit(n)) return CH_TEXT;               /* a decimal point */
        if (latin(p) && latin(n)) return CH_COMMA;
        return CH_END;
    case 0x3000: return CH_SPACE;
    case ' ':                                                   /* ASCII space */
        return n != 0 && (japanese(p) || (digit(p) && japanese(n))) ? CH_SPACE : CH_SILENT;
    case '\t': case '\n': case '\r': return CH_SILENT;
    case 0x30FB: case 0x2026: case 0x2025: return CH_COMMA;
    default: break;
    }
    if (c == 0x3001 || c == ',' || c == 0xFF0C) return CH_COMMA;
    if (c < 0x80 && !latin(c) && !digit(c) && c > ' ') return CH_COMMA;      /* ASCII punctuation */
    if ((c >= 0x3008 && c <= 0x3011) || (c >= 0x3014 && c <= 0x301F) || (c >= 0xFF01 && c <= 0xFF0F) ||
        (c >= 0xFF1A && c <= 0xFF20) || (c >= 0xFF3B && c <= 0xFF40) || (c >= 0xFF5B && c <= 0xFF65) ||
        (c >= 0x2010 && c <= 0x2015) || (c >= 0x2018 && c <= 0x201F))
        return CH_COMMA;
    if (c >= 0x2190 && c <= 0x27FF) return CH_COMMA;              /* arrows, shapes, stars */
    if (c >= 0x25A0 && c <= 0x26FF) return CH_COMMA;
    return CH_TEXT;
}

/* ---- the unit ----------------------------------------------------------------------------------- */

typedef struct ev {
    uint8_t  type;          /* 0 a phrase, 1 a pause, 2 a control item                           */
    uint8_t  mark;          /* a pause: 0 none, ',', '.', '?', '!'                                 */
    uint8_t  inserted;      /* a pause the converter added                                        */
    uint32_t idx;           /* a phrase: into ph[]; a control item: its item                       */
} ev;

typedef struct work {
    ja_text  t;
    uint16_t *item;         /* the item each character came from                                  */
    ja_phrase *ph;
    size_t   nph;
    ev      *ev;
    size_t   nev, cap_ev;
    uint32_t ctl_at[MAXCTL], ctl_item[MAXCTL];
    size_t   nctl;
} work;

static int push_ev(work *w, clarus_arena *a, ev e)
{
    if (w->nev == w->cap_ev) {
        size_t cap = w->cap_ev ? w->cap_ev * 2 : 64;
        ev *n = clarus_arena_alloc(a, cap * sizeof *n, 8);
        if (n == NULL)
            return CLARUS_E_NOMEM;
        if (w->nev)
            memcpy(n, w->ev, w->nev * sizeof *n);
        w->ev = n;
        w->cap_ev = cap;
    }
    w->ev[w->nev++] = e;
    return 0;
}

/* A pause, merged with one directly before it (marks that meet are one pause; an end mark wins). */
static int push_pause(work *w, clarus_arena *a, uint8_t mark, bool inserted)
{
    for (size_t k = w->nev; k > 0; k--) {
        ev *p = &w->ev[k - 1];
        if (p->type == 2)
            continue;
        if (p->type == 1) {
            if (mark == '.' || mark == '?' || (mark == '!' && p->mark == ','))
                p->mark = mark;
            p->inserted = (uint8_t)(p->inserted && inserted);
            return 0;
        }
        break;
    }
    bool any = false;
    for (size_t k = 0; k < w->nev; k++)
        if (w->ev[k].type == 0)
            any = true;
    if (!any && mark == ',')
        return 0;                           /* a mark before any word makes no pause */
    return push_ev(w, a, (ev){ 1, mark, (uint8_t)inserted, 0 });
}

/* Reads the characters [b, e) as phrases. */
static int analyse(clarus_lang_state *st, work *w, clarus_arena *a, size_t b, size_t e)
{
    while (b < e && (w->t.cp[b] == ' ' || w->t.cp[b] == 0x3000))
        b++;
    if (b >= e)
        return 0;
    ja_morph *m;
    size_t nm;
    int rc = ja_lattice(&st->d, &w->t, b, e, a, &m, &nm);
    if (rc != 0)
        return rc;
    size_t before = w->nph;
    if ((rc = ja_phrases(&st->ids, &st->d, &w->t, m, nm, w->ph, MAXPH, &w->nph)) != 0)
        return rc;
    for (size_t p = before; p < w->nph; p++)
        if (w->ph[p].nmora > 0 && (rc = push_ev(w, a, (ev){ 0, 0, 0, (uint32_t)p })) != 0)
            return rc;
    return 0;
}

static bool independent(const ja_phrase *p) { return !p->dependent; }

/* The converter's own pauses (the header). */
static int insert_pauses(work *w, clarus_arena *a, unsigned off)
{
    ev *old = w->ev;
    size_t n = w->nev;
    w->ev = NULL;
    w->nev = w->cap_ev = 0;
    for (size_t k = 0; k < n; k++) {
        int rc = push_ev(w, a, old[k]);
        if (rc != 0)
            return rc;
        if (old[k].type != 0)
            continue;
        /* the next event that is a phrase or a pause */
        size_t j = k + 1;
        while (j < n && old[j].type == 2)
            j++;
        if (j >= n || old[j].type != 0)
            continue;
        const ja_phrase *left = &w->ph[old[k].idx], *right = &w->ph[old[j].idx];
        if (right->dependent)
            continue;
        int after = 0;
        for (size_t q = k + 1; q < n; q++) {
            if (old[q].type == 1)
                break;                      /* counted up to the next pause */
            if (old[q].type == 0 && independent(&w->ph[old[q].idx]))
                after++;
        }
        const char *L = left->ends;
        bool brk = false;
        if (strcmp(L, "conj") == 0)
            brk = true;
        else if (after >= 3 && !(off & JA_CV_PAUSES))
            brk = !strcmp(L, "wa") || !strcmp(L, "de");
        else if (after >= 3) {
            /* extended particle pause rules active when JA_CV_PAUSES is disabled */
            const char *R = right->starts;
            if (!strcmp(L, "wa") || !strcmp(L, "de"))
                brk = true;
            else if (!strcmp(L, "ga") || !strcmp(L, "ni") || !strcmp(L, "made") || !strcmp(L, "mo") || !strcmp(L, "adv"))
                brk = strcmp(R, "adj") != 0 && strcmp(right->ends, "de") != 0 && strcmp(R, "niadv") != 0;
            else if (!strcmp(L, "o") || !strcmp(L, "e"))
                brk = strcmp(right->ends, "ni") != 0 && strcmp(R, "niadv") != 0;
            else if (!strcmp(L, "to") || !strcmp(L, "kara") || !strcmp(L, "no"))
                brk = strcmp(R, "adv") == 0;
        }
        else if (!strcmp(L, "wa") && after == 1 && right->ends[0] == 0) {
            /* a topic before a bare noun that ends the sentence */
            size_t q = j + 1;
            while (q < n && old[q].type == 2)
                q++;
            brk = (q >= n || old[q].type == 1) && right->starts[0] == 0;
        }
        if (brk && (rc = push_ev(w, a, (ev){ 1, ',', 1, 0 })) != 0)
            return rc;
    }
    return 0;
}

static int build(clarus_lang_state *st, work *w, const clarus_unit_in *in, clarus_arena *a, uint8_t final_mark,
                 int close, const clarus_ctl *closing, clarus_stretch **out)
{
    clarus_stretch *s;
    int rc = clarus_stretch_new(a, &s);
    if (rc != 0)
        return rc;
    s->utt = in->utt;
    s->index = in->index;
    for (size_t k = 0; k < w->nctl; k++)
        if ((rc = clarus_stretch_add_ctl(s, &in->item[w->ctl_item[k]].ctl)) < 0)
            return rc;
    const ja_ids *ids = &st->ids;
    uint32_t ctl_run = 0, ctl_n = 0, brk_run = 0, brk_n = 0, nctl_seen = 0;
    int32_t last_word = -1;
    size_t nwords = 0;
    for (size_t k = 0; k < w->nev; k++)
        if (w->ev[k].type == 0)
            nwords++;
    size_t wordno = 0;
    for (size_t k = 0; k < w->nev; k++) {
        const ev *e = &w->ev[k];
        if (e->type == 2) {
            if (ctl_n == 0)
                ctl_run = nctl_seen;
            ctl_n++;
            nctl_seen++;
            continue;
        }
        if (e->type == 1) {
            int bi = clarus_stretch_add_break(s);
            if (bi < 0)
                return bi;
            clarus_break *b = &s->brk[bi];
            if (brk_n == 0)
                brk_run = (uint32_t)bi;
            brk_n++;
            b->kind = e->inserted ? CLARUS_BK_PREDICTED : CLARUS_BK_COMMA;   /* the converter's own, or written */
            b->pause = CLARUS_PAUSE_BOUNDARY;
            b->phrase = CLARUS_NONE;
            b->after_word = last_word < 0 ? CLARUS_NONE : (uint16_t)last_word;
            b->ctl = CLARUS_NONE;
            b->ms = CLARUS_MS_MODEL;
            b->chars = CLARUS_NO_CHARS;
            b->text[0] = e->mark == ',' || e->mark == '!' ? e->mark : 0;
            if (last_word >= 0 && s->word[last_word].after[0] == 0 && e->mark != 0) {
                s->word[last_word].after[0] = e->mark == '!' && !e->inserted ? '!' : ',';
                s->word[last_word].after[1] = 0;
            }
            continue;
        }
        const ja_phrase *p = &w->ph[e->idx];
        bool last = wordno + 1 == nwords;
        /* is a pause or the end right after it? */
        bool pause_after = last;
        for (size_t q = k + 1; q < w->nev && !pause_after; q++) {
            if (w->ev[q].type == 1) pause_after = true;
            else if (w->ev[q].type == 0) break;
        }
        int pi = clarus_stretch_add_phrase(s);
        if (pi < 0)
            return pi;
        int wi = clarus_stretch_add_word(s);
        if (wi < 0)
            return wi;
        clarus_phrase *P = &s->phrase[pi];
        P->word0 = (uint16_t)wi;
        P->nword = 1;
        bool question = last && final_mark == '?';
        P->type = (int16_t)(question ? st->pt_q : pause_after ? st->pt_pause : st->pt_join);
        P->nuclear = (int16_t)(question ? st->pnq : st->pn0);
        P->tone = (int16_t)(question ? st->pp1 : st->pp0);
        P->boundary = (int16_t)(question ? st->pb1 : st->pb0);
        P->brk = (int16_t)(last && final_mark != '!' ? st->pbs : st->pbp);
        clarus_word *W = &s->word[wi];
        W->phrase = (uint16_t)pi;
        W->accent = (int16_t)st->acc_plain;
        W->type = (int16_t)st->wt0;
        W->step = (int16_t)st->ws0;
        W->emph = (int16_t)st->we0;
        W->brk = (int16_t)st->wb0;
        W->level = 1;
        /* An accent on the phrase's last mora is not heard and not written (the pitch has nowhere to
           fall), and it does not count as an accent for the level either. */
        int heard = p->nucleus >= p->nmora ? 0 : p->nucleus;
        bool early = heard >= 1 && heard <= 3;
        W->accent2 = (int16_t)(p->dependent ? st->a2[pause_after ? A2_DEP_END : A2_DEP_ON]
                                            : st->a2[early ? (pause_after ? A2_ACC_END : A2_ACC_ON)
                                                           : (pause_after ? A2_FLAT_END : A2_FLAT_ON)]);
        W->chars = CLARUS_NO_CHARS;
        W->chars_src = CLARUS_NO_CHARS;
        W->ctl0 = (uint16_t)ctl_run;
        W->nctl = (uint16_t)ctl_n;
        W->brk_before = (uint16_t)brk_run;
        W->nbrk_before = (uint8_t)brk_n;
        ctl_n = brk_n = 0;
        if (last) {
            W->after[0] = final_mark == 0 ? '.' : final_mark;
            W->after[1] = 0;
        }
        /* syllables and phones */
        W->syl0 = (uint16_t)s->nsyl;
        int cur = -1, nuc_syl = -1;
        for (int mi = 0; mi < p->nmora; mi++) {
            const ja_mora *mo = &p->mora[mi];
            if (mo->kind == JA_MORA_PLAIN || cur < 0) {
                cur = clarus_stretch_add_syl(s);
                if (cur < 0)
                    return cur;
                s->syl[cur].word = (uint16_t)wi;
                s->syl[cur].phone0 = (uint16_t)s->nphone;
            }
            if (mo->kind == JA_MORA_LONG) {
                /* the vowel of the syllable becomes long */
                clarus_phone *ph = &s->phone[s->nphone - 1];
                int16_t v = (int16_t)ph->ph;
                for (unsigned j = JA_a; j <= JA_o; j++) {
                    if (v == ids->ph[j]) {
                        ph->ph = (uint16_t)ids->ph[JA_A + (j - JA_a)];
                        break;
                    }
                }
            } else {
                for (int q = 0; q < mo->nph; q++) {
                    int pn = clarus_stretch_add_phone(s);
                    if (pn < 0)
                        return pn;
                    s->phone[pn].ph = (uint16_t)mo->ph[q];
                    s->phone[pn].syl = (uint16_t)cur;
                    s->syl[cur].nphone++;
                }
            }
            if (mi + 1 == p->nucleus)
                nuc_syl = cur;
        }
        W->nsyl = (uint16_t)(s->nsyl - W->syl0);
        if (nuc_syl >= 0 && heard > 0) {
            /* Mark stress on accented syllable; leave tone clear on the last syllable. */
            s->syl[nuc_syl].stress = 1;
            s->syl[nuc_syl].tone = (uint32_t)nuc_syl + 1 < s->nsyl ? 1 : 0;
        }
        last_word = wi;
        wordno++;
    }
    /* the closing pause */
    int bi = clarus_stretch_add_break(s);
    if (bi < 0)
        return bi;
    clarus_break *b = &s->brk[bi];
    if (brk_n == 0)
        brk_run = (uint32_t)bi;
    b->kind = CLARUS_BK_SENTENCE;
    b->pause = CLARUS_PAUSE_BOUNDARY;
    b->phrase = CLARUS_NONE;
    b->after_word = last_word < 0 ? CLARUS_NONE : (uint16_t)last_word;
    b->ctl = CLARUS_NONE;
    b->ms = CLARUS_MS_MODEL;
    b->chars = CLARUS_NO_CHARS;
    b->text[0] = final_mark;
    s->tail_ctl0 = (uint16_t)(ctl_n ? ctl_run : nctl_seen);
    s->ntail_ctl = (uint16_t)ctl_n;
    s->brk_final = (uint16_t)bi;
    s->close = (uint8_t)close;
    if (close == CLARUS_CLOSE_SETTING && closing != NULL) {
        s->has_closing = 1;
        s->closing = *closing;
    }
    (void)brk_run;
    *out = s;
    return 0;
}

/* ja_next_unit's work, on the scratch stack (base/scratch.h): its control item tables are large. */
static int next_unit_with(clarus_lang_state *st, const clarus_unit_in *in, clarus_arena *a,
                          clarus_unit_out *out, work *w)
{
    memset(out, 0, sizeof *out);
    out->ts = in->ts;
    memset(w, 0, sizeof *w);
    w->t.arena = a;
    w->ph = clarus_arena_alloc(a, MAXPH * sizeof *w->ph, 8);
    w->item = clarus_arena_alloc(a, MAXCH * sizeof *w->item, 2);
    if (w->ph == NULL || w->item == NULL)
        return CLARUS_E_NOMEM;
    /* decode every text item in view, and note where the control items stand */
    size_t end_item = in->nitem;            /* the unit ends before this item ...            */
    int close = 0;
    bool truncated = false;                 /* more input than the window holds              */
    const clarus_ctl *closing = NULL;
    for (size_t k = 0; k < in->nitem; k++) {
        const clarus_item *it = &in->item[k];
        if (it->is_ctl) {
            int kd = it->ctl.kind;
            if (w->nctl < MAXCTL) {
                w->ctl_at[w->nctl] = (uint32_t)w->t.n;
                w->ctl_item[w->nctl] = (uint32_t)k;
                w->nctl++;
            }
            bool text_voice = it->ctl.route == CLARUS_RT_TEXT &&
                              (kd == CLARUS_C_GENDER || kd == CLARUS_C_HEAD || kd == CLARUS_C_ROUGH || kd == CLARUS_C_BREATH);
            if (clarus_ctl_closes(kd) || text_voice) {
                end_item = k;
                close = CLARUS_CLOSE_SETTING;
                closing = &it->ctl;
                w->nctl--;
                break;
            }
            if (kd == CLARUS_C_CHUNK_END && it->ctl.value == 0) {
                end_item = k;
                close = CLARUS_CLOSE_COMMIT;
                break;
            }
            continue;
        }
        size_t start = k == 0 ? in->first_byte : 0;
        size_t before = w->t.n;
        if (start < it->len) {
            /* no more than WINDOW characters are read ahead: a character is at most three bytes */
            size_t len = it->len - start, room = 3 * (WINDOW - w->t.n);
            if (len > room) {
                len = room;
                truncated = true;
            }
            int rc = ja_decode(st->L, it->code_set, in->text + it->off + start, len, (uint32_t)start, &w->t, NULL);
            if (rc == 0)
                rc = ja_normalise(&w->t, before);
            if (rc != 0)
                return rc;
        }
        if (w->t.n > WINDOW) {
            w->t.n = WINDOW;                /* what lies beyond is read by a later unit */
            truncated = true;
        }
        for (size_t c = before; c < w->t.n; c++)
            w->item[c] = (uint16_t)k;
        if (truncated || w->t.n >= WINDOW) {
            truncated = true;
            break;
        }
    }
    if (close == 0 && !in->complete && !truncated) {
        /* the end of the next unit is not known unless a sentence end is in view */
        bool seen = false;
        for (size_t c = 0; c < w->t.n && !seen; c++) {
            ja_text tmp = w->t;
            int kd = kind(&tmp, c);
            seen = kd == CH_END || kd == CH_QUESTION;
        }
        if (!seen)
            return 0;
    }
    /* find the sentence end among the characters */
    size_t n = w->t.n, endc = n;
    uint8_t final_mark = 0;
    for (size_t c = 0; c < n; c++) {
        int kd = kind(&w->t, c);
        if (kd == CH_END || kd == CH_QUESTION) {
            final_mark = kd == CH_QUESTION ? '?' : '.';
            endc = c + 1;
            /* marks, spaces and closing brackets right after it go with it */
            while (endc < n) {
                int k2 = kind(&w->t, endc);
                if (k2 == CH_END || k2 == CH_COMMA || k2 == CH_SPACE || k2 == CH_SILENT || k2 == CH_EXCLAIM)
                    endc++;
                else
                    break;
            }
            close = CLARUS_CLOSE_SENTENCE;
            closing = NULL;
            break;
        }
    }
    if (close == 0 && truncated) {
        /* the forced close of an over-long unit: at the last pause of the window, or its end */
        size_t cut = n;
        for (size_t c = n; c > n / 2; c--) {
            int kd = kind(&w->t, c - 1);
            if (kd == CH_COMMA || kd == CH_SPACE) {
                cut = c;
                break;
            }
        }
        endc = cut;
        close = CLARUS_CLOSE_FORCED;
    }
    if (close == 0)
        close = CLARUS_CLOSE_COMMIT;
    if (close == CLARUS_CLOSE_SETTING && final_mark == 0)
        final_mark = '.';                   /* mid-sentence voice setting ends unit with period pause */
    if (endc < n) {
        /* the unit ends inside the text: in the item of its last character */
        uint16_t k = w->item[endc - 1];
        out->items = k;
        out->bytes = w->t.src[endc - 1];
        if (out->bytes >= in->item[k].len) {
            out->items = (size_t)k + 1;
            out->bytes = 0;
        }
        end_item = out->items;
    } else if (end_item < in->nitem) {
        out->items = end_item + (close == CLARUS_CLOSE_SETTING || close == CLARUS_CLOSE_COMMIT ? 1 : 0);
    } else {
        out->items = in->nitem;
    }
    /* control items that stand after the end are not this unit's */
    size_t keep = 0;
    for (size_t k = 0; k < w->nctl; k++)
        if (w->ctl_at[k] <= endc && w->ctl_item[k] < (endc < n ? (uint32_t)w->item[endc - 1] + 1 : (uint32_t)in->nitem))
            keep = k + 1;
    if (endc < n)
        w->nctl = keep;
    /* a final exclamation mark at the end of what is read */
    size_t lastc = endc;
    while (lastc > 0 && kind(&w->t, lastc - 1) >= CH_COMMA)
        lastc--;
    for (size_t c = lastc; c < endc; c++)
        if (kind(&w->t, c) == CH_EXCLAIM && final_mark == 0)
            final_mark = '!';
    /* the phrases, the pauses and the control items in the order of the stream */
    size_t ci = 0, seg = 0;
    for (size_t c = 0; c <= endc; c++) {
        bool at_end = c == endc;
        int kd = at_end ? CH_END : kind(&w->t, c);
        bool ctl_here = ci < w->nctl && w->ctl_at[ci] == c;
        if (kd != CH_TEXT || ctl_here) {
            int rc = analyse(st, w, a, seg, c);
            if (rc != 0)
                return rc;
            while (ci < w->nctl && w->ctl_at[ci] == c) {
                const clarus_ctl *ct = &in->item[w->ctl_item[ci]].ctl;
                if (ct->kind == CLARUS_C_PRON) {
                    /* a pronunciation as typed: one phrase */
                    clarus_pron pr;
                    if (w->nph < MAXPH && clarus_pron_parse(st->L, ct->ptr, ct->len, &pr, a) == 1) {
                        ja_phrase *p = &w->ph[w->nph];
                        memset(p, 0, sizeof *p);
                        for (uint16_t sy = 0; sy < pr.nsyl && p->nmora < JA_MAX_MORA; sy++) {
                            ja_mora *mo = &p->mora[p->nmora++];
                            mo->kind = JA_MORA_PLAIN;
                            mo->nph = 0;
                            for (uint16_t q = 0; q < pr.syl[sy].nphone && mo->nph < 3; q++)
                                mo->ph[mo->nph++] = (int16_t)pr.phone[pr.syl[sy].phone0 + q];
                            if (pr.syl[sy].stress == 1)
                                p->nucleus = p->nmora;
                        }
                        if ((rc = push_ev(w, a, (ev){ 0, 0, 0, (uint32_t)w->nph++ })) != 0)
                            return rc;
                    }
                }
                if ((rc = push_ev(w, a, (ev){ 2, 0, 0, (uint32_t)ci })) != 0)
                    return rc;
                ci++;
            }
            if (!at_end) {
                if (kd == CH_COMMA || kd == CH_SPACE)
                    rc = push_pause(w, a, ',', false);
                else if (kd == CH_EXCLAIM && c + 1 < lastc)
                    rc = push_pause(w, a, '!', false);
                if (rc != 0)
                    return rc;
                seg = kd == CH_TEXT ? c : c + 1;
            }
        }
    }
    /* a pause at the very end is the closing one */
    while (w->nev > 0 && w->ev[w->nev - 1].type == 1)
        w->nev--;
    bool any = false;
    for (size_t k = 0; k < w->nev; k++)
        any = any || w->ev[k].type == 0;
    if (!any) {
        /* nothing to say: the control items go on alone */
        clarus_ctl *pc = clarus_arena_alloc(a, (w->nctl + 1) * sizeof *pc, 8);
        if (pc == NULL)
            return CLARUS_E_NOMEM;
        for (size_t k = 0; k < w->nctl; k++)
            pc[k] = in->item[w->ctl_item[k]].ctl;
        size_t np = w->nctl;
        if (close == CLARUS_CLOSE_SETTING && closing != NULL)
            pc[np++] = *closing;
        out->pending_ctl = pc;
        out->npending = np;
        return 1;
    }
    st->last_ph = w->ph;
    st->last_nph = w->nph;
    int rc = insert_pauses(w, a, st->d.off);
    if (rc == 0)
        rc = build(st, w, in, a, final_mark, close, closing, &out->stretch);
    if (rc != 0)
        return rc;
    const char *where = NULL;
    if (clarus_stretch_check(&st->L->inv, out->stretch, CLARUS_CHK_TEXT, &where) != 0)
        return CLARUS_E_INTERNAL;
    return 1;
}

int ja_next_unit(clarus_lang_state *st, const clarus_unit_in *in, clarus_arena *a, clarus_unit_out *out)
{
    size_t mark = clarus_scratch_mark();
    work *w = CLARUS_SCRATCH_NEW(work, 1);
    int rc;
    if (w != NULL) {
        rc = next_unit_with(st, in, a, out, w);
    } else {
        memset(out, 0, sizeof *out);
        rc = CLARUS_E_NOMEM;
    }
    clarus_scratch_release(mark);
    return rc;
}

/* Report formatter: strips final-syllable stress so only syllables with `tone` print an accent digit. */
int ja_report(clarus_lang_state *st, const clarus_stretch *s, clarus_buf *out)
{
    (void)st;
    clarus_stretch copy = *s;
    clarus_syl *syl = NULL;
    if (s->nsyl > 0) {
        syl = malloc(s->nsyl * sizeof *syl);
        if (syl == NULL)
            return CLARUS_E_NOMEM;
        memcpy(syl, s->syl, s->nsyl * sizeof *syl);
        for (uint32_t i = 0; i < s->nsyl; i++)
            if (syl[i].tone == 0)
                syl[i].stress = 0;
        copy.syl = syl;
    }
    int rc = clarus_report_write(st->L, &copy, out);
    free(syl);
    return rc;
}
