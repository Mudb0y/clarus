/* Host representation of a conditional scalar rule. */
#ifndef CLARUS_DC_GUARD_H
#define CLARUS_DC_GUARD_H

#include "datac_int.h"
#include "pack/clm_int.h"

typedef struct dc_predicate {
    const char *name;
    int op, pos, arg;
    int32_t *members;
    int n;
} dc_predicate;

typedef struct dc_reference {
    dc_predicate test;                 /* CLM_N_LEAF stores its value in arg */
    unsigned no;                       /* leaf entry, or relative index of the no branch */
} dc_reference;

typedef struct dc_guard {
    clm_result result;
    dc_predicate tests[CLM_G_MAX];
    uint8_t entries[1 << CLM_G_MAX];
    unsigned nentry;
    dc_reference *ref;
    int nref;
} dc_guard;

bool dc_guard_prepare(clarus_datac *dc, const dc_duration *d);
void dc_guard_check(clarus_datac *dc, const dc_duration *d, const clarus_clm *model, int output);
void dc_guard_vector(clarus_datac *dc, const dc_duration *d, const int32_t *features,
                     int32_t *want, uint32_t *entry);

#endif
