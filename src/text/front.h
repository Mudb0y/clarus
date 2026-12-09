/*
 * text/front.h -- the shared front end for alphabetic languages.
 *
 * Most languages share a common text processing shape: the same pipeline order and the same
 * places where dictionaries, annotations and settings are consulted. This module implements
 * clarus_lang_ops (lang/lang.h) once for them and delegates language-specific parts via clarus_front_ops.
 * Languages that depart from this pipeline (such as Japanese with its script converter) supply
 * their own clarus_lang_ops and may still call helpers here.
 *
 * What the front end owns, once for all shared languages:
 *  - cutting the item stream into tokens at white space; setting trailing sentence punctuation
 *    aside; the unit reader with its two modes (complete units only, or everything on commit), its
 *    forced close and its two counts (below);
 *  - dictionary lookup order: caller's main volume, carried main volume (with secondary fallback
 *    forms), language fallback hook, abbreviation volumes while enabled, and at pronunciation the
 *    root volumes; "replacement text is not looked up in the same volume again"; annotations in a
 *    translation honoured whatever the input type; single-letter adjustment;
 *  - keeping control items in stream order between words (utt.h clarus_word.ctl0, clarus_break.ctl);
 *    turning closing settings into the end of the unit; applying pause mode to stretch boundaries;
 *    taking control items between a confirmed sentence end and the next text into the closing unit
 *    (tail_ctl), so a mark after a sentence is reported once that sentence finishes rather than
 *    waiting for the next one;
 *  - the spelling modes (text modes 1 to 3) through the language's character names;
 *  - building the clarus_stretch and checking it (clarus_stretch_check) before handing it over.
 *
 * THE UNIT READER'S TWO COUNTS. They are different quantities and neither is a count of raw caller
 * characters alone ("a design that counts input characters will cut text with numbers in it in
 * the wrong place").
 *
 * (1) The forced close of an over-long unit goes by N + U. A token is what stands between white
 *     space; a control item that is an annotation in the input stream is a token too.
 *       N  the tokens the reader has WORKED ON (expanded), each counted as it will be READ: one
 *          for every character of the words it became, one for the space after each of those
 *          words, one for each punctuation mark kept with it. In US English `7` counts 6, `100`
 *          12, `1999` 21, `3.5` 17, `@` 3, `&` 4, `Mr.` 8, `U.S.` 10; a letter said by its name
 *          counts CLARUS_FRONT_LETTER_LEN whatever its name is. An annotation counts as written plus
 *          one (src_len + 1).
 *       U  the tokens TAKEN IN and not yet worked on, each as written plus one for the space after.
 *     At the start of a unit the reader takes in whole tokens until N + U exceeds CLARUS_FRONT_INTAKE
 *     or the input runs out; after that one at a time, and only when fewer than CLARUS_FRONT_IN_HAND
 *     are waiting. Each time it has worked on a token and replenished the waiting buffer, it tests:
 *     if N + U exceeds CLARUS_FRONT_LIMIT the unit closes AFTER THE TOKEN JUST WORKED ON and the next
 *     unit begins with the tokens waiting. Once the reader hits the end of committed input, that
 *     end counts one. In pause modes 1 and 2 (after text ending without a mark; mode 2 also before
 *     punctuation marks), an implicit smallest pause annotation is counted as a token of four
 *     waiting at that position even though no annotation item exists in the engine's stream.
 *     Nothing else moves the cut: not a comma near the limit, not a full stop two words on, not
 *     how the text was divided among calls. Reading and expansion are interleaved token by token,
 *     since the cut depends on expanded lengths.
 *     The front end takes a token's read length from what `expand` emitted for it (each word's
 *     letters plus one; CLARUS_FRONT_LETTER_LEN for a word with CLARUS_EW_LETTER; one for each mark
 *     kept); languages whose emitted letters differ from standard read-length counting can override
 *     the length via clarus_front_read_len.
 *     Verified forced-close points (tests/vectors/front/forced-close.tsv): runs of one-, two-,
 *     four- and six-letter words close after 499, 332, 199 and 141 words, the first unit of an
 *     instance after 496, 330, 197 and 141, a run of the digit 7 after 125.
 *     By design, a unit is not forced closed on uncommitted text until the tokens the rule needs
 *     are in hand (next_unit answers 0), so the cut never depends on how the caller split calls;
 *     a single token longer than the limit is cut at the limit.
 *
 *     LOOK-AHEAD (clarus_front_peek, clarus_front_consume, below) preserves this: peeking reads a copy
 *     of the reader's state without consuming input, and consumed tokens move from U (as written)
 *     into N (as expanded), so a multi-token group counts identically to tokens read individually.
 *
 * (2) `chars`, the count each word carries (clarus_word.chars; the `chars` column), is the byte
 *     offset through the end of the source piece the word came from, from the start of the
 *     stretch: caller bytes handed over, including the implicit trailing space after each piece,
 *     and every control item as src_len + 1 (utt/ctl.h). It resets with each unit, and a unit
 *     begins with any setting that closed the previous unit, so the first word after initial
 *     volume settings stands 6 further on (the 5-byte volume annotation plus space). A closing
 *     setting whose route is CLARUS_RT_TEXT counts TWICE, once heading the unit and once as text (16
 *     vs. 10). A pause at a punctuation mark carries the count of the word before it; a pause an
 *     annotation makes carries the count at the end of the annotation. A piece read as several
 *     words places the count on the last of them. In pause mode 2, `chars` follows rewritten
 *     pause-mode boundaries, matching U.
 *
 * Order of work for one unit:
 *   take tokens in (count 1) -> for each token: sentence_end with lookahead token; dictionaries,
 *   then expand; forced-close check -> at unit end: phrase once -> for each word: pronounce (root
 *   dictionaries, lexicon, rules, syllables, stress) -> sandhi over the unit (reading at most two
 *   words ahead) -> levels and report marks.
 *
 * Missing or stubbed hooks: a hook that is NULL, or returns CLARUS_E_NOSYS, falls back to a neutral
 * default so partial language implementations can still build stretches: NULL sentence_end closes
 * at `.`, `?`, `!` followed by white space; NULL expand emits letters as one word; NULL
 * main_fallback passes; NULL phrase creates one unit phrase with code/level 0; NULL pronounce
 * leaves no phones; NULL sandhi is a no-op; NULL char_name emits nothing; NULL say_as reads text
 * ordinarily. Words with no phones pass clarus_stretch_check (empty syllable range), so unready
 * languages must still return CLARUS_E_NOSYS from `ready` rather than accepting speech.
 *
 * Layer 4.
 */
#ifndef CLARUS_FRONT_H
#define CLARUS_FRONT_H

#include "base/arena.h"
#include "base/base.h"
#include "lang/lang.h"
#include "text/pron.h"

typedef struct clarus_front clarus_front;     /* the front end's state for one engine and language */

/* Forced-close thresholds. */
enum {
    CLARUS_FRONT_LIMIT      = 1000,    /* N + U above this closes the unit after the token worked on */
    CLARUS_FRONT_INTAKE     = 500,     /* taken in at the start of a unit                            */
    CLARUS_FRONT_IN_HAND    = 2,       /* tokens kept waiting after that                             */
    CLARUS_FRONT_LETTER_LEN = 4,       /* what a letter said by its name counts in N                 */
    CLARUS_FRONT_MODE_TOKEN = 4        /* the pause mode's annotation and its space, in U and chars  */
};

enum {                                  /* clarus_tok.flags */
    CLARUS_TK_FIRST      = 1u << 0,        /* the first token of the unit                              */
    CLARUS_TK_CHUNK_LAST = 1u << 1,        /* a chunk end (the end of one eciAddText) follows it       */
    CLARUS_TK_REPLACED   = 1u << 2,        /* it came from a dictionary translation or an expansion,
                                           not from the caller's text                               */
    CLARUS_TK_TIGHT_PRON = 1u << 3,        /* a pronunciation annotation follows it with no white
                                           space between: `man.`[.1Der]` (separate word attached
                                           to the token)                                            */
    CLARUS_TK_BEFORE_PRON = 1u << 4        /* a pronunciation annotation follows it, tight or after
                                           white space: clarus_front_peek answers 0 for it (it is not a
                                           token of text) and the language needs to know that a
                                           word, which does not begin with a small letter, follows */
};

/* One white-space-delimited token, in the language's 8-bit alphabet. */
typedef struct clarus_tok {
    const uint8_t *s;
    uint32_t       len;         /* all of it, trailing punctuation included                         */
    uint32_t       body;        /* its length with trailing sentence punctuation set aside          */
    uint32_t       src_off;     /* where it stood in the unit's input                               */
    uint32_t       flags;       /* CLARUS_TK_*                                                         */
} clarus_tok;

enum { CLARUS_SE_NO = 0, CLARUS_SE_YES = 1, CLARUS_SE_WAIT = 2 };

typedef struct clarus_front_ops {
    /* S1. May a sentence end after tok? next is the token that follows, or NULL if none has
       arrived yet. CLARUS_SE_YES closes the unit after tok; CLARUS_SE_NO does not; CLARUS_SE_WAIT means
       "it would, but that depends on what follows and nothing has": the front end waits for more
       text or for the commit, at which the answer is taken as yes. */
    int (*sentence_end)(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);

    /* S2. Turn one token into words, breaks and phrase ends by calling the clarus_front_emit_*
       functions: numbers into number words, symbols into their names, abbreviations by the lists
       that are switched on, mixed tokens cut where the language cuts them. The front end has
       already tried the main dictionaries on the whole token; the language calls
       clarus_front_main() for each part it cuts a token into. It is called for one token at a time,
       in order, while the unit is still being read: what it emits is the token's read length,
       which the forced close goes by (the head of this file). */
    int (*expand)(clarus_front *fe, const clarus_tok *tok);

    /* The language's own fallbacks at the main lookup point, tried after the caller's and the
       carried main volumes and before the abbreviation volumes. Returns 1 after emitting
       replacement text with clarus_front_emit_text, 0 to pass. May be NULL. */
    int (*main_fallback)(clarus_front *fe, const clarus_tok *tok);

    /* S3. Once per unit, after every token has been expanded: give every word its category, its
       accent fields and report level, divide the unit into phrases and give each its type, tones
       and break. Fills the [o] and [r] fields of clarus_word and clarus_phrase. The numbers that go
       into the code and level fields are never written in the language's code: it names a
       category and takes the number from clarus_front_code. */
    int (*phrase)(clarus_front *fe, clarus_stretch *u);

    /* S4. Give word `word` its phones, syllables and stress from its letters[0..n) (normalised:
       the language's small letters), by calling clarus_front_set_pron. The language strips affixes,
       calls clarus_front_root() for stems, then its lexicon and letter-to-sound rules (text/lex.h),
       syllabifies and assigns stress. Not called for a word given by a pronunciation annotation
       unless the annotation left boundaries or stress unwritten, in which case `given` holds what
       was written and the language completes it. */
    int (*pronounce)(clarus_front *fe, clarus_stretch *u, uint32_t word,
                     const uint8_t *letters, size_t n, const clarus_pron *given);

    /* S5. Phrase-level phonology over the unit: sound changes across word boundaries, reduction of
       function words in their context. Rewrites phones and stress in place. May be NULL. */
    int (*sandhi)(clarus_front *fe, clarus_stretch *u);

    /* The spoken name of one character, as replacement text: for symbols, for text modes 1 to 3
       (`mode`), and for a refused annotation read aloud. Appends to *out; 0 or an error. */
    int (*char_name)(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out);

    /* Bracketed say-as readers (`ord[..], `date..[..] ...): read txt as `kind` (clarus_sayas_kind)
       by emitting words. NULL where the language defines none; the text is then read ordinarily. */
    int (*say_as)(clarus_front *fe, int kind, const uint8_t *txt, size_t n);

    /* Can the language's text analysis run from text to a checked stretch: 0, CLARUS_E_NOSYS while
       any part of it is still a stub, CLARUS_E_DATA if its pack lacks a table it reads. Asked by the
       front end's `open`, and so by the engine's readiness rule (engine/engine.h): a language
       whose hooks are passed over with neutral results (the head of this file) builds units, but
       not ones that can be spoken, and must say so here. NULL means ready. */
    int (*ready)(const clarus_langdata *data);
} clarus_front_ops;

/* A language built on the front end declares
       static const clarus_front_ops hooks = { ... };
       const clarus_lang clarus_lang_<tag> = { CLARUS_LANG_ABI, <word>, "<tag>", clarus_pack_<tag>,
                                         &clarus_pack_<tag>_size, &clarus_front_lang_ops, &hooks };
   and the front end finds its hooks in clarus_lang.hooks. */
extern const clarus_lang_ops clarus_front_lang_ops;

/* ---- what a language's hooks may call ----------------------------------------------------- */

const clarus_langdata   *clarus_front_data(const clarus_front *fe);
const clarus_text_state *clarus_front_state(const clarus_front *fe);    /* reading settings in force here  */
clarus_arena            *clarus_front_arena(clarus_front *fe);          /* the unit's arena                 */
void                 *clarus_front_user(clarus_front *fe);           /* the language's own state         */
void                  clarus_front_set_user(clarus_front *fe, void *user);
bool                  clarus_front_cancelled(clarus_front *fe);

enum {                                  /* flags of clarus_front_emit_word */
    CLARUS_EW_LETTER    = 1u << 0,         /* a letter or digit said by name                           */
    CLARUS_EW_NO_ROOT   = 1u << 1,         /* do not look its stem up in the root volumes              */
    CLARUS_EW_STRESS0   = 1u << 2          /* the token dictated: unstressed                           */
};

/* Appends a word with its normalised letters. Returns the word's index or a negative error. */
int clarus_front_emit_word(clarus_front *fe, const uint8_t *letters, size_t n, unsigned flags);

/* Appends a word whose phones are given (a pronunciation annotation, or a translation that is
   one). Returns the word's index or a negative error. */
int clarus_front_emit_pron(clarus_front *fe, const clarus_pron *p);

/* Records a break after the last word emitted: its kind (clarus_break_kind), its length and the
   punctuation the report prints (zero-terminated, at most 15 bytes matching clarus_word.after, or
   NULL). A break of a kind that ends a phrase ends the current phrase. Breaks that meet stay
   apart, each a pause of its own in the order emitted (utt.h clarus_word.nbrk_before).
   `ms` is the number of a pause annotation, for a predicted break (CLARUS_BK_PREDICTED) the nominal
   length the language specifies where the timing model has no context (e.g., 25 ms between groups
   of a telephone number), and for every other kind CLARUS_MS_MODEL (stage D sets it from the timing
   model, model/dur.h; boundary pause durations are context- and language-dependent).
   The front end fills the break's other observable fields (utt.h clarus_break: `pause` from the
   kind; `text` from the mark or the annotation; `chars` from its own count) and its control item
   where an annotation made it. */
int clarus_front_emit_break(clarus_front *fe, int kind, int32_t ms, const char *mark);

/* The same with the pause text (clarus_break.text, `pause_text`) given apart from the mark the
   report prints. Pause text holds the source characters responsible for the pause, which can
   differ from the report mark: a bracket makes a break whose report mark is empty (mark NULL) and
   whose pause text is the bracket; `no?!` has the mark `?!` and the text `!`; a quotation mark
   after a mark appears in pause text and not in the mark. At most 23 bytes, or NULL for none.
   For a pause annotation (CLARUS_BK_ANNOT) the text is the annotation and `text` is ignored.
   clarus_front_emit_break(fe, k, ms, mark) is this with text == mark. */
int clarus_front_emit_break_text(clarus_front *fe, int kind, int32_t ms, const char *mark, const char *text);

/* Overrides the read length of the token being expanded (count (1) at the head of this file) in
   place of the length inferred from emitted words. Used when a language's emitted spelling length
   differs from standard read-length accounting. Called from `expand`. */
void clarus_front_read_len(clarus_front *fe, uint32_t n);

/* Looks up the numeric category code in language L for `name` in table column `column` (for
   example, clarus_front_code(fe, "p_type", "yes-no"), clarus_front_code(fe, "w_accent", "nuclear")).
   The names are defined per language in its codes.tsv ("codes" section in the pack). Languages look
   up their codes once on open and cache the numbers. Returns 0 and *number, or CLARUS_E_DATA if the
   language data has no such row. */
int clarus_front_code(clarus_front *fe, const char *column, const char *name, int32_t *number);

/* ---- the words of the unit, and the tokens round the one being read ---------------------- */

/* The normalised small letters of word `word` of the unit being analysed (what `pronounce` is
   given for it), and whether its text began with a capital letter (*cap may be NULL). Valid during
   the `phrase`, `pronounce` and `sandhi` hooks, for the words of the unit's stretch (the same
   indices). A word given by a pronunciation annotation has no letters (*n == 0) and no capital.
   The capital is that of the word's own text where the language emitted it from the token as
   written ("McDonald" cut in two: each piece has its own first letter), and of the token's first
   letter where the word is not in the token's text (a number said in words, an abbreviation
   spelt out). CLARUS_E_ARG for a word out of range. */
int clarus_front_word_text(const clarus_front *fe, uint32_t word, const uint8_t **letters, size_t *n, bool *cap);

/* The i-th token after the one `expand` is working on (i >= 1), or the token before it (i == -1),
   as the reader has it, in *out (s and len as written, body, flags, src_off). 1, or 0 if there is
   no such token: before the first token of a unit there is none, nor after the last of the text
   (which, for input not yet committed, is the end of what has arrived: a reading that needs a
   token cannot be sure of it until the unit is complete, and the unit is not built before that,
   next_unit answering 0), and a control item (an annotation, a setting) is not a token of text:
   it ends the look-ahead, and a token before it is `none` for the one after it. Any i of 1 to 64
   works whether or not the reader has taken the token in: peeking never changes the reader, so
   that where a long unit is cut does not depend on it. Called from `expand` (and from
   `sentence_end`) for a token of the unit's text; for the pieces of replacement text a
   dictionary gave it always answers 0. CLARUS_E_ARG for i == 0 or out of range. */
int clarus_front_peek(const clarus_front *fe, int i, clarus_tok *out);

/* The next n tokens have been read as part of the one being worked on: they are not offered to
   `expand`. The front end still applies the sentence-end hook to each of them (the first that is
   not NO decides, the unit closing after the last of them), counts what they were read as in N
   (what `expand` emitted, marks included, and the spaces after them) and their written length no
   longer in U, and carries their `chars`: the words and marks the reading made stand at the end
   of the last of them. 0, or a negative error: CLARUS_E_ARG when fewer than n tokens of text
   follow (peek says so first), or outside `expand`. A reading of several tokens takes only a
   first token that has no trailing mark and writes the marks of the later ones itself. */
int clarus_front_consume(clarus_front *fe, unsigned n);

/* The word emitted just before the token being worked on (small letters), and the token that
   follows it as written (the text of clarus_front_peek(fe, 1)). Both answer 0 and set *letters /
   *text to NULL (and *n to 0) where there is none: no word before in the unit (or the one
   before is a pronunciation annotation's), no text token after. The word is the last one emitted
   whatever stands between it and the token, a comma included; a unit begins afresh. *n is the
   length. CLARUS_E_ARG for a NULL argument. */
int clarus_front_prev_word(clarus_front *fe, const uint8_t **letters, size_t *n);
int clarus_front_next_token(clarus_front *fe, const uint8_t **text, size_t *n);

/* Re-enters replacement text (an expansion, a dictionary translation): it is tokenised and
   expanded as text is, with annotations honoured, and `skip_volumes` (a bit mask of CLARUS_DICT_*)
   says which dictionary volumes it must not be looked up in again. */
int clarus_front_emit_text(clarus_front *fe, const uint8_t *text, size_t n, unsigned skip_volumes);

/* An emphasis the language puts before the next word it emits, as the annotation `0 would
   (`level` -1 for `00, 0 to 4): the accent the word gets is that level whatever the language's
   rules would have given it, and the stretch accent field records it. Used for tokens whose
   individual words follow custom accent rules (such as dots between host-name labels). It counts no
   characters of the text, as the annotation it stands for would not when emitted inline.
   CLARUS_E_ARG for a level out of range. */
int clarus_front_emit_emphasis(clarus_front *fe, int level);

/* The main lookup for one part of a token: caller's main, carried main, the fallback hook.
   Returns 1 if replacement text was emitted, 0 if the part has no entry. */
int clarus_front_main(clarus_front *fe, const uint8_t *part, size_t n);

/* Look up `key` in the caller's main volume and then the carried main volume (including secondary
   case/normalization tries) without emitting anything: returns 1 and appends the translation to
   *out, or 0. Useful when a language inspects an entry before deciding how to inflect it (e.g.
   the possessive of a word whose entry is a phoneme annotation). The language's fallback hook is
   not called. */
int clarus_front_lookup_main(clarus_front *fe, const uint8_t *key, size_t n, clarus_buf *out);

/* The root lookup for a stem (small letters): caller's root, then carried root. On a hit appends
   the translation to *out (one word in letters, or one pronunciation annotation) and returns 1;
   0 on a miss. */
int clarus_front_root(clarus_front *fe, const uint8_t *stem, size_t n, clarus_buf *out);

/* Sets the phones, syllables and stress of a word from a complete pronunciation (every syllable
   bounded and marked). 0 or an error. */
int clarus_front_set_pron(clarus_front *fe, clarus_stretch *u, uint32_t word, const clarus_pron *p);

/* ---- for tests and tools: a unit as far as its words -------------------------------------- */

/* One line for each thing the reader and `expand` made of the next unit of `in`, in order,
   appended to *out as text:
       word <TAB> letters <TAB> chars-or-hyphen
       break <TAB> kind <TAB> ms-or-hyphen <TAB> mark-or-hyphen <TAB> chars-or-hyphen
       close <TAB> kind <TAB> tokens taken <TAB> N + U at the close
       used <TAB> items <TAB> bytes             (what the unit consumed: clarus_unit_out.items, .bytes)
   Nothing is phrased, pronounced or checked, so it works while a language's phrase and pronounce
   hooks are still stubs: it is what the word-level cases of a language are held to
   (lang/<tag>/cases, lines of form "words"; tests/unit/t_front_cases.c) and what the forced-close
   vectors are run through. Returns as next_unit does: 1, 0 (the unit's end is not confirmed) or
   a negative error. */
/* For tests and tools: the same as the language ops' `open` but without asking the language's `ready`
   hook, so that a language still being written can be read as far as its words. */
int clarus_front_open_any(const clarus_lang *lang, const clarus_langdata *data, const clarus_lang_env *env,
                       clarus_lang_state **out);

int clarus_front_words(clarus_lang_state *st, const clarus_unit_in *in, clarus_arena *a, clarus_buf *out);

#endif /* CLARUS_FRONT_H */
