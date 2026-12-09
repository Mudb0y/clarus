/*
 * Opening a compiled model (pack/clm.h, clarus_clm_open): a block that is not what the compiler
 * writes is refused, whatever is wrong with it, and one that is accepted can be evaluated with
 * any feature vector without reading outside the block or failing to finish.
 *
 * Three parts. A list of damages, each made to a copy of a sound model and each to be refused
 * for its own reason (where a damage would also change the feature hash, the hash is made right
 * again first, so that it is the damage that is refused and not the hash). Random damage, under
 * which an open that succeeds must be followed by evaluations that end: run under CONFIG=asan,
 * this verifies that no feature vector can make the evaluator read outside the block. And the
 * binding of a model to the feature lists of whoever opens it.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "t_clm_blob.h"
#include "test.h"

enum { SET = 2 };
enum { F_A = 0, F_B = 3, F_C = 4 };

/* A model with something in every table. Outputs, in order:
     0 tree   tree, integer leaves, 5 nodes       3 tabu   table no feature keys, two keys
     1 rec    tree, records, 3 nodes              4 form   three steps, the last a lookup in tabu
     2 tab    table keyed by F_A                  5 form1  one step, in table tab's own table  */
static uint8_t *build(size_t *size)
{
    tb b;
    uint32_t s0, first, t0, t1, st;
    static const int32_t m0[] = { 0, 2, 33, -7 };
    static const int16_t r0[] = { 0, 10, 20 }, r1[] = { 1 };
    static const clarus_clm_tform sh0[] = { { CLARUS_AN_S, CLARUS_AN_S, 0, 1, 0 }, { CLARUS_AN_S, CLARUS_AN_B, 1, 2, 3 } };
    static const clarus_clm_tform sh1[] = { { CLARUS_AN_B, CLARUS_AN_A, 2, 5, -1 } };
    static const int32_t k1[] = { 1, 4, 9 }, v1[] = { 10, 40, 90 };
    static const int32_t r2[] = { -1, 1 }, c2[] = { 0, 5, 6 }, v2[] = { 1, 2, 3, 4, 5, 6 };
    static const int32_t c0[] = { F_A, 2, F_B, 5 }, c1[] = { F_C, 1 }, c2v[] = { F_A, 4 }, c3[] = { 1, 5 };

    memset(&b, 0, sizeof b);
    tb_use(&b, SET, 0, 3, F_A, "alpha");
    tb_use(&b, SET, 1, 0, F_B, "beta");
    tb_use(&b, SET, 0, 5, F_C, "gamma");
    s0 = tb_set(&b, 40, m0, 4);

    first = b.n[CLM_T_NODE];                        /* tree                                */
    tb_node(&b, CLM_N_IN, F_A, (int32_t)s0, first + 4);     /* 0  ? alpha in s0            */
    tb_node(&b, CLM_N_LT, F_B, 10, first + 3);              /* 1      ? beta < 10          */
    tb_node(&b, CLM_N_LEAF, 0, 100, 0);                     /* 2          = 100            */
    tb_node(&b, CLM_N_LEAF, 0, 200, 1);                     /* 3          = 200            */
    tb_node(&b, CLM_N_LEAF, 0, 300, 2);                     /* 4      = 300                */
    tb_out(&b, "tree", CLM_O_TREE_INT, SET, CLM_U_MS, first, 5, 3);

    tb_rec(&b, r0, 3);
    tb_rec(&b, r1, 1);
    first = b.n[CLM_T_NODE];                        /* rec                                 */
    tb_node(&b, CLM_N_EQ, F_C, 1, first + 2);               /* 0  ? gamma is 1             */
    tb_node(&b, CLM_N_LEAF, 0, 0, 0);                       /* 1      = record 0           */
    tb_node(&b, CLM_N_LEAF, 0, 1, 1);                       /* 2      = record 1           */
    tb_out(&b, "rec", CLM_O_TREE_REC, SET, CLM_U_INT, first, 3, 2);

    tb_shape(&b, sh0, 2);
    tb_shape(&b, sh1, 1);

    t0 = tb_table(&b, k1, 3, NULL, 0, v1, F_A, CLM_NO_FEAT);
    tb_out(&b, "tab", CLM_O_TABLE, SET, CLM_U_INT, t0, 0, 0);
    t1 = tb_table(&b, r2, 2, c2, 3, v2, CLM_NO_FEAT, CLM_NO_FEAT);
    tb_out(&b, "tabu", CLM_O_TABLE, CLM_NO_SET, CLM_U_INT, t1, 0, 0);

    st = tb_step(&b, CLM_F_SCALE, tb_arg(1, 0), tb_const(3), tb_none(), tb_none());
    tb_step(&b, CLM_F_CLAMP, tb_const(-1), tb_const(1), tb_none(), tb_none());
    tb_step(&b, CLM_F_LOOKUP, tb_tab((int)t1), tb_acc(0), tb_arg(1, 0), tb_none());
    tb_out(&b, "form", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, st, 3, 2);
    st = tb_step(&b, CLM_F_LOOKUP, tb_tab((int)t0), tb_arg(0, 0), tb_none(), tb_none());
    tb_out(&b, "form1", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, st, 1, 1);

    tb_check(&b, 0, c0, 2, false, 100, 0);
    tb_check(&b, 1, c1, 1, false, 0, 0);
    tb_check(&b, 2, c2v, 1, false, 40, 1);
    tb_check(&b, 4, c3, 2, true, 5, CLM_NO_ENTRY);          /* x = 1*5/3 = 1; clamp; tabu[1][5] */
    return tb_finish(&b, size);
}

static size_t blob_size;                /* of the model build() makes, and of every copy of it */

/* Makes the feature hash right for the features as they now stand. Random damage may have
   reached the header: where the two tables this reads are no longer inside the block, nothing
   is done, and the block is left to be refused. */
static void rehash(uint8_t *blob)
{
    clm_hdr *h = TB_HDR(blob);
    const clm_span *us = &h->tab[CLM_T_USE], *ss = &h->tab[CLM_T_STR];
    const clm_use *use;
    const char *str;
    uint32_t bound = CLARUS_FNV_SEED;

    if ((us->off & 3u) != 0 || us->off > blob_size || us->n > (blob_size - us->off) / sizeof *use ||
        ss->off > blob_size || ss->n > blob_size - ss->off || ss->n == 0 ||
        ((const char *)blob)[ss->off + ss->n - 1] != '\0')
        return;
    use = TB_TAB(blob, CLM_T_USE, clm_use);
    str = TB_TAB(blob, CLM_T_STR, char);
    for (uint32_t i = 0; i < us->n; i++) {
        clarus_clm_feat f;

        if (use[i].name >= h->tab[CLM_T_STR].n)
            return;                     /* a name that is nowhere cannot be hashed; left to be refused */
        f.name = str + use[i].name;
        f.kind = use[i].kind;
        f.domain = use[i].domain;
        bound = clarus_clm_feat_hash(bound, use[i].set, (int)use[i].pos, &f);
    }
    h->bound = bound;
}

#define HDR      TB_HDR(b)
#define USE      TB_TAB(b, CLM_T_USE, clm_use)
#define OUT      TB_TAB(b, CLM_T_OUT, clm_out)
#define NODE     TB_TAB(b, CLM_T_NODE, clm_node)
#define SETS     TB_TAB(b, CLM_T_SET, clm_set)
#define RECOFF   TB_TAB(b, CLM_T_RECOFF, uint32_t)
#define SHAPE    TB_TAB(b, CLM_T_SHAPE, clm_shape)
#define TFORM    TB_TAB(b, CLM_T_TFORM, clarus_clm_tform)
#define STEP     TB_TAB(b, CLM_T_STEP, clm_step)
#define TABLE    TB_TAB(b, CLM_T_TABLE, clm_table)
#define INTS     TB_TAB(b, CLM_T_INT, int32_t)
#define CHK      TB_TAB(b, CLM_T_CHECK, clm_check)
#define STR      TB_TAB(b, CLM_T_STR, char)
#define N(t)     (HDR->tab[t].n)

typedef void damage_fn(uint8_t *b);
#define DAMAGE(name) static void name(uint8_t *b)

/* the header */
DAMAGE(d_magic)         { HDR->magic[0] ^= 1; }
DAMAGE(d_format)        { HDR->format = CLARUS_CLM_FORMAT + 1; }
DAMAGE(d_size)          { HDR->size += 4; }
DAMAGE(d_unaligned)     { HDR->tab[CLM_T_NODE].off |= 1; }
DAMAGE(d_in_header)     { HDR->tab[CLM_T_NODE].off = 64; }
DAMAGE(d_tab_beyond)    { HDR->tab[CLM_T_INT].off = HDR->size + 4; }
DAMAGE(d_tab_long)      { HDR->tab[CLM_T_INT].n = 0x7FFFFFFFu; }
DAMAGE(d_tab_long1)     { HDR->tab[CLM_T_STR].n = HDR->size - HDR->tab[CLM_T_STR].off + 1; }
DAMAGE(d_str_open)      { STR[N(CLM_T_STR) - 1] = 'x'; }
/* the records */
DAMAGE(d_rec_first)     { RECOFF[0] = 1; }
DAMAGE(d_rec_last)      { RECOFF[N(CLM_T_RECOFF) - 1] += 1; }
DAMAGE(d_rec_order)     { RECOFF[1] = RECOFF[2] + 1; }
DAMAGE(d_rec_none)      { N(CLM_T_RECOFF) = 0; }
/* the features read */
DAMAGE(d_use_set)       { USE[0].set = CLARUS_CLM_SETS; rehash(b); }
DAMAGE(d_use_pos)       { USE[0].pos = CLARUS_CLM_POS_MAX; rehash(b); }
DAMAGE(d_use_kind)      { USE[0].kind = 2; rehash(b); }
DAMAGE(d_use_name)      { USE[0].name = N(CLM_T_STR); }
DAMAGE(d_use_twice)     { USE[1].set = USE[0].set; USE[1].pos = USE[0].pos; rehash(b); }
DAMAGE(d_bound)         { HDR->bound ^= 1; }
/* the sets */
DAMAGE(d_set_bits)      { SETS[0].nbits = 0xFFFFFFE0u; }
DAMAGE(d_set_bits_at)   { SETS[0].bits = N(CLM_T_BITS); }
DAMAGE(d_set_loose)     { SETS[0].loose = N(CLM_T_INT); }
DAMAGE(d_set_nloose)    { SETS[0].nloose = N(CLM_T_INT) + 1; }
/* the shapes */
DAMAGE(d_shape_long)    { SHAPE[0].count = CLARUS_CLM_SHAPE_MAX + 1; }
DAMAGE(d_shape_at)      { SHAPE[1].first = N(CLM_T_TFORM); }
DAMAGE(d_tform_a)       { TFORM[0].a = CLARUS_AN_N; }
DAMAGE(d_tform_b)       { TFORM[1].b = 200; }
DAMAGE(d_tform_den0)    { TFORM[1].den = 0; }
DAMAGE(d_tform_den)     { TFORM[1].den = CLARUS_CLM_DEN_MAX + 1; }
DAMAGE(d_tform_num)     { TFORM[1].num = (uint8_t)(TFORM[1].den + 1); }
/* the tables */
DAMAGE(d_table_empty)   { TABLE[0].n1 = 0; }
DAMAGE(d_table_k1)      { TABLE[0].k1 = N(CLM_T_INT); }
DAMAGE(d_table_k2)      { TABLE[1].k2 = N(CLM_T_INT) - 1; }
DAMAGE(d_table_val)     { TABLE[1].val = N(CLM_T_INT) - 2; }
DAMAGE(d_table_rows)    { TABLE[1].n1 = 0x10000000u; }
DAMAGE(d_table_order)   { int32_t *k = INTS + TABLE[0].k1; int32_t t = k[0]; k[0] = k[1]; k[1] = t; }
DAMAGE(d_table_same)    { int32_t *k = INTS + TABLE[1].k2; k[1] = k[0]; }
/* the steps */
DAMAGE(d_step_op0)      { STEP[0].op = 0; }
DAMAGE(d_step_op)       { STEP[0].op = CLM_F_DSCALE + 1; }
DAMAGE(d_dscale_pow)    { STEP[0].op = CLM_F_DSCALE; STEP[0].o[1].kind = CLM_A_CONST; STEP[0].o[1].neg = 0;
                          STEP[0].o[1].v = 10; }
DAMAGE(d_dscale_arg)    { STEP[0].op = CLM_F_DSCALE; STEP[0].o[1].kind = CLM_A_ARG; STEP[0].o[1].v = 0; }
DAMAGE(d_step_few)      { STEP[0].o[1].kind = CLM_A_NONE; }
DAMAGE(d_step_many)     { STEP[1].o[2] = STEP[1].o[1]; }
DAMAGE(d_step_table)    { STEP[0].o[0].kind = CLM_A_TABLE; STEP[0].o[0].v = 0; }
DAMAGE(d_step_neg)      { STEP[0].o[0].neg = 2; }
DAMAGE(d_step_arg_neg)  { STEP[0].o[0].v = -1; }
DAMAGE(d_step_arg)      { STEP[0].o[0].v = CLARUS_CLM_ARGS_MAX; }
DAMAGE(d_step_arg_form) { OUT[4].c = 1; CHK[3].n = 1; }         /* the form now has one input, a step reads $1 */
DAMAGE(d_step_kind)     { STEP[1].o[0].kind = CLM_A_TABLE + 1; }
DAMAGE(d_lookup_at)     { STEP[2].o[0].v = (int32_t)N(CLM_T_TABLE); }
DAMAGE(d_lookup_notab)  { STEP[2].o[0].kind = CLM_A_CONST; }
DAMAGE(d_lookup_few)    { STEP[2].o[2].kind = CLM_A_NONE; }     /* a table of two keys asked with one */
DAMAGE(d_lookup_many)   { STEP[3].o[2] = STEP[3].o[1]; }        /* a table of one key asked with two  */
/* the outputs */
DAMAGE(d_out_name)      { OUT[0].name = N(CLM_T_STR); }
DAMAGE(d_out_type0)     { OUT[0].type = 0; }
DAMAGE(d_out_type)      { OUT[0].type = CLM_O_FORM + 1; }
DAMAGE(d_tree_set)      { OUT[0].set = CLARUS_CLM_SETS; }
DAMAGE(d_tree_unit)     { OUT[0].unit = CLM_U_MS + 1; }
DAMAGE(d_tree_none)     { OUT[0].b = 0; }
DAMAGE(d_tree_leaves)   { OUT[0].c = 0; }
DAMAGE(d_tree_at)       { OUT[0].a = N(CLM_T_NODE); }
DAMAGE(d_tree_long)     { OUT[1].b = 4; }                       /* beyond the node table */
DAMAGE(d_node_op)       { NODE[0].op = CLM_N_EQ + 1; }
DAMAGE(d_leaf_no)       { NODE[2].no = OUT[0].c; }
DAMAGE(d_leaf_rec)      { NODE[6].arg = 2; }                    /* there are two records */
DAMAGE(d_leaf_rec_neg)  { NODE[6].arg = -1; }
DAMAGE(d_in_set)        { NODE[0].arg = (int32_t)N(CLM_T_SET); }
DAMAGE(d_in_set_neg)    { NODE[0].arg = -1; }
DAMAGE(d_test_feat)     { NODE[1].feat = 1; }                   /* a position the model does not list */
DAMAGE(d_test_feat_far) { NODE[1].feat = 0x7FFF; }
DAMAGE(d_test_self)     { NODE[1].no = 1; }                     /* a walk that would never end */
DAMAGE(d_test_back)     { NODE[1].no = 0; }
DAMAGE(d_test_out)      { NODE[0].no = 5; }                     /* the first node of the next tree */
DAMAGE(d_test_last)     { NODE[4].op = CLM_N_LT; NODE[4].feat = F_B; NODE[4].no = 4; }
DAMAGE(d_tree_short)    { OUT[0].b = 4; }                       /* node 0 then points beyond its tree */
DAMAGE(d_tabout_at)     { OUT[2].a = N(CLM_T_TABLE); }
DAMAGE(d_tabout_unit)   { OUT[2].unit = 9; }
DAMAGE(d_tabout_feat)   { TABLE[0].f1 = 1; }
DAMAGE(d_tabout_f2)     { TABLE[0].f2 = F_B; }                  /* one key, and a second feature named */
DAMAGE(d_tabout_nokey)  { OUT[2].a = 1; }                       /* keyed by the set, and its table names no feature */
DAMAGE(d_tabout_loose)  { TABLE[1].f1 = F_A; }                  /* no set, and its table names a feature */
DAMAGE(d_form_none)     { OUT[4].b = 0; }
DAMAGE(d_form_long)     { OUT[4].b = CLARUS_CLM_STEPS_MAX + 1; }
DAMAGE(d_form_args)     { OUT[5].c = CLARUS_CLM_ARGS_MAX + 1; }
DAMAGE(d_form_at)       { OUT[5].a = N(CLM_T_STEP); }
/* the check vectors */
DAMAGE(d_chk_out)       { CHK[0].out = N(CLM_T_OUT); }
DAMAGE(d_chk_form_n)    { CHK[3].n = 1; }
DAMAGE(d_chk_at)        { CHK[0].first = N(CLM_T_INT) - 1; }
DAMAGE(d_chk_n)         { CHK[0].n = 0x7FFFFFFFu; }
DAMAGE(d_chk_pos)       { INTS[CHK[0].first] = CLARUS_CLM_POS_MAX; }
DAMAGE(d_chk_pos_neg)   { INTS[CHK[0].first] = -1; }
DAMAGE(d_chk_rec)       { CHK[1].want = 2; }
DAMAGE(d_chk_loose)     { CHK[2].out = 3; }                     /* a table no feature keys has no vectors */

static const struct { const char *name; damage_fn *fn; } damage[] = {
#define D(x) { #x, x }
    D(d_magic), D(d_format), D(d_size), D(d_unaligned), D(d_in_header), D(d_tab_beyond), D(d_tab_long),
    D(d_tab_long1), D(d_str_open), D(d_rec_first), D(d_rec_last), D(d_rec_order), D(d_rec_none),
    D(d_use_set), D(d_use_pos), D(d_use_kind), D(d_use_name), D(d_use_twice), D(d_bound),
    D(d_set_bits), D(d_set_bits_at), D(d_set_loose), D(d_set_nloose),
    D(d_shape_long), D(d_shape_at), D(d_tform_a), D(d_tform_b), D(d_tform_den0), D(d_tform_den), D(d_tform_num),
    D(d_table_empty), D(d_table_k1), D(d_table_k2), D(d_table_val), D(d_table_rows), D(d_table_order),
    D(d_table_same),
    D(d_step_op0), D(d_step_op), D(d_dscale_pow), D(d_dscale_arg), D(d_step_few), D(d_step_many), D(d_step_table), D(d_step_neg),
    D(d_step_arg_neg), D(d_step_arg), D(d_step_arg_form), D(d_step_kind), D(d_lookup_at), D(d_lookup_notab),
    D(d_lookup_few), D(d_lookup_many),
    D(d_out_name), D(d_out_type0), D(d_out_type), D(d_tree_set), D(d_tree_unit), D(d_tree_none),
    D(d_tree_leaves), D(d_tree_at), D(d_tree_long), D(d_node_op), D(d_leaf_no), D(d_leaf_rec),
    D(d_leaf_rec_neg), D(d_in_set), D(d_in_set_neg), D(d_test_feat), D(d_test_feat_far), D(d_test_self),
    D(d_test_back), D(d_test_out), D(d_test_last), D(d_tree_short), D(d_tabout_at), D(d_tabout_unit),
    D(d_tabout_feat), D(d_tabout_f2), D(d_tabout_nokey), D(d_tabout_loose), D(d_form_none), D(d_form_long),
    D(d_form_args), D(d_form_at),
    D(d_chk_out), D(d_chk_form_n), D(d_chk_at), D(d_chk_n), D(d_chk_pos), D(d_chk_pos_neg), D(d_chk_rec),
    D(d_chk_loose)
#undef D
};

/* ---- random damage --------------------------------------------------------------------------- */

static uint32_t rng_state = 20261128u;

static uint32_t rng(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;     /* a linear congruential step; unsigned, so it wraps */
    return rng_state >> 8;
}

static int32_t some_value(void)
{
    static const int32_t edge[] = { 0, 1, -1, 2, 4, 5, 9, 10, 33, 39, 40, -7, INT32_MAX, INT32_MIN };
    uint32_t r = rng();

    if (r % 4 == 0)
        return (int32_t)(rng() << 8 ^ rng());
    return edge[r % CLARUS_COUNT(edge)];
}

/* Everything a caller can ask of an opened model, with inputs of every sort. Returns a number
   made of the answers, so that the work cannot be optimised away. */
static uint32_t exercise(const clarus_clm *m)
{
    int32_t feat[CLARUS_CLM_POS_MAX], args[CLARUS_CLM_ARGS_MAX], anchor[CLARUS_AN_N], v = 0;
    uint32_t sum = 0, e = 0, total = 0;
    const clarus_clm_tform *tf;

    for (int round = 0; round < 4; round++) {
        for (int i = 0; i < CLARUS_CLM_POS_MAX; i++)
            feat[i] = some_value();
        for (int i = 0; i < CLARUS_CLM_ARGS_MAX; i++)
            args[i] = some_value();
        for (int i = 0; i < CLARUS_AN_N; i++)
            anchor[i] = rng() % 5 == 0 ? CLARUS_ANCHOR_UNSET : some_value();
        for (int out = 0; out < clarus_clm_outputs(m); out++) {
            int width = 0;
            const int16_t *row = clarus_clm_record(m, out, feat, &width, &e);

            sum += (uint32_t)strlen(clarus_clm_output_name(m, out)) + clarus_clm_entries(m, out);
            for (int i = 0; row != NULL && i < width; i++)
                sum += (uint32_t)row[i];
            if (clarus_clm_int(m, out, feat, &v, &e) == CLARUS_OK)
                sum += (uint32_t)v + e;
            for (int n = 0; n <= CLARUS_CLM_ARGS_MAX; n++)
                if (clarus_clm_form(m, out, args, n, &v) == CLARUS_OK)
                    sum += (uint32_t)v;
        }
        for (int s = 0;; s++) {
            int n = clarus_clm_shape(m, s, &tf);
            clarus_ms t = 0;

            if (n < 0)
                break;
            for (int i = 0; i < n; i++)
                if (clarus_clm_time(&tf[i], anchor, &t) == CLARUS_OK)
                    sum += (uint32_t)t;
        }
    }
    for (int i = 0;; i++) {
        clarus_clm_feat f;
        int set, pos;

        if (!clarus_clm_uses(m, i, &set, &pos, &f))
            break;
        sum += (uint32_t)strlen(f.name) + (uint32_t)set + (uint32_t)pos;
    }
    sum += (uint32_t)clarus_clm_selfcheck(m, &total) + total;
    return sum;
}

/* ---- feature lists to bind against ------------------------------------------------------------ */

typedef struct list {
    int                 n;
    const clarus_clm_feat *f;
} list;

static bool schema_at(void *ctx, int set, int index, clarus_clm_feat *out)
{
    const list *l = ctx;

    if (set != SET || index < 0 || index >= l->n || l->f[index].name == NULL)
        return false;
    *out = l->f[index];
    return true;
}

int main(void)
{
    size_t size = 0;
    uint8_t *base = build(&size);
    uint8_t *copy = malloc(size + 8);
    clarus_clm m;
    volatile uint32_t sink = 0;         /* the answers are used, so the asking is not optimised away */

    if (copy == NULL)
        return 1;
    blob_size = size;

    /* The sound model opens, and holds its own checks. */
    CHECK_EQ(clarus_clm_open(&m, base, size, NULL, NULL), CLARUS_OK);
    CHECK_EQ(clarus_clm_selfcheck(&m, NULL), 0);
    sink += exercise(&m);

    /* Not a block at all. */
    CHECK_EQ(clarus_clm_open(&m, NULL, size, NULL, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_clm_open(NULL, base, size, NULL, NULL), CLARUS_E_ARG);
    memcpy(copy + 1, base, size);
    CHECK_EQ(clarus_clm_open(&m, copy + 1, size, NULL, NULL), CLARUS_E_ARG);     /* misaligned */
    CHECK(m.blob == NULL);
    memcpy(copy + 4, base, size);
    CHECK_EQ(clarus_clm_open(&m, copy + 4, size, NULL, NULL), CLARUS_OK);        /* four bytes is enough */
    /* Cut short, by any amount. */
    for (size_t n = 0; n < size; n += (n < 140 || n > size - 8) ? 1 : 13) {
        memcpy(copy, base, size);
        CHECK_EQ(clarus_clm_open(&m, copy, n, NULL, NULL), CLARUS_E_DATA);
        CHECK(m.blob == NULL && m.len == 0);
    }
    CHECK_EQ(clarus_clm_open(&m, base, size + 4, NULL, NULL), CLARUS_E_DATA);

    /* Each damage is refused, and leaves the view empty. */
    for (size_t i = 0; i < CLARUS_COUNT(damage); i++) {
        int rc;

        memcpy(copy, base, size);
        damage[i].fn(copy);
        rc = clarus_clm_open(&m, copy, size, NULL, NULL);
        if (rc != CLARUS_E_DATA)
            fprintf(stderr, "damage %s: opened with %s\n", damage[i].name, clarus_err_name(rc));
        CHECK_EQ(rc, CLARUS_E_DATA);
        CHECK(m.blob == NULL);
        CHECK_EQ(clarus_clm_outputs(&m), 0);
    }

    /* Random damage: whatever still opens can be asked anything. */
    {
        int opened = 0;

        for (int round = 0; round < 30000; round++) {
            int hits = 1 + (int)(rng() % 3);

            memcpy(copy, base, size);
            for (int k = 0; k < hits; k++) {
                size_t at = rng() % size;

                switch (rng() % 4) {
                case 0:  copy[at] ^= (uint8_t)(1u << (rng() % 8)); break;
                case 1:  copy[at] = (uint8_t)rng(); break;
                case 2:  copy[at] = 0; break;
                default: copy[at] = 0xFF; break;
                }
            }
            if (round % 3 == 0)
                rehash(copy);
            if (clarus_clm_open(&m, copy, size, NULL, NULL) == CLARUS_OK) {
                opened++;
                sink += exercise(&m);
            }
        }
        /* Some damage is harmless (a leaf's value, a key, padding): if none ever opened, the
           loop above would have asked nothing. */
        CHECK(opened > 100);
    }

    /* ---- binding to the opener's feature lists ---- */
    {
        /* The lists the model was compiled against: alpha at 0, beta at 3, gamma at 4. */
        static const clarus_clm_feat same[] = {
            { "alpha", 0, 3 }, { "one", 1, 0 }, { "two", 1, 0 }, { "beta", 1, 0 }, { "gamma", 0, 5 }
        };
        /* A feature added after the last the model reads, and others changed that it does not read. */
        static const clarus_clm_feat grown[] = {
            { "alpha", 0, 3 }, { "uno", 0, 9 }, { NULL, 0, 0 }, { "beta", 1, 0 }, { "gamma", 0, 5 },
            { "delta", 1, 0 }, { "epsilon", 0, 2 }
        };
        /* A feature added before one the model reads: beta and gamma have moved. */
        static const clarus_clm_feat shifted[] = {
            { "alpha", 0, 3 }, { "new", 1, 0 }, { "one", 1, 0 }, { "two", 1, 0 }, { "beta", 1, 0 }, { "gamma", 0, 5 }
        };
        static const clarus_clm_feat renamed[] = {
            { "alpha", 0, 3 }, { "one", 1, 0 }, { "two", 1, 0 }, { "Beta", 1, 0 }, { "gamma", 0, 5 }
        };
        static const clarus_clm_feat rekinded[] = {
            { "alpha", 0, 3 }, { "one", 1, 0 }, { "two", 1, 0 }, { "beta", 0, 0 }, { "gamma", 0, 5 }
        };
        static const clarus_clm_feat revocab[] = {
            { "alpha", 0, 4 }, { "one", 1, 0 }, { "two", 1, 0 }, { "beta", 1, 0 }, { "gamma", 0, 5 }
        };
        static const clarus_clm_feat removed[] = {
            { "alpha", 0, 3 }, { "one", 1, 0 }, { "two", 1, 0 }, { "beta", 1, 0 }
        };
        list l;

        l.f = same;      l.n = 5;
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_OK);
        CHECK_EQ(clarus_clm_selfcheck(&m, NULL), 0);
        l.f = grown;     l.n = 7;
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_OK);
        l.f = shifted;   l.n = 6;
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_E_DATA);
        CHECK(m.blob == NULL);
        l.f = renamed;   l.n = 5;
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_E_DATA);
        l.f = rekinded;  l.n = 5;
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_E_DATA);
        l.f = revocab;   l.n = 5;
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_E_DATA);
        l.f = removed;   l.n = 4;
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_E_DATA);
        l.f = same;      l.n = 0;
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_E_DATA);
        /* A tool that only lists a pack checks the features against nothing. */
        CHECK_EQ(clarus_clm_open(&m, base, size, NULL, NULL), CLARUS_OK);
    }

    free(copy);
    free(base);
    return clarus_test_end();
}
