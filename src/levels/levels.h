/*
 * levels/levels.h -- text serialisation and parsing for Clarus pipeline level formats.
 *
 * Every pipeline boundary (L2 phoneme report, L3/L4 plan and segment timings, L5 breakpoint
 * tracks, L6 synthesiser frames, L7 samples, LE event logs) has a deterministic text format
 * defined in docs/LEVELS.md, used by developer tools (tools/dev) and regression tests.
 *
 * Frame files include a `# clarus=1` header comment line, segment files append `clarus_carry`, and
 * stream files append `clarus_rule` so files emitted by this library are self-describing.
 *
 * Linked into tools and tests (the level library `clarusdev` of build.zig), never into `libeci`.
 *
 * Layer 7 (tools).
 */
#ifndef CLARUS_LEVELS_H
#define CLARUS_LEVELS_H

#include <stdio.h>

#include "base/arena.h"
#include "base/base.h"
#include "engine/engine.h"
#include "lang/langdata.h"
#include "seam/frame.h"
#include "utt/utt.h"

/* A number of a segment over the run that the file gives as a hyphen. */
#define CLARUS_LV_NONE 0xFFFFFFFFu

/* ---- L3 + L4: the segment file --------------------------------------------------------------- */

/* Segment files carry 31 base columns plus 16 detail columns (pieces, pause, pause_ms,
   pause_text, chars, chars_src, the 9 voice columns, w_accent2 = 47 total), followed by the
   48th column `clarus_carry`. (Files carrying a trailing `w_work` column are rejected: the working
   carry level is derived from `clarus_word.carry` rather than stored.) The reader accepts 31, 47,
   or 48 columns.

   `pieces` serialises the 4 lengths of `clarus_seg` separated by `+` (without `^`); pitch target
   split markers (`^`) on L5 are summed together when read back so round-tripping preserves the
   piece totals. docs/LEVELS.md specifies every column and validation rule. */

/* Writes the 48-column header row (47 standard columns + `clarus_carry`). */
int clarus_lv_segments_header(FILE *f);

/* Writes one row for segment `seg` of the stretch, numbered `s->first_seg + seg` (`seg`,
   `frame`, and `point` indices are 0-based across the run; the stretch carries `first_seg` so
   the writer stays stateless). Sound and phoneme names come from the language inventory, pauses
   as "_", and absent fields as "-". Without an inventory (L NULL, or missing section), IDs format
   as `#<num>` for round-tripping via `clarus_lv_segments_lang`. Later-lineage voice pitch and
   volume format as decimals when `CLARUS_LF_LATER_LINEAGE` or `clarus_voice_state.frac` is set.
   Returns 0, CLARUS_E_ARG, or CLARUS_E_IO. */
int clarus_lv_segments_row(FILE *f, const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                        uint32_t first_frame, uint32_t nframes);

/* A segment file being read. */
typedef struct clarus_lv_segfile clarus_lv_segfile;
int  clarus_lv_segments_open(FILE *f, clarus_lv_segfile **out);       /* reads and checks the header row */
void clarus_lv_segments_close(clarus_lv_segfile *sf);

/*
 * Reads the rows of the next stretch and builds an clarus_stretch in `a` with everything the file
 * shows: segments (sound, of, onset, stress, positions, start, dur, lead, fold, tail, flush,
 * final), the syllables, words and phrases they name with their [o] fields, a break for every
 * pause row (`pause`, `ms`, `text`, `chars`, `chars_src`; the [p] kind is left 0), and one voice
 * state for every run of rows with the same voice columns (working numbers only; the eight
 * published numbers are not in the file). utt, index and first_seg are the file's numbers.
 * Pauses that stand together are separate breaks of the word after them (utt.h
 * clarus_word.nbrk_before). A lead of two pieces is read as it stands, whatever the row's onset: the
 * reference has such leads with no onset noted. Phones are not in a segment file and are left
 * empty. A file without the --detail columns gives tail and fold as 0, breaks with no kind, and
 * no voice: such a file can be compared but not forced. A file of ours gives every word its carry
 * as well. The result passes clarus_stretch_check at CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE (utt/utt.h),
 * which leaves out what the file cannot show.
 *
 * What the stretch cannot hold stops the reader, with CLARUS_E_DATA, instead of being rounded off:
 * a sound name the language's inventory lacks; an `onset`, a position or a pause kind
 * that is none of those the tool description lists; a syllable, word or phrase whose rows do not
 * agree about it or do not stand together; a pause with a syllable, a word or voice numbers;
 * pieces that do not add up, or one of no length where the stretch would have to remember that
 * it was there; a voice number with more than four decimal places. clarus_lv_segments_where says
 * which line and why. A value never seen before stops the tools rather than being guessed at.
 * Two things are taken that look like faults and are not: a segment spent wholly in its lead
 * (`pieces` is the lead alone, dur_ms equal to lead_ms: French `R` and `?`, Castilian `J`), whose
 * own span is 0; and an `of` name the inventory does not list (Canadian French writes `0` and `h`
 * there, neither a phoneme of its alphabet), which is read as no note, as a hyphen is.
 *
 * With L == NULL, or a language whose pack has no inventory yet, names are not looked up: each new
 * sound or phoneme name is given the next free id in order of first appearance (the pause "_" is
 * always sound 0), and clarus_lv_segments_name returns the name of an id so given. This is for the
 * tools and tests that replay reference files before a language's inventory exists (the engine's
 * forced runs); ids so given mean nothing outside the file they came from. Whether the two
 * fractional voice numbers are fractions is then taken from L's facts where it has them and from
 * the rows themselves where it has not.
 * Returns 1 and *out, 0 at the end of the file, or a negative error.
 */
int clarus_lv_segments_next(clarus_lv_segfile *sf, const clarus_langdata *L, clarus_arena *a, clarus_stretch **out);

/* The name the file gave to a sound id (`sound` true) or a phoneme id that clarus_lv_segments_next
   handed out for want of an inventory; NULL if it gave none. Valid until the file is closed. */
const char *clarus_lv_segments_name(const clarus_lv_segfile *sf, bool sound, uint32_t id);

/* The ids clarus_lv_segments_next has handed out so far, as a language's data would hold them: an
   clarus_langdata whose inventory is those names in the order of their ids (and whose facts say
   later lineage if the rows did), with every other member empty. It is what clarus_lv_segments_row
   is given to write such a stretch back. Valid until the next clarus_lv_segments_next on the file
   or its close; never NULL. */
const clarus_langdata *clarus_lv_segments_lang(clarus_lv_segfile *sf);

/* The three columns of a row that are not in the stretch: for segment `seg` of the stretch
   clarus_lv_segments_next read last, its number over the run and its `frame` and `frames`. Any
   pointer may be NULL. 0, or CLARUS_E_ARG if that stretch has no such segment. */
int clarus_lv_segments_cols(const clarus_lv_segfile *sf, uint32_t seg, uint32_t *seg_no,
                         uint32_t *first_frame, uint32_t *nframes);

/* After an error from clarus_lv_segments_open or _next: the line and the reason, as text for a
   person ("line 12: unknown sound `xq`"). Empty when there was none. Never NULL. */
const char *clarus_lv_segments_where(const clarus_lv_segfile *sf);

/* (The stretch before realisation -- level L2 with the symbolic columns of L3, built from the
   reference's report and its segment file -- is levels/unit.h, which needs the notation's parser
   and so belongs to that parser's package.) */


/* ---- L5: the stream file --------------------------------------------------------------------- */

int clarus_lv_streams_header(FILE *f);     /* nine standard columns, plus clarus_rule (versioned stamp) */

/* Writes one row. point_no is the row's number over the run; seg_at is the segment in whose span
   the point's time lies (a time exactly on a boundary counts to the segment that ends there), or
   CLARUS_NONE. Because seg_at needs segments that are timed later, the caller writes a stretch's rows
   when the stretch has closed. p->seg and seg_at are given as segments of the stretch and are
   printed over the run, as s->first_seg and the index. 0, CLARUS_E_ARG (a track or a kind that is
   none), CLARUS_E_IO. */
int clarus_lv_streams_row(FILE *f, const clarus_stretch *s, uint32_t point_no, const clarus_point *p,
                       uint32_t seg_at);

/* The segment that holds time t by the rule above, or CLARUS_NONE: the segment i with
   start < t <= start + dur, and the first segment for t == 0. */
uint32_t clarus_lv_seg_at(const clarus_stretch *s, clarus_ms t);

/* One row of a stream file as read. */
typedef struct clarus_lv_streamrow {
    uint32_t  utt, stretch, point;
    clarus_point p;                    /* p.seg is the `seg` column, numbered over the run, as far as
                                       sixteen bits hold it: CLARUS_NONE for a hyphen and for a
                                       number they do not hold, so read `seg` below instead      */
    uint32_t  seg_at;               /* over the run; CLARUS_LV_NONE for a hyphen                    */
    uint32_t  seg;                  /* the `seg` column over the run; CLARUS_LV_NONE for a hyphen   */
} clarus_lv_streamrow;

/* Reads a whole stream file, either nine-column or ten-column (with clarus_rule). *rows is allocated
   with malloc and freed by the caller. 0, CLARUS_E_DATA (and, if bad_line is not NULL, the number
   of the line that could not be read), CLARUS_E_NOMEM, CLARUS_E_IO. */
int clarus_lv_streams_read(FILE *f, clarus_lv_streamrow **rows, size_t *n);
int clarus_lv_streams_read_at(FILE *f, clarus_lv_streamrow **rows, size_t *n, uint64_t *bad_line);

/* ---- L6: the frame file ---------------------------------------------------------------------- */

/* The name of the format, as its first head line gives it after "# format=". */
#define CLARUS_LV_FRAMES_FORMAT "clarus-frames/1"

/* Writing: header (`# format=...`, `# clarus=1`, ten settings, column names) followed by calls.
   `first` may be NULL to write an empty-run header without initial settings. */
int clarus_lv_frames_head(FILE *f, const clarus_setup *first);
int clarus_lv_frames_utterance(FILE *f, uint32_t utt, int32_t wave_rate, int64_t wave_samples, bool direct);
int clarus_lv_frames_call(FILE *f, int op, const clarus_setup *setup);        /* op: clarus_synth_op but FRAME */
int clarus_lv_frames_row(FILE *f, uint32_t frame_no, int64_t offset, int32_t length,
                      const int32_t frame[CLARUS_FRAME_N]);

/* Reading: one line of a frame file's body at a time. */
typedef enum clarus_lv_frame_line {
    CLARUS_FL_EOF = 0, CLARUS_FL_ROW, CLARUS_FL_CONFIGURE, CLARUS_FL_OPEN, CLARUS_FL_CLOSE, CLARUS_FL_VOLUME,
    CLARUS_FL_CREATE, CLARUS_FL_UTTERANCE
} clarus_lv_frame_line;

/* What the line clarus_lv_frames_next returned last says besides its kind. */
typedef struct clarus_lv_frameinfo {
    uint32_t frame_no;      /* CLARUS_FL_ROW: its number among the rows, from 0                     */
    int64_t  offset;        /* CLARUS_FL_ROW: the three leading columns; offset and length are -1  */
    int32_t  length;        /*   in a file whose rows have 62 values                             */
    uint32_t named;         /* CLARUS_FL_CONFIGURE: bit k set if the line named setting k, in the
                               head's order (SR is bit 0, time_scale bit 8)                      */
    uint32_t utt;           /* CLARUS_FL_UTTERANCE: the line's four values; what a hand-written     */
    int32_t  wave_rate;     /*   line leaves out is 0                                            */
    int64_t  wave_samples;
    bool     direct;
} clarus_lv_frameinfo;

typedef struct clarus_lv_framefile clarus_lv_framefile;
/* Reads the header; *head receives its ten settings (konst[] zeroed). Returns CLARUS_E_DATA on
   partial/duplicate settings, mismatched header columns, or wrong format. A header with zero
   settings (empty run) zeroes *head and makes clarus_lv_frames_has_settings return false. */
int  clarus_lv_frames_open(FILE *f, clarus_lv_framefile **out, clarus_setup *head);
void clarus_lv_frames_close(clarus_lv_framefile *ff);
bool clarus_lv_frames_has_settings(const clarus_lv_framefile *ff);
/* The next body line. For a row, frame[] receives the 62 numbers; for CONFIGURE and VOLUME, *setup
   is updated with the settings named. Blank lines and "##" comments are passed over. A body line
   that is none of the format's is CLARUS_E_DATA. */
int  clarus_lv_frames_next(clarus_lv_framefile *ff, int32_t frame[CLARUS_FRAME_N], clarus_setup *setup);
void clarus_lv_frames_info(const clarus_lv_framefile *ff, clarus_lv_frameinfo *out);
const char *clarus_lv_frames_where(const clarus_lv_framefile *ff);    /* as clarus_lv_segments_where */

/* ---- LE: the event lines --------------------------------------------------------------------- */

/* The ten event record kinds, keyed by their second column. */
typedef enum clarus_lv_ev_kind {
    CLARUS_LE_PHONEME = 1,     /* phoneme: text is the name; language; mouth                          */
    CLARUS_LE_INDEX,           /* index: value is the caller's number                                */
    CLARUS_LE_STRING,          /* string: text is the name                                           */
    CLARUS_LE_AUDIO,           /* audio: text is the name                                            */
    CLARUS_LE_WORD,            /* word: value is the message's param                                 */
    CLARUS_LE_PHONEMES,        /* phonemes: text is a piece of the report                            */
    CLARUS_LE_WAVEFORM,        /* waveform: value is the number of samples in the buffer             */
    CLARUS_LE_MESSAGE,         /* message: value is the message number, value2 its param             */
    CLARUS_LE_FILTERED,        /* filtered: text is what the SSML reader answered                    */
    CLARUS_LE_END              /* end: value is the utterance's number, value2 the rate in hertz     */
} clarus_lv_ev_kind;

typedef struct clarus_lv_evline {
    int64_t        samples;     /* the first field: samples delivered before the line             */
    int            kind;        /* clarus_lv_ev_kind                                                  */
    int64_t        value, value2;
    uint32_t       language;    /* phoneme: the language word                                      */
    uint8_t        mouth[8];    /* phoneme: the eight mouth bytes                                  */
    const uint8_t *text;        /* the name or the text, as bytes: the tool's escapes undone       */
    size_t         ntext;
} clarus_lv_evline;

/* Writes one event line in standard LE text format with escaping. */
int clarus_lv_event_line(FILE *f, const clarus_lv_evline *ln);

/* Writes one event in standard LE text format: the count of samples delivered before it,
   what it is, and its fields, with standard escaping. Sample events are written only when
   `waveform` is set; a cut and the end of the utterance write nothing (the end is
   clarus_lv_event_end's line). A phoneme line prints the name, the language word and the mouth bytes
   of the record itself; `language` is printed in the record's place only where the record's own
   language word is nought. */
int clarus_lv_event(FILE *f, int64_t samples_before, const clarus_core_event *ev, uint32_t language, bool waveform);
int clarus_lv_event_end(FILE *f, int64_t total_samples, uint32_t utt, int32_t rate_hz);

/* Reading: a line at a time. clarus_lv_events_next returns 1 and fills *out (its text is valid until
   the next call on the file), 0 at the end of the file, CLARUS_E_DATA for a line that is none of the
   ten. An event file has no header row. */
typedef struct clarus_lv_evfile clarus_lv_evfile;
int  clarus_lv_events_open(FILE *f, clarus_lv_evfile **out);
void clarus_lv_events_close(clarus_lv_evfile *ef);
int  clarus_lv_events_next(clarus_lv_evfile *ef, clarus_lv_evline *out);

/* ---- L7: samples ------------------------------------------------------------------------------ */

/* A canonical 44-byte wave header for n 16-bit mono samples at rate_hz. CLARUS_E_ARG if the count
   does not fit the header's 32 bits. */
int clarus_lv_wav_header(FILE *f, int32_t rate_hz, int64_t nsamples);

#endif /* CLARUS_LEVELS_H */
