/*
 * resample/resample.h -- output rates above the synthesiser's own.
 *
 * At output rates above 11,025 Hz the synthesiser still runs at 11,025 Hz and its output is
 * resampled afterwards. At 8,000 and 11,025 Hz this module is not used at all: the wave is
 * clarus_wrap16 of the synthesiser's samples.
 *
 * Contract:
 *
 *  1. Input. The converter takes the synthesiser's 32-bit values (after the volume, before any
 *     reduction to sixteen bits), so an overflow that wraps at the native rates clips here.
 *  2. Output. Rounded to nearest and clipped to -32768..32767.
 *  3. Kernel. A band-limited interpolator: a Kaiser-windowed sinc (beta = 8), CLARUS_RESAMPLE_TAPS
 *     input samples long, with its cut-off at 98 per cent of the input's Nyquist frequency,
 *     evaluated in fixed point, the weights of each output position normalised to sum to exactly
 *     one: a constant input comes out at the same level. Whole and fractional ratios alike.
 *  4. Delay. It looks only backwards, so consecutive pushes join without a seam, the output does
 *     not depend on how the input is cut into pushes, and the signal is delayed by
 *     CLARUS_RESAMPLE_DELAY input samples (8.7 ms).
 *  5. Counts, and where a mark falls. After n input samples have been pushed since create, reset
 *     or flush, exactly ceil(n * out_rate / 11025) output samples have been written. A mark that
 *     stands before sample n of the 11,025 Hz stream is therefore reported before sample
 *     ceil(n * out_rate / 11025) of the caller's stream (clarus_resample_map). The signal is delayed
 *     (item 4) and the marks are not, so marks precede their audio by 8.7 ms at converted rates.
 *  6. Flush. At the end of an utterance (never between consecutive stretches within one
 *     utterance) the converter is fed CLARUS_RESAMPLE_TAPS input samples of silence and its history
 *     and phase are then cleared. An utterance of M synthesiser samples therefore yields
 *     ceil((M + 192) * out_rate / 11025) samples, with trailing marks placed before the flush
 *     tail. When further text is already queued (engine/engine.h CLARUS_CM_MORE), omit calling
 *     clarus_resample_flush to continue without inserting a tail.
 *  7. Determinism, at a bounded cost. The weights are the same integers in every build on every
 *     platform (so output hashes remain reproducible), and are made when the converter is: at most
 *     CLARUS_RESAMPLE_PHASES rows of CLARUS_RESAMPLE_TAPS weights (1.5 MB), so that setting a rate
 *     costs a fraction of a second at worst and no utterance pays for the rows it reaches, since
 *     every phase is reached within a second of output. An output sample's weights depend on its phase,
 *     the fraction of an input sample at which it falls. A rate whose ratio to 11,025 in lowest
 *     terms has a numerator of at most CLARUS_RESAMPLE_PHASES has that many exact phases: 2 at
 *     22,050, 4 at 44,100, 160 at 12,000, 640 at 16,000, 1,280 at 32,000, 640 at 48,000. Any
 *     other rate (e.g. 11,026 or 47,999 Hz) quantises its phase down to one of CLARUS_RESAMPLE_PHASES
 *     equal steps; the counts in item 5 are unaffected. Each phase's weight row is computed
 *     once, as a pure function of rate and phase. No libm function is called: sine and modified
 *     Bessel series are summed in double precision with fixed operation ordering and fixed term
 *     counts under IEEE 754 rounding (`-ffp-contract=off`, SSE2 on 32-bit x86 Windows via
 *     build.zig). Unit tests verify exact weight hashes across native and arbitrary
 *     rates.
 *
 * Wideband mode (ECI parameter 32):
 * When wideband is enabled, a companion synthesiser (resample/wide.h) runs at 22,050 Hz on the
 * same frames, and the 22,050 Hz mixer output is
 *     raised(first) + top * (delayed(companion) - lowpass(companion)),   top = 14 dB,
 * using the converter kernel as both low-pass filter and matching delay. Other rates are derived
 * from that 22,050 Hz stream by a second converter pass: at 22,050 Hz the count follows item 6;
 * above it the second pass adds a 192-sample tail at 22,050 Hz; below it (e.g. 16,000 or 12,000)
 * the second pass adds a tail of 2 * ceil(96 * 22050 / out_rate) samples at 22,050 Hz. Thus the
 * wideband join holds 384 samples at 22,050 Hz plus any second-pass tail, giving
 * ceil((T2 + 384 + tail) * out_rate / 22050) output samples (or T2 + 384 at 22,050 Hz).
 * Wideband mark positions follow the 22,050 Hz stream: each frame yields twice as many samples as
 * at 11,025 Hz (seam/marks.h at rate 22050), and a mark at sample n2 maps to sample
 * ceil(n2 * out_rate / 22050) (n2 itself at 22,050 Hz). clarus_resample_map accepts positions in
 * that 22,050 Hz stream when the converter was created with wideband enabled.
 *
 * Layer 1.
 */
#ifndef CLARUS_RESAMPLE_H
#define CLARUS_RESAMPLE_H

#include "base/base.h"

enum {
    CLARUS_RESAMPLE_IN_RATE = 11025,   /* the only input rate: the synthesiser's                     */
    CLARUS_RESAMPLE_TAPS    = 192,     /* kernel length, input samples; also the flush's silence     */
    CLARUS_RESAMPLE_DELAY   = 96,      /* delay of the signal, input samples                         */
    CLARUS_RESAMPLE_WIDE_RATE = 22050, /* the stream marks are counted in with wideband in effect    */
    CLARUS_RESAMPLE_PHASES  = 2048     /* the most exact phases a rate may have (item 7)             */
};

typedef struct clarus_resample clarus_resample;

/* A converter from 11,025 Hz to out_rate, 11026..48000. With `wideband` it also takes the
   companion's stream. Allocates everything it will need. 0, CLARUS_E_ARG (a rate outside that
   range), or CLARUS_E_NOMEM. */
int  clarus_resample_create(clarus_resample **out, int32_t out_rate, bool wideband);
void clarus_resample_destroy(clarus_resample *r);     /* NULL allowed */

/* Forgets history and phase without writing anything: what a stop, a reset or a new instance
   does. (The end of an utterance is clarus_resample_flush.) */
void clarus_resample_reset(clarus_resample *r);

/* The most output samples one push of n input samples can write: what `cap` must be at least. */
size_t clarus_resample_bound(const clarus_resample *r, size_t n);

/* The most output samples a flush can write. */
size_t clarus_resample_flush_bound(const clarus_resample *r);

/*
 * Pushes n input samples, in[0..n), and writes the output samples they determine. `wide` is NULL
 * for a converter created without wideband; with it, wide[0..2n) is what the companion delivered
 * for the same frames (resample/wide.h). Returns the number written, or CLARUS_E_ARG (wide given or
 * missing against the way the converter was created), or CLARUS_E_LIMIT if cap is below
 * clarus_resample_bound(r, n) (nothing is consumed).
 */
int  clarus_resample_push(clarus_resample *r, const int32_t *in, size_t n, const int32_t *wide,
                       int16_t *out, size_t cap);

/* The end of an utterance: writes the tail (item 6) and clears history and phase. Returns the
   count, or CLARUS_E_LIMIT if cap is below clarus_resample_flush_bound(r) (nothing changes). */
int  clarus_resample_flush(clarus_resample *r, int16_t *out, size_t cap);

/* Where a mark falls: the number of output samples that stand before position pos of the stream
   marks are counted in, since create, reset or flush. Without wideband that stream is the
   11,025 Hz one and the answer is ceil(pos * out_rate / 11025) (item 5), which is also the
   number of samples written once pos input samples have been pushed. For a converter created
   with wideband it is the 22,050 Hz stream, two positions for each input sample, and the answer
   is ceil(pos * out_rate / 22050). Monotonic. */
int64_t clarus_resample_map(const clarus_resample *r, int64_t pos);

/* A hash (FNV-1a over the bytes, little-endian) of every row of weights of a rate, in phase order:
   what the unit test holds to a recorded value on every host (item 7). 0 if the scratch stack
   (base/scratch.h) had no room for a row. */
uint32_t clarus_resample_weights_hash(int32_t out_rate);

/* The same two rules as pure functions, for callers that hold no converter (tools, tests). */
static inline int64_t clarus_resample_count(int64_t in_pos, int32_t out_rate)
{
    return clarus_sdiv64(in_pos * (int64_t)out_rate + CLARUS_RESAMPLE_IN_RATE - 1, CLARUS_RESAMPLE_IN_RATE);
}

static inline int64_t clarus_resample_count_wide(int64_t wide_pos, int32_t out_rate)
{
    return clarus_sdiv64(wide_pos * (int64_t)out_rate + CLARUS_RESAMPLE_WIDE_RATE - 1, CLARUS_RESAMPLE_WIDE_RATE);
}

#endif /* CLARUS_RESAMPLE_H */
