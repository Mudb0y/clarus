/*
 * seam/frame.h -- the frame, the set-up, and the 28 driven tracks: the vocabulary of the seam.
 *
 * A frame is 62 whole numbers: the frame period and 61 synthesiser parameters. 28 of them are
 * driven by tracks; the other 33 and the period are supplied per request. The parameter names
 * follow standard Klatt cascade/parallel formant synthesis terminology (Klatt 1980; Klatt and
 * Klatt 1990).
 *
 * The frame layout, by position. The range given is the domain inside which the synthesiser is
 * specified; synth/synth.h says what it does with a value outside it.
 *
 *   0       UI               frame period, ms, >= 0: the frame yields
 *                            floor(UI * time_scale * SR / 100000) samples
 *   1       F0               pitch, tenths of a hertz; 0 = no pitch, else 20..10000
 *   2       AV               amplitude of voicing, dB; 0 = off
 *   3       OQ               open quotient, per cent of the period, 0..100
 *   4       TL               spectral tilt, dB down at 3 kHz, >= 0; 0 = off; above 35 acts as 35
 *   5       FL               flutter, a factor in units of 2^-15, 0..32767; 0 = off
 *   6       DI               diplophonia, per cent, 0..100
 *   7       AH               amplitude of aspiration, dB; 0 = off
 *   8       AF               amplitude of frication, dB; 0 = off
 *   9..26   F1 B1 DF1 DB1    cascade formant k: frequency Fk, Hz (used as 10..5000) and bandwidth
 *           F2 B2 .. F8 B8   Bk, Hz (used as 10..4000). Any 32-bit value is accepted and clamped.
 *                            DF1 and DB1 are ignored. Formants above NF are ignored.
 *   27..34  FNP BNP FNZ BNZ  nasal and tracheal pole and zero: frequency and bandwidth, Hz, clamped
 *           FTP BTP FTZ BTZ  as above; a pair is off while pole and zero are equal in both
 *   35..42  A1F .. A8F       frication amplitude of parallel formant k, dB; 0 = off
 *   43      AB               amplitude of the frication bypass, dB; 0 = off
 *   44..51  B1F .. B8F       bandwidth of parallel formant k, Hz, clamped 10..4000
 *   52..61  ANV A1V..A8V ATV the voiced parallel branch: ignored by the synthesiser
 *
 * Twelve positions are ignored whatever they hold (11, 12 and 52..61), and with NF below 8 so are
 * the frequencies, bandwidths and amplitudes of the formants above NF. They are still part of a
 * frame and of a frame file, and a comparison of frames compares them like any other column.
 *
 * Nothing in this header or below it knows about phonemes, words or languages.
 *
 * Layer 1.
 */
#ifndef CLARUS_FRAME_H
#define CLARUS_FRAME_H

#include "base/base.h"

enum { CLARUS_FRAME_N = 62 };      /* numbers in a frame                 */
enum { CLARUS_TRACK_N = 28 };      /* parameters driven by tracks        */

/* Positions in a frame, 0 to 61, in frame-file column order. */
typedef enum clarus_frame_pos {
    CLARUS_P_UI = 0,                                       /* frame period, ms                    */
    CLARUS_P_F0, CLARUS_P_AV, CLARUS_P_OQ, CLARUS_P_TL, CLARUS_P_FL, CLARUS_P_DI, CLARUS_P_AH, CLARUS_P_AF,   /* source */
    CLARUS_P_F1, CLARUS_P_B1, CLARUS_P_DF1, CLARUS_P_DB1,
    CLARUS_P_F2, CLARUS_P_B2, CLARUS_P_F3, CLARUS_P_B3, CLARUS_P_F4, CLARUS_P_B4, CLARUS_P_F5, CLARUS_P_B5,
    CLARUS_P_F6, CLARUS_P_B6, CLARUS_P_F7, CLARUS_P_B7, CLARUS_P_F8, CLARUS_P_B8,
    CLARUS_P_FNP, CLARUS_P_BNP, CLARUS_P_FNZ, CLARUS_P_BNZ, CLARUS_P_FTP, CLARUS_P_BTP, CLARUS_P_FTZ, CLARUS_P_BTZ,
    CLARUS_P_A1F, CLARUS_P_A2F, CLARUS_P_A3F, CLARUS_P_A4F, CLARUS_P_A5F, CLARUS_P_A6F, CLARUS_P_A7F, CLARUS_P_A8F,
    CLARUS_P_AB,
    CLARUS_P_B1F, CLARUS_P_B2F, CLARUS_P_B3F, CLARUS_P_B4F, CLARUS_P_B5F, CLARUS_P_B6F, CLARUS_P_B7F, CLARUS_P_B8F,
    CLARUS_P_ANV, CLARUS_P_A1V, CLARUS_P_A2V, CLARUS_P_A3V, CLARUS_P_A4V, CLARUS_P_A5V, CLARUS_P_A6V, CLARUS_P_A7V, CLARUS_P_A8V,
    CLARUS_P_ATV
} clarus_frame_pos;

_Static_assert(CLARUS_P_ATV == CLARUS_FRAME_N - 1, "the frame has 62 positions");

/* The driven tracks, 0 to 27, in stream column order. */
typedef enum clarus_track_id {
    CLARUS_T_F0 = 0, CLARUS_T_AV, CLARUS_T_OQ, CLARUS_T_TL, CLARUS_T_FL, CLARUS_T_DI, CLARUS_T_AH, CLARUS_T_AF,
    CLARUS_T_F1, CLARUS_T_F2, CLARUS_T_F3, CLARUS_T_F4, CLARUS_T_F5,
    CLARUS_T_B1, CLARUS_T_B2, CLARUS_T_B3, CLARUS_T_B4, CLARUS_T_B5,
    CLARUS_T_FNP, CLARUS_T_FNZ, CLARUS_T_FTP, CLARUS_T_FTZ,
    CLARUS_T_A1F, CLARUS_T_A2F, CLARUS_T_A3F, CLARUS_T_A4F, CLARUS_T_A5F,
    CLARUS_T_AB
} clarus_track_id;

_Static_assert(CLARUS_T_AB == CLARUS_TRACK_N - 1, "28 tracks are driven");

/* clarus_frame_name[pos]: "UI", "F0", ... "ATV". */
extern const char *const clarus_frame_name[CLARUS_FRAME_N];

/* clarus_track_pos[track]: the frame position a track drives. */
extern const uint8_t clarus_track_pos[CLARUS_TRACK_N];

/* The track that drives a frame position, or -1 if the position is not driven. */
int clarus_frame_track(int pos);

/* The frame position with this name, or -1. Case-sensitive. */
int clarus_frame_find(const char *name);

/*
 * Per-request synthesiser setup: configuration, volume, and base frame constants. A change in any
 * member between two requests of one stretch triggers a synthesiser flush.
 */
typedef struct clarus_setup {
    /* Nine configure settings, in frame-file header order (domains in synth/synth.h). */
    int32_t SR;                     /* synthesiser sample rate, Hz: 11025 or 8000                  */
    int32_t NF;                     /* number of cascade formants, 1..8                            */
    int32_t RS;                     /* noise seed, a signed 16-bit number                          */
    int32_t GV, GH, GF;             /* gains of voicing, aspiration and frication, dB              */
    int32_t G0;                     /* overall gain, dB                                            */
    int32_t OS;                     /* output selector: 0 normal, else the voicing source alone    */
    int32_t time_scale;             /* frame length multiplier, per cent                           */
    /* What set_volume takes. */
    int32_t volume;                 /* volume multiplier, per cent                                 */
    int32_t konst[CLARUS_FRAME_N];     /* per-request base values; the 33 un-driven slots populate
                                       each frame, while all 62 slots participate in setup
                                       equality checks                                             */
} clarus_setup;

/* True if every member is equal. This is the comparison that decides a flush. */
bool clarus_setup_equal(const clarus_setup *a, const clarus_setup *b);

#endif /* CLARUS_FRAME_H */
