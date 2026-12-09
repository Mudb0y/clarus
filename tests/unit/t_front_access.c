/*
 * tests/unit/t_front_access.c -- what a language's hooks may ask of the front end beyond emitting
 * (text/front.h): the letters and capital of a word at the phrase hook (clarus_front_word_text),
 * look-ahead and consume for a reading of several tokens (clarus_front_peek, clarus_front_consume),
 * the word before and the token after (clarus_front_prev_word, clarus_front_next_token), the main
 * lookup that does not speak (clarus_front_lookup_main), a break's text apart from its mark and a
 * mark of more than four bytes (clarus_front_emit_break_text), a sentence_end hook's marks counted
 * in N, a mark softened where the hook said it ends nothing, and the stop an abbreviation entry
 * consumed. Each is held with the hooks of the test over the build's US English alphabet and
 * no text analysis of its own; the carried dictionary is the fixture pack's.
 */
#include <stdarg.h>

#include "t_front_fix.h"

static fx x;

static char trace[1024];

static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *fmt, ...)
{
    size_t n = strlen(trace);
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(trace + n, sizeof trace - n, fmt, ap);
    va_end(ap);
}

static const char *str(const uint8_t *s, size_t n)
{
    static char b[8][160];
    static int k;
    char *o = b[k++ & 7];

    if (s == NULL)
        return "NULL";
    if (n > 150)
        n = 150;
    memcpy(o, s, n);
    o[n] = 0;
    return o;
}

/* The unit lines of `text` as clarus_front_words writes them. */
static const char *lines(const char *text, bool annot)
{
    static clarus_buf out;

    clarus_buf_free(&out);
    clarus_input_clear(x.in);
    x.flags = annot ? CLARUS_TX_ANNOT : 0;
    CHECK_EQ(fx_feed(&x, text), 0);
    CHECK_EQ(fx_all(&x, &out), 0);
    if (out.p == NULL)
        clarus_buf_putc(&out, 0);
    return (const char *)out.p;
}

static void same(const char *what, const char *got, const char *want)
{
    if (strcmp(got, want) != 0)
        fprintf(stderr, "%s:\n--- got\n%s--- expected\n%s---\n", what, got, want);
    CHECK_STR(got, want);
}

/* The text made into stretches, hooks and all (the language's own `open`, as the engine does). */
static void analyse(const char *text)
{
    clarus_unit_in ui;
    clarus_unit_out uo;
    int guard = 0;

    clarus_input_clear(x.in);
    x.flags = 0;
    CHECK_EQ(fx_feed(&x, text), 0);
    CHECK(x.st_ready != NULL);
    while (x.st_ready != NULL && !clarus_input_empty(x.in) && guard++ < 100) {
        int rc;

        fx_unit_in(&x, true, &ui);
        memset(&uo, 0, sizeof uo);
        clarus_arena_reset(x.arena);
        rc = x.lang.ops->next_unit(x.st_ready, &ui, x.arena, &uo);
        CHECK(rc == 1);
        if (rc != 1)
            break;
        clarus_input_consume(x.in, uo.items, uo.bytes);
    }
}

/* ---- clarus_front_word_text -------------------------------------------------------------------- */

static int h_phrase(clarus_front *fe, clarus_stretch *u)
{
    const uint8_t *l;
    size_t n;
    bool cap;

    for (uint32_t w = 0; w < u->nword; w++) {
        n = 99;
        cap = true;
        CHECK_EQ(clarus_front_word_text(fe, w, &l, &n, &cap), 0);
        note("%s%s:%d ", str(l, n), "", cap ? 1 : 0);
    }
    CHECK_EQ(clarus_front_word_text(fe, u->nword, &l, &n, &cap), CLARUS_E_ARG);
    CHECK_EQ(clarus_front_word_text(fe, 0, &l, &n, NULL), u->nword != 0 ? 0 : CLARUS_E_ARG);
    CHECK_EQ(clarus_front_word_text(NULL, 0, &l, &n, &cap), CLARUS_E_ARG);
    note("| ");
    return 0;
}

/* "Anna-Marie" is cut at its hyphen, a "5" said in words, "Dr." spelt out: as a language's expand does */
static int h_cut(clarus_front *fe, const clarus_tok *tok)
{
    uint32_t i = 0;

    if (tok->body == 1 && tok->s[0] == '5')
        return clarus_front_emit_word(fe, (const uint8_t *)"five", 4, 0) < 0 ? CLARUS_E_NOMEM : 0;
    if (tok->body == 2 && tok->s[0] == 'D' && tok->s[1] == 'r')         /* spelt out */
        return clarus_front_emit_word(fe, (const uint8_t *)"doctor", 6, 0) < 0 ? CLARUS_E_NOMEM : 0;
    while (i < tok->body) {
        uint8_t low[64];
        uint32_t j = i, k = 0;

        while (j < tok->body && tok->s[j] != '-')
            j++;
        for (uint32_t q = i; q < j && k < sizeof low; q++, k++)
            low[k] = (uint8_t)(tok->s[q] >= 'A' && tok->s[q] <= 'Z' ? tok->s[q] + 32 : tok->s[q]);
        if (k != 0 && clarus_front_emit_word(fe, low, k, 0) < 0)
            return CLARUS_E_NOMEM;
        i = j + 1;
    }
    return 0;
}

static const clarus_front_ops hooks_text = { NULL, h_cut, NULL, h_phrase, NULL, NULL, NULL, NULL, NULL };

static void word_text(void)
{
    trace[0] = 0;
    analyse("Hello world Anna-Marie x-Ray 5 Dr");
    same("words and capitals", trace, "hello:1 world:0 anna:1 marie:1 x:0 ray:1 five:0 doctor:1 | ");
}

/* ---- peek and consume ----------------------------------------------------------------------- */

static void peeks(clarus_front *fe, const char *who)
{
    clarus_tok t;
    int rc;

    note("%s[", who);
    for (int i = -1; i <= 3; i++) {
        if (i == 0)
            continue;
        rc = clarus_front_peek(fe, i, &t);
        note("%d:%s ", i, rc == 1 ? str(t.s, t.len) : rc == 0 ? "-" : "ERR");
    }
    note("] ");
}

static int h_look(clarus_front *fe, const clarus_tok *tok)
{
    uint8_t low[64];
    uint32_t k = 0;
    const uint8_t *pl, *nt;
    size_t pn, nn;

    peeks(fe, str(tok->s, tok->len));
    CHECK_EQ(clarus_front_prev_word(fe, &pl, &pn), 0);
    CHECK_EQ(clarus_front_next_token(fe, &nt, &nn), 0);
    note("(%s,%s", str(pl, pn), str(nt, nn));
    for (uint32_t i = 0; i < tok->body && k < sizeof low; i++, k++)
        low[k] = (uint8_t)(tok->s[i] >= 'A' && tok->s[i] <= 'Z' ? tok->s[i] + 32 : tok->s[i]);
    if (clarus_front_emit_word(fe, low, k, 0) < 0)
        return CLARUS_E_NOMEM;
    /* the word before the token is the same after the token's own word has been emitted */
    CHECK_EQ(clarus_front_prev_word(fe, &pl, &pn), 0);
    note("|%s) ", str(pl, pn));
    return 0;
}

static const clarus_front_ops hooks_look = { NULL, h_look, NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static void look_ahead(void)
{
    clarus_tok t;

    CHECK_EQ(clarus_front_peek(NULL, 1, &t), CLARUS_E_ARG);
    trace[0] = 0;
    lines("One two three four five", false);
    same("window", trace,
         "One[-1:- 1:two 2:three 3:four ] (NULL,two|NULL) "
         "two[-1:One 1:three 2:four 3:five ] (one,three|one) "
         "three[-1:two 1:four 2:five 3:- ] (two,four|two) "
         "four[-1:three 1:five 2:- 3:- ] (three,five|three) "
         "five[-1:four 1:- 2:- 3:- ] (four,NULL|four) ");
    /* a control item ends the look-ahead, and what stands before a control item is not a token */
    trace[0] = 0;
    lines("a `p300 b c", true);
    same("control item", trace,
         "a[-1:- 1:- 2:- 3:- ] (NULL,NULL|NULL) "
         "b[-1:- 1:c 2:- 3:- ] (a,c|a) "
         "c[-1:b 1:- 2:- 3:- ] (b,NULL|b) ");
    /* the unit begins afresh after a sentence end: no token before its first */
    trace[0] = 0;
    lines("a b. c d", false);
    same("units", trace,
         "a[-1:- 1:b. 2:c 3:d ] (NULL,b.|NULL) "
         "b.[-1:a 1:c 2:d 3:- ] (a,c|a) "
         "c[-1:- 1:d 2:- 3:- ] (NULL,d|NULL) "
         "d[-1:c 1:- 2:- 3:- ] (c,NULL|c) ");
}

/* A reading of several tokens: "join" takes the two tokens after it, "tail" one and the mark of
   its last token, written before or after the consume. */
static int emit_marks_of(clarus_front *fe, const clarus_tok *last, bool before, unsigned n)
{
    int rc = 0;

    (void)before;
    (void)n;
    if (last->len > last->body) {
        char m[8];
        uint32_t k = last->len - last->body;

        memcpy(m, last->s + last->body, k);
        m[k] = 0;
        rc = clarus_front_emit_break(fe, m[0] == '.' ? CLARUS_BK_SENTENCE : CLARUS_BK_COMMA, CLARUS_MS_MODEL, m);
    }
    return rc;
}

static int h_join(clarus_front *fe, const clarus_tok *tok)
{
    clarus_tok a, b;
    int rc;

    if (tok->body == 4 && memcmp(tok->s, "join", 4) == 0) {
        /* the break is made before the tokens are consumed: its count is moved with them */
        CHECK_EQ(clarus_front_peek(fe, 1, &a), 1);
        CHECK_EQ(clarus_front_peek(fe, 2, &b), 1);
        if (clarus_front_emit_word(fe, (const uint8_t *)"joined", 6, 0) < 0)
            return CLARUS_E_NOMEM;
        if ((rc = emit_marks_of(fe, &b, true, 2)) != 0)
            return rc;
        return clarus_front_consume(fe, 2);
    }
    if (tok->body == 4 && memcmp(tok->s, "back", 4) == 0) {
        CHECK_EQ(clarus_front_peek(fe, 1, &a), 1);
        if (clarus_front_emit_word(fe, (const uint8_t *)"backed", 6, 0) < 0)
            return CLARUS_E_NOMEM;
        if ((rc = clarus_front_consume(fe, 1)) != 0)
            return rc;
        return emit_marks_of(fe, &a, false, 1);
    }
    if (tok->body == 3 && memcmp(tok->s, "bad", 3) == 0) {
        int r5 = clarus_front_consume(fe, 5);

        note("consume(5)=%d consume(0)=%d ", r5, clarus_front_consume(fe, 0));
    }
    return clarus_front_emit_word(fe, tok->s, tok->body, 0) < 0 ? CLARUS_E_NOMEM : 0;
}

static const clarus_front_ops hooks_join = { NULL, h_join, NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static void consuming(void)
{
    char want[64];

    /* "a join x y. b": a, then "joined" for join x y. (marks and all), a sentence end after y. */
    same("consume, mark first", lines("a join x y. b", false),
         "word\ta\t1\n"
         "word\tjoined\t11\n"
         "break\tsentence\t-\t.\t11\n"
         "close\tsentence\t5\t13\n"          /* N: a 2, joined 7, the mark 1; U: b 2 and the end 1 (the
                                               three tokens joined are no longer in U: it would be 20) */
         "used\t0\t11\n"
         "word\tb\t3\n"
         "break\tcommit\t-\t-\t3\n"
         "close\tcommit\t1\t3\n"
         "used\t2\t0\n");
    /* the mark made after the consume stands at the same count */
    same("consume, mark last", lines("a back x. b", false),
         "word\ta\t1\n"
         "word\tbacked\t9\n"
         "break\tsentence\t-\t.\t9\n"
         "close\tsentence\t4\t13\n"
         "used\t0\t9\n"
         "word\tb\t3\n"
         "break\tcommit\t-\t-\t3\n"
         "close\tcommit\t1\t3\n"
         "used\t2\t0\n");
    /* more than follow: refused, nothing taken */
    trace[0] = 0;
    same("too many", lines("bad x y", false),
         "word\tbad\t3\nword\tx\t5\nword\ty\t8\nbreak\tcommit\t-\t-\t8\nclose\tcommit\t3\t9\nused\t2\t0\n");
    snprintf(want, sizeof want, "consume(5)=%d consume(0)=0 ", CLARUS_E_ARG);
    same("refusal", trace, want);
}

/* ---- the main lookup that does not speak, and a break's text -------------------------------- */

static int h_lookup(clarus_front *fe, const clarus_tok *tok)
{
    static const char *const keys[] = { "glarm", "vorpel", "Vorpel", "VORPEL", "plain", "" };

    for (size_t i = 0; i < CLARUS_COUNT(keys); i++) {
        clarus_buf tr = CLARUS_BUF_INIT;
        int rc = clarus_front_lookup_main(fe, (const uint8_t *)keys[i], strlen(keys[i]), &tr);

        note("%s=%d(%.*s) ", keys[i], rc, (int)tr.len, tr.p != NULL ? (const char *)tr.p : "");
        clarus_buf_free(&tr);
    }
    return clarus_front_emit_word(fe, tok->s, tok->body, 0) < 0 ? CLARUS_E_NOMEM : 0;
}

static const clarus_front_ops hooks_lookup = { NULL, h_lookup, NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static int h_breaks(clarus_front *fe, const clarus_tok *tok)
{
    if (clarus_front_emit_word(fe, tok->s, tok->body, 0) < 0)
        return CLARUS_E_NOMEM;
    if (tok->body == 2 && memcmp(tok->s, "no", 2) == 0) {
        /* `no.....` : five stops printed, the plan's text the last of them ; `no?!"`: text of its own */
        return clarus_front_emit_break_text(fe, CLARUS_BK_SENTENCE, CLARUS_MS_MODEL, "....?", "?");
    }
    if (tok->body == 3 && memcmp(tok->s, "yes", 3) == 0)
        return clarus_front_emit_break_text(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, NULL, "(");
    if (tok->body == 3 && memcmp(tok->s, "old", 3) == 0)
        return clarus_front_emit_break(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, ",");
    return 0;
}

static const clarus_front_ops hooks_breaks = { NULL, h_breaks, NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static const char *brk_text(const clarus_stretch *s, unsigned i) { return (const char *)s->brk[i].text; }

static void breaks(void)
{
    clarus_unit_in ui;
    clarus_unit_out uo;

    fx_close(&x);
    CHECK_EQ(fx_open(&x, &hooks_breaks), 0);
    clarus_input_clear(x.in);
    CHECK_EQ(fx_feed(&x, "no yes old"), 0);
    fx_unit_in(&x, true, &ui);
    memset(&uo, 0, sizeof uo);
    CHECK_EQ(x.lang.ops->next_unit(x.st_ready, &ui, x.arena, &uo), 1);
    CHECK(uo.stretch != NULL && uo.stretch->nbrk >= 3);
    if (uo.stretch != NULL && uo.stretch->nbrk >= 3) {
        const clarus_stretch *s = uo.stretch;

        CHECK_STR(brk_text(s, 0), "?");
        CHECK_STR(brk_text(s, 1), "(");
        CHECK_STR(brk_text(s, 2), ",");
        /* the report's mark: what clarus_word.after holds of it (fifteen bytes: all five here) */
        CHECK_STR((const char *)s->word[0].after, "....?");
        CHECK_EQ((int)s->word[1].after[0], 0);
        CHECK_STR((const char *)s->word[2].after, ",");
    }
    /* the whole mark is kept by the front end: five stops are counted as five in N */
    same("long mark", lines("no", false),
         "word\tno\t3\nbreak\tsentence\t-\t....?\t3\nclose\tcommit\t1\t9\nused\t2\t0\n");
}

/* ---- sentence_end's marks, a softened mark, the stop of an abbreviation entry --------------- */

static int h_end_marks(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    (void)next;
    if (tok->body == 1 && tok->s[0] == 'a')
        return clarus_front_emit_break(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, ",") == 0 ? CLARUS_SE_NO : CLARUS_E_NOMEM;
    return CLARUS_SE_NO;
}

static int h_end_no(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    (void)fe; (void)next;
    note("%s:%u ", str(tok->s, tok->len), tok->len - tok->body);
    return CLARUS_SE_NO;
}

static const clarus_front_ops hooks_end_marks = { h_end_marks, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
static const clarus_front_ops hooks_end_no = { h_end_no, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static void ends(void)
{
    /* a mark made by sentence_end counts in N as one made by expand: "a" 2, the comma 1, "b" 2, the end 1 */
    fx_close(&x);
    CHECK_EQ(fx_open(&x, &hooks_end_marks), 0);
    same("mark of sentence_end", lines("a b", false),
         "word\ta\t1\nbreak\tcomma\t-\t,\t1\nword\tb\t4\nbreak\tcommit\t-\t-\t4\nclose\tcommit\t2\t6\nused\t2\t0\n");
    /* a dictionary hit keeps its mark with the default kind, and the hook that says it ends nothing
       makes it a comma's, but only for ! and ? */
    fx_close(&x);
    CHECK_EQ(fx_open(&x, &hooks_end_no), 0);
    fx_add(&x, CLARUS_DICT_MAIN, "hi", "hello");
    fx_add(&x, CLARUS_DICT_MAIN, "ok", "okay");
    same("softened", lines("hi! ok. hi?!", false),
         "word\thello\t3\nbreak\tcomma\t-\t!\t3\nword\tokay\t7\nbreak\tsentence\t-\t.\t7\n"
         "word\thello\t13\nbreak\tcomma\t-\t?!\t13\nclose\tcommit\t3\t22\nused\t2\t0\n");
    /* the abbreviation volume's stop is the entry's: the hook is shown the token without it */
    fx_add(&x, CLARUS_DICT_ABBV, "Dr.", "doctor");
    x.ts.abbreviations = 1;
    trace[0] = 0;
    same("abbreviation stop", lines("Dr. Smith", false),
         "word\tdoctor\t3\nword\tsmith\t10\nbreak\tcommit\t-\t-\t10\nclose\tcommit\t2\t14\nused\t2\t0\n");
    same("the hook's view", trace, "Dr:0 Smith:0 ");
    x.ts.abbreviations = 0;
}

static void lookups(const char *build)
{
    char path[1024];
    static fx c;
    clarus_buf out = CLARUS_BUF_INIT;

    fx_close(&x);
    snprintf(path, sizeof path, "%s/tests/packs/front-carr.pack", build);
    if (fx_open_file(&c, &hooks_lookup, path) != 0)
        return;
    c.ts.builtin_dict = 1;
    fx_add(&c, CLARUS_DICT_MAIN, "glarm", "caller");
    trace[0] = 0;
    clarus_input_clear(c.in);
    CHECK_EQ(fx_feed(&c, "look"), 0);
    CHECK_EQ(fx_all(&c, &out), 0);
    /* the caller's volume, the carried one, its second try with the first letter made small, a word
       that is capital throughout (no second try), a miss, an empty key; and nothing is said for them */
    same("lookups", trace, "glarm=1(caller) vorpel=1(quindle) Vorpel=1(quindle) VORPEL=0() plain=0() =0() ");
    CHECK(strstr((const char *)out.p, "quindle") == NULL && strstr((const char *)out.p, "caller") == NULL);
    CHECK_EQ(fx_count((const char *)out.p, "word", false), 1);
    clarus_buf_free(&out);
    fx_close(&c);
}

int main(int argc, char **argv)
{
    int rc;

    if (argc < 2) {
        fprintf(stderr, "usage: t_front_access BUILD_DIR\n");
        return 1;
    }
    rc = fx_open(&x, &hooks_text);
    if (rc != 0)
        return clarus_test_end();
    {
        clarus_buf b = CLARUS_BUF_INIT;

        CHECK_EQ(fx_feed(&x, "a"), 0);
        rc = fx_words(&x, true, &b);
        clarus_buf_free(&b);
        SKIP_IF_NOSYS(rc, "text/front");
    }
    word_text();
    fx_close(&x);
    CHECK_EQ(fx_open(&x, &hooks_look), 0);
    look_ahead();
    fx_close(&x);
    CHECK_EQ(fx_open(&x, &hooks_join), 0);
    consuming();
    breaks();
    ends();
    lookups(argv[1]);
    fx_close(&x);
    return clarus_test_end();
}
