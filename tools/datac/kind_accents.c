/*
 * Ordered accent rules. Field order comes from model/pitch_law.c. The
 * paired model supplies the attribute layout and an independent oracle.
 */
#include <string.h>

#include "dc_accent.h"
#include "model/pitch.h"

/* The attribute vectors for different targets do not share one order.
   The first height layout even swaps the clash and phrase flags. */
static const char *const low_fields[] = {
    "series", "words-left", "clash", "gap", "previous-minimum", "initial-us-low", "initial-de-low",
    "first-phrase", "phrase-type", "level", "break", "verb", "before-main", NULL
};
static const char *const high_fields[] = {
    "series", "level", "words-left", "first-phrase", "verb", "before-main", "phrase-type", "break",
    "clash", "gap", "previous-minimum", "initial-us-low", "initial-de-low", NULL
};
static const char *const post_fields[] = {
    "series", "first-phrase", "clash", "words-left", "break", "phrase-type", "level", "gap",
    "previous-minimum", "verb", "before-main", "initial-us-low", "initial-de-low", NULL
};
static const char *const early_low_fields[] = {
    "first-accent", "words-left", "clash", "first-phrase", "phrase-type", NULL
};
static const char *const early_high_fields[] = {
    "first-accent", "words-left", "first-phrase", "clash", "phrase-type", NULL
};
static const char *const opening_fields[] = {
    "first-phrase", "phrase-type", "sole-accent", "start-length", "accent-onset", "initial-stress",
    "late-start", NULL
};
static const char *const second_fields[] = {
    "first-phrase", "start-length", "accent-onset", "phrase-type", "sole-accent", "initial-stress",
    "late-start", NULL
};
static const char *const ending_fields[] = {
    "slot", "count", "rank", "nuclear", "phrase-type", "tone", "boundary", "after-main", "prestress",
    "onset-size", "preceding-accent", "word-after-main", "next-nuclear", "vowel-start", "gap", NULL
};
static const char *const link_fields[] = {
    "word-class", "next-class", "separator", "next-level", "vowels-to-next", "after-next-class",
    "previous-class", "previous-level", "previous-type", "first-word", "phrase-tone", "word-type",
    "stress-position", "word-tail", NULL
};
static const char *const timing_fields[] = {
    "rank", "count", "slot", "nuclear", "phrase-type", "closed", "word-final", "after", "before",
    "onset-size", "previous-onset", "phrase-final", "end-closed", "start-closed", "onset-flag",
    "previous-glide", "main-position", "coda", "next-onset", "glide-two-ahead", "de-low", "us-low",
    "opening-vowel", "clash", "word-tail", "intervening", "post-low-offset", "post-low-glide",
    "accents-before", "next-stress", "previous-target", "oral-closure", NULL
};
static const char *const flags[] = {
    "before-main", "clash", "closed", "end-closed", "first-accent", "first-phrase", "first-word",
    "glide-two-ahead", "initial-de-low", "initial-stress", "initial-us-low", "late-start", "next-stress",
    "onset-flag", "oral-closure", "phrase-final", "post-low-glide", "previous-glide", "previous-minimum",
    "previous-target", "sole-accent", "start-closed", "word-after-main", "word-final", NULL
};
static const char *const spans[CLARUS_LAW_SPANS] = {
    "here.vowel", "here.first-interior", "here.first-total", "here.first-lead",
    "here.final-consonant", "here.before-vowel", "here.vowel-total", "here.following-lead",
    "here.before-vowel-total", "here.first-whole-lead", "previous.vowel", "previous.first-interior",
    "previous.first-total", "previous.first-lead", "previous.final-consonant", "previous.before-vowel",
    "previous.vowel-total", "previous.following-lead", "previous.before-vowel-total", "previous.first-whole-lead",
    "next.vowel", "next.first-interior", "next.first-total", "next.first-lead",
    "next.final-consonant", "next.before-vowel", "next.vowel-total", "next.following-lead",
    "next.before-vowel-total", "next.first-whole-lead", "next2.vowel", "next2.first-interior",
    "next2.first-total", "next2.first-lead", "next2.final-consonant", "next2.before-vowel",
    "next2.vowel-total", "next2.following-lead", "next2.before-vowel-total", "next2.first-whole-lead",
    "phrase-start.vowel", "phrase-start.first-interior", "phrase-start.first-total", "phrase-start.first-lead",
    "phrase-start.final-consonant", "phrase-start.before-vowel", "phrase-start.vowel-total", "phrase-start.following-lead",
    "phrase-start.before-vowel-total", "phrase-start.first-whole-lead", "phrase-end.vowel", "phrase-end.first-interior",
    "phrase-end.first-total", "phrase-end.first-lead", "phrase-end.final-consonant", "phrase-end.before-vowel",
    "phrase-end.vowel-total", "phrase-end.following-lead", "phrase-end.before-vowel-total", "phrase-end.first-whole-lead",
    "word-end.vowel", "word-end.first-interior", "word-end.first-total", "word-end.first-lead",
    "word-end.final-consonant", "word-end.before-vowel", "word-end.vowel-total", "word-end.following-lead",
    "word-end.before-vowel-total", "word-end.first-whole-lead", "next-word.vowel", "next-word.first-interior",
    "next-word.first-total", "next-word.first-lead", "next-word.final-consonant", "next-word.before-vowel",
    "next-word.vowel-total", "next-word.following-lead", "next-word.before-vowel-total", "next-word.first-whole-lead",
    NULL, NULL, "here.de-nucleus", "previous.de-nucleus",
    "next.de-nucleus", "next2.de-nucleus", "phrase-start.de-nucleus", "phrase-end.de-nucleus",
    "word-end.de-nucleus", "next-word.de-nucleus", "here.en-nucleus", "previous.en-nucleus",
    "next.en-nucleus", "next2.en-nucleus", "phrase-start.en-nucleus", "phrase-end.en-nucleus",
    "word-end.en-nucleus", "next-word.en-nucleus", "de-low", "de-low-total",
    "us-low", "us-low-total", "following-obstruent", "syllable.first",
    "syllable.last", "syllable.first-skip-lg", "syllable.first-skip-lg-reset", "syllable.last-skip-lg",
    "syllable.last-skip-lg-reset", "syllable.first-skip-nlg", "syllable.first-skip-nlg-reset", "syllable.last-skip-nlg",
    "syllable.last-skip-nlg-reset", "word.first", "word.last", "word.first-skip-lg",
    "word.first-skip-lg-reset", "word.last-skip-lg", "word.last-skip-lg-reset", "word.first-skip-nlg",
    "word.first-skip-nlg-reset", "word.last-skip-nlg", "word.last-skip-nlg-reset", "phrase.first",
    "phrase.last", "phrase.first-skip-lg", "phrase.first-skip-lg-reset", "phrase.last-skip-lg",
    "phrase.last-skip-lg-reset", "phrase.first-skip-nlg", "phrase.first-skip-nlg-reset", "phrase.last-skip-nlg",
    "phrase.last-skip-nlg-reset", "cluster.first", "cluster.last", "cluster.first-skip-lg",
    "cluster.first-skip-lg-reset", "cluster.last-skip-lg", "cluster.last-skip-lg-reset", "cluster.first-skip-nlg",
    "cluster.first-skip-nlg-reset", "cluster.last-skip-nlg", "cluster.last-skip-nlg-reset", "here.vowel-only",
    "here.vowel-nasal", "here.vowel-extended", "previous.vowel-only", "previous.vowel-nasal",
    "previous.vowel-extended", "next.vowel-only", "next.vowel-nasal", "next.vowel-extended",
    "next2.vowel-only", "next2.vowel-nasal", "next2.vowel-extended", "phrase-start.vowel-only",
    "phrase-start.vowel-nasal", "phrase-start.vowel-extended", "phrase-end.vowel-only", "phrase-end.vowel-nasal",
    "phrase-end.vowel-extended", "word-end.vowel-only", "word-end.vowel-nasal", "word-end.vowel-extended",
    "next-word.vowel-only", "next-word.vowel-nasal", "next-word.vowel-extended", "final-interior",
};

static const char *const slots[] = { "main", "next", "later", "final", "main-final", NULL };
static const struct {
    const char *label, *height, *time;
    const char *const *fields;
} kinds[] = {
    { "opening",        "law-i0",  "time-i0",  opening_fields },
    { "second-opening", "law-i1",  "time-i1",  second_fields },
    { "leading-low",    "law-lc",  "time-lc",  low_fields },
    { "stress-low",     "law-l",   "time-l",   low_fields },
    { "fallback-low",   "law-fb",  "time-fb",  low_fields },
    { "accent-high",    "law-h",   "time-h",   high_fields },
    { "following-low",  "law-pl",  "time-pl",  post_fields },
    { "ending",         "law-end", "time-end", ending_fields }
};

static const char *output_name(const char *label, bool timed)
{
    for (size_t i = 0; i < CLARUS_COUNT(kinds); i++)
        if (!strcmp(kinds[i].label, label))
            return timed ? kinds[i].time : kinds[i].height;
    return NULL;
}

static const char *const *fields(const char *name, int width)
{
    for (size_t i = 0; i < CLARUS_COUNT(kinds); i++) {
        if (!strcmp(kinds[i].time, name))
            return timing_fields;
        if (!strcmp(kinds[i].height, name)) {
            const char *const *f = kinds[i].fields;
            if (width == CLARUS_LAW_ATTRS_V1) {
                if (f == low_fields)
                    return early_low_fields;
                if (f == high_fields || f == post_fields)
                    return early_high_fields;
            }
            return f;
        }
    }
    return NULL;
}

/* Return a name for each position, including unused zero fields explicitly
   tested by two measured rules. */
static const char *field(const char *const *f, int k, char *scratch)
{
    if (f != timing_fields && k >= CLARUS_LAW_LINK) {
        k -= CLARUS_LAW_LINK;
        if (k < (int)CLARUS_COUNT(link_fields) - 1)
            return link_fields[k];
        k += CLARUS_LAW_LINK;
    } else {
        for (int i = 0; f[i]; i++)
            if (k == i)
                return f[i];
    }
    snprintf(scratch, 16, "padding%d", k);
    return scratch;
}

static int term(const char *const *f, int width, const char *s, int16_t *v)
{
    const char *eq = strchr(s, '=');
    long long value;
    char scratch[16];

    if (!eq || eq == s || !eq[1])
        return -1;
    for (int i = 0; i < width; i++) {
        const char *key = field(f, i, scratch);
        if (strlen(key) != (size_t)(eq - s) || strncmp(s, key, (size_t)(eq - s)))
            continue;
        if (!strcmp(key, "slot")) {
            int id = dc_name_find(slots, eq + 1);
            if (id < 0)
                return -1;
            *v = (int16_t)id;
        } else if (dc_name_find(flags, key) >= 0) {
            if (strcmp(eq + 1, "no") && strcmp(eq + 1, "yes"))
                return -1;
            *v = !strcmp(eq + 1, "yes");
        } else if (clarus_datac_int(eq + 1, -128, 127, &value) && (key != scratch || value == 0)) {
            *v = (int16_t)value;
        } else {
            return -1;
        }
        return i;
    }
    return -1;
}

static bool result(char **w, int n, bool timed, int *out)
{
    long long pct;
    size_t len;

    if (n == 1 && !strcmp(w[0], "model")) {
        *out = CLARUS_MATCH_DEFER;
        return true;
    }
    if (n != (timed ? 3 : 1))
        return false;
    len = strlen(w[0]);
    if (len < 2 || w[0][len - 1] != '%')
        return false;
    w[0][len - 1] = 0;
    if (!clarus_datac_int(w[0], timed ? 0 : -32766, timed ? 100 : INT16_MAX, &pct))
        return false;
    if (!timed) {
        *out = (int)pct;
        return true;
    }
    if (strcmp(w[1], "of"))
        return false;
    for (int i = 0; i < CLARUS_LAW_SPANS; i++)
        if (spans[i] && !strcmp(spans[i], w[2])) {
            *out = i | ((int)pct << 8);
            return true;
        }
    return false;
}

static void put_word(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static dc_accent *find(dc_accent *table, int count, const char *name)
{
    if (name)
        for (int i = 0; i < count; i++)
            if (table[i].name && !strcmp(table[i].name, name))
                return &table[i];
    return NULL;
}

static bool shape(const dc_accent *a, bool timed)
{
    if (!a->width || a->ref[0] < 1 || a->ref[0] > CLARUS_MATCH_FIELDS)
        return false;
    return a->signature_only ? a->width == 1 : a->width > 1 && (a->width - 1) % (a->ref[0] + 1 + timed) == 0;
}

/* One bounded emitter per file. Keep only the code and source offsets
   used by the finished table, including an even record length. */
static void finish(clarus_datac *dc, dc_accent *a, dc_accent *table, int count)
{
    unsigned size = a->size;
    uint8_t *code = clarus_datac_alloc(dc, size + (size & 1u));
    int *lines = clarus_datac_alloc(dc, size * sizeof *lines);
    memcpy(code, a->code, size);
    memcpy(lines, a->line, size * sizeof *lines);
    for (int i = 0; i < count; i++) {
        if (table[i].ref != a->ref || !table[i].code)
            continue;
        table[i].code = code;
        table[i].line = lines;
        table[i].size = size;
    }
}

void dc_accents_compile(clarus_datac *dc, dc_accent *table, int count)
{
    const clarus_datac_file *file = dc->accents;
    dc_accent *a = NULL;
    uint8_t *buffer = clarus_datac_alloc(dc, 65536);
    int *lines = clarus_datac_alloc(dc, 65536 * sizeof *lines);
    const char *const *schema = NULL;
    struct block {
        uint32_t held;
        unsigned start;
        bool closed;
    } stack[CLARUS_MATCH_FIELDS + 1] = { { 0 } };
    int depth = 0, line = 0;
    bool timed = false;

#define FAIL(...) do { clarus_datac_error(dc, file, line, __VA_ARGS__); return; } while (0)
    dc_alternatives arms = { 0 };
    for (int i = 0; i < file->nline; i += !arms.next) {
        char *w[CLARUS_MATCH_FIELDS + 6];
        int n = dc_rule_words(dc, &arms, file->line[i].text, w, CLARUS_COUNT(w));
        line = file->line[i].no;
        if (!n || (n > 0 && w[0][0] == '#'))
            continue;
        if (n < 0)
            FAIL("too many words or invalid alternatives in accent instruction");
        if (!strcmp(w[0], "height") || !strcmp(w[0], "time")) {
            if (depth || (a && !stack[0].closed))
                FAIL("finish the preceding accent rule with end or otherwise");
            if (a)
                finish(dc, a, table, count);
            if (n < 2)
                FAIL("missing target name");
            timed = !strcmp(w[0], "time");
            a = find(table, count, output_name(w[1], timed));
            if (!a || a->code || !shape(a, timed))
                FAIL("missing, invalid or repeated %s target '%s'", w[0], w[1]);
            schema = fields(a->name, a->ref[0]);
            for (int j = 0; j < count; j++)
                if (table[j].ref == a->ref && table[j].code)
                    FAIL("shared targets must be listed on one heading");
            a->code = buffer;
            a->line = lines;
            a->line[0] = line;
            a->code[0] = (uint8_t)a->ref[0];
            a->code[1] = (uint8_t)timed;
            a->size = 2;
            stack[0].closed = false;
            for (int j = 2; j < n; j++) {
                dc_accent *alias = find(table, count, output_name(w[j], timed));
                if (!alias || alias->code || alias->ref != a->ref || fields(alias->name, alias->ref[0]) != schema)
                    FAIL("target '%s' does not share the selected table", w[j]);
                alias->code = a->code;
                alias->line = a->line;
            }
            continue;
        }
        if (!a)
            FAIL("expected height or time followed by a target name");
        if (!strcmp(w[0], "end")) {
            if (!depth || n != 1 || a->size == stack[depth].start)
                FAIL("unmatched end or empty accent block");
            unsigned start = stack[depth--].start;
            put_word(a->code + start - 2, a->size - start);
            continue;
        }
        if (stack[depth].closed)
            FAIL("instruction after otherwise in the same block");
        bool block = !strcmp(w[0], "if"), last = !strcmp(w[0], "otherwise");
        if (!block && !last && strcmp(w[0], "when"))
            FAIL("unknown accent instruction '%s'", w[0]);
        int arrow = 1, answer = 0;
        while (arrow < n && strcmp(w[arrow], "->"))
            arrow++;
        if ((arrow == 1) != last || (block ? arrow != n : arrow == n))
            FAIL("expected conditions on if or when, and -> only on answers");
        if (!block && !result(w + arrow + 1, n - arrow - 1, timed, &answer))
            FAIL("expected model or %s", timed ? "a percentage of a named span" : "a height percentage");
        unsigned pc = a->size;
        if (pc + 3 + 2u * (unsigned)(arrow - 1) > UINT16_MAX)
            FAIL("accent program exceeds 65535 bytes");
        a->line[pc] = line;
        a->size++;
        uint32_t held = stack[depth].held;
        for (int j = 1; j < arrow; j++) {
            int16_t v;
            int k = term(schema, a->code[0], w[j], &v);
            if (k < 0 || (held & (1u << k)))
                FAIL("unknown, invalid or repeated condition '%s'", w[j]);
            held |= 1u << k;
            bool extra = v < 0 || v > 6;
            a->code[a->size++] = (uint8_t)(k * 8 + (extra ? 7 : v));
            if (extra)
                a->code[a->size++] = (uint8_t)v;
        }
        a->code[pc] = (uint8_t)((block ? 128u : 0u) | (a->size - pc - 1));
        put_word(a->code + a->size, (unsigned)answer);
        a->size += 2;
        if (block) {
            if (depth == CLARUS_MATCH_FIELDS)
                FAIL("too many nested accent conditions");
            stack[++depth] = (struct block){ held, a->size, false };
        } else if (last) {
            stack[depth].closed = true;
        }
    }
    if (depth || !a || !stack[0].closed)
        FAIL("incomplete accent program, check end and final otherwise");
    finish(dc, a, table, count);
    for (int i = 0; i < count; i++) {
        dc_accent *p = table + i;
        if (!p->name)
            continue;
        if (!p->code)
            FAIL("missing accent target for %s", p->name);
    }
#undef FAIL
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    if (nfile != 1 || file[0]->kind_arg) {
        clarus_datac_error(dc, file[0], 0, "expected one measured accent file");
        return -1;
    }
    dc->accents = file[0];
    return 0;
}

const clarus_datac_kind clarus_datac_kind_accents = { "accents", CLARUS_DP_SETUP, compile, NULL };

/* Recover a complete ordered list from a validated program. Used both for
   independent comparison and for the original --eval record interface.
   Missing conditions expand to the model's wildcard, including in rows
   shadowed by earlier rules. */
typedef struct cursor {
    unsigned pos, depth;
    unsigned limit[CLARUS_MATCH_FIELDS + 1];
    int16_t conditions[CLARUS_MATCH_FIELDS + 1][CLARUS_MATCH_FIELDS];
} cursor;

static void start(cursor *c, const clarus_match *p)
{
    c->pos = 2;
    c->depth = 0;
    c->limit[0] = p->size;
    for (int k = 0; k < p->code[0]; k++)
        c->conditions[0][k] = CLARUS_LAW_ANY;
}

static unsigned next_answer(cursor *c, const clarus_match *p, int16_t *row)
{
    const uint8_t *code = p->code;
    unsigned n = code[0];

    while (c->pos < p->size) {
        while (c->depth && c->limit[c->depth] == c->pos)
            c->depth--;
        unsigned pc = c->pos, op = code[c->pos++], end = c->pos + (op & 127u);
        memcpy(row, c->conditions[c->depth], n * sizeof *row);
        while (c->pos < end) {
            unsigned word = code[c->pos++];
            row[word >> 3] = (word & 7) == 7 ? (int8_t)code[c->pos++] : (int16_t)(word & 7);
        }
        unsigned value = code[end] | ((unsigned)code[end + 1] << 8);
        c->pos = end + 2;
        if (op & 128u) {
            c->limit[++c->depth] = c->pos + value;
            memcpy(c->conditions[c->depth], row, n * sizeof *row);
            continue;
        }
        row[n] = (int16_t)value;
        if (code[1]) {
            row[n + 1] = 0;
            if (row[n] != CLARUS_LAW_TREES) {
                row[n] = code[end];
                row[n + 1] = code[end + 1];
            }
        }
        return pc;
    }
    return 0;
}

static int reference(const dc_accent *a, const int16_t *v)
{
    int n = a->ref[0], timed = a->code[1];
    for (int r = 1; r < a->width; r += n + 1 + timed) {
        const int16_t *row = a->ref + r;
        int k = 0;
        while (k < n && (row[k] == CLARUS_LAW_ANY || row[k] == v[k]))
            k++;
        if (k == n)
            return timed && row[n] != CLARUS_LAW_TREES ? row[n] + 256 * row[n + 1] : row[n];
    }
    return CLARUS_LAW_TREES;
}

void dc_accent_check(clarus_datac *dc, const dc_accent *a, const clarus_match *p)
{
    int16_t row[CLARUS_MATCH_FIELDS + 2], v[CLARUS_MATCH_FIELDS];
    int n = a->ref[0], stride = n + 1 + p->code[1], r = 1;
    cursor c;
    unsigned pc;

    if (p->code[0] != n || p->size != a->size) {
        clarus_datac_error(dc, dc->accents, a->line[0], "wrong layout for %s", a->name);
        return;
    }
    start(&c, p);
    while ((pc = next_answer(&c, p, row)) != 0) {
        if (r >= a->width || memcmp(row, a->ref + r, (size_t)stride * sizeof *row)) {
            clarus_datac_error(dc, dc->accents, a->line[pc], "%s differs from pitch model at row %d",
                               a->name, (r - 1) / stride + 1);
            return;
        }
        /* Exercise the engine independently. Overlap can make a witness
           hit an earlier answer, so use the full reference scan. */
        for (int k = 0; k < n; k++)
            v[k] = row[k] == CLARUS_LAW_ANY ? 0 : row[k];
        if (clarus_match_run(p, v, NULL) != reference(a, v)) {
            clarus_datac_error(dc, dc->accents, a->line[pc], "incorrect match for %s", a->name);
            return;
        }
        r += stride;
    }
    if (r != a->width) {
        clarus_datac_error(dc, dc->accents, a->line[0], "missing rows for %s", a->name);
        return;
    }
    printf("%s: %s matches %d ordered rows, %d record bytes to %u program bytes\n",
           dc->tag, a->name, (r - 1) / stride, 2 * a->width, p->size);
}

void dc_accent_eval(const clarus_clm *m, int out)
{
    clarus_match program;
    cursor c;
    int16_t row[CLARUS_MATCH_FIELDS + 2];
    if (!clarus_clm_program(m, out, true, &program) && !clarus_clm_program(m, out, false, &program))
        return;
    start(&c, &program);
    printf("= %u", (unsigned)program.code[0]);
    while (next_answer(&c, &program, row))
        for (int k = 0; k < program.code[0] + 1 + program.code[1]; k++)
            printf(" %d", (int)row[k]);
    printf(" @0\n");
}

/* Only --explain accepts a raw trace. The rule syntax still requires named fields.
   The same accent can have different layouts in different languages. Choose the
   attributes exactly as clarus_pitch_law_height does. */
static bool trace_attributes(char *p, int width, int16_t *v)
{
    const int first = width == CLARUS_LAW_ATTRS_V1 ? 0 : CLARUS_LAW_ATTRS_V1;
    const int count = CLARUS_LAW_ATTRS_V1 + CLARUS_LAW_ATTRS;
    for (int i = 0; i < count; i++) {
        char *end = strchr(p, ',');
        long long value;
        if ((end != NULL) != (i + 1 < count))
            return false;
        if (end != NULL)
            *end = '\0';
        bool ok = clarus_datac_int(p, INT16_MIN, INT16_MAX, &value);
        if (end != NULL) {
            *end = ',';
            p = end + 1;
        }
        if (!ok)
            return false;
        if (i >= first && i < first + width)
            v[i - first] = (int16_t)value;
    }
    return true;
}

int dc_accent_explain(const clarus_clm *m, int out, const dc_dbg_out *debug, char *const *args, int n)
{
    const char *name = clarus_clm_output_name(m, out);
    bool timed = !strncmp(name, "time-", 5);
    int16_t v[CLARUS_MATCH_FIELDS] = { 0 }, row[CLARUS_MATCH_FIELDS + 2];
    uint32_t seen = 0, match = 0;
    clarus_match program;
    cursor c;
    unsigned pc, rank = 0;
    const char *const *schema;

    if (!clarus_clm_program(m, out, timed, &program) || !(schema = fields(name, program.code[0]))) {
        fprintf(stderr, "clarus-datac: unknown accent layout '%s'\n", name);
        return -1;
    }
    if (!timed && n == 1 && !strncmp(args[0], "trace=", 6)) {
        if (!trace_attributes(args[0] + 6, program.code[0], v)) {
            fprintf(stderr, "clarus-datac: invalid accent height trace\n");
            return -1;
        }
        n = 0;
    }
    for (int j = 0; j < n; j++) {
        int16_t x;
        int k = term(schema, program.code[0], args[j], &x);
        if (k < 0 || (seen & (1u << k))) {
            fprintf(stderr, "clarus-datac: unknown, invalid or repeated condition '%s'\n", args[j]);
            return -1;
        }
        seen |= 1u << k;
        v[k] = x;
    }
    int value = clarus_match_run(&program, v, &match);
    start(&c, &program);
    while ((pc = next_answer(&c, &program, row)) != 0) {
        rank++;
        if (pc == match)
            break;
    }
    printf("model/pitch %s: ", name);
    if (value == CLARUS_MATCH_DEFER)
        printf("model");
    else if (!timed)
        printf("%d%%", value);
    else if ((value & 255) < CLARUS_LAW_SPANS && spans[value & 255])
        printf("%d%% of %s", value >> 8, spans[value & 255]);
    else
        printf("invalid span %d", value & 255);
    if (!pc) {
        printf(" (no rule matched)\n");
        return 0;
    }
    printf(" (entry 0 of 1, rule %u", rank);
    if (debug && pc < (unsigned)debug->nnode)
        printf(", %s:%d", debug->source, debug->node_line[pc]);
    printf(")\n");
    bool any = false;
    for (int i = 0; i < program.code[0]; i++) {
        char scratch[16];
        if (row[i] == CLARUS_LAW_ANY)
            continue;
        const char *key = field(schema, i, scratch);
        printf("  %s=", key);
        if (!strcmp(key, "slot") && row[i] >= 0 && (unsigned)row[i] < CLARUS_COUNT(slots) - 1)
            printf("%s", slots[row[i]]);
        else if (dc_name_find(flags, key) >= 0)
            printf("%s", row[i] ? "yes" : "no");
        else
            printf("%d", row[i]);
        any = true;
    }
    printf("%s\n", any ? "" : "  otherwise");
    return 0;
}
