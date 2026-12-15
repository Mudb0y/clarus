/*
 * t_dict -- dictionaries: entries in UTF-8, tables a language has or not, walking, a file
 * written and read back, and an engine reading words through one.
 */
#include "check.h"

typedef struct { char keys[8][32]; size_t n; int stop_at; } walk;

static int on_entry(void *user, const char *key, const char *value)
{
    walk *w = user;

    (void)value;
    if (w->n < 8)
        snprintf(w->keys[w->n], sizeof w->keys[0], "%s", key);
    w->n++;
    return w->stop_at != 0 && (int)w->n == w->stop_at;
}

static void entries(void)
{
    clarus_dict *d = NULL;
    char *v = NULL;
    walk w;

    CHECK_OK(clarus_dict_new("en-US", &d));
    if (d == NULL)
        return;
    CHECK(clarus_dict_language(d) == clarus_language_find("en-US"));
    CHECK(clarus_dict_has_table(d, CLARUS_DICT_WORDS));
    CHECK(!clarus_dict_has_table(d, (clarus_dict_table)7));
    CHECK(clarus_dict_count(d, CLARUS_DICT_WORDS) == 0);

    CHECK_OK(clarus_dict_set(d, CLARUS_DICT_WORDS, "tomato", "`[.0tx.1ma.0to]"));
    CHECK_OK(clarus_dict_set(d, CLARUS_DICT_WORDS, "café", "coffee shop"));
    CHECK_OK(clarus_dict_set(d, CLARUS_DICT_WORDS, "zebra", "zeh bra"));
    CHECK(clarus_dict_count(d, CLARUS_DICT_WORDS) == 3);
    CHECK_OK(clarus_dict_lookup(d, CLARUS_DICT_WORDS, "café", &v));
    CHECK(v != NULL && strcmp(v, "coffee shop") == 0);
    clarus_free(v);
    CHECK_OK(clarus_dict_set(d, CLARUS_DICT_WORDS, "zebra", "zee bra"));      /* replaced */
    CHECK(clarus_dict_count(d, CLARUS_DICT_WORDS) == 3);
    CHECK_OK(clarus_dict_lookup(d, CLARUS_DICT_WORDS, "zebra", &v));
    CHECK(v != NULL && strcmp(v, "zee bra") == 0);
    clarus_free(v);
    v = (char *)1;
    CHECK_IS(clarus_dict_lookup(d, CLARUS_DICT_WORDS, "Zebra", &v), CLARUS_ERR_NOT_FOUND);   /* exact */
    CHECK(v == NULL);

    /* refused: empty, malformed, a line break, a tab in a key, a table out of range */
    CHECK_IS(clarus_dict_set(d, CLARUS_DICT_WORDS, "", "x"), CLARUS_ERR_INVALID_ARGUMENT);
    CHECK_IS(clarus_dict_set(d, CLARUS_DICT_WORDS, "x", ""), CLARUS_ERR_INVALID_ARGUMENT);
    CHECK_IS(clarus_dict_set(d, CLARUS_DICT_WORDS, "caf\xC3", "x"), CLARUS_ERR_INVALID_ARGUMENT);
    CHECK_IS(clarus_dict_set(d, CLARUS_DICT_WORDS, "a\nb", "x"), CLARUS_ERR_INVALID_ARGUMENT);
    CHECK_IS(clarus_dict_set(d, CLARUS_DICT_WORDS, "a\tb", "x"), CLARUS_ERR_INVALID_ARGUMENT);
    CHECK_IS(clarus_dict_set(d, CLARUS_DICT_WORDS, "x", "y\r"), CLARUS_ERR_INVALID_ARGUMENT);
    CHECK_IS(clarus_dict_set(d, (clarus_dict_table)9, "x", "y"), CLARUS_ERR_INVALID_ARGUMENT);
    CHECK(clarus_dict_count(d, CLARUS_DICT_WORDS) == 3);

    /* walking: in the order the keys came, and stopping when asked */
    memset(&w, 0, sizeof w);
    CHECK_OK(clarus_dict_foreach(d, CLARUS_DICT_WORDS, on_entry, &w));
    CHECK(w.n == 3 && strcmp(w.keys[0], "tomato") == 0 && strcmp(w.keys[1], "café") == 0 &&
          strcmp(w.keys[2], "zebra") == 0);
    memset(&w, 0, sizeof w);
    w.stop_at = 2;
    CHECK_OK(clarus_dict_foreach(d, CLARUS_DICT_WORDS, on_entry, &w));
    CHECK(w.n == 2);

    CHECK_OK(clarus_dict_remove(d, CLARUS_DICT_WORDS, "tomato"));
    CHECK_IS(clarus_dict_remove(d, CLARUS_DICT_WORDS, "tomato"), CLARUS_ERR_NOT_FOUND);
    CHECK(clarus_dict_count(d, CLARUS_DICT_WORDS) == 2);
    clarus_dict_free(d);

    /* a table the language has not (Japanese has none) */
    for (size_t i = 0; i < clarus_language_count(); i++) {
        const clarus_language *l = clarus_language_get(i);

        CHECK_OK(clarus_dict_new(l->tag, &d));
        if (d == NULL)
            continue;
        for (int t = CLARUS_DICT_WORDS; t <= CLARUS_DICT_EXTENDED; t++)
            if (!clarus_dict_has_table(d, (clarus_dict_table)t)) {
                CHECK_IS(clarus_dict_set(d, (clarus_dict_table)t, "x", "y"), CLARUS_ERR_UNSUPPORTED);
                CHECK(clarus_dict_count(d, (clarus_dict_table)t) == 0);
            }
        clarus_dict_free(d);
    }
}

static void files(const char *build)
{
    clarus_dict *d = NULL, *e = NULL;
    char path[512], *v = NULL;
    FILE *f;
    walk w;

    snprintf(path, sizeof path, "%s/tests/api/t_dict.tsv", build);
    CHECK_OK(clarus_dict_new("de-DE", &d));
    CHECK_OK(clarus_dict_new("de-DE", &e));
    if (d == NULL || e == NULL)
        return;
    CHECK_OK(clarus_dict_set(d, CLARUS_DICT_WORDS, "Grüße", "Gruesse"));
    CHECK_OK(clarus_dict_set(d, CLARUS_DICT_WORDS, "Straße", "Strasse"));
    CHECK_OK(clarus_dict_save(d, CLARUS_DICT_WORDS, path));
    CHECK_OK(clarus_dict_load(e, CLARUS_DICT_WORDS, path));
    CHECK(clarus_dict_count(e, CLARUS_DICT_WORDS) == 2);
    CHECK_OK(clarus_dict_lookup(e, CLARUS_DICT_WORDS, "Grüße", &v));
    CHECK(v != NULL && strcmp(v, "Gruesse") == 0);
    clarus_free(v);
    memset(&w, 0, sizeof w);
    CHECK_OK(clarus_dict_foreach(e, CLARUS_DICT_WORDS, on_entry, &w));
    CHECK(w.n == 2 && strcmp(w.keys[0], "Grüße") == 0);

    /* a file written by hand: blank lines and lines without a tab are passed over */
    f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        fputs("Haus\tHaeuschen\n\nno tab here\nBaum\tBaeumchen\n", f);
        fclose(f);
    }
    CHECK_OK(clarus_dict_load(e, CLARUS_DICT_WORDS, path));
    CHECK(clarus_dict_count(e, CLARUS_DICT_WORDS) == 4);
    remove(path);
    CHECK_IS(clarus_dict_load(e, CLARUS_DICT_WORDS, path), CLARUS_ERR_IO);
    CHECK(clarus_dict_count(e, CLARUS_DICT_WORDS) == 4);
    snprintf(path, sizeof path, "%s/tests/api/no/such/dir/t_dict.tsv", build);
    CHECK_IS(clarus_dict_save(d, CLARUS_DICT_WORDS, path), CLARUS_ERR_IO);
    clarus_dict_free(d);
    clarus_dict_free(e);
}

static void in_an_engine(void)
{
    static recorder r;
    clarus_engine *e = rec_engine("en-US", &r);
    clarus_dict *d = NULL;
    char *plain = NULL, *ph = NULL;

    CHECK_OK(clarus_engine_phonemize(e, "A tomato.", CLARUS_NUL_TERMINATED, 0, &plain));
    CHECK_OK(clarus_dict_new("en-US", &d));
    if (d == NULL || plain == NULL)
        return;
    CHECK_OK(clarus_dict_set(d, CLARUS_DICT_WORDS, "tomato", "`[.0tx.1ma.0to]"));
    CHECK_OK(clarus_engine_use_dict(e, d));
    clarus_dict_free(d);                    /* the engine keeps what it uses */
    CHECK_OK(clarus_engine_phonemize(e, "A tomato.", CLARUS_NUL_TERMINATED, 0, &ph));
    CHECK(ph != NULL && strstr(ph, "tx.1ma.0to") != NULL && strcmp(ph, plain) != 0);
    clarus_free(ph);
    CHECK_OK(clarus_engine_speak(e, "A tomato.", CLARUS_NUL_TERMINATED, 0));
    CHECK(r.samples > 0);
    rec_clear(&r);
    CHECK_OK(clarus_engine_drop_dict(e, "en-US"));
    CHECK_OK(clarus_engine_phonemize(e, "A tomato.", CLARUS_NUL_TERMINATED, 0, &ph));
    CHECK(ph != NULL && strcmp(ph, plain) == 0);
    clarus_free(ph);
    CHECK_IS(clarus_engine_drop_dict(e, "xx-YY"), CLARUS_ERR_UNSUPPORTED);
    CHECK_OK(clarus_engine_drop_dict(e, NULL));

    /* a word with a character beyond ASCII, in a language whose own alphabet is one byte */
    if (clarus_language_find("de-DE") != NULL && strcmp(clarus_language_find("de-DE")->tag, "de-DE") == 0) {
        clarus_engine *g = rec_engine("de-DE", NULL);

        CHECK_OK(clarus_dict_new("de-DE", &d));
        CHECK_OK(clarus_engine_phonemize(g, "Grüße.", CLARUS_NUL_TERMINATED, 0, &ph));
        clarus_free(ph);
        CHECK_OK(clarus_dict_set(d, CLARUS_DICT_WORDS, "Grüße", "Hallo"));
        CHECK_OK(clarus_engine_use_dict(g, d));
        {
            char *a = NULL, *b = NULL;

            CHECK_OK(clarus_engine_phonemize(g, "Grüße.", CLARUS_NUL_TERMINATED, 0, &a));
            CHECK_OK(clarus_engine_phonemize(g, "Hallo.", CLARUS_NUL_TERMINATED, 0, &b));
            CHECK(a != NULL && b != NULL && strcmp(a, b) == 0);
            clarus_free(a);
            clarus_free(b);
        }
        clarus_dict_free(d);
        clarus_engine_free(g);
    }
    clarus_free(plain);
    clarus_engine_free(e);
}

int main(int argc, char **argv)
{
    const char *build = argc > 1 ? argv[1] : "build/release";

    entries();
    files(build);
    in_an_engine();
    return check_end("t_dict");
}
