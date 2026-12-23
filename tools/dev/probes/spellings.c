/*
 * Count calls to the English spelling fallback without instrumenting
 * either library. Built by compare_spellings.py with GNU ld --wrap.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "clarus.h"
#include "lang/lang.h"
#include "pack/pack.h"
#include "text/lex_int.h"
#include "../../../lang/en/src/word.h"

#ifndef CLARUS_RULE_VM
#  error "Compile the spelling probe with the full language data layout"
#endif

static unsigned calls;
static bool disable;
#ifdef CLARUS_TRIAL_SPELLING
static en_dialect trial_dialect;
int trial_spell(const uint8_t *, size_t, en_dialect, const clarus_lt_sink *);
#endif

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
#ifdef CLARUS_TRIAL_SPELLING
    (void)v;
    (void)budget;
    (void)info;
    return trial_spell(letters, n, trial_dialect, sink);
#else
    return __real_clarus_g2p_exec(v, letters, n, budget, sink, info);
#endif
}

/* Run the spelling stage on known words. Keep the same English
   syllabifier and primary stress repair on either side of a comparison.
   Suppress later dialect adjustments such as US flapping because the
   reference lexicons contain citation forms. */
static int isolated(const char *tag)
{
    static clarus_langdata data;
    en_dialect dialect;
    if (!strcmp(tag, "en-US"))
        dialect = EN_US;
    else if (!strcmp(tag, "en-GB"))
        dialect = EN_GB;
    else
        return 1;
    const clarus_lang *lang = clarus_lang_find(0x00010000u + (uint32_t)dialect);
    if (!lang || clarus_langdata_open(&data, lang->pack, *lang->pack_size, NULL, NULL) != 0)
        return 1;

    char line[256];
    int result = 0;
    clock_t ticks = 0;
    while (fgets(line, sizeof line, stdin)) {
        size_t length = strcspn(line, "\n");
        clarus_buf out = CLARUS_BUF_INIT;
        int source = EN_WS_NONE;
        if (!length || line[length] != '\n') {
            result = 1;
            break;
        }
        calls = 0;
        clock_t start = clock();
        int rc = en_word_pron(&data, dialect, (const uint8_t *)line, length, 0,
                              EN_WM_NO_LEXICON | EN_WM_NO_RULES, &out, &source);
        ticks += clock() - start;
        if (rc || !out.len || calls != 1 || (source != EN_WS_RULES && source != EN_WS_LETTERS)) {
            fprintf(stderr, "%s cannot isolate %s", tag, line);
            result = 1;
        } else {
            printf("%u\t%.*s\n", (unsigned)(source == EN_WS_LETTERS), (int)out.len, (const char *)out.p);
        }
        clarus_buf_free(&out);
        if (result)
            break;
    }
    printf("ticks\t%ld\t%ld\n", (long)ticks, (long)CLOCKS_PER_SEC);
    clarus_pack_release();
    return result || ferror(stdin) || fflush(stdout) == EOF;
}

int main(int argc, char **argv)
{
    clarus_engine *engine = NULL;
    char line[256];
    int result = 0;

#ifdef CLARUS_TRIAL_SPELLING
    if (argc < 2 || (strcmp(argv[1], "en-US") && strcmp(argv[1], "en-GB")))
        return 1;
    trial_dialect = !strcmp(argv[1], "en-GB") ? EN_GB : EN_US;
#endif
    if (argc == 3 && !strcmp(argv[2], "--isolated"))
        return isolated(argv[1]);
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
