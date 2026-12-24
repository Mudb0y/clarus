/*
 * pack/clm.c -- model container loader and integer evaluator (contract: pack/clm.h; layout:
 * pack/clm_int.h and docs/FORMATS.md). Evaluation uses pure integer arithmetic on a read-only
 * block with no allocations or mutable state, so one model serves all instances.
 *
 * Compiled into both the engine and the clarus-datac host tool, so it includes only pack/, base/,
 * and standard C library headers.
 */
#include <string.h>

#include "base/scratch.h"
#include "pack/clm.h"
#include "pack/clm_int.h"
#include "pack/pack.h"

/* ---- anchors --------------------------------------------------------------------------------- */

static const char anchor_name[][4] = {
    "S", "A", "F", "R", "B", "M", "PA", "NA", "NF", "NB", "N2A", "N2B", "N3A", "YNA",
    "YS", "YB", "NUS", "NUA", "NUB", "WS", "WB", "HS"
};
_Static_assert(CLARUS_COUNT(anchor_name) == CLARUS_AN_HS + 1, "a name for every anchor of clarus_anchor");
_Static_assert(CLARUS_AN_HS < CLARUS_AN_N, "the anchors fit the array a stage passes");
_Static_assert(CLARUS_AN_S == 0 && CLARUS_AN_A == 1 && CLARUS_AN_F == 2 && CLARUS_AN_R == 3 && CLARUS_AN_B == 4 &&
               CLARUS_AN_M == 5 && CLARUS_AN_PA == 6 && CLARUS_AN_NA == 7 && CLARUS_AN_NF == 8 && CLARUS_AN_NB == 9 &&
               CLARUS_AN_N2A == 10 && CLARUS_AN_N2B == 11 && CLARUS_AN_N3A == 12 && CLARUS_AN_YNA == 13 &&
               CLARUS_AN_YS == 14 && CLARUS_AN_YB == 15 && CLARUS_AN_NUS == 16 && CLARUS_AN_NUA == 17 &&
               CLARUS_AN_NUB == 18 && CLARUS_AN_WS == 19 && CLARUS_AN_WB == 20 && CLARUS_AN_HS == 21,
               "the names above are in the order of clarus_anchor");

const char *clarus_clm_anchor_name(int anchor)
{
    if (anchor < 0 || anchor >= (int)CLARUS_COUNT(anchor_name))
        return NULL;
    return anchor_name[anchor];
}

int clarus_clm_anchor_find(const char *name)
{
    if (name == NULL)
        return -1;
    for (int a = 0; a < (int)CLARUS_COUNT(anchor_name); a++)
        if (strcmp(anchor_name[a], name) == 0)
            return a;
    return -1;
}

/* ---- the feature hash ------------------------------------------------------------------------ */

uint32_t clarus_clm_feat_hash(uint32_t seed, int set, int index, const clarus_clm_feat *f)
{
    uint8_t b[5];

    b[0] = (uint8_t)set;
    b[1] = (uint8_t)((unsigned)index & 0xFFu);
    b[2] = (uint8_t)(((unsigned)index >> 8) & 0xFFu);
    b[3] = f->kind;
    b[4] = f->domain;
    seed = clarus_pack_hash(b, sizeof b, seed);
    return clarus_pack_hash(f->name, strlen(f->name) + 1, seed);   /* the name with its zero */
}

/* ---- reading the blob ------------------------------------------------------------------------ */

#define TAB(h, t, type) ((const type *)(const void *)((const uint8_t *)(h) + (h)->tab[t].off))
#define COUNT(h, t)     ((h)->tab[t].n)

static const clm_hdr *header(const clarus_clm *m)
{
    if (m == NULL || m->blob == NULL)
        return NULL;
    return (const clm_hdr *)(const void *)m->blob;
}

static const clm_out *output(const clm_hdr *h, int out)
{
    if (h == NULL || out < 0 || (uint32_t)out >= COUNT(h, CLM_T_OUT))
        return NULL;
    return TAB(h, CLM_T_OUT, clm_out) + out;
}

static uint32_t record_count(const clm_hdr *h)
{
    return COUNT(h, CLM_T_RECOFF) > 0 ? COUNT(h, CLM_T_RECOFF) - 1 : 0;
}

/* ---- opening: the whole blob is checked here, once ------------------------------------------- */

enum { CHECK_DEPTH = 256 };      /* the deepest tree check_tree_v2 follows */

typedef struct checker {
    const clm_hdr *h;
    uint32_t       used[CLARUS_CLM_SETS][CLARUS_CLM_POS_MAX / 32];    /* a bit per feature read */
    uint32_t      *end_stack;      /* room for CHECK_DEPTH ends, for check_tree_v2 */
    uint32_t      *yes_test;       /* and, beside each end, the test whose "yes" subtree it ends
                                      (format 3; NO_TEST for the end of the tree) */
    uint32_t      *yes_from;       /* and the leaves seen before that subtree began */
} checker;

#define NO_TEST 0xFFFFFFFFu

static bool feature_used(const checker *k, unsigned set, unsigned pos)
{
    if (set >= CLARUS_CLM_SETS || pos >= CLARUS_CLM_POS_MAX)
        return false;
    return (k->used[set][pos / 32] >> (pos % 32)) & 1u;
}

/* n elements from `first` lie inside a table of `count`. */
static bool in_table(uint64_t first, uint64_t n, uint32_t count)
{
    return first <= count && n <= count - first;
}

static bool check_header(const clm_hdr *h, size_t len)
{
    uint32_t hsize;

    /* The smallest header is read first: format and size lie in it whatever the format. */
    if (len < clm_hdr_size(CLARUS_CLM_FORMAT_V1) || memcmp(h->magic, CLM_MAGIC, 4) != 0 ||
        (h->format != CLARUS_CLM_FORMAT_V1 && !clm_is_code(h->format)))
        return false;
    hsize = clm_hdr_size(h->format);
    if ((size_t)h->size != len || len < hsize)
        return false;
    for (int t = 0; t < clm_tables(h->format); t++) {
        const clm_span *s = &h->tab[t];

        if ((s->off & 3u) != 0 || s->off < hsize || s->off > h->size)
            return false;
        if (clm_table_bytes(h->format, t, s->n) > h->size - s->off)
            return false;
    }
    if (COUNT(h, CLM_T_STR) > 0 && TAB(h, CLM_T_STR, char)[COUNT(h, CLM_T_STR) - 1] != '\0')
        return false;
    return true;
}

static bool check_records(const clm_hdr *h)
{
    uint32_t n = COUNT(h, CLM_T_RECOFF);

    if (n == 0)
        return COUNT(h, CLM_T_RECVAL) == 0;
    uint32_t prev = clm_record_offset(h, 0);
    if (prev != 0)
        return false;
    for (uint32_t i = 1; i < n; i++) {
        uint32_t cur = clm_record_offset(h, i);
        if (cur < prev)
            return false;
        prev = cur;
    }
    return prev == COUNT(h, CLM_T_RECVAL);
}

static bool check_uses(checker *k, clarus_clm_schema schema, void *ctx)
{
    const clm_hdr *h = k->h;
    const clm_use *use = TAB(h, CLM_T_USE, clm_use);
    const char *str = TAB(h, CLM_T_STR, char);
    uint32_t hash = CLARUS_FNV_SEED;

    for (uint32_t i = 0; i < COUNT(h, CLM_T_USE); i++) {
        const clm_use *u = &use[i];
        clarus_clm_feat own, theirs;

        if (u->set >= CLARUS_CLM_SETS || u->pos >= CLARUS_CLM_POS_MAX || u->kind > 1 ||
            u->name >= COUNT(h, CLM_T_STR) || feature_used(k, u->set, u->pos))
            return false;
        k->used[u->set][u->pos / 32] |= 1u << (u->pos % 32);
        own.name = str + u->name;
        own.kind = u->kind;
        own.domain = u->domain;
        hash = clarus_clm_feat_hash(hash, u->set, (int)u->pos, &own);
        if (schema != NULL) {
            if (!schema(ctx, u->set, (int)u->pos, &theirs) || theirs.name == NULL)
                return false;
            if (strcmp(theirs.name, own.name) != 0 || theirs.kind != own.kind ||
                theirs.domain != own.domain)
                return false;
        }
    }
    return hash == h->bound;
}

/* The compiler and family loader see answers in the same order. Keep
   the first occurrence of each value. Slots contain ID + 1, so a zero
   always ends a search. The table can never be more than half full. */
bool clarus_clm_answers_begin(clm_answers *a, uint32_t count, uint8_t *data, uint32_t words)
{
    uint32_t header = clm_answer_groups(count) + 1u;
    if (header > words || words > UINT32_MAX / 2u)
        return false;
    a->data = data;
    a->count = count;
    a->used = header * 2u;
    a->limit = words * 2u;
    a->groups = 0;
    a->first = 0;
    memcpy(data, &a->used, 4);
    return true;
}

static unsigned answer_slot(const uint16_t *slots, const uint8_t *data, int16_t value)
{
    unsigned slot = (uint16_t)value % CLM_ANSWER_SLOTS;
    while (slots[slot]) {
        int16_t old;
        memcpy(&old, data + 2u * (slots[slot] - 1u), 2);
        if (old == value)
            break;
        slot = (slot + 1u) % CLM_ANSWER_SLOTS;
    }
    return slot;
}

unsigned clarus_clm_intern(clm_answers *a, uint32_t ordinal, int32_t value, uint8_t *dst, uint32_t space)
{
    uint32_t group = ordinal / CLM_ANSWER_GROUP;
    if (ordinal >= a->count || value < INT16_MIN || value > INT16_MAX || !space)
        return 0;
    if (group == a->groups) {
        a->groups++;
        a->first = a->used;
        memset(a->slots, 0, sizeof a->slots);
    } else if (group + 1u != a->groups) {
        return 0;
    }

    unsigned slot = answer_slot(a->slots, a->data + 2u * a->first, (int16_t)value);
    unsigned id = a->slots[slot] - 1u;
    if (!a->slots[slot]) {
        int16_t v = (int16_t)value;
        if (a->used >= a->limit || a->used - a->first >= CLM_ANSWER_GROUP)
            return 0;
        id = a->used - a->first;
        a->slots[slot] = (uint16_t)(id + 1u);
        memcpy(a->data + 2u * a->used++, &v, 2);
        memcpy(a->data + 4u * a->groups, &a->used, 4);
    }
    if (id < CLM_DIRECT_ANSWERS) {
        dst[0] = (uint8_t)id;
        return 1;
    }
    if (space < 2)
        return 0;
    id -= CLM_DIRECT_ANSWERS;
    dst[0] = (uint8_t)(CLM_DIRECT_ANSWERS + (id >> 8));
    dst[1] = (uint8_t)id;
    return 2;
}

bool clarus_clm_answer(const uint8_t *data, uint32_t words, uint32_t ordinal, int32_t *id)
{
    uint32_t group = ordinal / CLM_ANSWER_GROUP;
    uint32_t offsets[2];
    int16_t value;
    if (group + 1u >= words)
        return false;
    memcpy(offsets, data + 4u * group, sizeof offsets);
    if (offsets[1] > 2u * words || offsets[0] > offsets[1] || (uint32_t)*id >= offsets[1] - offsets[0])
        return false;
    memcpy(&value, data + 2u * (offsets[0] + (uint32_t)*id), 2);
    *id = value;
    return true;
}

static bool check_answers(const clm_hdr *h, uint32_t instructions)
{
    uint32_t n = clm_answer_groups(instructions), words = COUNT(h, CLM_T_BITS);
    const uint32_t *off = TAB(h, CLM_T_BITS, uint32_t);
    if (n >= words || off[0] != 2u * (n + 1u))
        return false;
    for (uint32_t i = 0; i < n; i++)
        if (off[i + 1] <= off[i] || off[i + 1] - off[i] > CLM_ANSWER_GROUP)
            return false;
    return off[n] <= 2u * words && 2u * words - off[n] < 2u;
}

static bool check_sets(const clm_hdr *h)
{
    if (clm_sound_format(h->format)) {
        uint32_t n = clm_set_count(h), width = COUNT(h, CLM_T_SET) >> CLM_SET_SHIFT;
        if (!width || !n || COUNT(h, CLM_T_INT) < clm_dictionary_words(h->format) + CLM_MASK_BITS / 4u)
            return false;
        const uint8_t *map = clm_category_map(h, CLM_MASK_BITS);
        bool seen[CLM_MASK_BITS] = { false };
        unsigned used = 0;
        for (unsigned j = 0; j < CLM_MASK_BITS; j++) {
            if (map[j] == 255)
                continue;
            if (map[j] >= width || seen[map[j]])
                return false;
            seen[map[j]] = true;
            used++;
        }
        uint32_t bits = n * width;
        if (used != width || ((bits & 7u) && (TAB(h, CLM_T_SET, uint8_t)[bits / 8u] >> (bits & 7u))))
            return false;
    } else if (clm_slim_format(h->format)) {
        if (COUNT(h, CLM_T_INT) < clm_dictionary_words(h->format) + CLM_HIGH_BYTES / 4u)
            return false;
        const uint8_t *map = clm_category_map(h, CLM_HIGH_BYTES);
        unsigned next = 32;
        for (unsigned j = 0; j < CLM_HIGH_BYTES; j++)
            if (map[j] != 255 && (map[j] != next++ || map[j] >= CLM_SLIM_BYTES * 8))
                return false;
    }
    if (clm_answer_format(h->format))
        return true;  /* BITS belongs to the instruction stream. */
    if (clm_mask_format(h->format))
        return COUNT(h, CLM_T_BITS) == 0;
    if (clm_is_code(h->format)) {
        const clm_set_v2 *set = TAB(h, CLM_T_SET, clm_set_v2);

        for (uint32_t i = 0; i < COUNT(h, CLM_T_SET); i++) {
            uint64_t words = ((uint64_t)set[i].nbits + 31) / 32 + set[i].nloose;

            if (!in_table(set[i].bits, words, COUNT(h, CLM_T_BITS)))
                return false;
        }
        return true;
    }
    {
        const clm_set *set = TAB(h, CLM_T_SET, clm_set);

        for (uint32_t i = 0; i < COUNT(h, CLM_T_SET); i++) {
            uint64_t words = ((uint64_t)set[i].nbits + 31) / 32;

            if (!in_table(set[i].bits, words, COUNT(h, CLM_T_BITS)) ||
                !in_table(set[i].loose, set[i].nloose, COUNT(h, CLM_T_INT)))
                return false;
        }
        return true;
    }
}

/* A time form names anchors of the list and a fraction num/den with 0 <= num <= den and
   1 <= den <= CLARUS_CLM_DEN_MAX. */
static bool tform_ok(const clarus_clm_tform *f)
{
    return f->a < CLARUS_AN_N && f->b < CLARUS_AN_N && f->den >= 1 && f->den <= CLARUS_CLM_DEN_MAX &&
           f->num <= f->den;
}

static bool check_shapes(const clm_hdr *h)
{
    if (clm_time16(h->format)) {
        uint32_t n = COUNT(h, CLM_T_SHAPE), points = COUNT(h, CLM_T_TFORM);
        const uint16_t *ends = TAB(h, CLM_T_SHAPE, uint16_t);
        const uint16_t *codes = TAB(h, CLM_T_TFORM, uint16_t);
        uint32_t first = 0;

        for (uint32_t i = 0; i < n; i++) {
            if (ends[i] < first || ends[i] - first > CLARUS_CLM_SHAPE_MAX)
                return false;
            first = ends[i];
        }
        if (n && first != points)
            return false;
        for (uint32_t i = 0; i < points; i++) {
            clarus_clm_tform f;
            if (!clm_decode_time(codes[i], &f) || !tform_ok(&f))
                return false;
        }
        return true;
    }
    const clm_shape *shape = TAB(h, CLM_T_SHAPE, clm_shape);
    const clarus_clm_tform *tf = TAB(h, CLM_T_TFORM, clarus_clm_tform);

    for (uint32_t i = 0; i < COUNT(h, CLM_T_SHAPE); i++)
        if (shape[i].count > CLARUS_CLM_SHAPE_MAX ||
            !in_table(shape[i].first, shape[i].count, COUNT(h, CLM_T_TFORM)))
            return false;
    for (uint32_t i = 0; i < COUNT(h, CLM_T_TFORM); i++)
        if (!tform_ok(&tf[i]))
            return false;
    return true;
}

static bool ascending(const int32_t *key, uint32_t n)
{
    for (uint32_t i = 1; i < n; i++)
        if (key[i] <= key[i - 1])
            return false;
    return true;
}

static bool check_tables(const clm_hdr *h)
{
    const clm_table *tab = TAB(h, CLM_T_TABLE, clm_table);
    const int32_t *ints = TAB(h, CLM_T_INT, int32_t);
    uint32_t nint = COUNT(h, CLM_T_INT);

    for (uint32_t i = 0; i < COUNT(h, CLM_T_TABLE); i++) {
        const clm_table *t = &tab[i];
        uint64_t cells = (uint64_t)t->n1 * (t->n2 > 0 ? t->n2 : 1);

        if (t->n1 == 0 || !in_table(t->k1, t->n1, nint) || !in_table(t->k2, t->n2, nint) ||
            !in_table(t->val, cells, nint))
            return false;
        if (!ascending(ints + t->k1, t->n1) || !ascending(ints + t->k2, t->n2))
            return false;
    }
    return true;
}

static bool value_opnd(const clm_opnd *o)
{
    if (o->neg > 1)
        return false;
    switch (o->kind) {
    case CLM_A_CONST:
    case CLM_A_ACC:
        return true;
    case CLM_A_ARG:
        return o->v >= 0 && o->v < CLARUS_CLM_ARGS_MAX;
    default:
        return false;
    }
}

static bool check_steps(const clm_hdr *h)
{
    const clm_step *step = TAB(h, CLM_T_STEP, clm_step);
    const clm_table *tab = TAB(h, CLM_T_TABLE, clm_table);

    for (uint32_t i = 0; i < COUNT(h, CLM_T_STEP); i++) {
        const clm_step *s = &step[i];
        int nvalue;     /* how many of o[0..] are values; the rest must be CLM_A_NONE */
        int first = 0;

        switch (s->op) {
        case CLM_F_SCALE:  nvalue = 2; break;
        case CLM_F_ADD:    nvalue = 1; break;
        case CLM_F_CLAMP:  nvalue = 2; break;
        case CLM_F_SELECT: nvalue = 4; break;
        case CLM_F_DSCALE:
            if (s->o[1].kind != CLM_A_CONST || s->o[1].neg != 0 || s->o[1].v < 0 || s->o[1].v > 9)
                return false;
            nvalue = 2;
            break;
        case CLM_F_LOOKUP:
            if (s->o[0].kind != CLM_A_TABLE || s->o[0].neg != 0 || s->o[0].v < 0 ||
                (uint32_t)s->o[0].v >= COUNT(h, CLM_T_TABLE))
                return false;
            first = 1;
            nvalue = tab[s->o[0].v].n2 > 0 ? 3 : 2;
            break;
        default:
            return false;
        }
        for (int j = first; j < 4; j++) {
            if (j < nvalue ? !value_opnd(&s->o[j]) : s->o[j].kind != CLM_A_NONE)
                return false;
        }
    }
    return true;
}

#ifdef CLARUS_LEGACY_TREES
/* Validate the bytecode and the entries derived from it. Format 3 numbers
   tests from `base` and checks each count at the end of its "yes" subtree.
   Format 4 checks the checkpoint at every crossed byte boundary. */
static bool check_tree_v2(const checker *k, const clm_out *o, uint32_t base)
{
    const clm_hdr *h = k->h;
    const uint8_t *code = TAB(h, CLM_T_NODE, uint8_t);
    uint32_t nset = clm_set_count(h);
    uint32_t nrec = record_count(h);
    bool is_rec = o->type == CLM_O_TREE_REC;
    bool counted = h->format == CLARUS_CLM_FORMAT;
    bool indexed = h->format == CLARUS_CLM_FORMAT_INDEXED;
    const uint32_t *yes = counted ? TAB(h, CLM_T_YES, uint32_t) : NULL;
    uint32_t nyes = counted ? COUNT(h, CLM_T_YES) : 0, test = base;
    const uint32_t *used;
    uint32_t pos, end, leaves = 0, sp = 0;
    uint32_t *end_stack = k->end_stack, *yes_test = k->yes_test, *yes_from = k->yes_from;

    if (o->set >= CLARUS_CLM_SETS || o->unit > CLM_U_MS || o->b == 0 || o->c == 0 ||
        (indexed && o->c > (1u << 28)) || !in_table(o->a, o->b, COUNT(h, CLM_T_NODE)))
        return false;
    used = k->used[o->set];
    pos = o->a;
    end = o->a + o->b;
    yes_test[sp] = NO_TEST;
    yes_from[sp] = 0;
    end_stack[sp++] = end;
    while (sp > 0) {
        uint32_t cur_end = end_stack[sp - 1];
        uint32_t start = pos, before = leaves;
        uint8_t b0;

        if (pos >= cur_end)
            return false;
        b0 = code[pos++];
        if ((b0 & 0x80u) == 0) {
            int32_t val;

            if (b0 < 0x30u) {
                val = (int32_t)b0;
            } else if (b0 < 0x7Du) {
                if (pos >= cur_end)
                    return false;
                val = 48 + (((int32_t)(b0 - 0x30u) << 8) | (int32_t)code[pos++]);
            } else if (b0 == 0x7Du) {
                if (cur_end - pos < 2)
                    return false;
                val = (int32_t)(int16_t)((uint16_t)code[pos] | ((uint16_t)code[pos + 1] << 8));
                pos += 2;
            } else if (b0 == 0x7Eu) {
                if (cur_end - pos < 2)
                    return false;
                val = (int32_t)((uint32_t)code[pos] | ((uint32_t)code[pos + 1] << 8));
                pos += 2;
            } else {
                if (cur_end - pos < 4)
                    return false;
                val = (int32_t)((uint32_t)code[pos] | ((uint32_t)code[pos + 1] << 8) |
                                ((uint32_t)code[pos + 2] << 16) | ((uint32_t)code[pos + 3] << 24));
                pos += 4;
            }
            if (pos != cur_end)
                return false;
            if (is_rec && (val < 0 || (uint32_t)val >= nrec))
                return false;
            leaves++;
            sp--;
            /* The leaf ends the subtree on top: where that is a test's "yes" subtree, its
               leaves are all seen now. */
            if (counted && yes_test[sp] != NO_TEST && yes[yes_test[sp]] != leaves - yes_from[sp])
                return false;
        } else {
            unsigned opc = (b0 >> 5) & 3u;
            unsigned f = b0 & 0x1Fu;
            uint32_t u = 0, j = 0;

            if (opc == 3u)
                return false;
            if (f == 31u) {
                if (pos >= cur_end)
                    return false;
                f = code[pos++];
            }
            if (((used[f >> 5] >> (f & 31u)) & 1u) == 0)
                return false;
            if (pos >= cur_end)
                return false;
            if (code[pos] < 0x80u) {
                u = code[pos++];
            } else if (!clm_read_uleb(code, cur_end, &pos, &u)) {
                return false;
            }
            if (opc == 0 && u >= nset)
                return false;
            if (pos >= cur_end)
                return false;
            if (code[pos] < 0x80u) {
                j = code[pos++];
            } else if (!clm_read_uleb(code, cur_end, &pos, &j)) {
                return false;
            }
            if (cur_end - pos < 2 || j > cur_end - pos - 2 || sp >= CHECK_DEPTH)
                return false;
            if (counted) {
                if (test >= nyes)
                    return false;
                yes_test[sp] = test++;
                yes_from[sp] = leaves;
            }
            end_stack[sp++] = pos + j + 1u;
        }
        if (indexed && clm_rank_boundary(start, pos) &&
            TAB(h, CLM_T_YES, uint32_t)[clm_rank_words(start)] != clm_rank_word(start, before))
            return false;
    }
    /* Every test has two branches, so a sound tree has c - 1 tests; and so the next tree's
       run in CLM_T_YES begins at base + c - 1. */
    return pos == end && leaves == o->c && (!counted || test - base == o->c - 1u);
}

static bool check_tree(const checker *k, const clm_out *o, uint32_t yes_base)
{
    const clm_hdr *h = k->h;
    const clm_node *node;
    uint64_t end;

    if (clm_is_code(h->format))
        return check_tree_v2(k, o, yes_base);
    node = TAB(h, CLM_T_NODE, clm_node);
    end = (uint64_t)o->a + o->b;

    if (o->set >= CLARUS_CLM_SETS || o->unit > CLM_U_MS || o->b == 0 || o->c == 0 ||
        !in_table(o->a, o->b, COUNT(h, CLM_T_NODE)))
        return false;
    for (uint64_t i = o->a; i < end; i++) {
        const clm_node *n = &node[i];

        switch (n->op) {
        case CLM_N_LEAF:
            if (n->no >= o->c)
                return false;
            if (o->type == CLM_O_TREE_REC && (n->arg < 0 || (uint32_t)n->arg >= record_count(h)))
                return false;
            continue;
        case CLM_N_IN:
            if (n->arg < 0 || (uint32_t)n->arg >= clm_set_count(h))
                return false;
            break;
        case CLM_N_LT:
        case CLM_N_EQ:
            break;
        default:
            return false;
        }
        /* A test: both ways on lie ahead and inside the tree. */
        if (!feature_used(k, o->set, n->feat) || i + 1 >= end || n->no <= i || n->no >= end)
            return false;
    }
    return true;
}

#endif
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
/* A match output references one pooled record by number. Its exact byte
   length excludes the zero pad byte of an odd-sized record. */
static const uint8_t *match_bytes(const clm_hdr *h, const clm_out *o)
{
    uint32_t first = clm_record_offset(h, o->a);
    return (const uint8_t *)(TAB(h, CLM_T_RECVAL, int16_t) + first);
}

static unsigned match_word(const uint8_t *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

/* Each block tests at least one new field, bounding nesting by the
   attribute count. Prove that skips land at instruction boundaries and
   inner blocks stay inside their parents. Evaluation needs no stack. */
static bool check_match(const clm_hdr *h, const clm_out *o)
{
    uint16_t limit[CLARUS_MATCH_FIELDS + 1];
    uint32_t held[CLARUS_MATCH_FIELDS + 1];
    unsigned depth = 0, pos = 2;
    bool answer = false;

    if (!clm_has_ranks(h->format) || o->set >= CLARUS_CLM_SETS ||
        o->unit != CLM_U_INT || o->c != 1 || o->a >= record_count(h) ||
        o->b < 5 || o->b > UINT16_MAX)
        return false;
    if (clm_record_offset(h, o->a + 1) - clm_record_offset(h, o->a) != (o->b + 1u) / 2u)
        return false;
    const uint8_t *code = match_bytes(h, o);
    if (!code[0] || code[0] > CLARUS_MATCH_FIELDS || code[1] > 1 ||
        ((o->b & 1u) && code[o->b]))
        return false;
    limit[0] = (uint16_t)o->b;
    held[0] = 0;
    while (pos < o->b) {
        while (depth && pos == limit[depth])
            depth--;
        unsigned op = code[pos++], end = pos + (op & 127u);
        uint32_t fields = held[depth];
        if (end + 2 > limit[depth])
            return false;
        while (pos < end) {
            unsigned test = code[pos++], k = test >> 3;
            if (k >= code[0] || (fields & (1u << k)))
                return false;
            fields |= 1u << k;
            if ((test & 7u) == 7u && ++pos > end)
                return false;
        }
        unsigned arg = match_word(code + end);
        pos = end + 2;
        if (op & 128u) {
            if (op == 128 || !arg || pos + arg > limit[depth] || depth == CLARUS_MATCH_FIELDS)
                return false;
            limit[++depth] = (uint16_t)(pos + arg);
            held[depth] = fields;
        } else {
            if (code[1] && (int16_t)arg != CLARUS_MATCH_DEFER && (arg >> 8) > 100)
                return false;
            answer = true;
        }
    }
    return answer;
}

bool clarus_clm_program(const clarus_clm *m, int out, bool timed, clarus_match *program)
{
    const clm_hdr *h = header(m);
    const clm_out *o = output(h, out);

    if (!o || o->type != CLM_O_MATCH || !program)
        return false;
    program->code = match_bytes(h, o);
    program->size = o->b;
    return program->code[1] == (unsigned)timed;
}

int32_t clarus_match_run(const clarus_match *program, const int16_t *attrs, uint32_t *offset)
{
    const uint8_t *code = program->code;
    unsigned pos = 2;

    while (pos < program->size) {
        unsigned start = pos, op = code[pos++], end = pos + (op & 127u);
        while (pos < end) {
            unsigned test = code[pos++];
            int v = (int)(test & 7u);
            if (v == 7)
                v = (int8_t)code[pos++];
            if (attrs[test >> 3] != v) {
                pos = end + 2 + ((op & 128u) ? match_word(code + end) : 0u);
                break;
            }
        }
        if (pos != end)
            continue;
        if (!(op & 128u)) {
            if (offset)
                *offset = start;
            return (int16_t)match_word(code + end);
        }
        pos += 2;
    }
    if (offset)
        *offset = program->size;
    return CLARUS_MATCH_DEFER;
}

static bool valid_guard(const checker *k, const clm_out *o, const clm_guard *g)
{
    if (g->op == CLM_G_HIGH_LT)
        return clm_blocks(o->type) && g->arg > INT16_MAX && feature_used(k, o->set, g->feat);
    return feature_used(k, o->set, g->feat) && g->op >= CLM_N_IN && g->op <= CLM_G_NE &&
           (g->op != CLM_N_IN || g->arg < clm_set_count(k->h));
}

/* Block instructions either return a value or test a predicate and
   skip a whole block on failure. Prove that all skips end on instruction
   boundaries, that blocks nest, and that every path reaches a return. */
static bool check_blocks(const clm_select *p, unsigned type, unsigned expected, uint32_t limit,
                         uint32_t size, uint32_t *at, uint32_t *ends)
{
    const uint8_t *code = clm_clauses(p);
    unsigned depth = 0, rows = 0, terms = clm_terms(p);
    uint32_t len;
    if (!clm_read_uleb(code, size, at, &len) || len > size - *at)
        return false;
    ends[0] = *at + len;
    while (*at < ends[0]) {
        uint32_t op, span;
        while (depth && *at == ends[depth])
            depth--;
        if (!clm_read_uleb(code, ends[depth], at, &op))
            return false;
        if (clm_block_result(type, &op)) {
            if (((type == CLM_O_PLACE || type == CLM_O_BAND) && op >= limit) ||
                (type == CLM_O_HEIGHT && op > 2u * INT16_MAX))
                return false;
            rows++;
            if (*at != ends[depth])
                return false;
            if (!depth)
                return rows == expected;
        } else {
            if (op / 2 >= terms || depth == CLM_STREAM ||
                !clm_read_uleb(code, ends[depth], at, &span) || !span || span > ends[depth] - *at)
                return false;
            ends[++depth] = *at + span;
        }
    }
    return false;
}

static bool check_clauses(const checker *k, const clm_select *p, const clm_out *o, uint32_t limit)
{
    unsigned rules = clm_rule_count(p), total = clm_test_count(p);
    bool extended = !p->rules;
    const uint8_t *code = clm_clauses(p);
    uint32_t size = (o->b - clm_header_words(p) - total) * 4u, at = 0;
    unsigned terms = clm_terms(p), previous = 0;
    bool wide = clm_wide(p);

    if (!rules || terms > total || total > CLM_EXT_SIGN ||
        (extended && rules <= UINT8_MAX && total <= UINT8_MAX) || !clm_entry_count(o->type, o->c, size) ||
        p->traces != (o->c <= UINT8_MAX ? o->c : 0))
        return false;
    unsigned first = 0;
    if (clm_blocks(o->type)) {
        _Static_assert(CHECK_DEPTH > (int)CLM_STREAM, "room for all blocks and the program end");
        if (o->type == CLM_O_BAND) {
            const uint32_t *table = (const uint32_t *)(const void *)code;
            if (size < 8 || !clm_band_levels(table) || !clm_band_columns(table) ||
                clm_band_levels(table) > clm_band_rules(table) || clm_band_rules(table) >= rules ||
                (clm_band_base(table) == 2 && clm_band_columns(table) > rules - clm_band_rules(table)) ||
                clm_band_words(table) > size / 4u)
                return false;
            for (unsigned j = clm_band_base(table); j < clm_band_words(table); j++)
                if (table[j] >= limit)
                    return false;
            at = clm_band_words(table) * 4u;
            unsigned levels = clm_band_rules(table);
            if (!check_blocks(p, o->type, levels, clm_band_levels(table), size, &at, k->end_stack) ||
                !check_blocks(p, o->type, rules - levels, clm_band_columns(table), size, &at, k->end_stack))
                return false;
        } else if (!check_blocks(p, o->type, rules, limit, size, &at, k->end_stack))
            return false;
        first = rules;
        if (clm_tagged_blocks(o->type)) {
            unsigned depth = 0;
            for (unsigned j = 1; j < o->c; j++) {
                unsigned id, drop;
                if (!clm_trace_step(code, size, &at, &id, &drop) || id >= total ||
                    depth == CLM_STREAM || drop > depth + 1)
                    return false;
                depth += 1;
                depth -= drop;
            }
            if (depth)
                return false;
            first += o->c;
        }
    }
    for (unsigned i = first; i < rules + o->c; i++) {
        if (at >= size)
            return false;
        unsigned tag = code[at++], count = i < rules ? terms : total;
        unsigned prefix = clm_clause_prefix(tag), n = clm_clause_suffix(tag);
        unsigned signs = wide && i < rules ? (n + 7u) / 8u : 0;
        bool last = i + 1 == rules || i + 1 == rules + o->c;
        if (prefix > previous || (!prefix && tag > CLM_STREAM) || signs + (extended ? 2 * n : n) > size - at)
            return false;
        at += signs;
        if (signs && (n & 7) && (code[at - 1] >> (n & 7)))
            return false;
        previous = prefix + n;
        if ((!previous) != last || previous > count)
            return false;
        for (unsigned j = 0; j < n; j++) {
            unsigned op = code[at++];
            if (extended) {
                op |= (unsigned)code[at++] << 8;
                if (i >= rules && (op & CLM_EXT_SIGN))
                    return false;
                op &= CLM_EXT_ID;
            } else if (!wide) {
                op &= CLM_TEST_ID;
            }
            if (op >= count)
                return false;
        }
        if (i < rules) {
            uint32_t id = 0;
            if (!clm_read_uleb(code, size, &at, &id) || id >= limit)
                return false;
        }
    }
    if (size - at >= 4u)
        return false;
    while (at < size)
        if (code[at++] != 0)
            return false;
    return true;
}

static bool check_select(const checker *k, const clm_out *o)
{
    const clm_hdr *h = k->h;
    if (!clm_has_ranks(h->format) || o->set >= CLARUS_CLM_SETS || o->unit > CLM_U_MS ||
        ((o->type == CLM_O_SELECT || (clm_blocks(o->type) && o->type != CLM_O_DURATION)) && o->unit != CLM_U_INT) ||
        ((o->type == CLM_O_LENGTH || o->type == CLM_O_DURATION) && o->unit != CLM_U_MS) ||
        !o->b || !o->c || !in_table(o->a, o->b, COUNT(h, CLM_T_INT)))
        return false;
    const clm_select *p = TAB(h, CLM_T_INT, clm_select) + o->a;
    unsigned words = clm_header_words(p);
    if (words > o->b)
        return false;
    unsigned total = clm_test_count(p);
    if (total > o->b - words)
        return false;
    for (unsigned i = 0; i < total; i++)
        if (!valid_guard(k, o, clm_select_tests(p) + i))
            return false;
    if (clm_streamed(p)) {
        uint32_t limit = o->type == CLM_O_FLAG ? 2u :
                         o->type == CLM_O_LENGTH ? (uint32_t)INT32_MAX + 1u : record_count(h);
        return check_clauses(k, p, o, limit);
    }
    if (o->type != CLM_O_SELECT || !p->traces || p->terms > p->total ||
        p->total > CLM_SELECT_MAX || clm_select_words(p) != o->b)
        return false;
    const clm_case *rows = clm_cases(p);
    for (unsigned i = 0; i < (unsigned)p->rules + p->traces; i++) {
        bool value = i < p->rules;
        if (rows[i].mask >= (1u << (value ? p->terms : p->total)) ||
            (rows[i].bits & ~rows[i].mask) ||
            rows[i].result >= (value ? record_count(h) : o->c) ||
            (!rows[i].mask) != (i + 1u == p->rules || i + 1u == (unsigned)p->rules + p->traces))
            return false;
    }
    return true;
}

static bool check_guards(const checker *k, const clm_out *o)
{
    const clm_hdr *h = k->h;

    if (!clm_has_ranks(h->format) || o->unit > CLM_U_MS || !o->b ||
        !in_table(o->a, o->b, COUNT(h, CLM_T_INT)))
        return false;
    const clm_result *p = TAB(h, CLM_T_INT, clm_result) + o->a;

    if (!p->terms || p->terms > p->total || p->total > CLM_G_MAX ||
        o->b != clm_guard_words(p->total) || !o->c || o->c > (1u << p->total))
        return false;
    for (unsigned i = 0; i < p->total; i++) {
        const clm_guard *g = clm_guards(p) + i;

        if (!valid_guard(k, o, g))
            return false;
    }
    for (unsigned i = 0; i < (1u << p->total); i++)
        if (clm_guard_entries(p)[i] >= o->c)
            return false;
    return true;
}
#endif

/* ---- bit-packed ordered rows ----------------------------------------------------------------
 *
 * The shape stream identifies answers without touching their payloads.
 * A run of answers can therefore be skipped in one step. Guard and
 * answer positions count bits within their respective streams. */
enum { BIT_PAD = 4, BIT_SET_WINDOW = 128 };

static uint32_t bit_bytes(uint32_t n)
{
    return n / 8u + (n % 8u != 0);
}

uint32_t clarus_clm_bit_size(const clm_bit_header *p)
{
    /* Even with all three counts at UINT32_MAX this fits in 32 bits. */
    return sizeof *p + clm_answer_groups(p->count) * sizeof(clm_bit_group)
         + bit_bytes(p->count) + bit_bytes(p->guard_bits) + bit_bytes(p->answer_bits) + BIT_PAD;
}

static const uint8_t *bit_shape(const clm_bit_header *p)
{
    return (const uint8_t *)(p + 1) + clm_answer_groups(p->count) * sizeof(clm_bit_group);
}

/* Low bits first. Four zero bytes follow the last stream so unaligned
   loads can read a whole word even at the last bit. */
static inline uint32_t bit_field(const uint8_t *stream, uint32_t pos)
{
    uint32_t word;
    memcpy(&word, stream + pos / 8u, 4);
    return word >> (pos & 7u);
}

static inline bool bit_guard(const uint8_t *shape, uint32_t ordinal)
{
    return (shape[ordinal / 8u] >> (ordinal & 7u)) & 1u;
}

/* The low seven bits are the dense guard tag minus 128. For ordinary
   comparisons the next one or two bits also determine the size. The
   eighth feature slot in each operator appends seven feature bits. */
#define DIRECT8 7,7,7,7,7,7,7,7
#define SLOTS(n) n,n,n,n,n,n,n,(n)+7
#define GUARD_WIDTHS(set, lt) SLOTS(set), SLOTS(lt), SLOTS(14), \
    DIRECT8, DIRECT8, DIRECT8, DIRECT8, DIRECT8, DIRECT8, DIRECT8, \
    DIRECT8, DIRECT8, DIRECT8, DIRECT8, DIRECT8, DIRECT8
static const uint8_t guard_width[] = {
    GUARD_WIDTHS(14, 17), GUARD_WIDTHS(16, 25), GUARD_WIDTHS(14, 17), GUARD_WIDTHS(24, 25)
};
#undef GUARD_WIDTHS
#undef SLOTS
#undef DIRECT8
_Static_assert(sizeof guard_width == 512, "guard widths for every nine-bit prefix");

static inline unsigned guard_size(const uint8_t *guards, uint32_t pos)
{
    uint16_t word;
    memcpy(&word, guards + pos / 8u, 2);
    return guard_width[(word >> (pos & 7u)) & 511u];
}

static inline uint32_t guard_value(const uint8_t *guards, uint32_t pos, unsigned tag,
                                   unsigned width, uint16_t first_set, uint16_t *feat)
{
    uint32_t value = bit_field(guards, pos + 7u);
    width -= 7u;
    if ((tag & 7u) == 7u) {
        width -= 7u;
        *feat = (uint16_t)((value >> width) & 127u);
    }
    value &= (1u << width) - 1u;
    if (tag < 136u) {
        if (!(value & 1u))
            return value >> 1;
        return (value >> 2) + ((value & 2u) ? 0u : first_set);
    }
    return tag < 144u ? value >> 1 : value;
}

static bool guard_code(uint8_t tag, uint16_t feat, uint32_t value, uint32_t first_set, uint32_t *word)
{
    uint32_t bits = tag - 128u;
    if (tag < CLM_DENSE_BASE) {
        if (tag < 136u) {
            /* A six-bit absolute ID, a seven-bit offset from this
               group's first new mask, or a full fifteen-bit ID. */
            if (value >= 32768u)
                return false;
            if (value < 64u)
                value *= 2u;
            else if (value - first_set < BIT_SET_WINDOW)
                value = 4u * (value - first_set) + 1u;
            else
                value = 4u * value + 3u;
        } else if (tag < 144u) {
            if (value >= (1u << 17))
                return false;
            value = value * 2u + (value >= 512u);
        } else if (value >= 128u) {
            return false;
        }
        bits |= value << 7;
        if ((tag & 7u) == 7u) {
            if (feat >= 128u)
                return false;
            bits |= (uint32_t)feat << (guard_width[bits & 511u] - 7u);
        }
    }
    *word = bits;
    return true;
}

/* A prefix can stand for a complete dictionary comparison or one of
   thirteen operand ranges. Each range has eight feature slots. The
   low eight bits of a decode cell hold this symbol. The next three
   hold prefix length minus one, the last five total length minus one. */
enum {
    MASK_SMALL, MASK_NEAR, MASK_FIRST, MASK_NEXT, MASK_MEDIUM, MASK_WIDE,
    BELOW_SMALL, BELOW_NEAR, BELOW_MEDIUM, BELOW_WIDE,
    EQUAL_SMALL, EQUAL_NEAR, EQUAL_WIDE
};

static const uint8_t range_bits[] = { 4, 6, 6, 6, 10, 15, 4, 7, 10, 17, 5, 4, 7 };
_Static_assert(CLM_DENSE_COUNT + sizeof range_bits * CLM_FEATURE_TAGS == CLM_SYMBOLS, "guard alphabet");

static uint16_t code_cell(unsigned sym, unsigned len)
{
    unsigned width = len;
    if (sym >= CLM_DENSE_COUNT) {
        width += range_bits[(sym - CLM_DENSE_COUNT) / CLM_FEATURE_TAGS];
        if ((sym & 7u) == 7u)
            width += 7u;
    }
    return (uint16_t)(sym + ((len - 1u) << 8) + ((width - 1u) << 11));
}

/* Reverse bits within each byte without changing the order of bytes. */
static uint32_t reverse_octets(uint32_t x)
{
    x = ((x & 0x55555555u) << 1) | ((x >> 1) & 0x55555555u);
    x = ((x & 0x33333333u) << 2) | ((x >> 2) & 0x33333333u);
    return ((x & 0x0F0F0F0Fu) << 4) | ((x >> 4) & 0x0F0F0F0Fu);
}

/* Canonical prefixes, reversed for the low-bit-first instruction
   stream. A complete code assigns every possible leading byte. */
bool clarus_clm_codes(clm_codes *book, const uint8_t *lengths)
{
    unsigned next = 0;
    memset(book->prefix, 0, sizeof book->prefix);
    for (unsigned len = 1; len <= 8; len++) {
        for (unsigned sym = 0; sym < CLM_SYMBOLS; sym++) {
            unsigned n = (lengths[sym / 2u] >> (4u * (sym & 1u))) & 15u;
            if (n > 8)
                return false;
            if (n != len)
                continue;
            if (next >= 256)
                return false;
            unsigned prefix = reverse_octets(next);
            book->prefix[sym] = (uint8_t)prefix;
            uint16_t cell = code_cell(sym, len);
            for (unsigned i = prefix; i < 256; i += 1u << len)
                book->decode[i] = cell;
            next += 256u >> len;
        }
    }
    return next == 256;
}

/* Validate all entries before a lookup can depend on their widths.
   Bundle creation also records the code lengths, two per byte. */
bool clarus_clm_lengths(const uint8_t *data, uint8_t *lengths)
{
    uint32_t seen[(CLM_SYMBOLS + 31) / 32] = { 0 };
    unsigned previous = 0;
    if (lengths)
        memset(lengths, 0, CLM_CODE_BYTES);
    for (unsigned next = 0; next < 256;) {
        unsigned prefix = reverse_octets(next);
        uint16_t cell;
        memcpy(&cell, data + prefix * 2u, 2);
        unsigned sym = cell & 255u, len = 1u + ((cell >> 8) & 7u);
        uint32_t bit = 1u << (sym % 32u);
        unsigned key = len * 256u + sym;
        if (sym >= CLM_SYMBOLS || cell != code_cell(sym, len) ||
            key <= previous || (seen[sym / 32u] & bit))
            return false;
        for (unsigned i = prefix + (1u << len); i < 256; i += 1u << len)
            if (memcmp(data + 2u * i, &cell, 2))
                return false;
        if (lengths)
            lengths[sym / 2u] |= (uint8_t)(len << (4u * (sym & 1u)));
        seen[sym / 32u] |= bit;
        previous = key;
        next += 256u >> len;
    }
    return true;
}

/* The compiler counts the same symbols that the loader will emit.
   Membership, upper bound and equality use the same seven named
   feature slots and one literal slot as ordinary dense guards. */
unsigned clarus_clm_symbol(uint8_t tag, uint32_t first_set, uint32_t *value)
{
    if (tag >= CLM_DENSE_BASE)
        return tag - CLM_DENSE_BASE;
    uint32_t x = *value;
    unsigned range;
    if (tag < 136u) {
        if (x < 64u) {
            range = x < 16u ? MASK_SMALL : MASK_NEAR;
        } else if (x - first_set < BIT_SET_WINDOW) {
            x -= first_set;
            range = x < 64u ? MASK_FIRST : MASK_NEXT;
            x &= 63u;
        } else {
            range = x < 1024u ? MASK_MEDIUM : MASK_WIDE;
        }
    } else if (tag < 144u) {
        if ((x & 1u) || x >= 2048u) {
            range = BELOW_WIDE;
        } else {
            x >>= 1;
            range = x < 16u ? BELOW_SMALL : x < 128u ? BELOW_NEAR : BELOW_MEDIUM;
        }
    } else if ((x & 1u) || x >= 96u) {
        range = EQUAL_WIDE;
    } else {
        x >>= 1;
        range = x < 32u ? EQUAL_SMALL : EQUAL_NEAR;
        x &= 31u;
    }
    *value = x;
    return CLM_DENSE_COUNT + range * CLM_FEATURE_TAGS + (tag & 7u);
}

static bool put_guard(const clm_codes *book, uint8_t tag, uint16_t feat, uint32_t value,
                      uint32_t first_set, uint32_t *code, unsigned *width)
{
    if (!book) {
        if (!guard_code(tag, feat, value, first_set, code))
            return false;
        *width = guard_width[*code & 511u];
        return true;
    }
    unsigned sym = clarus_clm_symbol(tag, first_set, &value);
    unsigned prefix = book->prefix[sym];
    unsigned cell = book->decode[prefix];
    if ((cell & 255u) != sym)
        return false;
    *width = 1u + (cell >> 11);
    *code = prefix;
    if (sym >= CLM_DENSE_COUNT) {
        unsigned n = range_bits[(sym - CLM_DENSE_COUNT) / CLM_FEATURE_TAGS];
        if (value >= (1u << n))
            return false;
        if ((sym & 7u) == 7u) {
            if (feat >= 128)
                return false;
            value |= (uint32_t)feat << n;
        }
        *code |= value << (1u + ((cell >> 8) & 7u));
    }
    return true;
}

/* Return the original byte tag and the decoded operand. At most
   24 operand bits follow the prefix, so one unaligned load suffices. */
static inline uint8_t decode_prefix(unsigned cell, const uint8_t *guards, uint32_t pos,
                                    uint16_t first_set, uint16_t *feat, int32_t *arg)
{
    unsigned sym = cell & 255u;
    unsigned prefix = 1u + ((cell >> 8) & 7u);
    unsigned n = 1u + (cell >> 11) - prefix;
    unsigned slot = sym & 7u;
    unsigned range = (sym - CLM_DENSE_COUNT) / CLM_FEATURE_TAGS;
    uint32_t x = bit_field(guards, pos + prefix) & ((1u << n) - 1u);
    if (slot == 7u) {
        *feat = (uint16_t)(x >> (n - 7u));
        x &= (1u << (n - 7u)) - 1u;
    }
    if (range == MASK_FIRST || range == MASK_NEXT)
        x += first_set + (range - MASK_FIRST) * 64u;
    if (range == EQUAL_NEAR)
        x += 32;
    *arg = range == BELOW_WIDE || range == EQUAL_WIDE ? clm_zz_decode(x) : (int32_t)x;
    unsigned op = range < BELOW_SMALL ? 0u : range < EQUAL_SMALL ? 1u : 2u;
    return (uint8_t)(128u + CLM_FEATURE_TAGS * op + slot);
}

static void write_guard_bits(uint8_t *stream, uint32_t pos, uint32_t value)
{
    uint8_t *p = stream + pos / 8u;
    /* BIT_PAD also covers an unaligned write at the last bit. Merge
       the whole word to preserve any fields already written beside
       it. Only a wide guard can extend into a fifth byte. */
    uint64_t bits = (uint64_t)value << (pos & 7u);
    uint32_t word;
    memcpy(&word, p, sizeof word);
    word |= (uint32_t)bits;
    memcpy(p, &word, sizeof word);
    if (bits >> 32)
        p[4] |= (uint8_t)(bits >> 32);
}

/* Answer IDs and deltas use at most 16 bits and are appended in
   order. Only the first byte can contain earlier bits. The four
   bytes of padding cover a final store in either answer buffer. */
static void append_answer_bits(uint8_t *stream, uint32_t pos, uint32_t value)
{
    uint8_t *p = stream + pos / 8u;
    uint32_t word = *p | (value << (pos & 7u));
    memcpy(p, &word, sizeof word);
}

static unsigned answer_width(uint32_t count)
{
    unsigned width = 0;
    while ((1u << width) < count)
        width++;
    return width;
}

/* Each answer holds its low bits at a fixed stride. A group can use
   deltas alone, a table of deltas, or the most frequent entries of
   that table with extra bits for exceptions. A block stores the count
   of preceding exceptions followed by one flag per answer. */
enum { VALUE_BLOCK = 64, VALUE_STRIDE = 2 + VALUE_BLOCK / 8 };

typedef struct value_header {
    int16_t base;
    uint16_t rank, count;   /* first answer rank modulo 65536, table length */
    uint8_t bits, blocks;   /* delta width, number of exception masks */
} value_header;
_Static_assert(sizeof(value_header) == 8, "answer group header");

bool clarus_clm_values_begin(clm_bit_writer *w, clm_values *v, uint8_t *pool, uint32_t words)
{
    uint32_t header = (clm_answer_groups(w->header.count) + 1u) * 4u;
    if (pool && (words > UINT32_MAX / 4u || words * 4u < header + BIT_PAD))
        return false;
    v->pool = pool;
    v->used = header;
    v->plain = 0;
    v->end = pool ? words * 4u - BIT_PAD : UINT32_MAX - BIT_PAD - 3u;
    if (pool) {
        memset(pool, 0, words * 4u);
        memcpy(pool, &header, 4);
    }
    w->values = v;
    return true;
}

/* Rank equal frequencies in first-use order. The hash slots can be
   reused as counting-sort offsets once we have seen the whole group. */
static void order_values(clm_values *v, uint32_t n)
{
    unsigned most = 0;
    for (unsigned j = 0; j < n; j++)
        if (v->freq[j] > most)
            most = v->freq[j];
    memset(v->slots, 0, (most + 1u) * sizeof v->slots[0]);
    for (unsigned j = 0; j < n; j++)
        v->slots[v->freq[j]]++;
    for (unsigned i = most; i > 0; i--)
        v->slots[i - 1] += v->slots[i];
    for (unsigned j = n; j-- > 0;) {
        uint16_t rank = --v->slots[v->freq[j]];
        v->order[rank] = (uint16_t)j;
        v->rank[j] = rank;
    }
}

typedef struct value_plan {
    value_header header;
    unsigned width, extra;
    uint32_t size, cost;
} value_plan;

static void try_values(value_plan *p, uint32_t total, uint32_t count,
                       unsigned width, uint32_t rare, unsigned extra)
{
    unsigned blocks = extra ? (total + VALUE_BLOCK - 1u) / VALUE_BLOCK : 0;
    uint32_t size = sizeof(value_header) + bit_bytes(count * p->header.bits) +
                    blocks * VALUE_STRIDE + bit_bytes(rare * extra);
    uint32_t cost = size * 8u + total * width;
    if (cost < p->cost) {
        p->cost = cost;
        p->size = size;
        p->width = width;
        p->extra = extra;
        p->header.count = (uint16_t)count;
        p->header.blocks = (uint8_t)blocks;
    }
}

static bool pack_values(clm_bit_writer *w, uint32_t group, unsigned *width, unsigned *extra)
{
    clm_values *v = w->values;
    uint32_t n = w->distinct;
    int32_t lo = v->value[0], hi = lo;
    for (unsigned j = 1; j < n; j++) {
        if (v->value[j] < lo)
            lo = v->value[j];
        if (v->value[j] > hi)
            hi = v->value[j];
    }
    unsigned bits = answer_width((uint32_t)(hi - lo) + 1u);
    value_plan plan = {
        .cost = UINT32_MAX,
        .header = { .base = (int16_t)lo, .rank = (uint16_t)w->rank, .bits = (uint8_t)bits }
    };
    try_values(&plan, w->used, 0, bits, 0, 0);
    try_values(&plan, w->used, n, answer_width(n), 0, 0);
    unsigned plain = w->used * answer_width(n);
    if (plain > UINT32_MAX - v->plain)
        return false;
    v->plain += plain;
    order_values(v, n);
    uint32_t rare = w->used;
    for (unsigned k = 0, j = 0; (1u << k) < n; k++) {
        unsigned common = 1u << k;
        while (j < common)
            rare -= v->freq[v->order[j++]];
        unsigned rest = answer_width(n - common);
        if (rest > k)
            try_values(&plan, w->used, n, k, rare, rest - k);
        if (bits > k)
            try_values(&plan, w->used, common, k, rare, bits - k);
    }
    if (plan.size > v->end - v->used)
        return false;
    uint32_t start = v->used;
    v->used += plan.size;
    *width = plan.width;
    *extra = plan.extra;
    if (!v->pool)
        return true;
    memcpy(v->pool + 4u * (group + 1u), &v->used, 4);
    memcpy(v->pool + start, &plan.header, sizeof plan.header);
    uint8_t *table = v->pool + start + sizeof plan.header;
    unsigned count = plan.header.count;
    for (unsigned i = 0; i < count; i++)
        append_answer_bits(table, i * bits, (uint32_t)(v->value[v->order[i]] - lo));
    uint8_t *masks = table + bit_bytes(count * bits);
    uint8_t *high = masks + plan.header.blocks * VALUE_STRIDE;
    unsigned common = 1u << plan.width;
    uint16_t exceptions = 0;
    for (unsigned i = 0; i < w->used; i++) {
        unsigned j = w->ids[i];
        unsigned id = count ? v->rank[j] : (uint32_t)(v->value[j] - lo);
        if (plan.extra) {
            uint8_t *block = masks + (i / VALUE_BLOCK) * VALUE_STRIDE;
            if (!(i % VALUE_BLOCK))
                memcpy(block, &exceptions, 2);
            if (id >= common) {
                block[2 + i % VALUE_BLOCK / 8] |= (uint8_t)(1u << (i % 8));
                id = count == common ? (uint32_t)(v->value[j] - lo) : id - common;
                append_answer_bits(high, exceptions * plan.extra, id >> plan.width);
                exceptions++;
            }
        }
        w->ids[i] = (uint16_t)(id & (common - 1u));
    }
    return w->ordinal < w->header.count || v->end - v->used < 4u;
}

static uint32_t read_word(const uint8_t *p)
{
    uint32_t word;
    memcpy(&word, p, 4);
    return word;
}

/* Return the number of earlier exceptions, or -1 for a common ID. */
static inline int value_exception(const uint8_t *masks, unsigned i)
{
    const uint8_t *p = masks + i / VALUE_BLOCK * VALUE_STRIDE;
    uint32_t word = read_word(p + 2 + (i % VALUE_BLOCK) / 32u * 4u);
    uint32_t bit = 1u << (i % 32u);
    if (!(word & bit))
        return -1;
    uint16_t prev;
    memcpy(&prev, p, 2);
    unsigned offset = prev + clarus_count_ones(word & (bit - 1u));
    if (i & 32u)
        offset += clarus_count_ones(read_word(p + 2));
    return (int)offset;
}

static bool value_span(const uint8_t *pool, uint32_t words, uint32_t group,
                       uint32_t *start, uint32_t *size, value_header *h)
{
    if (words > UINT32_MAX / 4u || group + 1u >= words)
        return false;
    uint32_t end = read_word(pool + 4u * (group + 1u));
    *start = read_word(pool + 4u * group);
    if (end > words * 4u - BIT_PAD || end < *start || end - *start < sizeof *h)
        return false;
    *size = end - *start - sizeof *h;
    memcpy(h, pool + *start, sizeof *h);
    return h->count <= CLM_ANSWER_GROUP && h->bits <= 16;
}

/* In a split group the first 2^width values are direct table
   references. The others take the next table slot or a delta from
   the same base if the table contains only common values. */
static inline int32_t read_value(const uint8_t *table, uint32_t size, value_header h,
                                 uint32_t rank, uint32_t id, unsigned width, unsigned extra)
{
    uint32_t prefix = 1u << width;
    uint32_t header = bit_bytes(h.count * h.bits);
    uint32_t data = header + h.blocks * VALUE_STRIDE;
    if (data > size)
        return INT32_MAX;
    if (extra) {
        unsigned i = (uint16_t)(rank - h.rank);
        if (i >= h.blocks * VALUE_BLOCK)
            return INT32_MAX;
        int offset = value_exception(table + header, i);
        if (offset >= 0) {
            uint32_t pos = (uint32_t)offset * extra;
            if (bit_bytes(pos + extra) > size - data)
                return INT32_MAX;
            id |= (bit_field(table + data, pos) & ((1u << extra) - 1u)) << width;
            if (h.count == prefix)
                return (int32_t)h.base + (int32_t)id;
            id += prefix;
        }
    }
    if (h.count) {
        if (id >= h.count)
            return INT32_MAX;
        id = bit_field(table, id * h.bits) & ((1u << h.bits) - 1u);
    }
    return (int32_t)h.base + (int32_t)id;
}

bool clarus_clm_value(const uint8_t *code, const uint8_t *pool, uint32_t words,
                      uint32_t ordinal, uint32_t rank, int32_t *id)
{
    uint32_t g = ordinal / CLM_ANSWER_GROUP;
    clm_bit_group group;
    memcpy(&group, code + sizeof(clm_bit_header) + g * sizeof group, sizeof group);
    uint32_t start, size;
    value_header h;
    if (group.width + group.extra > 16 || !value_span(pool, words, g, &start, &size, &h))
        return false;
    *id = read_value(pool + start + sizeof h, size, h, rank, (uint32_t)*id, group.width, group.extra);
    return *id <= INT16_MAX;
}

static bool check_value_group(const uint8_t *pool, uint32_t words, uint32_t g, const clm_bit_group *b,
                              uint32_t rank, uint32_t total)
{
    uint32_t start, size;
    value_header h;
    if (!total || !value_span(pool, words, g, &start, &size, &h) || (uint16_t)rank != h.rank ||
        b->width + b->extra > 16 || h.count > total)
        return false;
    const uint8_t *table = pool + start + sizeof h;
    uint32_t bits = h.count * h.bits;
    uint32_t header = bit_bytes(bits);
    uint32_t data = header + h.blocks * VALUE_STRIDE;
    if (data > size || (bits % 8 && table[bits / 8u] >> (bits % 8)))
        return false;
    if (!b->extra)
        return !h.blocks && size == header && b->width == (h.count ? answer_width(h.count) : h.bits);

    uint32_t common = 1u << b->width;
    if (h.blocks != (total + VALUE_BLOCK - 1u) / VALUE_BLOCK || common > h.count ||
        b->width + b->extra != (h.count == common ? h.bits : answer_width(h.count - common)))
        return false;
    unsigned exceptions = 0;
    for (unsigned j = 0; j < h.blocks; j++) {
        const uint8_t *p = table + header + j * VALUE_STRIDE;
        uint16_t prior;
        memcpy(&prior, p, 2);
        if (prior != exceptions)
            return false;
        for (unsigned i = 0; i < VALUE_BLOCK; i += 32) {
            uint32_t mask = read_word(p + 2 + i / 8);
            unsigned k = j * VALUE_BLOCK + i;
            if (k >= total ? mask != 0 : total - k < 32u && mask >> (total - k))
                return false;
            exceptions += clarus_count_ones(mask);
        }
    }
    bits = exceptions * b->extra;
    return data + bit_bytes(bits) == size && (!(bits % 8) || !(table[data + bits / 8u] >> (bits % 8)));
}

/* The compiler calls this once without a destination to determine
   the sizes. The family reader knows them and writes in a single pass.
   The family may begin at an odd address. */
bool clarus_clm_bit_begin(clm_bit_writer *w, uint8_t *dst, uint32_t size, clm_bit_header header,
                          const clm_codes *book)
{
    uint32_t extra = book ? sizeof book->decode : 0;
    if (!header.count || header.count > UINT32_MAX - CLM_STREAM ||
        header.guard_bits > CLM_BIT_OFFSET || (dst && clarus_clm_bit_size(&header) + extra != size))
        return false;
    memset(w, 0, offsetof(clm_bit_writer, ids));
    w->header = header;
    w->codes = book;
    w->next_set = CLM_HOT_SETS;
    if (dst) {
        memset(dst, 0, size);
        memcpy(dst, &header, sizeof header);
        w->groups = dst + sizeof header;
        w->shape = w->groups + clm_answer_groups(header.count) * sizeof(clm_bit_group);
        if (book) {
            memcpy(w->shape, book->decode, extra);
            w->shape += extra;
        }
        w->guards = w->shape + bit_bytes(header.count);
        w->answers = w->guards + bit_bytes(header.guard_bits);
    }
    return true;
}

static bool put_bit_answer(clm_bit_writer *w, uint32_t value)
{
    if (w->values) {
        clm_values *v = w->values;
        if (value > UINT16_MAX)
            return false;
        if (!w->used)
            memset(v->slots, 0, sizeof v->slots);
        unsigned k = answer_slot(v->slots, (const uint8_t *)v->value, (int16_t)value);
        if (!v->slots[k]) {
            v->slots[k] = (uint16_t)(w->distinct + 1u);
            v->freq[w->distinct] = 0;
            v->value[w->distinct++] = (int16_t)value;
        }
        value = v->slots[k] - 1u;
        v->freq[value]++;
    } else {
        if (value >= CLM_ANSWER_GROUP)
            return false;
        if (value >= w->distinct)
            w->distinct = value + 1u;
    }
    w->ids[w->used++] = (uint16_t)value;
    return true;
}

static bool put_bit_guard(clm_bit_writer *w, uint8_t tag, uint16_t feat, uint32_t value)
{
    uint32_t code;
    unsigned width;
    if (tag < 128u || !put_guard(w->codes, tag, feat, value, w->first_set, &code, &width))
        return false;
    if (tag < 136u && value == w->next_set)
        w->next_set++;
    if (w->shape) {
        if (width > w->header.guard_bits - w->gp)
            return false;
        write_guard_bits(w->guards, w->gp, code);
    }
    w->gp += width;
    return w->gp <= CLM_BIT_OFFSET;
}

static bool finish_group(clm_bit_writer *w, uint32_t number)
{
    if (!w->used)
        return false;
    unsigned width = answer_width(w->distinct), extra = 0;
    if (w->values && !pack_values(w, number, &width, &extra))
        return false;
    uint32_t bits = width * w->used;
    if (bits > UINT32_MAX - w->ap)
        return false;
    if (w->groups) {
        if (bits > w->header.answer_bits - w->ap)
            return false;
        clm_bit_group group = {
            .bias = w->ap - w->rank * width,
            .first_set = (uint16_t)w->first_set, .width = (uint8_t)width, .extra = (uint8_t)extra
        };
        memcpy(w->groups + number * sizeof group, &group, sizeof group);
        if (width)
            for (uint32_t k = 0; k < w->used; k++)
                append_answer_bits(w->answers, w->ap + k * width, w->ids[k]);
    }
    w->ap += bits;
    w->rank += w->used;
    w->used = w->distinct = 0;
    return !w->groups || w->ordinal < w->header.count ||
           (w->gp == w->header.guard_bits && w->ap == w->header.answer_bits);
}

/* Tag zero denotes a local answer ID, or a signed halfword when
   selecting a value layout. Guard arguments are set IDs or
   unsigned zigzag values, exactly as they appear in the bundle columns. */
bool clarus_clm_bit_put(clm_bit_writer *w, uint8_t tag, uint16_t feat, uint32_t value)
{
    uint32_t i = w->ordinal;
    if (i >= w->header.count)
        return false;
    if (!(i % CLM_ANSWER_GROUP))
        w->first_set = w->next_set;
    if (tag) {
        if (!put_bit_guard(w, tag, feat, value))
            return false;
        if (w->shape) {
            w->shape[i / 8u] |= (uint8_t)(1u << (i & 7u));
        } else if (w->codes) {
            /* Only the compiler compares the cost without a prefix table. */
            uint32_t plain;
            if (!guard_code(tag, feat, value, w->first_set, &plain))
                return false;
            w->plain_guards += guard_width[plain & 511u];
        }
    } else if (!put_bit_answer(w, value)) {
        return false;
    }
    w->ordinal++;
    if (w->ordinal % CLM_ANSWER_GROUP && w->ordinal < w->header.count)
        return true;
    return finish_group(w, i / CLM_ANSWER_GROUP);
}

/* Bundles mark answers high bit first. The evaluator marks guards
   low bit first. Count the answers while converting each group. */
static unsigned restore_shape(const uint8_t *bits, unsigned n, uint8_t *dst)
{
    unsigned answers = 0;
    while (n >= 32) {
        uint32_t word = read_word(bits);
        answers += clarus_count_ones(word);
        word = reverse_octets(~word);
        memcpy(dst, &word, 4);
        bits += 4;
        dst += 4;
        n -= 32;
    }
    if (n) {
        uint32_t word = 0;
        memcpy(&word, bits, bit_bytes(n));
        answers += clarus_count_ones(word);
        word = reverse_octets(~word) & ((1u << n) - 1u);
        memcpy(dst, &word, bit_bytes(n));
    }
    return answers;
}

/* Within a group the two streams have independent order and offsets.
   Use the shape to split the work once, then consume each column in
   order, sharing the compiler's field encoding and size checks. */
bool clarus_clm_bit_columns(clm_bit_writer *w, clm_answers *answers, const uint8_t *shape,
                            const uint8_t *values, uint32_t nvalues, clm_guard_columns *guards)
{
    _Static_assert(CLM_ANSWER_GROUP % 32 == 0, "whole shape words per group");
    uint32_t v = 0;
    while (w->ordinal < w->header.count) {
        uint32_t start = w->ordinal;
        uint32_t left = w->header.count - start;
        unsigned step = left < CLM_ANSWER_GROUP ? left : CLM_ANSWER_GROUP;
        unsigned n = restore_shape(shape + start / 8, step, w->shape + start / 8);
        if (!n || n > step || step - n > guards->remaining)
            return false;
        w->first_set = w->next_set;
        for (unsigned j = 0; j < n; j++) {
            if (v == nvalues || values[v] >= 128)
                return false;
            uint8_t tag = values[v++];
            int32_t arg;
            if (!clm_literal(values, nvalues, &v, tag, &arg))
                return false;
            if (w->values) {
                if (arg < INT16_MIN || arg > INT16_MAX || !put_bit_answer(w, (uint16_t)arg))
                    return false;
            } else {
                uint8_t id[2];
                if (!clarus_clm_intern(answers, start, arg, id, sizeof id) ||
                    !put_bit_answer(w, clm_answer_id(id)))
                    return false;
            }
        }
        for (unsigned j = n; j < step; j++) {
            uint8_t tag, feat;
            uint32_t arg;
            if (!clm_column_guard(guards, 3, &tag, &feat, &arg) || !put_bit_guard(w, tag, feat, arg))
                return false;
        }
        w->ordinal += step;
        if (!finish_group(w, start / CLM_ANSWER_GROUP))
            return false;
    }
    return v == nvalues;
}

/* Return the encoded guard tag, or zero on a malformed field. The
   sequential reader may be unaligned and its book may be unchecked.
   Every caller checks the width before reading the operand. */
static inline uint8_t read_bit_guard(const uint8_t *book, bool book_checked, const uint8_t *guards,
                                     uint32_t limit, uint32_t *pos, uint16_t first_set,
                                     uint16_t *feat, int32_t *arg)
{
    if (*pos >= limit)
        return 0;
    uint32_t bits = bit_field(guards, *pos);
    if (book) {
        uint16_t cell;
        memcpy(&cell, book + (bits & 255u) * 2u, 2);
        unsigned sym = cell & 255u, len = 1u + ((cell >> 8) & 7u);
        unsigned width = 1u + (cell >> 11);
        if (width > limit - *pos ||
            (!book_checked && (sym >= CLM_SYMBOLS || cell != code_cell(sym, len))))
            return 0;
        *arg = 0;
        uint8_t tag = sym < CLM_DENSE_COUNT ? (uint8_t)(sym + CLM_DENSE_BASE)
                                            : decode_prefix(cell, guards, *pos, first_set, feat, arg);
        *pos += width;
        return tag;
    }
    unsigned width = guard_width[bits & 511u];
    if (width > limit - *pos)
        return 0;
    uint8_t tag = (uint8_t)(128u | (bits & 127u));
    *arg = 0;
    if (tag < CLM_DENSE_BASE) {
        uint32_t v = guard_value(guards, *pos, tag, width, first_set, feat);
        *arg = tag < 136u ? (int32_t)v : clm_zz_decode(v);
    }
    *pos += width;
    return tag;
}

/* check_bit_layout verifies every prefix cell, including copies, before
   check_rows starts. A standalone token has no such guarantee. */
static bool read_bit_token(uint32_t format, const uint8_t *code, clm_bit_header header, bool book_checked,
                           uint32_t ordinal, uint32_t rank, uint32_t *pos,
                           uint8_t *tag, uint16_t *feat, int32_t *arg)
{
    if (ordinal >= header.count)
        return false;
    const uint8_t *book = code + sizeof header + clm_answer_groups(header.count) * sizeof(clm_bit_group);
    const uint8_t *shape = book + clm_prefix_bytes(format);
    const uint8_t *guards = shape + bit_bytes(header.count);
    clm_bit_group group;
    memcpy(&group, code + sizeof header + (ordinal / CLM_ANSWER_GROUP) * sizeof group, sizeof group);
    *feat = 0;
    if (!bit_guard(shape, ordinal)) {
        uint32_t ap = group.bias + rank * group.width;
        if (group.width > 16 || ap > header.answer_bits || group.width > header.answer_bits - ap)
            return false;
        *tag = 0;
        *arg = (int32_t)(bit_field(guards + bit_bytes(header.guard_bits), ap) & ((1u << group.width) - 1u));
        return true;
    }
    *tag = read_bit_guard(clm_prefix_format(format) ? book : NULL, book_checked, guards,
                          header.guard_bits, pos, group.first_set, feat, arg);
    return *tag != 0;
}

#if defined(CLARUS_HOST_TOOL) || defined(CLARUS_LEGACY_TEST)
/* The sequential reader also works on an unaligned bundle section.
   Callers pass the global answer rank even when reading a guard. */
bool clarus_clm_bit_token(uint32_t format, const uint8_t *code, uint32_t size, uint32_t ordinal,
                          uint32_t rank, uint32_t *pos, uint8_t *tag, uint16_t *feat, int32_t *arg)
{
    clm_bit_header header;
    if (size < sizeof header)
        return false;
    memcpy(&header, code, sizeof header);
    if (header.guard_bits > CLM_BIT_OFFSET || size != clarus_clm_bit_size(&header) + clm_prefix_bytes(format))
        return false;
    return read_bit_token(format, code, header, false, ordinal, rank, pos, tag, feat, arg);
}
#endif

/* check_bit_layout verifies the spans and mask ranks once for the
   section. The row reader still checks each guard and answer ID. */
static inline int32_t local_value(const clm_hdr *h, uint32_t g, uint32_t rank,
                                  uint32_t id, const clm_bit_group *group)
{
    uint32_t first = TAB(h, CLM_T_BITS, uint32_t)[g];
    const uint8_t *data = TAB(h, CLM_T_BITS, uint8_t) + first;
    value_header field;
    memcpy(&field, data, sizeof field);
    uint32_t end = TAB(h, CLM_T_BITS, uint32_t)[g + 1u];
    return read_value(data + sizeof field, end - first - sizeof field, field, rank, id, group->width, group->extra);
}

bool clarus_clm_bit_row(const clm_hdr *h, uint32_t ordinal, uint32_t rank, uint32_t *pos,
                        uint8_t *tag, uint16_t *feat, int32_t *arg)
{
    const clm_bit_header *p = TAB(h, CLM_T_NODE, clm_bit_header);
    if (!read_bit_token(h->format, (const uint8_t *)p, *p, true, ordinal, rank, pos, tag, feat, arg))
        return false;
    if (*tag)
        return true;
    if (!clm_values_format(h->format))
        return clarus_clm_answer(TAB(h, CLM_T_BITS, uint8_t), COUNT(h, CLM_T_BITS), ordinal, arg);
    const clm_bit_group *groups = (const clm_bit_group *)(const void *)(p + 1);
    uint32_t g = ordinal / CLM_ANSWER_GROUP;
    *arg = local_value(h, g, rank, (uint32_t)*arg, groups + g);
    return *arg <= INT16_MAX;
}

/* Inspect consecutive answers up to a sentinel that fits in one
   word even when the first bit is at offset seven. */
enum { ANSWER_RUN = 24 };

static inline unsigned answer_run(const uint8_t *shape, uint32_t ordinal)
{
    uint32_t word = bit_field(shape, ordinal) | (1u << ANSWER_RUN);
#if defined(__GNUC__) || defined(__clang__)
    return (unsigned)__builtin_ctz(word);
#else
    unsigned n = 0;
    while (!(word & 1u)) {
        word >>= 1;
        n++;
    }
    return n;
#endif
}

/* Construct the index after decompression, or check an incoming one
   without writing to it. A block can span the end of one output and
   the start of the next. Every program ends with an empty prefix. */
static bool row_index(uint32_t format, const uint8_t *code, uint32_t len,
                      const uint8_t *index, uint8_t *dst, uint32_t words)
{
    bool paged = clm_paged_format(format);
    bool guards = clm_guard_index(format);
    bool bits = clm_bit_rows(format);
    unsigned page = bits ? CLM_BIT_BLOCKS : CLM_PAGE_BLOCKS;
    unsigned stride = bits ? 4u : guards ? CLM_GUARD_BYTES : paged ? sizeof(clm_page_block) : sizeof(clm_row_block);
    unsigned skip_shift = paged ? CLM_SKIP_SHIFT : 16u;
    const uint8_t *shape = NULL, *stream = NULL, *book = NULL;
    clm_bit_header header = { 0 };
    uint32_t pos = 0, depth = 0, n = 0, base = 0, ordinal = 0;
    if (words > UINT32_MAX / 4u || len > UINT32_MAX - CLM_STREAM)
        return false;
    uint32_t data = paged ? words - clm_page_count(words, guards) : words;
    uint32_t blocks = guards ? (2u * data) / 3u : paged ? data / 2u : data / 3u;
    if (bits) {
        if (!guards || !paged || len < sizeof header)
            return false;
        memcpy(&header, code, sizeof header);
        if (!header.count || header.count > UINT32_MAX - CLM_STREAM ||
            header.guard_bits > CLM_BIT_OFFSET || len != clarus_clm_bit_size(&header) + clm_prefix_bytes(format))
            return false;
        shape = code + sizeof header + clm_answer_groups(header.count) * sizeof(clm_bit_group);
        if (clm_prefix_format(format)) {
            book = shape;
            shape += clm_prefix_bytes(format);
        }
        stream = shape + bit_bytes(header.count);
        blocks = header.count / CLM_ROW_STRIDE + (header.count % CLM_ROW_STRIDE != 0);
        data = blocks;
    }
    if (blocks > UINT32_MAX / CLM_ROW_STRIDE + 1u || clm_index_words(format, blocks) != words)
        return false;
    while (bits ? ordinal < header.count : pos < len) {
        clm_row_block b = { pos, 0, (uint8_t)depth, UINT8_MAX, 0 };
        if (n >= blocks)
            return false;
        if (paged) {
            if (n % page == 0) {
                size_t off = (size_t)(data + n / page) * 4u;
                base = pos;
                if (dst)
                    memcpy(dst + off, &base, sizeof base);
                else if (memcmp(index + off, &base, sizeof base))
                    return false;
            }
            b.start -= base;
            if (b.start > CLM_PAGE_OFFSET)
                return false;
        }
        /* Within one output ordinal + depth advances by two on a
           guard and stays put on an answer, except for the final
           answer which advances it by one. Thus a 32-position block
           contains at most sixteen guards, even across outputs. */
        if (bits) {
            /* Each answer closes one guard until depth reaches zero.
               Further answers finish outputs of their own, so a run
               can reach this block's end but must never pass it. */
            uint32_t end = (n + 1u) * CLM_ROW_STRIDE;
            uint32_t last = end < header.count ? end : header.count;
            while (ordinal < last && ordinal + depth < end) {
                unsigned run = answer_run(shape, ordinal);
                if (run > last - ordinal)
                    run = last - ordinal;
                ordinal += run;
                depth = depth > run ? depth - run : 0;
                unsigned drop = run ? depth : UINT8_MAX;
                if (drop < b.minimum)
                    b.minimum = (uint8_t)drop;
                if (run == ANSWER_RUN || ordinal == last)
                    continue;
                /* A shorter run ends at the next guard. BIT_PAD allows
                   the width lookup even at the exact end of the stream. */
                unsigned width;
                if (book) {
                    uint16_t cell;
                    memcpy(&cell, book + 2u * (bit_field(stream, pos) & 255u), 2);
                    width = 1u + (cell >> 11);
                } else {
                    width = guard_size(stream, pos);
                }
                pos += width;
                if (pos > header.guard_bits || ++depth > CLM_STREAM)
                    return false;
                ordinal++;
            }
        } else {
            while (pos < len) {
                uint32_t at = guards ? ordinal + depth : ordinal;
                if (at / CLM_ROW_STRIDE != n)
                    break;
                uint8_t op;
                uint16_t feat;
                int32_t arg;
                if (!clm_row_token(format, code, len, &pos, &op, &feat, &arg))
                    return false;
                ordinal++;
                if (op != CLM_N_LEAF) {
                    b.open |= UINT32_C(1) << ((31u - at % CLM_ROW_STRIDE) >> guards);
                    if (++depth > CLM_STREAM)
                        return false;
                } else {
                    /* Remove the most recent guard in this block. */
                    b.open &= b.open - 1u;
                    if (depth)
                        depth--;
                    if (depth < b.minimum)
                        b.minimum = (uint8_t)depth;
                }
            }
        }
        /* Depth can exceed 31 inside the block. Only the two stored
           depths must fit. A block with no drops keeps the wide index. */
        if (paged && (b.depth > CLM_PAGE_DEPTH || b.minimum > CLM_PAGE_DEPTH))
            return false;
        /* Every layout ends in a word with the skip in its high
           bits. The prefix holds start and open in a wide block,
           just the open bits on a page, or nothing for bit rows. */
        size_t off = (size_t)n * stride;
        unsigned head = stride - 4u;
        uint32_t info = paged ? b.start | ((uint32_t)b.depth << CLM_DEPTH_SHIFT) |
                                ((uint32_t)b.minimum << CLM_MIN_SHIFT)
                              : b.depth | ((uint32_t)b.minimum << 8);
        const void *prefix = paged ? (const void *)&b.open : (const void *)&b;
        if (dst) {
            if (head)
                memcpy(dst + off, prefix, head);
            memcpy(dst + off + head, &info, 4);
        } else if ((head && memcmp(index + off, prefix, head)) ||
                   (read_word(index + off + head) & ((1u << skip_shift) - 1u)) != info)
            return false;
        n++;
    }
    if (n != blocks || depth || (bits && pos != header.guard_bits))
        return false;
    if (!bits && guards && (n & 1u)) {
        uint16_t pad = 0;
        size_t off = (size_t)n * stride;
        if (dst)
            memcpy(dst + off, &pad, 2);
        else if (memcmp(index + off, &pad, 2))
            return false;
    }

    /* The backward pass needs only those final words. Each later
       skip has already been checked when we use it. Saturate long
       distances so even a very large program fits the same index. */
    uint32_t limit = UINT32_MAX >> skip_shift;
    unsigned min_shift = paged ? CLM_MIN_SHIFT : 8u;
    unsigned min_mask = paged ? CLM_PAGE_DEPTH : 255u;
    for (uint32_t i = n; i-- > 0;) {
        size_t off = (size_t)(i + 1u) * stride - 4u;
        uint32_t info = read_word(index + off);
        uint32_t low = (info >> min_shift) & min_mask;
        uint32_t j = i + 1;
        while (j < n && j - i < limit) {
            uint32_t next = read_word(index + (size_t)(j + 1u) * stride - 4u);
            if (((next >> min_shift) & min_mask) < low)
                break;
            j += next >> skip_shift;
        }
        uint32_t skip = j - i < limit ? j - i : limit;
        if (dst) {
            info |= skip << skip_shift;
            memcpy(dst + off, &info, 4);
        } else if (info >> skip_shift != skip)
            return false;
    }
    return true;
}

bool clarus_clm_row_index(uint32_t format, const uint8_t *code, uint32_t len, uint8_t *dst, uint32_t words)
{
    return row_index(format, code, len, dst, dst, words);
}

static bool check_bit_layout(const clm_hdr *h)
{
    const clm_bit_header *p = TAB(h, CLM_T_NODE, clm_bit_header);
    uint32_t len = COUNT(h, CLM_T_NODE);
    bool values = clm_values_format(h->format);
    if (len < sizeof *p || !p->count || p->count > UINT32_MAX - CLM_STREAM ||
        p->guard_bits > CLM_BIT_OFFSET || clarus_clm_bit_size(p) + clm_prefix_bytes(h->format) != len ||
        (!values && !check_answers(h, p->count)))
        return false;
    const clm_bit_group *groups = (const clm_bit_group *)(const void *)(p + 1);
    const uint32_t *offset = TAB(h, CLM_T_BITS, uint32_t);
    const uint8_t *pool = (const uint8_t *)offset;
    uint32_t words = COUNT(h, CLM_T_BITS);
    if (values) {
        uint32_t n = clm_answer_groups(p->count);
        if (words > UINT32_MAX / 4u || n + 1u >= words || offset[0] != (n + 1u) * 4u ||
            offset[n] > words * 4u - BIT_PAD || words * 4u - offset[n] >= BIT_PAD + 4u)
            return false;
        for (uint32_t i = offset[n]; i < words * 4u; i++)
            if (pool[i])
                return false;
    }
    const uint8_t *shape = bit_shape(p);
    if (clm_prefix_format(h->format)) {
        if (!clarus_clm_lengths(shape, NULL))
            return false;
        shape += clm_prefix_bytes(h->format);
    }
    const uint8_t *guards = shape + bit_bytes(p->count);
    const uint8_t *answers = guards + bit_bytes(p->guard_bits);
    if ((bit_field(shape, p->count) & ((1u << ((0u - p->count) & 7u)) - 1u)) ||
        (bit_field(guards, p->guard_bits) & ((1u << ((0u - p->guard_bits) & 7u)) - 1u)) ||
        bit_field(answers, p->answer_bits) || answers[bit_bytes(p->answer_bits) + BIT_PAD - 1u])
        return false;
    uint32_t rank = 0, ap = 0;
    for (uint32_t i = 0; i < p->count;) {
        uint32_t j = i / CLM_ANSWER_GROUP;
        const clm_bit_group *group = groups + j;
        unsigned width = group->width;
        if (group->bias != ap - rank * width ||
            (!values && (group->extra || width != answer_width(offset[j + 1u] - offset[j]))))
            return false;
        uint32_t start = rank;
        uint32_t n = p->count - i;
        if (n > CLM_ANSWER_GROUP)
            n = CLM_ANSWER_GROUP;
        /* Each zero in the shape is one answer. A partial final word
           may include guard data, so keep only the current group's bits. */
        uint32_t end = i + n;
        rank += n;
        while (i < end) {
            uint32_t count = end - i < 32u ? end - i : 32u;
            uint32_t word = bit_field(shape, i);
            rank -= clarus_count_ones(word << (32u - count));
            i += count;
        }
        if (values && !check_value_group(pool, words, j, group, start, rank - start))
            return false;
        uint32_t bits = width * (rank - start);
        if (bits > p->answer_bits - ap)
            return false;
        ap += bits;
    }
    return ap == p->answer_bits;
}

/* check_bit_layout and check_outputs establish the stream and
   dictionary bounds before the first output. Share the same view
   and guard reader when evaluating a validated output. */
typedef struct bit_program {
    const clm_bit_group *groups;
    const uint8_t *book, *shape, *guards;
    const clm_guard *dict;
} bit_program;

static inline bit_program bit_view(const clm_hdr *h, const clm_bit_header *p)
{
    bit_program r;
    r.groups = (const clm_bit_group *)(const void *)(p + 1);
    r.book = clm_prefix_format(h->format) ? bit_shape(p) : NULL;
    r.shape = bit_shape(p) + clm_prefix_bytes(h->format);
    r.guards = r.shape + bit_bytes(p->count);
    r.dict = TAB(h, CLM_T_INT, clm_guard) + COUNT(h, CLM_T_INT) - CLM_DENSE_COUNT;
    return r;
}

/* An ordinary comparison names a feature slot. The last slot in each
   operator carries the seven-bit feature number in the stream. */
static inline uint16_t mapped_slot(const bit_program *v, uint8_t tag, uint16_t extended)
{
    const uint8_t *map = (const uint8_t *)v->dict - CLM_MAP_BYTES;
    return (tag & 7u) == 7u ? extended : map[tag - 128u];
}

static inline unsigned mapped_guard(const bit_program *v, uint32_t ordinal, uint32_t *position,
                                    uint32_t limit, uint16_t *feat, int32_t *arg)
{
    uint16_t first = v->groups[ordinal / CLM_ANSWER_GROUP].first_set;
    uint8_t tag = read_bit_guard(v->book, true, v->guards, limit, position, first, feat, arg);
    if (!tag)
        return 0;
    if (tag >= CLM_DENSE_BASE) {
        const clm_guard *g = v->dict + (tag - CLM_DENSE_BASE);
        *feat = g->feat;
        *arg = (int16_t)g->arg;
        return g->op;
    }
    *feat = mapped_slot(v, tag, *feat);
    return 1u + (tag - 128u) / CLM_FEATURE_TAGS;
}

/* check_value_group has checked the widths, exception ranks and
   stream lengths. When every possible code has a slot and even
   the largest delta fits this output, no ID can be out of range.
   Repeat the test at output boundaries within a group. */
static bool all_answers_fit(value_header field, const clm_bit_group *group, bool record, uint32_t records)
{
    int32_t high = field.base + (int32_t)((1u << field.bits) - 1u);
    if (high > INT16_MAX || (record && (field.base < 0 || (uint32_t)high >= records)))
        return false;

    /* With no table the IDs are deltas. A full table of common
       values also uses literal deltas for exceptions. Otherwise
       every extended ID must have a slot after the common ones. */
    uint32_t common = 1u << group->width;
    return !field.count || field.count == common ||
           (group->extra && field.count == common + (common << group->extra));
}

/* Scan in group order. An output may end in the middle of a group
   or continue through the next one. Keep the answer rank and open
   guard count across those boundaries. */
static bool check_bit_rows(const checker *k, const clm_out *o, uint32_t *pos, uint32_t *ordinal,
                           uint32_t outputs)
{
    const clm_hdr *h = k->h;
    const clm_bit_header *p = TAB(h, CLM_T_NODE, clm_bit_header);
    bit_program v = bit_view(h, p);
    uint32_t sets = clm_set_count(h), records = record_count(h);
    const uint8_t *answers = v.guards + bit_bytes(p->guard_bits);
    uint32_t first = (o->b + outputs) / 2u;
    uint32_t depth = 0, rows = 0;
    uint32_t cursor = *pos;
    bool values = clm_values_format(h->format);
    const uint32_t *off = TAB(h, CLM_T_BITS, uint32_t);
    for (uint32_t i = *ordinal; i < p->count;) {
        uint32_t g = i / CLM_ANSWER_GROUP;
        const clm_bit_group *group = v.groups + g;
        const uint8_t *table = NULL;
        value_header field = { 0 };
        uint32_t size = 0;
        if (values) {
            table = (const uint8_t *)off + off[g];
            memcpy(&field, table, sizeof field);
            table += sizeof field;
            size = off[g + 1u] - off[g] - sizeof field;
        }
        bool range_checked = values && all_answers_fit(field, group, o->type == CLM_O_ROWS_REC, records);
        uint32_t n = CLM_ANSWER_GROUP - i % CLM_ANSWER_GROUP;
        uint32_t end = p->count - i < n ? p->count : i + n;
        for (; i < end; i++) {
            if (bit_guard(v.shape, i)) {
                uint16_t f = 0;
                int32_t arg = 0;
                uint8_t tag = read_bit_guard(v.book, true, v.guards, p->guard_bits,
                                             &cursor, group->first_set, &f, &arg);
                if (tag >= CLM_DENSE_BASE) {
                    /* The dictionary check covers the operator and its
                       argument. Feature use depends on this output. */
                    f = v.dict[tag - CLM_DENSE_BASE].feat;
                } else {
                    if (!tag || (tag < 128u + CLM_FEATURE_TAGS && (uint32_t)arg >= sets))
                        return false;
                    f = mapped_slot(&v, tag, f);
                }
                if (++depth > CLM_STREAM || !feature_used(k, o->set, f))
                    return false;
            } else {
                uint32_t rank = first + rows;
                uint32_t ap = group->bias + rank * group->width;
                if (ap > p->answer_bits || group->width > p->answer_bits - ap)
                    return false;
                if (!range_checked) {
                    uint32_t id = bit_field(answers, ap) & ((1u << group->width) - 1u);
                    int32_t arg;
                    if (values) {
                        arg = read_value(table, size, field, rank, id, group->width, group->extra);
                        if (arg > INT16_MAX)
                            return false;
                    } else {
                        if (id >= off[g + 1u] - off[g])
                            return false;
                        arg = TAB(h, CLM_T_BITS, int16_t)[off[g] + id];
                    }
                    if (o->type == CLM_O_ROWS_REC && (uint32_t)arg >= records)
                        return false;
                }
                if (++rows == o->c) {
                    *pos = cursor;
                    *ordinal = i + 1u;
                    return depth == 0;
                }
                if (!depth)
                    return false;
                depth--;
            }
        }
    }
    return false;
}

static bool check_rows(const checker *k, const clm_out *o, uint32_t *pos, uint32_t *ordinal,
                       uint32_t outputs)
{
    const clm_hdr *h = k->h;
    uint32_t len = COUNT(h, CLM_T_NODE);
    if (!clm_row_format(h->format) || o->set >= CLARUS_CLM_SETS ||
        o->unit > CLM_U_MS || o->b != *ordinal || !o->c)
        return false;
    if (clm_bit_rows(h->format)) {
        if ((o->a & CLM_BIT_OFFSET) != *pos || (o->a >> 24) != outputs)
            return false;
        return check_bit_rows(k, o, pos, ordinal, outputs);
    }
    if (o->a != *pos || o->c > len - *pos)
        return false;
    uint32_t first = (o->b + outputs) / 2u;
    uint32_t depth = 0, rows = 0;
    do {
        uint8_t op;
        uint16_t feat;
        int32_t arg;
        if (!clm_read_row(h, *ordinal, first + rows, pos, &op, &feat, &arg))
            return false;
        (*ordinal)++;
        if (op == CLM_N_LEAF) {
            if (o->type == CLM_O_ROWS_REC && (uint32_t)arg >= record_count(h))
                return false;
            if (++rows == o->c)
                return depth == 0;
            if (!depth)
                return false;
            depth--;
        } else if (++depth > CLM_STREAM || !feature_used(k, o->set, feat) ||
                   (op == CLM_N_IN && (uint32_t)arg >= clm_set_count(h))) {
            return false;
        }
    } while (*pos < len);
    return false;
}

static bool check_outputs(const checker *k)
{
    const clm_hdr *h = k->h;
    const clm_out *out = TAB(h, CLM_T_OUT, clm_out);
    const clm_table *tab = TAB(h, CLM_T_TABLE, clm_table);
    const clm_step *step = TAB(h, CLM_T_STEP, clm_step);
    uint32_t yes_base = 0;          /* format 3: where the next tree's run in CLM_T_YES begins */
    bool indexed = h->format == CLARUS_CLM_FORMAT_INDEXED;
    uint32_t code_end = 0, ordinal = 0, outputs = 0;
    bool bits = clm_bit_rows(h->format);

    if (bits && !check_bit_layout(h))
        return false;

    if (clm_short_format(h->format)) {
        uint32_t n = COUNT(h, CLM_T_INT);
        unsigned count = 256u - clm_short_base(h->format);
        if (n < clm_dictionary_words(h->format))
            return false;
        const clm_guard *table = TAB(h, CLM_T_INT, clm_guard) + (n - count);
        for (unsigned i = 0; i < count; i++) {
            const clm_guard *g = table + i;
            if (g->op == CLM_N_IN) {
                if (g->arg >= CLM_HOT_SETS || g->arg >= clm_set_count(h))
                    return false;
            } else if ((g->op != CLM_N_LT && g->op != CLM_N_EQ) || clm_zz_encode((int16_t)g->arg) >= CLM_HOT_SETS) {
                return false;
            }
        }
    }
    if (indexed && COUNT(h, CLM_T_YES) != clm_rank_words(COUNT(h, CLM_T_NODE)))
        return false;
    for (uint32_t i = 0; i < COUNT(h, CLM_T_OUT); i++) {
        const clm_out *o = &out[i];

        if (o->name >= COUNT(h, CLM_T_STR))
            return false;
        switch (o->type) {
        case CLM_O_ROWS_INT:
        case CLM_O_ROWS_REC:
#ifndef CLARUS_HOST_TOOL
            if (o->source != 0)
                return false;
#endif
            if (!check_rows(k, o, &code_end, &ordinal, outputs++))
                return false;
            break;
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
        case CLM_O_SELECT:
        case CLM_O_LENGTH:
        case CLM_O_DURATION:
        case CLM_O_FLAG:
        case CLM_O_COUNT:
        case CLM_O_PLACE:
        case CLM_O_HEIGHT:
        case CLM_O_BAND:
            if (!check_select(k, o))
                return false;
            break;
        case CLM_O_MATCH:
            if (!check_match(h, o))
                return false;
            break;
        case CLM_O_GUARD:
            if (!check_guards(k, o))
                return false;
            break;
        case CLM_O_FIXED:
            /* A target can sit below the pitch floor. Only durations
               require the sign bit of this integer to be clear. */
            if (!clm_has_ranks(h->format) || o->set >= CLARUS_CLM_SETS ||
                o->unit > CLM_U_MS || (o->unit == CLM_U_MS && o->a > INT32_MAX) || o->b || o->c != 1)
                return false;
            break;
#endif
#ifdef CLARUS_LEGACY_TREES
        case CLM_O_TREE_INT:
        case CLM_O_TREE_REC:
            if (clm_row_format(h->format) || (indexed && o->a != code_end) || !check_tree(k, o, yes_base))
                return false;
            if (indexed)
                code_end += o->b;
            else if (h->format == CLARUS_CLM_FORMAT)
                yes_base += o->c - 1u;
            break;
#endif
        case CLM_O_TABLE: {
            const clm_table *t;

            if (o->a >= COUNT(h, CLM_T_TABLE) || o->unit > CLM_U_MS)
                return false;
            t = &tab[o->a];
            if (o->set == CLM_NO_SET) {
                if (t->f1 != CLM_NO_FEAT || t->f2 != CLM_NO_FEAT)
                    return false;
            } else if (!feature_used(k, o->set, t->f1) ||
                       (t->n2 > 0 ? !feature_used(k, o->set, t->f2) : t->f2 != CLM_NO_FEAT)) {
                return false;
            }
            break;
        }
        case CLM_O_FORM:
            if (o->b == 0 || o->b > CLARUS_CLM_STEPS_MAX || o->c > CLARUS_CLM_ARGS_MAX ||
                !in_table(o->a, o->b, COUNT(h, CLM_T_STEP)))
                return false;
            for (uint32_t s = o->a; s < o->a + o->b; s++)
                for (int j = 0; j < 4; j++)
                    if (step[s].o[j].kind == CLM_A_ARG && (uint32_t)step[s].o[j].v >= o->c)
                        return false;
            break;
        default:
            return false;
        }
    }
    /* Each indexed instruction and checkpoint must have been checked once. */
    if (indexed)
        return code_end == COUNT(h, CLM_T_NODE);
    if (bits) {
        const clm_bit_header *p = TAB(h, CLM_T_NODE, clm_bit_header);
        return ordinal == p->count && code_end == p->guard_bits &&
               row_index(h->format, (const uint8_t *)p, COUNT(h, CLM_T_NODE),
                         TAB(h, CLM_T_YES, uint8_t), NULL, COUNT(h, CLM_T_YES));
    }
    if (clm_row_format(h->format))
        return ordinal && code_end == COUNT(h, CLM_T_NODE) &&
               (!clm_answer_format(h->format) || check_answers(h, ordinal)) &&
               row_index(h->format, TAB(h, CLM_T_NODE, uint8_t), code_end,
                         TAB(h, CLM_T_YES, uint8_t), NULL, COUNT(h, CLM_T_YES));
    /* Format 3: the runs of the trees fill CLM_T_YES exactly. */
    return h->format != CLARUS_CLM_FORMAT || yes_base == COUNT(h, CLM_T_YES);
}

bool clarus_clm_vectors_begin(const clm_hdr *h, clm_vectors *r)
{
    *r = (clm_vectors){ .data = TAB(h, CLM_T_CHECK, uint8_t), .len = COUNT(h, CLM_T_CHECK) };
    return !r->len || (clm_read_uleb(r->data, r->len, &r->at, &r->count) && r->count);
}

/* Read one check in source order. A reference is a byte distance to
   literal values, never another instruction. Limit it to the prefix
   before this check, even when validating untrusted data. */
bool clarus_clm_vector(const clm_hdr *h, clm_vectors *r, clm_check *c, int32_t *feat)
{
    uint32_t start = r->at, tag, flags = 0, u, entry;
    if (!clm_read_uleb(r->data, r->len, &r->at, &tag))
        return false;
    if (clm_shared_checks(h->format)) {
        flags = tag & 3u;
        tag >>= 2;
    }
    if (tag >= COUNT(h, CLM_T_OUT))
        return false;
    c->out = tag;
    const clm_out *o = TAB(h, CLM_T_OUT, clm_out) + tag;
    bool form = o->type == CLM_O_FORM;
    if (flags & CLM_SAME_KEYS) {
        if (!r->keys)
            return false;
    } else {
        if (!clm_read_uleb(r->data, r->len, &r->at, &r->n))
            return false;
        if (clm_shared_checks(h->format)) {
            if (r->n > CLARUS_CLM_POS_MAX || r->n > r->len - r->at)
                return false;
            r->keys = r->data + r->at;
            r->at += r->n;
        }
    }
    c->n = r->n;
    if (form ? c->n != o->c : o->set == CLM_NO_SET)
        return false;
    uint32_t limit = r->len;
    if (flags & CLM_PRIOR_VALUES) {
        if (!clm_read_uleb(r->data, r->len, &r->at, &u) || !u || u > start)
            return false;
        c->first = start - u;
        limit = start;
    } else {
        c->first = r->at;
    }
    uint32_t at = c->first;
    for (uint32_t j = 0; j < c->n; j++) {
        uint32_t pos;
        int32_t value;
        if (!clm_check_arg(r, form, j, &at, limit, &pos, &value) || (form && pos != j))
            return false;
        if (feat)
            feat[pos] = value;
    }
    if (!(flags & CLM_PRIOR_VALUES))
        r->at = at;
    if (!clm_read_uleb(r->data, r->len, &r->at, &u) || !clm_read_uleb(r->data, r->len, &r->at, &entry))
        return false;
    c->want = clm_zz_decode(u);
    c->entry = entry - 1u;
    return true;
}

static bool check_checks_v2(const clm_hdr *h)
{
    clm_vectors r;
    if (!clarus_clm_vectors_begin(h, &r))
        return false;
    for (uint32_t i = 0; i < r.count; i++) {
        clm_check c;
        if (!clarus_clm_vector(h, &r, &c, NULL))
            return false;
        const clm_out *o = TAB(h, CLM_T_OUT, clm_out) + c.out;
        bool record = o->type == CLM_O_TREE_REC || o->type == CLM_O_ROWS_REC;
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
        record |= o->type == CLM_O_MATCH || o->type == CLM_O_SELECT || o->type == CLM_O_PLACE || o->type == CLM_O_BAND;
#endif
        if (record && (uint32_t)c.want >= record_count(h))
            return false;
    }
    return r.at == r.len;
}

static bool check_checks(const clm_hdr *h)
{
    const clm_check *chk;
    const clm_out *out;
    const int32_t *ints;

    if (clm_is_code(h->format))
        return check_checks_v2(h);
    chk = TAB(h, CLM_T_CHECK, clm_check);
    out = TAB(h, CLM_T_OUT, clm_out);
    ints = TAB(h, CLM_T_INT, int32_t);

    for (uint32_t i = 0; i < COUNT(h, CLM_T_CHECK); i++) {
        const clm_check *c = &chk[i];
        const clm_out *o;

        if (c->out >= COUNT(h, CLM_T_OUT))
            return false;
        o = &out[c->out];
        if (o->type == CLM_O_FORM) {
            if (c->n != o->c || !in_table(c->first, c->n, COUNT(h, CLM_T_INT)))
                return false;
            continue;
        }
        if (o->set == CLM_NO_SET || !in_table(c->first, 2 * (uint64_t)c->n, COUNT(h, CLM_T_INT)))
            return false;
        for (uint32_t j = 0; j < c->n; j++)
            if (ints[c->first + 2 * j] < 0 || ints[c->first + 2 * j] >= CLARUS_CLM_POS_MAX)
                return false;
        if (o->type == CLM_O_TREE_REC && (c->want < 0 || (uint32_t)c->want >= record_count(h)))
            return false;
    }
    return true;
}

/* clarus_clm_open's checker and tree stack, on the scratch stack (base/scratch.h). */
struct open_tmp {
    checker  k;
    uint32_t end_stack[CHECK_DEPTH];
    uint32_t yes_test[CHECK_DEPTH];
    uint32_t yes_from[CHECK_DEPTH];
};

static int open_with(clarus_clm *m, const void *blob, size_t len, clarus_clm_schema schema, void *ctx,
                     struct open_tmp *t)
{
    checker *k = &t->k;

    if (m == NULL)
        return CLARUS_E_ARG;
    memset(m, 0, sizeof *m);
    if (blob == NULL || ((uintptr_t)blob & 3u) != 0)
        return CLARUS_E_ARG;
    memset(k, 0, sizeof *k);
    k->end_stack = t->end_stack;
    k->yes_test = t->yes_test;
    k->yes_from = t->yes_from;
    k->h = (const clm_hdr *)blob;
    if (!check_header(k->h, len) || !check_records(k->h) || !check_uses(k, schema, ctx) ||
        !check_sets(k->h) || !check_shapes(k->h) || !check_tables(k->h) || !check_steps(k->h) ||
        !check_outputs(k) || !check_checks(k->h))
        return CLARUS_E_DATA;
    m->blob = blob;
    m->len = len;
    m->bound = k->h->bound;
    return CLARUS_E_OK;
}

int clarus_clm_open(clarus_clm *m, const void *blob, size_t len, clarus_clm_schema schema, void *ctx)
{
    size_t mark = clarus_scratch_mark();
    struct open_tmp *t = CLARUS_SCRATCH_NEW(struct open_tmp, 1);
    int rc = t != NULL ? open_with(m, blob, len, schema, ctx, t) : CLARUS_E_NOMEM;

    if (t == NULL && m != NULL)
        memset(m, 0, sizeof *m);
    clarus_scratch_release(mark);
    return rc;
}

/* ---- what a model holds ---------------------------------------------------------------------- */

int clarus_clm_uses(const clarus_clm *m, int i, int *set, int *index, clarus_clm_feat *out)
{
    const clm_hdr *h = header(m);
    const clm_use *u;

    if (h == NULL || i < 0 || (uint32_t)i >= COUNT(h, CLM_T_USE))
        return 0;
    u = TAB(h, CLM_T_USE, clm_use) + i;
    if (set != NULL)
        *set = u->set;
    if (index != NULL)
        *index = (int)u->pos;
    if (out != NULL) {
        out->name = TAB(h, CLM_T_STR, char) + u->name;
        out->kind = u->kind;
        out->domain = u->domain;
    }
    return 1;
}

int clarus_clm_outputs(const clarus_clm *m)
{
    const clm_hdr *h = header(m);

    return h == NULL ? 0 : (int)COUNT(h, CLM_T_OUT);
}

const char *clarus_clm_output_name(const clarus_clm *m, int out)
{
    const clm_hdr *h = header(m);
    const clm_out *o = output(h, out);

    return o == NULL ? NULL : TAB(h, CLM_T_STR, char) + o->name;
}

int clarus_clm_find(const clarus_clm *m, const char *name)
{
    const clm_hdr *h = header(m);

    if (h == NULL || name == NULL)
        return CLARUS_E_ARG;
    for (uint32_t i = 0; i < COUNT(h, CLM_T_OUT); i++) {
        const char *key = TAB(h, CLM_T_STR, char) + TAB(h, CLM_T_OUT, clm_out)[i].name;
        if (key[0] == name[0] && strcmp(key, name) == 0)
            return (int)i;
    }
    return CLARUS_E_ARG;
}

uint32_t clarus_clm_entries(const clarus_clm *m, int out)
{
    const clm_hdr *h = header(m);
    const clm_out *o = output(h, out);

    if (o == NULL)
        return 0;
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
    if (o->type == CLM_O_FIXED || o->type == CLM_O_GUARD || o->type == CLM_O_MATCH ||
        o->type == CLM_O_SELECT || o->type == CLM_O_LENGTH || o->type == CLM_O_FLAG || clm_blocks(o->type))
        return o->c;
#endif
#ifdef CLARUS_LEGACY_TREES
    if (o->type == CLM_O_TREE_INT || o->type == CLM_O_TREE_REC)
        return o->c;
#endif
    if (clm_rows(o->type))
        return o->c;
    if (o->type == CLM_O_TABLE) {
        const clm_table *t = TAB(h, CLM_T_TABLE, clm_table) + o->a;

        return t->n1 * (t->n2 > 0 ? t->n2 : 1);
    }
    return 0;
}

/* ---- trees ----------------------------------------------------------------------------------- */

static bool set_has(const clm_hdr *h, uint32_t set, int32_t v)
{
    if (clm_mask_format(h->format))
        return clm_set_member(h, set, v);
    if (clm_is_code(h->format)) {
        const clm_set_v2 *s = TAB(h, CLM_T_SET, clm_set_v2) + set;
        const uint32_t *words = TAB(h, CLM_T_BITS, uint32_t) + s->bits;

        if (v >= 0 && (uint32_t)v < s->nbits)
            return (words[(uint32_t)v / 32] >> ((uint32_t)v % 32)) & 1u;
        if (s->nloose > 0) {
            const uint32_t *loose = words + ((uint32_t)s->nbits + 31u) / 32u;

            for (uint32_t i = 0; i < s->nloose; i++)
                if ((int32_t)loose[i] == v)
                    return true;
        }
        return false;
    }
    {
        const clm_set *s = TAB(h, CLM_T_SET, clm_set) + set;
        const int32_t *loose = TAB(h, CLM_T_INT, int32_t) + s->loose;

        if (v >= 0 && (uint32_t)v < s->nbits)
            return (TAB(h, CLM_T_BITS, uint32_t)[s->bits + (uint32_t)v / 32] >> ((uint32_t)v % 32)) & 1u;
        for (uint32_t i = 0; i < s->nloose; i++)
            if (loose[i] == v)
                return true;
        return false;
    }
}

/* Width of an answer or short guard. For ordinary guards include the
   first operand byte and set bit 7 to check it for a continuation.
   The last feature in each group of 32 or 8 has an extension byte. */
#define EIGHT(x) x, x, x, x, x, x, x, x
#define GUARDS EIGHT(130), EIGHT(130), EIGHT(130), 130, 130, 130, 130, 130, 130, 130, 131
static const uint8_t row_width[] = {
    EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1),          /* 0..47 */
    EIGHT(2), EIGHT(2), EIGHT(2), EIGHT(2), EIGHT(2), EIGHT(2),
    EIGHT(2), EIGHT(2), EIGHT(2), 2, 2, 2, 2, 2, 3, 3, 5,             /* 48..127 */
    GUARDS, GUARDS, GUARDS,                                             /* 128..223 */
    EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1)                             /* 224..255 */
};
static const uint8_t pooled_width[] = {
    EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1),
    EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1),
    1, 1, 1, 1, 2, 2, 2, 2,                                           /* 120..127 */
    GUARDS, GUARDS, GUARDS,
    EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1)
};
#define FEATURES 130, 130, 130, 130, 130, 130, 130, 131
static const uint8_t dense_width[] = {
    EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1),
    EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1),
    1, 1, 1, 1, 2, 2, 2, 2,
    FEATURES, FEATURES, FEATURES,
    EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1),
    EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1), EIGHT(1)
};
#undef FEATURES
_Static_assert(sizeof dense_width == 256 && CLM_DENSE_BASE == 152, "dense comparison widths");
_Static_assert(sizeof pooled_width == 256 && CLM_DIRECT_ANSWERS == 124, "pooled answer widths");
#undef GUARDS
#undef EIGHT
_Static_assert(sizeof row_width == 256, "width for every ordered tag");

static int32_t run_bit_rows(const clm_hdr *h, const clm_out *o, const int32_t *feat, uint32_t *entry)
{
    const clm_bit_header *p = TAB(h, CLM_T_NODE, clm_bit_header);
    bit_program v = bit_view(h, p);
    const clm_bit_group *groups = v.groups;
    const uint16_t *book = (const uint16_t *)(const void *)v.book;
    const uint8_t *shape = v.shape;
    const uint8_t *guards = v.guards;
    const uint32_t *index = TAB(h, CLM_T_YES, uint32_t);
    const uint32_t *bases = index + (p->count + CLM_ROW_STRIDE - 1u) / CLM_ROW_STRIDE;
    uint32_t pos = o->a & CLM_BIT_OFFSET, ordinal = o->b, depth = 0;

    while (bit_guard(shape, ordinal)) {
        uint16_t f = 0;
        int32_t arg = 0;
        unsigned op = mapped_guard(&v, ordinal, &pos, p->guard_bits, &f, &arg);
        ordinal++;
        int32_t value = feat[f];
        bool hit = op == CLM_N_IN ? clm_set_member(h, (uint32_t)arg, value)
                                  : op == CLM_N_LT ? value < arg : value == arg;
        unsigned matched = depth++;
        if (hit)
            continue;

        /* Seek the first answer that drops this prefix. In this block
           we only need the widths of skipped guards. If the prefix
           remains open, jump to the first block whose minimum reaches
           the requested depth. No per-guard skip mask is needed. */
        uint32_t at = ordinal - 1u + matched;
        uint32_t i = at / CLM_ROW_STRIDE;
        unsigned left = (31u - at % CLM_ROW_STRIDE) / 2u;
        while (depth > matched) {
            unsigned run = answer_run(shape, ordinal);
            if (run >= depth - matched) {
                ordinal += depth - matched;
                depth = matched;
                break;
            }
            ordinal += run;
            depth -= run;
            if (run == ANSWER_RUN)
                continue;
            if (left) {
                uint16_t word;
                memcpy(&word, guards + pos / 8u, 2);
                unsigned head = word >> (pos & 7u);
                pos += book ? 1u + (book[head & 255u] >> 11) : guard_width[head & 511u];
                depth++;
                ordinal++;
                left--;
                continue;
            }

            uint32_t info = index[++i];
            while (((info >> CLM_MIN_SHIFT) & CLM_PAGE_DEPTH) > matched) {
                i += info >> CLM_SKIP_SHIFT;
                info = index[i];
            }
            pos = bases[i / CLM_BIT_BLOCKS] + (info & CLM_PAGE_OFFSET);
            depth = (info >> CLM_DEPTH_SHIFT) & CLM_PAGE_DEPTH;
            ordinal = i * CLM_ROW_STRIDE + (o->b & 1u) - depth;
            left = CLM_ROW_STRIDE / 2u;
        }
    }
    /* The number of preceding answers equals the number of preceding
       guards plus one per finished output, minus the open prefix. */
    uint32_t rank = (ordinal - depth + (o->a >> 24)) / 2u;
    uint32_t g = ordinal / CLM_ANSWER_GROUP;
    const clm_bit_group *group = groups + g;
    uint32_t ap = group->bias + rank * group->width;
    uint32_t id = bit_field(guards + bit_bytes(p->guard_bits), ap) & ((1u << group->width) - 1u);
    if (entry)
        *entry = (ordinal - depth - o->b) / 2u;
    if (clm_values_format(h->format))
        return local_value(h, g, rank, id, group);
    uint32_t first = TAB(h, CLM_T_BITS, uint32_t)[g];
    return TAB(h, CLM_T_BITS, int16_t)[first + id];
}

/* Return the first row whose conditions all hold. A mismatch rules
   out every row sharing that prefix. No condition has a jump operand.
   The sparse index can skip whole blocks of disqualified rows without
   testing their features or reading their answers. */
static int32_t run_rows(const clm_hdr *h, const clm_out *o, const int32_t *feat, uint32_t *entry)
{
    if (clm_bit_rows(h->format))
        return run_bit_rows(h, o, feat, entry);
    const uint8_t *code = TAB(h, CLM_T_NODE, uint8_t);
    const clm_row_block *blocks = TAB(h, CLM_T_YES, clm_row_block);
    const uint8_t *index = TAB(h, CLM_T_YES, uint8_t);
    bool guards = clm_guard_index(h->format);
    unsigned stride = guards ? CLM_GUARD_BYTES : sizeof(clm_page_block);
    bool paged = clm_paged_format(h->format);
    bool pooled = clm_answer_format(h->format);
    bool dense = clm_dense_format(h->format);
    const uint8_t *widths = dense ? dense_width : pooled ? pooled_width : row_width;
    const clm_guard *end = TAB(h, CLM_T_INT, clm_guard) + COUNT(h, CLM_T_INT);
    unsigned base = clm_short_base(h->format);
    uint32_t pos = o->a, ordinal = o->b, depth = 0;
    for (;;) {
        /* check_rows has already checked each feature, dictionary
           reference and operand, including the final ULEB byte. */
        uint8_t tag = code[pos++];
        if (tag < 128) {
            int32_t result = 0;
            /* Consumed instructions = guards + answers, and the active
               prefix length = guards - answers. */
            if (entry)
                *entry = (ordinal - o->b - depth) / 2;
            if (pooled) {
                uint32_t first = TAB(h, CLM_T_BITS, uint32_t)[ordinal / CLM_ANSWER_GROUP];
                return TAB(h, CLM_T_BITS, int16_t)[first + clm_answer_id(code + pos - 1u)];
            }
            (void)clm_literal(code, COUNT(h, CLM_T_NODE), &pos, tag, &result);
            return result;
        }
        ordinal++;
        unsigned op, f;
        int32_t arg;
        if (tag >= base) {
            const clm_guard *g = end - (256u - tag);
            op = g->op;
            f = g->feat;
            arg = (int16_t)g->arg;  /* Short set IDs also fit a signed operand. */
        } else {
            if (dense) {
                unsigned slot = tag - 128u;
                const uint8_t *map = (const uint8_t *)(end - CLM_DENSE_COUNT) - CLM_MAP_BYTES;
                op = 1u + slot / CLM_FEATURE_TAGS;
                f = slot % CLM_FEATURE_TAGS == CLM_FEATURE_TAGS - 1 ? code[pos++] : map[slot];
            } else {
                op = 1u + ((tag >> 5) & 3u);
                f = tag & 31u;
                if (f == 31)
                    f = code[pos++];
            }
            uint32_t u = code[pos++];
            if (u >= 128) {
                u &= 127;
                for (unsigned shift = 7; ; shift += 7) {
                    uint32_t byte = code[pos++];
                    u |= (byte & 127u) << shift;
                    if (byte < 128)
                        break;
                }
            }
            arg = op == CLM_N_IN ? (int32_t)u : clm_zz_decode(u);
        }
        int32_t v = feat[f];
        bool hit;
        if (op == CLM_N_IN) {
            hit = paged ? clm_set_member(h, (uint32_t)arg, v)
                        : set_has(h, (uint32_t)arg, v);
        } else {
            hit = op == CLM_N_LT ? v < arg : v == arg;
        }
        unsigned matched = depth++;
        if (hit)
            continue;
        /* A guard either expires in this block, or its entire
           remaining block shares the failed prefix. */
        uint32_t at = ordinal - 1u + (guards ? matched : 0u);
        uint32_t i = at / CLM_ROW_STRIDE;
        uint32_t open;
        if (guards)
            open = TAB(h, CLM_T_YES, uint16_t)[3u * i];
        else
            open = paged ? TAB(h, CLM_T_YES, clm_page_block)[i].open : blocks[i].open;
        if ((open >> ((31u - at % CLM_ROW_STRIDE) >> guards)) & 1u) {
            i++;
            if (paged) {
                uint32_t info;
                for (;;) {
                    memcpy(&info, index + (size_t)(i + 1u) * stride - 4u, 4);
                    if (((info >> CLM_MIN_SHIFT) & CLM_PAGE_DEPTH) <= matched)
                        break;
                    i += info >> CLM_SKIP_SHIFT;
                }
                uint32_t words = COUNT(h, CLM_T_YES);
                const uint32_t *bases = TAB(h, CLM_T_YES, uint32_t) + (words - clm_page_count(words, guards));
                pos = bases[i / CLM_PAGE_BLOCKS] + (info & CLM_PAGE_OFFSET);
                depth = (info >> CLM_DEPTH_SHIFT) & CLM_PAGE_DEPTH;
            } else {
                while (blocks[i].minimum > matched)
                    i += blocks[i].skip;
                pos = blocks[i].start;
                depth = blocks[i].depth;
            }
            ordinal = i * CLM_ROW_STRIDE;
            /* No skip crosses the output's last answer. The low bit
               of ordinal + depth is constant throughout that output. */
            if (guards)
                ordinal += (o->b & 1u) - depth;
        }
        do {
            tag = code[pos++];
            unsigned width = widths[tag];
            depth += 2u * (tag >> 7) - 1u;
            /* Most instructions end at the tag. Advance to the next
               one without waiting for another read of the code. */
            if (width != 1) {
                pos += (width & 7u) - 1u;
                if (width & code[pos - 1u] & 128u)
                    while (code[pos++] & 128u)
                        ;
            }
            ordinal++;
        } while (depth > matched);
    }
}

#ifdef CLARUS_LEGACY_TREES
/* Format 3: where the run of tree output o begins in CLM_T_YES (clm_int.h): the tests of the
   trees before it, which lie there in output order. */
static uint32_t yes_base(const clm_hdr *h, const clm_out *o)
{
    const clm_out *p = TAB(h, CLM_T_OUT, clm_out);
    uint32_t base = 0;

    for (; p < o; p++)
        if (p->type == CLM_O_TREE_INT || p->type == CLM_O_TREE_REC)
            base += p->c - 1u;
    return base;
}

/* The leaf a feature vector comes to. clarus_clm_open has seen that every test's two ways on lie
   ahead of it and inside the tree, so this ends; and, in format 3, that every count in the
   tree's run of CLM_T_YES is its test's, so `test` stays inside the run. */
static void walk_eval(const clm_hdr *h, const clm_out *o, const int32_t *feat,
                      int32_t *arg_out, uint32_t *entry_out)
{
    if (clm_is_code(h->format)) {
        const uint8_t *code = TAB(h, CLM_T_NODE, uint8_t);
        const uint32_t *yes_of = NULL;     /* format 3: the tree's run of CLM_T_YES */
        uint32_t pos = o->a, end = o->a + o->b, leaf_rank = 0, test = 0;

        if (entry_out != NULL && h->format == CLARUS_CLM_FORMAT)
            yes_of = TAB(h, CLM_T_YES, uint32_t) + yes_base(h, o);

        for (;;) {
            uint8_t op = 0;
            uint16_t feat_pos = 0;
            int32_t arg = 0, v;
            uint32_t next = 0, no_pos = 0;
            bool yes;

            (void)clm_v2_decode_node(code, end, pos, &op, &feat_pos, &arg, &next, &no_pos);
            if (op == CLM_N_LEAF) {
                *arg_out = arg;
                if (entry_out != NULL)
                    *entry_out = h->format == CLARUS_CLM_FORMAT_INDEXED ?
                        clm_rank_at(code, TAB(h, CLM_T_YES, uint32_t), o->a, pos) : leaf_rank;
                return;
            }
            v = feat[feat_pos];
            if (op == CLM_N_IN)
                yes = set_has(h, (uint32_t)arg, v);
            else if (op == CLM_N_LT)
                yes = v < arg;
            else
                yes = v == arg;
            if (yes) {
                pos = next;
                test++;
            } else {
                if (yes_of != NULL) {
                    leaf_rank += yes_of[test];
                    test += yes_of[test];
                } else if (entry_out != NULL && h->format == CLARUS_CLM_FORMAT_V2) {
                    uint32_t skipped = 0;

                    clm_v2_count_subtree(code, next, no_pos, NULL, &skipped);
                    leaf_rank += skipped;
                }
                pos = no_pos;
            }
        }
    }
    {
        const clm_node *node = TAB(h, CLM_T_NODE, clm_node);
        uint32_t i = o->a;

        for (;;) {
            const clm_node *n = &node[i];
            int32_t v;
            bool yes;

            if (n->op == CLM_N_LEAF) {
                *arg_out = n->arg;
                if (entry_out != NULL)
                    *entry_out = n->no;
                return;
            }
            v = feat[n->feat];
            if (n->op == CLM_N_IN)
                yes = set_has(h, (uint32_t)n->arg, v);
            else if (n->op == CLM_N_LT)
                yes = v < n->arg;
            else
                yes = v == n->arg;
            i = yes ? i + 1 : n->no;
        }
    }
}

#endif
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
static bool guard_hit(const clm_hdr *h, const clm_guard *g, const int32_t *feat)
{
    int32_t v = feat[g->feat];
    return g->op == CLM_N_IN ? set_has(h, g->arg, v) : clm_compare(g, v);
}

/* Used only after check_blocks proved the operand fits in 32 bits
   and ends within its block. Most operands occupy one byte. */
static inline uint32_t block_operand(const uint8_t *code, uint32_t *at)
{
    uint32_t b = code[(*at)++], v = b & 127;
    for (unsigned shift = 7; b & 128; shift += 7) {
        b = code[(*at)++];
        v |= (b & 127) << shift;
    }
    return v;
}

/* A failed test skips every rule sharing the same prefix. Opening
   validated the forward jumps, so evaluation needs no block stack. */
static uint32_t run_blocks(const clm_hdr *h, const clm_select *p, unsigned type,
                           const int32_t *feat, uint32_t size, uint32_t *trace)
{
    const uint8_t *code = clm_clauses(p);
    const clm_guard *tests = clm_select_tests(p);
    uint32_t at = *trace, len = 0;
    (void)clm_read_uleb(code, size, &at, &len);
    *trace = at + len;
    for (;;) {
        uint32_t op = block_operand(code, &at);
        if (clm_block_result(type, &op))
            return op;
        uint32_t span = block_operand(code, &at);
        if (guard_hit(h, tests + (op >> 1), feat) == (bool)(op & 1))
            at += span;
    }
}

/* Once a condition fails, later tests cannot matter until the
   failing suffix has been dropped. Count past that suffix to find
   the first matching diagnostic number without rebuilding a stack. */
static uint32_t trace_blocks(const clm_hdr *h, const clm_select *p, const int32_t *feat,
                                uint32_t at, uint32_t entries)
{
    const uint8_t *code = clm_clauses(p);
    const clm_guard *tests = clm_select_tests(p);
    unsigned failed = 0, row = 0;
    for (uint32_t j = 1; j < entries; j++) {
        uint32_t op = block_operand(code, &at);
        unsigned drop = op & 3;
        if (drop == 3)
            drop += code[at++];
        if (failed || !guard_hit(h, tests + (op >> 2), feat))
            failed++;
        if (failed < drop)
            return row + failed;
        failed -= drop;
        row += drop;
    }
    return row;
}

/* Opening the model proved every span, operand, record and final
   unconditional case. A failed test skips directly to the result.
   Ordinary synthesis returns before reading any trace clauses. */
static int32_t run_clauses(const clm_hdr *h, const clm_select *p, const clm_out *o,
                           const int32_t *feat, uint32_t *entry)
{
    unsigned rules = clm_rule_count(p), total = clm_test_count(p);
    bool extended = !p->rules;
    const uint8_t *code = clm_clauses(p);
    const clm_guard *tests = clm_select_tests(p);
    uint32_t at = 0, answer = 0, size = (o->b - clm_header_words(p) - total) * 4u;
    /* Only the length of the matching prefix matters. An earlier
       mismatch remains decisive until a shorter prefix replaces it. */
    unsigned matched = 0;
    bool chosen = false, wide = clm_wide(p);
    if (clm_blocks(o->type)) {
        if (o->type == CLM_O_BAND) {
            const uint32_t *table = (const uint32_t *)(const void *)code;
            at = clm_band_words(table) * 4u;
            unsigned level = run_blocks(h, p, o->type, feat, size, &at);
            unsigned span = run_blocks(h, p, o->type, feat, size, &at);
            answer = clm_band_record(table, level, span);
        } else {
            answer = run_blocks(h, p, o->type, feat, size, &at);
        }
        if (entry && clm_tagged_blocks(o->type))
            *entry = trace_blocks(h, p, feat, at, o->c);
        if (!entry || clm_tagged_blocks(o->type))
            return o->type == CLM_O_HEIGHT ? clm_zz_decode(answer) : (int32_t)answer;
        chosen = true;
    }
    for (unsigned i = chosen ? rules : 0; i < rules + o->c; i++) {
        unsigned tag = code[at++], prefix = clm_clause_prefix(tag);
        unsigned n = clm_clause_suffix(tag);
        const uint8_t *signs = code + at;
        if (wide && i < rules)
            at += (n + 7u) / 8u;
        bool hit = prefix <= matched && (!chosen || i >= rules);
        if (hit)
            matched = prefix;
        for (unsigned j = 0; hit && j < n; j++) {
            unsigned op;
            bool negate;
            if (extended) {
                op = code[at + 2 * j] | ((unsigned)code[at + 2 * j + 1] << 8);
                negate = (op & CLM_EXT_SIGN) != 0;
                op &= CLM_EXT_ID;
            } else {
                op = code[at + j];
                negate = wide ? i < rules && ((signs[j / 8] >> (j & 7)) & 1) : (op & CLM_STREAM) != 0;
                if (!wide)
                    op &= CLM_TEST_ID;
            }
            hit = guard_hit(h, tests + op, feat) != negate;
            matched += hit;
        }
        at += extended ? 2 * n : n;
        if (i < rules) {
            uint32_t id = 0;
            (void)clm_read_uleb(code, size, &at, &id);
            if (hit) {
                if (!entry)
                    return (int32_t)id;
                answer = id;
                chosen = true;
            }
        } else if (hit) {
            *entry = i - rules;
            break;
        }
    }
    return (int32_t)answer;
}

static int32_t select_record(const clm_hdr *h, const clm_out *o, const int32_t *feat, uint32_t *entry)
{
    const clm_select *p = TAB(h, CLM_T_INT, clm_select) + o->a;
    if (clm_streamed(p))
        return run_clauses(h, p, o, feat, entry);
    const clm_case *rows = clm_cases(p);
    unsigned bits = 0, count = entry ? p->total : p->terms;
    for (unsigned i = 0; i < count; i++)
        if (guard_hit(h, clm_select_tests(p) + i, feat))
            bits |= 1u << i;
    if (entry) {
        const clm_case *trace = rows + p->rules;
        *entry = trace[clm_choose(trace, bits)].result;
    }
    return (int32_t)rows[clm_choose(rows, bits)].result;
}
#endif

const int16_t *clarus_clm_record(const clarus_clm *m, int out, const int32_t *feat, int *width, uint32_t *entry)
{
    const clm_hdr *h = header(m);
    const clm_out *o = output(h, out);
    int32_t rec_idx = 0;

    if (o == NULL || feat == NULL)
        return NULL;
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
    if (o->type == CLM_O_SELECT || o->type == CLM_O_PLACE || o->type == CLM_O_BAND)
        rec_idx = select_record(h, o, feat, entry);
    else
#endif
    if (o->type == CLM_O_ROWS_REC)
        rec_idx = run_rows(h, o, feat, entry);
#ifdef CLARUS_LEGACY_TREES
    else if (o->type == CLM_O_TREE_REC)
        walk_eval(h, o, feat, &rec_idx, entry);
#endif
    else
        return NULL;
    uint32_t first = clm_record_offset(h, (uint32_t)rec_idx);
    if (width != NULL)
        *width = (int)(clm_record_offset(h, (uint32_t)rec_idx + 1u) - first);
    return TAB(h, CLM_T_RECVAL, int16_t) + first;
}

/* ---- tables ---------------------------------------------------------------------------------- */

/* The place of `key` among n ascending keys, or -1. */
static int64_t key_index(const int32_t *key, uint32_t n, int64_t want)
{
    uint32_t lo = 0, hi = n;

    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;

        if (key[mid] < want)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < n && key[lo] == want ? (int64_t)lo : -1;
}

static int table_at(const clm_hdr *h, const clm_table *t, int64_t k1, int64_t k2,
                    int32_t *value, uint32_t *cell)
{
    const int32_t *ints = TAB(h, CLM_T_INT, int32_t);
    int64_t r = key_index(ints + t->k1, t->n1, k1);
    int64_t c = 0;
    uint32_t at;

    if (r < 0)
        return CLARUS_E_DATA;
    if (t->n2 > 0) {
        c = key_index(ints + t->k2, t->n2, k2);
        if (c < 0)
            return CLARUS_E_DATA;
    }
    at = (uint32_t)r * (t->n2 > 0 ? t->n2 : 1) + (uint32_t)c;
    *value = ints[t->val + at];
    if (cell != NULL)
        *cell = at;
    return CLARUS_E_OK;
}

#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
static int32_t guarded_result(const clm_hdr *h, const clm_out *o, const int32_t *feat, uint32_t *entry)
{
    const clm_result *p = TAB(h, CLM_T_INT, clm_result) + o->a;
    unsigned bits = 0, count = entry ? p->total : p->terms;

    for (unsigned i = 0; i < count; i++) {
        const clm_guard *g = clm_guards(p) + i;
        if (guard_hit(h, g, feat))
            bits |= 1u << i;
        else if (!entry)
            return p->no;
    }
    if (entry)
        *entry = clm_guard_entries(p)[bits];
    unsigned required = (1u << p->terms) - 1u;
    return (bits & required) == required ? p->yes : p->no;
}
#endif

bool clarus_clm_total_int(const clarus_clm *m, int out)
{
    const clm_out *o = output(header(m), out);
    if (o == NULL)
        return false;
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
    if (o->type == CLM_O_FIXED || o->type == CLM_O_HEIGHT || o->type == CLM_O_COUNT ||
        o->type == CLM_O_GUARD || o->type == CLM_O_LENGTH || o->type == CLM_O_DURATION || o->type == CLM_O_FLAG)
        return true;
#endif
#ifdef CLARUS_LEGACY_TREES
    if (o->type == CLM_O_TREE_INT)
        return true;
#endif
    return o->type == CLM_O_ROWS_INT;
}

int clarus_clm_int(const clarus_clm *m, int out, const int32_t *feat, int32_t *value, uint32_t *entry)
{
    const clm_hdr *h = header(m);
    const clm_out *o = output(h, out);

    if (o == NULL || feat == NULL || value == NULL)
        return CLARUS_E_ARG;
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
    if (o->type == CLM_O_LENGTH || o->type == CLM_O_DURATION || o->type == CLM_O_FLAG ||
        o->type == CLM_O_COUNT || o->type == CLM_O_HEIGHT) {
        *value = run_clauses(h, TAB(h, CLM_T_INT, clm_select) + o->a, o, feat, entry);
        return CLARUS_E_OK;
    }
    if (o->type == CLM_O_GUARD) {
        *value = guarded_result(h, o, feat, entry);
        return CLARUS_E_OK;
    }
    if (o->type == CLM_O_FIXED) {
        *value = (int32_t)o->a;
        if (entry)
            *entry = 0;
        return CLARUS_E_OK;
    }
#endif
    if (o->type == CLM_O_ROWS_INT) {
        *value = run_rows(h, o, feat, entry);
        return CLARUS_E_OK;
    }
#ifdef CLARUS_LEGACY_TREES
    if (o->type == CLM_O_TREE_INT) {
        walk_eval(h, o, feat, value, entry);
        return CLARUS_E_OK;
    }
#endif
    if (o->type == CLM_O_TABLE && o->set != CLM_NO_SET) {
        const clm_table *t = TAB(h, CLM_T_TABLE, clm_table) + o->a;

        return table_at(h, t, feat[t->f1], t->n2 > 0 ? feat[t->f2] : 0, value, entry);
    }
    return CLARUS_E_ARG;
}

/* ---- shapes and time forms ------------------------------------------------------------------- */

int clarus_clm_shape(const clarus_clm *m, int shape, clarus_clm_tform forms[CLARUS_CLM_SHAPE_MAX])
{
    const clm_hdr *h = header(m);
    if (h == NULL || forms == NULL || shape < 0 || (uint32_t)shape >= clm_shape_count(h))
        return CLARUS_E_ARG;

    if (clm_time16(h->format)) {
        const uint16_t *codes = TAB(h, CLM_T_TFORM, uint16_t);
        uint32_t first = (uint32_t)shape, end = first + 1;
        if (COUNT(h, CLM_T_SHAPE)) {
            const uint16_t *ends = TAB(h, CLM_T_SHAPE, uint16_t);
            first = shape ? ends[shape - 1] : 0;
            end = ends[shape];
        }
        for (uint32_t i = first; i < end; i++)
            (void)clm_decode_time(codes[i], &forms[i - first]);
        return (int)(end - first);
    }
    const clm_shape *s = TAB(h, CLM_T_SHAPE, clm_shape) + shape;
    if (s->count)
        memcpy(forms, TAB(h, CLM_T_TFORM, clarus_clm_tform) + s->first, s->count * sizeof *forms);
    return (int)s->count;
}

int clarus_clm_time(const clarus_clm_tform *f, const int32_t anchors[CLARUS_AN_N], clarus_ms *t)
{
    int64_t a, v;

    if (f == NULL || anchors == NULL || t == NULL || !tform_ok(f))
        return CLARUS_E_ARG;
    if (anchors[f->a] == CLARUS_ANCHOR_UNSET)
        return CLARUS_E_STATE;
    a = anchors[f->a];
    v = a + f->offset;
    if (f->num != 0) {
        if (anchors[f->b] == CLARUS_ANCHOR_UNSET)
            return CLARUS_E_STATE;
        /* The product first, in 64 bits (num is at most 100 and the difference below 2^32), then
           a division that truncates toward zero: where b lies before a the quotient is negative
           and is rounded up. */
        v += clarus_sdiv64((int64_t)f->num * ((int64_t)anchors[f->b] - a), f->den);
    }
    if (v < INT32_MIN || v > INT32_MAX)
        return CLARUS_E_LIMIT;
    *t = (clarus_ms)v;
    return CLARUS_E_OK;
}

/* ---- forms ----------------------------------------------------------------------------------- */

static int64_t operand(const clm_opnd *o, const int32_t *args, int64_t x)
{
    int64_t v = o->kind == CLM_A_CONST ? o->v : o->kind == CLM_A_ARG ? args[o->v] : x;

    return o->neg ? -v : v;
}

const int32_t *clarus_clm_form_grid(const clarus_clm *m, int out, int32_t row0, uint32_t rows,
                                    int32_t col0, uint32_t cols)
{
    const clm_hdr *h = header(m);
    const clm_out *o = output(h, out);
    if (!o || o->type != CLM_O_FORM || o->b != 1 || o->c != 2 || !rows || !cols)
        return NULL;
    const clm_step *s = TAB(h, CLM_T_STEP, clm_step) + o->a;
    if (s->op != CLM_F_LOOKUP || s->o[1].kind != CLM_A_ARG || s->o[1].neg || s->o[1].v != 0 ||
        s->o[2].kind != CLM_A_ARG || s->o[2].neg || s->o[2].v != 1)
        return NULL;
    const clm_table *t = TAB(h, CLM_T_TABLE, clm_table) + s->o[0].v;
    const int32_t *vals = TAB(h, CLM_T_INT, int32_t);
    if (t->n1 != rows || t->n2 != cols)
        return NULL;
    /* Model opening already checked that each axis increases strictly.
       Matching both ends and the length proves it contains no gaps. */
    if (vals[t->k1] != row0 || vals[t->k1 + rows - 1] != (int64_t)row0 + rows - 1 ||
        vals[t->k2] != col0 || vals[t->k2 + cols - 1] != (int64_t)col0 + cols - 1)
        return NULL;
    return vals + t->val;
}

int clarus_clm_form(const clarus_clm *m, int out, const int32_t *args, int nargs, int32_t *value)
{
    const clm_hdr *h = header(m);
    const clm_out *o = output(h, out);
    const clm_step *step;
    int64_t x;

    if (o == NULL || o->type != CLM_O_FORM || value == NULL || nargs < 0 ||
        (uint32_t)nargs != o->c || (nargs > 0 && args == NULL))
        return CLARUS_E_ARG;
    step = TAB(h, CLM_T_STEP, clm_step) + o->a;
    x = nargs > 0 ? args[0] : 0;
    for (uint32_t i = 0; i < o->b; i++) {
        const clm_step *s = &step[i];
        int64_t p = operand(&s->o[0], args, x);
        int64_t q = operand(&s->o[1], args, x);

        switch (s->op) {
        case CLM_F_SCALE:
            /* |x| and |p| are at most 2^31, so the product fits in 64 bits. */
            if (q == 0)
                return CLARUS_E_DATA;
            x = clarus_sdiv64(x * p, q);
            break;
        case CLM_F_ADD:
            x += p;
            break;
        case CLM_F_CLAMP:
            if (p > q)
                return CLARUS_E_DATA;
            x = x < p ? p : x > q ? q : x;
            break;
        case CLM_F_SELECT:
            x = p < q ? operand(&s->o[2], args, x) : operand(&s->o[3], args, x);
            break;
        case CLM_F_DSCALE: {
            /* q is 0..9 (check_steps), so u is at most 10^9; |x * p| is at most 2^62 */
            int64_t u = 1, r = x * p;

            for (int64_t k = 0; k < q; k++)
                u *= 10;
            x = r >= 0 ? clarus_sdiv64(r + u / 2, u) : -clarus_sdiv64(-r + u / 2, u);
            break;
        }
        default: {      /* CLM_F_LOOKUP: o[0] names the table, the keys follow */
            const clm_table *t = TAB(h, CLM_T_TABLE, clm_table) + s->o[0].v;
            int32_t cell;

            if (table_at(h, t, q, t->n2 > 0 ? operand(&s->o[2], args, x) : 0, &cell, NULL) != CLARUS_E_OK)
                return CLARUS_E_DATA;
            x = cell;
            break;
        }
        }
        if (x < INT32_MIN || x > INT32_MAX)
            return CLARUS_E_DATA;
    }
    *value = (int32_t)x;
    return CLARUS_E_OK;
}

/* ---- check vectors --------------------------------------------------------------------------- */

static bool check_eval(const clarus_clm *m, const clm_hdr *h, uint32_t oid,
                       const int32_t *feat, int32_t want, uint32_t want_entry)
{
    const clm_out *o = TAB(h, CLM_T_OUT, clm_out) + oid;
    int32_t got = 0;
    uint32_t entry = CLM_NO_ENTRY;

#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
    if (o->type == CLM_O_MATCH)
        return (uint32_t)want == o->a && (want_entry == CLM_NO_ENTRY || want_entry == 0);
    if (o->type == CLM_O_SELECT || o->type == CLM_O_PLACE || o->type == CLM_O_BAND)
        return select_record(h, o, feat, &entry) == want && (want_entry == CLM_NO_ENTRY || want_entry == entry);
#endif
    if (o->type == CLM_O_ROWS_REC)
        return run_rows(h, o, feat, &entry) == want && (want_entry == CLM_NO_ENTRY || want_entry == entry);
#ifdef CLARUS_LEGACY_TREES
    if (o->type == CLM_O_TREE_REC) {
        /* The record is compared by its number: two leaves that name different records never
           pass for each other, even where a row is empty and so begins where the next does. */
        walk_eval(h, o, feat, &got, &entry);
        if (got != want)
            return false;
    } else
#endif
    if (clarus_clm_int(m, (int)oid, feat, &got, &entry) != CLARUS_E_OK || got != want) {
        return false;
    }
    return want_entry == CLM_NO_ENTRY || want_entry == entry;
}

/* feat is room for CLARUS_CLM_POS_MAX features. */
static bool check_holds(const clarus_clm *m, const clm_hdr *h, const clm_check *c, int32_t *feat)
{
    const clm_out *o = TAB(h, CLM_T_OUT, clm_out) + c->out;
    const int32_t *in = TAB(h, CLM_T_INT, int32_t) + c->first;
    int32_t got = 0;

    if (o->type == CLM_O_FORM)
        return clarus_clm_form(m, (int)c->out, in, (int)c->n, &got) == CLARUS_E_OK && got == c->want;
    memset(feat, 0, CLARUS_CLM_POS_MAX * sizeof *feat);
    for (uint32_t i = 0; i < c->n; i++)
        feat[in[2 * i]] = in[2 * i + 1];
    return check_eval(m, h, c->out, feat, c->want, c->entry);
}

/* clarus_clm_selfcheck's feature vector, on the scratch stack (base/scratch.h). */
struct selfcheck_tmp {
    int32_t feat[CLARUS_CLM_POS_MAX];
};

static int selfcheck_with(const clarus_clm *m, uint32_t *total, struct selfcheck_tmp *t)
{
    const clm_hdr *h = header(m);
    int bad = 0;

    if (h == NULL)
        return CLARUS_E_ARG;
    if (clm_is_code(h->format)) {
        clm_vectors r;
        if (!clarus_clm_vectors_begin(h, &r))
            return CLARUS_E_DATA;
        for (uint32_t i = 0; i < r.count; i++) {
            clm_check c;
            memset(t->feat, 0, sizeof t->feat);
            if (!clarus_clm_vector(h, &r, &c, t->feat))
                return CLARUS_E_DATA;
            if (TAB(h, CLM_T_OUT, clm_out)[c.out].type == CLM_O_FORM) {
                int32_t got;
                if (clarus_clm_form(m, (int)c.out, t->feat, (int)c.n, &got) != CLARUS_E_OK || got != c.want)
                    bad++;
            } else if (!check_eval(m, h, c.out, t->feat, c.want, c.entry)) {
                bad++;
            }
        }
        if (total)
            *total = r.count;
        return bad;
    }
    {
        const clm_check *chk = TAB(h, CLM_T_CHECK, clm_check);

        for (uint32_t i = 0; i < COUNT(h, CLM_T_CHECK); i++)
            if (!check_holds(m, h, &chk[i], t->feat))
                bad++;
        if (total != NULL)
            *total = COUNT(h, CLM_T_CHECK);
        return bad;
    }
}

int clarus_clm_selfcheck(const clarus_clm *m, uint32_t *total)
{
    size_t mark = clarus_scratch_mark();
    struct selfcheck_tmp *t = CLARUS_SCRATCH_NEW(struct selfcheck_tmp, 1);
    int rc = t != NULL ? selfcheck_with(m, total, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}
