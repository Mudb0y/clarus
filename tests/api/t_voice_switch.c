/* Compile against include/clarus.h and tests/api/check.h, with en-US, fi-FI, pt-BR and ko-KR. */
#include "check.h"

static recorder a, b;

/* Speak with the acoustic view before either English reader is open.
   The same Polish engine must survive both dictionaries being filled. */
static void check_acoustic_voice(void)
{
    const char *text = "Jest godzina ósma.";
    const char *tags[] = { "en-US", "en-GB" };
    if (!clarus_language_find("pl-PL"))
        return;
    clarus_engine *pl = rec_engine("pl-PL", &a);
    CHECK_OK(clarus_engine_speak(pl, text, CLARUS_NUL_TERMINATED, 0));
    for (size_t i = 0; i < sizeof tags / sizeof tags[0]; i++) {
        if (!clarus_language_find(tags[i]))
            continue;
        clarus_engine *en = rec_engine(tags[i], &b);
        CHECK_OK(clarus_engine_speak(en, "I read a book.", CLARUS_NUL_TERMINATED, 0));
        CHECK(b.samples > 0);
        clarus_engine_free(en);
        rec_clear(&b);
    }
    /* Compare first utterances. Consecutive utterances retain timing state. */
    CHECK_OK(clarus_engine_reset(pl));
    CHECK_OK(clarus_engine_set_handler(pl, rec_handler, &b));
    CHECK_OK(clarus_engine_speak(pl, text, CLARUS_NUL_TERMINATED, 0));
    CHECK(a.samples > 0 && a.samples == b.samples &&
          memcmp(a.pcm, b.pcm, a.samples * sizeof *a.pcm) == 0);
    clarus_engine_free(pl);
    rec_clear(&a);
    rec_clear(&b);
}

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
    check_acoustic_voice();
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
