/*
 * lang/fr/src/fr.h -- shared interface for French (frfr) and Canadian French (frca).
 *
 * Organized across:
 *   reader.c   sentence boundaries, token segmentation, clitic elision, and symbol names
 *   word.c     grapheme-to-phoneme conversion, mute-e elision, syllabification, stress, liaison
 *   phrase.c   word accent levels, phrase types, boundary tones, and cross-word sandhi
 *   num.c      cardinals, decimals, ordinals, dates, times, currency, units, and say-as formats
 *   token.c    acronyms, spelled tokens, Roman numerals, dotted initials, and addresses
 *   class.c    per-word lexical/grammatical class assignment (clarus_word.wclass)
 *   report.c   report-format rewriting for liaison/carried consonants
 */
#ifndef CLARUS_LANG_FR_H
#define CLARUS_LANG_FR_H

#include "base/base.h"
#include "text/front.h"
#include "text/pron.h"

/* Which French is speaking: asked of the language's data, never of a global. */
typedef enum fl_dialect { FL_FR = 0, FL_CA = 1 } fl_dialect;

static inline fl_dialect fl_dialect_of(const clarus_langdata *d)
{
    return (d != NULL && d->inv.facts != NULL && (d->inv.facts->id & 0xFFu) == 1u) ? FL_CA : FL_FR;
}

/* The `ready` hook: CLARUS_E_DATA if the pack is not a pack of a language of family 3 or lacks a
   table or a code the analysis reads, else 0. */
int fr_ready(const clarus_langdata *d);

/* The plan's codes (phrase.c): 0 if the language's codes.tsv has every row the plan reads by name. */
int fl_codes_ready(const clarus_langdata *d);

/* The hooks of clarus_front_ops. */
int fl_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);
int fl_expand(clarus_front *fe, const clarus_tok *tok);
int fl_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out);
int fl_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given);
int fl_phrase(clarus_front *fe, clarus_stretch *u);
int fl_sandhi(clarus_front *fe, clarus_stretch *u);

/* A number (num.c): the whole part, and the digits after a decimal mark if has_frac. */
int fl_number(clarus_front *fe, const uint8_t *s, size_t n, const uint8_t *frac, size_t nfrac, bool has_frac);

/* A token with digits in it (num.c): the words it is read as are emitted. can_join: the token has no mark
   on it, so the tokens after it may be read with it; *consumed says how many were. *handled false: not
   a token this knows. */
int fl_digits(clarus_front *fe, const clarus_tok *tok, const uint8_t *c, uint32_t n, bool can_join, unsigned *consumed, bool *handled);

/* Is the word s[0..n) (small letters) one of the words of a cardinal in table/num (num.c)? */
bool fl_numeral_word(const clarus_langdata *d, const uint8_t *s, size_t n);

/* The tokens that are not ordinary words (token.c): letters, capitals, initialisms, Roman numerals,
   addresses. Returns with *handled false for a token it does not know. */
int fl_special(clarus_front *fe, const clarus_tok *tok, const uint8_t *c, uint32_t n, bool can_join, unsigned *consumed, bool *handled);
int fl_emit_letter(clarus_front *fe, uint8_t ch);
int fl_spell(clarus_front *fe, const uint8_t *s, size_t n);
int fl_emit_text(clarus_front *fe, const char *text);

/* The bracketed readers (num.c, France only): ord, card, cur, bool, the dates and the time. */
int fl_say_as(clarus_front *fe, int kind, const uint8_t *txt, size_t n);
unsigned fl_roman_value(const uint8_t *s, size_t n);

/* ---- shared helpers --------------------------------------------------------------------------- */

/* The closed-class table (table/func, lang/<tag>/data/text-func.tsv): what the word w[0..n)
   (small letters) is in it. Returns FI_* bits (0 if the word is in no class) and copies the class
   name, zero-terminated, into cls (16 bytes) if cls is not NULL. */
enum { FI_IN = 1, FI_WEAK = 2, FI_LIA = 4, FI_CAP = 8, FI_PAUSAL = 16, FI_VEND = 32 };
unsigned fl_func_info(const clarus_langdata *d, const uint8_t *w, size_t n, char *cls);

/* Optional rule-toggle bitmask (FL_CONV_OFF=0 enables all standard rules in normal builds). */
enum {
    FL_C_RHY = 0x1, FL_C_AI = 0x4, FL_C_CARRY = 0x8, FL_C_CA = 0x10,
    FL_C_CA_A = 0x40, FL_C_CA_E = 0x80, FL_C_MODAL = 0x100, FL_C_STRESS = 0x200, FL_C_NUMJOIN = 0x400,
    /* word-class assignment rules (class.c) */
    FL_C_CAP = 0x800, FL_C_INF = 0x8000, FL_C_PART = 0x10000, FL_C_ADV = 0x80000
};
#ifndef FL_CONV_OFF
#define FL_CONV_OFF 0u
#endif
#define FL_CONV(bit) ((FL_CONV_OFF & (unsigned)(bit)) == 0u)

/* French word classes (utt/utt.h clarus_word.wclass), assigned by fl_word_classes (class.c). The
   first three preserve standard utt.h values; the rest distinguish closed classes and POS tags for
   the pitch model using text-kind.tsv, text-func.tsv, and text-lex.tsv. */
enum {
    FL_WC_FUNC = 1,         /* CLARUS_WC_FUNCTION: a closed-class word of no kind below (an interrogative) */
    FL_WC_NOUN = 2,         /* CLARUS_WC_CONTENT: a noun or an adjective, and a word read as nothing else  */
    FL_WC_VERB = 3,         /* CLARUS_WC_VERB: a verb (a finite form or an infinitive)                       */
    FL_WC_PART = 4,         /* a past participle                                                          */
    FL_WC_ADV = 5,          /* an adverb                                                                  */
    FL_WC_NUM = 6,          /* a cardinal from two upward                                                 */
    FL_WC_PREP = 7,         /* a preposition other than de and a                                         */
    FL_WC_ART = 8,          /* an article: le, la, les, l', un, une                                        */
    FL_WC_DE = 9,           /* the preposition de, d'                                                     */
    FL_WC_DE_ART = 10,      /* du, des: de with the article (des also the plural indefinite article)      */
    FL_WC_A = 11,           /* the preposition a                                                          */
    FL_WC_A_ART = 12,       /* au, aux: a with the article                                                */
    FL_WC_DET = 13,         /* a possessive, demonstrative or indefinite determiner                       */
    FL_WC_PRON = 14,        /* a pronoun                                                                  */
    FL_WC_AUX = 15,         /* a simple form of etre or avoir                                             */
    FL_WC_CONJ = 16,        /* a conjunction                                                              */
    FL_WC_NEG = 17,         /* ne, and an adverb that is a negation by itself (pas, jamais ...)           */
    FL_WC_COUNT = 18
};
int fl_word_classes(clarus_front *fe, clarus_stretch *u);

/* Is c a vowel letter of French (a e i o u y and the accented ones, the ligature oe)? */
bool fl_vowel_letter(uint8_t c);
bool fl_is_clitic(const uint8_t *s, size_t n);

/* Word context for pronunciation and sandhi. `prev`/`next` hold adjacent word letters (or NULL);
   `brk_after` indicates a break after the word. A liaison consonant is carried into the following
   word's onset: `carry_out` reports word.c phoneme indices (-1 for none) and `carry_in` receives them. */
enum { FL_CARRY_MAX = 4 };

typedef struct fl_ctx {
    const uint8_t *prev; size_t nprev;
    const uint8_t *next; size_t nnext;
    bool brk_after;
    bool brk_before;
    bool cap;                       /* the word was written with a capital first letter        */
    bool in_compound;               /* a part of a compound of numerals that is not the last */
    bool force_lat;                 /* inside a compound of numerals: the latent consonant is sounded before a consonant */
    bool have_level;                /* `level` is the word's accent level in its phrase (phrase.c has run) */
    int  level;
    fl_dialect dialect;
    int carry_in[FL_CARRY_MAX];     /* the consonants to put before the first syllable            */
    int ncarry_in;
    bool carry_in_latent;           /* the last of them is a liaison consonant                    */
    int carry_out[FL_CARRY_MAX];    /* set: the consonants this word hands to the next            */
    int ncarry_out;
    bool carry_out_latent;
} fl_ctx;

/* The group of one word, in the notation of a report (".t1a.bl0x"), appended to *out; the letters
   are small letters, with an apostrophe where the text had one. 0 or an error. */
int fl_word_pron(const clarus_langdata *d, const uint8_t *w, size_t n, fl_ctx *c, clarus_buf *out);

/* The language's operations: the front end's, with its own report writer (the liaison consonant
   is the last syllable of the word that makes it in a report and the first of the next in the plan). */
extern const clarus_lang_ops fl_lang_ops;
int fl_sandhi_carry(clarus_front *fe, clarus_stretch *u);

#endif /* CLARUS_LANG_FR_H */
