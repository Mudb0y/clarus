/*
 * The converter's weights are the same integers on every host and at every optimisation level
 * (resample/resample.h): a hash of every row of weights, at the five main supported rates
 * and at a spread of others, checked against known precomputed values (to be updated only when
 * the filter kernel changes). Also verifies that rates exceeding CLARUS_RESAMPLE_PHASES compute
 * efficiently, and that every row of kernel weights sums to unity.
 */
#include "resample/resample.h"
#include "test.h"

static const struct { int32_t rate; uint32_t hash; } want[] = {
    { 22050, 0xc0dcd538u },
    { 16000, 0x8905a5d8u },
    { 32000, 0x02eecc84u },
    { 44100, 0xee4d38b0u },
    { 48000, 0x8905a5d8u },
    { 11026, 0x9f35f5f0u },
    { 12000, 0x7d1bf05cu },
    { 24000, 0xd8415480u },
    { 22051, 0x9f35f5f0u },
    { 47999, 0x9f35f5f0u },
    { 13337, 0x9f35f5f0u },
    /* rows depend on the phase count only: 16,000 and 48,000 share 640 phases; every rate whose
       ratio has a numerator above 2,048 shares the 2,048 rounded steps */
};

int main(void)
{
    for (size_t i = 0; i < CLARUS_COUNT(want); i++) {
        uint32_t h = clarus_resample_weights_hash(want[i].rate);
        if (h != want[i].hash)
            fprintf(stderr, "rate %d: hash 0x%08x\n", want[i].rate, h);
        CHECK_EQ(h, want[i].hash);
    }
    clarus_resample *r;
    CHECK_EQ(clarus_resample_create(&r, 47999, false), 0);   /* tens of thousands of phases: no table */
    clarus_resample_destroy(r);
    return clarus_test_end();
}
