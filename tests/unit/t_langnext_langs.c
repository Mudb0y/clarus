/*
 * tests/unit/t_langnext_langs.c -- verify every registered language skeleton (checks implemented
 * in langcheck.h): registry order, language metadata, notation parsing of own symbols and refusal
 * of foreign symbols, report-only symbols, preset voices, character set, and refusal by
 * clarus_engine_probe when a language has no compiled model.
 */
#include "test.h"

#include "langcheck.h"

int main(void)
{
    CHECK(clarus_lang_count() > 0);
    CHECK_EQ(langcheck_run(NULL, NULL, NULL), 0);
    return clarus_test_end();
}
