/*
 * tests/unit/t_feat_schema.c -- the feature lists (model/feat_schema.h) and the extractor's
 * agreement with them.
 *
 * What is held: every list is within its bound, its names are unique and well-formed, a category
 * has a vocabulary that has a name and an integer has none, tiers are 1 to 4; the domain names are
 * the twelve defined in pack/schema.h; clarus_feat_index and clarus_feat_schema_at agree
 * with the lists; and every extractor writes every entry of its list and nothing beyond it, on
 * the hand-made stretch at each level of its progress.
 */
#include "test.h"
#include "t_feat_common.h"

#define SENTINEL 0x5A5A5A5A

static void lists(void)
{
    static const char *const doms[] = { "sound", "phoneme", "class", "place", "bool", "stress", "pos",
                                        "onset", "juncture", "code", "pause", "carry" };

    CHECK(clarus_feat_domain_name(CLARUS_FD_NONE) == NULL);
    CHECK(clarus_feat_domain_name(CLARUS_FD_N) == NULL);
    CHECK(clarus_feat_domain_name(-1) == NULL);
    for (int d = 1; d < CLARUS_FD_N; d++)
        CHECK_STR(clarus_feat_domain_name(d), doms[d - 1]);
    for (int set = 0; set < CLARUS_FS_N; set++) {
        int n = 0;
        const clarus_featdef *f = clarus_feat_schema((clarus_featset)set, &n);

        CHECK(f != NULL && n > 0 && n <= CLARUS_FEAT_MAX);
        CHECK(clarus_featset_name(set) != NULL);
        for (int i = 0; i < n && f != NULL; i++) {
            clarus_clm_feat out;

            CHECK(f[i].name[0] != 0 && memchr(f[i].name, 0, sizeof f[i].name) != NULL);
            CHECK(f[i].kind == CLARUS_FK_CAT || f[i].kind == CLARUS_FK_INT);
            CHECK(f[i].tier >= 1 && f[i].tier <= 4);
            CHECK((f[i].kind == CLARUS_FK_CAT) == (f[i].domain != CLARUS_FD_NONE));
            CHECK(f[i].domain < CLARUS_FD_N);
            CHECK_EQ(clarus_feat_index((clarus_featset)set, f[i].name), i);       /* unique */
            CHECK(clarus_feat_schema_at(NULL, set, i, &out));
            CHECK_STR(out.name, f[i].name);
            CHECK_EQ(out.kind, f[i].kind);
            CHECK_EQ(out.domain, f[i].domain);
        }
        CHECK(clarus_feat_index((clarus_featset)set, "no such feature") == -1);
        CHECK(clarus_feat_index((clarus_featset)set, NULL) == -1);
        {
            clarus_clm_feat out;
            CHECK(!clarus_feat_schema_at(NULL, set, n, &out));
            CHECK(!clarus_feat_schema_at(NULL, set, -1, &out));
        }
    }
    CHECK(!clarus_feat_schema_at(NULL, CLARUS_FS_N, 0, &(clarus_clm_feat){ 0 }));
    CHECK(clarus_feat_schema(CLARUS_FS_N, NULL) == NULL);
}

/* Names that models are known to want of every segment list, and the per-set ones. */
static void names(void)
{
    CHECK(clarus_feat_index(CLARUS_FS_LOCAL, "snd") >= 0);
    CHECK(clarus_feat_index(CLARUS_FS_LOCAL, "carry") >= 0);
    CHECK(clarus_feat_index(CLARUS_FS_LOCAL, "lead") >= 0);
    CHECK(clarus_feat_index(CLARUS_FS_DUR, "syl_pre_dur") >= 0);
    CHECK(clarus_feat_index(CLARUS_FS_PAUSE, "ms_in") >= 0);
    CHECK(clarus_feat_index(CLARUS_FS_REALISE, "ph") >= 0);
    CHECK(clarus_feat_index(CLARUS_FS_PITCH, "last_v") >= 0);
    CHECK(clarus_feat_index(CLARUS_FS_PITCH, "carry") == -1);     /* pitch reads the printed level, never the carry */
    /* tier 1 is local: the sound, its neighbours at 1, classes, stress, onset, juncture */
    CHECK_EQ(clarus_feat_schema(CLARUS_FS_LOCAL, NULL)[clarus_feat_index(CLARUS_FS_LOCAL, "snd_next")].tier, 1);
    CHECK_EQ(clarus_feat_schema(CLARUS_FS_LOCAL, NULL)[clarus_feat_index(CLARUS_FS_LOCAL, "snd_next3")].tier, 2);
    CHECK_EQ(clarus_feat_schema(CLARUS_FS_LOCAL, NULL)[clarus_feat_index(CLARUS_FS_LOCAL, "carry")].tier, 3);
    CHECK_EQ(clarus_feat_schema(CLARUS_FS_LOCAL, NULL)[clarus_feat_index(CLARUS_FS_LOCAL, "dur")].tier, 4);
}

static void fill(int32_t *v)
{
    for (int i = 0; i < CLARUS_FEAT_MAX + 1; i++)
        v[i] = SENTINEL;
}

/* Every extractor writes entries 0..n-1 and not n. */
static void whole(const clarus_langdata *L, const clarus_stretch *s, const char *what)
{
    int32_t v[CLARUS_FEAT_MAX + 1];
    int n;

    clarus_feat_schema(CLARUS_FS_REALISE, &n);
    for (uint32_t p = 0; p < s->nphone; p++) {
        fill(v);
        clarus_feat_realise(L, s, p, v);
        for (int i = 0; i < n; i++)
            if (v[i] == SENTINEL) { CHECK_EQ(i, -1); fprintf(stderr, "%s: realise phone %u entry %d\n", what, p, i); break; }
        CHECK_EQ(v[n], SENTINEL);
    }
    for (uint32_t g = 0; g < s->nseg; g++) {
        clarus_feat_schema(CLARUS_FS_LOCAL, &n);
        fill(v);
        clarus_feat_local(L, s, g, v);
        for (int i = 0; i < n; i++)
            if (v[i] == SENTINEL) { CHECK_EQ(i, -1); fprintf(stderr, "%s: local seg %u entry %d\n", what, g, i); break; }
        CHECK_EQ(v[n], SENTINEL);
        clarus_feat_schema(CLARUS_FS_DUR, &n);
        fill(v);
        clarus_feat_dur(L, s, g, NULL, v);
        for (int i = 0; i < n; i++)
            if (v[i] == SENTINEL) { CHECK_EQ(i, -1); fprintf(stderr, "%s: dur seg %u entry %d\n", what, g, i); break; }
        CHECK_EQ(v[n], SENTINEL);
        if (s->seg[g].kind != CLARUS_SEG_PHONE) {
            clarus_feat_schema(CLARUS_FS_PAUSE, &n);
            fill(v);
            clarus_feat_pause(L, s, g, NULL, v);
            for (int i = 0; i < n; i++)
                if (v[i] == SENTINEL) { CHECK_EQ(i, -1); fprintf(stderr, "%s: pause seg %u entry %d\n", what, g, i); break; }
            CHECK_EQ(v[n], SENTINEL);
        }
    }
    clarus_feat_schema(CLARUS_FS_PITCH, &n);
    for (uint32_t y = 0; y < s->nsyl; y++) {
        fill(v);
        clarus_feat_pitch(L, s, y, NULL, v);
        for (int i = 0; i < n; i++)
            if (v[i] == SENTINEL) { CHECK_EQ(i, -1); fprintf(stderr, "%s: pitch syl %u entry %d\n", what, y, i); break; }
        CHECK_EQ(v[n], SENTINEL);
    }
}

int main(int argc, char **argv)
{
    clarus_langdata L;
    clarus_arena *a;
    clarus_stretch *s = NULL;

    CHECK_EQ(clarus_feat_ready(), 0);
    lists();
    names();
    if (argc < 2 || feat_lang(&L, argv[1], "core") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), 0);
    CHECK_EQ(clarus_feat_carry(&L, s, 0) >= 0, 1);
    whole(&L, s, "fully realised");
    s->words_realised = 1;
    whole(&L, s, "one word realised");
    s->words_realised = 0;
    whole(&L, s, "nothing realised");
    clarus_arena_destroy(a);
    return clarus_test_end();
}
