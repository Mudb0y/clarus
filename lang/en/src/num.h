/*
 * lang/en/src/num.h -- internal interface for num.c beyond en.h (used by reader.c and unit tests).
 *
 * LOOK-AHEAD. Multi-token constructs (month + day, number + unit, time + "p.m.", spaced fractions)
 * inspect adjacent tokens via `en_look_fn` (positive offset ahead, -1 behind; backed in production
 * by `clarus_front_peek` / `clarus_front_consume`).
 *
 * OUTPUT. Emits words for the token's body plus trailing marks of any consumed subsequent tokens;
 * the first token's trailing marks stay with the caller (multi-token readings require an unmarked
 * leading token).
 */
#ifndef CLARUS_LANG_EN_NUM_H
#define CLARUS_LANG_EN_NUM_H

#include "en.h"

typedef int (*en_look_fn)(void *ctx, int i, clarus_tok *out);

/* Reads tok, and the tokens after it that its reading takes, as number words. 1 when it took the
   token (and *used tokens in all, at least 1, are read), 0 to pass, a negative error. Emits
   through the front end exactly as en_try_number does. */
int en_num_read(clarus_front *fe, const clarus_tok *tok, en_look_fn look, void *lctx, unsigned *used);

#endif /* CLARUS_LANG_EN_NUM_H */
