/*
 * utt/ctl.h -- control items: settings and marks as typed items standing at a place in the input.
 *
 * Control items represent settings and marks at their exact positions in the input stream,
 * unencoded as structured clarus_ctl records emitted both by the ECI layer (parameter/voice/mark
 * API calls) and by the annotation lexer (text/annot.h). Unified representation avoids command
 * escaping or protected characters and shares stretch-closing and in-stream ramp semantics across
 * both input paths.
 *
 * clarus_ctl.route records which path produced an item (CLARUS_RT_INTERFACE vs CLARUS_RT_TEXT), since a
 * few behaviours depend on origin:
 *   - closing annotations embedded in text count twice toward the unit character count (once as
 *     a closing boundary / header item and once in text), whereas API calls count once;
 *   - in Japanese, any inline voice annotation closes the stretch (even the four in-stream
 *     kinds), whereas API voice changes on those four do not;
 *   - the ECI layer deduplicates redundant API settings before emitting clarus_ctl, whereas inline
 *     text annotations always emit clarus_ctl (closing the stretch even when repeating the current
 *     value).
 *
 * Layer 2. Read by src/eci, src/text, src/engine and every language.
 */
#ifndef CLARUS_CTL_H
#define CLARUS_CTL_H

#include "base/base.h"

typedef enum clarus_ctl_kind {
    CLARUS_C_NOP = 0,          /* recognised and consumed silently (e.g. legacy no-op escapes,
                               emphasis digits 5..9, `v9)                                    */

    /* --- voice settings that cannot change inside a stretch: each closes the stretch where it
           stands, even when it repeats the value in force --- */
    CLARUS_C_VOICE_PRESET,     /* value 1..8: the language's in-text preset. Replaces
                               all eight numbers and becomes the base the named and relative forms
                               work from. The ECI layer sends it, followed by the eight numbers of
                               voice 0, whenever it sends every setting afresh; that whole
                               sequence is constructed in one place by clarus_annot_resend
                               (text/annot.h) for the ECI layer, drivers, and tools alike.         */
    CLARUS_C_SPEED,
    CLARUS_C_PITCH,            /* pitch baseline    */
    CLARUS_C_FLUCT,            /* pitch fluctuation */
    CLARUS_C_VOLUME,
    CLARUS_C_LANGUAGE,         /* value: a language word, code-set byte included. Everything after it
                               is in another alphabet, so input filtering stops at it and is
                               called again for the rest under the new language (text/input.h)    */
    CLARUS_C_RATE,             /* value: the output sample rate in hertz (sent only between utterances) */
    CLARUS_C_WIDEBAND,         /* value 0 or 1                                                         */

    /* --- voice settings that act in-stream: the new value is what the next word's segments are
           written with --- */
    CLARUS_C_GENDER,
    CLARUS_C_HEAD,             /* a value different from the one in force also inserts a short pause.
                               Text analysis cannot know the value in force (it is the engine's
                               voice state, which annotations of earlier stretches may have moved),
                               so it ALWAYS records the break (CLARUS_BK_HEAD_SIZE, clarus_break.ctl
                               naming this item) and the engine driver voids it when the item turns
                               out to repeat the value in force (utt.h, clarus_break.voided)          */
    CLARUS_C_ROUGH,
    CLARUS_C_BREATH,

    /* --- reading settings: take effect at the word after them --- */
    CLARUS_C_TEXT_MODE,        /* 0..3                                                                  */
    CLARUS_C_NUMBER_MODE,      /* 0, 1                                                                  */
    CLARUS_C_ABBREV,           /* 1 = abbreviation dictionary ON (the annotation's sense; the published
                               parameter 3 is the inverse, and the ECI layer inverts it)            */
    CLARUS_C_PHRASE_PRED,      /* 0, 1                                                                  */
    CLARUS_C_BUILTIN_DICT,     /* 0, 1 (parameter 34)                                                   */
    CLARUS_C_PAUSE_MODE,       /* 0, 1, 2 (parameter 33)                                                */
    CLARUS_C_WANT_PHONEMES,    /* 0, 1 (parameter 7)                                                    */
    CLARUS_C_ROMANISER,        /* 0, 1 (parameter 12)                                                   */
    CLARUS_C_CLARITY,          /* 0, 1, 2 (parameter 35)                                                */
    /* The dictionary set in force is not a control item: it has no place in the stream. The engine
       is told with clarus_core_set_dict and looks words up in whatever set is in force when the
       next unit is analysed. */

    /* --- things at a place --- */
    CLARUS_C_PAUSE,            /* value: milliseconds, > 0                                              */
    CLARUS_C_EMPHASIS,         /* value: -1 reduced (`00), 0, 1, 2, 3, 4; governs the next word        */
    CLARUS_C_ACCENT_SHAPE,     /* value: one of 'h' 'l' 's' 'r' 'f' 'd'; governs the next word          */
    CLARUS_C_PHRASE_TONE,      /* value: 1, 2, 3 for `% `%% `%%%; 4 for `/                              */
    CLARUS_C_PRON,             /* ptr,len: the inside of a pronunciation annotation as it was typed,
                               without the backquote-bracket and the closing bracket, in the
                               language's own alphabet; one word. The annotation lexer has checked
                               that clarus_pron_parse accepts it; whoever needs the phones parses it
                               again (it is short). A payload is bytes and holds no pointer.        */
    CLARUS_C_SAYAS,            /* value: clarus_sayas_kind; ptr,len: the bracketed text                    */
    CLARUS_C_MARK_INDEX,       /* value: the caller's number                                            */
    CLARUS_C_MARK_STRING,      /* ptr,len: the name                                                     */
    CLARUS_C_MARK_AUDIO,       /* ptr,len: the name                                                     */
    CLARUS_C_CHUNK_END,        /* the end of one piece of text (one eciAddText): always a word
                               boundary. value is 1 when the piece's last byte, as the caller gave
                               it, was white space, else 0. For the shared front end it is never a
                               sentence boundary. That is a default and not a law: a language's own
                               reader may end the stretch at it, and Japanese does when value is 0
                               (a piece not ending in space terminates the stretch).                */

    CLARUS_C_KIND_N
} clarus_ctl_kind;

/* How the value of a voice setting is written. The ECI layer sends CLARUS_F_ABS in engine units only:
   real-world units are converted on the caller's side of engine.h. */
typedef enum clarus_ctl_form {
    CLARUS_F_ABS = 0,          /* a number in engine units, already clamped to the parameter's range   */
    CLARUS_F_NAMED,            /* value: clarus_ctl_name                                                   */
    CLARUS_F_PERCENT,          /* `vs%+N and the like; value signed                                     */
    CLARUS_F_HERTZ,            /* `vbhzN, `vfhzN: absolute                                              */
    CLARUS_F_HERTZ_REL,        /* `vbhz+N: signed change                                                */
    CLARUS_F_SEMITONE,         /* `vbstN: absolute                                                      */
    CLARUS_F_SEMITONE_REL,     /* `vbst+N: signed change                                                */
    CLARUS_F_WPM,              /* `vswpmN                                                               */
    CLARUS_F_WPM_REL,          /* `vswpm+N                                                              */
    CLARUS_F_REAL              /* an absolute number in real-world units, when an annotation is read
                               with parameter 8 enabled                                              */
} clarus_ctl_form;

typedef enum clarus_ctl_name { CLARUS_NM_XLO, CLARUS_NM_LO, CLARUS_NM_MED, CLARUS_NM_HI, CLARUS_NM_XHI } clarus_ctl_name;

/* How an item reached the stream (see above). A zeroed item is
   an interface item, which is what the ECI layer and the tools send; the annotation lexer, and
   nothing else, writes CLARUS_RT_TEXT. */
typedef enum clarus_ctl_route {
    CLARUS_RT_INTERFACE = 0,   /* a call: a setting changed, a mark inserted, "send everything again" */
    CLARUS_RT_TEXT             /* an annotation written in the text                                   */
} clarus_ctl_route;

/* Default reading settings for a new engine (clarus_core_create, clarus_core_renew). For
   later-lineage languages settings reach the engine only when changed, so initial defaults must
   match initial ECI defaults; both layers share these constants. */
enum {
    CLARUS_DEF_TEXT_MODE     = 0,  /* parameter 2                                                     */
    CLARUS_DEF_ABBREVIATIONS = 0,  /* parameter 3 is 1 by default, and inverted: the dictionary is off */
    CLARUS_DEF_NUMBER_MODE   = 1,  /* parameter 10                                                    */
    CLARUS_DEF_PHRASE_PRED   = 0,  /* default 11                                                      */
    CLARUS_DEF_ROMANISER     = 0,  /* parameter 12                                                    */
    CLARUS_DEF_PAUSE_MODE    = 1,  /* parameter 33                                                    */
    CLARUS_DEF_BUILTIN_DICT  = 1,  /* parameter 34                                                    */
    CLARUS_DEF_CLARITY       = 0,  /* parameter 35                                                    */
    CLARUS_DEF_WANT_PHONEMES = 0,  /* parameter 7                                                     */
    CLARUS_DEF_RATE_HZ       = 11025   /* parameter 5 is 1                                            */
};

/* Bracketed say-as annotation kinds. */
typedef enum clarus_sayas_kind {
    CLARUS_SA_ORD, CLARUS_SA_CARD, CLARUS_SA_TEL, CLARUS_SA_TELPUNC, CLARUS_SA_CUR, CLARUS_SA_BOOL,
    CLARUS_SA_DATE_MDY, CLARUS_SA_DATE_DMY, CLARUS_SA_DATE_YMD, CLARUS_SA_DATE_YDM, CLARUS_SA_DATE_MY,
    CLARUS_SA_DATE_YM, CLARUS_SA_DATE_MD, CLARUS_SA_DATE_DM, CLARUS_SA_DATE_D, CLARUS_SA_DATE_M, CLARUS_SA_DATE_Y,
    CLARUS_SA_TIME
} clarus_sayas_kind;

/* The letters after "date" are the order of the fields in the input. Each language
   decides which values it accepts and how to speak them. Missing fields have index -1. */
extern const char clarus_sayas_name[CLARUS_SA_TIME + 1][8];
typedef struct clarus_date_fields {
    int day, month, year, count;
} clarus_date_fields;

clarus_date_fields clarus_date_order(int kind);    /* count is zero for a non-date reader */

typedef struct clarus_ctl {
    uint16_t    kind;       /* clarus_ctl_kind                                                          */
    uint16_t    form;       /* clarus_ctl_form; CLARUS_F_ABS for every kind that is not a voice setting    */
    int32_t     value;
    const void *ptr;        /* payload, or NULL: len plain bytes (a name, the inside of a
                               pronunciation, bracketed text) with no pointer among them, so that
                               copying the item is copying the struct and len bytes. Whoever
                               receives a control item copies the payload before returning; the
                               sender keeps ownership of its own bytes.                              */
    uint32_t    len;        /* payload bytes                                                         */
    uint32_t    src_len;    /* character length of the equivalent annotation WITHOUT its trailing
                               space: for lexed text annotations, the raw bytes; for ECI settings
                               or marks, the canonical annotation string length computed by
                               clarus_annot_resend / clarus_annot_setting_len (text/annot.h; e.g. volume
                               is 5 chars at two digits and 6 at three). Unit character counting adds
                               the trailing space (src_len + 1) when appropriate (text/front.h).     */
    uint8_t     route;      /* clarus_ctl_route: how the item reached the stream                      */
    uint8_t     space_taken;/* 1 when the annotation was lexed out of text and consumed an adjacent
                               trailing space (text/input.c); 0 otherwise. Character counting adds
                               the trailing space only in that case (interface items always count 1) */
    uint8_t     reserved[2];
} clarus_ctl;

/*
 * The input stream after input filtering (stage A): runs of text and control items, in order.
 * This is what a language's text analysis reads. A text run holds no live annotation: with
 * annotations on they have been lexed out into control items, and a backquote left in the text is
 * a character to be read aloud.
 *
 * A mark keeps its place in stream order: it falls before the next item whose input-character count
 * advances past it, i.e. the first segment of the next word or an intervening annotation/voice
 * pause (a mark before a pause annotation fires where that pause starts, whereas a punctuation
 * pause belongs to the preceding word's count so a mark after the word falls at the pause's end).
 * Text analysis preserves marks, pause-creating items, and words in stream order for the driver
 * (utt.h clarus_word.ctl0, clarus_break.ctl; engine/engine.h).
 */
enum {
    CLARUS_IT_RAW = 1u << 0    /* text of a converter language: the caller's bytes, not recoded */
};

/* Per-call text filtering flags for clarus_core_put_text and clarus_input_text, reflecting the ECI
   parameters active for the call (parameters 1 and 8 govern how the next input call is parsed). */
enum {
    CLARUS_TX_ANNOT = 1u << 0, /* annotations in the text are obeyed (published parameter 1 is 1)     */
    CLARUS_TX_UTF8  = 1u << 1, /* decode well-formed UTF-8 regardless of language encoding (SSML mode) */
    CLARUS_TX_REAL  = 1u << 2, /* parameter 8 = 1: plain numeric voice annotations use real units
                               (form CLARUS_F_REAL)                                                   */
    CLARUS_TX_UNICODE = 1u << 3 /* the text is UTF-8 in every language: a converter language reads
                               it under code set CLARUS_CS_UTF8 rather than its own code set (the
                               library API; the ECI layer never sets it)                             */
};

/* The code set of a converter language's text given as UTF-8 (CLARUS_TX_UNICODE). Above the
   eight bits of a language word's code-set byte, so that no code set a caller names can be it. */
enum { CLARUS_CS_UTF8 = 0x100 };

typedef struct clarus_item {
    uint8_t  is_ctl;        /* 0: a run of text; 1: a control item                                  */
    uint8_t  flags;         /* text: CLARUS_IT_*                                                       */
    uint16_t code_set;      /* text of a converter language: the code-set byte in force             */
    uint32_t off, len;      /* text: bytes in the stream's text buffer, in the language's own 8-bit
                               alphabet (pack "charset"), white space already tidied               */
    clarus_ctl  ctl;           /* when is_ctl                                                          */
} clarus_item;

/* True for the kinds that close the stretch where they stand (CLARUS_C_VOICE_PRESET .. CLARUS_C_WIDEBAND),
   by either route, in every language. Japanese additionally closes at any voice setting arriving
   via CLARUS_RT_TEXT. */
static inline bool clarus_ctl_closes(int kind)
{
    return kind >= CLARUS_C_VOICE_PRESET && kind <= CLARUS_C_WIDEBAND;
}

/* True for the three mark kinds. */
static inline bool clarus_ctl_is_mark(int kind)
{
    return kind == CLARUS_C_MARK_INDEX || kind == CLARUS_C_MARK_STRING || kind == CLARUS_C_MARK_AUDIO;
}

#endif /* CLARUS_CTL_H */
