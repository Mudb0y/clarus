/*
 * tools/datac/dc_filter.c -- invertible section encoders for clarus-datac --bundle.
 *
 * Companion to src/pack/filter.c (CF01 container: RAW, CLM2, TREE, TABLE_V2, LEX_V2). Every encoded
 * section is roundtrip-checked byte-for-byte via the runtime decoder, falling
 * back to CLARUS_PK_CODEC_RAW if any section does not match.
 */
#include <stdlib.h>
#include <string.h>

#include "base/utf8.h"
#include "datac_int.h"
#include "dc_align.h"
#include "dc_kana.h"
#include "pack/clm_int.h"
#include "pack/filter.h"
#include "pack/lex_prefix.h"
#include "pack/lex_rewrite.h"
#include "pack/schema.h"
#include "pack/tree.h"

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

static void fb_put16(fbuf *b, uint16_t v)
{
    uint8_t t[2];

    t[0] = (uint8_t)v;
    t[1] = (uint8_t)(v >> 8);
    fb_put_bytes(b, t, 2u);
}

static void dcf_wr32(uint8_t *t, uint32_t v)
{
    t[0] = (uint8_t)v;
    t[1] = (uint8_t)(v >> 8);
    t[2] = (uint8_t)(v >> 16);
    t[3] = (uint8_t)(v >> 24);
}

static void fb_put32(fbuf *b, uint32_t v)
{
    fb_reserve(b, 4u);
    dcf_wr32(b->data + b->len, v);
    b->len += 4u;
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

static int b64_val(uint8_t c)
{
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'A' && c <= 'Z') return (int)(c - 'A' + 10);
    if (c >= 'a' && c <= 'z') return (int)(c - 'a' + 36);
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static bool parse_canon_i16(const uint8_t *s, size_t n, int16_t *out)
{
    size_t i = 0;
    bool neg = false;
    int32_t v = 0;

    if (n == 0 || n > 6u)
        return false;
    if (s[0] == '-') {
        neg = true;
        i = 1;
        if (n == 1 || s[1] == '0')
            return false;
    } else if (n > 1 && s[0] == '0') {
        return false;
    }
    for (; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        v = v * 10 + (s[i] - '0');
    }
    if (neg)
        v = -v;
    if (v < -32768 || v > 32767)
        return false;
    *out = (int16_t)v;
    return true;
}

/* ---- CLM2 encoder ---------------------------------------------------------------------------- */

/* Index the first one, two and three predicate IDs at every byte
   boundary in the synthesis run. IDs are below the 16-bit test count,
   leaving UINT16_MAX as a terminator. Only the host builds this index. */
typedef struct pc_match {
    uint16_t key[3], bytes;
    uint32_t pos;
} pc_match;

static int compare_match(const void *pa, const void *pb)
{
    const pc_match *a = pa, *b = pb;
    int order = memcmp(a->key, b->key, sizeof a->key);
    return order ? order : (a->pos > b->pos) - (a->pos < b->pos);
}

/* Search both sides of the cursor. An exact continuation wins.
   Each extra matching predicate saves a subsequent jump. Discount
   its distance by three bits per extra match so an isolated nearby
   reference can still beat a long jump to a repeated sequence. */
static uint32_t trace_token(const pc_match *index, size_t count, const uint16_t *ids,
                            unsigned n, uint32_t *cursor)
{
    pc_match key = { { UINT16_MAX, UINT16_MAX, UINT16_MAX }, 0, *cursor };
    /* At most three IDs, and each code is below PC_REF_LITERAL. */
    uint32_t best = UINT32_MAX, weight = 64;
    uint32_t token = PC_REF_LITERAL + ids[0], after = *cursor;
    for (unsigned j = 0; j < n; j++) {
        key.key[j] = ids[j];
        size_t lo = 0, hi = count;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (compare_match(index + mid, &key) < 0)
                lo = mid + 1;
            else
                hi = mid;
        }
        bool found = false;
        for (size_t i = lo ? lo - 1 : lo; i <= lo && i < count; i++) {
            const pc_match *m = index + i;
            if (memcmp(m->key, key.key, sizeof m->key))
                continue;
            found = true;
            int64_t delta = (int64_t)m->pos - *cursor;
            if (delta < -PC_REF_LITERAL / 2 || delta >= PC_REF_LITERAL / 2)
                continue;
            uint32_t code = clm_zz_encode((int32_t)delta);
            uint32_t score = (code + 1u) * weight;
            if (score < best) {
                best = score;
                token = code;
                after = m->pos + m->bytes;
            }
        }
        if (!found || !token)
            break;
        weight >>= 3;
    }
    *cursor = after;
    return token;
}

static bool encode_trace(fbuf *cols, const uint8_t *run, uint32_t size,
                         const uint8_t *p, uint32_t len, uint32_t *at, unsigned tests, uint32_t entries)
{
    /* Only the last byte of a ULEB128 contributes a starting point. */
    size_t starts = 0;
    for (uint32_t i = 0; i < size; i++)
        starts += run[i] < 128u;
    if (starts > SIZE_MAX / (3 * sizeof(pc_match)))
        return false;
    pc_match *index = starts ? dc_grow(NULL, starts * 3 * sizeof *index) : NULL;
    size_t count = 0;
    bool ok = false;
    for (uint32_t pos = 0; pos < size;) {
        pc_match m = { { UINT16_MAX, UINT16_MAX, UINT16_MAX }, 0, pos };
        uint32_t look = pos;
        for (unsigned j = 0; j < 3 && look < size; j++) {
            uint32_t id;
            if (!clm_read_uleb(run, size, &look, &id) || id >= tests)
                goto done;
            if (!j)
                m.bytes = (uint16_t)(look - pos);
            m.key[j] = (uint16_t)id;
            index[count++] = m;
        }
        pos += m.bytes;
    }
    if (count)
        qsort(index, count, sizeof *index, compare_match);
    uint32_t cursor = 0;
    for (uint32_t i = 1; i < entries; i++) {
        uint16_t ids[3];
        uint32_t look = *at;
        unsigned n = 0;
        while (n < 3 && n < entries - i) {
            unsigned id, drop;
            if (!clm_trace_step(p, len, &look, &id, &drop) || id >= tests || drop > CLM_STREAM)
                goto done;
            if (!n) {
                *at = look;
                for (; drop >= 3; drop -= 3)
                    fb_put(&cols[PC_DROP], 3);
                fb_put(&cols[PC_DROP], (uint8_t)drop);
                /* A sequential reference needs neither lookahead nor
                   a search. The complete run was validated above. */
                uint32_t next = cursor, value;
                if (cursor < size && clm_read_uleb(run, size, &next, &value) && value == id) {
                    fb_put(&cols[PC_ID], 0);
                    cursor = next;
                    break;
                }
            }
            ids[n++] = (uint16_t)id;
        }
        if (n)
            fb_put_uleb(&cols[PC_ID], trace_token(index, count, ids, n, &cursor));
    }
    ok = true;
done:
    free(index);
    return ok;
}

/* Store a block as pairs of opening and closing markers. Each
   test uses at least two bytes in the original (test and span),
   so the block length bounds the number of markers. The final
   unconditional result needs no marker. Reading in reverse lets
   the decoder recover each span from its destination. */
typedef struct block_marker {
    uint32_t value;
    uint8_t tag;
} block_marker;

static bool encode_block(fbuf *cols, const uint8_t *p, uint32_t bytes, unsigned type, unsigned tests)
{
    uint32_t ends[CLM_STREAM + 1], at = 0, count = 0;
    unsigned depth = 0;
    bool ok = false;
    if (!bytes || (uint64_t)bytes * sizeof(block_marker) > SIZE_MAX)
        return false;
    block_marker *marks = dc_grow(NULL, (size_t)bytes * sizeof *marks);
    ends[0] = bytes;
    while (at < bytes) {
        uint32_t op;
        if (!clm_read_uleb(p, ends[depth], &at, &op))
            goto done;
        if (!clm_block_result(type, &op)) {
            uint32_t span;
            if (op / 2 >= tests || depth == CLM_STREAM ||
                !clm_read_uleb(p, ends[depth], &at, &span) || !span || span > ends[depth] - at)
                goto done;
            ends[++depth] = at + span;
            marks[count++] = (block_marker){ op >> 1, (uint8_t)(PC_OPEN + (op & 1u)) };
            continue;
        }
        if (at != ends[depth] || (type == CLM_O_HEIGHT && op > 2u * INT16_MAX))
            goto done;
        marks[count++] = (block_marker){ op, PC_RETURN };
        if (!depth) {
            /* The outer return must follow all conditional blocks. */
            for (uint32_t i = count; i; i--) {
                block_marker m = marks[i - 1];
                if (i < count)
                    fb_put(&cols[PC_OP], m.tag);
                if (m.tag >= PC_OPEN) {
                    fb_put_uleb(&cols[PC_ID], m.value);
                } else if (m.tag == PC_RETURN) {
                    if (type == CLM_O_HEIGHT) {
                        fb_put(&cols[PC_HEIGHT_LOW], (uint8_t)m.value);
                        fb_put(&cols[PC_HEIGHT_HIGH], (uint8_t)(m.value >> 8));
                    } else {
                        fb_put_uleb(&cols[PC_VALUE], m.value);
                    }
                }
            }
            ok = true;
            break;
        }
        depth--;
        while (depth && at == ends[depth]) {
            marks[count++] = (block_marker){ 0, PC_CLOSE };
            depth--;
        }
    }
done:
    free(marks);
    return ok;
}

static bool encode_point(fbuf *cols, const uint8_t *p, uint32_t len, unsigned type, uint32_t entries)
{
    uint32_t at, bytes;
    size_t base = cols[PC_ID].len;
    if (len < 4 || !clm_entry_count(type, entries, len))
        return false;
    at = p[2] ? 4u : 8u;
    if (at > len)
        return false;
    unsigned tests = p[1] + (at == 8 ? 256u * p[5] : 0u);
    if (tests > (len - at) / 4u)
        return false;
    fb_put_bytes(&cols[PC_META], p, at);
    for (unsigned i = 0; i < tests; i++)
        for (unsigned j = PC_FEATURE; j <= PC_ARG_HIGH; j++)
            fb_put(&cols[j], p[at++]);

    if (type == CLM_O_BAND) {
        if (len - at < 8)
            return false;
        uint32_t table[] = { dcf_rd32(p + at), dcf_rd32(p + at + 4) };
        uint32_t words = clm_band_words(table);
        if (!clm_band_levels(table) || !clm_band_columns(table) || words > (len - at) / 4u)
            return false;
        fb_put_bytes(&cols[PC_META], p + at, 4u * words);
        at += 4u * words;
    }
    for (unsigned block = 0; block < (type == CLM_O_BAND ? 2u : 1u); block++) {
        if (!clm_read_uleb(p, len, &at, &bytes) || !bytes || bytes > len - at)
            return false;
        fb_put_uleb(&cols[PC_META], bytes);
        if (!encode_block(cols, p + at, bytes, type, tests))
            return false;
        at += bytes;
    }
    /* Use the tail of the references column as scratch. Reverse whole
       ULEB128s into the synthesis stream, then refer to them by offset. */
    fbuf *ids = &cols[PC_ID], *stream = &cols[PC_TRACE];
    uint32_t size = (uint32_t)(ids->len - base);
    fb_put_uleb(&cols[PC_SKIP], size);
    while (ids->len > base) {
        size_t start = ids->len - 1;
        while (start > base && (ids->data[start - 1] & 128u))
            start--;
        fb_put_bytes(stream, ids->data + start, ids->len - start);
        ids->len = start;
    }
    if (clm_tagged_blocks(type)) {
        const uint8_t *run = size ? stream->data + stream->len - size : NULL;
        if (!encode_trace(cols, run, size, p, len, &at, tests, entries))
            return false;
        if (len - at > 3)
            return false;
        while (at < len)
            if (p[at++])
                return false;
    } else {
        fb_put_bytes(&cols[PC_META], p + at, len - at);
    }
    return true;
}

/* Pack markers and diagnostic counts four pairs per byte. */
static void pack_column(fbuf *col)
{
    size_t dst = 0;
    for (size_t i = 0; i < col->len;) {
        unsigned bits = 0;
        for (unsigned shift = 0; shift < 8 && i < col->len; shift += 2)
            bits |= (unsigned)col->data[i++] << shift;
        col->data[dst++] = (uint8_t)bits;
    }
    col->len = dst;
}

static bool encode_contours(const uint8_t *dir, uint32_t count, const uint8_t *ints, uint32_t words,
                            fbuf *out, uint8_t *codec)
{
    fbuf cols[PC_COLUMNS] = { 0 };
    uint32_t used = 0;
    bool ok = false, bands = false;

    for (uint32_t i = 0; i < count; i++, dir += sizeof(clm_out)) {
        if (!clm_blocks(dir[4]))
            continue;
        uint32_t start = dcf_rd32(dir + 8), size = dcf_rd32(dir + 12);
        if (start > words || size > words - start)
            goto done;
        if (start < used) {
            if (size > used - start)
                goto done;
            continue;  /* Duplicate reference to an earlier program. */
        }
        fb_put_bytes(&cols[PC_META], ints + 4u * used, 4u * (start - used));
        if (!encode_point(cols, ints + 4u * start, 4u * size, dir[4], dcf_rd32(dir + 16)))
            goto done;
        bands |= dir[4] == CLM_O_BAND;
        used = start + size;
    }
    if (!used || (!bands && *codec != CLARUS_PK_CODEC_CLM2))
        goto done;
    fb_put_bytes(&cols[PC_META], ints + 4u * used, 4u * (words - used));
    if (*codec == CLARUS_PK_CODEC_CLM2)
        *codec = CLARUS_PK_CODEC_CONTOURS;
    if (bands)
        *codec |= CLARUS_PK_BANDS;
    pack_column(&cols[PC_OP]);
    pack_column(&cols[PC_DROP]);
    /* META is nonempty, so the zero prefix identifies the layout. */
    for (unsigned i = 0; i < PC_LAYOUT_SHORT_DROPS; i++)
        fb_put(out, 0);
    for (unsigned i = 0; i < PC_COLUMNS; i++)
        fb_put_uleb(out, (uint32_t)cols[i].len);
    for (unsigned i = 0; i < PC_COLUMNS; i++)
        fb_put_bytes(out, cols[i].data, cols[i].len);
    ok = true;
done:
    for (unsigned i = 0; i < PC_COLUMNS; i++)
        free(cols[i].data);
    return ok;
}

typedef struct lex_rule {
    uint8_t cut, add, text[2 * LEX_EDIT_LIMIT];
    uint32_t uses, last;
} lex_rule;

typedef struct rule_summary {
    clarus_tree_rules leaf;
    uint32_t midpoints;
    size_t pair_saving;
    uint32_t predicted, sets, direct;
    lex_rule edit[LEX_RULE_LIMIT];
    size_t nrule, hits, rewrites;
    bool nonrhotic;
} rule_summary;

/* Each valid mask ends in a known one bit. Compare the remaining bits
   in the same byte order that kind_model.c uses to sort the sets. */
static bool encode_sets(const uint8_t *sets, uint32_t nset, const uint8_t *bits,
                        size_t size, fbuf *out, rule_summary *stats)
{
    size_t start = out->len, original = size;
    uint32_t predicted = 0;
    uint64_t prev = 0;
    uint32_t prev_bits = 0;
    unsigned byte = 0, used = 0;

    /* encode_clm2 already checked all spans and consecutive offsets. */
    fb_reserve(out, nset);
    out->len += nset;
    for (uint32_t i = 0; i < nset; i++, sets += 8) {
        uint32_t nb = dcf_rd16(sets), nl = dcf_rd16(sets + 2);
        unsigned bytes = ((nb + 31u) / 32u) * 4u;
        uint64_t key = 0;
        bool regular = nb && nb <= 64 && (nl == 0 || (nl == 1 && dcf_rd32(bits + bytes) == 65535u));

        if (regular) {
            unsigned tail = (nb - 1) / 8u, width = (nb - 1) % 8u;
            for (unsigned j = 0; j < tail; j++)
                key = (key << 8) | bits[j];
            key = (key << width) | (bits[tail] & ((1u << width) - 1u));
            regular = (bits[tail] >> width) == 1;
            for (unsigned j = tail + 1; j < bytes; j++)
                if (bits[j])
                    regular = false;
        }
        bytes += nl * 4u;
        if (!regular) {
            out->data[start + i] = SET_LITERAL;
            if (used)
                fb_put(out, (uint8_t)byte);
            byte = used = 0;
            fb_put_bytes(out, bits, bytes);
            prev_bits = 0;
        } else {
            uint64_t change = key ^ (nb == prev_bits ? prev : 0);
            unsigned width = 0;

            for (; change; change >>= 1)
                width++;
            out->data[start + i] = (uint8_t)width;
            predicted++;
            prev = key;
            prev_bits = nb;
            /* The highest difference is a flip. Store only lower bits. */
            for (unsigned j = 1; j < width; j++) {
                byte |= ((unsigned)key & 1u) << used;
                key >>= 1;
                if (++used == 8) {
                    fb_put(out, (uint8_t)byte);
                    byte = used = 0;
                }
            }
        }
        bits += bytes;
        size -= bytes;
    }
    if (used)
        fb_put(out, (uint8_t)byte);
    if (size || out->len - start >= original) {
        out->len = start;
        return false;
    }
    stats->predicted = predicted;
    stats->sets = nset;
    return true;
}

/* Recover the canonical tag and argument bytes before splitting into
   columns. The entropy codec is independent of the runtime bit layout. */
static bool dense_rows(fbuf *dense, uint32_t format, const uint8_t *code, uint32_t size,
                       const uint8_t *values, uint32_t words)
{
    if (size < sizeof(clm_bit_header))
        return false;
    uint32_t n = dcf_rd32(code), pos = 0, rank = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t tag;
        uint16_t feat;
        int32_t arg;
        if (!clarus_clm_bit_token(format, code, size, i, rank, &pos, &tag, &feat, &arg))
            return false;
        if (!tag && values) {
            uint8_t literal[5];
            if (!clarus_clm_value(code, values, words, i, rank, &arg))
                return false;
            fb_put_bytes(dense, literal, dc_row_result(literal, arg));
            rank++;
        } else if (!tag) {
            uint32_t id = (uint32_t)arg;
            if (id >= CLM_DIRECT_ANSWERS) {
                id -= CLM_DIRECT_ANSWERS;
                fb_put(dense, (uint8_t)(CLM_DIRECT_ANSWERS + (id >> 8)));
            }
            fb_put(dense, (uint8_t)id);
            rank++;
        } else {
            fb_put(dense, tag);
            if (tag < CLM_DENSE_BASE) {
                if ((tag & 7u) == 7u)
                    fb_put(dense, (uint8_t)feat);
                fb_put_uleb(dense, tag < 136u ? (uint32_t)arg : clm_zz_encode(arg));
            }
        }
    }
    return dense->len <= UINT32_MAX && pos == dcf_rd32(code + 4);
}

/* Model formats 2 through 15 (src/pack/clm_int.h). The decoder rebuilds
   CLM_T_YES from the instruction columns. verify_section_codec
   checks that the reconstructed table is identical. */
static bool encode_clm2(const uint8_t *sec, size_t raw_len, fbuf *out, fbuf *trees,
                        uint8_t *codec, rule_summary *stats, bool procedural)
{
    uint32_t toff[CLM_T_N], tn[CLM_T_N];
    uint64_t tbytes[CLM_T_N];
    uint32_t format, hsize;
    int ntab;
    fbuf dense = { 0 };
    fbuf bits = { 0 }, op = { 0 }, ain = { 0 }, alt = { 0 }, aeq = { 0 }, lf = { 0 };
    uint32_t n_nodes = 0, n_int = 0;
    uint8_t bit_acc = 0;
    unsigned bit_cnt = 0;
    bool ok = false;

    if (raw_len < 8u || memcmp(sec, CLM_MAGIC, 4) != 0)
        return false;
    format = dcf_rd32(sec + 4);
    if (!clm_is_code(format))
        return false;
    hsize = clm_hdr_size(format);
    ntab = clm_tables(format);
    if (raw_len < hsize || dcf_rd32(sec + 8) != raw_len)
        return false;

    memset(tn, 0, sizeof tn);
    memset(toff, 0, sizeof toff);
    memset(tbytes, 0, sizeof tbytes);
    for (int t = 0; t < ntab; t++) {
        toff[t] = dcf_rd32(sec + 16u + (size_t)t * 8u);
        tn[t] = dcf_rd32(sec + 20u + (size_t)t * 8u);
        tbytes[t] = clm_table_bytes(format, t, tn[t]);
        if ((toff[t] & 3u) != 0 || toff[t] > raw_len || tbytes[t] > raw_len - toff[t])
            return false;
        if (tn[t] > 0 && toff[t] < hsize)
            return false;
    }

    unsigned mask_bits = 0;
    if (clm_sound_format(format)) {
        mask_bits = tn[CLM_T_SET] >> CLM_SET_SHIFT;
        tn[CLM_T_SET] &= CLM_SET_LIMIT - 1u;
        if (!mask_bits || !tn[CLM_T_SET])
            return false;
    }
    bool masks = clm_mask_format(format);
    unsigned shift = clm_feature_shift(format);
    unsigned mask = (1u << shift) - 1u;
    bool pooled = clm_answer_format(format);
    if (masks) {
        if (pooled != (tn[CLM_T_BITS] != 0))
            goto done;
    } else if (tn[CLM_T_SET] > 0) {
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

    if (tn[CLM_T_RECOFF] > 0) {
        const uint8_t *rp = sec + toff[CLM_T_RECOFF];
        uint32_t prev = 0;

        for (uint32_t i = 0; i < tn[CLM_T_RECOFF]; i++) {
            uint32_t cur = clm_offset16(format) ?
                           dcf_rd16(rp + (size_t)i * 2u) : dcf_rd32(rp + (size_t)i * 4u);

            if (cur < prev)
                goto done;
            prev = cur;
        }
    }

    if (tn[CLM_T_NODE] > 0) {
        const uint8_t *np = sec + toff[CLM_T_NODE];
        size_t nlen = tn[CLM_T_NODE], p = 0;
        uint32_t next_set = CLM_HOT_SETS;

        if (clm_bit_rows(format)) {
            const uint8_t *values = clm_values_format(format) ? sec + toff[CLM_T_BITS] : NULL;
            if (!dense_rows(&dense, format, np, tn[CLM_T_NODE], values, tn[CLM_T_BITS]))
                goto done;
            np = dense.data;
            nlen = dense.len;
        }
        while (p < nlen) {
            uint8_t b0 = np[p++];

            n_nodes++;
            if ((b0 & 0x80u) == 0) {
                uint32_t ll = b0 < 0x30u ? 1u : b0 < 0x7Du ? 2u : b0 < 0x7Fu ? 3u : 5u;

                bit_acc = (uint8_t)((bit_acc << 1) | 1u);
                if (pooled && !clm_values_format(format)) {
                    /* Preserve the distribution of values across groups.
                       The loader interns them in the same order. */
                    ll = 1u + (b0 >= CLM_DIRECT_ANSWERS);
                    if (nlen - (p - 1u) < ll)
                        goto done;
                    int32_t value = (int32_t)clm_answer_id(np + (p - 1u));
                    if (!clarus_clm_answer(sec + toff[CLM_T_BITS], tn[CLM_T_BITS], n_nodes - 1u, &value))
                        goto done;
                    uint8_t bytes[5];
                    unsigned size = dc_row_result(bytes, value);
                    fb_put_bytes(&lf, bytes, size);
                } else {
                    if (nlen - (p - 1u) < ll)
                        goto done;
                    fb_put_bytes(&lf, np + (p - 1u), ll);
                }
                p = (p - 1u) + ll;
            } else if (b0 >= clm_short_base(format)) {
                if (!clm_short_format(format))
                    goto done;
                n_int++;
                bit_acc = (uint8_t)(bit_acc << 1);
                fb_put(&op, b0);
            } else {
                unsigned opc = (b0 - 128u) >> shift;
                size_t a0;
                uint32_t dummy = 0;

                n_int++;
                bit_acc = (uint8_t)(bit_acc << 1);
                fb_put(&op, b0);
                if ((b0 & mask) == mask) {
                    if (p >= nlen)
                        goto done;
                    fb_put(&op, np[p++]);
                }
                a0 = p;
                if (!dcf_rd_uleb(np, nlen, &p, &dummy))
                    goto done;
                if (opc == 0u && clm_row_format(format) && dummy >= CLM_HOT_SETS) {
                    if (dummy >= tn[CLM_T_SET])
                        goto done;
                    if (dummy == next_set) {
                        fb_put(&ain, CLM_HOT_SETS);
                        next_set++;
                    } else {
                        fb_put_uleb(&ain, dummy + 1u);
                    }
                } else if (opc == 0u)
                    fb_put_bytes(&ain, np + a0, p - a0);
                else if (opc == 1u)
                    fb_put_bytes(&alt, np + a0, p - a0);
                else
                    fb_put_bytes(&aeq, np + a0, p - a0);
                if (!clm_row_format(format) && !dcf_rd_uleb(np, nlen, &p, &dummy))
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

    if (format == CLARUS_CLM_FORMAT && tn[CLM_T_YES] != n_int)      /* a count for every test */
        goto done;
    if (format == CLARUS_CLM_FORMAT_INDEXED && tn[CLM_T_YES] != clm_rank_words(tn[CLM_T_NODE]))
        goto done;
    if (clm_row_format(format) && tn[CLM_T_YES] != clm_row_words(format, n_nodes))
        goto done;
    /* Keep short trees in the common LZMA dictionary. The predictor
       needs some training before its per-field distributions pay off. */
    size_t packed = 0;
    bool predict_masks = masks && tn[CLM_T_SET] >= 256u;
    if (n_int >= 256u) {
        clarus_tree_streams streams = {
            .nodes = n_nodes,
            .indexed = format == CLARUS_CLM_FORMAT_INDEXED || clm_row_format(format),
            .dense = clm_dense_format(format),
            .guards = clm_dense_format(format) && tn[CLM_T_INT] >= clm_dictionary_words(format)
                ? sec + toff[CLM_T_INT] + (size_t)tbytes[CLM_T_INT] - 4u * clm_dictionary_words(format)
                : NULL,
            .slim = clm_slim_format(format),
            .mask_bits = mask_bits,
            .guard_index = clm_guard_index(format),
            .compact = clm_short_format(format),
            .mask_src = sec + toff[CLM_T_SET],
            .mask_count = predict_masks ? tn[CLM_T_SET] : 0,
            .data = { bits.data, op.data, ain.data, alt.data, aeq.data, lf.data },
            .size = { bits.len, op.len, ain.len, alt.len, aeq.len, lf.len }
        };
        size_t limit = bits.len + op.len + ain.len + alt.len + aeq.len + lf.len;
        if (predict_masks)
            limit += (size_t)tbytes[CLM_T_SET];

        fb_reserve(trees, limit);
        packed = clarus_tree_encode(streams, trees->data + trees->len, limit, &stats->leaf);
        if (procedural && packed && lf.len) {
            uint8_t *candidate = dc_grow(NULL, limit);
            clarus_tree_rules trial;

            /* Only the packed branch consumes these bytes now. Keep the
               first encoding if the calculated leaf IDs cost more. */
            if (clarus_target_pairs(lf.data, lf.len, sec + toff[CLM_T_RECOFF], tn[CLM_T_RECOFF],
                                    clm_offset16(format),
                                    sec + toff[CLM_T_RECVAL], tn[CLM_T_RECVAL], &stats->midpoints) == CLARUS_E_OK &&
                stats->midpoints) {
                streams.target_pairs = true;
                size_t size = clarus_tree_encode(streams, candidate, limit, &trial);

                if (size && size < packed) {
                    stats->pair_saving = packed - size;
                    stats->leaf = trial;
                    packed = size;
                    memcpy(trees->data + trees->len, candidate, size);
                }
            }
            free(candidate);
        }
    }
    *codec = packed ? CLARUS_PK_CODEC_TREE : CLARUS_PK_CODEC_CLM2;
    if (packed) {
        fb_put32(out, (uint32_t)packed);
        trees->len += packed;
    }
    fb_put_bytes(out, sec, hsize);
    fb_put32(out, n_nodes);
    fb_put32(out, n_int);
    fb_put32(out, (uint32_t)op.len);
    fb_put32(out, (uint32_t)ain.len);
    fb_put32(out, (uint32_t)alt.len);
    fb_put32(out, (uint32_t)aeq.len);
    fb_put32(out, (uint32_t)lf.len);
    if (clm_bit_rows(format)) {
        fb_put32(out, dcf_rd32(sec + toff[CLM_T_NODE] + 4));
        fb_put32(out, dcf_rd32(sec + toff[CLM_T_NODE] + 8));
        if (clm_prefix_format(format)) {
            uint8_t lengths[CLM_CODE_BYTES];
            size_t book = sizeof(clm_bit_header) + clm_answer_groups(n_nodes) * sizeof(clm_bit_group);
            if (book + clm_prefix_bytes(format) > tn[CLM_T_NODE] ||
                !clarus_clm_lengths(sec + toff[CLM_T_NODE] + book, lengths))
                goto done;
            fb_put_bytes(out, lengths, sizeof lengths);
        }
    }
    if (!packed) {
        fb_put_bytes(out, bits.data, bits.len);
        fb_put_bytes(out, op.data, op.len);
        fb_put_bytes(out, ain.data, ain.len);
        fb_put_bytes(out, alt.data, alt.len);
        fb_put_bytes(out, aeq.data, aeq.len);
        fb_put_bytes(out, lf.data, lf.len);
    }

    if (packed && predict_masks) {
        *codec = CLARUS_PK_CODEC_TREE_SETS;
        stats->direct = tn[CLM_T_SET];
    } else if (mask_bits) {
        fb_put_bytes(out, sec + toff[CLM_T_SET], (size_t)tbytes[CLM_T_SET]);
    } else if (masks) {
        const uint8_t *sp = sec + toff[CLM_T_SET];
        unsigned width = clm_elem_size(format, CLM_T_SET);
        for (unsigned j = 0; j < width; j++)
            for (uint32_t i = 0; i < tn[CLM_T_SET]; i++)
                fb_put(out, sp[(size_t)i * width + j]);
    } else if (tn[CLM_T_SET] > 0) {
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
            uint32_t cur = clm_offset16(format) ?
                           dcf_rd16(rp + (size_t)i * 2u) : dcf_rd32(rp + (size_t)i * 4u);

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
    for (int t = 0; t < ntab; t++) {
        if (t == CLM_T_NODE || t == CLM_T_SET || t == CLM_T_RECOFF || t == CLM_T_RECVAL ||
            t == CLM_T_YES)
            continue;
        if (tbytes[t] == 0)
            continue;
        if (t == CLM_T_BITS && pooled)
            continue;
        if (t == CLM_T_SHAPE && clm_time16(format)) {
            uint32_t first = 0;
            for (uint32_t i = 0; i < tn[t]; i++) {
                uint32_t end = dcf_rd16(sec + toff[t] + 2u * i);
                if (end < first || end - first > CLARUS_CLM_SHAPE_MAX)
                    goto done;
                fb_put(out, (uint8_t)(end - first));
                first = end;
            }
            if (first != tn[CLM_T_TFORM])
                goto done;
            continue;
        }
        if (t == CLM_T_BITS && packed && tn[CLM_T_SET] >= 128 &&
            encode_sets(sec + toff[CLM_T_SET], tn[CLM_T_SET], sec + toff[t],
                        (size_t)tbytes[t], out, stats)) {
            *codec = CLARUS_PK_CODEC_TREE_SETS;
            continue;
        }
        if (t == CLM_T_INT && clm_has_ranks(format) && (!n_nodes || packed) &&
            encode_contours(sec + toff[CLM_T_OUT], tn[CLM_T_OUT], sec + toff[t], tn[t], out, codec))
            continue;
        fb_put_bytes(out, sec + toff[t], (size_t)tbytes[t]);
    }
    if (stats->pair_saving)
        *codec |= CLARUS_PK_TARGET_PAIRS;
    ok = true;

done:
    free(dense.data);
    free(bits.data);
    free(op.data);
    free(ain.data);
    free(alt.data);
    free(aeq.data);
    free(lf.data);
    return ok;
}

/* ---- TABLE_V2 encoder ------------------------------------------------------------------------ */

typedef struct suffix_row {
    const char *text;
    uint32_t index;
} suffix_row;

typedef struct suffix_group {
    const char *text;
    uint32_t start, count;
} suffix_group;

static int suffix_order(const void *pa, const void *pb)
{
    const suffix_row *a = pa, *b = pb;
    return strcmp(a->text, b->text);
}

static int suffix_frequency(const void *pa, const void *pb)
{
    const suffix_group *a = pa, *b = pb;
    if (a->count != b->count)
        return a->count > b->count ? -1 : 1;
    return strcmp(a->text, b->text);
}

/* Japanese dictionary entries repeat the same combinations of accent
   fields. Give frequent combinations small indices and keep related
   entries together in the index stream. Class order is also useful
   when choosing a typical cost for each class. */
static bool group_suffix(fbuf *tail, const uint8_t *keys, uint32_t n, uint32_t *order, uint16_t *ids)
{
    enum { LIMIT = 4096 };
    suffix_row *rows = dc_grow(NULL, (size_t)n * sizeof *rows);
    suffix_group *groups = dc_grow(NULL, LIMIT * sizeof *groups);
    uint32_t *next = dc_grow(NULL, SEMIPIPE_CLASSES * sizeof *next);
    uint16_t *ranks = dc_grow(NULL, (size_t)n * sizeof *ranks);
    const char *p = (const char *)tail->data;
    uint32_t distinct = 0, bytes = 0;
    bool ok = false;

    if (!clarus_field_starts(next, keys, n))
        goto done;
    for (uint32_t i = 0; i < n; i++) {
        rows[i] = (suffix_row){ p, i };
        p += strlen(p) + 1;
        order[next[clarus_field_class(keys, i)]++] = i;
    }
    qsort(rows, n, sizeof *rows, suffix_order);
    for (uint32_t i = 0; i < n; i++) {
        if (!i || strcmp(rows[i].text, rows[i - 1].text)) {
            size_t len = strlen(rows[i].text);
            if (distinct == LIMIT || len > UINT16_MAX - bytes)
                goto done;
            groups[distinct++] = (suffix_group){ rows[i].text, i, 0 };
            bytes += (uint32_t)len;
        }
        groups[distinct - 1].count++;
    }
    if (distinct > n / 8u || 4u + distinct * 2u + bytes + n * 2u >= tail->len)
        goto done;
    qsort(groups, distinct, sizeof *groups, suffix_frequency);
    fbuf encoded = { 0 };
    fb_put16(&encoded, (uint16_t)distinct);
    fb_put16(&encoded, 0);
    bytes = 0;
    for (uint32_t i = 0; i < distinct; i++) {
        const suffix_group *g = groups + i;
        bytes += (uint32_t)strlen(g->text);
        fb_put16(&encoded, (uint16_t)bytes);
        for (uint32_t j = 0; j < g->count; j++)
            ranks[rows[g->start + j].index] = (uint16_t)i;
    }
    for (uint32_t i = 0; i < distinct; i++)
        fb_put_bytes(&encoded, (const uint8_t *)groups[i].text, strlen(groups[i].text));
    for (unsigned shift = 0; shift <= 8; shift += 8)
        for (uint32_t i = 0; i < n; i++)
            fb_put(&encoded, (uint8_t)(ranks[order[i]] >> shift));
    if (ids)
        memcpy(ids, ranks, (size_t)n * sizeof *ids);
    free(tail->data);
    *tail = encoded;
    ok = true;

done:
    free(ranks);
    free(next);
    free(groups);
    free(rows);
    return ok;
}

static size_t stored_size(const uint8_t *data, size_t n)
{
    uint8_t *bytes = NULL;
    size_t size;
    if (dc_lzma_encode_ex(data, n, 2, 0, &bytes, &size) != 0)
        return SIZE_MAX;
    free(bytes);
    return size;
}

/* In spelling order compare first analyses with first analyses, and
   alternatives with their immediate predecessor. A conjugation often
   changes the grammatical class by the same step across many stems.
   Try predicting the cost difference from this pair of classes as
   well as predicting the absolute cost from just the current class. */
struct cost_item {
    uint16_t slot, value;
};

static uint16_t *cost_modes(const struct cost_item *items, uint32_t n, unsigned slots,
                            unsigned minimum)
{
    uint32_t *freq = dc_grow(NULL, 65536u * sizeof *freq);
    uint32_t *next = dc_grow(NULL, (slots + 1u) * sizeof *next);
    uint16_t *base = dc_grow(NULL, slots * sizeof *base);
    uint16_t *sorted = dc_grow(NULL, (size_t)n * sizeof *sorted);

    memset(next, 0, (slots + 1u) * sizeof *next);
    uint32_t i;
    for (i = 0; i < n; i++)
        next[items[i].slot + 1]++;
    /* Stable counting sort. Break ties by the first occurrence. */
    for (unsigned j = 0; j < slots; j++)
        next[j + 1] += next[j];
    for (i = 0; i < n; i++)
        sorted[next[items[i].slot]++] = items[i].value;
    memset(freq, 0, 65536u * sizeof *freq);
    i = 0;
    for (unsigned j = 0; j < slots; j++) {
        uint32_t stop = next[j], best = 0;
        base[j] = 0;
        /* Avoid spending two bytes on rarely repeated pairs. */
        if (stop - i >= minimum) {
            for (uint32_t k = i; k < stop; k++)
                freq[sorted[k]]++;
            for (uint32_t k = i; k < stop; k++) {
                uint16_t v = sorted[k];
                if (freq[v] > best) {
                    best = freq[v];
                    base[j] = v;
                }
                freq[v] = 0;
            }
        }
        i = stop;
    }
    free(freq);
    free(sorted);
    free(next);

    return base;
}

static void cost_stream(fbuf *out, const int16_t *cost, const uint8_t *keys,
                        const uint8_t *counts, uint32_t rows, uint32_t n, bool paired)
{
    unsigned slots = paired ? COST_PAIRS : SEMIPIPE_CLASSES;
    struct cost_item *items = dc_grow(NULL, (size_t)n * sizeof *items);

    uint32_t i = 0;
    unsigned first_class = 0, last_class = 0;
    uint16_t first = 0, last = 0;
    for (uint32_t row = 0; row < rows; row++)
        for (unsigned j = 0; j < counts[row]; j++, i++) {
            unsigned key = clarus_field_class(keys, i);
            unsigned prior = j ? last_class : first_class;
            unsigned slot = paired ? clarus_cost_pair(prior, key, !j) : key;
            items[i].slot = (uint16_t)slot;
            items[i].value = (uint16_t)(paired ? cost[i] - (j ? last : first) : cost[i]);
            last = (uint16_t)cost[i];
            last_class = key + 1;
            if (!j) {
                first_class = last_class;
                first = last;
            }
        }

    uint16_t *base = cost_modes(items, n, slots, paired ? 16 : 1);
    for (unsigned j = 0; j < slots; j++)
        fb_put16(out, base[j]);

    first = last = 0;
    i = 0;
    for (uint32_t row = 0; row < rows; row++)
        for (unsigned j = 0; j < counts[row]; j++, i++) {
            uint16_t value = (uint16_t)(items[i].value - base[items[i].slot]);
            int16_t delta = (int16_t)(paired ? value : value - (j ? last : first));
            fb_put_uleb(out, clm_zz_encode(delta));
            if (!j)
                first = value;
            last = value;
        }
    free(items);
    free(base);
}

static uint8_t pack_costs(fbuf *out, const int16_t *cost, const uint8_t *keys,
                          const uint8_t *counts, uint32_t rows, uint32_t n)
{
    uint8_t mode = FMODE_COST_DELTA;
    cost_stream(out, cost, keys, counts, rows, n, false);
    if (n > 2u * COST_PAIRS) {
        fbuf pairs = { 0 };
        cost_stream(&pairs, cost, keys, counts, rows, n, true);
        if (pairs.len < out->len && stored_size(pairs.data, pairs.len) < stored_size(out->data, out->len)) {
            free(out->data);
            *out = pairs;
            mode = FMODE_COST_PAIRS;
        } else {
            free(pairs.data);
        }
    }
    return out->len + 4 < 2u * n ? mode : FMODE_S16_SPLIT;
}

/* The class already says a lot about which analyses occur in pairs.
   Store the continuation bit with the class instead of a separate
   count per word. Keys have been checked by clarus_field_starts. */
static void pack_classes(fbuf *keys, const uint8_t *counts, uint32_t rows)
{
    enum { VALUES = 2 * SEMIPIPE_CLASSES };
    uint32_t *freq = dc_grow(NULL, VALUES * sizeof *freq);
    uint8_t *code = dc_grow(NULL, VALUES);
    memset(freq, 0, VALUES * sizeof *freq);
    fbuf data = { 0 };
    size_t i = 0;
    memset(code, 255, VALUES);
    for (uint32_t r = 0; r < rows; r++) {
        for (unsigned j = 0; j < counts[r]; j++, i += 2) {
            unsigned x = 2u * dcf_rd16(keys->data + i) + (j + 1 < counts[r]);
            freq[x]++;
            keys->data[i] = (uint8_t)x;
            keys->data[i + 1] = (uint8_t)(x >> 8);
        }
    }
    for (unsigned j = 0; j < SEMIPIPE_CODES; j++) {
        unsigned best = 0;
        for (unsigned k = 1; k < VALUES; k++)
            if (freq[k] > freq[best])
                best = k;
        fb_put16(&data, (uint16_t)best);
        if (freq[best])
            code[best] = (uint8_t)j;
        freq[best] = 0;
    }
    for (i = 0; i < keys->len; i += 2) {
        unsigned x = dcf_rd16(keys->data + i);
        if (code[x] < SEMIPIPE_CODES) {
            fb_put(&data, code[x]);
        } else {
            fb_put(&data, (uint8_t)(SEMIPIPE_CODES + (x >> 8)));
            fb_put(&data, (uint8_t)x);
        }
    }
    free(code);
    free(freq);
    free(keys->data);
    *keys = data;
}

/* A UTF-8 field such as the Japanese reading can fit entirely within
   one aligned block of 128 three-byte characters. Zero means no text
   seen yet, UINT32_MAX means use the ordinary string representation. */
static uint32_t field_page(uint32_t page, const uint8_t *s, size_t n)
{
    if (page == UINT32_MAX || n > 3 * FIELD_PAGE_LIMIT)
        return UINT32_MAX;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t cp;
        if (clarus_utf8_next(s + i, n - i, &cp) != 3 || cp == 0xfffd)
            return UINT32_MAX;
        if (page && page != (cp >> 7))
            return UINT32_MAX;
        page = cp >> 7;
    }
    return page;
}

/* Compile the original text directly, independently of the filter
   decoder. Keep class identities, costs, readings and accent fields in
   source order. The filter round trip compares every byte against this
   layout. A dictionary outside this subset keeps its ordinary text. */
static uint8_t *compact_readings(const uint8_t *data, uint32_t *bytes)
{
    const clarus_pk_table *t = (const clarus_pk_table *)data;
    size_t header = sizeof *t + 2 * sizeof(clarus_pk_col);
    if (*bytes < header || t->cells != CLARUS_PK_TABLE_V2 || t->pool != sizeof *t ||
        t->ncol != 2 || t->nrow < 1024 || t->nrow > (1u << 22))
        return NULL;
    const clarus_pk_col *col = (const clarus_pk_col *)(data + t->pool);
    const clarus_pk_col *c = &col[1];
    if (col[0].mode != CLARUS_PK_COL_BLOCKED || col[0].param > 6 ||
        c->mode != CLARUS_PK_COL_BLOCKED || c->param > 6 ||
        col[0].index_off != header ||
        col[0].data_off != header + 4u * (((t->nrow - 1) >> col[0].param) + 1) ||
        c->index_off < col[0].data_off || c->index_off - col[0].data_off != col[0].pool_off ||
        c->data_off != (size_t)c->index_off + 4u * (((t->nrow - 1) >> c->param) + 1) ||
        c->data_off > *bytes || c->pool_off != *bytes - c->data_off)
        return NULL;

    fbuf keys = { 0 }, tail = { 0 }, row = { 0 }, out = { 0 };
    uint16_t *ids = NULL;
    uint32_t *order = NULL;
    uint8_t *result = NULL;
    const uint8_t *stream = data + c->data_off;
    size_t pos = 0;
    uint32_t entries = 0;
    fb_put_bytes(&out, data, c->data_off);
    for (uint32_t r = 0; r < t->nrow; r++) {
        uint32_t len;
        if (!(r & ((1u << c->param) - 1))) {
            uint32_t off = (uint32_t)(out.len - c->data_off);
            uint32_t index = c->index_off + 4u * (r >> c->param);
            if (dcf_rd32(data + index) != pos)
                goto done;
            memcpy(out.data + index, &off, sizeof off);
        }
        if (!dcf_rd_uleb(stream, c->pool_off, &pos, &len) || !len || len > c->pool_off - pos ||
            memchr(stream + pos, 0, len))
            goto done;
        const uint8_t *s = stream + pos, *end = s + len;
        pos += len;
        row.len = 0;
        unsigned count = 0;
        for (;;) {
            const uint8_t *semi = memchr(s, ';', (size_t)(end - s));
            const uint8_t *stop = semi ? semi : end;
            const uint8_t *field[7];
            int16_t left, right, cost;
            if (++count > 255 || ++entries > (1u << 22))
                goto done;
            field[0] = s;
            for (unsigned j = 1; j < 7; j++) {
                const uint8_t *bar = memchr(field[j - 1], '|', (size_t)(stop - field[j - 1]));
                if (!bar)
                    goto done;
                field[j] = bar + 1;
            }
            if (memchr(field[6], '|', (size_t)(stop - field[6])) ||
                !parse_canon_i16(field[0], (size_t)(field[1] - field[0] - 1), &left) ||
                !parse_canon_i16(field[1], (size_t)(field[2] - field[1] - 1), &right) ||
                !parse_canon_i16(field[2], (size_t)(field[3] - field[2] - 1), &cost) ||
                left != right || left < 0 || left >= SEMIPIPE_CLASSES)
                goto done;
            size_t n = (size_t)(field[4] - field[3] - 1);
            if (n > 31 * 3 || (n && field_page(0, field[3], n) != (CLARUS_PK_KANA >> 7)))
                goto done;
            fb_put16(&keys, (uint16_t)left);
            fb_put16(&row, (uint16_t)(left | ((n / 3) << CLARUS_PK_CLASS_BITS)));
            fb_put16(&row, (uint16_t)cost);
            fb_put16(&row, 0);
            for (size_t j = 0; j < n; j += 3)
                fb_put(&row, (uint8_t)(((field[3][j + 1] & 1u) << 6) | (field[3][j + 2] & 63u)));
            fb_put_bytes(&tail, field[4], (size_t)(stop - field[4]));
            fb_put(&tail, 0);
            if (!semi)
                break;
            s = semi + 1;
        }
        fb_put_uleb(&out, (uint32_t)row.len);
        fb_put_bytes(&out, row.data, row.len);
        if (out.len >= *bytes)
            goto done;
    }
    if (pos != c->pool_off || entries < 16384)
        goto done;
    order = dc_grow(NULL, (size_t)entries * sizeof *order);
    ids = dc_grow(NULL, (size_t)entries * sizeof *ids);
    if (!group_suffix(&tail, keys.data, entries, order, ids))
        goto done;

    /* Assign the shared accent references after counting their uses. */
    pos = c->data_off;
    for (uint32_t r = 0, i = 0; r < t->nrow; r++) {
        uint32_t len;
        if (!dcf_rd_uleb(out.data, out.len, &pos, &len))
            goto done;
        for (size_t end = pos + len; pos < end; i++) {
            memcpy(out.data + pos + 4, &ids[i], 2);
            pos += CLARUS_PK_ANALYSIS + (dcf_rd16(out.data + pos) >> CLARUS_PK_CLASS_BITS);
        }
    }
    clarus_pk_col *value = (clarus_pk_col *)(out.data + t->pool) + 1;
    value->mode = CLARUS_PK_COL_ANALYSES;
    value->nuniq = (uint16_t)dcf_rd16(tail.data);
    value->pool_off = (uint32_t)(out.len - c->data_off);
    fb_put_bytes(&out, tail.data + 2, tail.len - 2u - entries * 2u);
    if (out.len < *bytes) {
        result = out.data;
        out.data = NULL;
        *bytes = (uint32_t)out.len;
    }

done:
    free(ids);
    free(order);
    free(out.data);
    free(row.data);
    free(keys.data);
    free(tail.data);
    return result;
}

typedef struct dictionary_fields {
    size_t mode, length; /* reading mode byte and payload length */
    size_t cost;         /* preceding cost payload length */
    size_t values;       /* filtered offset after the spelling column */
    uint32_t entries;    /* number of compact analyses */
} dictionary_fields;

static bool try_encode_semipipe(const uint8_t *stream, uint32_t slen, uint32_t nrow,
                                fbuf *out, dictionary_fields *reading)
{
    uint32_t *order = NULL;
    bool group = false;
    uint8_t *row_cnt = NULL;
    uint32_t nent = 0, K = 0;
    size_t pos = 0;
    bool all_i16[16], same_prev[16];
    int32_t min_v[16], max_v[16];
    uint64_t lcp_sum[16];
    uint32_t page[16] = { 0 };
    const uint8_t *prev_s[16];
    size_t prev_n[16];
    uint8_t fmode[16];
    fbuf fbufs[16];
    int16_t *s16_vals[16];
    bool ok = false;

    if (nrow < 1024u)
        return false;
    memset(fbufs, 0, sizeof fbufs);
    memset(s16_vals, 0, sizeof s16_vals);
    row_cnt = dc_grow(NULL, nrow);

    for (int f = 0; f < 16; f++) {
        all_i16[f] = true;
        same_prev[f] = f > 0;
        min_v[f] = 32767;
        max_v[f] = -32768;
        lcp_sum[f] = 0;
        prev_s[f] = NULL;
        prev_n[f] = 0;
    }

    /* Pass 1: validate structure and classify each field. */
    for (uint32_t r = 0; r < nrow; r++) {
        uint32_t clen = 0, ec = 0;
        const uint8_t *cell, *ep, *cend;

        if (!dcf_rd_uleb(stream, slen, &pos, &clen) || clen > slen - pos)
            goto done;
        cell = stream + pos;
        pos += clen;
        if (clen == 0 || memchr(cell, 0, clen) != NULL)
            goto done;
        cend = cell + clen;
        ep = cell;
        for (;;) {
            const uint8_t *semi = memchr(ep, ';', (size_t)(cend - ep));
            const uint8_t *eend = semi != NULL ? semi : cend;
            const uint8_t *fp = ep;
            uint32_t fk = 0;
            const uint8_t *fs[16];
            size_t fn[16];

            if (++ec > 255u)
                goto done;
            for (;;) {
                const uint8_t *bar = memchr(fp, '|', (size_t)(eend - fp));
                const uint8_t *fend = bar != NULL ? bar : eend;

                if (fk >= 16u)
                    goto done;
                fs[fk] = fp;
                fn[fk] = (size_t)(fend - fp);
                fk++;
                if (bar == NULL)
                    break;
                fp = bar + 1;
            }
            if (K == 0) {
                if (fk < 2u)
                    goto done;
                K = fk;
            } else if (fk != K) {
                goto done;
            }
            for (uint32_t f = 0; f < K; f++) {
                page[f] = field_page(page[f], fs[f], fn[f]);
                if (f > 0 && same_prev[f]) {
                    if (fn[f] != fn[f - 1] || (fn[f] > 0 && memcmp(fs[f], fs[f - 1], fn[f]) != 0))
                        same_prev[f] = false;
                }
                if (all_i16[f]) {
                    int16_t v = 0;

                    if (parse_canon_i16(fs[f], fn[f], &v)) {
                        if (v < min_v[f]) min_v[f] = v;
                        if (v > max_v[f]) max_v[f] = v;
                    } else {
                        all_i16[f] = false;
                    }
                }
                {
                    size_t lim = prev_n[f] < fn[f] ? prev_n[f] : fn[f];
                    size_t l = 0;

                    if (lim > 255u)
                        lim = 255u;
                    while (l < lim && prev_s[f][l] == fs[f][l])
                        l++;
                    lcp_sum[f] += l;
                    prev_s[f] = fs[f];
                    prev_n[f] = fn[f];
                }
            }
            nent++;
            if (semi == NULL)
                break;
            ep = semi + 1;
        }
        row_cnt[r] = (uint8_t)ec;
    }
    if (pos != slen || K < 2u || nent == 0)
        goto done;

    for (uint32_t f = 0; f < K; f++) {
        if (f > 0 && same_prev[f]) {
            fmode[f] = FMODE_COPY_PREV;
        } else if (all_i16[f]) {
            fmode[f] = (max_v[f] - min_v[f] < 2048) ? FMODE_S16_LE : FMODE_S16_SPLIT;
            if (fmode[f] == FMODE_S16_SPLIT)
                s16_vals[f] = dc_grow(NULL, (size_t)nent * sizeof *s16_vals[f]);
        } else if (page[f] && page[f] != UINT32_MAX && lcp_sum[f] >= (uint64_t)nent * 2u) {
            fmode[f] = FMODE_UTF8_PAGE;
            fb_put16(&fbufs[f], (uint16_t)page[f]);
        } else if (lcp_sum[f] >= (uint64_t)nent * 2u) {
            fmode[f] = FMODE_STR_FC;
        } else {
            fmode[f] = FMODE_STR_NUL;
        }
        prev_s[f] = NULL;
        prev_n[f] = 0;
    }

    /* Leave the separators between the final literal fields intact.
       If the dictionary does not fit, the joined text is still a valid
       literal field. Bound the temporary sort space on the build host. */
    if (nent >= 16384 && nent <= (1u << 22) && fmode[0] == FMODE_S16_LE &&
        min_v[0] >= 0 && max_v[0] < SEMIPIPE_CLASSES) {
        while (K > 2 && fmode[K - 1] == FMODE_STR_NUL && fmode[K - 2] == FMODE_STR_NUL) {
            K--;
            group = true;
        }
    }

    /* Pass 2: encode each field stream. */
    pos = 0;
    {
        uint32_t eidx = 0;

        for (uint32_t r = 0; r < nrow; r++) {
            uint32_t clen = 0;
            const uint8_t *cell, *ep, *cend;

            (void)dcf_rd_uleb(stream, slen, &pos, &clen);
            cell = stream + pos;
            pos += clen;
            cend = cell + clen;
            ep = cell;
            for (;;) {
                const uint8_t *semi = memchr(ep, ';', (size_t)(cend - ep));
                const uint8_t *eend = semi != NULL ? semi : cend;
                const uint8_t *fp = ep;

                for (uint32_t f = 0; f < K; f++) {
                    const uint8_t *bar = (f + 1u < K) ? memchr(fp, '|', (size_t)(eend - fp)) : NULL;
                    const uint8_t *fend = bar != NULL ? bar : eend;
                    size_t fn = (size_t)(fend - fp);

                    if (fmode[f] == FMODE_STR_NUL) {
                        fb_put_bytes(&fbufs[f], fp, fn);
                        fb_put(&fbufs[f], 0);
                    } else if (fmode[f] == FMODE_UTF8_PAGE) {
                        if (!fn) {
                            fb_put(&fbufs[f], 255);
                        } else {
                            size_t l = 0;
                            while (l < fn && l < prev_n[f] && prev_s[f][l] == fp[l])
                                l++;
                            l -= l % 3;
                            fb_put(&fbufs[f], (uint8_t)(128 + l / 3));
                            for (; l < fn; l += 3) {
                                uint32_t cp;
                                (void)clarus_utf8_next(fp + l, fn - l, &cp);
                                fb_put(&fbufs[f], (uint8_t)(cp & 127));
                            }
                            prev_s[f] = fp;
                            prev_n[f] = fn;
                        }
                    } else if (fmode[f] == FMODE_STR_FC) {
                        size_t lim = prev_n[f] < fn ? prev_n[f] : fn;
                        size_t l = 0;

                        if (lim > 255u)
                            lim = 255u;
                        while (l < lim && prev_s[f][l] == fp[l])
                            l++;
                        fb_put(&fbufs[f], (uint8_t)l);
                        fb_put_bytes(&fbufs[f], fp + l, fn - l);
                        fb_put(&fbufs[f], 0);
                        prev_s[f] = fp;
                        prev_n[f] = fn;
                    } else if (fmode[f] == FMODE_S16_LE) {
                        int16_t v = 0;

                        (void)parse_canon_i16(fp, fn, &v);
                        fb_put16(&fbufs[f], (uint16_t)v);
                    } else if (fmode[f] == FMODE_S16_SPLIT) {
                        int16_t v = 0;

                        (void)parse_canon_i16(fp, fn, &v);
                        s16_vals[f][eidx] = v;
                    }
                    if (bar != NULL)
                        fp = bar + 1;
                }
                eidx++;
                if (semi == NULL)
                    break;
                ep = semi + 1;
            }
        }
    }

    if (group) {
        order = dc_grow(NULL, (size_t)nent * sizeof *order);
        if (group_suffix(&fbufs[K - 1], fbufs[0].data, nent, order, NULL)) {
            fmode[K - 1] = FMODE_GROUPED_TAIL;
        } else {
            free(order);
            order = NULL;
        }
    }
    if (order) {
        for (uint32_t f = 1; f < K; f++)
            if (fmode[f] == FMODE_S16_SPLIT)
                fmode[f] = pack_costs(&fbufs[f], s16_vals[f], fbufs[0].data, row_cnt, nrow, nent);
        pack_classes(&fbufs[0], row_cnt, nrow);
    }
    fb_put(out, (uint8_t)(K | (order ? SEMIPIPE_PACKED : 0)));
    fb_put32(out, nent);
    if (!order)
        fb_put_bytes(out, row_cnt, nrow);
    if (reading && order && K == 5 && fmode[3] == FMODE_UTF8_PAGE) {
        reading->mode = out->len + 3;
        reading->entries = nent;
    }
    fb_put_bytes(out, fmode, K);
    for (uint32_t f = 0; f < K; f++) {
        if (f == 2 && reading && reading->mode && fmode[f] == FMODE_COST_PAIRS)
            reading->cost = out->len;
        if (f == 3 && reading && reading->mode)
            reading->length = out->len;
        if ((!f && order) || fmode[f] == FMODE_STR_NUL || fmode[f] == FMODE_STR_FC ||
            fmode[f] == FMODE_GROUPED_TAIL || fmode[f] == FMODE_UTF8_PAGE || clarus_cost_mode(fmode[f])) {
            fb_put32(out, (uint32_t)fbufs[f].len);
            fb_put_bytes(out, fbufs[f].data, fbufs[f].len);
        } else if (fmode[f] == FMODE_S16_LE) {
            fb_put_bytes(out, fbufs[f].data, fbufs[f].len);
        } else if (fmode[f] == FMODE_S16_SPLIT) {
            fb_reserve(out, (size_t)nent * 2u);
            for (uint32_t i = 0; i < nent; i++)
                out->data[out->len++] = (uint8_t)((uint16_t)s16_vals[f][order ? order[i] : i] & 0xFFu);
            for (uint32_t i = 0; i < nent; i++)
                out->data[out->len++] = (uint8_t)(((uint16_t)s16_vals[f][order ? order[i] : i] >> 8) & 0xFFu);
        }
    }
    ok = true;

done:
    free(order);
    free(row_cnt);
    for (int f = 0; f < 16; f++) {
        free(fbufs[f].data);
        free(s16_vals[f]);
    }
    return ok;
}

/* Seed column parents with adjacent differences. Then score the
   actual residuals, first across rows and finally across columns.
   Bound each search by the cost of 96 samples at the maximum axis
   length. On the Japanese table the refinement visits every slope. */
static void matrix_parents(const uint16_t *v, uint32_t n, uint32_t width,
                           uint32_t stride, uint32_t step, uint16_t *parents,
                           const uint16_t *other, bool paired)
{
    uint32_t samples = other ? (96u * 4096u * 4096u) / (n * n) : 96u;
    if (samples >= width)
        samples = width - 1u;
    int16_t *slopes = dc_grow(NULL, (size_t)n * samples * sizeof *slopes);
    uint8_t *cost = dc_grow(NULL, 32769);

    cost[0] = 0;
    for (uint32_t i = 1; i <= 32768; i++)
        cost[i] = (uint8_t)(1 + cost[i >> 1]);
    uint32_t *best = dc_grow(NULL, (size_t)n * sizeof *best);
    for (uint32_t i = 0; i < n; i++) {
        const uint16_t *row = v + i * stride;
        int16_t *cur = slopes + i * samples;
        best[i] = UINT32_MAX;
        parents[i] = 0;
        for (uint32_t k = 0; k < samples; k++) {
            uint32_t j = 1u + k * (width - 1u) / samples;
            uint32_t q = other ? other[j] : j - 1u;
            cur[k] = clarus_wrap16(row[j * step] - row[q * step]);
        }
    }

    /* Prim's algorithm, with bit lengths as edge costs. Attach the
       cheapest remaining row or column to the connected set. Each
       pair is scored at most once, without an n-by-n distance table. */
    uint32_t p = 0;
    for (uint32_t linked = 1; linked < n; linked++) {
        const int16_t *ref = slopes + p * samples;
        uint32_t next = 0;
        best[p] = 0;
        for (uint32_t i = 1; i < n; i++) {
            if (!best[i])
                continue;
            const int16_t *cur = slopes + i * samples;
            uint32_t score = 1; /* reserve zero for rows already linked */
            for (uint32_t k = 0; k < samples && score < best[i]; k++)
                score += cost[abs(clarus_wrap16(cur[k] - ref[k]))];
            if (score < best[i]) {
                best[i] = score;
                parents[i] = (uint16_t)p;
            }
            if (!next || (paired && best[i] < best[next]))
                next = i;
        }
        p = next;
    }
    free(best);
    free(cost);
    free(slopes);
}

static int read_cost(const uint8_t *s)
{
    int a = b64_val(s[0]), b = b64_val(s[1]), c = b64_val(s[2]);
    return a < 0 || a >= 16 || b < 0 || c < 0 ? -1 : (a << 12) | (b << 6) | c;
}

/* The lattice uses right and left context numbers. Verify that every
   right context is its own row number before allowing direct lookup.
   Only the last, deduplicated pool shrinks. All indices stay in place. */
uint8_t *dc_compact_table(const uint8_t *data, uint32_t *bytes)
{
    const clarus_pk_table *t = (const clarus_pk_table *)data;
    const size_t header = sizeof *t + 2 * sizeof(clarus_pk_col);
    if (*bytes < header || t->cells != CLARUS_PK_TABLE_V2 || t->pool != sizeof *t ||
        t->ncol != 2 || !t->nrow || t->nrow > 100000)
        return NULL;
    const clarus_pk_col *col = (const clarus_pk_col *)(data + t->pool);
    const clarus_pk_col *m = &col[1];
    if (col[0].mode != CLARUS_PK_COL_FIXED || col[0].nuniq != 5 || col[0].data_off != header ||
        m->mode != CLARUS_PK_COL_DICT || m->param != 16 || !m->nuniq ||
        m->index_off != header + 5u * t->nrow || m->data_off != m->index_off + 2u * t->nrow ||
        m->pool_off != m->data_off + 4u * (m->nuniq + 1u) || m->pool_off > *bytes)
        return NULL;
    uint32_t stride = dcf_rd32(data + m->data_off + 4u);
    if (!stride || stride % 3 || (uint64_t)m->nuniq * stride != *bytes - m->pool_off)
        return NULL;
    for (uint32_t i = 0; i < t->nrow; i++) {
        const uint8_t *key = data + col[0].data_off + 5u * i;
        if (dcf_rd16(data + m->index_off + 2u * i) >= m->nuniq)
            return NULL;
        for (unsigned j = 5, n = i; j; n /= 10)
            if (key[--j] != '0' + n % 10)
                return NULL;
    }
    for (uint32_t i = 0; i <= m->nuniq; i++)
        if (dcf_rd32(data + m->data_off + 4u * i) != i * stride)
            return NULL;

    uint32_t cells = (*bytes - m->pool_off) / 3;
    uint8_t *out = dc_grow(NULL, m->pool_off + 2u * cells);
    memcpy(out, data, m->pool_off);
    out[t->pool + sizeof *m] = CLARUS_PK_COL_COSTS;
    for (uint32_t i = 0; i <= m->nuniq; i++) {
        uint32_t off = i * (stride / 3) * 2;
        memcpy(out + m->data_off + 4u * i, &off, sizeof off);
    }
    for (uint32_t i = 0; i < cells; i++) {
        int value = read_cost(data + m->pool_off + 3u * i);
        if (value < 0) {
            free(out);
            return NULL;
        }
        out[m->pool_off + 2u * i] = (uint8_t)value;
        out[m->pool_off + 2u * i + 1] = (uint8_t)(value >> 8);
    }
    *bytes = m->pool_off + 2u * cells;
    return out;
}

/* Emit parent lists and the exact second differences, folded about zero
   and split into byte planes. A bad prediction only costs more bytes. */
static bool encode_matrix(const uint8_t *offsets, const uint8_t *pool,
                          uint32_t rows, uint32_t len, bool binary, fbuf *out)
{
    unsigned width = binary ? 2 : 3;
    uint32_t bytes = dcf_rd32(offsets + 4u), cols = bytes / width;
    uint16_t *v, *rp, *cp;
    size_t cells = (size_t)rows * cols;

    /* Bound the quadratic host search even for unrelated large dictionaries. */
    if (rows < 32 || rows > 4096 || cols < 32 || cols > 4096 ||
        bytes % width != 0 || cells * width != len)
        return false;
    for (uint32_t i = 0; i < rows; i++)
        if (dcf_rd32(offsets + 4u * i) != i * bytes)
            return false;
    v = dc_grow(NULL, (cells + 3u * (rows + cols)) * sizeof *v);
    rp = v + cells;
    cp = rp + rows;
    for (size_t k = 0; k < cells; k++, pool += width) {
        int value = binary ? (int)dcf_rd16(pool) : read_cost(pool);

        if (value < 0) {
            free(v);
            return false;
        }
        v[k] = (uint16_t)value;
    }
    matrix_parents(v, cols, rows, 1, cols, cp, NULL, binary);
    matrix_parents(v, rows, cols, cols, 1, rp, cp, binary);
    matrix_parents(v, cols, rows, 1, cols, cp, rp, binary);
    size_t start = out->len;
    fb_put16(out, (uint16_t)cols);
    for (uint32_t i = 1; i < rows; i++)
        fb_put16(out, rp[i]);
    for (uint32_t j = 1; j < cols; j++)
        fb_put16(out, cp[j]);
    uint16_t *ri = cp + cols, *ci = ri + rows, *seen = ci + cols;
    if (!clarus_matrix_order(out->data + start + 2, rows, binary, ri, seen) ||
        !clarus_matrix_order(out->data + start + 2u * rows, cols, binary, ci, seen)) {
        out->len = start;
        free(v);
        return false;
    }

    /* Compute corrections backwards so every parent is still intact.
       Classify each axis by the mean number of bits in a correction. */
    uint32_t *cost = dc_grow(NULL, (rows + cols) * sizeof *cost);
    memset(cost, 0, (rows + cols) * sizeof *cost);
    for (uint32_t a = rows; a-- > 0;) {
        uint32_t i = ri[a];
        for (uint32_t b = cols; b-- > 0;) {
            uint32_t j = ci[b];
            size_t k = (size_t)i * cols + j;
            int d = v[k];

            if (i)
                d -= v[rp[i] * cols + j];
            if (j)
                d -= v[i * cols + cp[j]];
            if (i && j)
                d += v[rp[i] * cols + cp[j]];
            v[k] = (uint16_t)clm_zz_encode(clarus_wrap16(d));
            for (unsigned u = v[k]; u; u >>= 1) {
                cost[i]++;
                cost[rows + j]++;
            }
        }
    }
    fb_reserve(out, rows + cols + cells * 2u);
    uint8_t *rc = out->data + out->len, *cc = rc + rows;
    uint8_t *lo = cc + cols, *hi = lo + cells;
    uint32_t next[MATRIX_GROUPS];

    for (uint32_t k = 0; k < rows + cols; k++) {
        uint32_t n = k < rows ? cols : rows;
        /* Most paired differences are zero or one. Split the first
           two bits more finely and let the sparse upper bands span
           several bits. Boundaries are in quarter bits per cell. */
        static const uint8_t band[MATRIX_CLASSES - 1] = { 1, 2, 4, 6, 10, 16, 28 };
        uint8_t group = 0;
        while (group < MATRIX_CLASSES - 1 && cost[k] * 4u >= band[group] * n)
            group++;

        if (k < rows)
            rc[k] = group;
        else
            cc[k - rows] = group;
    }
    free(cost);
    (void)clarus_matrix_starts(next, rc, rows, cc, cols);
    for (uint32_t a = 0; a < rows; a++) {
        uint32_t i = ri[a];
        for (uint32_t b = 0; b < cols; b++) {
            uint32_t j = ci[b];
            uint32_t k = next[rc[i] * MATRIX_CLASSES + cc[j]]++;
            uint16_t code = v[i * cols + j];

            lo[k] = (uint8_t)code;
            hi[k] = (uint8_t)(code >> 8);
        }
    }
    out->len += rows + cols + cells * 2u;
    free(v);
    return true;
}

typedef struct letter_frequency {
    uint32_t count;
    uint16_t code;
} letter_frequency;

static int by_frequency(const void *a, const void *b)
{
    const letter_frequency *x = a, *y = b;

    if (x->count != y->count)
        return x->count > y->count ? -1 : 1;
    return (int)x->code - (int)y->code;
}

/* Gaps after a shared prefix can cross thousands of rarely used
   characters. Give the most frequent changes a small alphabet of their
   own. Inside each band, only characters above the previous one are
   candidates. A literal difference always remains possible. */
static int by_code(const void *a, const void *b)
{
    const letter_frequency *x = a, *y = b;
    return (int)x->code - (int)y->code;
}

/* Compare the complete streams, including the length table. The
   original order wins ties. The table codec also verifies the result
   against every byte of the original column before adding it. */
static bool group_gaps(const fbuf *spans, fbuf *body, size_t start)
{
    fbuf parts[GAP_GROUPS] = { 0 }, trial = { 0 };
    gap_scan scan = { 0 };
    bool use = false;
    size_t read = start;
    unsigned last = 0;
    for (size_t pos = 0; pos < spans->len;) {
        unsigned byte = spans->data[pos++], i = byte >> 4, n = byte & 15u;
        if (byte == 255) {
            i = spans->data[pos++];
            n = spans->data[pos++];
        }
        if (i && i < last) {
            unsigned k = clarus_gap_group(&scan, spans->data, spans->len, pos, i);
            uint32_t v;
            if (k >= GAP_GROUPS || !dcf_rd_uleb(body->data, body->len, &read, &v))
                goto done;
            fb_put_uleb(&parts[k], v);
        }
        last = n;
    }
    if (read != body->len)
        goto done;
    fb_put_bytes(&trial, body->data, start);
    for (unsigned k = 0; k < GAP_GROUPS; k++)
        fb_put32(&trial, (uint32_t)parts[k].len);
    for (unsigned k = 0; k < GAP_GROUPS; k++)
        fb_put_bytes(&trial, parts[k].data, parts[k].len);
    if (stored_size(trial.data, trial.len) < stored_size(body->data, body->len)) {
        free(body->data);
        *body = trial;
        trial.data = NULL;
        use = true;
    }

done:
    for (unsigned k = 0; k < GAP_GROUPS; k++)
        free(parts[k].data);
    free(trial.data);
    return use;
}

static bool rank_gaps(const fbuf *pairs, const fbuf *initial, const fbuf *spans,
                      size_t limit, fbuf *out, uint8_t *mode)
{
    if (pairs->len / 4u < 16u * GAP_LETTERS)
        return false;
    letter_frequency *hist = calloc(65536, sizeof *hist);
    uint16_t *rank = dc_grow(NULL, 65536u * sizeof *rank);
    if (!hist) {
        free(rank);
        return false;
    }
    memset(rank, 255, 65536u * sizeof *rank);
    for (size_t j = 0; j < pairs->len; j += 4)
        hist[dcf_rd16(pairs->data + j + 2)].count++;
    unsigned n = 0;
    for (unsigned i = 0; i <= UINT16_MAX; i++) {
        if (hist[i].count)
            hist[n++] = (letter_frequency){ hist[i].count, (uint16_t)i };
    }
    if (n < GAP_LETTERS) {
        free(hist);
        free(rank);
        return false;
    }
    qsort(hist, n, sizeof *hist, by_frequency);

    fbuf body = { 0 };
    for (unsigned first = 0; first < GAP_LETTERS;) {
        unsigned end = gap_end(first), prev = 0;
        qsort(hist + first, end - first, sizeof *hist, by_code);
        for (unsigned j = first; j < end; j++) {
            unsigned c = hist[j].code;
            rank[c] = (uint16_t)j;
            fb_put_uleb(&body, c - prev);
            prev = c;
        }
        first = end;
    }
    size_t codes = body.len;
    for (size_t j = 0; j < pairs->len; j += 4) {
        unsigned x = dcf_rd16(pairs->data + j), y = dcf_rd16(pairs->data + j + 2);
        unsigned id = rank[y];
        if (id == UINT16_MAX) {
            fb_put_uleb(&body, GAP_LETTERS - 1u + y - x);
        } else {
            unsigned first = gap_start(id), lo = first, hi = id;
            while (lo < hi) {
                unsigned mid = (lo + hi) / 2;
                if (hist[mid].code <= x)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            fb_put_uleb(&body, first + id - lo);
        }
    }
    size_t total = 4u + body.len + initial->len;
    bool fits = total < limit;
    if (fits) {
        *mode = limit - total > 4u * GAP_GROUPS && group_gaps(spans, &body, codes) ?
                TCOL_BLOCKED_GROUPED : TCOL_BLOCKED_RANKED;
        fb_put32(out, (uint32_t)body.len);
        fb_put_bytes(out, body.data, body.len);
        fb_put_bytes(out, initial->data, initial->len);
    }
    free(body.data);
    free(hist);
    free(rank);
    return fits;
}

/* Spelling suffixes arrive as triples of character, history bucket
   and group. Compare ordinary frequency ranks with recent neighbours
   after including the four stream lengths. */
static void rank_suffixes(const fbuf *tail, const letter_frequency *hist, fbuf *ranks, uint8_t *mode)
{
    fbuf parts[SUFFIX_GROUPS] = { 0 }, trial = { 0 };
    clarus_suffix_ranks *history = calloc(SUFFIX_BUCKETS, sizeof *history);
    if (!history)
        return;
    for (size_t j = 0; j < tail->len; j += 5) {
        const uint8_t *p = tail->data + j;
        unsigned rank = hist[dcf_rd16(p)].count;
        uint16_t *recent = history[dcf_rd16(p + 2)];
        unsigned at = 0;
        while (at < SUFFIX_RECENT && recent[at] != rank + 1u)
            at++;
        fb_put_uleb(&parts[p[4]], at < SUFFIX_RECENT ? at : SUFFIX_RECENT + rank);
        clarus_remember_suffix(recent, at, rank);
    }
    free(history);
    for (unsigned k = 0; k < SUFFIX_GROUPS; k++)
        fb_put32(&trial, (uint32_t)parts[k].len);
    for (unsigned k = 0; k < SUFFIX_GROUPS; k++) {
        fb_put_bytes(&trial, parts[k].data, parts[k].len);
        free(parts[k].data);
    }
    if (trial.len < ranks->len && stored_size(trial.data, trial.len) < stored_size(ranks->data, ranks->len)) {
        free(ranks->data);
        *ranks = trial;
        *mode = TCOL_BLOCKED_SUFFIX;
    } else {
        free(trial.data);
    }
}

/* Neighbours in a sorted UTF-8 column often share only *part* of a
   multibyte character. At the first differing scalar we can predict the
   direction of the change, then code the remaining letters by frequency.
   Keep the byte-based front coding for other columns. */
static bool encode_sorted(const uint8_t *src, size_t size, uint32_t rows, size_t limit,
                          fbuf *out, uint8_t *mode)
{
    uint16_t prev[SORTED_MAX], word[SORTED_MAX];
    unsigned last = 0, distinct = 0;
    fbuf spans = { 0 }, gaps = { 0 }, tail = { 0 }, ranks = { 0 };
    fbuf pairs = { 0 }, initial = { 0 }, ranked = { 0 };
    size_t pos = 0, scalars = 0;
    bool ok = false;
    letter_frequency *hist = calloc(65536, sizeof *hist);

    if (!hist)
        return false;
    for (uint32_t r = 0; r < rows; r++) {
        unsigned n = 0, i = 0;
        uint32_t bytes;

        if (!dcf_rd_uleb(src, size, &pos, &bytes) || bytes > size - pos)
            goto done;
        size_t end = pos + bytes;

        while (pos < end) {
            uint32_t cp;

            pos += clarus_utf8_next(src + pos, end - pos, &cp);
            if (n == SORTED_MAX || cp > UINT16_MAX || cp == 0xFFFD)
                goto done;
            word[n++] = (uint16_t)cp;
        }
        scalars += n;
        while (i < last && i < n && prev[i] == word[i])
            i++;
        if (i == n)
            goto done;
        if (i < 15 && n < 16) {
            fb_put(&spans, (uint8_t)(i * 16u + n));
        } else {
            fb_put(&spans, 255);
            fb_put(&spans, (uint8_t)i);
            fb_put(&spans, (uint8_t)n);
        }
        if (i < last) {
            if (word[i] <= prev[i])
                goto done;
            unsigned gap = word[i] - prev[i];
            fb_put_uleb(&gaps, gap);
            if (i) {
                fb_put16(&pairs, prev[i]);
                fb_put16(&pairs, word[i]);
            } else {
                fb_put_uleb(&initial, gap - 1u);
            }
            i++;
        }
        for (; i < n; i++) {
            hist[word[i]].count++;
            fb_put16(&tail, word[i]);
            fb_put16(&tail, (uint16_t)clarus_suffix_bucket(i ? word[i - 1] : 0, i + 1u == n));
            fb_put(&tail, (uint8_t)clarus_suffix_group(i, n));
        }
        memcpy(prev, word, n * sizeof *word);
        last = n;
    }
    /* Short byte suffixes compress better as their original text. */
    if (pos != size || scalars > (size - rows) / 2u)
        goto done;
    for (unsigned i = 0; i <= UINT16_MAX; i++) {
        if (hist[i].count) {
            hist[distinct].count = hist[i].count;
            hist[distinct++].code = (uint16_t)i;
        }
    }
    qsort(hist, distinct, sizeof *hist, by_frequency);
    /* Reuse the count field for the inverse map. The sorted codes stay intact. */
    for (unsigned i = 0; i < distinct; i++)
        hist[hist[i].code].count = i;
    for (size_t i = 0; i < tail.len; i += 5)
        fb_put_uleb(&ranks, hist[dcf_rd16(tail.data + i)].count);
    size_t fixed = SORTED_HEADER + spans.len + 2u * distinct + ranks.len;
    if (fixed + gaps.len >= limit)
        goto done;
    *mode = TCOL_BLOCKED_SORTED;
    bool use_rank = rank_gaps(&pairs, &initial, &spans, limit - fixed, &ranked, mode);
    if (*mode == TCOL_BLOCKED_GROUPED)
        rank_suffixes(&tail, hist, &ranks, mode);
    const fbuf *codes = use_rank ? &ranked : &gaps;
    fb_put32(out, (uint32_t)spans.len);
    fb_put32(out, (uint32_t)codes->len);
    fb_put16(out, (uint16_t)distinct);
    fb_put_bytes(out, spans.data, spans.len);
    fb_put_bytes(out, codes->data, codes->len);
    for (unsigned i = 0; i < distinct; i++)
        fb_put16(out, hist[i].code);
    fb_put_bytes(out, ranks.data, ranks.len);
    ok = true;
done:
    free(hist);
    free(spans.data);
    free(gaps.data);
    free(pairs.data);
    free(initial.data);
    free(ranked.data);
    free(tail.data);
    free(ranks.data);
    return ok;
}

/* A Han character with several pronunciations lists the primary
   reading first, exactly as in the preceding column. Only omit this
   prefix if every row matches. A single dash means no alternatives. */
static bool encode_alternates(const uint8_t *sec, size_t size, uint32_t col,
                              const uint8_t *stream, uint32_t len, fbuf *out)
{
    const clarus_pk_table *t = (const clarus_pk_table *)sec;
    size_t pos = 0, start = out->len;
    for (uint32_t r = 0; r < t->nrow; r++) {
        uint32_t n;
        if (!dcf_rd_uleb(stream, len, &pos, &n) || n > len - pos || n > 127)
            goto fail;
        const uint8_t *s = stream + pos;
        if (n != 1 || *s != '-') {
            size_t m;
            const uint8_t *primary = clarus_pk_table_cell(t, size, r, col - 1, &m);
            if (!primary || !m || m >= n || n - m < 2 || s[m] != ',' ||
                memcmp(s, primary, m) || memchr(s, 0, n))
                goto fail;
            fb_put_bytes(out, s + m + 1, n - m - 1);
        }
        fb_put(out, 0);
        pos += n;
    }
    if (pos == len && out->len - start < len &&
        stored_size(out->data + start, out->len - start) < stored_size(stream, len))
        return true;
fail:
    out->len = start;
    return false;
}

static bool encode_table_v2(const uint8_t *sec, size_t raw_len, fbuf *out, dictionary_fields *reading)
{
    uint32_t nrow, ncol, cells, pool;
    size_t hdr_sz;
    uint8_t *cmodes = NULL;
    fbuf pay = { 0 };
    bool any_opt = false, ok = false;

    if (raw_len < sizeof(clarus_pk_table))
        return false;
    nrow  = dcf_rd32(sec + 0u);
    ncol  = dcf_rd32(sec + 4u);
    cells = dcf_rd32(sec + 8u);
    pool  = dcf_rd32(sec + 12u);
    if (cells != CLARUS_PK_TABLE_V2 || pool != sizeof(clarus_pk_table) || ncol == 0 || nrow == 0)
        return false;
    if ((uint64_t)ncol * sizeof(clarus_pk_col) > raw_len - pool)
        return false;
    hdr_sz = pool + (size_t)ncol * sizeof(clarus_pk_col);
    cmodes = dc_grow(NULL, ncol);

    for (uint32_t c = 0; c < ncol; c++) {
        const uint8_t *cp = sec + pool + (size_t)c * sizeof(clarus_pk_col);
        clarus_pk_col cd;

        cd.mode      = cp[0];
        cd.param     = cp[1];
        cd.nuniq     = (uint16_t)dcf_rd16(cp + 2u);
        cd.index_off = dcf_rd32(cp + 4u);
        cd.data_off  = dcf_rd32(cp + 8u);
        cd.pool_off  = dcf_rd32(cp + 12u);

        if (c == 1 && reading)
            reading->values = hdr_sz + ncol + pay.len;
        if (cd.mode == CLARUS_PK_COL_HEX) {
            size_t bytes = 4u * cd.nuniq;
            if (c || cd.data_off > raw_len || bytes > raw_len - cd.data_off)
                goto done;
            cmodes[c] = TCOL_HEX_KEYS;
            fb_put_bytes(&pay, sec + cd.data_off, bytes);
            any_opt = true;
        } else if (cd.mode == CLARUS_PK_COL_FIXED) {
            uint64_t tot = (uint64_t)nrow * cd.nuniq;
            bool is_b64 = false;

            if (cd.data_off > raw_len || tot > raw_len - cd.data_off)
                goto done;
            if (cd.nuniq >= 60u && (cd.nuniq % 3u) == 0 && nrow >= 16u) {
                const uint8_t *p = sec + cd.data_off;

                is_b64 = true;
                for (uint64_t k = 0; k < tot; k += 3u) {
                    int a = b64_val(p[k]), b = b64_val(p[k + 1u]), d = b64_val(p[k + 2u]);

                    if (a < 0 || a >= 16 || b < 0 || d < 0) {
                        is_b64 = false;
                        break;
                    }
                }
            }
            if (is_b64) {
                uint32_t M = cd.nuniq / 3u;
                size_t ncells = (size_t)nrow * M;
                uint8_t *lo = dc_grow(NULL, ncells);
                uint8_t *hi = dc_grow(NULL, ncells);
                const uint8_t *p = sec + cd.data_off;

                for (uint32_t i = 0; i < nrow; i++) {
                    uint16_t prev = 0;

                    for (uint32_t j = 0; j < M; j++) {
                        uint16_t val = (uint16_t)((b64_val(p[0]) << 12) |
                                                  (b64_val(p[1]) << 6) | b64_val(p[2]));
                        uint16_t diff = (uint16_t)(val - prev);
                        size_t idx = (size_t)i * M + j;

                        prev = val;
                        lo[idx] = (uint8_t)(diff & 0xFFu);
                        hi[idx] = (uint8_t)(diff >> 8);
                        p += 3;
                    }
                }
                cmodes[c] = TCOL_FIXED_B64_DELTA;
                fb_put_bytes(&pay, lo, ncells);
                fb_put_bytes(&pay, hi, ncells);
                free(lo);
                free(hi);
                any_opt = true;
            } else {
                cmodes[c] = TCOL_RAW;
                fb_put_bytes(&pay, sec + cd.data_off, (size_t)tot);
            }
        } else if (cd.mode == CLARUS_PK_COL_DICT || cd.mode == CLARUS_PK_COL_COSTS) {
            uint32_t bits = cd.param, nuniq = cd.nuniq, pool_len;
            uint64_t idx_bytes, off_bytes;

            if (nuniq == 0)
                goto done;
            if (bits == 0)
                idx_bytes = 0;
            else if (bits == 1 || bits == 2 || bits == 4 || bits == 8)
                idx_bytes = ((uint64_t)nrow * bits + 7u) / 8u;
            else if (bits == 16)
                idx_bytes = (uint64_t)nrow * 2u;
            else
                goto done;
            off_bytes = (uint64_t)(nuniq + 1u) * 4u;
            if (cd.index_off > raw_len || idx_bytes > raw_len - cd.index_off ||
                cd.data_off > raw_len || off_bytes > raw_len - cd.data_off ||
                cd.pool_off > raw_len)
                goto done;
            pool_len = dcf_rd32(sec + cd.data_off + (size_t)nuniq * 4u);
            if (pool_len > raw_len - cd.pool_off || dcf_rd32(sec + cd.data_off) != 0)
                goto done;
            {
                bool mono = true;
                uint32_t prev = 0;

                for (uint32_t u = 1; u <= nuniq; u++) {
                    uint32_t cur = dcf_rd32(sec + cd.data_off + (size_t)u * 4u);

                    if (cur < prev) {
                        mono = false;
                        break;
                    }
                    prev = cur;
                }
                if (mono) {
                    if (encode_matrix(sec + cd.data_off, sec + cd.pool_off, nuniq, pool_len,
                                      cd.mode == CLARUS_PK_COL_COSTS, &pay)) {
                        cmodes[c] = TCOL_DICT_MATRIX;
                    } else {
                        cmodes[c] = TCOL_DICT_COMPACT;
                        prev = 0;
                        for (uint32_t u = 1; u <= nuniq; u++) {
                            uint32_t cur = dcf_rd32(sec + cd.data_off + (size_t)u * 4u);

                            fb_put_uleb(&pay, cur - prev);
                            prev = cur;
                        }
                        fb_put_bytes(&pay, sec + cd.pool_off, pool_len);
                    }
                    /* Scores and parts of speech have different distributions
                       for one-, two- and longer words. Keep the table in
                       spelling order and group only the packed index planes. */
                    if (c && nrow >= 16384 && cmodes[c] == TCOL_DICT_COMPACT && (bits == 8 || bits == 16) &&
                        clarus_sorted_column(cmodes[0])) {
                        cmodes[c] = TCOL_DICT_LENGTH;
                        fb_reserve(&pay, (size_t)idx_bytes);
                        const uint8_t *span = pay.data + SORTED_HEADER;
                        const uint8_t *ip = sec + cd.index_off;
                        uint32_t next[LENGTH_GROUPS];
                        clarus_pk_length_starts(span, nrow, next);
                        for (uint32_t r = 0; r < nrow; r++) {
                            uint32_t i = next[clarus_pk_length_group(&span)]++;
                            pay.data[pay.len + i] = *ip++;
                            if (bits == 16)
                                pay.data[pay.len + nrow + i] = *ip++;
                        }
                        pay.len += (size_t)idx_bytes;
                    } else if (bits == 16) {
                        const uint8_t *ip = sec + cd.index_off;

                        fb_reserve(&pay, (size_t)nrow * 2u);
                        for (uint32_t r = 0; r < nrow; r++)
                            pay.data[pay.len++] = ip[(size_t)r * 2u];
                        for (uint32_t r = 0; r < nrow; r++)
                            pay.data[pay.len++] = ip[(size_t)r * 2u + 1u];
                    } else {
                        fb_put_bytes(&pay, sec + cd.index_off, (size_t)idx_bytes);
                    }
                    any_opt = true;
                } else {
                    cmodes[c] = TCOL_RAW;
                    fb_put_bytes(&pay, sec + cd.index_off, (size_t)idx_bytes);
                    fb_put_bytes(&pay, sec + cd.data_off, (size_t)off_bytes);
                    fb_put_bytes(&pay, sec + cd.pool_off, pool_len);
                }
            }
        } else if (cd.mode == CLARUS_PK_COL_BLOCKED) {
            uint32_t shift = cd.param, bsize;
            uint64_t nblocks;
            const uint8_t *stream;
            fbuf sp_buf = { 0 };

            if (shift > 6u)
                goto done;
            bsize = 1u << shift;
            nblocks = ((uint64_t)nrow + bsize - 1u) >> shift;
            if (cd.index_off > raw_len || nblocks * 4u > raw_len - cd.index_off ||
                cd.data_off > raw_len || cd.pool_off > raw_len - cd.data_off)
                goto done;
            stream = sec + cd.data_off;

            if (c && cmodes[c - 1] == TCOL_DICT_COMPACT && (cp - sizeof cd)[1] == 16 &&
                encode_alternates(sec, raw_len, c, stream, cd.pool_off, &pay)) {
                cmodes[c] = TCOL_ALTERNATES;
                any_opt = true;
                continue;
            }

            dictionary_fields *field = c == 1 && ncol == 2 ? reading : NULL;
            if (try_encode_semipipe(stream, cd.pool_off, nrow, &sp_buf, field)) {
                if (field && field->length) {
                    if (field->cost)
                        field->cost += hdr_sz + ncol + pay.len;
                    field->mode += hdr_sz + ncol + pay.len;
                    field->length += hdr_sz + ncol + pay.len;
                }
                cmodes[c] = TCOL_BLOCKED_SEMIPIPE;
                fb_put_bytes(&pay, sp_buf.data, sp_buf.len);
                free(sp_buf.data);
                any_opt = true;
            } else {
                /* Check if front-coding wins (average LCP >= 1 byte). */
                size_t spos = 0;
                const uint8_t *prev_s = NULL;
                uint32_t prev_n = 0;
                uint64_t lcp_sum = 0;
                bool stream_ok = true;

                for (uint32_t r = 0; r < nrow; r++) {
                    uint32_t sl = 0;

                    if (!dcf_rd_uleb(stream, cd.pool_off, &spos, &sl) || sl > cd.pool_off - spos) {
                        stream_ok = false;
                        break;
                    }
                    if (r > 0) {
                        uint32_t lim = prev_n < sl ? prev_n : sl, l = 0;

                        while (l < lim && prev_s[l] == stream[spos + l])
                            l++;
                        lcp_sum += l;
                    }
                    prev_s = stream + spos;
                    prev_n = sl;
                    spos += sl;
                }
                if (!stream_ok || spos != cd.pool_off)
                    goto done;

                if (nrow >= 16u && lcp_sum >= nrow) {
                    fbuf fc = { 0 };

                    spos = 0;
                    prev_s = NULL;
                    prev_n = 0;
                    for (uint32_t r = 0; r < nrow; r++) {
                        uint32_t sl = 0, l = 0;

                        (void)dcf_rd_uleb(stream, cd.pool_off, &spos, &sl);
                        if (r > 0) {
                            uint32_t lim = prev_n < sl ? prev_n : sl;

                            while (l < lim && prev_s[l] == stream[spos + l])
                                l++;
                        }
                        fb_put_uleb(&fc, l);
                        fb_put_uleb(&fc, sl - l);
                        fb_put_bytes(&fc, stream + spos + l, sl - l);
                        prev_s = stream + spos;
                        prev_n = sl;
                        spos += sl;
                    }
                    if (nrow < 4096 || !encode_sorted(stream, cd.pool_off, nrow, fc.len, &pay, &cmodes[c])) {
                        cmodes[c] = TCOL_BLOCKED_FC;
                        fb_put32(&pay, (uint32_t)fc.len);
                        fb_put_bytes(&pay, fc.data, fc.len);
                    }
                    free(fc.data);
                } else {
                    cmodes[c] = TCOL_BLOCKED_PLAIN;
                    fb_put_bytes(&pay, stream, cd.pool_off);
                }
                any_opt = true;
            }
        } else {
            goto done;
        }
    }

    if (!any_opt)
        goto done;
    fb_put_bytes(out, sec, hdr_sz);
    fb_put_bytes(out, cmodes, ncol);
    fb_put_bytes(out, pay.data, pay.len);
    ok = true;

done:
    free(cmodes);
    free(pay.data);
    return ok;
}

/* ---- LEX_V2 encoder -------------------------------------------------------------------------- */

static bool encode_lex_v2(const uint8_t *sec, size_t raw_len, fbuf *out, fbuf *packed)
{
    uint32_t ver, total, nword, nentry, nblock;
    size_t pos;
    fbuf wfc = { 0 }, nvar = { 0 }, tags = { 0 }, pfc = { 0 };
    uint8_t prev_w[256], cur_w[256], prev_p[1024];
    uint32_t prev_wn = 0, prev_pn = 0, seen_ent = 0;
    clarus_lx_prefix last = { 0 };
    bool ok = false;

    if (raw_len < 32u || memcmp(sec, "CLLX", 4) != 0)
        return false;
    ver    = dcf_rd32(sec + 4u);
    total  = dcf_rd32(sec + 8u);
    nword  = dcf_rd32(sec + 12u);
    nentry = dcf_rd32(sec + 16u);
    nblock = dcf_rd32(sec + 24u);
    if (ver != 2u || total != raw_len || nword == 0)
        return false;
    if (nblock != 1u + (nword - 1u) / 16u || (uint64_t)nblock * 4u > raw_len - 32u)
        return false;
    pos = 32u + (size_t)nblock * 4u;
    if (packed)
        fb_put_bytes(packed, sec, pos);

    for (uint32_t w = 0; w < nword; w++) {
        uint32_t wn = 0, clcp = 0, nv = 0;
        size_t start = pos;

        if ((w & 15u) == 0) {
            if (dcf_rd32(sec + 32u + (size_t)(w >> 4) * 4u) != pos || pos >= raw_len)
                goto done;
            wn = sec[pos++];
            if (wn == 0 || wn > 255u || wn > raw_len - pos)
                goto done;
            memcpy(cur_w, sec + pos, wn);
            pos += wn;
        } else {
            uint8_t d;
            uint32_t pfx, sfx;

            if (pos >= raw_len)
                goto done;
            d = sec[pos++];
            if (d == 0xFFu) {
                if (raw_len - pos < 2u)
                    goto done;
                pfx = sec[pos++];
                sfx = sec[pos++];
            } else {
                pfx = d >> 4;
                sfx = d & 15u;
            }
            wn = pfx + sfx;
            if (pfx > prev_wn || wn == 0 || wn > 255u || sfx > raw_len - pos)
                goto done;
            if (pfx > 0)
                memcpy(cur_w, prev_w, pfx);
            if (sfx > 0) {
                memcpy(cur_w + pfx, sec + pos, sfx);
                pos += sfx;
            }
        }
        {
            uint32_t lim = prev_wn < wn ? prev_wn : wn;

            while (clcp < lim && prev_w[clcp] == cur_w[clcp])
                clcp++;
            fb_put(&wfc, (uint8_t)clcp);
            fb_put(&wfc, (uint8_t)(wn - clcp));
            fb_put_bytes(&wfc, cur_w + clcp, wn - clcp);
        }
        if (packed) {
            if (!(w & 15u)) {
                if (packed->len > UINT32_MAX)
                    goto done;
                dcf_wr32(packed->data + 32u + 4u * (w >> 4), (uint32_t)packed->len);
                last.n = 0;
            }
            fb_put_bytes(packed, sec + start, pos - start);
        }
        memcpy(prev_w, cur_w, wn);
        prev_wn = wn;

        for (;;) {
            uint8_t eb;
            uint32_t pn, tag = 0, plcp = 0, plim;
            bool more, has_tag;

            if (pos >= raw_len)
                goto done;
            eb = sec[pos++];
            more = (eb & 0x80u) != 0;
            has_tag = (eb & 0x40u) != 0;
            if ((eb & 0x3Fu) == 63u) {
                if (raw_len - pos < 2u)
                    goto done;
                pn = dcf_rd16(sec + pos);
                pos += 2u;
            } else {
                pn = (uint32_t)(eb & 0x3Fu) + 1u;
            }
            if (has_tag) {
                if (raw_len - pos < 2u)
                    goto done;
                tag = dcf_rd16(sec + pos);
                pos += 2u;
            }
            if (pn == 0 || pn > 1023u || pn > raw_len - pos)
                goto done;
            if (packed) {
                uint8_t entry[3 + CLARUS_LX_PHONES];
                unsigned bytes = clarus_prefix_entry(&last, sec + pos, pn, more, entry, sizeof entry);
                if (tag || !bytes)
                    goto done;
                fb_put_bytes(packed, entry, bytes);
            }
            fb_put_uleb(&tags, tag);
            plim = prev_pn < pn ? prev_pn : pn;
            if (plim > 255u)
                plim = 255u;
            while (plcp < plim && prev_p[plcp] == sec[pos + plcp])
                plcp++;
            fb_put(&pfc, (uint8_t)plcp);
            fb_put_uleb(&pfc, pn - plcp);
            fb_put_bytes(&pfc, sec + pos + plcp, pn - plcp);
            memcpy(prev_p, sec + pos, pn);
            prev_pn = pn;
            pos += pn;
            nv++;
            seen_ent++;
            if (!more)
                break;
            if (nv == 255u)
                goto done;
        }
        fb_put(&nvar, (uint8_t)nv);
    }
    if (pos != raw_len || seen_ent != nentry)
        goto done;

    fb_put_bytes(out, sec, 32u);
    fb_put32(out, (uint32_t)wfc.len);
    fb_put32(out, (uint32_t)tags.len);
    fb_put32(out, (uint32_t)pfc.len);
    fb_put_bytes(out, wfc.data, wfc.len);
    fb_put_bytes(out, nvar.data, nvar.len);
    fb_put_bytes(out, tags.data, tags.len);
    fb_put_bytes(out, pfc.data, pfc.len);
    ok = true;

done:
    free(wfc.data);
    free(nvar.data);
    free(tags.data);
    free(pfc.data);
    return ok;
}

/* ---- Pronunciation rules between sibling lexicons -------------------------------------------- */

/* Both inputs are the LEX_V2 streams produced above. Walk the two sorted
   word lists in order, pairing variants of a word in their original order. */
typedef struct lex_cursor {
    clarus_lex_pron pron;
    const uint8_t *words, *counts;
    uint32_t remaining, variants;
    uint8_t word[256];
    unsigned len;
    size_t start;
} lex_cursor;

static void lex_begin(lex_cursor *c, const uint8_t *src)
{
    memset(c, 0, sizeof *c);
    c->remaining = dcf_rd32(src + 12);
    c->words = src + 44;
    c->counts = c->words + dcf_rd32(src + 32);
    c->pron.src = c->counts + c->remaining + dcf_rd32(src + 36);
    c->pron.size = dcf_rd32(src + 40);
}

static bool lex_advance(lex_cursor *c)
{
    if (!c->variants) {
        if (!c->remaining)
            return false;
        unsigned prefix = c->words[0], suffix = c->words[1];

        memcpy(c->word + prefix, c->words + 2, suffix);
        c->len = prefix + suffix;
        c->words += 2 + suffix;
        c->variants = *c->counts++;
        c->remaining--;
    }
    c->variants--;
    c->start = c->pron.pos;
    return clarus_lex_read(&c->pron);
}

static int lex_compare(const lex_cursor *a, const lex_cursor *b)
{
    int cmp = memcmp(a->word, b->word, a->len < b->len ? a->len : b->len);

    return cmp ? cmp : (int)a->len - (int)b->len;
}

/* Short edits replace one occurrence of a string. For insertions,
   include a neighbouring character to anchor the match. */
static int rule_text(const void *pa, const void *pb)
{
    const lex_rule *a = pa, *b = pb;

    if (a->cut != b->cut)
        return a->cut - b->cut;
    if (a->add != b->add)
        return a->add - b->add;
    return memcmp(a->text, b->text, a->cut + a->add);
}

static int rule_frequency(const void *pa, const void *pb)
{
    const lex_rule *a = pa, *b = pb;

    if (a->uses != b->uses)
        return a->uses > b->uses ? -1 : 1;
    return rule_text(a, b);
}

static unsigned lex_difference(const clarus_lex_pron *a, const clarus_lex_pron *b, lex_rule *r, bool dialect)
{
    unsigned first = 0, cut = a->len, add = b->len;

    while (first < cut && first < add && a->value[first] == b->value[first])
        first++;
    if (first == cut && first == add)
        return LEX_COPY;
    while (first < cut && first < add && a->value[cut - 1] == b->value[add - 1]) {
        cut--;
        add--;
    }
    if (first == cut) {
        if (first) {
            first--;
        } else {
            cut++;
            add++;
        }
    }
    cut -= first;
    add -= first;
    if (cut > LEX_EDIT_LIMIT || add > LEX_EDIT_LIMIT)
        return LEX_LITERAL;
    unsigned op = LEX_RULE;
    for (unsigned i = 0; i < first; i++) {
        if (memcmp(a->value + i, a->value + first, cut))
            continue;
        if (!dialect)
            return LEX_LITERAL;
        for (unsigned j = first + 1; j + cut <= a->len; j++)
            if (!memcmp(a->value + j, a->value + first, cut))
                return LEX_LITERAL;
        op += LEX_LAST;
        break;
    }
    r->cut = (uint8_t)cut;
    r->add = (uint8_t)add;
    memcpy(r->text, a->value + first, cut);
    memcpy(r->text + cut, b->value + first, add);
    return op;
}

static unsigned lex_shared(const clarus_lex_pron *a, const clarus_lex_pron *b)
{
    unsigned n = 0;
    while (n < a->len && n < b->len && a->value[n] == b->value[n])
        n++;
    return n;
}

/* Try the single exact change first. Longer sequences must increase
   the matching prefix at every step. This search is host-only and
   bounded to three edits. The loader just applies the recorded ones. */
static unsigned lex_corrections(const clarus_lex_pron *a, const clarus_lex_pron *b,
                                const lex_rule *rules, unsigned count, uint8_t *ops,
                                unsigned limit, bool dialect)
{
    lex_rule edit = { 0 };
    unsigned op = lex_difference(a, b, &edit, dialect);
    if (op == LEX_COPY) {
        ops[0] = LEX_COPY;
        return 1;
    }
    if (op >= LEX_RULE) {
        for (unsigned i = 0; i < count; i++) {
            if (op + i < LEX_MORE && rule_text(rules + i, &edit) == 0) {
                ops[0] = (uint8_t)(op + i);
                return 1;
            }
        }
    }
    if (limit == 1)
        return 0;

    unsigned shared = lex_shared(a, b);
    for (unsigned i = 0; i < count; i++) {
        const lex_rule *r = rules + i;
        for (unsigned end = 0; end < 2; end++) {
            unsigned code = LEX_RULE + i + end * LEX_LAST;
            if (code >= LEX_MORE)
                break;
            clarus_lex_pron trial;
            memcpy(trial.value, a->value, a->len);
            trial.len = clarus_lex_replace(trial.value, a->len, r->text, r->cut, r->add, end != 0);
            unsigned matched = lex_shared(&trial, b);
            if (matched <= shared)
                continue;
            if (matched == trial.len && matched == b->len) {
                ops[0] = (uint8_t)code;
                return 1;
            }
            unsigned n = lex_corrections(&trial, b, rules, count, ops + 1, limit - 1, dialect);
            if (n) {
                ops[0] = (uint8_t)(code | LEX_MORE);
                return n + 1;
            }
        }
    }
    return 0;
}

/* First collect edits, then emit the selected rules and literal exceptions. */
static size_t lex_align(const uint8_t *base, const uint8_t *src, lex_rule *rules, size_t count,
                        bool dialect, fbuf *out, fbuf *literals, rule_summary *stats)
{
    lex_cursor a, b;
    size_t used = 0;

    lex_begin(&a, base);
    lex_begin(&b, src);
    bool have = lex_advance(&a);

    while (lex_advance(&b)) {
        uint8_t ops[LEX_CHAIN_MAX] = { LEX_INSERT };
        unsigned n = 1;
        while (have && lex_compare(&a, &b) < 0) {
            if (out)
                fb_put(out, LEX_SKIP);
            have = lex_advance(&a);
        }
        if (have && lex_compare(&a, &b) == 0) {
            clarus_lex_pron predicted;
            const clarus_lex_pron *from = &a.pron;
            if (dialect) {
                predicted.len = clarus_nonrhotic(a.pron.value, a.pron.len, predicted.value);
                from = &predicted;
            }
            if (!out) {
                lex_rule edit = { 0 };
                if (from->len && lex_difference(from, &b.pron, &edit, dialect) >= LEX_RULE)
                    rules[used++] = edit;
            } else {
                n = from->len ? lex_corrections(from, &b.pron, rules, (unsigned)count, ops,
                                                dialect ? LEX_CHAIN_MAX : 1, dialect) : 0;
                if (!n) {
                    ops[0] = LEX_LITERAL;
                    n = 1;
                }
            }
            have = lex_advance(&a);
        }
        if (!out)
            continue;
        fb_put_bytes(out, ops, n);
        if (ops[0] == LEX_INSERT || ops[0] == LEX_LITERAL) {
            fb_put_bytes(literals, b.pron.src + b.start, b.pron.pos - b.start);
            continue;
        }
        used++;
        if (ops[0] != LEX_COPY) {
            stats->rewrites++;
            for (unsigned i = 0; i < n; i++) {
                unsigned index = (ops[i] & ~LEX_MORE) - LEX_RULE;
                if (index >= LEX_LAST)
                    rules[index - LEX_LAST].last++;
                else
                    rules[index].uses++;
            }
        }
    }
    return used;
}

static bool encode_lex_rules(const uint8_t *base, const fbuf *lex, fbuf *out, rule_summary *stats, bool dialect)
{
    const uint8_t *src = lex->data;
    uint32_t n = dcf_rd32(src + 16), size = dcf_rd32(src + 40);
    size_t nr = 0;

    if (n < 256 || (uint64_t)n * sizeof(lex_rule) > SIZE_MAX)
        return false;
    lex_rule *rules = dc_grow(NULL, (size_t)n * sizeof *rules);
    size_t edits = lex_align(base, src, rules, 0, dialect, NULL, NULL, NULL);

    qsort(rules, edits, sizeof *rules, rule_text);
    for (size_t i = 0; i < edits; i++) {
        if (!nr || rule_text(&rules[nr - 1], &rules[i]) != 0)
            rules[nr++] = rules[i];
        rules[nr - 1].uses++;
    }
    qsort(rules, nr, sizeof *rules, rule_frequency);
    if (nr > LEX_RULE_LIMIT)
        nr = LEX_RULE_LIMIT;
    while (nr && rules[nr - 1].uses < 8)
        nr--;

    /* Spelling, variant counts and tags are independent of these rules. */
    size_t header = lex->len - size;
    fb_put_bytes(out, src, header);
    fb_put(out, (uint8_t)(nr | (dialect ? LEX_NONRHOTIC : 0)));
    for (size_t i = 0; i < nr; i++) {
        rules[i].uses = 0;
        fb_put(out, rules[i].cut);
        fb_put(out, rules[i].add);
        fb_put_bytes(out, rules[i].text, rules[i].cut + rules[i].add);
    }
    fbuf literals = { 0 };
    size_t start = out->len;
    if (dialect)
        fb_put32(out, 0);
    size_t hits = lex_align(base, src, rules, nr, dialect, out, dialect ? &literals : out, stats);
    if (dialect) {
        dcf_wr32(out->data + start, (uint32_t)(out->len - start - 4));
        fb_put_bytes(out, literals.data, literals.len);
        free(literals.data);
    }
    stats->nonrhotic = dialect;
    stats->hits = hits;
    stats->nrule = nr;
    memcpy(stats->edit, rules, nr * sizeof *rules);
    free(rules);
    if (hits < n / 2 || out->len - header >= size / 2)
        return false;
    size_t len = out->len - header;
    for (unsigned i = 0; i < 4; i++)
        out->data[40 + i] = (uint8_t)(len >> (8u * i));
    return true;
}

/* Fold an optional syllable marker and its following phone together.
   The dictionary remains byte data. An unfamiliar spelling of stress,
   an out-of-range phone or a long pronunciation keeps the V2 stream. */
static bool short_pronunciations(clarus_lex_pron *p, fbuf *out)
{
    uint8_t prev[255], cur[255];
    unsigned last = 0;
    while (p->pos < p->size) {
        if (!clarus_lex_read(p))
            return false;
        unsigned n = clarus_pack_phones(p->value, p->len, cur, sizeof cur), prefix = 0;
        if (!n)
            return false;
        while (prefix < n && prefix < last && cur[prefix] == prev[prefix])
            prefix++;
        unsigned suffix = n - prefix;
        if (prefix < 16 && suffix < 16 && (prefix != 15 || suffix != 15)) {
            fb_put(out, (uint8_t)((prefix << 4) | suffix));
        } else {
            fb_put(out, 255);
            fb_put(out, (uint8_t)prefix);
            fb_put(out, (uint8_t)suffix);
        }
        fb_put_bytes(out, cur + prefix, suffix);
        memcpy(prev, cur, n);
        last = n;
    }
    return true;
}

/* The already verified V2 word stream has one prefix and suffix
   length per spelling. For ASCII suffixes a high bit marks the next
   word, leaving room for the previous suffix length and variant count.
   Sibling edit scripts continue to operate on unpacked phones. */
static bool short_lexicon(const fbuf *lex, bool rules, fbuf *out)
{
    lex_cursor c;
    lex_begin(&c, lex->data);
    if (c.remaining < 256)
        return false;
    for (const uint8_t *p = c.counts + c.remaining; p < c.pron.src; p++)
        if (*p)
            return false;
    fb_put_bytes(out, lex->data, 32);
    fb_put32(out, 0);
    fb_put32(out, 0);
    fb_put32(out, 0);
    unsigned last = 0;
    for (unsigned i = 0; i < c.remaining; i++) {
        unsigned prefix = c.words[0], suffix = c.words[1], count = c.counts[i];
        if (last - prefix >= 32 || count > 4)
            return false;
        fb_put(out, (uint8_t)(128u | ((count - 1) << 5) | (last - prefix)));
        for (unsigned j = 0; j < suffix; j++) {
            if (c.words[2 + j] >= 128)
                return false;
            fb_put(out, c.words[2 + j]);
        }
        c.words += 2 + suffix;
        last = prefix + suffix;
    }
    size_t words = out->len - 44;
    if (rules)
        fb_put_bytes(out, c.pron.src, c.pron.size);
    else if (!short_pronunciations(&c.pron, out))
        return false;
    if (out->len >= lex->len)
        return false;
    dcf_wr32(out->data + 32, (uint32_t)words);
    dcf_wr32(out->data + 40, (uint32_t)(out->len - 44 - words));
    return true;
}

/* ---- English spelling and sound alignment ----------------------------------------------------- */

typedef struct letter_choice {
    letter_part part;
    uint32_t count;
} letter_choice;

typedef struct letter_row {
    letter_choice *choices;
    unsigned n;
} letter_row;

typedef struct letter_output {
    clarus_letter_stream *stream;
    fbuf keep, ranks, extra;
    uint32_t readings, symbols, literals;
} letter_output;

static int letter_choice_order(const void *pa, const void *pb)
{
    const letter_choice *a = pa, *b = pb;
    if (a->count != b->count)
        return a->count > b->count ? -1 : 1;
    return memcmp(&a->part, &b->part, sizeof a->part);
}

static void letter_code(fbuf *codes, uint32_t pos, unsigned code, fbuf *extra)
{
    if (code >= LX_ESCAPE) {
        fb_put(extra, (uint8_t)code);
        code = LX_ESCAPE;
    }
    if (pos & 1u)
        codes->data[codes->len - 1] |= (uint8_t)(code << 4);
    else
        fb_put(codes, (uint8_t)code);
}

/* Count exact readings by context, then emit the position of each
   reading in its list. Only a shared spelling with an identical
   alignment can reuse a previous sound, including its stress. */
static bool letter_pass(const uint8_t *lex, letter_row *rows, letter_output *out)
{
    letter_part prev[LX_GRAPHEMES], parts[LX_GRAPHEMES];
    lex_cursor c;
    bool aligned = false;
    lex_begin(&c, lex);
    for (uint32_t j = 0; j < dcf_rd32(lex + 16); j++) {
        unsigned shared = c.variants ? c.len : c.words[0];
        if (!lex_advance(&c) || c.len > LX_GRAPHEMES)
            return false;
        for (unsigned i = 0; i < c.len; i++)
            if (clarus_letter(c.word[i]) >= LX_LETTERS)
                return false;
        uint8_t phone[CLARUS_LX_PHONES];
        unsigned n = clarus_pack_phones(c.pron.value, c.pron.len, phone, sizeof phone);
        if (!n)
            return false;
        if (!align_phones(c.word, c.len, phone, n, parts)) {
            if (out) {
                if (out->stream)
                    clarus_letter_drop(out->stream, c.word, c.len, shared, LX_LITERAL);
                letter_code(&out->keep, out->readings++, LX_LITERAL, &out->extra);
                fb_put(&out->extra, (uint8_t)n);
                fb_put_bytes(&out->extra, phone, n);
                out->literals++;
            }
            aligned = false;
            continue;
        }

        unsigned keep = 0;
        while (aligned && keep < shared && !memcmp(parts + keep, prev + keep, sizeof *parts))
            keep++;
        unsigned used = 0;
        if (out) {
            letter_code(&out->keep, out->readings++, shared - keep, &out->extra);
            if (out->stream) {
                clarus_letter_drop(out->stream, c.word, c.len, shared, shared - keep);
                for (unsigned i = 0; i < keep; i++)
                    used += parts[i].n;
            }
        }
        for (unsigned i = keep; i < c.len; i++) {
            unsigned group = clarus_letter_group(c.word, c.len, i);
            if (group >= LX_CONTEXTS)
                return false;
            letter_row *row = &rows[group];
            unsigned rank = 0;
            while (rank < row->n && memcmp(&row->choices[rank].part, &parts[i], sizeof *parts))
                rank++;
            if (out) {
                if (rank == row->n || out->symbols == UINT32_MAX)
                    return false;
                if (out->stream) {
                    clarus_letter_rank(out->stream, c.word, c.len, i, group, phone, used, row->n, rank);
                    used += parts[i].n;
                }
                letter_code(&out->ranks, out->symbols++, rank, &out->extra);
            } else {
                if (rank == row->n) {
                    if (rank >= 255)
                        return false;
                    row->n++;
                    row->choices = dc_grow(row->choices, row->n * sizeof *row->choices);
                    row->choices[rank] = (letter_choice){ parts[i], 0 };
                }
                row->choices[rank].count++;
            }
        }
        memcpy(prev, parts, sizeof *prev * c.len);
        aligned = true;
    }
    return true;
}

static bool encode_letters(const fbuf *lex, const fbuf *compact, fbuf *out, uint32_t *literals)
{
    if (dcf_rd32(lex->data + 4) != CLARUS_LX_PREFIX_VERSION)
        return false;
    letter_row *rows = calloc(LX_CONTEXTS, sizeof *rows);
    if (!rows)
        return false;
    letter_output codes = { 0 };
    bool ok = false;
    if (!letter_pass(lex->data, rows, NULL))
        goto done;
    unsigned total = 0;
    for (unsigned i = 0; i < LX_CONTEXTS; i++) {
        total += rows[i].n;
        if (rows[i].n > 1)
            qsort(rows[i].choices, rows[i].n, sizeof(letter_choice), letter_choice_order);
    }
    /* A bounded trial can fail without losing the nibble representation. */
    if (lex->len <= SIZE_MAX / 2)
        clarus_letter_open(&codes.stream, NULL, 2 * lex->len);
    if (total > UINT16_MAX || !letter_pass(lex->data, rows, &codes))
        goto done;

    size_t start = 44u + (size_t)dcf_rd32(compact->data + 32);
    fb_put_bytes(out, compact->data, start);
    fb_put32(out, codes.symbols);
    for (unsigned i = 0; i < LX_CONTEXTS; i++)
        fb_put(out, (uint8_t)rows[i].n);
    for (unsigned i = 0; i < LX_CONTEXTS; i++) {
        for (unsigned j = 0; j < rows[i].n; j++) {
            const letter_part *p = &rows[i].choices[j].part;
            fb_put(out, p->n);
            fb_put_bytes(out, p->phone, 2);
        }
    }
    size_t tail = out->len;
    fb_put_bytes(out, codes.keep.data, codes.keep.len);
    fb_put_bytes(out, codes.ranks.data, codes.ranks.len);
    if (codes.stream) {
        size_t bytes = out->len - tail;
        uint8_t *trial = malloc(bytes);
        size_t n = trial ? clarus_letter_flush(codes.stream, trial, bytes) : 0;
        if (n && n < bytes && stored_size(trial, n) < stored_size(out->data + tail, bytes)) {
            memmove(out->data + start + n, out->data + start, tail - start);
            memcpy(out->data + start, trial, n);
            dcf_wr32(out->data + 36, (uint32_t)n);
            out->len = tail + n;
            start += n;
        }
        free(trial);
    }
    fb_put_bytes(out, codes.extra.data, codes.extra.len);
    if (out->len >= compact->len)
        goto done;
    dcf_wr32(out->data + 40, (uint32_t)(out->len - start));
    *literals = codes.literals;
    ok = true;

done:
    for (unsigned i = 0; i < LX_CONTEXTS; i++)
        free(rows[i].choices);
    free(rows);
    clarus_letter_close(codes.stream);
    free(codes.keep.data);
    free(codes.ranks.data);
    free(codes.extra.data);
    return ok;
}

/* The first ten matrices of some version 3 spelling sections have
   signed six-bit weights. The transition matrix has a wider range.
   Leave it, the scales, the biases and the vocabulary in LZMA. */
static bool encode_weights(const uint8_t *sec, uint32_t len, fbuf *prefix, fbuf *streams)
{
    uint32_t begin = dcf_rd32(sec + 36), trans = sec[13] * (sec[13] + 1u);
    if (dcf_rd32(sec + 4) != 3 || begin < 64 || begin > len ||
        dcf_rd32(sec + 48) != len - begin || trans > len - begin)
        return false;
    uint32_t n = len - begin - trans;
    if (n < 32768u)
        return false;
    uint32_t count[WEIGHT_SYMBOLS] = { 0 }, used = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t symbol = (uint8_t)(sec[begin + i] + 32u);
        if (symbol >= WEIGHT_SYMBOLS)
            return false;
        if (count[symbol]++ == 0)
            used++;
    }

    /* Give each observed value one slot and divide the remaining
       slots proportionally. Rounding cumulative counts preserves the
       total without a second adjustment pass. */
    uint16_t start[WEIGHT_SYMBOLS + 1] = { 0 };
    uint32_t observed = 0, sum = 0;
    for (unsigned i = 0; i < WEIGHT_SYMBOLS; i++) {
        observed += count[i] != 0;
        sum += count[i];
        start[i + 1] = (uint16_t)(observed +
            ((uint64_t)sum * (WEIGHT_SCALE - used) + n / 2u) / n);
    }
    fb_reserve(streams, n);
    uint8_t *bytes = streams->data + streams->len;
    uint32_t pos = n, state = WEIGHT_BASE;
    for (uint32_t i = n; i-- > 0;) {
        uint8_t symbol = (uint8_t)(sec[begin + i] + 32u);
        uint32_t lo = start[symbol], freq = start[symbol + 1] - lo;
        while (state >= freq * (WEIGHT_BASE / WEIGHT_SCALE * 256u)) {
            if (pos <= 4u)
                return false;
            bytes[--pos] = (uint8_t)state;
            state >>= 8;
        }
        state = (state / freq) * WEIGHT_SCALE + state % freq + lo;
    }
    if (pos <= 8u + WEIGHT_LIMIT_BYTES)
        return false;
    fb_put32(prefix, n - pos + 4u);
    fb_put32(prefix, begin);
    for (unsigned i = 1; i < WEIGHT_SYMBOLS; i++)
        fb_put16(prefix, start[i]);
    fb_put_bytes(prefix, sec, begin);
    fb_put_bytes(prefix, sec + begin + n, trans);
    fb_put32(streams, state);
    memmove(bytes + 4, bytes + pos, n - pos);
    streams->len += n - pos;
    return true;
}

/* ---- CF01 chunk encoder ---------------------------------------------------------------------- */

static bool verify_section_codec(uint8_t codec, const uint8_t *sec, uint32_t slen,
                                 const uint8_t *enc, size_t enc_len,
                                 const uint8_t *tree, size_t tree_len,
                                 const uint8_t *base, size_t base_len)
{
    size_t prefix = base ? ((size_t)dcf_rd32(base + 8) + 7u) & ~(size_t)7u : 0;
    size_t padded = ((size_t)slen + 7u) & ~(size_t)7u;
    fbuf one = { 0 };
    uint8_t *check;
    bool ok;

    fb_put_bytes(&one, (const uint8_t *)CLARUS_PK_FILT_MAGIC, 4u);
    fb_put32(&one, base ? 2u : 1u);
    if (base) {
        fb_put(&one, CLARUS_PK_CODEC_LEX_V2);
        fb_put32(&one, dcf_rd32(base + 8));
        fb_put32(&one, (uint32_t)base_len);
    }
    fb_put(&one, codec);
    fb_put32(&one, slen);
    fb_put32(&one, (uint32_t)enc_len);
    fb_put_bytes(&one, base, base_len);
    fb_put_bytes(&one, enc, enc_len);
    check = dc_grow(NULL, prefix + padded);
    ok = clarus_pk_unfilter_split(one.data, one.len, tree, tree_len, check, prefix + padded) == CLARUS_E_OK &&
         memcmp(check + prefix, sec, slen) == 0;
    free(check);
    free(one.data);
    return ok;
}

/* Keep short, untagged pronunciations compressed after loading.
   Check the original section first. Only the version and size change
   in the filtered input, so either locale can still use the same
   operations to copy and rewrite its sibling's pronunciations. */
uint8_t *dc_compact_lexicon(const uint8_t *data, uint32_t *bytes,
                             uint8_t **encoded, size_t *encoded_size)
{
    fbuf filtered = { 0 }, packed = { 0 };
    if (!encode_lex_v2(data, *bytes, &filtered, &packed) || packed.len >= *bytes ||
        !verify_section_codec(CLARUS_PK_CODEC_LEX_V2, data, *bytes, filtered.data,
                              filtered.len, NULL, 0, NULL, 0))
        goto fail;
    uint32_t size = (uint32_t)packed.len;
    packed.data[4] = CLARUS_LX_PREFIX_VERSION;
    dcf_wr32(packed.data + 8, size);
    memcpy(filtered.data, packed.data, 32);
    if (!verify_section_codec(CLARUS_PK_CODEC_LEX_V2, packed.data, size, filtered.data,
                              filtered.len, NULL, 0, NULL, 0))
        goto fail;
    *encoded = filtered.data;
    *encoded_size = filtered.len;
    *bytes = size;
    return packed.data;

fail:
    free(filtered.data);
    free(packed.data);
    return NULL;
}

/* Value columns stay byte-identical when a key column shrinks.
   The pool offset in BLOCKED columns is a length, not an address. */
static bool move_values(clarus_pk_col *cols, unsigned count, size_t rest, uint32_t saved)
{
    for (unsigned i = 1; i < count; i++) {
        clarus_pk_col *col = cols + i;
        if (col->data_off < rest)
            return false;
        col->data_off -= saved;
        if (col->mode == CLARUS_PK_COL_FIXED)
            continue;
        if (col->index_off < rest)
            return false;
        col->index_off -= saved;
        if (col->mode == CLARUS_PK_COL_DICT && col->pool_off >= rest)
            col->pool_off -= saved;
        else if (col->mode != CLARUS_PK_COL_ANALYSES && col->mode != CLARUS_PK_COL_BLOCKED)
            return false;
    }
    return true;
}

/* The Han character and legacy encoding tables are dense enough to
   index by the number of earlier set bits. Verify every original key
   against the runtime lookup before accepting the new representation. */
uint8_t *dc_compact_hex(const uint8_t *data, uint32_t *bytes)
{
    const clarus_pk_table *t = (const clarus_pk_table *)data;
    if (*bytes < sizeof *t || t->cells != CLARUS_PK_TABLE_V2 || t->pool != sizeof *t ||
        t->ncol < 2 || t->ncol > (*bytes - t->pool) / sizeof(clarus_pk_col) ||
        !t->nrow || t->nrow > UINT16_MAX)
        return NULL;
    const clarus_pk_col *key = (const clarus_pk_col *)(data + t->pool);
    uint32_t header = (uint32_t)(t->pool + t->ncol * sizeof *key);
    unsigned width = key->nuniq;
    if (key->mode != CLARUS_PK_COL_FIXED || key->data_off != header ||
        (width != 4 && width != 5) || width * t->nrow > *bytes - header)
        return NULL;
    uint32_t rest = header + width * t->nrow;
    int high = clarus_hex_key(data + rest - width, width);
    if (high < 0)
        return NULL;
    unsigned groups = ((unsigned)high >> 5) + 1;
    if (6u * groups >= width * t->nrow)
        return NULL;
    uint32_t saved = width * t->nrow - 6u * groups;
    uint32_t size = *bytes - saved;
    uint8_t *out = calloc(1, size);
    if (!out)
        return NULL;
    memcpy(out, data, header);
    clarus_pk_col *cols = (clarus_pk_col *)(out + t->pool);
    cols[0].mode = CLARUS_PK_COL_HEX;
    cols[0].param = (uint8_t)width;
    cols[0].nuniq = (uint16_t)groups;
    cols[0].index_off = header;
    cols[0].data_off = header + 2u * groups;
    if (!move_values(cols, t->ncol, rest, saved))
        goto fail;
    memcpy(out + rest - saved, data + rest, *bytes - rest);
    uint8_t *masks = out + cols[0].data_off;
    int prev = -1;
    for (unsigned i = 0; i < t->nrow; i++) {
        int value = clarus_hex_key(data + header + width * i, width);
        if (value <= prev || value > high)
            goto fail;
        masks[value >> 3] |= (uint8_t)(1u << (value & 7));
        prev = value;
    }
    unsigned rank = 0;
    for (unsigned i = 0; i < groups; i++) {
        out[header + 2 * i] = (uint8_t)rank;
        out[header + 2 * i + 1] = (uint8_t)(rank >> 8);
        rank += clarus_count_ones(dcf_rd32(masks + 4 * i));
    }
    for (unsigned i = 0; i < t->nrow; i++)
        if (clarus_pk_table_find((const clarus_pk_table *)out, size, data + header + width * i, width) != (int)i)
            goto fail;
    *bytes = size;
    return out;

fail:
    free(out);
    return NULL;
}

/* Each block begins with a complete key. Subsequent keys retain a
   prefix of the previous spelling. Big-endian BMP values keep UTF-8
   sort order and need two bytes per remaining character. */
static uint8_t *compact_keys(const uint8_t *data, uint32_t *bytes)
{
    const clarus_pk_table *t = (const clarus_pk_table *)data;
    if (*bytes < sizeof *t || t->cells != CLARUS_PK_TABLE_V2 || t->pool != sizeof *t ||
        t->ncol < 2 || t->ncol > 3 || !t->nrow)
        return NULL;
    size_t header = sizeof *t + t->ncol * sizeof(clarus_pk_col);
    if (*bytes < header)
        return NULL;
    const clarus_pk_col *c = (const clarus_pk_col *)(data + t->pool);
    if (c->mode != CLARUS_PK_COL_BLOCKED || c->param > 6 || c->index_off != header ||
        c->data_off != header + 4ull * (((t->nrow - 1) >> c->param) + 1) ||
        c->data_off > *bytes || c->pool_off > *bytes - c->data_off)
        return NULL;
    size_t rest = (size_t)c->data_off + c->pool_off;
    const uint8_t *stream = data + c->data_off;
    uint16_t prev[SORTED_MAX];
    unsigned last = 0;
    fbuf out = { 0 };
    size_t pos = 0;

    fb_put_bytes(&out, data, c->data_off);
    for (uint32_t r = 0; r < t->nrow; r++) {
        uint32_t len;
        bool first = !(r & ((1u << c->param) - 1u));
        if (first) {
            uint32_t off = (uint32_t)(out.len - c->data_off);
            size_t index = c->index_off + (size_t)(r >> c->param) * 4u;
            if (dcf_rd32(data + index) != pos)
                goto fail;
            memcpy(out.data + index, &off, sizeof off);
        }
        if (!dcf_rd_uleb(stream, c->pool_off, &pos, &len) || !len || len > c->pool_off - pos)
            goto fail;
        size_t end = pos + len;
        unsigned n = 0, keep = 0;
        while (pos < end) {
            uint32_t cp;
            pos += clarus_utf8_next(stream + pos, end - pos, &cp);
            if (cp > UINT16_MAX || cp == 0xfffd || n >= SORTED_MAX)
                goto fail;
            if (n == keep && n < last) {
                if (cp < prev[n])
                    goto fail;
                if (cp == prev[n])
                    keep++;
            }
            prev[n++] = (uint16_t)cp;
        }
        if (keep == n)
            goto fail;
        if (first)
            keep = 0;
        if (first || n < 16) {
            fb_put(&out, (uint8_t)((keep << 4) | n));
        } else {
            fb_put(&out, 255);
            fb_put(&out, (uint8_t)keep);
            fb_put(&out, (uint8_t)n);
        }
        for (unsigned j = keep; j < n; j++) {
            fb_put(&out, (uint8_t)(prev[j] >> 8));
            fb_put(&out, (uint8_t)prev[j]);
        }
        last = n;
        if (out.len >= rest)
            goto fail;
    }
    if (pos != c->pool_off)
        goto fail;
    uint32_t saved = (uint32_t)(rest - out.len);
    clarus_pk_col *cols = (clarus_pk_col *)(out.data + t->pool);
    cols[0].mode = CLARUS_PK_COL_FRONT;
    cols[0].pool_off -= saved;
    if (!move_values(cols, t->ncol, rest, saved))
        goto fail;
    fb_put_bytes(&out, data + rest, *bytes - rest);
    *bytes = (uint32_t)out.len;
    return out.data;

fail:
    free(out.data);
    return NULL;
}

/* Work from the author's UTF-8 spellings and the independently
   compiled readings. The runtime decoder gets only compressed keys. */
typedef struct kana_input {
    const uint8_t *next;
    size_t left;
    uint16_t word[SORTED_MAX];
    unsigned count;
} kana_input;

static bool kana_begin(kana_input *in, const clarus_pk_table *source, size_t source_size,
                       const clarus_pk_table *table, size_t size, uint32_t r)
{
    size_t bytes;
    const uint8_t *key = clarus_pk_table_cell(source, source_size, r, 0, &bytes);
    in->next = clarus_pk_table_cell(table, size, r, 1, &in->left);
    if (!key || !in->next)
        return false;
    in->count = 0;
    for (size_t p = 0; p < bytes;) {
        uint32_t cp;
        p += clarus_utf8_next(key + p, bytes - p, &cp);
        if (in->count == SORTED_MAX || !cp || cp > UINT16_MAX)
            return false;
        in->word[in->count++] = (uint16_t)cp;
    }
    return in->count != 0;
}

static const uint8_t *kana_next(kana_input *in, unsigned *n)
{
    if (in->left < CLARUS_PK_ANALYSIS)
        return NULL;
    *n = dcf_rd16(in->next) >> CLARUS_PK_CLASS_BITS;
    if (*n > 31 || *n > in->left - CLARUS_PK_ANALYSIS)
        return NULL;
    const uint8_t *s = in->next + CLARUS_PK_ANALYSIS;
    for (unsigned j = 0; j < *n; j++)
        if (s[j] < 32 || s[j] >= 128)
            return NULL;
    in->next = s + *n;
    in->left -= *n + CLARUS_PK_ANALYSIS;
    return s;
}

static bool encode_kana(const clarus_pk_table *source, size_t source_size,
                        const clarus_pk_table *table, size_t size, fbuf *out)
{
    clarus_kana_pairs *recent = calloc(KANA_BUCKETS, sizeof *recent);
    const uint8_t *prev = NULL;
    unsigned last = 0;
    bool ok = false;

    if (!recent)
        return false;
    for (uint32_t r = 0; r < table->nrow; r++) {
        kana_input in;
        if (!kana_begin(&in, source, source_size, table, size, r))
            goto done;
        const uint16_t *word = in.word;
        unsigned count = in.count, suffix = 0;
        while (suffix < count && clarus_field_kana(word[count - suffix - 1]))
            suffix++;
        while (in.left) {
            unsigned n;
            const uint8_t *s = kana_next(&in, &n);
            if (!s)
                goto done;
            if (!n) {
                fb_put(out, 255);
                continue;
            }

            /* Code 1 copies the complete kana ending. Otherwise give
               the exact number of matching final characters plus one. */
            unsigned copy = 0, keep = 0;
            while (copy < suffix && copy < n &&
                   clarus_field_kana(word[count - copy - 1]) == s[n - copy - 1])
                copy++;
            unsigned stem = n - copy;
            while (keep < stem && keep < last && s[keep] == prev[keep])
                keep++;
            unsigned ending = !copy ? 0 : copy == suffix ? 1 : copy + 1;
            unsigned head = 128 + 8 * keep + ending;
            if (ending >= 8 || head >= 254) {
                fb_put(out, 254);
                fb_put(out, (uint8_t)keep);
                fb_put(out, (uint8_t)ending);
            } else {
                fb_put(out, (uint8_t)head);
            }

            unsigned pair = KANA_RECENT;
            if (count > copy && stem >= 2) {
                uint16_t *list = recent[word[count - copy - 1] % KANA_BUCKETS];
                uint16_t value = clarus_kana_pair(s + stem - 2);
                if (stem >= keep + 2)
                    for (pair = 0; pair < KANA_RECENT && list[pair] != value; pair++)
                        ;
                clarus_remember_kana(list, value);
            }
            fb_put_bytes(out, s + keep, stem - keep - (pair < KANA_RECENT ? 2 : 0));
            if (pair < KANA_RECENT)
                fb_put(out, (uint8_t)pair);
            prev = s;
            last = n;
        }
    }
    ok = true;

done:
    free(recent);
    return ok;
}

typedef struct kana_output {
    clarus_kana_prior prior;
    fbuf heads, extra;
} kana_output;

/* One byte names a single changed position. Multiple changes share
   the same list of per-character indices as the general case. */
static void kana_emit(kana_output *out, const kana_book *book, const uint16_t *word, unsigned len,
                      const uint8_t *reading, unsigned n, const uint8_t *ends)
{
    uint8_t ranks[SORTED_MAX];
    if (!n) {
        fb_put(&out->heads, KANA_EMPTY);
        return;
    }
    if (!ends)
        goto literal;
    for (unsigned i = 0; i < len; i++) {
        const kana_row *r = book->rows + word[i];
        unsigned v = kana_find(r, reading + ends[i], ends[i + 1] - ends[i]);
        if (v == r->n || v >= KANA_OPTIONS)
            goto literal;
        ranks[i] = (uint8_t)v;
    }
    unsigned head = KANA_DEFAULT;
    for (unsigned i = 0; i < len; i++) {
        unsigned last = clarus_kana_previous(&out->prior, i, word[i]);
        unsigned rank = ranks[i];
        out->prior.rank[i] = (uint8_t)rank;
        unsigned choice = rank == last ? 0 : rank < last ? rank + 1 : rank;
        if (choice) {
            unsigned code = KANA_DEFAULT + i * 16 + choice;
            head = head == KANA_DEFAULT && code <= 255 ? code : KANA_LIST;
        }
        ranks[i] = (uint8_t)choice;
    }
    out->prior.length = len;
    fb_put(&out->heads, (uint8_t)head);
    if (head == KANA_LIST)
        fb_put_bytes(&out->extra, ranks, len);
    return;

literal:
    fb_put(&out->heads, KANA_LITERAL);
    fb_put(&out->extra, (uint8_t)n);
    fb_put_bytes(&out->extra, reading, n);
}

/* Both the raw spelling and all symbols in the reading come from
   the independently verified table. During collection only pointers
   into that immutable table need to be kept. */
static bool kana_pass(const clarus_pk_table *source, size_t source_size,
                      const clarus_pk_table *table, size_t size, const kana_book *basis,
                      kana_book *collect, kana_output *out)
{
    for (uint32_t r = 0; r < table->nrow; r++) {
        kana_input in;
        if (!kana_begin(&in, source, source_size, table, size, r))
            return false;
        uint16_t *word = in.word;
        unsigned count = in.count;
        for (unsigned i = 0; i < count; i++)
            word[i] = clarus_kana_key(word[i]);
        while (in.left) {
            unsigned n;
            const uint8_t *s = kana_next(&in, &n);
            if (!s)
                return false;
            if (!basis) {
                kana_seed(collect, word, count, s, n);
                continue;
            }
            uint8_t ends[SORTED_MAX + 1];
            bool partition = n && kana_partition(basis, word, count, s, n, ends);
            if (out) {
                kana_emit(out, collect, word, count, s, n, partition ? ends : NULL);
            } else if (partition) {
                for (unsigned j = 0; j < count; j++)
                    kana_record(collect->rows + word[j], s + ends[j], ends[j + 1] - ends[j]);
            }
        }
    }
    return true;
}

static bool encode_kana_parts(const clarus_pk_table *source, size_t source_size,
                              const clarus_pk_table *table, size_t size, fbuf *out)
{
    kana_book *basis = NULL, *book = NULL;
    kana_output codes = { 0 };
    bool ok = false;

    /* Seed the single-kanji readings, then refine the assignments
       once with the readings seen in compounds. */
    for (unsigned pass = 0; pass < 3; pass++) {
        kana_free(basis);
        basis = book;
        book = calloc(1, sizeof *book);
        if (!book || !kana_pass(source, source_size, table, size, basis, book, NULL))
            goto done;
        kana_order_book(book);
    }
    if (!kana_pass(source, source_size, table, size, basis, book, &codes))
        goto done;

    unsigned prev = 0, keys = 0;
    fb_put32(out, 0);
    for (unsigned i = 1; i < 65536; i++) {
        if (!book->rows[i].n)
            continue;
        if (++keys > KANA_KEYS)
            goto done;
        unsigned delta = i - prev;
        if (delta < 128) {
            fb_put(out, (uint8_t)delta);
        } else {
            fb_put(out, 128);
            fb_put16(out, (uint16_t)delta);
        }
        prev = i;
    }
    for (unsigned i = 1; i < 65536; i++) {
        kana_row *r = book->rows + i;
        if (r->n)
            fb_put(out, (uint8_t)(r->n < KANA_OPTIONS ? r->n : KANA_OPTIONS));
    }
    size_t start = out->len;
    for (unsigned i = 1; i < 65536; i++) {
        kana_row *r = book->rows + i;
        for (unsigned j = 0; j < r->n && j < KANA_OPTIONS; j++) {
            const kana_option *opt = &r->option[j];
            if (!opt->len) {
                fb_put(out, 128);
            } else {
                fb_put(out, (uint8_t)(128 + opt->text[0]));
                fb_put_bytes(out, opt->text + 1, opt->len - 1);
            }
        }
    }
    size_t bytes = out->len - start;
    if (!keys || bytes > UINT16_MAX)
        goto done;
    dcf_wr32(out->data, keys | ((uint32_t)bytes << 16));
    fb_put_bytes(out, codes.heads.data, codes.heads.len);
    fb_put_bytes(out, codes.extra.data, codes.extra.len);
    ok = true;

done:
    kana_free(basis);
    kana_free(book);
    free(codes.heads.data);
    free(codes.extra.data);
    return ok;
}

static void choose_kana(const uint8_t *source, size_t source_size, const uint8_t *small,
                        size_t size, fbuf *filtered, const dictionary_fields *field)
{
    const clarus_pk_table *table = (const clarus_pk_table *)small;
    const clarus_pk_col *col = (const clarus_pk_col *)(small + table->pool);
    fbuf kana = { 0 }, parts = { 0 }, trial = { 0 };
    const fbuf *best = NULL;
    unsigned mode = 0;

    if (!field->length || col[0].mode != CLARUS_PK_COL_FRONT ||
        col[1].mode != CLARUS_PK_COL_ANALYSES)
        return;
    size_t start = field->length + 4u;
    size_t n = dcf_rd32(filtered->data + field->length);
    size_t cost = stored_size(filtered->data + start, n);
    if (encode_kana((const clarus_pk_table *)source, source_size, table, size, &kana) && kana.len < n) {
        size_t stored = stored_size(kana.data, kana.len);
        if (stored < cost) {
            cost = stored;
            mode = FMODE_KANA_ENDING;
            best = &kana;
        }
    }
    if (encode_kana_parts((const clarus_pk_table *)source, source_size, table, size, &parts) &&
        parts.len < n && stored_size(parts.data, parts.len) < cost) {
        mode = FMODE_KANA_PARTS;
        best = &parts;
    }
    if (!best)
        goto done;
    fb_put_bytes(&trial, filtered->data, field->length);
    trial.data[field->mode] = (uint8_t)mode;
    fb_put32(&trial, (uint32_t)best->len);
    fb_put_bytes(&trial, best->data, best->len);
    fb_put_bytes(&trial, filtered->data + start + n, filtered->len - start - n);
    if (verify_section_codec(CLARUS_PK_CODEC_TABLE_V2, small, (uint32_t)size,
                             trial.data, trial.len, NULL, 0, NULL, 0)) {
        free(filtered->data);
        *filtered = trial;
        trial.data = NULL;
    }

done:
    free(trial.data);
    free(kana.data);
    free(parts.data);
}

struct analysis_entry {
    uint16_t group, id;
    uint16_t pair, change;
};

/* Prefer exact predictions, then short corrections. This is only
   a heuristic for choosing each pair. Measure the complete streams. */
static int correction_price(uint32_t code)
{
    int price = code ? 11 : 0;
    for (; code; code >>= 1)
        price++;
    return price;
}

static void choose_script_costs(const uint8_t *small, size_t size, fbuf *filtered,
                                const dictionary_fields *field, const struct analysis_entry *list,
                                const struct cost_item *items)
{
    const uint8_t *pairs = filtered->data + field->cost + 4;
    uint32_t old = dcf_rd32(pairs - 4);
    uint32_t n = field->entries;
    uint16_t *base = cost_modes(items, n, COST_BY_SCRIPT, 16);
    int32_t *saving = dc_grow(NULL, COST_PAIRS * sizeof *saving);
    fbuf costs = { 0 }, trial = { 0 };
    memset(saving, 0, COST_PAIRS * sizeof *saving);

    /* A common noun may have the same cost over many unrelated
       spellings. Inflections often share a change from the last form. */
    for (uint32_t i = 0; i < n; i++) {
        unsigned pair = list[i].pair;
        int step = list[i].change - (int)dcf_rd16(pairs + 2 * pair);
        int direct = items[i].value - base[items[i].slot];
        saving[pair] += correction_price(clm_zz_encode(clarus_wrap16(step))) -
                        correction_price(clm_zz_encode(clarus_wrap16(direct)));
    }
    for (unsigned j = 0; j < COST_PAIRS; j++)
        fb_put16(&costs, saving[j] > 0 ? COST_ABSOLUTE : (uint16_t)dcf_rd16(pairs + 2 * j));
    for (unsigned j = 0; j < COST_BY_SCRIPT; j++)
        fb_put16(&costs, base[j]);
    /* Direct costs repeat within grammatical classes. Changes often
       repeat across a sequence of classes in spelling order. Compare
       keeping both together with separating only the direct costs. */
    fbuf groups[COST_GROUPS + 1] = { 0 }, split = { 0 };
    fb_put_bytes(&split, costs.data, costs.len);
    for (uint32_t i = 0; i < n; i++) {
        unsigned step = dcf_rd16(costs.data + 2u * list[i].pair);
        int delta = step == COST_ABSOLUTE ? items[i].value - base[items[i].slot] :
                                           list[i].change - (int)step;
        unsigned group = step == COST_ABSOLUTE ? items[i].slot % COST_GROUPS : COST_GROUPS;
        uint32_t code = clm_zz_encode(clarus_wrap16(delta));
        fb_put_uleb(&costs, code);
        fb_put_uleb(&groups[group], code);
    }
    for (unsigned j = 0; j < COST_GROUPS; j++)
        fb_put32(&split, (uint32_t)groups[j].len);
    for (unsigned j = 0; j <= COST_GROUPS; j++) {
        fb_put_bytes(&split, groups[j].data, groups[j].len);
        free(groups[j].data);
    }
    uint8_t mode = FMODE_COST_SCRIPT;
    size_t best = stored_size(costs.data, costs.len);
    size_t grouped = split.len <= UINT32_MAX ? stored_size(split.data, split.len) : SIZE_MAX;
    if (grouped < best) {
        free(costs.data);
        costs = split;
        best = grouped;
        mode = FMODE_COST_GROUPS;
    } else {
        free(split.data);
    }
    if (costs.len <= UINT32_MAX && best < stored_size(pairs, old)) {
        fb_put_bytes(&trial, filtered->data, field->cost);
        trial.data[field->mode - 1] = mode;
        fb_put32(&trial, (uint32_t)costs.len);
        fb_put_bytes(&trial, costs.data, costs.len);
        fb_put_bytes(&trial, filtered->data + field->length, filtered->len - field->length);
        if (verify_section_codec(CLARUS_PK_CODEC_TABLE_V2, small, (uint32_t)size,
                                 trial.data, trial.len, NULL, 0, NULL, 0)) {
            free(filtered->data);
            *filtered = trial;
        } else {
            free(trial.data);
        }
    }
    free(costs.data);
    free(saving);
    free(base);
}

/* Try two independent uses of the spelling, reading and word class.
   Change the last column first to keep the preceding offsets valid. */
static void choose_analysis_fields(const uint8_t *source, size_t source_size, const uint8_t *small,
                                    size_t size, fbuf *filtered, const dictionary_fields *field)
{
    const clarus_pk_table *table = (const clarus_pk_table *)small;
    size_t entries = field->entries;
    if (!entries || entries > filtered->len / 2 || entries > SIZE_MAX / sizeof(struct analysis_entry) ||
        (filtered->data[field->mode] != FMODE_KANA_ENDING && filtered->data[field->mode] != FMODE_KANA_PARTS))
        return;
    size_t start = filtered->len - 2 * entries;
    struct analysis_entry *list = dc_grow(NULL, entries * sizeof *list);
    struct cost_item *items = dc_grow(NULL, entries * sizeof *items);
    uint32_t *next = calloc(ACCENT_GROUPS, sizeof *next);
    fbuf trial = { 0 };
    size_t i = 0;
    unsigned first_class = 0, last_class = 0;
    uint16_t first_cost = 0, last_cost = 0;
    if (!next)
        goto done;
    for (uint32_t r = 0; r < table->nrow; r++) {
        kana_input in;
        if (!kana_begin(&in, (const clarus_pk_table *)source, source_size, table, size, r))
            goto done;
        unsigned script = clarus_cost_script(in.word[0]);
        bool first = true;
        while (in.left) {
            const uint8_t *row = in.next;
            unsigned n;
            const uint8_t *reading = kana_next(&in, &n);
            if (!reading || i >= entries)
                goto done;
            unsigned key = dcf_rd16(row) & (SEMIPIPE_CLASSES - 1);
            unsigned group = clarus_accent_group(key, in.word, in.count, reading, n);
            unsigned pair = clarus_cost_pair(first ? first_class : last_class, key, first);
            uint16_t cost = (uint16_t)dcf_rd16(row + 2);
            uint16_t change = (uint16_t)(cost - (first ? first_cost : last_cost));
            next[group]++;
            items[i] = (struct cost_item){ (uint16_t)(script + key), cost };
            list[i++] = (struct analysis_entry){ (uint16_t)group, (uint16_t)dcf_rd16(row + 4),
                                                (uint16_t)pair, change };
            last_cost = cost;
            last_class = key + 1;
            if (first) {
                first_cost = cost;
                first_class = last_class;
                first = false;
            }
        }
    }
    if (i != entries)
        goto done;
    clarus_field_offsets(next, ACCENT_GROUPS);
    fb_put_bytes(&trial, filtered->data, filtered->len);
    trial.data[field->mode + 1] = FMODE_MORA_TAIL;
    for (i = 0; i < entries; i++) {
        size_t at = start + next[list[i].group]++;
        trial.data[at] = (uint8_t)list[i].id;
        trial.data[at + entries] = (uint8_t)(list[i].id >> 8);
    }
    if (stored_size(trial.data + start, 2 * entries) < stored_size(filtered->data + start, 2 * entries) &&
        verify_section_codec(CLARUS_PK_CODEC_TABLE_V2, small, (uint32_t)size,
                             trial.data, trial.len, NULL, 0, NULL, 0)) {
        free(filtered->data);
        *filtered = trial;
        trial.data = NULL;
    }
    if (field->cost)
        choose_script_costs(small, size, filtered, field, list, items);
done:
    free(items);
    free(list);
    free(next);
    free(trial.data);
}

/* Rank each dictionary separately. Assigning small numbers to the
   common scores leaves the low bit of most high bytes clear. */
static bool rank_dictionary(const uint8_t *data, uint32_t rows, const clarus_pk_col *col,
                            uint16_t *words, unsigned shift, clarus_pk_col *out,
                            fbuf *table, fbuf *payload)
{
    unsigned count = col->nuniq;
    letter_frequency *order = dc_grow(NULL, count * sizeof *order);
    uint16_t *rank = dc_grow(NULL, count * sizeof *rank);
    const uint8_t *ids = data + col->index_off;
    const uint8_t *offsets = data + col->data_off;
    bool ok = false;

    for (unsigned j = 0; j < count; j++)
        order[j] = (letter_frequency){ 0, (uint16_t)j };
    for (uint32_t r = 0; r < rows; r++) {
        unsigned id = shift ? ids[r] : dcf_rd16(ids + 2u * r);
        if (id >= count)
            goto done;
        order[id].count++;
    }
    qsort(order, count, sizeof *order, by_frequency);
    out->mode = CLARUS_PK_COL_PAIRED;
    out->param = (uint8_t)shift;
    out->nuniq = (uint16_t)count;
    out->data_off = (uint32_t)table->len;
    uint32_t pos = 0;
    fb_put32(table, 0);
    for (unsigned j = 0; j < count; j++) {
        unsigned id = order[j].code;
        rank[id] = (uint16_t)j;
        uint32_t n = dcf_rd32(offsets + 4 * (id + 1)) - dcf_rd32(offsets + 4 * id);
        pos += n;
        fb_put32(table, pos);
        fb_put_uleb(payload, n);
    }
    out->pool_off = (uint32_t)table->len;
    for (unsigned j = 0; j < count; j++) {
        unsigned id = order[j].code;
        uint32_t start = dcf_rd32(offsets + 4 * id);
        uint32_t end = dcf_rd32(offsets + 4 * (id + 1));
        fb_put_bytes(table, data + col->pool_off + start, end - start);
    }
    fb_put_bytes(payload, table->data + out->pool_off, pos);
    for (uint32_t r = 0; r < rows; r++) {
        unsigned id = shift ? ids[r] : dcf_rd16(ids + 2u * r);
        words[r] |= (uint16_t)(rank[id] << shift);
    }
    ok = true;

done:
    free(rank);
    free(order);
    return ok;
}

/* The input table has already survived a complete decode and byte
   comparison. Reuse its spelling column and try sharing one index
   between its word scores and parts of speech. */
static uint8_t *pair_dictionaries(const uint8_t *data, uint32_t *bytes, fbuf *filtered, size_t values)
{
    const clarus_pk_table *t = (const clarus_pk_table *)data;
    const clarus_pk_col *c = (const clarus_pk_col *)(data + t->pool);
    uint32_t rows = t->nrow;
    size_t header = t->pool + 3u * sizeof *c;
    if (t->ncol != 3 || c[0].mode != CLARUS_PK_COL_FRONT ||
        c[1].mode != CLARUS_PK_COL_DICT || c[2].mode != CLARUS_PK_COL_DICT ||
        c[1].param != 16 || c[2].param != 8 || c[1].nuniq > CLARUS_PK_SCORES ||
        c[2].nuniq > CLARUS_PK_TAGS || filtered->data[header + 1] != TCOL_DICT_LENGTH ||
        filtered->data[header + 2] != TCOL_DICT_LENGTH || values >= filtered->len)
        return NULL;

    fbuf table = { 0 }, pair = { 0 }, tags = { 0 };
    uint8_t *result = NULL;
    uint16_t *words = calloc(rows, sizeof *words);
    if (!words)
        return NULL;
    clarus_pk_col cols[2] = { { 0 } };
    cols[0].index_off = cols[1].index_off = c[1].index_off;
    fb_put_bytes(&table, data, c[1].index_off);
    fb_reserve(&table, (size_t)rows * 2u);
    table.len += (size_t)rows * 2u;
    if (!rank_dictionary(data, rows, c + 1, words, 0, cols, &table, &pair) ||
        !rank_dictionary(data, rows, c + 2, words, CLARUS_PK_SCORE_BITS, cols + 1, &table, &tags) ||
        table.len >= *bytes)
        goto done;
    memcpy(table.data + t->pool + sizeof *c, cols, sizeof cols);
    memcpy(table.data + c[1].index_off, words, (size_t)rows * 2u);

    /* A byte comparison after decoding alone would not detect a
       consistent but incorrect reassignment of a dictionary id. */
    const clarus_pk_table *compact = (const clarus_pk_table *)table.data;
    for (unsigned j = 1; j <= 2; j++) {
        for (uint32_t r = 0; r < rows; r++) {
            size_t n, m;
            const uint8_t *a = clarus_pk_table_cell(t, *bytes, r, j, &n);
            const uint8_t *b = clarus_pk_table_cell(compact, table.len, r, j, &m);
            if (!a || !b || n != m || memcmp(a, b, n))
                goto done;
        }
    }

    /* High bytes in length order, low bytes in part-of-speech order
       within that sequence. The reader needs only the spelling spans
       and the two byte streams to reproduce both indices. */
    const uint8_t *spans = filtered->data + header + 3 + SORTED_HEADER;
    uint32_t starts[LENGTH_GROUPS], next[LENGTH_GROUPS], low[TAG_RANGES];
    clarus_pk_length_starts(spans, rows, starts);
    memcpy(next, starts, sizeof starts);
    fb_reserve(&pair, (size_t)rows * 2u);
    uint8_t *high = pair.data + pair.len + rows;
    const uint8_t *span = spans;
    for (uint32_t i = 0; i < rows; i++) {
        uint32_t j = next[clarus_pk_length_group(&span)]++;
        high[j] = (uint8_t)(words[i] >> 8);
    }
    clarus_tag_starts(high, rows, starts, low);
    for (uint32_t i = 0; i < rows; i++) {
        unsigned tag = clarus_tag_group((uint8_t)(words[i] >> 8));
        unsigned j = tag * LENGTH_GROUPS + clarus_pk_length_group(&spans);
        pair.data[pair.len + low[j]++] = (uint8_t)words[i];
    }
    /* Compare the two high-byte streams including the extra length.
       Keep the same low-byte ordering whichever tag encoding wins. */
    uint8_t mode = TCOL_PAIRED;
    pair.len += rows;
    if (rows >= 4096) {
        clarus_tag_keys keys = { data + c->data_off, c->pool_off, rows, c->param };
        uint8_t *coded = dc_grow(NULL, rows);
        size_t coded_size = clarus_tags_encode(&keys, table.data + c[1].index_off, coded, rows - 4u);
        if (coded_size && stored_size(coded, coded_size) + 4 < stored_size(high, rows)) {
            mode = TCOL_TAGS;
            fb_put32(&pair, (uint32_t)coded_size);
            fb_put_bytes(&pair, coded, coded_size);
        }
        free(coded);
    }
    if (mode == TCOL_PAIRED)
        pair.len += rows;
    fb_put_bytes(&pair, tags.data, tags.len);
    size_t old = filtered->len - values;
    if (pair.len >= old || stored_size(pair.data, pair.len) >= stored_size(filtered->data + values, old))
        goto done;
    fbuf trial = { 0 };
    fb_put_bytes(&trial, table.data, header);
    fb_put_bytes(&trial, filtered->data + header, values - header);
    trial.data[header + 1] = trial.data[header + 2] = mode;
    fb_put_bytes(&trial, pair.data, pair.len);
    if (verify_section_codec(CLARUS_PK_CODEC_TABLE_V2, table.data, (uint32_t)table.len,
                             trial.data, trial.len, NULL, 0, NULL, 0)) {
        free(filtered->data);
        *filtered = trial;
        result = table.data;
        table.data = NULL;
        *bytes = (uint32_t)table.len;
    } else {
        free(trial.data);
    }

done:
    free(words);
    free(table.data);
    free(pair.data);
    free(tags.data);
    return result;
}

/* Verify the ordinary filter first. Changing only its output header
   lets the same streams serve the compact dictionary. Require a second
   byte comparison with the independently compiled compact layout before
   using it, so a failed candidate falls back to the original table. */
uint8_t *dc_compact_dictionary(const uint8_t *data, uint32_t *bytes, bool readings,
                                uint8_t **encoded, size_t *encoded_size)
{
    fbuf filtered = { 0 };
    dictionary_fields field = { 0 };
    uint8_t *small = NULL;
    uint32_t size = *bytes;
    const clarus_pk_table *t = (const clarus_pk_table *)data;

    if (size < sizeof *t || t->ncol < 2 || t->ncol > 3 ||
        !encode_table_v2(data, size, &filtered, &field) ||
        !verify_section_codec(CLARUS_PK_CODEC_TABLE_V2, data, size,
                              filtered.data, filtered.len, NULL, 0, NULL, 0))
        goto fail;
    size_t header = sizeof *t + t->ncol * sizeof(clarus_pk_col);
    const uint8_t *modes = filtered.data + header;
    if (readings && modes[1] == TCOL_BLOCKED_SEMIPIPE)
        small = compact_readings(data, &size);
    if (clarus_sorted_column(modes[0])) {
        uint8_t *front = compact_keys(small ? small : data, &size);
        if (front) {
            free(small);
            small = front;
        }
    }
    if (!small)
        goto fail;
    memcpy(filtered.data, small, header);
    if (!verify_section_codec(CLARUS_PK_CODEC_TABLE_V2, small, size,
                              filtered.data, filtered.len, NULL, 0, NULL, 0))
        goto fail;
    if (readings) {
        choose_kana(data, *bytes, small, size, &filtered, &field);
        choose_analysis_fields(data, *bytes, small, size, &filtered, &field);
    } else {
        uint8_t *paired = pair_dictionaries(small, &size, &filtered, field.values);
        if (paired) {
            free(small);
            small = paired;
        }
    }
    *encoded = filtered.data;
    *encoded_size = filtered.len;
    *bytes = size;
    return small;

fail:
    free(small);
    free(filtered.data);
    return NULL;
}

static void print_symbols(FILE *fp, const uint8_t *v, size_t n)
{
    fputc('"', fp);
    for (size_t i = 0; i < n; i++) {
        unsigned c = v[i];

        if (c >= 32 && c < 127 && c != '"' && c != '\\')
            fputc((int)c, fp);
        else
            fprintf(fp, "\\x%02X", c);
    }
    fputc('"', fp);
}

/* Print only rules that passed the byte comparison. Their counts describe
   storage in the bundle, not how often speech uses a branch. */
static void print_rules(FILE *fp, const dc_pool_ent *section, uint8_t codec,
                        const rule_summary *stats, size_t tree_len, const uint8_t *raw)
{
    codec &= (uint8_t)~(CLARUS_PK_TARGET_PAIRS | CLARUS_PK_BANDS);
    if (codec == CLARUS_PK_CODEC_WEIGHTS) {
        fprintf(fp, "%s %s\n  %u signed matrix entries -> %zu bytes in a separate stream\n",
                section->tag, section->name, (unsigned)(dcf_rd32(raw + 48) - raw[13] * (raw[13] + 1u)), tree_len);
    } else if (codec == CLARUS_PK_CODEC_LEX_RULES) {
        fprintf(fp, "%s %s from %s\n", section->tag, section->name, section[-1].tag);
        if (stats->nonrhotic)
            fputs("  use unstressed schwa, linking r and non-rhotic codas as the base\n", fp);
        fprintf(fp, "  %zu copies, %zu rewrites, %zu literals\n", stats->hits - stats->rewrites,
                stats->rewrites, dcf_rd32(raw + 16) - stats->hits);
        for (size_t i = 0; i < stats->nrule; i++) {
            const lex_rule *r = stats->edit + i;
            for (unsigned end = 0; end < 2; end++) {
                unsigned n = end ? r->last : r->uses;
                if (!n)
                    continue;
                fputs(end ? "  replace last " : "  replace first ", fp);
                print_symbols(fp, r->text, r->cut);
                fputs(" with ", fp);
                print_symbols(fp, r->text + r->cut, r->add);
                fprintf(fp, " (%u %s)\n", n, stats->nonrhotic ? "uses" : "entries");
            }
        }
    } else if (codec == CLARUS_PK_CODEC_TREE || codec == CLARUS_PK_CODEC_TREE_SETS) {
        const clarus_tree_rules *r = &stats->leaf;

        fprintf(fp, "%s %s\n", section->tag, section->name);
        if (stats->pair_saving)
            fprintf(fp, "  %u calculated midpoints saved %zu instruction bytes\n",
                    (unsigned)stats->midpoints, stats->pair_saving);
        if (stats->sets)
            fprintf(fp, "  %u of %u sets use the shared prefix and implied high bit\n",
                    (unsigned)stats->predicted, (unsigned)stats->sets);
        if (stats->direct)
            fprintf(fp, "  instruction stream includes %u direct masks\n", (unsigned)stats->direct);
        fprintf(fp, "  instruction stream %zu -> %zu bytes\n", r->original, tree_len);
        size_t guard_size = tree_len + r->history_saving + r->shape_saving +
                            r->argument_saving + r->calibration_saving + r->constraint_saving +
                            r->set_saving + r->rank_saving + r->outer_saving;
        if (r->outer_guard)
            fprintf(fp, "  counting opcodes by the two enclosing guards saved %zu bytes\n", r->outer_saving);
        if (r->popular)
            fprintf(fp, "  counting recent answers by enclosing guard saved %zu bytes\n", r->rank_saving);
        if (r->set_context)
            fprintf(fp, "  narrowing groups with short tests and remaining sounds saved %zu bytes\n",
                    r->set_saving);
        if (r->constrained)
            fprintf(fp, "  discounting implied tests saved %zu bytes\n", r->constraint_saving);
        if (r->calibrated)
            fprintf(fp, "  correcting guard odds by prefix saved %zu bytes\n", r->calibration_saving);
        if (r->relative)
            fprintf(fp, "  relative thresholds and new set markers saved %zu bytes\n", r->argument_saving);
        if (r->shape_context)
            fprintf(fp, "  predicting endings from enclosing tests saved %zu bytes\n", r->shape_saving);
        if (r->longer)
            fprintf(fp, "  retaining older answers saved %zu bytes\n", r->history_saving);
        if (r->scoped)
            fprintf(fp, "  encoding sound groups with their guards saved %zu bytes\n",
                    r->before_branch - guard_size);
        else if (r->discount)
            fprintf(fp, "  discounting open guards saved %zu bytes\n", r->before_branch - guard_size);
        else if (r->by_depth)
            fprintf(fp, "  grouping predictions by condition depth saved %zu bytes\n",
                    r->before_branch - guard_size);
        else if (r->feature_tail)
            fprintf(fp, "  predicting argument continuations by feature saved %zu bytes\n",
                    r->before_branch - guard_size);
        else if (r->pooled)
            fprintf(fp, "  sharing predictions across features saved %zu bytes\n",
                    r->before_branch - guard_size);
        else if (r->branch)
            fprintf(fp, "  parent feature and branch predictions saved %zu bytes\n",
                    r->before_branch - guard_size);
        for (unsigned i = 0; i < r->count; i++)
            fprintf(fp, "  answer = previous +/- %u (%u uses)\n",
                    (unsigned)r->step[i], (unsigned)r->hits[i]);
    }
}

int dc_filter_chunk(const uint8_t *pool, size_t pool_len, const dc_pool_ent *sections, uint32_t nsec,
                    uint8_t **out, size_t *out_len, uint8_t **tree_out, size_t *tree_len,
                    size_t *weight_len, FILE *report, bool procedural)
{
    fbuf dir = { 0 }, pay = { 0 }, trees = { 0 };
    uint8_t *res = NULL, *check = NULL;
    size_t tot;
    bool any_filtered = false;
    fbuf base = { 0 };

    *out = NULL;
    *out_len = 0;
    *tree_out = NULL;
    *tree_len = 0;
    *weight_len = 0;
    if (pool_len == 0 || nsec == 0)
        return 0;

    fb_put_bytes(&dir, (const uint8_t *)CLARUS_PK_FILT_MAGIC, 4u);
    fb_put32(&dir, nsec);

    for (uint32_t i = 0; i < nsec; i++) {
        const uint8_t *sec = pool + sections[i].offset;
        uint32_t slen = sections[i].size;
        uint8_t codec = CLARUS_PK_CODEC_RAW;
        uint8_t cand = CLARUS_PK_CODEC_RAW;
        fbuf tmp = { 0 };
        size_t start = trees.len;
        rule_summary stats = { 0 };

        if (slen >= clm_hdr_size(CLARUS_CLM_FORMAT_V1) && memcmp(sec, CLM_MAGIC, 4) == 0) {
            if (!encode_clm2(sec, slen, &tmp, &trees, &cand, &stats,
                             procedural && strcmp(sections[i].name, "model/targets") == 0))
                cand = CLARUS_PK_CODEC_RAW;
        } else if (slen >= 64u && memcmp(sec, "CLLT", 4) == 0 &&
                   encode_weights(sec, slen, &tmp, &trees)) {
            cand = CLARUS_PK_CODEC_WEIGHTS;
        } else if (sections[i].encoded) {
            fb_put_bytes(&tmp, sections[i].encoded, sections[i].encoded_size);
            cand = slen >= 32u && !memcmp(sec, "CLLX", 4)
                 ? CLARUS_PK_CODEC_LEX_V2 : CLARUS_PK_CODEC_TABLE_V2;
        } else if (slen >= 32u && memcmp(sec, "CLLX", 4) == 0 &&
                   encode_lex_v2(sec, slen, &tmp, NULL)) {
            cand = CLARUS_PK_CODEC_LEX_V2;
        } else if (slen >= sizeof(clarus_pk_table) &&
                   dcf_rd32(sec + 8u) == CLARUS_PK_TABLE_V2 &&
                   encode_table_v2(sec, slen, &tmp, NULL)) {
            cand = CLARUS_PK_CODEC_TABLE_V2;
        }

        if (base.len && cand == CLARUS_PK_CODEC_LEX_V2) {
            fbuf rules = { 0 };

            bool british = !strcmp(sections[i - 1].tag, "enus") && !strcmp(sections[i].tag, "engb");
            if (encode_lex_rules(base.data, &tmp, &rules, &stats, british) &&
                verify_section_codec(CLARUS_PK_CODEC_LEX_RULES, sec, slen, rules.data, rules.len,
                                     NULL, 0, base.data, base.len)) {
                free(tmp.data);
                tmp = rules;
                codec = CLARUS_PK_CODEC_LEX_RULES;
            } else {
                free(rules.data);
            }
        }
        if (codec == CLARUS_PK_CODEC_RAW && cand != CLARUS_PK_CODEC_RAW &&
            verify_section_codec(cand, sec, slen, tmp.data, tmp.len,
                                 trees.len > start ? trees.data + start : NULL,
                                 trees.len - start, NULL, 0))
            codec = cand;
        if (codec == CLARUS_PK_CODEC_RAW) {
            trees.len = start;
        } else {
            any_filtered = true;
            if (codec == CLARUS_PK_CODEC_WEIGHTS)
                *weight_len += trees.len - start;
            if (report)
                print_rules(report, &sections[i], codec, &stats, trees.len - start, sec);
        }

        /* Align neighbouring lexicons in their original representation,
           independently of which compressed forms pass the round trip. */
        bool primary = codec == CLARUS_PK_CODEC_LEX_V2;
        bool sibling = codec == CLARUS_PK_CODEC_LEX_RULES;
        fbuf compact = { 0 }, letters = { 0 };
        const fbuf *payload = &tmp;
        if ((primary || sibling) && short_lexicon(&tmp, sibling, &compact)) {
            uint8_t short_id = sibling ? CLARUS_PK_CODEC_LEX_SHORT_RULES : CLARUS_PK_CODEC_LEX_SHORT;
            if (verify_section_codec(short_id, sec, slen, compact.data, compact.len, NULL, 0,
                                     sibling ? base.data : NULL, sibling ? base.len : 0)) {
                codec = short_id;
                payload = &compact;
            }
        }
        uint32_t literals = 0;
        if (codec == CLARUS_PK_CODEC_LEX_SHORT && encode_letters(&tmp, &compact, &letters, &literals) &&
            verify_section_codec(CLARUS_PK_CODEC_LEX_LETTERS, sec, slen, letters.data, letters.len,
                                 NULL, 0, NULL, 0)) {
            codec = CLARUS_PK_CODEC_LEX_LETTERS;
            payload = &letters;
            if (report)
                fprintf(report, "%s dictionary spelling alignment, %u literal readings, %zu -> %zu bytes\n",
                        sections[i].name, (unsigned)literals, compact.len, letters.len);
        }
        fb_put(&dir, codec);
        fb_put32(&dir, slen);
        if (codec != CLARUS_PK_CODEC_RAW) {
            fb_put32(&dir, (uint32_t)payload->len);
            fb_put_bytes(&pay, payload->data, payload->len);
        } else {
            fb_put32(&dir, slen);
            fb_put_bytes(&pay, sec, slen);
        }
        free(letters.data);
        free(compact.data);
        free(base.data);
        base = primary ? tmp : (fbuf){ 0 };
        if (!primary)
            free(tmp.data);
    }
    free(base.data);

    if (!any_filtered) {
        free(dir.data);
        free(pay.data);
        free(trees.data);
        return 0;
    }

    tot = dir.len + pay.len;
    res = dc_grow(NULL, tot);
    memcpy(res, dir.data, dir.len);
    if (pay.len > 0)
        memcpy(res + dir.len, pay.data, pay.len);
    free(dir.data);
    free(pay.data);

    check = dc_grow(NULL, pool_len);
    if (clarus_pk_unfilter_split(res, tot, trees.data, trees.len, check, pool_len) != CLARUS_E_OK ||
        memcmp(check, pool, pool_len) != 0) {
        free(check);
        free(res);
        free(trees.data);
        return -1;
    }
    free(check);

    *tree_out = trees.data;
    *tree_len = trees.len;
    *out = res;
    *out_len = tot;
    return 1;
}

/* Search for another common spelling fragment within 32 bytes of
   either cursor. If there is none, emit a bounded literal change. */
static void spelling_edits(fbuf *out, const uint8_t *a, size_t n, const uint8_t *b, size_t m)
{
    while (n || m) {
        size_t keep = 0;
        while (keep < n && keep < m && a[keep] == b[keep])
            keep++;
        n -= keep;
        m -= keep;
        a += keep;
        b += keep;
        if (!n && !m)
            break;
        size_t drop = n < 32 ? n : 32, add = m < 32 ? m : 32;
        for (size_t i = 0; i <= 32; i++) {
            for (size_t j = 0; j <= i; j++) {
                if (j + 4 <= n && i + 4 <= m && !memcmp(a + j, b + i, 4)) {
                    drop = j;
                    add = i;
                    goto emit;
                }
                if (i + 4 <= n && j + 4 <= m && !memcmp(a + i, b + j, 4)) {
                    drop = i;
                    add = j;
                    goto emit;
                }
            }
        }
emit:
        fb_put_uleb(out, (uint32_t)keep);
        fb_put_uleb(out, (uint32_t)drop);
        fb_put_uleb(out, (uint32_t)add);
        fb_put_bytes(out, b, add);
        n -= drop;
        m -= add;
        a += drop;
        b += add;
    }
}

/* Store two adjacent dictionaries as one independently restorable
   CF02 record inside the family. Their spelling slots stay in place,
   so the decoder needs no extra word pool. */
size_t dc_try_spellings(const uint8_t *data, size_t len, uint8_t **comp, size_t *comp_len,
                        uint8_t *properties)
{
    if (len < 8 || len > UINT32_MAX || memcmp(data, CLARUS_PK_FILT_MAGIC, 4))
        return len;
    uint32_t count = dcf_rd32(data + 4);
    if (count > (len - 8) / 9)
        return len;
    size_t off = 8u + 9u * count, dir = 8, left = 0, right = 0;
    for (uint32_t i = 0; i + 1 < count; i++, dir += 9) {
        size_t encoded = dcf_rd32(data + dir + 5);
        if (encoded > len - off)
            return len;
        if (data[dir] == CLARUS_PK_CODEC_LEX_LETTERS &&
            data[dir + 9] == CLARUS_PK_CODEC_LEX_SHORT_RULES) {
            left = encoded;
            right = dcf_rd32(data + dir + 14);
            break;
        }
        off += encoded;
    }
    if (left < 44 || right < 44 || right > len - off - left)
        return len;
    const uint8_t *d = data + dir;
    size_t n = dcf_rd32(data + off + 32), m = dcf_rd32(data + off + left + 32);
    uint64_t raw = (((uint64_t)dcf_rd32(d + 1) + 7) & ~UINT64_C(7)) +
                   (((uint64_t)dcf_rd32(d + 10) + 7) & ~UINT64_C(7));
    if (!n || !m || n > left - 44 || m > right - 44 || raw > UINT32_MAX)
        return len;

    fbuf trial = { 0 };
    /* Replace the two directory entries with one. All other entries
       and all payloads before this pair retain their order. */
    fb_put_bytes(&trial, data, dir);
    dcf_wr32(trial.data + 4, count - 1);
    fb_put(&trial, CLARUS_PK_CODEC_LEX_PAIR);
    fb_put32(&trial, (uint32_t)raw);
    size_t pair_size = trial.len;
    fb_put32(&trial, 0);
    fb_put_bytes(&trial, d + 18, off - dir - 18);

    /* Offsets in the trailer are local to the enclosed CF02 data. */
    size_t start = trial.len;
    fb_put_bytes(&trial, (const uint8_t *)CLARUS_PK_WORD_MAGIC, 4);
    fb_put32(&trial, 2);
    fb_put_bytes(&trial, d, 18);
    fb_put_bytes(&trial, data + off, left + right);
    size_t body = trial.len - start, a = WORD_PAIR_HEADER + 44, b = a + left;
    const uint8_t *primary = data + off + 44;
    size_t coded = clarus_words_encode(primary, n, trial.data + start + b, m);
    if (!coded) {
        free(trial.data);
        return len;
    }
    memset(trial.data + start + a, 0, n);
    memset(trial.data + start + b + coded, 0, m - coded);
    spelling_edits(&trial, primary, n, primary + left, m);
    fb_put32(&trial, (uint32_t)body);
    fb_put32(&trial, (uint32_t)a);
    fb_put32(&trial, (uint32_t)n);
    fb_put32(&trial, (uint32_t)b);
    fb_put32(&trial, (uint32_t)m);
    fb_put32(&trial, (uint32_t)coded);
    size_t record = trial.len - start;
    dcf_wr32(trial.data + pair_size, (uint32_t)record);
    fb_put_bytes(&trial, data + off + left + right, len - off - left - right);

    uint8_t *packed = NULL;
    size_t size, restored = record;
    uint8_t mode;
    if (trial.len <= UINT32_MAX && !dc_lz_pack(trial.data, trial.len, 2, 0, &packed, &size, &mode) &&
        size < *comp_len && clarus_pk_restore_words(trial.data + start, &restored) == CLARUS_E_OK &&
        restored == body && !memcmp(trial.data + start + WORD_PAIR_HEADER, data + off, left + right)) {
        free(*comp);
        *comp = packed;
        *comp_len = size;
        *properties = mode;
        len = trial.len;
    } else {
        free(packed);
    }
    free(trial.data);
    return len;
}
