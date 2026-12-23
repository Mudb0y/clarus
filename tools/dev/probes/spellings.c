/*
 * Count calls to the English spelling fallback without instrumenting
 * either library. Built by compare_spellings.py with GNU ld --wrap.
 */
#include <stdio.h>
#include <string.h>

#include "clarus.h"
#include "text/lex_int.h"

static unsigned calls;
static bool disable;

typedef int spelling_exec(const clarus_lt_view *, const uint8_t *, size_t, uint32_t,
                          const clarus_lt_sink *, clarus_lts_info *);

spelling_exec __real_clarus_g2p_exec;
spelling_exec __wrap_clarus_g2p_exec;

int __wrap_clarus_g2p_exec(const clarus_lt_view *v, const uint8_t *letters, size_t n,
                           uint32_t budget, const clarus_lt_sink *sink, clarus_lts_info *info)
{
    calls++;
    if (disable)
        return CLARUS_E_LIMIT;
    return __real_clarus_g2p_exec(v, letters, n, budget, sink, info);
}

int main(int argc, char **argv)
{
    clarus_engine *engine = NULL;
    char line[256];
    int result = 0;

    if (argc != 2 && !(argc == 3 && !strcmp(argv[2], "--disable")))
        return 1;
    disable = argc == 3;
    if (clarus_engine_new(argv[1], &engine))
        return 1;
    while (fgets(line, sizeof line, stdin)) {
        char *phones = NULL;
        size_t length = strcspn(line, "\n");

        calls = 0;
        if (!length || line[length] != '\n' ||
            clarus_engine_phonemize(engine, line, length, 0, &phones)) {
            fprintf(stderr, "%s cannot read %s", argv[1], line);
            result = 1;
            break;
        }
        printf("%u\t%s\n", calls, phones);
        clarus_free(phones);
    }
    clarus_engine_free(engine);
    return result || ferror(stdin) || fflush(stdout) == EOF;
}
