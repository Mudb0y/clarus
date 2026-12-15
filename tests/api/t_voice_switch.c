/* Compile against include/clarus.h and tests/api/check.h, with en-US, fi-FI, pt-BR and ko-KR. */
#include "check.h"

static recorder a, b;

static void record_switch(const char *tag, int fast, recorder *r)
{
    clarus_engine *e = rec_engine("en-US", r);
    if (fast) {
        CHECK_OK(clarus_engine_set_param(e, CLARUS_PARAM_RATE, 124));
        CHECK_OK(clarus_engine_set_param(e, CLARUS_PARAM_PITCH, 95));
    }
    CHECK_OK(clarus_engine_speak(e, "hello.", CLARUS_NUL_TERMINATED, 0));
    rec_clear(r);
    CHECK_OK(clarus_engine_set_voice(e, clarus_language_voice(clarus_language_find(tag), 0)));
    CHECK_OK(clarus_engine_speak(e, "12345.", CLARUS_NUL_TERMINATED, 0));
    clarus_engine_free(e);
}

int main(void)
{
    const char *tags[] = {"fi-FI", "pt-BR", "ko-KR"};
    for (size_t i = 0; i < sizeof tags / sizeof tags[0]; i++) {
        record_switch(tags[i], 0, &a);
        record_switch(tags[i], 1, &b);
        printf("%s, normal and fast history: %zu %zu samples\n", tags[i], a.samples, b.samples);
        CHECK(a.samples > 0 && a.samples == b.samples &&
              memcmp(a.pcm, b.pcm, a.samples * sizeof *a.pcm) == 0);
        rec_clear(&a);
        rec_clear(&b);
    }
    return check_end("Clarus voice switching");
}
