/*
 * The model evaluator (pack/clm.h) on a model laid out by hand (t_clm_blob.h): trees with each
 * kind of test, record trees, tables with one key and with two, every primitive of a form and
 * every way a form has no value, shapes and time forms, the check vectors, and what a model says
 * of itself. Every expected number below follows directly from pack/clm.h, pack/clm_int.h,
 * and docs/FORMATS.md.
 */
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "t_clm_blob.h"
#include "test.h"

enum { SET = 1 };                       /* the feature set every tree here reads */
enum { F_PH = 0, F_DUR = 2, F_POS = 5 };/* the positions the model reads in it   */

static int o_tree, o_rec, o_tab1, o_tab2, o_loose1, o_loose2;
static int o_f0, o_f1, o_f2, o_f3, o_f4, o_f5, o_f6, o_f7, o_f8, o_f9;
static uint32_t r_full, r_empty, r_one;

static uint8_t *build(size_t *size)
{
    tb b;
    uint32_t set0, set1, first, t;

    memset(&b, 0, sizeof b);
    tb_use(&b, SET, 0, 1, F_PH, "ph");          /* a category over sounds  */
    tb_use(&b, SET, 1, 0, F_DUR, "dur");        /* an integer              */
    tb_use(&b, SET, 0, 7, F_POS, "pos");        /* a category over places  */

    {   /* 1, 3 and 40 by their bits; -1 and 5000 loose */
        static const int32_t m0[] = { 1, 3, 40, -1, 5000 };
        static const int32_t m1[] = { 2 };
        set0 = tb_set(&b, 64, m0, 5);
        set1 = tb_set(&b, 3, m1, 1);
    }

    /* A tree with integer leaves, in pre-order:
         0  ? ph in set0
         1      ? dur < 100
         2          = 11        entry 0
         3          = 22        entry 1
         4  ? pos is 2
         5      = 33            entry 2
         6      ? dur < -5
         7          = -44       entry 3
         8          = 55        entry 4 */
    first = tb_node(&b, CLM_N_IN, F_PH, (int32_t)set0, 4);
    tb_node(&b, CLM_N_LT, F_DUR, 100, 3);
    tb_node(&b, CLM_N_LEAF, 0, 11, 0);
    tb_node(&b, CLM_N_LEAF, 0, 22, 1);
    tb_node(&b, CLM_N_EQ, F_POS, 2, 6);
    tb_node(&b, CLM_N_LEAF, 0, 33, 2);
    tb_node(&b, CLM_N_LT, F_DUR, -5, 8);
    tb_node(&b, CLM_N_LEAF, 0, -44, 3);
    tb_node(&b, CLM_N_LEAF, 0, 55, 4);
    o_tree = tb_out(&b, "tree", CLM_O_TREE_INT, SET, CLM_U_INT, first, 9, 5);

    {
        static const int16_t full[] = { 0, 100, -250, 32767, -32768 };
        static const int16_t one[] = { 7 };
        r_full = tb_rec(&b, full, 5);
        r_empty = tb_rec(&b, NULL, 0);
        r_one = tb_rec(&b, one, 1);
    }
    /* A tree with records at its leaves, laid after the first one in the same node table:
         0  ? pos is 1
         1      = full          entry 0
         2  ? ph in set1
         3      = empty         entry 1
         4      = one           entry 2 */
    first = b.n[CLM_T_NODE];
    tb_node(&b, CLM_N_EQ, F_POS, 1, first + 2);
    tb_node(&b, CLM_N_LEAF, 0, (int32_t)r_full, 0);
    tb_node(&b, CLM_N_IN, F_PH, (int32_t)set1, first + 4);
    tb_node(&b, CLM_N_LEAF, 0, (int32_t)r_empty, 1);
    tb_node(&b, CLM_N_LEAF, 0, (int32_t)r_one, 2);
    o_rec = tb_out(&b, "rec", CLM_O_TREE_REC, SET, CLM_U_INT, first, 5, 3);

    {   /* tables an output: one key (ph), and two keys (pos by dur) */
        static const int32_t k1[] = { 0, 2, 7 }, v1[] = { 5, 6, 7 };
        static const int32_t r2[] = { 1, 2 }, c2[] = { -10, 0, 10 }, v2[] = { 11, 12, 13, 21, 22, 23 };
        t = tb_table(&b, k1, 3, NULL, 0, v1, F_PH, CLM_NO_FEAT);
        o_tab1 = tb_out(&b, "tab1", CLM_O_TABLE, SET, CLM_U_INT, t, 0, 0);
        t = tb_table(&b, r2, 2, c2, 3, v2, F_POS, F_DUR);
        o_tab2 = tb_out(&b, "tab2", CLM_O_TABLE, SET, CLM_U_MS, t, 0, 0);
    }
    {   /* tables only a form looks up */
        static const int32_t k1[] = { 1, 5, 9 }, v1[] = { 100, 500, 900 };
        static const int32_t r2[] = { 0, 1 }, c2[] = { 0, 1 }, v2[] = { 1, 2, 3, 4 };
        uint32_t l1 = tb_table(&b, k1, 3, NULL, 0, v1, CLM_NO_FEAT, CLM_NO_FEAT);
        uint32_t l2 = tb_table(&b, r2, 2, c2, 2, v2, CLM_NO_FEAT, CLM_NO_FEAT);
        uint32_t s;

        o_loose1 = tb_out(&b, "loose1", CLM_O_TABLE, CLM_NO_SET, CLM_U_INT, l1, 0, 0);
        o_loose2 = tb_out(&b, "loose2", CLM_O_TABLE, CLM_NO_SET, CLM_U_INT, l2, 0, 0);

        /* f0($0, $1): x = $0; x = trunc(x * $1 / 100); x += 3; x = clamp(0, 500) */
        s = tb_step(&b, CLM_F_SCALE, tb_arg(1, 0), tb_const(100), tb_none(), tb_none());
        tb_step(&b, CLM_F_ADD, tb_const(3), tb_none(), tb_none(), tb_none());
        tb_step(&b, CLM_F_CLAMP, tb_const(0), tb_const(500), tb_none(), tb_none());
        o_f0 = tb_out(&b, "f0", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 3, 2);
        /* f1($0): x = trunc(x * -7 / 2) */
        s = tb_step(&b, CLM_F_SCALE, tb_const(-7), tb_const(2), tb_none(), tb_none());
        o_f1 = tb_out(&b, "f1", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 1, 1);
        /* f2($0): x = x < 50 ? -x : 1000; x = loose1[$0]; x += x  (the running value, twice) */
        s = tb_step(&b, CLM_F_SELECT, tb_acc(0), tb_const(50), tb_acc(1), tb_const(1000));
        tb_step(&b, CLM_F_ADD, tb_arg(0, 0), tb_none(), tb_none(), tb_none());
        tb_step(&b, CLM_F_LOOKUP, tb_tab((int)l1), tb_arg(0, 0), tb_none(), tb_none());
        tb_step(&b, CLM_F_ADD, tb_acc(0), tb_none(), tb_none(), tb_none());
        o_f2 = tb_out(&b, "f2", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 4, 1);
        /* f3($0, $1): x = trunc(x * 1 / $1): no value when $1 is 0 */
        s = tb_step(&b, CLM_F_SCALE, tb_const(1), tb_arg(1, 0), tb_none(), tb_none());
        o_f3 = tb_out(&b, "f3", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 1, 2);
        /* f4($0, $1, $2): x = clamp($1, $2): no value when $1 > $2 */
        s = tb_step(&b, CLM_F_CLAMP, tb_arg(1, 0), tb_arg(2, 0), tb_none(), tb_none());
        o_f4 = tb_out(&b, "f4", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 1, 3);
        /* f5($0, $1): x = loose2[$0][$1]: no value for a key the table lacks */
        s = tb_step(&b, CLM_F_LOOKUP, tb_tab((int)l2), tb_arg(0, 0), tb_arg(1, 0), tb_none());
        o_f5 = tb_out(&b, "f5", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 1, 2);
        /* f6($0): x = x * 65536 / 1: no value once it leaves 32 bits */
        s = tb_step(&b, CLM_F_SCALE, tb_const(65536), tb_const(1), tb_none(), tb_none());
        o_f6 = tb_out(&b, "f6", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 1, 1);
        /* f7(): a form of no input starts from 0 */
        s = tb_step(&b, CLM_F_ADD, tb_const(42), tb_none(), tb_none(), tb_none());
        o_f7 = tb_out(&b, "f7", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 1, 0);
        /* f8($0, $1): x += -$1; x += -x  (0, whatever went before) ; x += $0 */
        s = tb_step(&b, CLM_F_ADD, tb_arg(1, 1), tb_none(), tb_none(), tb_none());
        tb_step(&b, CLM_F_ADD, tb_acc(1), tb_none(), tb_none(), tb_none());
        tb_step(&b, CLM_F_ADD, tb_arg(0, 0), tb_none(), tb_none(), tb_none());
        o_f8 = tb_out(&b, "f8", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 3, 2);
        /* f9($0, $1): x = $0 * $1 / 10^3, rounded, halves away from nought (dscale) */
        s = tb_step(&b, CLM_F_DSCALE, tb_arg(1, 0), tb_const(3), tb_none(), tb_none());
        o_f9 = tb_out(&b, "f9", CLM_O_FORM, CLM_NO_SET, CLM_U_INT, s, 1, 2);
    }
    {
        static const clarus_clm_tform sh0[] = {
            { CLARUS_AN_S, CLARUS_AN_S, 0, 1, 0 },            /* S           */
            { CLARUS_AN_A, CLARUS_AN_B, 1, 3, 0 },            /* A>B@1/3     */
            { CLARUS_AN_B, CLARUS_AN_B, 0, 1, -5 },           /* B-5         */
            { CLARUS_AN_B, CLARUS_AN_S, 1, 2, 0 },            /* B>S@1/2     */
            { CLARUS_AN_S, CLARUS_AN_B, 1, 2, 0 },            /* S>B@1/2     */
            { CLARUS_AN_R, CLARUS_AN_NB, 3, 8, 2 }            /* R>NB@3/8+2  */
        };
        static const clarus_clm_tform sh1[] = { { CLARUS_AN_HS, CLARUS_AN_WB, 100, 100, 0 } };
        tb_shape(&b, sh0, 6);
        tb_shape(&b, sh1, 1);
        tb_shape(&b, NULL, 0);
    }
    {   /* check vectors that hold: (position, value) pairs; a feature not named is 0 */
        static const int32_t c0[] = { F_PH, 3, F_DUR, 99 };
        static const int32_t c1[] = { F_POS, 2 };
        static const int32_t c2[] = { F_POS, 1 };
        static const int32_t c3[] = { F_PH, 2 };
        static const int32_t c4[] = { F_POS, 2, F_DUR, 10 };
        static const int32_t c5[] = { 200, 50 };
        tb_check(&b, o_tree, c0, 2, false, 11, 0);
        tb_check(&b, o_tree, c1, 1, false, 33, CLM_NO_ENTRY);
        tb_check(&b, o_rec, c2, 1, false, (int32_t)r_full, 0);
        tb_check(&b, o_rec, c3, 1, false, (int32_t)r_empty, 1);
        tb_check(&b, o_tab2, c4, 2, false, 23, 5);
        tb_check(&b, o_f0, c5, 2, true, 103, CLM_NO_ENTRY);
    }
    return tb_finish(&b, size);
}

static int32_t feat[CLARUS_CLM_POS_MAX];

static void set_feat(int32_t ph, int32_t dur, int32_t pos)
{
    memset(feat, 0, sizeof feat);
    feat[F_PH] = ph;
    feat[F_DUR] = dur;
    feat[F_POS] = pos;
}

static void tree_is(const clarus_clm *m, int32_t ph, int32_t dur, int32_t pos, int32_t want, uint32_t want_entry)
{
    int32_t v = 0;
    uint32_t e = 99;

    set_feat(ph, dur, pos);
    CHECK_EQ(clarus_clm_int(m, o_tree, feat, &v, &e), CLARUS_E_OK);
    CHECK_EQ(v, want);
    CHECK_EQ(e, want_entry);
    /* the entry is optional */
    v = 0;
    CHECK_EQ(clarus_clm_int(m, o_tree, feat, &v, NULL), CLARUS_E_OK);
    CHECK_EQ(v, want);
}

static void form_is(const clarus_clm *m, int out, const int32_t *args, int nargs, int want_rc, int32_t want)
{
    int32_t v = 0;
    int rc = clarus_clm_form(m, out, args, nargs, &v);

    CHECK_EQ(rc, want_rc);
    if (rc == CLARUS_E_OK)
        CHECK_EQ(v, want);
}

int main(void)
{
    size_t size = 0;
    uint8_t *blob = build(&size);
    clarus_clm m;
    int32_t v = 0;
    uint32_t e = 0, total = 0;

    CHECK_EQ(clarus_clm_open(&m, blob, size, NULL, NULL), CLARUS_E_OK);
    CHECK(m.blob == blob && m.len == size);

    /* ---- what the model says of itself ---- */
    CHECK_EQ(clarus_clm_outputs(&m), 16);
    CHECK_STR(clarus_clm_output_name(&m, o_tree), "tree");
    CHECK_STR(clarus_clm_output_name(&m, o_f8), "f8");
    CHECK(clarus_clm_output_name(&m, 16) == NULL);
    CHECK(clarus_clm_output_name(&m, -1) == NULL);
    CHECK_EQ(clarus_clm_find(&m, "tree"), o_tree);
    CHECK_EQ(clarus_clm_find(&m, "tab2"), o_tab2);
    CHECK_EQ(clarus_clm_find(&m, "f7"), o_f7);
    CHECK_EQ(clarus_clm_find(&m, "tre"), CLARUS_E_ARG);
    CHECK_EQ(clarus_clm_find(&m, ""), CLARUS_E_ARG);
    CHECK_EQ(clarus_clm_find(&m, NULL), CLARUS_E_ARG);
    CHECK(clarus_clm_total_int(&m, o_tree));
    CHECK(!clarus_clm_total_int(&m, o_rec));
    CHECK(!clarus_clm_total_int(&m, o_tab1)); /* an uncovered key must still fail */
    CHECK(!clarus_clm_total_int(&m, o_tab2));
    CHECK(!clarus_clm_total_int(&m, o_loose1));
    CHECK(!clarus_clm_total_int(&m, o_f0));
    CHECK(!clarus_clm_total_int(&m, -1));
    CHECK(!clarus_clm_total_int(NULL, o_tree));
    {
        clarus_clm_feat f;
        int set = -1, pos = -1;

        CHECK_EQ(clarus_clm_uses(&m, 0, &set, &pos, &f), 1);
        CHECK(set == SET && pos == F_PH && strcmp(f.name, "ph") == 0 && f.kind == 0 && f.domain == 1);
        CHECK_EQ(clarus_clm_uses(&m, 1, &set, &pos, &f), 1);
        CHECK(set == SET && pos == F_DUR && strcmp(f.name, "dur") == 0 && f.kind == 1 && f.domain == 0);
        CHECK_EQ(clarus_clm_uses(&m, 2, &set, &pos, &f), 1);
        CHECK(pos == F_POS && strcmp(f.name, "pos") == 0 && f.domain == 7);
        CHECK_EQ(clarus_clm_uses(&m, 3, &set, &pos, &f), 0);
        CHECK_EQ(clarus_clm_uses(&m, -1, &set, &pos, &f), 0);
        CHECK_EQ(clarus_clm_uses(&m, 0, NULL, NULL, NULL), 1);
    }
    CHECK_EQ(clarus_clm_entries(&m, o_tree), 5);
    CHECK_EQ(clarus_clm_entries(&m, o_rec), 3);
    CHECK_EQ(clarus_clm_entries(&m, o_tab1), 3);
    CHECK_EQ(clarus_clm_entries(&m, o_tab2), 6);
    CHECK_EQ(clarus_clm_entries(&m, o_f0), 0);
    CHECK_EQ(clarus_clm_entries(&m, 99), 0);

    /* The feature hash is FNV-1a over (set, position low, position high, kind, vocabulary) and
       the name with its zero, chained in the order the model lists its features. */
    {
        static const uint8_t b0[] = { SET, F_PH, 0, 0, 1, 'p', 'h', 0 };
        static const uint8_t b1[] = { SET, F_DUR, 0, 1, 0, 'd', 'u', 'r', 0 };
        static const uint8_t b2[] = { SET, F_POS, 0, 0, 7, 'p', 'o', 's', 0 };
        uint32_t h = clarus_pack_hash(b0, sizeof b0, CLARUS_FNV_SEED);

        h = clarus_pack_hash(b1, sizeof b1, h);
        h = clarus_pack_hash(b2, sizeof b2, h);
        CHECK_EQ(m.bound, h);
    }

    /* ---- the tree with integer leaves: every leaf, by each side of each test ---- */
    tree_is(&m, 1, 99, 0, 11, 0);           /* ph in set0 (a bit), dur < 100                   */
    tree_is(&m, 3, -1000, 9, 11, 0);
    tree_is(&m, 40, 100, 0, 22, 1);         /* dur < 100 fails at 100                          */
    tree_is(&m, -1, 100, 0, 22, 1);         /* a loose member, negative                        */
    tree_is(&m, 5000, 0, 0, 11, 0);         /* a loose member beyond the bits                  */
    tree_is(&m, 0, 0, 2, 33, 2);            /* 0 is not in set0; pos is 2                      */
    tree_is(&m, 2, 0, 2, 33, 2);
    tree_is(&m, 41, 0, 2, 33, 2);           /* below nbits and its bit not set                 */
    tree_is(&m, 63, 0, 2, 33, 2);
    tree_is(&m, 64, 0, 2, 33, 2);           /* at nbits: looked for among the loose, not found */
    tree_is(&m, -2, 0, 2, 33, 2);
    tree_is(&m, 4999, 0, 2, 33, 2);
    tree_is(&m, INT32_MIN, 0, 2, 33, 2);
    tree_is(&m, INT32_MAX, 0, 2, 33, 2);
    tree_is(&m, 0, -6, 1, -44, 3);          /* pos is not 2; dur < -5                          */
    tree_is(&m, 0, -5, 1, 55, 4);
    tree_is(&m, 0, INT32_MAX, 3, 55, 4);
    tree_is(&m, 0, INT32_MIN, 3, -44, 3);

    /* ---- the tree with records ---- */
    {
        int width = -1;
        const int16_t *row;

        set_feat(0, 0, 1);
        row = clarus_clm_record(&m, o_rec, feat, &width, &e);
        CHECK(row != NULL && width == 5 && e == 0);
        CHECK(row != NULL && row[0] == 0 && row[1] == 100 && row[2] == -250 && row[3] == 32767 && row[4] == -32768);
        set_feat(2, 0, 0);
        row = clarus_clm_record(&m, o_rec, feat, &width, &e);
        CHECK(row != NULL && width == 0 && e == 1);         /* an empty record is a record */
        set_feat(1, 0, 0);
        row = clarus_clm_record(&m, o_rec, feat, &width, &e);
        CHECK(row != NULL && width == 1 && e == 2 && row[0] == 7);
        row = clarus_clm_record(&m, o_rec, feat, NULL, NULL);
        CHECK(row != NULL && row[0] == 7);
        /* the wrong kind of output for the call */
        CHECK(clarus_clm_record(&m, o_tree, feat, &width, &e) == NULL);
        CHECK(clarus_clm_record(&m, o_f0, feat, &width, &e) == NULL);
        CHECK(clarus_clm_record(&m, 99, feat, &width, &e) == NULL);
        CHECK(clarus_clm_record(&m, o_rec, NULL, &width, &e) == NULL);
        CHECK_EQ(clarus_clm_int(&m, o_rec, feat, &v, &e), CLARUS_E_ARG);
    }

    /* ---- tables ---- */
    set_feat(2, 0, 0);
    CHECK_EQ(clarus_clm_int(&m, o_tab1, feat, &v, &e), CLARUS_E_OK);
    CHECK(v == 6 && e == 1);
    set_feat(7, 0, 0);
    CHECK_EQ(clarus_clm_int(&m, o_tab1, feat, &v, &e), CLARUS_E_OK);
    CHECK(v == 7 && e == 2);
    set_feat(0, 0, 0);
    CHECK_EQ(clarus_clm_int(&m, o_tab1, feat, &v, NULL), CLARUS_E_OK);
    CHECK_EQ(v, 5);
    set_feat(1, 0, 0);                      /* between two keys */
    CHECK_EQ(clarus_clm_int(&m, o_tab1, feat, &v, &e), CLARUS_E_DATA);
    set_feat(8, 0, 0);
    CHECK_EQ(clarus_clm_int(&m, o_tab1, feat, &v, &e), CLARUS_E_DATA);
    set_feat(-1, 0, 0);
    CHECK_EQ(clarus_clm_int(&m, o_tab1, feat, &v, &e), CLARUS_E_DATA);
    {
        static const int32_t rows[] = { 1, 2 }, cols[] = { -10, 0, 10 };

        for (int r = 0; r < 2; r++)
            for (int c = 0; c < 3; c++) {
                set_feat(0, cols[c], rows[r]);
                CHECK_EQ(clarus_clm_int(&m, o_tab2, feat, &v, &e), CLARUS_E_OK);
                CHECK_EQ(v, 10 * (r + 1) + c + 1);
                CHECK_EQ(e, (uint32_t)(r * 3 + c));         /* row * columns + column */
            }
        set_feat(0, 5, 1);
        CHECK_EQ(clarus_clm_int(&m, o_tab2, feat, &v, &e), CLARUS_E_DATA);   /* no such column */
        set_feat(0, 0, 3);
        CHECK_EQ(clarus_clm_int(&m, o_tab2, feat, &v, &e), CLARUS_E_DATA);   /* no such row    */
    }
    /* a table no feature keys is not an output a stage can ask */
    CHECK_EQ(clarus_clm_int(&m, o_loose1, feat, &v, &e), CLARUS_E_ARG);
    CHECK_EQ(clarus_clm_int(&m, o_f0, feat, &v, &e), CLARUS_E_ARG);
    CHECK_EQ(clarus_clm_int(&m, -1, feat, &v, &e), CLARUS_E_ARG);
    CHECK_EQ(clarus_clm_int(&m, o_tree, NULL, &v, &e), CLARUS_E_ARG);
    CHECK_EQ(clarus_clm_int(&m, o_tree, feat, NULL, &e), CLARUS_E_ARG);

    /* ---- forms ---- */
    {
        int32_t a[3];

        a[0] = 200; a[1] = 50;      form_is(&m, o_f0, a, 2, CLARUS_E_OK, 103);   /* 200*50/100 + 3            */
        a[0] = -200; a[1] = 50;     form_is(&m, o_f0, a, 2, CLARUS_E_OK, 0);     /* -97, clamped up           */
        a[0] = 9999; a[1] = 100;    form_is(&m, o_f0, a, 2, CLARUS_E_OK, 500);   /* clamped down              */
        a[0] = 199; a[1] = 1;       form_is(&m, o_f0, a, 2, CLARUS_E_OK, 4);     /* trunc(1.99) + 3           */
        a[0] = 3;                   form_is(&m, o_f1, a, 1, CLARUS_E_OK, -10);   /* trunc(-10.5): toward zero */
        a[0] = -3;                  form_is(&m, o_f1, a, 1, CLARUS_E_OK, 10);
        a[0] = 1;                   form_is(&m, o_f1, a, 1, CLARUS_E_OK, -3);    /* trunc(-3.5)               */
        a[0] = 5;                   form_is(&m, o_f2, a, 1, CLARUS_E_OK, 1000);  /* loose1[5] = 500, doubled  */
        a[0] = 9;                   form_is(&m, o_f2, a, 1, CLARUS_E_OK, 1800);
        a[0] = 4;                   form_is(&m, o_f2, a, 1, CLARUS_E_DATA, 0); /* no key 4                  */
        a[0] = 7; a[1] = 2;         form_is(&m, o_f3, a, 2, CLARUS_E_OK, 3);
        a[0] = -7; a[1] = 2;        form_is(&m, o_f3, a, 2, CLARUS_E_OK, -3);
        a[0] = 7; a[1] = -2;        form_is(&m, o_f3, a, 2, CLARUS_E_OK, -3);
        a[0] = 7; a[1] = 0;         form_is(&m, o_f3, a, 2, CLARUS_E_DATA, 0); /* divides by nought         */
        a[0] = INT32_MIN; a[1] = -1; form_is(&m, o_f3, a, 2, CLARUS_E_DATA, 0);/* 2^31 leaves 32 bits       */
        a[0] = 5; a[1] = 1; a[2] = 9;   form_is(&m, o_f4, a, 3, CLARUS_E_OK, 5);
        a[0] = 0; a[1] = 1; a[2] = 9;   form_is(&m, o_f4, a, 3, CLARUS_E_OK, 1);
        a[0] = 50; a[1] = 9; a[2] = 9;  form_is(&m, o_f4, a, 3, CLARUS_E_OK, 9);
        a[0] = 5; a[1] = 9; a[2] = 1;   form_is(&m, o_f4, a, 3, CLARUS_E_DATA, 0);     /* an empty range    */
        a[0] = 0; a[1] = 0;         form_is(&m, o_f5, a, 2, CLARUS_E_OK, 1);
        a[0] = 1; a[1] = 0;         form_is(&m, o_f5, a, 2, CLARUS_E_OK, 3);
        a[0] = 1; a[1] = 1;         form_is(&m, o_f5, a, 2, CLARUS_E_OK, 4);
        a[0] = 1; a[1] = 2;         form_is(&m, o_f5, a, 2, CLARUS_E_DATA, 0);
        a[0] = 2; a[1] = 0;         form_is(&m, o_f5, a, 2, CLARUS_E_DATA, 0);
        a[0] = 32767;               form_is(&m, o_f6, a, 1, CLARUS_E_OK, 2147418112);
        a[0] = 32768;               form_is(&m, o_f6, a, 1, CLARUS_E_DATA, 0); /* 2^31                      */
        a[0] = -32768;              form_is(&m, o_f6, a, 1, CLARUS_E_OK, INT32_MIN);
        a[0] = -32769;              form_is(&m, o_f6, a, 1, CLARUS_E_DATA, 0);
        form_is(&m, o_f7, NULL, 0, CLARUS_E_OK, 42);
        a[0] = 17; a[1] = 5;        form_is(&m, o_f8, a, 2, CLARUS_E_OK, 17);    /* (17-5) + -(12) + 17       */
        a[0] = 155; a[1] = 272;     form_is(&m, o_f9, a, 2, CLARUS_E_OK, 42);    /* 42.16                     */
        a[0] = 155; a[1] = 149;     form_is(&m, o_f9, a, 2, CLARUS_E_OK, 23);    /* 23.095                    */
        a[0] = 125; a[1] = 100;     form_is(&m, o_f9, a, 2, CLARUS_E_OK, 13);    /* 12.5: a half goes up      */
        a[0] = -125; a[1] = 100;    form_is(&m, o_f9, a, 2, CLARUS_E_OK, -13);   /* and away from nought      */
        a[0] = 124; a[1] = 100;     form_is(&m, o_f9, a, 2, CLARUS_E_OK, 12);
        /* -x is 2^31 on the way, which an operand may be: only a step's result must fit */
        a[0] = INT32_MIN; a[1] = 0; form_is(&m, o_f8, a, 2, CLARUS_E_OK, INT32_MIN);
        /* called wrongly */
        a[0] = 1; a[1] = 1;
        form_is(&m, o_f0, a, 1, CLARUS_E_ARG, 0);
        form_is(&m, o_f0, a, 3, CLARUS_E_ARG, 0);
        form_is(&m, o_f0, NULL, 2, CLARUS_E_ARG, 0);
        form_is(&m, o_tree, a, 2, CLARUS_E_ARG, 0);
        form_is(&m, 99, a, 2, CLARUS_E_ARG, 0);
        CHECK_EQ(clarus_clm_form(&m, o_f0, a, 2, NULL), CLARUS_E_ARG);
    }

    /* ---- shapes and time forms ---- */
    {
        clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];
        int32_t an[CLARUS_AN_N];
        clarus_ms t = 0;

        for (int i = 0; i < CLARUS_AN_N; i++)
            an[i] = CLARUS_ANCHOR_UNSET;
        an[CLARUS_AN_S] = 10;
        an[CLARUS_AN_A] = 20;
        an[CLARUS_AN_B] = 51;
        an[CLARUS_AN_R] = 40;
        an[CLARUS_AN_NB] = 100;

        CHECK_EQ(clarus_clm_shape(&m, 0, tf), 6);
        CHECK_EQ(clarus_clm_time(&tf[0], an, &t), CLARUS_E_OK);  CHECK_EQ(t, 10);
        CHECK_EQ(clarus_clm_time(&tf[1], an, &t), CLARUS_E_OK);  CHECK_EQ(t, 30);   /* 20 + trunc(31/3)          */
        CHECK_EQ(clarus_clm_time(&tf[2], an, &t), CLARUS_E_OK);  CHECK_EQ(t, 46);
        /* The second anchor before the first: the quotient is negative and is rounded toward
           zero, so half the way back from B is not where half the way on from S is. */
        CHECK_EQ(clarus_clm_time(&tf[3], an, &t), CLARUS_E_OK);  CHECK_EQ(t, 31);   /* 51 + trunc(-41/2) = 51-20 */
        CHECK_EQ(clarus_clm_time(&tf[4], an, &t), CLARUS_E_OK);  CHECK_EQ(t, 30);   /* 10 + trunc(41/2)          */
        /* A fraction that is no whole per cent. */
        CHECK_EQ(clarus_clm_time(&tf[5], an, &t), CLARUS_E_OK);  CHECK_EQ(t, 64);   /* 40 + trunc(180/8) + 2     */

        /* An anchor the schedule has not settled: only a form that reads it fails. */
        an[CLARUS_AN_B] = CLARUS_ANCHOR_UNSET;
        CHECK_EQ(clarus_clm_time(&tf[0], an, &t), CLARUS_E_OK);
        CHECK_EQ(clarus_clm_time(&tf[1], an, &t), CLARUS_E_STATE);    /* its second anchor */
        CHECK_EQ(clarus_clm_time(&tf[2], an, &t), CLARUS_E_STATE);    /* its first         */
        CHECK_EQ(clarus_clm_time(&tf[3], an, &t), CLARUS_E_STATE);
        an[CLARUS_AN_B] = 51;
        an[CLARUS_AN_S] = CLARUS_ANCHOR_UNSET;
        CHECK_EQ(clarus_clm_time(&tf[2], an, &t), CLARUS_E_OK);         /* num 0: nothing but B is read */
        CHECK_EQ(clarus_clm_time(&tf[3], an, &t), CLARUS_E_STATE);

        CHECK_EQ(clarus_clm_shape(&m, 1, tf), 1);
        an[CLARUS_AN_HS] = -2000000000;
        an[CLARUS_AN_WB] = 2000000000;
        CHECK_EQ(clarus_clm_time(&tf[0], an, &t), CLARUS_E_OK);  CHECK_EQ(t, 2000000000);   /* the whole way: 100/100 */
        {
            clarus_clm_tform f = { CLARUS_AN_WB, CLARUS_AN_WB, 0, 1, 2000000000 };
            CHECK_EQ(clarus_clm_time(&f, an, &t), CLARUS_E_LIMIT);    /* beyond 32 bits */
            f.offset = INT32_MIN;
            an[CLARUS_AN_WB] = -1;
            CHECK_EQ(clarus_clm_time(&f, an, &t), CLARUS_E_LIMIT);
            an[CLARUS_AN_WB] = 0;
            CHECK_EQ(clarus_clm_time(&f, an, &t), CLARUS_E_OK);
            CHECK_EQ(t, INT32_MIN);
        }
        {   /* a form that is not one */
            clarus_clm_tform f = { CLARUS_AN_S, CLARUS_AN_B, 1, 2, 0 };

            an[CLARUS_AN_S] = 0;
            f.den = 0;                  CHECK_EQ(clarus_clm_time(&f, an, &t), CLARUS_E_ARG);
            f.den = 101; f.num = 1;     CHECK_EQ(clarus_clm_time(&f, an, &t), CLARUS_E_ARG);
            f.den = 2; f.num = 3;       CHECK_EQ(clarus_clm_time(&f, an, &t), CLARUS_E_ARG);
            f.den = 2; f.num = 1; f.a = CLARUS_AN_N;   CHECK_EQ(clarus_clm_time(&f, an, &t), CLARUS_E_ARG);
            f.a = CLARUS_AN_S; f.b = 255;  CHECK_EQ(clarus_clm_time(&f, an, &t), CLARUS_E_ARG);
            f.b = CLARUS_AN_B;             CHECK_EQ(clarus_clm_time(&f, an, &t), CLARUS_E_OK);
            CHECK_EQ(clarus_clm_time(NULL, an, &t), CLARUS_E_ARG);
            CHECK_EQ(clarus_clm_time(&f, NULL, &t), CLARUS_E_ARG);
            CHECK_EQ(clarus_clm_time(&f, an, NULL), CLARUS_E_ARG);
        }
        CHECK_EQ(clarus_clm_shape(&m, 2, tf), 0);
        CHECK_EQ(clarus_clm_shape(&m, 3, tf), CLARUS_E_ARG);
        CHECK_EQ(clarus_clm_shape(&m, -1, tf), CLARUS_E_ARG);
        CHECK_EQ(clarus_clm_shape(&m, 0, NULL), CLARUS_E_ARG);
    }

    /* ---- anchors by name ---- */
    CHECK_STR(clarus_clm_anchor_name(CLARUS_AN_S), "S");
    CHECK_STR(clarus_clm_anchor_name(CLARUS_AN_F), "F");
    CHECK_STR(clarus_clm_anchor_name(CLARUS_AN_NF), "NF");
    CHECK_STR(clarus_clm_anchor_name(CLARUS_AN_YNA), "YNA");
    CHECK_STR(clarus_clm_anchor_name(CLARUS_AN_HS), "HS");
    CHECK(clarus_clm_anchor_name(CLARUS_AN_HS + 1) == NULL);
    CHECK(clarus_clm_anchor_name(-1) == NULL);
    for (int a = 0; a <= CLARUS_AN_HS; a++) {
        CHECK(memchr(clarus_clm_anchor_name(a), 0, 4) != NULL);
        CHECK_EQ(clarus_clm_anchor_find(clarus_clm_anchor_name(a)), a);
    }
    CHECK_EQ(clarus_clm_anchor_find("s"), -1);
    CHECK_EQ(clarus_clm_anchor_find(""), -1);
    CHECK_EQ(clarus_clm_anchor_find(NULL), -1);

    /* ---- the check vectors: all six hold; one made false is counted ---- */
    CHECK_EQ(clarus_clm_selfcheck(&m, &total), 0);
    CHECK_EQ(total, 6);
    CHECK_EQ(clarus_clm_selfcheck(&m, NULL), 0);
    {
        clm_check *chk = TB_TAB(blob, CLM_T_CHECK, clm_check);

        chk[0].want = 12;                               /* the tree answers 11 */
        CHECK_EQ(clarus_clm_selfcheck(&m, &total), 1);
        chk[0].want = 11;
        chk[0].entry = 1;                               /* the right value from the wrong entry */
        CHECK_EQ(clarus_clm_selfcheck(&m, &total), 1);
        chk[0].entry = 0;
        chk[3].want = (int32_t)r_one;                   /* another record, though both begin alike */
        chk[5].want = 104;
        CHECK_EQ(clarus_clm_selfcheck(&m, &total), 2);
        chk[3].want = (int32_t)r_empty;
        chk[5].want = 103;
        CHECK_EQ(clarus_clm_selfcheck(&m, &total), 0);
    }

    /* A view that was never opened answers nothing and reads nothing. */
    {
        clarus_clm none;

        memset(&none, 0, sizeof none);
        CHECK_EQ(clarus_clm_outputs(&none), 0);
        CHECK_EQ(clarus_clm_find(&none, "tree"), CLARUS_E_ARG);
        CHECK_EQ(clarus_clm_int(&none, 0, feat, &v, &e), CLARUS_E_ARG);
        CHECK(clarus_clm_record(&none, 0, feat, NULL, NULL) == NULL);
        CHECK_EQ(clarus_clm_selfcheck(&none, &total), CLARUS_E_ARG);
        CHECK_EQ(clarus_clm_entries(&none, 0), 0);
    }
    free(blob);
    return clarus_test_end();
}
