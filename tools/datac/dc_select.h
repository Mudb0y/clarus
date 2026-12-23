/* Host representation of ordered rules selecting a record or scalar value. */
#ifndef CLARUS_DC_SELECT_H
#define CLARUS_DC_SELECT_H

#include "dc_guard.h"

int dc_group_sound(const clarus_datac *dc, const char *name);

typedef struct dc_group {
    struct dc_group *next;
    const char *name;
    int n;
    int32_t *members;
    bool levels;
} dc_group;

enum { DC_MAX_POINTS = 12 };

typedef struct dc_action {
    int16_t values[3 * DC_MAX_POINTS]; /* A form and two operands per point. */
    int width;
    clarus_clm_tform *points;      /* Level timing in point order. */
    uint8_t start, end;
    clarus_clm_tform time;          /* One pitch point or one acoustic point. */
} dc_action;

/* Keep polarity separate from all fifteen bits of the predicate ID.
   The writer chooses an encoding once diagnostics are known. */
enum { DC_TEST_ID = CLM_EXT_ID, DC_NEGATE = CLM_EXT_SIGN };
enum { DC_UNSEEN, DC_UNIFORM, DC_MIXED };
typedef struct dc_clause {
    uint8_t n;
    uint8_t binding;              /* For a trace row, is its result constant across all regions? */
    uint16_t ops[CLM_STREAM];
    uint32_t result;
} dc_clause;

static inline unsigned dc_common_ops(const dc_clause *a, const dc_clause *b)
{
    unsigned n = 0;
    while (a && b && n < a->n && n < b->n && a->ops[n] == b->ops[n])
        n++;
    return n;
}

/* An earlier row can shadow a longer one. Its return must still
   close the innermost block, so repeat that last test in the next row. */
static inline unsigned dc_shared_tests(const dc_clause *a, const dc_clause *b)
{
    unsigned n = dc_common_ops(a, b);
    return n && n == a->n ? n - 1 : n;
}

/* Paired acoustic programs share a predicate dictionary. The first
   split rows select a frequency, the rest its time span. */
typedef struct dc_band {
    uint16_t split, levels, columns;
    uint32_t *records;
    dc_action *pairs;
} dc_band;

typedef struct dc_decline {
    struct dc_decline *next;
    const char *name;
    int line, start, end;
    unsigned id;
    bool used;
} dc_decline;

/* A single source line can apply a decline curve to a run of phrase
   lengths or syllable positions. Check the stated coordinates after
   the complete selector has established which inputs reach the line. */
typedef struct dc_decline_run {
    struct dc_decline_run *next;
    unsigned row;
    int lo, hi;
    bool lengths;
} dc_decline_run;

typedef struct dc_select {
    struct dc_select *next;
    struct dc_select *contour;      /* host-only source of H for tonal heights */
    int *contour_line;              /* one controlling line per base, zero for literal pairs */
    const dc_decline *curves;
    dc_decline_run *runs;
    dc_decline_point *decline;
    const clarus_datac_file *file;
    const char *name;
    int line;
    bool shaped, placement, timed, fused;
    dc_band *band;
    enum { DC_RECORD, DC_LENGTH, DC_SPLIT, DC_TARGET, DC_OWNER, DC_COUNT, DC_HEIGHT, DC_DURATION } result;
    int32_t units;                  /* ticks per ms for durations */
    int16_t level;
    clarus_datac *dc;
    struct {
        uint16_t terms, total, rules;
        uint8_t traces;
    } header;
    unsigned test_cap, rule_cap, program_bytes;
    dc_predicate *tests;
    uint16_t *test_index;            /* open addressing, ID + 1 in order of first use */
    dc_clause *rules, *traces;
    uint16_t *ref_test;
    int32_t *expected;                 /* indexed by diagnostic entry during verification */
    dc_action *actions;
    int *lines;
    dc_reference *ref;
    int nref, nentry, feature_set;
} dc_select;

static inline bool dc_ranked(const dc_select *s)
{
    return s->placement || s->result == DC_HEIGHT;
}

static inline bool dc_tagged(const dc_select *s)
{
    return dc_ranked(s) || s->band || s->timed || s->result == DC_DURATION;
}

const char *const *dc_adjustment_labels(const char *feature);
typedef struct dc_frequency dc_frequency;
bool dc_frequency_add(clarus_datac *dc, dc_frequency **list, char **w, int n);
bool dc_formant_level(dc_action *a, char *token, const dc_frequency *list);
bool dc_formant_alternate(dc_action *a, char *token, const dc_frequency *list, int part, bool reverse);
bool dc_band_span(dc_action *a, char *name);
enum dc_section_kind { DC_ADJUSTMENTS, DC_PAUSES, DC_TRANSITIONS, DC_PIECES, DC_OWNERSHIP, DC_COUNTS, DC_PLACEMENT, DC_HEIGHTS, DC_BANDS, DC_GLOTTAL, DC_FRICATION, DC_TILT, DC_EXCITATION, DC_RHYTHM };
enum { DC_LEVEL_COLUMNS = 6 };
typedef struct dc_timed_level dc_timed_level;
bool dc_time_form(clarus_datac *dc, const clarus_datac_file *f, int line, char *text, clarus_clm_tform *tf);
bool dc_timed_level_add(const dc_select *s, dc_timed_level **levels, char **w, int n, int count, bool db);
bool dc_timed_finish(dc_select *s);
bool dc_timed_action(dc_select **tracks, int count, unsigned row, int line,
                     const dc_timed_level *levels, char **w, int n, bool db);
const char *dc_rank_output(clarus_datac *dc, const char *role, char kind);
/* Tonal pairs occupy 15 bits. The compiler resolves bit 15 (contour)
   and the optional curve ID in the high 16 bits before emission.
   For curves only, bit 7 selects the coordinate rule until v10 is known. */
enum { DC_FROM_CONTOUR = 32768, DC_BY_ROLE = 128 };
bool dc_define_decline(clarus_datac *dc, dc_decline **list, char **w, int line);
unsigned dc_decline_value(const dc_decline *curve, int32_t syllable, int32_t length);
bool dc_height_action(const clarus_datac_file *f, char **words, int n, int columns, int j,
                      bool contour, dc_decline *curves, uint32_t *value);
typedef struct dc_span dc_span;
bool dc_define_span(clarus_datac *dc, dc_span **spans, char **words, int n);
bool dc_placement_action(dc_action *a, const dc_span *spans, char **words, int n);
void dc_explain_placement(int base, const clarus_clm_tform *form);
enum dc_section_kind dc_timing_section(const char *name);
int dc_parse_scalar(clarus_datac *dc, const clarus_datac_file *f, int first, int32_t unit, enum dc_section_kind section);
unsigned dc_select_test(dc_select *s, const dc_predicate *t, bool diagnostic);
bool dc_select_prepare(clarus_datac *dc, dc_select *s);
void dc_select_order(dc_select *s, const uint32_t *set_remap);
void dc_select_vector(clarus_datac *dc, const dc_select *s, const int32_t *v, int32_t *want, uint32_t *entry);
void dc_select_check(clarus_datac *dc, const dc_select *s, const clarus_clm *model, int output);

#endif
