/*
 * model/feat_schema.h -- the feature lists: which model inputs exist, by name.
 *
 * A feature set is an ordered list of features, each with a name, a kind, a vocabulary and a tier.
 * The lists are the contract between three parties, and so they live in a file of their own that
 * depends on nothing but base/base.h and pack/clm.h and is compiled twice:
 *   - into the engine, where model/feat.c computes each feature in the order listed here;
 *   - into the host tool clarus-datac (the Makefile's DATAC_SRCS), which compiles a model's text
 *     form: a model NAMES the features it reads, and the compiler binds each name to its position
 *     in the list of the same build and refuses a name the list does not have;
 *   - into tools/dev/clarus-feat, whose header row is these names.
 *
 * Because models bind features by name, the lists can grow without breaking anything: adding a
 * feature, anywhere in a list, invalidates no model file of any package. Removing a feature, or
 * changing its kind or vocabulary, breaks exactly the models that name it, at build time, with
 * the file and the feature named. A compiled model records the positions it read and a hash of
 * their names, kinds and vocabularies; clarus_clm_open recomputes that hash from the lists of the
 * library that opens it, so a pack compiled by another build (clarus_engine_cfg.pack_override) is
 * refused if a feature it reads has moved or changed, and accepted otherwise.
 *
 * Layer 4, self-contained (depends only on base/ and pack/clm.h for host tools).
 */
#ifndef CLARUS_FEAT_SCHEMA_H
#define CLARUS_FEAT_SCHEMA_H

#include "base/base.h"
#include "pack/clm.h"

enum { CLARUS_FEAT_MAX = 128 };    /* no feature set has more features than this */

typedef enum clarus_featset {
    CLARUS_FS_REALISE = 0,     /* per phone:    stage C                                            */
    CLARUS_FS_LOCAL,           /* per segment:  parameter targets and the transition piece         */
    CLARUS_FS_DUR,             /* per segment:  the pieces of the sound's own span                 */
    CLARUS_FS_PAUSE,           /* per pause segment                                                */
    CLARUS_FS_PITCH,           /* per syllable: pitch targets                                      */
    CLARUS_FS_N
} clarus_featset;

enum { CLARUS_FK_CAT = 0, CLARUS_FK_INT = 1 };

/* Vocabularies of categorical features. A model file's "vocab" lines name these. */
typedef enum clarus_feat_domain {
    CLARUS_FD_NONE = 0,
    CLARUS_FD_SOUND,           /* sound ids of the language, plus the edge of the stretch           */
    CLARUS_FD_PHONEME,         /* phoneme ids of the language, plus "none" and "inserted"            */
    CLARUS_FD_CLASS,           /* clarus_ph_class                                                       */
    CLARUS_FD_PLACE,           /* clarus_ph_place                                                       */
    CLARUS_FD_BOOL,
    CLARUS_FD_STRESS,          /* 0, 1, 2                                                            */
    CLARUS_FD_POS,             /* CLARUS_POS_*                                                          */
    CLARUS_FD_ONSET,           /* CLARUS_ONSET_*                                                        */
    CLARUS_FD_JUNCTURE,        /* what lies between two sounds: nothing, syllable, word, phrase, pause, edge */
    CLARUS_FD_CODE,            /* language code table entry (w_type, p_type, w_accent, ...)         */
    CLARUS_FD_PAUSE,           /* pause kind: none, boundary, annotation, voice                     */
    CLARUS_FD_CARRY,           /* clarus_carry (model/feat.h): before, on, one after, two or more after */
    CLARUS_FD_N
} clarus_feat_domain;

typedef struct clarus_featdef {
    const char *name;       /* stable; appears in model files and in clarus-feat's header row       */
    uint8_t     kind;       /* CLARUS_FK_CAT: a bounded category; CLARUS_FK_INT: an integer            */
    uint8_t     domain;     /* for a category: which vocabulary its values belong to (clarus_feat_domain) */
    uint8_t     tier;       /* 1..4 (model/feat.h)                                               */
} clarus_featdef;

/* The name a model file and clarus-feat use for a feature set ("realise", "local", "dur", "pause",
   "pitch"); NULL for a number that is not a set. */
const char *clarus_featset_name(int set);

/* Returns the vocabulary name ("sound", "phoneme", "class", "place", "bool", "stress", "pos",
   "onset", "juncture", "code", "pause", "carry"), or NULL if invalid. */
const char *clarus_feat_domain_name(int domain);

/* The features of a set, in order, and how many there are. */
const clarus_featdef *clarus_feat_schema(clarus_featset set, int *count);

/* The position of the feature of that name in the set, or -1. */
int clarus_feat_index(clarus_featset set, const char *name);

/* The lists as the model container asks for them (pack/clm.h, clarus_clm_schema): feature `index`
   of set `set`, or false if there is none. ctx is not used. This is what clarus_langdata_open is
   handed, in the engine and in every tool. */
bool clarus_feat_schema_at(void *ctx, int set, int index, clarus_clm_feat *out);

#endif /* CLARUS_FEAT_SCHEMA_H */
