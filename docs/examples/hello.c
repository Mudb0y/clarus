/* hello.c: speak a sentence through libclarus and write raw 16-bit samples to standard output. */
#include <stdint.h>
#include <stdio.h>

#include "clarus.h"

static int on_event(void *user, const clarus_event *ev)
{
    (void)user;
    if (ev->type == CLARUS_EVENT_AUDIO)
        fwrite(ev->samples, sizeof(int16_t), ev->sample_count, stdout);
    else if (ev->type == CLARUS_EVENT_MARK)
        fprintf(stderr, "mark %s at sample %llu\n", ev->name != NULL ? ev->name : "(numbered)",
                (unsigned long long)ev->offset);
    return CLARUS_CONTINUE;
}

int main(void)
{
    clarus_engine *engine;
    clarus_status st = clarus_engine_new("en-US", &engine);

    if (st != CLARUS_OK) {
        fprintf(stderr, "hello: %s\n", clarus_status_string(st));
        return 1;
    }
    clarus_engine_set_handler(engine, on_event, NULL);
    clarus_engine_set_param(engine, CLARUS_PARAM_RATE, 60);
    st = clarus_engine_speak(engine,
                             "<speak version=\"1.1\" xml:lang=\"en-US\">"
                             "The cat sat <mark name=\"mat\"/>on the mat.</speak>",
                             CLARUS_NUL_TERMINATED, CLARUS_INPUT_SSML);
    if (st != CLARUS_OK)
        fprintf(stderr, "hello: %s\n", clarus_status_string(st));
    clarus_engine_free(engine);
    return st == CLARUS_OK ? 0 : 1;
}
