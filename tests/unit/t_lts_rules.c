/*
 * t_lts_rules -- what a letter-to-sound rule set does, and what a rules file may say.
 *
 * Four parts. A toy rule set of our own writing (it is nobody's English: the "sounds" are
 * capital letters) with the answers worked out by hand, one for every thing the notation can
 * say. A rule set of one rule, compared byte for byte with the section written out by hand from
 * the layout of src/text/lexdata.h, and run with its steps counted by hand. The compiler's
 * refusals. And the interpreter held to a naive one: rule sets are made from a seed, as
 * structures; the test prints them in the notation, compiles and runs them, and also reads the
 * structures itself, by trying every way a context could be read (which is the definition, and
 * is nothing like what the interpreter does), and the two must write the same on every word.
 *
 * The compiler is tools/datac/kind_lts.c, included here; the section is read through
 * text/lex_int.h, which needs no pack.
 */
#include <stdlib.h>

#include "test.h"
#include "text/lex_int.h"

#include "../../tools/datac/kind_lts.c"

static char err[200];

/* ---- compiling and running ------------------------------------------------------------------------ */

static uint8_t *compile(const char *text, size_t *size)
{
    clarus_ltsc *c = clarus_ltsc_new();
    uint8_t  *sec = NULL;
    uint32_t  no = 0;
    int       rc;

    *size = 0;
    if (c == NULL) return NULL;
    rc = clarus_ltsc_text(c, (const uint8_t *)text, strlen(text), &no, err, sizeof err);
    if (rc != 0) fprintf(stderr, "line %u: %s\n", (unsigned)no, err);
    else {
        rc = clarus_ltsc_finish(c, &sec, size, err, sizeof err);
        if (rc != 0) fprintf(stderr, "finish: %s\n", err);
    }
    clarus_ltsc_free(c);
    return sec;
}

typedef struct capture {
    uint8_t  out[1024];
    size_t   n;
    struct { size_t at; uint32_t nmatch, ordinal; } rule[64];
    size_t   nrule;
} capture;

static int cap_emit(void *ctx, const uint8_t *bytes, size_t n)
{
    capture *c = ctx;

    if (n > sizeof c->out - 1 - c->n) return CLARUS_E_NOMEM;
    memcpy(c->out + c->n, bytes, n);
    c->n += n;
    return 0;
}

static void cap_rule(void *ctx, size_t at, uint32_t nmatch, uint32_t ordinal)
{
    capture *c = ctx;

    if (c->nrule < CLARUS_COUNT(c->rule)) {
        c->rule[c->nrule].at = at;
        c->rule[c->nrule].nmatch = nmatch;
        c->rule[c->nrule].ordinal = ordinal;
    }
    c->nrule++;
}

static capture     cap;
static clarus_lts_info info;
static int         last_rc;

/* What the set writes for the word, as a string; the run's result in last_rc, its cost in info. */
static const char *say(const clarus_lt_view *v, uint32_t set, const char *word)
{
    clarus_lt_sink sink = { cap_emit, cap_rule, &cap };

    memset(&cap, 0, sizeof cap);
    last_rc = clarus_lt_exec(v, set, (const uint8_t *)word, strlen(word), 0, &sink, &info);
    cap.out[cap.n] = 0;
    return (const char *)cap.out;
}

/* ---- part 1: a toy rule set, answers by hand ---------------------------------------------------- */

static const char toy[] =
    "#: clarus-data 1\n"
    "#: kind lts\n"
    "# a comment\n"
    "class\tV\taeiou\n"
    "class\tC\t^aeiou#\n"                   /* every byte but a vowel; the edge is not one */
    "set\tmain\n"
    "rule\t\tch\t\tC\n"                     /* the longer match first: order is the author's */
    "rule\t\tc\t[ei]\ts\n"
    "rule\t\tc\t\tk\n"
    "rule\t#\tkn\t\tn\n"
    "rule\t\tk\t\tk\n"
    "rule\t<V>\ts\t<V>\tz\n"
    "rule\t\ts\t\ts\n"
    "rule\t<C>\te\t#\t\n"                   /* written and not said */
    "rule\t\te\t\tE\n"
    "rule\t\ta\t<C>e#\tA\n"
    "rule\t\ta\t\ta\n"
    "rule\t\ti\t\ti\n"
    "rule\t\to\t\to\n"
    "rule\t\tu\t\tu\n"
    "rule\t\tn\t\tn\n"
    "rule\t\tt\tion\tS\n"
    "rule\t\tt\t\tt\n"
    "rule\t\th\t\th\n"
    "rule\t<C>+\ty\t#\tI\n"
    "rule\t#<C>*\ty\t\tj\n"
    "rule\t\ty\t\tY\n"
    "rule\t\tb\t\tb\n"
    "rule\t\tm\t\tm\n"
    "rule\t\tl\tl?#\tL\n"
    "rule\t\tl\t\tl\n"
    "set\tother\n"
    "budget\t5000\n"
    "rule\t\ta\t\tQ\tsupport:25 words\tcite:nobody\n"
    "rule\t\\#\tb\t\\.\t1\n"                /* a literal # before, a literal full stop after */
    "rule\t.\tb\t.?#\t2\n"                  /* any byte before; at most one byte, then the edge */
    "rule\t\tb\t[^c#]\t3\n"                 /* neither c nor the edge follows */
    "rule\t\tb\t[c#]\t4\n"
    "rule\t[\\x41-]\t\\x63\t<^V>*#\t\\x42\\\\\n"    /* after A or -, c, and no vowel to the end: B\ */
    "rule\t\tc\t\\?\\*\t5\n"                /* a literal ? and a literal * */
    "rule\t\t?\t\t'E:'\n"                   /* in a match and an output every byte is itself */
    "set\tmain\n"                           /* a set named again goes on */
    "rule\t\tr\t\tr\n";

static void part_toy(void)
{
    clarus_lt_view v;
    size_t      size;
    uint8_t    *sec = compile(toy, &size);

    CHECK(sec != NULL);
    if (sec == NULL) return;
    CHECK_EQ(clarus_lt_open(&v, sec, size), 0);
    CHECK_EQ(clarus_lt_validate(&v), 0);
    CHECK_EQ(v.nset, 2);
    CHECK_EQ(clarus_lt_set(&v, "main"), 0);
    CHECK_EQ(clarus_lt_set(&v, "other"), 1);
    CHECK_EQ(clarus_lt_set(&v, "mai"), -1);
    CHECK_EQ(clarus_lt_set(&v, "maine"), -1);
    CHECK_EQ(clarus_lt_set(&v, ""), -1);

    CHECK_STR(say(&v, 0, "chic"), "Cik");       /* ch; c before the edge is not c before e or i */
    CHECK_EQ(last_rc, 0);
    CHECK_EQ(cap.nrule, 3);
    CHECK_EQ(cap.rule[0].at, 0);  CHECK_EQ(cap.rule[0].nmatch, 2);  CHECK_EQ(cap.rule[0].ordinal, 0);
    CHECK_EQ(cap.rule[1].at, 2);  CHECK_EQ(cap.rule[1].nmatch, 1);  CHECK_EQ(cap.rule[1].ordinal, 0);
    CHECK_EQ(cap.rule[2].at, 3);  CHECK_EQ(cap.rule[2].nmatch, 1);  CHECK_EQ(cap.rule[2].ordinal, 2);
    CHECK_EQ(info.applied, 3);
    CHECK_EQ(info.unread, 0);
    CHECK_STR(say(&v, 0, "cent"), "sEnt");      /* c before e; e after a consonant but not at the end */
    CHECK_STR(say(&v, 0, "knot"), "not");       /* kn at the beginning */
    CHECK_STR(say(&v, 0, "akne"), "akn");       /* kn elsewhere; the last e silent */
    CHECK_EQ(info.applied, 4);                  /* the silent e is a rule applied, writing nothing */
    CHECK_STR(say(&v, 0, "rose"), "roz");       /* s between vowels; r by the rule added after `other` */
    CHECK_STR(say(&v, 0, "make"), "mAk");       /* a before consonant, e, edge */
    CHECK_STR(say(&v, 0, "nation"), "naSion");  /* a context of plain letters */
    CHECK_STR(say(&v, 0, "yes"), "jEs");        /* y first; s before the edge is not between vowels */
    CHECK_STR(say(&v, 0, "my"), "mI");          /* one consonant or more, then y, then the edge */
    CHECK_STR(say(&v, 0, "tly"), "tlI");
    CHECK_STR(say(&v, 0, "tye"), "tj");         /* the edge, any consonants, y: read leftwards */
    CHECK_STR(say(&v, 0, "aye"), "AY");         /* neither: a vowel stands before it */
    CHECK_STR(say(&v, 0, "ball"), "baLL");      /* l? takes the second l for the first and none for the second */
    CHECK_STR(say(&v, 0, "balk"), "balk");
    CHECK_STR(say(&v, 0, ""), "");
    CHECK_EQ(info.steps, 0);
    CHECK_STR(say(&v, 0, "xaxqe"), "a");        /* bytes no rule reads are passed over: the e after q is silent */
    CHECK_EQ(info.unread, 3);
    CHECK_EQ(info.applied, 2);
    CHECK_STR(say(&v, 0, "CH"), "");            /* the caller folds case */
    CHECK_EQ(info.unread, 2);

    CHECK_STR(say(&v, 1, "a"), "Q");            /* the other set knows nothing of the first */
    CHECK_STR(say(&v, 1, "e"), "");
    CHECK_STR(say(&v, 1, "#b."), "1");
    CHECK_STR(say(&v, 1, "ab"), "Q2");          /* a byte before, the edge after */
    CHECK_STR(say(&v, 1, "aba"), "Q2Q");        /* a byte before, one byte and the edge after */
    CHECK_STR(say(&v, 1, "abaa"), "Q3QQ");      /* two bytes after: not rule 2; a is neither c nor the edge */
    CHECK_STR(say(&v, 1, "abca"), "Q4Q");       /* c follows; and that c, after b and before a, no rule reads */
    CHECK_STR(say(&v, 1, "b"), "4");            /* nothing before: not rule 2; the edge after */
    CHECK_STR(say(&v, 1, "bb"), "32");
    CHECK_STR(say(&v, 1, "Acbb"), "B\\22");     /* after A, and consonants to the end */
    CHECK_STR(say(&v, 1, "-c"), "B\\");
    CHECK_STR(say(&v, 1, "Aca"), "Q");          /* a vowel on the way to the end: c is not read */
    CHECK_STR(say(&v, 1, "c?*"), "5'E:'");      /* c before ?*; ? is a letter like any other; * has no rule */
    CHECK_EQ(clarus_lt_exec(&v, 2, (const uint8_t *)"a", 1, 0, &(clarus_lt_sink){ cap_emit, NULL, &cap }, &info), CLARUS_E_DATA);

    /* The default budget is the set's own figure a letter: `other` asked for at least 5000. */
    CHECK_EQ(clarus_lt_budget(&v, 1, 3), 15000);
    CHECK(clarus_lt_budget(&v, 0, 3) < 15000 && clarus_lt_budget(&v, 0, 3) >= 3);
    CHECK_EQ(clarus_lt_budget(&v, 0, 0), 1);
    CHECK_EQ(clarus_lt_budget(&v, 2, 3), 0);
    CHECK_EQ(clarus_lt_budget(&v, 1, 100000), CLARUS_LTS_BUDGET_CEIL);
    CHECK_EQ(clarus_lt_budget(&v, 1, (size_t)-1), CLARUS_LTS_BUDGET_CEIL);
    free(sec);
}

/* ---- part 2: one rule, byte for byte, step for step --------------------------------------------- */

static void part_layout(void)
{
    static const char one[] = "class\tV\tae\nset\ts\nrule\t<V>\tbc\td*#\tXY\n";
    enum { CLASSES = CLARUS_LT_HEADER + CLARUS_LT_SET_SIZE, LIST = CLASSES + 2 * CLARUS_LT_CLASS_SIZE, SIZE = LIST + 16 + 2 };
    static uint8_t want[SIZE];
    static const uint8_t rule[16] = {
        16, 0,                              /* the record's size                                   */
        2, 1, 2, 2,                         /* match, left items, right items, output              */
        'b', 'c',
        CLARUS_LT_K_CLASS | CLARUS_LT_Q_ONE, 0,   /* left: a member of class 0                           */
        CLARUS_LT_K_LIT | CLARUS_LT_Q_STAR, 'd',  /* right: any number of d ...                          */
        CLARUS_LT_K_CLASS | CLARUS_LT_Q_ONE, 1,   /* ... then a member of class 1                        */
        'X', 'Y'
    };
    clarus_lt_view v;
    clarus_lt_sink sink = { cap_emit, NULL, &cap };
    size_t      size;
    uint8_t    *sec = compile(one, &size);
    uint8_t    *set = want + CLARUS_LT_HEADER;

    memcpy(want, "CLLT", 4);
    clarus_ld_put32(want + 4, 1);
    clarus_ld_put32(want + 8, SIZE);
    clarus_ld_put32(want + 12, 1);             /* one set                                             */
    clarus_ld_put32(want + 16, 2);             /* two classes, numbered as the rule came to them      */
    clarus_ld_put32(want + 20, CLARUS_LT_HEADER);
    clarus_ld_put32(want + 24, CLASSES);
    set[0] = 's';
    clarus_ld_put32(set + 16, 1 + (1 + 1 + (CLARUS_LT_FREE_LEN + 1)));   /* a place; a trial, one item, a context that runs on */
    clarus_ld_put32(set + 20, 1);
    clarus_ld_put32(set + CLARUS_LT_SET_GROUPS + 4 * 'b', LIST);
    want[CLASSES + ('a' >> 3)] |= 1u << ('a' & 7);
    want[CLASSES + ('e' >> 3)] |= 1u << ('e' & 7);
    want[CLASSES + CLARUS_LT_CLASS_SIZE + (CLARUS_LT_BOUNDARY >> 3)] |= 1u << (CLARUS_LT_BOUNDARY & 7);
    memcpy(want + LIST, rule, sizeof rule);

    CHECK(sec != NULL);
    CHECK_EQ(size, SIZE);
    CHECK(sec != NULL && size == SIZE && memcmp(sec, want, SIZE) == 0);
    free(sec);

    /* The hand-written bytes, run. Steps for "abcd": the place of a; the place of b, the rule
       tried, a read leftwards, d and the edge read rightwards; the place of d. Seven. */
    CHECK_EQ(clarus_lt_open(&v, want, SIZE), 0);
    CHECK_EQ(clarus_lt_validate(&v), 0);
    CHECK_STR(say(&v, 0, "abcd"), "XY");
    CHECK_EQ(info.steps, 7);
    CHECK_EQ(info.applied, 1);
    CHECK_EQ(info.unread, 2);
    CHECK_STR(say(&v, 0, "ebcddd"), "XY");
    CHECK_STR(say(&v, 0, "ebcdda"), "");        /* the d's do not reach the edge */
    CHECK_STR(say(&v, 0, "bcd"), "");           /* the edge is no vowel */
    CHECK_STR(say(&v, 0, "obcd"), "");

    /* A budget of seven is enough for "abcd" and a budget of six is not; under six nothing more
       than six steps is taken. */
    memset(&cap, 0, sizeof cap);
    CHECK_EQ(clarus_lt_exec(&v, 0, (const uint8_t *)"abcd", 4, 7, &sink, &info), 0);
    CHECK_EQ(info.steps, 7);
    memset(&cap, 0, sizeof cap);
    CHECK_EQ(clarus_lt_exec(&v, 0, (const uint8_t *)"abcd", 4, 6, &sink, &info), CLARUS_E_LIMIT);
    CHECK_EQ(info.steps, 6);
    CHECK_EQ(cap.n, 2);                         /* the sink has what was written before the step
                                                   refused; it is clarus_lts_run that takes it back */
    memset(&cap, 0, sizeof cap);
    CHECK_EQ(clarus_lt_exec(&v, 0, (const uint8_t *)"abcd", 4, 1, &sink, &info), CLARUS_E_LIMIT);
    CHECK_EQ(info.steps, 1);
    CHECK_EQ(cap.n, 0);

    /* What the sink answers ends the run and is the run's answer. */
    {
        capture small;

        memset(&small, 0, sizeof small);
        small.n = sizeof small.out - 2;         /* room for one byte: cap_emit refuses two */
        sink.ctx = &small;
        CHECK_EQ(clarus_lt_exec(&v, 0, (const uint8_t *)"abcd", 4, 0, &sink, &info), CLARUS_E_NOMEM);
        CHECK_EQ(clarus_lt_exec(&v, 0, NULL, 4, 0, &sink, &info), CLARUS_E_ARG);
        CHECK_EQ(clarus_lt_exec(&v, 0, NULL, 0, 0, &sink, &info), 0);
        CHECK_EQ(clarus_lt_exec(&v, 0, (const uint8_t *)"abcd", 4, 0, NULL, &info), CLARUS_E_ARG);
    }

    /* What is not a rules section is refused when it is opened. */
    {
        uint8_t head[CLARUS_LT_HEADER];

        CHECK_EQ(clarus_lt_open(&v, NULL, SIZE), CLARUS_E_ARG);
        CHECK_EQ(clarus_lt_open(&v, want, SIZE - 1), CLARUS_E_DATA);
        CHECK_EQ(clarus_lt_open(&v, want, CLARUS_LT_HEADER - 1), CLARUS_E_DATA);
        memcpy(head, want, sizeof head);
        head[3] = 'X';
        CHECK_EQ(clarus_lt_open(&v, head, sizeof head), CLARUS_E_DATA);
        memcpy(head, want, sizeof head);
        head[4] = 2;
        CHECK_EQ(clarus_lt_open(&v, head, sizeof head), CLARUS_E_DATA);
        memcpy(head, want, sizeof head);
        clarus_ld_put32(head + 8, CLARUS_LT_HEADER);
        CHECK_EQ(clarus_lt_open(&v, head, sizeof head), CLARUS_E_DATA);   /* no room for its set */
        CHECK_EQ(clarus_lt_open(&v, want, SIZE), 0);
    }
}

/* ---- part 3: what the compiler refuses ------------------------------------------------------------ */

static int feed(clarus_ltsc *c, const char *s)
{
    err[0] = 0;
    return clarus_ltsc_line(c, (const uint8_t *)s, strlen(s), err, sizeof err);
}

#define REFUSED(c, s) do { \
        CHECK_EQ(feed((c), (s)), CLARUS_E_DATA); \
        CHECK(err[0] != 0); \
    } while (0)

static void part_refusals(void)
{
    clarus_ltsc   *c = clarus_ltsc_new();
    clarus_lt_view v;
    uint8_t    *sec = NULL;
    size_t      size = 0;
    uint32_t    no = 0;
    char        s[1200];
    int         i;

    CHECK(c != NULL);
    if (c == NULL) return;
    CHECK_EQ(clarus_ltsc_finish(c, &sec, &size, err, sizeof err), CLARUS_E_DATA);     /* no set at all */
    CHECK(sec == NULL);
    REFUSED(c, "rule\t\ta\t\tx");                   /* a rule before the first set line */
    REFUSED(c, "budget\t5");
    REFUSED(c, "say\tsomething");                   /* no such kind of line */
    REFUSED(c, "set");
    REFUSED(c, "set\t");
    REFUSED(c, "set\ttwo words");
    REFUSED(c, "set\ta\tb");
    REFUSED(c, "set\tsixteen-letters-");            /* a name is at most 15 */
    CHECK_EQ(feed(c, "set\tfifteen-letters"), 0);
    CHECK_EQ(feed(c, "class\tV\taeiou"), 0);
    CHECK_EQ(feed(c, "class\tV\tuoiea"), 0);        /* said again with the same members: no harm */
    REFUSED(c, "class\tV\taeiouy");                 /* said again otherwise */
    REFUSED(c, "class\tV");
    REFUSED(c, "class\tbad-name\tab");
    REFUSED(c, "class\tE\t");
    REFUSED(c, "class\tE\t^");
    REFUSED(c, "class\tE\tab\\");
    REFUSED(c, "budget\t0");
    REFUSED(c, "budget\t1000001");
    REFUSED(c, "budget\tmany");
    REFUSED(c, "budget\t5\t6");
    REFUSED(c, "rule\t");
    REFUSED(c, "rule\t\t");                         /* an empty match */
    REFUSED(c, "rule\t\t\t\tx");
    REFUSED(c, "rule\t<W>\ta\t\tx");                /* a class nobody defined */
    REFUSED(c, "rule\t<V\ta\t\tx");
    REFUSED(c, "rule\t\ta\t[ab\tx");
    REFUSED(c, "rule\t\ta\t[]\tx");
    REFUSED(c, "rule\t\ta\t[^]\tx");
    REFUSED(c, "rule\t*a\ta\t\tx");                 /* nothing to repeat */
    REFUSED(c, "rule\t\ta\tb**\tx");
    REFUSED(c, "rule\t\ta\tb+?\tx");
    REFUSED(c, "rule\t\ta\tb]\tx");
    REFUSED(c, "rule\t\ta\tb>\tx");
    REFUSED(c, "rule\t\ta\tb\\\tx");                /* a backslash and then the field's end */
    REFUSED(c, "rule\t\ta\\\t\tx");
    REFUSED(c, "rule\t\ta\t\tx\\");
    REFUSED(c, "rule\t\ta\t\\xZ1\tx");
    REFUSED(c, "rule\t\ta\t\\x4\tx");
    REFUSED(c, "rule\t\ta\t\tx\tnote");             /* after the output, only name:text */
    REFUSED(c, "rule\t\ta\t\tx\tNote:x");
    REFUSED(c, "rule\t\ta\t\tx\tnote:");
    REFUSED(c, "rule\t\ta\t\tx\t:x");
    strcpy(s, "rule\t\ta\t");
    for (i = 0; i < CLARUS_LT_ITEMS_MAX + 1; i++) strcat(s, "b");
    strcat(s, "\tx");
    REFUSED(c, s);                                  /* a context of 32 items */
    strcpy(s, "rule\t");
    for (i = 0; i < 16; i++) strcat(s, "b+");       /* sixteen items with +: 32 as stored */
    strcat(s, "\ta\t\tx");
    REFUSED(c, s);
    strcpy(s, "rule\t\t");
    for (i = 0; i < CLARUS_LT_MATCH_MAX + 1; i++) strcat(s, "m");
    REFUSED(c, s);                                  /* a match of 256 bytes */
    strcpy(s, "rule\t\tm\t\t");
    for (i = 0; i < CLARUS_LT_OUT_MAX + 1; i++) strcat(s, "o");
    REFUSED(c, s);                                  /* an output of 256 */

    /* The most that is taken. */
    strcpy(s, "rule\t");
    for (i = 0; i < 15; i++) strcat(s, "b+");
    strcat(s, "c\t");                               /* 31 items on the left */
    for (i = 0; i < CLARUS_LT_MATCH_MAX; i++) strcat(s, "m");
    strcat(s, "\t");
    for (i = 0; i < CLARUS_LT_ITEMS_MAX; i++) strcat(s, "<V>");
    strcat(s, "\t");
    for (i = 0; i < CLARUS_LT_OUT_MAX; i++) strcat(s, "o");
    strcat(s, "\tnote:the largest rule there can be");
    CHECK_EQ(feed(c, s), 0);
    CHECK_EQ(feed(c, "rule\t\tm"), 0);              /* no right context, no output: fields left out */
    CHECK_EQ(feed(c, "rule\t\tm\t\t\r"), 0);
    CHECK_EQ(feed(c, ""), 0);
    CHECK_EQ(feed(c, "# rule\t\t\t\t"), 0);

    /* 256 different classes are the most a section holds; the rule that would need one more is
       refused and leaves nothing behind, so a rule that needs none of its own is still taken. */
    for (i = 1; i < CLARUS_LT_CLASS_MAX; i++) {        /* <V> is one already */
        sprintf(s, "rule\t\tq\t[\\x%02X\\x%02X]\tx", i & 0xFF, (i * 7 + 1) & 0xFF);
        if (((i * 7 + 1) & 0xFF) == i) continue;
        if (feed(c, s) != 0) { CHECK_EQ(i, -1); break; }
    }
    for (i = 0; i < 300; i++) {                     /* fill what the loop above left */
        sprintf(s, "rule\t\tq\t[\\x%02X\\x%02X\\x%02X]\tx", i & 0xFF, (i + 3) & 0xFF, (i + 100) & 0xFF);
        if (feed(c, s) != 0) break;
    }
    CHECK(i < 300);                                 /* the 257th was refused */
    CHECK(err[0] != 0);
    REFUSED(c, "rule\t[zy]\tq\t[yx]\tx");           /* still full, and two more are two too many */
    CHECK_EQ(feed(c, "rule\t<V>\tq\t<V>*\tx"), 0);
    CHECK_EQ(feed(c, "rule\tk\tq\tk?\tx"), 0);

    CHECK_EQ(clarus_ltsc_finish(c, &sec, &size, err, sizeof err), 0);
    CHECK(sec != NULL);
    if (sec != NULL) {
        CHECK_EQ(clarus_lt_open(&v, sec, size), 0);
        CHECK_EQ(clarus_lt_validate(&v), 0);
        CHECK_EQ(v.nset, 1);
        CHECK_EQ(v.nclass, CLARUS_LT_CLASS_MAX);
        CHECK_EQ(clarus_lt_set(&v, "fifteen-letters"), 0);
    }
    free(sec);
    clarus_ltsc_free(c);

    /* A whole file: the line refused is named. And at most 255 sets. */
    c = clarus_ltsc_new();
    {
        static const char file[] = "set\ta\r\nrule\t\ta\t\tb\n\nrule\t\ta\t[\tb\nset\tb\n";

        CHECK_EQ(clarus_ltsc_text(c, (const uint8_t *)file, sizeof file - 1, &no, err, sizeof err), CLARUS_E_DATA);
    }
    CHECK_EQ(no, 4);
    for (i = 1; i < CLARUS_LT_SETS_MAX; i++) {
        sprintf(s, "set\tn%d", i);
        CHECK_EQ(feed(c, s), 0);
    }
    REFUSED(c, "set\tone-too-many");
    CHECK_EQ(feed(c, "set\tn7"), 0);                /* one that exists is not one more */
    CHECK_EQ(clarus_ltsc_finish(c, &sec, &size, err, sizeof err), 0);
    if (sec != NULL) {
        CHECK_EQ(clarus_lt_open(&v, sec, size), 0);
        CHECK_EQ(clarus_lt_validate(&v), 0);
        CHECK_EQ(v.nset, CLARUS_LT_SETS_MAX);
        CHECK_EQ(clarus_lt_set(&v, "n254"), 254);
        CHECK_STR(say(&v, 0, "aa"), "bb");
        CHECK_STR(say(&v, 254, "aa"), "");
    }
    free(sec);
    clarus_ltsc_free(c);
    clarus_ltsc_free(NULL);
}

/* ---- part 4: against a naive reader of the same rules ------------------------------------------- */

static uint32_t rng = 0x1234ABCDu;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static uint32_t below(uint32_t n) { return rnd() % n; }

enum { N_LIT, N_SET, N_ANY, N_EDGE };
enum { N_ONE, N_OPT, N_STAR, N_PLUS };
enum { N_ITEMS = 5, N_RULES = 14 };

typedef struct n_item {
    int      kind, quant;
    uint8_t  lit;
    unsigned members;           /* N_SET: bit 0..3 for a..d, bit 4 for the edge */
    bool     neg;
} n_item;

typedef struct n_rule {
    n_item  left[N_ITEMS], right[N_ITEMS];
    int     nleft, nright, nmatch, nout;
    uint8_t match[2], out[3];
} n_rule;

static n_rule rules[N_RULES];
static int    nrules;

static void gen_item(n_item *it)
{
    uint32_t k = below(10);

    it->kind = k < 4 ? N_LIT : k < 8 ? N_SET : k < 9 ? N_ANY : N_EDGE;
    it->lit = (uint8_t)('a' + below(4));
    it->members = 1 + below(31);
    it->neg = below(3) == 0;
    k = below(10);
    it->quant = k < 5 ? N_ONE : k < 7 ? N_OPT : k < 9 ? N_STAR : N_PLUS;
}

static void gen_rules(void)
{
    int i, j;

    nrules = 1 + (int)below(N_RULES);
    for (i = 0; i < nrules; i++) {
        n_rule *r = &rules[i];

        r->nleft = (int)below(N_ITEMS + 1) * (int)below(2);
        r->nright = (int)below(N_ITEMS + 1) * (int)below(2);
        for (j = 0; j < r->nleft; j++) gen_item(&r->left[j]);
        for (j = 0; j < r->nright; j++) gen_item(&r->right[j]);
        r->nmatch = 1 + (int)(below(4) == 0);
        for (j = 0; j < r->nmatch; j++) r->match[j] = (uint8_t)('a' + below(3));    /* d has no rule */
        r->nout = (int)below(4);
        for (j = 0; j < r->nout; j++) r->out[j] = (uint8_t)('A' + i);
    }
}

static void print_items(char *s, const n_item *it, int n)
{
    int i, b;

    for (i = 0; i < n; i++) {
        s += strlen(s);
        switch (it[i].kind) {
        case N_LIT:  *s++ = (char)it[i].lit; break;
        case N_ANY:  *s++ = '.'; break;
        case N_EDGE: *s++ = '#'; break;
        default:
            *s++ = '[';
            if (it[i].neg) *s++ = '^';
            for (b = 0; b < 4; b++) if ((it[i].members >> b) & 1u) *s++ = (char)('a' + b);
            if ((it[i].members >> 4) & 1u) *s++ = '#';
            *s++ = ']';
            break;
        }
        if (it[i].quant != N_ONE) *s++ = "?*+"[it[i].quant - 1];
        *s = 0;
    }
}

/* The rules in the notation of a rules file. */
static void print_rules(char *text)
{
    int i;

    strcpy(text, "set\tr\n");
    for (i = 0; i < nrules; i++) {
        const n_rule *r = &rules[i];
        char         *s = text + strlen(text);

        strcpy(s, "rule\t");
        print_items(s, r->left, r->nleft);
        s += strlen(s);
        *s++ = '\t';
        memcpy(s, r->match, (size_t)r->nmatch); s += r->nmatch;
        *s++ = '\t';
        *s = 0;
        print_items(s, r->right, r->nright);
        s += strlen(s);
        *s++ = '\t';
        memcpy(s, r->out, (size_t)r->nout); s += r->nout;
        *s++ = '\n';
        *s = 0;
    }
}

/* The symbol at a place of the word: a byte, 256 at either edge, -1 beyond. */
static int n_sym(const uint8_t *in, int n, int at)
{
    if (at >= 0 && at < n) return in[at];
    return at == -1 || at == n ? 256 : -1;
}

static bool n_takes(const n_item *it, int sym)
{
    bool in;

    if (sym < 0) return false;
    switch (it->kind) {
    case N_LIT:  return sym == it->lit;
    case N_ANY:  return sym < 256;
    case N_EDGE: return sym == 256;
    default:
        in = sym == 256 ? ((it->members >> 4) & 1u) != 0
           : sym >= 'a' && sym <= 'd' ? ((it->members >> (sym - 'a')) & 1u) != 0 : false;
        return it->neg ? !in : in;
    }
}

/* Can items idx, idx + step, ... (to `end`, exclusive) be read from place `at` on, moving by
   dir? Every way of reading them is tried. `more` says item idx has been taken at least once
   already and may be taken again or left. */
static bool n_read(const n_item *it, int idx, int end, int step, const uint8_t *in, int n, int at,
                   int dir, bool more)
{
    bool takes;

    if (idx == end) return true;
    takes = n_takes(&it[idx], n_sym(in, n, at));
    if (more || it[idx].quant == N_STAR)
        return n_read(it, idx + step, end, step, in, n, at, dir, false)
            || (takes && n_read(it, idx, end, step, in, n, at + dir, dir, true));
    switch (it[idx].quant) {
    case N_ONE:  return takes && n_read(it, idx + step, end, step, in, n, at + dir, dir, false);
    case N_OPT:  return (takes && n_read(it, idx + step, end, step, in, n, at + dir, dir, false))
                     || n_read(it, idx + step, end, step, in, n, at, dir, false);
    default:     return takes && n_read(it, idx, end, step, in, n, at + dir, dir, true);    /* N_PLUS */
    }
}

/* The naive interpreter: what the rules write for the word; *unread and *applied as clarus_lts_info. */
static size_t n_run(const uint8_t *in, int n, uint8_t *out, int *applied, int *unread)
{
    size_t no = 0;
    int    at = 0, i;

    *applied = *unread = 0;
    while (at < n) {
        for (i = 0; i < nrules; i++) {
            const n_rule *r = &rules[i];

            if (r->nmatch > n - at || memcmp(in + at, r->match, (size_t)r->nmatch) != 0) continue;
            /* The left context is read leftwards: its last item first. */
            if (!n_read(r->left, r->nleft - 1, -1, -1, in, n, at - 1, -1, false)) continue;
            if (!n_read(r->right, 0, r->nright, +1, in, n, at + r->nmatch, +1, false)) continue;
            memcpy(out + no, r->out, (size_t)r->nout);
            no += (size_t)r->nout;
            at += r->nmatch;
            (*applied)++;
            break;
        }
        if (i == nrules) { (*unread)++; at++; }
    }
    return no;
}

static void part_naive(void)
{
    static char text[N_RULES * 128 + 16];
    long        words = 0, written = 0, starred = 0;
    int         round;

    for (round = 0; round < 400; round++) {
        clarus_lt_view v;
        clarus_lt_sink sink = { cap_emit, NULL, &cap };
        size_t      size;
        uint8_t    *sec;
        int         w;

        gen_rules();
        print_rules(text);
        sec = compile(text, &size);
        if (sec == NULL || clarus_lt_open(&v, sec, size) != 0 || clarus_lt_validate(&v) != 0) {
            clarus_test_failures++;
            fprintf(stderr, "these rules did not compile to a section that validates:\n%s", text);
            free(sec);
            return;
        }
        if (strchr(text, '*') != NULL || strchr(text, '+') != NULL) starred++;
        for (w = 0; w < 150; w++) {
            uint8_t in[12], want[64];
            int     n = (int)below(sizeof in + 1), i, applied, unread;
            size_t  nwant;

            for (i = 0; i < n; i++) in[i] = (uint8_t)('a' + below(4));
            nwant = n_run(in, n, want, &applied, &unread);
            memset(&cap, 0, sizeof cap);
            /* The default budget: a word this short is never refused under it. */
            if (clarus_lt_exec(&v, 0, in, (size_t)n, 0, &sink, &info) != 0
                || cap.n != nwant || memcmp(cap.out, want, nwant) != 0
                || (int)info.applied != applied || (int)info.unread != unread
                || info.steps > clarus_lt_budget(&v, 0, (size_t)n)) {
                clarus_test_failures++;
                fprintf(stderr, "the word \"%.*s\" is read otherwise than the rules say:\n%s", n, (const char *)in, text);
                free(sec);
                return;
            }
            clarus_test_checks++;
            words++;
            written += (long)nwant;
        }
        free(sec);
    }
    CHECK(written > words / 4);                 /* the rules did apply */
    CHECK(starred > 100);                       /* and many had contexts that run on */
    printf("%ld words read as a naive reader of the same rules reads them\n", words);
}

static uint8_t *compile_v2(const char *text, size_t *size)
{
    clarus_ltsc *c = clarus_ltsc_new();
    uint8_t  *sec = NULL;
    uint32_t  no = 0;
    int       rc;

    *size = 0;
    if (c == NULL) return NULL;
    rc = clarus_ltsc_text(c, (const uint8_t *)text, strlen(text), &no, err, sizeof err);
    if (rc != 0) fprintf(stderr, "line %u: %s\n", (unsigned)no, err);
    else {
        rc = clarus_ltsc_finish_v2(c, &sec, size, err, sizeof err);
        if (rc != 0) fprintf(stderr, "finish_v2: %s\n", err);
    }
    clarus_ltsc_free(c);
    return sec;
}

static void part_v2(void)
{
    clarus_lt_view v1, v2;
    size_t         s1 = 0, s2 = 0;
    uint8_t       *b1 = compile(toy, &s1);
    uint8_t       *b2 = compile_v2(toy, &s2);
    static const char *const words[] = {
        "chic", "cent", "knot", "akne", "rose", "make", "nation", "yes", "my",
        "tly", "tye", "aye", "ball", "balk", "", "xaxqe", "CH"
    };
    static const char *const words1[] = {
        "a", "e", "#b.", "ab", "aba", "abaa", "abca", "b", "bb", "Acbb", "-c", "Aca", "c?*"
    };

    CHECK(b1 != NULL && b2 != NULL && s2 < s1);
    if (b1 == NULL || b2 == NULL) { free(b1); free(b2); return; }
    CHECK_EQ(clarus_lt_open(&v1, b1, s1), 0);
    CHECK_EQ(clarus_lt_open(&v2, b2, s2), 0);
    CHECK_EQ(v2.version, CLARUS_LT_VERSION_V2);
    CHECK_EQ(clarus_lt_validate(&v2), 0);
    for (size_t i = 0; i < CLARUS_COUNT(words); i++) {
        char got1[1024];
        clarus_lts_info info1;

        strcpy(got1, say(&v1, 0, words[i]));
        info1 = info;
        CHECK_STR(say(&v2, 0, words[i]), got1);
        CHECK_EQ(info.steps, info1.steps);
        CHECK_EQ(info.applied, info1.applied);
        CHECK_EQ(info.unread, info1.unread);
    }
    for (size_t i = 0; i < CLARUS_COUNT(words1); i++) {
        char got1[1024];
        clarus_lts_info info1;

        strcpy(got1, say(&v1, 1, words1[i]));
        info1 = info;
        CHECK_STR(say(&v2, 1, words1[i]), got1);
        CHECK_EQ(info.steps, info1.steps);
    }
    free(b1);
    free(b2);

    /* Fuzz 100 random rule sets against the naive reader in version 2 too. */
    {
        static char text[N_RULES * 128 + 16];

        for (int round = 0; round < 100; round++) {
            clarus_lt_view v;
            clarus_lt_sink sink = { cap_emit, NULL, &cap };
            size_t         size = 0;
            uint8_t       *sec;

            gen_rules();
            print_rules(text);
            sec = compile_v2(text, &size);
            CHECK(sec != NULL && clarus_lt_open(&v, sec, size) == 0 && clarus_lt_validate(&v) == 0);
            if (sec == NULL) return;
            for (int w = 0; w < 50; w++) {
                uint8_t in[12], want[64];
                int     n = (int)below(sizeof in + 1), applied, unread;
                size_t  nwant;

                for (int i = 0; i < n; i++) in[i] = (uint8_t)('a' + below(4));
                nwant = n_run(in, n, want, &applied, &unread);
                memset(&cap, 0, sizeof cap);
                CHECK_EQ(clarus_lt_exec(&v, 0, in, (size_t)n, 0, &sink, &info), 0);
                CHECK(cap.n == nwant && memcmp(cap.out, want, nwant) == 0);
                CHECK_EQ((int)info.applied, applied);
                CHECK_EQ((int)info.unread, unread);
            }
            free(sec);
        }
    }
}

int main(void)
{
    part_toy();
    part_layout();
    part_refusals();
    part_naive();
    part_v2();
    return clarus_test_end();
}
