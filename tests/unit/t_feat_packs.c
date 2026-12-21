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
#include "pack/clm_int.h"
#include "pack/pack.h"

/* Compiler policy for the embedded programs. The VM accepts any order.
   Count actual synthesis operations so shared prefixes count only once.
   Of the IDs requiring two bytes in the VM, 32..127 take one in the
   bundle. No other two-byte ID should appear more often than these. */
static bool compact_tests(const clm_select *p, const clm_out *o)
{
    unsigned terms = clm_terms(p);
    if (terms <= 32)
        return true;
    const clm_guard *tests = clm_select_tests(p);
    for (unsigned i = 1; i < terms; i++) {
        const clm_guard *a = tests + i - 1, *b = tests + i;
        if (i != 32 && i != 128 && i != 4096 && a->feat == b->feat &&
            a->op == CLM_N_IN && b->op == CLM_N_IN && a->arg > b->arg)
            return false;
    }
    if (terms <= 128)
        return true;
    const uint8_t *code = clm_clauses(p);
    uint32_t size = (o->b - clm_header_words(p) - clm_test_count(p)) * 4u, at = 0;
    static unsigned uses[4096];
    memset(uses, 0, sizeof uses);
    if (o->type == CLM_O_BAND)
        at = 4u * clm_band_words((const uint32_t *)(const void *)code);
    for (unsigned block = 0; block < (o->type == CLM_O_BAND ? 2u : 1u); block++) {
        uint32_t len;
        if (!clm_read_uleb(code, size, &at, &len) || len > size - at)
            return false;
        uint32_t end = at + len;
        while (at < end) {
            uint32_t op, span;
            if (!clm_read_uleb(code, end, &at, &op))
                return false;
            if (clm_block_result(o->type, &op))
                continue;
            if (!clm_read_uleb(code, end, &at, &span))
                return false;
            if (op / 2 < 4096)
                uses[op / 2]++;
        }
    }
    unsigned least = uses[32];
    for (unsigned i = 33; i < 128; i++)
        if (uses[i] < least)
            least = uses[i];
    for (unsigned i = 128; i < terms && i < 4096; i++)
        if (uses[i] > least)
            return false;
    return true;
}

static void check_order(const clarus_clm *m)
{
    const clm_hdr *h = (const clm_hdr *)(const void *)m->blob;
    const clm_out *out = (const clm_out *)(const void *)(m->blob + h->tab[CLM_T_OUT].off);
    const clm_select *p = (const clm_select *)(const void *)(m->blob + h->tab[CLM_T_INT].off);
    for (uint32_t i = 0; i < h->tab[CLM_T_OUT].n; i++)
        if (clm_tagged_blocks(out[i].type))
            CHECK(compact_tests(p + out[i].a, out + i));
}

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
            check_order(&d.model[m]);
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
