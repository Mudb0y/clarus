/*
 * tools/datac/datac.h -- what a back end of the data compiler implements, and what it may use.
 *
 * clarus-datac compiles the data files of one language into one pack (src/pack/pack.h). A data
 * file's "#: kind" line selects the back end that checks it and writes its section. A back end
 * is one source file, tools/datac/kind_<name>.c, that defines
 *
 *     const clarus_datac_kind clarus_datac_kind_<name> = { ... };
 *
 * and nothing else with external linkage. The build finds the file by its name and lists it for
 * the compiler's dispatch table (build.zig, datac_kinds.inc); nobody edits a list.
 *
 * What the compiler has done before a back end is called: read every file, checked its
 * provenance header (first line, the keys, one kind, one language, one origin, an origin allowed
 * for that kind and location, and a valid source/citation) and refused the run if any failed. A
 * back end never looks at provenance; it may read clarus_datac_file.origin where a rule of its own
 * depends on it.
 *
 * What a back end does: reads the lines of its files, reports everything wrong with them through
 * clarus_datac_error (file and line; the run then fails, and goes on so that one run reports as
 * much as it can), and hands over its sections with clarus_datac_emit. It is called once, with every
 * file of its kind, in the order the files were named: where a table has parts of different
 * origin it is several files of one kind, and merging them is the back end's work.
 *
 * Back ends run in the order of their phase, so that one may use what an earlier one made: the
 * language's facts, its alphabet, its inventory, its presets and its category numbers are kept
 * by the compiler and read through the functions below.
 *
 * docs/FORMATS.md documents the file formats.
 */
#ifndef CLARUS_DATAC_H
#define CLARUS_DATAC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pack/clm.h"
#include "pack/pack.h"
#include "pack/schema.h"

typedef struct clarus_datac clarus_datac;         /* one run of the compiler */

/* The closed list of provenance origins. */
typedef enum clarus_datac_origin {
    CLARUS_DO_LITERATURE = 0, CLARUS_DO_OPEN_DATA, CLARUS_DO_SPEC, CLARUS_DO_AUTHORED, CLARUS_DO_MEASURED,
    CLARUS_DO_READBACK, CLARUS_DO_OWN_OUTPUT, CLARUS_DO_N
} clarus_datac_origin;

/* One line of a file: its text without the line end, zero-terminated, and its number from 1. */
typedef struct clarus_datac_line {
    char  *text;            /* a back end may write in it (clarus_datac_split does)                  */
    size_t len;
    int    no;
} clarus_datac_line;

/* One "#: output" line of a measured model: summary statistics for the output. */
typedef struct clarus_datac_output {
    const char *name;
    const char *klass;      /* constant, tree, form or table                                      */
    long long   observations, contexts, entries;
    long long   unseen_n;   /* held-out evaluation count; -1 if omitted                           */
    bool        has_unseen; /* whether unseen_exact= was given                                    */
    long long   support;    /* N of ground=supportN (docs/FORMATS.md), -1 if not given            */
    int         line;
} clarus_datac_output;

/* Where a file lies on disk, which determines language tag matching and fixture pack status. */
typedef enum clarus_datac_place {
    CLARUS_DPL_OTHER = 0,      /* any other path: held to real-language provenance rules             */
    CLARUS_DPL_DATA,           /* .../lang/<tag>/data/<file>                                         */
    CLARUS_DPL_FIXTURE         /* .../tests/vectors/<module>/packs/<name>/<file>                     */
} clarus_datac_place;

typedef struct clarus_datac_file {
    struct clarus_datac_file *expected;  /* optional verification answers for this layout */
    const char *path;       /* as it was named to the compiler                                    */
    const char *base;       /* the path's last component                                          */
    const char *kind;       /* the first word of "#: kind"                                        */
    const char *kind_arg;   /* its second word (a table's or a model's name), or NULL             */
    const char *lang;       /* "#: lang": a tag, or "-"                                           */
    int         origin;     /* clarus_datac_origin                                                   */
    const char *source;     /* the rest of "#: source"                                            */
    int         place;      /* clarus_datac_place                                                    */
    bool        test_only;  /* synthetic fixture language ("zz") or located in a fixture pack     */
    const char *header;     /* the header as it stands in the file, every line with its '\n'      */
    char        sha256[65]; /* of the whole file, in hexadecimal                                  */
    /* Every line after the header, comment lines (a first character '#') and empty lines
       included: what is a comment is each kind's own matter. A dictionary file has none. */
    clarus_datac_line *line;
    int             nline;
    const clarus_datac_output *output;     /* the "#: output" lines                                  */
    int                     noutput;
} clarus_datac_file;

/* When a back end runs. A back end may read what the phases before its own have made. */
typedef enum clarus_datac_phase {
    CLARUS_DP_FACTS = 0,       /* language                                                           */
    CLARUS_DP_ALPHABET,        /* charset                                                            */
    CLARUS_DP_INVENTORY,       /* inventory                                                          */
    CLARUS_DP_ATTRIBUTES,      /* features, mouth: what is said of the inventory's sounds            */
    CLARUS_DP_TABLES,          /* presets, codes, table                                              */
    CLARUS_DP_SETUP,           /* setup: held to the presets                                         */
    CLARUS_DP_WORDS,           /* dict, lexicon, lts                                                 */
    CLARUS_DP_MODELS           /* model                                                              */
} clarus_datac_phase;

typedef struct clarus_datac_kind {
    const char *name;       /* the kind: what stands after "#: kind"                              */
    int         phase;      /* clarus_datac_phase                                                    */
    /* Checks and compiles the nfile (>= 1) files of this kind. Returns 0, or -1 if it reported
       an error (the count of reported errors is what fails the run, so the value is a
       convenience). */
    int (*compile)(clarus_datac *dc, clarus_datac_file *const *file, int nfile);
    /* Optional: prints to standard output what a pack holds of this kind, for
       `clarus-datac --dump PACK --as <name>[:ARG]`, as rows in the syntax of the kind's source
       file as far as that can be done, so that what was compiled can be read back and compared.
       arg is what stood after the colon (which table, which model), or NULL for all there is.
       Prints nothing if the pack holds nothing of the kind. */
    void (*dump)(const clarus_pack *p, const char *arg);
} clarus_datac_kind;

/* ---- reporting ------------------------------------------------------------------------------- */

/* "clarus-datac: PATH:LINE: message" on standard error, and the run fails. line 0 means the file as
   a whole; f NULL the run as a whole. */
void clarus_datac_error(clarus_datac *dc, const clarus_datac_file *f, int line, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 4, 5)))
#endif
    ;

/* How many errors have been reported so far. */
int clarus_datac_errors(const clarus_datac *dc);

/* ---- memory ---------------------------------------------------------------------------------- */

/* n zeroed bytes that live as long as the run. Never NULL: the compiler exits if memory runs
   out. */
void *clarus_datac_alloc(clarus_datac *dc, size_t n);
char *clarus_datac_strdup(clarus_datac *dc, const char *s);

/* ---- sections -------------------------------------------------------------------------------- */

/* Adds a section to the pack: `size` bytes that are copied, `count` elements for an array
   section and 0 otherwise, and what goes into clarus_pk_dirent.schema (CLARUS_PK_LAYOUT, or a layout
   version of the owner's own). A name longer than 23 characters or one emitted twice is an
   error. 0 or -1. */
int clarus_datac_emit(clarus_datac *dc, const char *name, const void *bytes, size_t size,
                   uint32_t count, uint32_t schema);

/* ---- lines and fields ------------------------------------------------------------------------ */

/* True for a line a tab-separated data file passes over: empty, or beginning with '#'. */
bool clarus_datac_skip(const clarus_datac_line *l);

/* Splits a line at its tabs, in place: field[0..n) point into the line. Returns n, or -1 if the
   line has more than max fields. An empty line has one empty field. */
int clarus_datac_split(char *text, char **field, int max);

/* Splits at runs of spaces and tabs, in place. Returns the number of words, or -1 if more than
   max. */
int clarus_datac_words(char *text, char **word, int max);

/* A whole number in decimal, or in hexadecimal after "0x", with an optional sign; nothing may
   follow it. True and *out if it lies in lo..hi. */
bool clarus_datac_int(const char *s, long long lo, long long hi, long long *out);

/* Undoes the escapes of a field: \\ \t \n \s (a space) and \xHH (any byte but 0). Writes at most
   cap - 1 bytes and a zero to out; returns the length, or -1 for a bad escape or a field that
   does not fit. */
int clarus_datac_unescape(const char *s, uint8_t *out, size_t cap);

/* ---- what earlier phases made ---------------------------------------------------------------- */

/* The language's facts, or NULL if no file of kind language was given. */
const clarus_pk_lang *clarus_datac_lang(const clarus_datac *dc);

/* The language's tag: what every file's "#: lang" says. */
const char *clarus_datac_tag(const clarus_datac *dc);

/* The language's alphabet, 256 entries, or NULL if no file of kind charset was given. */
const clarus_pk_char *clarus_datac_charset(const clarus_datac *dc);

/* The inventory. The phoneme of a symbol (its bytes, without apostrophes) and the sound of a
   name are their ids, or -1; "_" also names the pause. */
int clarus_datac_nphoneme(const clarus_datac *dc);
int clarus_datac_nsound(const clarus_datac *dc);
int clarus_datac_phoneme(const clarus_datac *dc, const uint8_t *sym, size_t n);
int clarus_datac_sound(const clarus_datac *dc, const uint8_t *name, size_t n);
const clarus_pk_phoneme *clarus_datac_phoneme_at(const clarus_datac *dc, int id);
const clarus_pk_sound *clarus_datac_sound_at(const clarus_datac *dc, int id);

/* The number the plan gives our category `name` of `column`: true and *number, or false. */
bool clarus_datac_code(const clarus_datac *dc, const char *column, const char *name, int32_t *number);

/* The language's presets, or NULL if no file of kind presets was given. */
const clarus_pk_presets *clarus_datac_presets(const clarus_datac *dc);

/* The feature lists this run compiles models against: the engine's own
   (src/model/feat_schema.c, linked into the compiler) unless --schema named a file. */
bool clarus_datac_schema(void *dc, int set, int index, clarus_clm_feat *out);

/* ---- rules more than one back end holds ------------------------------------------------------ */

/*
 * The citation of a hand-written pronunciation: a line of a file of kind dict or lexicon whose
 * origin is `authored` and which gives a pronunciation must end in a field "cite:<key>", the
 * key of the published source it was taken from. The back end of such a kind calls this for every
 * line that gives a pronunciation, with the line's last tab-separated field (NULL if the line has
 * none to spare). In a file of any other origin, or in a fixture pack, the field need not be
 * there. Wherever it is present, its key must be registered (notices/cite/<key>.txt) and the source
 * may not be in copyright.
 * 0, or -1 after reporting the line.
 */
int clarus_datac_need_cite(clarus_datac *dc, const clarus_datac_file *f, int line, const char *last_field);

#endif /* CLARUS_DATAC_H */
