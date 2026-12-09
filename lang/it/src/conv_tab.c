/*
 * lang/it/src/conv_tab.c -- orthographic suffix tables for Italian stress position (it_tab_stress)
 * and intervocalic/initial z voicing (it_tab_z), ordered most-specific first (see it.h).
 */
#include "it.h"

/* the stressed syllable counted from the end, by the end of the word */
const it_rule it_tab_stress[] = {
    { "ermi", 3 },    /* support 40, gain 12, held 6: 5 of 6, default 1 */
    { "ersi", 3 },    /* support 36, gain 12, held 5: 5 of 5, default 0 */
    { "iano", 2 },    /* support 65, gain 25, held 8: 4 of 8, default 4 */
    { "iere", 2 },    /* support 29, gain 36, held 2: 2 of 2, default 2 */
    { "tevi", 3 },    /* support 30, gain 30, held 3: 2 of 3, default 1 */
    { "ano", 3 },    /* support 395, gain 214, held 61: 47 of 61, default 11 */
    { "ela", 3 },    /* support 35, gain 7, held 10: 5 of 10, default 2 */
    { "elo", 3 },    /* support 49, gain 27, held 10: 8 of 10, default 1 */
    { "emi", 3 },    /* support 41, gain 27, held 4: 1 of 4, default 3 */
    { "ere", 3 },    /* support 229, gain 251, held 20: 15 of 20, default 5 */
    { "ero", 3 },    /* support 125, gain 113, held 12: 11 of 12, default 1 */
    { "ici", 3 },    /* support 83, gain 43, held 13: 13 of 13, default 0 */
    { "ico", 3 },    /* support 140, gain 181, held 22: 21 of 22, default 1 */
    { "ida", 3 },    /* support 25, gain 12, held 5: 4 of 5, default 1 */
    { "ido", 3 },    /* support 30, gain 17, held 5: 2 of 5, default 3 */
    { "ile", 3 },    /* support 115, gain 137, held 14: 12 of 14, default 2 */
    { "ili", 3 },    /* support 58, gain 46, held 8: 7 of 8, default 1 */
    { "ima", 3 },    /* support 36, gain 30, held 1: 0 of 1, default 1 */
    { "imi", 3 },    /* support 25, gain 29, held 2: 2 of 2, default 0 */
    { "imo", 3 },    /* support 53, gain 79, held 10: 10 of 10, default 0 */
    { "ola", 3 },    /* support 63, gain 33, held 7: 4 of 7, default 3 */
    { "ole", 3 },    /* support 47, gain 39, held 9: 7 of 9, default 2 */
    { "oli", 3 },    /* support 47, gain 54, held 6: 6 of 6, default 0 */
    { "olo", 3 },    /* support 70, gain 72, held 8: 4 of 8, default 4 */
    { "ono", 3 },    /* support 206, gain 258, held 43: 35 of 43, default 8 */
    { "ca", 3 },    /* support 255, gain 59, held 32: 24 of 32, default 8 */
    { "eo", 3 },    /* support 26, gain 13, held 4: 1 of 4, default 3 */
    { "d", 1 },    /* support 27, gain 28, held 3: 3 of 3, default 0 */
    { "l", 1 },    /* support 42, gain 29, held 1: 1 of 1, default 0 */
    { "n", 1 },    /* support 87, gain 90, held 13: 12 of 13, default 0 */
    { "", 2 },    /* support 16865, gain 0, held 2004: 1848 of 2004, default 1848 */
    { NULL, 0 }
};

/* 'T' or 'D' for a z or zz, by the letters from it to the end (the prefix of the key) */
const it_rule it_tab_z[] = {
    { "zzar", 'D' },    /* support 40, gain 13, held 9: 6 of 9, default 6 */
    { "zzat", 'D' },    /* support 63, gain 13, held 15: 11 of 15, default 11 */
    { "", 'T' },    /* support 1281, gain 0, held 203: 175 of 203, default 28 */
    { NULL, 0 }
};
