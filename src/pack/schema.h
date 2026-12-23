/*
 * pack/schema.h -- the fixed layouts of a pack's standard sections.
 *
 * These structs are what clarus-datac writes and what the engine reads in place. They are
 * little-endian, hold no pointers, and are laid out by hand so that every compiler agrees. Each
 * has a source file in lang/<tag>/data/ (docs/FORMATS.md) from which datac fills it.
 *
 * Provenance rules enforce strict separation across source origins (docs/DESIGN.md; checked
 * and bounded by tools/datac/):
 *   - `spec`: interface symbols, phoneme reply names, preset voices, and language metadata;
 *   - `authored` / open-data: phonetic classes, features, lexicons, and rules;
 *   - `readback`: bounded compatibility tables (`mouth`: one row per sound that carries a reply
 *     flag; `setup`: at most 16 preset rows for the 8 voices at 8000/11025 Hz; `codes`: plan
 *     category codes whose columns are in CLARUS_CODE_COLUMNS, at most CLARUS_CODE_ROWS_MAX rows).
 * No acoustic model parameters (durations, frequencies, amplitudes, contours) belong in
 * `readback`; those live in compiled `model/` sections (model/dur.h, model/targets.h, etc.).
 *
 * Layer 1. A change here requires bumping CLARUS_PK_LAYOUT.
 */
#ifndef CLARUS_PACK_SCHEMA_H
#define CLARUS_PACK_SCHEMA_H

#include "base/base.h"

#define CLARUS_PK_LAYOUT 1u    /* clarus_pk_dirent.schema for the sections below */

/* ---- "language" ---------------------------------------------------------------------------- */

typedef enum clarus_encoding {
    CLARUS_ENC_CP1252      = 0,    /* one byte a character, Windows Western code page; nothing is decoded */
    CLARUS_ENC_UTF8_MAPPED = 1,    /* well-formed UTF-8 is decoded and mapped to the language's own
                                   8-bit alphabet by "charset"; anything else is taken as bytes
                                   (Polish)                                                           */
    CLARUS_ENC_CONVERTER   = 2     /* the language's script converter takes the caller's bytes as they
                                   are, by code set (Japanese)                                        */
} clarus_encoding;

enum {                                  /* clarus_pk_lang.flags */
    CLARUS_LF_LATER_LINEAGE   = 1u << 0,   /* settings reach the engine only when changed; a new instance
                                           starts in the "fresh" voice                                */
    CLARUS_LF_STRESS_AT_VOWEL = 1u << 1,   /* the stress digit stands directly before the vowel (French)  */
    CLARUS_LF_SPACE_GROUPS    = 1u << 2,   /* phoneme report inserts a space before every group          */
    CLARUS_LF_STRESS_2        = 1u << 3,   /* the notation has secondary stress (digit 2)                 */
    CLARUS_LF_NEEDS_BOUNDS    = 1u << 4,   /* a pronunciation of several syllables needs its boundaries   */
    CLARUS_LF_NEEDS_PRIMARY   = 1u << 5,   /* ... needs a primary stress written (Brazilian Portuguese)   */
    CLARUS_LF_ROMANISER       = 1u << 6,   /* text passes through a script converter; code sets accepted  */
    CLARUS_LF_PITCH_ACCENT    = 1u << 7,   /* digit 1 is a pitch accent, not stress (Japanese)            */
    CLARUS_LF_QUOTED_FIRST    = 1u << 8,   /* a quoted group is taken as its first character (Englishes)  */
    CLARUS_LF_STRICT_SYLS     = 1u << 9,   /* syllable boundaries are taken as written: a doubled full stop
                                           or a syllable with no nucleus is refused                   */
    CLARUS_LF_NO_DIGITS       = 1u << 10,  /* no stress or tone digits in annotations or reports (Korean) */
    CLARUS_LF_TONE_STRESS     = 1u << 11   /* Mandarin `[+.<T><S>...]` notation: tone 0..4 and stress 0..3 */
};

typedef struct clarus_pk_lang {
    uint32_t id;                /* the published language word, code-set byte zero                  */
    char     tag[8];            /* "enus", zero-padded                                              */
    uint8_t  period_ms;         /* frame period: 5, or 1 for the later lineage                      */
    uint8_t  encoding;          /* clarus_encoding                                                     */
    uint8_t  dict_volumes;      /* bit v set: dictionary volume v exists for this language          */
    uint8_t  ssml_features;     /* bitmask of supported SSML features (defined in ssml/ssml.h)      */
    uint32_t flags;             /* CLARUS_LF_*                                                         */
    uint32_t reserved[3];
} clarus_pk_lang;                  /* 32 bytes */

/* ---- "phonemes" and "sounds" --------------------------------------------------------------- */

/* Manner classes. A phoneme and a sound each have exactly one. */
typedef enum clarus_ph_class {
    CLARUS_CL_NONE = 0,
    CLARUS_CL_VOWEL, CLARUS_CL_DIPHTHONG, CLARUS_CL_GLIDE, CLARUS_CL_LIQUID, CLARUS_CL_NASAL,
    CLARUS_CL_FRICATIVE, CLARUS_CL_AFFRICATE, CLARUS_CL_STOP, CLARUS_CL_FLAP, CLARUS_CL_GLOTTAL,
    CLARUS_CL_SYLLABIC,            /* a syllabic consonant: may be a nucleus */
    CLARUS_CL_PAUSE
} clarus_ph_class;

/* Feature word: three small fields and single bits. Fitted models test these as sets
   (model/feat.h), so their meaning must not change once a model has been fitted against them. */
#define CLARUS_FT_PLACE(f)     ((f) & 0xFu)            /* clarus_ph_place                          */
#define CLARUS_FT_HEIGHT(f)    (((f) >> 4) & 0x7u)     /* vowels: 0 none, 1 high ... 5 low      */
#define CLARUS_FT_BACK(f)      (((f) >> 7) & 0x3u)     /* vowels: 0 none, 1 front, 2 central, 3 back */
enum {
    CLARUS_FT_VOICED    = 1u << 9,
    CLARUS_FT_ROUNDED   = 1u << 10,
    CLARUS_FT_NASALISED = 1u << 11,
    CLARUS_FT_LONG      = 1u << 12,
    CLARUS_FT_RHOTIC    = 1u << 13,
    CLARUS_FT_REDUCED   = 1u << 14,
    CLARUS_FT_LATERAL   = 1u << 15,
    CLARUS_FT_SIBILANT  = 1u << 16
    /* bits 17..31 are free; a new bit is added here and in docs/FORMATS.md together */
};

typedef enum clarus_ph_place {
    CLARUS_PL_NONE = 0, CLARUS_PL_LABIAL, CLARUS_PL_LABIODENTAL, CLARUS_PL_DENTAL, CLARUS_PL_ALVEOLAR,
    CLARUS_PL_POSTALVEOLAR, CLARUS_PL_RETROFLEX, CLARUS_PL_PALATAL, CLARUS_PL_VELAR, CLARUS_PL_UVULAR, CLARUS_PL_GLOTTAL
} clarus_ph_place;

enum {                                  /* clarus_pk_phoneme.flags */
    CLARUS_PHF_NUCLEUS     = 1u << 0,      /* may be the nucleus of a syllable                        */
    CLARUS_PHF_TYPABLE     = 1u << 1,      /* accepted in a pronunciation annotation                  */
    CLARUS_PHF_REPORT_ONLY = 1u << 2,      /* printed in reports but refused when typed                */
    CLARUS_PHF_SECOND      = 1u << 3,      /* the second half of a two-vowel nucleus: see the rule below */
    CLARUS_PHF_TRAILING    = 1u << 4       /* accepted when typed only directly after a short vowel
                                           (a nucleus symbol of one character that is not itself
                                           trailing), in the same written syllable; not a nucleus */
};

/* One symbol of the language's phoneme alphabet: what a user types and what a report prints. The
   index of the entry in the section is the phoneme id used throughout the engine. */
typedef struct clarus_pk_phoneme {
    char     sym[6];            /* one character, or a multi-character symbol without its apostrophes;
                                   zero-padded; bytes are the language's own encoding                */
    uint8_t  klass;             /* clarus_ph_class                                                      */
    uint8_t  flags;             /* CLARUS_PHF_*                                                         */
    uint32_t feat;              /* feature word                                                      */
    uint32_t reserved;
} clarus_pk_phoneme;               /* 16 bytes */

enum {                                  /* clarus_pk_sound.flags */
    CLARUS_SNF_REPLY = 1u << 0,            /* an eciPhonemeIndexReply is sent for a segment of this sound */
    CLARUS_SNF_PAUSE = 1u << 1             /* the pause: printed "_" in level files, reply name 0xA4      */
};

/* One segment sound: what a segment is the realisation of and what a phoneme reply names. The
   index of the entry is the sound id; id 0 is always the pause. */
typedef struct clarus_pk_sound {
    char     name[5];           /* at most four characters and a zero: the name a reply carries     */
    uint8_t  klass;             /* clarus_ph_class                                                      */
    uint8_t  flags;             /* CLARUS_SNF_*                                                         */
    uint8_t  reserved0;
    uint8_t  mouth[8];          /* mouth height, width, upturn, jaw, upper teeth, lower teeth, tongue,
                                   lip tension: the bytes of the published record, stored as the
                                   interface hands them to a caller (origin `readback`)              */
    uint32_t feat;              /* feature word                                                      */
    uint32_t reserved1;
} clarus_pk_sound;                 /* 24 bytes */

#define CLARUS_SOUND_PAUSE 0u

/* A language's inventory as the engine holds it: pointers into the opened pack. Plain value. */
typedef struct clarus_inventory {
    const struct clarus_pk_lang *facts;
    const clarus_pk_phoneme     *phoneme;  uint32_t nphoneme;
    const clarus_pk_sound       *sound;    uint32_t nsound;
} clarus_inventory;

/* THE RULE OF THE NUCLEUS. A syllable has one nucleus, and its nucleus is its first vowel: the
   first phone the inventory flags CLARUS_PHF_NUCLEUS. British English writes a centring diphthong
   as two vowel symbols that stand in one syllable, both flagged as vowels in the inventory; the
   language's inventory says which vowel may be the second half of such a pair by also flagging it
   pair by also flagging it CLARUS_PHF_SECOND. A phone flagged so, standing directly after the
   syllable's nucleus, belongs to that nucleus and is not a second one: it is the nucleus's tail,
   and every feature that asks for the nucleus of a syllable (a stage's `nucleus`, the segment
   that anchors a target, the vowel a nucleus's duration is cut from) asks for the first vowel
   and not for it. Directly means the phone before it in the syllable is the nucleus itself: a
   third vowel, or a flagged one after a consonant, is a nucleus of its own and so a second
   nucleus, which a syllable may not have. Neither flag is spelt out anywhere else: every reader
   of a syllable's phones takes the role of each from here, passing the role of the one before it
   (CLARUS_NUC_NONE at the syllable's first phone), so that the rule has one statement. */
enum { CLARUS_NUC_NONE = 0, CLARUS_NUC_HEAD, CLARUS_NUC_SECOND };

static inline int clarus_nucleus_role(const clarus_inventory *inv, uint32_t ph, int before)
{
    unsigned flags;

    if (inv == NULL || inv->phoneme == NULL || ph >= inv->nphoneme)
        return CLARUS_NUC_NONE;
    flags = inv->phoneme[ph].flags;
    if (!(flags & CLARUS_PHF_NUCLEUS))
        return CLARUS_NUC_NONE;
    return (flags & CLARUS_PHF_SECOND) && before == CLARUS_NUC_HEAD ? CLARUS_NUC_SECOND : CLARUS_NUC_HEAD;
}

/* ---- "presets" ----------------------------------------------------------------------------- */

/* Eight numbers in the published order: gender, head size, pitch baseline, pitch fluctuation,
   roughness, breathiness, speed, volume; engine units. */
typedef struct clarus_pk_voice { int16_t v[8]; } clarus_pk_voice;

typedef struct clarus_pk_presets {
    clarus_pk_voice reported[8];   /* voice values returned by eciGetVoiceParam for voices 1..8 and
                                   copied by eciCopyVoice                                            */
    clarus_pk_voice intext[8];     /* voice presets selected by inline `v1..`v8 annotations              */
    clarus_pk_voice fresh;         /* equal to reported[0]. (Kept in the layout; see fresh_differs.)    */
    uint8_t      fresh_differs; /* 1 for a later-lineage language: a new instance speaks in a voice
                                   state distinct from reported[0] until voice settings are sent
                                   (modeled separately in model/vstate.h and docs/DESIGN.md).        */
    uint8_t      reserved[15];
} clarus_pk_presets;               /* 288 bytes */

/* ---- "setup" ------------------------------------------------------------------------------- */

/* Preset synthesiser setup per voice and native rate: configure settings, volume, and the 33
   undriven frame constants. Bounded to presets 1..8 at 8000 and 11025 Hz (enforced by tools/datac)
   as readback fallback data alongside model/voice.h. */
typedef struct clarus_pk_setup {
    clarus_pk_voice voice;         /* the eight numbers the row was read under                         */
    int32_t      rate_hz;       /* the synthesiser's rate: 8000 or 11025                            */
    int32_t      cfg[9];        /* SR, NF, RS, GV, GH, GF, G0, OS, time_scale                       */
    int32_t      volume;        /* the volume multiplier, per cent                                  */
    int32_t      konst[62];     /* by frame position; 0 at a position a track drives and at UI      */
} clarus_pk_setup;                 /* 308 bytes */

/* ---- "codes" ------------------------------------------------------------------------------- */

/* Category mapping from symbolic name to numeric code for this language's plan/level columns.
   Language analysis code looks up numeric IDs via text/front.h (clarus_front_code) instead of
   hardcoding magic integers.

   Allowed columns are restricted to CLARUS_CODE_COLUMNS (no acoustic durations, frequencies, or
   contours).

   RESERVED NAMES. Shared engine/feature code reads these reserved names directly. Language-defined
   names must not start with "clarus-" or collide with them. Put reserved names in
   lang/<tag>/data/codes-core.tsv (kind codes, origin readback) and remaining codes in codes.tsv;
   clarus-datac merges both and rejects duplicates.
       column      name            read by                 meaning
       w_accent    nuclear-min     model/feat.h, the       the least accent level of the word
                                   carry                   whose primary-stressed syllable is its
                                                           phrase's nuclear syllable
       w_accent    accent-min      model/feat.h, the       the least accent level at which a word
                                   feature syl_to_accent   carries an accent: its primary-stressed
                                                           syllable is an accented syllable. The
                                                           nuclear level is an accent, so the row
                                                           is at most nuclear-min. Optional: a
                                                           language that does not say has
                                                           syl_to_accent CLARUS_FEAT_NOTYET_INT */
#define CLARUS_CODE_COLUMNS "w_accent w_accent2 w_type w_step w_emph w_break p_type p_nuclear p_phrase p_boundary p_break"
#define CLARUS_CODE_NUCLEAR_MIN "nuclear-min"      /* in column "w_accent" */
#define CLARUS_CODE_ACCENT_MIN  "accent-min"       /* in column "w_accent" */
enum { CLARUS_CODE_ROWS_MAX = 256 };

typedef struct clarus_pk_code {
    char    column[12];         /* "w_accent", "w_type", "p_type" ...; zero-padded                  */
    char    name[16];           /* ours: "nuclear", "content", "statement", "yes-no" ...; zero-padded */
    int32_t number;             /* as printed                                                       */
} clarus_pk_code;                  /* 32 bytes */

/* ---- "charset" ----------------------------------------------------------------------------- */

typedef enum clarus_char_class {
    CLARUS_CH_OTHER = 0, CLARUS_CH_SPACE, CLARUS_CH_LETTER, CLARUS_CH_DIGIT, CLARUS_CH_MARK, CLARUS_CH_SYMBOL
} clarus_char_class;

enum {                                  /* clarus_pk_char.flags */
    CLARUS_CHF_UPPER   = 1u << 0,
    CLARUS_CHF_OWN     = 1u << 1,          /* a letter of the language's own orthography             */
    CLARUS_CHF_DICT_OK = 1u << 2           /* allowed in dictionary file lines                         */
};

/* One byte entry of the language's internal 8-bit alphabet (256 entries indexed by byte).
   For UTF-8 mapped languages (CLARUS_ENC_UTF8_MAPPED: Polish), the mapping from Unicode scalars to
   internal 8-bit byte slots is internal to the engine. */
typedef struct clarus_pk_char {
    uint32_t scalar;            /* the Unicode scalar value this byte stands for; 0 if none         */
    uint8_t  klass;             /* clarus_char_class                                                    */
    uint8_t  flags;             /* CLARUS_CHF_*                                                         */
    uint8_t  lower;             /* its small letter (itself if none)                                 */
    uint8_t  base;              /* the unaccented letter it is read as when not the language's own   */
    uint8_t  tidy;              /* input-tidying output byte: itself, 0x20, or 0x27 (`spec` origin);
                                   classification/casing/base letters come from code-page and
                                   Unicode character data (`authored` origin)                        */
    uint8_t  reserved[3];
} clarus_pk_char;                  /* 12 bytes */

/* ---- "table/<name>" ------------------------------------------------------------------------ */

/* A language-private table: rows of ncol fields, sorted by their first field (bytewise) so that a
   language's code can look a key up by binary search.

   Two binary encodings share the 16-byte header:
     v1 (cells != CLARUS_PK_TABLE_V2): nrow*ncol (off, len) clarus_pk_cell entries into a string pool.
     v2 (cells == CLARUS_PK_TABLE_V2): `pool` is the offset of `ncol` clarus_pk_col descriptors, each
         column stored independently in the smallest of FIXED (constant byte length), DICT (0/1/2/4/8/16-
         bit indices into a deduplicated string pool), or BLOCKED (blocks of 2^param length-prefixed
         strings with a per-block offset index). */
typedef struct clarus_pk_table {
    uint32_t nrow, ncol;
    uint32_t cells;             /* v1: offset of clarus_pk_cell array; v2: CLARUS_PK_TABLE_V2        */
    uint32_t pool;              /* v1: offset of string pool; v2: offset of clarus_pk_col[ncol]      */
} clarus_pk_table;

#define CLARUS_PK_TABLE_V2 0xFFFFFFFFu

typedef struct clarus_pk_cell { uint32_t off, len; } clarus_pk_cell;

enum {
    CLARUS_PK_COL_BLOCKED = 0,
    CLARUS_PK_COL_DICT    = 1,
    CLARUS_PK_COL_FIXED   = 2,
    /* Embedded cost matrix. Dense zero-based decimal keys and DICT
       rows of little-endian 16-bit cells, biased by 32768. */
    CLARUS_PK_COL_COSTS   = 3,
    /* Embedded BLOCKED analyses. The stream is followed by nuniq + 1
       little-endian 16-bit offsets and the shared accent strings. */
    CLARUS_PK_COL_ANALYSES = 4,
    /* Embedded sorted keys only. Access by exact or prefix lookup. */
    CLARUS_PK_COL_FRONT    = 5,
    /* Embedded hexadecimal keys. param is the text width, nuniq is
       the number of 32-key groups. index_off holds 16-bit row bases,
       data_off the corresponding 32-bit presence masks. */
    CLARUS_PK_COL_HEX      = 6,
    /* Embedded dictionary pair. The two columns share one 16-bit
       index per row, low nine bits for score and high seven for tag.
       param is the right shift, either 0 or 9. */
    CLARUS_PK_COL_PAIRED   = 7
};

enum { CLARUS_PK_SCORE_BITS = 9, CLARUS_PK_SCORES = 1 << CLARUS_PK_SCORE_BITS,
       CLARUS_PK_TAGS = 65536 / CLARUS_PK_SCORES };

/* An analysis has three little-endian words: the class with the
   reading length in its upper five bits, cost, and accent index.
   Each following reading byte is a character relative to U+3080. */
enum { CLARUS_PK_KANA = 0x3080, CLARUS_PK_CLASS_BITS = 11, CLARUS_PK_ANALYSIS = 6 };

typedef struct clarus_pk_col {
    uint8_t  mode;              /* CLARUS_PK_COL_*                                                   */
    uint8_t  param;             /* BLOCKED: block shift (0..6); DICT: index bits (0,1,2,4,8,16)      */
    uint16_t nuniq;             /* FIXED: fixed byte length; DICT: unique value count (1..65535)     */
    uint32_t index_off;         /* BLOCKED: uint32_t block_off[nblocks]; DICT: packed id[nrow]       */
    uint32_t data_off;          /* BLOCKED: [uleb128 len][bytes]...; DICT: uint32_t end[nuniq+1];
                                   FIXED: raw bytes                                                  */
    uint32_t pool_off;          /* BLOCKED: byte length of data stream; DICT: string pool start      */
} clarus_pk_col;                /* 16 bytes */

/* The row of a table whose first field is key[0..n), or -1: the one lookup every reader of a
   "table/<name>" section needs (a language's own code; the SSML reader's ipa callback), written
   once. `t` points at the start of the section and `size` is the section's size (a pack that has
   been opened has had its directory checked, not its sections: a cell that points outside the
   section is treated as a miss). Rows are sorted bytewise by their first field, a shorter key
   before a longer one it begins. */
int clarus_pk_table_find(const clarus_pk_table *t, size_t size, const void *key, size_t n);

/* Also report whether any key starts with key[0..n), even on an exact miss. */
int clarus_pk_table_prefix(const clarus_pk_table *t, size_t size, const void *key, size_t n,
                           bool *prefix);

/* Field `col` of row `row`: its bytes and, in *len, how many. NULL for a
   missing cell or a FRONT or HEX key, which has no contiguous representation. */
const uint8_t *clarus_pk_table_cell(const clarus_pk_table *t, size_t size, uint32_t row,
                                    uint32_t col, size_t *len);

_Static_assert(sizeof(clarus_pk_lang) == 32, "clarus_pk_lang layout");
_Static_assert(sizeof(clarus_pk_phoneme) == 16, "clarus_pk_phoneme layout");
_Static_assert(sizeof(clarus_pk_sound) == 24, "clarus_pk_sound layout");
_Static_assert(sizeof(clarus_pk_presets) == 288, "clarus_pk_presets layout");
_Static_assert(sizeof(clarus_pk_setup) == 308, "clarus_pk_setup layout");
_Static_assert(sizeof(clarus_pk_code) == 32, "clarus_pk_code layout");
_Static_assert(sizeof(clarus_pk_char) == 12, "clarus_pk_char layout");
_Static_assert(sizeof(clarus_pk_col) == 16, "clarus_pk_col layout");

#endif /* CLARUS_PACK_SCHEMA_H */
