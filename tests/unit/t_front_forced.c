/*
 * tests/unit/t_front_forced.c -- the forced close of an over-long unit (N, the read length of the
 * tokens worked on, and U, the written length of those waiting; five hundred taken in, then two
 * in hand; the end of committed input; the pause mode's annotation), with reading and expansion
 * interleaved. Every row of tests/vectors/front/forced-close.tsv is run through clarus_input_text
 * and clarus_front_words with a fixture expand hook (numbers read as English, other tokens assigned
 * synthetic readings declared in each row).
 */
#include <stdlib.h>

#include "t_front_fix.h"
#include "text/annot.h"

/* How the fixture reads a token: a word, a letter said by its name, or a mark kept. */
static int fx_expand(clarus_front *fe, const clarus_tok *tok)
{
    static const struct { const char *tok, *script; } reading[] = {
        { "7", "w:seven" }, { "63", "w:sixty w:three" }, { "400", "w:four w:hundred" },
        { "1805", "w:eighteen w:oh w:five" }, { "2.5", "w:two w:point w:five" }, { "@", "w:zo" },
        { "&", "w:vel" }, { "Qvn.", "w:quevin m:." }, { "K.T.", "l:k m:. l:t m:." }, { "x", "l:x" }
    };

    for (size_t i = 0; i < CLARUS_COUNT(reading); i++) {
        char *s, *w;
        int rc = 0;

        if (strlen(reading[i].tok) != tok->len || memcmp(reading[i].tok, tok->s, tok->len) != 0)
            continue;
        s = strdup(reading[i].script);
        for (w = strtok(s, " "); w != NULL && rc >= 0; w = strtok(NULL, " ")) {
            if (w[0] == 'w')
                rc = clarus_front_emit_word(fe, (const uint8_t *)w + 2, strlen(w + 2), 0);
            else if (w[0] == 'l')
                rc = clarus_front_emit_word(fe, (const uint8_t *)w + 2, 1, CLARUS_EW_LETTER);
            else
                rc = clarus_front_emit_break(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, w + 2);
        }
        free(s);
        return rc < 0 ? rc : 0;
    }
    return CLARUS_E_NOSYS;                     /* any other token: its letters as one word */
}

static const clarus_front_ops hooks = { NULL, fx_expand, NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static const char *unit_token(const char *t, char *buf)
{
    if (t[0] == 'w' && t[1] >= '1' && t[1] <= '9') {
        int n = t[1] - '0';

        for (int i = 0; i < n; i++)
            buf[i] = (char)('a' + n - 1);
        buf[n] = 0;
        return buf;
    }
    return t;
}

static int field(char *line, char **f, int max)
{
    int n = 0;

    for (char *p = strtok(line, "\t\n"); p != NULL && n < max; p = strtok(NULL, "\t\n"))
        f[n++] = p;
    return n;
}

/* The words before the first close line of one unit's lines, and its close kind. */
static void unit_facts(const char *lines, int *words, char *kind, unsigned *npu)
{
    const char *c = strstr(lines, "close\t");

    *words = fx_count(lines, "word", true);
    kind[0] = 0;
    *npu = 0;
    if (c != NULL) {
        char k[16];
        unsigned taken;

        if (sscanf(c, "close\t%15[a-z]\t%u\t%u", k, &taken, npu) >= 2)
            strcpy(kind, k);
    }
}

static void count_row(char **f, int n)
{
    static fx x;
    clarus_buf out = CLARUS_BUF_INIT;
    char kind[16];
    int words;
    unsigned npu;

    CHECK(n == 3);
    if (n != 3 || fx_open(&x, &hooks) != 0)
        return;
    CHECK_EQ(fx_feed(&x, strcmp(f[1], "<letter>") == 0 ? "x" : f[1]), 0);
    CHECK_EQ(fx_all(&x, &out), 0);
    unit_facts((const char *)out.p, &words, kind, &npu);
    if ((int)npu - 1 != atoi(f[2]))
        fprintf(stderr, "token %s counts %d in N, expected %s\n", f[1], (int)npu - 1, f[2]);
    CHECK_EQ((int)npu - 1, atoi(f[2]));     /* the end of committed input is the one more */
    clarus_buf_free(&out);
    fx_close(&x);
}

static void run_row(char **f, int n, bool spaced)
{
    static fx x;
    clarus_buf out = CLARUS_BUF_INIT, text = CLARUS_BUF_INIT;
    char tokbuf[16], kind[16];
    const char *tok, *after = "-", *first_s;
    int many, nsp = 1, words, want = -1, total;
    unsigned npu;
    bool first = strcmp(f[1], "first") == 0;

    CHECK_EQ(n, spaced ? 6 : 7);
    if (n != (spaced ? 6 : 7) || fx_open(&x, &hooks) != 0)
        return;
    tok = unit_token(f[3], tokbuf);
    if (spaced) {
        nsp = atoi(f[4]);
        many = 1500;
        first_s = f[5];
    } else {
        many = strcmp(f[4], "many") == 0 ? (tok[0] == '7' ? 600 : 1500) : atoi(f[4]);
        after = f[5];
        first_s = f[6];
    }
    if (strcmp(first_s, "-") != 0)
        want = atoi(first_s);
    x.ts.pause_mode = (uint8_t)atoi(f[2]);
    for (int i = 0; i < many; i++) {
        if (i != 0)
            for (int k = 0; k < nsp; k++)
                clarus_buf_putc(&text, ' ');
        clarus_buf_append(&text, tok, strlen(tok));
    }
    if (strcmp(after, "-") != 0)
        clarus_buf_append(&text, after, strlen(after));
    if (first) {                            /* the volume the interface sends last, ahead of the text */
        clarus_ctl c;

        memset(&c, 0, sizeof c);
        c.kind = CLARUS_C_VOLUME;
        c.value = 50;
        c.src_len = clarus_annot_setting_len(CLARUS_C_VOLUME, CLARUS_F_ABS, 50);
        CHECK_EQ(c.src_len, 5);
        CHECK_EQ(clarus_input_ctl(x.in, &c), 0);
    }
    CHECK_EQ(fx_feed(&x, (const char *)text.p), 0);
    if (first) {
        CHECK_EQ(fx_words(&x, true, &out), 1);
        CHECK(strstr((const char *)out.p, "close\tsetting") != NULL);
        clarus_buf_clear(&out);
    }
    CHECK_EQ(fx_words(&x, true, &out), 1);
    unit_facts((const char *)out.p, &words, kind, &npu);
    total = want;
    if (want < 0) {
        if (words != many || strcmp(kind, "forced") == 0)
            fprintf(stderr, "row %s %s %s %s %s: %d words closed by %s, expected all %d\n", f[0], f[1], f[2], f[3],
                    f[4], words, kind, many);
        CHECK_EQ(words, many);
        CHECK(strcmp(kind, "forced") != 0);
    } else {
        if (words != want || strcmp(kind, "forced") != 0)
            fprintf(stderr, "row %s %s %s %s %s %s: %d words closed by %s, expected %d forced\n", f[0], f[1], f[2],
                    f[3], f[4], f[5], words, kind, want);
        CHECK_EQ(words, want);
        CHECK_STR(kind, "forced");
    }
    if (want > 0 && strcmp(after, "-") == 0) {
        /* the cut takes the space after its token: the pause is the space, one count on from the
           word, and nothing is left of that space for the next unit to count */
        const char *w = strstr((const char *)out.p, "break\tforced\t-\t \t");
        int last = -1, chars = -1;

        CHECK(w != NULL);
        if (w != NULL && sscanf(w, "break\tforced\t-\t \t%d", &chars) == 1) {
            const char *p = (const char *)out.p, *q = NULL;

            while ((p = strstr(p, "word\t")) != NULL && p < w) {
                q = p;
                p++;
            }
            if (q != NULL)
                sscanf(strchr(strchr(q, '\t') + 1, '\t') + 1, "%d", &last);
            CHECK_EQ(chars, last + 1);
        }
    }
    if (!spaced && strcmp(f[4], "many") != 0 && want > 0 && strcmp(after, "-") == 0) {
        /* what is left is the next unit: 197 and 103 of three hundred */
        clarus_buf_clear(&out);
        CHECK_EQ(fx_words(&x, true, &out), 1);
        unit_facts((const char *)out.p, &words, kind, &npu);
        CHECK_EQ(words, many - total);
    }
    (void)total;
    clarus_buf_free(&out);
    clarus_buf_free(&text);
    fx_close(&x);
}

int main(void)
{
    FILE *fp = fopen("tests/vectors/front/forced-close.tsv", "r");
    char line[512];
    int nrows = 0;

    CHECK(fp != NULL);
    if (fp == NULL)
        return clarus_test_end();
    {
        static fx probe;

        if (fx_open(&probe, &hooks) != 0)
            return clarus_test_end();
        {
            clarus_buf b = CLARUS_BUF_INIT;
            int rc;

            CHECK_EQ(fx_feed(&probe, "a b"), 0);
            rc = fx_words(&probe, true, &b);
            clarus_buf_free(&b);
            SKIP_IF_NOSYS(rc, "text/front");
        }
        fx_close(&probe);
    }
    while (fgets(line, sizeof line, fp) != NULL) {
        char *f[8];
        int n;

        if (line[0] == '#' || line[0] == '\n')
            continue;
        n = field(line, f, 8);
        if (n >= 1 && strcmp(f[0], "count") == 0)
            count_row(f, n), nrows++;
        else if (n >= 1 && strcmp(f[0], "run") == 0)
            run_row(f, n, false), nrows++;
        else if (n >= 1 && strcmp(f[0], "spaced") == 0)
            run_row(f, n, true), nrows++;
    }
    CHECK(nrows >= 24);
    fclose(fp);
    return clarus_test_end();
}
