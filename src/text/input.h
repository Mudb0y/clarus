/*
 * text/input.h -- stage A: input filtering, from the caller's bytes to items; and the two
 * directions of recoding between a caller's encoding and a language's own alphabet.
 *
 * Input filtering stage for languages without a script converter. What comes in is what the ECI
 * layer hands over: a piece of text (one eciAddText, already through the SSML reader if one is
 * active) or a control item (a setting the caller changed, a mark). What goes out is the stream of
 * clarus_item that a language's text analysis reads.
 *
 * For a piece of text, in order:
 *  1. recoding: the bytes become the language's own 8-bit alphabet by the language's encoding
 *     (pack/schema.h clarus_encoding), as clarus_recode_in does it. Well-formedness of UTF-8 is checked
 *     across the whole buffer passed to one eciAddText call; under CLARUS_TX_UTF8 (when an SSML
 *     reader is active), it is checked per run of text between annotations instead;
 *  2. tidying: each byte is replaced by its `tidy` value (space classes and the two curly single
 *     quotes). Runs of spaces are kept, not collapsed: the forced close counts every space and the
 *     reader treats a run as one separator. The bytes handed to clarus_input_text are in the
 *     language's alphabet already: the engine recodes at entry (step 1 is clarus_recode_in, called
 *     by the engine, and is not repeated here);
 *  3. annotations: when CLARUS_TX_ANNOT is given, each backquote is offered to clarus_annot_lex; a
 *     well-formed annotation becomes a control item at that place, with its length in src_len,
 *     and its bytes leave the text; anything else stays a character. Without CLARUS_TX_ANNOT every
 *     backquote stays a character;
 *  4. brackets: outside annotations and in text mode 0, a pair of square, curly or angle brackets
 *     that encloses an aside is rewritten as round brackets, byte for byte (not applied to
 *     converter languages);
 *  5. hand-over: an CLARUS_C_CHUNK_END item follows the piece, so that two pieces never join into
 *     one word. Its value says whether the piece's last byte, as the caller gave it, was white
 *     space (utt/ctl.h: one language ends the stretch at a piece that did not end in a space).
 * Closing-pause insertion (parameter 33) is not performed by inserting synthetic items here: the
 * pause mode travels as a reading setting and the language records the pause it makes (CLARUS_BK_MODE),
 * while the unit reader accounts for equivalent character counts (text/front.h).
 *
 * The text mode. Step 4 depends on it, and it can change inside the piece: an CLARUS_C_TEXT_MODE
 * item lexed in step 3 governs the bytes after it, so the filter follows the items it makes.
 * What it starts from is `text_mode`, and that has to be the mode in force at the END of the
 * stream as it stands: after every item already appended and not yet consumed, not the mode of
 * the last unit taken up. clarus_input_text_mode answers that, and the engine passes it.
 *
 * A change of language in the middle of a piece. Everything above depends on the language: the
 * encoding, the alphabet a pronunciation is checked against, the tidy table. So when step 3 lexes
 * an CLARUS_C_LANGUAGE item, filtering stops there: the item is appended, the bytes after it are not
 * looked at, and the caller is told how many bytes were taken. The engine applies the change and
 * calls again with the rest under the new language; if the language named is not ready
 * (engine/engine.h, clarus_core_put_ctl) it drops the item and calls again under the old one.
 * Only the call that takes the last byte appends the chunk end.
 *
 * Layer 4. No threads, no globals.
 */
#ifndef CLARUS_INPUT_H
#define CLARUS_INPUT_H

#include "base/arena.h"
#include "base/base.h"
#include "lang/langdata.h"
#include "utt/ctl.h"

typedef struct clarus_input clarus_input;     /* per engine: the item list and its text buffer */

/* 0 once the module is written, CLARUS_E_NOSYS while it is a stub (engine/engine.h, readiness). */
int  clarus_input_ready(void);

int  clarus_input_create(clarus_input **out);     /* 0 or CLARUS_E_NOMEM */
void clarus_input_destroy(clarus_input *in);      /* NULL allowed */

/*
 * Appends bytes[0..n) as items, by the five steps above, under language L (its code set in
 * `code_set` for a converter language, else 0), in text mode `text_mode`. flags are CLARUS_TX_*
 * (utt/ctl.h): annotations obeyed, the SSML reader's UTF-8 rule, real-world units in voice
 * annotations.
 *
 * *consumed receives how many of the n bytes were taken: n, unless the text changed the language
 * (see above), in which case it is the count up to and including that annotation, the
 * CLARUS_C_LANGUAGE item is the last item appended, and the caller calls again with
 * bytes + *consumed under the new language. An empty piece appends nothing, not even a chunk end.
 * 0, CLARUS_E_NOMEM, or CLARUS_E_LIMIT.
 */
int  clarus_input_text(clarus_input *in, const clarus_langdata *L, unsigned code_set,
                    const uint8_t *bytes, size_t n, unsigned flags, int text_mode, size_t *consumed);

/* Appends one control item (its payload is copied: len plain bytes, utt/ctl.h). 0 or CLARUS_E_NOMEM. */
int  clarus_input_ctl(clarus_input *in, const clarus_ctl *c);

/* The text mode in force after every item of the stream as it stands: `consumed_mode`, the mode
   after the last unit taken up, changed by each CLARUS_C_TEXT_MODE item still waiting, in order. It
   is what the next clarus_input_text is to be given. */
int  clarus_input_text_mode(const clarus_input *in, int consumed_mode);

/* Removes the last item appended if it is an CLARUS_C_LANGUAGE item: for a change of language the
   engine does not make (see above). */
void clarus_input_drop_language(clarus_input *in);

/* The items not yet consumed, the buffer their text lies in, and how many bytes of the first item
   have been consumed already. Pointers are valid until the next call that changes the stream. */
const clarus_item *clarus_input_items(const clarus_input *in, size_t *nitem, const uint8_t **text,
                                size_t *first_byte);

/* A unit consumed `items` whole items and then `bytes` bytes of the next one. */
void clarus_input_consume(clarus_input *in, size_t items, size_t bytes);

/* Drops everything (a cancel, a reset). Items hold bytes and nothing else, so nothing has to be
   released. */
void clarus_input_clear(clarus_input *in);

/* True if nothing is waiting. */
bool clarus_input_empty(const clarus_input *in);

/*
 * Recoding, in both directions. Inside the engine text is bytes of the language's own 8-bit
 * alphabet; outside it text is in the public encoding assigned to the language: the same bytes
 * for a Windows-1252 language, UTF-8 for a language whose encoding is CLARUS_ENC_UTF8_MAPPED (Polish),
 * or the caller's bytes untouched for a converter language. Every boundary crossing uses these two
 * functions and nothing else performs the conversion:
 *
 *   in    the text of eciAddText (step 1 above); a dictionary key or translation when a word of
 *         text is looked up or a translation is read (the engine's side of clarus_lang_env.dict);
 *   out   the phoneme report, the name of a string or audio mark, the name in a phoneme record,
 *         and a word of text turned into a dictionary key (the same place).
 *
 * clarus_recode_in appends to *out the language's bytes for s[0..n): for CLARUS_ENC_UTF8_MAPPED, and
 * for any language when `utf8` is set, well-formed UTF-8 is decoded and each character mapped by
 * the "charset" table (a character the alphabet lacks becomes what the table's fallback says),
 * and text that is not well-formed UTF-8 is taken as bytes; otherwise the bytes are copied.
 * clarus_recode_out appends the caller's encoding of the language's bytes s[0..n): for
 * CLARUS_ENC_UTF8_MAPPED each byte's Unicode scalar as UTF-8 (a byte with no scalar as itself);
 * otherwise the bytes are copied. For a language with no "charset" both copy.
 * 0 or CLARUS_E_NOMEM.
 */
int clarus_recode_in(const clarus_langdata *L, const uint8_t *s, size_t n, bool utf8, clarus_buf *out);
int clarus_recode_out(const clarus_langdata *L, const uint8_t *s, size_t n, clarus_buf *out);

/*
 * The language's own bytes s[0..n) as UTF-8, whatever the language's public encoding: each byte
 * becomes its "charset" scalar (a byte of 0x80 or above with no scalar becomes U+FFFD, a byte
 * below 0x80 itself). For a converter language, or one with no "charset", the bytes are copied.
 * This is the direction of clarus_recode_in with `utf8` set, for the library API (include/clarus.h)
 * and for dictionary sets that hold UTF-8 (text/dict.h). 0 or CLARUS_E_NOMEM.
 */
int clarus_recode_out_utf8(const clarus_langdata *L, const uint8_t *s, size_t n, clarus_buf *out);

#endif /* CLARUS_INPUT_H */
