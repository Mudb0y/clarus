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
#include "pack/clm_int.h"

static const char *const fields[] = {
    "phone", "previous", "next", "boundary", "stress", "next-class",
    "two-back", "two-ahead", "three-ahead", "previous-class", "after",
    "previous-stress", "next-stress", "in-syllable", "in-word", "in-phrase",
    "syllable-size", "phone-index", NULL
};
static const char *const actions[] = { "plain", "aspirate", "glottal", "double-h", "mute", NULL };
static const char *const boundaries[] = { "none", "syllable", "word", "phrase", "pause", "edge", NULL };
static const char *const stresses[] = { "none", "primary", "secondary", "mandarin", NULL };
static const char *const positions[] = { "only", "first", "mid", "last", NULL };
_Static_assert(CLARUS_COUNT(fields) == RULE_INPUTS + 1, "name every segment input");
_Static_assert(CLARUS_COUNT(actions) == RULE_FROM + 1, "name every fixed segment action");

static bool is_phone(int field)
{
    return field <= RULE_NEXT || (field >= RULE_PREV2 && field <= RULE_NEXT3);
}

static int category(int field, const char *word)
{
    if (field == RULE_BEFORE || field == RULE_AFTER)
        return dc_name_find(boundaries, word);
    if (field >= RULE_SYL_SIZE) {
        long long v;
        if (!clarus_datac_int(word, 0, INT32_MAX, &v))
            return -1;
        return v < RULE_SINGLE ? (int)v : RULE_SINGLE - 1;
    }
    if (field >= RULE_SYL_POS)
        return dc_name_find(positions, word);
    if (field == RULE_STRESS)
        return dc_name_find(stresses, word);
    if (!strcmp(word, "edge"))
        return CLARUS_RULE_EDGE;
    return dc_name_find(field == RULE_PREV_STRESS || field == RULE_NEXT_STRESS ? stresses : dc_class_name, word);
}

enum { GROUPS = 255, MASKS = 4096, WORDS = 80 };
/* Keep source locations in emission order. An applied pattern can put
   the same source line at several offsets under different outer guards. */
typedef struct segment_location {
    unsigned end;
    int line, apply;
} segment_location;

typedef struct segment_debug {
    const clarus_datac_file *file;
    int spelling[CLARUS_RULE_EDGE];
    segment_location *locations;
    unsigned count, capacity;
} segment_debug;

static segment_location location(const segment_debug *debug, unsigned offset)
{
    unsigned lo = 0, hi = debug->count;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (debug->locations[mid].end <= offset)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < debug->count ? debug->locations[lo] : (segment_location){ 0 };
}

static unsigned action_offset(const clarus_seg_vm *seg, unsigned clause)
{
    if (seg->offsets)
        return clause;
    const uint8_t *pc = seg->vm.code;
    for (unsigned j = 0; j < clause; j++)
        pc += 2u + 2u * pc[0];
    return (unsigned)(pc - seg->vm.code);
}

typedef struct segment_compiler {
    clarus_datac *dc;
    const clarus_datac_file *file;
    int line;
    bool mapped[CLARUS_RULE_EDGE], ended;
    uint8_t rows[CLARUS_RULE_EDGE * 2];
    uint8_t mask[MASKS][CLARUS_RULE_MASK], code[UINT16_MAX];
    const char *group[GROUPS];
    unsigned group_mask[GROUPS], groups, masks, size;
    bool scoped, in_phone;
    unsigned offset[CLARUS_RULE_EDGE], depth, guards[RULE_DEPTH];
    unsigned blocks, outer[RULE_DEPTH];
    char *scratch;
    size_t scratch_size;
} segment_compiler;

#define ERROR(c, ...) clarus_datac_error((c)->dc, (c)->file, (c)->line, __VA_ARGS__)

static int phone(segment_compiler *c, const char *name)
{
    int id = clarus_datac_phoneme(c->dc, (const uint8_t *)name, strlen(name));

    if (id < 0)
        ERROR(c, "unknown phoneme '%s'", name);
    return id;
}

static int intern(segment_compiler *c, const uint8_t *mask)
{
    for (unsigned i = 0; i < c->masks; i++)
        if (!memcmp(c->mask[i], mask, CLARUS_RULE_MASK))
            return (int)i;
    if (c->masks == (c->scoped ? MASKS : GROUPS)) {
        ERROR(c, "too many distinct guard masks");
        return -1;
    }
    memcpy(c->mask[c->masks], mask, CLARUS_RULE_MASK);
    return (int)c->masks++;
}

static int mask_id(segment_compiler *c, int field, char **words, int n)
{
    uint8_t mask[CLARUS_RULE_MASK] = { 0 };

    for (int j = 0; j < n; j++) {
        const char *word = words[j];
        int id;

        if (!is_phone(field)) {
            id = category(field, word);
            if (id < 0) {
                ERROR(c, "unknown %s '%s'", fields[field], word);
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
    return intern(c, mask);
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
    c->dc->segment_lines->spelling[ph] = c->line;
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

static void word16(uint8_t *p, unsigned value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static int operand(segment_compiler *c, int field, char *s)
{
    if (field >= RULE_SYL_SIZE) {
        long long v;
        if (strncmp(s, "under-", 6) || !clarus_datac_int(s + 6, 1, RULE_SINGLE - 1, &v))
            return -1;
        uint8_t mask[CLARUS_RULE_MASK] = { 0 };
        for (int k = 0; k < v; k++)
            mask[k >> 3] |= (uint8_t)(1u << (k & 7));
        int id = intern(c, mask);
        return id < 0 ? -1 : RULE_SINGLE + id;
    }

    /* A comma list has the same semantics as a named group. */
    char *items[RULE_SINGLE];
    int count = 0;
    while (s) {
        if (!*s || *s == ',' || count == RULE_SINGLE)
            return -1;
        items[count++] = s;
        s = strchr(s, ',');
        if (s)
            *s++ = 0;
    }
    unsigned before = c->masks;
    int id = mask_id(c, field, items, count);
    if (id < 0)
        return -1;
    int single = -1;
    for (int j = 0; j < RULE_SINGLE; j++)
        if (c->mask[id][j >> 3] & (1u << (j & 7))) {
            if (single >= 0)
                return RULE_SINGLE + id;
            single = j;
        }
    c->masks = before;
    return single;
}

static int sound_id(segment_compiler *c, const char *name)
{
    int id = clarus_datac_sound(c->dc, (const uint8_t *)name, strlen(name));
    if (id < 1 || id > UINT8_MAX) {
        ERROR(c, "unknown or unencodable sound '%s'", name);
        return -1;
    }
    return id;
}

/* Return a modification of the phone's spelling, or an explicit sequence.
   Sources use two reserved values before the phoneme inventory. */
static bool scoped_action(segment_compiler *c, char **w, int n)
{
    if (n < 1 || c->size + RULE_RECORD > sizeof c->code)
        return false;
    uint8_t *p = c->code + c->size;
    if (n == 1) {
        int op = !strcmp(w[0], "linked") ? RULE_LINKED : dc_name_find(actions, w[0]);
        if (op < 0)
            return false;
        *p++ = (uint8_t)op;
    } else if (n == 2 && !strcmp(w[0], "from")) {
        int src = phone(c, w[1]);
        if (src < 0)
            return false;
        *p++ = (uint8_t)(RULE_FROM + src);
    } else if (n == 2 && (!strcmp(w[0], "add") || !strcmp(w[0], "link"))) {
        int id = sound_id(c, w[1]);
        if (id < 0)
            return false;
        *p++ = !strcmp(w[0], "link") ? RULE_LINK : RULE_ADD;
        *p++ = (uint8_t)id;
    } else if (!strcmp(w[0], "emit") && n <= RULE_SOUNDS + 1) {
        *p++ = (uint8_t)(RULE_EMIT + n - 2);
        for (int i = 1; i < n; i++) {
            char *flag = strchr(w[i], '/');
            int onset = 0, src = -1;
            if (flag) {
                *flag++ = 0;
                onset = !strcmp(flag, "linked") ? 4 : dc_name_find(actions, flag);
                if (onset < 0 || !strcmp(flag, "mute"))
                    return false;
            }
            char *of = strchr(w[i], '=');
            if (of) {
                *of++ = 0;
                if (!strcmp(of, "inserted"))
                    src = -2;
                else if ((src = phone(c, of)) < 0)
                    return false;
            }
            int id = sound_id(c, w[i]);
            if (id < 0)
                return false;
            *p++ = (uint8_t)id;
            *p++ = (uint8_t)(src + 2);
            *p++ = (uint8_t)onset;
        }
    } else {
        return false;
    }
    c->size = (unsigned)(p - c->code);
    return true;
}

static bool close_guard(segment_compiler *c)
{
    unsigned at = c->guards[--c->depth];
    if (c->size == at + RULE_GUARD)
        return false;
    word16(c->code + at + 3, c->size - at - RULE_GUARD);
    return true;
}

static bool context_statement(segment_compiler *c, char **w, int n)
{
    if (!c->in_phone) {
        if (n < 2 || strcmp(w[0], "on"))
            return false;
        for (int j = 1; j < n; j++) {
            int ph = phone(c, w[j]);
            if (ph < 0 || c->offset[ph])
                return false;
            c->offset[ph] = c->size;
        }
        c->in_phone = true;
        return true;
    }
    if (!strcmp(w[0], "end") && n == 1) {
        if (c->blocks) {
            unsigned target = c->outer[--c->blocks];
            while (c->depth > target)
                if (!close_guard(c))
                    return false;
        } else {
            if (!c->ended)
                return false;
            c->in_phone = false;
        }
        c->ended = false;
        return true;
    }
    if (c->ended)
        return false;
    if (!strcmp(w[0], "otherwise")) {
        c->ended = true;
        return scoped_action(c, w + 1, n - 1);
    }
    bool within = !strcmp(w[0], "within");
    if (within ? n < 3 : strcmp(w[0], "when") != 0)
        return false;
    unsigned outer = c->depth, seen = 0;
    int k = 1;
    while (k + 1 < n && strcmp(w[k], "->")) {
        int field = dc_name_find(fields, w[k]);
        if (field < 0 || (seen & (1u << field)) ||
            c->depth == RULE_DEPTH || c->size + RULE_GUARD > sizeof c->code)
            return false;
        seen |= 1u << field;
        bool invert = *w[k + 1] == '!';
        int id = operand(c, field, w[k + 1] + invert);
        if (id < 0)
            return false;
        c->guards[c->depth++] = c->size;
        c->code[c->size] = (uint8_t)(RULE_IF | field | (invert ? RULE_NOT : 0));
        word16(c->code + c->size + 1, (unsigned)id);
        c->size += RULE_GUARD;
        k += 2;
    }
    if (within) {
        if (k != n)
            return false;
        c->outer[c->blocks++] = outer;
        return true;
    }
    if (k == 1 || k >= n || strcmp(w[k], "->") || !scoped_action(c, w + k + 1, n - k - 1))
        return false;
    while (c->depth > outer)
        if (!close_guard(c))
            return false;
    return true;
}


/* Each positive next-phone alternative supplies the sound to append.
   Preserve test order and instruction offsets by compiling the ordinary
   clauses in list order. All of them still point at this source line. */
static bool link_next(segment_compiler *c, char **w, int n)
{
    if (!c->in_phone || strcmp(w[0], "when") || n < 5 || strcmp(w[n - 2], "->"))
        return false;
    int slot = 0;
    for (int i = 1; i + 1 < n - 2; i += 2)
        if (!strcmp(w[i], "next"))
            slot = i + 1;
    if (!slot)
        return false;

    bool used[CLARUS_RULE_EDGE] = { false };
    char *value = w[slot];
    while (value) {
        char *end = strchr(value, ',');
        if (end)
            *end++ = 0;
        if (!*value || *value == '!' || *value == '$' || !strcmp(value, "edge"))
            return false;
        int id = phone(c, value);
        if (id < 0 || used[id])
            return false;
        used[id] = true;

        /* Parsing a comma list in another condition splits its text. */
        char *expanded[WORDS + 1];
        for (int i = 0; i < n - 1; i++)
            expanded[i] = i == slot ? value : strchr(w[i], ',') ? clarus_datac_strdup(c->dc, w[i]) : w[i];
        expanded[n - 1] = "link";
        expanded[n] = value;
        if (!context_statement(c, expanded, n + 1))
            return false;
        value = end;
    }
    return true;
}

static void statement(segment_compiler *c, char **w, int n)
{
    if (n < 0) {
        ERROR(c, "too many words in segment statement");
        return;
    }
    if (n == 0 || w[0][0] == '#')
        return;
    if (c->scoped) {
        if (n >= 2 && !strcmp(w[n - 2], "->") && !strcmp(w[n - 1], "link-next")) {
            if (!link_next(c, w, n))
                ERROR(c, "link-next needs a when rule with distinct literal next phones and matching sounds");
        } else if (!context_statement(c, w, n)) {
            ERROR(c, "invalid, misplaced or oversized segment context '%s'", w[0]);
        }
        return;
    }
    if (n == 1 && !strcmp(w[0], "contexts") && !c->size) {
        c->scoped = true;
        c->code[c->size++] = RULE_PLAIN;
        return;
    }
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
        if (c->groups == GROUPS || w[1][0] == '$') {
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
    } else if (!strcmp(w[0], "otherwise") || !strcmp(w[0], "when")) {
        bool from = n >= 3 && !strcmp(w[n - 2], "from");
        int end = n - (from ? 2 : 1);
        bool last = !strcmp(w[0], "otherwise");

        if (last ? end != 1 : end < 4 || (end & 1) || strcmp(w[end - 1], "->")) {
            ERROR(c, "invalid segment clause");
            return;
        }
        int action = from ? phone(c, w[n - 1]) : dc_name_find(actions, w[n - 1]);
        unsigned terms = last ? 0u : (unsigned)(end - 2) / 2u;
        unsigned seen = 0;

        if (action < 0 || terms > RULE_PREV2 || c->size + 2u + terms * 2u > CLARUS_RULE_LIMIT) {
            ERROR(c, "unknown action '%s' or segment program too large", w[n - 1]);
            return;
        }
        c->code[c->size++] = (uint8_t)terms;
        c->code[c->size++] = (uint8_t)(from ? RULE_FROM + action : action);
        for (unsigned j = 0; j < terms; j++) {
            const char *name = w[1 + j * 2];
            int field = dc_name_find(fields, name);

            if (field < 0 || field >= RULE_PREV2 || (seen & (1u << field))) {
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

static void note_source(segment_compiler *c, int apply)
{
    segment_debug *d = c->dc->segment_lines;
    if (c->size == (d->count ? d->locations[d->count - 1].end : 0))
        return;
    if (d->count == d->capacity) {
        /* At most one location for each byte in the bounded program. */
        d->capacity = d->capacity ? 2 * d->capacity : 32;
        segment_location *rows = clarus_datac_alloc(c->dc, d->capacity * sizeof *rows);
        if (d->count)
            memcpy(rows, d->locations, d->count * sizeof *rows);
        d->locations = rows;
    }
    d->locations[d->count++] = (segment_location){ c->size, c->line, apply };
}

typedef struct segment_pattern {
    struct segment_pattern *next;
    const char *name;
    int first;
} segment_pattern;

/* A pattern contains ordinary tests and actions, no on blocks or calls.
   Parse at its definition, then again at each application so the mask
   numbering, guard depth and offsets match a handwritten expansion. */
static int pattern_body(segment_compiler *c, int first, int apply)
{
    unsigned blocks = c->blocks, start = c->size;
    for (int i = first; i < c->file->nline; i++) {
        const clarus_datac_line *line = c->file->line + i;
        char *w[WORDS];
        /* Tokenization and comma lists modify the line. Reuse one buffer
           so repeated applications don't retain copies of the body. */
        size_t len = strlen(line->text) + 1;
        if (len > c->scratch_size) {
            c->scratch_size = len + len / 2;
            c->scratch = clarus_datac_alloc(c->dc, c->scratch_size);
        }
        memcpy(c->scratch, line->text, len);
        int n = clarus_datac_words(c->scratch, w, WORDS);
        c->line = line->no;
        if (n == 1 && !strcmp(w[0], "end") && c->blocks == blocks) {
            if (start == c->size)
                ERROR(c, "empty segment pattern");
            return i;
        }
        statement(c, w, n);
        if (c->dc->nerror)
            return i;
        if (apply)
            note_source(c, apply);
    }
    ERROR(c, "segment pattern needs a closing end");
    return c->file->nline;
}

static void program(segment_compiler *c)
{
    segment_pattern *patterns = NULL;
    for (int i = 0; i < c->file->nline && !c->dc->nerror; i++) {
        const clarus_datac_line *line = c->file->line + i;
        char *w[WORDS];
        int n = clarus_datac_words(line->text, w, WORDS);
        c->line = line->no;
        bool define = c->scoped && n == 2 && !strcmp(w[0], "pattern");
        bool apply = c->scoped && n == 2 && !strcmp(w[0], "apply");
        if (!define && !apply) {
            statement(c, w, n);
            note_source(c, 0);
            continue;
        }
        segment_pattern *p = patterns;
        while (p && strcmp(p->name, w[1]))
            p = p->next;
        if (define) {
            if (p || c->in_phone) {
                ERROR(c, "duplicate or misplaced segment pattern '%s'", w[1]);
                return;
            }
            p = clarus_datac_alloc(c->dc, sizeof *p);
            *p = (segment_pattern){ patterns, w[1], i + 1 };
            patterns = p;
            /* Check unused patterns too, leaving no instructions or masks. */
            unsigned size = c->size, masks = c->masks;
            c->in_phone = true;
            i = pattern_body(c, p->first, 0);
            c->size = size;
            c->masks = masks;
            c->in_phone = c->ended = false;
        } else if (!p || !c->in_phone || c->ended) {
            ERROR(c, "unknown or misplaced segment pattern '%s'", w[1]);
            return;
        } else {
            (void)pattern_body(c, p->first, c->line);
        }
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
    segment_debug *debug = clarus_datac_alloc(dc, sizeof *debug);
    debug->file = c->file;
    dc->segment_lines = debug;
    program(c);
    if (dc->nerror)
        return -1;
    c->line = 0;
    for (int i = 0; i < phones; i++)
        if (!c->mapped[i])
            ERROR(c, "missing spelling for phoneme '%.6s'", dc->phoneme[i].sym);
    if (c->scoped && c->in_phone)
        ERROR(c, "segment context needs a closing end");
    if (!c->scoped && !c->ended)
        ERROR(c, "segment program needs a final otherwise action");
    if (dc->nerror)
        return -1;

    size_t rows = 2u * (unsigned)phones, masks = c->masks * CLARUS_RULE_MASK;
    unsigned schema = c->scoped ? RULE_SCOPED : RULE_SEG_VERSION;
    size_t size = rows + (c->scoped ? 2 + rows : 1) + masks + c->size;
    uint8_t *bytes = clarus_datac_alloc(dc, size);
    uint8_t *dst = bytes + rows;

    memcpy(bytes, c->rows, rows);
    if (c->scoped) {
        word16(dst, c->masks);
        dst += 2;
    } else {
        *dst++ = (uint8_t)c->masks;
    }
    memcpy(dst, c->mask, masks);
    dst += masks;
    if (c->scoped)
        for (int i = 0; i < phones; i++, dst += 2)
            word16(dst, c->offset[i]);
    memcpy(dst, c->code, c->size);
    if (clarus_seg_open(&seg, bytes, size, (uint32_t)phones, (uint32_t)dc->nsound, schema)) {
        ERROR(c, "invalid or oversized segment program");
        return -1;
    }
    return clarus_datac_emit(dc, CLARUS_SEG_PROGRAM, bytes, size, (uint32_t)phones, schema);
}

const clarus_datac_kind clarus_datac_kind_segments = { "segments", CLARUS_DP_MODELS, compile, NULL };

/* Resolve the auxiliary flap prediction just as append_segments does.
   Compare the emitted source, even if the sound itself has not changed. */
static bool matches(const clarus_clm *model, int flap, const int32_t *v, const int16_t *result, int len)
{
    int width = 0;
    const int16_t *ref = clarus_clm_record(model, 0, v, &width, NULL);

    if (!ref || !len || width != len)
        return false;
    for (int j = 0; j < len; j++) {
        int32_t value = ref[j];

        if ((j == 2 || j == 5) && value == SEG_OF_FLAP &&
            (flap < 0 || clarus_clm_int(model, flap, v, &value, NULL)))
            return false;
        if (result[j] != value)
            return false;
    }
    return true;
}

/* A context program can read five neighbouring phones, two boundaries
   and multiple independent syllable properties. Enumerating their
   Cartesian product is impractical. Intersect the reference conditions
   first, then refine only at guards actually reached by each region.
   This recursion runs only on the host. A recursive VM split strictly
   decreases the number of remaining values on an axis. */
typedef struct segment_check {
    clarus_datac *dc;
    const clarus_clm *model;
    const clm_hdr *header;
    const clarus_seg_vm *seg;
    const uint8_t *nodes;
    uint32_t end, regions;
    uint64_t axis[RULE_INPUTS];
} segment_check;

static int32_t feature_value(int k, int v)
{
    return v == CLARUS_RULE_EDGE && k < RULE_SYL_SIZE ? CLARUS_FEAT_EDGE : v;
}

static bool compare_region(segment_check *q, unsigned at)
{
    int32_t v[CLARUS_FEAT_MAX] = { 0 };
    int16_t result[RULE_RECORD];
    unsigned clause = 0;
    for (int k = 0; k < RULE_INPUTS; k++) {
        int x = 0;
        while (!(q->axis[k] & (UINT64_C(1) << x)))
            x++;
        v[clarus_seg_feature[k]] = feature_value(k, x);
    }
    int len = clarus_run_segments(q->seg, v, result, &clause);
    if (at != clause || !matches(q->model, -1, v, result, len)) {
        char context[512];
        size_t used = 0;
        for (int k = 1; k < RULE_INPUTS && used + 32 < sizeof context; k++) {
            int32_t x = v[clarus_seg_feature[k]];
            const char *label = NULL;
            if (x == CLARUS_FEAT_EDGE)
                label = "edge";
            else if (is_phone(k))
                label = q->dc->phoneme[x].sym;
            int n = label ? snprintf(context + used, sizeof context - used, " %s=%.6s", fields[k], label) :
                            snprintf(context + used, sizeof context - used, " %s=%d", fields[k], (int)x);
            if (n < 0 || (size_t)n >= sizeof context - used)
                return false;
            used += (size_t)n;
        }
        const segment_debug *debug = q->dc->segment_lines;
        int line = clause ? location(debug, clause).line : debug->spelling[v[SEG_R_PH]];
        clarus_datac_error(q->dc, debug->file, line, "%s: instruction %u differs at phone %.6s%s",
                           q->dc->tag, clause, q->dc->phoneme[v[SEG_R_PH]].sym, context);
        return false;
    }
    return ++q->regions <= 1000000u;
}

static bool check_guards(segment_check *q, const uint8_t *pc)
{
    while (*pc & RULE_IF) {
        unsigned k = *pc & RULE_SLOT;
        uint64_t saved = q->axis[k], mask = 0;
        unsigned id = clarus_rule_word(pc + 1);
        if (id < RULE_SINGLE)
            mask = UINT64_C(1) << id;
        else
            memcpy(&mask, q->seg->vm.masks + (id - RULE_SINGLE) * CLARUS_RULE_MASK, sizeof mask);
        if (*pc & RULE_NOT)
            mask = ~mask;
        const uint8_t *yes = pc + RULE_GUARD, *no = yes + clarus_rule_word(pc + 3);
        if ((mask & saved) == saved) {
            pc = yes;
        } else if (!(mask & saved)) {
            pc = no;
        } else {
            q->axis[k] = saved & mask;
            if (!check_guards(q, yes))
                return false;
            q->axis[k] = saved & ~mask;
            if (!check_guards(q, no))
                return false;
            q->axis[k] = saved;
            return true;
        }
    }
    return compare_region(q, (unsigned)(pc - q->seg->vm.code));
}

static bool reference_regions(segment_check *q, uint32_t pos, const uint8_t *pc)
{
    uint8_t op;
    uint16_t feat;
    int32_t arg;
    uint32_t yes, no;
    if (!clm_v2_decode_node(q->nodes, q->end, pos, &op, &feat, &arg, &yes, &no))
        return false;
    if (op == CLM_N_LEAF)
        return check_guards(q, pc);
    int k = 0;
    while (k < RULE_INPUTS && clarus_seg_feature[k] != feat)
        k++;
    /* Counts above the last bin may only be grouped if the reference
       makes no distinction there either. */
    if (k == RULE_INPUTS || (k >= RULE_SYL_SIZE && (op != CLM_N_LT || arg >= RULE_SINGLE)))
        return false;
    uint64_t saved = q->axis[k], mask = 0;
    for (int i = 0; i < RULE_SINGLE; i++) {
        uint64_t bit = UINT64_C(1) << i;
        if (!(saved & bit))
            continue;
        int32_t v = feature_value(k, i);
        if (op == CLM_N_IN ? dc_set_test(q->header, (unsigned)arg, v) : op == CLM_N_LT ? v < arg : v == arg)
            mask |= bit;
    }
    q->axis[k] = mask;
    if (mask && !reference_regions(q, yes, pc))
        return false;
    q->axis[k] = saved & ~mask;
    if (q->axis[k] && !reference_regions(q, no, pc))
        return false;
    q->axis[k] = saved;
    return true;
}

static unsigned check_contexts(clarus_datac *dc, const clarus_clm *model, const dc_section *ref,
                               const clarus_seg_vm *seg)
{
    const clm_hdr *h = (const clm_hdr *)(const void *)ref->bytes;
    const clm_out *o = (const clm_out *)(const void *)(ref->bytes + h->tab[CLM_T_OUT].off);
    if (!clm_is_code(h->format) || o->set != CLARUS_FS_REALISE || o->type != CLM_O_TREE_REC ||
        clarus_clm_outputs(model) != 1)
        return 0;
    segment_check q = { .dc = dc, .model = model, .header = h, .seg = seg,
                        .nodes = ref->bytes + h->tab[CLM_T_NODE].off, .end = o->a + o->b };
    uint64_t edge = UINT64_C(1) << CLARUS_RULE_EDGE;
    for (int k = 1; k < RULE_INPUTS; k++) {
        if (is_phone(k))
            q.axis[k] = edge | ((UINT64_C(1) << seg->count) - 1);
        else if (k == RULE_BEFORE || k == RULE_AFTER)
            q.axis[k] = (1u << (CLARUS_JU_EDGE + 1)) - 1u;
        else if (k == RULE_PREV_CLASS || k == RULE_NEXT_CLASS)
            q.axis[k] = edge | ((1u << (CLARUS_CL_PAUSE + 1)) - 1u);
        else if (k >= RULE_SYL_SIZE)
            q.axis[k] = UINT64_MAX;
        else
            q.axis[k] = 15u | ((k == RULE_PREV_STRESS || k == RULE_NEXT_STRESS) ? edge : 0);
    }
    for (unsigned ph = 0; ph < seg->count; ph++) {
        q.axis[RULE_PH] = UINT64_C(1) << ph;
        if (!reference_regions(&q, o->a, seg->vm.code + clarus_rule_word(seg->offsets + 2 * ph)))
            return 0;
    }
    return q.regions;
}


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
    bool used[RULE_PREV2] = { false };

    if (!program)
        return 0;
    if (dc_section_find(dc, SEG_RULE_SECTION) || (reference && !check)) {
        clarus_datac_error(dc, NULL, 0, "use --check to compare segment sources, or supply only one");
        return -1;
    }
    if (!reference)
        return 0;
    if (dc->schema_file ||
        clarus_seg_open(&seg, program->bytes, program->size, (uint32_t)n, (uint32_t)dc->nsound, program->schema) ||
        clarus_clm_open(&model, reference->bytes, reference->size, clarus_datac_schema, dc) ||
        clarus_clm_find(&model, "seg") != 0 ||
        (clarus_clm_outputs(&model) != 1 &&
         (clarus_clm_outputs(&model) != 2 || clarus_clm_find(&model, "flap") != 1))) {
        clarus_datac_error(dc, NULL, 0, "comparison needs seg, optional flap and the built-in feature schema");
        return -1;
    }
    if (seg.offsets) {
        unsigned regions = check_contexts(dc, &model, reference, &seg);
        if (!regions) {
            clarus_datac_error(dc, NULL, 0, "could not verify independent segment contexts");
            return -1;
        }
        printf("%s: %u matching segment regions, %zu model bytes to %zu program bytes\n",
               dc->tag, regions, reference->size, program->size);
        return 0;
    }
    int flap = clarus_clm_find(&model, "flap");

    /* Include every input either side can depend on. A newly added guard
       must be checked even if the old model never read that feature. */
    for (int i = 0; clarus_clm_uses(&model, i, &set, &index, NULL); i++) {
        int slot = 0;

        while (slot < RULE_PREV2 && clarus_seg_feature[slot] != index)
            slot++;
        if (set != CLARUS_FS_REALISE || slot == RULE_PREV2) {
            clarus_datac_error(dc, NULL, 0, "reference reads an input outside the segment rule domain");
            return -1;
        }
        used[slot] = true;
    }
    for (const uint8_t *pc = seg.vm.code; *pc; pc += 2 + 2 * pc[0])
        for (int k = 0; k < pc[0]; k++)
            used[pc[2 + 2 * k]] = true;
    int limits[RULE_PREV2] = {
        n, n + 1, n + 1, CLARUS_JU_EDGE + 1,
        used[RULE_STRESS] ? 4 : 1, used[RULE_NEXT_CLASS] ? CLARUS_CL_PAUSE + 2 : 1
    };
    int ids[RULE_PREV2] = { 0 };

    for (;;) {
        int16_t result[RULE_RECORD];
        unsigned clause = 0;

        for (int k = 0; k < RULE_PREV2; k++) {
            bool edge = ((k == RULE_PREV || k == RULE_NEXT) && ids[k] == n) ||
                        (k == RULE_NEXT_CLASS && ids[k] > CLARUS_CL_PAUSE);

            features[clarus_seg_feature[k]] = edge ? CLARUS_FEAT_EDGE : ids[k];
        }
        int len = clarus_run_segments(&seg, features, result, &clause);

        if (!matches(&model, flap, features, result, len)) {
            int a = ids[RULE_PREV], b = ids[RULE_NEXT], cls = ids[RULE_NEXT_CLASS];

            const segment_debug *debug = dc->segment_lines;
            clarus_datac_error(dc, debug->file, location(debug, action_offset(&seg, clause)).line,
                "%s: clause %u differs at phone %.6s, previous %.6s, next %.6s, boundary %s, stress %s, next-class %s",
                dc->tag, clause + 1, dc->phoneme[ids[RULE_PH]].sym, a == n ? "edge" : dc->phoneme[a].sym,
                b == n ? "edge" : dc->phoneme[b].sym, boundaries[ids[RULE_BEFORE]], stresses[ids[RULE_STRESS]],
                cls > CLARUS_CL_PAUSE ? "edge" : dc_class_name[cls]);
            return -1;
        }
        contexts++;
        int k = RULE_PREV2 - 1;
        while (k >= 0 && ++ids[k] == limits[k]) {
            ids[k] = 0;
            k--;
        }
        if (k < 0)
            break;
    }
    printf("%s: %u matching contexts, %zu model bytes to %zu program bytes\n",
           dc->tag, contexts, reference->size, program->size);
    return 0;
}

static void explain_location(const segment_debug *debug, const clarus_seg_vm *seg, unsigned ph, unsigned off)
{
    const char *path = debug->file->path;
    printf("spelling %s:%d\n", path, debug->spelling[ph]);
    if (seg->offsets && !off)
        return; /* implicit plain spelling */
    segment_location selected = location(debug, off);
    int action = selected.line;
    if (selected.apply)
        printf("apply %s:%d\n", path, selected.apply);
    if (seg->offsets) {
        /* In a validated program only enclosing guards can lead to this
           action. Skip siblings and report each conjunction just once. */
        unsigned at = clarus_rule_word(seg->offsets + 2 * ph);
        int last = 0;
        while (at < off) {
            unsigned end = at + RULE_GUARD + clarus_rule_word(seg->vm.code + at + 3);
            if (end <= off) {
                at = end;
                continue;
            }
            int line = location(debug, at).line;
            if (line != action && line != last)
                printf("within %s:%d\n", path, line);
            last = line;
            at += RULE_GUARD;
        }
    }
    printf("action %s:%d\n", path, action);
}

/* Explain the same instruction and spelling that live synthesis uses.
   The inventory is in the pack, so a saved pack needs no sources. */
int dc_explain_segments(clarus_datac *dc, const clarus_pack *pack, char *const *assign, int nassign)
{
    const clarus_pk_dirent *p = clarus_pack_find(pack, CLARUS_SEG_PROGRAM);
    const clarus_pk_dirent *ph = clarus_pack_find(pack, "phonemes");
    const clarus_pk_dirent *snd = clarus_pack_find(pack, "sounds");
    clarus_seg_vm seg;
    int16_t record[RULE_RECORD];
    uint8_t input[RULE_INPUTS] = { 0, CLARUS_RULE_EDGE, CLARUS_RULE_EDGE, CLARUS_JU_NONE, 0, CLARUS_RULE_EDGE };
    unsigned seen = 0, clause = 0;

    if (!p || !ph || !snd || ph->count > CLARUS_RULE_EDGE ||
        ph->size != ph->count * sizeof(clarus_pk_phoneme) || snd->size != snd->count * sizeof(clarus_pk_sound) ||
        ph->count != p->count ||
        clarus_seg_open(&seg, clarus_pack_data(pack, p), p->size, ph->count, snd->count, p->schema)) {
        fprintf(stderr, "clarus-datac: missing or invalid segment program or inventory\n");
        return -1;
    }
    input[RULE_PREV2] = input[RULE_NEXT2] = input[RULE_NEXT3] = CLARUS_RULE_EDGE;
    input[RULE_PREV_CLASS] = input[RULE_PREV_STRESS] = input[RULE_NEXT_STRESS] = CLARUS_RULE_EDGE;
    input[RULE_SYL_SIZE] = 1;
    const clarus_pk_phoneme *phones = clarus_pack_data(pack, ph);
    const clarus_pk_sound *sounds = clarus_pack_data(pack, snd);
    for (int i = 0; i < nassign; i++) {
        char *name = clarus_datac_strdup(dc, assign[i]);
        char *value = strchr(name, '=');
        int key, id = -1;

        if (value)
            *value++ = '\0';
        key = dc_name_find(fields, name);
        if (!value || key < 0 || (!seg.offsets && key >= RULE_PREV2) || (seen & (1u << key))) {
            fprintf(stderr, "clarus-datac: unknown or repeated segment input '%s'\n", assign[i]);
            return -1;
        }
        seen |= 1u << key;
        if (!is_phone(key))
            id = category(key, value);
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
    unsigned off = action_offset(&seg, clause);
    const uint8_t *pc = seg.vm.code + off;
    if (dc->segment_lines)
        explain_location(dc->segment_lines, &seg, input[RULE_PH], off);
    if (seg.offsets) {
        unsigned op = *pc;
        printf("instruction %u  ", clause);
        if (op >= RULE_EMIT)
            puts("emit");
        else if (op >= RULE_ADD)
            puts(op == RULE_ADD ? "add" : op == RULE_LINK ? "link" : "linked");
        else if (op >= RULE_FROM)
            printf("from %.6s\n", phones[op - RULE_FROM].sym);
        else
            puts(actions[op]);
    } else {
        if (pc[1] >= RULE_FROM)
            printf("clause %u  from %.6s\n", clause + 1, phones[pc[1] - RULE_FROM].sym);
        else
            printf("clause %u  %s\n", clause + 1, actions[pc[1]]);
    }
    for (int j = 0; j < record[0]; j++) {
        int src = record[2 + j * 3], onset = record[3 + j * 3];
        printf("sound %.5s  source %.*s  onset %s%s\n", sounds[record[1 + j * 3]].name,
               src < 0 ? 8 : (int)sizeof phones[src].sym,
               src == -2 ? "inserted" : src == -1 ? "none" : phones[src].sym,
               actions[onset & 3], onset & 4 ? "  linked" : "");
    }
    printf("record");
    for (int j = 0; j < width; j++)
        printf(" %d", (int)record[j]);
    putchar('\n');
    return 0;
}
