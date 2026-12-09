/*
 * tests/unit/t_dict_lines.c -- what a reader of the dictionary file format finds in a file.
 *
 * Every case of tests/vectors/dict/lines-*.vec is read by the shared dictionary-file reader
 * (text/dict_format.h), whole and in pieces of one byte, and must yield the expected entries in order.
 */
#include "test.h"
#include "t_dict_vectors.h"

static void run(const vec_case *c, size_t step)
{
    clarus_pk_char store[256];
    int enc;
    vec_found fd;
    const clarus_pk_char *cs = vec_alphabet(c->alphabet, store, &enc);

    fd.charset = cs;
    fd.encoding = enc;
    if (vec_read(c->file.p, c->file.n, step, &fd) != 0) {
        CHECK(!"the reader ran out of memory");
        return;
    }
    if (fd.n != c->nwant)
        fprintf(stderr, "case %s (step %zu): %zu entries found, %zu wanted\n", c->id, step, fd.n,
                c->nwant);
    CHECK_EQ(fd.n, c->nwant);
    for (size_t i = 0; i < fd.n && i < c->nwant; i++) {
        bool ok = vec_same(&fd.entry[i].key, &c->want[i].key) && vec_same(&fd.entry[i].tr, &c->want[i].tr);
        if (!ok)
            fprintf(stderr, "case %s (step %zu): entry %zu differs\n", c->id, step, i);
        CHECK(ok);
    }
    vec_found_free(&fd);
}

int main(void)
{
    size_t total = 0;

    for (int f = 0; f < VEC_NFILES; f++) {
        vec_set set = { NULL, 0 };

        if (vec_load(vec_files[f], &set) != 0) {
            CHECK(!"a vector file loads");
            vec_free(&set);
            continue;
        }
        CHECK(set.n > 0);
        for (size_t i = 0; i < set.n; i++) {
            run(&set.c[i], 0);
            run(&set.c[i], 1);
            total++;
        }
        vec_free(&set);
    }
    CHECK(total >= 30);
    return clarus_test_end();
}
