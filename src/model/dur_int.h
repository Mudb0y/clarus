/*
 * model/dur_int.h -- internal timing arithmetic and nucleus helpers shared between model/dur.c
 * and unit tests.
 *
 * Private to src/model/dur*; included from outside only by tests/unit/t_dur_*.
 * Layer 4.
 */
#ifndef CLARUS_DUR_INT_H
#define CLARUS_DUR_INT_H

#include "model/dur.h"

/* floor(d * P / 100) for non-negative d and P. */
int32_t clarus_dur_scale(int32_t d, int32_t pct);

/*
 * Crowded-nucleus squeeze: fixed pieces p[0..n) sum to more than the scaled total np; they are
 * scaled proportionally to np as an integer percentage of their sum, then scaled again down to
 * leave floor m for the vowel interior. Each shrink scales each piece p by (p * f + 500) / 1000
 * with f = (1000 * t) / sum. Rewrites p in place. Requires sum(p) > np > 0 and sum(p) > 0.
 */
void clarus_dur_squeeze(int32_t *p, int n, int32_t np, int32_t m);

/* What a piece of a nucleus is: a segment's whole lead, the first or the second of a lead's two
   pieces, or a segment's own span (a glide or liquid after the vowel). */
enum { CLARUS_DUR_PC_LEAD = 0, CLARUS_DUR_PC_FOLD, CLARUS_DUR_PC_SECOND, CLARUS_DUR_PC_SPAN };

typedef struct clarus_dur_piece {
    uint32_t seg;
    int      kind;          /* CLARUS_DUR_PC_* */
} clarus_dur_piece;

enum { CLARUS_DUR_PIECES_MAX = 16 };

/* Segment heading the nucleus of syllable segments a..b-1: the first vowel segment, or -1 if none
   (a syllabic nasal is timed as a consonant). */
int32_t clarus_dur_head(const clarus_langdata *L, const clarus_stretch *s, uint32_t a, uint32_t b);

/* Fixed pieces of the nucleus headed by segment h in syllable a..b-1, in time order: the head's
   lead unless outside the nucleus (folded /h/, aspirated voiceless stop onset, or post-pause
   1 ms), taking only its second piece if split; lead and span of each following glide, liquid, or
   same-phoneme vowel within the syllable; and the transition into the next same-phrase sound
   (whole into a consonant, first fold piece if split into a vowel, else none). Requires leads to
   be laid down first. Returns piece count (at most CLARUS_DUR_PIECES_MAX). */
int clarus_dur_nucleus(const clarus_langdata *L, const clarus_stretch *s, uint32_t a, uint32_t b,
                    uint32_t h, clarus_dur_piece *out);

/* Whether segment i is an `l` whose interior is not scaled for speed: follows the vowel of an
   unstressed syllable inside that vowel's nucleus, directly followed by a pause. */
bool clarus_dur_l_unscaled(const clarus_langdata *L, const clarus_stretch *s, uint32_t i);

/* A piece's present length in the stretch. */
int32_t clarus_dur_piece_len(const clarus_stretch *s, const clarus_dur_piece *p);

#endif /* CLARUS_DUR_INT_H */
