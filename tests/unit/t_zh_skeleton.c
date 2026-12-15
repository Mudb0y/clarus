/*
 * tests/unit/t_zh_skeleton.c -- smoke test for zhcn and zhtw skeletons (open/close/forget/
 * next_unit, -A two-digit tone-stress annotations, zero-digit default, syllable tone storage,
 * and Hanzi punctuation breaks).
 */
#include <string.h>

#include "test.h"
#include "base/arena.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "text/input.h"
#include "text/pron.h"

static bool never_cancel(void *ctx) { (void)ctx; return false; }

static void check_dialect(uint32_t id, const char *want_tag)
{
    const clarus_lang *lg = clarus_lang_find(id);
    clarus_langdata L;
    clarus_lang_env env = { NULL, NULL, never_cancel };
    clarus_lang_state *st = NULL;
    clarus_input *in = NULL;
    clarus_arena *a = NULL;
    clarus_unit_in ui;
    clarus_unit_out uo;
    clarus_buf rep = CLARUS_BUF_INIT;
    size_t consumed = 0;

    CHECK(lg != NULL);
    if (lg == NULL)
        return;
    CHECK_STR(lg->tag, want_tag);
    CHECK_EQ(clarus_langdata_open(&L, lg->pack, *lg->pack_size, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(lg->ops->open(lg, &L, &env, &st), 0);
    CHECK_EQ(clarus_input_create(&in), 0);
    CHECK_EQ(clarus_arena_create(&a, 1u << 14, 1u << 22), 0);

    /* Two-digit tone-stress annotations preserve tone and stress */
    {
        const char *txt = "`[+.31ba.23ma] `[+.40lE].";
        CHECK_EQ(clarus_input_text(in, &L, 0, (const uint8_t *)txt, strlen(txt), CLARUS_TX_ANNOT, 0, &consumed), 0);
        memset(&ui, 0, sizeof ui);
        ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
        ui.complete = true;
        ui.utt = 1;
        memset(&uo, 0, sizeof uo);
        CHECK_EQ(lg->ops->next_unit(st, &ui, a, &uo), 1);
        CHECK(uo.stretch != NULL && uo.stretch->nsyl == 3);
        if (uo.stretch != NULL && uo.stretch->nsyl == 3) {
            CHECK_EQ(uo.stretch->syl[0].tone, 3);
            CHECK_EQ(uo.stretch->syl[0].stress, 1);
            CHECK_EQ(uo.stretch->syl[1].tone, 2);
            CHECK_EQ(uo.stretch->syl[1].stress, 3);
            CHECK_EQ(uo.stretch->syl[2].tone, 4);
            CHECK_EQ(uo.stretch->syl[2].stress, 0);
        }
        CHECK(clarus_report_write(&L, uo.stretch, &rep) >= 0);
        CHECK_STR((const char *)rep.p, " `[+.31ba.23ma] `[+.40lE].");
        clarus_buf_free(&rep);
        clarus_input_consume(in, uo.items, uo.bytes);
    }

    /* Missing tone/stress digits in CLARUS_PRON_TYPED default to 00; single digit is refused */
    clarus_arena_reset(a);
    clarus_input_clear(in);
    {
        const char *txt = "`[+ba] `[+.1ba].";
        CHECK_EQ(clarus_input_text(in, &L, 0, (const uint8_t *)txt, strlen(txt), CLARUS_TX_ANNOT, 0, &consumed), 0);
        memset(&ui, 0, sizeof ui);
        ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
        ui.complete = true;
        ui.utt = 2;
        memset(&uo, 0, sizeof uo);
        CHECK_EQ(lg->ops->next_unit(st, &ui, a, &uo), 1);
        CHECK(clarus_report_write(&L, uo.stretch, &rep) >= 0);
        CHECK_STR((const char *)rep.p, " `[+.00ba] `[+.11a].");
        clarus_buf_free(&rep);
        clarus_input_consume(in, uo.items, uo.bytes);
    }

    /* Ideographic pause comma and sentence punctuation in native code_set=0 split phrases and assign p_type */
    clarus_arena_reset(a);
    clarus_input_clear(in);
    {
        /* "春天、夏天？" in GB2312 (zhcn) and Big5 (zhtw) */
        const char *txt = (id == 0x00060000u)
            ? "\xB4\xBA\xCC\xEC\xA1\xA2\xCF\xC4\xCC\xEC\xA3\xBF"
            : "\xAC\x4B\xA4\xD1\xA1\x42\xAE\x4C\xA4\xD1\xA1\x48";
        const char ptype[8] = {'p', '_', 't', 'y', 'p', 'e', '\0'};
        int32_t pc = -1, yn = -1;
        CHECK_EQ(clarus_langdata_code(&L, ptype, "pause-comma", &pc), CLARUS_E_OK);
        CHECK_EQ(clarus_langdata_code(&L, ptype, "yes-no", &yn), CLARUS_E_OK);
        CHECK_EQ(clarus_input_text(in, &L, 0, (const uint8_t *)txt, strlen(txt), 0, 0, &consumed), 0);
        memset(&ui, 0, sizeof ui);
        ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
        ui.complete = false;
        ui.utt = 3;
        memset(&uo, 0, sizeof uo);
        CHECK_EQ(lg->ops->next_unit(st, &ui, a, &uo), 1);
        CHECK(uo.stretch != NULL && uo.stretch->nphrase == 2);
        if (uo.stretch != NULL && uo.stretch->nphrase == 2) {
            CHECK_EQ(uo.stretch->phrase[0].type, pc);
            CHECK_EQ(uo.stretch->phrase[1].type, yn);
        }
    }

    lg->ops->forget(st);
    clarus_input_destroy(in);
    clarus_arena_destroy(a);
    lg->ops->close(st);
}

int main(void)
{
    check_dialect(0x00060000u, "zhcn");
    check_dialect(0x00060001u, "zhtw");
    return clarus_test_end();
}
