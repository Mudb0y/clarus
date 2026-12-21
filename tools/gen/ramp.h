/* Host-side compiler for exact Q15 resonator curves. */
#ifndef CLARUS_GEN_RAMP_H
#define CLARUS_GEN_RAMP_H

#include <stdio.h>
#include <stdlib.h>

#include "synth/coeff.h"

static clarus_ramp fit_ramp(const char *name, const int16_t *v, int n, int offset)
{
    /* Only the two endpoint correction bits can change their
       difference. Allow one extra step for division towards zero. */
    int span = n - 1, delta = v[span] - v[0];
    int low = span ? 256 * (delta - 1) / span - 1 : 0;
    int high = span ? 256 * (delta + 2) / span + 1 : 0;

    for (int step = low; step <= high; step++) {
        if (step < INT16_MIN || step > INT16_MAX)
            continue;
        int base = v[0];
        for (int j = 1; j < n; j++) {
            int x = v[j] - clarus_ramp_delta(step, j);
            if (x < base)
                base = x;
        }
        if (base < INT16_MIN)
            continue;
        clarus_ramp row = { (int16_t)base, (int16_t)step, 0 };
        int j = 0;
        for (; j < n; j++) {
            int correction = v[j] - base - clarus_ramp_delta(step, j);
            if (correction < 0 || correction > 1)
                break;
            row.add |= (uint32_t)correction << j;
        }
        if (j == n)
            return row;
    }
    fprintf(stderr, "%s cannot represent the block at index %d exactly\n", name, offset);
    exit(EXIT_FAILURE);
}

static void print_ramps(const char *name, const int16_t *values, int count, int width)
{
    printf("const clarus_ramp %s[] = {\n", name);
    for (int i = 0; i < count; i += width) {
        int n = count - i < width ? count - i : width;
        clarus_ramp row = fit_ramp(name, values + i, n, i);
        for (int j = 0; j < n; j++) {
            if (clarus_ramp_at(&row, width, j) != values[i + j]) {
                fprintf(stderr, "%s failed reconstruction at index %d\n", name, i + j);
                exit(EXIT_FAILURE);
            }
        }
        printf("    { %d, %d, 0x%08Xu },\n", row.base, row.step, (unsigned)row.add);
    }
    puts("};\n");
}

#endif
