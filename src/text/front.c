/*
 * text/front.c -- shared front end for alphabetic languages: language hook helpers (emit,
 * dictionary order, replacement text, spelling modes, control items). The unit reader and stretch
 * builder live in front_unit.c. Contract: text/front.h.
 *
 * Design choices in the shared front end:
 *  - abbreviation volumes are queried on whole tokens only, never partial tokens; replacement text
 *    from an abbreviation volume is not re-looked up in the main or abbreviation volumes;
 *  - trailing punctuation marks left after a dictionary hit are converted into breaks by
 *    default_marks below, since the language's `expand` hook is not called on replaced tokens;
 *  - spelling modes: mode 1 names letters and digits while keeping trailing marks as marks; modes 2
 *    and 3 name every character including marks. Names come from `char_name`, falling back to the
 *    character itself for letters and digits;
 *  - an annotation in a dictionary replacement that closes the stretch closes it after the token
 *    being replaced.
 */
#include <stdio.h>
#include <stdlib.h>

#include "text/front_int.h"

struct clarus_lang_state {
    struct clarus_front fe;
};

/* ---- characters ----------------------------------------------------------------------------- */

/* White space is the space, once tidied (text/input.c): the bytes the language reads as a space
   without tidying them (0xA0, 0xAD, 0xFF) stay inside a token. */
bool fr_is_space(const clarus_langdata *L, uint8_t b)
{
    (void)L;
    return b == 0x20;
}

bool fr_is_mark_byte(const clarus_langdata *L, uint8_t b)
{
    if (b == '.' || b == ',' || b == ';' || b == ':' || b == '!' || b == '?')
        return true;
    return L != NULL && L->charset != NULL && L->charset[b].scalar == 0x2026;
}

uint32_t fr_body_len(const clarus_langdata *L, const uint8_t *s, uint32_t len)
{
    while (len > 0 && fr_is_mark_byte(L, s[len - 1]))
        len--;
    return len;
}

static bool is_letter(const clarus_langdata *L, uint8_t b)
{
    if (L != NULL && L->charset != NULL)
        return L->charset[b].klass == CLARUS_CH_LETTER;
    return clarus_is_alpha(b);
}

static bool is_alnum(const clarus_langdata *L, uint8_t b)
{
    if (L != NULL && L->charset != NULL)
        return L->charset[b].klass == CLARUS_CH_LETTER || L->charset[b].klass == CLARUS_CH_DIGIT;
    return clarus_is_alpha(b) || clarus_is_digit(b);
}

static uint8_t lower_of(const clarus_langdata *L, uint8_t b)
{
    if (L != NULL && L->charset != NULL)
        return L->charset[b].lower;
    return clarus_is_upper(b) ? (uint8_t)(b + 32) : b;
}

static bool is_upper(const clarus_langdata *L, uint8_t b)
{
    if (L != NULL && L->charset != NULL)
        return (L->charset[b].flags & CLARUS_CHF_UPPER) != 0;
    return clarus_is_upper(b);
}

const char *fr_break_name(int kind)
{
    switch (kind) {
    case CLARUS_BK_COMMA:     return "comma";
    case CLARUS_BK_SEMICOLON: return "semicolon";
    case CLARUS_BK_SENTENCE:  return "sentence";
    case CLARUS_BK_COMMIT:    return "commit";
    case CLARUS_BK_SETTING:   return "setting";
    case CLARUS_BK_FORCED:    return "forced";
    case CLARUS_BK_ANNOT:     return "annot";
    case CLARUS_BK_HEAD_SIZE: return "head";
    case CLARUS_BK_PREDICTED: return "predicted";
    case CLARUS_BK_MODE:      return "mode";
    default:               return "?";
    }
}

static bool passed_over(int rc) { return rc == CLARUS_E_NOSYS; }

static int arena_fail(const clarus_front *fe) { return clarus_arena_capped(fe->a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM; }

/* ---- the language's state ------------------------------------------------------------------- */

int clarus_front_open_any(const clarus_lang *lang, const clarus_langdata *data, const clarus_lang_env *env,
                       clarus_lang_state **out)
{
    clarus_lang_state *st;

    if (lang == NULL || data == NULL || out == NULL)
        return CLARUS_E_ARG;
    *out = NULL;
    st = calloc(1, sizeof *st);
    if (st == NULL)
        return CLARUS_E_NOMEM;
    st->fe.lang = lang;
    st->fe.L = data;
    if (env != NULL)
        st->fe.env = *env;
    st->fe.hooks = lang->hooks;
    *out = st;
    return 0;
}

static int front_open(const clarus_lang *lang, const clarus_langdata *data, const clarus_lang_env *env, clarus_lang_state **out)
{
    const clarus_front_ops *h = lang != NULL ? lang->hooks : NULL;
    int rc;

    if (h != NULL && h->ready != NULL && (rc = h->ready(data)) != 0)
        return rc;
    return clarus_front_open_any(lang, data, env, out);
}

static void front_close(clarus_lang_state *st) { free(st); }

static void front_forget(clarus_lang_state *st)
{
    if (st == NULL)
        return;
    st->fe.head_n = st->fe.head_c = 0;
}

const clarus_langdata   *clarus_front_data(const clarus_front *fe) { return fe != NULL ? fe->L : NULL; }
const clarus_text_state *clarus_front_state(const clarus_front *fe) { return fe != NULL ? &fe->ts : NULL; }
clarus_arena            *clarus_front_arena(clarus_front *fe) { return fe != NULL ? fe->a : NULL; }
void                 *clarus_front_user(clarus_front *fe) { return fe != NULL ? fe->user : NULL; }
void                  clarus_front_set_user(clarus_front *fe, void *user) { if (fe != NULL) fe->user = user; }

bool clarus_front_cancelled(clarus_front *fe)
{
    return fe != NULL && fe->env.cancelled != NULL && fe->env.cancelled(fe->env.ctx);
}

int clarus_front_code(clarus_front *fe, const char *column, const char *name, int32_t *number)
{
    if (fe == NULL || fe->L == NULL || column == NULL || name == NULL || number == NULL)
        return CLARUS_E_ARG;
    return clarus_langdata_code(fe->L, column, name, number);
}

void clarus_front_read_len(clarus_front *fe, uint32_t n)
{
    if (fe == NULL)
        return;
    fe->cur_len_override = n;
    fe->has_len_override = true;
}

/* ---- emitting ------------------------------------------------------------------------------- */

static int add_event(clarus_front *fe, int type, uint32_t idx)
{
    fr_ev *e = FR_APPEND(fe, ev, nev, cap_ev, fr_ev);

    if (e == NULL)
        return arena_fail(fe);
    e->type = (uint8_t)type;
    e->idx = idx;
    return 0;
}

static int step(clarus_front *fe)
{
    if (++fe->steps > FR_UNITS_STEPS)
        return CLARUS_E_LIMIT;
    if (clarus_front_cancelled(fe))
        return CLARUS_E_CANCELLED;
    return 0;
}

static int word_common(clarus_front *fe, fr_word **out)
{
    fr_word *w;
    int rc = step(fe);

    if (rc != 0)
        return rc;
    w = FR_APPEND(fe, word, nword, cap_word, fr_word);
    if (w == NULL)
        return arena_fail(fe);
    memset(w, 0, sizeof *w);
    w->chars = CLARUS_NO_CHARS;
    w->shape = fe->pending_shape;
    fe->pending_shape = 0;
    if (fe->cur != NULL) {
        w->src_off = fe->cur->t.src_off;
        w->src_len = fe->cur->t.len;
    }
    *out = w;
    return 0;
}

/* Whether the word being emitted was written with a capital first letter (clarus_front_word_text): the
   letters are looked for, as small letters, in the text of the token being read (from where the
   last word of it was found, so that a token cut in pieces gives each piece its own letter); a
   word that is not in the text at all (a number said in words, an abbreviation spelt out) has the
   capital of the token's first letter. */
static uint8_t word_cap(clarus_front *fe, const uint8_t *letters, size_t n)
{
    const clarus_tok *t = fe->tok_src != NULL ? fe->tok_src : fe->cur != NULL ? &fe->cur->t : NULL;

    if (t == NULL || t->s == NULL || n == 0)
        return 0;
    for (uint32_t i = fe->tok_pos; i + n <= t->len; i++) {
        size_t k = 0;

        while (k < n && lower_of(fe->L, t->s[i + k]) == letters[k])
            k++;
        if (k == n) {
            fe->tok_pos = (uint32_t)(i + n);
            return is_upper(fe->L, t->s[i]) ? 1 : 0;
        }
    }
    for (uint32_t i = 0; i < t->len; i++)
        if (is_letter(fe->L, t->s[i]))
            return is_upper(fe->L, t->s[i]) ? 1 : 0;
    return 0;
}

int clarus_front_emit_word(clarus_front *fe, const uint8_t *letters, size_t n, unsigned flags)
{
    fr_word *w;
    uint8_t *copy;
    int rc;

    if (fe == NULL || (letters == NULL && n != 0))
        return CLARUS_E_ARG;
    if ((rc = word_common(fe, &w)) != 0)
        return rc;
    copy = clarus_arena_alloc(fe->a, n + 1, 1);
    if (copy == NULL)
        return arena_fail(fe);
    if (n != 0)
        memcpy(copy, letters, n);
    w->letters = copy;
    w->n = (uint32_t)n;
    w->flags = flags;
    w->cap = word_cap(fe, copy, n);
    if ((rc = add_event(fe, FR_EV_WORD, fe->nword - 1)) != 0)
        return rc;
    return (int)(fe->nword - 1);
}

int clarus_front_emit_pron(clarus_front *fe, const clarus_pron *p)
{
    fr_word *w;
    uint16_t *ph;
    clarus_pron_syl *sy;
    uint8_t *mk;
    int rc;

    if (fe == NULL || p == NULL)
        return CLARUS_E_ARG;
    if ((rc = word_common(fe, &w)) != 0)
        return rc;
    ph = clarus_arena_alloc(fe->a, (size_t)p->nphone * sizeof *ph + 2, 2);
    sy = clarus_arena_alloc(fe->a, (size_t)p->nsyl * sizeof *sy + sizeof *sy, 2);
    mk = clarus_arena_alloc(fe->a, (size_t)p->nphone + 1, 1);
    if (ph == NULL || sy == NULL || mk == NULL)
        return arena_fail(fe);
    if (p->nphone != 0) {
        memcpy(ph, p->phone, (size_t)p->nphone * sizeof *ph);
        if (p->mark != NULL)
            memcpy(mk, p->mark, p->nphone);
        else
            memset(mk, CLARUS_PRON_UNMARKED, p->nphone);
    }
    if (p->nsyl != 0)
        memcpy(sy, p->syl, (size_t)p->nsyl * sizeof *sy);
    w->pron = *p;
    w->pron.phone = ph;
    w->pron.syl = sy;
    w->pron.mark = mk;
    w->has_pron = 1;
    w->letters = (const uint8_t *)"";
    if ((rc = add_event(fe, FR_EV_WORD, fe->nword - 1)) != 0)
        return rc;
    return (int)(fe->nword - 1);
}

static int mark_kind(const uint8_t *p, uint32_t n)
{
    bool strong = false, semi = false, dots = n > 0;

    for (uint32_t i = 0; i < n; i++) {
        if (p[i] != '.')
            dots = false;
        if (p[i] == '.' || p[i] == '?' || p[i] == '!' || p[i] == ':')
            strong = true;
        else if (p[i] == ';')
            semi = true;
    }
    if (dots && n >= 2)
        return CLARUS_BK_COMMA;
    return strong ? CLARUS_BK_SENTENCE : semi ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA;
}

static void fill_break(fr_break *b, int kind)
{
    memset(b, 0, sizeof *b);
    b->kind = (uint8_t)kind;
    b->ctl = -1;
    b->pause = kind == CLARUS_BK_ANNOT || kind == CLARUS_BK_MODE ? CLARUS_PAUSE_ANNOTATION
             : kind == CLARUS_BK_HEAD_SIZE                    ? CLARUS_PAUSE_VOICE
                                                           : CLARUS_PAUSE_BOUNDARY;
    b->in_phrase = kind == CLARUS_BK_ANNOT || kind == CLARUS_BK_HEAD_SIZE || kind == CLARUS_BK_PREDICTED;
    b->ms = kind == CLARUS_BK_ANNOT || kind == CLARUS_BK_HEAD_SIZE ? 0 : CLARUS_MS_MODEL;
    b->chars = CLARUS_NO_CHARS;
}

static void put_text(uint8_t *dst, size_t cap, const char *s, size_t n)
{
    if (n >= cap)
        n = cap - 1;
    memcpy(dst, s, n);
    dst[n] = 0;
}

int clarus_front_emit_break(clarus_front *fe, int kind, int32_t ms, const char *mark)
{
    return clarus_front_emit_break_text(fe, kind, ms, mark, mark);
}

int clarus_front_emit_break_text(clarus_front *fe, int kind, int32_t ms, const char *mark, const char *text)
{
    fr_break *b;
    size_t mn = mark != NULL ? strlen(mark) : 0;
    size_t tn = text != NULL ? strlen(text) : 0;
    int rc;

    if (fe == NULL || kind < CLARUS_BK_COMMA || kind > CLARUS_BK_MODE)
        return CLARUS_E_ARG;
    if ((rc = step(fe)) != 0)
        return rc;
    b = FR_APPEND(fe, brk, nbrk, cap_brk, fr_break);
    if (b == NULL)
        return arena_fail(fe);
    fill_break(b, kind);
    if (mn > FR_MARK_MAX)
        mn = FR_MARK_MAX;
    if (mn != 0)
        memcpy(b->mark, mark, mn);
    if (kind == CLARUS_BK_ANNOT) {
        char t[16];

        b->ms = ms;
        put_text(b->text, sizeof b->text, t, (size_t)snprintf(t, sizeof t, "`p%d", ms));
    } else if (tn != 0) {
        put_text(b->text, sizeof b->text, text, tn);
    }
    if (kind == CLARUS_BK_PREDICTED && ms > 0)
        b->ms = ms;                 /* a length the language measured for the break it makes itself */
    if (fe->cur != NULL) {
        b->chars = fe->cur->no_chars && kind == CLARUS_BK_ANNOT ? CLARUS_NO_CHARS : (int32_t)fe->cur_c_end;
        if (mn != 0)
            fe->cur_marks += (uint32_t)mn;
        /* Pause mode 2 inserts an implicit smallest pause annotation before a mark, replacing the
           mark's own pause with that annotation's pause. */
        if (fe->cur->mode_ann && mn != 0 &&
            (kind == CLARUS_BK_COMMA || kind == CLARUS_BK_SEMICOLON || kind == CLARUS_BK_SENTENCE)) {
            b->kind = CLARUS_BK_MODE;
            b->pause = CLARUS_PAUSE_ANNOTATION;
            b->in_phrase = 0;
            b->ms = 1;
            put_text(b->text, sizeof b->text, "`p1", 3);
        }
    }
    if ((rc = add_event(fe, FR_EV_BREAK, fe->nbrk - 1)) != 0)
        return rc;
    return 0;
}

int fr_default_marks(clarus_front *fe, const uint8_t *punct, uint32_t n)
{
    char m[FR_MARK_MAX + 1];

    if (n == 0)
        return 0;
    if (n > FR_MARK_MAX)
        n = FR_MARK_MAX;
    memcpy(m, punct, n);
    m[n] = 0;
    return clarus_front_emit_break(fe, mark_kind(punct, n), CLARUS_MS_MODEL, m);
}

/* ---- the dictionaries ----------------------------------------------------------------------- */

/* One look-up: the caller's set (from == 0) or the language's carried one (from == 1). 1 and the
   translation appended to *out on a hit, 0 on a miss, a negative error. */
static int lookup(clarus_front *fe, int from, int volume, const uint8_t *key, size_t kn, clarus_buf *out)
{
    int rc;

    if (kn == 0)
        return 0;
    if (kn > FR_MATCH_MAX)
        kn = FR_MATCH_MAX;
    if (from == 0) {
        rc = fe->env.dict != NULL ? fe->env.dict(fe->env.ctx, volume, key, kn, out) : 0;
    } else {
        if (!fe->ts.builtin_dict)
            return 0;
        rc = clarus_cdict_get(fe->L, volume, key, kn, out);
        if (rc == CLARUS_E_DATA)
            rc = 0;
    }
    return rc > 0 ? 1 : rc;
}

/* The carried main volume's second try (10 B8.1): a token whose first letter alone is a capital is
   asked for again with that letter made small. */
static int lookup_lowered(clarus_front *fe, const uint8_t *key, size_t kn, clarus_buf *out)
{
    uint8_t tmp[FR_MATCH_MAX];
    size_t n = kn > FR_MATCH_MAX ? FR_MATCH_MAX : kn;

    if (n == 0 || !is_upper(fe->L, key[0]))
        return 0;
    for (size_t i = 1; i < n; i++)
        if (is_upper(fe->L, key[i]))
            return 0;
    memcpy(tmp, key, n);
    tmp[0] = lower_of(fe->L, key[0]);
    return lookup(fe, 1, CLARUS_DICT_MAIN, tmp, n, out);
}

/* Replacement text goes in. A translation ending in a single letter standing by itself gets a
   space after it where the matched part is followed by a full stop and a letter or digit (10 B6,
   `zork.conf`): `follow` points at what stands after the part in its token, or is NULL. */
static int put_translation(clarus_front *fe, const clarus_buf *tr, const uint8_t *follow, const uint8_t *follow_end,
                           unsigned skip)
{
    if (tr->len == 0)
        return 0;
    if (follow != NULL && follow_end - follow >= 2 && follow[0] == '.' && is_alnum(fe->L, follow[1]) &&
        is_letter(fe->L, tr->p[tr->len - 1]) && (tr->len == 1 || tr->p[tr->len - 2] == ' ')) {
        clarus_buf b = CLARUS_BUF_INIT;
        int rc = clarus_buf_append(&b, tr->p, tr->len);

        if (rc == 0)
            rc = clarus_buf_putc(&b, ' ');
        if (rc == 0)
            rc = clarus_front_emit_text(fe, b.p, b.len, skip);
        clarus_buf_free(&b);
        return rc;
    }
    return clarus_front_emit_text(fe, tr->p, tr->len, skip);
}

/* Caller's main, then the carried main. `stop`: the token is followed by a full stop and a space,
   so the carried volume is asked first for the token with its stop (10 B8.1). *used_stop says
   which won. */
static int main_lookup(clarus_front *fe, const uint8_t *key, size_t kn, bool stop, clarus_buf *out, bool *used_stop)
{
    int rc;

    *used_stop = false;
    if ((rc = lookup(fe, 0, CLARUS_DICT_MAIN, key, kn, out)) != 0)
        return rc;
    if (stop && kn + 1 <= FR_MATCH_MAX) {
        uint8_t k2[FR_MATCH_MAX + 1];

        memcpy(k2, key, kn);
        k2[kn] = '.';
        if ((rc = lookup(fe, 1, CLARUS_DICT_MAIN, k2, kn + 1, out)) != 0) {
            *used_stop = rc > 0;
            return rc;
        }
    }
    if ((rc = lookup(fe, 1, CLARUS_DICT_MAIN, key, kn, out)) != 0)
        return rc;
    return lookup_lowered(fe, key, kn, out);
}

int clarus_front_main(clarus_front *fe, const uint8_t *part, size_t n)
{
    clarus_buf tr = CLARUS_BUF_INIT;
    bool stop;
    int rc;

    if (fe == NULL || (part == NULL && n != 0))
        return CLARUS_E_ARG;
    if ((fe->skip & FR_SKIP(CLARUS_DICT_MAIN)) != 0 || n == 0)
        return 0;
    rc = main_lookup(fe, part, n, false, &tr, &stop);
    if (rc > 0) {
        const uint8_t *follow = NULL, *follow_end = NULL;

        if (fe->cur != NULL && fe->depth == 0 && part >= fe->cur->t.s && part + n <= fe->cur->t.s + fe->cur->t.len) {
            follow = part + n;
            follow_end = fe->cur->t.s + fe->cur->t.len;
        }
        rc = put_translation(fe, &tr, follow, follow_end, fe->skip | FR_SKIP(CLARUS_DICT_MAIN));
        clarus_buf_free(&tr);
        return rc < 0 ? rc : 1;
    }
    clarus_buf_free(&tr);
    if (rc < 0)
        return rc;
    if (fe->hooks != NULL && fe->hooks->main_fallback != NULL && fe->depth < FR_DEPTH_MAX && !fe->in_fallback) {
        clarus_tok t;

        memset(&t, 0, sizeof t);
        t.s = part;
        t.len = (uint32_t)n;
        t.body = fr_body_len(fe->L, part, (uint32_t)n);
        fe->in_fallback = true;
        rc = fe->hooks->main_fallback(fe, &t);
        fe->in_fallback = false;
        if (passed_over(rc))
            rc = 0;
        return rc;
    }
    return 0;
}

int clarus_front_lookup_main(clarus_front *fe, const uint8_t *key, size_t n, clarus_buf *out)
{
    bool used;
    int rc;

    if (fe == NULL || out == NULL || (key == NULL && n != 0))
        return CLARUS_E_ARG;
    if ((fe->skip & FR_SKIP(CLARUS_DICT_MAIN)) != 0 || n == 0)
        return 0;
    rc = main_lookup(fe, key, n, false, out, &used);
    return rc < 0 ? rc : rc > 0 ? 1 : 0;
}

int clarus_front_root(clarus_front *fe, const uint8_t *stem, size_t n, clarus_buf *out)
{
    int rc;

    if (fe == NULL || out == NULL || (stem == NULL && n != 0))
        return CLARUS_E_ARG;
    if ((rc = lookup(fe, 0, CLARUS_DICT_ROOT, stem, n, out)) != 0)
        return rc;
    return lookup(fe, 1, CLARUS_DICT_ROOT, stem, n, out);
}

/* ---- replacement text ----------------------------------------------------------------------- */

static void make_tok(clarus_front *fe, clarus_tok *t, const uint8_t *s, uint32_t len, uint32_t off)
{
    memset(t, 0, sizeof *t);
    t->s = s;
    t->len = len;
    t->body = fr_body_len(fe->L, s, len);
    t->src_off = off;
    t->flags = CLARUS_TK_REPLACED;
}

int clarus_front_emit_text(clarus_front *fe, const uint8_t *text, size_t n, unsigned skip_volumes)
{
    clarus_annot_env env;
    size_t i = 0;
    unsigned saved_skip;
    int rc = 0;

    if (fe == NULL || (text == NULL && n != 0))
        return CLARUS_E_ARG;
    if (fe->depth >= FR_DEPTH_MAX)
        return 0;
    env.lang = fe->L;
    env.real_world_units = false;
    saved_skip = fe->skip;
    fe->depth++;
    fe->skip = skip_volumes;
    while (i < n && rc == 0) {
        clarus_tok t;
        size_t j;

        while (i < n && fr_is_space(fe->L, text[i]))
            i++;
        if (i >= n)
            break;
        if (text[i] == '`') {
            clarus_ctl c;
            int r;

            memset(&c, 0, sizeof c);
            r = clarus_annot_lex(&env, text + i, text + n, i == 0 || fr_is_space(fe->L, text[i - 1]), &c, fe->a);
            if (r < 0) {
                rc = r;
                break;
            }
            if (r > 0) {
                rc = fr_ctl(fe, &c, 1, CLARUS_NO_CHARS);
                i += (size_t)r;
                continue;
            }
        }
        for (j = i; j < n && !fr_is_space(fe->L, text[j]); j++)
            ;
        make_tok(fe, &t, text + i, (uint32_t)(j - i), 0);
        rc = fr_token(fe, &t, skip_volumes, fe->depth);
        i = j;
    }
    fe->depth--;
    fe->skip = saved_skip;
    return rc;
}

/* ---- one token ------------------------------------------------------------------------------ */

static int default_expand(clarus_front *fe, const clarus_tok *tok)
{
    int rc = 0;

    if (tok->body != 0) {
        uint8_t *low = clarus_arena_alloc(fe->a, tok->body, 1);

        if (low == NULL)
            return arena_fail(fe);
        for (uint32_t i = 0; i < tok->body; i++)
            low[i] = lower_of(fe->L, tok->s[i]);
        rc = clarus_front_emit_word(fe, low, tok->body, 0);
        if (rc < 0)
            return rc;
    }
    return fr_default_marks(fe, tok->s + tok->body, tok->len - tok->body);
}

static int spell_byte(clarus_front *fe, uint8_t c, int mode)
{
    int rc = CLARUS_E_NOSYS;

    if (fe->hooks != NULL && fe->hooks->char_name != NULL) {
        clarus_buf name = CLARUS_BUF_INIT;

        rc = fe->hooks->char_name(fe, c, mode, &name);
        if (rc == 0 && name.len != 0) {
            uint8_t text_mode = fe->ts.text_mode;   /* a name is read as words whatever the mode */

            fe->ts.text_mode = 0;
            rc = clarus_front_emit_text(fe, name.p, name.len, FR_SKIP(CLARUS_DICT_MAIN) | FR_SKIP(CLARUS_DICT_ROOT) |
                                     FR_SKIP(CLARUS_DICT_ABBV));
            fe->ts.text_mode = text_mode;
        } else if (rc == 0)
            rc = CLARUS_E_NOSYS;
        clarus_buf_free(&name);
        if (rc == 0)
            return 0;
        if (!passed_over(rc))
            return rc;
    }
    if (is_alnum(fe->L, c)) {
        uint8_t l = lower_of(fe->L, c);

        rc = clarus_front_emit_word(fe, &l, 1, CLARUS_EW_LETTER | CLARUS_EW_NO_ROOT);
        return rc < 0 ? rc : 0;
    }
    return 0;
}

static int spell(clarus_front *fe, const clarus_tok *tok)
{
    int mode = fe->ts.text_mode;
    uint32_t upto = mode == 1 ? tok->body : tok->len;
    int rc = 0;

    for (uint32_t i = 0; i < upto && rc == 0; i++)
        rc = spell_byte(fe, tok->s[i], mode);
    if (rc == 0 && mode == 1)
        rc = fr_default_marks(fe, tok->s + tok->body, tok->len - tok->body);
    return rc;
}

static int token_body(clarus_front *fe, const clarus_tok *tok, unsigned skip, int depth);

/* One token through the dictionaries and the language's reading. What the accessors that speak of
   "the token being read" (the word before it, the capital of a word) go by is set here, and put
   back at the end, since a translation is read token by token inside the token that has it. */
int fr_token(clarus_front *fe, const clarus_tok *tok, unsigned skip, int depth)
{
    const clarus_tok *src = fe->tok_src;
    uint32_t w0 = fe->tok_word0, pos = fe->tok_pos;
    int rc;

    fe->tok_src = tok;
    fe->tok_word0 = fe->nword;
    fe->tok_pos = 0;
    rc = token_body(fe, tok, skip, depth);
    fe->tok_src = src;
    fe->tok_word0 = w0;
    fe->tok_pos = pos;
    return rc;
}

static int token_body(clarus_front *fe, const clarus_tok *tok, unsigned skip, int depth)
{
    const uint8_t *punct = tok->s + tok->body;
    uint32_t pn = tok->len - tok->body;
    int rc;

    (void)depth;
    if ((rc = step(fe)) != 0)
        return rc;
    if (fe->ts.text_mode != 0)
        return spell(fe, tok);

    /* 1. main: the caller's, the carried, the language's fallbacks (10 B5.5 steps 1 to 3) */
    if (!(skip & FR_SKIP(CLARUS_DICT_MAIN)) && tok->body != 0) {
        clarus_buf tr = CLARUS_BUF_INIT;
        bool stop = false, used = false;
        bool top = fe->depth == 0 && fe->cur != NULL;

        if (top && pn == 1 && punct[0] == '.' && fe->cur->followed_by_space)
            stop = true;
        rc = main_lookup(fe, tok->s, tok->body, stop, &tr, &used);
        if (rc > 0) {
            rc = put_translation(fe, &tr, NULL, NULL, skip | FR_SKIP(CLARUS_DICT_MAIN));
            clarus_buf_free(&tr);
            if (rc < 0)
                return rc;
            fe->stop_used = used;
            return used ? 0 : fr_default_marks(fe, punct, pn);
        }
        clarus_buf_free(&tr);
        if (rc < 0)
            return rc;
        if (fe->hooks != NULL && fe->hooks->main_fallback != NULL && !fe->in_fallback) {
            fe->in_fallback = true;
            rc = fe->hooks->main_fallback(fe, tok);
            fe->in_fallback = false;
            if (passed_over(rc))
                rc = 0;
            if (rc < 0)
                return rc;
            if (rc > 0)
                return fr_default_marks(fe, punct, pn);
        }
    }

    /* 2. the abbreviation volumes, while they are on (10 B5.4, B7) */
    if (fe->ts.abbreviations && !(skip & FR_SKIP(CLARUS_DICT_ABBV)) && tok->body != 0) {
        clarus_buf tr = CLARUS_BUF_INIT;
        bool with_stop = false;

        for (int from = 0; from < 2 && tr.len == 0; from++) {
            if (pn >= 1 && punct[0] == '.' && tok->body + 1 <= FR_MATCH_MAX) {
                rc = lookup(fe, from, CLARUS_DICT_ABBV, tok->s, tok->body + 1u, &tr);
                if (rc > 0)
                    with_stop = true;
            } else {
                rc = 0;
            }
            if (rc == 0)
                rc = lookup(fe, from, CLARUS_DICT_ABBV, tok->s, tok->body, &tr);
            if (rc < 0) {
                clarus_buf_free(&tr);
                return rc;
            }
            if (rc > 0)
                break;
        }
        if (tr.len != 0) {
            rc = clarus_front_emit_text(fe, tr.p, tr.len,
                                     skip | FR_SKIP(CLARUS_DICT_ABBV) | FR_SKIP(CLARUS_DICT_MAIN));
            clarus_buf_free(&tr);
            if (rc < 0)
                return rc;
            fe->stop_used = with_stop;          /* the stop was the entry's: it ends nothing */
            return with_stop ? fr_default_marks(fe, punct + 1, pn - 1) : fr_default_marks(fe, punct, pn);
        }
        clarus_buf_free(&tr);
    }

    /* 3. the language reads it */
    if (fe->hooks != NULL && fe->hooks->expand != NULL) {
        clarus_tok first = *tok;

        /* CLARUS_TK_FIRST: nothing, neither a word nor a break, stands before it in the unit */
        if ((tok->flags & CLARUS_TK_REPLACED) == 0 && fe->nword == 0 && fe->nbrk == 0)
            first.flags |= CLARUS_TK_FIRST;
        rc = fe->hooks->expand(fe, &first);
        if (!passed_over(rc))
            return rc < 0 ? rc : 0;
    }
    return default_expand(fe, tok);
}

/* ---- control items -------------------------------------------------------------------------- */

static int add_ctl(clarus_front *fe, const clarus_ctl *c, uint32_t *idx)
{
    clarus_ctl *d = FR_APPEND(fe, ctl, nctl, cap_ctl, clarus_ctl);

    if (d == NULL)
        return arena_fail(fe);
    *d = *c;
    if (c->ptr != NULL && c->len != 0) {
        void *p = clarus_arena_alloc(fe->a, c->len, 1);

        if (p == NULL)
            return arena_fail(fe);
        memcpy(p, c->ptr, c->len);
        d->ptr = p;
    }
    *idx = fe->nctl - 1;
    return add_event(fe, FR_EV_CTL, *idx);
}

static void apply_reading(clarus_front *fe, const clarus_ctl *c)
{
    switch (c->kind) {
    case CLARUS_C_TEXT_MODE:    fe->ts.text_mode = (uint8_t)c->value; break;
    case CLARUS_C_NUMBER_MODE:  fe->ts.number_mode = (uint8_t)c->value; break;
    case CLARUS_C_ABBREV:       fe->ts.abbreviations = (uint8_t)c->value; break;
    case CLARUS_C_PHRASE_PRED:  fe->ts.phrase_prediction = (uint8_t)c->value; break;
    case CLARUS_C_BUILTIN_DICT: fe->ts.builtin_dict = (uint8_t)c->value; break;
    case CLARUS_C_PAUSE_MODE:   fe->ts.pause_mode = (uint8_t)c->value; break;
    case CLARUS_C_ROMANISER:    fe->ts.romaniser = (uint8_t)c->value; break;
    case CLARUS_C_CLARITY:      fe->ts.clarity = (uint8_t)c->value; break;
    default: break;
    }
}

int fr_ctl(clarus_front *fe, const clarus_ctl *c, int origin, int32_t chars)
{
    uint32_t idx = 0;
    int rc;

    if ((rc = step(fe)) != 0)
        return rc;
    if (clarus_ctl_closes(c->kind)) {
        if (origin == 1 && !fe->xclose) {
            fe->xclose = true;
            fe->xclose_ctl = *c;
            fe->xclose_ctl.ptr = NULL;
            fe->xclose_ctl.len = 0;
        }
        return 0;
    }
    if (c->kind == CLARUS_C_NOP)
        return 0;
    apply_reading(fe, c);
    if ((rc = add_ctl(fe, c, &idx)) != 0)
        return rc;
    switch (c->kind) {
    case CLARUS_C_PAUSE:
    case CLARUS_C_HEAD: {
        fr_break *b = FR_APPEND(fe, brk, nbrk, cap_brk, fr_break);
        char t[16];

        if (b == NULL)
            return arena_fail(fe);
        fill_break(b, c->kind == CLARUS_C_PAUSE ? CLARUS_BK_ANNOT : CLARUS_BK_HEAD_SIZE);
        b->ctl = (int32_t)idx;
        b->chars = chars;
        if (c->kind == CLARUS_C_PAUSE) {
            b->ms = c->value;
            put_text(b->text, sizeof b->text, t, (size_t)snprintf(t, sizeof t, "`p%d", c->value));
        }
        return add_event(fe, FR_EV_BREAK, fe->nbrk - 1);
    }
    case CLARUS_C_PRON: {
        clarus_pron p;
        int ok;

        ok = clarus_pron_parse(fe->L, c->ptr, c->len, &p, fe->a);
        if (ok < 0)
            return ok;
        if (ok > 0) {
            rc = clarus_front_emit_pron(fe, &p);
            if (rc < 0)
                return rc;
            fe->word[rc].chars = chars;
        }
        return 0;
    }
    case CLARUS_C_SAYAS:
        if (fe->hooks != NULL && fe->hooks->say_as != NULL) {
            rc = fe->hooks->say_as(fe, (int)c->value, c->ptr, c->len);
            if (!passed_over(rc))
                return rc < 0 ? rc : 0;
        }
        return c->len != 0 ? clarus_front_emit_text(fe, c->ptr, c->len, 0) : 0;
    case CLARUS_C_ACCENT_SHAPE:
        fe->pending_shape = (uint8_t)c->value;
        return 0;
    default:
        return 0;
    }
}

int clarus_front_emit_emphasis(clarus_front *fe, int level)
{
    clarus_ctl c;
    uint32_t idx = 0;
    int rc;

    if (fe == NULL || level < -1 || level > 4)
        return CLARUS_E_ARG;
    if ((rc = step(fe)) != 0)
        return rc;
    memset(&c, 0, sizeof c);
    c.kind = CLARUS_C_EMPHASIS;
    c.form = CLARUS_F_ABS;
    c.value = level;
    c.route = 0;
    return add_ctl(fe, &c, &idx);
}

/* ---- what a hook may ask of the unit ------------------------------------------------------- */

int clarus_front_word_text(const clarus_front *fe, uint32_t word, const uint8_t **letters, size_t *n, bool *cap)
{
    const fr_word *w;

    if (fe == NULL || letters == NULL || n == NULL || word >= fe->nword)
        return CLARUS_E_ARG;
    w = &fe->word[word];
    *letters = w->letters != NULL ? w->letters : (const uint8_t *)"";
    *n = w->n;
    if (cap != NULL)
        *cap = w->cap != 0;
    return 0;
}

int clarus_front_prev_word(clarus_front *fe, const uint8_t **letters, size_t *n)
{
    const fr_word *w;

    if (fe == NULL || letters == NULL || n == NULL)
        return CLARUS_E_ARG;
    *letters = NULL;
    *n = 0;
    if (fe->tok_word0 == 0 || fe->tok_word0 > fe->nword)
        return 0;
    w = &fe->word[fe->tok_word0 - 1];
    if (w->has_pron)
        return 0;
    *letters = w->letters;
    *n = w->n;
    return 0;
}

int clarus_front_next_token(clarus_front *fe, const uint8_t **text, size_t *n)
{
    clarus_tok t;
    int rc;

    if (fe == NULL || text == NULL || n == NULL)
        return CLARUS_E_ARG;
    *text = NULL;
    *n = 0;
    if ((rc = clarus_front_peek(fe, 1, &t)) <= 0)
        return rc;
    *text = t.s;
    *n = t.len;
    return 0;
}

/* ---- phones --------------------------------------------------------------------------------- */

int clarus_front_set_pron(clarus_front *fe, clarus_stretch *u, uint32_t word, const clarus_pron *p)
{
    uint32_t syl0;

    if (fe == NULL || u == NULL || p == NULL || word >= u->nword)
        return CLARUS_E_ARG;
    syl0 = u->nsyl;
    for (uint16_t s = 0; s < p->nsyl; s++) {
        const clarus_pron_syl *ps = &p->syl[s];
        int si = clarus_stretch_add_syl(u);

        if (si < 0)
            return si;
        u->syl[si].word = (uint16_t)word;
        u->syl[si].phone0 = (uint16_t)u->nphone;
        u->syl[si].nphone = ps->nphone;
        u->syl[si].stress = ps->stress == CLARUS_PRON_UNMARKED ? 0 : ps->stress;
        u->syl[si].tone = ps->tone;
        if (fe->L->inv.facts != NULL && (fe->L->inv.facts->flags & CLARUS_LF_PITCH_ACCENT) && u->syl[si].stress == 1) {
            u->syl[si].tone = 1;
            u->syl[si].stress = 0;
        }
        for (uint16_t k = 0; k < ps->nphone; k++) {
            int pi = clarus_stretch_add_phone(u);

            if (pi < 0)
                return pi;
            u->phone[pi].ph = p->phone[ps->phone0 + k];
            u->phone[pi].syl = (uint16_t)si;
            if (p->latent && s + 1 == p->nsyl && k + 1 == ps->nphone)
                u->phone[pi].flags |= CLARUS_PH_LATENT;
        }
    }
    u->word[word].syl0 = (uint16_t)syl0;
    u->word[word].nsyl = p->nsyl;
    return 0;
}

const clarus_lang_ops clarus_front_lang_ops = { front_open, front_close, front_forget, fr_next_unit, NULL };
