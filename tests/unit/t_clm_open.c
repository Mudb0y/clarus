/*
 * Opening a compiled model (pack/clm.h, clarus_clm_open): a block that is not what the compiler
 * writes is refused, whatever is wrong with it, and one that is accepted can be evaluated with
 * any feature vector without reading outside the block or failing to finish.
 *
 * Three parts. A list of damages, each made to a copy of a sound model and each to be refused
 * for its own reason (where a damage would also change the feature hash, the hash is made right
 * again first, so that it is the damage that is refused and not the hash). Random damage, under
 * which an open that succeeds must be followed by evaluations that end. And the binding of a
 * model to the feature lists of whoever opens it.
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
DAMAGE(d_format)        { HDR->format = CLARUS_CLM_FORMAT_SOUNDS + 1; }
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
    clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];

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

#ifdef CLARUS_RULE_VM
            clarus_match program;
            if (clarus_clm_program(m, out, false, &program) || clarus_clm_program(m, out, true, &program)) {
                int16_t attrs[CLARUS_MATCH_FIELDS];
                for (int i = 0; i < CLARUS_MATCH_FIELDS; i++)
                    attrs[i] = (int16_t)feat[i];
                sum += (uint32_t)clarus_match_run(&program, attrs, &e) + 1u;
            }
#endif
            sum += (uint32_t)strlen(clarus_clm_output_name(m, out)) + clarus_clm_entries(m, out);
            for (int i = 0; row != NULL && i < width; i++)
                sum += (uint32_t)row[i];
            if (clarus_clm_int(m, out, feat, &v, &e) == CLARUS_E_OK)
                sum += (uint32_t)v + e;
            for (int n = 0; n <= CLARUS_CLM_ARGS_MAX; n++)
                if (clarus_clm_form(m, out, args, n, &v) == CLARUS_E_OK)
                    sum += (uint32_t)v;
        }
        for (int s = 0;; s++) {
            int n = clarus_clm_shape(m, s, tf);
            clarus_ms t = 0;

            if (n < 0)
                break;
            for (int i = 0; i < n; i++)
                if (clarus_clm_time(&tf[i], anchor, &t) == CLARUS_E_OK)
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

/* ---- format 2 (bytecode trees, compact sets, packed check vectors) --------------------------- */

static void v2_push(uint8_t **buf, uint32_t *n, uint32_t *cap, const void *src, uint32_t len)
{
    if (*n + len > *cap) {
        *cap = (*n + len) * 2 + 64;
        *buf = realloc(*buf, *cap);
        if (*buf == NULL)
            abort();
    }
    memcpy(*buf + *n, src, len);
    *n += len;
}

static void v2_uleb(uint8_t **buf, uint32_t *n, uint32_t *cap, uint32_t v)
{
    uint8_t tmp[5];
    uint32_t k = 0;

    do {
        uint8_t b = (uint8_t)(v & 0x7Fu);

        v >>= 7;
        if (v != 0)
            b |= 0x80u;
        tmp[k++] = b;
    } while (v != 0);
    v2_push(buf, n, cap, tmp, k);
}

static void v2_leaf(uint8_t **buf, uint32_t *n, uint32_t *cap, int32_t v)
{
    uint8_t tmp[5];
    uint32_t k;

    if (v >= 0 && v < 48) {
        tmp[0] = (uint8_t)v;
        k = 1;
    } else if (v >= 48 && v < 48 + (0x7D - 0x30) * 256) {
        uint32_t u = (uint32_t)(v - 48);

        tmp[0] = (uint8_t)(0x30u + (u >> 8));
        tmp[1] = (uint8_t)(u & 0xFFu);
        k = 2;
    } else if (v >= -32768 && v < 0) {
        uint16_t u = (uint16_t)(int16_t)v;

        tmp[0] = 0x7Du;
        tmp[1] = (uint8_t)(u & 0xFFu);
        tmp[2] = (uint8_t)(u >> 8);
        k = 3;
    } else if (v >= 0 && v <= 65535) {
        uint16_t u = (uint16_t)v;

        tmp[0] = 0x7Eu;
        tmp[1] = (uint8_t)(u & 0xFFu);
        tmp[2] = (uint8_t)(u >> 8);
        k = 3;
    } else {
        uint32_t u = (uint32_t)v;

        tmp[0] = 0x7Fu;
        tmp[1] = (uint8_t)(u & 0xFFu);
        tmp[2] = (uint8_t)((u >> 8) & 0xFFu);
        tmp[3] = (uint8_t)((u >> 16) & 0xFFu);
        tmp[4] = (uint8_t)(u >> 24);
        k = 5;
    }
    v2_push(buf, n, cap, tmp, k);
}

static void v2_internal(uint8_t **buf, uint32_t *n, uint32_t *cap, uint8_t op, uint16_t feat,
                        int32_t arg, uint32_t yes_bytes)
{
    uint8_t b0 = (uint8_t)(0x80u | (((unsigned)op - 1u) << 5) | (feat < 31 ? (unsigned)feat : 31u));

    v2_push(buf, n, cap, &b0, 1);
    if (feat >= 31) {
        uint8_t f = (uint8_t)feat;

        v2_push(buf, n, cap, &f, 1);
    }
    v2_uleb(buf, n, cap, op == CLM_N_IN ? (uint32_t)arg : clm_zz_encode(arg));
    if (yes_bytes)
        v2_uleb(buf, n, cap, yes_bytes - 1u);
}

/* Lays out tables of bytes (n[t] bytes of table t, freed here) as a blob of format 2 or 3, the
   feature hash computed over CLM_T_USE. */
static uint8_t *v2_finish(uint8_t **tab, const uint32_t *n, uint32_t format, size_t *size)
{
    clm_hdr h;
    size_t at = clm_hdr_size(format);
    uint8_t *out;

    memset(&h, 0, sizeof h);
    memcpy(h.magic, CLM_MAGIC, 4);
    h.format = format;
    h.bound = CLARUS_FNV_SEED;
    {
        const clm_use *use = (const clm_use *)(const void *)tab[CLM_T_USE];
        uint32_t nuse = n[CLM_T_USE] / (uint32_t)sizeof(clm_use);

        for (uint32_t i = 0; i < nuse; i++) {
            clarus_clm_feat f;

            f.name = (const char *)tab[CLM_T_STR] + use[i].name;
            f.kind = use[i].kind;
            f.domain = use[i].domain;
            h.bound = clarus_clm_feat_hash(h.bound, use[i].set, (int)use[i].pos, &f);
        }
    }
    for (int t = 0; t < clm_tables(format); t++) {
        uint8_t elem = clm_elem_size(format, t);

        h.tab[t].off = (uint32_t)at;
        h.tab[t].n = n[t] / elem;
        at += ((size_t)n[t] + 3) & ~(size_t)3;
    }
    h.size = (uint32_t)at;
    out = calloc(1, at);
    if (out == NULL)
        abort();
    memcpy(out, &h, clm_hdr_size(format));
    for (int t = 0; t < CLM_T_N; t++) {
        if (n[t] > 0 && t < clm_tables(format))
            memcpy(out + h.tab[t].off, tab[t], n[t]);
        free(tab[t]);
    }
    *size = at;
    return out;
}

/* A model of format 2, or of format 3 with the same trees and their CLM_T_YES. */
static uint8_t *build_v2(size_t *size, uint32_t format)
{
    enum { F_HIGH = 42 };
    uint8_t *tab[CLM_T_N];
    uint32_t n[CLM_T_N], cap[CLM_T_N];
    uint32_t off_tree, len_tree, off_rec, len_rec;

    memset(tab, 0, sizeof tab);
    memset(n, 0, sizeof n);
    memset(cap, 0, sizeof cap);

    /* strings & uses */
    {
        static const char s[] = "alpha\0beta\0hi\0tree\0rec\0form\0fixed\0guard\0match\0select\0stream\0wide\0";
        clm_use u[3];

        v2_push(&tab[CLM_T_STR], &n[CLM_T_STR], &cap[CLM_T_STR], s, (uint32_t)sizeof s - 1u);
        memset(u, 0, sizeof u);
        u[0].set = SET; u[0].kind = 0; u[0].domain = 3; u[0].pos = F_A;    u[0].name = 0;
        u[1].set = SET; u[1].kind = 1; u[1].domain = 0; u[1].pos = F_B;    u[1].name = 6;
        u[2].set = SET; u[2].kind = 1; u[2].domain = 0; u[2].pos = F_HIGH; u[2].name = 11;
        v2_push(&tab[CLM_T_USE], &n[CLM_T_USE], &cap[CLM_T_USE], u, (uint32_t)sizeof u);
    }
    /* set 0: bits {0, 33} (nbits=34, 2 words) + loose {-7} (1 word) = 3 words in CLM_T_BITS */
    {
        clm_set_v2 s0 = { 34, 1, 0 };
        uint32_t words[3] = { 1u << 0, 1u << 1, (uint32_t)-7 };

        v2_push(&tab[CLM_T_SET], &n[CLM_T_SET], &cap[CLM_T_SET], &s0, (uint32_t)sizeof s0);
        v2_push(&tab[CLM_T_BITS], &n[CLM_T_BITS], &cap[CLM_T_BITS], words, (uint32_t)sizeof words);
    }
    /* records: r0={1,2}, r1={9} */
    {
        uint32_t ro[3] = { 0, 2, 3 };
        int16_t rv[3] = { 1, 2, 9 };

        v2_push(&tab[CLM_T_RECOFF], &n[CLM_T_RECOFF], &cap[CLM_T_RECOFF], ro, (uint32_t)sizeof ro);
        v2_push(&tab[CLM_T_RECVAL], &n[CLM_T_RECVAL], &cap[CLM_T_RECVAL], rv, (uint32_t)sizeof rv);
    }
    /* step for form: add 5 */
    {
        clm_step st;

        memset(&st, 0, sizeof st);
        st.op = CLM_F_ADD;
        st.o[0] = tb_const(5);
        v2_push(&tab[CLM_T_STEP], &n[CLM_T_STEP], &cap[CLM_T_STEP], &st, (uint32_t)sizeof st);
    }
    /* tree 0:
       ? alpha in set 0
       | ? beta < -10
       | | = 7            (entry 0, 1B)
       | | = 500          (entry 1, 2B)
       | ? hi is 99
       | | = -500         (entry 2, 3B int16)
       | | ? beta < 0
       | | | = 40000      (entry 3, 3B uint16)
       | | | = 100000     (entry 4, 5B int32)
    */
    {
        /* sub_yes = ? beta < -10 (1B hdr + 1B arg + 1B jump = 3B) + 1B + 2B = 6B */
        uint8_t *sub_yes = NULL;
        uint32_t sy_n = 0, sy_cap = 0;

        v2_internal(&sub_yes, &sy_n, &sy_cap, CLM_N_LT, F_B, -10, 1u);
        v2_leaf(&sub_yes, &sy_n, &sy_cap, 7);
        v2_leaf(&sub_yes, &sy_n, &sy_cap, 500);

        off_tree = n[CLM_T_NODE];
        v2_internal(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], CLM_N_IN, F_A, 0, sy_n);
        v2_push(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], sub_yes, sy_n);
        free(sub_yes);
        /* no branch of root: ? hi is 99 (yes = leaf(-500) = 3B) */
        v2_internal(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], CLM_N_EQ, F_HIGH, 99, 3u);
        v2_leaf(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], -500);
        v2_internal(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], CLM_N_LT, F_B, 0, 3u);
        v2_leaf(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], 40000);
        v2_leaf(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], 100000);
        len_tree = n[CLM_T_NODE] - off_tree;
    }
    /* tree 1 (records): ? alpha in set 0 -> rec 0 else rec 1 */
    off_rec = n[CLM_T_NODE];
    v2_internal(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], CLM_N_IN, F_A, 0, 1u);
    v2_leaf(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], 0);
    v2_leaf(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], 1);
    len_rec = n[CLM_T_NODE] - off_rec;

    /* outputs: 0=tree, 1=rec, 2=form */
    {
        clm_out o[3];

        memset(o, 0, sizeof o);
        o[0].name = 14; o[0].type = CLM_O_TREE_INT; o[0].set = SET; o[0].a = off_tree; o[0].b = len_tree; o[0].c = 5;
        o[1].name = 19; o[1].type = CLM_O_TREE_REC; o[1].set = SET; o[1].a = off_rec;  o[1].b = len_rec;  o[1].c = 2;
        o[2].name = 23; o[2].type = CLM_O_FORM;     o[2].set = CLM_NO_SET; o[2].a = 0; o[2].b = 1;        o[2].c = 1;
        v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], o, (uint32_t)sizeof o);
#ifdef CLARUS_RULE_VM
        if (format == CLARUS_CLM_FORMAT) {
            clm_out fixed = { 28, CLM_O_FIXED, SET, CLM_U_MS, 0, 500, 0, 1 };
            v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &fixed, (uint32_t)sizeof fixed);
            /* Alpha in set, beta < -1, hi nonzero. An extra check of
               alpha distinguishes two entries with the same value. */
            static const uint8_t program[] = {
                90, 100, 3, 4,
                F_A, CLM_N_IN, 0, 0, F_B, CLM_N_LT, 255, 255,
                F_HIGH, CLM_G_NE, 0, 0, F_A, CLM_N_EQ, 33, 0,
                2, 2, 2, 2, 2, 2, 2, 0, 2, 2, 2, 2, 2, 2, 2, 1
            };
            clm_out guard = { 34, CLM_O_GUARD, SET, CLM_U_INT, 0, n[CLM_T_INT] / 4, sizeof program / 4, 3 };
            v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], program, sizeof program);
            v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &guard, sizeof guard);
            /* If a0 == 1, check a31 == -1 and then a1 == 8 and
               a2 == 2 for -5. Defer on the outer block's other paths. */
            static const uint8_t bytes[] = {
                32, 0,
                129, 1, 14, 0,
                    130, 255, 255, 6, 0,
                        3, 15, 8, 18, 251, 255,
                    0, 1, 128,
                0, 100, 0, 0
            };
            uint32_t last = 3 + sizeof bytes / 2;
            clm_out match = { 40, CLM_O_MATCH, SET, CLM_U_INT, 0, 2, sizeof bytes - 1, 1 };
            v2_push(&tab[CLM_T_RECOFF], &n[CLM_T_RECOFF], &cap[CLM_T_RECOFF], &last, sizeof last);
            v2_push(&tab[CLM_T_RECVAL], &n[CLM_T_RECVAL], &cap[CLM_T_RECVAL], bytes, sizeof bytes);
            v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &match, sizeof match);
            /* Choose record 0 for negative alpha, 1 otherwise. Beta
               distinguishes two original entries for record 1. */
            static const struct {
                clm_select header;
                clm_guard tests[2];
                clm_case cases[5];
            } selector = {
                { 1, 2, 2, 3 },
                { { F_A, CLM_N_LT, 0 }, { F_B, CLM_N_EQ, 8 } },
                { { 1, 1, 0 }, { 0, 0, 1 }, { 1, 1, 2 }, { 2, 0, 0 }, { 0, 0, 1 } }
            };
            clm_out select_out = { 46, CLM_O_SELECT, SET, CLM_U_INT, 0, n[CLM_T_INT] / 4, sizeof selector / 4, 3 };
            v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], &selector, sizeof selector);
            v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &select_out, sizeof select_out);
            /* Beyond 16 predicates, require alpha == 16 and beta != 0.
               Diagnostic entry 0 additionally recognizes beta == 8. */
            struct {
                clm_select header;
                clm_guard tests[18];
                uint8_t bytes[12];
            } stream = {
                { CLM_STREAM | 17, 18, 2, 3 },
                { { F_B, CLM_N_EQ, 0 } },
                { 2, 16, CLM_STREAM | 0, 0, 0, 1, 1, 17, 1, 16, 0, 0 }
            };
            for (uint16_t i = 1; i <= 16; i++)
                stream.tests[i] = (clm_guard){ F_A, CLM_N_EQ, i };
            stream.tests[17] = (clm_guard){ F_B, CLM_N_EQ, 8 };
            clm_out stream_out = { 53, CLM_O_SELECT, SET, CLM_U_INT, 0, n[CLM_T_INT] / 4, sizeof stream / 4, 3 };
            v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], &stream, sizeof stream);
            v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &stream_out, sizeof stream_out);
            /* Eight common tests followed by opposite tests of beta.
               Predicate 254 is reserved for the diagnostic. */
            struct {
                clm_select header;
                clm_guard tests[255];
                uint8_t bytes[24];
            } wide = {
                { 254, 255, 3, 3 },
                { { 0 } },
                { 9, 0xfe, 1, 253, 1, 2, 3, 4, 5, 6, 7, 128, 0,
                  0x98, 0, 128, 1, 0, 0, 2, 253, 254, 0x81, 0 }
            };
            for (uint16_t i = 0; i < 254; i++)
                wide.tests[i] = (clm_guard){ F_A, CLM_N_EQ, i };
            wide.tests[128] = (clm_guard){ F_B, CLM_N_EQ, 8 };
            wide.tests[254] = (clm_guard){ F_B, CLM_N_EQ, 9 };
            clm_out wide_out = { 60, CLM_O_SELECT, SET, CLM_U_INT, 0, n[CLM_T_INT] / 4, sizeof wide / 4, 3 };
            v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], &wide, sizeof wide);
            v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &wide_out, sizeof wide_out);
        }
#endif
    }
    /* 3 packed checks: tree (loose set hit + beta=-20 -> 7 @0), rec (alpha=1 -> rec 1 @1), form ($0=10 -> 15) */
    {
        uint8_t fpos;

        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 3u);
        /* check 0 */
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 0u);
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 2u);
        fpos = F_A; v2_push(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], &fpos, 1);
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], clm_zz_encode(-7));
        fpos = F_B; v2_push(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], &fpos, 1);
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], clm_zz_encode(-20));
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], clm_zz_encode(7));
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 1u); /* @0 */
        /* check 1 */
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 1u);
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 1u);
        fpos = F_A; v2_push(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], &fpos, 1);
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], clm_zz_encode(1));
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], clm_zz_encode(1));
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 2u); /* @1 */
        /* check 2 */
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 2u);
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 1u);
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], clm_zz_encode(10));
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], clm_zz_encode(15));
        v2_uleb(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], 0u); /* CLM_NO_ENTRY */
    }
    /* Format 3: the leaves of each test's "yes" subtree, tree 0's four tests then tree 1's one. */
    if (format == CLARUS_CLM_FORMAT) {
        static const uint32_t yes[5] = { 2, 1, 1, 1, 1 };

        v2_push(&tab[CLM_T_YES], &n[CLM_T_YES], &cap[CLM_T_YES], yes, (uint32_t)sizeof yes);
    }
    return v2_finish(tab, n, format, size);
}

#ifdef CLARUS_RULE_VM
static void test_match(const uint8_t *base, uint8_t *copy, size_t sz)
{
    clarus_clm m;
    clarus_match program;
    int16_t a[CLARUS_MATCH_FIELDS] = { 1, 8, 2 };
    uint32_t pc = 0;
    CHECK_EQ(clarus_clm_open(&m, base, sz, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_clm_find(&m, "match"), 5);
    CHECK_EQ(clarus_clm_entries(&m, 5), 1u);
    CHECK(!clarus_clm_program(&m, 4, false, &program));
    CHECK(!clarus_clm_program(&m, 5, true, &program));
    CHECK(clarus_clm_program(&m, 5, false, &program));
    CHECK_EQ(clarus_match_run(&program, a, &pc), CLARUS_MATCH_DEFER);
    CHECK_EQ(pc, 17u);
    a[31] = -1;
    CHECK_EQ(clarus_match_run(&program, a, &pc), -5);
    CHECK_EQ(pc, 11u);
    a[2] = INT16_MIN;
    CHECK_EQ(clarus_match_run(&program, a, NULL), CLARUS_MATCH_DEFER);
    a[0] = INT16_MAX;
    CHECK_EQ(clarus_match_run(&program, a, &pc), 100);
    CHECK_EQ(pc, 20u);
    static const uint8_t bad[][2] = {
        { 0, 0 }, { 0, 33 }, { 0, 31 }, { 1, 2 }, { 1, 1 }, { 2, 128 },
        { 3, 7 }, { 4, 0 }, { 4, 13 }, { 4, 18 }, { 6, 129 },
        { 7, 7 }, { 9, 7 }, { 9, 15 }, { 11, 4 }, { 14, 8 },
        { 14, 23 }, { 20, 1 }, { 23, 1 }
    };
    for (size_t j = 0; j < CLARUS_COUNT(bad); j++) {
        memcpy(copy, base, sz);
        uint8_t *bytes = TB_TAB(copy, CLM_T_RECVAL, uint8_t) + 6;
        bytes[bad[j][0]] = bad[j][1];
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
    for (int j = 0; j < 6; j++) {
        memcpy(copy, base, sz);
        clm_out *o = TB_TAB(copy, CLM_T_OUT, clm_out) + 5;
        if (j == 0) o->set = CLM_NO_SET;
        if (j == 1) o->unit = CLM_U_MS;
        if (j == 2) o->a = 3;
        if (j == 3) o->b = UINT32_MAX;
        if (j == 4) o->c = 2;
        if (j == 5) o->b = 22;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
}

static void test_select(const uint8_t *base, uint8_t *copy, size_t sz)
{
    clarus_clm m;
    int32_t v[CLARUS_CLM_POS_MAX] = { 0 };
    CHECK_EQ(clarus_clm_open(&m, base, sz, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_clm_find(&m, "select"), 6);
    CHECK_EQ(clarus_clm_entries(&m, 6), 3u);
    for (unsigned j = 0; j < 4; j++) {
        int w1 = 0, w2 = 0;
        uint32_t entry = CLM_NO_ENTRY;
        v[F_A] = j & 1 ? INT32_MIN : 0;
        v[F_B] = j & 2 ? 8 : INT32_MAX;
        const int16_t *fast = clarus_clm_record(&m, 6, v, &w1, NULL);
        const int16_t *trace = clarus_clm_record(&m, 6, v, &w2, &entry);
        CHECK(fast && fast == trace);
        CHECK_EQ(w1, w2);
        CHECK_EQ(w1, j & 1 ? 2 : 1);
        CHECK_EQ(trace[0], j & 1 ? 1 : 9);
        CHECK_EQ(entry, j & 1 ? 2u : j >> 1);
    }
    for (int j = 0; j < 19; j++) {
        memcpy(copy, base, sz);
        clm_out *o = TB_TAB(copy, CLM_T_OUT, clm_out) + 6;
        clm_select *p = TB_TAB(copy, CLM_T_INT, clm_select) + o->a;
        clm_guard *t = (clm_guard *)(void *)(p + 1);
        clm_case *rows = (clm_case *)(void *)(t + p->total);
        switch (j) {
        case 0: o->a = UINT32_MAX; break;
        case 1: o->b = 0; break;
        case 2: o->b--; break;
        case 3: o->c = 0; break;
        case 4: o->unit = CLM_U_MS; break;
        case 5: o->set = CLM_NO_SET; break;
        case 6: p->total = 17; break;
        case 7: p->terms = 3; break;
        case 8: p->rules = 0; break;
        case 9: p->traces = 0; break;
        case 10: t[0].op = CLM_N_LEAF; break;
        case 11: t[1].feat = 77; break;
        case 12: rows[0].mask = 3; break;
        case 13: rows[1].mask = 1; break;
        case 14: rows[1].result = UINT32_MAX; break;
        case 15: rows[2].bits = 2; break;
        case 16: rows[3].result = 3; break;
        case 17: rows[3].mask = 0; break;
        case 18: rows[4].mask = 1; break;
        }
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
}

static void test_stream(const uint8_t *base, uint8_t *copy, size_t sz)
{
    clarus_clm m;
    int32_t v[CLARUS_CLM_POS_MAX] = { 0 };
    CHECK_EQ(clarus_clm_open(&m, base, sz, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_clm_find(&m, "stream"), 7);
    CHECK_EQ(clarus_clm_entries(&m, 7), 3u);
    for (unsigned j = 0; j < 6; j++) {
        int w1 = 0, w2 = 0;
        uint32_t entry = CLM_NO_ENTRY;
        v[F_A] = j & 1 ? 16 : INT32_MAX;
        v[F_B] = j < 2 ? 0 : j < 4 ? INT32_MIN : 8;
        bool match = v[F_A] == 16 && v[F_B] != 0;
        const int16_t *fast = clarus_clm_record(&m, 7, v, &w1, NULL);
        const int16_t *trace = clarus_clm_record(&m, 7, v, &w2, &entry);
        CHECK(fast && fast == trace);
        CHECK_EQ(w1, w2);
        CHECK_EQ(w1, match ? 2 : 1);
        CHECK_EQ(trace[0], match ? 1 : 9);
        CHECK_EQ(entry, j >= 4 ? 0u : (j & 1 ? 1u : 2u));
    }
    /* A duration is a signed-range, nonnegative scalar. Its upper bound
       is independent of the number of records in the same model. */
    memcpy(copy, base, sz);
    {
        clm_out *out = TB_TAB(copy, CLM_T_OUT, clm_out) + 7;
        clm_select *s = TB_TAB(copy, CLM_T_INT, clm_select) + out->a;
        clm_guard *t = (clm_guard *)(void *)(s + 1);
        out->type = CLM_O_LENGTH;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        out->unit = CLM_U_MS;
        s->total = 17;
        const uint8_t rows[16] = {
            1, 16, 0xff, 0xff, 0xff, 0xff, 7, 0, 0,
            1, 0, 1, 16, 0, 0, 0
        };
        uint8_t *code = (uint8_t *)(void *)(t + s->total);
        memcpy(code, rows, sizeof rows);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_entries(&m, 7), 3u);
        v[F_A] = 16;
        v[F_B] = 8;
        uint32_t entry = CLM_NO_ENTRY;
        int32_t result;
        CHECK_EQ(clarus_clm_int(&m, 7, v, &result, NULL), CLARUS_E_OK);
        CHECK_EQ(result, INT32_MAX);
        CHECK_EQ(clarus_clm_int(&m, 7, v, &result, &entry), CLARUS_E_OK);
        CHECK_EQ(result, INT32_MAX);
        CHECK_EQ(entry, 1u);
        CHECK(clarus_clm_record(&m, 7, v, NULL, NULL) == NULL);
        v[F_A] = -1;
        CHECK_EQ(clarus_clm_int(&m, 7, v, &result, &entry), CLARUS_E_OK);
        CHECK_EQ(result, 0);
        CHECK_EQ(entry, 2u);
        code[6] = 8;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        out = TB_TAB(copy, CLM_T_OUT, clm_out) + 6;
        code[6] = 7;
        out->type = CLM_O_LENGTH;
        out->unit = CLM_U_MS;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
    /* A split uses an integer unit, a pitch-target flag has the
       historic millisecond unit. Both are exactly one bit. */
    memcpy(copy, base, sz);
    {
        clm_out *out = TB_TAB(copy, CLM_T_OUT, clm_out) + 7;
        clm_select *s = TB_TAB(copy, CLM_T_INT, clm_select) + out->a;
        uint8_t *code = (uint8_t *)(void *)(s + 1 + s->total);
        out->type = CLM_O_FLAG;
        for (int unit = CLM_U_INT; unit <= CLM_U_MS; unit++) {
            out->unit = (uint8_t)unit;
            CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
            int32_t result;
            uint32_t entry = CLM_NO_ENTRY;
            v[F_A] = 16;
            v[F_B] = 8;
            CHECK_EQ(clarus_clm_int(&m, 7, v, &result, &entry), CLARUS_E_OK);
            CHECK_EQ(result, 0);
            CHECK_EQ(entry, 0u);
            v[F_A] = -1;
            CHECK_EQ(clarus_clm_int(&m, 7, v, &result, NULL), CLARUS_E_OK);
            CHECK_EQ(result, 1);
            code[5] = 2;
            CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
            code[5] = 1;
        }
        out->unit = 2;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
    /* Return record zero if alpha == 16 and beta != 0. The independent
       trace tests alpha == 16, beta < 9 and beta == 0, then tries
       successively shorter prefixes and finally the empty clause. */
    memcpy(copy, base, sz);
    {
        clm_out *out = TB_TAB(copy, CLM_T_OUT, clm_out) + 7;
        clm_select *s = TB_TAB(copy, CLM_T_INT, clm_select) + out->a;
        clm_guard *t = (clm_guard *)(void *)(s + 1);
        out->type = CLM_O_PLACE;
        out->c = s->traces = 4;
        t[1] = (clm_guard){ F_B, CLM_N_LT, 9 };
        uint8_t *code = (uint8_t *)(void *)(t + s->total);
        const uint8_t rows[12] = { 6, 65, 3, 3, 1, 0, 2, 64, 4, 3, 0, 0 };
        memcpy(code, rows, sizeof rows);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_entries(&m, 7), 4u);
        for (unsigned j = 0; j < 4; j++) {
            int w1 = 0, w2 = 0;
            uint32_t entry = CLM_NO_ENTRY;
            v[F_A] = j == 3 ? 15 : 16;
            v[F_B] = j == 0 ? 0 : j == 1 ? 8 : 9;
            const int16_t *fast = clarus_clm_record(&m, 7, v, &w1, NULL);
            const int16_t *trace = clarus_clm_record(&m, 7, v, &w2, &entry);
            CHECK(fast && fast == trace);
            CHECK_EQ(w1, w2);
            CHECK_EQ(w1, j == 1 || j == 2 ? 2 : 1);
            CHECK_EQ(entry, j);
        }
        /* Missing or out-of-range record, invalid predicate, prefix
           underflow, unclosed prefix, truncated operand and padding. */
        const uint8_t bad[][2] = {
            { 5, 1 }, { 6, 126 }, { 1, 69 }, { 7, 72 }, { 7, 66 },
            { 9, 2 }, { 10, 1 }, { 11, 1 }
        };
        for (unsigned j = 0; j < sizeof bad / sizeof bad[0]; j++) {
            code[bad[j][0]] = bad[j][1];
            CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
            memcpy(code, rows, sizeof rows);
        }
        memset(code + 9, 128, 3);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        memcpy(code, rows, sizeof rows);
        out->unit = CLM_U_MS;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
    /* Two levels by three spans. Beta selects a level and alpha
       selects a point or a hold. Only beta affects the trace. */
    memcpy(copy, base, sz);
    {
        clm_out *out = TB_TAB(copy, CLM_T_OUT, clm_out) + 7;
        clm_select *s = TB_TAB(copy, CLM_T_INT, clm_select) + out->a;
        out->type = CLM_O_BAND;
        out->c = s->traces = 2;
        s->terms = CLM_STREAM | 2;
        s->total = 11;
        s->rules = 4;
        uint8_t *code = (uint8_t *)(void *)(s + 1 + s->total);
        const uint8_t rows[40] = {
            2, 0, 2, 0,
            0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0,
            1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            4, 1, 1, 0, 2, 4, 5, 1, 0, 4, 1, 0
        };
        memcpy(code, rows, sizeof rows);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        for (int j = 0; j < 4; j++) {
            int width = 0;
            uint32_t entry = CLM_NO_ENTRY;
            v[F_A] = j & 1;
            v[F_B] = j >> 1;
            const int16_t *rec = clarus_clm_record(&m, 7, v, &width, NULL);
            CHECK(rec && rec == clarus_clm_record(&m, 7, v, NULL, &entry));
            CHECK_EQ(width, j == 1 || j == 2 ? 2 : 1);
            CHECK_EQ(entry, (unsigned)j >> 1);
        }
        /* Missing program, excess level count, bad record, wrong
           split, invalid level or span, crossing the trace, padding. */
        const uint8_t bad[][2] = {
            { 0, 0 }, { 0, 4 }, { 2, 0 }, { 2, 3 }, { 24, 8 }, { 0, 1 },
            { 31, 4 }, { 32, 4 }, { 36, 6 }, { 37, 6 }, { 33, 5 }, { 39, 1 }
        };
        for (unsigned j = 0; j < sizeof bad / sizeof bad[0]; j++) {
            code[bad[j][0]] = bad[j][1];
            CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
            memcpy(code, rows, sizeof rows);
        }
        /* Explicit two-column table. Its second word gives the two
           dimensions and the span program now returns zero or one. */
        s->total = 12;
        memcpy(code, s + 1, sizeof(clm_guard));
        code += 4;
        const uint8_t compact[36] = {
            2, 0, 0, 0, 2, 0, 2, 0,
            0, 0, 0, 0, 1, 0, 0, 0,
            1, 0, 0, 0, 0, 0, 0, 0,
            4, 1, 1, 0, 2, 4, 5, 1, 0, 2, 1, 0
        };
        memcpy(code, compact, sizeof compact);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        for (int j = 0; j < 4; j++) {
            int width = 0;
            uint32_t entry = CLM_NO_ENTRY;
            v[F_A] = j & 1;
            v[F_B] = j >> 1;
            const int16_t *rec = clarus_clm_record(&m, 7, v, &width, NULL);
            CHECK(rec && rec == clarus_clm_record(&m, 7, v, NULL, &entry));
            CHECK_EQ(width, j == 1 || j == 2 ? 2 : 1);
            CHECK_EQ(entry, (unsigned)j >> 1);
        }
        const uint8_t malformed[][2] = {
            { 0, 0 }, { 0, 3 }, { 4, 0 }, { 4, 3 }, { 5, 255 }, { 6, 0 }, { 6, 3 },
            { 7, 255 }, { 8, 8 }, { 20, 8 }, { 28, 4 }, { 33, 4 }, { 35, 1 }
        };
        for (unsigned j = 0; j < sizeof malformed / sizeof malformed[0]; j++) {
            code[malformed[j][0]] = malformed[j][1];
            CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
            memcpy(code, compact, sizeof compact);
        }
        out->unit = CLM_U_MS;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
    /* A negative height and a positive fallback share an independent
       trace. The two tag bits leave room for every signed height
       except the sentinel for a missing measurement. */
    memcpy(copy, base, sz);
    {
        clm_out *out = TB_TAB(copy, CLM_T_OUT, clm_out) + 7;
        clm_select *s = TB_TAB(copy, CLM_T_INT, clm_select) + out->a;
        out->type = CLM_O_HEIGHT;
        out->c = s->traces = 2;
        uint8_t *code = (uint8_t *)(void *)(s + 1 + s->total);
        const uint8_t rows[12] = { 8, 65, 3, 250, 255, 7, 252, 255, 7, 65, 0, 0 };
        memcpy(code, rows, sizeof rows);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        for (int j = 0; j < 2; j++) {
            int32_t result;
            uint32_t entry = CLM_NO_ENTRY;
            v[F_A] = j == 0 ? 16 : 15;
            CHECK_EQ(clarus_clm_int(&m, 7, v, &result, NULL), CLARUS_E_OK);
            CHECK_EQ(result, j == 0 ? -INT16_MAX : INT16_MAX);
            CHECK_EQ(clarus_clm_int(&m, 7, v, &result, &entry), CLARUS_E_OK);
            CHECK_EQ(result, j == 0 ? -INT16_MAX : INT16_MAX);
            CHECK_EQ(entry, (unsigned)j);
            CHECK(clarus_clm_record(&m, 7, v, NULL, NULL) == NULL);
        }
        code[3] = 254;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        memcpy(code, rows, sizeof rows);
        code[8] = 8;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        memcpy(code, rows, sizeof rows);
        out->unit = CLM_U_MS;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
    /* A duration is an unsigned number of ticks up to INT32_MAX.
       Keep the diagnostic entry separate from the returned duration. */
    memcpy(copy, base, sz);
    {
        clm_out *out = TB_TAB(copy, CLM_T_OUT, clm_out) + 7;
        clm_select *s = TB_TAB(copy, CLM_T_INT, clm_select) + out->a;
        out->type = CLM_O_DURATION;
        out->unit = CLM_U_MS;
        out->c = s->traces = 2;
        uint8_t *code = (uint8_t *)(void *)(s + 1 + s->total);
        const uint8_t rows[12] = { 8, 65, 5, 254, 255, 255, 255, 15, 0, 65, 0, 0 };
        memcpy(code, rows, sizeof rows);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        for (int j = 0; j < 2; j++) {
            int32_t result;
            uint32_t entry = CLM_NO_ENTRY;
            v[F_A] = j == 0 ? 16 : 15;
            CHECK_EQ(clarus_clm_int(&m, 7, v, &result, NULL), CLARUS_E_OK);
            CHECK_EQ(result, j == 0 ? INT32_MAX : 0);
            CHECK_EQ(clarus_clm_int(&m, 7, v, &result, &entry), CLARUS_E_OK);
            CHECK_EQ(result, j == 0 ? INT32_MAX : 0);
            CHECK_EQ(entry, (unsigned)j);
        }
        code[7] = 16;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        code[7] = 15;
        out->unit = CLM_U_INT;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        out->unit = CLM_U_MS;
        out->c = UINT32_MAX;
        s->traces = 0;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
    /* One outer pitch test, a negated inner test and two defaults.
       Two diagnostic paths share the large unsigned cut. */
    memcpy(copy, base, sz);
    {
        clm_out *out = TB_TAB(copy, CLM_T_OUT, clm_out) + 7;
        clm_select *s = TB_TAB(copy, CLM_T_INT, clm_select) + out->a;
        clm_guard *t = (clm_guard *)(void *)(s + 1);
        out->type = CLM_O_COUNT;
        s->total = 17;
        s->rules = 3;
        t[0] = (clm_guard){ F_A, CLM_G_HIGH_LT, UINT16_MAX };
        t[15] = t[17];
        uint8_t *code = (uint8_t *)(void *)(t + s->total);
        const uint8_t rows[16] = { 7, 9, 4, 40, 1, 8, 5, 0, 2, 0, 15, 0x81, 0, 0, 0, 0 };
        memcpy(code, rows, sizeof rows);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_entries(&m, 7), 3u);
        for (int j = 0; j < 8; j++) {
            int32_t result;
            uint32_t entry = CLM_NO_ENTRY;
            v[F_A] = j < 2 ? INT32_MIN : j < 4 ? 65534 : j < 6 ? 65535 : INT32_MAX;
            v[F_B] = j & 1 ? 8 : 0;
            CHECK_EQ(clarus_clm_int(&m, 7, v, &result, NULL), CLARUS_E_OK);
            CHECK_EQ(result, j >= 4 ? 0 : j & 1 ? 5 : 8);
            CHECK_EQ(clarus_clm_int(&m, 7, v, &result, &entry), CLARUS_E_OK);
            CHECK_EQ(result, j >= 4 ? 0 : j & 1 ? 5 : 8);
            CHECK_EQ(entry, j >= 4 ? 2u : j & 1 ? 0u : 1u);
        }
        /* Missing default, truncated or crossing spans, bad test,
           unterminated operand, invalid return and trace corruption. */
        const uint8_t bad[][2] = {
            { 0, 6 }, { 0, 17 }, { 1, 43 }, { 2, 0 }, { 2, 1 }, { 2, 2 },
            { 2, 6 }, { 4, 2 }, { 4, 3 }, { 5, 9 }, { 7, 128 }, { 10, 17 }, { 15, 1 }
        };
        for (unsigned j = 0; j < sizeof bad / sizeof bad[0]; j++) {
            code[bad[j][0]] = bad[j][1];
            CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
            memcpy(code, rows, sizeof rows);
        }
        s->rules = 4;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        s->rules = 3;
        out->unit = CLM_U_MS;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        out->unit = CLM_U_INT;
        t[0].arg = INT16_MAX;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
    /* Retain the literal stream above as a compatibility test. Reuse
       alpha == 16 across two rules with opposite beta tests. The
       second diagnostic consists solely of the preceding prefix. */
    memcpy(copy, base, sz);
    {
        clm_out *out = TB_TAB(copy, CLM_T_OUT, clm_out) + 7;
        clm_select *s = TB_TAB(copy, CLM_T_INT, clm_select) + out->a;
        clm_guard *t = (clm_guard *)(void *)(s + 1);
        t[15] = t[17];
        s->total = 17;
        s->rules = 3;
        const uint8_t rows[16] = {
            2, 16, CLM_STREAM | 0, 0, 0x91, 0, 0, 0, 1,
            2, 16, 15, 0x81, 0, 0, 0
        };
        memcpy(t + s->total, rows, sizeof rows);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        for (unsigned j = 0; j < 6; j++) {
            int width = 0;
            uint32_t entry = CLM_NO_ENTRY;
            v[F_A] = j & 1 ? 16 : INT32_MAX;
            v[F_B] = j < 2 ? 0 : j < 4 ? INT32_MIN : 8;
            const int16_t *fast = clarus_clm_record(&m, 7, v, &width, NULL);
            const int16_t *trace = clarus_clm_record(&m, 7, v, &width, &entry);
            CHECK(fast && fast == trace);
            CHECK_EQ(width, j & 1 ? 2 : 1);
            CHECK_EQ(entry, j & 1 ? (j >= 4 ? 0u : 1u) : 2u);
        }
    }
    for (int j = 0; j < 28; j++) {
        memcpy(copy, base, sz);
        clm_out *o = TB_TAB(copy, CLM_T_OUT, clm_out) + 7;
        clm_select *p = TB_TAB(copy, CLM_T_INT, clm_select) + o->a;
        uint8_t *b = (uint8_t *)(void *)(p + 1 + p->total);
        switch (j) {
        case 0: o->b--; break;
        case 1: o->b = 18; break;
        case 2: o->c = 4; break;
        case 3: p->total = 129; break;
        case 4: p->terms = CLM_STREAM | 19; break;
        case 5: p->rules = 3; break;
        case 6: p->traces = 0; break;
        case 7: b[0] = 0; break;
        case 8: b[0] = 17; break;
        case 9: b[1] = 17; break; /* a trace-only predicate */
        case 10: b[2] = CLM_STREAM | 18; break;
        case 11: b[3] = 99; break;
        case 12: memset(b + 3, 0xff, 5); break;
        case 13: b[4] = 1; break;
        case 14: b[6] = 0; break;
        case 15: b[7] = 18; break;
        case 16: b[10] = 1; break;
        case 17: b[11] = 1; break;
        case 18: memset(b + 5, 0x80, 3); o->b--; break;
        case 19: b[0] = 0xa1; break; /* no prior rule */
        case 20: b[6] = 0x91; break; /* no prior diagnostic */
        case 21: b[8] = 0x92; break; /* previous clause too short */
        case 22: b[8] = 0x90; break; /* reserved zero prefix */
        case 23: b[10] = 0x81; break; /* conditional last clause */
        case 24: o->c = 259; break; /* truncated nonzero trace count */
        case 25: p->traces = 0; o->c = 256; break; /* insufficient clauses */
        case 26: p->traces = 0; o->c = 65536; break;
        case 27: p->traces = 0; o->c = UINT32_MAX; break;
        }
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
}

static void test_wide(const uint8_t *base, uint8_t *copy, size_t sz)
{
    clarus_clm m;
    int32_t v[CLARUS_CLM_POS_MAX] = { 0 };
    CHECK_EQ(clarus_clm_open(&m, base, sz, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_clm_find(&m, "wide"), 8);
    for (unsigned j = 0; j < 6; j++) {
        int width = 0;
        uint32_t entry = CLM_NO_ENTRY;
        v[F_A] = j & 1 ? 253 : -1;
        v[F_B] = 7 + (int32_t)(j / 2);
        const int16_t *fast = clarus_clm_record(&m, 8, v, &width, NULL);
        const int16_t *trace = clarus_clm_record(&m, 8, v, &width, &entry);
        CHECK(fast && fast == trace);
        CHECK_EQ(width, j == 3 ? 1 : 2);
        CHECK_EQ(entry, j & 1 ? (j == 5 ? 0u : 1u) : 2u);
    }

    /* With 128 predicates, narrow zero-term and wide 128-term
       headers must remain distinguishable. */
    for (int j = 0; j < 4; j++) {
        memcpy(copy, base, sz);
        clm_out *o = TB_TAB(copy, CLM_T_OUT, clm_out) + 8;
        clm_select *p = TB_TAB(copy, CLM_T_INT, clm_select) + o->a;
        const uint8_t narrow[] = { 1, 126 | 128, 0, 0, 1, 1, 127, 0 };
        const uint8_t empty[] = { 0, 0, 1, 127, 0, 0, 0, 0 };
        const uint8_t wide[] = { 1, 1, 127, 0, 0, 1, 1, 127, 0, 0, 0, 0 };
        *p = (clm_select){ j == 0 ? 255 : j == 1 ? 128 : j == 2 ? 0 : 128,
                           j == 3 ? 129 : 128, j == 1 ? 1 : 2, 2 };
        o->c = 2;
        o->b = 1u + p->total + (j < 2 ? 2u : 3u);
        memcpy((uint8_t *)(void *)(p + 1 + p->total), j == 0 ? narrow : j == 1 ? empty : wide,
               j < 2 ? sizeof narrow : sizeof wide);
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        int width = 0;
        uint32_t entry = CLM_NO_ENTRY;
        v[F_A] = 127;
        CHECK(clarus_clm_record(&m, 8, v, &width, &entry) != NULL);
        CHECK_EQ(width, j < 2 ? 2 : 1);
        CHECK_EQ(entry, 0u);
    }
    for (int j = 0; j < 9; j++) {
        memcpy(copy, base, sz);
        clm_out *o = TB_TAB(copy, CLM_T_OUT, clm_out) + 8;
        clm_select *p = TB_TAB(copy, CLM_T_INT, clm_select) + o->a;
        uint8_t *b = (uint8_t *)(void *)(p + 1 + p->total);
        switch (j) {
        case 0: p->terms = 253; break; /* a trace-only predicate */
        case 1: b[2] = 2; break;       /* unused negation bits */
        case 2: b[3] = 254; break;
        case 3: b[13] = 0x9a; break;   /* exceeds the preceding row */
        case 4: b[14] = 2; break;
        case 5: b[21] = 255; break;
        case 6: o->b--; break;
        case 7: b[0] = 22; break;      /* IDs fit, signs do not */
        case 8: p->total = 249; break;
        }
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
}

/* Reuse the wide fixture's 1048 bytes. Cross each byte-sized limit
   independently and compare evaluation with and without diagnostics. */
static void test_extended(const uint8_t *base, uint8_t *copy, size_t sz)
{
    clarus_clm m;
    for (int j = 0; j < 12; j++) {
        memcpy(copy, base, sz);
        clm_out *o = TB_TAB(copy, CLM_T_OUT, clm_out) + 8;
        clm_select *p = TB_TAB(copy, CLM_T_INT, clm_select) + o->a;
        clm_select_ext *ext = (clm_select_ext *)(void *)p;
        *ext = (clm_select_ext){ { 1, 1, 0, 2 }, 1, 1, 2 };
        clm_guard *tests = (clm_guard *)(void *)(ext + 1);
        for (uint16_t i = 0; i < 257; i++)
            tests[i] = (clm_guard){ F_A, CLM_N_EQ, i };
        o->c = 2;
        uint8_t *b = (uint8_t *)(void *)(tests + 257);
        const uint8_t code[] = { 1, 0, 129, 0, 0, 1, 1, 0, 1, 0, 0, 0 };
        memcpy(b, code, sizeof code);
        switch (j) {
        case 0: break;   /* negate test 256, then reuse it positively for the trace */
        case 1:
            ext->terms_hi = ext->total_hi = 0;
            ext->rules = 256;
            tests[0].arg = 256;
            b = (uint8_t *)(void *)(tests + 1);
            memcpy(b, code, 4);
            b[2] = 128;
            for (int k = 0; k < 254; k++) {
                b[4 + 2 * k] = 0x81; /* reuse the first test */
                b[5 + 2 * k] = 0;
            }
            memcpy(b + 512, code + 4, 8);
            b[516] = 0;
            o->b = 3 + 520 / 4;
            break;
        case 2: o->b = 1; break;             /* missing extension */
        case 3: ext->rules = 0; break;
        case 4: ext->terms_hi = 2; break;    /* more terms than tests */
        case 5: p->terms = 0; break;         /* trace-only predicate */
        case 6: b[8] = 129; break;           /* negative trace operand */
        case 7: b[7] = 1; break;             /* test 257 */
        case 8: b[0] = 6; break;             /* truncated two-byte operands */
        case 9: o->b--; break;
        case 10: b[6] = 0x81; break;          /* prefix across the list boundary */
        case 11: ext->terms_hi = ext->total_hi = 0; break;
        }
        if (j >= 2) {
            CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
            continue;
        }
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        int32_t v[CLARUS_CLM_POS_MAX] = { 0 };
        for (int k = 0; k < 2; k++) {
            int width = 0;
            uint32_t entry = CLM_NO_ENTRY;
            v[F_A] = 256 + k;
            const int16_t *fast = clarus_clm_record(&m, 8, v, &width, NULL);
            const int16_t *trace = clarus_clm_record(&m, 8, v, &width, &entry);
            CHECK(fast && fast == trace);
            CHECK_EQ(width, k ? 2 : 1);
            CHECK_EQ(entry, (uint32_t)k);
        }
    }
}

static void test_guard(const uint8_t *base, uint8_t *copy, size_t sz)
{
    clarus_clm m;
    int32_t v[CLARUS_CLM_POS_MAX] = { 0 };
    const int32_t cases[][5] = {
        { 33, -2, 1, 90, 1 }, { -7, INT32_MIN, 1, 90, 0 }, { 0, -2, -1, 90, 0 },
        { 33, -1, 1, 100, 2 }, { 0, -2, 0, 100, 2 }, { INT32_MAX, -2, 1, 100, 2 }
    };

    CHECK_EQ(clarus_clm_open(&m, base, sz, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_clm_find(&m, "guard"), 4);
    CHECK_EQ(clarus_clm_entries(&m, 4), 3u);
    for (size_t j = 0; j < CLARUS_COUNT(cases); j++) {
        int32_t answer = 0;
        uint32_t entry = CLM_NO_ENTRY;

        v[F_A] = cases[j][0];
        v[F_B] = cases[j][1];
        v[42] = cases[j][2];
        CHECK_EQ(clarus_clm_int(&m, 4, v, &answer, NULL), CLARUS_E_OK);
        CHECK_EQ(answer, cases[j][3]);
        CHECK_EQ(clarus_clm_int(&m, 4, v, &answer, &entry), CLARUS_E_OK);
        CHECK_EQ(answer, cases[j][3]);
        CHECK_EQ(entry, (uint32_t)cases[j][4]);
    }

    /* Reject corrupt bounds before reading instructions or indexing
       the truth table, including operands used only for diagnostics. */
    for (int j = 0; j < 14; j++) {
        memcpy(copy, base, sz);
        clm_out *o = TB_TAB(copy, CLM_T_OUT, clm_out) + 4;
        uint8_t *p = TB_TAB(copy, CLM_T_INT, uint8_t) + o->a * 4;
        switch (j) {
        case 0: o->a = UINT32_MAX; break;
        case 1: o->b = 0; break;
        case 2: o->b--; break;
        case 3: o->c = 0; break;
        case 4: o->c = 17; break;
        case 5: p[2] = 0; break;
        case 6: p[2] = 5; break;
        case 7: p[3] = 255; break;
        case 8: p[4] = 77; break;
        case 9: p[5] = CLM_N_LEAF; break;
        case 10: p[6] = 1; break;
        case 11: p[17] = 5; break;
        case 12: p[35] = 3; break;
        case 13: o->set = CLM_NO_SET; break;
        }
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
    }
}
#endif

/* The hand-made model of format 2 or 3 (build_v2). */
static void test_v2(uint32_t format)
{
    enum { F_HIGH = 42 };
    size_t sz = 0;
    uint8_t *base = build_v2(&sz, format);
    uint8_t *copy = malloc(sz + 8);
    clarus_clm m;
    int32_t feat[CLARUS_CLM_POS_MAX];
    int32_t v = 0;
    uint32_t entry = 0, total = 0;
    volatile uint32_t sink = 0;

    CHECK(copy != NULL);
    if (copy == NULL) {
        free(base);
        return;
    }
    CHECK_EQ(clarus_clm_open(&m, base, sz, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_clm_selfcheck(&m, &total), 0);
    CHECK_EQ(total, 3u);

    /* Verify every leaf encoding (1B, 2B, 3B int16, 3B uint16, 5B int32) and leaf entry index. */
    memset(feat, 0, sizeof feat);
    feat[F_A] = 0; feat[F_B] = -11;
    CHECK_EQ(clarus_clm_int(&m, 0, feat, &v, &entry), CLARUS_E_OK);
    CHECK_EQ(v, 7); CHECK_EQ(entry, 0u);

    feat[F_A] = 33; feat[F_B] = -10;
    CHECK_EQ(clarus_clm_int(&m, 0, feat, &v, &entry), CLARUS_E_OK);
    CHECK_EQ(v, 500); CHECK_EQ(entry, 1u);

    feat[F_A] = 1; feat[F_HIGH] = 99;
    CHECK_EQ(clarus_clm_int(&m, 0, feat, &v, &entry), CLARUS_E_OK);
    CHECK_EQ(v, -500); CHECK_EQ(entry, 2u);

    feat[F_A] = 1; feat[F_HIGH] = 0; feat[F_B] = -1;
    CHECK_EQ(clarus_clm_int(&m, 0, feat, &v, &entry), CLARUS_E_OK);
    CHECK_EQ(v, 40000); CHECK_EQ(entry, 3u);

    feat[F_A] = 1; feat[F_HIGH] = 0; feat[F_B] = 0;
    CHECK_EQ(clarus_clm_int(&m, 0, feat, &v, &entry), CLARUS_E_OK);
    CHECK_EQ(v, 100000); CHECK_EQ(entry, 4u);

    /* Record tree */
    {
        int width = 0;
        const int16_t *row;

        feat[F_A] = -7;
        row = clarus_clm_record(&m, 1, feat, &width, &entry);
        CHECK(row != NULL && width == 2 && row[0] == 1 && row[1] == 2 && entry == 0u);
        feat[F_A] = 5;
        row = clarus_clm_record(&m, 1, feat, &width, &entry);
        CHECK(row != NULL && width == 1 && row[0] == 9 && entry == 1u);
    }

#ifdef CLARUS_RULE_VM
    if (format == CLARUS_CLM_FORMAT) {
        test_guard(base, copy, sz);
        test_match(base, copy, sz);
        test_select(base, copy, sz);
        test_stream(base, copy, sz);
        test_wide(base, copy, sz);
        test_extended(base, copy, sz);
        int out = clarus_clm_find(&m, "fixed");
        CHECK_EQ(out, 3);
        CHECK_EQ(clarus_clm_entries(&m, out), 1u);
        CHECK_EQ(clarus_clm_int(&m, out, feat, &v, &entry), CLARUS_E_OK);
        CHECK_EQ(v, 500);
        CHECK_EQ(entry, 0u);
        CHECK(clarus_clm_record(&m, out, feat, NULL, NULL) == NULL);
        /* Signed heights and nonnegative durations share a direct output. */
        memcpy(copy, base, sz);
        clm_out *height = TB_TAB(copy, CLM_T_OUT, clm_out) + 3;
        height->unit = CLM_U_INT;
        height->a = (uint32_t)-5;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_int(&m, out, feat, &v, &entry), CLARUS_E_OK);
        CHECK_EQ(v, -5);
        CHECK_EQ(entry, 0u);
        height->unit = CLM_U_MS;
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        for (int i = 0; i < 5; i++) {
            memcpy(copy, base, sz);
            clm_out *o = TB_TAB(copy, CLM_T_OUT, clm_out) + 3;
            if (i == 0) o->set = CLM_NO_SET;
            if (i == 1) o->unit = 2;
            if (i == 2) o->a = 0x80000000u;
            if (i == 3) o->b = 1;
            if (i == 4) o->c = 0;
            CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        }
    }
#endif

    /* Targeted format 2 corruptions */
    memcpy(copy, base, sz);
    TB_TAB(copy, CLM_T_NODE, uint8_t)[0] |= 0x60u;                      /* reserved op 3 */
    CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);

    memcpy(copy, base, sz);
    TB_TAB(copy, CLM_T_OUT, clm_out)[0].c = 4;                          /* leaf count mismatch */
    CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);

    memcpy(copy, base, sz);
    TB_TAB(copy, CLM_T_OUT, clm_out)[0].b -= 1;                         /* truncated tree */
    CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);

    memcpy(copy, base, sz);
    TB_TAB(copy, CLM_T_SET, clm_set_v2)[0].nloose = 9;                  /* set past CLM_T_BITS */
    CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);

    memcpy(copy, base, sz);
    TB_TAB(copy, CLM_T_CHECK, uint8_t)[0] = 99;                         /* check count mismatch */
    CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);

    if (format == CLARUS_CLM_FORMAT) {
        /* Each count of CLM_T_YES is held to its test's subtree, and the table to the trees. */
        static const struct { uint32_t at, value; } wrong[] = {
            { 0, 1 }, { 0, 3 }, { 0, 0 }, { 1, 2 }, { 2, 0 }, { 3, 2 }, { 4, 2 }, { 4, 0 },
            { 0, 0xFFFFFFFFu }, { 4, 0x80000000u },
        };

        for (size_t i = 0; i < CLARUS_COUNT(wrong); i++) {
            memcpy(copy, base, sz);
            TB_TAB(copy, CLM_T_YES, uint32_t)[wrong[i].at] = wrong[i].value;
            CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        }
        memcpy(copy, base, sz);
        TB_HDR(copy)->tab[CLM_T_YES].n -= 1;                            /* a count short */
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        memcpy(copy, base, sz);
        TB_HDR(copy)->tab[CLM_T_YES].n = 0;                             /* no counts */
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        memcpy(copy, base, sz);
        TB_HDR(copy)->tab[CLM_T_YES].off = TB_HDR(copy)->tab[CLM_T_STR].off;   /* counts elsewhere */
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        memcpy(copy, base, sz);
        TB_HDR(copy)->tab[CLM_T_YES].off = 128;                         /* inside the header */
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);

        /* A format 2 reader must reject the new output. With just the
           three original outputs it finds each leaf number by counting. */
        memcpy(copy, base, sz);
        TB_HDR(copy)->format = CLARUS_CLM_FORMAT_V2;
#ifdef CLARUS_RULE_VM
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_DATA);
        TB_HDR(copy)->tab[CLM_T_OUT].n = 3;
#endif
        CHECK_EQ(clarus_clm_open(&m, copy, sz, NULL, NULL), CLARUS_E_OK);
        feat[F_A] = 1; feat[F_HIGH] = 0; feat[F_B] = -1;
        CHECK_EQ(clarus_clm_int(&m, 0, feat, &v, &entry), CLARUS_E_OK);
        CHECK_EQ(v, 40000); CHECK_EQ(entry, 3u);
    }

    /* Random damage on format 2: anything that opens must execute cleanly. */
    {
        size_t saved_size = blob_size;
        int opened = 0;

        blob_size = sz;
        for (int round = 0; round < 10000; round++) {
            int hits = 1 + (int)(rng() % 3);

            memcpy(copy, base, sz);
            for (int k = 0; k < hits; k++) {
                size_t at = rng() % sz;

                switch (rng() % 4) {
                case 0:  copy[at] ^= (uint8_t)(1u << (rng() % 8)); break;
                case 1:  copy[at] = (uint8_t)rng(); break;
                case 2:  copy[at] = 0; break;
                default: copy[at] = 0xFF; break;
                }
            }
            if (round % 3 == 0)
                rehash(copy);
            if (clarus_clm_open(&m, copy, sz, NULL, NULL) == CLARUS_E_OK) {
                opened++;
                sink += exercise(&m);
            }
        }
        blob_size = saved_size;
        CHECK(opened > 50);
    }

    (void)sink;
    free(copy);
    free(base);
}

/* ---- format 3: leaf numbers from CLM_T_YES, against counting ---------------------------------- */

enum { R_DEPTH = 40, R_NODES = 1200, R_TREES = 3 };

/* A tree made at random, in pre-order. The node at depth d tests feature d, so every leaf has a
   feature vector that reaches it: each test on its path set the way the path goes. */
typedef struct rtree {
    int      n, leaves;
    uint8_t  op[R_NODES];
    uint8_t  depth[R_NODES];
    int32_t  arg[R_NODES];          /* test: the threshold, value or set; leaf: the value */
    int      parent[R_NODES];       /* -1 at the root */
    bool     on_yes[R_NODES];       /* the node is its parent's "yes" subtree */
    uint32_t rank[R_NODES];         /* leaf: its number among the tree's leaves */
    uint32_t yes_bytes[R_NODES], yes_leaves[R_NODES];
    uint32_t len[R_NODES], nleaf[R_NODES];
} rtree;

static int32_t r_leaf_value(void)
{
    switch (rng() % 5) {
    case 0:  return (int32_t)(rng() % 48);
    case 1:  return 48 + (int32_t)(rng() % 19000);
    case 2:  return -(int32_t)(rng() % 32768) - 1;
    case 3:  return (int32_t)(rng() % 65536);
    default: return (int32_t)rng();
    }
}

static void r_grow(rtree *t, int want)
{
    static int stack[R_NODES + 1], from[R_NODES + 1];     /* static: too big for a frame */
    static bool yes_side[R_NODES + 1];
    int sp = 0;

    t->n = 0;
    t->leaves = 0;
    stack[sp] = 0; from[sp] = -1; yes_side[sp] = false; sp++;
    while (sp > 0) {
        int d, k = t->n++;

        sp--;
        d = stack[sp];
        t->depth[k] = (uint8_t)d;
        t->parent[k] = from[sp];
        t->on_yes[k] = yes_side[sp];
        /* A test where there is room for both its branches and the tree is not yet big. */
        if (d < R_DEPTH - 1 && t->n + sp + 2 < want && rng() % 100 < 62) {
            unsigned c = rng() % 3;

            t->op[k] = c == 0 ? CLM_N_IN : c == 1 ? CLM_N_LT : CLM_N_EQ;
            t->arg[k] = c == 0 ? 0 : (int32_t)(rng() % 2001) - 1000;
            /* Exercise all operand widths on both taken and skipped
               paths. Leave room for the neighboring values in r_path. */
            if (c && k % 5 == 0) {
                static const int32_t wide[] = { -8193, 1048576, -134217729, INT32_MAX - 1 };
                t->arg[k] = wide[(unsigned)k % 4];
            }
            stack[sp] = d + 1; from[sp] = k; yes_side[sp] = false; sp++;    /* the "no" side */
            stack[sp] = d + 1; from[sp] = k; yes_side[sp] = true;  sp++;    /* the "yes", next */
        } else {
            t->op[k] = CLM_N_LEAF;
            t->arg[k] = r_leaf_value();
            t->rank[k] = (uint32_t)t->leaves++;
        }
    }
    /* Back to front: the bytes and the leaves of every subtree. */
    {
        static int st[R_NODES];
        int top = 0;

        for (int k = t->n - 1; k >= 0; k--) {
            if (t->op[k] == CLM_N_LEAF) {
                uint8_t *buf = NULL;
                uint32_t nb = 0, cap = 0;

                v2_leaf(&buf, &nb, &cap, t->arg[k]);
                free(buf);
                t->len[k] = nb;
                t->nleaf[k] = 1;
            } else {
                int y = st[--top], no = st[--top];
                uint8_t *buf = NULL;
                uint32_t nb = 0, cap = 0;

                v2_internal(&buf, &nb, &cap, t->op[k], t->depth[k], t->arg[k], t->len[y]);
                free(buf);
                t->yes_bytes[k] = t->len[y];
                t->yes_leaves[k] = t->nleaf[y];
                t->len[k] = nb + t->len[y] + t->len[no];
                t->nleaf[k] = t->nleaf[y] + t->nleaf[no];
            }
            st[top++] = k;
        }
    }
}

/* The feature vector that takes the walk to node k. */
static void r_path(const rtree *t, int k, int32_t *feat)
{
    memset(feat, 0, CLARUS_CLM_POS_MAX * sizeof *feat);
    for (; t->parent[k] >= 0; k = t->parent[k]) {
        int p = t->parent[k];
        int32_t a = t->arg[p];
        bool y = t->on_yes[k];

        if (t->op[p] == CLM_N_IN)
            feat[t->depth[p]] = y ? 33 : 34;            /* set 0 holds 0, 33 and -7 */
        else if (t->op[p] == CLM_N_LT)
            feat[t->depth[p]] = y ? a - 1 : a;
        else
            feat[t->depth[p]] = y ? a : a + 1;
    }
}

/* Generate the same decisions in all bytecode versions. Interleave
   a form to exercise section-relative output offsets. */
static uint8_t *r_build(const rtree *tr, uint32_t format, size_t *size)
{
    uint8_t *tab[CLM_T_N];
    uint32_t n[CLM_T_N], cap[CLM_T_N];
    uint32_t name[R_DEPTH], name_tree;

    memset(tab, 0, sizeof tab);
    memset(n, 0, sizeof n);
    memset(cap, 0, sizeof cap);
    for (int d = 0; d < R_DEPTH; d++) {
        char nm[8];
        clm_use u;

        nm[0] = 'f';
        nm[1] = (char)('0' + d / 10);
        nm[2] = (char)('0' + d % 10);
        nm[3] = '\0';
        name[d] = n[CLM_T_STR];
        v2_push(&tab[CLM_T_STR], &n[CLM_T_STR], &cap[CLM_T_STR], nm, 4);
        memset(&u, 0, sizeof u);
        u.set = SET; u.kind = 1; u.pos = (uint32_t)d; u.name = name[d];
        v2_push(&tab[CLM_T_USE], &n[CLM_T_USE], &cap[CLM_T_USE], &u, (uint32_t)sizeof u);
    }
    name_tree = n[CLM_T_STR];
    v2_push(&tab[CLM_T_STR], &n[CLM_T_STR], &cap[CLM_T_STR], "t", 2);
    {
        clm_set_v2 s0 = { 34, 1, 0 };
        uint32_t words[3] = { 1u << 0, 1u << 1, (uint32_t)-7 };
        clm_step st;

        v2_push(&tab[CLM_T_SET], &n[CLM_T_SET], &cap[CLM_T_SET], &s0, (uint32_t)sizeof s0);
        if (!clm_mask_format(format))
            v2_push(&tab[CLM_T_BITS], &n[CLM_T_BITS], &cap[CLM_T_BITS], words, (uint32_t)sizeof words);
        memset(&st, 0, sizeof st);
        st.op = CLM_F_ADD;
        st.o[0] = tb_const(5);
        v2_push(&tab[CLM_T_STEP], &n[CLM_T_STEP], &cap[CLM_T_STEP], &st, (uint32_t)sizeof st);
    }
    clm_guard dict[CLM_SHORT_COUNT];
    unsigned used = 0;
    for (unsigned j = 0; j < CLM_SHORT_COUNT; j++)
        dict[j] = (clm_guard){ 0, CLM_N_EQ, 0 };
    uint32_t ordinal = 0;
    for (int i = 0; i < R_TREES; i++) {
        const rtree *t = &tr[i];
        clm_out o;

        memset(&o, 0, sizeof o);
        o.name = name_tree; o.type = CLM_O_TREE_INT; o.set = SET; o.unit = CLM_U_INT;
        o.a = n[CLM_T_NODE]; o.b = t->len[0]; o.c = (uint32_t)t->leaves;
        if (clm_row_format(format)) {
            o.type = CLM_O_ROWS_INT;
            o.b = ordinal;
            ordinal += (uint32_t)t->n;
        }
        uint32_t leaves = 0;
        for (int k = 0; k < t->n; k++) {
            uint32_t start = n[CLM_T_NODE];
            if (t->op[k] == CLM_N_LEAF) {
                v2_leaf(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], t->arg[k]);
            } else if (clm_short_format(format) && used < CLM_SHORT_COUNT &&
                       t->arg[k] >= -63 && t->arg[k] <= 63) {
                /* Assign in reverse order, independently of the compiler.
                   Include 255 at the first opportunity. */
                unsigned id = CLM_SHORT_COUNT - 1 - used++;
                uint8_t token = (uint8_t)(CLM_SHORT_BASE + id);
                dict[id] = (clm_guard){ t->depth[k], t->op[k], (uint16_t)t->arg[k] };
                v2_push(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], &token, 1);
            } else {
                v2_internal(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], t->op[k],
                            t->depth[k], t->arg[k], clm_row_format(format) ? 0 : t->yes_bytes[k]);
                if (format == CLARUS_CLM_FORMAT)
                    v2_push(&tab[CLM_T_YES], &n[CLM_T_YES], &cap[CLM_T_YES], &t->yes_leaves[k], 4);
            }
            /* Independent construction from the next missing block number. */
            uint32_t boundary = (n[CLM_T_YES] / 4u) * 64u;
            if (format == CLARUS_CLM_FORMAT_INDEXED && boundary < n[CLM_T_NODE]) {
                uint32_t word = leaves * 16u + (boundary - start);
                v2_push(&tab[CLM_T_YES], &n[CLM_T_YES], &cap[CLM_T_YES], &word, 4);
            }
            leaves += t->op[k] == CLM_N_LEAF;
        }
        v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &o, (uint32_t)sizeof o);
        if (i == 0) {
            memset(&o, 0, sizeof o);
            o.name = name_tree; o.type = CLM_O_FORM; o.set = CLM_NO_SET; o.a = 0; o.b = 1; o.c = 1;
            v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &o, (uint32_t)sizeof o);
        }
    }
    if (clm_short_format(format))
        v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], dict, sizeof dict);
    if (clm_row_format(format)) {
        uint32_t words = clm_row_words(format, ordinal);
        n[CLM_T_YES] = words * 4u;
        tab[CLM_T_YES] = calloc(words, 4);
        CHECK(clarus_clm_row_index(format, tab[CLM_T_NODE], n[CLM_T_NODE], tab[CLM_T_YES], words));
    }
    return v2_finish(tab, n, format, size);
}

/* The counts of CLM_T_YES for the trees in the order given: answers how many. */
static uint32_t r_runs(const rtree *tr, const int *order, uint32_t *out)
{
    uint32_t n = 0;

    for (int i = 0; i < R_TREES; i++)
        for (int k = 0; k < tr[order[i]].n; k++)
            if (tr[order[i]].op[k] != CLM_N_LEAF)
                out[n++] = tr[order[i]].yes_leaves[k];
    return n;
}

/* The output of tree i of r_build. */
static int r_out(int i)
{
    return i == 0 ? 0 : i + 1;
}

/* Exercise every bit through an actual dictionary reference. Check the
   answers and diagnostic identities for aliases outside the domain too. */
static void test_masks(rtree *tr)
{
    static const int32_t extra[] = {
        -2, -1, 65533, 65534, 65535,
        59, 60, 61, 62, 63, 64, 65532, 65536, -3, -64, INT32_MIN, INT32_MAX
    };
    int32_t feat[CLARUS_CLM_POS_MAX] = { 0 };
    clarus_clm m;
    size_t size;

    for (int i = 0; i < R_TREES; i++) {
        tr[i].n = 3;
        tr[i].leaves = 2;
        tr[i].op[0] = CLM_N_IN;
        tr[i].op[1] = tr[i].op[2] = CLM_N_LEAF;
        tr[i].arg[1] = 7;
        tr[i].arg[2] = 9;
    }
    uint8_t *b = r_build(tr, CLARUS_CLM_FORMAT_SHORT, &size);
    TB_HDR(b)->format = CLARUS_CLM_FORMAT_MASKS;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    free(b);

    b = r_build(tr, CLARUS_CLM_FORMAT_MASKS, &size);
    uint32_t *mask = TB_TAB(b, CLM_T_SET, uint32_t);
    for (unsigned bit = 0; bit < 64; bit++) {
        mask[0] = mask[1] = 0;
        mask[bit / 32] = UINT32_C(1) << (bit % 32);
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
        for (unsigned i = 0; i < 59 + sizeof extra / sizeof extra[0]; i++) {
            int32_t value = 0;
            uint32_t entry = 2;
            feat[0] = i < 59 ? (int32_t)i : extra[i - 59];
            CHECK_EQ(clarus_clm_int(&m, 0, feat, &value, &entry), CLARUS_E_OK);
            CHECK_EQ(value, i == bit ? 7 : 9);
            CHECK_EQ(entry, i == bit ? 0u : 1u);
        }
    }
    free(b);
}

/* One failed outer condition spans more than 1023 complete blocks.
   The answer after the final inner comparison sits on a new page. */
static void test_pages(uint32_t format)
{
    enum { PAIRS = 16 * 1024, SIZE = 2 * PAIRS + 3, BLOCKS = 1025 };
    bool guards = clm_guard_index(format);
    uint32_t data = guards ? (3u * BLOCKS + 1u) / 2u : 2u * BLOCKS;
    uint32_t words = data + 65u;
    uint8_t *tab[CLM_T_N] = { NULL };
    uint32_t n[CLM_T_N] = { 0 }, cap[CLM_T_N] = { 0 };
    clm_use use[2] = { { .set = SET, .kind = 1 }, { .set = SET, .kind = 1, .pos = 1, .name = 2 } };
    clm_out out = { .type = CLM_O_ROWS_INT, .set = SET, .unit = CLM_U_INT, .c = PAIRS + 2 };
    clm_guard dict[32];
    int32_t feat[CLARUS_CLM_POS_MAX] = { 0 };
    clarus_clm m;
    size_t size;

    for (unsigned i = 0; i < 32; i++)
        dict[i] = (clm_guard){ i == 1, CLM_N_EQ, 0 };
    v2_push(&tab[CLM_T_USE], &n[CLM_T_USE], &cap[CLM_T_USE], use, sizeof use);
    v2_push(&tab[CLM_T_STR], &n[CLM_T_STR], &cap[CLM_T_STR], "x\0y", 4);
    v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &out, sizeof out);
    v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], dict, sizeof dict);
    uint8_t *code = tab[CLM_T_NODE] = malloc(SIZE);
    code[0] = 224;
    for (unsigned i = 0; i < PAIRS; i++) {
        code[2 * i + 1] = 225;
        code[2 * i + 2] = 3;
    }
    code[SIZE - 2] = 5;
    code[SIZE - 1] = 7;
    n[CLM_T_NODE] = SIZE;
    n[CLM_T_YES] = words * 4;
    tab[CLM_T_YES] = calloc(words, 4);
    if (clm_shared_checks(format)) {
        /* First an empty input, then the same list of zero keys. */
        const uint8_t checks[] = { 2, 0, 0, 6, 1, 1, 6, 1 };
        v2_push(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], checks, sizeof checks);
    }
    CHECK_EQ(clm_row_words(format, SIZE), words);
    CHECK(clarus_clm_row_index(format, code, SIZE, tab[CLM_T_YES], words));
    uint8_t *b = v2_finish(tab, n, format, &size);
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    uint32_t total = 0;
    CHECK_EQ(clarus_clm_selfcheck(&m, &total), 0);
    CHECK_EQ(total, clm_shared_checks(format) ? 2u : 0u);
    uint32_t *index = TB_TAB(b, CLM_T_YES, uint32_t);
    uint32_t first;
    memcpy(&first, (uint8_t *)index + (guards ? 2 : 4), 4);
    CHECK_EQ(first >> 22, 1023u);
    CHECK_EQ(index[words - 1], guards ? 32766u : 32768u);
    for (int i = 0; i < 3; i++) {
        int32_t result = -1;
        uint32_t entry = UINT32_MAX;
        feat[0] = i == 2;
        feat[1] = i == 1;
        CHECK_EQ(clarus_clm_int(&m, 0, feat, &result, &entry), CLARUS_E_OK);
        CHECK_EQ(result, 3 + 2 * i);
        CHECK_EQ(entry, i == 0 ? 0u : (unsigned)(PAIRS + i - 1));
    }
    const unsigned fields[] = { 0, 1, data - 1, data, words - 1 };
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        uint32_t *word = &index[fields[i]];
        for (unsigned shift = 0; shift < 32; shift += 5) {
            *word ^= UINT32_C(1) << shift;
            CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
            *word ^= UINT32_C(1) << shift;
        }
    }
    free(b);

    uint8_t deep[65] = { 0 }, wide[36];
    memset(deep, 224, 32);
    CHECK(!clarus_clm_row_index(CLARUS_CLM_FORMAT_PAGES, deep, sizeof deep, wide, 7));
    CHECK(clarus_clm_row_index(CLARUS_CLM_FORMAT_MASKS, deep, sizeof deep, wide, 9));
    if (guards)
        CHECK(!clarus_clm_row_index(format, deep, sizeof deep, wide, 6));
    /* A peak of 32 between boundaries still fits if the stored
       depths are smaller, as in the Portuguese targets. */
    uint8_t peak[67] = { 0 };
    memset(peak, 224, 31);
    peak[32] = peak[33] = 224;
    CHECK(clarus_clm_row_index(CLARUS_CLM_FORMAT_PAGES, peak, sizeof peak, wide, 7));
}

/* The second output starts at an odd ordinal. Its sixteenth guard
   is the last in block zero and its answer starts block one. */
static void check_time_codes(uint8_t *b, size_t size)
{
    clarus_clm m;
    clarus_clm_tform forms[CLARUS_CLM_SHAPE_MAX];
    const clarus_clm_tform want[] = {
        { 0, 0, 0, 1, -64 }, { 1, 1, 0, 1, 63 }, { 0, 1, 100, 100, 0 },
        { 1, 0, 1, 2, -1 }, { 21, 7, 4, 5, 1 }
    };
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_clm_shape(&m, 0, forms), 0);
    CHECK_EQ(clarus_clm_shape(&m, 1, forms), 5);
    CHECK(memcmp(forms, want, sizeof want) == 0);
    CHECK_EQ(clarus_clm_shape(&m, 2, forms), CLARUS_E_ARG);
    uint16_t *ends = TB_TAB(b, CLM_T_SHAPE, uint16_t);
    ends[0] = 9;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    ends[0] = 6;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    ends[0] = 0;
    ends[1] = 4;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    ends[1] = 5;
    TB_HDR(b)->tab[CLM_T_SHAPE].n = 0;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    for (int i = 0; i < 5; i++) {
        CHECK_EQ(clarus_clm_shape(&m, i, forms), 1);
        CHECK(memcmp(forms, &want[i], sizeof *forms) == 0);
    }
    CHECK_EQ(clarus_clm_shape(&m, 5, forms), CLARUS_E_ARG);
    TB_TAB(b, CLM_T_TFORM, uint16_t)[0] = 128; /* zero percent between distinct anchors */
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    TB_TAB(b, CLM_T_TFORM, uint16_t)[0] = 0;
    TB_HDR(b)->tab[CLM_T_SHAPE].n = 2;
}

static void test_guard_index(void)
{
    uint32_t format = CLARUS_CLM_FORMAT_PAGE_CHECKS | CLARUS_CLM_GUARD_INDEX | CLARUS_CLM_TIME16;
    uint8_t *tab[CLM_T_N] = { NULL };
    uint32_t n[CLM_T_N] = { 0 }, cap[CLM_T_N] = { 0 };
    clm_use use[2] = { { .set = SET, .kind = 1 }, { .set = SET, .kind = 1, .pos = 1, .name = 2 } };
    clm_out outs[] = {
        { .type = CLM_O_ROWS_INT, .set = SET, .unit = CLM_U_INT, .c = 1 },
        { .type = CLM_O_ROWS_INT, .set = SET, .unit = CLM_U_INT, .a = 1, .b = 1, .c = 17, .name = 2 }
    };
    clm_guard dict[32];
    uint8_t code[34] = { 4, 224 };
    for (unsigned i = 0; i < 32; i++)
        dict[i] = (clm_guard){ i == 1, CLM_N_EQ, 0 };
    for (unsigned i = 0; i < 15; i++) {
        code[2 + 2 * i] = 225;
        code[3 + 2 * i] = (uint8_t)i;
    }
    code[32] = 15;
    code[33] = 16;
    const uint16_t index[] = { 0x8001, 0, 128, 0, 0x201f, 64, 0, 0 };
    uint32_t actual[4];
    CHECK_EQ(clm_row_words(format, sizeof code), 4u);
    CHECK(clarus_clm_row_index(format, code, sizeof code, (uint8_t *)actual, 4));
    CHECK(memcmp(actual, index, sizeof index) == 0);
    CHECK(!clarus_clm_row_index(format, code, sizeof code, (uint8_t *)actual, 3));
    const uint16_t ends[] = { 0, 5 };
    const uint16_t times[] = { 0, 25 * 128 + 127, 128 + 100, 24 * 128 + 101, UINT16_MAX };
    v2_push(&tab[CLM_T_SHAPE], &n[CLM_T_SHAPE], &cap[CLM_T_SHAPE], ends, sizeof ends);
    v2_push(&tab[CLM_T_TFORM], &n[CLM_T_TFORM], &cap[CLM_T_TFORM], times, sizeof times);
    v2_push(&tab[CLM_T_USE], &n[CLM_T_USE], &cap[CLM_T_USE], use, sizeof use);
    v2_push(&tab[CLM_T_STR], &n[CLM_T_STR], &cap[CLM_T_STR], "x\0y", 4);
    v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], outs, sizeof outs);
    v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], dict, sizeof dict);
    v2_push(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], code, sizeof code);
    v2_push(&tab[CLM_T_YES], &n[CLM_T_YES], &cap[CLM_T_YES], index, sizeof index);
    clarus_clm m;
    size_t size;
    uint8_t *b = v2_finish(tab, n, format, &size);
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    for (unsigned i = 0; i < 3; i++) {
        int32_t feat[CLARUS_CLM_POS_MAX] = { i == 2, i == 1 }, result = -1;
        uint32_t entry = UINT32_MAX;
        CHECK_EQ(clarus_clm_int(&m, 1, feat, &result, &entry), CLARUS_E_OK);
        CHECK_EQ(entry, i == 0 ? 0u : 14u + i);
        CHECK_EQ(result, (int32_t)entry);
    }
    check_time_codes(b, size);
    TB_HDR(b)->format = CLARUS_CLM_FORMAT_PAGES | CLARUS_CLM_TIME16;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    TB_HDR(b)->format = CLARUS_CLM_FORMAT_PAGES | CLARUS_CLM_GUARD_INDEX;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    free(b);
}

/* Hand-encode the boundary cases independently of the compiler and
   the family loader. Group 1 begins at pair 512 and reuses ID zero. */
static void test_answers(void)
{
    enum { PAIRS = 516, WORDS = 2 * 33 + 3, VALUES = 6 + PAIRS };
    uint8_t *tab[CLM_T_N] = { NULL };
    uint32_t n[CLM_T_N] = { 0 }, cap[CLM_T_N] = { 0 };
    clm_use use = { .set = SET, .kind = 1 };
    clm_out out = { .type = CLM_O_ROWS_INT, .set = SET, .unit = CLM_U_INT, .c = PAIRS + 1 };
    clm_guard dict[32];
    int32_t feat[CLARUS_CLM_POS_MAX] = { 0 };
    clarus_clm m;
    size_t size;
    for (unsigned i = 0; i < 32; i++)
        dict[i] = (clm_guard){ 0, CLM_N_EQ, (int16_t)i };
    v2_push(&tab[CLM_T_USE], &n[CLM_T_USE], &cap[CLM_T_USE], &use, sizeof use);
    v2_push(&tab[CLM_T_STR], &n[CLM_T_STR], &cap[CLM_T_STR], "x\0y", 4);
    v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &out, sizeof out);
    v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], dict, sizeof dict);

    uint8_t *code = tab[CLM_T_NODE] = malloc(3 * PAIRS + 1);
    n[CLM_T_BITS] = VALUES * 2;
    tab[CLM_T_BITS] = calloc(VALUES, 2);
    const uint32_t offsets[] = { 6, 6 + 512, VALUES };
    memcpy(tab[CLM_T_BITS], offsets, sizeof offsets);
    unsigned at = 0;
    for (unsigned i = 0; i < PAIRS; i++) {
        unsigned id = i % 512;
        code[at++] = i == 123 ? 225 : i == 124 ? 226 : i == 380 ? 227 : i == 512 ? 228 : 224;
        if (id < 124)
            code[at++] = (uint8_t)id;
        else {
            code[at++] = (uint8_t)(124 + (id - 124) / 256);
            code[at++] = (uint8_t)(id - 124);
        }
        int16_t v = (int16_t)((int)i - 260);
        memcpy(tab[CLM_T_BITS] + 12 + i * 2, &v, 2);
    }
    code[at++] = 2;
    n[CLM_T_NODE] = at;
    n[CLM_T_YES] = WORDS * 4;
    tab[CLM_T_YES] = calloc(WORDS, 4);
    CHECK(clarus_clm_row_index(CLARUS_CLM_FORMAT_ANSWERS, code, at, tab[CLM_T_YES], WORDS));
    uint8_t *b = v2_finish(tab, n, CLARUS_CLM_FORMAT_ANSWERS, &size);
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    const int32_t values[] = { -260, -137, -136, 120, 252, 254 };
    const uint32_t entries[] = { 0, 123, 124, 380, 512, 516 };
    for (int i = 0; i < 6; i++) {
        int32_t result = -1;
        uint32_t entry = UINT32_MAX;
        feat[0] = i;
        CHECK_EQ(clarus_clm_int(&m, 0, feat, &result, &entry), CLARUS_E_OK);
        CHECK_EQ(result, values[i]);
        CHECK_EQ(entry, entries[i]);
    }
    uint32_t *dir = TB_TAB(b, CLM_T_BITS, uint32_t);
    for (unsigned i = 0; i < 3; i++) {
        dir[i] ^= 2;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        dir[i] ^= 2;
    }
    code = TB_TAB(b, CLM_T_NODE, uint8_t);
    code[at - 1] = 4;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    code[at - 1] = 124;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    free(b);

    clm_answers a;
    uint8_t data[12], token[2];
    CHECK(!clarus_clm_answers_begin(&a, 1025, data, 2));
    CHECK(clarus_clm_answers_begin(&a, 6, data, 3));
    CHECK(!clarus_clm_intern(&a, 0, 32768, token, 1));
    CHECK(!clarus_clm_intern(&a, 0, -32769, token, 1));
    CHECK(!clarus_clm_intern(&a, 0, 7, token, 0));
    CHECK_EQ(clarus_clm_intern(&a, 0, 7, token, 1), 1u);
    CHECK_EQ(token[0], 0);
    CHECK_EQ(clarus_clm_intern(&a, 1, 2055, token, 1), 1u);
    CHECK_EQ(token[0], 1);
    CHECK_EQ(clarus_clm_intern(&a, 2, 7, token, 1), 1u);
    CHECK_EQ(token[0], 0);
    CHECK(!clarus_clm_intern(&a, 3, -7, token, 1));
    CHECK(!clarus_clm_intern(&a, 6, 7, token, 1));
}

/* Each pair tests the next input. Exercise mapped features, all
   three escapes, a multi-byte bound and both dictionary endpoints. */
static void test_dense(uint32_t format)
{
    bool slim = clm_slim_format(format);
    uint8_t *tab[CLM_T_N] = { NULL };
    uint32_t n[CLM_T_N] = { 0 }, cap[CLM_T_N] = { 0 };
    clm_use use[2] = { { .set = SET, .kind = 1 }, { .set = SET, .kind = 1, .pos = 1, .name = 2 } };
    clm_out out = { .type = CLM_O_ROWS_INT, .set = SET, .unit = CLM_U_INT, .c = 9 };
    uint8_t map[24] = { [0] = 1, [14] = 1, [16] = 1 };
    const uint8_t code[] = {
        128, 0, 0,       /* feature 1 in {0} */
        135, 1, 1, 1,    /* feature 1 in {1} */
        142, 6, 2,       /* feature 1 below 3 */
        143, 0, 128, 1, 3,  /* feature 0 below 64 */
        144, 8, 4,       /* feature 1 equals 4 */
        151, 1, 10, 5,   /* feature 1 equals 5 */
        152, 6, 255, 7, 8
    };
    uint32_t masks[] = { 1, 0, 2, 0 };
    uint32_t dir[] = { 4, 13 };
    int16_t values[] = { -11, -12, -13, -14, -15, -16, -17, -18, -19, 0 };
    clm_guard dict[104];
    if (clm_shared_checks(format)) {
        const uint8_t checks[] = {
            4,
            0, 2, 0, 1, 128, 1, 127, 0, 1, /* x=64, y=65535 */
            3, 5, 0, 1,                     /* same keys, literal values at byte 5 */
            1, 128, 1, 254, 255, 7, 4, 3,   /* same keys, x=64, y=-64 */
            2, 2, 1, 0, 17, 16, 9           /* reverse the keys, reuse the first values */
        };
        v2_push(&tab[CLM_T_CHECK], &n[CLM_T_CHECK], &cap[CLM_T_CHECK], checks, sizeof checks);
    }
    if (clm_offset16(format)) {
        /* Nine records, including an empty one and a final offset
           that uses all sixteen bits. */
        const uint16_t offsets[] = { 0, 0, 1, 2, 3, 4, 5, 6, 65534, 65535 };
        v2_push(&tab[CLM_T_RECOFF], &n[CLM_T_RECOFF], &cap[CLM_T_RECOFF], offsets, sizeof offsets);
        n[CLM_T_RECVAL] = 2 * UINT16_MAX;
        tab[CLM_T_RECVAL] = calloc(1, n[CLM_T_RECVAL]);
        if (!tab[CLM_T_RECVAL])
            abort();
        ((int16_t *)(void *)tab[CLM_T_RECVAL])[65534] = -301;
        out.type = CLM_O_ROWS_REC;
        for (int i = 0; i < 9; i++)
            values[i] = (int16_t)i;
    }
    for (unsigned i = 0; i < 104; i++)
        dict[i] = (clm_guard){ 1, CLM_N_EQ, i ? 7 : 6 };
    v2_push(&tab[CLM_T_USE], &n[CLM_T_USE], &cap[CLM_T_USE], use, sizeof use);
    v2_push(&tab[CLM_T_STR], &n[CLM_T_STR], &cap[CLM_T_STR], "x\0y", 4);
    v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &out, sizeof out);
    if (clm_sound_format(format)) {
        uint8_t slots[64], sets[] = { 0x55, 1 };  /* 10101, 01010, six padding bits */
        memset(slots, 255, sizeof slots);
        slots[0] = 4;
        slots[1] = 1;
        slots[32] = 0;
        slots[63] = 2;
        slots[59] = 3;
        v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], slots, sizeof slots);
        v2_push(&tab[CLM_T_SET], &n[CLM_T_SET], &cap[CLM_T_SET], sets, sizeof sets);
    } else if (slim) {
        uint8_t high[32], sets[12] = { 1, 0, 0, 0, 1, 128, 2 };
        memset(high, 255, sizeof high);
        for (unsigned j = 0; j < 15; j++)
            high[j] = (uint8_t)(32 + j);
        high[31] = 47;
        v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], high, sizeof high);
        v2_push(&tab[CLM_T_SET], &n[CLM_T_SET], &cap[CLM_T_SET], sets, sizeof sets);
    } else {
        v2_push(&tab[CLM_T_SET], &n[CLM_T_SET], &cap[CLM_T_SET], masks, sizeof masks);
    }
    v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], map, sizeof map);
    v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], dict, sizeof dict);
    v2_push(&tab[CLM_T_BITS], &n[CLM_T_BITS], &cap[CLM_T_BITS], dir, sizeof dir);
    v2_push(&tab[CLM_T_BITS], &n[CLM_T_BITS], &cap[CLM_T_BITS], values, sizeof values);
    if (clm_bit_rows(format)) {
        /* Same comparisons as code above. Deliberately hand-encoded,
           including literal features that cross word boundaries. */
        const uint8_t packed[] = {
            17,0,0,0, 125,0,0,0, 36,0,0,0,
            0,0,0,0, 127,0,4,0,
            0x55,0x55,0,
            0,0xc0,0x41,0x10,0x70,0x30,0xf0,0,0x08,0,0x41,0x5c,0x14,0x01,0xcc,0x1f,
            0x10,0x32,0x54,0x76,0x08, 0,0,0,0
        };
        const uint32_t index[] = { 1u << CLM_SKIP_SHIFT, 0 };
        uint8_t unaligned[sizeof index + 1];
        CHECK(clarus_clm_row_index(format, packed, sizeof packed, unaligned + 1, 2));
        CHECK(memcmp(unaligned + 1, index, sizeof index) == 0);
        v2_push(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], packed, sizeof packed);
        v2_push(&tab[CLM_T_YES], &n[CLM_T_YES], &cap[CLM_T_YES], index, sizeof index);
    } else {
        v2_push(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], code, sizeof code);
        n[CLM_T_YES] = 12;
        tab[CLM_T_YES] = calloc(3, 4);
        CHECK(clarus_clm_row_index(format, code, sizeof code, tab[CLM_T_YES], 3));
    }
    size_t size;
    clarus_clm m;
    uint8_t *b = v2_finish(tab, n, format, &size);
    if (clm_sound_format(format))
        TB_HDR(b)->tab[CLM_T_SET].n = (5u << CLM_SET_SHIFT) | 2u;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    for (int i = 0; i < 9; i++) {
        int32_t feat[CLARUS_CLM_POS_MAX] = { i + 60, i }, result = 0;
        uint32_t entry = 20;
        if (clm_offset16(format)) {
            int width = -1;
            const int16_t *rec = clarus_clm_record(&m, 0, feat, &width, &entry);
            CHECK(rec != NULL);
            CHECK_EQ(width, i == 0 ? 0 : i == 7 ? 65528 : 1);
            if (i == 8 && rec)
                CHECK_EQ(rec[0], -301);
        } else {
            CHECK_EQ(clarus_clm_int(&m, 0, feat, &result, &entry), CLARUS_E_OK);
            CHECK_EQ(result, values[i]);
        }
        CHECK_EQ(entry, (uint32_t)i);
    }
    if (clm_shared_checks(format)) {
        uint8_t *checks = TB_TAB(b, CLM_T_CHECK, uint8_t);
        uint32_t total = 0;
        CHECK_EQ(clarus_clm_selfcheck(&m, &total), 0);
        CHECK_EQ(total, 4u);
        checks[12] = 2;
        CHECK_EQ(clarus_clm_selfcheck(&m, &total), 1);
        checks[12] = 0;
        const uint8_t bad[][2] = {
            { 1, 1 },   /* no keys yet */
            { 2, 80 },  /* truncated key list */
            { 11, 0 },  /* current vector */
            { 11, 1 },  /* past the end of the earlier bytes */
            { 11, 11 }, /* before the start */
            { 12, 18 }  /* record out of range */
        };
        for (size_t j = 0; j < sizeof bad / sizeof bad[0]; j++) {
            uint8_t *p = checks + bad[j][0], saved = *p;
            *p = bad[j][1];
            CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
            *p = saved;
        }
    }
    if (clm_sound_format(format)) {
        clm_hdr *h = TB_HDR(b);
        uint8_t *slots = TB_TAB(b, CLM_T_INT, uint8_t);
        uint8_t *sets = TB_TAB(b, CLM_T_SET, uint8_t);
        const int32_t extra[] = { 32, 65535, -2, -1, 59, 63, 65534, 65536, INT32_MIN, INT32_MAX };
        for (unsigned i = 0; i < sizeof extra / sizeof extra[0]; i++) {
            CHECK_EQ(clm_set_member(h, 0, extra[i]), i < 2);
            CHECK_EQ(clm_set_member(h, 1, extra[i]), i == 2);
        }
        const uint8_t bad[] = { 0, 5, 255 }; /* alias, past last slot, missing */
        for (unsigned j = 0; j < sizeof bad; j++) {
            slots[63] = bad[j];
            CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        }
        slots[63] = 2;
        sets[1] |= 4;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        sets[1] &= 3;
        uint32_t saved = h->tab[CLM_T_SET].n;
        const uint32_t shape[] = { 2, 5u << CLM_SET_SHIFT, (5u << CLM_SET_SHIFT) | 1u, UINT32_MAX };
        for (unsigned j = 0; j < sizeof shape / sizeof shape[0]; j++) {
            h->tab[CLM_T_SET].n = shape[j];
            CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        }
        h->tab[CLM_T_SET].n = saved;
        uint8_t *ids = TB_TAB(b, CLM_T_NODE, uint8_t);
        /* Width bits must never extend the range of set IDs. */
        unsigned at = clm_bit_rows(format) ? 25u : 5u;
        uint8_t saved_id = ids[at];
        ids[at] = clm_bit_rows(format) ? 0x81 : 2;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        ids[at] = saved_id;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    }
    if (clm_bit_rows(format)) {
        /* Opcode 255 uses the last dictionary entry. A valid comparison
           still has to read a declared feature of this output. */
        clm_guard *last = TB_TAB(b, CLM_T_INT, clm_guard) + TB_HDR(b)->tab[CLM_T_INT].n - 1;
        last->feat = 255;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        last->feat = 1;
        last->op = CLM_N_IN;
        last->arg = 2;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        *last = dict[CLM_DENSE_COUNT - 1];
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
        uint8_t *packed = TB_TAB(b, CLM_T_NODE, uint8_t);
        const uint8_t bad[][2] = {
            { 0, 1 }, { 4, 1 }, { 8, 1 },   /* stream lengths */
            { 12, 1 }, { 18, 8 }, { 19, 1 }, /* group bias, width, reserved */
            { 20, 1 }, { 22, 128 }, { 38, 128 }, /* shape and guard padding */
            { 39, 15 }, { 43, 16 }, { 44, 1 }, { 47, 1 } /* ID and zero tail */
        };
        for (size_t j = 0; j < sizeof bad / sizeof bad[0]; j++) {
            packed[bad[j][0]] ^= bad[j][1];
            CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
            packed[bad[j][0]] ^= bad[j][1];
        }
        TB_HDR(b)->format = format ^ CLARUS_CLM_GUARD_INDEX;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        TB_HDR(b)->format = CLARUS_CLM_FORMAT_PAGE_CHECKS | CLARUS_CLM_GUARD_INDEX | CLARUS_CLM_BIT_ROWS;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        TB_HDR(b)->format = format;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    }
    if (clm_offset16(format)) {
        uint16_t *offsets = TB_TAB(b, CLM_T_RECOFF, uint16_t);
        offsets[8] = 5;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        offsets[8] = 65534;
        offsets[9] = 65534;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        free(b);
        return;
    }
    uint8_t *ints = TB_TAB(b, CLM_T_INT, uint8_t);
    if (slim) {
        const int32_t extra[] = { 32, 65535, 33, 47, 55, 59, -1, -2, 65534, 65536, INT32_MIN, INT32_MAX };
        for (unsigned i = 0; i < sizeof extra / sizeof extra[0]; i++) {
            int32_t feat[CLARUS_CLM_POS_MAX] = { 64, extra[i] }, result = 0;
            uint32_t entry = 20;
            CHECK_EQ(clarus_clm_int(&m, 0, feat, &result, &entry), CLARUS_E_OK);
            CHECK_EQ(entry, i < 2 ? 0u : extra[i] < 3 ? 2u : 8u);
        }
        ints[31] = 46;  /* alias */
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        ints[31] = 48;  /* beyond the mask */
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        ints[31] = 47;
        ints += 32;
    }
    ints[0] = 2;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    ints[0] = 1;
    ints[25] = CLM_N_SHORT;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    ints[25] = CLM_N_EQ;
    TB_HDR(b)->tab[CLM_T_INT].n--;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    free(b);
}

/* Exercise the shared encoder independently of the family filter. The
   first group ends with a guard and includes ten-bit answer IDs. The
   last group needs no bits for any of its answers. */
static void test_bit_groups(void)
{
    static const struct {
        uint8_t tag, feat;
        uint32_t value, width;
    } codes[] = {
        { 128, 0, 63, 14 }, { 135, 127, 127, 23 }, { 128, 0, 254, 16 },
        { 128, 0, 255, 24 }, { 135, 77, 32767, 31 }, { 136, 0, 511, 17 },
        { 136, 0, 512, 25 }, { 143, 125, 131071, 32 }, { 151, 92, 127, 21 },
        { 255, 0, 0, 7 }
    };
    clm_bit_writer w;
    clm_bit_header h = { .count = 1027, .answer_bits = 1023 * 10 };
    uint8_t buffer[1600], *code = buffer + 1;
    for (size_t k = 0; k < sizeof codes / sizeof codes[0]; k++) {
        h.guard_bits = codes[k].width + 16u;
        uint32_t size = clarus_clm_bit_size(&h);
        CHECK(size < sizeof buffer);
        CHECK(!clarus_clm_bit_begin(&w, code, size - 1, h, NULL));
        CHECK(clarus_clm_bit_begin(&w, code, size, h, NULL));
        for (uint32_t i = 0; i < 1023; i++)
            CHECK(clarus_clm_bit_put(&w, 0, 0, i));
        CHECK(clarus_clm_bit_put(&w, codes[k].tag, codes[k].feat, codes[k].value));
        CHECK(clarus_clm_bit_put(&w, 0, 0, 0));
        CHECK(clarus_clm_bit_put(&w, 128, 0, 128));
        CHECK(clarus_clm_bit_put(&w, 0, 0, 0));
        CHECK(!clarus_clm_bit_put(&w, 0, 0, 0));
        CHECK_EQ(code[18], 10);
        CHECK_EQ(code[26], 0);
        CHECK_EQ(code[24], codes[k].value == 127 && codes[k].tag == 135 ? 128 : 127);
        uint32_t pos = 0;
        uint8_t tag;
        uint16_t feat;
        int32_t arg;
        CHECK(clarus_clm_bit_token(0, code, size, 1022, 1022, &pos, &tag, &feat, &arg));
        CHECK_EQ(arg, 1022);
        CHECK(clarus_clm_bit_token(0, code, size, 1023, 1023, &pos, &tag, &feat, &arg));
        CHECK_EQ(tag, codes[k].tag);
        CHECK_EQ(feat, codes[k].feat);
        CHECK_EQ(arg, tag < 136 ? (int32_t)codes[k].value : clm_zz_decode(codes[k].value));
        CHECK_EQ(pos, codes[k].width);
        CHECK(clarus_clm_bit_token(0, code, size, 1025, 1024, &pos, &tag, &feat, &arg));
        CHECK_EQ(arg, 128);
        CHECK_EQ(pos, h.guard_bits);
        CHECK(clarus_clm_bit_token(0, code, size, 1026, 1024, &pos, &tag, &feat, &arg));
        CHECK_EQ(arg, 0);
        CHECK(!clarus_clm_bit_token(0, code, size, 1027, 1025, &pos, &tag, &feat, &arg));
    }
    CHECK(clarus_clm_bit_begin(&w, NULL, 0, h, NULL));
    CHECK(!clarus_clm_bit_put(&w, 0, 0, 1024));
    CHECK(!clarus_clm_bit_put(&w, 128, 0, 32768));
    CHECK(!clarus_clm_bit_put(&w, 136, 0, 131072));
    CHECK(!clarus_clm_bit_put(&w, 144, 0, 128));
    CHECK(!clarus_clm_bit_put(&w, 151, 128, 1));
}

/* Vary the starting bit of a full 32-bit guard by preceding it with
   seven-bit guards. The last field shares its word with the answers. */
static void test_guard_alignment(void)
{
    for (unsigned n = 0; n < 8; n++) {
        clm_bit_header h = { .count = n + 3, .guard_bits = 7 * n + 32, .answer_bits = 2 };
        uint32_t len = clarus_clm_bit_size(&h);
        uint8_t buffer[64], *code = buffer + 1;
        clm_bit_writer w;
        CHECK(len + 2 <= sizeof buffer);
        memset(buffer, 0xA5, sizeof buffer);
        CHECK(clarus_clm_bit_begin(&w, code, len, h, NULL));
        for (unsigned i = 0; i < n; i++)
            CHECK(clarus_clm_bit_put(&w, 255, 0, 0));
        CHECK(clarus_clm_bit_put(&w, 143, 127, 131071));
        CHECK(clarus_clm_bit_put(&w, 0, 0, 1));
        CHECK(clarus_clm_bit_put(&w, 0, 0, 0));

        uint32_t pos = 7 * n;
        uint8_t tag;
        uint16_t feat;
        int32_t arg;
        CHECK(clarus_clm_bit_token(0, code, len, n, 0, &pos, &tag, &feat, &arg));
        CHECK_EQ(tag, 143);
        CHECK_EQ(feat, 127);
        CHECK_EQ(arg, -65536);
        CHECK_EQ(pos, h.guard_bits);
        CHECK(clarus_clm_bit_token(0, code, len, n + 1, 0, &pos, &tag, &feat, &arg));
        CHECK_EQ(arg, 1);
        CHECK(clarus_clm_bit_token(0, code, len, n + 2, 1, &pos, &tag, &feat, &arg));
        CHECK_EQ(arg, 0);
        for (unsigned i = 1; i <= 4; i++)
            CHECK_EQ(code[len - i], 0);
        CHECK_EQ(buffer[0], 0xA5);
        CHECK_EQ(code[len], 0xA5);
    }
}

/* The compiler sees one token at a time. The loader receives columns.
   Reuse a mask from the preceding group, define another and end with
   a partial shape word. Exercise both ways of storing answers. */
static void test_bit_columns(bool packed)
{
    enum { N = CLM_ANSWER_GROUP + 35 };
    const uint8_t ops[] = { 128, 143, 127, 135, 97, 128 };
    const uint8_t masks[] = { 127, 128, 1, 127 }, below[] = { 255, 255, 7 };
    const uint8_t *args[] = { masks, below, NULL };
    const uint32_t sizes[] = { sizeof masks, sizeof below, 0 };
    clm_guard_columns guards = {
        .ops = ops, .args = args, .sizes = sizes, .remaining = 4, .nops = sizeof ops,
        .next_set = CLM_HOT_SETS
    };
    uint8_t shape[(N + 7) / 8] = { 0 }, literals[N];
    static uint8_t expected[N], code[N], pool[N], reference[N];
    clm_bit_header h = { .count = N };
    clm_bit_writer w;
    static clm_values v;
    static clm_answers a;
    uint32_t len = 0, words = 0, n = 0;
    for (unsigned pass = 0; pass < 2; pass++) {
        CHECK(clarus_clm_bit_begin(&w, pass ? expected : NULL, len, h, NULL));
        if (packed)
            CHECK(clarus_clm_values_begin(&w, &v, pass ? reference : NULL, words));
        n = 0;
        unsigned id = 0;
        for (unsigned i = 0; i < N; i++) {
            if (i == 1) {
                CHECK(clarus_clm_bit_put(&w, 128, 0, 127));
            } else if (i == CLM_ANSWER_GROUP - 2) {
                CHECK(clarus_clm_bit_put(&w, 143, 127, 131071));
            } else if (i == CLM_ANSWER_GROUP) {
                CHECK(clarus_clm_bit_put(&w, 135, 97, 127));
                id = 0;
            } else if (i == N - 2) {
                CHECK(clarus_clm_bit_put(&w, 128, 0, 128));
            } else {
                literals[n++] = (uint8_t)(id++ % 17);
                shape[i / 8] |= (uint8_t)(128u >> (i % 8));
                CHECK(clarus_clm_bit_put(&w, 0, 0, literals[n - 1]));
            }
        }
        h.guard_bits = w.gp;
        h.answer_bits = w.ap;
        len = clarus_clm_bit_size(&h);
        /* Four pad bytes for packed values, or three offsets and
           seventeen halfwords per group for the plain pool. */
        words = packed ? (v.used + 7u) / 4u : 3 + 17;
        if (len > sizeof code || words > sizeof pool / 4u) {
            CHECK(false);
            return;
        }
    }

    CHECK(clarus_clm_bit_begin(&w, code, len, h, NULL));
    if (packed)
        CHECK(clarus_clm_values_begin(&w, &v, pool, words));
    else
        CHECK(clarus_clm_answers_begin(&a, N, pool, words));
    CHECK(clarus_clm_bit_columns(&w, packed ? NULL : &a, shape, literals, n, &guards));
    CHECK(!guards.nops && !guards.remaining && guards.next_set == 129);
    CHECK(memcmp(guards.at, sizes, sizeof sizes) == 0);
    CHECK(memcmp(code, expected, len) == 0);
    if (packed)
        CHECK(memcmp(pool, reference, words * 4) == 0);
    else
        CHECK(a.groups == 2 && a.used == a.limit);
}

/* One common value needs zero primary bits. Place exceptions on both
   sides of a word and a block boundary, including the final default.
   The same six exceptions can use literal deltas or a small table. */
static void test_sparse_answers(bool literal, bool prefix)
{
    enum { PAIRS = 128, COUNT = 2 * PAIRS + 1 };
    const uint32_t format = CLARUS_CLM_FORMAT_CHECKS | CLARUS_CLM_GUARD_INDEX |
                            CLARUS_CLM_BIT_ROWS | CLARUS_CLM_VALUES | (prefix ? CLARUS_CLM_PREFIX : 0);
    uint8_t *tab[CLM_T_N] = { NULL };
    uint32_t n[CLM_T_N] = { 0 }, cap[CLM_T_N] = { 0 };
    clm_use use = { .set = SET, .kind = 1 };
    clm_out out = { .type = CLM_O_ROWS_INT, .set = SET, .unit = CLM_U_INT, .c = PAIRS + 1 };
    uint8_t map[32 + 24] = { 0 };
    memset(map, 255, 32);
    clm_guard dict[104];
    for (unsigned i = 0; i < 104; i++)
        dict[i] = (clm_guard){ 0, CLM_N_EQ, (uint16_t)(i < 6 ? i : 0) };
    v2_push(&tab[CLM_T_USE], &n[CLM_T_USE], &cap[CLM_T_USE], &use, sizeof use);
    v2_push(&tab[CLM_T_STR], &n[CLM_T_STR], &cap[CLM_T_STR], "x", 2);
    v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], &out, sizeof out);
    v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], map, sizeof map);
    v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], dict, sizeof dict);
    const unsigned entries[] = { 0, 31, 32, 63, 64, 127, 128 };
    const uint16_t delta[] = { 0, 1, 32768, 65535, 1, 32768, 65535 };
    clm_codes book;
    uint8_t code[20 + sizeof book.decode + 33 + 112 + 4] = { 0 };
    unsigned extra = clm_prefix_bytes(format);
    uint32_t bytes = 20 + extra + 33 + 112 + 4;
    if (prefix) {
        uint8_t lengths[CLM_CODE_BYTES];
        memset(lengths, 0x88, sizeof lengths);
        memset(lengths, 0x77, 24);
        CHECK(clarus_clm_codes(&book, lengths));
        memcpy(code + 20, book.decode, sizeof book.decode);
    }
    code[0] = 1;
    code[1] = 1;
    code[4] = 128;
    code[5] = 3;
    code[16] = 127;
    code[19] = literal ? 16 : 2;
    memset(code + 20 + extra, 0x55, 32);
    for (unsigned i = 0; i < PAIRS; i++) {
        unsigned tag = 24;
        for (unsigned j = 1; j <= 5; j++)
            if (i == entries[j])
                tag += j;
        if (prefix)
            tag = book.prefix[tag - 24];
        unsigned at = 53 + extra + i * 7 / 8;
        unsigned bits = tag << (i * 7 % 8);
        code[at] |= (uint8_t)bits;
        code[at + 1] |= (uint8_t)(bits >> 8);
    }
    uint8_t pool[64] = { 8,0,0,0, 0,0,0,0, 0,128,0,0, 1,0,16,3 };
    unsigned length = literal ? 64 : 60;
    pool[4] = (uint8_t)(length - 4);
    pool[12] = literal ? 1 : 4;
    unsigned masks = literal ? 18 : 24;
    if (!literal)
        memcpy(pool + 16, delta, 8);
    pool[masks + 5] = 128;
    pool[masks + 6] = 1;
    pool[masks + 9] = 128;
    pool[masks + 10] = 3;
    pool[masks + 12] = 1;
    pool[masks + 19] = 128;
    pool[masks + 20] = 5;
    pool[masks + 22] = 1;
    if (literal)
        memcpy(pool + masks + 30, delta + 1, 12);
    else {
        pool[masks + 30] = 0x24;
        pool[masks + 31] = 0x09;
    }
    v2_push(&tab[CLM_T_BITS], &n[CLM_T_BITS], &cap[CLM_T_BITS], pool, length);
    v2_push(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], code, bytes);
    uint32_t words = clm_row_words(format, COUNT);
    n[CLM_T_YES] = words * 4;
    tab[CLM_T_YES] = calloc(words, 4);
    CHECK(clarus_clm_row_index(format, code, bytes, tab[CLM_T_YES], words));
    size_t size;
    clarus_clm m;
    uint8_t *b = v2_finish(tab, n, format, &size);
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    for (unsigned i = 0; i <= 6; i++) {
        int32_t feat[CLARUS_CLM_POS_MAX] = { (int32_t)i }, result = -1;
        uint32_t entry = UINT32_MAX;
        CHECK_EQ(clarus_clm_int(&m, 0, feat, &result, &entry), CLARUS_E_OK);
        CHECK_EQ(entry, entries[i]);
        CHECK_EQ(result, INT16_MIN + (int32_t)delta[i]);
    }
    if (prefix) {
        /* Only six codes occur. Reject damage to an unused entry too. */
        uint8_t *cells = TB_TAB(b, CLM_T_NODE, uint8_t) + 20;
        cells[2 * 255] ^= 128;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        cells[2 * 255] ^= 128;
    }
    uint8_t *values = TB_TAB(b, CLM_T_BITS, uint8_t);
    /* The largest delta is 65535. Raising the base from -32768
       by one makes that result exceed the signed answer range. */
    values[8] = 1;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    values[8] = 0;
    const unsigned bad[] = { 0, 4, 10, 12, 14, 15, masks, masks + 10, masks + 20, masks + 23, length - 1 };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        values[bad[i]] ^= 128;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        values[bad[i]] ^= 128;
    }
    if (!literal) {
        values[masks + 30] |= 3; /* beyond the last table index */
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        values[masks + 30] = 0x24;
        values[masks + 31] |= 128;
        CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
        values[masks + 31] = 0x09;
    }
    TB_HDR(b)->format = format ^ CLARUS_CLM_BIT_ROWS;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    TB_HDR(b)->format = format;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    free(b);
}

/* A numeric result and two record results share one group of two-bit
   deltas. Only the first output may return a negative value. */
static void test_output_bounds(void)
{
    const uint32_t format = CLARUS_CLM_FORMAT_CHECKS | CLARUS_CLM_GUARD_INDEX |
                            CLARUS_CLM_BIT_ROWS | CLARUS_CLM_VALUES;
    uint8_t *tab[CLM_T_N] = { NULL };
    uint32_t n[CLM_T_N] = { 0 }, cap[CLM_T_N] = { 0 };
    clm_use use = { .set = SET, .kind = 1 };
    const clm_out outs[] = {
        { .type = CLM_O_ROWS_INT, .set = SET, .unit = CLM_U_INT, .c = 1 },
        { .type = CLM_O_ROWS_REC, .set = SET, .unit = CLM_U_INT, .a = 1u << 24, .b = 1, .c = 1 },
        { .type = CLM_O_ROWS_REC, .set = SET, .unit = CLM_U_INT, .a = 2u << 24, .b = 2, .c = 1 }
    };
    uint8_t map[32 + CLM_MAP_BYTES] = { 0 };
    memset(map, 255, 32);
    clm_guard dict[CLM_DENSE_COUNT];
    for (unsigned i = 0; i < CLM_DENSE_COUNT; i++)
        dict[i] = (clm_guard){ 0, CLM_N_EQ, 0 };
    const uint16_t offsets[] = { 0, 1, 2, 2, 2 };
    const int16_t records[] = { 13, -17 };
    const uint8_t pool[] = { 8,0,0,0, 16,0,0,0, 255,255,0,0, 0,0,2,0, 0,0,0,0 };
    const uint8_t code[] = {
        3,0,0,0, 0,0,0,0, 6,0,0,0,
        0,0,0,0, 127,0,2,0,
        0, 0x24, 0,0,0,0
    };
    const uint32_t index[] = { 1u << CLM_SKIP_SHIFT, 0 };
    v2_push(&tab[CLM_T_USE], &n[CLM_T_USE], &cap[CLM_T_USE], &use, sizeof use);
    v2_push(&tab[CLM_T_STR], &n[CLM_T_STR], &cap[CLM_T_STR], "x", 2);
    v2_push(&tab[CLM_T_OUT], &n[CLM_T_OUT], &cap[CLM_T_OUT], outs, sizeof outs);
    v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], map, sizeof map);
    v2_push(&tab[CLM_T_INT], &n[CLM_T_INT], &cap[CLM_T_INT], dict, sizeof dict);
    v2_push(&tab[CLM_T_BITS], &n[CLM_T_BITS], &cap[CLM_T_BITS], pool, sizeof pool);
    v2_push(&tab[CLM_T_RECOFF], &n[CLM_T_RECOFF], &cap[CLM_T_RECOFF], offsets, sizeof offsets);
    v2_push(&tab[CLM_T_RECVAL], &n[CLM_T_RECVAL], &cap[CLM_T_RECVAL], records, sizeof records);
    v2_push(&tab[CLM_T_NODE], &n[CLM_T_NODE], &cap[CLM_T_NODE], code, sizeof code);
    v2_push(&tab[CLM_T_YES], &n[CLM_T_YES], &cap[CLM_T_YES], index, sizeof index);
    size_t size;
    clarus_clm m;
    uint8_t *b = v2_finish(tab, n, format, &size);
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    int32_t feat[CLARUS_CLM_POS_MAX] = { 0 }, value = 0;
    CHECK_EQ(clarus_clm_int(&m, 0, feat, &value, NULL), CLARUS_E_OK);
    CHECK_EQ(value, -1);
    for (int i = 1; i <= 2; i++) {
        int width = 0;
        const int16_t *rec = clarus_clm_record(&m, i, feat, &width, NULL);
        CHECK(rec && width == 1 && *rec == records[i - 1]);
    }
    uint8_t *ids = TB_TAB(b, CLM_T_NODE, uint8_t) + 21;
    *ids = 0x20; /* second output returns -1 */
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    *ids = 0x24;
    TB_TAB(b, CLM_T_BITS, int16_t)[4] = 0; /* all four possible IDs fit */
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    TB_HDR(b)->tab[CLM_T_RECOFF].n = 3;    /* only records 0 and 1 remain */
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_DATA);
    *ids = 0x14;
    CHECK_EQ(clarus_clm_open(&m, b, size, NULL, NULL), CLARUS_E_OK);
    free(b);
}

/* Two blocks build a depth of 30. A long run of answers then
   closes the first output and crosses several output boundaries.
   A guard in position 95 carries over to the partial final block. */
static void test_index_runs(void)
{
    uint32_t format = CLARUS_CLM_FORMAT_CHECKS | CLARUS_CLM_GUARD_INDEX | CLARUS_CLM_BIT_ROWS;
    clm_bit_header h = { .count = 99, .guard_bits = 33 * 7 };
    uint8_t bytes[96], index[21], *code = bytes + 1;
    uint32_t size = clarus_clm_bit_size(&h);
    clm_bit_writer w;
    CHECK(size < sizeof bytes);
    CHECK(clarus_clm_bit_begin(&w, code, size, h, NULL));
    for (unsigned i = 0; i < h.count; i++) {
        bool guard = (i < 34 && i != 15 && i != 32) || i == 95;
        CHECK(clarus_clm_bit_put(&w, guard ? CLM_DENSE_BASE : 0, 0, 0));
    }
    const uint32_t expected[] = {
        (14u << CLM_MIN_SHIFT) | (2u << CLM_SKIP_SHIFT),
        112u | (15u << CLM_DEPTH_SHIFT) | (29u << CLM_MIN_SHIFT) | (1u << CLM_SKIP_SHIFT),
        224u | (30u << CLM_DEPTH_SHIFT) | (2u << CLM_SKIP_SHIFT),
        231u | (1u << CLM_DEPTH_SHIFT) | (1u << CLM_SKIP_SHIFT),
        0
    };
    memset(index, 0xFF, sizeof index);
    CHECK(clarus_clm_row_index(format, code, size, index + 1, 5));
    CHECK_EQ(index[0], 0xFF);
    CHECK(memcmp(index + 1, expected, sizeof expected) == 0);
    CHECK(!clarus_clm_row_index(format, code, size, index + 1, 4));
    CHECK(!clarus_clm_row_index(format & ~CLARUS_CLM_GUARD_INDEX, code, size, index + 1, 5));
    /* Moving the last guard to the end leaves it open. */
    w.shape[95 / 8] &= 0x7Fu;
    w.shape[98 / 8] |= 4u;
    CHECK(!clarus_clm_row_index(format, code, size, index + 1, 5));
}

static void test_guard_prefixes(void)
{
    /* 48 seven-bit codes and 160 eight-bit codes fill one byte.
       Reversing the canonical codes makes the first two 0 and 64. */
    clm_codes book;
    uint8_t lengths[CLM_CODE_BYTES] = { 0 }, recovered[CLM_CODE_BYTES];
    CHECK(!clarus_clm_codes(&book, lengths));
    lengths[0] = 0x11;
    lengths[1] = 1;
    CHECK(!clarus_clm_codes(&book, lengths));
    memset(lengths, 0x88, sizeof lengths);
    memset(lengths, 0x77, 24);
    CHECK(clarus_clm_codes(&book, lengths));
    CHECK_EQ(book.prefix[0], 0);
    CHECK_EQ(book.prefix[1], 64);
    CHECK_EQ(book.prefix[48], 6);  /* reverse the bits of 48 * 2 */
    CHECK_EQ(book.prefix[207], 255);
    CHECK(clarus_clm_lengths((const uint8_t *)book.decode, recovered));
    CHECK(memcmp(recovered, lengths, sizeof lengths) == 0);
    const uint16_t bad[] = { 255, 0, 0x3800, 0xffff };
    for (unsigned j = 0; j < sizeof bad / sizeof bad[0]; j++) {
        uint16_t old = book.decode[128];
        book.decode[128] = bad[j];
        CHECK(!clarus_clm_lengths((const uint8_t *)book.decode, NULL));
        book.decode[128] = old;
    }

    /* Every operand class, both literal and dictionary features,
       and a 32-bit instruction beginning in the middle of a byte. */
    static const struct {
        uint8_t tag, feat;
        uint32_t value, width;
    } codes[] = {
        { 152, 0, 0, 7 }, { 255, 0, 0, 8 },
        { 128, 0, 15, 12 }, { 135, 117, 63, 21 },
        { 128, 0, 127, 14 }, { 128, 0, 254, 14 },
        { 128, 0, 1023, 18 }, { 135, 96, 32767, 30 },
        { 136, 0, 30, 12 }, { 136, 0, 254, 15 },
        { 136, 0, 2046, 18 }, { 143, 125, 131071, 32 },
        { 144, 0, 62, 13 }, { 144, 0, 94, 12 }, { 151, 127, 3, 22 }
    };
    clm_bit_header h = { .count = 1 + sizeof codes / sizeof codes[0] };
    for (unsigned j = 0; j < h.count - 1; j++)
        h.guard_bits += codes[j].width;
    const uint32_t format = CLARUS_CLM_FORMAT_CHECKS | CLARUS_CLM_GUARD_INDEX |
                            CLARUS_CLM_BIT_ROWS | CLARUS_CLM_PREFIX;
    uint32_t size = clarus_clm_bit_size(&h) + clm_prefix_bytes(format);
    uint8_t buffer[650], *code = buffer + 1;
    clm_bit_writer w;
    CHECK(size < sizeof buffer);
    CHECK(!clarus_clm_bit_begin(&w, code, size-1, h, &book));
    CHECK(clarus_clm_bit_begin(&w, code, size, h, &book));
    for (unsigned j = 0; j < h.count - 1; j++)
        CHECK(clarus_clm_bit_put(&w, codes[j].tag, codes[j].feat, codes[j].value));
    CHECK(clarus_clm_bit_put(&w, 0, 0, 0));
    uint32_t pos = 0;
    for (unsigned j = 0; j < h.count - 1; j++) {
        uint32_t before = pos;
        uint8_t tag;
        uint16_t feat;
        int32_t arg;
        CHECK(clarus_clm_bit_token(format, code, size, j, 0, &pos, &tag, &feat, &arg));
        CHECK_EQ(tag, codes[j].tag);
        CHECK_EQ(feat, codes[j].feat);
        CHECK_EQ(arg, tag < 136 ? (int32_t)codes[j].value : clm_zz_decode(codes[j].value));
        CHECK_EQ(pos - before, codes[j].width);
    }
    CHECK_EQ(pos, h.guard_bits);

    /* A standalone token must check its own cell on unaligned input. */
    uint8_t tag;
    uint16_t feat;
    int32_t arg;
    pos = 0;
    uint8_t *first = code + sizeof h + sizeof(clm_bit_group) + 2u * w.guards[0];
    first[0] = 255;
    CHECK(!clarus_clm_bit_token(format, code, size, 0, 0, &pos, &tag, &feat, &arg));

    /* Shape says guard, but the first guard already starts at the end. */
    uint8_t empty[sizeof h + sizeof(clm_bit_group) + 1 + 4] = { 1 };
    uint8_t index[8];
    empty[sizeof h + sizeof(clm_bit_group)] = 1;
    CHECK(!clarus_clm_row_index(format & ~CLARUS_CLM_PREFIX, empty, sizeof empty, index, 2));
}

static void test_ranks(void)
{
    static rtree tr[R_TREES];
    int32_t feat[CLARUS_CLM_POS_MAX];
    int bad_rank = 0, bad_damage = 0, leaves_seen = 0;

    test_masks(tr);
    for (int round = 0; round < 60; round++) {
        size_t s2 = 0, s3 = 0, s4 = 0, s5 = 0, s6 = 0;
        uint8_t *b2, *b3, *b4, *b5, *b6;
        clarus_clm m2, m3, m4, m5, m6;
        uint32_t ntest = 0;

        for (int i = 0; i < R_TREES; i++)
            r_grow(&tr[i], i == 1 && round % 4 == 0 ? 1 : 1 + (int)(rng() % R_NODES));
        b2 = r_build(tr, CLARUS_CLM_FORMAT_V2, &s2);
        b3 = r_build(tr, CLARUS_CLM_FORMAT, &s3);
        b4 = r_build(tr, CLARUS_CLM_FORMAT_INDEXED, &s4);
        b5 = r_build(tr, CLARUS_CLM_FORMAT_ROWS, &s5);
        b6 = r_build(tr, CLARUS_CLM_FORMAT_SHORT, &s6);
        CHECK_EQ(clarus_clm_open(&m6, b6, s6, NULL, NULL), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_open(&m5, b5, s5, NULL, NULL), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_open(&m2, b2, s2, NULL, NULL), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_open(&m3, b3, s3, NULL, NULL), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_open(&m4, b4, s4, NULL, NULL), CLARUS_E_OK);
        if (m2.blob == NULL || m3.blob == NULL || m4.blob == NULL || m5.blob == NULL || m6.blob == NULL) {
            free(b2);
            free(b3);
            free(b4);
            free(b5);
            free(b6);
            continue;
        }
        /* Verify counting, subtree sizes and checkpoints against each generated leaf. */
        for (int i = 0; i < R_TREES; i++) {
            const rtree *t = &tr[i];

            ntest += (uint32_t)(t->leaves - 1);
            for (int k = 0; k < t->n; k++) {
                int32_t v2 = 0, v3 = 0, v4 = 0, v5 = 0, v6 = 0, v0 = 0;
                uint32_t e2 = 0, e3 = 0, e4 = 0, e5 = 0, e6 = 0;

                if (t->op[k] != CLM_N_LEAF)
                    continue;
                leaves_seen++;
                r_path(t, k, feat);
                if (clarus_clm_int(&m2, r_out(i), feat, &v2, &e2) != CLARUS_E_OK ||
                    clarus_clm_int(&m3, r_out(i), feat, &v3, &e3) != CLARUS_E_OK ||
                    clarus_clm_int(&m3, r_out(i), feat, &v0, NULL) != CLARUS_E_OK ||
                    clarus_clm_int(&m4, r_out(i), feat, &v4, &e4) != CLARUS_E_OK ||
                    clarus_clm_int(&m5, r_out(i), feat, &v5, &e5) != CLARUS_E_OK ||
                    clarus_clm_int(&m6, r_out(i), feat, &v6, &e6) != CLARUS_E_OK ||
                    v6 != t->arg[k] || e6 != t->rank[k] ||
                    v5 != t->arg[k] || e5 != t->rank[k] ||
                    v2 != t->arg[k] || v3 != t->arg[k] || v4 != t->arg[k] || v0 != t->arg[k] ||
                    clarus_clm_int(&m4, r_out(i), feat, &v0, NULL) != CLARUS_E_OK || v0 != t->arg[k] ||
                    clarus_clm_int(&m5, r_out(i), feat, &v0, NULL) != CLARUS_E_OK || v0 != t->arg[k] ||
                    e2 != t->rank[k] || e3 != t->rank[k] || e4 != t->rank[k])
                    bad_rank++;
            }
        }
        /* Arbitrary feature vectors also agree. */
        for (int q = 0; q < 200; q++) {
            int i = (int)(rng() % R_TREES);
            int32_t v2 = 0, v3 = 0, v4 = 0, v5 = 0, v6 = 0;
            uint32_t e2 = 0, e3 = 1, e4 = 1, e5 = 1, e6 = 1;

            for (int d = 0; d < R_DEPTH; d++)
                feat[d] = rng() % 4 == 0 ? (int32_t)(rng() % 64) - 8 : (int32_t)(rng() % 2001) - 1000;
            if (clarus_clm_int(&m2, r_out(i), feat, &v2, &e2) != CLARUS_E_OK ||
                clarus_clm_int(&m3, r_out(i), feat, &v3, &e3) != CLARUS_E_OK ||
                clarus_clm_int(&m4, r_out(i), feat, &v4, &e4) != CLARUS_E_OK ||
                clarus_clm_int(&m5, r_out(i), feat, &v5, &e5) != CLARUS_E_OK ||
                clarus_clm_int(&m6, r_out(i), feat, &v6, &e6) != CLARUS_E_OK ||
                v2 != v6 || e2 != e6 || v2 != v5 || e2 != e5 || v2 != v3 || e2 != e3 || v2 != v4 || e2 != e4)
                bad_rank++;
        }
        /* A short guard must resolve to a single valid comparison. */
        {
            clm_guard *dict = TB_TAB(b6, CLM_T_INT, clm_guard);
            TB_HDR(b6)->tab[CLM_T_INT].n--;
            CHECK_EQ(clarus_clm_open(&m6, b6, s6, NULL, NULL), CLARUS_E_DATA);
            TB_HDR(b6)->tab[CLM_T_INT].n++;
            dict[31].op = CLM_N_SHORT;
            CHECK_EQ(clarus_clm_open(&m6, b6, s6, NULL, NULL), CLARUS_E_DATA);
            dict[31] = (clm_guard){ 0, CLM_N_IN, 1 };  /* Only set zero exists. */
            CHECK_EQ(clarus_clm_open(&m6, b6, s6, NULL, NULL), CLARUS_E_DATA);
            dict[31] = (clm_guard){ 0, CLM_N_LT, 64 };
            CHECK_EQ(clarus_clm_open(&m6, b6, s6, NULL, NULL), CLARUS_E_DATA);
        }
        /* Neither the index nor output boundaries are trusted by the reader. */
        {
            uint32_t n = TB_HDR(b5)->tab[CLM_T_YES].n;
            uint8_t *blocks = TB_TAB(b5, CLM_T_YES, uint8_t);
            clm_out *o = TB_TAB(b5, CLM_T_OUT, clm_out) + r_out(round % R_TREES);
            uint32_t *fields[] = { &o->a, &o->b, &o->c, &TB_HDR(b5)->tab[CLM_T_YES].n };
            CHECK_EQ(n, clm_row_words(CLARUS_CLM_FORMAT_ROWS, 2u * ntest + R_TREES));
            for (unsigned j = 0; j < sizeof(clm_row_block); j++) {
                uint32_t at = 12u * ((uint32_t)round % (n / 3)) + j;
                blocks[at] ^= 1;
                CHECK_EQ(clarus_clm_open(&m5, b5, s5, NULL, NULL), CLARUS_E_DATA);
                blocks[at] ^= 1;
            }
            for (unsigned j = 0; j < sizeof fields / sizeof *fields; j++) {
                (*fields[j])++;
                CHECK_EQ(clarus_clm_open(&m5, b5, s5, NULL, NULL), CLARUS_E_DATA);
                (*fields[j])--;
            }
            TB_TAB(b5, CLM_T_NODE, uint8_t)[o->a] = 255;
            CHECK_EQ(clarus_clm_open(&m5, b5, s5, NULL, NULL), CLARUS_E_DATA);
        }
        /* Damage each part of a checkpoint independently, then the table size. */
        {
            uint32_t *words = TB_TAB(b4, CLM_T_YES, uint32_t);
            uint32_t n = TB_HDR(b4)->tab[CLM_T_YES].n;
            CHECK_EQ(n, (TB_HDR(b4)->tab[CLM_T_NODE].n + 63u) / 64u);
            for (uint32_t mask = 1; mask <= 16; mask *= 16) {
                words[round % n] ^= mask;
                CHECK_EQ(clarus_clm_open(&m4, b4, s4, NULL, NULL), CLARUS_E_DATA);
                words[round % n] ^= mask;
            }
            TB_HDR(b4)->tab[CLM_T_YES].n = n - 1;
            CHECK_EQ(clarus_clm_open(&m4, b4, s4, NULL, NULL), CLARUS_E_DATA);
            TB_HDR(b4)->tab[CLM_T_YES].n = n + 1;
            CHECK_EQ(clarus_clm_open(&m4, b4, s4, NULL, NULL), CLARUS_E_DATA);
            TB_HDR(b4)->tab[CLM_T_YES].n = n;
        }
        /* A count changed by any amount, anywhere, is refused. */
        CHECK_EQ(TB_HDR(b3)->tab[CLM_T_YES].n, ntest);
        for (int q = 0; q < 8 && ntest > 0; q++) {
            uint32_t at = rng() % ntest, was = TB_TAB(b3, CLM_T_YES, uint32_t)[at];
            uint32_t now = q % 2 == 0 ? was + (rng() % 2 == 0 ? 1u : 0xFFFFFFFFu) : rng() % 64;

            if (now == was)
                now = was + 1u;
            TB_TAB(b3, CLM_T_YES, uint32_t)[at] = now;
            if (clarus_clm_open(&m3, b3, s3, NULL, NULL) != CLARUS_E_DATA)
                bad_damage++;
            TB_TAB(b3, CLM_T_YES, uint32_t)[at] = was;
        }
        /* Trees 0 and 2 swapped among the outputs: format 2 does not mind, format 3 does
           unless the counts come out the same in the new order. */
        {
            static uint32_t was[R_TREES * R_NODES], now[R_TREES * R_NODES];
            static const int kept[R_TREES] = { 0, 1, 2 }, swapped[R_TREES] = { 2, 1, 0 };
            clm_out *o2 = TB_TAB(b2, CLM_T_OUT, clm_out), *o3 = TB_TAB(b3, CLM_T_OUT, clm_out), x;
            uint32_t nwas = r_runs(tr, kept, was), nnow = r_runs(tr, swapped, now);
            bool same = nwas == nnow && memcmp(was, now, nwas * sizeof *was) == 0;

            x = o2[0]; o2[0] = o2[3]; o2[3] = x;
            x = o3[0]; o3[0] = o3[3]; o3[3] = x;
            clm_out *o4 = TB_TAB(b4, CLM_T_OUT, clm_out);
            x = o4[0]; o4[0] = o4[3]; o4[3] = x;
            CHECK_EQ(clarus_clm_open(&m4, b4, s4, NULL, NULL), CLARUS_E_DATA);
            CHECK_EQ(clarus_clm_open(&m2, b2, s2, NULL, NULL), CLARUS_E_OK);
            if (!same && clarus_clm_open(&m3, b3, s3, NULL, NULL) != CLARUS_E_DATA)
                bad_damage++;
        }
        free(b2);
        free(b3);
        free(b4);
        free(b5);
        free(b6);
    }
    CHECK_EQ(bad_rank, 0);
    CHECK_EQ(bad_damage, 0);
    CHECK(leaves_seen > 5000);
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
    CHECK_EQ(clarus_clm_open(&m, base, size, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_clm_selfcheck(&m, NULL), 0);
    sink += exercise(&m);

    /* Not a block at all. */
    CHECK_EQ(clarus_clm_open(&m, NULL, size, NULL, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_clm_open(NULL, base, size, NULL, NULL), CLARUS_E_ARG);
    memcpy(copy + 1, base, size);
    CHECK_EQ(clarus_clm_open(&m, copy + 1, size, NULL, NULL), CLARUS_E_ARG);     /* misaligned */
    CHECK(m.blob == NULL);
    memcpy(copy + 4, base, size);
    CHECK_EQ(clarus_clm_open(&m, copy + 4, size, NULL, NULL), CLARUS_E_OK);        /* four bytes is enough */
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
            if (clarus_clm_open(&m, copy, size, NULL, NULL) == CLARUS_E_OK) {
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
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_selfcheck(&m, NULL), 0);
        l.f = grown;     l.n = 7;
        CHECK_EQ(clarus_clm_open(&m, base, size, schema_at, &l), CLARUS_E_OK);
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
        CHECK_EQ(clarus_clm_open(&m, base, size, NULL, NULL), CLARUS_E_OK);
    }

    free(copy);
    free(base);
    test_v2(CLARUS_CLM_FORMAT_V2);
    test_v2(CLARUS_CLM_FORMAT);
    test_pages(CLARUS_CLM_FORMAT_PAGES);
    test_pages(CLARUS_CLM_FORMAT_PAGE_CHECKS);
    test_pages(CLARUS_CLM_FORMAT_PAGE_CHECKS | CLARUS_CLM_GUARD_INDEX);
    test_guard_index();
    test_answers();
    test_dense(CLARUS_CLM_FORMAT_DENSE);
    test_dense(CLARUS_CLM_FORMAT_SLIM);
    test_dense(CLARUS_CLM_FORMAT_OFF16);
    test_dense(CLARUS_CLM_FORMAT_CHECKS);
    test_dense(CLARUS_CLM_FORMAT_SOUNDS);
    test_dense(CLARUS_CLM_FORMAT_CHECKS | CLARUS_CLM_GUARD_INDEX | CLARUS_CLM_BIT_ROWS);
    test_dense(CLARUS_CLM_FORMAT_SOUNDS | CLARUS_CLM_GUARD_INDEX | CLARUS_CLM_BIT_ROWS);
    test_bit_groups();
    test_guard_alignment();
    test_bit_columns(false);
    test_bit_columns(true);
    test_guard_prefixes();
    test_index_runs();
    test_output_bounds();
    test_sparse_answers(false, false);
    test_sparse_answers(true, false);
    test_sparse_answers(false, true);
    test_sparse_answers(true, true);
    test_ranks();
    return clarus_test_end();
}
