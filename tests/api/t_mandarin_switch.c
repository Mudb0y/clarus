/* Compile against include/clarus.h and tests/api/check.h, with zh-CN, zh-TW and en-US. */
#include "check.h"

static recorder r;
static const size_t z = CLARUS_NUL_TERMINATED;

static void starved_input(void)
{
    clarus_engine *e = rec_engine("zh-CN", &r);
    const char *tags[] = { "zh-CN", "zh-TW", "en-US" };
    for (int i = 0; i < 3; i++) {
        rec_clear(&r);
        CHECK_OK(clarus_engine_set_language(e, tags[i]));
        CHECK_OK(clarus_engine_speak(e, i < 2 ? "你好。" : "Hello.", z, 0));
        printf("%s produced %zu samples\n", tags[i], r.samples);
        CHECK(r.samples > 0);
    }
    clarus_engine_free(e);
    rec_clear(&r);

    e = rec_engine("zh-CN", NULL);
    for (int i = 0; i < 2; i++) {
        char *out = NULL;
        CHECK_OK(clarus_engine_phonemize(e, "你好。", z, 0, &out));
        CHECK(out && *out);
        clarus_free(out);
    }
    clarus_engine_free(e);
}

static void mark_before_switch(int spaces)
{
    clarus_engine *e = rec_engine("zh-CN", &r);
    CHECK_OK(clarus_engine_push_mark(e, 42));
    if (spaces)
        CHECK_OK(clarus_engine_push_text(e, "   ", z, 0));
    CHECK_OK(clarus_engine_set_language(e, "en-US"));
    CHECK_OK(clarus_engine_push_text(e, "hello.", z, 0));
    CHECK_OK(clarus_engine_finish(e));
    printf("Marks before English speech: %zu\n", rec_count(&r, CLARUS_EVENT_MARK));
    CHECK(r.samples > 0);
    CHECK(rec_count(&r, CLARUS_EVENT_MARK) == 1);
    for (size_t i = 0; i < r.n; i++)
        if (r.ev[i].type == CLARUS_EVENT_MARK)
            CHECK(r.ev[i].id == 42 && r.ev[i].offset == 0);
    clarus_engine_free(e);
    rec_clear(&r);
}

static size_t render(int chinese, int english)
{
    clarus_engine *e = rec_engine("zh-CN", &r);
    if (chinese)
        CHECK_OK(clarus_engine_push_text(e, "`[+.11Cw@n.43rR]", z, CLARUS_INPUT_ANNOTATIONS));
    if (english) {
        CHECK_OK(clarus_engine_set_language(e, "en-US"));
        CHECK_OK(clarus_engine_push_text(e, "hello.", z, 0));
    }
    CHECK_OK(clarus_engine_finish(e));
    size_t n = r.samples;
    clarus_engine_free(e);
    rec_clear(&r);
    return n;
}

int main(void)
{
    starved_input();
    mark_before_switch(0);
    mark_before_switch(1);
    size_t zh = render(1, 0);
    size_t en = render(0, 1);
    size_t both = render(1, 1);
    printf("Pronunciation alone, English alone, combined: %zu %zu %zu\n", zh, en, both);
    CHECK(zh > 0 && en > 0 && both > zh && both > en);
    return check_end("Mandarin language switching");
}
