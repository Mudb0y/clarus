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

/* Commit the controls with a mark before switching dialects. Check their
   effect on the speech itself, since getters alone only confirm the request. */
static void speak_after_switch(recorder *out, const char *from, const char *to,
                               int pitch, int range, int speed)
{
    clarus_engine *e = rec_engine(from, out);
    CHECK_OK(clarus_engine_set_param(e, CLARUS_PARAM_PHONEME_EVENTS, 1));
    CHECK_OK(clarus_engine_set_param(e, CLARUS_PARAM_SAMPLE_RATE, 22050));
    CHECK_OK(clarus_engine_set_param(e, CLARUS_PARAM_PITCH, pitch));
    CHECK_OK(clarus_engine_set_param(e, CLARUS_PARAM_PITCH_RANGE, range));
    CHECK_OK(clarus_engine_set_param(e, CLARUS_PARAM_RATE, speed));
    CHECK_OK(clarus_engine_push_mark(e, 101));
    CHECK_OK(clarus_engine_set_language(e, to));
    CHECK_OK(clarus_engine_push_text(e, "明天，你好！", z, 0));
    CHECK_OK(clarus_engine_finish(e));
    CHECK(clarus_engine_language(e) == clarus_language_find(to));
    CHECK(out->samples > 0 && out->ends == 1 && out->n < REC_MAX_EVENTS);
    CHECK(rec_count(out, CLARUS_EVENT_PHONEME) > 0);
    CHECK(rec_count(out, CLARUS_EVENT_MARK) == 1);
    CHECK(out->ev[0].type == CLARUS_EVENT_MARK && out->ev[0].id == 101 && out->ev[0].offset == 0);
    CHECK(out->ev[0].rate == 22050);
    clarus_engine_free(e);
}

static void tonal_controls(const char *from, const char *to)
{
    static recorder other;
    const struct { int pitch, range; } variants[] = { { 25, 60 }, { 80, 0 } };
    speak_after_switch(&r, from, to, 80, 60, 35);
    for (size_t i = 0; i < sizeof variants / sizeof variants[0]; i++) {
        /* Pitch and range each move F0 while preserving segment timings. */
        speak_after_switch(&other, from, to, variants[i].pitch, variants[i].range, 35);
        CHECK(r.samples && r.samples == other.samples &&
              memcmp(r.pcm, other.pcm, r.samples * sizeof *r.pcm) != 0);
        CHECK(r.n == other.n && memcmp(r.ev, other.ev, r.n * sizeof *r.ev) == 0);
        rec_clear(&other);
    }
    speak_after_switch(&other, from, to, 80, 60, 80);
    CHECK(other.samples < r.samples);
    rec_clear(&other);
    rec_clear(&r);
}

int main(void)
{
    starved_input();
    mark_before_switch(0);
    mark_before_switch(1);
    tonal_controls("zh-CN", "zh-TW");
    tonal_controls("zh-TW", "zh-CN");
    size_t zh = render(1, 0);
    size_t en = render(0, 1);
    size_t both = render(1, 1);
    printf("Pronunciation alone, English alone, combined: %zu %zu %zu\n", zh, en, both);
    CHECK(zh > 0 && en > 0 && both > zh && both > en);
    return check_end("Mandarin language switching");
}
