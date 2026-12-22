/*
 * lang/zh/src/decode.c -- code-set decoding (GB2312, Big5, Pinyin, UTF-16LE), fullwidth
 * normalization, and pack table lookup helpers (WHATWG Encoding tables).
 */
#include <stdlib.h>
#include <string.h>

#include "zh_int.h"

#include "base/utf8.h"
#include "utt/ctl.h"

static const char HEX_UP[] = "0123456789ABCDEF";

size_t zh_utf8_encode(uint32_t cp, char out[4])
{
    if (cp < 0x80u) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    if (cp <= 0x10FFFFu) {
        out[0] = (char)(0xF0u | (cp >> 18));
        out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[3] = (char)(0x80u | (cp & 0x3Fu));
        return 4;
    }
    return 0;
}

int zh_hex_row(const void *tab, size_t sz, uint32_t key_val, int hex_digits)
{
    uint8_t key[8];
    if (tab == NULL || sz == 0 || hex_digits <= 0 || hex_digits > 8)
        return -1;
    for (int i = hex_digits - 1; i >= 0; i--) {
        key[i] = (uint8_t)HEX_UP[key_val & 0xFu];
        key_val >>= 4;
    }
    return clarus_pk_table_find(tab, sz, key, (size_t)hex_digits);
}

static uint32_t parse_hex_u32(const uint8_t *p, size_t n)
{
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = p[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else return 0;
        v = (v << 4) | d;
    }
    return v;
}

const char *zh_hanzi_cell(const zh_state *st, uint32_t cp, int col, size_t *len_out)
{
    int row;
    size_t n = 0;
    const uint8_t *cell;
    if (len_out)
        *len_out = 0;
    row = zh_hex_row(st->tab.hanzi, st->tab.hanzi_sz, cp, 5);
    if (row < 0)
        return NULL;
    cell = clarus_pk_table_cell(st->tab.hanzi, st->tab.hanzi_sz, (uint32_t)row, (uint32_t)col, &n);
    if (cell == NULL || n == 0 || (n == 1 && cell[0] == '-'))
        return NULL;
    if (len_out)
        *len_out = n;
    return (const char *)cell;
}

uint32_t zh_hanzi_simp(const zh_state *st, uint32_t cp)
{
    size_t n = 0;
    const char *s = zh_hanzi_cell(st, cp, 3, &n);
    if (s == NULL || n == 0)
        return cp;
    uint32_t simp = parse_hex_u32((const uint8_t *)s, n);
    return simp ? simp : cp;
}

/* Fullwidth & small-form normalization matching Mandarin text expectations. */
static uint32_t norm_codepoint(uint32_t cp)
{
    if (cp == 0x3000u || cp == 0x00A0u)
        return ' ';
    if (cp >= 0xFF10u && cp <= 0xFF19u) /* fullwidth 0-9 */
        return '0' + (cp - 0xFF10u);
    if (cp >= 0xFF21u && cp <= 0xFF3Au) /* fullwidth A-Z */
        return 'A' + (cp - 0xFF21u);
    if (cp >= 0xFF41u && cp <= 0xFF5Au) /* fullwidth a-z */
        return 'a' + (cp - 0xFF41u);
    /* Common fullwidth/small punctuation normalized where identical in pause/math behavior */
    switch (cp) {
    case 0xFF0Du: case 0xFE63u: case 0x2013u: return '-';
    case 0xFF0Bu: case 0xFE62u: return '+';
    case 0xFF05u: case 0xFE6Au: return '%';
    case 0xFF04u: case 0xFE69u: return '$';
    case 0xFF0Eu: case 0xFE52u: return '.';
    case 0xFF0Fu: return '/';
    case 0xFF1Du: case 0xFE66u: return '=';
    case 0xFF1Cu: case 0xFE64u: return '<';
    case 0xFF1Eu: case 0xFE65u: return '>';
    case 0xFF06u: case 0xFE60u: return '&';
    case 0xFF03u: case 0xFE5Fu: return '#';
    case 0xFF20u: case 0xFE6Bu: return '@';
    case 0xFF0Au: case 0xFE61u: return '*';
    case 0xFE50u: return 0xFF0Cu; /* small comma -> fullwidth comma */
    case 0xFE51u: return 0x3001u; /* small dunhao -> dunhao */
    case 0xFE54u: return 0xFF1Bu; /* small semicolon */
    case 0xFE55u: return 0xFF1Au; /* small colon */
    case 0xFE56u: return 0xFF1Fu; /* small question */
    case 0xFE57u: return 0xFF01u; /* small exclamation */
    default: return cp;
    }
}

static int push_cp(clarus_arena *a, zh_dec_stream *ds, uint32_t cp,
                   uint32_t item_idx, uint32_t item_end,
                   uint32_t byte_off, uint32_t byte_end,
                   int32_t ctl_idx, bool chunk_space)
{
    if (ds->n == ds->cap) {
        uint32_t ncap = ds->cap ? ds->cap * 2u : 256u;
        zh_cp *nv = clarus_arena_alloc(a, (size_t)ncap * sizeof *nv, _Alignof(zh_cp));
        if (nv == NULL)
            return CLARUS_E_NOMEM;
        if (ds->n)
            memcpy(nv, ds->v, (size_t)ds->n * sizeof *nv);
        ds->v = nv;
        ds->cap = ncap;
    }
    zh_cp *c = &ds->v[ds->n++];
    c->cp = cp ? norm_codepoint(cp) : 0u;
    c->item_idx = item_idx;
    c->item_end = item_end;
    c->byte_off = byte_off;
    c->byte_end = byte_end;
    c->ctl_idx = ctl_idx;
    c->is_chunk_space = chunk_space;
    return 0;
}

static uint32_t lookup_pair_hex(const void *tab, size_t sz, uint8_t b0, uint8_t b1)
{
    uint32_t key = ((uint32_t)b0 << 8) | (uint32_t)b1;
    int row = zh_hex_row(tab, sz, key, 4);
    size_t len = 0;
    const uint8_t *cell;
    if (row < 0)
        return 0;
    cell = clarus_pk_table_cell(tab, sz, (uint32_t)row, 1u, &len);
    if (cell == NULL || len == 0)
        return 0;
    return parse_hex_u32(cell, len);
}

static bool valid_code_set(bool is_tw, unsigned cs)
{
    if (cs == CLARUS_CS_UTF8)
        return true;
    if (is_tw)
        return cs == 0u || cs == 1u || cs == 8u;
    return cs == 0u || cs == 1u || cs == 2u || cs == 8u;
}

static int decode_span(const zh_state *st, unsigned cs, const uint8_t *buf, size_t len,
                       uint32_t base_off, uint32_t item_idx, bool *first_u16,
                       clarus_arena *a, zh_dec_stream *ds)
{
    size_t i = 0;
    int rc;

    if ((!st->is_tw && cs == 2u) || (st->is_tw && cs == 1u)) {
        /* Typed Pinyin mode (ASCII + CP1252 subset). */
        while (i < len) {
            uint8_t b = buf[i];
            uint32_t cp = b;
            if (b == 0xFCu || b == 0xDCu)
                cp = (i + 1 < len && (buf[i + 1] == 'e' || buf[i + 1] == 'E')) ? 'v' : 'u';
            else if (b == 0xB0u && i + 1 < len && (buf[i + 1] == 'C' || buf[i + 1] == 'c'))
                cp = 0x00B0u;
            rc = push_cp(a, ds, cp, item_idx, item_idx + 1u,
                         base_off + (uint32_t)i, base_off + (uint32_t)(i + 1u), -1, false);
            if (rc != 0)
                return rc;
            i++;
        }
        return 0;
    }

    if (cs == CLARUS_CS_UTF8) {
        while (i < len) {
            uint32_t cp;
            size_t adv = clarus_utf8_next(buf + i, len - i, &cp);
            if (cp == 0xFFFDu)
                cp = 0x20u;                 /* what could not be read separates, as a space */
            if (cp != 0xFEFFu && cp != 0u) {
                rc = push_cp(a, ds, cp, item_idx, item_idx + 1u,
                             base_off + (uint32_t)i, base_off + (uint32_t)(i + adv), -1, false);
                if (rc != 0)
                    return rc;
            }
            i += adv;
        }
        return 0;
    }

    if (cs == 8u) {
        /* UTF-16LE */
        while (i + 1 < len) {
            uint16_t u0 = (uint16_t)buf[i] | ((uint16_t)buf[i + 1] << 8);
            size_t adv = 2;
            uint32_t cp = u0;
            if (*first_u16 && i == 0 && u0 == 0xFEFFu) {
                *first_u16 = false;
                i += 2;
                continue;
            }
            *first_u16 = false;
            if (u0 >= 0xD800u && u0 <= 0xDBFFu && i + 3 < len) {
                uint16_t u1 = (uint16_t)buf[i + 2] | ((uint16_t)buf[i + 3] << 8);
                if (u1 >= 0xDC00u && u1 <= 0xDFFFu) {
                    cp = 0x10000u + ((((uint32_t)u0 - 0xD800u) << 10) | ((uint32_t)u1 - 0xDC00u));
                    adv = 4;
                }
            }
            rc = push_cp(a, ds, cp, item_idx, item_idx + 1u,
                         base_off + (uint32_t)i, base_off + (uint32_t)(i + adv), -1, false);
            if (rc != 0)
                return rc;
            i += adv;
        }
        return 0;
    }

    const bool use_big5 = st->is_tw || cs == 1u;
    while (i < len) {
        uint8_t b0 = buf[i];
        if (b0 < 0x80u) {
            rc = push_cp(a, ds, b0, item_idx, item_idx + 1u,
                         base_off + (uint32_t)i, base_off + (uint32_t)(i + 1u), -1, false);
            if (rc != 0)
                return rc;
            i++;
            continue;
        }
        if (i + 1 >= len)
            break; /* incomplete lead byte dropped */
        uint8_t b1 = buf[i + 1];
        uint32_t cp = 0;
        if (!use_big5) {
            /* Strict GB2312: lead 0xA1..0xF7, trail 0xA1..0xFE */
            if (b0 >= 0xA1u && b0 <= 0xF7u && b1 >= 0xA1u && b1 <= 0xFEu) {
                cp = lookup_pair_hex(st->tab.gb2312, st->tab.gb2312_sz, b0, b1);
                if (cp != 0) {
                    rc = push_cp(a, ds, cp, item_idx, item_idx + 1u,
                                 base_off + (uint32_t)i, base_off + (uint32_t)(i + 2u), -1, false);
                    if (rc != 0)
                        return rc;
                }
                i += 2;
                continue;
            }
            /* Non-GB2312 lead >= 0x80: drop lead only if trail is ASCII printable */
            if (b1 >= 0x40u && b1 <= 0x7Eu) {
                i += 1; /* drop lead byte, re-interpret ASCII trail on next iteration */
            } else {
                i += 2; /* drop both bytes */
            }
            continue;
        } else {
            /* Big5 */
            if (b0 >= 0x81u && b0 <= 0xFEu && ((b1 >= 0x40u && b1 <= 0x7Eu) || (b1 >= 0xA1u && b1 <= 0xFEu))) {
                cp = lookup_pair_hex(st->tab.big5, st->tab.big5_sz, b0, b1);
                if (cp != 0) {
                    rc = push_cp(a, ds, cp, item_idx, item_idx + 1u,
                                 base_off + (uint32_t)i, base_off + (uint32_t)(i + 2u), -1, false);
                    if (rc != 0)
                        return rc;
                    i += 2;
                    continue;
                }
            }
            if (b1 >= 0x40u && b1 <= 0x7Eu)
                i += 1;
            else
                i += 2;
        }
    }
    return 0;
}

int zh_decode_input(const zh_state *st, const clarus_unit_in *in, clarus_arena *a, zh_dec_stream *out)
{
    bool first_u16 = true;
    int rc;

    memset(out, 0, sizeof *out);
    out->complete = in->complete;
    for (uint32_t k = 0; k < in->nitem; k++) {
        const clarus_item *it = &in->item[k];
        if (!it->is_ctl) {
            if (!valid_code_set(st->is_tw, it->code_set))
                return CLARUS_E_ARG;
            if ((!st->is_tw && it->code_set == 2u) || (st->is_tw && it->code_set == 1u))
                out->pinyin_mode = true;
            uint32_t off = it->off < in->first_byte ? (uint32_t)in->first_byte : it->off;
            if (off < it->off + it->len) {
                uint32_t rel = off - it->off;
                rc = decode_span(st, it->code_set, in->text + off, it->len - rel,
                                 off, k, &first_u16, a, out);
                if (rc != 0)
                    return rc;
            }
        } else {
            if (it->ctl.kind == CLARUS_C_CHUNK_END) {
                if (it->ctl.value != 0) {
                    rc = push_cp(a, out, ' ', k, k + 1u, it->off, it->off, -1, true);
                    if (rc != 0)
                        return rc;
                }
            } else {
                rc = push_cp(a, out, 0u, k, k + 1u, it->off, it->off, (int32_t)k, false);
                if (rc != 0)
                    return rc;
                if (clarus_ctl_closes(it->ctl.kind)) {
                    out->complete = true;
                    break;
                }
            }
        }
    }
    return 0;
}
