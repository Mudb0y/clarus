/*
 * tests/unit/t_front_cases.c -- the runner of the cases of a language (the .tsv files of lang/<tag>/cases,
 * format in lang/enus/cases/README): every line of every file of every language of the build that
 * has a cases directory, in three forms of expectation (`words:`, through clarus_front_words; `pron:`,
 * the pronunciation of the input's one word as the language's `pronounce` hook alone gives it, on a
 * language opened without asking its `ready` hook; and a phoneme report, through next_unit and the
 * report writer), with `!set` directives, `pending:`
 * marks, `target:` and the source field. A case marked pending is run and expected to FAIL; when it
 * passes, this test fails, so the list of what does not work is always true.
 *
 * The runner is held by a file of cases of its own (tests/vectors/front/cases) run with a language
 * that has no text analysis of its own, and by the judgement of a pending case, here.
 */
#include <ctype.h>
#include <dirent.h>

#include "t_front_fix.h"

typedef struct stats { int run, pending, failed; } stats;

/* Whether a case is in order: a plain case passes; a pending one fails. 0 or 1 (a failure of the suite). */
static int judge(bool passed, bool pending) { return pending ? (passed ? 1 : 0) : (passed ? 0 : 1); }

static bool field_has(char **f, int n, const char *prefix, const char **value)
{
    size_t k = strlen(prefix);

    for (int i = 3; i < n; i++)
        if (strncmp(f[i], prefix, k) == 0) {
            if (value != NULL)
                *value = f[i] + k + (f[i][k] == ' ' ? 1 : 0);
            return true;
        }
    return false;
}

static void set_setting(fx *f, const char *name, int v)
{
    if (strcmp(name, "text-mode") == 0 || strcmp(name, "text_mode") == 0) f->ts.text_mode = (uint8_t)v;
    else if (strcmp(name, "number-mode") == 0 || strcmp(name, "number_mode") == 0) f->ts.number_mode = (uint8_t)v;
    else if (strcmp(name, "abbreviations") == 0) f->ts.abbreviations = (uint8_t)v;
    else if (strcmp(name, "builtin-dict") == 0 || strcmp(name, "builtin_dict") == 0) f->ts.builtin_dict = (uint8_t)v;
    else if (strcmp(name, "pause-mode") == 0 || strcmp(name, "pause_mode") == 0) f->ts.pause_mode = (uint8_t)v;
    else if (strcmp(name, "clarity") == 0) f->ts.clarity = (uint8_t)v;
    else if (strcmp(name, "phrase-prediction") == 0) f->ts.phrase_prediction = (uint8_t)v;
    else if (strcmp(name, "annotations") == 0) f->flags = v ? CLARUS_TX_ANNOT : 0;
    else
        fprintf(stderr, "!set %s: not a setting a case may set\n", name), clarus_test_failures++;
}

/* The report of the text, unit by unit, as the engine would write it. */
static int report_of(fx *f, const char *text, clarus_buf *out)
{
    clarus_unit_in ui;
    clarus_unit_out uo;
    int guard = 0;

    clarus_input_clear(f->in);
    if (fx_feed(f, text) != 0)
        return CLARUS_E_NOMEM;
    if (f->st_ready == NULL)
        return CLARUS_E_NOSYS;
    while (!clarus_input_empty(f->in) && guard++ < 1000) {
        int rc;

        fx_unit_in(f, true, &ui);
        ui.ts = f->ts;
        memset(&uo, 0, sizeof uo);
        clarus_arena_reset(f->arena);
        rc = f->lang.ops->next_unit(f->st_ready, &ui, f->arena, &uo);
        if (rc < 0)
            return rc;
        if (rc == 0)
            break;
        if (uo.stretch != NULL) {
            rc = f->lang.ops->report != NULL ? f->lang.ops->report(f->st_ready, uo.stretch, out)
                                             : clarus_report_write(&f->L, uo.stretch, out);
            if (rc < 0)
                return rc;
        }
        clarus_input_consume(f->in, uo.items, uo.bytes);
        f->ts = uo.ts;
    }
    return 0;
}

/* A word's pronunciation as the language's `pronounce` hook alone gives it (the form `pron:`): the
   input's one word goes through the reader's default (its letters, small) and the hook, with no
   sentence_end, expand, phrase or sandhi of the language's, on a language opened without asking
   its `ready` hook. The group clarus_pron_print makes of it, level mark and all, is appended to *out. */
static int pron_of(fx *f, const char *text, clarus_buf *out)
{
    clarus_front_ops h;
    clarus_lang lang = f->lang;
    clarus_lang_env env;
    clarus_lang_state *st = NULL;
    clarus_unit_in ui;
    clarus_unit_out uo;
    int rc;

    memset(&h, 0, sizeof h);
    if (f->lang.hooks != NULL)
        h.pronounce = ((const clarus_front_ops *)f->lang.hooks)->pronounce;
    lang.hooks = &h;
    memset(&env, 0, sizeof env);
    env.ctx = f;
    env.dict = fx_dict;
    env.cancelled = fx_never;
    if ((rc = clarus_front_open_any(&lang, &f->L, &env, &st)) != 0)
        return rc;
    clarus_input_clear(f->in);
    if (fx_feed(f, text) != 0) {
        lang.ops->close(st);
        return CLARUS_E_NOMEM;
    }
    fx_unit_in(f, true, &ui);
    ui.ts = f->ts;
    memset(&uo, 0, sizeof uo);
    clarus_arena_reset(f->arena);
    rc = lang.ops->next_unit(st, &ui, f->arena, &uo);
    if (rc == 1 && (uo.stretch == NULL || uo.stretch->nword != 1))
        rc = CLARUS_E_ARG;                         /* one word: that is what the form is for */
    if (rc == 1)
        rc = clarus_pron_print(&f->L, uo.stretch, 0, out);
    lang.ops->close(st);
    return rc;
}

/* The inside of a group: `[.1sI.0Fi] and .1sI.0Fi are the same expectation. */
static void group_inside(const char *s, size_t n, const char **b, size_t *len)
{
    if (n >= 2 && s[0] == '`' && s[1] == '[') {
        s += 2;
        n -= 2;
        if (n > 0 && s[n - 1] == ']')
            n--;
    }
    *b = s;
    *len = n;
}

/* A \xHH in a case's input, and in the expectation of a `words:` or `pron:` case, is the one byte HH
   of the language's alphabet: a cases file is UTF-8 and read as the language's 8-bit alphabet, so a
   byte above 0x7F is written that way (requests FI-TEXT-1, PL-TEXT-1, ES-TEXT-1 item 3). In place. */
static void unescape(char *s)
{
    char *o = s;

    while (*s != 0) {
        unsigned v;

        if (s[0] == '\\' && s[1] == 'x' && isxdigit((unsigned char)s[2]) && isxdigit((unsigned char)s[3]) &&
            sscanf(s + 2, "%2x", &v) == 1) {
            *o++ = (char)v;
            s += 4;
        } else {
            *o++ = *s++;
        }
    }
    *o = 0;
}

static bool run_case(fx *f, char **fld, int n)
{
    const char *want = fld[1];
    clarus_buf out = CLARUS_BUF_INIT;
    bool ok = false;
    const char *src = n > 2 ? fld[2] : "";

    CHECK((strncmp(src, "rule:", 5) == 0 && src[5] != 0) || strcmp(src, "self") == 0);
    unescape(fld[0]);
    if (strncmp(want, "words:", 6) == 0 || strncmp(want, "pron:", 5) == 0)
        unescape(fld[1]);
    if (strncmp(want, "words:", 6) == 0) {
        want += 6;
        while (*want == ' ')
            want++;
        clarus_input_clear(f->in);
        if (fx_feed(f, fld[0]) == 0 && fx_all(f, &out) == 0) {
            if (out.p == NULL)
                clarus_buf_putc(&out, 0);
            ok = strcmp(fx_compact((const char *)out.p), want) == 0;
            if (!ok && !field_has(fld, n, "pending:", NULL))
                fprintf(stderr, "case '%s': read as '%s', expected '%s'\n", fld[0], fx_compact((const char *)out.p), want);
        }
    } else if (strncmp(want, "pron:", 5) == 0) {
        const char *got, *exp;
        size_t gn, en;

        want += 5;
        while (*want == ' ')
            want++;
        if (pron_of(f, fld[0], &out) == 0 && out.p != NULL) {
            group_inside((const char *)out.p, out.len, &got, &gn);
            group_inside(want, strlen(want), &exp, &en);
            ok = gn == en && memcmp(got, exp, gn) == 0;
            if (!ok && !field_has(fld, n, "pending:", NULL))
                fprintf(stderr, "case '%s': pronounced '%.*s', expected '%s'\n", fld[0], (int)gn, got, want);
        }
    } else {
        if (report_of(f, fld[0], &out) == 0 && out.p != NULL) {
            ok = strcmp((const char *)out.p, want) == 0;
            if (!ok && !field_has(fld, n, "pending:", NULL))
                fprintf(stderr, "case '%s': reported '%s', expected '%s'\n", fld[0], out.p, want);
        }
    }
    clarus_buf_free(&out);
    return ok;
}

static void run_file(fx *f, const char *path, stats *st)
{
    FILE *fp = fopen(path, "r");
    char line[4096];

    CHECK(fp != NULL);
    if (fp == NULL)
        return;
    f->ts.text_mode = f->ts.number_mode = f->ts.abbreviations = 0;
    f->ts.pause_mode = CLARUS_DEF_PAUSE_MODE;
    f->ts.clarity = CLARUS_DEF_CLARITY;
    f->flags = 0;
    while (fgets(line, sizeof line, fp) != NULL) {
        char *fld[10];
        int n = 0;
        size_t len = strlen(line);

        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = 0;
        if (len == 0 || line[0] == '#')
            continue;
        if (line[0] == '!') {
            char name[40];
            int v;

            if (sscanf(line, "!set %39[^=]=%d", name, &v) == 2)
                set_setting(f, name, v);
            else
                fprintf(stderr, "%s: a directive that is not '!set NAME=VALUE': %s\n", path, line), clarus_test_failures++;
            continue;
        }
        for (char *p = line; n < 10;) {
            fld[n++] = p;
            p = strchr(p, '\t');
            if (p == NULL)
                break;
            *p++ = 0;
        }
        if (n < 3) {
            fprintf(stderr, "%s: a case has an input, an expectation and a source: %s\n", path, line);
            clarus_test_failures++;
            continue;
        }
        {
            bool pending = field_has(fld, n, "pending:", NULL);
            bool passed = run_case(f, fld, n);

            st->run++;
            st->pending += pending;
            if (judge(passed, pending) != 0) {
                fprintf(stderr, "%s: %s: %s\n", path, pending ? "a pending case passes (take its mark off)" : "a case fails", fld[0]);
                st->failed++;
                clarus_test_failures++;
            }
            clarus_test_checks++;
        }
    }
    fclose(fp);
}

/* One case held in memory, as a line of a cases file would give it: 1 if it passes. */
static int one_case(fx *f, const char *input, const char *want)
{
    char a[64], b[64], c[] = "self";
    char *fld[3] = { a, b, c };

    snprintf(a, sizeof a, "%s", input);
    snprintf(b, sizeof b, "%s", want);
    return run_case(f, fld, 3) ? 1 : 0;
}

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void run_dir(fx *f, const char *dir, stats *st)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char *names[256];
    int nn = 0;

    if (d == NULL)
        return;
    while ((e = readdir(d)) != NULL && nn < 256) {
        size_t k = strlen(e->d_name);

        if (k > 4 && strcmp(e->d_name + k - 4, ".tsv") == 0)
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

/* The way in of the front end's gate (tools/front): `t_front_cases --words PAUSE_MODE ANNOTATIONS FIRST TEXT`
   prints what the front end makes of TEXT with no analysis of its own, as clarus_front_words does, a
   unit after a unit; FIRST is 1 for the first text of a new instance (the volume the interface sends
   last heads it: six characters). Nothing is compared here. */
static int words_tool(char **a)
{
    static fx f;
    clarus_buf out = CLARUS_BUF_INIT;
    int rc;

    if (fx_open(&f, NULL) != 0)
        return 2;
    f.ts.pause_mode = (uint8_t)atoi(a[0]);
    f.flags = atoi(a[1]) ? CLARUS_TX_ANNOT : 0;
    if (atoi(a[2])) {
        clarus_ctl c;

        memset(&c, 0, sizeof c);
        c.kind = CLARUS_C_VOLUME;
        c.value = 50;
        c.src_len = clarus_annot_setting_len(CLARUS_C_VOLUME, CLARUS_F_ABS, 50);
        if (clarus_input_ctl(f.in, &c) != 0)
            return 2;
    }
    if (fx_feed(&f, a[3]) != 0)
        return 2;
    rc = fx_all(&f, &out);
    if (out.p != NULL)
        fputs((const char *)out.p, stdout);
    clarus_buf_free(&out);
    fx_close(&f);
    return rc == 0 ? 0 : 1;
}

/* The fixture language of the form `pron:`: the word's letters, as one stressed syllable of phonemes */
static int toy_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                         const clarus_pron *given)
{
    uint8_t buf[64];
    clarus_pron p;
    int rc;

    (void)given;
    if (n == 0 || n + 2 > sizeof buf)
        return 0;
    buf[0] = '.';
    buf[1] = '1';
    memcpy(buf + 2, letters, n);
    rc = clarus_pron_parse(clarus_front_data(fe), buf, n + 2, &p, clarus_front_arena(fe));
    if (rc < 0)
        return rc;
    return rc == 0 ? 0 : clarus_front_set_pron(fe, u, word, &p);
}

static const clarus_front_ops toy_pron_hooks = { NULL, NULL, NULL, NULL, toy_pronounce, NULL, NULL, NULL, NULL };

int main(int argc, char **argv)
{
    static fx f;

    if (argc == 6 && strcmp(argv[1], "--words") == 0)
        return words_tool(argv + 2);
    stats fixture = { 0, 0, 0 };
    int langs = 0;

    CHECK_EQ(judge(true, false), 0);
    CHECK_EQ(judge(false, false), 1);
    CHECK_EQ(judge(false, true), 0);
    CHECK_EQ(judge(true, true), 1);
    if (fx_open(&f, NULL) != 0)
        return clarus_test_end();
    {
        clarus_buf b = CLARUS_BUF_INIT;

        CHECK_EQ(fx_feed(&f, "a"), 0);
        SKIP_IF_NOSYS(fx_words(&f, true, &b), "text/front");
        clarus_buf_free(&b);
    }
    /* the runner's own cases, with a language that has no analysis of its own */
    run_dir(&f, "tests/vectors/front/cases", &fixture);
    CHECK(fixture.run >= 6);
    CHECK_EQ(fixture.pending, 1);
    CHECK_EQ(fixture.failed, 0);
    /* \xHH in the expectation of a `words:` case is the byte (0x62 is b) */
    CHECK_EQ(one_case(&f, "a b", "words: a \\x62"), 1);
    CHECK_EQ(one_case(&f, "a b", "words: a \\x63"), 0);
    fx_close(&f);
    /* the form `pron:`, with a language whose pronounce hook makes one syllable of the word's letters
       taken as phonemes (and nothing else of text analysis) */
    {
        stats pr = { 0, 0, 0 };

        if (fx_open(&f, &toy_pron_hooks) == 0) {
            run_dir(&f, "tests/vectors/front/pron", &pr);
            CHECK(pr.run >= 4);
            CHECK_EQ(pr.pending, 1);
            CHECK_EQ(pr.failed, 0);
            /* and in the expectation of a `pron:` case */
            CHECK_EQ(one_case(&f, "ab", "pron: .1a\\x62"), 1);
            fx_close(&f);
        }
    }

    /* the cases of every language of the build */
    for (int i = 0; i < clarus_lang_count(); i++) {
        const clarus_lang *lg = clarus_lang_at(i);
        char dir[128];
        stats st = { 0, 0, 0 };
        clarus_lang_env env;
        clarus_buf b = CLARUS_BUF_INIT;

        snprintf(dir, sizeof dir, "lang/%s/cases", lg->tag);
        {
            DIR *probe = opendir(dir);

            if (probe == NULL)
                continue;
            closedir(probe);
        }
        if (lg->ops != &clarus_front_lang_ops)
            continue;                               /* a language with a reader of its own runs its own */
        CHECK_EQ(clarus_langdata_open(&f.L, lg->pack, *lg->pack_size, NULL, NULL), 0);
        f.lang = *lg;
        memset(&env, 0, sizeof env);
        env.ctx = &f;
        env.dict = fx_dict;
        env.cancelled = fx_never;
        CHECK_EQ(clarus_front_open_any(&f.lang, &f.L, &env, &f.st), 0);
        if (f.lang.ops->open(&f.lang, &f.L, &env, &f.st_ready) != 0)
            f.st_ready = NULL;
        CHECK_EQ(clarus_input_create(&f.in), 0);
        CHECK_EQ(clarus_arena_create(&f.arena, 1 << 16, 1 << 26), 0);
        run_dir(&f, dir, &st);
        printf("%s: %d cases, %d pending, %d failed\n", lg->tag, st.run, st.pending, st.failed);
        langs++;
        if (f.st_ready != NULL)
            f.lang.ops->close(f.st_ready);
        f.lang.ops->close(f.st);
        clarus_input_destroy(f.in);
        clarus_arena_destroy(f.arena);
        clarus_buf_free(&b);
        memset(&f, 0, sizeof f);
    }
    (void)langs;
    return clarus_test_end();
}
