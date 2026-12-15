/*
 * tests/unit/t_ko_skeleton.c -- smoke test for the kokr skeleton (open/close/forget/next_unit,
 * -A pronunciation annotations without digits, digit rejection, comma/sentence/closing breaks,
 * and clarus_report_write round-trip).
 */
#include <string.h>

#include "test.h"
#include "base/arena.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "text/input.h"
#include "text/pron.h"

static bool never_cancel(void *ctx) { (void)ctx; return false; }

static int run_text(const clarus_lang *lg, const clarus_langdata *L, const char *txt,
                    unsigned flags, bool complete, clarus_buf *rep, const clarus_stretch **keep)
{
    clarus_lang_env env = { NULL, NULL, never_cancel };
    clarus_lang_state *st = NULL;
    clarus_input *in = NULL;
    clarus_arena *a = NULL;
    clarus_unit_in ui;
    clarus_unit_out uo;
    size_t consumed = 0;
    int rc;

    CHECK_EQ(lg->ops->open(lg, L, &env, &st), 0);
    CHECK(st != NULL);
    CHECK_EQ(clarus_input_create(&in), 0);
    CHECK_EQ(clarus_arena_create(&a, 1u << 14, 1u << 22), 0);
    CHECK_EQ(clarus_input_text(in, L, 0, (const uint8_t *)txt, strlen(txt), flags, 0, &consumed), 0);

    memset(&ui, 0, sizeof ui);
    ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
    ui.complete = complete;
    ui.ts.pause_mode = CLARUS_DEF_PAUSE_MODE;
    ui.utt = 1;
    memset(&uo, 0, sizeof uo);
    rc = lg->ops->next_unit(st, &ui, a, &uo);
    if (rc == 1 && uo.stretch != NULL && rep != NULL)
        CHECK(clarus_report_write(L, uo.stretch, rep) >= 0);
    if (keep != NULL)
        *keep = uo.stretch;

    lg->ops->forget(st);
    clarus_input_destroy(in);
    clarus_arena_destroy(a);
    lg->ops->close(st);
    return rc;
}

int main(void)
{
    const clarus_lang *lg = clarus_lang_find(0x000A0000u);
    clarus_langdata L;
    clarus_buf rep = CLARUS_BUF_INIT;

    CHECK(lg != NULL);
    if (lg == NULL)
        return clarus_test_end();
    CHECK_STR(lg->tag, "kokr");
    CHECK_EQ(clarus_langdata_open(&L, lg->pack, *lg->pack_size, NULL, NULL), CLARUS_E_OK);

    /* -A digitless pronunciations round-trip through clarus_report_write without digits */
    CHECK_EQ(run_text(lg, &L, "`[.pa.ra.mI] `[.pu.'th'Em].", CLARUS_TX_ANNOT, true, &rep, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.pa.ra.mI] `[.pu.'th'Em].");
    clarus_buf_free(&rep);

    /* Multi-character Korean symbols including tense palatal SS and coda ng */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_text(lg, &L, "`[.'SS'i.'kh'a'ng'].", CLARUS_TX_ANNOT, true, &rep, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.'SS'i.'kh'a'ng'].");
    clarus_buf_free(&rep);

    /* Any digit in [...] under NO_DIGITS is rejected by input/annot lexer and read as fallback */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_text(lg, &L, "`[.mu] `[.9ku].", CLARUS_TX_ANNOT, true, &rep, NULL), 1);
    CHECK(rep.len > 0 && strstr((const char *)rep.p, "[.mu]") != NULL &&
          strstr((const char *)rep.p, "[.ku]") != NULL);
    clarus_buf_free(&rep);

    /* Incomplete text without sentence punctuation returns 0 until commit */
    CHECK_EQ(run_text(lg, &L, "바람이 붑니다", 0, false, NULL, NULL), 0);
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_text(lg, &L, "바람이, 붑니다?", 0, false, &rep, NULL), 1);
    CHECK(rep.len > 0);
    clarus_buf_free(&rep);

    /* Closing voice preset consumes cleanly */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_text(lg, &L, "`[.pa.ra] `v2 `[.mi].", CLARUS_TX_ANNOT, true, &rep, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.pa.ra]");
    clarus_buf_free(&rep);

    return clarus_test_end();
}
