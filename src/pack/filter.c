/*
 * pack/filter.c -- invertible section decoders for bundled embedded language packs.
 *
 * Contract: pack/filter.h. Reconstructs the exact uncompressed section pool byte-for-byte from a
 * CF01 stream and optional entropy-coded suffix. Every read, write, allocation, and loop
 * bound is checked; Layer 1 only (depends solely on base and pack headers).
 */
#include <stdlib.h>
#include <string.h>

#include "base/scratch.h"
#include "base/utf8.h"
#include "pack/clm_int.h"
#include "pack/filter.h"
#include "pack/lex_letters.h"
#include "pack/lex_rewrite.h"
#include "pack/schema.h"
#include "pack/tree.h"

static const char fl_b64[65] =
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz+/";

static uint16_t fl_rd16(const uint8_t *p)
{
    return (uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
}

static uint32_t fl_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void fl_wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void fl_wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static bool fl_rd_uleb(const uint8_t *buf, size_t len, size_t *pos, uint32_t *out)
{
    size_t p = *pos;
    uint32_t v = 0;

    for (unsigned sh = 0; sh < 35; sh += 7) {
        uint8_t b;

        if (p >= len)
            return false;
        b = buf[p++];
        if (sh == 28 && (b & 0xF0u) != 0)
            return false;
        v |= (uint32_t)(b & 0x7Fu) << sh;
        if ((b & 0x80u) == 0) {
            *pos = p;
            *out = v;
            return true;
        }
    }
    return false;
}

static uint32_t fl_uleb_len(uint32_t v)
{
    uint32_t n = 1;

    while (v >= 0x80u) {
        v >>= 7;
        n++;
    }
    return n;
}

static size_t fl_wr_uleb(uint8_t *dst, uint32_t v)
{
    size_t n = 0;

    while (v >= 0x80u) {
        dst[n++] = (uint8_t)((v & 0x7Fu) | 0x80u);
        v >>= 7;
    }
    dst[n++] = (uint8_t)v;
    return n;
}

static size_t fl_fmt_i16(int16_t v, uint8_t out[8])
{
    uint8_t rev[8];
    uint32_t u;
    size_t n = 0, k = 0;

    if (v < 0) {
        out[n++] = '-';
        u = (uint32_t)(-(int32_t)v);
    } else {
        u = (uint32_t)v;
    }
    do {
        rev[k++] = (uint8_t)('0' + (u % 10u));
        u /= 10u;
    } while (u > 0);
    while (k > 0)
        out[n++] = rev[--k];
    return n;
}

/* ---- CLM2 decoder ---------------------------------------------------------------------------- */

/* Earlier byte streams need the guards and answers interleaved. */
static bool unfilter_byte_rows(uint32_t format, const uint8_t *bits, uint32_t count,
                               const uint8_t *values, uint32_t nvalues, uint8_t *code, uint32_t len,
                               clm_answers *answers, clm_guard_columns *guards)
{
    unsigned shift = clm_feature_shift(format);
    unsigned mask = (1u << shift) - 1u;
    bool compact = clm_short_format(format);
    uint32_t pos = 0, v = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (bits[i / 8] & (128u >> (i & 7u))) {
            if (v == nvalues || values[v] >= 128)
                return false;
            if (answers) {
                uint8_t tag = values[v++];
                int32_t arg;
                if (!clm_literal(values, nvalues, &v, tag, &arg))
                    return false;
                unsigned width = clarus_clm_intern(answers, i, arg, code + pos, len - pos);
                if (!width)
                    return false;
                pos += width;
            } else {
                unsigned n = values[v] < 48 ? 1u : values[v] < 125 ? 2u : values[v] < 127 ? 3u : 5u;
                if (n > nvalues - v || n > len - pos)
                    return false;
                memcpy(code + pos, values + v, n);
                pos += n;
                v += n;
            }
        } else {
            uint8_t tag, feat;
            uint32_t arg;
            if (!clm_column_guard(guards, shift, &tag, &feat, &arg) ||
                (!compact && tag >= clm_short_base(format)))
                return false;
            if (pos == len)
                return false;
            code[pos++] = tag;
            if (tag >= clm_short_base(format))
                continue;
            if ((tag & mask) == mask) {
                if (pos == len)
                    return false;
                code[pos++] = feat;
            }
            if (fl_uleb_len(arg) > len - pos)
                return false;
            pos += (uint32_t)fl_wr_uleb(code + pos, arg);
        }
    }
    return v == nvalues && pos == len;
}

static int unfilter_rows(uint32_t format, const uint8_t *bits, uint32_t count, uint32_t guards,
                         const uint8_t *ops, uint32_t nops, const uint8_t *args[3], const uint32_t sizes[3],
                         const uint8_t *values, uint32_t nvalues, uint8_t *code, uint32_t len,
                         uint8_t *index, uint32_t words, clm_answers *answers, clm_bit_writer *writer)
{
    if ((count & 7u) && (bits[count / 8] & (255u >> (count & 7u))))
        return CLARUS_E_DATA;
    clm_guard_columns columns = {
        .ops = ops, .args = args, .sizes = sizes, .remaining = guards, .nops = nops,
        .next_set = CLM_HOT_SETS
    };
    bool ok = writer ? clarus_clm_bit_columns(writer, answers, bits, values, nvalues, &columns)
                     : unfilter_byte_rows(format, bits, count, values, nvalues, code, len, answers, &columns);
    if (!ok || columns.remaining || columns.nops || columns.at[0] != sizes[0] ||
        columns.at[1] != sizes[1] || columns.at[2] != sizes[2])
        return CLARUS_E_DATA;
    if (answers && (answers->groups != clm_answer_groups(count) || answers->limit - answers->used >= 2u))
        return CLARUS_E_DATA;
    return clarus_clm_row_index(format, code, len, index, words)
         ? CLARUS_E_OK : CLARUS_E_DATA;
}

#ifdef CLARUS_LEGACY_TREES
static int unfilter_clm2_nodes(const uint8_t *bits_p, uint32_t n_nodes, uint32_t n_int,
                               const uint8_t *op_p, uint32_t len_op,
                               const uint8_t *in_p, uint32_t len_in,
                               const uint8_t *lt_p, uint32_t len_lt,
                               const uint8_t *eq_p, uint32_t len_eq,
                               const uint8_t *lf_p, uint32_t len_lf,
                               uint8_t *out, uint32_t out_len, uint8_t *yes_out,
                               uint8_t *checkpoints)
{
    uint8_t *nlen = NULL;
    uint32_t *jumps = NULL, *stack = NULL, *leaves = NULL;
    size_t opos = 0, ipos = 0, lpos = 0, epos = 0, fpos = 0;
    uint32_t seen_int = 0, sp = 0, ji = 0, out_pos = 0;
    uint32_t pending = 0, rank = 0;
    int rc = CLARUS_E_OK;

    if (n_nodes == 0) {
        if (out_len != 0 || n_int != 0 || len_op != 0 || len_in != 0 || len_lt != 0 ||
            len_eq != 0 || len_lf != 0)
            return CLARUS_E_DATA;
        return CLARUS_E_OK;
    }
    if (n_int > n_nodes || n_nodes > out_len || (uint64_t)n_nodes * sizeof *stack > SIZE_MAX)
        return CLARUS_E_DATA;
    if ((n_nodes & 7u) != 0) {
        uint8_t mask = (uint8_t)((1u << (8u - (n_nodes & 7u))) - 1u);

        if ((bits_p[n_nodes >> 3] & mask) != 0)
            return CLARUS_E_DATA;
    }

    nlen = malloc(n_nodes);
    stack = malloc((size_t)n_nodes * sizeof *stack);
    if (n_int > 0)
        jumps = malloc((size_t)n_int * sizeof *jumps);
    if (yes_out != NULL)
        leaves = malloc((size_t)n_nodes * sizeof *leaves);
    if (nlen == NULL || stack == NULL || (n_int > 0 && jumps == NULL) ||
        (yes_out != NULL && leaves == NULL)) {
        rc = CLARUS_E_NOMEM;
        goto done;
    }

    for (uint32_t k = 0; k < n_nodes; k++) {
        bool is_leaf = ((bits_p[k >> 3] >> (7u - (k & 7u))) & 1u) != 0;

        if (is_leaf) {
            uint8_t b0;
            uint32_t ll;

            if (fpos >= len_lf) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            b0 = lf_p[fpos];
            if ((b0 & 0x80u) != 0) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            ll = b0 < 0x30u ? 1u : b0 < 0x7Du ? 2u : b0 < 0x7Fu ? 3u : 5u;
            if (len_lf - fpos < ll) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            fpos += ll;
            nlen[k] = (uint8_t)(0x80u | ll);
        } else {
            uint8_t b0;
            unsigned opc;
            uint32_t hl = 1, dummy = 0;
            size_t a0;

            seen_int++;
            if (opos >= len_op) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            b0 = op_p[opos++];
            opc = (b0 >> 5) & 3u;
            if ((b0 & 0x80u) == 0 || opc == 3u) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            if ((b0 & 0x1Fu) == 31u) {
                if (opos >= len_op) {
                    rc = CLARUS_E_DATA;
                    goto done;
                }
                opos++;
                hl++;
            }
            if (opc == 0u) {
                a0 = ipos;
                if (!fl_rd_uleb(in_p, len_in, &ipos, &dummy)) {
                    rc = CLARUS_E_DATA;
                    goto done;
                }
                hl += (uint32_t)(ipos - a0);
            } else if (opc == 1u) {
                a0 = lpos;
                if (!fl_rd_uleb(lt_p, len_lt, &lpos, &dummy)) {
                    rc = CLARUS_E_DATA;
                    goto done;
                }
                hl += (uint32_t)(lpos - a0);
            } else {
                a0 = epos;
                if (!fl_rd_uleb(eq_p, len_eq, &epos, &dummy)) {
                    rc = CLARUS_E_DATA;
                    goto done;
                }
                hl += (uint32_t)(epos - a0);
            }
            nlen[k] = (uint8_t)hl;
        }
    }
    if (seen_int != n_int || opos != len_op || ipos != len_in || lpos != len_lt ||
        epos != len_eq || fpos != len_lf) {
        rc = CLARUS_E_DATA;
        goto done;
    }

    /* Back to front: the sizes of the subtrees, and so the jumps; and (format 3) the leaves of
       each, and so CLM_T_YES, which is whole in the node stream and so is never sent. */
    ji = n_int;
    for (uint32_t k = n_nodes; k-- > 0;) {
        if ((nlen[k] & 0x80u) != 0) {
            if (leaves != NULL)
                leaves[sp] = 1;
            stack[sp++] = nlen[k] & 0x7Fu;
        } else {
            uint32_t left_sz, right_sz, j;
            uint64_t tot;

            if (sp < 2u || ji == 0) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            left_sz = stack[--sp];
            right_sz = stack[--sp];
            if (left_sz == 0) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            j = left_sz - 1u;
            jumps[--ji] = j;
            tot = (uint64_t)nlen[k] + fl_uleb_len(j) + left_sz + right_sz;
            if (tot > out_len) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            if (leaves != NULL) {   /* the "yes" subtree was on top, as left_sz was */
                uint32_t yes_leaves = leaves[sp + 1], no_leaves = leaves[sp];

                fl_wr32(yes_out + (size_t)ji * 4u, yes_leaves);
                leaves[sp] = yes_leaves + no_leaves;
            }
            stack[sp++] = (uint32_t)tot;
        }
    }
    if (ji != 0) {
        rc = CLARUS_E_DATA;
        goto done;
    }
    {
        uint64_t total_sz = 0;

        for (uint32_t i = 0; i < sp; i++)
            total_sz += stack[i];
        if (total_sz != out_len) {
            rc = CLARUS_E_DATA;
            goto done;
        }
    }

    opos = ipos = lpos = epos = fpos = 0;
    ji = 0;
    for (uint32_t k = 0; k < n_nodes; k++) {
        uint32_t start = out_pos;
        bool leaf = (nlen[k] & 0x80u) != 0;
        if (leaf) {
            uint32_t ll = nlen[k] & 0x7Fu;

            memcpy(out + out_pos, lf_p + fpos, ll);
            out_pos += ll;
            fpos += ll;
        } else {
            uint8_t b0 = op_p[opos++];
            unsigned opc = (b0 >> 5) & 3u;
            uint32_t al = nlen[k] - 1u;

            out[out_pos++] = b0;
            if ((b0 & 0x1Fu) == 31u) {
                out[out_pos++] = op_p[opos++];
                al--;
            }
            if (opc == 0u) {
                memcpy(out + out_pos, in_p + ipos, al);
                ipos += al;
            } else if (opc == 1u) {
                memcpy(out + out_pos, lt_p + lpos, al);
                lpos += al;
            } else {
                memcpy(out + out_pos, eq_p + epos, al);
                epos += al;
            }
            out_pos += al;
            out_pos += (uint32_t)fl_wr_uleb(out + out_pos, jumps[ji++]);
        }
        if (checkpoints) {
            /* A test replaces one pending child with two. Each leaf
               consumes one. A new root resets the local entry number. */
            if (!pending) {
                pending = 1;
                rank = 0;
            }
            if (clm_rank_boundary(start, out_pos))
                fl_wr32(checkpoints + (size_t)clm_rank_words(start) * 4u, clm_rank_word(start, rank));
            if (leaf) {
                pending--;
                if (++rank > (1u << 28)) {
                    rc = CLARUS_E_DATA;
                    goto done;
                }
            } else {
                pending++;
            }
        }
    }
    if (out_pos != out_len || pending)
        rc = CLARUS_E_DATA;

done:
    free(leaves);
    free(jumps);
    free(stack);
    free(nlen);
    return rc;
}

#endif
/* Reverse the set rule without sorting or allocating an index. A width
   of zero repeats the previous key. A change of domain restarts at zero.
   Literal masks split the bit stream at the next byte boundary. */
CLARUS_NOINLINE static bool decode_sets(const uint8_t *src, size_t len, size_t *pos,
                                        const uint8_t *sets, uint32_t nset,
                                        uint8_t *bits, size_t size)
{
    if (nset > len - *pos)
        return false;
    const uint8_t *width = src + *pos;
    size_t p = *pos + nset;
    uint64_t key = 0;
    uint32_t prev_bits = 0;
    unsigned byte = 0, left = 0;

    for (uint32_t i = 0; i < nset; i++, sets += 8) {
        uint32_t nb = fl_rd16(sets), nl = fl_rd16(sets + 2);
        unsigned bytes = ((nb + 31u) / 32u + nl) * 4u;
        unsigned w = width[i];

        if (bytes > size)
            return false;
        if (w == SET_LITERAL) {
            if (byte || bytes > len - p)
                return false;
            memcpy(bits, src + p, bytes);
            p += bytes;
            prev_bits = left = 0;
        } else {
            if (nb == 0 || nb > 64 || w >= nb || nl > 1)
                return false;
            if (nb != prev_bits)
                key = 0;
            if (w) {
                uint64_t flip = (uint64_t)1 << (w - 1);

                key = (key ^ flip) & ~(flip - 1);
                for (unsigned j = 0; j < w - 1; j++) {
                    if (!left) {
                        if (p == len)
                            return false;
                        byte = src[p++];
                        left = 8;
                    }
                    key |= (uint64_t)(byte & 1u) << j;
                    byte >>= 1;
                    left--;
                }
            }
            prev_bits = nb;
            unsigned tail = (nb - 1) / 8u, high = (nb - 1) % 8u;
            uint64_t prefix = key >> high;

            memset(bits, 0, bytes);
            bits[tail] = (uint8_t)((1u << high) | (key & ((1u << high) - 1u)));
            for (unsigned j = tail; j > 0; j--) {
                bits[j - 1] = (uint8_t)prefix;
                prefix >>= 8;
            }
            if (nl)
                fl_wr32(bits + bytes - 4, 65535u);
        }
        bits += bytes;
        size -= bytes;
    }
    *pos = p;
    return !size && !byte;
}

#if defined(CLARUS_PROCEDURAL) || defined(CLARUS_HOST_TOOL)
/* Rebuild a steady target from the following glide. Only consider
   two-byte references and three-word records (time shape, x, y).
   A direct-mapped index bounds both memory and lookup time. A collision
   just costs an opportunity, since we also check the entire record. */
enum { MID_LIMIT = 48 + (TREE_MIDPOINT - 48) * 256, MID_SLOTS = 16384 };

static const uint8_t *target_row(const uint8_t *off, uint32_t count, bool narrow, const uint8_t *val,
                                 uint32_t length, uint32_t i)
{
    if (i >= count)
        return NULL;
    uint32_t begin = narrow ? fl_rd16(off + 2u * i) : fl_rd32(off + 4u * i);
    uint32_t end = narrow ? fl_rd16(off + 2u * (i + 1u)) : fl_rd32(off + 4u * (i + 1u));

    if (end > length || end < begin || end - begin != 3)
        return NULL;
    return val + 2u * (size_t)begin;
}

static unsigned steady_slot(uint16_t shape, uint16_t value)
{
    return ((uint32_t)shape * 0x9e3779b1u + (uint32_t)value * 0x85ebca77u) >> 18;
}

static unsigned target_id(const uint8_t *leaf)
{
    return 48u + (leaf[0] - 48u) * 256u + leaf[1];
}

int clarus_target_pairs(uint8_t *leaf, size_t size, const uint8_t *off, uint32_t offsets, bool narrow,
                        const uint8_t *val, uint32_t length, uint32_t *encoded)
{
    uint8_t *previous = NULL;
    int rc = CLARUS_E_DATA;

    if (!offsets || offsets - 1 > MID_LIMIT)
        return rc;
    uint32_t count = offsets - 1;
    uint16_t *index = calloc(MID_SLOTS, sizeof *index);

    if (!index)
        return CLARUS_E_NOMEM;
    for (uint32_t i = 48; i < count; i++) {
        const uint8_t *r = target_row(off, count, narrow, val, length, i);

        if (r && fl_rd16(r + 2) == fl_rd16(r + 4))
            index[steady_slot(fl_rd16(r), fl_rd16(r + 2))] = (uint16_t)i;
    }
#ifdef CLARUS_HOST_TOOL
    uint8_t *first = leaf;
#endif
    while (size) {
        unsigned tag = leaf[0], n = tag < 48 ? 1u : tag < 125 ? 2u : tag < 127 ? 3u : 5u;

        if (tag >= 128 || n > size || (tag == TREE_MIDPOINT && (encoded || leaf[1])))
            goto done;
        bool matched = false;
        if (previous && (encoded || previous[0] == TREE_MIDPOINT)) {
            unsigned base = n == 1 ? tag : n == 2 ? target_id(leaf) : count;
            const uint8_t *r = target_row(off, count, narrow, val, length, base);

            if (r && fl_rd16(r + 2) != fl_rd16(r + 4)) {
                int sum = (int16_t)fl_rd16(r + 2) + (int16_t)fl_rd16(r + 4);
                uint16_t mean = (uint16_t)((sum - (sum < 0)) / 2);
                unsigned id = index[steady_slot(fl_rd16(r), mean)];
                const uint8_t *steady = target_row(off, count, narrow, val, length, id);

                if (id && steady && fl_rd16(steady) == fl_rd16(r) && fl_rd16(steady + 2) == mean) {
                    if (encoded) {
                        if (id == target_id(previous)) {
                            previous[0] = TREE_MIDPOINT;
                            previous[1] = 0;
                            (*encoded)++;
                            matched = true;
                        }
                    } else {
                        previous[0] = (uint8_t)(48u + ((id - 48u) >> 8));
                        previous[1] = (uint8_t)(id - 48u);
                        matched = true;
                    }
                }
            }
            if (!encoded && !matched)
                goto done;
        }
        previous = !matched && n == 2 ? leaf : NULL;
#ifdef CLARUS_HOST_TOOL
        /* Preserve cheap repetitions in the tree coder's recent list. */
        if (encoded && previous) {
            for (size_t i = 1; i <= 40 && i <= (size_t)(leaf - first); i++)
                if (memcmp(leaf - i, leaf, 2) == 0) {
                    previous = NULL;
                    break;
                }
        }
#endif
        leaf += n;
        size -= n;
    }
    if (!previous || previous[0] != TREE_MIDPOINT)
        rc = CLARUS_E_OK;
done:
    free(index);
    return rc;
}
#endif

/* Model formats 2 through 4 carry the original header. For formats 3
   and 4 unfilter_clm2_nodes rebuilds CLM_T_YES from the bytecode. */
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
/* Each column has a private end. The output directory supplies the
   destination range of each program in INT, in words. */
typedef struct pitch_column {
    const uint8_t *src;
    uint32_t pos, end;
    uint8_t bits, left;
    uint8_t layout;
} pitch_column;

static bool pc_copy(pitch_column *c, uint8_t *dst, uint32_t size)
{
    if (size > c->end - c->pos)
        return false;
    memcpy(dst, c->src + c->pos, size);
    c->pos += size;
    return true;
}

static bool pc_field(pitch_column *c, unsigned width, uint8_t *value)
{
    if (!c->left) {
        if (!pc_copy(c, &c->bits, 1))
            return false;
        c->left = 8;
    }
    *value = (uint8_t)(c->bits & ((1u << width) - 1u));
    c->bits = (uint8_t)(c->bits >> width);
    c->left = (uint8_t)(c->left - width);
    return true;
}

static bool pc_number(pitch_column *c, uint32_t *value)
{
    return clm_read_uleb(c->src, c->end, &c->pos, value);
}

static bool pc_write(uint8_t *p, uint32_t len, uint32_t *at, uint32_t v)
{
    if (fl_uleb_len(v) > len - *at)
        return false;
    *at += (uint32_t)fl_wr_uleb(p + *at, v);
    return true;
}

static bool pc_id(pitch_column *c, unsigned tests, unsigned *next, uint32_t *id)
{
    uint32_t n;
    if (c->layout >= PC_LAYOUT_JOINED) {
        /* Starting at the final byte, a preceding continuation bit
           belongs to this number. IDs plus one fit in 16 bits. */
        if (!c->end || (n = c->src[--c->end]) >= 128u)
            return false;
        while (c->end && (c->src[c->end - 1] & 128u)) {
            if (!n || n > (UINT16_MAX >> 7))
                return false;
            n = (n << 7) | (c->src[--c->end] & 127u);
        }
    } else if (!pc_number(c, &n))
        return false;
    if (c->layout >= PC_LAYOUT_RELATIVE) {
        *id = n;
        return n < tests;
    }
    *id = n ? n - 1u : *next;
    if (*id >= tests)
        return false;
    if (*id >= *next)
        *next = *id + 1u;
    return true;
}

/* A diagnostic either names a literal predicate or reuses one
   from this program. The reverse pass has already checked every
   integer in the run. Only accept offsets to integer boundaries. */
static bool pc_reference(pitch_column *refs, const uint8_t *run, uint32_t size,
                         uint32_t *cursor, unsigned tests, uint32_t *id)
{
    uint32_t token;
    if (!pc_number(refs, &token))
        return false;
    if (token >= PC_REF_LITERAL) {
        *id = token - PC_REF_LITERAL;
        return *id < tests;
    }
    int64_t at = (int64_t)*cursor + clm_zz_decode(token);
    if (at < 0 || at >= size || (at && (run[at - 1] & 128u)))
        return false;
    *cursor = (uint32_t)at;
    return clm_read_uleb(run, size, cursor, id) && *id < tests;
}

/* A pair of ones emits three clauses and continues. Bound the
   sum before reading another pair, including on malformed input. */
static bool pc_drop(pitch_column *cols, uint8_t layout, unsigned *drop)
{
    uint8_t value;
    if (layout < PC_LAYOUT_SHORT_DROPS) {
        if (!pc_field(&cols[PC_DROP], 4, &value) ||
            (value == 15 && (!pc_copy(&cols[PC_LONG_DROP], &value, 1) || value < 15)))
            return false;
        *drop = value;
        return value <= CLM_STREAM;
    }
    *drop = 0;
    do {
        if (!pc_field(&cols[PC_DROP], 2, &value))
            return false;
        *drop += value;
        if (*drop > CLM_STREAM)
            return false;
    } while (value == 3);
    return true;
}

static bool pc_result(pitch_column *cols, unsigned type, uint32_t *value)
{
    if (type == CLM_O_HEIGHT) {
        uint8_t lo, hi;
        if (!pc_copy(&cols[PC_HEIGHT_LOW], &lo, 1) || !pc_copy(&cols[PC_HEIGHT_HIGH], &hi, 1))
            return false;
        *value = lo + 256u * hi;
        if (*value > 2u * INT16_MAX)
            return false;
    } else if (!pc_number(&cols[PC_VALUE], value) ||
               *value > (type == CLM_O_COUNT ? CLM_MAX_COUNT : UINT32_MAX / 2u)) {
        return false;
    }
    if (clm_tagged_blocks(type))
        *value *= 2;
    return true;
}

static bool pc_prepend(uint8_t *p, uint32_t *pos, uint32_t value)
{
    uint32_t n = fl_uleb_len(value);
    if (n > *pos)
        return false;
    *pos -= n;
    fl_wr_uleb(p + *pos, value);
    return true;
}

/* Rebuild from the unconditional return back to the first instruction.
   A closing marker saves the destination of the matching test. Several
   nested blocks may end at the same return. No jump lengths are stored. */
CLARUS_NOINLINE static bool decode_block(pitch_column *cols, pitch_column *ids, uint8_t *p, uint32_t pos,
                                        unsigned type, unsigned tests, unsigned *next)
{
    uint32_t ends[CLM_STREAM], value;
    unsigned depth = 0;
    if (!pc_result(cols, type, &value) || !pc_prepend(p, &pos, value))
        return false;
    while (pos) {
        uint8_t tag;
        if (!pc_field(&cols[PC_OP], 2, &tag))
            return false;
        if (tag < PC_OPEN) {
            if (depth == CLM_STREAM)
                return false;
            ends[depth++] = pos;
            if (tag == PC_RETURN && (!pc_result(cols, type, &value) || !pc_prepend(p, &pos, value)))
                return false;
        } else {
            uint32_t id;
            if (!depth || !pc_id(ids, tests, next, &id))
                return false;
            uint32_t span = ends[--depth] - pos;
            uint32_t op = 2 * id + tag - PC_OPEN;
            value = clm_tagged_blocks(type) ? 2 * op + 1 : CLM_MAX_COUNT + 1 + op;
            if (!span || !pc_prepend(p, &pos, span) || !pc_prepend(p, &pos, value))
                return false;
        }
    }
    return depth == 0;
}

static bool decode_point(pitch_column *cols, uint8_t *p, uint32_t len, unsigned type, uint32_t entries, uint8_t layout)
{
    uint32_t at = 4, bytes;
    unsigned next = 0;
    if (len < 4 || !clm_entry_count(type, entries, len) || !pc_copy(&cols[PC_META], p, 4))
        return false;
    if (!p[2]) {
        if (len < 8 || !pc_copy(&cols[PC_META], p + 4, 4))
            return false;
        at = 8;
    }
    unsigned tests = p[1] + (at == 8 ? 256u * p[5] : 0u);
    if (tests > (len - at) / 4u)
        return false;
    for (unsigned i = 0; i < tests; i++)
        for (unsigned j = PC_FEATURE; j <= PC_ARG_HIGH; j++)
            if (!pc_copy(&cols[j], p + at++, 1))
                return false;
    if (type == CLM_O_BAND) {
        /* Read the dimensions before multiplying the table size by four.
           A compact three-column table also has at least two words. */
        if (len - at < 8 || !pc_copy(&cols[PC_META], p + at, 8))
            return false;
        uint32_t table[] = { fl_rd32(p + at), fl_rd32(p + at + 4) };
        uint32_t words = clm_band_words(table);
        if (!clm_band_levels(table) || !clm_band_columns(table) || words > (len - at) / 4u ||
            !pc_copy(&cols[PC_META], p + at + 8, 4u * words - 8))
            return false;
        at += 4u * words;
    }
    /* Both band blocks share a bounded view. Keep the original
       length so the diagnostic pass can reuse the same bytes. */
    pitch_column run = { 0 };
    uint32_t size = 0;
    if (layout >= PC_LAYOUT_JOINED) {
        pitch_column *stream = &cols[PC_TRACE];
        if (!pc_number(&cols[PC_SKIP], &size) || size > stream->end - stream->pos)
            return false;
        run.src = stream->src + stream->pos;
        run.end = size;
        run.layout = layout;
        stream->pos += size;
    }
    for (unsigned block = 0; block < (type == CLM_O_BAND ? 2u : 1u); block++) {
        if (!pc_number(&cols[PC_META], &bytes) || !bytes || !pc_write(p, len, &at, bytes) || bytes > len - at)
            return false;
        if (layout >= PC_LAYOUT_PAIRED) {
            pitch_column *ids = layout >= PC_LAYOUT_JOINED ? &run : &cols[PC_ID];
            if (!decode_block(cols, ids, p + at, bytes, type, tests, &next))
                return false;
            at += bytes;
            continue;
        }
        uint32_t end = at + bytes;
        while (at < end) {
            uint8_t op;
            uint32_t id, value;
            if (!pc_field(&cols[PC_OP], 2, &op) || op > 2)
                return false;
            if (op) {
                uint32_t span;
                if (!pc_id(&cols[PC_ID], tests, &next, &id))
                    return false;
                uint32_t arg = 2 * id + op - 1u;
                value = clm_tagged_blocks(type) ? 2 * arg + 1 : CLM_MAX_COUNT + 1 + arg;
                if (!pc_write(p, end, &at, value) || !pc_number(&cols[PC_SKIP], &span) || !span ||
                    !pc_write(p, end, &at, span) || span > end - at)
                    return false;
            } else {
                if (!pc_result(cols, type, &value) || !pc_write(p, end, &at, value))
                    return false;
            }
        }
    }
    if (run.end)
        return false;
    if (!clm_tagged_blocks(type))
        return pc_copy(&cols[PC_META], p + at, len - at);

    next = 0;
    uint32_t cursor = 0;
    for (uint32_t j = 1; j < entries; j++) {
        uint32_t id;
        unsigned drop;
        bool ok = layout >= PC_LAYOUT_RELATIVE
            ? pc_reference(&cols[PC_ID], run.src, size, &cursor, tests, &id)
            : pc_id(&cols[PC_TRACE], tests, &next, &id);
        if (!ok || !pc_drop(cols, layout, &drop) ||
            !pc_write(p, len, &at, 4 * id + (drop < 3 ? drop : 3)))
            return false;
        if (drop >= 3) {
            if (at == len)
                return false;
            p[at++] = (uint8_t)(drop - 3);
        }
    }
    if (len - at > 3)
        return false;
    memset(p + at, 0, len - at);
    return true;
}

CLARUS_NOINLINE static bool decode_contours(const uint8_t *src, size_t len, size_t *at,
                                           const uint8_t *dir, uint32_t count, uint8_t *ints, uint32_t words,
                                           bool bands)
{
    pitch_column cols[PC_COLUMNS] = { 0 };
    bool found_band = false;
    uint8_t layout = PC_LAYOUT_EXPLICIT;
    while (*at < len && src[*at] == 0) {
        if (layout == PC_LAYOUT_SHORT_DROPS)
            return false;
        layout++;
        (*at)++;
    }
    uint32_t used = 0;
    for (unsigned i = 0; i < PC_COLUMNS; i++)
        if (!fl_rd_uleb(src, len, at, &cols[i].end))
            return false;
    for (unsigned i = 0; i < PC_COLUMNS; i++) {
        if (cols[i].end > len - *at)
            return false;
        cols[i].src = src + *at;
        cols[i].pos = 0;
        *at += cols[i].end;
    }

    if (layout == PC_LAYOUT_JOINED && cols[PC_ID].end)
        return false;
    for (uint32_t i = 0; i < count; i++, dir += sizeof(clm_out)) {
        if (!clm_blocks(dir[4]) || (!bands && dir[4] == CLM_O_BAND))
            continue;
        uint32_t start = fl_rd32(dir + 8), size = fl_rd32(dir + 12);
        if (start > words || size > words - start)
            return false;
        if (start < used) {
            if (size > used - start)
                return false;
            continue;
        }
        if (!pc_copy(&cols[PC_META], ints + 4u * used, 4u * (start - used)) ||
            !decode_point(cols, ints + 4u * start, 4u * size, dir[4], fl_rd32(dir + 16), layout))
            return false;
        found_band |= dir[4] == CLM_O_BAND;
        used = start + size;
    }
    if (bands != found_band || !used || !pc_copy(&cols[PC_META], ints + 4u * used, 4u * (words - used)))
        return false;
    for (unsigned i = 0; i < PC_COLUMNS; i++)
        if (cols[i].pos != cols[i].end || cols[i].bits)
            return false;
    return true;
}
#endif

CLARUS_NOINLINE static int unfilter_clm2(const uint8_t *src, size_t enc_len, uint8_t *dst, size_t raw_len,
                                          const uint8_t *tree, size_t tree_len, uint8_t codec)
{
    uint32_t toff[CLM_T_N], tn[CLM_T_N];
    uint64_t tbytes[CLM_T_N];
    uint32_t n_nodes, n_int, len_op, len_in, len_lt, len_eq, len_lf, len_bits, format, hsize;
    int ntab;
    size_t pos;
    int rc;

    if (enc_len < 8u)
        return CLARUS_E_DATA;
    format = fl_rd32(src + 4);
    if (memcmp(src, CLM_MAGIC, 4) != 0 || !clm_is_code(format))
        return CLARUS_E_DATA;
    hsize = clm_hdr_size(format);
    ntab = clm_tables(format);
    if (enc_len < (size_t)hsize + 28u || raw_len < hsize || fl_rd32(src + 8) != raw_len)
        return CLARUS_E_DATA;

    memset(tn, 0, sizeof tn);
    memset(toff, 0, sizeof toff);
    memset(tbytes, 0, sizeof tbytes);
    for (int t = 0; t < ntab; t++) {
        toff[t] = fl_rd32(src + 16u + (size_t)t * 8u);
        tn[t] = fl_rd32(src + 20u + (size_t)t * 8u);
        tbytes[t] = clm_table_bytes(format, t, tn[t]);
        if ((toff[t] & 3u) != 0 || toff[t] > raw_len || tbytes[t] > raw_len - toff[t])
            return CLARUS_E_DATA;
        if (tn[t] > 0 && toff[t] < hsize)
            return CLARUS_E_DATA;
    }

    unsigned mask_bits = 0;
    if (clm_sound_format(format)) {
        mask_bits = tn[CLM_T_SET] >> CLM_SET_SHIFT;
        tn[CLM_T_SET] &= CLM_SET_LIMIT - 1u;
        if (!mask_bits || !tn[CLM_T_SET])
            return CLARUS_E_DATA;
    }
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
    bool bands = (codec & CLARUS_PK_BANDS) != 0;
    codec &= (uint8_t)~CLARUS_PK_BANDS;
    bool columns = bands || codec == CLARUS_PK_CODEC_CONTOURS;
    if (columns && (!clm_has_ranks(format) || !tn[CLM_T_INT] ||
                    (codec == CLARUS_PK_CODEC_CONTOURS && tn[CLM_T_NODE]) ||
                    toff[CLM_T_OUT] + tbytes[CLM_T_OUT] > toff[CLM_T_INT]))
        return CLARUS_E_DATA;
#endif
    memset(dst, 0, raw_len);
    memcpy(dst, src, hsize);

    pos = hsize;
    n_nodes = fl_rd32(src + pos);      pos += 4;
    n_int   = fl_rd32(src + pos);      pos += 4;
    len_op  = fl_rd32(src + pos);      pos += 4;
    len_in  = fl_rd32(src + pos);      pos += 4;
    len_lt  = fl_rd32(src + pos);      pos += 4;
    len_eq  = fl_rd32(src + pos);      pos += 4;
    len_lf  = fl_rd32(src + pos);      pos += 4;

    len_bits = n_nodes == 0 ? 0u : (uint32_t)(((uint64_t)n_nodes + 7u) / 8u);
    if (format == CLARUS_CLM_FORMAT && tn[CLM_T_YES] != n_int)
        return CLARUS_E_DATA;
    if (format == CLARUS_CLM_FORMAT_INDEXED && tn[CLM_T_YES] != clm_rank_words(tn[CLM_T_NODE]))
        return CLARUS_E_DATA;
    /* All fields except the shape bits come from NODE. Tree tests
       include jumps while ordered rows store just the operands. */
    bool rows = clm_row_format(format);
    bool compact = clm_short_format(format);
    bool pooled = clm_answer_format(format);
    uint64_t payload = (uint64_t)len_op + len_in + len_lt + len_eq + len_lf;
#ifndef CLARUS_LEGACY_TREES
    if (!rows && tn[CLM_T_NODE])
        return CLARUS_E_DATA;
#endif
    bool split = clm_bit_rows(format);
    if (n_int > n_nodes)
        return CLARUS_E_DATA;
    /* A pooled answer holds a one- or two-byte ID in bytecode and a
       literal of up to three bytes in the compressed column. */
    uint64_t max_payload = tn[CLM_T_NODE] + (pooled ? 2ull * (n_nodes - n_int) : 0);
    clm_bit_header layout = { .count = n_nodes };
    const uint8_t *lengths = NULL;
    if (split) {
        if (enc_len - pos < 8 || !n_nodes || !pooled)
            return CLARUS_E_DATA;
        layout.guard_bits = fl_rd32(src + pos);
        layout.answer_bits = fl_rd32(src + pos + 4);
        pos += 8;
        if (clarus_clm_bit_size(&layout) + clm_prefix_bytes(format) != tn[CLM_T_NODE] ||
            layout.guard_bits > CLM_BIT_OFFSET)
            return CLARUS_E_DATA;
        if (clm_prefix_format(format)) {
            if (enc_len - pos < CLM_CODE_BYTES)
                return CLARUS_E_DATA;
            lengths = src + pos;
            pos += CLM_CODE_BYTES;
        }
        /* A guard has a tag, at most one feature and up to three
           ULEB bytes. Pooled literals fit in three bytes. */
        max_payload = 3ull * n_nodes + 2ull * n_int;
    } else if (n_nodes > tn[CLM_T_NODE]) {
        return CLARUS_E_DATA;
    }
    if ((rows ? payload > max_payload || tn[CLM_T_YES] != clm_row_words(format, n_nodes)
              : payload + n_int > tn[CLM_T_NODE]) || payload + len_bits > SIZE_MAX)
        return CLARUS_E_DATA;
    size_t bytes = (size_t)payload + len_bits;
    const uint8_t *data = src + pos;
    uint8_t *expanded = NULL;

    if (!tree) {
        if (bytes > enc_len - pos)
            return CLARUS_E_DATA;
        pos += bytes;
    }

    bool predict_masks = clm_mask_format(format) &&
                         (codec & ~CLARUS_PK_TARGET_PAIRS) == CLARUS_PK_CODEC_TREE_SETS;
    if (clm_mask_format(format) && pooled != (tn[CLM_T_BITS] != 0))
        return CLARUS_E_DATA;
    if (predict_masks) {
        if (!tree || !tn[CLM_T_SET])
            return CLARUS_E_DATA;
    } else if (mask_bits) {
        if (tbytes[CLM_T_SET] > enc_len - pos)
            return CLARUS_E_DATA;
        memcpy(dst + toff[CLM_T_SET], src + pos, (size_t)tbytes[CLM_T_SET]);
        pos += (size_t)tbytes[CLM_T_SET];
    } else if (clm_mask_format(format)) {
        if (tbytes[CLM_T_SET] > enc_len - pos)
            return CLARUS_E_DATA;
        uint8_t *sp = dst + toff[CLM_T_SET];
        unsigned width = clm_elem_size(format, CLM_T_SET);
        for (unsigned j = 0; j < width; j++)
            for (uint32_t i = 0; i < tn[CLM_T_SET]; i++)
                sp[(size_t)i * width + j] = src[pos++];
    } else if (tn[CLM_T_SET] > 0) {
        uint8_t *sp = dst + toff[CLM_T_SET];
        uint64_t wacc = 0;

        for (uint32_t i = 0; i < tn[CLM_T_SET]; i++) {
            uint32_t nb = 0;

            if (!fl_rd_uleb(src, enc_len, &pos, &nb) || nb > 65535u)
                return CLARUS_E_DATA;
            fl_wr16(sp + (size_t)i * 8u, (uint16_t)nb);
        }
        for (uint32_t i = 0; i < tn[CLM_T_SET]; i++) {
            uint32_t nl = 0;
            uint32_t nb = fl_rd16(sp + (size_t)i * 8u);

            if (!fl_rd_uleb(src, enc_len, &pos, &nl) || nl > 65535u)
                return CLARUS_E_DATA;
            fl_wr16(sp + (size_t)i * 8u + 2u, (uint16_t)nl);
            if (wacc > UINT32_MAX)
                return CLARUS_E_DATA;
            fl_wr32(sp + (size_t)i * 8u + 4u, (uint32_t)wacc);
            wacc += (nb + 31u) / 32u + nl;
        }
        if (wacc > tn[CLM_T_BITS])
            return CLARUS_E_DATA;
    }

    if (tn[CLM_T_RECOFF] > 0) {
        uint8_t *rp = dst + toff[CLM_T_RECOFF];
        uint64_t acc = 0;

        for (uint32_t i = 0; i < tn[CLM_T_RECOFF]; i++) {
            uint32_t d = 0;

            if (!fl_rd_uleb(src, enc_len, &pos, &d))
                return CLARUS_E_DATA;
            acc += d;
            if (clm_offset16(format)) {
                if (acc > UINT16_MAX)
                    return CLARUS_E_DATA;
                fl_wr16(rp + (size_t)i * 2u, (uint16_t)acc);
            } else {
                if (acc > UINT32_MAX)
                    return CLARUS_E_DATA;
                fl_wr32(rp + (size_t)i * 4u, (uint32_t)acc);
            }
        }
    }

    if (tn[CLM_T_RECVAL] > 0) {
        uint32_t nrv = tn[CLM_T_RECVAL];
        const uint8_t *lo, *hi;
        uint8_t *rp = dst + toff[CLM_T_RECVAL];

        if ((uint64_t)nrv * 2u > enc_len - pos)
            return CLARUS_E_DATA;
        lo = src + pos;
        hi = lo + nrv;
        pos += (size_t)nrv * 2u;
        for (uint32_t i = 0; i < nrv; i++) {
            rp[(size_t)i * 2u] = lo[i];
            rp[(size_t)i * 2u + 1u] = hi[i];
        }
    }

    /* Restore INT before decoding the instruction columns. The guard
       predictor can use its dense feature map and short comparisons. */
    for (int t = 0; t < ntab; t++) {
        if (t == CLM_T_NODE || t == CLM_T_SET || t == CLM_T_RECOFF || t == CLM_T_RECVAL ||
            t == CLM_T_YES)
            continue;
        if (tbytes[t] == 0)
            continue;
        if (t == CLM_T_BITS && pooled)
            continue;
        if (t == CLM_T_SHAPE && clm_time16(format)) {
            uint32_t end = 0;
            if (tn[t] > enc_len - pos || tn[CLM_T_TFORM] > UINT16_MAX)
                return CLARUS_E_DATA;
            for (uint32_t i = 0; i < tn[t]; i++) {
                unsigned length = src[pos++];
                end += length;
                if (length > CLARUS_CLM_SHAPE_MAX || end > tn[CLM_T_TFORM])
                    return CLARUS_E_DATA;
                fl_wr16(dst + toff[t] + 2u * i, (uint16_t)end);
            }
            if (end != tn[CLM_T_TFORM])
                return CLARUS_E_DATA;
            continue;
        }
        if (t == CLM_T_BITS && (codec & ~CLARUS_PK_TARGET_PAIRS) == CLARUS_PK_CODEC_TREE_SETS) {
            if (!decode_sets(src, enc_len, &pos, dst + toff[CLM_T_SET], tn[CLM_T_SET],
                             dst + toff[t], (size_t)tbytes[t]))
                return CLARUS_E_DATA;
            continue;
        }
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
        if (t == CLM_T_INT && columns) {
            if (!decode_contours(src, enc_len, &pos, dst + toff[CLM_T_OUT], tn[CLM_T_OUT],
                                 dst + toff[t], tn[t], bands))
                return CLARUS_E_DATA;
            continue;
        }
#endif
        if (tbytes[t] > enc_len - pos)
            return CLARUS_E_DATA;
        memcpy(dst + toff[t], src + pos, (size_t)tbytes[t]);
        pos += (size_t)tbytes[t];
    }

    if (pos != enc_len)
        return CLARUS_E_DATA;

    if (tree) {
        if (!bytes)
            return CLARUS_E_DATA;
        expanded = malloc(bytes);
        if (!expanded)
            return CLARUS_E_NOMEM;
        clarus_tree_streams streams = {
            .nodes = n_nodes,
            .target_pairs = (codec & CLARUS_PK_TARGET_PAIRS) != 0,
            .indexed = format == CLARUS_CLM_FORMAT_INDEXED || rows,
            .dense = clm_dense_format(format),
            .guards = clm_dense_format(format) && tn[CLM_T_INT] >= clm_dictionary_words(format)
                ? dst + toff[CLM_T_INT] + (size_t)tbytes[CLM_T_INT] - 4u * clm_dictionary_words(format)
                : NULL,
            .slim = clm_slim_format(format),
            .mask_bits = mask_bits,
            .guard_index = clm_guard_index(format),
            .compact = compact,
            .mask_dst = dst + toff[CLM_T_SET],
            .mask_count = predict_masks ? tn[CLM_T_SET] : 0,
            .size = { len_bits, len_op, len_in, len_lt, len_eq, len_lf }
        };
        streams.data[0] = expanded;
        for (int i = 1; i < TREE_STREAMS; i++)
            streams.data[i] = streams.data[i - 1] + streams.size[i - 1];
        rc = clarus_tree_decode(streams, tree, tree_len);
#if defined(CLARUS_PROCEDURAL) || defined(CLARUS_HOST_TOOL)
        if (rc == CLARUS_E_OK && (codec & CLARUS_PK_TARGET_PAIRS))
            rc = clarus_target_pairs(streams.data[TREE_LEAF], len_lf,
                                      dst + toff[CLM_T_RECOFF], tn[CLM_T_RECOFF], clm_offset16(format),
                                      dst + toff[CLM_T_RECVAL], tn[CLM_T_RECVAL], NULL);
#endif
        if (rc != CLARUS_E_OK) {
            free(expanded);
            return rc;
        }
        data = expanded;
    }
    const uint8_t *op_p = data + len_bits, *in_p = op_p + len_op;
    const uint8_t *lt_p = in_p + len_in, *eq_p = lt_p + len_lt;

    if (rows) {
        const uint8_t *args[3] = { in_p, lt_p, eq_p };
        const uint32_t sizes[3] = { len_in, len_lt, len_eq };
        bool values = clm_values_format(format);
        clm_answers *a = pooled && !values ? malloc(sizeof *a) : NULL;
        clm_values *v = values ? malloc(sizeof *v) : NULL;
        uint8_t *code = dst + toff[CLM_T_NODE];
        clm_bit_writer *writer = split ? malloc(sizeof *writer) : NULL;
        clm_codes *book = lengths ? malloc(sizeof *book) : NULL;
        if ((pooled && !a && !v) || (split && !writer) || (lengths && !book))
            rc = CLARUS_E_NOMEM;
        else if ((a && !clarus_clm_answers_begin(a, n_nodes, dst + toff[CLM_T_BITS], tn[CLM_T_BITS])) ||
                 (book && !clarus_clm_codes(book, lengths)) ||
                 (writer && !clarus_clm_bit_begin(writer, code, tn[CLM_T_NODE], layout, book)) ||
                 (v && (!writer || !clarus_clm_values_begin(writer, v, dst + toff[CLM_T_BITS], tn[CLM_T_BITS]))))
            rc = CLARUS_E_DATA;
        else
            rc = unfilter_rows(format, data, n_nodes, n_int, op_p, len_op, args, sizes, eq_p + len_eq, len_lf,
                               code, tn[CLM_T_NODE], dst + toff[CLM_T_YES], tn[CLM_T_YES], a, writer);
        free(book);
        free(writer);
        free(v);
        free(a);
#ifdef CLARUS_LEGACY_TREES
    } else {
        rc = unfilter_clm2_nodes(data, n_nodes, n_int, op_p, len_op, in_p, len_in,
                                 lt_p, len_lt, eq_p, len_eq, eq_p + len_eq, len_lf,
                                 dst + toff[CLM_T_NODE], tn[CLM_T_NODE],
                                 format == CLARUS_CLM_FORMAT ? dst + toff[CLM_T_YES] : NULL,
                                 format == CLARUS_CLM_FORMAT_INDEXED ? dst + toff[CLM_T_YES] : NULL);
#else
    } else {
        rc = CLARUS_E_OK;
#endif
    }
    free(expanded);
    return rc;
}

/* ---- TABLE_V2 decoder ------------------------------------------------------------------------ */

static bool grow_buf(uint8_t **buf, size_t *cap, size_t need)
{
    size_t ncap;
    uint8_t *nb;

    if (need <= *cap)
        return true;
    ncap = *cap > 0 ? *cap * 2u : 256u;
    while (ncap < need) {
        if (ncap > SIZE_MAX / 2u)
            return false;
        ncap *= 2u;
    }
    nb = realloc(*buf, ncap);
    if (nb == NULL)
        return false;
    *buf = nb;
    *cap = ncap;
    return true;
}

/* unfilter_table_semipipe's per-field state, on the scratch stack (base/scratch.h). */
struct direct_costs {
    const uint8_t *next[COST_GROUPS], *end[COST_GROUPS];
};

struct semipipe_tmp {
    const uint8_t *fp[16], *fend[16];
    uint8_t       *fprev[16];
    size_t         fprev_cap[16], fprev_len[16];
    const uint8_t *cur_p[16];
    size_t         cur_n[16];
    uint8_t        numbuf[16][8];
    uint32_t       page[16];
    const uint8_t *cost_base[16];
    uint16_t       first[16], last[16];
    uint8_t        cost_mode[16];
    struct direct_costs *direct;
};

/* Keep the last nonempty field. A missing reading leaves it intact. */
static int read_page_field(struct semipipe_tmp *t, unsigned f, bool compact, const uint8_t **text, size_t *len)
{
    const uint8_t *p = t->fp[f], *end = t->fend[f];
    if (p == end || *p < 128)
        return CLARUS_E_DATA;
    unsigned keep = *p++;
    if (keep == 255) {
        t->fp[f] = p;
        return CLARUS_E_OK;
    }
    size_t n = (compact ? 1u : 3u) * (keep - 128u);
    if (n > t->fprev_len[f])
        return CLARUS_E_DATA;
    if (!t->fprev[f] && !grow_buf(&t->fprev[f], &t->fprev_cap[f], 3 * FIELD_PAGE_LIMIT))
        return CLARUS_E_NOMEM;
    while (p < end && *p < 128) {
        if (n == (compact ? 31u : 3u * FIELD_PAGE_LIMIT))
            return CLARUS_E_DATA;
        if (compact)
            t->fprev[f][n++] = *p++;
        else
            n += clarus_utf8_put(t->page[f] + *p++, t->fprev[f] + n);
    }
    if (!n)
        return CLARUS_E_DATA;
    t->fp[f] = p;
    t->fprev_len[f] = *len = n;
    *text = t->fprev[f];
    return CLARUS_E_OK;
}

static bool read_cost_delta(struct semipipe_tmp *t, unsigned f, unsigned key,
                            unsigned pair, unsigned entry, uint16_t *cost)
{
    const uint8_t **next = &t->fp[f], *end = t->fend[f];
    uint16_t prior = entry ? t->last[f] : t->first[f];
    bool paired = t->cost_mode[f] != FMODE_COST_DELTA;
    unsigned index = paired ? pair : key;
    uint16_t base = fl_rd16(t->cost_base[f] + 2u * index);
    if (clarus_script_costs(t->cost_mode[f]) && base == COST_ABSOLUTE) {
        base = fl_rd16(t->cost_base[f] + 2u * (COST_PAIRS + key));
        prior = 0;
        if (t->direct) {
            unsigned group = key % COST_GROUPS;
            next = &t->direct->next[group];
            end = t->direct->end[group];
        }
    }
    size_t used = 0;
    uint32_t delta;
    if (!fl_rd_uleb(*next, (size_t)(end - *next), &used, &delta) || delta > UINT16_MAX)
        return false;
    *next += used;
    uint16_t value = (uint16_t)(prior + clm_zz_decode(delta));
    *cost = (uint16_t)(base + value);
    /* Class mode tracks residuals. Pair mode tracks the cost itself. */
    if (paired)
        value = *cost;
    if (!entry)
        t->first[f] = value;
    t->last[f] = value;
    return true;
}

/* Validate the class stream and every row boundary in the same pass
   that computes the starting positions of the grouped columns. */
static unsigned class_code(const uint8_t *map, const uint8_t **cursor, const uint8_t *end)
{
    if (*cursor == end)
        return 2u * SEMIPIPE_CLASSES;
    unsigned c = *(*cursor)++;
    if (c < SEMIPIPE_CODES)
        return fl_rd16(map + 2 * c);
    if (*cursor == end)
        return 2u * SEMIPIPE_CLASSES;
    return ((c - SEMIPIPE_CODES) << 8) | *(*cursor)++;
}

static bool packed_starts(uint32_t *next, const uint8_t *map, const uint8_t *end,
                          uint32_t entries, uint32_t rows)
{
    if ((size_t)(end - map) < 2 * SEMIPIPE_CODES)
        return false;
    const uint8_t *cursor = map + 2 * SEMIPIPE_CODES;
    memset(next, 0, SEMIPIPE_CLASSES * sizeof *next);
    unsigned run = 0;
    for (uint32_t j = 0; j < entries; j++) {
        unsigned value = class_code(map, &cursor, end);
        if (value >= 2 * SEMIPIPE_CLASSES || !rows || ++run > 255)
            return false;
        next[value >> 1]++;
        if (!(value & 1)) {
            run = 0;
            rows--;
        }
    }
    clarus_field_offsets(next, SEMIPIPE_CLASSES);
    return !rows && cursor == end;
}

/* The rows just written hold their group numbers in the accent slots.
   Fill the slots in row order once all group counts are known. */
static bool restore_accents(uint8_t *rows, size_t size, uint32_t *next, const uint8_t *ids,
                            uint32_t entries, unsigned distinct)
{
    clarus_field_offsets(next, ACCENT_GROUPS);
    size_t pos = 0;
    while (pos < size) {
        uint32_t len;
        if (!fl_rd_uleb(rows, size, &pos, &len) || len > size - pos)
            return false;
        size_t end = pos + len;
        while (pos < end) {
            if (end - pos < CLARUS_PK_ANALYSIS)
                return false;
            unsigned group = fl_rd16(rows + pos + 4);
            unsigned n = fl_rd16(rows + pos) >> CLARUS_PK_CLASS_BITS;
            if (group >= ACCENT_GROUPS || next[group] >= entries || n > end - pos - CLARUS_PK_ANALYSIS)
                return false;
            size_t i = next[group]++;
            unsigned accent = ids[i] | ((unsigned)ids[entries + i] << 8);
            if (accent >= distinct)
                return false;
            fl_wr16(rows + pos + 4, (uint16_t)accent);
            pos += CLARUS_PK_ANALYSIS + n;
        }
    }
    return true;
}

/* A temporary mask and rank index maps a spelling character to
   the start of its reading list. The fragments stay in the input. */
struct kana_parts {
    uint32_t mask[KANA_MASKS];
    uint16_t rank[KANA_MASKS], offset[KANA_KEYS];
    const uint8_t *count, *pool, *end, *heads;
    uint32_t entries;
    clarus_kana_prior prior;
};

/* Spelling and reading rows advance together. Reconstruct only the
   current spelling, retaining its prefix between adjacent rows. */
struct kana_reader {
    const uint8_t *cursor, *end;
    uint16_t word[SORTED_MAX];
    unsigned block_mask, letters;
    uint8_t last[31];
    unsigned length;
    union {
        clarus_kana_pairs recent[KANA_BUCKETS];
        struct kana_parts parts;
    };
};

static bool kana_start(struct kana_reader *k, const uint8_t *src, size_t size,
                       const uint8_t *dst, size_t raw)
{
    size_t off = sizeof(clarus_pk_table);
    if (size < off + 2 * sizeof(clarus_pk_col) || fl_rd32(src + 4) != 2 ||
        src[off] != CLARUS_PK_COL_FRONT || src[off + 1] > 6)
        return false;
    uint32_t data = fl_rd32(src + off + 8), len = fl_rd32(src + off + 12);
    if (data > raw || len > raw - data)
        return false;
    k->cursor = dst + data;
    k->end = k->cursor + len;
    k->block_mask = (1u << src[off + 1]) - 1;
    return true;
}

static bool kana_spelling(struct kana_reader *k, uint32_t row)
{
    unsigned keep, n;
    const uint8_t *p = clarus_front_span(&k->cursor, k->end, !(row & k->block_mask),
                                         k->letters, &keep, &n);
    if (!p)
        return false;
    for (unsigned i = keep; i < n; i++, p += 2)
        k->word[i] = (uint16_t)((unsigned)p[0] << 8 | p[1]);
    k->letters = n;
    return true;
}

static bool kana_parts_open(struct kana_parts *a, const uint8_t **cursor, const uint8_t *end,
                            uint32_t entries)
{
    const uint8_t *p = *cursor;
    if (end - p < 4)
        return false;
    unsigned keys = fl_rd16(p), bytes = fl_rd16(p + 2), cp = 0;
    p += 4;
    if (!keys || keys > KANA_KEYS)
        return false;
    for (unsigned i = 0; i < keys; i++) {
        if (p == end)
            return false;
        unsigned delta = *p++;
        if (delta == 128) {
            if (end - p < 2)
                return false;
            delta = fl_rd16(p);
            p += 2;
        }
        if (!delta || delta > UINT16_MAX - cp)
            return false;
        cp += delta;
        a->mask[cp >> 5] |= 1u << (cp & 31u);
    }
    unsigned rank = 0;
    for (unsigned i = 0; i < KANA_MASKS; i++) {
        a->rank[i] = (uint16_t)rank;
        rank += clarus_count_ones(a->mask[i]);
    }
    if ((uint64_t)(end - p) < keys + bytes + (uint64_t)entries)
        return false;
    a->count = p;
    p += keys;
    a->pool = p;
    a->end = p + bytes;
    for (unsigned i = 0; i < keys; i++) {
        unsigned n = a->count[i];
        if (!n || n > KANA_OPTIONS)
            return false;
        a->offset[i] = (uint16_t)(p - a->pool);
        for (unsigned j = 0; j < n; j++) {
            if (p == a->end || !(*p & 128u))
                return false;
            unsigned first = *p++ & 127u;
            if (first && first < 32)
                return false;
            while (p < a->end && !(*p & 128u)) {
                if (!first || *p < 32)
                    return false;
                p++;
            }
        }
    }
    if (p != a->end)
        return false;
    a->heads = p;
    a->entries = entries;
    *cursor = p + entries;
    return true;
}

/* A single adjustment names its character position and choice.
   Other analyses use one choice per character or a literal reading. */
static int kana_parts_read(struct kana_reader *k, uint32_t entry, const uint8_t **cursor,
                           const uint8_t *end, const uint8_t **reading, size_t *len)
{
    struct kana_parts *a = &k->parts;
    if (entry >= a->entries)
        return CLARUS_E_DATA;
    unsigned head = a->heads[entry];
    const uint8_t *p = *cursor;
    if (head == KANA_EMPTY)
        return CLARUS_E_OK;
    if (head == KANA_LITERAL) {
        if (p == end)
            return CLARUS_E_DATA;
        unsigned n = *p++;
        if (!n || n > sizeof k->last || n > (size_t)(end - p))
            return CLARUS_E_DATA;
        for (unsigned i = 0; i < n; i++)
            if (p[i] < 32 || p[i] >= 128)
                return CLARUS_E_DATA;
        *reading = p;
        *len = n;
        *cursor = p + n;
        return CLARUS_E_OK;
    }

    bool list = head == KANA_LIST;
    unsigned code = list ? 0 : head - KANA_DEFAULT;
    if ((list && k->letters > (size_t)(end - p)) || (code >> 4) >= k->letters)
        return CLARUS_E_DATA;
    unsigned n = 0;
    for (unsigned i = 0; i < k->letters; i++) {
        uint16_t cp = clarus_kana_key(k->word[i]);
        uint32_t mask = a->mask[cp >> 5], bit = 1u << (cp & 31u);
        if (!(mask & bit))
            return CLARUS_E_DATA;
        unsigned row = a->rank[cp >> 5] + clarus_count_ones(mask & (bit - 1));
        unsigned prev = clarus_kana_previous(&a->prior, i, cp);
        unsigned choice = list ? *p++ : i == (code >> 4) ? code & 15u : 0;
        unsigned index = !choice ? prev : choice <= prev ? choice - 1 : choice;
        if (index >= a->count[row])
            return CLARUS_E_DATA;
        a->prior.rank[i] = (uint8_t)index;
        const uint8_t *part = a->pool + a->offset[row];
        /* Open checked all fragment starts and the complete row.
           A valid index cannot advance into the following row. */
        for (unsigned j = 0; j < index; j++) {
            do {
                part++;
            } while (!(*part & 128u));
        }
        if (*part == 128)
            continue;
        do {
            if (n == sizeof k->last)
                return CLARUS_E_DATA;
            k->last[n++] = *part++ & 127u;
        } while (part < a->end && !(*part & 128u));
    }
    if (!n)
        return CLARUS_E_DATA;
    a->prior.length = k->letters;
    *cursor = p;
    *reading = k->last;
    *len = n;
    return CLARUS_E_OK;
}

/* Keep a reading prefix, add literal kana and an optional pair
   reference, then copy the requested ending from the written form. */
static int kana_reading(struct kana_reader *k, const uint8_t **cursor, const uint8_t *end,
                        const uint8_t **reading, size_t *len)
{
    const uint8_t *p = *cursor;
    if (p == end || *p < 128)
        return CLARUS_E_DATA;
    unsigned head = *p++;
    if (head == 255) {
        *cursor = p;
        return CLARUS_E_OK;
    }
    unsigned n = (head - 128u) >> 3, ending = head & 7;
    if (head == 254) {
        if (end - p < 2)
            return CLARUS_E_DATA;
        n = *p++;
        ending = *p++;
    }
    if (n > k->length)
        return CLARUS_E_DATA;
    unsigned cut = k->letters;
    if (ending == 1) {
        while (cut && clarus_field_kana(k->word[cut - 1]))
            cut--;
    } else if (ending) {
        if (ending - 1 > cut)
            return CLARUS_E_DATA;
        cut -= ending - 1;
    }

    while (p < end && *p >= 32 && *p < 128) {
        if (n == sizeof k->last)
            return CLARUS_E_DATA;
        k->last[n++] = *p++;
    }
    uint16_t *pairs = cut ? k->recent[k->word[cut - 1] % KANA_BUCKETS] : NULL;
    if (p < end && *p < 128) {
        if (*p >= KANA_RECENT || !pairs || !pairs[*p] || n + 2 > sizeof k->last)
            return CLARUS_E_DATA;
        uint16_t pair = pairs[*p++];
        k->last[n++] = (uint8_t)(pair >> 8);
        k->last[n++] = (uint8_t)pair;
    }
    if (pairs && n >= 2)
        clarus_remember_kana(pairs, clarus_kana_pair(k->last + n - 2));
    if (n + k->letters - cut > sizeof k->last)
        return CLARUS_E_DATA;
    for (unsigned i = cut; i < k->letters; i++) {
        uint8_t c = clarus_field_kana(k->word[i]);
        if (!c)
            return CLARUS_E_DATA;
        k->last[n++] = c;
    }
    if (!n)
        return CLARUS_E_DATA;
    *cursor = p;
    *reading = k->last;
    *len = k->length = n;
    return CLARUS_E_OK;
}

static int semipipe_with(const uint8_t *src, size_t enc_len, size_t *pos,
                         uint32_t nrow, const clarus_pk_col *cd,
                         uint8_t *dst, size_t raw_len, struct semipipe_tmp *t)
{
    uint32_t shift = cd->param, bsize;
    uint64_t nblocks;
    uint8_t K, fmode[16];
    struct kana_reader *kana = NULL;
    uint32_t nent;
    const uint8_t *row_cnt;
    const uint8_t **fp = t->fp, **fend = t->fend;
    uint8_t **fprev = t->fprev;
    size_t *fprev_cap = t->fprev_cap, *fprev_len = t->fprev_len;
    uint8_t *rowbuf = NULL;
    size_t rowbuf_cap = 0;
    uint32_t out_pos = 0;
    uint64_t sum_ent = 0;
    uint32_t *next = NULL;
    const uint8_t *offsets = NULL, *text = NULL;
    uint32_t distinct = 0;
    int rc = CLARUS_E_OK;

    if (shift > 6u)
        return CLARUS_E_DATA;
    bsize = 1u << shift;
    nblocks = ((uint64_t)nrow + bsize - 1u) >> shift;
    if (cd->index_off > raw_len || nblocks * 4u > raw_len - cd->index_off ||
        cd->data_off > raw_len || cd->pool_off > raw_len - cd->data_off)
        return CLARUS_E_DATA;

    if (enc_len - *pos < 5u)
        return CLARUS_E_DATA;
    K = src[(*pos)++];
    bool packed = (K & SEMIPIPE_PACKED) != 0;
    K &= (uint8_t)~SEMIPIPE_PACKED;
    nent = fl_rd32(src + *pos);
    *pos += 4u;
    if (K < 2u || K > 16u || enc_len - *pos < (packed ? 0 : (uint64_t)nrow) + K)
        return CLARUS_E_DATA;
    row_cnt = src + *pos;
    if (!packed)
        *pos += nrow;
    memcpy(fmode, src + *pos, K);
    *pos += K;

    bool compact = cd->mode == CLARUS_PK_COL_ANALYSES;
    bool mora = fmode[K - 1] == FMODE_MORA_TAIL;
    if (mora) {
        if (!compact || K != 5 || (fmode[3] != FMODE_KANA_ENDING && fmode[3] != FMODE_KANA_PARTS) ||
            cd->index_off + nblocks * 4u > cd->data_off)
            return CLARUS_E_DATA;
        fmode[4] = FMODE_GROUPED_TAIL;
    }
    if (packed) {
        if (fmode[0] != FMODE_S16_LE || fmode[K - 1] != FMODE_GROUPED_TAIL)
            return CLARUS_E_DATA;
    } else {
        for (uint32_t r = 0; r < nrow; r++) {
            if (row_cnt[r] == 0)
                return CLARUS_E_DATA;
            sum_ent += row_cnt[r];
        }
        if (sum_ent != nent)
            return CLARUS_E_DATA;
    }

    t->direct = NULL;
    memset(t->fprev, 0, sizeof t->fprev);
    memset(t->fprev_cap, 0, sizeof t->fprev_cap);
    memset(t->fprev_len, 0, sizeof t->fprev_len);

    for (uint8_t f = 0; f < K; f++) {
        bool spelling = fmode[f] == FMODE_KANA_ENDING || fmode[f] == FMODE_KANA_PARTS;
        if (spelling && (cd->mode != CLARUS_PK_COL_ANALYSES || f != 3))
            return CLARUS_E_DATA;
        if ((!f && packed) || fmode[f] == FMODE_STR_NUL || fmode[f] == FMODE_STR_FC ||
            spelling || fmode[f] == FMODE_GROUPED_TAIL ||
            fmode[f] == FMODE_UTF8_PAGE || clarus_cost_mode(fmode[f])) {
            if (fmode[f] == FMODE_GROUPED_TAIL && (f + 1u != K || fmode[0] != FMODE_S16_LE))
                return CLARUS_E_DATA;
            uint32_t flen;

            if (enc_len - *pos < 4u)
                return CLARUS_E_DATA;
            flen = fl_rd32(src + *pos);
            *pos += 4u;
            if (flen > enc_len - *pos)
                return CLARUS_E_DATA;
            fp[f] = src + *pos;
            fend[f] = fp[f] + flen;
            *pos += flen;
            if (clarus_cost_mode(fmode[f])) {
                t->cost_mode[f] = fmode[f];
                unsigned bytes = 2u * (fmode[f] == FMODE_COST_DELTA ? SEMIPIPE_CLASSES : COST_PAIRS);
                if (clarus_script_costs(fmode[f])) {
                    if (!compact || K != 5 || f != 2 ||
                        (fmode[3] != FMODE_KANA_ENDING && fmode[3] != FMODE_KANA_PARTS))
                        return CLARUS_E_DATA;
                    bytes += 2u * COST_BY_SCRIPT;
                }
                if (!packed || flen < bytes)
                    return CLARUS_E_DATA;
                t->cost_base[f] = fp[f];
                fp[f] += bytes;
                t->first[f] = t->last[f] = 0;
                if (fmode[f] == FMODE_COST_GROUPS) {
                    if (flen - bytes < 4u * COST_GROUPS)
                        return CLARUS_E_DATA;
                    t->direct = CLARUS_SCRATCH_NEW(struct direct_costs, 1);
                    if (!t->direct)
                        return CLARUS_E_NOMEM;
                    const uint8_t *lengths = fp[f];
                    fp[f] += 4u * COST_GROUPS;
                    for (unsigned j = 0; j < COST_GROUPS; j++) {
                        uint32_t len = fl_rd32(lengths + 4u * j);
                        if (len > (size_t)(fend[f] - fp[f]))
                            return CLARUS_E_DATA;
                        t->direct->next[j] = fp[f];
                        fp[f] += len;
                        t->direct->end[j] = fp[f];
                    }
                }
            } else if (fmode[f] == FMODE_UTF8_PAGE) {
                if (flen < 2)
                    return CLARUS_E_DATA;
                uint32_t first = fl_rd16(fp[f]) << 7;
                if (first < 0x800 || first > 0xffff || (first >= 0xd800 && first <= 0xdfff))
                    return CLARUS_E_DATA;
                t->page[f] = first;
                fp[f] += 2;
            }
        } else if (fmode[f] == FMODE_S16_LE || fmode[f] == FMODE_S16_SPLIT) {
            uint64_t need = (uint64_t)nent * 2u;

            if (need > enc_len - *pos)
                return CLARUS_E_DATA;
            fp[f] = src + *pos;
            fend[f] = fp[f] + (size_t)need;
            *pos += (size_t)need;
        } else if (fmode[f] == FMODE_COPY_PREV) {
            if (f == 0)
                return CLARUS_E_DATA;
            fp[f] = fend[f] = NULL;
        } else {
            return CLARUS_E_DATA;
        }
    }

    if (compact && (!packed || K != 5 || fmode[1] != FMODE_COPY_PREV ||
                    !clarus_cost_mode(fmode[2]) ||
                    (fmode[3] != FMODE_KANA_ENDING && fmode[3] != FMODE_KANA_PARTS &&
                     (fmode[3] != FMODE_UTF8_PAGE || t->page[3] != CLARUS_PK_KANA))))
        return CLARUS_E_DATA;
    if (fmode[K - 1] == FMODE_GROUPED_TAIL) {
        const uint8_t *p = fp[K - 1];
        size_t len = (size_t)(fend[K - 1] - p);

        if (len < 4u)
            return CLARUS_E_DATA;
        distinct = fl_rd16(p);
        offsets = p + 2;
        uint32_t header = 4u + distinct * 2u;
        if (!distinct || fl_rd16(offsets) || header + (uint64_t)nent * 2u > len)
            return CLARUS_E_DATA;
        for (uint32_t i = 0; i < distinct; i++)
            if (fl_rd16(offsets + 2u * i) > fl_rd16(offsets + 2u * i + 2u))
                return CLARUS_E_DATA;
        uint32_t bytes = fl_rd16(offsets + 2u * distinct);
        if (header + bytes + (uint64_t)nent * 2u != len)
            return CLARUS_E_DATA;
        if (compact) {
            size_t at = (size_t)cd->data_off + cd->pool_off;
            if (distinct != cd->nuniq || header - 2u + bytes != raw_len - at)
                return CLARUS_E_DATA;
            memcpy(dst + at, offsets, raw_len - at);
        }
        text = p + header;
        fp[K - 1] = text + bytes;
        next = CLARUS_SCRATCH_NEW(uint32_t, mora ? ACCENT_GROUPS : SEMIPIPE_CLASSES);
        if (!next)
            return CLARUS_E_NOMEM;
        bool valid = packed ? packed_starts(next, fp[0], fend[0], nent, nrow) :
                              clarus_field_starts(next, fp[0], nent);
        if (!valid) {
            rc = CLARUS_E_DATA;
            goto done;
        }
        if (mora)
            memset(next, 0, ACCENT_GROUPS * sizeof *next);
    }

    bool parts = compact && fmode[3] == FMODE_KANA_PARTS;
    if (parts || (compact && fmode[3] == FMODE_KANA_ENDING)) {
        kana = CLARUS_SCRATCH_NEW(struct kana_reader, 1);
        if (!kana) {
            rc = CLARUS_E_NOMEM;
            goto done;
        }
        memset(kana, 0, sizeof *kana);
        if (!kana_start(kana, src, enc_len, dst, raw_len) ||
            (parts && !kana_parts_open(&kana->parts, &fp[3], fend[3], nent))) {
            rc = CLARUS_E_DATA;
            goto done;
        }
    }
    {
        const uint8_t **cur_p = t->cur_p;
        size_t *cur_n = t->cur_n;
        uint8_t (*numbuf)[8] = t->numbuf;
        unsigned first_class = 0, last_class = 0;
        uint32_t eidx = 0;
        const uint8_t *keys = packed ? fp[0] + 2 * SEMIPIPE_CODES : NULL;

        for (uint32_t r = 0; r < nrow; r++) {
            size_t rlen = 0;
            uint32_t ulen;

            if (kana && !kana_spelling(kana, r)) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            unsigned script = kana && clarus_script_costs(fmode[2]) ? clarus_cost_script(kana->word[0]) : 0;
            if ((r & (bsize - 1u)) == 0)
                fl_wr32(dst + cd->index_off + (size_t)(r >> shift) * 4u, out_pos);
            unsigned count = packed ? 1u : row_cnt[r];
            for (uint32_t e = 0; e < count; e++, eidx++) {
                unsigned key = 0;
                if (packed) {
                    unsigned value = class_code(fp[0], &keys, fend[0]);
                    count += value & 1u;
                    key = value >> 1;
                } else if (next) {
                    key = clarus_field_class(fp[0], eidx);
                }
                uint32_t grouped = next && !mora ? next[key]++ : eidx;
                unsigned pair = clarus_cost_pair(e ? last_class : first_class, key, !e);
                if (!e)
                    first_class = key + 1;
                last_class = key + 1;

                if (compact) {
                    const uint8_t *reading = NULL;
                    size_t n = 0;
                    uint16_t cost;
                    unsigned accent = mora ? 0 : fp[4][grouped] | ((unsigned)fp[4][(size_t)nent + grouped] << 8);
                    if (accent >= distinct || !read_cost_delta(t, 2, script + key, pair, e, &cost)) {
                        rc = CLARUS_E_DATA;
                        goto done;
                    }
                    if (parts)
                        rc = kana_parts_read(kana, eidx, &fp[3], fend[3], &reading, &n);
                    else if (kana)
                        rc = kana_reading(kana, &fp[3], fend[3], &reading, &n);
                    else
                        rc = read_page_field(t, 3, true, &reading, &n);
                    if (rc != CLARUS_E_OK)
                        goto done;
                    if (mora) {
                        accent = clarus_accent_group(key, kana->word, kana->letters, reading, n);
                        next[accent]++;
                    }
                    if (!grow_buf(&rowbuf, &rowbuf_cap, rlen + CLARUS_PK_ANALYSIS + n)) {
                        rc = CLARUS_E_NOMEM;
                        goto done;
                    }
                    fl_wr16(rowbuf + rlen, (uint16_t)(key | (n << CLARUS_PK_CLASS_BITS)));
                    fl_wr16(rowbuf + rlen + 2, cost);
                    fl_wr16(rowbuf + rlen + 4, (uint16_t)accent);
                    rlen += CLARUS_PK_ANALYSIS;
                    if (n)
                        memcpy(rowbuf + rlen, reading, n);
                    rlen += n;
                    continue;
                }

                if (e > 0) {
                    if (!grow_buf(&rowbuf, &rowbuf_cap, rlen + 1u)) {
                        rc = CLARUS_E_NOMEM;
                        goto done;
                    }
                    rowbuf[rlen++] = ';';
                }
                for (uint8_t f = 0; f < K; f++) {
                    const uint8_t *sp = NULL;
                    size_t sn = 0;

                    if (f > 0) {
                        if (!grow_buf(&rowbuf, &rowbuf_cap, rlen + 1u)) {
                            rc = CLARUS_E_NOMEM;
                            goto done;
                        }
                        rowbuf[rlen++] = '|';
                    }
                    if (fmode[f] == FMODE_STR_NUL) {
                        const uint8_t *z = memchr(fp[f], 0, (size_t)(fend[f] - fp[f]));

                        if (z == NULL) {
                            rc = CLARUS_E_DATA;
                            goto done;
                        }
                        sp = fp[f];
                        sn = (size_t)(z - fp[f]);
                        fp[f] = z + 1;
                    } else if (fmode[f] == FMODE_UTF8_PAGE) {
                        rc = read_page_field(t, f, false, &sp, &sn);
                        if (rc != CLARUS_E_OK)
                            goto done;
                    } else if (fmode[f] == FMODE_STR_FC) {
                        uint8_t lcp;
                        const uint8_t *z;
                        size_t sfx;

                        if (fp[f] >= fend[f]) {
                            rc = CLARUS_E_DATA;
                            goto done;
                        }
                        lcp = *fp[f]++;
                        if (lcp > fprev_len[f]) {
                            rc = CLARUS_E_DATA;
                            goto done;
                        }
                        z = memchr(fp[f], 0, (size_t)(fend[f] - fp[f]));
                        if (z == NULL) {
                            rc = CLARUS_E_DATA;
                            goto done;
                        }
                        sfx = (size_t)(z - fp[f]);
                        if (!grow_buf(&fprev[f], &fprev_cap[f], (size_t)lcp + sfx + 1u)) {
                            rc = CLARUS_E_NOMEM;
                            goto done;
                        }
                        if (sfx > 0)
                            memcpy(fprev[f] + lcp, fp[f], sfx);
                        fprev_len[f] = (size_t)lcp + sfx;
                        fp[f] = z + 1;
                        sp = fprev[f];
                        sn = fprev_len[f];
                    } else if (fmode[f] == FMODE_S16_LE) {
                        int16_t v = packed && !f ? (int16_t)key : (int16_t)fl_rd16(fp[f] + (size_t)eidx * 2u);

                        sn = fl_fmt_i16(v, numbuf[f]);
                        sp = numbuf[f];
                    } else if (clarus_cost_mode(fmode[f])) {
                        uint16_t cost;
                        if (!read_cost_delta(t, f, key, pair, e, &cost)) {
                            rc = CLARUS_E_DATA;
                            goto done;
                        }
                        sn = fl_fmt_i16((int16_t)cost, numbuf[f]);
                        sp = numbuf[f];
                    } else if (fmode[f] == FMODE_S16_SPLIT || fmode[f] == FMODE_GROUPED_TAIL) {
                        uint16_t v = (uint16_t)(fp[f][grouped] | ((unsigned)fp[f][(size_t)nent + grouped] << 8));

                        if (fmode[f] == FMODE_S16_SPLIT) {
                            sn = fl_fmt_i16((int16_t)v, numbuf[f]);
                            sp = numbuf[f];
                        } else {
                            if (v >= distinct) {
                                rc = CLARUS_E_DATA;
                                goto done;
                            }
                            uint32_t at = fl_rd16(offsets + 2u * v);
                            sn = fl_rd16(offsets + 2u * v + 2u) - at;
                            sp = text + at;
                        }
                    } else {
                        sp = cur_p[f - 1u];
                        sn = cur_n[f - 1u];
                    }
                    cur_p[f] = sp;
                    cur_n[f] = sn;
                    if (sn > 0) {
                        if (!grow_buf(&rowbuf, &rowbuf_cap, rlen + sn)) {
                            rc = CLARUS_E_NOMEM;
                            goto done;
                        }
                        memcpy(rowbuf + rlen, sp, sn);
                        rlen += sn;
                    }
                }
            }
            if (rlen > UINT32_MAX) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            ulen = fl_uleb_len((uint32_t)rlen);
            if ((uint64_t)ulen + rlen > cd->pool_off - out_pos) {
                rc = CLARUS_E_DATA;
                goto done;
            }
            out_pos += (uint32_t)fl_wr_uleb(dst + cd->data_off + out_pos, (uint32_t)rlen);
            if (rlen > 0) {
                memcpy(dst + cd->data_off + out_pos, rowbuf, rlen);
                out_pos += (uint32_t)rlen;
            }
        }
    }

    if (out_pos != cd->pool_off || (kana && kana->cursor != kana->end)) {
        rc = CLARUS_E_DATA;
        goto done;
    }
    if (t->direct) {
        for (unsigned j = 0; j < COST_GROUPS; j++)
            if (t->direct->next[j] != t->direct->end[j]) {
                rc = CLARUS_E_DATA;
                goto done;
            }
    }
    if (mora && !restore_accents(dst + cd->data_off, out_pos, next, fp[4], nent, distinct)) {
        rc = CLARUS_E_DATA;
        goto done;
    }
    for (uint8_t f = 0; f < K; f++)
        if ((fmode[f] == FMODE_STR_NUL || fmode[f] == FMODE_STR_FC ||
             fmode[f] == FMODE_KANA_ENDING || fmode[f] == FMODE_KANA_PARTS || fmode[f] == FMODE_UTF8_PAGE ||
             clarus_cost_mode(fmode[f])) &&
            fp[f] != fend[f]) {
            rc = CLARUS_E_DATA;
            goto done;
        }

done:
    free(rowbuf);
    for (uint8_t f = 0; f < K; f++)
        free(fprev[f]);
    return rc;
}

static int unfilter_table_semipipe(const uint8_t *src, size_t enc_len, size_t *pos,
                                   uint32_t nrow, const clarus_pk_col *cd,
                                   uint8_t *dst, size_t raw_len)
{
    size_t mark = clarus_scratch_mark();
    struct semipipe_tmp *t = CLARUS_SCRATCH_NEW(struct semipipe_tmp, 1);
    int rc = t != NULL ? semipipe_with(src, enc_len, pos, nrow, cd, dst, raw_len, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* TCOL_DICT_MATRIX. Restore both differences in a single pass in
   dependency order. Only text tables need the CODE64 expansion. */
CLARUS_NOINLINE static int unfilter_matrix(const uint8_t *src, size_t len, size_t *pos,
                           uint32_t rows, uint8_t *offsets, uint8_t *pool, size_t cap, bool binary)
{
    if (len - *pos < 2u || rows == 0)
        return CLARUS_E_DATA;
    uint32_t cols = fl_rd16(src + *pos);
    uint64_t cells = (uint64_t)rows * cols;
    size_t header = (size_t)(rows + cols - 1u) * 2u + rows + cols;
    uint32_t next[MATRIX_GROUPS];

    unsigned width = binary ? 2 : 3;
    if (!cols || cells * width > cap || header + cells * 2u > len - *pos)
        return CLARUS_E_DATA;
    const uint8_t *rp = src + *pos;
    const uint8_t *cp = rp + (rows - 1u) * 2u;
    const uint8_t *rc = cp + cols * 2u, *cc = rc + rows;
    const uint8_t *lo = cc + cols, *hi = lo + (size_t)cells;

    if (!clarus_matrix_starts(next, rc, rows, cc, cols))
        return CLARUS_E_DATA;
    uint16_t *ri = malloc(2u * (rows + cols) * sizeof *ri);
    if (!ri)
        return CLARUS_E_NOMEM;
    uint16_t *ci = ri + rows, *seen = ci + cols;
    if (!clarus_matrix_order(rp + 2, rows, binary, ri, seen) ||
        !clarus_matrix_order(cp + 2, cols, binary, ci, seen)) {
        free(ri);
        return CLARUS_E_DATA;
    }
    for (uint32_t a = 0; a < rows; a++) {
        uint32_t i = ri[a];
        uint32_t p = i ? fl_rd16(rp + 2u * i) : 0;
        uint8_t *row = pool + 2u * i * cols;
        const uint8_t *ref = pool + 2u * p * cols;
        for (uint32_t b = 0; b < cols; b++) {
            uint32_t j = ci[b];
            uint32_t k = next[rc[i] * MATRIX_CLASSES + cc[j]]++;
            int v = clm_zz_decode(lo[k] | ((uint32_t)hi[k] << 8));

            if (i)
                v += fl_rd16(ref + j * 2u);
            if (j) {
                uint32_t q = fl_rd16(cp + 2u * j);

                v += fl_rd16(row + q * 2u);
                if (i)
                    v -= fl_rd16(ref + q * 2u);
            }
            fl_wr16(row + 2u * j, (uint16_t)v);
        }
    }
    free(ri);
    for (size_t k = binary ? 0 : (size_t)cells; k-- > 0;) {
        uint16_t v = fl_rd16(pool + k * 2u);

        pool[k * 3u] = (uint8_t)fl_b64[v >> 12];
        pool[k * 3u + 1u] = (uint8_t)fl_b64[(v >> 6) & 63u];
        pool[k * 3u + 2u] = (uint8_t)fl_b64[v & 63u];
    }
    for (uint32_t i = 0; i <= rows; i++)
        fl_wr32(offsets + i * 4u, i * cols * width);
    *pos += header + (size_t)cells * 2u;
    return CLARUS_E_OK;
}

/* Limit the search for the first eligible letter to its block of
   16 code points. This 32 KiB index exists only while decoding one
   column. It includes the three sorted alphabets. */
typedef struct gap_index {
    uint16_t letters[GAP_LETTERS];
    uint16_t start[3][4096];
} gap_index;

static unsigned gap_band(unsigned code)
{
    return code < GAP_COMMON ? 0u : code < GAP_MIDDLE ? 1u : 2u;
}

static bool gap_alphabet(const uint8_t *src, size_t size, size_t *pos, gap_index *index)
{
    for (unsigned first = 0; first < GAP_LETTERS;) {
        unsigned end = gap_end(first), prev = 0;
        for (unsigned i = first; i < end; i++) {
            uint32_t delta;
            if (!fl_rd_uleb(src, size, pos, &delta) || !delta || delta > 65535u - prev)
                return false;
            prev += delta;
            index->letters[i] = (uint16_t)prev;
        }
        unsigned j = first, band = gap_band(first);
        for (unsigned k = 0; k < 4096; k++) {
            while (j < end && index->letters[j] < (k << 4))
                j++;
            index->start[band][k] = (uint16_t)j;
        }
        first = end;
    }
    return true;
}

/* Return the numbered character strictly after prev in the same
   frequency band. Codes beyond the last band are literal gaps. */
static bool next_letter(const gap_index *index, uint32_t code, uint16_t *prev)
{
    if (code >= GAP_LETTERS) {
        uint32_t gap = code - GAP_LETTERS + 1u;
        if (gap > 65535u - *prev)
            return false;
        *prev = (uint16_t)(*prev + gap);
    } else {
        unsigned first = gap_start(code), end = gap_end(code);
        unsigned lo = index->start[gap_band(code)][*prev >> 4];
        while (lo < end && index->letters[lo] <= *prev)
            lo++;
        unsigned j = lo + code - first;
        if (j >= end)
            return false;
        *prev = index->letters[j];
    }
    return true;
}

/* Prefix and length are in Unicode scalars. The first changed scalar is
   strictly greater than its predecessor. Extensions have no such gap.
   At most 42 BMP scalars fit in a one-byte length-prefixed output row. */
CLARUS_NOINLINE static bool decode_sorted(const uint8_t *src, size_t size, size_t *pos,
                                          uint8_t *dst, const clarus_pk_col *cd, uint32_t rows,
                                          gap_index *letters, bool grouped, clarus_suffix_ranks *history)
{
    uint16_t word[SORTED_MAX];
    gap_scan scan = { 0 };
    size_t cursor[GAP_GROUPS + SUFFIX_GROUPS], limit[GAP_GROUPS + SUFFIX_GROUPS];
    unsigned last = 0;
    size_t p = *pos, used = 0;

    if (size - p < SORTED_HEADER)
        return false;
    uint32_t spans = fl_rd32(src + p), gaps = fl_rd32(src + p + 4);
    uint32_t distinct = fl_rd16(src + p + 8);

    p += SORTED_HEADER;
    if (spans < rows || spans > size - p || gaps > size - p - spans)
        return false;
    size_t g = p + spans, end = g + gaps, stop = g;
    const uint8_t *alphabet = src + end;
    size_t mid = end, initial = end;
    if (letters) {
        if (gaps < 4u || fl_rd32(src + g) > gaps - 4u)
            return false;
        mid = initial = g + 4u + fl_rd32(src + g);
        g += 4u;
        if (!gap_alphabet(src, mid, &g, letters))
            return false;
        if (grouped) {
            if (mid - g < 4u * GAP_GROUPS)
                return false;
            size_t sizes = g;
            g += 4u * GAP_GROUPS;
            for (unsigned k = 0; k < GAP_GROUPS; k++) {
                uint32_t len = fl_rd32(src + sizes + 4u * k);
                if (len > mid - g)
                    return false;
                cursor[k] = g;
                g += len;
                limit[k] = g;
            }
            if (g != mid)
                return false;
        }
    }

    if (2u * distinct > size - end)
        return false;
    *pos = end + 2u * distinct;
    if (history) {
        size_t sizes = *pos;
        if (size - sizes < 4u * SUFFIX_GROUPS)
            return false;
        *pos += 4u * SUFFIX_GROUPS;
        for (unsigned k = 0; k < SUFFIX_GROUPS; k++) {
            uint32_t len = fl_rd32(src + sizes + 4u * k);
            if (len > size - *pos)
                return false;
            cursor[GAP_GROUPS + k] = *pos;
            *pos += len;
            limit[GAP_GROUPS + k] = *pos;
        }
    }
    for (uint32_t r = 0; r < rows; r++) {
        if (p == stop)
            return false;
        unsigned span = src[p++], i = span >> 4, n = span & 15u;

        if (span == 255) {
            if (stop - p < 2)
                return false;
            i = src[p++];
            n = src[p++];
        }
        if (i > last || i >= n || n > SORTED_MAX)
            return false;
        unsigned keep = i;
        if (i < last) {
            uint32_t gap;

            if (!letters) {
                if (!fl_rd_uleb(src, end, &g, &gap) || !gap || gap > 65535u - word[i])
                    return false;
                word[i] = (uint16_t)(word[i] + gap);
            } else if (i == 0) {
                if (!fl_rd_uleb(src, end, &initial, &gap) || gap >= 65535u - word[i])
                    return false;
                word[0] = (uint16_t)(word[0] + gap + 1u);
            } else if (grouped) {
                size_t start = stop - spans;
                unsigned k = clarus_gap_group(&scan, src + start, spans, p - start, i);
                if (k >= GAP_GROUPS || !fl_rd_uleb(src, limit[k], &cursor[k], &gap) ||
                    !next_letter(letters, gap, &word[i]))
                    return false;
            } else if (!fl_rd_uleb(src, mid, &g, &gap) || !next_letter(letters, gap, &word[i])) {
                return false;
            }
            i++;
        }
        for (; i < n; i++) {
            uint32_t rank;

            if (history) {
                unsigned k = GAP_GROUPS + clarus_suffix_group(i, n);
                unsigned bucket = clarus_suffix_bucket(i ? word[i - 1] : 0, i + 1u == n);
                uint16_t *recent = history[bucket];
                uint32_t code;
                if (!fl_rd_uleb(src, limit[k], &cursor[k], &code))
                    return false;
                rank = code < SUFFIX_RECENT ? recent[code] - 1u : code - SUFFIX_RECENT;
                if (rank >= distinct)
                    return false;
                clarus_remember_suffix(recent, code, rank);
            } else if (!fl_rd_uleb(src, size, pos, &rank) || rank >= distinct) {
                return false;
            }
            word[i] = fl_rd16(alphabet + 2u * rank);
        }
        last = n;
        bool first = (r & ((1u << cd->param) - 1u)) == 0;
        if (first)
            fl_wr32(dst + cd->index_off + (size_t)(r >> cd->param) * 4u, (uint32_t)used);
        uint8_t *data = dst + cd->data_off;
        if (cd->mode == CLARUS_PK_COL_FRONT) {
            if (first)
                keep = 0;
            bool short_span = first || n < 16;
            if ((short_span ? 1u : 3u) + 2u * (n - keep) > cd->pool_off - used)
                return false;
            if (short_span) {
                data[used++] = (uint8_t)((keep << 4) | n);
            } else {
                data[used++] = 255;
                data[used++] = (uint8_t)keep;
                data[used++] = (uint8_t)n;
            }
            for (i = keep; i < n; i++) {
                if (word[i] >= 0xD800 && word[i] <= 0xDFFF)
                    return false;
                data[used++] = (uint8_t)(word[i] >> 8);
                data[used++] = (uint8_t)word[i];
            }
            continue;
        }
        if (used == cd->pool_off)
            return false;
        size_t start = used++;

        for (i = 0; i < n; i++) {
            unsigned cp = word[i];
            size_t room = cd->pool_off - used;
            if (cp >= 0xD800 && cp <= 0xDFFF)
                return false;
            if (room < 3u && room < (cp < 128 ? 1u : cp < 2048 ? 2u : 3u))
                return false;
            used += clarus_utf8_put(cp, data + used);
        }
        data[start] = (uint8_t)(used - start - 1u);
    }
    if (grouped) {
        unsigned groups = GAP_GROUPS + (history ? SUFFIX_GROUPS : 0u);
        for (unsigned k = 0; k < groups; k++)
            if (cursor[k] != limit[k])
                return false;
    }
    return p == stop && g == mid && initial == end && used == cd->pool_off;
}

/* Restore a list of readings using the preceding 16-bit dictionary
   column. Its index, offsets and strings must precede our output. */
static bool read_alternates(const uint8_t *src, size_t size, size_t *pos,
                            uint8_t *dst, size_t raw_len, uint32_t rows,
                            const uint8_t *prev, const clarus_pk_col *cd)
{
    if (prev[0] != CLARUS_PK_COL_DICT || prev[1] != 16 ||
        cd->mode != CLARUS_PK_COL_BLOCKED || cd->param > 6)
        return false;
    unsigned count = fl_rd16(prev + 2), block = 1u << cd->param;
    uint32_t ids = fl_rd32(prev + 4), offsets = fl_rd32(prev + 8), pool = fl_rd32(prev + 12);
    uint64_t blocks = ((uint64_t)rows + block - 1) >> cd->param;
    if (ids + 2ull * rows > cd->index_off || offsets + 4ull * (count + 1u) > cd->index_off ||
        pool > cd->index_off || cd->index_off + 4u * blocks > cd->data_off ||
        cd->data_off > raw_len || cd->pool_off > raw_len - cd->data_off)
        return false;
    uint8_t *out = dst + cd->data_off;
    size_t written = 0;
    for (uint32_t r = 0; r < rows; r++) {
        if (!(r & (block - 1u)))
            fl_wr32(dst + cd->index_off + 4u * (r >> cd->param), (uint32_t)written);
        const uint8_t *s = src + *pos;
        const uint8_t *end = memchr(s, 0, size - *pos);
        if (!end || cd->pool_off - written < 2)
            return false;
        size_t n = (size_t)(end - s);
        *pos += n + 1;
        if (!n) {
            out[written++] = 1;
            out[written++] = '-';
            continue;
        }
        unsigned id = fl_rd16(dst + ids + 2u * r);
        if (id >= count)
            return false;
        uint32_t lo = fl_rd32(dst + offsets + 4u * id);
        uint32_t hi = fl_rd32(dst + offsets + 4u * (id + 1u));
        if (lo >= hi || hi > cd->index_off - pool || n >= 127 ||
            hi - lo > 126 - n || n + 2 + (hi - lo) > cd->pool_off - written)
            return false;
        out[written++] = (uint8_t)(hi - lo + 1 + n);
        memcpy(out + written, dst + pool + lo, hi - lo);
        written += hi - lo;
        out[written++] = ',';
        memcpy(out + written, s, n);
        written += n;
    }
    return written == cd->pool_off;
}

/* The high byte is grouped by spelling length. It tells us which
   range of low score bytes to consume. Validate both dictionary ids
   before exposing the shared word to either lookup. */
CLARUS_NOINLINE static bool read_tagged_words(const uint8_t *src, const uint8_t *spans, uint8_t *dst,
                                             uint32_t rows, unsigned scores, unsigned tags, bool coded)
{
    uint32_t next[LENGTH_GROUPS], low[TAG_RANGES];
    if (coded) {
        const uint8_t *s = spans;
        memset(low, 0, sizeof low);
        for (uint32_t i = 0; i < rows; i++) {
            unsigned tag = clarus_tag_group(dst[2u * i + 1]);
            low[tag * LENGTH_GROUPS + clarus_pk_length_group(&s)]++;
        }
        clarus_field_offsets(low, TAG_RANGES);
    } else {
        clarus_pk_length_starts(spans, rows, next);
        clarus_tag_starts(src + rows, rows, next, low);
    }
    for (uint32_t i = 0; i < rows; i++) {
        unsigned g = clarus_pk_length_group(&spans);
        uint8_t h = coded ? dst[2u * i + 1] : src[rows + next[g]++];
        unsigned k = clarus_tag_group(h) * LENGTH_GROUPS + g;
        unsigned v = src[low[k]++] | ((unsigned)h << 8);
        if ((v & (CLARUS_PK_SCORES - 1)) >= scores || (v >> CLARUS_PK_SCORE_BITS) >= tags)
            return false;
        fl_wr16(dst + 2u * i, (uint16_t)v);
    }
    return true;
}

CLARUS_NOINLINE static int unfilter_table_v2(const uint8_t *src, size_t enc_len, uint8_t *dst, size_t raw_len)
{
    uint32_t nrow, ncol, cells, pool;
    size_t hdr_sz, pos;
    const uint8_t *cmodes, *spans = NULL;

    if (raw_len < sizeof(clarus_pk_table) || enc_len < sizeof(clarus_pk_table))
        return CLARUS_E_DATA;
    nrow  = fl_rd32(src + 0u);
    ncol  = fl_rd32(src + 4u);
    cells = fl_rd32(src + 8u);
    pool  = fl_rd32(src + 12u);
    if (cells != CLARUS_PK_TABLE_V2 || pool != sizeof(clarus_pk_table) || ncol == 0)
        return CLARUS_E_DATA;
    if ((uint64_t)ncol * sizeof(clarus_pk_col) > raw_len - pool)
        return CLARUS_E_DATA;
    hdr_sz = pool + (size_t)ncol * sizeof(clarus_pk_col);
    if (hdr_sz + ncol > enc_len)
        return CLARUS_E_DATA;

    memset(dst, 0, raw_len);
    memcpy(dst, src, hdr_sz);
    cmodes = src + hdr_sz;
    pos = hdr_sz + ncol;

    for (uint32_t c = 0; c < ncol; c++) {
        const uint8_t *cp = src + pool + (size_t)c * sizeof(clarus_pk_col);
        clarus_pk_col cd;
        uint8_t cm = cmodes[c];

        cd.mode      = cp[0];
        cd.param     = cp[1];
        cd.nuniq     = fl_rd16(cp + 2u);
        cd.index_off = fl_rd32(cp + 4u);
        cd.data_off  = fl_rd32(cp + 8u);
        cd.pool_off  = fl_rd32(cp + 12u);

        if (cm == TCOL_RAW) {
            if (cd.mode == CLARUS_PK_COL_FIXED) {
                uint64_t tot = (uint64_t)nrow * cd.nuniq;

                if (cd.data_off > raw_len || tot > raw_len - cd.data_off || tot > enc_len - pos)
                    return CLARUS_E_DATA;
                if (tot > 0)
                    memcpy(dst + cd.data_off, src + pos, (size_t)tot);
                pos += (size_t)tot;
            } else if (cd.mode == CLARUS_PK_COL_DICT) {
                uint32_t bits = cd.param, nuniq = cd.nuniq, pool_len;
                uint64_t idx_bytes, off_bytes;

                if (nuniq == 0)
                    return CLARUS_E_DATA;
                if (bits == 0)
                    idx_bytes = 0;
                else if (bits == 1 || bits == 2 || bits == 4 || bits == 8)
                    idx_bytes = ((uint64_t)nrow * bits + 7u) / 8u;
                else if (bits == 16)
                    idx_bytes = (uint64_t)nrow * 2u;
                else
                    return CLARUS_E_DATA;
                off_bytes = (uint64_t)(nuniq + 1u) * 4u;
                if (cd.index_off > raw_len || idx_bytes > raw_len - cd.index_off ||
                    cd.data_off > raw_len || off_bytes > raw_len - cd.data_off ||
                    cd.pool_off > raw_len)
                    return CLARUS_E_DATA;
                if (idx_bytes + off_bytes > enc_len - pos)
                    return CLARUS_E_DATA;
                if (idx_bytes > 0)
                    memcpy(dst + cd.index_off, src + pos, (size_t)idx_bytes);
                pos += (size_t)idx_bytes;
                memcpy(dst + cd.data_off, src + pos, (size_t)off_bytes);
                pos += (size_t)off_bytes;
                pool_len = fl_rd32(dst + cd.data_off + (size_t)nuniq * 4u);
                if (pool_len > raw_len - cd.pool_off || pool_len > enc_len - pos)
                    return CLARUS_E_DATA;
                if (pool_len > 0)
                    memcpy(dst + cd.pool_off, src + pos, pool_len);
                pos += pool_len;
            } else if (cd.mode == CLARUS_PK_COL_BLOCKED) {
                uint32_t shift = cd.param, bsize;
                uint64_t nblocks, idx_bytes;

                if (shift > 6u)
                    return CLARUS_E_DATA;
                bsize = 1u << shift;
                nblocks = ((uint64_t)nrow + bsize - 1u) >> shift;
                idx_bytes = nblocks * 4u;
                if (cd.index_off > raw_len || idx_bytes > raw_len - cd.index_off ||
                    cd.data_off > raw_len || cd.pool_off > raw_len - cd.data_off ||
                    idx_bytes + cd.pool_off > enc_len - pos)
                    return CLARUS_E_DATA;
                if (idx_bytes > 0)
                    memcpy(dst + cd.index_off, src + pos, (size_t)idx_bytes);
                pos += (size_t)idx_bytes;
                if (cd.pool_off > 0)
                    memcpy(dst + cd.data_off, src + pos, cd.pool_off);
                pos += cd.pool_off;
            } else {
                return CLARUS_E_DATA;
            }
        } else if (cm == TCOL_HEX_KEYS) {
            uint32_t groups = cd.nuniq, rows = 0;
            if (c || cd.mode != CLARUS_PK_COL_HEX || (cd.param != 4 && cd.param != 5) ||
                !groups || groups > (1u << (4 * cd.param - 5)) || nrow > UINT16_MAX ||
                cd.index_off > raw_len || 2u * groups > raw_len - cd.index_off ||
                cd.data_off > raw_len || 4u * groups > raw_len - cd.data_off ||
                4u * groups > enc_len - pos)
                return CLARUS_E_DATA;
            for (unsigned j = 0; j < groups; j++) {
                uint32_t mask = fl_rd32(src + pos);
                if (rows > nrow)
                    return CLARUS_E_DATA;
                fl_wr16(dst + cd.index_off + 2u * j, (uint16_t)rows);
                fl_wr32(dst + cd.data_off + 4u * j, mask);
                rows += clarus_count_ones(mask);
                pos += 4;
            }
            if (rows != nrow)
                return CLARUS_E_DATA;
        } else if (cm == TCOL_ALTERNATES) {
            if (!c || cmodes[c - 1] != TCOL_DICT_COMPACT ||
                !read_alternates(src, enc_len, &pos, dst, raw_len, nrow, cp - sizeof cd, &cd))
                return CLARUS_E_DATA;
        } else if (cm == TCOL_BLOCKED_PLAIN) {
            uint32_t shift = cd.param, bsize;
            uint64_t nblocks;
            size_t spos = 0;

            if (cd.mode != CLARUS_PK_COL_BLOCKED || shift > 6u)
                return CLARUS_E_DATA;
            bsize = 1u << shift;
            nblocks = ((uint64_t)nrow + bsize - 1u) >> shift;
            if (cd.index_off > raw_len || nblocks * 4u > raw_len - cd.index_off ||
                cd.data_off > raw_len || cd.pool_off > raw_len - cd.data_off ||
                cd.pool_off > enc_len - pos)
                return CLARUS_E_DATA;
            if (cd.pool_off > 0)
                memcpy(dst + cd.data_off, src + pos, cd.pool_off);
            pos += cd.pool_off;
            for (uint32_t r = 0; r < nrow; r++) {
                uint32_t slen = 0;

                if ((r & (bsize - 1u)) == 0)
                    fl_wr32(dst + cd.index_off + (size_t)(r >> shift) * 4u, (uint32_t)spos);
                if (!fl_rd_uleb(dst + cd.data_off, cd.pool_off, &spos, &slen) ||
                    slen > cd.pool_off - spos)
                    return CLARUS_E_DATA;
                spos += slen;
            }
            if (spos != cd.pool_off)
                return CLARUS_E_DATA;
        } else if (cm == TCOL_BLOCKED_FC || clarus_sorted_column(cm)) {
            uint32_t shift = cd.param, bsize, fc_len;
            uint64_t nblocks;
            size_t fc_end, out_pos = 0;
            uint8_t *prev = NULL;
            size_t prev_cap = 0, prev_len = 0;
            int rc = CLARUS_E_OK;

            bool front = cd.mode == CLARUS_PK_COL_FRONT && c == 0 && cm != TCOL_BLOCKED_FC;
            if ((!front && cd.mode != CLARUS_PK_COL_BLOCKED) || shift > 6u || enc_len - pos < 4u)
                return CLARUS_E_DATA;
            bsize = 1u << shift;
            nblocks = ((uint64_t)nrow + bsize - 1u) >> shift;
            if (cd.index_off > raw_len || nblocks * 4u > raw_len - cd.index_off ||
                cd.data_off > raw_len || cd.pool_off > raw_len - cd.data_off)
                return CLARUS_E_DATA;
            if (clarus_sorted_column(cm)) {
                gap_index *letters = NULL;
                if (cm != TCOL_BLOCKED_SORTED) {
                    letters = malloc(sizeof *letters);
                    if (!letters)
                        return CLARUS_E_NOMEM;
                }
                clarus_suffix_ranks *history = NULL;
                if (cm == TCOL_BLOCKED_SUFFIX) {
                    history = calloc(SUFFIX_BUCKETS, sizeof *history);
                    if (!history) {
                        free(letters);
                        return CLARUS_E_NOMEM;
                    }
                }
                size_t start = pos;
                bool valid = decode_sorted(src, enc_len, &pos, dst, &cd, nrow, letters,
                                           cm == TCOL_BLOCKED_GROUPED || history, history);
                free(history);
                free(letters);
                if (!valid)
                    return CLARUS_E_DATA;
                if (c == 0)
                    spans = src + start + SORTED_HEADER;
                continue;
            }
            fc_len = fl_rd32(src + pos);
            pos += 4u;
            if (fc_len > enc_len - pos)
                return CLARUS_E_DATA;
            fc_end = pos + fc_len;
            for (uint32_t r = 0; r < nrow; r++) {
                uint32_t lcp = 0, sfx = 0, cur_len, ulen;

                if ((r & (bsize - 1u)) == 0)
                    fl_wr32(dst + cd.index_off + (size_t)(r >> shift) * 4u, (uint32_t)out_pos);
                if (!fl_rd_uleb(src, fc_end, &pos, &lcp) || !fl_rd_uleb(src, fc_end, &pos, &sfx) ||
                    lcp > prev_len || sfx > fc_end - pos || (uint64_t)lcp + sfx > UINT32_MAX) {
                    rc = CLARUS_E_DATA;
                    break;
                }
                cur_len = lcp + sfx;
                if (!grow_buf(&prev, &prev_cap, cur_len > 0 ? cur_len : 1u)) {
                    rc = CLARUS_E_NOMEM;
                    break;
                }
                if (sfx > 0) {
                    memcpy(prev + lcp, src + pos, sfx);
                    pos += sfx;
                }
                prev_len = cur_len;
                ulen = fl_uleb_len(cur_len);
                if ((uint64_t)ulen + cur_len > cd.pool_off - out_pos) {
                    rc = CLARUS_E_DATA;
                    break;
                }
                out_pos += fl_wr_uleb(dst + cd.data_off + out_pos, cur_len);
                if (cur_len > 0) {
                    memcpy(dst + cd.data_off + out_pos, prev, cur_len);
                    out_pos += cur_len;
                }
            }
            free(prev);
            if (rc != CLARUS_E_OK)
                return rc;
            if (pos != fc_end || out_pos != cd.pool_off)
                return CLARUS_E_DATA;
        } else if (cm == TCOL_FIXED_B64_DELTA) {
            uint32_t M;
            uint64_t tot_cells, tot_bytes;
            const uint8_t *lo, *hi;
            uint8_t *op;

            if (cd.mode != CLARUS_PK_COL_FIXED || cd.nuniq == 0 || (cd.nuniq % 3u) != 0)
                return CLARUS_E_DATA;
            M = cd.nuniq / 3u;
            tot_cells = (uint64_t)nrow * M;
            tot_bytes = (uint64_t)nrow * cd.nuniq;
            if (cd.data_off > raw_len || tot_bytes > raw_len - cd.data_off ||
                tot_cells * 2u > enc_len - pos)
                return CLARUS_E_DATA;
            lo = src + pos;
            hi = lo + (size_t)tot_cells;
            pos += (size_t)(tot_cells * 2u);
            op = dst + cd.data_off;
            for (uint32_t i = 0; i < nrow; i++) {
                uint16_t acc = 0;

                for (uint32_t j = 0; j < M; j++) {
                    size_t k = (size_t)i * M + j;
                    uint16_t d = (uint16_t)((uint16_t)lo[k] | ((uint16_t)hi[k] << 8));

                    acc = (uint16_t)(acc + d);
                    op[0] = (uint8_t)fl_b64[(acc >> 12) & 63u];
                    op[1] = (uint8_t)fl_b64[(acc >> 6) & 63u];
                    op[2] = (uint8_t)fl_b64[acc & 63u];
                    op += 3;
                }
            }
        } else if (cm == TCOL_DICT_COMPACT || cm == TCOL_DICT_MATRIX ||
                   cm == TCOL_DICT_LENGTH || cm == TCOL_PAIRED || cm == TCOL_TAGS) {
            uint32_t bits = cd.param, nuniq = cd.nuniq;
            uint64_t idx_bytes, off_bytes, poff = 0;

            bool binary = cd.mode == CLARUS_PK_COL_COSTS;
            if (!nuniq)
                return CLARUS_E_DATA;
            if (cm == TCOL_PAIRED || cm == TCOL_TAGS) {
                if (!spans || ncol != 3 || !c || cd.mode != CLARUS_PK_COL_PAIRED ||
                    cmodes[1] != cm || cmodes[2] != cm ||
                    bits != (c == 1 ? 0u : CLARUS_PK_SCORE_BITS) ||
                    nuniq > (c == 1 ? CLARUS_PK_SCORES : CLARUS_PK_TAGS) ||
                    (c == 2 && cd.index_off != fl_rd32(cp - sizeof cd + 4)))
                    return CLARUS_E_DATA;
                idx_bytes = c == 1 ? 2ull * nrow : 0;
            } else if (!binary && cd.mode != CLARUS_PK_COL_DICT)
                return CLARUS_E_DATA;
            else if (bits == 0)
                idx_bytes = 0;
            else if (bits == 1 || bits == 2 || bits == 4 || bits == 8)
                idx_bytes = ((uint64_t)nrow * bits + 7u) / 8u;
            else if (bits == 16)
                idx_bytes = (uint64_t)nrow * 2u;
            else
                return CLARUS_E_DATA;
            off_bytes = (uint64_t)(nuniq + 1u) * 4u;
            if (cd.index_off > raw_len || idx_bytes > raw_len - cd.index_off ||
                cd.data_off > raw_len || off_bytes > raw_len - cd.data_off ||
                cd.pool_off > raw_len)
                return CLARUS_E_DATA;
            if (cm == TCOL_TAGS && c == 1)
                idx_bytes = (uint64_t)nrow + 4; /* low bytes and tag stream length */
            if (cm == TCOL_DICT_MATRIX) {
                if (idx_bytes > enc_len - pos)
                    return CLARUS_E_DATA;
                int rc = unfilter_matrix(src, enc_len - (size_t)idx_bytes, &pos, nuniq,
                                         dst + cd.data_off, dst + cd.pool_off,
                                         raw_len - cd.pool_off, binary);
                if (rc != CLARUS_E_OK)
                    return rc;
            } else {
                fl_wr32(dst + cd.data_off, 0);
                for (uint32_t u = 0; u < nuniq; u++) {
                    uint32_t ulen = 0;

                    if (!fl_rd_uleb(src, enc_len, &pos, &ulen))
                        return CLARUS_E_DATA;
                    poff += ulen;
                    if (poff > raw_len - cd.pool_off)
                        return CLARUS_E_DATA;
                    fl_wr32(dst + cd.data_off + (size_t)(u + 1u) * 4u, (uint32_t)poff);
                }
                if (poff + idx_bytes > enc_len - pos)
                    return CLARUS_E_DATA;
                if (poff > 0)
                    memcpy(dst + cd.pool_off, src + pos, (size_t)poff);
                pos += (size_t)poff;
            }
            if (cm == TCOL_PAIRED || cm == TCOL_TAGS) {
                if (cm == TCOL_TAGS && c == 1) {
                    const uint8_t *front = src + pool;
                    uint32_t off = fl_rd32(front + 8), len = fl_rd32(front + 12);
                    uint32_t bytes = fl_rd32(src + pos + nrow);
                    if (*front != CLARUS_PK_COL_FRONT || off > cd.index_off || len > cd.index_off - off ||
                        bytes > enc_len - pos - idx_bytes)
                        return CLARUS_E_DATA;
                    clarus_tag_keys keys = { dst + off, len, nrow, front[1] };
                    int rc = clarus_tags_decode(&keys, dst + cd.index_off, src + pos + idx_bytes, bytes);
                    if (rc != CLARUS_E_OK)
                        return rc;
                    idx_bytes += bytes;
                }
                if (c == 1 && !read_tagged_words(src + pos, spans, dst + cd.index_off, nrow,
                                                 nuniq, fl_rd16(cp + sizeof cd + 2), cm == TCOL_TAGS))
                    return CLARUS_E_DATA;
            } else if (cm == TCOL_DICT_LENGTH) {
                if (!spans || (bits != 8 && bits != 16))
                    return CLARUS_E_DATA;
                uint32_t next[LENGTH_GROUPS];
                clarus_pk_length_starts(spans, nrow, next);
                const uint8_t *span = spans;
                uint8_t *out = dst + cd.index_off;
                for (uint32_t r = 0; r < nrow; r++) {
                    uint32_t i = next[clarus_pk_length_group(&span)]++;
                    *out++ = src[pos + i];
                    if (bits == 16)
                        *out++ = src[pos + nrow + i];
                }
            } else if (bits == 16) {
                const uint8_t *lo = src + pos;
                const uint8_t *hi = lo + nrow;

                for (uint32_t r = 0; r < nrow; r++) {
                    dst[cd.index_off + (size_t)r * 2u] = lo[r];
                    dst[cd.index_off + (size_t)r * 2u + 1u] = hi[r];
                }
            } else if (idx_bytes > 0) {
                memcpy(dst + cd.index_off, src + pos, (size_t)idx_bytes);
            }
            pos += (size_t)idx_bytes;
        } else if (cm == TCOL_BLOCKED_SEMIPIPE) {
            int rc;

            if (cd.mode != CLARUS_PK_COL_BLOCKED && cd.mode != CLARUS_PK_COL_ANALYSES)
                return CLARUS_E_DATA;
            rc = unfilter_table_semipipe(src, enc_len, &pos, nrow, &cd, dst, raw_len);
            if (rc != CLARUS_E_OK)
                return rc;
        } else {
            return CLARUS_E_DATA;
        }
    }

    return pos == enc_len ? CLARUS_E_OK : CLARUS_E_DATA;
}

/* ---- LEX_V2 decoder -------------------------------------------------------------------------- */

/* One short symbol holds a six-bit phone and optionally the two
   preceding syllable bytes (.0, .1 or .2). Prefixes count symbols.
   The sibling edit script still sees the original byte sequence. */
static bool lex_short_span(clarus_lex_pron *p, unsigned *keep, unsigned *add)
{
    if (p->pos >= p->size)
        return false;
    uint8_t h = p->src[p->pos++];
    *keep = h >> 4;
    *add = h & 15u;
    if (h == 255) {
        if (p->size - p->pos < 2)
            return false;
        *keep = p->src[p->pos++];
        *add = p->src[p->pos++];
    }
    return *add <= p->size - p->pos && *keep + *add;
}

/* The primary stream already contains the packed symbols. Its prefix
   can cross a block boundary. Restore the full reading only at these
   restart points so subsequent lookups never need a previous block. */
static unsigned lex_keep_packed(clarus_lex_pron *p, clarus_lx_prefix *prev, bool restart,
                                bool more, uint8_t *out, size_t room)
{
    unsigned keep, add;
    if (!lex_short_span(p, &keep, &add) || keep > prev->n || keep + add > CLARUS_LX_PHONES)
        return 0;
    memcpy(prev->phone + keep, p->src + p->pos, add);
    p->pos += add;
    prev->n = (uint8_t)(keep + add);
    if (restart)
        keep = 0;
    return clarus_prefix_suffix(prev->phone + keep, keep, prev->n - keep, more, out, room);
}

static bool lex_unpack(clarus_lex_pron *p, const uint8_t *src, unsigned keep, unsigned add)
{
    unsigned n = 0;
    for (unsigned i = 0; i < keep; i++) {
        if (n == p->len)
            return false;
        n += p->value[n] == '.' ? 3u : 1u;
    }
    for (unsigned i = 0; i < add; i++) {
        unsigned b = src[i];
        unsigned stress = b >> 6;
        if (n + (stress ? 3u : 1u) > LEX_PRON_LIMIT)
            return false;
        if (stress) {
            p->value[n++] = '.';
            p->value[n++] = (uint8_t)('0' + stress - 1);
        }
        p->value[n++] = (uint8_t)(64 + (b & 63u));
    }
    p->len = n;
    return true;
}

static bool lex_expand_phones(clarus_lex_pron *p, unsigned keep, unsigned add)
{
    const uint8_t *src = p->src + p->pos;
    p->pos += add;
    return lex_unpack(p, src, keep, add);
}

/* Read a prefix-coded pronunciation. */
bool clarus_lex_read(clarus_lex_pron *p)
{
    uint32_t prefix, suffix;

    if (p->pos >= p->size)
        return false;
    if (p->compact) {
        unsigned keep, add;
        return lex_short_span(p, &keep, &add) && lex_expand_phones(p, keep, add);
    }
    prefix = p->src[p->pos++];
    if (prefix > p->len || !fl_rd_uleb(p->src, p->size, &p->pos, &suffix) ||
        suffix > p->size - p->pos || suffix > LEX_PRON_LIMIT - prefix || !(prefix + suffix))
        return false;
    memcpy(p->value + prefix, p->src + p->pos, suffix);
    p->pos += suffix;
    p->len = prefix + suffix;
    return true;
}

/* Each spelling context has its own short list of exact phone
   fragments. The common choices fit in four bits. Counted columns
   keep both the spelling and rank streams sequential. */
struct lex_letters {
    clarus_letter_stream *stream;
    uint16_t offset[LX_CONTEXTS + 1];
    const uint8_t *parts, *keep, *ranks, *extra, *end;
    uint32_t entry, entries, used, symbols;
    uint8_t lengths[LX_GRAPHEMES + 1];
    unsigned aligned;
    clarus_lx_prefix reading;

    /* Only needed when decoding a sibling directly from this stream. */
    const uint8_t *words;
    size_t pos, size;
    unsigned variants, len;
    uint8_t word[LX_GRAPHEMES];
};

static int lex_letters_open(struct lex_letters *a, const uint8_t *src, size_t size)
{
    a->stream = NULL;
    if (size < 44 || fl_rd32(src + 4) != CLARUS_LX_PREFIX_VERSION)
        return CLARUS_E_DATA;
    uint32_t words = fl_rd32(src + 32), bytes = fl_rd32(src + 40);
    uint32_t coded = fl_rd32(src + 36);
    if ((uint64_t)words + coded + bytes != size - 44 || bytes < 4 + LX_CONTEXTS)
        return CLARUS_E_DATA;
    a->words = src + 44;
    a->size = words;
    a->pos = a->variants = a->len = 0;
    a->aligned = a->lengths[0] = 0;
    a->entry = a->used = 0;
    a->entries = fl_rd32(src + 16);
    const uint8_t *p = a->words + words + coded;
    a->symbols = fl_rd32(p);
    unsigned total = 0;
    a->offset[0] = 0;
    for (unsigned i = 0; i < LX_CONTEXTS; i++) {
        total += p[4 + i];
        if (total > UINT16_MAX)
            return CLARUS_E_DATA;
        a->offset[i + 1] = (uint16_t)total;
    }
    size_t keep = a->entries / 2 + (a->entries & 1u);
    size_t ranks = a->symbols / 2 + (a->symbols & 1u);
    if (coded)
        keep = ranks = 0;
    if (4u + LX_CONTEXTS + 3u * total + (uint64_t)keep + ranks > bytes)
        return CLARUS_E_DATA;
    a->parts = p + 4 + LX_CONTEXTS;
    a->keep = a->parts + 3u * total;
    a->ranks = a->keep + keep;
    a->extra = a->ranks + ranks;
    a->end = p + bytes;
    return coded ? clarus_letter_open(&a->stream, a->words + words, coded) : CLARUS_E_OK;
}

static unsigned lex_nibble(const uint8_t *column, uint32_t index)
{
    return (column[index >> 1] >> ((index & 1u) * 4)) & 15u;
}

static unsigned lex_choice(struct lex_letters *a, unsigned v)
{
    if (v != LX_ESCAPE)
        return v;
    return a->extra < a->end ? *a->extra++ : 256u;
}

static bool lex_letters_read(struct lex_letters *a, const uint8_t *word, unsigned len, unsigned shared)
{
    if (a->entry == a->entries || len > LX_GRAPHEMES || shared > len)
        return false;
    unsigned drop = a->stream ? clarus_letter_drop(a->stream, word, len, shared, 0)
                              : lex_nibble(a->keep, a->entry);
    a->entry++;
    drop = lex_choice(a, drop);
    uint8_t *phone = a->reading.phone;
    if (drop == LX_LITERAL) {
        if (a->extra == a->end)
            return false;
        unsigned n = *a->extra++;
        if (!n || n > CLARUS_LX_PHONES || (size_t)(a->end - a->extra) < n)
            return false;
        a->aligned = 0;
        a->reading.n = (uint8_t)n;
        memcpy(phone, a->extra, n);
        a->extra += n;
        return true;
    }
    if (drop > shared || shared - drop > a->aligned)
        return false;
    unsigned keep = shared - drop, n = a->lengths[keep];
    for (unsigned i = keep; i < len; i++) {
        unsigned group = clarus_letter_group(word, len, i);
        if (group >= LX_CONTEXTS || a->used == a->symbols)
            return false;
        unsigned choices = a->offset[group + 1] - a->offset[group];
        if (!choices)
            return false;
        unsigned rank = a->stream ? clarus_letter_rank(a->stream, word, len, i, group, phone, n, choices, 0)
                                  : lex_nibble(a->ranks, a->used);
        a->used++;
        unsigned at = a->offset[group] + lex_choice(a, rank);
        if (at >= a->offset[group + 1])
            return false;
        const uint8_t *p = a->parts + 3u * at;
        if (p[0] > 2 || n + p[0] > CLARUS_LX_PHONES)
            return false;
        if (p[0])
            phone[n++] = p[1];
        if (p[0] == 2)
            phone[n++] = p[2];
        a->lengths[i + 1] = (uint8_t)n;
    }
    a->aligned = len;
    a->reading.n = (uint8_t)n;
    return n != 0;
}

static bool lex_letters_done(const struct lex_letters *a)
{
    return a->entry == a->entries && a->used == a->symbols && a->extra == a->end &&
           (!a->stream || clarus_letter_done(a->stream));
}

/* A high bit starts a word. The next two bits count alternate
   readings, the low five delete a suffix of the last spelling. */
static bool lex_short_word(const uint8_t *words, size_t size, size_t *pos, unsigned prev,
                           uint8_t *prefix, uint8_t *suffix, unsigned *variants)
{
    if (*pos == size)
        return false;
    unsigned h = words[(*pos)++];
    if (h < 128 || (h & 31u) > prev)
        return false;
    *variants = 1u + ((h >> 5) & 3u);
    *prefix = (uint8_t)(prev - (h & 31u));
    size_t end = *pos;
    while (end < size && words[end] < 128)
        end++;
    if (end - *pos > 255)
        return false;
    *suffix = (uint8_t)(end - *pos);
    return true;
}

enum lex_source { LEX_PLAIN_COLUMN, LEX_SHORT_COLUMN, LEX_RESIDENT, LEX_BY_LETTER };

/* The inputs stay independent. A replacement must not affect the prefix
   of the next base pronunciation or the next literal in the target. */
struct lex_tmp {
    uint8_t word[256];
    clarus_lex_pron base, target;
    uint32_t base_word;
    struct lex_letters *letters;
    uint8_t source;
    bool more;
    const uint8_t *rule[LEX_RULE_LIMIT];
    const uint8_t *ops;
    uint32_t ops_left;
    unsigned nrule;
};

static bool lex_rules(struct lex_tmp *t)
{
    clarus_lex_pron *p = &t->target;

    if (!p->size)
        return false;
    unsigned header = p->src[p->pos++];
    t->nrule = header & ~LEX_NONRHOTIC;
    if (t->nrule > LEX_RULE_LIMIT)
        return false;
    for (unsigned i = 0; i < t->nrule; i++) {
        if (p->size - p->pos < 2)
            return false;
        const uint8_t *r = p->src + p->pos;
        unsigned n = 2u + r[0] + r[1];

        if (!r[0] || r[0] > LEX_EDIT_LIMIT || r[1] > LEX_EDIT_LIMIT || n > p->size - p->pos)
            return false;
        t->rule[i] = r;
        p->pos += n;
    }
    if (header & LEX_NONRHOTIC) {
        if (p->size - p->pos < 4)
            return false;
        t->ops_left = fl_rd32(p->src + p->pos);
        p->pos += 4;
        if (t->ops_left > p->size - p->pos)
            return false;
        t->ops = p->src + p->pos;
        p->pos += t->ops_left;
    }
    return true;
}

/* When the primary dictionary is already open, its immutable packed
   records can supply the base of a deferred sibling. Skip each word
   header once, including when a word has several pronunciations. */
static bool lex_resident_pron(struct lex_tmp *t)
{
    clarus_lex_pron *a = &t->base;
    if (!t->more) {
        if (a->pos == a->size)
            return false;
        unsigned n = a->src[a->pos++];
        if (!(t->base_word++ & 15u)) {
            a->len = 0;
        } else if (n == 255) {
            if (a->size - a->pos < 2)
                return false;
            n = a->src[a->pos + 1];
            a->pos += 2;
        } else {
            n &= 15u;
        }
        if (n > a->size - a->pos)
            return false;
        a->pos += n;
    }
    unsigned keep, add;
    unsigned h = clarus_prefix_span(a->src + a->pos, a->size - a->pos, &keep, &add, &t->more);
    if (!h)
        return false;
    a->pos += h;
    return lex_expand_phones(a, keep, add);
}

/* When the second locale opens first, walk the aligned input directly.
   No expansion of the primary dictionary is needed. */
static bool lex_base_read(struct lex_tmp *t)
{
    if (t->source == LEX_RESIDENT)
        return lex_resident_pron(t);
    if (t->source != LEX_BY_LETTER)
        return clarus_lex_read(&t->base);
    struct lex_letters *a = t->letters;
    unsigned shared = a->len;
    if (!a->variants) {
        uint8_t prefix, suffix;
        if (!lex_short_word(a->words, a->size, &a->pos, a->len, &prefix, &suffix, &a->variants))
            return false;
        shared = prefix;
        a->len = shared + suffix;
        if (!a->len || a->len > LX_GRAPHEMES)
            return false;
        memcpy(a->word + shared, a->words + a->pos, suffix);
        a->pos += suffix;
    }
    a->variants--;
    if (!lex_letters_read(a, a->word, a->len, shared))
        return false;
    if (!a->variants && a->pos == a->size && lex_letters_done(a))
        t->base.pos = t->base.size;
    return lex_unpack(&t->base, a->reading.phone, 0, a->reading.n);
}

static bool lex_rewrite(struct lex_tmp *t)
{
    clarus_lex_pron *a = &t->base, *b = &t->target;
    unsigned op;
    do {
        if (t->ops) {
            if (!t->ops_left)
                return false;
            op = *t->ops++;
            t->ops_left--;
        } else {
            if (b->pos == b->size)
                return false;
            op = b->src[b->pos++];
            if (op >= LEX_RULE + LEX_RULE_LIMIT)
                return false;
        }
        if (op == LEX_INSERT)
            return clarus_lex_read(b);
        if (!lex_base_read(t))
            return false;
    } while (op == LEX_SKIP);

    if (op == LEX_LITERAL)
        return clarus_lex_read(b);
    if (t->ops) {
        b->len = clarus_nonrhotic(a->value, a->len, b->value);
        if (!b->len)
            return false;
    } else {
        memcpy(b->value, a->value, a->len);
        b->len = a->len;
    }
    if (op == LEX_COPY)
        return true;
    for (unsigned j = 0; j < LEX_CHAIN_MAX; j++) {
        unsigned index = (op & ~LEX_MORE) - LEX_RULE;
        bool last = index >= LEX_LAST;
        if (last)
            index -= LEX_LAST;
        if (index >= t->nrule)
            return false;
        const uint8_t *r = t->rule[index];
        b->len = clarus_lex_replace(b->value, b->len, r + 2, r[0], r[1], last);
        if (!b->len)
            return false;
        if (!(op & LEX_MORE))
            return true;
        if (!t->ops_left)
            return false;
        op = *t->ops++;
        t->ops_left--;
    }
    return false;
}

static int lex_v2_with(const uint8_t *src, size_t enc_len, uint8_t *dst, size_t raw_len,
                       struct lex_tmp *t, bool compact)
{
    uint32_t ver, total, nword, nentry, nblock;
    uint32_t len_wfc, len_tags, len_pfc;
    const uint8_t *wfc_p, *nvar_p, *tags_p, *pfc_p;
    size_t wpos = 0, tpos = 0, out_pos;
    uint8_t *word = t->word;
    uint32_t prev_wn = 0;
    uint64_t sum_var = 0;

    if (raw_len < 32u || enc_len < 32u + 12u)
        return CLARUS_E_DATA;
    if (memcmp(src, "CLLX", 4) != 0)
        return CLARUS_E_DATA;
    ver    = fl_rd32(src + 4u);
    total  = fl_rd32(src + 8u);
    nword  = fl_rd32(src + 12u);
    nentry = fl_rd32(src + 16u);
    nblock = fl_rd32(src + 24u);
    bool packed = ver == CLARUS_LX_PREFIX_VERSION;
    clarus_lx_prefix prev = { 0 };
    if ((!packed && ver != 2u) || total != raw_len || nword == 0)
        return CLARUS_E_DATA;
    if (nblock != 1u + (nword - 1u) / 16u || (uint64_t)nblock * 4u > raw_len - 32u)
        return CLARUS_E_DATA;

    len_wfc  = fl_rd32(src + 32u);
    len_tags = fl_rd32(src + 36u);
    len_pfc  = fl_rd32(src + 40u);
    bool aligned = t->letters && !t->base.src;
    uint32_t counts = compact ? 0 : nword;
    if ((compact && !aligned && len_tags) || (uint64_t)len_wfc + counts + len_tags + len_pfc != enc_len - 44u)
        return CLARUS_E_DATA;

    wfc_p  = src + 44u;
    nvar_p = wfc_p + len_wfc;
    tags_p = nvar_p + counts;
    pfc_p  = tags_p + len_tags;
    t->target.src = pfc_p;
    t->target.size = len_pfc;
    if (aligned)
        tpos = len_tags;  /* optional choice stream consumed by lex_letters_read */
    t->target.compact = compact && !t->base.src && !aligned;
    t->target.pos = t->target.len = 0;
    t->ops = NULL;
    t->ops_left = 0;
    if (t->base.src && !lex_rules(t))
        return CLARUS_E_DATA;

    memset(dst, 0, raw_len);
    memcpy(dst, src, 32u);
    out_pos = 32u + (size_t)nblock * 4u;

    for (uint32_t w = 0; w < nword; w++) {
        uint8_t lcp, sfx;
        uint32_t wn, nv;

        if (compact) {
            if (!lex_short_word(wfc_p, len_wfc, &wpos, prev_wn, &lcp, &sfx, &nv))
                return CLARUS_E_DATA;
        } else {
            if (len_wfc - wpos < 2u || !nvar_p[w])
                return CLARUS_E_DATA;
            lcp = wfc_p[wpos++];
            sfx = wfc_p[wpos++];
            nv = nvar_p[w];
        }
        wn = (uint32_t)lcp + (uint32_t)sfx;
        if (lcp > prev_wn || wn == 0 || wn > 255u || sfx > len_wfc - wpos)
            return CLARUS_E_DATA;
        /* The stored prefix can be shorter than the common one.
           Extend it against the previous word before changing the
           suffix. Aligned pronunciations still use the stored lcp. */
        uint32_t pfx = lcp;
        const uint8_t *suffix = wfc_p + wpos;
        while (pfx < prev_wn && pfx < wn && word[pfx] == suffix[pfx - lcp])
            pfx++;
        memcpy(word + pfx, suffix + (pfx - lcp), wn - pfx);
        wpos += sfx;

        if ((w & 15u) == 0) {
            if (1u + wn > raw_len - out_pos)
                return CLARUS_E_DATA;
            if (!t->target.compact)
                prev.n = 0;
            fl_wr32(dst + 32u + (size_t)(w >> 4) * 4u, (uint32_t)out_pos);
            dst[out_pos++] = (uint8_t)wn;
            memcpy(dst + out_pos, word, wn);
            out_pos += wn;
        } else {
            uint32_t dsfx = wn - pfx;
            if (pfx <= 14u && dsfx <= 15u) {
                if (1u + dsfx > raw_len - out_pos)
                    return CLARUS_E_DATA;
                dst[out_pos++] = (uint8_t)((pfx << 4) | dsfx);
            } else {
                if (3u + dsfx > raw_len - out_pos)
                    return CLARUS_E_DATA;
                dst[out_pos++] = 0xFFu;
                dst[out_pos++] = (uint8_t)pfx;
                dst[out_pos++] = (uint8_t)dsfx;
            }
            if (dsfx > 0) {
                memcpy(dst + out_pos, word + pfx, dsfx);
                out_pos += dsfx;
            }
        }
        prev_wn = wn;

        sum_var += nv;
        for (uint32_t k = 0; k < nv; k++) {
            uint32_t tag = 0, pn;
            uint8_t eb;
            size_t need;

            if (!compact && (!fl_rd_uleb(tags_p, len_tags, &tpos, &tag) || tag > 65535u))
                return CLARUS_E_DATA;
            if (aligned) {
                struct lex_letters *a = t->letters;
                if (!lex_letters_read(a, word, wn, k ? wn : lcp))
                    return CLARUS_E_DATA;
                unsigned n = clarus_prefix_packed(&prev, a->reading.phone, a->reading.n,
                                                  k + 1u < nv, dst + out_pos, raw_len - out_pos);
                if (!n)
                    return CLARUS_E_DATA;
                out_pos += n;
                continue;
            }
            if (packed && t->target.compact) {
                unsigned n = lex_keep_packed(&t->target, &prev, !(w & 15u) && !k, k + 1u < nv,
                                              dst + out_pos, raw_len - out_pos);
                if (!n)
                    return CLARUS_E_DATA;
                out_pos += n;
                continue;
            }
            if (!(t->base.src ? lex_rewrite(t) : clarus_lex_read(&t->target)))
                return CLARUS_E_DATA;
            pn = t->target.len;
            if (packed) {
                unsigned n = clarus_prefix_entry(&prev, t->target.value, pn, k + 1u < nv,
                                                  dst + out_pos, raw_len - out_pos);
                if (tag || !n)
                    return CLARUS_E_DATA;
                out_pos += n;
                continue;
            }

            eb = (uint8_t)((k + 1u < nv ? 0x80u : 0u) |
                           (tag != 0 ? 0x40u : 0u) |
                           (pn <= 63u ? pn - 1u : 63u));
            need = 1u + (pn > 63u ? 2u : 0u) + (tag != 0 ? 2u : 0u) + pn;
            if (need > raw_len - out_pos)
                return CLARUS_E_DATA;
            dst[out_pos++] = eb;
            if (pn > 63u) {
                fl_wr16(dst + out_pos, (uint16_t)pn);
                out_pos += 2u;
            }
            if (tag != 0) {
                fl_wr16(dst + out_pos, (uint16_t)tag);
                out_pos += 2u;
            }
            memcpy(dst + out_pos, t->target.value, pn);
            out_pos += pn;
        }
    }

    bool complete = aligned ? lex_letters_done(t->letters) : t->target.pos == len_pfc;
    return (sum_var == nentry && wpos == len_wfc && tpos == len_tags && complete && !t->ops_left &&
            t->base.pos == t->base.size && out_pos == raw_len)
               ? CLARUS_E_OK
               : CLARUS_E_DATA;
}

struct lex_base {
    const uint8_t *src;
    size_t size;
    uint8_t source;
};

CLARUS_NOINLINE static int unfilter_lex_v2(const uint8_t *src, size_t enc_len, uint8_t *dst, size_t raw_len,
                                            const struct lex_base *base, uint8_t codec)
{
    size_t mark = clarus_scratch_mark();
    struct lex_tmp *t = CLARUS_SCRATCH_NEW(struct lex_tmp, 1);
    int rc = CLARUS_E_NOMEM;

    if (t) {
        t->base.src = base->src;
        t->base.size = base->size;
        t->base.compact = base->source == LEX_SHORT_COLUMN;
        t->source = base->source;
        t->letters = NULL;
        bool aligned = codec == CLARUS_PK_CODEC_LEX_LETTERS;
        if (aligned || base->source == LEX_BY_LETTER) {
            t->letters = CLARUS_SCRATCH_NEW(struct lex_letters, 1);
            if (!t->letters)
                goto done;
            rc = lex_letters_open(t->letters, aligned ? src : base->src, aligned ? enc_len : base->size);
            if (rc != CLARUS_E_OK)
                goto done;
        }
        t->base_word = 0;
        t->more = false;
        t->base.pos = t->base.len = 0;
        bool compact = codec != CLARUS_PK_CODEC_LEX_V2 && codec != CLARUS_PK_CODEC_LEX_RULES;
        rc = lex_v2_with(src, enc_len, dst, raw_len, t, compact);
        if (t->letters)
            clarus_letter_close(t->letters->stream);
    }

done:
    clarus_scratch_release(mark);
    return rc;
}

/* ---- CF01 container decoder ------------------------------------------------------------------ */

struct word_slots {
    uint32_t size, first, first_len, second, second_len, coded;
};

static bool word_layout(const uint8_t *src, size_t length, struct word_slots *s)
{
    if (length < 8u + WORD_TRAILER)
        return false;
    const uint8_t *t = src + length - WORD_TRAILER;
    *s = (struct word_slots){ fl_rd32(t), fl_rd32(t + 4), fl_rd32(t + 8),
                              fl_rd32(t + 12), fl_rd32(t + 16), fl_rd32(t + 20) };
    return s->size <= length - WORD_TRAILER && s->first >= 8 &&
           fl_rd32(src + 4) <= (s->first - 8) / 9 && s->first <= s->second &&
           s->first_len <= s->second - s->first && s->second <= s->size &&
           s->second_len <= s->size - s->second && s->coded <= s->second_len;
}

/* Restore shared spellings when the first dictionary is requested.
   Decode the first column into its reserved space. The compressed
   bytes in the second slot are then free for the edited spelling. */
static int restore_words(uint8_t *src, size_t *length, uint8_t *pool, size_t first, size_t bytes,
                         const clarus_pack *wanted)
{
    if (*length < 4 || memcmp(src, CLARUS_PK_WORD_MAGIC, 4))
        return CLARUS_E_OK;
    struct word_slots s;
    if (!word_layout(src, *length, &s))
        return CLARUS_E_DATA;
    size_t end = *length - WORD_TRAILER;
    size_t a = s.first, n = s.first_len, b = s.second, m = s.second_len;
    /* Only the current range is private. Borrow the largest requested
       section within it, keeping a deferred sibling's pages untouched. */
    void *work = NULL;
    size_t capacity = 0;
    if (pool && wanted) {
        for (uint32_t i = 0; i < wanted->nsection; i++) {
            const clarus_pk_dirent *d = wanted->dir + i;
            if (d->size > capacity && !(d->offset & 7u) && d->offset >= first && d->offset <= bytes &&
                d->size <= bytes - d->offset) {
                work = pool + d->offset;
                capacity = d->size;
            }
        }
    }
    int rc = clarus_words_decode(src + a, n, src + b, s.coded, work, capacity);
    if (rc != CLARUS_E_OK)
        return rc;
    for (size_t pos = s.size; pos < end;) {
        uint32_t keep, drop, add;
        if (!fl_rd_uleb(src, end, &pos, &keep) || keep > n || keep > m ||
            !fl_rd_uleb(src, end, &pos, &drop) || drop > n - keep ||
            !fl_rd_uleb(src, end, &pos, &add) || add > end - pos || add > m - keep)
            return CLARUS_E_DATA;
        memcpy(src + b, src + a, keep);
        memcpy(src + b + keep, src + pos, add);
        a += keep + drop;
        b += keep + add;
        n -= keep + drop;
        m -= keep + add;
        pos += add;
    }
    if (n != m)
        return CLARUS_E_DATA;
    memcpy(src + b, src + a, n);
    memcpy(src, CLARUS_PK_FILT_MAGIC, 4);
    *length = s.size;
    return CLARUS_E_OK;
}

int clarus_pk_restore_words_in(uint8_t *src, size_t *length, uint8_t *pool, size_t bytes,
                               const clarus_pack *wanted)
{
    return restore_words(src, length, pool, 0, bytes, wanted);
}

/* One static rANS distribution for a run of signed six-bit values.
   No dependence on matrix shape, row scale or vocabulary. */
static int unfilter_weights(const uint8_t *prefix, uint32_t len, uint8_t *dst, uint32_t raw,
                            const uint8_t *src, uint32_t size)
{
    if (len < 4u + WEIGHT_LIMIT_BYTES || size < 4u)
        return CLARUS_E_DATA;
    uint32_t begin = fl_rd32(prefix), literals = len - 4u - WEIGHT_LIMIT_BYTES;
    uint32_t state = fl_rd32(src);
    if (begin > literals || literals >= raw || state < WEIGHT_BASE || state >= WEIGHT_BASE * 256u)
        return CLARUS_E_DATA;

    /* For each slot keep the decoded byte, frequency minus one and
       offset within its symbol's interval. All three fit one word. */
    uint32_t *lookup = malloc(WEIGHT_SCALE * sizeof *lookup);
    if (!lookup)
        return CLARUS_E_NOMEM;
    int rc = CLARUS_E_DATA;
    uint32_t lo = 0;
    for (unsigned i = 0; i < WEIGHT_SYMBOLS; i++) {
        uint32_t hi = i + 1 == WEIGHT_SYMBOLS ? WEIGHT_SCALE : fl_rd16(prefix + 4 + 2 * i);
        if (hi < lo || hi > WEIGHT_SCALE)
            goto done;
        for (uint32_t j = lo; j < hi; j++)
            lookup[j] = ((uint32_t)(uint8_t)(i - 32u) << 24) | ((hi - lo - 1u) << 12) | (j - lo);
        lo = hi;
    }
    prefix += 4u + WEIGHT_LIMIT_BYTES;
    memcpy(dst, prefix, begin);
    uint32_t pos = 4, end = begin + (raw - literals);
    for (uint32_t i = begin; i < end; i++) {
        uint32_t entry = lookup[state % WEIGHT_SCALE];
        dst[i] = (uint8_t)(entry >> 24);
        state = (state / WEIGHT_SCALE) * (1u + ((entry >> 12) & 4095u)) + (entry & 4095u);
        while (state < WEIGHT_BASE) {
            if (pos == size)
                goto done;
            state = (state << 8) | src[pos++];
        }
    }
    if (state != WEIGHT_BASE || pos != size)
        goto done;
    memcpy(dst + end, prefix + begin, literals - begin);
    rc = CLARUS_E_OK;
done:
    free(lookup);
    return rc;
}

static int unfilter_stream(const uint8_t *prefix, uint32_t len, uint8_t *dst, uint32_t raw,
                           const uint8_t *stream, uint32_t size, uint8_t codec, uint8_t source)
{
    if (codec == CLARUS_PK_CODEC_WEIGHTS)
        return unfilter_weights(prefix, len, dst, raw, stream, size);
    if (codec == CLARUS_PK_CODEC_LEX_SHORT || codec == CLARUS_PK_CODEC_LEX_SHORT_RULES ||
        codec == CLARUS_PK_CODEC_LEX_LETTERS) {
        struct lex_base base = { stream, size, source };
        return unfilter_lex_v2(prefix, len, dst, raw, &base, codec);
    }
    return unfilter_clm2(prefix, len, dst, raw, stream, size, codec);
}

static bool tree_codec(uint8_t codec)
{
#if defined(CLARUS_PROCEDURAL) || defined(CLARUS_HOST_TOOL)
    codec &= (uint8_t)~CLARUS_PK_TARGET_PAIRS;
#endif
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
    codec &= (uint8_t)~CLARUS_PK_BANDS;
#endif
    return codec == CLARUS_PK_CODEC_TREE || codec == CLARUS_PK_CODEC_TREE_SETS;
}

struct clarus_pk_pending {
    clarus_pk_pending *next;
    const uint8_t *stream;
    uint8_t *dst;  /* Section start, or the pool base for a dictionary pair. */
    size_t off;
    uint32_t size, encoded, raw;
    uint8_t codec, source;
    uint8_t prefix[];
};

/* Include partial overlaps too. Once published, no byte reachable from
   a directory may change when another locale opens the same family. */
static bool requested(const clarus_pack *wanted, size_t off, uint32_t len)
{
    for (uint32_t i = 0; i < wanted->nsection; i++) {
        const clarus_pk_dirent *d = wanted->dir + i;
        if (d->offset < off + len && (uint64_t)d->offset + d->size > off)
            return true;
    }
    return false;
}

/* Entropy streams and resident pronunciations stay valid for the
   family's lifetime. Copy the pronunciation column only when a
   deferred lexicon depends on the temporary input buffer. */
static bool defer_stream(clarus_pk_pending **pending, const clarus_pack *wanted,
                         size_t off, const uint8_t *prefix, uint32_t len, uint8_t *dst, uint32_t raw,
                         const uint8_t *stream, uint32_t size, uint8_t codec, uint8_t source)
{
    uint32_t extra = codec == CLARUS_PK_CODEC_LEX_SHORT_RULES && source != LEX_RESIDENT ? size : 0;
    uint64_t bytes = sizeof(clarus_pk_pending) + (uint64_t)len + extra;
    if (pending && wanted && bytes < raw && !requested(wanted, off, raw)) {
        clarus_pk_pending *p = malloc((size_t)bytes);
        if (p) {
            *p = (clarus_pk_pending){ *pending, stream, dst, off, size, len, raw, codec, source };
            if (codec == CLARUS_PK_CODEC_LEX_PAIR) {
                /* Leave both output slots untouched except for the
                   compressed spellings. restore_words fills them
                   completely before parsing the inner directory. */
                struct word_slots s;
                if (!word_layout(prefix, len, &s)) {
                    free(p);
                    return false;
                }
                size_t mid = s.first + s.first_len, tail = s.second + s.second_len;
                memcpy(p->prefix, prefix, s.first);
                memcpy(p->prefix + mid, prefix + mid, s.second + s.coded - mid);
                memcpy(p->prefix + tail, prefix + tail, len - tail);
            } else {
                memcpy(p->prefix, prefix, len);
            }
            if (extra) {
                memcpy(p->prefix + len, stream, extra);
                p->stream = p->prefix + len;
            }
            *pending = p;
            return true;
        }
    }
    return false;
}

static int load_or_defer(clarus_pk_pending **pending, const clarus_pack *wanted,
                         size_t off, const uint8_t *prefix, uint32_t len, uint8_t *dst, uint32_t raw,
                         const uint8_t *stream, uint32_t size, uint8_t codec, uint8_t source)
{
    if (defer_stream(pending, wanted, off, prefix, len, dst, raw, stream, size, codec, source))
        return CLARUS_E_OK;
    return unfilter_stream(prefix, len, dst, raw, stream, size, codec, source);
}

void clarus_pk_discard_pending(clarus_pk_pending **pending)
{
    while (*pending) {
        clarus_pk_pending *p = *pending;
        *pending = p->next;
        free(p);
    }
}

static int open_pair(uint8_t *src, uint32_t *encoded, uint8_t *pool, size_t off, uint32_t raw,
                     const clarus_pack *wanted, clarus_pk_pending **pending);

int clarus_pk_load_pending(clarus_pk_pending **pending, const clarus_pack *wanted)
{
    while (*pending) {
        clarus_pk_pending *p = *pending;
        if (!requested(wanted, p->off, p->raw)) {
            pending = &p->next;
            continue;
        }
        int rc;
        if (p->codec == CLARUS_PK_CODEC_LEX_PAIR) {
            clarus_pk_pending *other = NULL;
            rc = open_pair(p->prefix, &p->encoded, p->dst, p->off, p->raw, wanted, &other);
            if (rc)
                clarus_pk_discard_pending(&other);
            while (other) {
                clarus_pk_pending *next = other->next;
                other->next = p->next;
                p->next = other;
                other = next;
            }
        } else {
            rc = unfilter_stream(p->prefix, p->encoded, p->dst, p->raw,
                                 p->stream, p->size, p->codec, p->source);
        }
        if (rc != CLARUS_E_OK)
            return rc;
        *pending = p->next;
        free(p);
    }
    return CLARUS_E_OK;
}

/* Keep offsets relative to the whole pool, even when expanding just
   the two dictionaries. Only the outer level owns a writable prefix. */
static int unfilter_family(const uint8_t *src, size_t src_len, const uint8_t *trees,
                           size_t tree_len, uint8_t *dst, size_t dst_len,
                           const clarus_pack *wanted, clarus_pk_pending **pending,
                           size_t out_pos, uint8_t *work)
{
    uint32_t nsec;
    size_t dir_pos, pay_pos;
    struct lex_base base = { 0 };

    if ((src == NULL && src_len != 0) || (dst == NULL && dst_len != 0) ||
        (trees == NULL && tree_len != 0))
        return CLARUS_E_ARG;
    if (src_len < 8u || memcmp(src, CLARUS_PK_FILT_MAGIC, 4) != 0)
        return CLARUS_E_DATA;
    if ((dst_len & 7u) != 0)
        return CLARUS_E_DATA;

    nsec = fl_rd32(src + 4u);
    if ((uint64_t)nsec * 9u > src_len - 8u)
        return CLARUS_E_DATA;
    dir_pos = 8u;
    pay_pos = 8u + (size_t)nsec * 9u;

    for (uint32_t i = 0; i < nsec; i++) {
        uint8_t codec = src[dir_pos];
        uint32_t raw_len = fl_rd32(src + dir_pos + 1u);
        uint32_t enc_len = fl_rd32(src + dir_pos + 5u);
        size_t padded = ((size_t)raw_len + 7u) & ~(size_t)7u;
        int rc;

        dir_pos += 9u;
        if (enc_len > src_len - pay_pos || padded < raw_len || padded > dst_len - out_pos)
            return CLARUS_E_DATA;
        if (codec == CLARUS_PK_CODEC_RAW) {
            if (enc_len != raw_len)
                return CLARUS_E_DATA;
            if (raw_len > 0)
                memcpy(dst + out_pos, src + pay_pos, raw_len);
            rc = CLARUS_E_OK;
        } else if (codec == CLARUS_PK_CODEC_CLM2
#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
                   || codec == CLARUS_PK_CODEC_CONTOURS || codec == (CLARUS_PK_CODEC_CONTOURS | CLARUS_PK_BANDS)
#endif
                  ) {
            rc = unfilter_clm2(src + pay_pos, enc_len, dst + out_pos, raw_len, NULL, 0, codec);
        } else if (tree_codec(codec) || codec == CLARUS_PK_CODEC_WEIGHTS) {
            if (enc_len < 4u)
                return CLARUS_E_DATA;
            uint32_t size = fl_rd32(src + pay_pos);

            if (size < 4u || size > tree_len)
                return CLARUS_E_DATA;
            rc = load_or_defer(pending, wanted, out_pos, src + pay_pos + 4u, enc_len - 4u,
                               dst + out_pos, raw_len, trees, size, codec, 0);
            trees += size;
            tree_len -= size;
        } else if (codec == CLARUS_PK_CODEC_LEX_PAIR && work) {
            /* Queue the shared spelling record only once. Its two
               dictionaries can still open independently afterwards. */
            uint8_t *pair = work + pay_pos;
            if (raw_len != padded || enc_len < WORD_PAIR_HEADER + WORD_TRAILER ||
                memcmp(pair, CLARUS_PK_WORD_MAGIC, 4) || fl_rd32(pair + 4) != 2 ||
                (pair[8] != CLARUS_PK_CODEC_LEX_LETTERS && pair[8] != CLARUS_PK_CODEC_LEX_SHORT) ||
                pair[17] != CLARUS_PK_CODEC_LEX_SHORT_RULES)
                return CLARUS_E_DATA;
            uint32_t n = enc_len;
            rc = defer_stream(pending, wanted, out_pos, pair, n, dst, raw_len, NULL, 0, codec, 0)
                 ? CLARUS_E_OK : open_pair(pair, &n, dst, out_pos, raw_len, wanted, pending);
        } else if (codec == CLARUS_PK_CODEC_TABLE_V2) {
            rc = unfilter_table_v2(src + pay_pos, enc_len, dst + out_pos, raw_len);
        } else if (codec == CLARUS_PK_CODEC_LEX_SHORT || codec == CLARUS_PK_CODEC_LEX_LETTERS) {
            /* The sibling may need the pronunciation column before
               the base dictionary itself is opened. Bound it here. */
            if (enc_len < 44 || fl_rd32(src + pay_pos + 40) > enc_len - 44)
                return CLARUS_E_DATA;
            rc = load_or_defer(pending, wanted, out_pos, src + pay_pos, enc_len, dst + out_pos,
                               raw_len, NULL, 0, codec, 0);
        } else if (codec == CLARUS_PK_CODEC_LEX_SHORT_RULES && base.src && base.source && base.size) {
            rc = load_or_defer(pending, wanted, out_pos, src + pay_pos, enc_len, dst + out_pos,
                               raw_len, base.src, (uint32_t)base.size, codec, base.source);
        } else if (codec == CLARUS_PK_CODEC_LEX_V2) {
            base = (struct lex_base){ 0 };
            rc = unfilter_lex_v2(src + pay_pos, enc_len, dst + out_pos, raw_len, &base, codec);
        } else if ((codec == CLARUS_PK_CODEC_LEX_RULES || codec == CLARUS_PK_CODEC_LEX_SHORT_RULES) && base.src) {
            rc = unfilter_lex_v2(src + pay_pos, enc_len, dst + out_pos, raw_len, &base, codec);
        } else {
            return CLARUS_E_DATA;
        }
        if (rc != CLARUS_E_OK)
            return rc;
        if (padded > raw_len)
            memset(dst + out_pos + raw_len, 0, padded - raw_len);
        /* Only the immediately preceding lexicon can be a base. */
        base.src = NULL;
        if (codec == CLARUS_PK_CODEC_LEX_V2 || codec == CLARUS_PK_CODEC_LEX_SHORT ||
            codec == CLARUS_PK_CODEC_LEX_LETTERS) {
            base.size = fl_rd32(src + pay_pos + 40);
            base.src = src + pay_pos + enc_len - base.size;
            base.source = codec == CLARUS_PK_CODEC_LEX_SHORT ? LEX_SHORT_COLUMN : LEX_PLAIN_COLUMN;
            if (codec == CLARUS_PK_CODEC_LEX_LETTERS) {
                base.src = src + pay_pos;
                base.size = enc_len;
                base.source = LEX_BY_LETTER;
            }
            /* A requested primary is fully decoded and its bytes can
               no longer change. Borrow it until the family is freed. */
            if (base.source && pending && wanted && requested(wanted, out_pos, raw_len) &&
                fl_rd32(dst + out_pos + 4) == CLARUS_LX_PREFIX_VERSION) {
                base.source = LEX_RESIDENT;
                size_t records = 32u + 4u * (size_t)fl_rd32(dst + out_pos + 24);
                base.src = dst + out_pos + records;
                base.size = raw_len - records;
            }
        }
        pay_pos += enc_len;
        out_pos += padded;
    }

    return (pay_pos == src_len && out_pos == dst_len && !tree_len) ? CLARUS_E_OK : CLARUS_E_DATA;
}

static int open_pair(uint8_t *src, uint32_t *encoded, uint8_t *pool, size_t off, uint32_t raw,
                     const clarus_pack *wanted, clarus_pk_pending **pending)
{
    size_t len = *encoded;
    int rc = restore_words(src, &len, pool, off, off + raw, wanted);
    if (rc)
        return rc;
    /* A retry after allocation failure sees the restored CF01 bytes. */
    *encoded = (uint32_t)len;
    return unfilter_family(src, len, NULL, 0, pool, off + raw, wanted, pending, off, NULL);
}

int clarus_pk_unfilter_family(const uint8_t *src, size_t src_len, const uint8_t *trees,
                              size_t tree_len, uint8_t *dst, size_t dst_len,
                              const clarus_pack *wanted, clarus_pk_pending **pending)
{
    return unfilter_family(src, src_len, trees, tree_len, dst, dst_len, wanted, pending, 0, NULL);
}

int clarus_pk_expand(uint8_t *src, size_t length, const uint8_t *trees, size_t tree_len,
                     uint8_t *dst, size_t bytes, const clarus_pack *wanted, clarus_pk_pending **pending)
{
    int rc = clarus_pk_restore_words_in(src, &length, dst, bytes, wanted);
    if (rc)
        return rc;
    return unfilter_family(src, length, trees, tree_len, dst, bytes, wanted, pending, 0, src);
}
