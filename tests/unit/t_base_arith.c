/*
 * base/base.h: error codes, exact/wrapping arithmetic helpers, and ASCII character predicates.
 * Under UndefinedBehaviorSanitizer (Zig's Debug and ReleaseSafe builds, or -Dsanitize=undefined)
 * this also verifies that the wrapping helpers wrap without triggering signed-overflow sanitiser
 * faults.
 */
#include <limits.h>

#include "base/base.h"
#include "test.h"

int main(void)
{
    /* Errors: every enumerator has its own name; a count and a number that is no error have
       theirs; never NULL. */
    static const struct { int err; const char *name; } names[] = {
        { CLARUS_E_OK, "CLARUS_E_OK" },                   { CLARUS_E_NOMEM, "CLARUS_E_NOMEM" },
        { CLARUS_E_ARG, "CLARUS_E_ARG" },             { CLARUS_E_STATE, "CLARUS_E_STATE" },
        { CLARUS_E_DATA, "CLARUS_E_DATA" },           { CLARUS_E_LIMIT, "CLARUS_E_LIMIT" },
        { CLARUS_E_CANCELLED, "CLARUS_E_CANCELLED" }, { CLARUS_E_INTERNAL, "CLARUS_E_INTERNAL" },
        { CLARUS_E_NOSYS, "CLARUS_E_NOSYS" },         { CLARUS_E_IO, "CLARUS_E_IO" },
    };
    for (size_t i = 0; i < CLARUS_COUNT(names); i++) CHECK_STR(clarus_err_name(names[i].err), names[i].name);
    CHECK_EQ(CLARUS_COUNT(names), 10);
    CHECK_EQ(CLARUS_E_OK, 0);
    for (size_t i = 1; i < CLARUS_COUNT(names); i++) CHECK(names[i].err < 0);
    CHECK_STR(clarus_err_name(1), "(count)");
    CHECK_STR(clarus_err_name(INT_MAX), "(count)");
    CHECK_STR(clarus_err_name(-10), "(unknown error)");
    CHECK_STR(clarus_err_name(INT_MIN), "(unknown error)");

    /* 32-bit wrap-around, said out loud. */
    CHECK_EQ(clarus_add32w(1, 2), 3);
    CHECK_EQ(clarus_add32w(INT32_MAX, 1), INT32_MIN);
    CHECK_EQ(clarus_add32w(INT32_MIN, -1), INT32_MAX);
    CHECK_EQ(clarus_add32w(INT32_MIN, INT32_MIN), 0);
    CHECK_EQ(clarus_add32w(INT32_MAX, INT32_MAX), -2);
    CHECK_EQ(clarus_sub32w(5, 7), -2);
    CHECK_EQ(clarus_sub32w(INT32_MIN, 1), INT32_MAX);
    CHECK_EQ(clarus_sub32w(INT32_MAX, -1), INT32_MIN);
    CHECK_EQ(clarus_sub32w(0, INT32_MIN), INT32_MIN);
    CHECK_EQ(clarus_mul32w(-3, 7), -21);
    CHECK_EQ(clarus_mul32w(65536, 65536), 0);
    CHECK_EQ(clarus_mul32w(65536, 32768), INT32_MIN);
    CHECK_EQ(clarus_mul32w(46341, 46341), -2147479015);       /* 2147488281 - 2^32 */
    CHECK_EQ(clarus_mul32w(INT32_MIN, -1), INT32_MIN);
    CHECK_EQ(clarus_mul32w(INT32_MAX, INT32_MAX), 1);

    /* The low sixteen bits, wrapped and not clipped. */
    CHECK_EQ(clarus_wrap16(0), 0);
    CHECK_EQ(clarus_wrap16(32767), 32767);
    CHECK_EQ(clarus_wrap16(32768), -32768);
    CHECK_EQ(clarus_wrap16(65535), -1);
    CHECK_EQ(clarus_wrap16(65536), 0);
    CHECK_EQ(clarus_wrap16(-32768), -32768);
    CHECK_EQ(clarus_wrap16(-32769), 32767);
    CHECK_EQ(clarus_wrap16(0x12345678), 0x5678);
    CHECK_EQ(clarus_wrap16(INT32_MIN), 0);
    CHECK_EQ(clarus_wrap16(INT32_MAX), -1);

    /* trunc(a * b / c): toward zero on both sides of it, the product in 64 bits. */
    CHECK_EQ(clarus_muldiv_trunc(7, 3, 2), 10);
    CHECK_EQ(clarus_muldiv_trunc(-7, 3, 2), -10);
    CHECK_EQ(clarus_muldiv_trunc(7, -3, 2), -10);
    CHECK_EQ(clarus_muldiv_trunc(7, 3, -2), -10);
    CHECK_EQ(clarus_muldiv_trunc(-7, -3, 2), 10);
    CHECK_EQ(clarus_muldiv_trunc(1, 1, 2), 0);
    CHECK_EQ(clarus_muldiv_trunc(-1, 1, 2), 0);
    CHECK_EQ(clarus_muldiv_trunc(0, 12345, 7), 0);
    CHECK_EQ(clarus_muldiv_trunc(INT32_MAX, INT32_MAX, INT32_MAX), INT32_MAX);
    CHECK_EQ(clarus_muldiv_trunc(INT32_MIN, INT32_MAX, INT32_MAX), INT32_MIN);
    CHECK_EQ(clarus_muldiv_trunc(INT32_MIN, INT32_MIN, INT32_MIN), INT32_MIN);
    CHECK_EQ(clarus_muldiv_trunc(1000000, 1000000, 1000), 1000000000);
    CHECK_EQ(clarus_muldiv_trunc(-1000000, 999999, 1000000), -999999);
    CHECK_EQ(clarus_muldiv_trunc(-1000000, 999999, 1000001), -999998);    /* -999998.000002 */
    CHECK_EQ(clarus_muldiv_trunc(-2000000001, 3, 4), -1500000000);        /* -1500000000.75 */

    /* floor(x * pct / 100) on what is not negative. */
    CHECK_EQ(clarus_scale_pct(1000, 50), 500);
    CHECK_EQ(clarus_scale_pct(7, 33), 2);
    CHECK_EQ(clarus_scale_pct(199, 50), 99);
    CHECK_EQ(clarus_scale_pct(1, 99), 0);
    CHECK_EQ(clarus_scale_pct(0, 250), 0);
    CHECK_EQ(clarus_scale_pct(3, 0), 0);
    CHECK_EQ(clarus_scale_pct(40, 250), 100);
    CHECK_EQ(clarus_scale_pct(INT32_MAX, 100), INT32_MAX);
    CHECK_EQ(clarus_scale_pct(INT32_MAX, 50), 1073741823);
    CHECK_EQ(clarus_scale_pct(INT32_MAX, 1), 21474836);

    /* The character tests know ASCII and nothing else, whatever the locale. */
    int digits = 0, uppers = 0, lowers = 0, alphas = 0;
    for (int c = -1; c < 256; c++) {
        digits += clarus_is_digit(c);
        uppers += clarus_is_upper(c);
        lowers += clarus_is_lower(c);
        alphas += clarus_is_alpha(c);
        CHECK_EQ(clarus_is_alpha(c), clarus_is_upper(c) || clarus_is_lower(c));
        if (c < 0 || c > 127) CHECK(!clarus_is_digit(c) && !clarus_is_alpha(c));
    }
    CHECK_EQ(digits, 10);
    CHECK_EQ(uppers, 26);
    CHECK_EQ(lowers, 26);
    CHECK_EQ(alphas, 52);
    CHECK(clarus_is_digit('0') && clarus_is_digit('9') && !clarus_is_digit('/') && !clarus_is_digit(':'));
    CHECK(clarus_is_upper('A') && clarus_is_upper('Z') && !clarus_is_upper('@') && !clarus_is_upper('['));
    CHECK(clarus_is_lower('a') && clarus_is_lower('z') && !clarus_is_lower('`') && !clarus_is_lower('{'));
    CHECK(!clarus_is_alpha(0xE9) && !clarus_is_upper(0xC9) && !clarus_is_lower(0xE9));  /* e acute, 1252 */

    return clarus_test_end();
}
