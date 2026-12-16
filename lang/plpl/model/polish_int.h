#ifndef CLARUS_POLISH_INT_H
#define CLARUS_POLISH_INT_H

#include <math.h>
#include <string.h>

#include "model/polish.h"
#include "units/units.h"

/* Half-open intervals in the shared frame grid. Silent closures may have no frames. */
typedef struct pl_sound {
    int lo, hi;
    char symbol;
    bool weak;
} pl_sound;

typedef struct pl_voice {
    clarus_stretch *s;
    const clarus_lang_env *env;
    pl_sound *sound;
    clarus_voice_frame *frames;
    double *pitch, *level;         /* tenths of Hz and dB, rounded only at output */
    int count;
} pl_voice;

static inline bool vowel(char c) { return strchr("aeiEcuox", c) != NULL; }
static inline double mix(double a, double b, double x) { return a + (b - a) * x; }
static inline double limit(double x, double a, double b) { return x < a ? a : x > b ? b : x; }
static inline double unit(double x) { return limit(x, 0, 1); }
static inline double bell(double x) { return exp(-0.5 * x * x); }
static inline double centre(pl_sound p) { return (p.lo + p.hi) * 0.5; }
static inline int nearest(double x)
{
    /* Ties to even, independent of the caller's floating point rounding mode. */
    int i = (int)floor(x);
    return i + (x - i > 0.5 || (x - i == 0.5 && i % 2 != 0));
}

static inline char symbol(const clarus_langdata *pl, const clarus_seg *g)
{
    return g->kind == CLARUS_SEG_PHONE ? pl->inv.sound[g->sound].name[0] : '_';
}

int clarus_pl_timing(const clarus_langdata *pl, const clarus_langdata *us, clarus_stretch *s,
                     clarus_stretch *proxy, const clarus_lang_env *env, const clarus_feat_watch *watch);
void clarus_pl_articulate(pl_voice *v, clarus_voice_frame *local);
void clarus_pl_glides(pl_voice *v, clarus_voice_frame *local);
int clarus_pl_prosody(pl_voice *v);

#endif
