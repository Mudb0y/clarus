/* lang/en/src/abbrev.c -- English abbreviations and shared token helpers.
   Contract: en.h.

   en_try_abbrev handles accented letters, courtesy titles (table "abbr", class courtesy, active
   in every setting), dictionary-gated abbreviations (classes pos, num, and month when the
   abbreviation dictionary is enabled), addresses, single letters/capitals, and symbols (tables
   derived from GPO Style Manual and USPS Publication 28). Trailing punctuation marks are left for
   reader.c; unmatched tokens pass through to word pronunciation. */
#include <stdio.h>

#include "abbrev_int.h"

/* ---- tables and characters ------------------------------------------------------------------ */

ab_tab ab_table(const clarus_langdata *d, const char *name)
{
    ab_tab r = { NULL, 0 };
    char sec[32];
    const clarus_pk_dirent *de;

    if (d == NULL || strlen(name) > 20)
        return r;
    snprintf(sec, sizeof sec, "table/%s", name);
    de = clarus_pack_find(&d->pack, sec);
    if (de == NULL || de->size < sizeof(clarus_pk_table))
        return r;
    r.t = clarus_pack_data(&d->pack, de);
    r.size = de->size;
    return r;
}

int ab_find(const ab_tab *t, const void *key, size_t n)
{
    return t->t == NULL ? -1 : clarus_pk_table_find(t->t, t->size, key, n);
}

const uint8_t *ab_cell(const ab_tab *t, int row, uint32_t col, size_t *len)
{
    return t->t == NULL || row < 0 ? NULL : clarus_pk_table_cell(t->t, t->size, (uint32_t)row, col, len);
}

bool ab_is_digit(uint8_t c) { return c >= '0' && c <= '9'; }

bool ab_is_letter(const clarus_langdata *d, uint8_t c)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[c].klass == CLARUS_CH_LETTER;
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool ab_is_upper(const clarus_langdata *d, uint8_t c)
{
    if (d != NULL && d->charset != NULL)
        return (d->charset[c].flags & CLARUS_CHF_UPPER) != 0;
    return c >= 'A' && c <= 'Z';
}

uint8_t ab_lower(const clarus_langdata *d, uint8_t c)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[c].lower;
    return (c >= 'A' && c <= 'Z') ? (uint8_t)(c + 32) : c;
}

uint8_t ab_base(const clarus_langdata *d, uint8_t c)
{
    if (d != NULL && d->charset != NULL && d->charset[c].klass == CLARUS_CH_LETTER && d->charset[c].base != 0)
        return d->charset[c].base;
    return c;
}

/* y is a vowel letter except at the start of a word before another vowel (yes, you) */
bool ab_vowel_letter(const uint8_t *s, size_t n, size_t i)
{
    switch (s[i]) {
    case 'a': case 'e': case 'i': case 'o': case 'u':
        return true;
    case 'y':
        return !(i == 0 && n > 1 && strchr("aeiou", s[1]) != NULL);
    default:
        return false;
    }
}

/* ---- emitting ------------------------------------------------------------------------------- */

int ab_say_letter(clarus_front *fe, uint8_t c)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint8_t l = ab_base(d, ab_lower(d, c));

    /* The lexicon holds the article under a, and the letter's name is how ay is read: the letter is that word,
       so that it is not taken for the article. */
    if (l == 'a')
        return clarus_front_emit_word(fe, (const uint8_t *)"ay", 2, CLARUS_EW_LETTER);
    return clarus_front_emit_word(fe, &l, 1, CLARUS_EW_LETTER);
}

int ab_say_bytes(clarus_front *fe, const uint8_t *text, size_t n, unsigned skip)
{
    return clarus_front_emit_text(fe, text, n, skip);
}

int ab_say_text(clarus_front *fe, const char *text, unsigned skip)
{
    return clarus_front_emit_text(fe, (const uint8_t *)text, strlen(text), skip);
}

int ab_say_spelled(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    int rc = 0;

    for (size_t i = 0; i < n && rc >= 0; i++) {
        if (ab_is_letter(d, s[i]))
            rc = ab_say_letter(fe, s[i]);
        else if (ab_is_digit(s[i]))
            rc = clarus_front_emit_text(fe, &s[i], 1, 0);
    }
    return rc;
}

int ab_say_part(clarus_front *fe, const uint8_t *s, size_t n)
{
    int rc = clarus_front_emit_text(fe, s, n, 0);

    return rc < 0 ? rc : 1;
}

/* ---- abbreviations that depend on what stands next to them ------------------------------------- */

/* True when a capitalized token following a non-initial positional abbreviation ("St.", "Dr.")
   is a sentence opener or courtesy title ("The", "Mr.") rather than a person/saint/doctor name. */
static bool is_non_name_next(const uint8_t *s, size_t n)
{
    static const char *const W[] = {
        "the", "a", "an", "this", "that", "these", "those", "there", "here",
        "it", "he", "she", "they", "we", "you", "and", "or", "but", "nor",
        "if", "when", "while", "after", "before", "since", "because", "although",
        "in", "on", "at", "by", "for", "from", "with", "to", "of", "as", "into",
        "is", "are", "was", "were", "has", "have", "had", "do", "does", "did",
        "all", "some", "many", "most", "each", "every", "both",
        "then", "now", "however", "meanwhile", "also",
        "mr", "mrs", "ms", "messrs", "mlle", "mme", "dr", "prof", "rev", "hon",
        "pres", "gov", "sen", "rep", "gen", "col", "maj", "capt", "lt", "sgt"
    };
    size_t bn = n;

    while (bn > 0 && (s[bn - 1] == '.' || s[bn - 1] == ',' || s[bn - 1] == ':' ||
                      s[bn - 1] == ';' || s[bn - 1] == '!' || s[bn - 1] == '?'))
        bn--;
    if (bn == 0)
        return true;
    for (size_t i = 0; i < sizeof W / sizeof W[0]; i++) {
        size_t l = strlen(W[i]);

        if (bn == l) {
            bool eq = true;

            for (size_t j = 0; j < l && eq; j++) {
                uint8_t ch = s[j];

                if (ch >= 'A' && ch <= 'Z') ch += 32;
                if (ch != (uint8_t)W[i][j]) eq = false;
            }
            if (eq)
                return true;
        }
    }
    return false;
}

/* Context-sensitive positional abbreviations: before a name pick the title (saint, doctor);
   after a street name (including before a sentence-starting opener or courtesy title) pick the
   thoroughfare (street, drive). Default to title. */
int ab_pick_pos(const ab_context *c)
{
    if (c == NULL || !c->known)
        return 1;
    if (c->next != NULL && c->nnext != 0 && (c->next[0] >= 'A' && c->next[0] <= 'Z')) {
        if (c->prev != NULL && c->nprev != 0 && is_non_name_next(c->next, c->nnext))
            return 0;
        return 1;
    }
    if (c->prev != NULL && c->nprev != 0)
        return 0;
    return 1;
}

bool ab_number_follows(const ab_context *c)
{
    return c != NULL && c->known && c->next != NULL && c->nnext != 0 && ab_is_digit(c->next[0]);
}

/* Gather surrounding token context: preceding lowercase word and following raw token.
   A clause-breaking mark attached to `tok` (e.g. "Main St., Boston") detaches the following token
   so positional abbreviations do not treat the next clause's opener as a personal name. */
static void context_of(clarus_front *fe, const clarus_tok *tok, ab_context *c)
{
    memset(c, 0, sizeof *c);
    if (clarus_front_prev_word(fe, &c->prev, &c->nprev) < 0 || clarus_front_next_token(fe, &c->next, &c->nnext) < 0) {
        memset(c, 0, sizeof *c);
        return;
    }
    if (tok != NULL && tok->len > tok->body) {
        for (size_t i = tok->body; i < tok->len; i++) {
            uint8_t ch = tok->s[i];

            if (ch == ',' || ch == ';' || ch == ':' || ch == '!' || ch == '?' || ch == ')') {
                c->next = NULL;
                c->nnext = 0;
                break;
            }
        }
    }
    c->known = true;
}

/* The table "abbr": columns key, class, reading, other reading. */
static int abbr_row(const clarus_langdata *d, const uint8_t *s, size_t n, const char **cls, const uint8_t **a,
                    size_t *an, const uint8_t **b, size_t *bn)
{
    ab_tab t = ab_table(d, "abbr");
    int row = ab_find(&t, s, n);
    size_t cn = 0;
    const uint8_t *c;

    if (row < 0)
        return -1;
    c = ab_cell(&t, row, 1, &cn);
    if (c == NULL)
        return -1;
    *cls = cn == 8 && memcmp(c, "courtesy", 8) == 0 ? "courtesy" : cn == 3 && memcmp(c, "pos", 3) == 0 ? "pos"
         : cn == 3 && memcmp(c, "num", 3) == 0 ? "num" : cn == 5 && memcmp(c, "month", 5) == 0 ? "month"
         : cn == 5 && memcmp(c, "title", 5) == 0 ? "title" : cn == 9 && memcmp(c, "title-dot", 9) == 0 ? "title-dot"
         : cn == 5 && memcmp(c, "plain", 5) == 0 ? "plain" : cn == 9 && memcmp(c, "plain-dot", 9) == 0 ? "plain-dot"
         : "";
    *a = ab_cell(&t, row, 2, an);
    *b = ab_cell(&t, row, 3, bn);
    return *a != NULL ? row : -1;
}

/* A reading cell of the table that says "none of its own". */
static bool no_reading(const uint8_t *a, size_t an) { return a == NULL || (an == 1 && a[0] == '-'); }

static bool has_stop(const clarus_tok *tok)
{
    return tok != NULL && tok->len > tok->body && tok->s[tok->body] == '.';
}

static int abbr_try(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const clarus_text_state *ts = clarus_front_state(fe);
    const uint8_t *a, *b;
    size_t an = 0, bn = 0;
    const char *cls;
    ab_context ctx;
    unsigned skip = AB_SKIP(CLARUS_DICT_ABBV) | AB_SKIP(CLARUS_DICT_MAIN);
    int rc;

    if (abbr_row(d, tok->s, tok->body, &cls, &a, &an, &b, &bn) < 0)
        return 0;
    if (strcmp(cls, "courtesy") == 0) {
        /* the title as a word, in small letters: the open lexicon reads it (mr: mister) */
        uint8_t low[16];

        if (tok->body > sizeof low)
            return 0;
        for (size_t i = 0; i < tok->body; i++)
            low[i] = ab_lower(d, tok->s[i]);
        return (rc = clarus_front_emit_word(fe, low, tok->body, 0)) < 0 ? rc : 1;
    }
    if (ts == NULL || ts->abbreviations == 0)
        return 0;                                           /* the rest are on with the abbreviation dictionary */
    context_of(fe, tok, &ctx);
    if (strcmp(cls, "pos") == 0) {
        bool title = ab_pick_pos(&ctx) != 0;

        if (title ? no_reading(a, an) : no_reading(b, bn))
            return 0;
        rc = title ? ab_say_bytes(fe, a, an, skip) : ab_say_bytes(fe, b, bn, skip);
        return rc < 0 ? rc : 1;
    }
    if (strcmp(cls, "num") == 0 || strcmp(cls, "month") == 0) {
        if (ab_number_follows(&ctx))
            return (rc = ab_say_bytes(fe, a, an, skip)) < 0 ? rc : 1;
        if (strcmp(cls, "num") == 0 && ts->builtin_dict != 0 && !no_reading(b, bn))
            return (rc = ab_say_bytes(fe, b, bn, skip)) < 0 ? rc : 1;
        return 0;
    }
    if (ts->builtin_dict != 0 && !no_reading(a, an)) {
        if (strcmp(cls, "plain") == 0 || strcmp(cls, "title") == 0)
            return (rc = ab_say_bytes(fe, a, an, skip)) < 0 ? rc : 1;
        if ((strcmp(cls, "plain-dot") == 0 || strcmp(cls, "title-dot") == 0) && has_stop(tok))
            return (rc = ab_say_bytes(fe, a, an, skip)) < 0 ? rc : 1;
    }
    return 0;
}

/* ---- possessive inflection for phoneme-annotated entries ------------------------------------------- */

size_t ab_possessive_text(const uint8_t *tr, size_t n, uint8_t *out, size_t cap)
{
    size_t close, last;
    uint8_t c;
    size_t m;

    if (n < 4 || tr[n - 1] != ']')
        return 0;
    close = n - 1;
    for (last = close; last > 0 && tr[last - 1] != '['; last--)
        ;
    if (last < 2 || tr[last - 2] != '`' || close - last < 2)
        return 0;                                           /* not a phoneme annotation: `[ ... ] */
    last = close;
    c = tr[last - 1];
    if (c == '`' || c == '[')
        return 0;
    if (strchr("szSZCJ", c) != NULL) {
        /* the final consonant moves into a new unstressed syllable: .1zAs becomes .1zA.0sXz */
        m = last - 1;
        if (m + 5 + 1 > cap) return 0;
        memcpy(out, tr, m);
        memcpy(out + m, ".0", 2);
        out[m + 2] = c;
        memcpy(out + m + 3, "Xz]", 3);
        return m + 6;
    }
    m = last;
    if (m + 2 > cap) return 0;
    memcpy(out, tr, m);
    out[m] = strchr("ptkfT", c) != NULL ? 's' : 'z';
    out[m + 1] = ']';
    return m + 2;
}

static int possessive_try(clarus_front *fe, const clarus_tok *tok)
{
    uint8_t key[128], out[640];
    clarus_buf tr = CLARUS_BUF_INIT;
    size_t n = tok->body, m;
    int rc;

    if (n < 3 || n > sizeof key || tok->s[n - 1] != 's' || tok->s[n - 2] != '\'')
        return 0;
    memcpy(key, tok->s, n - 2);
    if ((rc = clarus_front_lookup_main(fe, key, n - 2, &tr)) <= 0) {
        clarus_buf_free(&tr);
        return rc < 0 ? rc : 0;
    }
    m = ab_possessive_text(tr.p, tr.len, out, sizeof out);
    clarus_buf_free(&tr);
    if (m == 0)
        return 0;
    rc = clarus_front_emit_text(fe, out, m, AB_SKIP(CLARUS_DICT_MAIN) | AB_SKIP(CLARUS_DICT_ROOT));
    return rc < 0 ? rc : 1;
}

/* ---- sentence-stop classification for expanded abbreviations --------------------------------------- */

int en_abbr_stop_class(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const clarus_text_state *ts = clarus_front_state(fe);
    const uint8_t *a, *b;
    size_t an, bn;
    const char *cls;

    if (tok->body == 1 && ab_is_letter(d, tok->s[0]))
        return AB_STOP_NONE;                                /* an initial */
    /* a courtesy title is the reader's own (its stop is silent whatever follows) */
    if (abbr_row(d, tok->s, tok->body, &cls, &a, &an, &b, &bn) >= 0 && strcmp(cls, "courtesy") != 0 &&
        ts != NULL && ts->abbreviations != 0) {
        if (strcmp(cls, "pos") == 0) {
            ab_context ctx;
            clarus_tok pt;

            context_of(fe, tok, &ctx);
            if (ctx.known && ctx.prev == NULL && clarus_front_peek(fe, -1, &pt) == 1 && pt.body > 0) {
                ctx.prev = pt.s;
                ctx.nprev = pt.body;
            }
            return ab_pick_pos(&ctx) != 0 ? AB_STOP_NAME : AB_STOP_PLAIN;
        }
        if (strcmp(cls, "title") == 0 || (strcmp(cls, "title-dot") == 0 && has_stop(tok)))
            return AB_STOP_NAME;
        if ((strcmp(cls, "title-dot") == 0 || strcmp(cls, "plain-dot") == 0) && !has_stop(tok))
            return AB_STOP_NONE;
        return AB_STOP_PLAIN;
    }
    return AB_STOP_NONE;
}

/* ---- the entry points ------------------------------------------------------------------------ */

int en_abbr_ready(const clarus_langdata *d)
{
    static const char *const need[] = { "sym", "abbr", "radio", NULL };

    for (int i = 0; need[i] != NULL; i++) {
        ab_tab t = ab_table(d, need[i]);

        if (t.t == NULL || t.t->nrow == 0)
            return CLARUS_E_DATA;
    }
    return 0;
}

int en_try_abbrev(clarus_front *fe, const clarus_tok *tok)
{
    int rc;

    if (tok == NULL || tok->body == 0)
        return 0;
    if ((rc = accent_try(fe, tok)) != 0)
        return rc;
    if ((rc = abbr_try(fe, tok)) != 0)
        return rc;
    if ((rc = addr_try(fe, tok)) != 0)
        return rc;
    if ((rc = caps_try(fe, tok)) != 0)
        return rc;
    return sym_try(fe, tok);
}

int en_main_fallback(clarus_front *fe, const clarus_tok *tok)
{
    int rc;

    if (tok == NULL || tok->body == 0)
        return 0;
    if ((rc = possessive_try(fe, tok)) != 0)
        return rc;
    return caps_fallback(fe, tok);
}
