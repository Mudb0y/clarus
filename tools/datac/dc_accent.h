#ifndef CLARUS_DC_ACCENT_H
#define CLARUS_DC_ACCENT_H

#include "datac_int.h"

/* One reference for each constant selector in the pitch model's law pool.
   Two selectors can share a source block if they share the original row. */
typedef struct dc_accent {
    const char *name;
    const int16_t *ref;
    int width;
    bool signature_only;        /* A layout supplies the field count and sharing groups only. */
    uint8_t *code;
    unsigned size;
    int *line;
} dc_accent;

void dc_accents_compile(clarus_datac *dc, dc_accent *table, int count);
void dc_accent_check(clarus_datac *dc, const dc_accent *a, const clarus_match *program);
void dc_accent_eval(const clarus_clm *m, int out);
int dc_accent_explain(const clarus_clm *m, int out, const dc_dbg_out *debug, char *const *args, int n);
#endif
