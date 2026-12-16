#ifndef CLARUS_POLISH_INT_H
#define CLARUS_POLISH_INT_H

#include <string.h>

#include "base/fxmath.h"
#include "model/polish.h"
#include "units/units.h"

/* Fixed point throughout (base/fxmath.h): fx is a clarus_q, K(n, d) the constant n / d, I(i) the
   integer i. No floating point, so the model runs alike on every port, the kernel's included. */
typedef clarus_q fx;
#define K(n, d) CLARUS_Q(n, d)
#define I(i)    clarus_q_int(i)
#define ONE     CLARUS_Q_ONE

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
    fx *pitch, *level;             /* tenths of Hz and dB, rounded only at output */
    int count;
} pl_voice;

static inline bool vowel(char c) { return strchr("aeiEcuox", c) != NULL; }
static inline fx mul(fx a, fx b) { return clarus_q_mul(a, b); }
static inline fx dvd(fx a, fx b) { return clarus_q_div(a, b); }
static inline fx mix(fx a, fx b, fx x) { return clarus_q_mix(a, b, x); }
static inline fx limit(fx x, fx a, fx b) { return x < a ? a : x > b ? b : x; }
static inline fx unit(fx x) { return limit(x, 0, ONE); }
static inline fx fmin_q(fx a, fx b) { return a < b ? a : b; }
static inline fx fmax_q(fx a, fx b) { return a > b ? a : b; }
static inline fx bell(fx x) { return clarus_q_exp(-mul(x, x) / 2); }
static inline fx centre(pl_sound p) { return clarus_q_ratio(p.lo + p.hi, 2); }
/* Ties to even, as the reference did. */
static inline int nearest(fx x) { return (int)clarus_q_round_even_int(x); }
/* (int) of a value: towards zero. */
static inline int trunc_int(fx x) { return (int)clarus_q_trunc_int(x); }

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
