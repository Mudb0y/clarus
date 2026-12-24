/*
 * tools/datac/datac_int.h -- internal declarations shared across the data compiler core files in
 * this directory. Back ends see tools/datac/datac.h and nothing of this.
 */
#ifndef CLARUS_DATAC_INT_H
#define CLARUS_DATAC_INT_H

#include <stdio.h>

#include "datac.h"
#include "model/feat_schema.h"

typedef struct dc_section {
    char     name[CLARUS_PACK_NAME_N];
    uint8_t *bytes;
    size_t   size;
    uint32_t count, schema;
} dc_section;

typedef struct dc_block { struct dc_block *next; } dc_block;

/* One feature of a list read from a --schema file. */
typedef struct dc_feat {
    char   *name;
    uint8_t kind, domain;
} dc_feat;

/* What the model back end remembers of a model's text, so that --explain can name the line an
   answer came from and take a feature's value as a symbol. */
typedef struct dc_sym {
    const char *name;
    int32_t     value;
} dc_sym;

typedef struct dc_dbg_use {
    const char   *name;
    int           set, pos;
    const dc_sym *sym;              /* the symbols of the feature's vocabulary, or NULL */
    int           nsym;
} dc_dbg_use;

typedef struct dc_decline_point {
    int line;
    int32_t syllable, length;
    bool by_role;
} dc_decline_point;

typedef struct dc_dbg_out {
    const char *name;
    const char *source;             /* a separate rule file, if present */
    int        *entry_line;         /* the line of each entry (a leaf; a table's row) */
    int         nentry;
    int        *node_line;          /* a tree: the line of each node, in the tree's own order */
    int        *contour_line;       /* an optional second source line for a tonal height */
    dc_decline_point *decline;      /* source and phrase position for an interpolated base */
    int         nnode;
} dc_dbg_out;

typedef struct dc_dbg_model {
    struct dc_dbg_model  *next;
    const char           *section;  /* "model/<name>" */
    const clarus_datac_file *file;
    dc_dbg_use           *use;
    int                   nuse;
    dc_dbg_out           *out;      /* by output number */
    int                   nout;
} dc_dbg_model;

/* A cited source as its registry entry describes it (notices/cite/<key>.txt). */
enum { DC_CITE_MISSING = 0, DC_CITE_PUBLIC, DC_CITE_OPEN, DC_CITE_COPYRIGHT, DC_CITE_BAD };

typedef struct dc_cite {
    struct dc_cite *next;
    const char     *key;
    int             status;         /* DC_CITE_* */
} dc_cite;

typedef struct dc_setting {
    const clarus_datac_file *file;
    const char *name;
    int line, unit;
    int32_t value;
    struct dc_guard *guard;
} dc_setting;

typedef struct dc_settings {
    dc_setting *items;
    int count;
} dc_settings;

struct clarus_datac {
    int              nerror;
    dc_block        *blocks;
    clarus_datac_file **file;
    int              nfile;
    const char      *tag;           /* the language of the run; "-" until a file names one */
    const char      *root;          /* where notices/ is looked for */
    dc_section      *section;
    int              nsection, capsection;
    dc_cite         *cite;          /* every source looked up so far */
    const char     **notice;        /* the notices the data depends on, each once */
    int              nnotice, capnotice;

    /* What the early phases make and the later ones read. */
    clarus_pk_lang      lang;
    bool             has_lang;
    clarus_pk_char      charset[256];
    bool             has_charset;
    clarus_pk_phoneme  *phoneme;
    int              nphoneme;
    clarus_pk_sound    *sound;
    int              nsound;
    bool             has_inventory, has_features;
    struct dc_group *sound_groups;
    clarus_pk_code     *code;
    int              ncode;
    clarus_pk_presets   presets;
    bool             has_presets;

    /* The feature lists of a --schema file, in place of the engine's own. */
    bool             schema_file;
    bool             procedural;
    bool             fuse_rules;
    bool             check;
    bool             preview;      /* Source evaluation only. Report shadowed clauses as warnings. */
    const char      *coverage;     /* Track and input feature for the proof report. */
    bool             coverage_found;
    bool             symbols;
    dc_settings      duration, pitch;
    const clarus_datac_file *accents;
    const clarus_datac_file *segment_cases;
    struct dc_select *adjustments, *timing_programs, *pitch_programs;
    dc_feat         *feat[CLARUS_FS_N];
    int              nfeat[CLARUS_FS_N];

    dc_dbg_model    *dbg;           /* one for each model compiled */
    struct segment_debug *segment_lines;
    struct voice_rules *voice;
};

/* ---- dc_util.c ------------------------------------------------------------------------------- */

int dc_explain_segments(clarus_datac *dc, const clarus_pack *pack, char *const *assign, int nassign);
void dc_explain_pitch(const char *output, int32_t value);
void dc_explain_voice(const clarus_datac *dc, const char *output, const int32_t *args);
int dc_check_segments(clarus_datac *dc, bool check);
int dc_compile_models(clarus_datac *dc, clarus_datac_file *const *file, int nfile);
unsigned dc_row_result(uint8_t buf[5], int32_t value);
bool dc_procedural_segments(clarus_datac *dc, const clarus_clm *model);
void dc_init(clarus_datac *dc);
void dc_free(clarus_datac *dc);
void *dc_grow(void *p, size_t n);                   /* realloc that exits when memory runs out */

/* Reads a whole file into fresh memory (free it); NULL and a message if it cannot be read. */
uint8_t *dc_slurp(const char *path, size_t *size);

/* Reads a data file and checks its provenance header. NULL if it could not be read at all. */
clarus_datac_file *dc_read_file(clarus_datac *dc, const char *path);

/* The registry entry of a cited source: DC_CITE_*. An open-licence source's notice joins the
   notices of the run. */
int dc_cite_status(clarus_datac *dc, const char *key);
/* Holds a citation's key to the registry, for a file of `kind`: reports and answers false if the
   key is not a key, is not registered, or is in copyright where a pronunciation is taken. */
bool dc_cite_check(clarus_datac *dc, const clarus_datac_file *f, int line, const char *key, size_t n,
                   const char *kind);
/* Adds a notice to those the run's data depends on. */
void dc_notice_add(clarus_datac *dc, const char *name);
/* True if ROOT/<a>/<b><ext> can be opened (a file) or, with ext NULL, entered (a directory). */
bool dc_root_has(const clarus_datac *dc, const char *a, const char *b, const char *ext);

/* Reads the feature lists of a --schema file. 0 or -1. */
int dc_load_schema(clarus_datac *dc, const char *path);

/* The position of feature `name` in set `set` of the lists in force, or -1. */
int dc_feat_find(clarus_datac *dc, int set, const char *name);
/* The number of the feature set called `name`, or -1. */
int dc_set_find(const char *name);

const char *dc_origin_name(int origin);
const char *dc_domain_name(int domain);             /* clarus_feat_domain; NULL if none */
int dc_domain_find(const char *name);

/* Each arm of a "when ... or ... -> ..." line is an ordinary rule at
   the original source location. Advance to the next line when next is 0. */
typedef struct {
    char **words;
    int next, arrow, count;
} dc_alternatives;
int dc_rule_words(clarus_datac *dc, dc_alternatives *arms, char *line, char **w, int max);

/* Names of the enumerations of pack/schema.h, as the data files write them; each list ends in
   NULL, and dc_name_find answers the place of a name in one, or -1. */
bool dc_sound_filter(const char *token, uint32_t *mask, uint32_t *value);
extern const char *const dc_class_name[];           /* clarus_ph_class */
extern const char *const dc_place_name[];           /* clarus_ph_place */
extern const char *const dc_charclass_name[];       /* clarus_char_class */
int dc_name_find(const char *const *list, const char *name);

/* The eight voice parameters in the published order: the top of each one's range (which begins
   at 0), and what a message calls it. */
extern const int16_t dc_voice_max[8];
extern const char *const dc_voice_name[8];

/* The 62 frame positions by name (seam/frame.h), and whether a track drives one. */
const char *dc_frame_name(int pos);
int dc_frame_find(const char *name);
bool dc_frame_driven(int pos);

/* Prints a string with the escapes clarus_datac_unescape undoes. */
void dc_print_escaped(FILE *out, const char *s, size_t n);

/* SHA-256 of n bytes, as 64 hexadecimal digits and a zero. */
void dc_sha256(const void *bytes, size_t n, char hex[65]);

/* ---- datac.c --------------------------------------------------------------------------------- */

int dc_kind_count(void);
const clarus_datac_kind *dc_kind_at(int i);
const clarus_datac_kind *dc_kind_find(const char *name);

/* Reads and compiles the files; the sections are then in dc. 0, or -1 if anything was reported. */
int dc_compile(clarus_datac *dc, char *const *path, int npath);
/* The pack of the sections in dc: fresh memory (free it), 8-byte aligned. */
uint8_t *dc_pack_build(clarus_datac *dc, size_t *size);
const dc_section *dc_section_find(const clarus_datac *dc, const char *name);

/* ---- dc_dump.c ------------------------------------------------------------------------------- */

/* Reads a pack from a file into aligned memory (free *mem) and opens and verifies it. 0 or -1
   after a message. */
int dc_pack_load(const char *path, clarus_pack *p, uint8_t **mem);
/* --dump PACK [--as KIND[:NAME]]: the directory, the manifest and the state of every model; or
   what the pack holds of one kind, by that kind's own listing. 0 or -1. */
int dc_dump(clarus_datac *dc, const char *path, const char *as);
int dc_audit_rules(const char *path);
int dc_compare_rules(const clarus_datac *dc, const char *path);

/* ---- dc_explain.c ---------------------------------------------------------------------------- */

/* --list-groups: print the resolved inventory names before source metadata is discarded. */
int dc_list_groups(const clarus_datac *dc);

/* --explain MODEL/OUTPUT NAME=VALUE ...: which entry of the model answers, and by which tests.
   The model is section "model/MODEL" of p. 0 or -1 after a message. */
struct clm_hdr;
bool dc_set_test(const struct clm_hdr *h, unsigned set, int32_t v);
int dc_explain(clarus_datac *dc, const clarus_pack *p, const char *what, char *const *assign, int nassign);
/* --eval MODEL: answers the queries on standard input, a line each, on standard output. */
int dc_eval(clarus_datac *dc, const clarus_pack *p, const char *model);

/* ---- dc_lzma.c ------------------------------------------------------------------------------- */

/* Encodes raw[0..raw_len) into a standard raw LZMA1 stream readable by clarus_lzma_decode[_ex].
   Allocates *out (free it). 0 or -1. */
int dc_lzma_encode(const uint8_t *raw, size_t raw_len, uint8_t **out, size_t *out_len);
int dc_lzma_encode_ex(const uint8_t *raw, size_t raw_len, unsigned lc, unsigned pb,
                      uint8_t **out, size_t *out_len);
/* With properties, try the word encoding of the same LZ parse and
   return the selected format for clarus_lz_unpack. */
int dc_lz_pack(const uint8_t *raw, size_t raw_len, unsigned lc, unsigned pb,
               uint8_t **out, size_t *out_len, uint8_t *properties);

/* ---- dc_filter.c ----------------------------------------------------------------------------- */

typedef struct dc_pool_ent {
    uint32_t offset;
    uint32_t size;
    uint32_t hash;
    char     sha[65];
    const char *tag, *name;
    /* Optional verified section payload, owned by the bundle builder. */
    uint8_t *encoded;
    size_t encoded_size;
} dc_pool_ent;

/* Smaller in-memory representation for an embedded table. Returns an
   owned buffer and sets *bytes, or NULL to keep the standalone layout. */
uint8_t *dc_compact_lexicon(const uint8_t *data, uint32_t *bytes,
                             uint8_t **encoded, size_t *encoded_size);
uint8_t *dc_compact_hex(const uint8_t *data, uint32_t *bytes);
uint8_t *dc_compact_table(const uint8_t *data, uint32_t *bytes);
uint8_t *dc_compact_dictionary(const uint8_t *data, uint32_t *bytes, bool readings,
                                uint8_t **encoded, size_t *encoded_size);

/* Encodes a family pool as CF01 and optional rANS streams. Verifies both with the runtime
   decoder. Returns 1 if filtered (free *out and *tree_out), 0 if nothing was filtered,
   or -1 on internal error. */
int dc_filter_chunk(const uint8_t *pool, size_t pool_len, const dc_pool_ent *sections, uint32_t nsec,
                    uint8_t **out, size_t *out_len, uint8_t **tree_out, size_t *tree_len,
                    size_t *weight_len, FILE *report, bool procedural);
size_t dc_try_spellings(const uint8_t *data, size_t len, uint8_t **comp, size_t *comp_len,
                        uint8_t *properties);

/* ---- dc_bundle.c ----------------------------------------------------------------------------- */

/* --bundle -o OUT.c [TAG=PACK.pack ...]: deduplicates identical sections across packs into one
   shared embedded pool and emits clarus_pack_<TAG> stubs plus clarus_pack_bundle. 0 or -1. */
int dc_bundle(const char *out_path, char *const *spec, int nspec, FILE *report, bool procedural);

#endif /* CLARUS_DATAC_INT_H */
