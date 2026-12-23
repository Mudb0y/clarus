/*
 * text/lexdata.h -- the pack sections "lexicon" and "lts": their layouts, and the two compilers
 * that write them.
 *
 * Both sections are format-neutral containers holding no language content of their own: what goes
 * into them is a language's word list and letter-to-sound rules from lang/<tag>/data (with
 * provenance headers), compiled by clarus-datac. See lang/<tag>/data headers for the source line
 * syntax; this header defines the binary section layouts and compiler API.
 *
 * Everything in a section is little-endian and byte-packed. The run-time (text/lex.c, text/lts.c)
 * reads every multi-byte number a byte at a time and checks every offset before it follows it, so
 * a section need not be aligned and a damaged one is answered with CLARUS_E_DATA, never with a fault.
 *
 * ---- "lexicon", version 1 -----------------------------------------------------------------------
 *
 *   header, 32 bytes
 *      0  magic "CLLX"         4  version (1)             8  size of the section in bytes
 *     12  nword: distinct words                          16  nentry: pronunciations in all
 *     20  the length of the longest word                 24  0     28  0
 *   index, at 32: nword numbers of 32 bits, each the offset of a word's record from the start of
 *      the section, in ascending order of the words (bytewise; of two words one of which begins
 *      the other, the shorter first)
 *   records, after the index, back to back:
 *      klen (1 byte, 1..255)   nvar (1 byte, 1..255)   the word (klen bytes)
 *      nvar times: tag (16 bits)   plen (16 bits, 1..1023)   the pronunciation (plen bytes)
 *
 * A word's pronunciations stand in the order the compiler was given them, which is the order
 * `which` of clarus_lex_lookup counts in. A pronunciation is the inside of a pronunciation annotation
 * (text/pron.h); neither the compiler nor the run-time reads into it.
 *
 * The embedded version 3 uses the same 16-word spelling blocks as version 2, with
 * prefix-coded phone symbols and zero tags. See pack/lex_prefix.h and docs/FORMATS.md.
 *
 * ---- "lts", version 1 ---------------------------------------------------------------------------
 *
 *   header, 32 bytes
 *      0  magic "CLLT"         4  version (1)             8  size of the section in bytes
 *     12  nset: rule sets (1..255)                       16  nclass: classes (0..256)
 *     20  offset of the set records                      24  offset of the classes     28  0
 *   a set record, 1048 bytes
 *      0  its name, 16 bytes, zero-padded, at most 15 characters
 *     16  the default budget, in steps a letter          20  the number of its rules
 *     24  256 numbers of 32 bits: for each byte value the offset of the list of the rules whose
 *         match begins with that byte, or 0 if there is none
 *   a class, 36 bytes: a set of symbols as a bit map. Symbol s (a byte value, or 256 for the edge
 *      of the word) is a member if bit (s & 7) of byte (s >> 3) is set. Bytes 33 to 35 are 0.
 *   a rule list: rule records back to back, in the order they are tried, then 16 bits of zero
 *   a rule record
 *      0  its size in bytes, this field included (16 bits)
 *      2  nmatch (1..255)   3  nleft (0..31)   4  nright (0..31)   5  nout (0..255)
 *      6  the match (nmatch bytes); the left context (nleft items); the right context (nright
 *         items); the output (nout bytes)
 *   an item, 2 bytes: op, arg. op is a kind (CLARUS_LT_K_LIT: the symbol is the byte arg;
 *      CLARUS_LT_K_CLASS: the symbol is a member of class arg) plus a count (CLARUS_LT_Q_ONE,
 *      CLARUS_LT_Q_OPT: none or one, CLARUS_LT_Q_STAR: any number). Both contexts are stored outwards
 *      from the match: the left one's first item is the one nearest the match.
 *
 * What a rule means is said once, in text/lex.h, at clarus_lts_run.
 *
 * Layer 4; includes base only, so that the host tool clarus-datac compiles it too.
 */
#ifndef CLARUS_LEXDATA_H
#define CLARUS_LEXDATA_H

#include "base/base.h"

/* ---- numbers of the layouts --------------------------------------------------------------------- */

#define CLARUS_LX_MAGIC      "CLLX"
#define CLARUS_LX_VERSION    1u
#define CLARUS_LX_VERSION_V2 2u
#define CLARUS_LX_V2_BLOCK   16u

enum {
    CLARUS_LX_HEADER       = 32,
    CLARUS_LX_WORD_MAX     = 255,      /* bytes of a word                                           */
    CLARUS_LX_PRON_MAX     = 1023,     /* bytes of a pronunciation                                  */
    CLARUS_LX_VARIANTS_MAX = 255,      /* pronunciations of one word                                */
    CLARUS_LX_TAG_MAX      = 65535
};

#define CLARUS_LT_MAGIC      "CLLT"
#define CLARUS_LT_VERSION    1u
#define CLARUS_LT_VERSION_V2 2u
#define CLARUS_LT_VERSION_V3 3u

/*
 * ---- "lts", version 3 (statistical G2P + word-level stress, fixed-point Q12 BiGRU + CRF) --------
 *
 *   header, 64 bytes (little-endian, unaligned-safe):
 *      0  magic "CLLT"         4  version (3)             8  size of the section in bytes
 *     12  schema (1)          13  nchunks (1..128)       14  d_emb (1..32)
 *     15  h1 (1..128)         16  h2 (== h1)             17  d_meta (10)
 *     18  vocab_ch (28)       19  0
 *     20  default_budget (steps per letter)
 *     24  off_vocab           28  off_scales             32  off_biases          36  off_weights
 *     40  n_scales            44  n_biases               48  n_weights           52..63  0
 *
 *   vocab at off_vocab:
 *     nchunks records of 8 bytes: slen (0..6), has_prim (0..1), str[6]
 *     26 bytes: l_nchunks[0..25] (each 1..CLARUS_LT_V3_LCHUNKS_MAX)
 *     sum(l_nchunks) bytes: per-letter candidate chunk IDs (< nchunks)
 *   scales at off_scales: n_scales LE int16_t Q14 per-row scales (positive)
 *   biases at off_biases: n_biases LE int16_t Q12 bias entries (b1f, b1b, b2f, b2b, bout)
 *   weights at off_weights: n_weights int8_t entries in fixed matrix order:
 *     emb, wx1f, wh1f, wx1b, wh1b, wx2f, wh2f, wx2b, wh2b, wout, trans.
 */
enum {
    CLARUS_LT_V3_HEADER      = 64,
    CLARUS_LT_V3_SCHEMA      = 1,
    CLARUS_LT_V3_VOCAB_CH    = 28,
    CLARUS_LT_V3_D_META      = 10,
    CLARUS_LT_V3_D_EMB_MAX   = 32,
    CLARUS_LT_V3_H_MAX       = 128,
    CLARUS_LT_V3_CHUNKS_MAX  = 128,
    CLARUS_LT_V3_LCHUNKS_MAX = 40,
    CLARUS_LT_V3_CHUNK_REC   = 8,
    CLARUS_LT_V3_CHUNK_STR   = 6,
    CLARUS_LT_V3_WORD_MAX    = 64,
    CLARUS_LT_V3_NMATS       = 11,
    CLARUS_LT_V3_NVECS       = 5
};

enum {
    CLARUS_LT_HEADER     = 32,
    CLARUS_LT_SET_NAME   = 16,
    CLARUS_LT_SET_GROUPS = 24,         /* offset of the 256 list offsets inside a set record        */
    CLARUS_LT_SET_SIZE   = 24 + 4 * 256,
    CLARUS_LT_SETS_MAX   = 255,
    CLARUS_LT_CLASS_SIZE = 36,
    CLARUS_LT_CLASS_MAX  = 256,
    CLARUS_LT_BOUNDARY   = 256,        /* the symbol that stands at either edge of the word         */
    CLARUS_LT_RULE_HEAD  = 6,
    CLARUS_LT_MATCH_MAX  = 255,
    CLARUS_LT_OUT_MAX    = 255,
    CLARUS_LT_ITEMS_MAX  = 31,         /* items of one context, as stored                           */
    /* A word of at most this many letters is never refused under the default budget: the
       compiler prices a context that can run on (one with a STAR) at this many letters and the
       edge. A longer word is refused only if its contexts really do run that far. */
    CLARUS_LT_FREE_LEN   = 64
};

enum {                              /* an item's op                                              */
    CLARUS_LT_K_LIT   = 0x00,
    CLARUS_LT_K_CLASS = 0x01,
    CLARUS_LT_K_MASK  = 0x03,
    CLARUS_LT_Q_ONE   = 0x00,
    CLARUS_LT_Q_OPT   = 0x10,
    CLARUS_LT_Q_STAR  = 0x20,
    CLARUS_LT_Q_MASK  = 0x30
};

/* ---- little-endian numbers, a byte at a time --------------------------------------------------- */

static inline uint32_t clarus_ld_u16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static inline uint32_t clarus_ld_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void clarus_ld_put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void clarus_ld_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* ---- the compilers ------------------------------------------------------------------------------
 *
 * They are defined in tools/datac/kind_lexicon.c and tools/datac/kind_lts.c, which are part of the
 * host tool clarus-datac and of nothing else: the library never compiles a rule. A unit test that
 * needs a section includes the source file of the compiler it wants.
 *
 * Both work the same way: make one, hand it the body of every data file of its kind (a line at a
 * time or a whole file at once; the files of a language in the order the build names them), then
 * finish, which writes the section into memory of its own that the caller frees with free().
 * A refusal is CLARUS_E_DATA with one line of text in err (never longer than errn, always
 * terminated; err may be NULL) that says what is wrong but not where: the caller knows the file
 * and, from clarus_lexc_text or clarus_ltsc_text, the line. Lines that are empty or begin with '#'
 * (comments, and the provenance header) are passed over; a carriage return before the line end is
 * dropped. After a refusal the compiler holds what it held before the line.
 */

typedef struct clarus_lexc clarus_lexc;

typedef struct clarus_lexc_opts {
    /* If true (authored files), every entry must end in a `cite:<source>` field. Elsewhere the
       field is optional. */
    bool need_cite;
    /* If not NULL, asked about every pronunciation: is it one the language's notation accepts?
       (The compiler itself only refuses an empty one, an over-long one and white space.) */
    bool (*pron_ok)(void *ctx, const uint8_t *pron, size_t n);
    void *ctx;
} clarus_lexc_opts;

typedef struct clarus_lexc_stat {
    uint32_t nword;         /* distinct words                                                    */
    uint32_t nentry;        /* pronunciations kept                                               */
    uint32_t ndup;          /* entries dropped because the same word already had that very
                               pronunciation with that very tag                                  */
} clarus_lexc_stat;

clarus_lexc *clarus_lexc_new(void);                       /* NULL if there is no memory                */
void      clarus_lexc_free(clarus_lexc *c);               /* NULL is allowed                           */

/* Adds one entry. 0, CLARUS_E_DATA (the word or the pronunciation is empty, over-long or holds
   white space or a control character; the tag is out of range) or CLARUS_E_NOMEM. */
int clarus_lexc_add(clarus_lexc *c, const uint8_t *word, size_t wn, const uint8_t *pron, size_t pn,
                 uint32_t tag, char *err, size_t errn);

/* One line of a lexicon file, without its line feed: word, tab, pronunciation, then optionally a
   tab and a tag (a number, 0 to 65535) and optionally a tab and cite:<source>. opts may be NULL. */
int clarus_lexc_line(clarus_lexc *c, const clarus_lexc_opts *opts, const uint8_t *line, size_t n,
                  char *err, size_t errn);

/* A whole file. On a refusal *line_no (if not NULL) is the number of the line refused, from 1. */
int clarus_lexc_text(clarus_lexc *c, const clarus_lexc_opts *opts, const uint8_t *text, size_t n,
                  uint32_t *line_no, char *err, size_t errn);

/* Writes the section (version 1). *section is memory from malloc. CLARUS_E_DATA if a word has more
   than CLARUS_LX_VARIANTS_MAX pronunciations or the section would pass 4 GiB. A lexicon with no
   entry is a section like any other. stat may be NULL. */
int clarus_lexc_finish(clarus_lexc *c, uint8_t **section, size_t *size, clarus_lexc_stat *stat,
                    char *err, size_t errn);

/* Writes the section in compact blocked front-coded version 2. */
int clarus_lexc_finish_v2(clarus_lexc *c, uint8_t **section, size_t *size, clarus_lexc_stat *stat,
                       char *err, size_t errn);

typedef struct clarus_ltsc clarus_ltsc;

clarus_ltsc *clarus_ltsc_new(void);
void      clarus_ltsc_free(clarus_ltsc *c);

/* One line of an LTS rules file: a `set`, `class`, `budget` or `rule` line. */
int clarus_ltsc_line(clarus_ltsc *c, const uint8_t *line, size_t n, char *err, size_t errn);

/* A whole file; *line_no as above. */
int clarus_ltsc_text(clarus_ltsc *c, const uint8_t *text, size_t n, uint32_t *line_no,
                  char *err, size_t errn);

/* Writes the section (version 1). CLARUS_E_DATA if no rule set was begun or the section would pass 4 GiB. */
int clarus_ltsc_finish(clarus_ltsc *c, uint8_t **section, size_t *size, char *err, size_t errn);

/* Writes the section in compact rule/context version 2. */
int clarus_ltsc_finish_v2(clarus_ltsc *c, uint8_t **section, size_t *size, char *err, size_t errn);

#endif /* CLARUS_LEXDATA_H */
