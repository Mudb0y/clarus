/*
 * tests/unit/t_lang_data.c -- a language's compiled data, opened (lang/langdata.h).
 *
 * Packs are put together here by hand from the layouts of pack/pack.h and pack/schema.h, so that
 * the test needs no data compiler: the empty pack, a pack with every standard section, and packs
 * with one thing wrong each. What is held: an absent section is not an error and leaves its
 * member empty; a section that does not fit its layout is; the look-ups by symbol, by sound name
 * and by category name find what is there and nothing else, names that fill their field to its
 * last byte included.
 */
#include "test.h"
#include "t_utt_fixture.h"

#include "lang/lang.h"
#include "lang/langdata.h"
#include "pack/pack.h"
#include "pack/schema.h"

typedef struct sec {
    const char *name;
    const void *data;
    uint32_t    size, count, schema;
} sec;

static _Alignas(8) uint8_t pack[1 << 15];

/* Lays a pack out in `pack`: header, directory, sections at multiples of eight. The directory is
   in the order of the sections' names and the sections lie in the directory's order, as the data
   compiler writes a pack. Returns its size. */
static size_t build(const sec *given, uint32_t n)
{
    enum { MAXSEC = 16 };
    sec s[MAXSEC];
    clarus_pk_header h;
    size_t off = sizeof h + (size_t)n * sizeof(clarus_pk_dirent);
    if (n > MAXSEC)
        return 0;
    for (uint32_t i = 0; i < n; i++) {          /* an insertion sort by name */
        uint32_t k = i;
        while (k > 0 && strcmp(s[k - 1].name, given[i].name) > 0) {
            s[k] = s[k - 1];
            k--;
        }
        s[k] = given[i];
    }
    memset(pack, 0, sizeof pack);
    memset(&h, 0, sizeof h);
    memcpy(h.magic, CLARUS_PACK_MAGIC, 4);
    h.format = CLARUS_PACK_FORMAT;
    h.nsection = n;
    off = (off + 7u) & ~(size_t)7u;
    for (uint32_t i = 0; i < n; i++) {
        clarus_pk_dirent d;
        memset(&d, 0, sizeof d);
        strncpy(d.name, s[i].name, CLARUS_PACK_NAME_N - 1);
        d.offset = (uint32_t)off;
        d.size = s[i].size;
        d.count = s[i].count;
        d.schema = s[i].schema;
        memcpy(pack + sizeof h + (size_t)i * sizeof d, &d, sizeof d);
        if (s[i].size != 0)
            memcpy(pack + off, s[i].data, s[i].size);
        off = (off + s[i].size + 7u) & ~(size_t)7u;
    }
    h.total_size = (uint32_t)off;
    h.content_hash = clarus_pack_hash(pack + sizeof h, off - sizeof h, CLARUS_FNV_SEED);
    memcpy(pack, &h, sizeof h);
    return off;
}

static bool all_empty(const clarus_langdata *d)
{
    static const clarus_langdata zero;
    return memcmp(d, &zero, sizeof zero) == 0;
}

int main(void)
{
    static clarus_pk_phoneme phonemes[FX_NPH + 1];
    static clarus_pk_presets presets;
    static clarus_pk_setup setup[2];
    static clarus_pk_char charset[256];
    static clarus_pk_code codes[5];
    static const uint8_t model[16] = { 'm', 'o', 'd', 'e', 'l' };
    clarus_langdata d;
    size_t n;
    int32_t number;

    memcpy(phonemes, fx_phonemes, sizeof fx_phonemes);
    memcpy(phonemes[FX_NPH].sym, "abcdef", 6);          /* a symbol that fills its field */
    presets.reported[2].v[6] = 55;
    setup[1].rate_hz = 8000;
    for (int i = 0; i < 256; i++)
        charset[i].lower = (uint8_t)i;
    strcpy(codes[0].column, "w_accent");   strcpy(codes[0].name, CLARUS_CODE_NUCLEAR_MIN);  codes[0].number = 3;
    strcpy(codes[1].column, "p_type");     strcpy(codes[1].name, "statement");           codes[1].number = 0;
    strcpy(codes[2].column, "p_type");     strcpy(codes[2].name, "yes-no");              codes[2].number = 3;
    strcpy(codes[3].column, "w_accent");   strcpy(codes[3].name, "reduced");             codes[3].number = -2;
    memcpy(codes[4].column, "twelve_chars", 12);        /* both fields filled to the last byte */
    memcpy(codes[4].name, "sixteen_chars_xx", 16);
    codes[4].number = 77;

    const sec full[] = {
        { "language", &fx_facts,  sizeof fx_facts,   0,          CLARUS_PK_LAYOUT },
        { "phonemes", phonemes,   sizeof phonemes,   FX_NPH + 1, CLARUS_PK_LAYOUT },
        { "sounds",   fx_sounds,  sizeof fx_sounds,  FX_NSN,     CLARUS_PK_LAYOUT },
        { "presets",  &presets,   sizeof presets,    0,          CLARUS_PK_LAYOUT },
        { "setup",    setup,      sizeof setup,      2,          CLARUS_PK_LAYOUT },
        { "codes",    codes,      sizeof codes,      5,          CLARUS_PK_LAYOUT },
        { "charset",  charset,    sizeof charset,    256,        CLARUS_PK_LAYOUT },
        { "table/x",  "zzzz",     4,                 0,          CLARUS_PK_LAYOUT }    /* not ours to resolve */
    };
    enum { NFULL = CLARUS_COUNT(full) };

    /* arguments, before anything is opened */
    CHECK_EQ(clarus_langdata_open(NULL, pack, 32, NULL, NULL), CLARUS_E_ARG);
    memset(&d, 0xAA, sizeof d);
    CHECK_EQ(clarus_langdata_open(&d, NULL, 32, NULL, NULL), CLARUS_E_ARG);
    CHECK(all_empty(&d));
    CHECK_EQ(clarus_langdata_phoneme(NULL, (const uint8_t *)"a", 1), -1);
    CHECK_EQ(clarus_langdata_sound(NULL, (const uint8_t *)"a", 1), -1);
    CHECK_STR(clarus_model_name[CLARUS_MODEL_REALISE], "model/realise");
    CHECK_STR(clarus_model_name[CLARUS_MODEL_TIMING], "model/timing");
    CHECK_STR(clarus_model_name[CLARUS_MODEL_PITCH], "model/pitch");
    CHECK_STR(clarus_model_name[CLARUS_MODEL_TARGETS], "model/targets");
    CHECK_STR(clarus_model_name[CLARUS_MODEL_VOICE], "model/voice");

    /* ---- the empty pack is a pack like any other: it opens, and holds nothing ---- */
    n = build(NULL, 0);
    CHECK_EQ(n, 32);
    int rc = clarus_langdata_open(&d, pack, n, NULL, NULL);
    SKIP_IF_NOSYS(rc, "pack/pack.c");
    CHECK_EQ(rc, CLARUS_E_OK);
    CHECK(d.inv.facts == NULL && d.inv.phoneme == NULL && d.inv.sound == NULL);
    CHECK_EQ(d.inv.nphoneme + d.inv.nsound + d.nsetup + d.ncode, 0);
    CHECK(d.presets == NULL && d.setup == NULL && d.code == NULL && d.charset == NULL);
    for (int i = 0; i < CLARUS_MODEL_N; i++)
        CHECK(!d.has_model[i] && d.model[i].blob == NULL);
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"a", 1), -1);
    CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"_", 1), -1);
    CHECK_EQ(clarus_langdata_code(&d, "p_type", "yes-no", &number), CLARUS_E_DATA);

    /* ---- every standard section ---- */
    n = build(full, NFULL);
    CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_OK);
    CHECK(d.inv.facts != NULL && d.inv.facts->id == fx_facts.id);
    CHECK(d.inv.facts != NULL && d.inv.facts->period_ms == 5);
    CHECK_EQ(d.inv.nphoneme, FX_NPH + 1);
    CHECK_EQ(d.inv.nsound, FX_NSN);
    CHECK(d.inv.phoneme != NULL && memcmp(d.inv.phoneme, phonemes, sizeof phonemes) == 0);
    CHECK(d.inv.sound != NULL && memcmp(d.inv.sound, fx_sounds, sizeof fx_sounds) == 0);
    CHECK(d.presets != NULL && d.presets->reported[2].v[6] == 55);
    CHECK_EQ(d.nsetup, 2);
    CHECK(d.setup != NULL && d.setup[1].rate_hz == 8000);
    CHECK_EQ(d.ncode, 5);
    CHECK(d.charset != NULL && d.charset[200].lower == 200);
    CHECK(d.pack.nsection == NFULL);
    /* a view into the pack, not a copy */
    CHECK((const uint8_t *)d.inv.sound > pack && (const uint8_t *)d.inv.sound < pack + n);

    /* phonemes by symbol */
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"a", 1), FX_PH_A);
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"t", 1), FX_PH_T);
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"ai", 2), FX_PH_AI);
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"aiX", 2), FX_PH_AI);   /* n bytes and no more */
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"abcdef", 6), FX_NPH);
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"abcde", 5), -1);        /* a beginning is no symbol */
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"abcdefg", 7), -1);
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"z", 1), -1);
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"A", 1), -1);            /* case is part of a symbol */
    CHECK_EQ(clarus_langdata_phoneme(&d, (const uint8_t *)"a", 0), -1);
    CHECK_EQ(clarus_langdata_phoneme(&d, NULL, 1), -1);

    /* sounds by name; the pause by the name every level file prints it with, and by its reply's */
    CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"_", 1), CLARUS_SOUND_PAUSE);
    CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"\xa4", 1), CLARUS_SOUND_PAUSE);
    CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"a", 1), FX_SN_A);
    CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"y", 1), FX_SN_Y);
    CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"?", 1), FX_SN_Q);
    CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"ai", 2), -1);
    CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"aaaaa", 5), -1);          /* longer than a name is */
    CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"a", 0), -1);
    CHECK_EQ(clarus_langdata_sound(&d, NULL, 1), -1);

    /* categories by column and name */
    number = -99;
    CHECK_EQ(clarus_langdata_code(&d, "p_type", "yes-no", &number), CLARUS_E_OK);
    CHECK_EQ(number, 3);
    CHECK_EQ(clarus_langdata_code(&d, "p_type", "statement", &number), CLARUS_E_OK);
    CHECK_EQ(number, 0);
    CHECK_EQ(clarus_langdata_code(&d, "w_accent", CLARUS_CODE_NUCLEAR_MIN, &number), CLARUS_E_OK);
    CHECK_EQ(number, 3);
    CHECK_EQ(clarus_langdata_code(&d, "w_accent", "reduced", &number), CLARUS_E_OK);
    CHECK_EQ(number, -2);
    CHECK_EQ(clarus_langdata_code(&d, "twelve_chars", "sixteen_chars_xx", &number), CLARUS_E_OK);
    CHECK_EQ(number, 77);
    number = -99;
    CHECK_EQ(clarus_langdata_code(&d, "w_accent", "yes-no", &number), CLARUS_E_DATA);  /* the name of another column */
    CHECK_EQ(clarus_langdata_code(&d, "p_type", "yes", &number), CLARUS_E_DATA);       /* a beginning is no name */
    CHECK_EQ(clarus_langdata_code(&d, "p_type", "yes-no-maybe", &number), CLARUS_E_DATA);
    CHECK_EQ(clarus_langdata_code(&d, "twelve_chars_", "sixteen_chars_xx", &number), CLARUS_E_DATA);
    CHECK_EQ(clarus_langdata_code(&d, "twelve_chars", "sixteen_chars_xxx", &number), CLARUS_E_DATA);
    CHECK_EQ(number, -99);                                                       /* untouched on a miss */
    CHECK_EQ(clarus_langdata_code(&d, NULL, "yes-no", &number), CLARUS_E_ARG);
    CHECK_EQ(clarus_langdata_code(&d, "p_type", NULL, &number), CLARUS_E_ARG);
    CHECK_EQ(clarus_langdata_code(&d, "p_type", "yes-no", NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_langdata_code(NULL, "p_type", "yes-no", &number), CLARUS_E_ARG);

    /* Readers bind full-width names as well as ordinary C strings.
       Unsorted or duplicate keys retain the first matching value. */
    {
        clarus_code_field fields[] = {
            { "p_type", "yes-no", sizeof(int32_t) },
            { "", "", 0 },
            { "w_accent", "missing", 0 }
        };
        int32_t dst[2] = { -9, -9 };
        memcpy(fields[1].column, codes[4].column, sizeof fields[1].column);
        memcpy(fields[1].name, codes[4].name, sizeof fields[1].name);
        CHECK(!d.codes_sorted);
        CHECK_EQ(clarus_langdata_codes(&d, fields, 2, dst, sizeof dst), CLARUS_E_OK);
        CHECK_EQ(dst[0], 77);
        CHECK_EQ(dst[1], 3);
        clarus_pk_code sorted[] = { codes[1], codes[2], codes[4], codes[3] };
        const sec keys = { "codes", sorted, sizeof sorted, CLARUS_COUNT(sorted), CLARUS_PK_LAYOUT };
        n = build(&keys, 1);
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_OK);
        CHECK(d.codes_sorted);
        dst[0] = dst[1] = -9;
        CHECK_EQ(clarus_langdata_codes(&d, fields, 2, dst, sizeof dst), CLARUS_E_OK);
        CHECK_EQ(dst[0], 77);
        CHECK_EQ(dst[1], 3);
        CHECK_EQ(clarus_langdata_codes(&d, fields, 3, dst, sizeof dst), CLARUS_E_DATA);
        CHECK_EQ(clarus_langdata_codes(&d, fields, 2, dst, sizeof dst - 1), CLARUS_E_ARG);
        CHECK_EQ(clarus_langdata_code(&d, "p_type", "statement", &number), CLARUS_E_OK);
        CHECK_EQ(number, 0);
        CHECK_EQ(clarus_langdata_code(&d, "w_accent", "reduced", &number), CLARUS_E_OK);
        CHECK_EQ(number, -2);
        CHECK_EQ(clarus_langdata_code(&d, "twelve_chars_", "sixteen_chars_xx", &number), CLARUS_E_DATA);
        sorted[2] = codes[2];
        sorted[2].number = 123;
        n = build(&keys, 1);
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_OK);
        CHECK(!d.codes_sorted);
        CHECK_EQ(clarus_langdata_code(&d, "p_type", "yes-no", &number), CLARUS_E_OK);
        CHECK_EQ(number, 3);
    }

    /* ---- one thing wrong each: malformed, and the view left empty ---- */
    {
        sec bad[NFULL];
        /* more elements counted than the section holds */
        memcpy(bad, full, sizeof bad);
        bad[2].count = FX_NSN + 1;
        n = build(bad, NFULL);
        memset(&d, 0xAA, sizeof d);
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_DATA);
        CHECK(all_empty(&d));
        /* a single struct cut short */
        memcpy(bad, full, sizeof bad);
        bad[0].size = sizeof fx_facts - 4;
        n = build(bad, NFULL);
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_DATA);
        memcpy(bad, full, sizeof bad);
        bad[3].size = sizeof presets - 1;
        n = build(bad, NFULL);
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_DATA);
        /* a layout this library was not built for */
        memcpy(bad, full, sizeof bad);
        bad[5].schema = CLARUS_PK_LAYOUT + 1;
        n = build(bad, NFULL);
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_DATA);
        /* an alphabet that is not 256 bytes */
        memcpy(bad, full, sizeof bad);
        bad[6].count = 255;
        n = build(bad, NFULL);
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_DATA);
        /* a section the engine does not know by layout is nobody's business here */
        memcpy(bad, full, sizeof bad);
        bad[7].schema = 12345;
        bad[7].count = 1000;
        n = build(bad, NFULL);
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_OK);
        /* an array of nothing is a section the pack lacks */
        memcpy(bad, full, sizeof bad);
        bad[4].count = 0;
        bad[4].size = 0;
        n = build(bad, NFULL);
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_OK);
        CHECK(d.setup == NULL);
        CHECK_EQ(d.nsetup, 0);
        CHECK(d.inv.sound != NULL);
        /* what is no pack at all */
        n = build(full, NFULL);
        CHECK_EQ(clarus_langdata_open(&d, pack, n - 8, NULL, NULL), CLARUS_E_DATA);
        CHECK(all_empty(&d));
        CHECK_EQ(clarus_langdata_open(&d, pack, 0, NULL, NULL), CLARUS_E_DATA);
        pack[0] = 'X';
        CHECK_EQ(clarus_langdata_open(&d, pack, n, NULL, NULL), CLARUS_E_DATA);
        CHECK(all_empty(&d));
    }

    /* ---- the packs of the build's own languages open, and each says whose it is ---- */
    for (int i = 0; i < clarus_lang_count(); i++) {
        const clarus_lang *lg = clarus_lang_at(i);
        if (lg == NULL || lg->pack == NULL || lg->pack_size == NULL)
            continue;
        rc = clarus_langdata_open(&d, lg->pack, *lg->pack_size, NULL, NULL);
        SKIP_IF_NOSYS(rc, "pack/clm.c");        /* a pack with a model in it, before the evaluator */
        if (rc != CLARUS_E_OK)
            fprintf(stderr, "the pack of %s does not open (%s)\n", lg->tag, clarus_err_name(rc));
        CHECK_EQ(rc, CLARUS_E_OK);
        if (rc == CLARUS_E_OK && d.inv.facts != NULL) {
            CHECK_EQ(d.inv.facts->id, lg->id);
            CHECK(strncmp(d.inv.facts->tag, lg->tag, sizeof d.inv.facts->tag) == 0);
            CHECK(d.inv.facts->period_ms == 5 || d.inv.facts->period_ms == 1);
            CHECK_EQ(d.inv.facts->period_ms == 1, (d.inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0);
        }
        if (rc == CLARUS_E_OK && d.inv.sound != NULL)        /* sound 0 is the pause, by either name */
            CHECK_EQ(clarus_langdata_sound(&d, (const uint8_t *)"_", 1), CLARUS_SOUND_PAUSE);
    }

    /* ---- a model is opened by the evaluator and found by its stage ---- */
    {
        const sec with_model[] = {
            { "sounds",       fx_sounds, sizeof fx_sounds, FX_NSN, CLARUS_PK_LAYOUT },
            { "model/timing", model,     sizeof model,     0,      0xABCD1234u }
        };
        n = build(with_model, 2);
        rc = clarus_langdata_open(&d, pack, n, NULL, NULL);
        SKIP_IF_NOSYS(rc, "pack/clm.c");
        /* The sixteen bytes above are no model; whether the evaluator says so when no schema is
           given is its affair. Either it refuses, and nothing is left open, or it takes them, and
           the view names them. */
        if (rc == CLARUS_E_OK) {
            CHECK(d.has_model[CLARUS_MODEL_TIMING]);
            CHECK(!d.has_model[CLARUS_MODEL_REALISE] && !d.has_model[CLARUS_MODEL_PITCH]);
            CHECK(d.inv.sound != NULL);
        } else {
            CHECK_EQ(rc, CLARUS_E_DATA);
            CHECK(all_empty(&d));
        }
    }
    return clarus_test_end();
}
