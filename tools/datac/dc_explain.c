/*
 * tools/datac/dc_explain.c -- asking a compiled model: `clarus-datac --explain` and `--eval`.
 *
 * --explain MODEL/OUTPUT NAME=VALUE ... answers which entry of the model gave a value and by
 * which tests it was reached. The answer comes from the engine's evaluator (src/pack/clm.c is
 * compiled into this program); the walk printed beside it is reconstructed from the model's tables
 * and verified against the evaluator. A model compiled in the same run from its text is explained
 * with source line numbers and symbolic vocabulary names. A compiled pack also knows
 * the names of its inventory sounds and phonemes.
 *
 * --eval MODEL answers one query per line from standard input in machine-readable form
 * (see docs/FORMATS.md).
 */
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"
#include "dc_accent.h"
#include "dc_select.h"
#include "model/feat.h"
#include "model/voice.h"
#include "utt/utt.h"
#include "pack/clm_int.h"

#define TABP(h, t, type) ((const type *)(const void *)((const uint8_t *)(h) + (h)->tab[t].off))

/* Group membership is resolved at compile time. The pack retains
   the resulting predicates but no longer needs the source names. */
int dc_list_groups(const clarus_datac *dc)
{
    if (!dc->sound_groups) {
        fputs("clarus-datac: no shared sound groups defined\n", stderr);
        return -1;
    }
    for (const dc_group *g = dc->sound_groups; g; g = g->next) {
        fputs(g->name, stdout);
        for (int j = 0; j < g->n; j++) {
            int k = g->members[j];
            const char *name = k == CLARUS_SOUND_PAUSE ? "pause" : dc->sound[k].name;
            putchar('\t');
            dc_print_escaped(stdout, name, strlen(name));
        }
        putchar('\n');
    }
    return fflush(stdout) == 0 && !ferror(stdout) ? 0 : -1;
}

typedef struct asked {
    clarus_datac          *dc;
    const clarus_pack     *pack;
    clarus_clm             e;
    const clm_hdr      *h;
    const dc_dbg_model *dbg;            /* NULL for a model read from a pack */
    char                section[CLARUS_PACK_NAME_N + 8];
} asked;

static int open_model(clarus_datac *dc, const clarus_pack *p, const char *name, asked *a)
{
    const clarus_pk_dirent *d;
    int rc;

    memset(a, 0, sizeof *a);
    a->dc = dc;
    a->pack = p;
    if (strlen(name) > CLARUS_PACK_NAME_N - 1 - 6) {
        fprintf(stderr, "clarus-datac: '%s' cannot name a model\n", name);
        return -1;
    }
    snprintf(a->section, sizeof a->section, "model/%s", name);
    d = clarus_pack_find(p, a->section);
    if (d == NULL) {
        fprintf(stderr, "clarus-datac: the pack has no section '%s'\n", a->section);
        return -1;
    }
    rc = clarus_clm_open(&a->e, clarus_pack_data(p, d), d->size, clarus_datac_schema, dc);
    if (rc != CLARUS_E_OK) {
        fprintf(stderr, "clarus-datac: %s: %s (%s)\n", a->section,
                clarus_clm_open(&a->e, clarus_pack_data(p, d), d->size, NULL, NULL) == CLARUS_E_OK
                    ? "the model does not bind to the feature lists in force (--dump says which feature)"
                    : "a malformed model", clarus_err_name(rc));
        return -1;
    }
    a->h = (const clm_hdr *)(const void *)a->e.blob;
    for (const dc_dbg_model *g = dc->dbg; g != NULL; g = g->next)
        if (strcmp(g->section, a->section) == 0)
            a->dbg = g;
    return 0;
}

/* The feature of set `set` called `name`, as the model reads it: its position, or -1. *use
   receives its place in the model's list. */
static int feature_pos(const asked *a, int set, const char *name, int *use)
{
    clarus_clm_feat f;
    int s, pos;

    for (int i = 0; clarus_clm_uses(&a->e, i, &s, &pos, &f); i++)
        if (s == set && strcmp(f.name, name) == 0) {
            *use = i;
            return pos;
        }
    return -1;
}

/* A pack has no debug vocabulary. Its optional inventory still gives
   the symbols in ID order. Bound every read by the fixed field width. */
static bool inventory_value(const asked *a, int use, const char *s, int32_t *out)
{
    clarus_clm_feat f;
    if (!clarus_clm_uses(&a->e, use, NULL, NULL, &f) ||
        (f.domain != CLARUS_FD_SOUND && f.domain != CLARUS_FD_PHONEME))
        return false;
    bool sound = f.domain == CLARUS_FD_SOUND;
    const clarus_pk_dirent *d = clarus_pack_find(a->pack, sound ? "sounds" : "phonemes");
    size_t stride = sound ? sizeof(clarus_pk_sound) : sizeof(clarus_pk_phoneme);
    uint8_t name[64];
    int n = clarus_datac_unescape(s, name, sizeof name);
    if (!d || d->count > 0xfffeu || d->size != d->count * stride || n <= 0 ||
        (size_t)n >= (sound ? sizeof(((clarus_pk_sound *)0)->name) : sizeof(((clarus_pk_phoneme *)0)->sym)))
        return false;
    const uint8_t *base = clarus_pack_data(a->pack, d);
    for (uint32_t i = 0; i < d->count; i++) {
        const char *symbol = sound ? ((const clarus_pk_sound *)(const void *)base)[i].name :
                                     ((const clarus_pk_phoneme *)(const void *)base)[i].sym;
        if (!memcmp(name, symbol, (size_t)n + 1)) {
            *out = (int32_t)i;
            return true;
        }
    }
    return false;
}

/* Preserve numeric IDs in pack queries, even if a symbol is a digit. */
static bool value_of(const asked *a, int use, const char *s, int32_t *out)
{
    long long v;

    if (a->dbg != NULL && use >= 0 && use < a->dbg->nuse) {
        uint8_t name[64];

        if (clarus_datac_unescape(s, name, sizeof name) > 0)
            for (int i = 0; i < a->dbg->use[use].nsym; i++)
                if (strcmp(a->dbg->use[use].sym[i].name, (const char *)name) == 0) {
                    *out = a->dbg->use[use].sym[i].value;
                    return true;
                }
    }
    if (clarus_datac_int(s, INT32_MIN, INT32_MAX, &v)) {
        *out = (int32_t)v;
        return true;
    }
    if (use < 0 || (!a->dbg && !a->dc->symbols))
        return false;
    if (!a->dbg && inventory_value(a, use, s, out))
        return true;
    /* Local names win over the portable spellings used in voice rules. */
    clarus_clm_feat f;
    if (!clarus_clm_uses(&a->e, use, NULL, NULL, &f))
        return false;
    if (f.domain == CLARUS_FD_SOUND && !strcmp(s, "pause"))
        *out = CLARUS_SOUND_PAUSE;
    else if (f.domain == CLARUS_FD_SOUND && !strcmp(s, "notyet"))
        *out = CLARUS_FEAT_NOTYET;
    else if (f.domain == CLARUS_FD_PHONEME && !strcmp(s, "inserted"))
        *out = CLARUS_OF_INSERTED;
    else if ((f.domain == CLARUS_FD_SOUND || f.domain == CLARUS_FD_PHONEME ||
              f.domain == CLARUS_FD_STRESS || f.domain == CLARUS_FD_CLASS) &&
             !strcmp(s, "edge"))
        *out = CLARUS_FEAT_EDGE;
    else
        return false;
    return true;
}

/* Reads NAME=VALUE ... into a feature vector (trees, keyed tables) or $N=VALUE ... into a
   form's inputs. On failure writes why into why[0..cap). */
static bool read_inputs(const asked *a, const clm_out *o, char *const *word, int n, int32_t *feat,
                        int32_t *args, char *why, size_t cap)
{
    bool given[CLARUS_CLM_ARGS_MAX] = { false };
    int ngiven = 0;

    for (int i = 0; i < n; i++) {
        char *eq = strchr(word[i], '=');
        int use = -1;

        if (eq == NULL) {
            snprintf(why, cap, "'%s' is not NAME=VALUE", word[i]);
            return false;
        }
        *eq = '\0';
        if (o->type == CLM_O_FORM) {
            long long k;

            if (word[i][0] != '$' || !clarus_datac_int(word[i] + 1, 0, (long long)o->c - 1, &k) || given[k] ||
                !value_of(a, -1, eq + 1, &args[k])) {
                snprintf(why, cap, "the inputs of a form are $0 to $%d, each once, as $N=NUMBER", (int)o->c - 1);
                return false;
            }
            given[k] = true;
            ngiven++;
        } else {
            int pos = o->set != CLM_NO_SET ? feature_pos(a, o->set, word[i], &use) : -1;

            if (pos < 0) {
                snprintf(why, cap, "the model reads no feature '%s' for this output", word[i]);
                return false;
            }
            if (!value_of(a, use, eq + 1, &feat[pos])) {
                snprintf(why, cap, "'%s' is not a value of feature '%s'", eq + 1, word[i]);
                return false;
            }
        }
    }
    if (o->type == CLM_O_FORM && ngiven != (int)o->c) {
        snprintf(why, cap, "the form has %d inputs and %d were given", (int)o->c, ngiven);
        return false;
    }
    return true;
}

/* ---- --explain ------------------------------------------------------------------------------- */

static const char *feature_name(const asked *a, int set, int pos)
{
    clarus_clm_feat f;
    int s, p;

    for (int i = 0; clarus_clm_uses(&a->e, i, &s, &p, &f); i++)
        if (s == set && p == pos)
            return f.name;
    return "?";
}

/* Where an entry or a node of output `out` stands in the model's text: "FILE:LINE", or "". */
static const char *where(const asked *a, int out, bool node, uint32_t index, char *buf, size_t cap)
{
    const dc_dbg_out *x = a->dbg != NULL && out < a->dbg->nout ? &a->dbg->out[out] : NULL;
    int line = 0;

    buf[0] = '\0';
    if (x != NULL && node && (int)index < x->nnode)
        line = x->node_line[index];
    if (x != NULL && !node && (int)index < x->nentry)
        line = x->entry_line[index];
    if (line > 0)
        snprintf(buf, cap, "%s:%d", x->source ? x->source : a->dbg->file->path, line);
    return buf;
}

bool dc_set_test(const clm_hdr *h, unsigned set, int32_t v)
{
    if (clm_mask_format(h->format))
        return clm_set_member(h, set, v);
    const clm_set_v2 *s = TABP(h, CLM_T_SET, clm_set_v2) + set;
    const uint32_t *words = TABP(h, CLM_T_BITS, uint32_t) + s->bits;

    if (v >= 0 && (uint32_t)v < s->nbits)
        return (words[(uint32_t)v / 32] >> ((uint32_t)v % 32)) & 1u;
    words += (s->nbits + 31u) / 32u;
    for (unsigned j = 0; j < s->nloose; j++)
        if ((int32_t)words[j] == v)
            return true;
    return false;
}

static bool show_test(const asked *a, const clm_out *o, const int32_t *feat, const clm_guard *t,
                      bool diagnostic, bool negate)
{
    const char *name = feature_name(a, o->set, t->feat);
    int32_t v = feat[t->feat], arg = t->op == CLM_G_HIGH_LT ? t->arg : (int16_t)t->arg;
    bool hit;

    printf("  %s%s = %d", diagnostic ? "diagnostic only, " : "", name, (int)v);
    if (t->op == CLM_N_IN) {
        int use;
        hit = dc_set_test(a->h, t->arg, v);
        const char *const *labels = dc_adjustment_labels(name);
        bool shown = false;
        printf("%s", negate ? " not in" : " in");
        if (labels) {
            if (dc_set_test(a->h, t->arg, CLARUS_FEAT_EDGE)) {
                printf(" edge");
                shown = true;
            }
            for (int k = 0; labels[k]; k++)
                if (dc_set_test(a->h, t->arg, k)) {
                    printf(" %s", labels[k]);
                    shown = true;
                }
        } else if (a->dbg && feature_pos(a, o->set, name, &use) >= 0 && a->dbg->use[use].nsym) {
            const dc_dbg_use *u = &a->dbg->use[use];
            for (int k = 0; k < u->nsym; k++)
                if (dc_set_test(a->h, t->arg, u->sym[k].value)) {
                    putchar(' ');
                    dc_print_escaped(stdout, u->sym[k].name, strlen(u->sym[k].name));
                    shown = true;
                }
        }
        if (!shown)
            printf(" set %u", t->arg);
    } else {
        hit = clm_compare(t, v);
        const char *op = t->op == CLM_N_LT || t->op == CLM_G_HIGH_LT ? (negate ? ">=" : "<") :
                         ((t->op == CLM_N_EQ) != negate ? "==" : "!=");
        printf(" %s %d", op, (int)arg);
    }
    hit = hit != negate;
    printf(" (%s)\n", hit ? "yes" : "no");
    return hit;
}

/* Independently scan the ordered rows, with no block index. Only
   the active conditions can affect a particular answer. */
static int explain_rows(const asked *a, int out, const clm_out *o, const int32_t *feat, uint32_t entry)
{
    bool packed = clm_bit_rows(a->h->format);
    uint32_t pos = packed ? o->a & CLM_BIT_OFFSET : o->a;
    uint32_t first = packed ? (o->b + (o->a >> 24)) / 2u : 0;
    unsigned depth = 0, matched = 0;
    bool imported = o->source == CLM_SOURCE_IMPORTED;
    for (uint32_t row = 0, token = 0; row < o->c; token++) {
        uint8_t op;
        uint16_t f;
        int32_t arg;
        if (!clm_read_row(a->h, o->b + token, first + row, &pos, &op, &f, &arg))
            return -1;
        /* Preserve the original line numbers for a text import. */
        if (imported && matched == depth) {
            char at[1024];
            if (where(a, out, true, token, at, sizeof at)[0])
                printf("  %s", at);
            else
                printf("  node %u", token);
        }
        if (op == CLM_N_LEAF) {
            if (matched == depth) {
                if (!imported)
                    printf("  row %u", row);
                printf("%s= %s%d\n", imported ? "  " : " ", o->type == CLM_O_ROWS_REC ? "record " : "", (int)arg);
                return row == entry ? 0 : -1;
            }
            row++;
            depth--;
            continue;
        }
        if (depth++ != matched)
            continue;
        int32_t v = feat[f];
        bool hit = op == CLM_N_IN ? dc_set_test(a->h, (unsigned)arg, v) : op == CLM_N_LT ? v < arg : v == arg;
        const char *name = feature_name(a, o->set, f);
        if (imported)
            printf("  ? %s %s %d  (%s = %d: %s)\n", name, op == CLM_N_IN ? "in set" : op == CLM_N_LT ? "<" : "is",
                   (int)arg, name, (int)v, hit ? "yes" : "no");
        else
            printf("  %s = %d %s %d (%s)\n", name, (int)v,
                   op == CLM_N_IN ? "in set" : op == CLM_N_LT ? "<" : "==", (int)arg, hit ? "yes" : "no");
        matched += hit;
    }
    return -1;
}

/* Walk the same bytes independently. For a long program show only
   the conditions that selected the winning source line. */
static bool explain_clauses(const asked *a, const clm_select *p, const int32_t *feat, const clm_out *o,
                            unsigned *row, unsigned *span_row, unsigned *trace, uint32_t *result)
{
    unsigned rules = clm_rule_count(p), total = clm_test_count(p);
    const uint8_t *code = clm_clauses(p);
    uint32_t at = 0, size = (o->b - clm_header_words(p) - total) * 4u;
    /* Rebuild the complete condition list to show the author every
       predicate, even if the VM reused its earlier result. */
    uint16_t ops[CLM_STREAM];
    bool chosen = false, wide = clm_wide(p);
    uint32_t ends[CLM_STREAM], length = 0;
    unsigned depth = 0;
    const uint32_t *band = o->type == CLM_O_BAND ? (const uint32_t *)(const void *)code : NULL;
    unsigned split = band ? clm_band_rules(band) : 0;
    uint32_t level = 0;
    if (band)
        at = clm_band_words(band) * 4u;
    if (clm_blocks(o->type) && !clm_read_uleb(code, size, &at, &length))
        return false;
    unsigned drop = 0;
    for (unsigned j = 0; j < rules + o->c; j++) {
        unsigned n;
        uint32_t id = 0;
        if (band && j == split) {
            if (!chosen || !clm_read_uleb(code, size, &at, &length))
                return false;
            chosen = false;
            depth = 0;
            level = *result;
        }
        if (clm_blocks(o->type) && j < rules) {
            /* Walk even the skipped blocks to recover source row numbers. */
            while (depth && at == ends[depth - 1])
                depth--;
            for (;;) {
                uint32_t span;
                if (!clm_read_uleb(code, size, &at, &id))
                    return false;
                if (clm_block_result(o->type, &id))
                    break;
                if (depth >= CLM_STREAM || !clm_read_uleb(code, size, &at, &span))
                    return false;
                ops[depth] = (uint16_t)((id >> 1) | ((id & 1) ? DC_NEGATE : 0));
                ends[depth++] = at + span;
            }
            n = depth;
        } else if (clm_tagged_blocks(o->type)) {
            if (j + 1 == rules + o->c) {
                n = 0;   /* implicit final clause */
            } else {
                while (!drop) {
                    unsigned test;
                    if (depth >= CLM_STREAM || !clm_trace_step(code, size, &at, &test, &drop))
                        return false;
                    ops[depth++] = (uint16_t)test;
                }
                n = depth--;
                drop--;
            }
        } else {
            unsigned tag = code[at++], prefix = clm_clause_prefix(tag);
            unsigned suffix = clm_clause_suffix(tag);
            n = prefix + suffix;
            const uint8_t *signs = code + at;
            if (wide && j < rules)
                at += (suffix + 7u) / 8u;
            for (unsigned k = 0; k < suffix; k++) {
                if (!p->rules) {
                    ops[prefix + k] = (uint16_t)(code[at + 2 * k] | ((unsigned)code[at + 2 * k + 1] << 8));
                    continue;
                }
                unsigned op = code[at + k];
                bool neg = wide ? j < rules && (signs[k / 8] & (1u << (k & 7))) :
                                  (op & CLM_STREAM) != 0;
                ops[prefix + k] = (uint16_t)((wide ? op : op & CLM_TEST_ID) | (neg ? DC_NEGATE : 0));
            }
            at += p->rules ? suffix : 2 * suffix;
            if (j < rules && !clm_read_uleb(code, size, &at, &id))
                return false;
        }
        if (chosen && j < rules)
            continue;
        unsigned k;
        for (k = 0; k < n; k++) {
            const clm_guard *t = clm_select_tests(p) + (ops[k] & DC_TEST_ID);
            int32_t v = feat[t->feat];
            bool hit = t->op == CLM_N_IN ? dc_set_test(a->h, t->arg, v) : clm_compare(t, v);
            if (hit == ((ops[k] & DC_NEGATE) != 0))
                break;
        }
        if (k != n)
            continue;
        if (j >= rules) {
            *trace = j - rules;
            return chosen;
        }
        if (band && j >= split) {
            *span_row = j;
            *result = clm_band_record(band, level, id);
            /* A fixed placement is authored with the level. It masks
               the second decision, including its source predicates. */
            for (const dc_select *s = a->dc->adjustments; s; s = s->next)
                if (s->band && !strcmp(s->name, TABP(a->h, CLM_T_STR, char) + o->name) &&
                    s->actions[*row].width) {
                    *span_row = *row;
                    n = 0;
                    break;
                }
        } else {
            *result = id;
            *row = j;
        }
        chosen = true;
        for (k = 0; k < n; k++)
            show_test(a, o, feat, clm_select_tests(p) + (ops[k] & DC_TEST_ID),
                      false, (ops[k] & DC_NEGATE) != 0);
    }
    return false;
}

static void explain_idle_level(const int16_t *point)
{
    unsigned flags = (unsigned)point[0] >> 4;
    int offset = point[1], value = point[2];
    if (flags & (CLARUS_VC_FLOOR | CLARUS_VC_IDLE_OWN))
        printf("use %d dB at idle zero, otherwise ", value);
    else if (flags & CLARUS_VC_IDLE_ZERO)
        printf("keep zero at idle zero, otherwise ");
    else if (flags & CLARUS_VC_IDLE_LOW)
        printf("use zero below 10 dB, otherwise ");
    printf("use %sidle level", flags & CLARUS_VC_IDLE_11K ? "full-rate " : "");
    if (offset)
        printf(" %+d dB", offset);
    if (value && !(flags & (CLARUS_VC_FLOOR | CLARUS_VC_IDLE_OWN)))
        printf(" plus %d times tilt divided by 40", value);
    if ((flags & CLARUS_VC_FLOOR) || offset < 0 || value < 0)
        printf(", floor at %d dB", flags & CLARUS_VC_FLOOR ? value : 0);
    putchar('\n');
}

static int explain_select(const asked *a, int out, const clm_out *o, const int32_t *feat, uint32_t entry)
{
    const clm_select *p = TABP(a->h, CLM_T_INT, clm_select) + o->a;
    char at[1024];
    unsigned row = 0, span_row = 0, trace = 0;
    uint32_t result = 0;
    if (clm_streamed(p)) {
        if (!explain_clauses(a, p, feat, o, &row, &span_row, &trace, &result))
            return -1;
    } else {
        const clm_case *rows = clm_cases(p), *diag = rows + p->rules;
        unsigned bits = 0;
        for (unsigned j = 0; j < p->total; j++)
            if (show_test(a, o, feat, clm_select_tests(p) + j, j >= p->terms, false))
                bits |= 1u << j;
        row = clm_choose(rows, bits);
        result = rows[row].result;
        trace = diag[clm_choose(diag, bits)].result;
    }
    if (o->type == CLM_O_BAND) {
        int width = 0;
        const int16_t *rec = clarus_clm_record(&a->e, out, feat, &width, NULL);
        clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];
        if (!rec || width < 1 || width > 3 || clarus_clm_shape(&a->e, rec[0], tf) != width - 1)
            return -1;
        const char *name = TABP(a->h, CLM_T_STR, char) + o->name;
        bool formant = !strcmp(name, "F4") || !strcmp(name, "F5");
        printf("  level ");
        if (width == 1)
            printf("omit");
        for (int j = 1; j < width; j++) {
            if (j == 2 && rec[1] == rec[2])
                break;
            if (j == 2)
                putchar(',');
            if (rec[j] < 0 || (formant && rec[j] < 1000))
                printf("raw(%d)", (int)rec[j]);
            else
                printf("%dHz", (int)rec[j]);
        }
        if (*where(a, out, true, row, at, sizeof at))
            printf(" (%s)", at);
        printf("\n  span ");
        if (width == 1)
            printf("none");
        else if (width == 3)
            printf("%s", tf[1].a == CLARUS_AN_A ? "repeat" : tf[1].a == CLARUS_AN_R ? "release" : "end");
        else if (tf->num)
            printf("%s", tf->b == CLARUS_AN_R ? "mid-interior" : "mid-rest");
        else if (tf->offset)
            printf("%s+%dms", tf->a == CLARUS_AN_S ? "start" : "transition", (int)tf->offset);
        else
            printf("%s", tf->a == CLARUS_AN_R ? "at-release" : tf->a == CLARUS_AN_B ? "at-end" : "point");
        if (*where(a, out, true, span_row, at, sizeof at))
            printf(" (%s)", at);
        printf(", record %u\n", result);
        return trace == entry ? 0 : -1;
    }
    printf("  %s %u", row + 1 == clm_rule_count(p) ? "otherwise" : "rule", row + 1);
    if (*where(a, out, true, row, at, sizeof at))
        printf(" (%s)", at);
    if (o->type == CLM_O_HEIGHT) {
        int32_t h = clm_zz_decode(result), value, tonal = 0;
        int frame = clarus_clm_find(&a->e, "frame.tonal");
        if (frame >= 0 && clarus_clm_int(&a->e, frame, feat, &tonal, NULL) != CLARUS_E_OK)
            return -1;
        if (tonal) {
            const dc_dbg_out *x = a->dbg && out < a->dbg->nout ? &a->dbg->out[out] : NULL;
            if (x && x->contour_line && row < (unsigned)x->nnode && x->contour_line[row])
                printf(", contour (%s:%d)", x->source, x->contour_line[row]);
            if (x && x->decline && row < (unsigned)x->nnode && x->decline[row].line) {
                const dc_decline_point *pnt = x->decline + row;
                printf(", decline (%s:%d) at %d/%d", x->source, pnt->line, (int)pnt->syllable, (int)pnt->length);
                if (pnt->by_role)
                    printf(" by role");
            }
            printf(", tone %d %d\n", (int)(h >> 7) * 8, (int)((h & 127) - 4) * 4);
        } else
            printf(", height %d%%\n", (int)h);
        return trace == entry && clarus_clm_int(&a->e, out, feat, &value, NULL) == CLARUS_E_OK &&
               value == h ? 0 : -1;
    }
    if (o->type == CLM_O_LENGTH || o->type == CLM_O_DURATION || o->type == CLM_O_FLAG || o->type == CLM_O_COUNT) {
        int32_t value;
        if (o->type == CLM_O_DURATION) {
            int speed = clarus_clm_find(&a->e, "speed.unit");
            int32_t units = 1;
            if (speed >= 0 && clarus_clm_int(&a->e, speed, feat, &units, NULL) != CLARUS_E_OK)
                return -1;
            if (units == 10)
                printf(", duration %u.%ums\n", result / 10u, result % 10u);
            else if (units == 1)
                printf(", duration %ums\n", result);
            else
                printf(", duration %u ticks at %d ticks/ms\n", result, units);
        } else if (o->type == CLM_O_LENGTH)
            printf(", duration %u\n", result);
        else if (o->type == CLM_O_COUNT)
            printf(", %u pitch target%s\n", result, result == 1 ? "" : "s");
        else if (o->set == CLARUS_FS_PITCH)
            printf(", %s syllable\n", result ? "previous" : "current");
        else if (!strcmp(clarus_clm_output_name(&a->e, out), "split"))
            printf(", %s transition\n", result ? "divided" : "single");
        else
            printf(", transition pitch target %s\n", result ? "on" : "off");
        return trace == entry && clarus_clm_int(&a->e, out, feat, &value, NULL) == CLARUS_E_OK &&
               (uint32_t)value == result ? 0 : -1;
    }
    printf(", record %u\n", result);
    const char *name = clarus_clm_output_name(&a->e, out);
    if (o->type == CLM_O_PLACE && o->set == CLARUS_FS_LOCAL) {
        int width = 0;
        const int16_t *rec = clarus_clm_record(&a->e, out, feat, &width, NULL);
        clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];
        if (!rec || width < 1 || clarus_clm_shape(&a->e, rec[0], tf) != width - 1)
            return -1;
        if (width == 1)
            printf("  omit %s\n", name);
        for (int i = 0; i < width - 1; i++) {
            printf("  %s point %d, %d at %s", name, i + 1, rec[i + 1], clarus_clm_anchor_name(tf[i].a));
            if (tf[i].num)
                printf(">%s@%u/%u", clarus_clm_anchor_name(tf[i].b), (unsigned)tf[i].num, (unsigned)tf[i].den);
            if (tf[i].offset)
                printf("%+d", (int)tf[i].offset);
            putchar('\n');
        }
    } else if (o->type == CLM_O_PLACE) {
        int width = 0;
        const int16_t *rec = clarus_clm_record(&a->e, out, feat, &width, NULL);
        clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];
        if (!rec || width != 2 || clarus_clm_shape(&a->e, rec[0], tf) != 1)
            return -1;
        dc_explain_placement(rec[1], tf);
    } else if (!strcmp(name, "FL") || !strcmp(name, "FTP") || !strcmp(name, "FTZ")) {
        int width = 0;
        const int16_t *rec = clarus_clm_record(&a->e, out, feat, &width, NULL);
        clarus_clm_tform forms[CLARUS_CLM_SHAPE_MAX];
        if (!rec || (width != 1 && width != 3) || clarus_clm_shape(&a->e, rec[0], forms) != width - 1)
            return -1;
        if (width == 1)
            printf("  omit %s\n", name);
        else
            printf("  hold %s at %d%s from %s to %s\n", name, rec[1], !strcmp(name, "FL") ? "" : " Hz",
                   forms[0].a == CLARUS_AN_S ? "start" : "transition-end",
                   forms[1].a == CLARUS_AN_R ? "release" : "syllable-end");
    } else if (!strcmp(name, "OQ.voice") || !strcmp(name, "DI.voice")) {
        int width = 0;
        const int16_t *rec = clarus_clm_record(&a->e, out, feat, &width, NULL);
        if (!rec)
            return -1;
        for (int i = 0; i + 2 < width; i += 3) {
            int idle = CLARUS_VC_LIN | (CLARUS_VC_IDLE_BASE << 4);
            printf("  %.2s point %d, ", name, i / 3 + 1);
            if (rec[i] == CLARUS_VC_KEEP)
                puts("keep original value");
            else if (rec[i] == CLARUS_VC_THIRD)
                puts("use one third of idle");
            else if (rec[i] == idle && !rec[i + 1])
                puts("use idle value");
            else if (rec[i] == idle)
                printf("offset idle by %+d, clamped at zero\n", rec[i + 1]);
            else
                printf("add %d times tilt divided by 40 to the original value\n", rec[i + 2]);
        }
    } else if (!strcmp(name, "F4.voice") || !strcmp(name, "F5.voice")) {
        int width = 0;
        const int16_t *rec = clarus_clm_record(&a->e, out, feat, &width, NULL);
        if (!rec)
            return -1;
        if (width == 0)
            printf("  use shared voice adjustment for %.2s\n", name);
        for (int i = 0; i + 2 < width; i += 3) {
            int idle = CLARUS_VC_LIN | (CLARUS_VC_IDLE_BASE << 4);
            const char *how = rec[i] == CLARUS_VC_KEEP ? "keep original frequency" :
                              rec[i] == idle ? "use idle frequency" :
                              rec[i] == (idle | (CLARUS_VC_UNMAPPED << 4)) ? "use capped idle without remapping" : NULL;
            if (how && !rec[i + 1] && !rec[i + 2])
                printf("  %.2s point %d, %s\n", name, i / 3 + 1, how);
        }
    } else if (!strcmp(name, "AF.voice") || !strcmp(name, "AV.voice") || !strcmp(name, "TL.voice") ||
               !strcmp(name, "AH.voice") ||
               (name[0] == 'A' && name[1] >= '2' && name[1] <= '5' && !strcmp(name + 2, "F.voice"))) {
        int len = name[2] == '.' ? 2 : 3;
        int width = 0;
        const int16_t *rec = clarus_clm_record(&a->e, out, feat, &width, NULL);
        if (!rec)
            return -1;
        if (!width)
            printf("  use shared voice adjustment for %.*s\n", len, name);
        for (int i = 0; i + 2 < width; i += 3) {
            printf("  %.*s point %d, ", len, name, i / 3 + 1);
            if (rec[i] == CLARUS_VC_KEEP)
                printf("keep original level\n");
            else if (rec[i] == CLARUS_VC_ABS)
                printf("set level to %d dB\n", rec[i + 1]);
            else if (rec[i] == CLARUS_VC_BREATH) {
                printf("keep the original level at zero full-rate tilt, otherwise add %+d dB", rec[i + 1]);
                printf(" and one tenth of (idle %+d dB), floor at zero\n", rec[i + 2]);
            } else if (rec[i] & (CLARUS_VC_IDLE_BASE << 4))
                explain_idle_level(rec + i);
            else if (rec[i + 2]) {
                const char *term = (rec[i] & (CLARUS_VC_TILT_11K << 4)) ? "full-rate tilt" : "tilt";
                printf("add %d times %s divided by 40", rec[i + 2], term);
                if (rec[i + 1])
                    printf(" and %+d dB", rec[i + 1]);
                printf(" to the original level, floor at zero\n");
            } else
                printf("adjust original level by %+d dB, floor at zero\n", rec[i + 1]);
        }
    } else if (name[0] == 'B' && name[1] >= '1' && name[1] <= '5' && !strcmp(name + 2, ".voice")) {
        int width = 0;
        const int16_t *rec = clarus_clm_record(&a->e, out, feat, &width, NULL);
        if (rec && (width == 3 || (width == 6 && !memcmp(rec, rec + 3, 3 * sizeof *rec))) && !rec[2]) {
            const char *points = width == 3 ? "one endpoint" : "both endpoints";
            if (rec[0] == CLARUS_VC_KEEP)
                printf("  keep %.2s at %s\n", name, points);
            else if (rec[0] == (CLARUS_VC_LIN | (CLARUS_VC_IDLE_BASE << 4)))
                printf("  set %.2s to idle %+d Hz at %s\n", name, rec[1], points);
        }
    }
    return trace == entry ? 0 : -1;
}

static int explain_guard(const asked *a, const clm_out *o, const int32_t *feat, int32_t value, uint32_t entry)
{
    const clm_result *p = TABP(a->h, CLM_T_INT, clm_result) + o->a;
    unsigned bits = 0;
    bool matched = true;

    for (unsigned j = 0; j < p->total; j++) {
        const clm_guard *t = clm_guards(p) + j;
        bool hit = show_test(a, o, feat, t, j >= p->terms, false);
        if (hit)
            bits |= 1u << j;
        else if (j < p->terms)
            matched = false;
    }
    printf("  %s, return %d\n", matched ? "matched" : "otherwise", (int)value);
    return value == (matched ? p->yes : p->no) && clm_guard_entries(p)[bits] == entry ? 0 : -1;
}

int dc_explain(clarus_datac *dc, const clarus_pack *p, const char *what, char *const *assign, int nassign)
{
    char *model = clarus_datac_strdup(dc, what), *output = strchr(model, '/');
    asked a;
    const clm_out *o;
    int32_t feat[CLARUS_CLM_POS_MAX], args[CLARUS_CLM_ARGS_MAX], value = 0;
    uint32_t entry = CLM_NO_ENTRY;
    char why[160], at[512];
    int out, rc;

    if (!strcmp(what, "segments/seg"))
        return dc_explain_segments(dc, p, assign, nassign);
    if (output == NULL || output[1] == '\0') {
        fprintf(stderr, "clarus-datac: --explain takes MODEL/OUTPUT, as timing/lead\n");
        return -1;
    }
    *output++ = '\0';
    if (open_model(dc, p, model, &a) != 0)
        return -1;
    out = clarus_clm_find(&a.e, output);
    if (out < 0) {
        fprintf(stderr, "clarus-datac: %s has no output '%s'; it has:", a.section, output);
        for (int i = 0; i < clarus_clm_outputs(&a.e); i++)
            fprintf(stderr, " %s", clarus_clm_output_name(&a.e, i));
        fputc('\n', stderr);
        return -1;
    }
    o = TABP(a.h, CLM_T_OUT, clm_out) + out;
    if (o->type == CLM_O_MATCH)
        return dc_accent_explain(&a.e, out, a.dbg ? a.dbg->out + out : NULL, assign, nassign);
    memset(feat, 0, sizeof feat);
    memset(args, 0, sizeof args);
    if (!read_inputs(&a, o, assign, nassign, feat, args, why, sizeof why)) {
        fprintf(stderr, "clarus-datac: %s/%s: %s\n", a.section, output, why);
        return -1;
    }

    if (o->type == CLM_O_FORM) {
        rc = clarus_clm_form(&a.e, out, args, (int)o->c, &value);
        if (rc != CLARUS_E_OK) {
            printf("%s %s: no value (%s): a step divides by nought, clamps to an empty range, looks up "
                   "a key its table lacks, or leaves 32 bits\n", a.section, output, clarus_err_name(rc));
            return -1;
        }
        printf("%s %s: %d  (a form of %u step%s)\n", a.section, output, (int)value, (unsigned)o->b,
               o->b == 1 ? "" : "s");
        if (a.dbg && !strcmp(a.section, "model/voice"))
            dc_explain_voice(dc, output, args);
        return 0;
    }
    if (o->type == CLM_O_TABLE) {
        const clm_table *t = TABP(a.h, CLM_T_TABLE, clm_table) + o->a;
        uint32_t ncol = t->n2 > 0 ? t->n2 : 1;

        if (o->set == CLM_NO_SET) {
            fprintf(stderr, "clarus-datac: %s/%s is a table no feature keys: a form looks it up, and the "
                    "form is what to ask\n", a.section, output);
            return -1;
        }
        rc = clarus_clm_int(&a.e, out, feat, &value, &entry);
        if (rc != CLARUS_E_OK) {
            printf("%s %s: no value (%s): the table has no row or no column for these features\n",
                   a.section, output, clarus_err_name(rc));
            return -1;
        }
        printf("%s %s: %d  (entry %u of %u: row %u, column %u", a.section, output, (int)value,
               (unsigned)entry, (unsigned)clarus_clm_entries(&a.e, out), (unsigned)(entry / ncol),
               (unsigned)(entry % ncol));
        if (where(&a, out, false, entry, at, sizeof at)[0] != '\0')
            printf("; %s", at);
        printf(")\n  %s = %d", feature_name(&a, o->set, t->f1), (int)feat[t->f1]);
        if (t->n2 > 0)
            printf(", %s = %d", feature_name(&a, o->set, t->f2), (int)feat[t->f2]);
        printf("\n");
        return 0;
    }

    /* The evaluator's answer first, then the way to it. */
    if (o->type == CLM_O_TREE_REC || o->type == CLM_O_ROWS_REC || o->type == CLM_O_SELECT ||
        o->type == CLM_O_PLACE || o->type == CLM_O_BAND) {
        int width = 0;
        const int16_t *row = clarus_clm_record(&a.e, out, feat, &width, &entry);

        if (row == NULL) {
            fprintf(stderr, "clarus-datac: internal error: %s/%s gives no record\n", a.section, output);
            return -1;
        }
        printf("%s %s: record", a.section, output);
        for (int i = 0; i < width; i++)
            printf(" %d", row[i]);
    } else {
        if (clarus_clm_int(&a.e, out, feat, &value, &entry) != CLARUS_E_OK) {
            fprintf(stderr, "clarus-datac: internal error: %s/%s gives no value\n", a.section, output);
            return -1;
        }
        printf("%s %s: %d", a.section, output, (int)value);
    }
    printf("  (entry %u of %u", (unsigned)entry, (unsigned)clarus_clm_entries(&a.e, out));
    if (where(&a, out, false, entry, at, sizeof at)[0] != '\0')
        printf("; %s", at);
    printf(")\n");
    if (clm_rows(o->type))
        return explain_rows(&a, out, o, feat, entry);
    if (o->type == CLM_O_SELECT || o->type == CLM_O_LENGTH || o->type == CLM_O_FLAG || clm_blocks(o->type))
        return explain_select(&a, out, o, feat, entry);
    if (o->type == CLM_O_GUARD)
        return explain_guard(&a, o, feat, value, entry);
    if (o->type == CLM_O_FIXED) {
        printf("  fixed value, independent of context\n");
        if (!strcmp(a.section, "model/pitch"))
            dc_explain_pitch(output, value);
        return 0;
    }
    if (clm_is_code(a.h->format)) {      /* counts by itself, so it checks format 3's CLM_T_YES */
        const uint8_t *code = TABP(a.h, CLM_T_NODE, uint8_t);
        uint32_t pos = o->a, end = o->a + o->b, nidx = 0, lidx = 0;

        for (;;) {
            uint8_t op = 0;
            uint16_t feat_pos = 0;
            int32_t arg = 0, v;
            uint32_t next = 0, no_pos = 0;
            const char *name;
            bool yes;

            (void)clm_v2_decode_node(code, end, pos, &op, &feat_pos, &arg, &next, &no_pos);
            if (where(&a, out, true, nidx, at, sizeof at)[0] != '\0')
                printf("  %s", at);
            else
                printf("  node %u", (unsigned)nidx);
            if (op == CLM_N_LEAF) {
                printf("  = %s%d\n", o->type == CLM_O_TREE_REC ? "record " : "", (int)arg);
                if (lidx != entry) {
                    fprintf(stderr, "clarus-datac: internal error: the walk ends at entry %u and the "
                            "evaluator at entry %u\n", (unsigned)lidx, (unsigned)entry);
                    return -1;
                }
                return 0;
            }
            name = feature_name(&a, o->set, feat_pos);
            v = feat[feat_pos];
            if (op == CLM_N_IN) {
                yes = dc_set_test(a.h, (unsigned)arg, v);
                printf("  ? %s in set %d", name, (int)arg);
            } else if (op == CLM_N_LT) {
                yes = v < arg;
                printf("  ? %s < %d", name, (int)arg);
            } else {
                yes = v == arg;
                printf("  ? %s is %d", name, (int)arg);
            }
            printf("  (%s = %d: %s)\n", name, (int)v, yes ? "yes" : "no");
            if (yes) {
                nidx++;
                pos = next;
            } else {
                uint32_t skip_nodes = 0, skip_leaves = 0;

                clm_v2_count_subtree(code, next, no_pos, &skip_nodes, &skip_leaves);
                nidx += 1u + skip_nodes;
                lidx += skip_leaves;
                pos = no_pos;
            }
        }
    } else {
        const clm_node *node = TABP(a.h, CLM_T_NODE, clm_node);
        uint32_t i = o->a;

        for (;;) {
            const clm_node *n = &node[i];
            const char *name;
            int32_t v;
            bool yes;

            if (where(&a, out, true, i - o->a, at, sizeof at)[0] != '\0')
                printf("  %s", at);
            else
                printf("  node %u", (unsigned)(i - o->a));
            if (n->op == CLM_N_LEAF) {
                printf("  = %s%d\n", o->type == CLM_O_TREE_REC ? "record " : "", (int)n->arg);
                if (n->no != entry) {
                    fprintf(stderr, "clarus-datac: internal error: the walk ends at entry %u and the "
                            "evaluator at entry %u\n", (unsigned)n->no, (unsigned)entry);
                    return -1;
                }
                return 0;
            }
            name = feature_name(&a, o->set, n->feat);
            v = feat[n->feat];
            if (n->op == CLM_N_IN) {
                const clm_set *s = TABP(a.h, CLM_T_SET, clm_set) + n->arg;
                const int32_t *loose = TABP(a.h, CLM_T_INT, int32_t) + s->loose;

                yes = false;
                if (v >= 0 && (uint32_t)v < s->nbits)
                    yes = (TABP(a.h, CLM_T_BITS, uint32_t)[s->bits + (uint32_t)v / 32] >> ((uint32_t)v % 32)) & 1u;
                else
                    for (uint32_t k = 0; k < s->nloose; k++)
                        yes = yes || loose[k] == v;
                printf("  ? %s in set %d", name, (int)n->arg);
            } else if (n->op == CLM_N_LT) {
                yes = v < n->arg;
                printf("  ? %s < %d", name, (int)n->arg);
            } else {
                yes = v == n->arg;
                printf("  ? %s is %d", name, (int)n->arg);
            }
            printf("  (%s = %d: %s)\n", name, (int)v, yes ? "yes" : "no");
            i = yes ? i + 1 : n->no;
        }
    }
}

/* ---- --eval ---------------------------------------------------------------------------------- */

/*
 * One query a line, one answer a line (docs/FORMATS.md section 6.3):
 *     OUTPUT FEATURE=VALUE ...      a tree or a keyed table; a feature not named is 0
 *     OUTPUT $0=VALUE $1=VALUE ...  a form
 *     shape N ANCHOR=VALUE ...      the time forms of shape N; an anchor not named is unset
 * answered
 *     = VALUE @ENTRY                an integer, and the entry it came from
 *     = V V V @ENTRY                a record's values
 *     = VALUE                       a form's value
 *     = T T T                       a shape's times, or !CLARUS_E_... in the place of one that failed
 *     ! CLARUS_E_...                   no value
 *     ? why                         a query that cannot be read (the run then exits 1)
 */
int dc_eval(clarus_datac *dc, const clarus_pack *p, const char *model)
{
    asked a;
    size_t cap = 4096, len;
    char *line = dc_grow(NULL, cap);
    char **word = dc_grow(NULL, (cap / 2 + 2) * sizeof *word);
    int bad = 0;

    if (open_model(dc, p, model, &a) != 0) {
        free(line);
        free(word);
        return -1;
    }
    for (;;) {
        int32_t feat[CLARUS_CLM_POS_MAX], args[CLARUS_CLM_ARGS_MAX], value = 0;
        uint32_t entry = 0;
        const clm_out *o;
        char why[160];
        int n, out, rc;

        /* A line of any length. */
        len = 0;
        for (;;) {
            if (fgets(line + len, (int)(cap - len), stdin) == NULL)
                break;
            len += strlen(line + len);
            if (len > 0 && line[len - 1] == '\n')
                break;
            if (cap - len < 2) {
                cap *= 2;
                line = dc_grow(line, cap);
                word = dc_grow(word, (cap / 2 + 2) * sizeof *word);
            }
        }
        if (len == 0)
            break;
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len == 0 || line[0] == '#')
            continue;
        n = clarus_datac_words(line, word, (int)(cap / 2 + 2));
        if (n < 1)
            continue;

        if (strcmp(word[0], "shape") == 0) {
            clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];
            int32_t anchor[CLARUS_AN_N];
            long long shape = -1, v;
            int count;
            bool ok = n >= 2 && clarus_datac_int(word[1], 0, INT32_MAX, &shape);

            for (int i = 0; i < CLARUS_AN_N; i++)
                anchor[i] = CLARUS_ANCHOR_UNSET;
            for (int i = 2; ok && i < n; i++) {
                char *eq = strchr(word[i], '=');
                int an;

                if (eq == NULL) {
                    ok = false;
                    break;
                }
                *eq = '\0';
                an = clarus_clm_anchor_find(word[i]);
                ok = an >= 0 && clarus_datac_int(eq + 1, INT32_MIN + 1, INT32_MAX, &v);
                if (ok)
                    anchor[an] = (int32_t)v;
            }
            count = ok ? clarus_clm_shape(&a.e, (int)shape, tf) : -1;
            if (count < 0) {
                printf("? a shape is asked as 'shape N ANCHOR=VALUE ...', N a shape of the model\n");
                bad = 1;
                continue;
            }
            printf("=");
            for (int i = 0; i < count; i++) {
                clarus_ms t = 0;

                rc = clarus_clm_time(&tf[i], anchor, &t);
                if (rc == CLARUS_E_OK)
                    printf(" %d", (int)t);
                else
                    printf(" !%s", clarus_err_name(rc));
            }
            printf("\n");
            continue;
        }

        out = clarus_clm_find(&a.e, word[0]);
        if (out < 0) {
            printf("? the model has no output '%s'\n", word[0]);
            bad = 1;
            continue;
        }
        o = TABP(a.h, CLM_T_OUT, clm_out) + out;
        memset(feat, 0, sizeof feat);
        memset(args, 0, sizeof args);
        if (!read_inputs(&a, o, word + 1, n - 1, feat, args, why, sizeof why)) {
            printf("? %s\n", why);
            bad = 1;
            continue;
        }
        if (o->type == CLM_O_FORM) {
            rc = clarus_clm_form(&a.e, out, args, (int)o->c, &value);
            if (rc == CLARUS_E_OK)
                printf("= %d\n", (int)value);
            else
                printf("! %s\n", clarus_err_name(rc));
        } else if (o->type == CLM_O_MATCH) {
            dc_accent_eval(&a.e, out);
        } else if (o->type == CLM_O_TREE_REC || o->type == CLM_O_ROWS_REC || o->type == CLM_O_SELECT ||
                   o->type == CLM_O_PLACE || o->type == CLM_O_BAND) {
            int width = 0;
            const int16_t *row = clarus_clm_record(&a.e, out, feat, &width, &entry);

            if (row == NULL) {
                printf("! %s\n", clarus_err_name(CLARUS_E_ARG));
                continue;
            }
            printf("=");
            for (int i = 0; i < width; i++)
                printf(" %d", row[i]);
            printf(" @%u\n", (unsigned)entry);
        } else {
            rc = clarus_clm_int(&a.e, out, feat, &value, &entry);
            if (rc == CLARUS_E_OK)
                printf("= %d @%u\n", (int)value, (unsigned)entry);
            else
                printf("! %s\n", clarus_err_name(rc));
        }
    }
    free(line);
    free(word);
    return bad ? -1 : 0;
}
