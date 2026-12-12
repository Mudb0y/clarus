/*
 * layout.c -- prints the size and member offsets of the structures of clarus.h, one
 * "struct.member offset" line each, for tests/nvda/t_driver.py to hold the driver's ctypes
 * definitions (nvda/addon/synthDrivers/clarus/_clarus.py) to.
 */
#include <stddef.h>
#include <stdio.h>

#include "clarus.h"

#define P(s, m) printf(#s "." #m " %zu\n", offsetof(s, m))

int main(void)
{
    printf("clarus_language %zu\n", sizeof(clarus_language));
    P(clarus_language, tag); P(clarus_language, name); P(clarus_language, native_name);
    P(clarus_language, voice_count);
    printf("clarus_voice %zu\n", sizeof(clarus_voice));
    P(clarus_voice, language); P(clarus_voice, index); P(clarus_voice, id); P(clarus_voice, name);
    P(clarus_voice, gender); P(clarus_voice, head_size); P(clarus_voice, pitch);
    P(clarus_voice, pitch_range); P(clarus_voice, roughness); P(clarus_voice, breathiness);
    P(clarus_voice, rate); P(clarus_voice, volume);
    printf("clarus_event %zu\n", sizeof(clarus_event));
    P(clarus_event, type); P(clarus_event, sample_rate); P(clarus_event, offset);
    P(clarus_event, samples); P(clarus_event, sample_count); P(clarus_event, id);
    P(clarus_event, name); P(clarus_event, mouth);
    printf("clarus_mouth %zu\n", sizeof(clarus_mouth));
    return 0;
}
