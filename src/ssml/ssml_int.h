/*
 * ssml/ssml_int.h -- internal declarations shared by src/ssml sources and unit tests
 * (tests/unit/t_ssml_*).
 *
 *   ssml_scan.c    lexical scanner: character data, tags, entities, and CDATA
 *   ssml_value.c   attribute parsers: numbers, pauses, prosody tables, WPM, Roman numerals,
 *                  xml:lang tags, and voice selection
 *   ssml.c         element stack and annotation emitter
 *
 * Layer 4.
 */
#ifndef CLARUS_SSML_INT_H
#define CLARUS_SSML_INT_H

#include "ssml/ssml.h"

/* ---- a growable run of bytes ------------------------------------------------------------------ */

/* Growable output scratch buffer (supports rewind/clear for unmatched/empty tags).
   Tracks `oom` once so allocation checks can run once at completion. */
typedef struct ssml_text {
    uint8_t *p;
    size_t   len, cap;
    bool     oom;
} ssml_text;

void ssml_text_put(ssml_text *t, const void *bytes, size_t n);
void ssml_text_putc(ssml_text *t, int byte);
void ssml_text_free(ssml_text *t);

/* ---- the scanner (ssml_scan.c) ----------------------------------------------------------------- */

typedef enum ssml_tok_kind {
    SSML_TOK_EOF,       /* the document is at its end                                             */
    SSML_TOK_TEXT,      /* character data, raw: doc[a..b), references not yet replaced            */
    SSML_TOK_CDATA,     /* the inside of a CDATA section: doc[a..b), to be taken literally        */
    SSML_TOK_START,     /* a start tag or an empty-element tag; its name is doc[a..b)             */
    SSML_TOK_END,       /* an end tag; its name is doc[a..b)                                      */
    SSML_TOK_NOTHING,   /* a comment, a processing instruction or a declaration                   */
    SSML_TOK_BAD        /* malformed markup encountered: stop reading here                        */
} ssml_tok_kind;

typedef struct ssml_tok {
    ssml_tok_kind kind;
    size_t a, b;
    size_t attrs, attrs_end;    /* START: the attributes, already checked, are doc[attrs..attrs_end) */
    bool   empty;               /* START: the tag ended in "/>"                                       */
} ssml_tok;

typedef struct ssml_scan {
    const uint8_t *doc;
    size_t n, pos;
} ssml_scan;

/* The next piece of the document. A piece of character data runs from one piece of markup to the
   next and is never empty. Never fails and always advances, except at the end and after
   SSML_TOK_BAD, which both repeat. */
void ssml_scan_next(ssml_scan *s, ssml_tok *t);

/* The first attribute of a start tag whose name is `name` (ASCII, compared without regard to
   case): true, and its raw value in doc[*va..*vb). False if the tag has none. */
bool ssml_attr_find(const ssml_scan *s, const ssml_tok *t, const char *name, size_t *va, size_t *vb);

/* Appends raw[0..n) to *out replacing predefined XML entities and numeric character references
   (invalid Unicode scalar values are dropped; standalone "&" passes through literally). */
void ssml_decode(const uint8_t *raw, size_t n, ssml_text *out);

/* The length in bytes of the UTF-8 character at s[0..n), n > 0: 1 to 4 for a well-formed one, and
   1 for a byte that begins none, so that text which is not UTF-8 is walked a byte at a time. */
size_t ssml_char_len(const uint8_t *s, size_t n);

/* ASCII only, as everything here: the core calls no locale-dependent function. */
bool ssml_is_space(int c);                      /* space, tab, line feed, VT, form feed, CR        */
bool ssml_ieq(const uint8_t *s, size_t n, const char *word);    /* equal without regard to case  */

/* ---- values (ssml_value.c) -------------------------------------------------------------------- */

/* The longest annotation a prosody attribute becomes, without the spaces round it: "`vbhz+" and
   ten digits, with room to spare. */
enum { SSML_ANN_MAX = 24 };

/*
 * Parses an optional signed decimal number at s[0..n): integer part rounds up if first fractional
 * digit is 5..9 and saturates at INT32_MAX; *used records bytes consumed ahead of any unit suffix.
 * Returns false if s does not start with a number.
 */
bool ssml_number(const uint8_t *s, size_t n, int *sign, int32_t *value, size_t *used);

/* Parse a `break` duration attribute into milliseconds (0..300000), or -1 if invalid. */
int32_t ssml_break_ms(const uint8_t *s, size_t n);

/* Format a prosody `pitch` ('b'), `range` ('f'), or `rate` ('s') attribute into ann[SSML_ANN_MAX].
   Returns formatted length, or 0 if invalid. */
size_t ssml_prosody_ann(int which, const uint8_t *s, size_t n, char *ann);

/* Resolve a `volume` attribute relative to `in_force`: returns 0..100, or -1 if invalid. */
int ssml_volume(const uint8_t *s, size_t n, int in_force);

/* Convert words-per-minute to engine speed parameter (0..250). */
int ssml_wpm_to_speed(int32_t wpm);

/* Parse s[0..n) as a case-insensitive Roman numeral (empty -> 0, saturates at INT32_MAX). */
bool ssml_roman(const uint8_t *s, size_t n, int32_t *value);

/* Resolve an xml:lang tag to an ECI language word, or 0 if unrecognised. */
uint32_t ssml_lang_of(const uint8_t *s, size_t n);

/* Attributes from a `voice` element (NULL when omitted). */
typedef struct ssml_voice_req {
    const uint8_t *name, *gender, *age, *variant;
    size_t name_len, gender_len, age_len, variant_len;
} ssml_voice_req;

/* Select the preset matching `q` given current voice `c` (returns `c` if no match). */
int ssml_voice_select(int c, const ssml_voice_req *q);

/* ---- the reader (ssml.c) ---------------------------------------------------------------------- */

/* Maximum element nesting depth; deeper documents are rejected cleanly. */
enum { CLARUS_SSML_MAX_DEPTH = 128 };

/*
 * The reader itself: doc[0..n) into *text, which the caller frees with ssml_text_free. The text is
 * empty for a document the reader cannot honour. 0, CLARUS_E_ARG, or CLARUS_E_NOMEM. clarus_ssml_convert is
 * this and one clarus_buf_append.
 */
int ssml_read(const clarus_ssml_env *env, const uint8_t *doc, size_t n, ssml_text *text);

#endif /* CLARUS_SSML_INT_H */
