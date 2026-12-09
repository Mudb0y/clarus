/*
 * pack/clm_int.h -- the layout of a compiled model. Private to src/pack.
 *
 * Besides pack/clm.c only three things include this: tools/datac/kind_model.c, which writes the
 * layout; the data compiler's listing of a pack; and the unit tests of the evaluator, which build
 * blobs by hand. Everything else sees a model through pack/clm.h. docs/FORMATS.md describes the
 * same layout in words.
 *
 * A compiled model is a header and fourteen tables, little-endian, 4-byte aligned, addressed by
 * offsets from the start of the blob and never by pointers. Indices between tables are element
 * numbers. A change here changes CLARUS_CLM_FORMAT.
 *
 * Layer 1.
 */
#ifndef CLARUS_CLM_INT_H
#define CLARUS_CLM_INT_H

#include "pack/clm.h"

#define CLM_MAGIC "CLMB"

enum {                      /* the tables, in the order of clm_hdr.tab                            */
    CLM_T_USE = 0,          /* clm_use        the features read, in the order the text lists them */
    CLM_T_OUT,              /* clm_out        the outputs, in the order the text defines them     */
    CLM_T_NODE,             /* clm_node       tree nodes; a tree is a run of them in pre-order    */
    CLM_T_SET,              /* clm_set        the sets a node may test                            */
    CLM_T_BITS,             /* uint32_t       the bit masks of the sets                           */
    CLM_T_RECOFF,           /* uint32_t       where each record starts in CLM_T_RECVAL, and the
                                              end of the last: records + 1 numbers, or none       */
    CLM_T_RECVAL,           /* int16_t        the values of the pooled records                    */
    CLM_T_SHAPE,            /* clm_shape      shapes: runs of time forms                          */
    CLM_T_TFORM,            /* clarus_clm_tform  time forms                                          */
    CLM_T_STEP,             /* clm_step       the steps of the forms                              */
    CLM_T_TABLE,            /* clm_table      tables                                              */
    CLM_T_INT,              /* int32_t        the sets' loose values; table keys and cells; the
                                              inputs of the check vectors                         */
    CLM_T_CHECK,            /* clm_check      check vectors                                       */
    CLM_T_STR,              /* char           names, each zero-terminated                         */
    CLM_T_N
};

typedef struct clm_span {
    uint32_t off;           /* bytes from the start of the blob; a multiple of 4                  */
    uint32_t n;             /* elements                                                           */
} clm_span;

typedef struct clm_hdr {
    char     magic[4];      /* "CLMB"                                                             */
    uint32_t format;        /* CLARUS_CLM_FORMAT                                                     */
    uint32_t size;          /* bytes, header included                                             */
    uint32_t bound;         /* clarus_clm_feat_hash chained over CLM_T_USE from CLARUS_FNV_SEED         */
    clm_span tab[CLM_T_N];
} clm_hdr;                  /* 128 bytes */

typedef struct clm_use {
    uint8_t  set;           /* feature set (model/feat_schema.h clarus_featset)                      */
    uint8_t  kind;          /* CLARUS_FK_CAT 0, CLARUS_FK_INT 1                                         */
    uint8_t  domain;        /* clarus_feat_domain; 0 for an integer                                  */
    uint8_t  reserved;
    uint32_t pos;           /* the position the compiler bound the name to                        */
    uint32_t name;          /* in CLM_T_STR                                                       */
} clm_use;                  /* 12 bytes */

enum { CLM_O_TREE_INT = 1, CLM_O_TREE_REC, CLM_O_TABLE, CLM_O_FORM };
enum { CLM_U_INT = 0, CLM_U_MS = 1 };       /* clm_out.unit: what the compiler held the values to */
#define CLM_NO_SET 0xFFu

typedef struct clm_out {
    uint32_t name;          /* in CLM_T_STR                                                       */
    uint8_t  type;          /* CLM_O_*                                                            */
    uint8_t  set;           /* the feature set a tree or a keyed table reads; else CLM_NO_SET     */
    uint8_t  unit;          /* CLM_U_*                                                            */
    uint8_t  reserved;
    uint32_t a;             /* tree: first node.   table: the table.   form: first step           */
    uint32_t b;             /* tree: node count.   table: 0.           form: step count           */
    uint32_t c;             /* tree: leaf count.   table: 0.           form: input count          */
} clm_out;                  /* 20 bytes */

enum { CLM_N_LEAF = 0, CLM_N_IN, CLM_N_LT, CLM_N_EQ };

/* A tree in pre-order: the node after a test is where the walk goes when the test holds, and
   `no` is where it goes when it does not. Both lie after the test, so a walk only goes forward. */
typedef struct clm_node {
    uint8_t  op;            /* CLM_N_*                                                            */
    uint8_t  reserved;
    uint16_t feat;          /* test: the feature's position in the tree's set                     */
    int32_t  arg;           /* IN: the set.  LT: the threshold.  EQ: the value.
                               LEAF: the integer, or the record                                   */
    uint32_t no;            /* test: the node taken when the test fails, as a node number of the
                               whole table.  LEAF: its number among the tree's leaves             */
} clm_node;                 /* 12 bytes */

/* A set of feature values: the values 0..nbits-1 by a bit each, any others listed loose. */
typedef struct clm_set {
    uint32_t nbits;
    uint32_t bits;          /* first word in CLM_T_BITS; (nbits + 31) / 32 words                  */
    uint32_t nloose;
    uint32_t loose;         /* first value in CLM_T_INT                                           */
} clm_set;                  /* 16 bytes */

typedef struct clm_shape {
    uint32_t first;         /* in CLM_T_TFORM                                                     */
    uint32_t count;         /* at most CLARUS_CLM_SHAPE_MAX                                          */
} clm_shape;                /* 8 bytes */

#define CLM_NO_FEAT 0xFFFFu

/* A table: n1 rows by max(n2, 1) columns of int32, row after row. The keys of each axis are
   in ascending order. */
typedef struct clm_table {
    uint32_t n1, k1;        /* row keys: how many, and the first in CLM_T_INT                     */
    uint32_t n2, k2;        /* column keys; n2 == 0 for a table with one key                      */
    uint32_t val;           /* the first cell in CLM_T_INT                                        */
    uint16_t f1, f2;        /* the features that key it as an output: positions in the output's
                               set, or CLM_NO_FEAT                                                */
} clm_table;                /* 24 bytes */

enum { CLM_F_SCALE = 1, CLM_F_ADD, CLM_F_CLAMP, CLM_F_SELECT, CLM_F_LOOKUP, CLM_F_DSCALE };
enum { CLM_A_NONE = 0, CLM_A_CONST, CLM_A_ARG, CLM_A_ACC, CLM_A_TABLE };

typedef struct clm_opnd {
    uint8_t  kind;          /* CLM_A_*                                                            */
    uint8_t  neg;           /* 1: the operand's value is negated                                  */
    uint16_t reserved;
    int32_t  v;             /* CONST: the value.  ARG: which input.  TABLE: which table           */
} clm_opnd;                 /* 8 bytes */

/* One step of a form, on the running value x:
     SCALE   x = trunc(x * o[0] / o[1])
     ADD     x = x + o[0]
     CLAMP   x = max(o[0], min(o[1], x))
     SELECT  x = o[0] < o[1] ? o[2] : o[3]
     LOOKUP  x = table o[0] at key o[1], or at keys o[1], o[2]
     DSCALE  x = x * o[0] / 10^o[1], rounded to the nearest whole number, halves away from 0;
             o[1] is a written number from 0 to 9 (the later lineage's decimal fractions)        */
typedef struct clm_step {
    uint8_t  op;            /* CLM_F_*                                                            */
    uint8_t  reserved[3];
    clm_opnd o[4];
} clm_step;                 /* 36 bytes */

#define CLM_NO_ENTRY 0xFFFFFFFFu

/* A check vector. For a tree or a table the inputs are n pairs (position, value) in CLM_T_INT
   and every feature not named is 0; for a form they are its n inputs. */
typedef struct clm_check {
    uint32_t out;
    uint32_t first;         /* in CLM_T_INT                                                       */
    uint32_t n;
    int32_t  want;          /* the integer, or the record                                         */
    uint32_t entry;         /* the entry the answer must come from, or CLM_NO_ENTRY               */
} clm_check;                /* 20 bytes */

_Static_assert(sizeof(clm_hdr) == 128, "clm_hdr layout");
_Static_assert(sizeof(clm_use) == 12, "clm_use layout");
_Static_assert(sizeof(clm_out) == 20, "clm_out layout");
_Static_assert(sizeof(clm_node) == 12, "clm_node layout");
_Static_assert(sizeof(clm_set) == 16, "clm_set layout");
_Static_assert(sizeof(clm_shape) == 8, "clm_shape layout");
_Static_assert(sizeof(clm_table) == 24, "clm_table layout");
_Static_assert(sizeof(clm_opnd) == 8, "clm_opnd layout");
_Static_assert(sizeof(clm_step) == 36, "clm_step layout");
_Static_assert(sizeof(clm_check) == 20, "clm_check layout");
_Static_assert(sizeof(clarus_clm_tform) == 8, "clarus_clm_tform layout");

/* The size of one element of each table. */
static const uint8_t clm_elem[CLM_T_N] = {
    sizeof(clm_use), sizeof(clm_out), sizeof(clm_node), sizeof(clm_set), sizeof(uint32_t),
    sizeof(uint32_t), sizeof(int16_t), sizeof(clm_shape), sizeof(clarus_clm_tform), sizeof(clm_step),
    sizeof(clm_table), sizeof(int32_t), sizeof(clm_check), 1
};

#endif /* CLARUS_CLM_INT_H */
