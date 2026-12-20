/* Host representation of ordered rules selecting a vector of voice codes. */
#ifndef CLARUS_DC_SELECT_H
#define CLARUS_DC_SELECT_H

#include "dc_guard.h"

typedef struct dc_action {
    int16_t values[6];
    int width;
    uint8_t start, end;
} dc_action;

typedef struct dc_select {
    struct dc_select *next;
    const clarus_datac_file *file;
    const char *name;
    int line;
    bool shaped;
    int16_t level;
    clm_select header;
    dc_predicate tests[CLM_SELECT_MAX];
    clm_case rules[UINT8_MAX], traces[UINT8_MAX];
    dc_action actions[UINT8_MAX];
    int lines[UINT8_MAX];
    dc_reference *ref;
    int nref, nentry;
} dc_select;

bool dc_select_prepare(clarus_datac *dc, dc_select *s);
void dc_select_vector(clarus_datac *dc, const dc_select *s, const int32_t *v, int32_t *want, uint32_t *entry);
void dc_select_check(clarus_datac *dc, const dc_select *s, const clarus_clm *model, int output);

#endif
