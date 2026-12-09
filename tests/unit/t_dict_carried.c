/*
 * tests/unit/t_dict_carried.c -- a carried dictionary compiled by the back end is found by
 * clarus_cdict_get. The fixture pack tests/vectors/dict/packs/carried (fixture pack zz: two main
 * entries, three in abbv, none in root) was compiled by clarus-datac from main-test.dict and
 * abbv-test.dict; here it is opened as the engine opens a pack. Also verifies that an unknown
 * section name is rejected cleanly without out-of-bounds reads.
 */
#include <stdlib.h>

#include "test.h"

#include "lang/langdata.h"
#include "text/dict_format.h"

static uint8_t *slurp(const char *path, size_t *size)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *buf;
    long n;

    if (fp == NULL)
        return NULL;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    buf = malloc(n > 0 ? (size_t)n : 1);
    if (buf == NULL || fread(buf, 1, (size_t)n, fp) != (size_t)n) {
        fclose(fp);
        free(buf);
        return NULL;
    }
    fclose(fp);
    *size = (size_t)n;
    return buf;
}

#define S(x) ((const uint8_t *)(x)), (sizeof(x) - 1)

static bool got(const clarus_langdata *L, int vol, const uint8_t *k, size_t kn, const char *want)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = clarus_cdict_get(L, vol, k, kn, &b);
    bool ok = want == NULL ? rc == 0
                           : rc == 1 && b.len == strlen(want) && memcmp(b.p, want, b.len) == 0;
    clarus_buf_free(&b);
    return ok;
}

int main(int argc, char **argv)
{
    char path[1024];
    size_t size = 0;
    uint8_t *bytes;
    static clarus_langdata L;

    if (argc < 2) {
        fprintf(stderr, "usage: t_dict_carried BUILD_DIR\n");
        return 1;
    }
    snprintf(path, sizeof path, "%s/tests/packs/dict-carried.pack", argv[1]);
    if ((bytes = slurp(path, &size)) == NULL) {
        fprintf(stderr, "%s: cannot be read (the build makes it from tests/vectors/dict/packs/carried)\n", path);
        return 1;
    }
    CHECK_EQ(clarus_langdata_open(&L, bytes, size, NULL, NULL), 0);
    CHECK_EQ(clarus_cdict_check(&L), 0);
    CHECK_EQ(clarus_cdict_count(&L, CLARUS_DICT_MAIN), 2);
    CHECK_EQ(clarus_cdict_count(&L, CLARUS_DICT_ROOT), 0);
    CHECK_EQ(clarus_cdict_count(&L, CLARUS_DICT_ABBV), 3);
    CHECK_EQ(clarus_cdict_count(&L, CLARUS_DICT_EXT), 0);
    CHECK(got(&L, CLARUS_DICT_MAIN, S("a1"), "aa"));
    CHECK(got(&L, CLARUS_DICT_MAIN, S("1"), "a"));
    CHECK(got(&L, CLARUS_DICT_MAIN, S("a"), NULL));            /* that one is abbv's */
    CHECK(got(&L, CLARUS_DICT_ABBV, S("a"), "a1a"));
    CHECK(got(&L, CLARUS_DICT_ABBV, S("1a"), "1a1"));
    CHECK(got(&L, CLARUS_DICT_ABBV, S("\xE9" "a"), "a1"));
    CHECK(got(&L, CLARUS_DICT_ROOT, S("a"), NULL));            /* a volume the language does not carry */
    CHECK(got(&L, CLARUS_DICT_MAIN, S("A1"), NULL));           /* exact bytes */
    CHECK(got(&L, CLARUS_DICT_MAIN, S(""), NULL));
    CHECK(got(&L, 9, S("a1"), NULL));
    {
        clarus_buf b = CLARUS_BUF_INIT;
        CHECK_EQ(clarus_cdict_get(NULL, CLARUS_DICT_MAIN, S("a1"), &b), 0);
        clarus_buf_free(&b);
    }

    /* a section that is no section: every prefix of a real one, and one with a lying head */
    {
        const clarus_pk_dirent *de = clarus_pack_find(&L.pack, "dict/abbv");
        const uint8_t *sec = de != NULL ? clarus_pack_data(&L.pack, de) : NULL;
        uint8_t tmp[512];

        CHECK(sec != NULL && de->size <= sizeof tmp);
        for (size_t n = 0; sec != NULL && n < de->size && n < sizeof tmp; n++) {
            uint8_t *c = malloc(n > 0 ? n : 1);        /* exactly n bytes: asan sees a read past it */
            const uint8_t *tr;
            size_t tn;

            memcpy(c, sec, n);
            CHECK(clarus_cdict_validate(c, n) != 0);
            (void)clarus_cdict_find(c, n, S("a"), &tr, &tn);
            free(c);
        }
        memcpy(tmp, sec, de->size);
        tmp[0] = 0xFF;                                  /* a count that does not fit */
        CHECK(clarus_cdict_validate(tmp, de->size) != 0);
        CHECK(clarus_cdict_find(tmp, de->size, S("a"), &(const uint8_t *){ NULL }, &(size_t){ 0 }) <= 0);
    }
    free(bytes);
    return clarus_test_end();
}
