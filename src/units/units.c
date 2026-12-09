/*
 * units/units.c -- ECI parameter/voice numeric maps and bounds (units/units.h).
 * Layer 1. Pure functions; no state.
 */
#include "units/units.h"

bool clarus_units_engine_ok(int vparam, int32_t value)
{
    switch (vparam) {
    case CLARUS_VP_GENDER: return value >= 0 && value <= 1;
    case CLARUS_VP_SPEED:  return value >= 0 && value <= 250;
    case CLARUS_VP_HEAD: case CLARUS_VP_PITCH: case CLARUS_VP_FLUCT: case CLARUS_VP_ROUGH:
    case CLARUS_VP_BREATH: case CLARUS_VP_VOLUME:
        return value >= 0 && value <= 100;
    default:            return false;
    }
}

bool clarus_units_real_ok(int vparam, int32_t value)
{
    switch (vparam) {
    case CLARUS_VP_GENDER: return value >= 0 && value <= 1;
    case CLARUS_VP_PITCH:  return value >= 40 && value <= 422;
    case CLARUS_VP_SPEED:  return value >= 70 && value <= 1297;
    case CLARUS_VP_VOLUME: return value >= 1 && value <= 65535;
    case CLARUS_VP_HEAD: case CLARUS_VP_FLUCT: case CLARUS_VP_ROUGH: case CLARUS_VP_BREATH:
        return value >= 1 && value <= 100;
    default:            return false;
    }
}

static int32_t speed_wpm(int32_t v) { return (14 * v * v + 1406 * v + 70250 + 500) / 1000; }

static int32_t volume_level(int32_t v)
{
    return v == 0 ? 1 : v == 100 ? 65535 : 655 * v;
}

/* The forward map of a parameter with another unit, and the largest engine value (0 for none). */
static int32_t forward(int vparam, int32_t v)
{
    switch (vparam) {
    case CLARUS_VP_PITCH:  return clarus_units_hz[v];
    case CLARUS_VP_SPEED:  return speed_wpm(v);
    case CLARUS_VP_VOLUME: return volume_level(v);
    default:            return v;
    }
}

static int32_t engine_max(int vparam)
{
    return vparam == CLARUS_VP_SPEED ? 250 : vparam == CLARUS_VP_GENDER ? 1 : 100;
}

int32_t clarus_units_to_real(int vparam, int32_t value)
{
    if (!clarus_units_engine_ok(vparam, value))
        return -1;
    return forward(vparam, value);
}

int32_t clarus_units_to_engine(int vparam, int32_t value)
{
    int32_t max, v = 0;

    if (!clarus_units_real_ok(vparam, value))
        return -1;
    if (vparam != CLARUS_VP_PITCH && vparam != CLARUS_VP_SPEED && vparam != CLARUS_VP_VOLUME)
        return value;
    max = engine_max(vparam);
    while (v < max && forward(vparam, v + 1) <= value)     /* the largest v with f(v) <= t */
        v++;
    if (v < max && forward(vparam, v + 1) - value < value - forward(vparam, v))
        v++;
    return v;
}

int32_t clarus_units_speed_pct(int32_t speed)
{
    if (speed < 0 || speed > 250)
        return -1;
    return clarus_units_pct_tab[50 + (speed - 50) / 2];      /* C division truncates toward zero */
}

int32_t clarus_units_rate_hz(int32_t param5)
{
    static const int32_t code[7] = { 8000, 11025, 22050, 16000, 32000, 44100, 48000 };

    if (param5 >= 0 && param5 <= 6)
        return code[param5];
    if (param5 == 8000 || (param5 >= 11025 && param5 <= 48000))
        return param5;
    return -1;
}
