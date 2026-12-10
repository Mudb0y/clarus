/*
 * tools/datac/dc_filter.c -- invertible pre-LZMA1 section encoders for clarus-datac --bundle.
 *
 * Companion to src/pack/filter.c (CF01 container). Every encoded section is roundtrip-checked
 * via clarus_pk_unfilter before emission, falling back to CLARUS_PK_CODEC_RAW if any section does
 * not match the expected structure.
 */
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"
#include "pack/clm_int.h"
#include "pack/filter.h"

typedef struct fbuf {
    uint8_t *data;
    size_t   len;
    size_t   cap;
} fbuf;

static void fb_reserve(fbuf *b, size_t extra)
{
    if (b->len + extra <= b->cap)
        return;
    size_t ncap = b->cap > 0 ? b->cap * 2u : 256u;

    while (ncap < b->len + extra)
        ncap *= 2u;
    b->data = dc_grow(b->data, ncap);
    b->cap = ncap;
}

static void fb_put(fbuf *b, uint8_t v)
{
    fb_reserve(b, 1u);
    b->data[b->len++] = v;
}

static void fb_put_bytes(fbuf *b, const uint8_t *p, size_t n)
{
    if (n == 0)
        return;
    fb_reserve(b, n);
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

static void fb_put32(fbuf *b, uint32_t v)
{
    uint8_t t[4];

    t[0] = (uint8_t)v;
    t[1] = (uint8_t)(v >> 8);
    t[2] = (uint8_t)(v >> 16);
    t[3] = (uint8_t)(v >> 24);
    fb_put_bytes(b, t, 4u);
}

static void fb_put_uleb(fbuf *b, uint32_t v)
{
    while (v >= 0x80u) {
        fb_put(b, (uint8_t)((v & 0x7Fu) | 0x80u));
        v >>= 7;
    }
    fb_put(b, (uint8_t)v);
}

static uint32_t dcf_rd16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t dcf_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool dcf_rd_uleb(const uint8_t *buf, size_t len, size_t *pos, uint32_t *out)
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

static bool encode_clm2(const uint8_t *sec, size_t raw_len, fbuf *out)
{
    uint32_t toff[CLM_T_N], tn[CLM_T_N];
    uint64_t tbytes[CLM_T_N];
    fbuf bits = { 0 }, op = { 0 }, ain = { 0 }, alt = { 0 }, aeq = { 0 }, lf = { 0 };
    uint32_t n_nodes = 0, n_int = 0;
    uint8_t bit_acc = 0;
    unsigned bit_cnt = 0;
    bool ok = false;

    if (raw_len < sizeof(clm_hdr))
        return false;
    if (memcmp(sec, CLM_MAGIC, 4) != 0 || dcf_rd32(sec + 4) != CLARUS_CLM_FORMAT ||
        dcf_rd32(sec + 8) != raw_len)
        return false;

    for (int t = 0; t < CLM_T_N; t++) {
        toff[t] = dcf_rd32(sec + 16u + (size_t)t * 8u);
        tn[t] = dcf_rd32(sec + 20u + (size_t)t * 8u);
        tbytes[t] = (uint64_t)tn[t] * clm_elem_size(CLARUS_CLM_FORMAT, t);
        if ((toff[t] & 3u) != 0 || toff[t] > raw_len || tbytes[t] > raw_len - toff[t])
            return false;
        if (tn[t] > 0 && toff[t] < sizeof(clm_hdr))
            return false;
    }

    /* Verify CLM_T_SET bits offsets match cumulative word sums. */
    if (tn[CLM_T_SET] > 0) {
        const uint8_t *sp = sec + toff[CLM_T_SET];
        uint64_t wacc = 0;

        for (uint32_t i = 0; i < tn[CLM_T_SET]; i++) {
            uint32_t nb = dcf_rd16(sp + (size_t)i * 8u);
            uint32_t nl = dcf_rd16(sp + (size_t)i * 8u + 2u);
            uint32_t bo = dcf_rd32(sp + (size_t)i * 8u + 4u);

            if (bo != wacc)
                goto done;
            wacc += (nb + 31u) / 32u + nl;
        }
        if (wacc > tn[CLM_T_BITS])
            goto done;
    }

    /* Verify CLM_T_RECOFF is non-decreasing. */
    if (tn[CLM_T_RECOFF] > 0) {
        const uint8_t *rp = sec + toff[CLM_T_RECOFF];
        uint32_t prev = 0;

        for (uint32_t i = 0; i < tn[CLM_T_RECOFF]; i++) {
            uint32_t cur = dcf_rd32(rp + (size_t)i * 4u);

            if (cur < prev)
                goto done;
            prev = cur;
        }
    }

    /* Split CLM_T_NODE into 6 homogeneous streams (stripping redundant jump varints). */
    if (tn[CLM_T_NODE] > 0) {
        const uint8_t *np = sec + toff[CLM_T_NODE];
        size_t nlen = tn[CLM_T_NODE], p = 0;

        while (p < nlen) {
            uint8_t b0 = np[p++];

            n_nodes++;
            if ((b0 & 0x80u) == 0) {
                uint32_t ll = b0 < 0x30u ? 1u : b0 < 0x7Du ? 2u : b0 < 0x7Fu ? 3u : 5u;

                if (nlen - (p - 1u) < ll)
                    goto done;
                bit_acc = (uint8_t)((bit_acc << 1) | 1u);
                fb_put_bytes(&lf, np + (p - 1u), ll);
                p = (p - 1u) + ll;
            } else {
                unsigned opc = (b0 >> 5) & 3u;
                size_t a0;
                uint32_t dummy = 0;

                if (opc == 3u)
                    goto done;
                n_int++;
                bit_acc = (uint8_t)(bit_acc << 1);
                fb_put(&op, b0);
                if ((b0 & 0x1Fu) == 31u) {
                    if (p >= nlen)
                        goto done;
                    fb_put(&op, np[p++]);
                }
                a0 = p;
                if (!dcf_rd_uleb(np, nlen, &p, &dummy))
                    goto done;
                if (opc == 0u)
                    fb_put_bytes(&ain, np + a0, p - a0);
                else if (opc == 1u)
                    fb_put_bytes(&alt, np + a0, p - a0);
                else
                    fb_put_bytes(&aeq, np + a0, p - a0);
                if (!dcf_rd_uleb(np, nlen, &p, &dummy))
                    goto done;
            }
            if (++bit_cnt == 8u) {
                fb_put(&bits, bit_acc);
                bit_acc = 0;
                bit_cnt = 0;
            }
        }
        if (bit_cnt > 0)
            fb_put(&bits, (uint8_t)(bit_acc << (8u - bit_cnt)));
    }

    /* Emit CLM2 payload. */
    fb_put_bytes(out, sec, sizeof(clm_hdr));
    fb_put32(out, n_nodes);
    fb_put32(out, n_int);
    fb_put32(out, (uint32_t)op.len);
    fb_put32(out, (uint32_t)ain.len);
    fb_put32(out, (uint32_t)alt.len);
    fb_put32(out, (uint32_t)aeq.len);
    fb_put32(out, (uint32_t)lf.len);
    fb_put_bytes(out, bits.data, bits.len);
    fb_put_bytes(out, op.data, op.len);
    fb_put_bytes(out, ain.data, ain.len);
    fb_put_bytes(out, alt.data, alt.len);
    fb_put_bytes(out, aeq.data, aeq.len);
    fb_put_bytes(out, lf.data, lf.len);

    if (tn[CLM_T_SET] > 0) {
        const uint8_t *sp = sec + toff[CLM_T_SET];

        for (uint32_t i = 0; i < tn[CLM_T_SET]; i++)
            fb_put_uleb(out, dcf_rd16(sp + (size_t)i * 8u));
        for (uint32_t i = 0; i < tn[CLM_T_SET]; i++)
            fb_put_uleb(out, dcf_rd16(sp + (size_t)i * 8u + 2u));
    }
    if (tn[CLM_T_RECOFF] > 0) {
        const uint8_t *rp = sec + toff[CLM_T_RECOFF];
        uint32_t prev = 0;

        for (uint32_t i = 0; i < tn[CLM_T_RECOFF]; i++) {
            uint32_t cur = dcf_rd32(rp + (size_t)i * 4u);

            fb_put_uleb(out, cur - prev);
            prev = cur;
        }
    }
    if (tn[CLM_T_RECVAL] > 0) {
        const uint8_t *rp = sec + toff[CLM_T_RECVAL];
        uint32_t nrv = tn[CLM_T_RECVAL];

        fb_reserve(out, (size_t)nrv * 2u);
        for (uint32_t i = 0; i < nrv; i++)
            out->data[out->len++] = rp[(size_t)i * 2u];
        for (uint32_t i = 0; i < nrv; i++)
            out->data[out->len++] = rp[(size_t)i * 2u + 1u];
    }
    for (int t = 0; t < CLM_T_N; t++) {
        if (t == CLM_T_NODE || t == CLM_T_SET || t == CLM_T_RECOFF || t == CLM_T_RECVAL)
            continue;
        if (tbytes[t] == 0)
            continue;
        fb_put_bytes(out, sec + toff[t], (size_t)tbytes[t]);
    }
    ok = true;

done:
    free(bits.data);
    free(op.data);
    free(ain.data);
    free(alt.data);
    free(aeq.data);
    free(lf.data);
    return ok;
}

int dc_filter_chunk(const uint8_t *pool, size_t pool_len, const uint32_t *sec_off,
                    const uint32_t *sec_len, uint32_t nsec, uint8_t **out, size_t *out_len)
{
    fbuf dir = { 0 }, pay = { 0 };
    uint8_t *res = NULL, *check = NULL;
    size_t tot;
    bool any_filtered = false;

    *out = NULL;
    *out_len = 0;
    if (pool_len == 0 || nsec == 0)
        return 0;

    fb_put_bytes(&dir, (const uint8_t *)CLARUS_PK_FILT_MAGIC, 4u);
    fb_put32(&dir, nsec);

    for (uint32_t i = 0; i < nsec; i++) {
        const uint8_t *sec = pool + sec_off[i];
        uint32_t slen = sec_len[i];
        uint8_t codec = CLARUS_PK_CODEC_RAW;
        fbuf tmp = { 0 };

        if (slen >= sizeof(clm_hdr) && memcmp(sec, CLM_MAGIC, 4) == 0 &&
            encode_clm2(sec, slen, &tmp)) {
            /* Roundtrip-verify this section individually before accepting the codec. */
            size_t padded = ((size_t)slen + 7u) & ~(size_t)7u;
            fbuf one = { 0 };

            fb_put_bytes(&one, (const uint8_t *)CLARUS_PK_FILT_MAGIC, 4u);
            fb_put32(&one, 1u);
            fb_put(&one, CLARUS_PK_CODEC_CLM2);
            fb_put32(&one, slen);
            fb_put32(&one, (uint32_t)tmp.len);
            fb_put_bytes(&one, tmp.data, tmp.len);
            check = dc_grow(NULL, padded);
            if (clarus_pk_unfilter(one.data, one.len, check, padded) == CLARUS_OK &&
                memcmp(check, sec, slen) == 0) {
                codec = CLARUS_PK_CODEC_CLM2;
                any_filtered = true;
            }
            free(check);
            check = NULL;
            free(one.data);
        }

        fb_put(&dir, codec);
        fb_put32(&dir, slen);
        if (codec != CLARUS_PK_CODEC_RAW) {
            fb_put32(&dir, (uint32_t)tmp.len);
            fb_put_bytes(&pay, tmp.data, tmp.len);
        } else {
            fb_put32(&dir, slen);
            fb_put_bytes(&pay, sec, slen);
        }
        free(tmp.data);
    }

    if (!any_filtered) {
        free(dir.data);
        free(pay.data);
        return 0;
    }

    tot = dir.len + pay.len;
    res = dc_grow(NULL, tot);
    memcpy(res, dir.data, dir.len);
    if (pay.len > 0)
        memcpy(res + dir.len, pay.data, pay.len);
    free(dir.data);
    free(pay.data);

    /* Final whole-chunk roundtrip verification against the raw pool. */
    check = dc_grow(NULL, pool_len);
    if (clarus_pk_unfilter(res, tot, check, pool_len) != CLARUS_OK ||
        memcmp(check, pool, pool_len) != 0) {
        free(check);
        free(res);
        return -1;
    }
    free(check);

    *out = res;
    *out_len = tot;
    return 1;
}
