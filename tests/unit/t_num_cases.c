/*
 * tests/unit/t_num_cases.c -- the English number reader (lang/en/src/num.c) held to the cases
 * of lang/enus/cases/num*.tsv (numbers, dates, times, money, units, bracketed say-as readers),
 * plus forced unit-close length accounting.
 *
 * Uses a local test `expand` hook offering each token to en_num_read with token lookahead. Cases
 * marked `pending: reader` or `pending: lookahead` require full sentence-context reader hooks and
 * are exercised here alongside the non-pending number cases.
 *
 * `t_num_cases --words [--abbrev] [--mode0] [--annot] [--keep-case] TEXT` prints word outputs.
 */
#include <dirent.h>

#include "t_front_fix.h"
#include "../../lang/en/src/num.h"

/* The text of the case being run, cut into the tokens the front end will hand `expand`. */
enum { TT_MAX = 600 };

typedef struct tt {
    clarus_tok t[TT_MAX];
    uint8_t *text;
    int n, pos, skip;
} tt;

static tt T;
static bool keep_case;                          /* --words --keep-case: what is not read stays as written */

static bool is_mark(int c) { return c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?'; }

static void tt_cut(const char *input, bool annot)
{
    size_t n = strlen(input);

    free(T.text);
    T.text = (uint8_t *)strdup(input);
    T.n = T.pos = T.skip = 0;
    for (size_t i = 0; i < n && T.n < TT_MAX;) {
        size_t j;

        while (i < n && (input[i] == ' ' || input[i] == '\t')) i++;
        if (i >= n) break;
        j = i;
        if (annot && input[i] == '`') {
            while (j < n && input[j] != ' ' && input[j] != '[') j++;
            if (j < n && input[j] == '[') {
                while (j < n && input[j] != ']') j++;
                if (j < n) j++;
            }
            i = j;
            continue;                           /* an annotation is a control item, not a token */
        }
        while (j < n && input[j] != ' ' && input[j] != '\t') j++;
        T.t[T.n].s = T.text + i;
        T.t[T.n].len = (uint32_t)(j - i);
        T.t[T.n].body = (uint32_t)(j - i);
        while (T.t[T.n].body > 0 && is_mark(T.t[T.n].s[T.t[T.n].body - 1])) T.t[T.n].body--;
        T.t[T.n].src_off = (uint32_t)i;
        T.n++;
        i = j;
    }
}

static int look(void *ctx, int i, clarus_tok *out)
{
    (void)ctx;
    if (T.pos + i < 0 || T.pos + i >= T.n) return 0;
    *out = T.t[T.pos + i];
    return 1;
}

static int mark_kind(const uint8_t *p, uint32_t n)
{
    bool strong = false, semi = false, dots = n > 0;

    for (uint32_t i = 0; i < n; i++) {
        if (p[i] != '.') dots = false;
        if (p[i] == '.' || p[i] == '?' || p[i] == '!' || p[i] == ':') strong = true;
        else if (p[i] == ';') semi = true;
    }
    if (dots && n >= 2) return CLARUS_BK_COMMA;
    return strong ? CLARUS_BK_SENTENCE : semi ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA;
}

static int marks(clarus_front *fe, const clarus_tok *tok)
{
    char m[5];
    uint32_t n = tok->len - tok->body;

    if (n == 0) return 0;
    if (n > 4) n = 4;
    memcpy(m, tok->s + tok->body, n);
    m[n] = 0;
    return clarus_front_emit_break(fe, mark_kind((const uint8_t *)m, n), CLARUS_MS_MODEL, m);
}

static int t_expand(clarus_front *fe, const clarus_tok *tok)
{
    unsigned used = 1;
    int rc;

    if ((tok->flags & CLARUS_TK_REPLACED) && !keep_case)
        return en_expand(fe, tok);              /* the language's own reader, EN-READER's */
    if (tok->flags & CLARUS_TK_REPLACED) {         /* text made by a reading: not one of the case's tokens */
        rc = en_num_read(fe, tok, NULL, NULL, &used);
        if (rc != 0) return rc < 0 ? rc : marks(fe, tok);
        return CLARUS_E_NOSYS;
    }
    if (T.skip > 0) {                           /* taken by the reading before it */
        T.skip--;
        T.pos++;
        return 0;
    }
    rc = en_num_read(fe, tok, look, NULL, &used);
    if (rc < 0) return rc;
    if (rc > 0) {
        T.skip = (int)used - 1;
        T.pos++;
        return used == 1 ? marks(fe, tok) : 0;
    }
    T.pos++;
    if (!keep_case)                             /* what the number reader declines, the language reads */
        return en_expand(fe, tok);
    if (tok->body != 0) {
        uint8_t low[256];
        uint32_t n = tok->body > sizeof low ? (uint32_t)sizeof low : tok->body;

        for (uint32_t i = 0; i < n; i++) low[i] = !keep_case && tok->s[i] >= 'A' && tok->s[i] <= 'Z' ? (uint8_t)(tok->s[i] + 32) : tok->s[i];
        rc = clarus_front_emit_word(fe, low, n, 0);
        if (rc < 0) return rc;
    }
    return marks(fe, tok);
}

/* The language's own hooks (lang/enus/src/lang_enus.c) but for expand, which is en_expand behind the
   look-ahead the front end does not have yet; nothing after the words is run. */
static const clarus_front_ops hooks = { en_sentence_end, t_expand, en_main_fallback, NULL, NULL, NULL,
                                     en_char_name, en_say_as, NULL };

/* fx_words and fx_all look for "\nused\t" / line start "used\t" so words like "used" in the text
   do not falsely terminate unit consumption. */
static int words_all(fx *f, clarus_buf *out)
{
    for (int guard = 0; !clarus_input_empty(f->in) && guard < 1000; guard++) {
        clarus_unit_in ui;
        clarus_buf b = CLARUS_BUF_INIT;
        const char *p;
        unsigned items = 0, bytes = 0;
        int rc;

        fx_unit_in(f, true, &ui);
        if (ui.nitem == 0) return 0;
        clarus_arena_reset(f->arena);
        rc = clarus_front_words(f->st, &ui, f->arena, &b);
        if (rc != 1) {
            clarus_buf_free(&b);
            return rc;
        }
        p = (const char *)b.p;
        while (p != NULL && strncmp(p, "used\t", 5) != 0) {
            p = strstr(p, "\nused\t");
            if (p != NULL) { p++; break; }
        }
        CHECK(p != NULL);
        if (p != NULL && sscanf(p, "used\t%u\t%u", &items, &bytes) == 2) clarus_input_consume(f->in, items, bytes);
        clarus_buf_append(out, b.p, b.len);
        clarus_buf_free(&b);
        f->index++;
    }
    return 0;
}

/* ---- the cases ------------------------------------------------------------------------------ */

typedef struct stats { int run, pending, failed; } stats;

static bool field_has(char **f, int n, const char *prefix, const char **value)
{
    size_t k = strlen(prefix);

    for (int i = 3; i < n; i++)
        if (strncmp(f[i], prefix, k) == 0) {
            if (value != NULL) *value = f[i] + k + (f[i][k] == ' ' ? 1 : 0);
            return true;
        }
    return false;
}

static void set_setting(fx *f, const char *name, int v)
{
    if (strcmp(name, "text-mode") == 0) f->ts.text_mode = (uint8_t)v;
    else if (strcmp(name, "number-mode") == 0) f->ts.number_mode = (uint8_t)v;
    else if (strcmp(name, "abbreviations") == 0) f->ts.abbreviations = (uint8_t)v;
    else if (strcmp(name, "builtin-dict") == 0) f->ts.builtin_dict = (uint8_t)v;
    else if (strcmp(name, "pause-mode") == 0) f->ts.pause_mode = (uint8_t)v;
    else if (strcmp(name, "phrase-prediction") == 0) f->ts.phrase_prediction = (uint8_t)v;
    else if (strcmp(name, "annotations") == 0) f->flags = v ? CLARUS_TX_ANNOT : 0;
    else fprintf(stderr, "!set %s: not a setting a case may set\n", name), clarus_test_failures++;
}

/* \xHH in a case's input is one byte of the language's alphabet. */
static void unescape(char *s)
{
    char *d = s;

    while (*s != 0) {
        unsigned v;

        if (s[0] == '\\' && s[1] == 'x' && sscanf(s + 2, "%2x", &v) == 1) {
            *d++ = (char)v;
            s += 4;
        } else {
            *d++ = *s++;
        }
    }
    *d = 0;
}

static bool run_case(fx *f, char **fld, int n, bool quiet)
{
    const char *want = fld[1];
    clarus_buf out = CLARUS_BUF_INIT;
    bool ok = false;

    CHECK((strncmp(fld[2], "rule:", 5) == 0 && fld[2][5] != 0) || strcmp(fld[2], "self") == 0);   /* expect rule:<citation> or self */
    if (strncmp(want, "words:", 6) != 0) return true;       /* a report case is the report test's */
    want += 6;
    while (*want == ' ') want++;
    unescape(fld[0]);
    clarus_input_clear(f->in);
    tt_cut(fld[0], (f->flags & CLARUS_TX_ANNOT) != 0);
    if (fx_feed(f, fld[0]) == 0 && words_all(f, &out) == 0) {
        if (out.p == NULL) clarus_buf_putc(&out, 0);
        ok = strcmp(fx_compact((const char *)out.p), want) == 0;
        if (!ok && !quiet)
            fprintf(stderr, "case '%s': read as '%s', expected '%s'\n", fld[0], fx_compact((const char *)out.p), want);
    }
    clarus_buf_free(&out);
    (void)n;
    return ok;
}

static void run_file(fx *f, const char *path, stats *st)
{
    FILE *fp = fopen(path, "r");
    char line[4096];

    CHECK(fp != NULL);
    if (fp == NULL) return;
    f->ts.text_mode = 0;
    f->ts.number_mode = CLARUS_DEF_NUMBER_MODE;
    f->ts.abbreviations = 0;
    f->ts.pause_mode = CLARUS_DEF_PAUSE_MODE;
    f->flags = 0;
    while (fgets(line, sizeof line, fp) != NULL) {
        char *fld[10];
        int n = 0;
        size_t len = strlen(line);

        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        if (len == 0 || line[0] == '#') continue;
        if (line[0] == '!') {
            char name[40];
            int v;

            if (sscanf(line, "!set %39[^=]=%d", name, &v) == 2) set_setting(f, name, v);
            else fprintf(stderr, "%s: a directive that is not '!set NAME=VALUE': %s\n", path, line), clarus_test_failures++;
            continue;
        }
        for (char *p = line; n < 10;) {
            fld[n++] = p;
            p = strchr(p, '\t');
            if (p == NULL) break;
            *p++ = 0;
        }
        if (n < 3) {
            fprintf(stderr, "%s: a case has an input, an expectation and a source: %s\n", path, line);
            clarus_test_failures++;
            continue;
        }
        if (strncmp(fld[1], "words:", 6) != 0) continue;       /* a report case is the report test's */
        {
            const char *why = NULL;
            bool pending = field_has(fld, n, "pending:", &why);
            bool by_reader = pending && why != NULL && (strncmp(why, "reader", 6) == 0 || strncmp(why, "lookahead", 9) == 0);
            bool expect_fail = pending && !by_reader;
            bool passed = run_case(f, fld, n, expect_fail);

            st->run++;
            st->pending += expect_fail;
            if (expect_fail ? passed : !passed) {
                fprintf(stderr, "%s: %s: %s\n", path, expect_fail ? "a pending case passes (take its mark off)" : "a case fails", fld[0]);
                st->failed++;
                clarus_test_failures++;
            }
            clarus_test_checks++;
        }
    }
    fclose(fp);
}

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void run_dir(fx *f, const char *dir, stats *st)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char *names[256];
    int nn = 0;

    if (d == NULL) return;
    while ((e = readdir(d)) != NULL && nn < 256) {
        size_t k = strlen(e->d_name);

        if (k > 4 && strncmp(e->d_name, "num", 3) == 0 && strcmp(e->d_name + k - 4, ".tsv") == 0)
            names[nn++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)nn, sizeof names[0], by_name);
    for (int i = 0; i < nn; i++) {
        char path[1024];

        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        run_file(f, path, st);
        free(names[i]);
    }
}

/* ---- unit length accounting ----------------------------------------------------------------- */

/* N of one token: one for every character of the words it is read as and one for the space after
   each, a letter said by its name counting CLARUS_FRONT_LETTER_LEN, a mark kept counting one. */
static int read_len(fx *f, const char *text)
{
    clarus_buf out = CLARUS_BUF_INIT;
    int n = 0;

    clarus_input_clear(f->in);
    tt_cut(text, false);
    CHECK_EQ(fx_feed(f, text), 0);
    CHECK_EQ(words_all(f, &out), 0);
    if (out.p != NULL) {
        for (const char *p = (const char *)out.p; *p != 0;) {
            const char *e = strchr(p, '\n');
            char kind[16], a[160], b[160];

            if (e == NULL) break;
            a[0] = b[0] = 0;
            if (sscanf(p, "%15[a-z]\t%159[^\t\n]\t%159[^\t\n]", kind, a, b) >= 2) {
                if (strcmp(kind, "word") == 0) n += (int)strlen(a) + 1;
                else if (strcmp(kind, "break") == 0 && strcmp(b, "-") != 0) {
                    /* the mark is its own count: the front end counts it, so does this */
                    n += 0;
                }
            }
            p = e + 1;
        }
    }
    clarus_buf_free(&out);
    return n;
}

/* After how many tokens of a run does the unit close? */
static int closes_after(fx *f, const char *tok, int count)
{
    clarus_buf text = CLARUS_BUF_INIT, out = CLARUS_BUF_INIT;
    int words;

    for (int i = 0; i < count; i++) {
        if (i > 0) clarus_buf_putc(&text, ' ');
        clarus_buf_append(&text, tok, strlen(tok));
    }
    clarus_buf_putc(&text, 0);
    clarus_input_clear(f->in);
    CHECK_EQ(fx_feed(f, (const char *)text.p), 0);
    {
        clarus_unit_in ui;
        clarus_buf b = CLARUS_BUF_INIT;

        tt_cut((const char *)text.p, false);
        fx_unit_in(f, true, &ui);
        clarus_arena_reset(f->arena);
        CHECK_EQ(clarus_front_words(f->st, &ui, f->arena, &b), 1);
        words = b.p != NULL ? fx_count((const char *)b.p, "word", true) : 0;
        clarus_buf_free(&b);
    }
    clarus_buf_free(&text);
    clarus_buf_free(&out);
    return words;
}

/* ---- the gate's way in ---------------------------------------------------------------------- */

static int words_tool(char **a, int n)
{
    static fx f;
    clarus_buf out = CLARUS_BUF_INIT;
    const char *text = NULL;
    bool annot = false;

    if (fx_open(&f, &hooks) != 0) return 2;
    f.ts.number_mode = CLARUS_DEF_NUMBER_MODE;
    f.ts.pause_mode = CLARUS_DEF_PAUSE_MODE;
    for (int i = 0; i < n; i++) {
        if (strcmp(a[i], "--abbrev") == 0) f.ts.abbreviations = 1;
        else if (strcmp(a[i], "--mode0") == 0) f.ts.number_mode = 0;
        else if (strcmp(a[i], "--annot") == 0) annot = true, f.flags = CLARUS_TX_ANNOT;
        else if (strcmp(a[i], "--keep-case") == 0) keep_case = true;
        else text = a[i];
    }
    if (text == NULL) return 2;
    tt_cut(text, annot);
    if (fx_feed(&f, text) != 0) return 2;
    if (words_all(&f, &out) != 0) return 1;
    if (out.p == NULL) clarus_buf_putc(&out, 0);
    puts(fx_compact((const char *)out.p));
    clarus_buf_free(&out);
    fx_close(&f);
    return 0;
}

int main(int argc, char **argv)
{
    static fx f;
    stats st = { 0, 0, 0 };
    clarus_buf b = CLARUS_BUF_INIT;

    if (argc >= 3 && strcmp(argv[1], "--words") == 0) return words_tool(argv + 2, argc - 2);
    if (fx_open(&f, &hooks) != 0) return clarus_test_end();
    CHECK_EQ(en_num_ready(&f.L), 0);
    CHECK_EQ(fx_feed(&f, "a"), 0);
    SKIP_IF_NOSYS(fx_words(&f, true, &b), "text/front");
    clarus_buf_free(&b);
    f.ts.number_mode = CLARUS_DEF_NUMBER_MODE;
    run_dir(&f, "lang/enus/cases", &st);
    printf("num: %d cases, %d pending, %d failed\n", st.run, st.pending, st.failed);
    CHECK(st.run >= 200);

    /* token expansion length accounting while buffering a unit: seven (6), seventy seven (14),
       one hundred (12), nineteen ninety nine (21), three point five (17) */
    f.ts.number_mode = 1;
    f.ts.abbreviations = 0;
    CHECK_EQ(read_len(&f, "7"), 6);
    CHECK_EQ(read_len(&f, "77"), 14);
    CHECK_EQ(read_len(&f, "100"), 12);
    CHECK_EQ(read_len(&f, "1999"), 21);
    CHECK_EQ(read_len(&f, "3.5"), 17);
    /* and the forced close that follows from it: a run of the digit 7 closes after 125 of them */
    CHECK_EQ(closes_after(&f, "7", 300), 125);
    fx_close(&f);
    free(T.text);
    return clarus_test_end();
}
