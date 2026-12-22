/*
 * lang/en/src/accent.h -- front-end-independent English accent and phrasing core.
 *
 * en_phrase (phrase.c) populates the input word/phrase arrays and maps the symbolic categories
 * emitted here to numeric IDs via codes.tsv (`clarus_front_code`).
 *
 * Rules:
 *   - words are classified from table/func (lang/enus/data/text-func.tsv) and disambiguated in
 *     context (auxiliary vs. main do, subordinator vs. demonstrative that, existential vs. adverb
 *     there, and content words in verb positions);
 *   - each class has a base accent level; content words are accented, verbs after a full accent in
 *     the clause drop to minor accent (light verbs unaccented), and a following negative contraction
 *     deaccents both itself and the preceding verb;
 *   - the nuclear accent falls on the last accentable word in each phrase, excluding trailing
 *     deictic adverbs and some phrase-final auxiliaries/copulas. Rising questions flatten the
 *     preceding accent, in US English only if no weak word intervenes;
 *   - phrase types and tones follow boundary punctuation, wh-openers, `or`, opening subordinate
 *     clauses, and reporting clauses;
 *   - explicit annotations control word emphasis, accent shape, and phrase-final tone.
 */
#ifndef CLARUS_LANG_EN_ACCENT_H
#define CLARUS_LANG_EN_ACCENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Word classes. The first group is what the function-word table can say of a word; the second is
   what the rules settle from context. Their names in the table are en_class_name[]. */
typedef enum en_class {
    EN_C_CONTENT = 0,
    EN_C_ART, EN_C_BE_SG, EN_C_BE, EN_C_HAVE, EN_C_DO, EN_C_MODAL, EN_C_PREP, EN_C_PREP_LONG,
    EN_C_PARTICLE, EN_C_COORD, EN_C_SUB, EN_C_THAT, EN_C_PRO_SUBJ, EN_C_PRO_IT, EN_C_PRO_OBJ,
    EN_C_HER, EN_C_POSS, EN_C_POSS_PRO, EN_C_REFL, EN_C_DEM, EN_C_WH, EN_C_QUANT,
    EN_C_THERE, EN_C_NOT, EN_C_LIGHT,
    EN_C_TABLE_N,                       /* the classes a table row may name end here */
    EN_C_VERB = EN_C_TABLE_N,           /* a content word standing where a verb stands     */
    EN_C_MAIN_DO,                       /* do, does, did as a main verb                    */
    EN_C_NEG,                           /* a contraction with n't (not a form of be)       */
    EN_C_BE_NEG,                        /* isn't, wasn't, aren't, weren't                  */
    EN_C_CONTR,                         /* any other contraction of a pronoun or a word    */
    EN_C_GOING,                         /* going in "going to"                             */
    EN_C_MAIN_HAVE,                     /* have, has, had as a main verb, not the perfect's auxiliary */
    EN_C_N
} en_class;

/* Attributes. A table row's third field gives its word's membership of a class other than the one
   it stands under (text-func.tsv, its `#: rule attributes` line); two table classes are a class of
   the rules with an attribute: `deictic` is content with EN_A_STEP, `saying` light with
   EN_A_REPORT. No attribute is given to a word for itself. */
enum {
    EN_A_OPENER  = 1u << 0,             /* also a subordinator: opens a subordinate phrase      */
    EN_A_STEP    = 1u << 1,             /* deictic adverb: yields nuclear accent when trailing
                                           after another content word                           */
    EN_A_PARTICLE = 1u << 2,            /* a preposition that can stand as an adverb particle   */
    EN_A_WEAK    = 1u << 3,             /* has a weak form (roach-2009 ch. 12)                  */
    EN_A_REPORT  = 1u << 4,             /* a verb of saying: a reporting clause after a comma   */
    EN_A_NONPERS = 1u << 5,             /* a form of the non-personal pronoun it                */
    EN_A_LEXWEAK = 1u << 6,             /* the open lexicon has a reading of it with no stressed
                                           syllable and a reduced vowel (x, X or R): a weak form by
                                           the lexicon (set by the lookup, not by the table)     */
    EN_A_THAT    = 1u << 7,             /* a demonstrative the rules made of that (settle)      */
    EN_A_SEMI    = 1u << 8,             /* the participle of a semi-auxiliary that takes to
                                           (used, supposed: quirk-1985 ch. 3)                   */
    EN_A_OBJ     = 1u << 9,             /* a subjective pronoun whose objective form is the same
                                           word (quirk-1985 ch. 6): it is also an object        */
    EN_A_FULL    = 1u << 10             /* unstress without changing the vowel (even with a weak variant) */
};

/* Our categories of the code columns; codes.tsv names each and gives its number. */
typedef enum en_accent {
    EN_ACC_REDUCED = 0, EN_ACC_WEAK, EN_ACC_UNACCENTED, EN_ACC_MINOR, EN_ACC_ACCENTED,
    EN_ACC_NUCLEAR, EN_ACC_HEAVY, EN_ACC_VERY_HEAVY, EN_ACC_N
} en_accent;
typedef enum en_wtype { EN_WT_PLAIN = 0, EN_WT_LOW, EN_WT_STEP_LOW, EN_WT_RISE, EN_WT_FALL, EN_WT_N } en_wtype;
typedef enum en_wemph { EN_WE_NONE = 0, EN_WE_EMPHASIS, EN_WE_SHAPE, EN_WE_VERY_HEAVY, EN_WE_N } en_wemph;
typedef enum en_ptype {
    EN_PT_STATEMENT = 0, EN_PT_COMMA, EN_PT_SEMICOLON, EN_PT_YES_NO, EN_PT_DOUBLE_QUESTION,
    EN_PT_EXCLAMATION, EN_PT_DOUBLE_EXCLAMATION, EN_PT_OR_QUESTION, EN_PT_WH_QUESTION, EN_PT_N
} en_ptype;
typedef enum en_pnuc { EN_PN_HIGH = 0, EN_PN_LOW, EN_PN_ADDRESS, EN_PN_TAG, EN_PN_N } en_pnuc;
typedef enum en_pbreak { EN_PB_PHRASE = 0, EN_PB_SENTENCE, EN_PB_SLASH, EN_PB_N } en_pbreak;
/* Candidate internal break positions (`w_break`): none, before a clause, or at subject end. */
typedef enum en_wbreak { EN_WB_NONE = 0, EN_WB_CLAUSE, EN_WB_SUBJECT, EN_WB_N } en_wbreak;

/* Emphasis annotations matching utt/ctl.h CLARUS_C_EMPHASIS values, plus none. */
enum { EN_EMPH_NONE = -2 };

typedef struct en_pw {                  /* one word */
    /* in */
    const uint8_t *s;  uint32_t n;      /* its small letters                                       */
    uint8_t  vowel;                     /* full-reading monosyllable nucleus from lexicon, else 0  */
    uint8_t  cap;                       /* written with a capital first letter                     */
    int8_t   emph;                      /* an emphasis annotation before it: -1 (`00) to 4, or
                                           EN_EMPH_NONE                                            */
    uint8_t  shape;                     /* an accent-shape annotation's letter (h l s r f d), or 0 */
    uint8_t  letter;                    /* spelled letter (CLARUS_W_LETTER), not a function word   */
    /* out */
    uint8_t  cls;                       /* en_class, as the rules settled it                       */
    uint16_t attr;                      /* EN_A_* from the table                                   */
    uint8_t  acc;                       /* en_accent                                               */
    uint8_t  wtype, step, wemph;        /* en_wtype; 0 or 1; en_wemph                              */
    uint8_t  brk;                       /* en_wbreak                                               */
    int8_t   level;                     /* the report's mark: -1 `00, 0, 1 nothing, 2, 3, 4        */
} en_pw;

typedef struct en_pp {                  /* one phrase: words w0 .. w0+n-1 */
    /* in */
    uint32_t w0, n;
    char     mark[16];                  /* the punctuation that ends it ("," "." "?" "..." "?!" ...),
                                           empty for none (the end of the text, a closing setting) */
    uint8_t  tone;                      /* a phrase-final tone annotation before the mark: 1 `%,
                                           2 `%%, 3 `%%%, 4 `/, or 0                               */
    uint8_t  sentence_end;              /* the phrase ends a sentence: the last of a stretch closed
                                           by a sentence end, or one closed by `?` or `!`          */
    /* out */
    uint8_t  type, nuc, tone_ph, bnd, brk;      /* en_ptype; en_pnuc; 0 low 1 high; 0 low 1 rising;
                                                   en_pbreak                                       */
} en_pp;

/* The function-word table as the core reads it: a lookup of small letters, giving the class, the
   attributes and the vowel of the word's full reading (0 if it has more than one syllable, or none
   is known; `vowel` may be NULL), or false for a word the table does not hold. */
typedef bool (*en_func_lookup)(const void *ctx, const uint8_t *s, size_t n, uint8_t *cls, uint16_t *attr,
                               uint8_t *vowel);

extern const char *const en_class_name[EN_C_TABLE_N];

/* The class named name[0..n) of a table row, or -1. */
int en_class_of_name(const uint8_t *name, size_t n);

/* Applies the rules to one stretch: nw words, np phrases covering them in order. Fills the out
   members. 0, or CLARUS-style negative on bad arguments (-1). Bounded by nw and np. */
int en_pros_plan(en_func_lookup look, const void *ctx, en_pw *w, uint32_t nw, en_pp *p, uint32_t np, bool us);

#endif /* CLARUS_LANG_EN_ACCENT_H */
