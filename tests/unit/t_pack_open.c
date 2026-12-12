/*
 * The pack container (pack/pack.h): opening, finding and verifying, on packs laid out here by
 * hand in the layout the header gives, so that the test needs no compiler of data files. The
 * empty pack opens; a truncated one does not; a directory that is not what the compiler writes
 * is refused entry by entry; and the full check catches what the cheap one leaves.
 */
#include <stdint.h>
#include <string.h>

#include "pack/pack.h"
#include "test.h"

/* The empty pack exactly as tools/dev/gen-empty-pack.sh writes it for a language with no data
   file: the 32-byte header and nothing after it. */
static const union { uint64_t align; unsigned char b[32]; } empty = { .b = {
    'C', 'L', 'P', 'K', 1, 0, 0, 0, 32, 0, 0, 0, 0, 0, 0, 0, 0xC5, 0x9D, 0x1C, 0x81,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
} };

static union { uint64_t align; uint8_t b[1024]; } buf, work;
static size_t size;

/* A pack of three sections with a gap of padding after each:
     "alpha"   5 bytes   at 152
     "beta"    0 bytes   at 160
     "model/x" 12 bytes  at 160 */
static void build(void)
{
    clarus_pk_header h;
    clarus_pk_dirent d[3];

    memset(buf.b, 0, sizeof buf.b);
    memset(d, 0, sizeof d);
    strcpy(d[0].name, "alpha");
    d[0].offset = 152; d[0].size = 5; d[0].count = 5; d[0].schema = 1;
    strcpy(d[1].name, "beta");
    d[1].offset = 160; d[1].size = 0;
    strcpy(d[2].name, "model/x");
    d[2].offset = 160; d[2].size = 12; d[2].schema = 0xABCDEF01u;
    size = 176;
    memcpy(buf.b + 32, d, sizeof d);
    memcpy(buf.b + 152, "hello", 5);
    memcpy(buf.b + 160, "twelve bytes", 12);
    memset(&h, 0, sizeof h);
    memcpy(h.magic, "CLPK", 4);
    h.format = CLARUS_PACK_FORMAT;
    h.total_size = (uint32_t)size;
    h.nsection = 3;
    h.content_hash = clarus_pack_hash(buf.b + 32, size - 32, CLARUS_FNV_SEED);
    memcpy(buf.b, &h, sizeof h);
}

static clarus_pk_header *hdr(void)        { return (clarus_pk_header *)(void *)work.b; }
static clarus_pk_dirent *dir(int i)       { return (clarus_pk_dirent *)(void *)(work.b + 32) + i; }
static void fresh(void)                { memcpy(work.b, buf.b, sizeof work.b); }
static void rehash(void)               { hdr()->content_hash = clarus_pack_hash(work.b + 32, hdr()->total_size - 32, CLARUS_FNV_SEED); }

/* The damaged pack in `work` is refused by clarus_pack_open and leaves an empty view. */
static void refused(const char *what)
{
    clarus_pack p;
    int rc = clarus_pack_open(&p, work.b, size);

    if (rc != CLARUS_E_DATA)
        fprintf(stderr, "%s: opened with %s\n", what, clarus_err_name(rc));
    CHECK_EQ(rc, CLARUS_E_DATA);
    CHECK(p.base == NULL && p.dir == NULL && p.nsection == 0);
    CHECK(clarus_pack_find(&p, "alpha") == NULL);
    CHECK(clarus_pack_at(&p, 0) == NULL);
}

int main(void)
{
    clarus_pack p;
    const clarus_pk_dirent *d;

    /* FNV-1a, 32 bits: the published test values of the function. */
    CHECK_EQ(clarus_pack_hash("", 0, CLARUS_FNV_SEED), 0x811C9DC5u);
    CHECK_EQ(clarus_pack_hash("a", 1, CLARUS_FNV_SEED), 0xE40C292Cu);
    CHECK_EQ(clarus_pack_hash("foobar", 6, CLARUS_FNV_SEED), 0xBF9CF968u);
    /* chained: hashing in two pieces is hashing the whole */
    CHECK_EQ(clarus_pack_hash("bar", 3, clarus_pack_hash("foo", 3, CLARUS_FNV_SEED)), 0xBF9CF968u);

    /* ---- the empty pack is a pack like any other ---- */
    CHECK_EQ(clarus_pack_open(&p, empty.b, sizeof empty.b), CLARUS_E_OK);
    CHECK(p.nsection == 0 && p.size == 32);
    CHECK(clarus_pack_find(&p, "language") == NULL);
    CHECK(clarus_pack_find(&p, "") == NULL);
    CHECK(clarus_pack_at(&p, 0) == NULL);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_OK);
    /* ... and there is no shorter form */
    for (size_t n = 0; n < 32; n++) {
        CHECK_EQ(clarus_pack_open(&p, empty.b, n), CLARUS_E_DATA);
        CHECK(p.base == NULL);
    }

    /* ---- a pack with sections ---- */
    build();
    CHECK_EQ(clarus_pack_open(&p, buf.b, size), CLARUS_E_OK);
    CHECK_EQ(p.nsection, 3);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_OK);
    d = clarus_pack_find(&p, "alpha");
    CHECK(d != NULL && d->size == 5 && d->count == 5 && d->schema == 1);
    CHECK(d != NULL && memcmp(clarus_pack_data(&p, d), "hello", 5) == 0);
    d = clarus_pack_find(&p, "beta");
    CHECK(d != NULL && d->size == 0);
    d = clarus_pack_find(&p, "model/x");
    CHECK(d != NULL && d->size == 12 && d->schema == 0xABCDEF01u);
    CHECK(d != NULL && memcmp(clarus_pack_data(&p, d), "twelve bytes", 12) == 0);
    CHECK(d == clarus_pack_at(&p, 2));
    CHECK(clarus_pack_at(&p, 3) == NULL);
    /* exact names only */
    CHECK(clarus_pack_find(&p, "alph") == NULL);
    CHECK(clarus_pack_find(&p, "alphaa") == NULL);
    CHECK(clarus_pack_find(&p, "Alpha") == NULL);
    CHECK(clarus_pack_find(&p, "model/") == NULL);
    CHECK(clarus_pack_find(&p, "") == NULL);
    CHECK(clarus_pack_find(&p, NULL) == NULL);
    CHECK(clarus_pack_find(&p, "a-name-of-twenty-four-ch") == NULL);       /* longer than a name can be */
    CHECK(clarus_pack_find(NULL, "alpha") == NULL);

    /* ---- called wrongly ---- */
    CHECK_EQ(clarus_pack_open(NULL, buf.b, size), CLARUS_E_ARG);
    CHECK_EQ(clarus_pack_open(&p, NULL, size), CLARUS_E_ARG);
    fresh();
    memmove(work.b + 4, work.b, size);
    CHECK_EQ(clarus_pack_open(&p, work.b + 4, size), CLARUS_E_ARG);           /* not 8-byte aligned */
    CHECK(p.base == NULL);
    CHECK_EQ(clarus_pack_verify(NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_ARG);                           /* a view that never opened */

    /* ---- truncated: by any number of bytes, whatever the header then says ---- */
    for (size_t n = 0; n < size; n++) {
        CHECK_EQ(clarus_pack_open(&p, buf.b, n), CLARUS_E_DATA);
        if (n >= 32) {
            fresh();
            hdr()->total_size = (uint32_t)n;                            /* a header that agrees with the cut */
            CHECK_EQ(clarus_pack_open(&p, work.b, n), CLARUS_E_DATA);
        }
    }
    CHECK_EQ(clarus_pack_open(&p, buf.b, size + 8), CLARUS_E_DATA);          /* longer than it says */

    /* ---- a header or a directory that is not what the compiler writes ---- */
    fresh(); hdr()->magic[3] = 'k';                             refused("magic");
    fresh(); hdr()->format = CLARUS_PACK_FORMAT + 1;               refused("format");
    fresh(); hdr()->reserved[1] = 1;                            refused("reserved word");
    fresh(); hdr()->nsection = 4;                               refused("a section more than there is room for");
    fresh(); hdr()->nsection = 0x80000000u;                     refused("a count that would wrap");
    fresh(); dir(0)->name[0] = '\0';                            refused("an empty name");
    fresh(); memset(dir(0)->name, 'a', CLARUS_PACK_NAME_N);        refused("a name with no end");
    fresh(); dir(0)->name[10] = 'x';                            refused("a name with bytes after its end");
    fresh(); strcpy(dir(1)->name, "alpha");                     refused("a name twice");
    fresh(); strcpy(dir(0)->name, "zeta");                      refused("names out of order");
    fresh(); dir(0)->offset = 156;                              refused("an offset that is no multiple of 8");
    fresh(); dir(0)->offset = 144;                              refused("a section inside the directory");
    fresh(); dir(1)->offset = 152;                              refused("a section inside the one before");
    fresh(); dir(2)->size = 17;                                 refused("a section that ends beyond the pack");
    fresh(); dir(2)->offset = 184;                              refused("a section that begins beyond the pack");
    fresh(); dir(2)->offset = 0xFFFFFFF8u; dir(2)->size = 16;   refused("an offset and a size that wrap");

    /* ---- what only the full check sees ---- */
    fresh();
    work.b[153] ^= 1;                                           /* a byte of a section */
    CHECK_EQ(clarus_pack_open(&p, work.b, size), CLARUS_E_OK);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_DATA);
    fresh();
    work.b[158] = 1;                                            /* a byte between two sections */
    CHECK_EQ(clarus_pack_open(&p, work.b, size), CLARUS_E_OK);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_DATA);
    rehash();                                                   /* ... even with the hash made right */
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_DATA);
    fresh();
    work.b[174] = 1;                                            /* a byte after the last section */
    rehash();
    CHECK_EQ(clarus_pack_open(&p, work.b, size), CLARUS_E_OK);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_DATA);
    fresh();
    hdr()->content_hash ^= 0x100;
    CHECK_EQ(clarus_pack_open(&p, work.b, size), CLARUS_E_OK);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_DATA);
    /* a pack with a whole word of nothing after its last section is not what the compiler writes */
    fresh();
    hdr()->total_size = (uint32_t)size + 8;
    rehash();
    CHECK_EQ(clarus_pack_open(&p, work.b, size + 8), CLARUS_E_OK);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_DATA);
    /* and the sound pack still verifies after all that */
    fresh();
    CHECK_EQ(clarus_pack_open(&p, work.b, size), CLARUS_E_OK);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_OK);

    return clarus_test_end();
}
