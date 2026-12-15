/*
 * tests/unit/t_feat_packs.c -- every model of every language of the build, held to the lists.
 *
 * For each language the build holds: its pack is opened as the engine opens it (handing
 * clarus_langdata_open the lists of model/feat_schema.h), which refuses a model that reads a feature
 * somewhere the lists do not have it; each feature a model reads is then looked up by position and
 * its name, kind and vocabulary compared with the list's; and every model's own `check` lines are
 * run through the C evaluator. Languages without a model have nothing to check here.
 */
#include "test.h"

#include "lang/lang.h"
#include "lang/langdata.h"
#include "model/feat_schema.h"
#include "pack/pack.h"

int main(void)
{
    int n = clarus_lang_count(), models = 0;

    CHECK(n >= 1);
    for (int i = 0; i < n; i++) {
        const clarus_lang *lg = clarus_lang_at(i);
        clarus_langdata d;

        CHECK(lg != NULL);
        if (lg == NULL)
            continue;
        CHECK_EQ(clarus_langdata_open(&d, lg->pack, *lg->pack_size, clarus_feat_schema_at, NULL), CLARUS_E_OK);
        for (int m = 0; m < CLARUS_MODEL_N; m++) {
            uint32_t total = 0;
            int set, index;
            clarus_clm_feat f;

            if (!d.has_model[m])
                continue;
            models++;
            for (int k = 0; clarus_clm_uses(&d.model[m], k, &set, &index, &f); k++) {
                int count = 0;
                const clarus_featdef *list = clarus_feat_schema((clarus_featset)set, &count);

                CHECK(list != NULL && index >= 0 && index < count);
                if (list == NULL || index < 0 || index >= count)
                    continue;
                CHECK_STR(f.name, list[index].name);
                CHECK_EQ(f.kind, list[index].kind);
                CHECK_EQ(f.domain, list[index].domain);
            }
            CHECK_EQ(clarus_clm_selfcheck(&d.model[m], &total), 0);
            CHECK(total > 0);                       /* a model with no check line is not held to anything */
        }
    }
    printf("%d languages, %d models\n", n, models);
    return clarus_test_end();
}
