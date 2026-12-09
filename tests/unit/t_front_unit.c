/*
 * tests/unit/t_front_unit.c -- the shared front end, unit by unit (text/front.h): byte/character
 * offset counts per unit, dictionary lookup order and replacement-text rules, control items kept
 * in stream order (including items after a confirmed sentence end taken with the closing unit),
 * missing hooks, spelling modes, and hook invocation order.
 */
#include "t_front_fix.h"

static fx x;

static char *say(const char *text, bool annot)
{
    static clarus_buf out;

    clarus_buf_free(&out);
    clarus_input_clear(x.in);
    x.flags = annot ? CLARUS_TX_ANNOT : 0;
    CHECK_EQ(fx_feed(&x, text), 0);
    CHECK_EQ(fx_all(&x, &out), 0);
    if (out.p == NULL)
        clarus_buf_putc(&out, 0);
    return (char *)out.p;
}

/* What `got` holds before its first "close" line, against `want`. */
static void body(const char *what, const char *got, const char *want)
{
    const char *c = strstr(got, "close\t");
    size_t n = c != NULL ? (size_t)(c - got) : strlen(got);

    if (n != strlen(want) || memcmp(got, want, n) != 0)
        fprintf(stderr, "%s:\n--- got\n%.*s--- expected\n%s---\n", what, (int)n, got, want);
    CHECK(n == strlen(want) && memcmp(got, want, n) == 0);
}

/* The whole of it, units joined, close and used lines included. */
static void whole(const char *what, const char *got, const char *want)
{
    if (strcmp(got, want) != 0)
        fprintf(stderr, "%s:\n--- got\n%s--- expected\n%s---\n", what, got, want);
    CHECK_STR(got, want);
}


static void said(const char *what, const char *got, const char *want)
{
    if (strcmp(fx_compact(got), want) != 0)
        fprintf(stderr, "%s: '%s', expected '%s'\n", what, fx_compact(got), want);
    CHECK_STR(fx_compact(got), want);
}

/* ---- hooks of the test ---------------------------------------------------------------------- */

static char trace[256];

static void note(const char *s) { strncat(trace, s, sizeof trace - strlen(trace) - 1); }

static int h_phrase(clarus_front *fe, clarus_stretch *u) { (void)fe; (void)u; note("P"); return 0; }
static int h_sandhi(clarus_front *fe, clarus_stretch *u) { (void)fe; (void)u; note("S"); return 0; }

static int h_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                       const clarus_pron *given)
{
    clarus_pron p;
    int rc;

    (void)letters; (void)given;
    note(n == 0 ? "p0" : "p");
    rc = clarus_pron_parse(clarus_front_data(fe), (const uint8_t *)".1zi", 4, &p, clarus_front_arena(fe));
    CHECK_EQ(rc, 1);
    return clarus_front_set_pron(fe, u, word, &p);
}

/* "zibb.conf" is cut at its stop; every part has its main look-up, as a language's expand does */
static int h_expand(clarus_front *fe, const clarus_tok *tok)
{
    uint32_t i = 0;

    while (i < tok->len) {
        uint32_t j = i;
        int rc;

        while (j < tok->len && tok->s[j] != '.')
            j++;
        if (j > i) {
            rc = clarus_front_main(fe, tok->s + i, j - i);
            if (rc < 0)
                return rc;
            if (rc == 0) {
                rc = clarus_front_emit_word(fe, tok->s + i, j - i, 0);
                if (rc < 0)
                    return rc;
            }
        }
        i = j + 1;
    }
    return 0;
}

/* the root volumes as a language's `pronounce` asks for them: the stem, translated if it has an entry */
static int h_rootexpand(clarus_front *fe, const clarus_tok *tok)
{
    clarus_buf tr = CLARUS_BUF_INIT;
    int rc = clarus_front_root(fe, tok->s, tok->body, &tr);

    if (rc > 0)
        rc = clarus_front_emit_word(fe, tr.p, tr.len, 0);
    else if (rc == 0)
        rc = clarus_front_emit_word(fe, tok->s, tok->body, 0);
    clarus_buf_free(&tr);
    return rc < 0 ? rc : 0;
}

/* language-level main-dictionary fallback: `ghost` is read as `spirit` */
static int h_fallback(clarus_front *fe, const clarus_tok *tok)
{
    if (tok->body == 5 && memcmp(tok->s, "ghost", 5) == 0)
        return clarus_front_emit_text(fe, (const uint8_t *)"spirit", 6, 0) == 0 ? 1 : CLARUS_E_NOMEM;
    return 0;
}

static int h_charname(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out)
{
    (void)fe; (void)mode;
    if (ch == '.')
        return clarus_buf_append(out, "dot", 3);
    return 0;                                       /* nothing: said as itself if a letter */
}

static const clarus_front_ops hooks_full = { NULL, NULL, NULL, h_phrase, h_pronounce, h_sandhi, h_charname, NULL, NULL };
static const clarus_front_ops hooks_root = { NULL, h_rootexpand, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
static const clarus_front_ops hooks_fallback = { NULL, h_expand, h_fallback, NULL, NULL, NULL, NULL, NULL, NULL };
static const clarus_front_ops hooks_chars = { NULL, NULL, NULL, NULL, NULL, NULL, h_charname, NULL, NULL };
static const clarus_front_ops hooks_expand = { NULL, h_expand, NULL, NULL, NULL, NULL, h_charname, NULL, NULL };
static int h_notready(const clarus_langdata *d) { (void)d; return CLARUS_E_NOSYS; }
static const clarus_front_ops hooks_notready = { NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, h_notready };

/* ---- the tests ------------------------------------------------------------------------------ */

static void counts(void)
{
    /* Sentence split and character counts across "One, two. Three four" */
    whole("one two three four", say("One, two. Three four", false),
          "word\tone\t4\nbreak\tcomma\t-\t,\t4\nword\ttwo\t9\nbreak\tsentence\t-\t.\t9\nclose\tsentence\t4\t22\nused\t0\t9\n"
          "word\tthree\t6\nword\tfour\t12\nbreak\tcommit\t-\t-\t12\nclose\tcommit\t2\t12\nused\t2\t0\n");
    /* a doubled space counts twice, a line feed counts as a space */
    body("two spaces", say("One  two\nthree", false),
         "word\tone\t3\nword\ttwo\t8\nword\tthree\t15\nbreak\tcommit\t-\t-\t15\n");
    /* whitespace folding rules for byte offset counting: a space is one, an LF after an unpaired
       space, LF, or CR is absorbed into it, and 0xA0 (NBSP) is not a separator */
    {
        static const struct { const char *text; int b; } ws[] = {
            { "a  b", 5 }, { "a   b", 6 }, { "a\n\nb", 4 }, { "a\nb", 4 }, { "a \nb", 4 }, { "a\n b", 5 },
            { "a\t\tb", 5 }, { "a\r\nb", 4 }, { "a\n\n\nb", 5 }, { "a \n b", 5 }, { "a\x01\nb", 4 },
            { "a\r\n\r\nb", 5 }, { "a\n\r\nb", 5 }, { "a  \nb", 5 }, { "a\n\n\n\nb", 5 }, { "a\n\n\n\n\nb", 6 }
        };

        for (size_t i = 0; i < CLARUS_COUNT(ws); i++) {
            char want[32];

            snprintf(want, sizeof want, "word\tb\t%d\n", ws[i].b);
            if (strstr(say(ws[i].text, false), want) == NULL)
                fprintf(stderr, "white space of case %zu: expected %s", i, want);
            CHECK(strstr(say(ws[i].text, false), want) != NULL);
        }
        say("a\xA0" "b c", false);
        CHECK(strstr(say("a\xA0" "b c", false), "word\ta\xA0" "b\t") != NULL);      /* one token, one word for the default reading */
    }
    /* pause mode adds five characters after the last word when no trailing mark is present */
    x.ts.pause_mode = 1;
    body("mode 1", say("One two", false), "word\tone\t3\nword\ttwo\t8\nbreak\tmode\t1\t-\t13\n");
    body("mode 1, with a mark", say("One two.", false), "word\tone\t3\nword\ttwo\t9\nbreak\tsentence\t-\t.\t9\n");
    /* a pronunciation stands in the text as a word: with no mark after it (a dot inside the
       brackets is one) the text ends with the annotation */
    {   /* inline pronunciation adjacent to a word or trailing punctuation: valid trailing context
           chars after the closing bracket */
        static const struct { const char *text; bool read; } tight[] = {
            { "One`[.1zi] two", true },     { "One.`[.1zi] two", true },   { "One!`[.1zi] two", true },
            { "One `[.1zi]\" two", true },  { "One `[.1zi]- two", true },  { "One `[.1zi]&two", true },
            { "One `[.1zi]'s two", true },  { "One `[.1zi]'sx two", false }, { "One `[.1zi]x two", false },
            { "One `[.1zi]5 two", false },  { "One `[.1zi]# two", false },
            { "One`[.1zIz] two", false },   { "One`[.1zIz.1zi] two", false }, { "One `[.1zIz] two", true },
            { "One`[.1Zi] two", true },     { "One`[.1zi.1Zi] two", true },
        };

        for (size_t i = 0; i < CLARUS_COUNT(tight); i++) {
            const char *out = say(tight[i].text, true);

            if ((strstr(out, "[pron]") != NULL) != tight[i].read)
                fprintf(stderr, "tight pronunciation %s: expected %s, got %s", tight[i].text,
                        tight[i].read ? "a pronunciation" : "text", out);
            CHECK((strstr(out, "[pron]") != NULL) == tight[i].read);
        }
    }
    CHECK(strstr(say("One `[.1zi]", true), "break\tmode\t") != NULL);
    CHECK(strstr(say("One `[.1zi.]", true), "break\tmode\t") == NULL);
    CHECK(strstr(say("One `[.1zi].", true), "break\tmode\t") == NULL);
    x.ts.pause_mode = 2;
    /* mode 2 inserts a 1-tick pause marker after each comma or period break */
    body("mode 2", say("One, two.", false),
         "word\tone\t3\nbreak\tmode\t1\t,\t8\nword\ttwo\t12\nbreak\tmode\t1\t.\t18\n");
    x.ts.pause_mode = 0;
    /* an annotation's pause stands at the end of the annotation; one set tight against text has none */
    body("pause annotation", say("One `p300 two three", true),
         "word\tone\t3\nbreak\tannot\t300\t`p300\t9\nword\ttwo\t13\nword\tthree\t20\nbreak\tcommit\t-\t-\t20\n");
    body("tight pause", say("One `p300two three", true),
         "word\tone\t3\nbreak\tannot\t300\t`p300\t-\nword\ttwo\t12\nword\tthree\t19\nbreak\tcommit\t-\t-\t19\n");
    body("pause last", say("One two `p300", true), "word\tone\t3\nword\ttwo\t7\nbreak\tannot\t300\t`p300\t14\n");
    /* a closing annotation in the text: the unit ends at it, preceding whitespace attaches to the
       last word, and the setting item restarts the next unit */
    whole("closing setting", say("One `vs50 two. Three", true),
          "word\tone\t4\nbreak\tsetting\t-\t-\t4\nclose\tsetting\t4\t16\nused\t2\t0\n"
          "word\ttwo\t16\nbreak\tsentence\t-\t.\t16\nclose\tsentence\t2\t18\nused\t0\t4\n"
          "word\tthree\t7\nbreak\tcommit\t-\t-\t7\nclose\tcommit\t1\t7\nused\t2\t0\n");
}

static void dictionaries(const char *build)
{
    char path[1024];
    static fx c;
    clarus_buf r = CLARUS_BUF_INIT;

    snprintf(path, sizeof path, "%s/tests/packs/front-carr.pack", build);
    if (fx_open_file(&c, &hooks_expand, path) != 0)
        return;
    c.ts.builtin_dict = 1;
    fx_add(&c, CLARUS_DICT_MAIN, "glarm", "caller");
    fx_add(&c, CLARUS_DICT_MAIN, "zorbo", "zebra");
    fx_add(&c, CLARUS_DICT_ABBV, "pq", "pekwens");
    fx_add(&c, CLARUS_DICT_ABBV, "zqx", "zed");
    fx_add(&c, CLARUS_DICT_MAIN, "chorb", "lupp");
    {
        char big[120];

        memset(big, 'k', 79);
        big[79] = 0;
        fx_add(&c, CLARUS_DICT_MAIN, big, "cut");
    }
#define SAY(t) (clarus_input_clear(c.in), c.flags = 0, fx_feed(&c, (t)), clarus_buf_clear(&r), fx_all(&c, &r), (char *)r.p)
    /* the caller's main beats the carried one; the carried one beats nothing else */
    said("caller main", SAY("glarm"), "caller");
    said("carried main", SAY("vorpel"), "quindle");
    said("a miss", SAY("plain"), "plain");
    /* sentence punctuation is set aside before the look-up and stays a mark */
    said("trailing mark", SAY("vorpel, fine"), "quindle, fine");
    /* the main key is matched exactly, and the text put in is not looked up in main again */
    said("exact", SAY("VORPEL"), "VORPEL");
    said("capital first", SAY("Vorpel"), "quindle");        /* the carried volume's second try */
    said("no chain", SAY("chorb"), "lupp");
    /* the carried main's first-letter generosity, and not for a caller's entry */
    said("zmork", SAY("Zmork builds"), "see mork builds");
    said("ZMORK", SAY("ZMORK"), "ZMORK");
    said("zorbo, caller", SAY("Zorbo"), "Zorbo");
    said("zorbo", SAY("zorbo"), "zebra");
    /* a carried key that ends in a full stop takes the stop with it, and the sentence goes on */
    {
        char *s = SAY("Qvn. Bennet came. Then");

        said("Qvn.", s, "quevin Bennet came Then");
        CHECK_EQ(fx_count(s, "word", true), 3);             /* one unit: quevin bennet came */
    }
    said("Qvn. at the end", SAY("Qvn."), "Qvn");           /* only a stop before a space is taken */
    /* a main key is matched against a token's parts when the language cuts it */
    said("parts", SAY("zibb.conf"), "zebra Q conf");
    /* abbreviations only while they are switched on; the caller's beats the carried; a key with
       its stop takes the stop */
    said("abbv off", SAY("pq"), "pq");
    c.ts.abbreviations = 1;
    said("abbv caller", SAY("pq"), "pekwens");
    said("abbv carried", SAY("fwz"), "fizzwick");
    said("abbv stop", SAY("Kw. Who"), "kwerdle Who");
    said("abbv exact", SAY("Vlim"), "Vlim");
    said("main before abbv", SAY("glarm"), "caller");
    c.ts.abbreviations = 0;
    c.ts.builtin_dict = 0;
    said("builtin off", SAY("vorpel"), "vorpel");
    c.ts.builtin_dict = 1;
    /* the first 79 bytes of a long token are what is looked up */
    {
        char t[120];

        memset(t, 'k', 100);
        t[100] = 0;
        said("79 bytes", SAY(t), "cut");
        memset(t, 'k', 80);
        t[80] = 0;
        fx_add(&c, CLARUS_DICT_MAIN, t, "never");
        said("80 bytes", SAY(t), "cut");                    /* a key of eighty bytes cannot match: the first 79 are looked up */
    }
#undef SAY
    clarus_buf_free(&r);
    fx_close(&c);
}

static void fallbacks(const char *build)
{
    char path[1024];
    static fx c;
    clarus_buf r = CLARUS_BUF_INIT;

    snprintf(path, sizeof path, "%s/tests/packs/front-carr.pack", build);
    if (fx_open_file(&c, &hooks_fallback, path) != 0)
        return;
    c.ts.builtin_dict = 1;
    c.ts.abbreviations = 1;
    fx_add(&c, CLARUS_DICT_ABBV, "ghost", "caller abbreviation");
    clarus_input_clear(c.in);
    CHECK_EQ(fx_feed(&c, "a ghost, b"), 0);
    CHECK_EQ(fx_all(&c, &r), 0);
    said("fallback before abbv", (const char *)r.p, "a spirit, b");     /* 10 B5.5: step 3 before step 4 */
    fx_add(&c, CLARUS_DICT_MAIN, "ghost", "caller main");
    clarus_buf_clear(&r);
    clarus_input_clear(c.in);
    CHECK_EQ(fx_feed(&c, "ghost"), 0);
    CHECK_EQ(fx_all(&c, &r), 0);
    said("main before fallback", (const char *)r.p, "caller main");
    clarus_buf_free(&r);
    fx_close(&c);
}

static void roots(const char *build)
{
    char path[1024];
    static fx c;
    clarus_buf r = CLARUS_BUF_INIT;

    snprintf(path, sizeof path, "%s/tests/packs/front-carr.pack", build);
    if (fx_open_file(&c, &hooks_root, path) != 0)
        return;
    c.ts.builtin_dict = 1;
    clarus_input_clear(c.in);
    CHECK_EQ(fx_feed(&c, "skeb talk"), 0);
    CHECK_EQ(fx_all(&c, &r), 0);
    said("carried root", (const char *)r.p, "skabble talk");
    fx_add(&c, CLARUS_DICT_ROOT, "skeb", "skubble");             /* the caller's root beats the carried one */
    clarus_buf_clear(&r);
    clarus_input_clear(c.in);
    CHECK_EQ(fx_feed(&c, "skeb"), 0);
    CHECK_EQ(fx_all(&c, &r), 0);
    said("caller root", (const char *)r.p, "skubble");
    c.ts.builtin_dict = 0;
    clarus_buf_clear(&r);
    clarus_input_clear(c.in);
    CHECK_EQ(fx_feed(&c, "talk skeb"), 0);
    CHECK_EQ(fx_all(&c, &r), 0);
    said("root, carried off", (const char *)r.p, "talk skubble");
    clarus_buf_free(&r);
    fx_close(&c);
}

static void codes(void)
{
    static fx c;
    clarus_front *fe;
    int32_t n = -1;

    if (fx_open(&c, NULL) != 0)
        return;
    fe = (clarus_front *)c.st;
    /* a category's number comes from the language's codes by name; a missing name is an error */
    CHECK_EQ(clarus_front_code(fe, "w_accent", "nuclear-min", &n), 0);
    CHECK_EQ(n, 5);
    CHECK_EQ(clarus_front_code(fe, "w_accent", "no-such-name", &n), CLARUS_E_DATA);
    CHECK_EQ(clarus_front_code(fe, "no_such", "nuclear-min", &n), CLARUS_E_DATA);
    fx_close(&c);
}

static void control_items(void)
{
    clarus_ctl m;
    size_t nitem;
    const uint8_t *tx;
    size_t fb;

    /* a mark after a complete sentence goes with the unit that closes */
    clarus_input_clear(x.in);
    x.flags = 0;
    CHECK_EQ(fx_feed(&x, "Hello there. "), 0);
    memset(&m, 0, sizeof m);
    m.kind = CLARUS_C_MARK_INDEX;
    m.value = 1;
    m.src_len = 3;
    CHECK_EQ(clarus_input_ctl(x.in, &m), 0);
    CHECK_EQ(fx_feed(&x, "Second sentence here"), 0);
    {
        clarus_buf out = CLARUS_BUF_INIT;

        CHECK_EQ(fx_words(&x, false, &out), 1);
        CHECK(strstr((const char *)out.p, "close\tsentence") != NULL);
        CHECK(strstr((const char *)out.p, "used\t3\t0") != NULL);   /* the text, its end and the mark */
        clarus_input_items(x.in, &nitem, &tx, &fb);
        CHECK_EQ(nitem, 2);
        clarus_buf_clear(&out);
        CHECK_EQ(fx_words(&x, false, &out), 0);                     /* not confirmed: nothing consumed */
        clarus_input_items(x.in, &nitem, &tx, &fb);
        CHECK_EQ(nitem, 2);
        clarus_buf_free(&out);
    }
    /* uncommitted text: a sentence is taken once the next word confirms its end, not before */
    clarus_input_clear(x.in);
    CHECK_EQ(fx_feed(&x, "Hello there."), 0);
    {
        clarus_buf out = CLARUS_BUF_INIT;

        CHECK_EQ(fx_words(&x, false, &out), 0);
        CHECK_EQ(fx_feed(&x, "How are"), 0);
        CHECK_EQ(fx_words(&x, false, &out), 1);
        CHECK(strstr((const char *)out.p, "word\thello\t") != NULL);
        CHECK(strstr((const char *)out.p, "word\thow\t") == NULL);
        clarus_buf_free(&out);
    }
    /* text, a pause, a pause: pauses that meet stay apart, each of its own */
    body("two pauses", say("One `p300 `p200 two", true),
         "word\tone\t3\nbreak\tannot\t300\t`p300\t9\nbreak\tannot\t200\t`p200\t15\nword\ttwo\t20\nbreak\tcommit\t-\t-\t20\n");
    /* a comma and an annotation before it */
    said("pause before a comma", say("One `p300, two", true), "one `p300, two");
}

/* A stretch through next_unit, with hooks. */
static void stretches(void)
{
    static fx f;
    clarus_unit_in ui;
    clarus_unit_out uo;
    clarus_stretch *s;
    int rc;

    CHECK_EQ(fx_open(&f, &hooks_full), 0);
    f.flags = CLARUS_TX_ANNOT;
    CHECK_EQ(fx_feed(&f, "One `p300, two. Three `[.1zi] four `vs50 five"), 0);
    fx_unit_in(&f, true, &ui);
    memset(&uo, 0, sizeof uo);
    clarus_arena_reset(f.arena);
    trace[0] = 0;
    rc = f.lang.ops->next_unit(f.st, &ui, f.arena, &uo);
    CHECK_EQ(rc, 1);
    s = uo.stretch;
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK_STR(trace, "PppS");                   /* phrasing once, each word, then the sound changes */
        CHECK_EQ(s->nword, 2);
        CHECK_EQ(s->close, CLARUS_CLOSE_SENTENCE);
        CHECK_EQ(s->nphrase, 2);                    /* the comma ends the first phrase */
        CHECK_EQ(s->nbrk, 3);
        CHECK_EQ(s->brk[0].kind, CLARUS_BK_ANNOT);
        CHECK_EQ(s->brk[0].in_phrase, 1);
        CHECK_EQ(s->brk[0].phrase, 0);              /* before the comma: the phrase of the word before */
        CHECK_EQ(s->brk[1].kind, CLARUS_BK_COMMA);
        CHECK_EQ(s->brk[1].in_phrase, 0);
        CHECK_EQ(s->brk[1].phrase, CLARUS_NONE);
        CHECK_EQ(s->brk[1].ms, CLARUS_MS_MODEL);       /* a boundary's length is the model's */
        CHECK_EQ(s->brk[2].kind, CLARUS_BK_SENTENCE);
        CHECK_EQ(s->brk_final, 2);
        CHECK_EQ(s->word[0].after[0], ',');
        CHECK_EQ(s->word[1].after[0], '.');
        CHECK_EQ(s->word[0].chars, 3);
        CHECK_EQ(s->word[1].nbrk_before, 2);
        CHECK_EQ(s->word[1].brk_before, 0);
        CHECK(s->nsyl == 2 && s->nphone == 4);
        CHECK_EQ(s->word[1].syl0, 1);
        CHECK_EQ(s->word[1].nsyl, 1);
        CHECK_EQ(clarus_stretch_check(&f.L.inv, s, CLARUS_CHK_TEXT, NULL), 0);
    }
    clarus_input_consume(f.in, uo.items, uo.bytes);
    /* the second unit: a word with phones given by an annotation, then a closing setting */
    fx_unit_in(&f, true, &ui);
    memset(&uo, 0, sizeof uo);
    clarus_arena_reset(f.arena);
    trace[0] = 0;
    rc = f.lang.ops->next_unit(f.st, &ui, f.arena, &uo);
    CHECK_EQ(rc, 1);
    if (uo.stretch != NULL) {
        CHECK_STR(trace, "PppS");   /* the word given by an annotation is complete: not asked of pronounce */
        CHECK_EQ(uo.stretch->close, CLARUS_CLOSE_SETTING);
        CHECK_EQ(uo.stretch->has_closing, 1);
        CHECK_EQ(uo.stretch->closing.kind, CLARUS_C_SPEED);
        CHECK_EQ(uo.stretch->nword, 3);
        CHECK(uo.stretch->word[1].flags & CLARUS_W_PRON);
        CHECK_EQ(uo.stretch->word[1].level, 0);
    }
    clarus_input_consume(f.in, uo.items, uo.bytes);
    fx_close(&f);

    /* every hook missing: words that carry their own phones still make a stretch, the rest do not */
    CHECK_EQ(fx_open(&f, NULL), 0);
    f.flags = CLARUS_TX_ANNOT;
    CHECK_EQ(fx_feed(&f, "`[.1zi] `[.1zi]."), 0);
    fx_unit_in(&f, true, &ui);
    memset(&uo, 0, sizeof uo);
    clarus_arena_reset(f.arena);
    rc = f.lang.ops->next_unit(f.st, &ui, f.arena, &uo);
    CHECK_EQ(rc, 1);
    CHECK(uo.stretch != NULL);
    if (uo.stretch != NULL)
        CHECK_EQ(uo.stretch->nword, 2);
    clarus_input_consume(f.in, uo.items, uo.bytes);
    CHECK_EQ(fx_feed(&f, "plain words"), 0);
    fx_unit_in(&f, true, &ui);
    memset(&uo, 0, sizeof uo);
    clarus_arena_reset(f.arena);
    rc = f.lang.ops->next_unit(f.st, &ui, f.arena, &uo);
    CHECK_EQ(rc, 1);                                /* no pronounce: words with no phones, as the header says */
    CHECK(uo.stretch != NULL && uo.stretch->nword == 2 && uo.stretch->nsyl == 0);
    fx_close(&f);

    /* a language whose `ready` says no is not opened */
    {
        const clarus_lang *base = clarus_lang_find(0x00010000u);
        clarus_lang l = *base;
        clarus_lang_state *st = NULL;
        clarus_langdata d;

        l.hooks = &hooks_notready;
        CHECK_EQ(clarus_langdata_open(&d, base->pack, *base->pack_size, NULL, NULL), 0);
        CHECK_EQ(clarus_front_lang_ops.open(&l, &d, NULL, &st), CLARUS_E_NOSYS);
        CHECK(st == NULL);
        CHECK_EQ(clarus_front_open_any(&l, &d, NULL, &st), 0);
        clarus_front_lang_ops.close(st);
    }
}

static void modes(void)
{
    x.lang.ops->close(x.st);
    x.lang.hooks = &hooks_chars;
    {
        clarus_lang_env env;

        memset(&env, 0, sizeof env);
        env.ctx = &x;
        env.dict = fx_dict;
        env.cancelled = fx_never;
        CHECK_EQ(clarus_front_open_any(&x.lang, &x.L, &env, &x.st), 0);
    }
    /* text mode 1 names a token's letters and digits one by one; 2 names the marks as well */
    x.ts.text_mode = 1;
    body("spell", say("ab 7.", false), "word\ta\t-\nword\tb\t2\nword\t7\t6\nbreak\tsentence\t-\t.\t6\n");
    x.ts.text_mode = 2;
    said("spell with marks", say("ab.", false), "a b dot");    /* period named in text mode 2 */
    x.ts.text_mode = 0;
    /* a reading setting in the text takes effect at the word after it */
    body("ts in text", say("ab `ts1 ab", true), "word\tab\t2\nword\ta\t-\nword\tb\t11\nbreak\tcommit\t-\t-\t11\n");
}

int main(int argc, char **argv)
{
    int rc;

    if (argc < 2) {
        fprintf(stderr, "usage: t_front_unit BUILD_DIR\n");
        return 1;
    }
    rc = fx_open(&x, &hooks_expand);
    if (rc != 0)
        return clarus_test_end();
    {
        clarus_buf b = CLARUS_BUF_INIT;

        CHECK_EQ(fx_feed(&x, "a"), 0);
        rc = fx_words(&x, true, &b);
        clarus_buf_free(&b);
        SKIP_IF_NOSYS(rc, "text/front");
    }
    x.lang.hooks = NULL;
    x.lang.ops->close(x.st);
    x.st = NULL;
    {
        clarus_lang_env env;

        memset(&env, 0, sizeof env);
        env.ctx = &x;
        env.dict = fx_dict;
        env.cancelled = fx_never;
        CHECK_EQ(clarus_front_open_any(&x.lang, &x.L, &env, &x.st), 0);
    }
    counts();
    control_items();
    modes();
    dictionaries(argv[1]);
    roots(argv[1]);
    fallbacks(argv[1]);
    codes();
    stretches();
    fx_close(&x);
    return clarus_test_end();
}
