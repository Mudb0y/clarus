/*
 * tests/unit/t_units_maps.c -- unit conversion maps (units/units.h): every check value, full
 * inverses over all real-world values, speed percentage at all 251 settings, and sample rates.
 * The conversion formulas are checked independently here against the library.
 */
#include <math.h>

#include "test.h"
#include "units/units.h"

static int32_t f_speed(int v)  { return (14 * v * v + 1406 * v + 70250 + 500) / 1000; }
static int32_t f_volume(int v) { return v == 0 ? 1 : v == 100 ? 65535 : 655 * v; }
static int32_t f_pitch(int v)  { return (int32_t)floor(34.623492 + 4.891021 * exp(0.04371 * v) + 0.5); }

/* Nearest inverse: largest v with f(v) <= t; v + 1 instead if strictly nearer. */
static int ref_inverse(int32_t (*f)(int), int max, int32_t t)
{
    int v = 0;
    for (int i = 0; i <= max; i++)
        if (f(i) <= t)
            v = i;
    if (v < max && f(v + 1) - t < t - f(v))
        v++;
    return v;
}

int main(void)
{
    static const int sp[][2] = { { 0, 70 }, { 50, 176 }, { 100, 351 }, { 250, 1297 } };
    static const int pt[][2] = { { 0, 40 }, { 4, 40 }, { 5, 41 }, { 25, 49 }, { 50, 78 }, { 65, 118 },
                                 { 75, 164 }, { 81, 203 }, { 93, 320 }, { 100, 422 } };

    for (size_t i = 0; i < CLARUS_COUNT(sp); i++)
        CHECK_EQ(clarus_units_to_real(CLARUS_VP_SPEED, sp[i][0]), sp[i][1]);
    for (size_t i = 0; i < CLARUS_COUNT(pt); i++)
        CHECK_EQ(clarus_units_to_real(CLARUS_VP_PITCH, pt[i][0]), pt[i][1]);
    CHECK_EQ(clarus_units_to_real(CLARUS_VP_VOLUME, 0), 1);
    CHECK_EQ(clarus_units_to_real(CLARUS_VP_VOLUME, 1), 655);
    CHECK_EQ(clarus_units_to_real(CLARUS_VP_VOLUME, 99), 64845);
    CHECK_EQ(clarus_units_to_real(CLARUS_VP_VOLUME, 100), 65535);
    CHECK_EQ(clarus_units_to_real(CLARUS_VP_HEAD, 37), 37);
    CHECK_EQ(clarus_units_to_real(CLARUS_VP_PITCH, 101), -1);

    /* every engine value forward, every real-world value inverse */
    for (int v = 0; v <= 250; v++)
        CHECK_EQ(clarus_units_to_real(CLARUS_VP_SPEED, v), f_speed(v));
    for (int v = 0; v <= 100; v++) {
        CHECK_EQ(clarus_units_to_real(CLARUS_VP_PITCH, v), f_pitch(v));
        CHECK_EQ(clarus_units_to_real(CLARUS_VP_VOLUME, v), f_volume(v));
    }
    for (int t = 40; t <= 422; t++)
        CHECK_EQ(clarus_units_to_engine(CLARUS_VP_PITCH, t), ref_inverse(f_pitch, 100, t));
    for (int t = 70; t <= 1297; t++)
        CHECK_EQ(clarus_units_to_engine(CLARUS_VP_SPEED, t), ref_inverse(f_speed, 250, t));
    for (int t = 1; t <= 65535; t++)
        CHECK_EQ(clarus_units_to_engine(CLARUS_VP_VOLUME, t), ref_inverse(f_volume, 100, t));
    CHECK_EQ(clarus_units_to_engine(CLARUS_VP_PITCH, 40), 4);         /* the largest of 0 to 4 */
    CHECK_EQ(clarus_units_to_engine(CLARUS_VP_PITCH, 422), 100);
    CHECK_EQ(clarus_units_to_engine(CLARUS_VP_PITCH, 39), -1);
    CHECK_EQ(clarus_units_to_engine(CLARUS_VP_HEAD, 0), -1);          /* 0 is refused in real-world units */
    CHECK_EQ(clarus_units_to_engine(CLARUS_VP_HEAD, 100), 100);
    /* 200 wpm maps to engine 58, which maps forward to 199 */
    CHECK_EQ(clarus_units_to_engine(CLARUS_VP_SPEED, 200), 58);
    CHECK_EQ(clarus_units_to_real(CLARUS_VP_SPEED, 58), 199);

    /* ranges */
    CHECK(clarus_units_engine_ok(CLARUS_VP_SPEED, 250) && !clarus_units_engine_ok(CLARUS_VP_SPEED, 251));
    CHECK(clarus_units_engine_ok(CLARUS_VP_GENDER, 1) && !clarus_units_engine_ok(CLARUS_VP_GENDER, 2));
    CHECK(clarus_units_engine_ok(CLARUS_VP_HEAD, 0) && !clarus_units_engine_ok(CLARUS_VP_HEAD, 101));
    CHECK(!clarus_units_engine_ok(CLARUS_VP_N, 0) && !clarus_units_engine_ok(CLARUS_VP_PITCH, -1));
    CHECK(clarus_units_real_ok(CLARUS_VP_PITCH, 40) && !clarus_units_real_ok(CLARUS_VP_PITCH, 39));
    CHECK(clarus_units_real_ok(CLARUS_VP_PITCH, 422) && !clarus_units_real_ok(CLARUS_VP_PITCH, 423));
    CHECK(clarus_units_real_ok(CLARUS_VP_SPEED, 70) && !clarus_units_real_ok(CLARUS_VP_SPEED, 69));
    CHECK(clarus_units_real_ok(CLARUS_VP_SPEED, 1297) && !clarus_units_real_ok(CLARUS_VP_SPEED, 1298));
    CHECK(clarus_units_real_ok(CLARUS_VP_VOLUME, 65535) && !clarus_units_real_ok(CLARUS_VP_VOLUME, 0));
    CHECK(!clarus_units_real_ok(CLARUS_VP_ROUGH, 0) && clarus_units_real_ok(CLARUS_VP_ROUGH, 1));
    CHECK(clarus_units_real_ok(CLARUS_VP_GENDER, 0) && !clarus_units_real_ok(CLARUS_VP_GENDER, 2));

    /* speed percentage across all engine speed settings 0..250 */
    for (int s = 0; s <= 250; s++) {
        int k = 50 + (s - 50) / 2;
        CHECK_EQ(clarus_units_speed_pct(s), (int32_t)floor(100.0 * exp((50.0 - k) / 25.0) + 0.5));
    }
    CHECK_EQ(clarus_units_speed_pct(50), 100);
    CHECK_EQ(clarus_units_speed_pct(49), 100);
    CHECK_EQ(clarus_units_speed_pct(51), 100);
    CHECK_EQ(clarus_units_speed_pct(60), 82);
    CHECK_EQ(clarus_units_speed_pct(70), 67);
    CHECK_EQ(clarus_units_speed_pct(100), 37);
    CHECK_EQ(clarus_units_speed_pct(0), 272);
    CHECK_EQ(clarus_units_speed_pct(250), 2);
    CHECK_EQ(clarus_units_speed_pct(251), -1);
    CHECK_EQ(clarus_units_speed_pct(-1), -1);

    /* sample rate code table and direct pass-through */
    {
        static const int code[7] = { 8000, 11025, 22050, 16000, 32000, 44100, 48000 };
        for (int i = 0; i < 7; i++)
            CHECK_EQ(clarus_units_rate_hz(i), code[i]);
        CHECK_EQ(clarus_units_rate_hz(8000), 8000);
        CHECK_EQ(clarus_units_rate_hz(11025), 11025);
        CHECK_EQ(clarus_units_rate_hz(12345), 12345);
        CHECK_EQ(clarus_units_rate_hz(48000), 48000);
        CHECK_EQ(clarus_units_rate_hz(-1), -1);
        CHECK_EQ(clarus_units_rate_hz(7), -1);
        CHECK_EQ(clarus_units_rate_hz(7999), -1);
        CHECK_EQ(clarus_units_rate_hz(8001), -1);
        CHECK_EQ(clarus_units_rate_hz(11024), -1);
        CHECK_EQ(clarus_units_rate_hz(48001), -1);
        CHECK_EQ(clarus_units_synth_rate(8000), 8000);
        CHECK_EQ(clarus_units_synth_rate(44100), 11025);
    }
    return clarus_test_end();
}
