/*
 * t_lex_lookup -- the lexicon's lookup against a naive one, on a generated lexicon.
 *
 * Several thousand entries are made from a seed: words that share beginnings, words that are the
 * beginning of other words, words of one byte and of 255, bytes above 0x7F, words with many
 * pronunciations, entries said twice. They go through the lexicon's compiler
 * (tools/datac/kind_lexicon.c, included here, since that is the only writer of the section) and
 * the section is then asked about every word that went in and as many that did not, and every
 * answer is held to a linear search of the list the test kept. A third part damages the section
 * a byte at a time and requires an answer or CLARUS_E_DATA, never a read outside the section: the
 * copy asked is exactly as long as the section, so the address sanitiser sees one.
 *
 * The section is read through text/lex_int.h, which needs no pack: the functions of text/lex.h
 * over a pack are t_lex_api's.
 */
#include <stdlib.h>

#include "test.h"
#include "text/lex_int.h"

#include "../../tools/datac/kind_lexicon.c"

/* ---- a generator with a seed ------------------------------------------------------------------- */

static uint32_t rng = 0x9E3779B9u;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static uint32_t below(uint32_t n) { return rnd() % n; }

enum { NGEN = 6000, PRON_CAP = CLARUS_LX_PRON_MAX };

typedef struct gen_entry {
    uint8_t  word[CLARUS_LX_WORD_MAX + 1];
    uint8_t *pron;
    uint32_t wn, pn, tag;
} gen_entry;

static gen_entry G[NGEN];
static uint32_t  ngen;

/* A word from one of five moulds. */
static uint32_t gen_word(uint8_t *w)
{
    uint32_t n, i, kind = below(100);

    if (kind < 40) {                            /* short, three letters: many are said again */
        n = 1 + below(6);
        for (i = 0; i < n; i++) w[i] = (uint8_t)('a' + below(3));
    } else if (kind < 70) {
        n = 1 + below(12);
        for (i = 0; i < n; i++) w[i] = (uint8_t)('a' + below(26));
    } else if (kind < 85) {                     /* any byte a word may hold */
        n = 1 + below(20);
        for (i = 0; i < n; i++) {
            do w[i] = (uint8_t)(0x21 + below(0xDF)); while (w[i] == 0x7F);
        }
    } else if (kind < 95 && ngen != 0) {        /* a word already there, longer or shorter by one */
        const gen_entry *e = &G[below(ngen)];

        n = e->wn;
        memcpy(w, e->word, n);
        if (below(2) == 0 && n > 1) n--;
        else if (n < CLARUS_LX_WORD_MAX) w[n++] = (uint8_t)('a' + below(3));
    } else {
        n = 200 + below(56);
        for (i = 0; i < n; i++) w[i] = (uint8_t)('a' + below(2));
    }
    return n;
}

static void gen_all(void)
{
    static const char sym[] = ".012abdEIRx'?@";

    for (ngen = 0; ngen < NGEN; ngen++) {
        gen_entry *e = &G[ngen];
        uint32_t   i;

        if (ngen > 10 && below(20) == 0) {      /* said twice, word for word */
            const gen_entry *o = &G[below(ngen)];

            *e = *o;
            e->pron = malloc(o->pn);
            memcpy(e->pron, o->pron, o->pn);
            continue;
        }
        e->wn = gen_word(e->word);
        e->pn = below(100) == 0 ? PRON_CAP : 1 + below(30);
        e->pron = malloc(e->pn);
        for (i = 0; i < e->pn; i++) e->pron[i] = (uint8_t)sym[below(sizeof sym - 1)];
        e->tag = below(4) != 0 ? 0 : below(8) == 0 ? CLARUS_LX_TAG_MAX : below(6);
    }
}

/* ---- the naive lexicon: the list, searched from its start ---------------------------------------- */

static bool same_word(const gen_entry *e, const uint8_t *w, size_t n)
{
    return e->wn == n && memcmp(e->word, w, n) == 0;
}

/* The word's entries in the order they were given, one said twice counting once: how many there
   are, and the first CLARUS_LX_VARIANTS_MAX + 1 of them in list (the generator makes no word with
   more, and compare() says so if it ever does). */
static int naive_find(const uint8_t *w, size_t n, const gen_entry **list)
{
    int      count = 0, k;
    uint32_t i;

    for (i = 0; i < ngen; i++) {
        if (!same_word(&G[i], w, n)) continue;
        for (k = 0; k < count; k++)
            if (list[k]->tag == G[i].tag && list[k]->pn == G[i].pn
                && memcmp(list[k]->pron, G[i].pron, G[i].pn) == 0) break;
        if (k < count) continue;
        if (count > CLARUS_LX_VARIANTS_MAX) return count;
        list[count++] = &G[i];
    }
    return count;
}

/* ---- the comparison ------------------------------------------------------------------------------ */

static long probes, hits;

/* Everything the section says about the word, held to the list. */
static void compare(const clarus_lx_view *v, const uint8_t *w, size_t n)
{
    const gen_entry *list[CLARUS_LX_VARIANTS_MAX + 1];
    clarus_lx_hit       hit;
    int              want = naive_find(w, n, list);
    int              got = clarus_lx_find(v, w, n, 0, NULL);
    int              k;

    probes++;
    if (got != want || want > CLARUS_LX_VARIANTS_MAX) {
        CHECK_EQ(got, want);
        CHECK(want <= CLARUS_LX_VARIANTS_MAX);
        return;
    }
    if (want == 0) {
        CHECK_EQ(clarus_lx_find(v, w, n, 0, &hit), 0);
        CHECK_EQ(clarus_lx_find(v, w, n, 7, &hit), 0);
        return;
    }
    hits++;
    for (k = 0; k < want; k++) {
        const gen_entry *e = list[k];

        CHECK_EQ(clarus_lx_find(v, w, n, k, &hit), want);
        if (hit.plen != e->pn || hit.tag != e->tag || memcmp(hit.pron, e->pron, e->pn) != 0) {
            clarus_test_failures++;
            fprintf(stderr, "entry %d of a word of %u bytes is not the entry given\n", k, (unsigned)n);
            return;
        }
        clarus_test_checks++;
    }
    CHECK_EQ(clarus_lx_find(v, w, n, want, &hit), CLARUS_E_ARG);
    CHECK_EQ(clarus_lx_find(v, w, n, -1, &hit), CLARUS_E_ARG);
}

int main(void)
{
    clarus_lexc     *c = clarus_lexc_new();
    clarus_lexc_opts cited = { true, NULL, NULL };
    clarus_lexc_stat stat;
    clarus_lx_view   v;
    uint8_t      *sec = NULL;
    size_t        size = 0;
    char          err[160];
    uint32_t      i, dups = 0, words = 0;

    CHECK(c != NULL);
    if (c == NULL) return clarus_test_end();
    gen_all();

    /* In: a third as lines of a file whose entries need no citation, a third as lines of one
       whose entries do, a third (and every word a line could not carry) straight to the compiler. */
    for (i = 0; i < ngen; i++) {
        const gen_entry *e = &G[i];
        static uint8_t   line[CLARUS_LX_WORD_MAX + PRON_CAP + 64];
        size_t           n = 0;
        int              rc, how = (int)(i % 3);

        if (e->word[0] == '#' || how == 2) {
            rc = clarus_lexc_add(c, e->word, e->wn, e->pron, e->pn, e->tag, err, sizeof err);
        } else {
            memcpy(line, e->word, e->wn); n = e->wn;
            line[n++] = '\t';
            memcpy(line + n, e->pron, e->pn); n += e->pn;
            if (e->tag != 0 || below(5) == 0) n += (size_t)sprintf((char *)line + n, "\t%u", (unsigned)e->tag);
            if (how == 1) n += (size_t)sprintf((char *)line + n, "\tcite:a book");
            rc = clarus_lexc_line(c, how == 1 ? &cited : NULL, line, n, err, sizeof err);
        }
        if (rc != 0) {
            CHECK_EQ(rc, 0);
            fprintf(stderr, "entry %u refused: %s\n", (unsigned)i, err);
            return clarus_test_end();
        }
    }
    CHECK_EQ(clarus_lexc_finish(c, &sec, &size, &stat, err, sizeof err), 0);
    clarus_lexc_free(c);
    if (sec == NULL) return clarus_test_end();

    /* The section as a whole. */
    CHECK_EQ(clarus_lx_open(&v, sec, size), 0);
    CHECK_EQ(clarus_lx_validate(&v), 0);
    for (i = 0; i < ngen; i++) {
        {   /* is entry i the first of its word, and is it said before? */
            uint32_t j;
            bool     first = true, said = false;

            for (j = 0; j < i; j++) {
                if (!same_word(&G[j], G[i].word, G[i].wn)) continue;
                first = false;
                if (G[j].tag == G[i].tag && G[j].pn == G[i].pn && memcmp(G[j].pron, G[i].pron, G[i].pn) == 0)
                    said = true;
            }
            if (first) words++;
            if (said) dups++;
        }
    }
    CHECK_EQ(stat.nword, words);
    CHECK_EQ(stat.ndup, dups);
    CHECK_EQ(stat.nentry, ngen - dups);
    CHECK_EQ(v.nword, words);
    CHECK_EQ(v.nentry, ngen - dups);
    CHECK(dups > 100);                          /* the generator did say things twice */
    CHECK(words < ngen - dups);                 /* and some words have several entries */

    /* Its own order: every word once, ascending. */
    {
        const gen_entry *list[CLARUS_LX_VARIANTS_MAX + 1];
        const uint8_t   *prev = NULL, *w;
        uint32_t         prevn = 0, n, nvar;
        uint64_t         entries = 0;
        bool             ordered = true;

        for (i = 0; i < v.nword; i++) {
            if (clarus_lx_word(&v, i, &w, &n, &nvar) != 0) { ordered = false; break; }
            if (prev != NULL) {
                int cmp = memcmp(prev, w, prevn < n ? prevn : n);

                if (cmp > 0 || (cmp == 0 && prevn >= n)) ordered = false;
            }
            if ((int)nvar != naive_find(w, n, list)) ordered = false;
            entries += nvar;
            prev = w;
            prevn = n;
        }
        CHECK(ordered);
        CHECK_EQ(entries, v.nentry);
        CHECK_EQ(clarus_lx_word(&v, v.nword, &w, &n, &nvar), CLARUS_E_ARG);
    }

    /* Every word that went in. */
    for (i = 0; i < ngen; i++) compare(&v, G[i].word, G[i].wn);
    CHECK_EQ(hits, ngen);

    /* As many from the same moulds, most of which did not; and words one byte away from one
       that did. */
    for (i = 0; i < ngen; i++) {
        uint8_t  w[CLARUS_LX_WORD_MAX + 2];
        uint32_t n = gen_word(w);

        compare(&v, w, n);
        n = G[i].wn;
        memcpy(w, G[i].word, n);
        switch (below(4)) {
        case 0: w[n++] = (uint8_t)('a' + below(3)); break;      /* may be 256 bytes: no such word */
        case 1: n--; break;                                     /* may be empty */
        case 2: w[below(n)] ^= (uint8_t)(1u << below(8)); break;
        default: w[n - 1] = 0; break;                           /* a byte no word holds */
        }
        compare(&v, w, n);
    }
    CHECK(hits > (long)ngen && hits < probes);  /* both kinds of answer were seen */
    {
        static uint8_t big[4096];

        memset(big, 'a', sizeof big);
        CHECK_EQ(clarus_lx_find(&v, big, sizeof big, 0, NULL), 0);
        CHECK_EQ(clarus_lx_find(&v, big, 0, 0, NULL), 0);
        CHECK_EQ(clarus_lx_find(&v, NULL, 0, 0, NULL), 0);
        CHECK_EQ(clarus_lx_find(&v, NULL, 3, 0, NULL), CLARUS_E_ARG);
        CHECK_EQ(clarus_lx_find(NULL, big, 3, 0, NULL), CLARUS_E_ARG);
    }

    /* A lexicon with nothing in it is a lexicon. */
    {
        clarus_lexc   *c0 = clarus_lexc_new();
        uint8_t    *s0 = NULL;
        size_t      n0 = 0;
        clarus_lx_view v0;

        CHECK_EQ(clarus_lexc_finish(c0, &s0, &n0, &stat, err, sizeof err), 0);
        CHECK_EQ(n0, CLARUS_LX_HEADER);
        CHECK_EQ(stat.nword, 0);
        if (s0 != NULL) {
            CHECK_EQ(clarus_lx_open(&v0, s0, n0), 0);
            CHECK_EQ(clarus_lx_validate(&v0), 0);
            CHECK_EQ(clarus_lx_find(&v0, (const uint8_t *)"a", 1, 0, NULL), 0);
        }
        free(s0);
        clarus_lexc_free(c0);
    }

    /* What is not a lexicon is refused when it is opened. */
    {
        uint8_t head[CLARUS_LX_HEADER];

        CHECK_EQ(clarus_lx_open(&v, NULL, size), CLARUS_E_ARG);
        CHECK_EQ(clarus_lx_open(&v, sec, CLARUS_LX_HEADER - 1), CLARUS_E_DATA);
        CHECK_EQ(clarus_lx_open(&v, sec, size - 1), CLARUS_E_DATA);       /* cut short */
        memcpy(head, sec, sizeof head);
        head[0] = 'X';
        CHECK_EQ(clarus_lx_open(&v, head, sizeof head), CLARUS_E_DATA);   /* not the magic */
        memcpy(head, sec, sizeof head);
        head[4] = 2;
        CHECK_EQ(clarus_lx_open(&v, head, sizeof head), CLARUS_E_DATA);   /* a version of the future */
        memcpy(head, sec, sizeof head);
        clarus_ld_put32(head + 8, CLARUS_LX_HEADER);
        CHECK_EQ(clarus_lx_open(&v, head, sizeof head), CLARUS_E_DATA);   /* an index that cannot fit */
        CHECK_EQ(clarus_lx_open(&v, sec, size + 5), 0);                /* padding after it is no harm */
        CHECK_EQ(clarus_lx_validate(&v), 0);
    }

    /* Damage: one byte changed at a time, in a copy with nothing behind it. Whatever is asked is
       answered with a count or with CLARUS_E_DATA, and what a hit points at lies inside the copy. */
    {
        uint8_t *bad = malloc(size);
        long     refused = 0, answered = 0, caught = 0;
        uint32_t round;
        volatile unsigned sum = 0;

        CHECK(bad != NULL);
        for (round = 0; bad != NULL && round < 4000; round++) {
            clarus_lx_view bv;
            uint32_t    where, k;
            bool        fine = true;

            memcpy(bad, sec, size);
            /* Half the time in the header and the index, where a byte does most harm. */
            where = below(2) == 0 ? below(CLARUS_LX_HEADER + 4 * stat.nword) : below((uint32_t)size);
            bad[where] ^= (uint8_t)(1u << below(8));
            if (clarus_lx_open(&bv, bad, size) != 0) { refused++; continue; }
            if (clarus_lx_validate(&bv) != 0) caught++;
            for (k = 0; k < 40; k++) {
                const gen_entry *e = &G[below(ngen)];
                clarus_lx_hit       hit;
                int              rc = clarus_lx_find(&bv, e->word, e->wn, 0, &hit);

                if (rc > 0) {
                    uint32_t b;

                    for (b = 0; b < hit.plen; b++) sum += hit.pron[b];
                    answered++;
                } else if (rc != 0 && rc != CLARUS_E_DATA) {
                    fine = false;
                }
            }
            if (!fine) { CHECK(fine); break; }
        }
        CHECK(refused > 0);
        CHECK(caught > 0);
        CHECK(answered > 0);
        (void)sum;
        free(bad);
    }

    for (i = 0; i < ngen; i++) free(G[i].pron);
    free(sec);
    printf("%ld words asked, %ld of them there\n", probes, hits);
    return clarus_test_end();
}
