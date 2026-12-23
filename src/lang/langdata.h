/*
 * lang/langdata.h -- one language's compiled data, opened.
 *
 * clarus_langdata is the typed view of a language's pack that the shared stages work from: the
 * inventory, the character table, the voices and the fitted models. It is a plain value made of
 * pointers into const data; opening one is cheap, it holds no resources, and any number of
 * instances may share one. Everything that defines how a language sounds is reached through it,
 * including any verified rule bytecode.
 *
 * Layer 3.
 */
#ifndef CLARUS_LANGDATA_H
#define CLARUS_LANGDATA_H

#include "base/base.h"
#include "pack/clm.h"
#include "pack/pack.h"
#include "pack/schema.h"
#ifdef CLARUS_RULE_VM
#include "pack/rule_vm.h"
#endif

/* The fitted models of a language, by the stage that evaluates them. */
typedef enum clarus_model_id {
    CLARUS_MODEL_REALISE = 0,  /* stage C: phonemes in context to segment sounds   */
    CLARUS_MODEL_TIMING,       /* stage D: transition, interior and pause pieces   */
    CLARUS_MODEL_PITCH,        /* stage E: pitch targets                           */
    CLARUS_MODEL_TARGETS,      /* stage F: the other 27 tracks                     */
    CLARUS_MODEL_VOICE,        /* voice settings to set-up and target adjustments  */
    CLARUS_MODEL_N
} clarus_model_id;

/* Section names: "model/realise", "model/timing", "model/pitch", "model/targets", "model/voice". */
extern const char *const clarus_model_name[CLARUS_MODEL_N];

typedef struct clarus_langdata {
    clarus_pack              pack;
    clarus_inventory         inv;                  /* facts, phonemes, sounds                         */
    const clarus_pk_presets *presets;              /* NULL if the pack has none                       */
    const clarus_pk_setup   *setup;   uint32_t nsetup;     /* the set-ups read back; NULL if none     */
    const clarus_pk_code    *code;    uint32_t ncode;      /* the plan's categories; NULL if none     */
    const clarus_pk_char    *charset;              /* 256 entries, or NULL                            */
    clarus_clm               model[CLARUS_MODEL_N];   /* model[i].blob == NULL if the pack lacks it      */
    bool                  has_model[CLARUS_MODEL_N];
    bool                  acoustic_donor; /* Borrow the base models without the dialect's delivery rules. */
    bool                  codes_sorted;   /* Strictly ordered by column, then name. */
    /* Optional binding by the target stage, valid only for this exact
       model. A sparse mask identifies tracks with voice adjustments. */
    uint32_t                 voice_tracks;
    const uint8_t           *ordered_targets;
    /* Timing output indices plus one. Zero means absent in this model. */
    const uint8_t           *bound_timing;
    uint8_t                  timing_output[21];
    /* Optional binding of the voice model's idle grid and remap forms. */
    const uint8_t           *bound_voice;
    const int32_t           *voice_idle;
    uint8_t                  voice_remap[5];
#ifdef CLARUS_RULE_VM
    clarus_seg_vm            segments;
#endif
} clarus_langdata;

/*
 * Opens the data in bytes[0..n) (a language's embedded pack, or an override from a file).
 * Checks the pack's header and directory, resolves the standard sections and opens each model
 * with the caller's feature lists (pack/clm.h clarus_clm_open; the caller passes clarus_feat_schema_at
 * of model/feat_schema.h), so a pack whose models read features this library does not have where
 * the pack expects them is refused here and nowhere later. schema may be NULL in tools that only
 * list a pack: no model is then checked against anything.
 *
 * A section that is absent is not an error: the corresponding member is NULL or false. The empty
 * pack opens with every member so. Whether a language can speak with what its pack holds is not
 * asked here: each stage answers for itself (its clarus_<stage>_ready), and the engine asks them all
 * when it is made (engine/engine.h, readiness). This is what lets a language be built before its
 * data exists.
 *
 * 0, CLARUS_E_ARG or CLARUS_E_DATA (a malformed pack, never an empty or incomplete one).
 */
int clarus_langdata_open(clarus_langdata *d, const void *bytes, size_t n, clarus_clm_schema schema, void *ctx);

/* The number the segment tool prints, in this language, for our category `name` of `column`
   ("p_type", "yes-no"). 0 and *number; CLARUS_E_DATA if the language's codes have no such row. */
int clarus_langdata_code(const clarus_langdata *d, const char *column, const char *name, int32_t *number);

/* Resolve a reader's phrase codes together. The keys have the exact field
   widths of codes.tsv in the pack. Each offset names an int32_t in dst. */
typedef struct clarus_code_field {
    char column[sizeof(((clarus_pk_code *)0)->column)];
    char name[sizeof(((clarus_pk_code *)0)->name)];
    uint16_t offset;
} clarus_code_field;

int clarus_langdata_codes(const clarus_langdata *d, const clarus_code_field *fields, size_t count,
                          void *dst, size_t size);

/* The phoneme id of an annotation symbol (bytes s[0..n), without apostrophes), or -1. */
int clarus_langdata_phoneme(const clarus_langdata *d, const uint8_t *s, size_t n);

/* The sound id of a sound name (at most four bytes), or -1. "_" names the pause. */
int clarus_langdata_sound(const clarus_langdata *d, const uint8_t *s, size_t n);

#endif /* CLARUS_LANGDATA_H */
