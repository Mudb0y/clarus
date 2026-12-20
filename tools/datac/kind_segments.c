/*
 * kind_segments.c -- inventory spelling and ordered context rules.
 * The input is symbolic. The inventory assigns every numeric ID.
 */
#include <stdio.h>
#include <string.h>

#include "datac_int.h"
#include "model/feat.h"
#include "model/segment_rule.h"
#include "pack/rule_vm.h"

static const char *const fields[] = { "phone", "previous", "next", "boundary", NULL };
static const char *const actions[] = { "plain", "aspirate", "glottal", "double-h", "mute", NULL };
static const char *const boundaries[] = { "none", "syllable", "word", "phrase", "pause", "edge", NULL };

enum { MASKS = 255, WORDS = 80 };
typedef struct segment_compiler {
    clarus_datac *dc;
    const clarus_datac_file *file;
    int line;
    bool mapped[CLARUS_RULE_EDGE], ended;
    uint8_t rows[CLARUS_RULE_EDGE * 2];
    uint8_t mask[MASKS][CLARUS_RULE_MASK], code[CLARUS_RULE_LIMIT];
    const char *group[MASKS];
    unsigned group_mask[MASKS], groups, masks, size;
} segment_compiler;

#define ERROR(c, ...) clarus_datac_error((c)->dc, (c)->file, (c)->line, __VA_ARGS__)

static int phone(segment_compiler *c, const char *name)
{
    int id = clarus_datac_phoneme(c->dc, (const uint8_t *)name, strlen(name));

    if (id < 0)
        ERROR(c, "unknown phoneme '%s'", name);
    return id;
}

static int mask_id(segment_compiler *c, int field, char **words, int n)
{
    uint8_t mask[CLARUS_RULE_MASK] = { 0 };

    for (int j = 0; j < n; j++) {
        const char *word = words[j];
        int id;

        if (field == RULE_BEFORE) {
            id = dc_name_find(boundaries, word);
            if (id < 0) {
                ERROR(c, "unknown boundary '%s'", word);
                return -1;
            }
        } else if (*word == '$') {
            unsigned k = 0;

            while (k < c->groups && strcmp(c->group[k], word + 1))
                k++;
            if (k == c->groups) {
                ERROR(c, "undefined group '%s'", word);
                return -1;
            }
            for (unsigned i = 0; i < CLARUS_RULE_MASK; i++)
                mask[i] |= c->mask[c->group_mask[k]][i];
            continue;
        } else {
            id = !strcmp(word, "edge") ? CLARUS_RULE_EDGE : phone(c, word);
            if (id < 0)
                return -1;
        }
        mask[id >> 3] |= (uint8_t)(1u << (id & 7));
    }
    for (unsigned i = 0; i < c->masks; i++)
        if (!memcmp(c->mask[i], mask, sizeof mask))
            return (int)i;
    if (c->masks == MASKS) {
        ERROR(c, "too many distinct guard masks");
        return -1;
    }
    memcpy(c->mask[c->masks], mask, sizeof mask);
    return (int)c->masks++;
}

static void spell(segment_compiler *c, const char *name, const char *prefix, char **sounds, int n, bool source)
{
    int ph = phone(c, name);

    if (ph < 0)
        return;
    if (c->mapped[ph]) {
        ERROR(c, "duplicate spelling of '%s'", name);
        return;
    }
    c->mapped[ph] = true;
    for (int i = 0; i < n; i++) {
        char symbol[32];
        int len = snprintf(symbol, sizeof symbol, "%s%s", prefix, sounds[i]);
        int id = len > 0 && (size_t)len < sizeof symbol
               ? clarus_datac_sound(c->dc, (const uint8_t *)symbol, (size_t)len) : -1;

        if (id < 1 || id > RULE_SOUND) {
            ERROR(c, "unknown or unencodable sound '%s%s'", prefix, sounds[i]);
            return;
        }
        c->rows[2 * ph + i] = (uint8_t)(id | (source ? RULE_SOURCE : 0));
    }
}

static void statement(segment_compiler *c, char **w, int n)
{
    if (n < 0) {
        ERROR(c, "too many words in segment statement");
        return;
    }
    if (n == 0 || w[0][0] == '#')
        return;
    if (c->ended) {
        ERROR(c, "statement after otherwise");
        return;
    }
    if (n >= 3 && !strcmp(w[0], "group")) {
        for (unsigned i = 0; i < c->groups; i++)
            if (!strcmp(c->group[i], w[1])) {
                ERROR(c, "duplicate group '%s'", w[1]);
                return;
            }
        if (c->groups == MASKS || w[1][0] == '$') {
            ERROR(c, "invalid or excess group '%s'", w[1]);
            return;
        }
        int id = mask_id(c, RULE_PH, w + 2, n - 2);

        if (id >= 0) {
            c->group[c->groups] = w[1];
            c->group_mask[c->groups++] = (unsigned)id;
        }
    } else if (n >= 2 && !strcmp(w[0], "copy")) {
        for (int j = 1; j < n; j++)
            spell(c, w[j], "", w + j, 1, false);
    } else if (n >= 3 && !strcmp(w[0], "prefix")) {
        for (int j = 2; j < n; j++)
            spell(c, w[j], w[1], w + j, 1, false);
    } else if (n == 2 && !strcmp(w[0], "silent")) {
        spell(c, w[1], "", NULL, 0, false);
    } else if ((n == 3 || n == 4) && (!strcmp(w[0], "spell") || !strcmp(w[0], "trace"))) {
        spell(c, w[1], "", w + 2, n - 2, !strcmp(w[0], "trace"));
    } else if ((n == 2 && !strcmp(w[0], "otherwise")) ||
               (n >= 5 && (n & 1) && !strcmp(w[0], "when") && !strcmp(w[n - 2], "->"))) {
        int action = dc_name_find(actions, w[n - 1]);
        unsigned terms = n == 2 ? 0u : (unsigned)(n - 3) / 2u;
        unsigned seen = 0;

        if (action < 0 || terms > RULE_INPUTS || c->size + 2u + terms * 2u > sizeof c->code) {
            ERROR(c, "unknown action '%s' or segment program too large", w[n - 1]);
            return;
        }
        c->code[c->size++] = (uint8_t)terms;
        c->code[c->size++] = (uint8_t)action;
        for (unsigned j = 0; j < terms; j++) {
            const char *name = w[1 + j * 2];
            int field = dc_name_find(fields, name);

            if (field < 0 || (seen & (1u << field))) {
                ERROR(c, "unknown or repeated context field '%s'", name);
                return;
            }
            seen |= 1u << field;
            int id = mask_id(c, field, w + 2 + j * 2, 1);

            if (id < 0)
                return;
            c->code[c->size++] = (uint8_t)field;
            c->code[c->size++] = (uint8_t)id;
        }
        c->ended = terms == 0;
    } else {
        ERROR(c, "invalid segment statement '%s'", w[0]);
    }
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    segment_compiler *c = clarus_datac_alloc(dc, sizeof *c);
    int phones = dc->nphoneme;
    clarus_seg_vm seg;

    c->dc = dc;
    c->file = file[0];
    if (nfile != 1 || file[0]->kind_arg || phones < 1 || phones > CLARUS_RULE_EDGE) {
        ERROR(c, "expected one segments file and an inventory of 1 to 63 phonemes");
        return -1;
    }
    for (int i = 0; i < c->file->nline; i++) {
        clarus_datac_line *line = c->file->line + i;
        char *w[WORDS];

        c->line = line->no;
        statement(c, w, clarus_datac_words(line->text, w, WORDS));
    }
    c->line = 0;
    for (int i = 0; i < phones; i++)
        if (!c->mapped[i])
            ERROR(c, "missing spelling for phoneme '%.6s'", dc->phoneme[i].sym);
    if (!c->ended)
        ERROR(c, "segment program needs a final otherwise action");
    if (dc->nerror)
        return -1;

    size_t rows = 2u * (unsigned)phones, masks = c->masks * CLARUS_RULE_MASK;
    size_t size = rows + 1 + masks + c->size;
    uint8_t *bytes = clarus_datac_alloc(dc, size);

    memcpy(bytes, c->rows, rows);
    bytes[rows] = (uint8_t)c->masks;
    memcpy(bytes + rows + 1, c->mask, masks);
    memcpy(bytes + rows + 1 + masks, c->code, c->size);
    if (clarus_seg_open(&seg, bytes, size, (uint32_t)phones, (uint32_t)dc->nsound)) {
        ERROR(c, "invalid or oversized segment program");
        return -1;
    }
    return clarus_datac_emit(dc, CLARUS_SEG_PROGRAM, bytes, size, (uint32_t)phones, RULE_SEG_VERSION);
}

const clarus_datac_kind clarus_datac_kind_segments = { "segments", CLARUS_DP_MODELS, compile, NULL };

/* Supply both sources to --check to compare every record. Shipping
   builds compile the script on its own and need no reference model. */
int dc_check_segments(clarus_datac *dc, bool check)
{
    const dc_section *program = dc_section_find(dc, CLARUS_SEG_PROGRAM);
    const dc_section *reference = dc_section_find(dc, "model/realise");
    int32_t features[CLARUS_FEAT_MAX] = { 0 };
    clarus_clm model;
    clarus_seg_vm seg;
    int n = dc->nphoneme, set, index;
    unsigned contexts = 0;

    if (!program)
        return 0;
    if (dc_section_find(dc, SEG_RULE_SECTION) || (reference && !check)) {
        clarus_datac_error(dc, NULL, 0, "use --check to compare segment sources, or supply only one");
        return -1;
    }
    if (!reference)
        return 0;
    if (dc->schema_file ||
        clarus_seg_open(&seg, program->bytes, program->size, (uint32_t)n, (uint32_t)dc->nsound) ||
        clarus_clm_open(&model, reference->bytes, reference->size, clarus_datac_schema, dc) ||
        clarus_clm_outputs(&model) != 1 || clarus_clm_find(&model, "seg") != 0) {
        clarus_datac_error(dc, NULL, 0, "comparison needs a single seg output and the built-in feature schema");
        return -1;
    }
    for (int i = 0; clarus_clm_uses(&model, i, &set, &index, NULL); i++)
        if (set != CLARUS_FS_REALISE ||
            (index != SEG_R_PH && index != SEG_R_PH_PREV && index != SEG_R_PH_NEXT && index != SEG_R_JU_BEFORE)) {
            clarus_datac_error(dc, NULL, 0, "reference reads an input outside the segment rule domain");
            return -1;
        }
    for (int ph = 0; ph < n; ph++) {
        features[SEG_R_PH] = ph;
        for (int a = 0; a <= n; a++) {
            features[SEG_R_PH_PREV] = a == n ? CLARUS_FEAT_EDGE : a;
            for (int b = 0; b <= n; b++) {
                features[SEG_R_PH_NEXT] = b == n ? CLARUS_FEAT_EDGE : b;
                for (int j = 0; j <= CLARUS_JU_EDGE; j++) {
                    int16_t result[7];
                    unsigned clause = 0;
                    int width = 0;

                    features[SEG_R_JU_BEFORE] = j;
                    int len = clarus_run_segments(&seg, features, result, &clause);
                    const int16_t *rec = clarus_clm_record(&model, 0, features, &width, NULL);

                    if (!rec || !len || width != len || memcmp(result, rec, (size_t)len * sizeof *rec)) {
                        clarus_datac_error(dc, NULL, 0,
                            "%s: clause %u differs at phone %.6s, previous %.6s, next %.6s, boundary %s",
                            dc->tag, clause + 1, dc->phoneme[ph].sym, a == n ? "edge" : dc->phoneme[a].sym,
                            b == n ? "edge" : dc->phoneme[b].sym, boundaries[j]);
                        return -1;
                    }
                    contexts++;
                }
            }
        }
    }
    printf("%s: %u matching contexts, %zu model bytes to %zu program bytes\n",
           dc->tag, contexts, reference->size, program->size);
    return 0;
}

/* Explain the same instruction and spelling that live synthesis uses.
   The inventory is in the pack, so a saved pack needs no sources. */
int dc_explain_segments(clarus_datac *dc, const clarus_pack *pack, char *const *assign, int nassign)
{
    const clarus_pk_dirent *p = clarus_pack_find(pack, CLARUS_SEG_PROGRAM);
    const clarus_pk_dirent *ph = clarus_pack_find(pack, "phonemes");
    const clarus_pk_dirent *snd = clarus_pack_find(pack, "sounds");
    clarus_seg_vm seg;
    int16_t record[7];
    uint8_t input[RULE_INPUTS] = { 0, CLARUS_RULE_EDGE, CLARUS_RULE_EDGE, CLARUS_JU_NONE };
    unsigned seen = 0, clause = 0;

    if (!p || !ph || !snd || ph->count > CLARUS_RULE_EDGE ||
        ph->size != ph->count * sizeof(clarus_pk_phoneme) || snd->size != snd->count * sizeof(clarus_pk_sound) ||
        p->schema != RULE_SEG_VERSION || ph->count != p->count ||
        clarus_seg_open(&seg, clarus_pack_data(pack, p), p->size, ph->count, snd->count)) {
        fprintf(stderr, "clarus-datac: missing or invalid segment program or inventory\n");
        return -1;
    }
    const clarus_pk_phoneme *phones = clarus_pack_data(pack, ph);
    const clarus_pk_sound *sounds = clarus_pack_data(pack, snd);
    for (int i = 0; i < nassign; i++) {
        char *name = clarus_datac_strdup(dc, assign[i]);
        char *value = strchr(name, '=');
        int key, id = -1;

        if (value)
            *value++ = '\0';
        key = dc_name_find(fields, name);
        if (!value || key < 0 || (seen & (1u << key))) {
            fprintf(stderr, "clarus-datac: unknown or repeated segment input '%s'\n", assign[i]);
            return -1;
        }
        seen |= 1u << key;
        if (key == RULE_BEFORE)
            id = dc_name_find(boundaries, value);
        else if (key != RULE_PH && !strcmp(value, "edge"))
            id = CLARUS_RULE_EDGE;
        else
            for (unsigned j = 0; j < ph->count; j++)
                if (!strncmp(phones[j].sym, value, sizeof phones[j].sym))
                    id = (int)j;
        if (id < 0) {
            fprintf(stderr, "clarus-datac: unknown %s '%s'\n", name, value);
            return -1;
        }
        input[key] = (uint8_t)id;
    }
    if (!(seen & (1u << RULE_PH))) {
        fprintf(stderr, "clarus-datac: supply phone=SYMBOL for the current phoneme\n");
        return -1;
    }
    int width = clarus_seg_run(&seg, input, record, &clause);
    const uint8_t *pc = seg.vm.code;
    for (unsigned j = 0; j < clause; j++)
        pc += 2u + 2u * pc[0];
    printf("clause %u  %s\n", clause + 1, actions[pc[1]]);
    for (int j = 0; j < record[0]; j++)
        printf("sound %.5s  source %s  onset %s\n", sounds[record[1 + j * 3]].name,
               record[2 + j * 3] < 0 ? "none" : "phone", actions[record[3 + j * 3]]);
    printf("record");
    for (int j = 0; j < width; j++)
        printf(" %d", (int)record[j]);
    putchar('\n');
    return 0;
}
