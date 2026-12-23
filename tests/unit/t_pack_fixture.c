/*
 * A pack as the build makes one: the fixture pack tests/vectors/pack/packs/all, which clarus-datac
 * compiled into <build>/tests/packs/pack-all.pack, is opened here as the engine opens a pack and
 * every section is read through the layouts of pack/schema.h and held to what the fixture's
 * source files say. This is the far end of the compiler: what it wrote, read by the code that
 * will read it. (That each kind's source is read back row for row is
 * tests/vectors/pack/t_roundtrip.zig.)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model/feat_schema.h"
#include "pack/clm.h"
#include "pack/pack.h"
#include "pack/schema.h"
#include "seam/frame.h"
#include "test.h"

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
    buf = malloc(n > 0 ? (size_t)n : 1);        /* from the allocator: 8-byte aligned */
    if (buf == NULL || fread(buf, 1, (size_t)n, fp) != (size_t)n) {
        fclose(fp);
        free(buf);
        return NULL;
    }
    fclose(fp);
    *size = (size_t)n;
    return buf;
}

static const void *section(const clarus_pack *p, const char *name, uint32_t *size, uint32_t *count)
{
    const clarus_pk_dirent *d = clarus_pack_find(p, name);

    if (d == NULL)
        return NULL;
    *size = d->size;
    *count = d->count;
    return clarus_pack_data(p, d);
}

static void table_is(const clarus_pk_table *t, uint32_t size, const char *key, size_t klen, int row,
                     const char *second, size_t slen)
{
    size_t len = 0;
    const uint8_t *cell;
    int got = clarus_pk_table_find(t, size, key, klen);

    CHECK_EQ(got, row);
    if (got < 0)
        return;
    cell = clarus_pk_table_cell(t, size, (uint32_t)got, 1, &len);
    CHECK(cell != NULL && len == slen && memcmp(cell, second, slen) == 0);
}

int main(int argc, char **argv)
{
    char path[1024];
    size_t size = 0;
    uint32_t n = 0, count = 0;
    uint8_t *bytes;
    clarus_pack p;

    if (argc < 2) {
        fprintf(stderr, "usage: t_pack_fixture BUILD_DIR\n");
        return 1;
    }
    snprintf(path, sizeof path, "%s/tests/packs/pack-all.pack", argv[1]);
    bytes = slurp(path, &size);
    if (bytes == NULL) {
        fprintf(stderr, "%s: cannot be read (the build makes it from tests/vectors/pack/packs/all)\n", path);
        return 1;
    }
    CHECK_EQ(clarus_pack_open(&p, bytes, size), CLARUS_E_OK);
    CHECK_EQ(clarus_pack_verify(&p), CLARUS_E_OK);
    CHECK_EQ(p.nsection, 11);

    /* ---- language.tsv ---- */
    {
        const clarus_pk_lang *L = section(&p, "language", &n, &count);

        CHECK(L != NULL && n == sizeof *L);
        if (L != NULL) {
            CHECK_EQ(L->id, 0x00630000u);
            CHECK(memcmp(L->tag, "zz\0\0\0\0\0\0", 8) == 0);
            CHECK_EQ(L->period_ms, 5);
            CHECK_EQ(L->encoding, CLARUS_ENC_CP1252);
            CHECK_EQ(L->dict_volumes, 5);               /* main (bit 0) and abbv (bit 2) */
            CHECK_EQ(L->ssml_features, 3);
            CHECK_EQ(L->flags, CLARUS_LF_STRESS_2 | CLARUS_LF_QUOTED_FIRST);
            CHECK(L->reserved[0] == 0 && L->reserved[1] == 0 && L->reserved[2] == 0);
        }
    }

    /* ---- charset.tsv and charset-tidy.tsv, merged ---- */
    {
        const clarus_pk_char *cs = section(&p, "charset", &n, &count);

        CHECK(cs != NULL && n == 256 * sizeof *cs && count == 256);
        if (cs != NULL) {
            CHECK(cs['A'].scalar == 0x41 && cs['A'].klass == CLARUS_CH_LETTER && cs['A'].lower == 'a' && cs['A'].base == 'A');
            CHECK_EQ(cs['A'].flags, CLARUS_CHF_UPPER | CLARUS_CHF_OWN | CLARUS_CHF_DICT_OK);
            CHECK(cs['a'].flags == (CLARUS_CHF_OWN | CLARUS_CHF_DICT_OK) && cs['a'].lower == 'a');
            CHECK(cs['1'].klass == CLARUS_CH_DIGIT && cs['1'].flags == CLARUS_CHF_DICT_OK);
            CHECK(cs[' '].klass == CLARUS_CH_SPACE && cs[','].klass == CLARUS_CH_MARK);
            CHECK(cs[0x80].scalar == 0x20AC && cs[0x80].klass == CLARUS_CH_SYMBOL);
            CHECK(cs[0xC9].scalar == 0xC9 && cs[0xC9].lower == 0xE9 && cs[0xC9].base == 'E');
            CHECK(cs[0xE9].lower == 0xE9 && cs[0xE9].base == 'e' && cs[0xE9].flags == CLARUS_CHF_DICT_OK);
            /* the second file said what tidying does to three bytes, and nothing else of them */
            CHECK(cs[0x09].tidy == 0x20 && cs[0x91].tidy == 0x27 && cs[0x92].tidy == 0x27);
            CHECK(cs[0x09].klass == CLARUS_CH_OTHER && cs[0x09].scalar == 0 && cs[0x09].lower == 0x09);
            /* a byte no file names keeps its defaults: itself */
            CHECK(cs['z'].scalar == 0 && cs['z'].klass == CLARUS_CH_OTHER && cs['z'].flags == 0);
            CHECK(cs['z'].lower == 'z' && cs['z'].base == 'z' && cs['z'].tidy == 'z');
            CHECK(cs['A'].tidy == 'A' && cs[0xFF].tidy == 0xFF);
        }
    }

    /* ---- phones.tsv, phones-features.tsv and mouth.tsv, merged ---- */
    {
        const clarus_pk_phoneme *ph = section(&p, "phonemes", &n, &count);

        CHECK(ph != NULL && count == 5 && n == 5 * sizeof *ph);
        if (ph != NULL && count == 5) {
            CHECK(memcmp(ph[0].sym, "a\0\0\0\0\0", 6) == 0 && ph[0].klass == CLARUS_CL_VOWEL);
            CHECK_EQ(ph[0].flags, CLARUS_PHF_NUCLEUS | CLARUS_PHF_TYPABLE);
            CHECK(CLARUS_FT_HEIGHT(ph[0].feat) == 5 && CLARUS_FT_BACK(ph[0].feat) == 2 && CLARUS_FT_PLACE(ph[0].feat) == 0);
            CHECK_EQ(ph[0].feat, (5u << 4) | (2u << 7) | CLARUS_FT_VOICED);
            CHECK_EQ(ph[1].feat, (1u << 4) | (1u << 7) | CLARUS_FT_VOICED | CLARUS_FT_LONG);
            CHECK(memcmp(ph[2].sym, "t\0", 2) == 0 && ph[2].klass == CLARUS_CL_STOP && ph[2].flags == CLARUS_PHF_TYPABLE);
            CHECK_EQ(ph[2].feat, CLARUS_PL_ALVEOLAR);
            CHECK(memcmp(ph[4].sym, "ng\0\0\0\0", 6) == 0 && ph[4].klass == CLARUS_CL_NASAL);
            CHECK_EQ(ph[4].flags, CLARUS_PHF_REPORT_ONLY);
            CHECK_EQ(ph[4].feat, CLARUS_PL_VELAR | CLARUS_FT_VOICED);
            CHECK_EQ(ph[4].reserved, 0);
        }
    }
    {
        const clarus_pk_sound *sn = section(&p, "sounds", &n, &count);

        CHECK(sn != NULL && count == 6 && n == 6 * sizeof *sn);
        if (sn != NULL && count == 6) {
            static const uint8_t mouth_a[8] = { 200, 120, 128, 90, 10, 20, 30, 40 };
            static const uint8_t mouth_t[8] = { 30, 100, 128, 10, 255, 0, 200, 100 };
            static const uint8_t none[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };

            /* sound 0 is always the pause */
            CHECK((uint8_t)sn[CLARUS_SOUND_PAUSE].name[0] == 0xA4 && sn[0].name[1] == '\0');
            CHECK(sn[0].flags == CLARUS_SNF_PAUSE && sn[0].klass == CLARUS_CL_PAUSE && sn[0].feat == 0);
            CHECK(memcmp(sn[0].mouth, none, 8) == 0);
            CHECK(memcmp(sn[1].name, "a\0\0\0\0", 5) == 0 && sn[1].flags == CLARUS_SNF_REPLY && sn[1].klass == CLARUS_CL_VOWEL);
            CHECK(memcmp(sn[1].mouth, mouth_a, 8) == 0);
            CHECK(memcmp(sn[3].name, "t\0", 2) == 0 && memcmp(sn[3].mouth, mouth_t, 8) == 0);
            /* a sound no reply names has no mouth row and needs none */
            CHECK(memcmp(sn[4].name, "tx\0\0\0", 5) == 0 && sn[4].flags == 0 && sn[4].klass == CLARUS_CL_FLAP);
            CHECK(memcmp(sn[4].mouth, none, 8) == 0);
            CHECK_EQ(sn[4].feat, CLARUS_PL_ALVEOLAR | CLARUS_FT_VOICED);
            CHECK_EQ(sn[5].feat, CLARUS_PL_ALVEOLAR | CLARUS_FT_VOICED | CLARUS_FT_NASALISED);
            CHECK(sn[5].reserved0 == 0 && sn[5].reserved1 == 0);
        }
    }

    /* ---- presets.tsv: voice k is k mod 2, 10+k, 20+k ... 70+k ---- */
    {
        const clarus_pk_presets *P = section(&p, "presets", &n, &count);

        CHECK(P != NULL && n == sizeof *P);
        if (P != NULL) {
            for (int k = 0; k < 8; k++) {
                CHECK_EQ(P->reported[k].v[0], k % 2);
                for (int i = 1; i < 8; i++) {
                    CHECK_EQ(P->reported[k].v[i], 10 * i + k);
                    CHECK_EQ(P->intext[k].v[i], 10 * i + k + (k == 7 && i == 6));
                }
            }
            CHECK(memcmp(&P->fresh, &P->reported[0], sizeof P->fresh) == 0);
            CHECK_EQ(P->fresh_differs, 0);
        }
    }

    /* ---- setup.tsv ---- */
    {
        const clarus_pk_setup *s = section(&p, "setup", &n, &count);

        CHECK(s != NULL && count == 3 && n == 3 * sizeof *s);
        if (s != NULL && count == 3) {
            CHECK(s[0].rate_hz == 8000 && s[1].rate_hz == 11025 && s[2].rate_hz == 11025);
            CHECK(s[0].voice.v[1] == 10 && s[2].voice.v[1] == 11 && s[2].voice.v[0] == 1);
            CHECK(s[0].cfg[0] == 8000 && s[0].cfg[1] == 5 && s[0].cfg[2] == 11 && s[0].cfg[6] == -3 && s[0].cfg[8] == 100);
            CHECK(s[1].cfg[0] == 11025 && s[1].cfg[1] == 6 && s[1].cfg[2] == 12);
            CHECK(s[0].volume == 90 && s[2].volume == 92);
            /* the fixture gives position i the value 100 + 7 i + k in set-up k; a position a
               track drives, and the frame period, stay 0 */
            CHECK_EQ(s[0].konst[CLARUS_P_DF1], 100 + 7 * CLARUS_P_DF1);
            CHECK_EQ(s[2].konst[CLARUS_P_ATV], 100 + 7 * CLARUS_P_ATV + 2);
            CHECK_EQ(s[1].konst[CLARUS_P_B8F], 100 + 7 * CLARUS_P_B8F + 1);
            CHECK(s[0].konst[CLARUS_P_UI] == 0 && s[0].konst[CLARUS_P_F0] == 0 && s[0].konst[CLARUS_P_F1] == 0);
            CHECK(s[0].konst[CLARUS_P_B1] == 0 && s[0].konst[CLARUS_P_AB] == 0 && s[0].konst[CLARUS_P_FNZ] == 0);
            {
                int given = 0;

                /* The compiler has the frame's names and which positions a track drives in a
                   table of its own (tools/datac/dc_util.c); this holds that table to the
                   engine's (seam/frame.c): every position the engine says no track drives has
                   the value the fixture wrote under the engine's name for it, and no other
                   position has any. */
                for (int i = 0; i < CLARUS_FRAME_N; i++) {
                    bool constant = i != CLARUS_P_UI && clarus_frame_track(i) < 0;

                    given += s[0].konst[i] != 0;
                    CHECK_EQ(s[0].konst[i], constant ? 100 + 7 * i : 0);
                    CHECK_EQ(clarus_frame_find(clarus_frame_name[i]), i);
                }
                CHECK_EQ(given, CLARUS_FRAME_N - CLARUS_TRACK_N - 1);     /* the 33 a track does not drive */
            }
        }
    }

    /* ---- codes-core.tsv and codes.tsv, merged and in order ---- */
    {
        const clarus_pk_code *c = section(&p, "codes", &n, &count);

        CHECK(c != NULL && count == 5 && n == 5 * sizeof *c);
        if (c != NULL && count == 5) {
            CHECK(strcmp(c[0].column, "p_type") == 0 && strcmp(c[0].name, "statement") == 0 && c[0].number == 1);
            CHECK(strcmp(c[1].name, "yes-no") == 0 && c[1].number == 2);
            CHECK(strcmp(c[2].column, "w_accent") == 0 && strcmp(c[2].name, "nuclear") == 0 && c[2].number == 4);
            CHECK(strcmp(c[3].column, "w_accent") == 0 && strcmp(c[3].name, CLARUS_CODE_NUCLEAR_MIN) == 0 && c[3].number == 3);
            CHECK(strcmp(c[4].column, "w_type") == 0 && c[4].number == -1);
        }
    }

    /* ---- text-abbr.tsv and ssml-ipa.tsv: tables, sorted by their first field ---- */
    {
        const clarus_pk_table *t = section(&p, "table/abbr", &n, &count);

        CHECK(t != NULL && count == 6);
        if (t != NULL) {
            CHECK(t->nrow == 6 && t->ncol == 3);
            table_is(t, n, " x", 2, 0, "with\ta tab", 10);          /* a space sorts first */
            table_is(t, n, "Dr", 2, 1, "doctor", 6);
            table_is(t, n, "Qv", 2, 2, "quevin", 6);
            table_is(t, n, "a", 1, 5, "one", 3);
            table_is(t, n, "M", 1, -1, "", 0);
            {   /* rows with one key keep the order they were written in */
                size_t len = 0;
                const uint8_t *c3 = clarus_pk_table_cell(t, n, 3, 1, &len);
                const uint8_t *c4 = clarus_pk_table_cell(t, n, 4, 1, &len);

                CHECK(c3 != NULL && memcmp(c3, "saint", 5) == 0);
                CHECK(c4 != NULL && memcmp(c4, "street", 6) == 0);
                c3 = clarus_pk_table_cell(t, n, 0, 2, &len);
                CHECK(c3 != NULL && len == 1 && c3[0] == 0x80);     /* \x80 in the source */
                c3 = clarus_pk_table_cell(t, n, 5, 2, &len);
                CHECK(c3 != NULL && len == 0);                      /* an empty field */
            }
        }
        t = section(&p, "table/ipa", &n, &count);
        CHECK(t != NULL && count == 3);
        if (t != NULL) {
            table_is(t, n, "a", 1, 0, "a", 1);
            table_is(t, n, "t", 1, 1, "t", 1);
            table_is(t, n, "\xC9\xAA", 2, 2, "i", 1);
        }
        CHECK(clarus_pack_find(&p, "table/text-abbr") == NULL);
    }

    /* ---- toy.rules: opened against the lists of this build, as the engine opens it ---- */
    {
        const clarus_pk_dirent *d = clarus_pack_find(&p, "model/toy");
        clarus_clm m;
        int32_t feat[CLARUS_CLM_POS_MAX] = { 0 }, a[2], v = 0;
        uint32_t e = 9, total = 0;

        CHECK(d != NULL);
        if (d != NULL) {
            CHECK_EQ(clarus_clm_open(&m, clarus_pack_data(&p, d), d->size, clarus_feat_schema_at, NULL), CLARUS_E_OK);
            CHECK_EQ(m.bound, d->schema);
            CHECK_EQ(m.bound, CLARUS_FNV_SEED);            /* it reads no feature */
            CHECK_EQ(clarus_clm_uses(&m, 0, NULL, NULL, NULL), 0);
            CHECK_EQ(clarus_clm_outputs(&m), 8);
            CHECK_EQ(clarus_clm_selfcheck(&m, &total), 0);
            CHECK_EQ(total, 6);

            CHECK_EQ(clarus_clm_int(&m, clarus_clm_find(&m, "floor"), feat, &v, &e), CLARUS_E_OK);
            CHECK(v == 12 && e == 0);
            {
                int width = 0;
                const int16_t *row = clarus_clm_record(&m, clarus_clm_find(&m, "contour"), feat, &width, &e);
                clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];

                CHECK(row != NULL && width == 4 && row[1] == 100 && row[2] == 250 && row[3] == 300);
                /* a shaped record's first value is its shape */
                if (row != NULL) {
                    int nforms = clarus_clm_shape(&m, row[0], tf);
                    CHECK_EQ(nforms, 3);
                    if (nforms == 3) {
                        CHECK(tf[0].a == CLARUS_AN_S && tf[0].num == 0 && tf[0].offset == 0);
                        CHECK(tf[1].a == CLARUS_AN_A && tf[1].b == CLARUS_AN_B && tf[1].num == 1 && tf[1].den == 3);
                        CHECK(tf[2].a == CLARUS_AN_B && tf[2].offset == -5);
                    }
                }
                row = clarus_clm_record(&m, clarus_clm_find(&m, "other"), feat, &width, &e);
                CHECK(row != NULL && width == 2 && row[1] == 7);
                if (row != NULL) {
                    int nforms = clarus_clm_shape(&m, row[0], tf);
                    CHECK_EQ(nforms, 1);
                    if (nforms == 1)
                        CHECK(tf[0].a == CLARUS_AN_B && tf[0].b == CLARUS_AN_S && tf[0].num == 2 && tf[0].den == 5 && tf[0].offset == 1);
                }
            }
            a[0] = 200; a[1] = 50;
            CHECK_EQ(clarus_clm_form(&m, clarus_clm_find(&m, "speed"), a, 2, &v), CLARUS_E_OK);
            CHECK_EQ(v, 103);
            a[0] = 7;
            CHECK_EQ(clarus_clm_form(&m, clarus_clm_find(&m, "pick"), a, 1, &v), CLARUS_E_OK);
            CHECK_EQ(v, 22);
            a[0] = 10; a[1] = 2;
            CHECK_EQ(clarus_clm_form(&m, clarus_clm_find(&m, "cell"), a, 2, &v), CLARUS_E_OK);
            CHECK_EQ(v, 12);
            a[0] = 10; a[1] = 3;
            CHECK_EQ(clarus_clm_form(&m, clarus_clm_find(&m, "cell"), a, 2, &v), CLARUS_E_DATA);
            /* a table a form looks up is no output a stage may ask */
            CHECK_EQ(clarus_clm_int(&m, clarus_clm_find(&m, "step"), feat, &v, &e), CLARUS_E_ARG);
        }
    }

    /* ---- the manifest: every source file with its hash and its header ---- */
    {
        const char *man = section(&p, "manifest", &n, &count);

        CHECK(man != NULL && n > 0);
        if (man != NULL) {
            char *text = malloc((size_t)n + 1);
            int files = 0;

            if (text == NULL)
                return 1;
            memcpy(text, man, n);
            text[n] = '\0';
            CHECK(strncmp(text, "clarus-manifest 1\nlang zz\nfile ", 31) == 0);
            for (const char *f = text; (f = strstr(f, "\nfile ")) != NULL; f++)
                files++;
            CHECK_EQ(files, 13);
            CHECK(strstr(text, "\nfile language.tsv sha256:") != NULL);
            CHECK(strstr(text, "\nfile toy.rules sha256:") != NULL);
            CHECK(strstr(text, "\n#: kind table ipa\n") != NULL);
            CHECK(strstr(text, "\n#: origin authored\n") != NULL);
            CHECK(strstr(text, "\nnotice ") == NULL);       /* it depends on no third-party data */
            free(text);
        }
    }

    free(bytes);
    return clarus_test_end();
}
