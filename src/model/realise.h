/*
 * model/realise.h -- stage C: from phonemes to segments.
 *
 * Text analysis leaves each word as phonemes in syllables. A segment is what one frame-generator
 * request covers, and segments are not 1:1 with phonemes: a sound may be folded into the lead of
 * the next (/h/), a phoneme may become two segments (an affricate or diphthong), a positional
 * variant has its own sound symbol (such as a flap), an epenthetic sound may be inserted, and a
 * pause is a segment. Which transformation applies is a deterministic function of local context per
 * language, stored in the pack's "realise" model.
 *
 * One implementation serves all languages. Its input is level L2 (phones, syllables, stress, word
 * and phrase structure, and breaks), so it can also run directly on traced L2 inputs via
 * levels/unit.h and engine/trace.h (`clarus_force.unit`).
 *
 * The language's model, "model/realise" of its pack, has two outputs: `seg`, a tree over the
 * realise features whose leaves are records (n, then a sound, an `of` and an `onset` for each of
 * the phone's n segments; the onset value also carries `link` in its third bit), and optionally
 * `flap`, a tree of integers that gives the `of` a record leaves to it (-3). realise.c documents
 * the record encoding.
 *
 * Layer 4.
 */
#ifndef CLARUS_REALISE_H
#define CLARUS_REALISE_H

#include "base/base.h"
#include "lang/langdata.h"
#include "model/feat.h"
#include "utt/utt.h"

#ifdef CLARUS_TRACE_SEGMENTS
/* Stage drivers only. Before appending this phone, s->nseg is its first
   output index, even when the answer is empty. */
void clarus_trace_phone(const clarus_stretch *s, uint32_t phone, bool scoped, unsigned clause,
                        const int16_t *record, const int32_t *vec);
#endif

/* Can this stage run for the language? 0; CLARUS_E_NOSYS while the module is a stub; CLARUS_E_DATA if
   the language's pack has no inventory or no realise model. Asked once, when an engine is made. */
int clarus_realise_ready(const clarus_langdata *L);

/*
 * Realises word `word` of the stretch, which must be the next one (word == s->words_realised):
 * appends, in order, a pause segment for each of the pauses due before it (brk_before,
 * nbrk_before: each a segment of its own, never added up) that is not voided (utt.h
 * clarus_break.voided: the driver has settled that before any word is realised), then the segments
 * of its phones, filling sound, of, onset, kind, stress, syl, word, phrase, the three positions,
 * brk, voice and link, and each syllable's seg0 and nseg. Advances s->words_realised.
 *
 * It may read the phones of the words on either side (they are final: text analysis hands over a
 * whole stretch) but writes only this word's segments. Time fields are left zero, and so is
 * setup, which is the driver's (utt.h clarus_seg.setup).
 * watch may be NULL (model/feat.h): it is handed the feature vector of each phone.
 *
 * 0, CLARUS_E_STATE (not the next word), CLARUS_E_DATA (no realise model, or a phoneme the model has no
 * answer for), CLARUS_E_NOMEM or CLARUS_E_LIMIT.
 */
int clarus_realise_word(const clarus_langdata *L, clarus_stretch *s, uint32_t word, const clarus_feat_watch *watch);

/* A forced run with somebody watching: hands the watch the feature vector of each phone of word
   `word`, as clarus_realise_word would have computed it, and realises nothing; the driver then
   takes the word's segments from a forced trace (engine/trace.h, clarus_force.realise). The
   stretch must have its phones (a stretch built by levels/unit.h has; one read from a segment
   file alone has not, and then there is nothing to hand over: 0). 0 or CLARUS_E_STATE. */
int clarus_realise_features(const clarus_langdata *L, const clarus_stretch *s, uint32_t word,
                         const clarus_feat_watch *watch);

/*
 * Appends what follows the last word: each pause that follows it inside the stretch, then the
 * closing pause segment (brk_final), which it marks final (clarus_seg.final is written here and
 * nowhere else; the driver reads it).
 *
 * The engine driver calls this in the same look-ahead step that realises the last word, not when
 * the last word has been spoken: the closing pause has to exist, and its closing piece has to be
 * settled, before the last speech segment is written, because that segment anchors points at the
 * end of the pause's closing piece (model/dur.h, pack/clm.h; measured: the last sound of
 * `Hello there.` writes an aspiration point at the end of the closing pause's lead). A stretch
 * with no word is realised by this call alone.
 * 0 or an error as above; CLARUS_E_STATE if a word is still unrealised or it was called before.
 */
int clarus_realise_close(const clarus_langdata *L, clarus_stretch *s);

#endif /* CLARUS_REALISE_H */
