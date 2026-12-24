/*
 * pack/pack.h -- compiled language data: one read-only block per language.
 *
 * Every data file of a language (lang/<tag>/data/) is validated and compiled by clarus-datac into
 * one pack embedded in the image as a const byte array (the library opens no data file at run
 * time). Tools and tests can supply an external pack buffer via clarus_core_cfg.pack_override
 * without relinking.
 *
 * Embedded headers select a family and optionally a shared directory
 * chunk. A standalone pack is one contiguous little-endian block:
 *
 *   header     magic "CLPK", format version, total size, section count, content hash
 *   directory  one clarus_pk_dirent per section
 *   sections   each 8-byte aligned; found by name
 *
 * Standard section names (layouts in pack/schema.h unless noted):
 *   "language"        clarus_pk_lang                  facts about the language
 *   "phonemes"        clarus_pk_phoneme[count]        the annotation alphabet
 *   "sounds"          clarus_pk_sound[count]          segment sounds, reply flags, mouth rows
 *   "presets"         clarus_pk_presets               reported, in-text and fresh voices
 *   "setup"           clarus_pk_setup[count]          per-voice synthesiser setups for presets
 *   "codes"           clarus_pk_code[count]           category names mapped to plan integer codes
 *   "charset"         clarus_pk_char[256]             the language's 8-bit alphabet
 *   "model/<name>"    a compiled model (pack/clm.h): realise, timing, pitch, targets, voice
 *   "dict/main|root|abbv"   carried dictionaries (text/dict.h, compiled by
 *                           tools/datac/kind_dict.c)
 *   "lexicon", "lts"        pronouncing lexicon and letter-to-sound rules (text/lex.h,
 *                           compiled by tools/datac/kind_lexicon.c and kind_lts.c)
 *   "table/<name>"    a language-private table its own code reads (clarus_pk_table); "table/ipa"
 *                     is read by the SSML module for phonetic-alphabet conversion (ssml/ssml.h)
 *   "manifest"        source file provenance headers, hashes, and third-party notice IDs
 *                     (notices/<name>.txt) required alongside distributed binaries
 *
 * The directory is in name order (bytewise) and the sections lie in the block in the same order,
 * each after the one before; the bytes between them are nought. docs/FORMATS.md has the layout in
 * full.
 *
 * clarus_pack_open checks the header and the directory only, so making an instance stays cheap
 * however large a language's data is; a pack is validated in full once, at build time, and
 * clarus_pack_verify is that full check for whoever takes a pack from a file.
 *
 * Layer 1.
 */
#ifndef CLARUS_PACK_H
#define CLARUS_PACK_H

#include "base/base.h"

#define CLARUS_PACK_MAGIC       "CLPK"
#define CLARUS_PACK_FORMAT      1u
#define CLARUS_PACK_FORMAT_POOL 0x504C4332u
#define CLARUS_PACK_FORMAT_DIRECTORY 0x504C4333u
#define CLARUS_PK_CACHE_MAX 64u
#define CLARUS_PACK_NAME_N      24

typedef struct clarus_pk_chunk {
    const uint8_t *data;            /* uncompressed pool (comp_size == 0) or compressed stream */
    uint32_t       comp_size;       /* compressed byte length; 0 means stored uncompressed     */
    uint32_t       raw_size;        /* uncompressed pool byte length (multiple of 8)           */
    uint32_t       filt_size;       /* CF01 or CF02 length; 0 if no filtering                  */
    uint8_t        lzma_prop;       /* flags | (pb << 4) | lc for clarus_lz_unpack             */
    uint32_t       tree_size;       /* last tree_size of comp_size bytes bypass the LZ coder   */
} clarus_pk_chunk;

typedef struct clarus_pk_bundle {
    uint32_t               nchunk;
    const clarus_pk_chunk *chunk;
} clarus_pk_bundle;

typedef struct clarus_pk_header {
    char     magic[4];              /* "CLPK"                                      */
    uint32_t format;                /* CLARUS_PACK_FORMAT                             */
    uint32_t total_size;            /* bytes, header included                      */
    uint32_t nsection;
    uint32_t content_hash;          /* FNV-1a over the directory (plus standalone data), a build
                                       check against truncation, not a security measure */
    uint32_t reserved[3];           /* embedded family and directory references, otherwise zero */
} clarus_pk_header;                    /* 32 bytes */

typedef struct clarus_pk_dirent {
    char     name[CLARUS_PACK_NAME_N]; /* zero-padded, at most 23 characters          */
    uint32_t offset;                /* from the start of the pack; multiple of 8   */
    uint32_t size;                  /* bytes                                       */
    uint32_t count;                 /* elements, for array sections; else 0        */
    uint32_t schema;                /* models: the hash over the features the model reads
                                       (clm.h, clarus_clm.bound); other sections: the layout version */
} clarus_pk_dirent;                    /* 40 bytes */

_Static_assert(sizeof(clarus_pk_header) == 32, "pack header layout");
_Static_assert(sizeof(clarus_pk_dirent) == 40, "pack directory layout");

/* A view of a pack. Plain value; holds no resources. */
typedef struct clarus_pack {
    const uint8_t       *base;
    size_t               size;
    const clarus_pk_dirent *dir;
    uint32_t             nsection;
} clarus_pack;

/*
 * Opens a view on n bytes at bytes (which must stay valid and unchanged while the view is used and
 * must be 8-byte aligned). Checks the magic, the format, that total_size == n and is a multiple of
 * 8, that the reserved words are nought, and that every directory entry lies inside the block.
 *
 * The empty pack is a pack like any other: the 32-byte header with nsection 0 and nothing after
 * it. It is what the build embeds for a language with no data file yet
 * (build.zig's emptyPack) and it opens without error; every clarus_pack_find on it answers
 * NULL. There is no shorter form: n below 32 is CLARUS_E_DATA, n == 0 included.
 *
 * Of the directory it checks that every name is 1 to 23 characters, zero-padded, and greater than
 * the name before it; that every offset is a multiple of 8 and not below the end of the section
 * before it (of the directory, for the first); and that every section ends inside the block.
 * After a failed open the view is empty: clarus_pack_find on it answers NULL.
 * 0, CLARUS_E_ARG (null, misaligned) or CLARUS_E_DATA.
 */
int clarus_pack_open(clarus_pack *p, const void *bytes, size_t n);

/* Frees the families of the bundle unpacked so far, which otherwise last as long as the process:
   for a library that is unloaded while its process goes on (a kernel module). Nothing opened over
   them may be in use, and nothing may open a pack while this runs. */
void clarus_pack_release(void);

/* The section with this exact name, or NULL. */
const clarus_pk_dirent *clarus_pack_find(const clarus_pack *p, const char *name);

/* The bytes of a section found with clarus_pack_find. */
static inline const void *clarus_pack_data(const clarus_pack *p, const clarus_pk_dirent *d)
{
    return p->base + d->offset;
}

/* Section i of the directory (0 <= i < nsection), for tools that list a pack. */
const clarus_pk_dirent *clarus_pack_at(const clarus_pack *p, uint32_t i);

/*
 * The whole of an opened pack, not only its header and directory: the content hash is that of
 * the bytes after the header, and every byte that belongs to no section is nought. It reads
 * every byte, so it is for tools, tests and a pack that came from a file
 * (clarus_core_cfg.pack_override), not for making an instance from embedded data.
 * 0, CLARUS_E_ARG or CLARUS_E_DATA.
 */
int clarus_pack_verify(const clarus_pack *p);

/* FNV-1a over n bytes: the pack's content hash, and the hash used for feature schemas. */
uint32_t clarus_pack_hash(const void *bytes, size_t n, uint32_t seed);
#define CLARUS_FNV_SEED 2166136261u

#endif /* CLARUS_PACK_H */
