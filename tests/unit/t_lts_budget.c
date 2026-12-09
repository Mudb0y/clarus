/*
 * t_lts_budget -- the letter-to-sound interpreter on hostile input: the step budget holds, and
 * what does not fit it is answered with CLARUS_E_LIMIT.
 *
 * "Hostile" is taken four ways. A word made to cost the square of its length (every letter's
 * rule has a context that runs to the end of the word): refused under the default budget, read
 * under a budget of exactly what it costs, refused under one step less, and the cost is the
 * number worked out by hand. A rule whose context is thirty items that all repeat, which costs a
 * reader that goes back over the word more steps than there is time for and costs this one a
 * step a letter. Rule sets and words made from a seed, the words of any bytes: for every one the
 * run under a budget takes exactly that many steps and no more, writes the beginning of what
 * the unbounded run writes, and a word of at most 64 letters is never refused by default. And
 * sections damaged a byte at a time, which are answered with a result, CLARUS_E_LIMIT or
 * CLARUS_E_DATA, within the budget, and never with a read outside the section (the copy run is
 * exactly as long as the section, for the address sanitiser's sake).
 *
 * The time limit of the test runner is the last check: an interpreter that did not stop would
 * fail it.
 */
#include <stdlib.h>

#include "test.h"
#include "text/lex_int.h"

#include "../../tools/datac/kind_lts.c"

static char err[200];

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

/* A sink that keeps the first bytes written and counts them all. */
typedef struct capture {
    uint8_t out[4096];
    size_t  n;
} capture;

static int cap_emit(void *ctx, const uint8_t *bytes, size_t n)
{
    capture *c = ctx;
    size_t   room = c->n < sizeof c->out ? sizeof c->out - c->n : 0;

    memcpy(c->out + (c->n < sizeof c->out ? c->n : 0), bytes, n < room ? n : room);
    c->n += n;
    return 0;
}

static capture cap;

static int run(const clarus_lt_view *v, const uint8_t *word, size_t n, uint32_t budget, clarus_lts_info *info)
{
    clarus_lt_sink sink = { cap_emit, NULL, &cap };

    cap.n = 0;
    return clarus_lt_exec(v, 0, word, n, budget, &sink, info);
}

/* ---- part 1: a word that costs the square of its length ----------------------------------------- */

static void part_square(void)
{
    enum { N = 3000 };
    static const char rules[] =
        "set\tq\n"
        "rule\t\ta\ta*b\tX\n"       /* a, then any number of a, then b: on a word of nothing but a
                                       the context is read to the word's end and fails */
        "rule\t\ta\t\ty\n";
    static uint8_t word[N];
    clarus_lt_view    v;
    clarus_lts_info   info;
    size_t         size;
    uint8_t       *sec = compile(rules, &size);
    uint32_t       cost, dflt;

    CHECK(sec != NULL);
    if (sec == NULL) return;
    CHECK_EQ(clarus_lt_open(&v, sec, size), 0);
    memset(word, 'a', N);

    /* By hand: at the letter at p, the place, the first rule tried, the N-1-p letters after it and
       the edge read, the second rule tried: 3 + N - p steps. Over the word 3N + N(N+1)/2. */
    cost = 3u * N + (uint32_t)N * (N + 1) / 2;
    CHECK_EQ(run(&v, word, N, UINT32_MAX, &info), 0);
    CHECK_EQ(info.steps, cost);
    CHECK_EQ(info.applied, N);
    CHECK_EQ(cap.n, N);

    /* The default budget is a figure a letter, so it is far below that: refused, having taken
       every step of the budget and not one more. */
    dflt = clarus_lt_budget(&v, 0, N);
    CHECK(dflt < cost / 10);
    CHECK_EQ(run(&v, word, N, 0, &info), CLARUS_E_LIMIT);
    CHECK_EQ(info.steps, dflt);
    CHECK(info.applied > 0 && info.applied < N);

    /* A budget of what it costs is enough; one step less is not. */
    CHECK_EQ(run(&v, word, N, cost, &info), 0);
    CHECK_EQ(info.steps, cost);
    CHECK_EQ(run(&v, word, N, cost - 1, &info), CLARUS_E_LIMIT);
    CHECK_EQ(info.steps, cost - 1);
    CHECK_EQ(run(&v, word, N, 1, &info), CLARUS_E_LIMIT);
    CHECK_EQ(info.steps, 1);
    CHECK_EQ(info.applied, 0);
    CHECK_EQ(cap.n, 0);

    /* The same word cut to 64 letters is a word like any other: never refused by default. */
    CHECK_EQ(run(&v, word, CLARUS_LT_FREE_LEN, 0, &info), 0);
    CHECK_EQ(info.steps, 3u * CLARUS_LT_FREE_LEN + CLARUS_LT_FREE_LEN * (CLARUS_LT_FREE_LEN + 1) / 2);
    CHECK(info.steps <= clarus_lt_budget(&v, 0, CLARUS_LT_FREE_LEN));

    /* With the b at its end the context does match, every time, at the same cost less the
       second rule: still the square, still refused by default. */
    word[N - 1] = 'b';
    CHECK_EQ(run(&v, word, N, 0, &info), CLARUS_E_LIMIT);
    CHECK_EQ(info.steps, dflt);
    free(sec);
}

/* ---- part 2: thirty items that all repeat ---------------------------------------------------------- */

static void part_repeats(void)
{
    enum { N = 60 };
    static char    rules[400];
    static uint8_t word[N];
    clarus_lt_view    v;
    clarus_lts_info   info;
    size_t         size;
    uint8_t       *sec;
    int            i;

    /* Left and right: a*a*...a* (thirty times) and then a b that never comes. A reader that tries
       every way of sharing sixty a's among thirty items does not finish; this one keeps the set
       of items it can be at and reads each letter once. */
    strcpy(rules, "set\tr\nrule\tb");
    for (i = 0; i < 30; i++) strcat(rules, "a*");
    strcat(rules, "\ta\t");
    for (i = 0; i < 15; i++) strcat(rules, "a*[ab]*");
    strcat(rules, "c\tX\nrule\t\ta\t\ty\n");
    sec = compile(rules, &size);
    CHECK(sec != NULL);
    if (sec == NULL) return;
    CHECK_EQ(clarus_lt_open(&v, sec, size), 0);
    memset(word, 'a', N);

    /* By hand: at the letter at p, the place, the rule tried, the p letters before it and the edge
       read leftwards and the context failing there (no b), the second rule tried: 4 + p steps.
       The right context is never reached. */
    CHECK_EQ(run(&v, word, N, 0, &info), 0);
    CHECK_EQ(info.steps, 4u * N + (uint32_t)N * (N - 1) / 2);
    CHECK_EQ(info.applied, N);

    /* With the b there the left context is read and the right one runs to the far edge. */
    word[0] = 'b';
    CHECK_EQ(run(&v, word, N, 0, &info), 0);
    CHECK_EQ(info.applied, N - 1);
    CHECK_EQ(info.unread, 1);
    /* the place of b; then for p = 1..N-1: the place, the rule, p letters to the b (the context
       is satisfied there, not at the edge), N-1-p letters and the edge rightwards, the second
       rule: 1 + (N-1) * (3 + N) steps. */
    CHECK_EQ(info.steps, 1u + (uint32_t)(N - 1) * (3 + N));
    free(sec);
}

/* ---- part 3: rule sets and words from a seed ------------------------------------------------------ */

static uint32_t rng = 0xC0FFEE11u;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static uint32_t below(uint32_t n) { return rnd() % n; }

/* One byte as a rules file writes it: a letter, or \xHH for anything. */
static void put_byte(char *s, bool any)
{
    if (any && below(5) == 0) sprintf(s + strlen(s), "\\x%02X", (unsigned)below(256));
    else                      sprintf(s + strlen(s), "%c", (int)('a' + below(3)));
}

/* A context of up to six items; one in three also ranges as far as the word goes, looking for its
   edge or for a letter no word here has: that is what makes a long word dear. */
static void put_context(char *s, bool left)
{
    int  n = (int)below(7) * (int)below(2), i, k;
    bool far = below(3) == 0, edge = below(2) == 0;

    if (far && left) strcat(s, edge ? "#.*" : "z.*");
    for (i = 0; i < n; i++) {
        switch (below(8)) {
        case 0:  strcat(s, "."); break;
        case 1:  strcat(s, "#"); break;
        case 2: case 3:
            strcat(s, below(2) ? "[^" : "[");
            for (k = 1 + (int)below(3); k > 0; k--) put_byte(s, true);
            if (below(4) == 0) strcat(s, "#");
            strcat(s, "]");
            break;
        default: put_byte(s, true); break;
        }
        switch (below(6)) {
        case 0:         strcat(s, "?"); break;
        case 1: case 2: strcat(s, "*"); break;
        case 3:         strcat(s, "+"); break;
        default:        break;
        }
    }
    if (far && !left) strcat(s, edge ? ".*#" : ".*z");
}

/* A rule set of up to twenty rules, most with contexts, many of which run on. */
static void put_rules(char *s)
{
    int n = 1 + (int)below(20), i, k;

    strcpy(s, "set\tr\n");
    for (i = 0; i < n; i++) {
        strcat(s, "rule\t");
        put_context(s, true);
        strcat(s, "\t");
        for (k = 1 + (int)(below(4) == 0); k > 0; k--) put_byte(s, below(8) == 0);
        strcat(s, "\t");
        put_context(s, false);
        strcat(s, "\t");
        for (k = (int)below(3); k > 0; k--) sprintf(s + strlen(s), "%c", (int)('A' + i));
        strcat(s, "\n");
    }
}

/* A word: mostly the letters the rules are about, sometimes any byte at all. */
static size_t put_word(uint8_t *w, size_t max)
{
    size_t   n = below(4) == 0 ? below((uint32_t)max + 1) : below(65), i;
    uint32_t any = below(3) == 0 ? 2 : 50;

    if (n > max) n = max;
    for (i = 0; i < n; i++) w[i] = below(any) == 0 ? (uint8_t)below(256) : (uint8_t)('a' + below(3));
    return n;
}

static void part_seeded(void)
{
    enum { WORD_MAX = 600 };
    static char    rules[20 * 256 + 16];
    static uint8_t word[WORD_MAX], whole[sizeof cap.out];
    long           words = 0, refused = 0, longest = 0;
    int            round;

    for (round = 0; round < 60; round++) {
        clarus_lt_view v;
        size_t      size;
        uint8_t    *sec;
        int         w;

        put_rules(rules);
        sec = compile(rules, &size);
        if (sec == NULL || clarus_lt_open(&v, sec, size) != 0 || clarus_lt_validate(&v) != 0) {
            clarus_test_failures++;
            fprintf(stderr, "these rules did not compile to a section that validates:\n%s", rules);
            free(sec);
            return;
        }
        for (w = 0; w < 40; w++) {
            clarus_lts_info all, part;
            size_t       n = put_word(word, WORD_MAX), nwhole;
            uint32_t     dflt = clarus_lt_budget(&v, 0, n), b[4];
            int          rc, k;
            bool         ok = true;

            /* Unbounded, as far as a budget can be: this is what the word costs and what it reads as. */
            rc = run(&v, word, n, UINT32_MAX, &all);
            ok = ok && rc == 0 && all.applied + all.unread <= n && cap.n <= sizeof whole;
            nwhole = cap.n;
            memcpy(whole, cap.out, nwhole < sizeof whole ? nwhole : sizeof whole);

            /* By default: read if it fits the default budget, refused at exactly the budget if not;
               and a word of at most 64 letters always fits. */
            rc = run(&v, word, n, 0, &part);
            if (all.steps <= dflt) ok = ok && rc == 0 && part.steps == all.steps && cap.n == nwhole;
            else                   ok = ok && rc == CLARUS_E_LIMIT && part.steps == dflt;
            if (n <= CLARUS_LT_FREE_LEN) ok = ok && rc == 0;
            if (rc == CLARUS_E_LIMIT) refused++;

            /* Under any budget: exactly that many steps and CLARUS_E_LIMIT if it is too small, the
               whole run if it is not; what was written is the beginning of what the whole run
               writes. */
            b[0] = 1;
            b[1] = all.steps > 1 ? 1 + below(all.steps) : 1;
            b[2] = all.steps > 1 ? all.steps - 1 : 1;
            b[3] = all.steps > 0 ? all.steps : 1;
            for (k = 0; k < 4 && n != 0; k++) {
                rc = run(&v, word, n, b[k], &part);
                if (b[k] < all.steps) ok = ok && rc == CLARUS_E_LIMIT && part.steps == b[k];
                else                  ok = ok && rc == 0 && part.steps == all.steps && cap.n == nwhole;
                ok = ok && cap.n <= nwhole && memcmp(cap.out, whole, cap.n < sizeof whole ? cap.n : sizeof whole) == 0;
            }
            if (!ok) {
                clarus_test_failures++;
                fprintf(stderr, "a word of %u bytes breaks the budget's promise under these rules:\n%s",
                        (unsigned)n, rules);
                free(sec);
                return;
            }
            clarus_test_checks++;
            words++;
            if ((long)all.steps > longest) longest = (long)all.steps;
        }
        free(sec);
    }
    CHECK(refused >= 10);                       /* the default budget did refuse long words */
    CHECK(longest > 100000);                    /* and some words were dear */
    printf("%ld words under budgets, %ld refused by default, the dearest %ld steps\n", words, refused, longest);
}

/* ---- part 4: damaged sections ------------------------------------------------------------------------ */

static void part_damage(void)
{
    static const char rules[] =
        "class\tV\taeiou\n"
        "set\tone\n"
        "rule\t<V>+\tb\t[^ab]*#\tB\n"
        "rule\t#\tb\ta?b*\tP\n"
        "rule\t\tb\t\tb\n"
        "rule\t.\ta\t<^V>\tA\n"
        "rule\t\ta\t\ta\n"
        "rule\tab*\tc\t.+\tC\n"
        "set\ttwo\n"
        "rule\t\tab\t[bc#]\tZ\n";
    static const char *const words[] = { "abcabcabc", "bbbbabbbb", "aaaaaaaaaaaaaaaaaaaaaaab", "cab", "b", "\xFF" "ab\x00" "c" };
    clarus_lt_view v;
    size_t      size;
    uint8_t    *sec = compile(rules, &size), *bad;
    long        refused = 0, damaged = 0, limited = 0, read = 0;
    uint32_t    round;

    CHECK(sec != NULL);
    if (sec == NULL) return;
    CHECK_EQ(clarus_lt_open(&v, sec, size), 0);
    CHECK_EQ(clarus_lt_validate(&v), 0);
    bad = malloc(size);
    CHECK(bad != NULL);
    for (round = 0; bad != NULL && round < 6000; round++) {
        clarus_lt_view  bv;
        clarus_lt_sink  sink = { cap_emit, NULL, &cap };
        clarus_lts_info info;
        uint32_t     where, k, set;
        bool         ok = true;

        memcpy(bad, sec, size);
        /* The header; the list offsets of the letters the words use; the classes and the rules. */
        switch (below(4)) {
        case 0:  where = below(CLARUS_LT_HEADER); break;
        case 1:  where = CLARUS_LT_HEADER + below(2) * CLARUS_LT_SET_SIZE + 16 + below(8); break;
        case 2:  where = CLARUS_LT_HEADER + below(2) * CLARUS_LT_SET_SIZE + CLARUS_LT_SET_GROUPS + 4 * ('a' + below(3)) + below(4); break;
        default: where = CLARUS_LT_HEADER + 2 * CLARUS_LT_SET_SIZE + below((uint32_t)size - CLARUS_LT_HEADER - 2 * CLARUS_LT_SET_SIZE); break;
        }
        if (below(3) == 0) bad[where] = (uint8_t)below(256);
        else               bad[where] ^= (uint8_t)(1u << below(8));
        if (clarus_lt_open(&bv, bad, size) != 0) { refused++; continue; }
        if (clarus_lt_validate(&bv) != 0) damaged++;
        for (set = 0; set < 2; set++) {
            for (k = 0; k < CLARUS_COUNT(words); k++) {
                size_t n = k == CLARUS_COUNT(words) - 1 ? 5 : strlen(words[k]);
                int    rc;

                /* Under a budget of its own: a result, a refusal or the damage found, within it. */
                cap.n = 0;
                rc = clarus_lt_exec(&bv, set, (const uint8_t *)words[k], n, 300, &sink, &info);
                ok = ok && (rc == 0 || rc == CLARUS_E_LIMIT || rc == CLARUS_E_DATA) && info.steps <= 300;
                if (rc == CLARUS_E_LIMIT) limited++;
                if (rc == 0) read++;
                /* Under the default, whatever the damage made of the set's figure: it ends. */
                cap.n = 0;
                rc = clarus_lt_exec(&bv, set, (const uint8_t *)words[k], n, 0, &sink, &info);
                ok = ok && (rc == 0 || rc == CLARUS_E_LIMIT || rc == CLARUS_E_DATA) && info.steps <= CLARUS_LTS_BUDGET_CEIL;
            }
        }
        if (!ok) { CHECK(ok); break; }
    }
    CHECK(refused > 0);
    CHECK(damaged > 0);
    CHECK(read > 0);
    (void)limited;
    free(bad);
    free(sec);
}

int main(void)
{
    part_square();
    part_repeats();
    part_seeded();
    part_damage();
    return clarus_test_end();
}
