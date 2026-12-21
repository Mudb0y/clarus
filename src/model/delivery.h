/* Compiled US English adjustments. See lang/enus/delivery.rules.
   Each operation has one slot. Zero count, sound or lead disables it.
   Sounds are one-byte symbols, independent of pack inventory order. */
#ifndef CLARUS_MODEL_DELIVERY_H
#define CLARUS_MODEL_DELIVERY_H

#include <stdint.h>

typedef struct clarus_delivery {
    uint8_t light;
    uint8_t stress, gap, pre, count;
    uint8_t sound, f1_add, b2_add, av_sub;
    uint8_t follower, release;
    uint8_t from, to, lead;
    uint16_t b3;
} clarus_delivery;

extern const clarus_delivery clarus_us_delivery;

#endif
