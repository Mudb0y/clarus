/*
 * tests/unit/t_clm_blob.h -- compiled models made by hand, for the unit tests of the evaluator.
 *
 * The tests of src/pack/clm.c must not depend on the data compiler: a blob is laid out here
 * table by table, in the layout of src/pack/clm_int.h, by a writer that shares no code with
 * tools/datac/kind_model.c. Both writers follow src/pack/clm_int.h and docs/FORMATS.md.
 */
#ifndef CLARUS_T_CLM_BLOB_H
#define CLARUS_T_CLM_BLOB_H

#include <stdlib.h>
#include <string.h>

#include "pack/clm.h"
#include "pack/clm_int.h"
#include "pack/pack.h"

typedef struct tb {
    uint8_t *tab[CLM_T_N];
    uint32_t n[CLM_T_N], cap[CLM_T_N];
} tb;

/* Room for `count` more elements of table t, zeroed; answers the first of them. */
static inline void *tb_add(tb *b, int t, uint32_t count)
{
    void *at;

    if (b->n[t] + count > b->cap[t]) {
        b->cap[t] = (b->n[t] + count) * 2 + 16;
        b->tab[t] = realloc(b->tab[t], (size_t)b->cap[t] * clm_elem[t]);
        if (b->tab[t] == NULL)
            abort();
    }
    at = b->tab[t] + (size_t)b->n[t] * clm_elem[t];
    memset(at, 0, (size_t)count * clm_elem[t]);
    b->n[t] += count;
    return at;
}

static inline uint32_t tb_str(tb *b, const char *s)
{
    uint32_t at = b->n[CLM_T_STR];

    memcpy(tb_add(b, CLM_T_STR, (uint32_t)strlen(s) + 1), s, strlen(s) + 1);
    return at;
}

static inline uint32_t tb_ints(tb *b, const int32_t *v, uint32_t n)
{
    uint32_t at = b->n[CLM_T_INT];

    if (n > 0)
        memcpy(tb_add(b, CLM_T_INT, n), v, (size_t)n * sizeof *v);
    return at;
}

/* A feature the model reads. */
static inline void tb_use(tb *b, int set, int kind, int domain, uint32_t pos, const char *name)
{
    clm_use *u = tb_add(b, CLM_T_USE, 1);

    u->set = (uint8_t)set;
    u->kind = (uint8_t)kind;
    u->domain = (uint8_t)domain;
    u->pos = pos;
    u->name = tb_str(b, name);
}

/* A node; answers its number in the node table. */
static inline uint32_t tb_node(tb *b, int op, int feat, int32_t arg, uint32_t no)
{
    uint32_t at = b->n[CLM_T_NODE];
    clm_node *n = tb_add(b, CLM_T_NODE, 1);

    n->op = (uint8_t)op;
    n->feat = (uint16_t)feat;
    n->arg = arg;
    n->no = no;
    return at;
}

/* A set: the values below nbits by a bit each (those listed in `in`), the others loose. */
static inline uint32_t tb_set(tb *b, uint32_t nbits, const int32_t *member, uint32_t nmember)
{
    uint32_t at = b->n[CLM_T_SET];
    clm_set s;
    uint32_t *bits;

    memset(&s, 0, sizeof s);
    s.nbits = nbits;
    s.bits = b->n[CLM_T_BITS];
    bits = tb_add(b, CLM_T_BITS, (nbits + 31) / 32);
    s.loose = b->n[CLM_T_INT];
    for (uint32_t i = 0; i < nmember; i++) {
        if (member[i] >= 0 && (uint32_t)member[i] < nbits) {
            bits[member[i] / 32] |= 1u << (member[i] % 32);
        } else {
            tb_ints(b, &member[i], 1);
            s.nloose++;
        }
    }
    memcpy(tb_add(b, CLM_T_SET, 1), &s, sizeof s);
    return at;
}

/* A record of n values; answers its number. */
static inline uint32_t tb_rec(tb *b, const int16_t *v, uint32_t n)
{
    uint32_t at;

    if (b->n[CLM_T_RECOFF] == 0)
        *(uint32_t *)tb_add(b, CLM_T_RECOFF, 1) = 0;
    at = b->n[CLM_T_RECOFF] - 1;
    if (n > 0)
        memcpy(tb_add(b, CLM_T_RECVAL, n), v, (size_t)n * sizeof *v);
    *(uint32_t *)tb_add(b, CLM_T_RECOFF, 1) = b->n[CLM_T_RECVAL];
    return at;
}

static inline uint32_t tb_shape(tb *b, const clarus_clm_tform *tf, uint32_t n)
{
    uint32_t at = b->n[CLM_T_SHAPE];
    clm_shape s;

    s.first = b->n[CLM_T_TFORM];
    s.count = n;
    if (n > 0)
        memcpy(tb_add(b, CLM_T_TFORM, n), tf, (size_t)n * sizeof *tf);
    memcpy(tb_add(b, CLM_T_SHAPE, 1), &s, sizeof s);
    return at;
}

/* A table of n1 rows and max(n2, 1) columns; keys ascending; f1, f2 the keying features'
   positions or CLM_NO_FEAT. */
static inline uint32_t tb_table(tb *b, const int32_t *k1, uint32_t n1, const int32_t *k2, uint32_t n2,
                         const int32_t *val, int f1, int f2)
{
    uint32_t at = b->n[CLM_T_TABLE];
    clm_table t;

    memset(&t, 0, sizeof t);
    t.n1 = n1;
    t.k1 = tb_ints(b, k1, n1);
    t.n2 = n2;
    t.k2 = tb_ints(b, k2, n2);
    t.val = tb_ints(b, val, n1 * (n2 > 0 ? n2 : 1));
    t.f1 = (uint16_t)f1;
    t.f2 = (uint16_t)f2;
    memcpy(tb_add(b, CLM_T_TABLE, 1), &t, sizeof t);
    return at;
}

static inline clm_opnd tb_const(int32_t v)  { clm_opnd o = { CLM_A_CONST, 0, 0, v }; return o; }
static inline clm_opnd tb_arg(int n, int neg) { clm_opnd o = { CLM_A_ARG, (uint8_t)neg, 0, n }; return o; }
static inline clm_opnd tb_acc(int neg)      { clm_opnd o = { CLM_A_ACC, (uint8_t)neg, 0, 0 }; return o; }
static inline clm_opnd tb_tab(int t)        { clm_opnd o = { CLM_A_TABLE, 0, 0, t }; return o; }
static inline clm_opnd tb_none(void)        { clm_opnd o = { CLM_A_NONE, 0, 0, 0 }; return o; }

static inline uint32_t tb_step(tb *b, int op, clm_opnd o0, clm_opnd o1, clm_opnd o2, clm_opnd o3)
{
    uint32_t at = b->n[CLM_T_STEP];
    clm_step *s = tb_add(b, CLM_T_STEP, 1);

    s->op = (uint8_t)op;
    s->o[0] = o0;
    s->o[1] = o1;
    s->o[2] = o2;
    s->o[3] = o3;
    return at;
}

/* An output; answers its number. For a tree: a = first node, bb = nodes, c = leaves. */
static inline int tb_out(tb *b, const char *name, int type, int set, int unit, uint32_t a, uint32_t bb, uint32_t c)
{
    int at = (int)b->n[CLM_T_OUT];
    clm_out *o = tb_add(b, CLM_T_OUT, 1);

    o->name = tb_str(b, name);
    o->type = (uint8_t)type;
    o->set = (uint8_t)set;
    o->unit = (uint8_t)unit;
    o->a = a;
    o->b = bb;
    o->c = c;
    return at;
}

/* A check vector: `in` is n pairs (position, value) for a tree or a table, n inputs for a form. */
static inline void tb_check(tb *b, int out, const int32_t *in, uint32_t n, bool form, int32_t want, uint32_t entry)
{
    clm_check c;

    c.out = (uint32_t)out;
    c.first = tb_ints(b, in, form ? n : 2 * n);
    c.n = n;
    c.want = want;
    c.entry = entry;
    memcpy(tb_add(b, CLM_T_CHECK, 1), &c, sizeof c);
}

/* The blob, in format 1 (its 128-byte header and fourteen tables): fresh memory (free it),
   8-byte aligned by the allocator. The feature hash is computed here as docs/FORMATS.md gives
   it, over the features in the order they were added. */
static inline uint8_t *tb_finish(tb *b, size_t *size)
{
    clm_hdr h;
    size_t at = clm_hdr_size(CLARUS_CLM_FORMAT_V1);
    uint8_t *out;
    const clm_use *use = (const clm_use *)(const void *)b->tab[CLM_T_USE];

    memset(&h, 0, sizeof h);
    memcpy(h.magic, CLM_MAGIC, 4);
    h.format = CLARUS_CLM_FORMAT_V1;
    h.bound = CLARUS_FNV_SEED;
    for (uint32_t i = 0; i < b->n[CLM_T_USE]; i++) {
        clarus_clm_feat f;

        f.name = (const char *)b->tab[CLM_T_STR] + use[i].name;
        f.kind = use[i].kind;
        f.domain = use[i].domain;
        h.bound = clarus_clm_feat_hash(h.bound, use[i].set, (int)use[i].pos, &f);
    }
    for (int t = 0; t < CLM_T_N_V2; t++) {
        h.tab[t].off = (uint32_t)at;
        h.tab[t].n = b->n[t];
        at += ((size_t)b->n[t] * clm_elem[t] + 3) & ~(size_t)3;
    }
    h.size = (uint32_t)at;
    out = calloc(1, at);
    if (out == NULL)
        abort();
    memcpy(out, &h, clm_hdr_size(CLARUS_CLM_FORMAT_V1));
    for (int t = 0; t < CLM_T_N_V2; t++) {
        if (b->n[t] > 0)
            memcpy(out + h.tab[t].off, b->tab[t], (size_t)b->n[t] * clm_elem[t]);
        free(b->tab[t]);
    }
    memset(b, 0, sizeof *b);
    *size = at;
    return out;
}

/* Table t of a finished blob, for a test that goes on to damage it. */
#define TB_TAB(blob, t, type) \
    ((type *)(void *)((uint8_t *)(blob) + ((const clm_hdr *)(const void *)(blob))->tab[t].off))
#define TB_HDR(blob) ((clm_hdr *)(void *)(blob))

#endif /* CLARUS_T_CLM_BLOB_H */
