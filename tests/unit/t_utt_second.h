/*
 * tests/unit/t_utt_second.h -- the toy inventory of t_utt_fixture.h with one more vowel, `x`, which
 * a two-vowel nucleus may end in (for centring diphthongs). `sx_inventory(true)` flags it
 * CLARUS_PHF_SECOND; `sx_inventory(false)` leaves it as a regular single vowel. Values are
 * synthetic.
 */
#ifndef CLARUS_T_UTT_SECOND_H
#define CLARUS_T_UTT_SECOND_H

#include "t_utt_fixture.h"

enum { SX_PH_X = FX_NPH, SX_NPH };

static inline clarus_inventory sx_inventory(bool second)
{
    static clarus_pk_phoneme with[SX_NPH], without[SX_NPH];
    clarus_pk_phoneme *ph = second ? with : without;
    clarus_inventory inv = fx_inventory();

    memcpy(ph, fx_phonemes, sizeof fx_phonemes);
    memset(&ph[SX_PH_X], 0, sizeof ph[SX_PH_X]);
    memcpy(ph[SX_PH_X].sym, "x", 2);
    ph[SX_PH_X].klass = CLARUS_CL_VOWEL;
    ph[SX_PH_X].flags = CLARUS_PHF_NUCLEUS | CLARUS_PHF_TYPABLE | (second ? CLARUS_PHF_SECOND : 0u);
    ph[SX_PH_X].feat = CLARUS_FT_VOICED;
    inv.phoneme = ph;
    inv.nphoneme = SX_NPH;
    return inv;
}

/* The fixture's first two syllables, `ba.ka`, made into `first.rest`: the first `n` of the four
   phones are the first syllable's, which are given by `ph` (n of them); the fourth phone is left
   as the second syllable's. n is 2 or 3. */
static inline void sx_regroup(clarus_stretch *s, int n, const uint16_t *ph)
{
    for (int k = 0; k < n; k++) {
        s->phone[k].ph = ph[k];
        s->phone[k].syl = 0;
    }
    s->syl[0].nphone = (uint16_t)n;
    s->syl[1].phone0 = (uint16_t)n;
    s->syl[1].nphone = (uint16_t)(4 - n);
    for (int k = n; k < 4; k++)
        s->phone[k].syl = 1;
}

#endif
