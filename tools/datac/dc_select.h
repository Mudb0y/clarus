/* Host representation of ordered rules selecting a vector of voice codes. */
#ifndef CLARUS_DC_SELECT_H
#define CLARUS_DC_SELECT_H

#include "dc_guard.h"

typedef struct dc_action {
    int16_t values[36]; /* Twelve voice points, each a form and two operands. */
    int width;
    uint8_t start, end;
} dc_action;

/* Keep polarity separate from all eight bits of the predicate ID.
   The writer chooses an encoding once diagnostics are known. */
enum { DC_TEST_ID = 255, DC_NEGATE = 256 };
typedef struct dc_clause {
    uint8_t n;
    uint16_t ops[CLM_STREAM];
    uint32_t result;
} dc_clause;

typedef struct dc_select {
    struct dc_select *next;
    const clarus_datac_file *file;
    const char *name;
    int line;
    bool shaped;
    int16_t level;
    clm_select header;
    dc_predicate tests[UINT8_MAX];
    dc_clause rules[UINT8_MAX], *traces;
    uint8_t *ref_test;
    unsigned words;
    dc_action actions[UINT8_MAX];
    int lines[UINT8_MAX];
    dc_reference *ref;
    int nref, nentry;
} dc_select;

const char *const *dc_adjustment_labels(const char *feature);
bool dc_select_prepare(clarus_datac *dc, dc_select *s);
void dc_select_vector(clarus_datac *dc, const dc_select *s, const int32_t *v, int32_t *want, uint32_t *entry);
void dc_select_check(clarus_datac *dc, const dc_select *s, const clarus_clm *model, int output);

#endif
