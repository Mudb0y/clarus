/*
 * pack/filter.c -- invertible pre-LZMA1 section decoders for bundled embedded language packs.
 *
 * Contract: pack/filter.h. Reconstructs the exact uncompressed section pool byte-for-byte from a
 * CF01 filtered stream. Every read, write, allocation, and tree jump is bounds-checked.
 */
#include <stdlib.h>
#include <string.h>

#include "pack/clm_int.h"
#include "pack/filter.h"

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

static int unfilter_clm2_nodes(const uint8_t *bits_p, uint32_t n_nodes, uint32_t n_int,
                               const uint8_t *op_p, uint32_t len_op,
                               const uint8_t *in_p, uint32_t len_in,
                               const uint8_t *lt_p, uint32_t len_lt,
                               const uint8_t *eq_p, uint32_t len_eq,
                               const uint8_t *lf_p, uint32_t len_lf,
                               uint8_t *out, uint32_t out_len)
{
    uint8_t *nlen = NULL;
    uint32_t *jumps = NULL, *stack = NULL;
    size_t opos = 0, ipos = 0, lpos = 0, epos = 0, fpos = 0;
    uint32_t seen_int = 0, sp = 0, ji = 0, out_pos = 0;
    int rc = CLARUS_OK;

    if (n_nodes == 0) {
        if (out_len != 0 || n_int != 0 || len_op != 0 || len_in != 0 || len_lt != 0 ||
            len_eq != 0 || len_lf != 0)
            return CLARUS_E_DATA;
        return CLARUS_OK;
    }
    if (n_int > n_nodes || n_nodes > out_len)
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
    if (nlen == NULL || stack == NULL || (n_int > 0 && jumps == NULL)) {
        rc = CLARUS_E_NOMEM;
        goto done;
    }

    /* Pass 1: validate all 6 streams and record each node's pre-jump byte length. */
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

    /* Pass 2: reverse pre-order stack computes every internal node's exact yes-subtree jump. */
    ji = n_int;
    for (uint32_t k = n_nodes; k-- > 0;) {
        if ((nlen[k] & 0x80u) != 0) {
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

    /* Pass 3: emit exact CLM format-2 bytecode into out[0..out_len). */
    opos = ipos = lpos = epos = fpos = 0;
    ji = 0;
    for (uint32_t k = 0; k < n_nodes; k++) {
        if ((nlen[k] & 0x80u) != 0) {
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
    }
    if (out_pos != out_len)
        rc = CLARUS_E_DATA;

done:
    free(jumps);
    free(stack);
    free(nlen);
    return rc;
}

static int unfilter_clm2(const uint8_t *src, size_t enc_len, uint8_t *dst, size_t raw_len)
{
    uint32_t toff[CLM_T_N], tn[CLM_T_N];
    uint64_t tbytes[CLM_T_N];
    uint32_t n_nodes, n_int, len_op, len_in, len_lt, len_eq, len_lf, len_bits;
    size_t pos;
    int rc;

    if (enc_len < sizeof(clm_hdr) + 28u || raw_len < sizeof(clm_hdr))
        return CLARUS_E_DATA;
    if (memcmp(src, CLM_MAGIC, 4) != 0 || fl_rd32(src + 4) != CLARUS_CLM_FORMAT ||
        fl_rd32(src + 8) != raw_len)
        return CLARUS_E_DATA;

    for (int t = 0; t < CLM_T_N; t++) {
        toff[t] = fl_rd32(src + 16u + (size_t)t * 8u);
        tn[t] = fl_rd32(src + 20u + (size_t)t * 8u);
        tbytes[t] = (uint64_t)tn[t] * clm_elem_size(CLARUS_CLM_FORMAT, t);
        if ((toff[t] & 3u) != 0 || toff[t] > raw_len || tbytes[t] > raw_len - toff[t])
            return CLARUS_E_DATA;
        if (tn[t] > 0 && toff[t] < sizeof(clm_hdr))
            return CLARUS_E_DATA;
    }

    memset(dst, 0, raw_len);
    memcpy(dst, src, sizeof(clm_hdr));

    pos = sizeof(clm_hdr);
    n_nodes = fl_rd32(src + pos);      pos += 4;
    n_int   = fl_rd32(src + pos);      pos += 4;
    len_op  = fl_rd32(src + pos);      pos += 4;
    len_in  = fl_rd32(src + pos);      pos += 4;
    len_lt  = fl_rd32(src + pos);      pos += 4;
    len_eq  = fl_rd32(src + pos);      pos += 4;
    len_lf  = fl_rd32(src + pos);      pos += 4;

    len_bits = n_nodes == 0 ? 0u : (uint32_t)(((uint64_t)n_nodes + 7u) / 8u);
    if ((uint64_t)len_bits + len_op + len_in + len_lt + len_eq + len_lf > enc_len - pos)
        return CLARUS_E_DATA;
    {
        const uint8_t *bits_p = src + pos; pos += len_bits;
        const uint8_t *op_p   = src + pos; pos += len_op;
        const uint8_t *in_p   = src + pos; pos += len_in;
        const uint8_t *lt_p   = src + pos; pos += len_lt;
        const uint8_t *eq_p   = src + pos; pos += len_eq;
        const uint8_t *lf_p   = src + pos; pos += len_lf;

        rc = unfilter_clm2_nodes(bits_p, n_nodes, n_int, op_p, len_op, in_p, len_in,
                                 lt_p, len_lt, eq_p, len_eq, lf_p, len_lf,
                                 dst + toff[CLM_T_NODE], tn[CLM_T_NODE]);
        if (rc != CLARUS_OK)
            return rc;
    }

    /* CLM_T_SET: uleb128 nbits[nset], uleb128 nloose[nset]; bits offsets are cumulative word sums. */
    if (tn[CLM_T_SET] > 0) {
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
            uint32_t nb = (uint32_t)sp[(size_t)i * 8u] | ((uint32_t)sp[(size_t)i * 8u + 1u] << 8);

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

    /* CLM_T_RECOFF: monotonic uleb128 deltas. */
    if (tn[CLM_T_RECOFF] > 0) {
        uint8_t *rp = dst + toff[CLM_T_RECOFF];
        uint64_t acc = 0;

        for (uint32_t i = 0; i < tn[CLM_T_RECOFF]; i++) {
            uint32_t d = 0;

            if (!fl_rd_uleb(src, enc_len, &pos, &d))
                return CLARUS_E_DATA;
            acc += d;
            if (acc > UINT32_MAX)
                return CLARUS_E_DATA;
            fl_wr32(rp + (size_t)i * 4u, (uint32_t)acc);
        }
    }

    /* CLM_T_RECVAL: byte-split int16_t (all low bytes then all high bytes). */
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

    /* Remaining tables verbatim. */
    for (int t = 0; t < CLM_T_N; t++) {
        if (t == CLM_T_NODE || t == CLM_T_SET || t == CLM_T_RECOFF || t == CLM_T_RECVAL)
            continue;
        if (tbytes[t] == 0)
            continue;
        if (tbytes[t] > enc_len - pos)
            return CLARUS_E_DATA;
        memcpy(dst + toff[t], src + pos, (size_t)tbytes[t]);
        pos += (size_t)tbytes[t];
    }

    return pos == enc_len ? CLARUS_OK : CLARUS_E_DATA;
}

int clarus_pk_unfilter(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len)
{
    uint32_t nsec;
    size_t dir_pos, pay_pos, out_pos = 0;

    if ((src == NULL && src_len != 0) || (dst == NULL && dst_len != 0))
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
        if (enc_len > src_len - pay_pos || padded > dst_len - out_pos)
            return CLARUS_E_DATA;
        if (codec == CLARUS_PK_CODEC_RAW) {
            if (enc_len != raw_len)
                return CLARUS_E_DATA;
            if (raw_len > 0)
                memcpy(dst + out_pos, src + pay_pos, raw_len);
            rc = CLARUS_OK;
        } else if (codec == CLARUS_PK_CODEC_CLM2) {
            rc = unfilter_clm2(src + pay_pos, enc_len, dst + out_pos, raw_len);
        } else {
            return CLARUS_E_DATA;
        }
        if (rc != CLARUS_OK)
            return rc;
        if (padded > raw_len)
            memset(dst + out_pos + raw_len, 0, padded - raw_len);
        pay_pos += enc_len;
        out_pos += padded;
    }

    return (pay_pos == src_len && out_pos == dst_len) ? CLARUS_OK : CLARUS_E_DATA;
}
