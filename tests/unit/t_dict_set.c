/*
 * tests/unit/t_dict_set.c -- dictionary sets: every call and result code, the limits, the walk,
 * save and load, the reference count, and concurrent edits during a walk on another thread (under
 * -Dsanitize=thread); text/dict.h.
 */
#include <errno.h>

#include "test.h"
#include "t_dict_vectors.h"

#include <stdatomic.h>

#include "base/thread.h"
#include "text/dict_int.h"

#define S(x) ((const uint8_t *)(x)), (sizeof(x) - 1)
enum { ALL = 5 | 2 | 8 };           /* main, root and extension; abbv (bit 2) is the one in 5 */
#define V 0xF                        /* a language with all four volumes */

static bool has(clarus_dictset *d, int vol, unsigned v, const char *k, const char *want)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = clarus_dictset_get(d, vol, v, (const uint8_t *)k, strlen(k), &b);
    bool ok = want == NULL ? rc == CLARUS_DICT_NO_ENTRY
                           : rc == CLARUS_DICT_OK && b.len == strlen(want) && memcmp(b.p, want, b.len) == 0;
    clarus_buf_free(&b);
    return ok;
}

static void calls(void)
{
    clarus_dictset *d = clarus_dictset_new_enc(0x00010000, CLARUS_ENC_CP1252);
    clarus_buf b = CLARUS_BUF_INIT;
    uint8_t big[700];

    CHECK(d != NULL);
    CHECK_EQ(clarus_dictset_language(d), 0x00010000);
    CHECK_EQ(clarus_dictset_encoding(d), CLARUS_ENC_CP1252);
    CHECK_EQ(clarus_dictset_update(d, 0, V, S("Dr"), S("doctor")), CLARUS_DICT_OK);
    CHECK(has(d, 0, V, "Dr", "doctor"));
    CHECK(has(d, 0, V, "dr", NULL));                          /* case-sensitive */
    CHECK(has(d, 1, V, "Dr", NULL));                          /* volumes are apart */
    CHECK_EQ(clarus_dictset_update(d, 0, V, S("Dr"), S("drive")), CLARUS_DICT_OK);
    CHECK(has(d, 0, V, "Dr", "drive"));                       /* replaced */
    CHECK_EQ(clarus_dictset_count(d, 0), 1);
    /* deleting: whether or not it was there */
    CHECK_EQ(clarus_dictset_update(d, 0, V, S("Dr"), NULL, 0), CLARUS_DICT_OK);
    CHECK_EQ(clarus_dictset_update(d, 0, V, S("Dr"), NULL, 0), CLARUS_DICT_OK);
    CHECK_EQ(clarus_dictset_count(d, 0), 0);
    /* empty key, empty translation */
    CHECK_EQ(clarus_dictset_update(d, 0, V, S(""), S("x")), CLARUS_DICT_ACCESS);
    CHECK_EQ(clarus_dictset_update(d, 0, V, S("k"), S("")), CLARUS_DICT_ACCESS);
    CHECK_EQ(clarus_dictset_count(d, 0), 0);
    CHECK_EQ(clarus_dictset_get(d, 0, V, S(""), &b), CLARUS_DICT_NO_ENTRY);
    /* volumes: out of range is ACCESS, absent from the language BAD_VOLUME, judged before strings */
    CHECK_EQ(clarus_dictset_update(d, 4, V, S("k"), S("v")), CLARUS_DICT_ACCESS);
    CHECK_EQ(clarus_dictset_update(d, -1, V, S("k"), S("v")), CLARUS_DICT_ACCESS);
    CHECK_EQ(clarus_dictset_update(d, 1, 5, S("k"), S("v")), CLARUS_DICT_BAD_VOLUME);
    CHECK_EQ(clarus_dictset_update(d, 1, 5, S(""), S("")), CLARUS_DICT_BAD_VOLUME);
    CHECK_EQ(clarus_dictset_get(d, 1, 5, S("k"), &b), CLARUS_DICT_BAD_VOLUME);
    CHECK_EQ(clarus_dictset_get(d, 7, V, S("k"), &b), CLARUS_DICT_ACCESS);
    CHECK_EQ(clarus_dictset_count(d, 9), 0);
    CHECK(has(d, 2, V, "k", NULL));
    /* limits: a long key or translation is cut (and the cut key is the key) */
    memset(big, 'k', sizeof big);
    CHECK_EQ(clarus_dictset_update(d, 0, V, big, 300, big, 700), CLARUS_DICT_OK);
    clarus_buf_clear(&b);
    CHECK_EQ(clarus_dictset_get(d, 0, V, big, 128, &b), CLARUS_DICT_OK);
    CHECK_EQ(b.len, 512);
    CHECK_EQ(clarus_dictset_get(d, 0, V, big, 129, &b), CLARUS_DICT_NO_ENTRY);     /* a lookup is not cut */
    CHECK_EQ(clarus_dictset_update(d, 0, V, big, 129, NULL, 0), CLARUS_DICT_OK);   /* nor a delete, but it cuts */
    CHECK_EQ(clarus_dictset_count(d, 0), 0);
    /* the walk */
    for (char c = 'a'; c <= 'e'; c++) {
        char k[2] = { c, 0 };
        CHECK_EQ(clarus_dictset_update(d, 3, V, (const uint8_t *)k, 1, (const uint8_t *)k, 1), CLARUS_DICT_OK);
    }
    {
        uint32_t cur = 0;
        int seen = 0;
        clarus_buf k = CLARUS_BUF_INIT, t = CLARUS_BUF_INIT;

        while (clarus_dictset_walk(d, 3, V, &cur, &k, &t) == CLARUS_DICT_OK)
            seen++;
        CHECK_EQ(seen, 5);
        CHECK_EQ(k.len, 5);
        CHECK_EQ(t.len, 5);
        CHECK_EQ(clarus_dictset_walk(d, 3, V, &cur, &k, &t), CLARUS_DICT_NO_ENTRY);
        CHECK_EQ(k.len, 5);                                 /* nothing grew on failure */
        cur = 0;
        CHECK_EQ(clarus_dictset_walk(d, 0, V, &cur, &k, &t), CLARUS_DICT_NO_ENTRY);     /* empty volume */
        CHECK_EQ(clarus_dictset_walk(d, 1, 5, &cur, &k, &t), CLARUS_DICT_BAD_VOLUME);
        clarus_buf_free(&k);
        clarus_buf_free(&t);
    }
    clarus_buf_free(&b);
    clarus_dictset_release(d);
}

/* Entries present throughout a walk appear once whatever is added, replaced or deleted meanwhile. */
static void walk_edit(void)
{
    clarus_dictset *d = clarus_dictset_new_enc(1, CLARUS_ENC_CP1252);
    clarus_buf k = CLARUS_BUF_INIT, t = CLARUS_BUF_INIT;
    uint32_t cur = 0;
    int seen[10] = { 0 };

    for (int i = 0; i < 10; i++) {
        char key[3] = { (char)('a' + i), 0, 0 };
        clarus_dictset_update(d, 0, V, (const uint8_t *)key, 1, S("t"));
    }
    for (int step = 0; clarus_dictset_walk(d, 0, V, &cur, &k, &t) == CLARUS_DICT_OK; step++) {
        int i = k.p[k.len - 1] - 'a';
        if (i >= 0 && i < 10)
            seen[i]++;
        clarus_buf_clear(&k);
        clarus_buf_clear(&t);
        if (step == 2) {
            clarus_dictset_update(d, 0, V, S("a"), S("new"));       /* replace one passed */
            clarus_dictset_update(d, 0, V, S("j"), S("new"));       /* replace one to come */
            clarus_dictset_update(d, 0, V, S("zz"), S("late"));     /* add */
            clarus_dictset_update(d, 0, V, S("a"), NULL, 0);        /* delete one passed */
        }
    }
    for (int i = 1; i < 10; i++)
        CHECK_EQ(seen[i], 1);
    clarus_buf_free(&k);
    clarus_buf_free(&t);
    clarus_dictset_release(d);
}

static void utf8_cut(void)
{
    clarus_dictset *d = clarus_dictset_new_enc(1, CLARUS_ENC_UTF8_MAPPED);
    uint8_t tr[600];
    clarus_buf b = CLARUS_BUF_INIT;

    for (size_t i = 0; i + 1 < sizeof tr; i += 2) {         /* "ą" ... */
        tr[i] = 0xC4;
        tr[i + 1] = 0x85;
    }
    CHECK_EQ(clarus_dictset_update(d, 0, V, S("k"), tr, 599), CLARUS_DICT_OK);
    CHECK_EQ(clarus_dictset_get(d, 0, V, S("k"), &b), CLARUS_DICT_OK);
    CHECK_EQ(b.len, 512);                                   /* 256 whole characters */
    memmove(tr + 1, tr, 598);
    tr[0] = 'x';                                            /* now the 512th byte is mid-character */
    CHECK_EQ(clarus_dictset_update(d, 0, V, S("j"), tr, 599), CLARUS_DICT_OK);
    clarus_buf_clear(&b);
    CHECK_EQ(clarus_dictset_get(d, 0, V, S("j"), &b), CLARUS_DICT_OK);
    CHECK_EQ(b.len, 511);
    CHECK(b.p[510] == 0x85 && b.p[509] == 0xC4);
    clarus_buf_free(&b);
    clarus_dictset_release(d);
}

static void refs(void)
{
    clarus_dictset *d = clarus_dictset_new_enc(1, CLARUS_ENC_CP1252);

    clarus_dictset_update(d, 0, V, S("k"), S("v"));
    clarus_dictset_retain(d);
    clarus_dictset_release(d);                                 /* the handle's reference is gone */
    CHECK(has(d, 0, V, "k", "v"));                          /* the set outlives it */
    clarus_dictset_release(d);                                 /* freed here (asan sees a leak or a double free) */
    clarus_dictset_release(NULL);
}

/* One directory, made without a shell (the system's own call: Windows' takes no mode). */
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#include <sys/stat.h>
#define make_dir(p) mkdir((p), 0777)
#endif

static char path[1024];
static const char *tmp(const char *name, const char *bytes, size_t n)
{
    FILE *f;
    snprintf(path, sizeof path, "%s", name);
    if (bytes != NULL && (f = fopen(path, "wb")) != NULL) {
        fwrite(bytes, 1, n, f);
        fclose(f);
    }
    return path;
}

static void files(const char *dir)
{
    char base[900], a[1000], b[1000];
    static clarus_pk_char cs[256];     /* static: the frame stays in budget under clang at -O0 */
    clarus_dictset *d = clarus_dictset_new_enc(1, CLARUS_ENC_CP1252);
    clarus_dictset *e = clarus_dictset_new_enc(1, CLARUS_ENC_CP1252);
    clarus_buf k = CLARUS_BUF_INIT, t = CLARUS_BUF_INIT, k2 = CLARUS_BUF_INIT, t2 = CLARUS_BUF_INIT;
    uint32_t c1 = 0, c2 = 0;
    const char text[] = "Dr\tdoctor\n  st \tstreet  \t x\n\nbad\tx\x01\nlast\tone";

    vec_alphabet_west(cs);
    snprintf(base, sizeof base, "%s/tests/tmp", dir);
    snprintf(a, sizeof a, "%s/dict-a.txt", base);
    snprintf(b, sizeof b, "%s/dict-b.txt", base);
    CHECK(make_dir(base) == 0 || errno == EEXIST);              /* BUILD_DIR/tests is there */
    tmp(a, text, sizeof text - 1);
    CHECK_EQ(clarus_dictset_load(d, 0, V, a, cs), CLARUS_DICT_OK);
    CHECK_EQ(clarus_dictset_count(d, 0), 3);
    CHECK(has(d, 0, V, "Dr", "doctor"));
    CHECK(has(d, 0, V, "st", "street    x"));
    CHECK(has(d, 0, V, "last", "one"));                      /* last line without trailing LF */
    CHECK(has(d, 0, V, "bad", NULL));
    /* loading adds, and a later key replaces */
    tmp(b, "Dr\tdrive\nnew\tn\n", 15);
    CHECK_EQ(clarus_dictset_load(d, 0, V, b, cs), CLARUS_DICT_OK);
    CHECK(has(d, 0, V, "Dr", "drive"));
    CHECK_EQ(clarus_dictset_count(d, 0), 4);
    /* save then load is the identity, in order */
    CHECK_EQ(clarus_dictset_save(d, 0, V, b), CLARUS_DICT_OK);
    CHECK_EQ(clarus_dictset_load(e, 0, V, b, cs), CLARUS_DICT_OK);
    CHECK_EQ(clarus_dictset_count(e, 0), 4);
    for (;;) {
        int r1 = clarus_dictset_walk(d, 0, V, &c1, &k, &t), r2 = clarus_dictset_walk(e, 0, V, &c2, &k2, &t2);
        CHECK_EQ(r1, r2);
        if (r1 != CLARUS_DICT_OK)
            break;
    }
    CHECK(k.len == k2.len && memcmp(k.p, k2.p, k.len) == 0);
    CHECK(t.len == t2.len && memcmp(t.p, t2.p, t.len) == 0);
    /* an empty volume saves as an empty file */
    CHECK_EQ(clarus_dictset_save(d, 2, V, b), CLARUS_DICT_OK);
    {
        FILE *f = fopen(b, "rb");
        CHECK(f != NULL);
        if (f) {
            CHECK_EQ(fgetc(f), EOF);
            fclose(f);
        }
    }
    /* failures change nothing */
    CHECK_EQ(clarus_dictset_load(d, 0, V, "/nonexistent/dict.txt", cs), CLARUS_DICT_ACCESS);
    CHECK_EQ(clarus_dictset_load(d, 0, V, base, cs), CLARUS_DICT_ACCESS);           /* directory path is refused */
    CHECK_EQ(clarus_dictset_load(d, 4, V, a, cs), CLARUS_DICT_ACCESS);
    CHECK_EQ(clarus_dictset_load(d, 1, 5, a, cs), CLARUS_DICT_ACCESS);              /* never BAD_VOLUME */
    CHECK_EQ(clarus_dictset_save(d, 1, 5, b), CLARUS_DICT_ACCESS);
    CHECK_EQ(clarus_dictset_save(d, 0, V, "/nonexistent/dir/x"), CLARUS_DICT_ACCESS);
    CHECK_EQ(clarus_dictset_count(d, 0), 4);
    /* long paths are not rejected up front */
    {
        char longn[600];
        memset(longn, 'n', sizeof longn - 1);
        longn[sizeof longn - 1] = 0;
        CHECK_EQ(clarus_dictset_load(d, 0, V, longn, cs), CLARUS_DICT_ACCESS);      /* absent, not refused for length */
    }
    /* an empty file loads nothing and succeeds; NULL charset drops no line */
    tmp(b, "", 0);
    CHECK_EQ(clarus_dictset_load(d, 0, V, b, cs), CLARUS_DICT_OK);
    tmp(b, "q\t\x01z\n", 5);
    CHECK_EQ(clarus_dictset_load(d, 3, V, b, NULL), CLARUS_DICT_OK);
    CHECK_EQ(clarus_dictset_count(d, 3), 1);
    clarus_buf_free(&k); clarus_buf_free(&t); clarus_buf_free(&k2); clarus_buf_free(&t2);
    clarus_dictset_release(d);
    clarus_dictset_release(e);
}

/* ---- two threads -------------------------------------------------------------------------- */

typedef struct shared { clarus_dictset *d; atomic_int stop; } shared;

static void editor(void *arg)
{
    shared *s = arg;
    for (int i = 0; i < 20000; i++) {
        char k[8];
        int n = snprintf(k, sizeof k, "w%d", i % 50);
        if (i % 3 == 2)
            clarus_dictset_update(s->d, 0, V, (const uint8_t *)k, (size_t)n, NULL, 0);
        else
            clarus_dictset_update(s->d, 0, V, (const uint8_t *)k, (size_t)n, S("value"));
    }
    atomic_store(&s->stop, 1);
}

static void threads(void)
{
    shared s = { clarus_dictset_new_enc(1, CLARUS_ENC_CP1252), 0 };
    clarus_thread th;
    clarus_buf k = CLARUS_BUF_INIT, t = CLARUS_BUF_INIT, g = CLARUS_BUF_INIT;
    int walks = 0;

    for (int i = 0; i < 20; i++) {
        char key[8];
        int n = snprintf(key, sizeof key, "p%d", i);
        clarus_dictset_update(s.d, 0, V, (const uint8_t *)key, (size_t)n, S("stable"));
    }
    CHECK_EQ(clarus_thread_start(&th, editor, &s, 0), 0);
    while (!atomic_load(&s.stop) || walks < 3) {
        uint32_t cur = 0;
        int stable = 0;
        clarus_buf_clear(&k);
        while (clarus_dictset_walk(s.d, 0, V, &cur, &k, &t) == CLARUS_DICT_OK) {
            if (k.p[k.len - 1] != 0 && t.len >= 6 && memcmp(t.p + t.len - 6, "stable", 6) == 0)
                stable++;
            clarus_buf_clear(&k);
            clarus_buf_clear(&t);
        }
        CHECK_EQ(stable, 20);       /* an entry present throughout appears exactly once */
        clarus_buf_clear(&g);
        clarus_dictset_get(s.d, 0, V, S("w7"), &g);
        walks++;
        if (walks > 100000)
            break;
    }
    clarus_thread_join(&th);
    clarus_buf_free(&k); clarus_buf_free(&t); clarus_buf_free(&g);
    clarus_dictset_release(s.d);
}

int main(int argc, char **argv)
{
    calls();
    walk_edit();
    utf8_cut();
    refs();
    files(argc > 1 ? argv[1] : "build");
    threads();
    return clarus_test_end();
}
