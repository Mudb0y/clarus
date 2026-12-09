/* resample/wide.c -- stubbed wideband companion synthesiser (contract in resample/wide.h). */
#include "resample/wide.h"
#pragma GCC diagnostic ignored "-Wunused-parameter"

int  clarus_wide_create(clarus_wide **out) { return CLARUS_E_NOSYS; }
void clarus_wide_destroy(clarus_wide *w) { }
int  clarus_wide_configure(clarus_wide *w, const clarus_synth_cfg *cfg) { return CLARUS_E_NOSYS; }
void clarus_wide_set_volume(clarus_wide *w, int32_t percent) { }
int  clarus_wide_open(clarus_wide *w) { return CLARUS_E_NOSYS; }
int  clarus_wide_frame(clarus_wide *w, const int32_t par[CLARUS_FRAME_N], int32_t *out, size_t cap) { return CLARUS_E_NOSYS; }
int  clarus_wide_close(clarus_wide *w) { return CLARUS_E_NOSYS; }
