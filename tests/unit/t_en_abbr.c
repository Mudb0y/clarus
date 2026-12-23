/*
 * tests/unit/t_en_abbr.c -- the abbreviation package of US English (lang/en/src/abbrev.c, caps.c,
 * symbol.c, address.c) held to its cases, lang/enus/cases/abbr*.tsv and sym*.tsv, using US
 * English's front-end hooks (en_expand, en_sentence_end, en_main_fallback, en_char_name).
 *
 * A case whose attribute includes
 *     pending: ...
 * records an unresolved context dependency or unimplemented edge case and is expected to fail
 * while so marked. Beside the case files, sayable checks and neighbour-disambiguation rules are
 * verified directly.
 */
#include <dirent.h>

#include "t_front_fix.h"
#include "../../lang/en/src/abbrev_int.h"

static clarus_front *seen_fe;                                  /* the front end, kept to ask it for names */

/* Wraps en_expand while capturing the active front end so tests can query character names. */
static int test_expand(clarus_front *fe, const clarus_tok *tok)
{
    seen_fe = fe;
    return en_expand(fe, tok);
}

static const clarus_front_ops hooks = {
    en_sentence_end, test_expand, en_main_fallback, NULL, NULL, NULL, en_char_name, NULL, NULL
};

/* fx_words of t_front_fix.h uses strstr(text, "used\t"), which also matches words ending in
   "used" (fused, caused) and can loop over a unit. These helpers match at line starts instead. */
static int my_words(fx *f, clarus_buf *out)
{
    clarus_unit_in ui;
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;
    unsigned items = 0, bytes = 0;
    const char *p;

    fx_unit_in(f, true, &ui);
    if (ui.nitem == 0)
        return 0;
    clarus_arena_reset(f->arena);
    rc = clarus_front_words(f->st, &ui, f->arena, &b);
    if (rc == 1) {
        p = b.p != NULL && strncmp((const char *)b.p, "used\t", 5) == 0 ? (const char *)b.p : strstr((const char *)b.p, "\nused\t");
        CHECK(p != NULL);
        if (p != NULL && sscanf(p + (*p == '\n'), "used\t%u\t%u", &items, &bytes) == 2)
            clarus_input_consume(f->in, items, bytes);
        if (out != NULL)
            clarus_buf_append(out, b.p, b.len);
    }
    clarus_buf_free(&b);
    return rc;
}

static int my_all(fx *f, clarus_buf *out)
{
    for (int guard = 0; !clarus_input_empty(f->in) && guard < 1000; guard++) {
        int rc = my_words(f, out);

        if (rc != 1)
            return rc;
        f->index++;
    }
    return 0;
}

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
    if (strcmp(name, "abbreviations") == 0) f->ts.abbreviations = (uint8_t)v;
    else if (strcmp(name, "builtin-dict") == 0) f->ts.builtin_dict = (uint8_t)v;
    else if (strcmp(name, "text-mode") == 0) f->ts.text_mode = (uint8_t)v;
    else if (strcmp(name, "number-mode") == 0) f->ts.number_mode = (uint8_t)v;
    else fprintf(stderr, "!set %s: not a setting this test knows\n", name), clarus_test_failures++;
}

typedef struct stats { int run, pending, failed, reader; } stats;

static bool case_passes(fx *f, char **fld)
{
    clarus_buf out = CLARUS_BUF_INIT;
    const char *want = fld[1];
    bool ok = false;

    if (strncmp(want, "words:", 6) != 0)
        return false;                                       /* report cases need the whole of analysis */
    want += 6;
    while (*want == ' ')
        want++;
    clarus_input_clear(f->in);
    if (fx_feed(f, fld[0]) == 0 && fx_all(f, &out) == 0) {
        if (out.p == NULL)
            clarus_buf_putc(&out, 0);
        ok = strcmp(fx_compact((const char *)out.p), want) == 0;
        if (!ok)
            fprintf(stderr, "  '%s' is read as '%s', the case says '%s'\n", fld[0], fx_compact((const char *)out.p), want);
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
    f->ts.builtin_dict = 1;
    f->flags = 0;
    while (fgets(line, sizeof line, fp) != NULL) {
        char *fld[10];
        int n = 0;
        size_t len = strlen(line);
        const char *why = "";

        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = 0;
        if (len == 0 || line[0] == '#')
            continue;
        if (line[0] == '!') {
            char name[40];
            int v;

            if (sscanf(line, "!set %39[^=]=%d", name, &v) == 2)
                set_setting(f, name, v);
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
            bool pending = field_has(fld, n, "pending:", &why);
            bool reader = pending && strncmp(why, "reader", 6) == 0;
            bool expect_fail = pending;         /* the reader in front is the real one: a reader case fails too */
            bool passed = case_passes(f, fld);

            st->run++;
            st->pending += expect_fail;
            st->reader += reader;
            clarus_test_checks++;
            if (passed == expect_fail) {
                fprintf(stderr, "%s: %s: %s\n", path, expect_fail ? "a pending case passes (take its mark off)" : "a case fails", fld[0]);
                st->failed++;
                clarus_test_failures++;
            }
        }
    }
    fclose(fp);
}

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void run_dir(fx *f, const char *dir, stats *st)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char *names[128];
    int nn = 0;

    if (d == NULL)
        return;
    while ((e = readdir(d)) != NULL && nn < 128) {
        size_t k = strlen(e->d_name);

        if (k > 4 && strcmp(e->d_name + k - 4, ".tsv") == 0 &&
            (strncmp(e->d_name, "abbr", 4) == 0 || strncmp(e->d_name, "sym", 3) == 0))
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

static bool is_dir(const char *p)
{
    DIR *d = opendir(p);

    if (d == NULL)
        return false;
    closedir(d);
    return true;
}

static bool sayable(const clarus_langdata *d, const char *w) { return caps_sayable(d, (const uint8_t *)w, strlen(w)); }
static bool strict(const clarus_langdata *d, const char *w) { return caps_sayable_strict(d, (const uint8_t *)w, strlen(w)); }

int main(int argc, char **argv)
{
    static fx f;
    stats st = { 0, 0, 0, 0 };
    clarus_buf nm = CLARUS_BUF_INIT;

    if (fx_open(&f, &hooks) != 0)
        return clarus_test_end();
    if (en_abbr_ready(&f.L) != 0) {
        fprintf(stderr, "the tables of the package are not in the pack\n");
        clarus_test_failures++;
        fx_close(&f);
        return clarus_test_end();
    }

    /* a vowel letter makes a word of it (5.2); the strict test adds the openings and endings of syllables */
    /* (tokens of our own invention, and ordinary words, each chosen for a feature of the rule) */
    CHECK(sayable(&f.L, "plof") && sayable(&f.L, "grint") && sayable(&f.L, "vobbler") && sayable(&f.L, "TOVA"));
    CHECK(sayable(&f.L, "yes") && sayable(&f.L, "xplof") && sayable(&f.L, "gwy"));
    CHECK(!sayable(&f.L, "kfd") && !sayable(&f.L, "brkl") && !sayable(&f.L, "zzt") && !sayable(&f.L, "vvh"));
    CHECK(strict(&f.L, "plof") && strict(&f.L, "grint") && strict(&f.L, "TOVA") && strict(&f.L, "squid"));
    CHECK(strict(&f.L, "phrase") && strict(&f.L, "knight") && strict(&f.L, "yes") && strict(&f.L, "john"));
    CHECK(!strict(&f.L, "xplof") && !strict(&f.L, "KDO") && !strict(&f.L, "zqkplof"));
    CHECK(strict(&f.L, "rhythm") && strict(&f.L, "strengths"));
    CHECK(strict(&f.L, "Szczecin") && !strict(&f.L, "SZCZECIN"));
    CHECK(strict(&f.L, "Vlan") && !strict(&f.L, "VLAN"));
    CHECK(strict(&f.L, "SCHWA") && strict(&f.L, "LENGTH"));
    CHECK(!strict(&f.L, "SCHWX") && !strict(&f.L, "LENGQ"));

    /* Context disambiguates St, Dr, and months */
    {
        ab_context c = { NULL, 0, (const uint8_t *)"Paul", 4, true };

        CHECK_EQ(ab_pick_pos(&c), 1);                       /* St. Paul: saint */
        c.next = NULL; c.nnext = 0; c.prev = (const uint8_t *)"paul"; c.nprev = 4;
        CHECK_EQ(ab_pick_pos(&c), 0);                       /* Paul St.: street */
        c.next = (const uint8_t *)"MR.,"; c.nnext = 4;
        CHECK_EQ(ab_pick_pos(&c), 0);                       /* Paul St. MR., ... */
        c.next = (const uint8_t *)"Murray"; c.nnext = 6;
        CHECK_EQ(ab_pick_pos(&c), 1);
        CHECK(!ab_number_follows(&c));
        c.next = (const uint8_t *)"5"; c.nnext = 1;
        CHECK(ab_number_follows(&c));
        c.known = false;
        CHECK_EQ(ab_pick_pos(&c), 1);
    }

    /* the names of characters in the text modes */
    {
        clarus_front *fe = NULL;
        const uint8_t *s;
        size_t n;

        (void)fe;
        /* the Unicode names by the rules of tools/en-abbr/mksym.py */
        CHECK(sym_name(&f.L, '&', 0, &s, &n) && n == 9 && memcmp(s, "ampersand", 9) == 0);
        CHECK(sym_name(&f.L, '%', 0, &s, &n) && n == 7 && memcmp(s, "percent", 7) == 0);   /* SIGN dropped */
        CHECK(sym_name(&f.L, '$', 1, &s, &n) && n == 0);        /* silent when spelling */
        CHECK(sym_name(&f.L, '|', 1, &s, &n) && n == 0);        /* silent when spelling */
        CHECK(sym_name(&f.L, '\'', 1, &s, &n) && n == 10);      /* apostrophe: part of a spelling */
        CHECK(sym_name(&f.L, '(', 0, &s, &n) && n == 0);        /* a mark: the reader's pause */
        CHECK(sym_name(&f.L, '(', 2, &s, &n) && n == 16);       /* left parenthesis */
        CHECK(sym_name(&f.L, '/', 2, &s, &n) && n == 5 && memcmp(s, "slash", 5) == 0);    /* SOLIDUS: dictionary name */
        CHECK(!sym_name(&f.L, 'a', 0, &s, &n));
        CHECK(sym_name(&f.L, 0xE9, 0, &s, &n) && n == 7);       /* E acute */
        clarus_buf_clear(&nm);
    }

    if (argc > 1 && !(argc == 2 && is_dir(argv[1]))) {
        /* (tests/run.zig runs every test with the build directory as its one argument: that is not a text)
           `t_en_abbr --read ABBREVIATIONS BUILTIN TEXTMODE < lines`: how each line of the input is read, one
           line out for each, "text TAB words", for tools/en-abbr/gate.py (and for a hand with a question).
           With a single argument: how that text is read. */
        char line[2048];
        bool lines = argc == 5 && strcmp(argv[1], "--read") == 0;

        f.ts.abbreviations = lines ? (uint8_t)atoi(argv[2]) : 0;
        f.ts.builtin_dict = lines ? (uint8_t)atoi(argv[3]) : 1;
        f.ts.text_mode = lines ? (uint8_t)atoi(argv[4]) : 0;
        while (lines ? fgets(line, sizeof line, stdin) != NULL : argc > 1) {
            clarus_buf b = CLARUS_BUF_INIT;
            const char *text = lines ? line : argv[1];
            size_t k = strlen(text);

            if (lines && k > 0 && line[k - 1] == '\n')
                line[k - 1] = 0;
            clarus_input_clear(f.in);
            if (fx_feed(&f, text) == 0 && my_all(&f, &b) == 0 && b.p != NULL)
                printf("%s%s%s\n", lines ? text : "", lines ? "\t" : "", fx_compact((const char *)b.p));
            else
                printf("%s%s\n", lines ? text : "", lines ? "\t" : "");
            clarus_buf_free(&b);
            if (!lines)
                break;
        }
        fx_close(&f);
        return 0;
    }
    /* the spoken name of a character, as the front end asks for it in the spelling modes */
    {
        static const struct { uint8_t ch; int mode; const char *name; } names[] = {
            { '|', 1, "" }, { '$', 1, "" }, { '(', 1, "" }, { '(', 2, "left parenthesis" }, { '-', 2, "hyphen" },
            { '{', 2, "left curly bracket" }, { 'a', 2, "" }, { 'a', 3, "alfa" }, { 'z', 3, "zulu" }, { '5', 3, "" },
            { '(', 3, "left parenthesis" }, { '&', 0, "ampersand" }, { 0xE9, 0, "E acute" }, { 0xF1, 0, "N tilde" }
        };

        clarus_input_clear(f.in);
        CHECK_EQ(fx_feed(&f, "p q"), 0);
        CHECK_EQ(my_all(&f, &nm), 0);
        CHECK(seen_fe != NULL);
        clarus_buf_clear(&nm);
        for (size_t i = 0; i < sizeof names / sizeof names[0] && seen_fe != NULL; i++) {
            clarus_buf out = CLARUS_BUF_INIT;

            CHECK_EQ(en_char_name(seen_fe, names[i].ch, names[i].mode, &out), 0);
            CHECK(out.len == strlen(names[i].name) && (out.len == 0 || memcmp(out.p, names[i].name, out.len) == 0));
            clarus_buf_free(&out);
        }
        clarus_buf_clear(&nm);
    }
    /* rule SYM-3 of tools/en-abbr/mksym.py: in a word an accented letter is the letter of its
       decomposition, sharp s is ss and the ligatures their two letters; alone a letter is named with
       its mark. The same words as the plain spelling say, byte for byte. A token that holds a symbol
       as well is still cut at the symbol (the UTF-8 bytes of an e acute). Words of our own making. */
    {
        static const struct { const char *accented, *plain; } fold[] = {
            { "plof\xE9", "plofe" }, { "gr\xEFnt", "grint" }, { "vo\xDF" "el", "vossel" }, { "Bl\xEB", "Ble" },
            { "\xC6trop", "Aetrop" }, { "\xC6TROP", "AETROP" }, { "Pa\xF1ot", "Panot" }, { "\x9C" "blet", "oeblet" },
            { "PLOF\xC9", "PLOFE" }, { "plof\xE9s", "plofes" }, { "plof\xC3\xA9", "plofA\xA9" }
        };
        /* alone: the letter's name and the name of its mark, as the words they are read as */
        static const struct { const char *letter, *words; } alone[] = {
            { "\xE9", "e acute" }, { "\xC7", "c cedilla" }, { "\xDF", "sharp s" }, { "\xE6", "ay e" },
            { "\xE5", "ay ring" }, { "\xF8", "o stroke" }, { "\xF1", "n tilde" }
        };

        for (size_t i = 0; i < sizeof alone / sizeof alone[0]; i++) {
            clarus_buf a = CLARUS_BUF_INIT;

            clarus_input_clear(f.in);
            CHECK_EQ(fx_feed(&f, alone[i].letter), 0);
            CHECK_EQ(my_all(&f, &a), 0);
            if (a.p == NULL || strcmp(fx_compact((const char *)a.p), alone[i].words) != 0)
                fprintf(stderr, "alone %s: %s, want %s\n", alone[i].letter, a.p != NULL ? fx_compact((const char *)a.p) : "", alone[i].words);
            CHECK(a.p != NULL && strcmp(fx_compact((const char *)a.p), alone[i].words) == 0);
            clarus_buf_free(&a);
        }

        for (size_t i = 0; i < sizeof fold / sizeof fold[0]; i++) {
            clarus_buf a = CLARUS_BUF_INIT, b = CLARUS_BUF_INIT;
            char sa[512];

            clarus_input_clear(f.in);
            CHECK_EQ(fx_feed(&f, fold[i].accented), 0);
            CHECK_EQ(my_all(&f, &a), 0);
            snprintf(sa, sizeof sa, "%s", a.p != NULL ? fx_compact((const char *)a.p) : "");
            clarus_input_clear(f.in);
            CHECK_EQ(fx_feed(&f, fold[i].plain), 0);
            CHECK_EQ(my_all(&f, &b), 0);
            if (b.p == NULL || strcmp(sa, fx_compact((const char *)b.p)) != 0)
                fprintf(stderr, "accented %s: %s, plain %s: %s\n", fold[i].accented, sa, fold[i].plain, b.p != NULL ? fx_compact((const char *)b.p) : "");
            CHECK(b.p != NULL && strcmp(sa, fx_compact((const char *)b.p)) == 0);
            clarus_buf_free(&a);
            clarus_buf_free(&b);
        }
    }
    /* Possessive 's appended inside the last phoneme annotation of an entry */
    {
        static const struct { const char *tr, *want; } poss[] = {
            { "`[.1vOp]", "`[.1vOps]" }, { "`[.1vOg]", "`[.1vOgz]" }, { "`[.1vOz]", "`[.1vO.0zXz]" },
            { "`[.1vOS]", "`[.1vO.0SXz]" }, { "`[.1vOt]", "`[.1vOts]" }, { "`[.1vOv]", "`[.1vOvz]" },
            { "`[.1vOT]", "`[.1vOTs]" }, { "big `[.1vOg] dog", "" }, { "word", "" }, { "[.1vOp]", "" }
        };

        for (size_t i = 0; i < sizeof poss / sizeof poss[0]; i++) {
            uint8_t out[64];
            size_t m = ab_possessive_text((const uint8_t *)poss[i].tr, strlen(poss[i].tr), out, sizeof out);

            CHECK(m == strlen(poss[i].want) && memcmp(out, poss[i].want, m) == 0);
        }
        /* and through the front end: a caller's entry ending in an annotation takes the ending in it, one word */
        clarus_input_clear(f.in);
        fx_add(&f, CLARUS_DICT_MAIN, "vop", "`[.1vOp]");
        fx_add(&f, CLARUS_DICT_MAIN, "dogx", "big dog");
        CHECK_EQ(fx_feed(&f, "vop's"), 0);
        clarus_buf_clear(&nm);
        CHECK_EQ(my_all(&f, &nm), 0);
        CHECK(nm.p != NULL && strncmp(fx_compact((const char *)nm.p), "[pron]", 6) == 0);
        clarus_input_clear(f.in);
        CHECK_EQ(fx_feed(&f, "dogx's"), 0);
        clarus_buf_clear(&nm);
        CHECK_EQ(my_all(&f, &nm), 0);
        CHECK(nm.p != NULL && strstr(fx_compact((const char *)nm.p), "[pron]") == NULL);
    }
    run_dir(&f, "lang/enus/cases", &st);
    printf("abbr/sym cases: %d run, %d expected to fail (not ours to make pass), %d wait for the reader, %d failed\n",
           st.run, st.pending, st.reader, st.failed);
    CHECK(st.run >= 40);
    clarus_buf_free(&nm);
    fx_close(&f);
    return clarus_test_end();
}
