/*
 * lang/zh/src/zh_int.h -- shared internal definitions for Mandarin (zhcn/zhtw) text analysis.
 */
#ifndef CLARUS_ZH_INT_H
#define CLARUS_ZH_INT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/arena.h"
#include "base/base.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "pack/pack.h"
#include "pack/schema.h"
#include "text/dict.h"
#include "text/input.h"
#include "text/pron.h"
#include "utt/ctl.h"
#include "utt/utt.h"

enum {
    ZH_LANG_ZHCN = 0x00060000u,
    ZH_LANG_ZHTW = 0x00060001u,
    ZH_MAX_LEX_CHARS = 16
};

typedef enum zh_pos_cat {
    ZH_POS_UNK = 0,
    ZH_POS_N,       /* n, nz, ng */
    ZH_POS_NR,      /* nr, nrt, nrfg */
    ZH_POS_NS,      /* ns, nt */
    ZH_POS_V,       /* v, vn, vd, vg, vi */
    ZH_POS_A,       /* a, ad, an, ag, b, z */
    ZH_POS_T,       /* t, tg */
    ZH_POS_M,       /* m, mq */
    ZH_POS_Q,       /* q, qv, qt */
    ZH_POS_D,       /* d, df, dg */
    ZH_POS_R,       /* r, rr, rz, rg */
    ZH_POS_P,       /* p */
    ZH_POS_C,       /* c */
    ZH_POS_F,       /* f, s */
    ZH_POS_UJ,      /* uj (的) */
    ZH_POS_UL,      /* ul (了/着/过) */
    ZH_POS_UV,      /* uv (地) */
    ZH_POS_UD,      /* ud (得) */
    ZH_POS_Y,       /* y, e, o (sentence particles/interjections) */
    ZH_POS_IDIOM    /* i, l */
} zh_pos_cat;

typedef struct zh_tables {
    const void *gb2312;
    size_t      gb2312_sz;
    const void *big5;
    size_t      big5_sz;
    const void *hanzi;
    size_t      hanzi_sz;
    const void *lex;
    size_t      lex_sz;
    const void *sym;
    size_t      sym_sz;
} zh_tables;

typedef struct zh_state {
    const clarus_lang     *lang;
    const clarus_langdata *L;
    clarus_lang_env        env;
    zh_tables           tab;
    bool                is_tw;
    int16_t             ph_ascii[128];
    int32_t             c_stmt;
    int32_t             c_comma;
    int32_t             c_semi;
    int32_t             c_yesno;
    int32_t             c_dblq;
    int32_t             c_excl;
    int32_t             c_dblex;
    int32_t             c_pause_comma;
} zh_state;

typedef struct zh_cp {
    uint32_t cp;          /* Unicode scalar, or 0 for control/boundary marker */
    uint32_t item_idx;    /* index in ui->item */
    uint32_t item_end;    /* item_idx + 1 */
    uint32_t byte_off;    /* offset in ui->text (valid when cp != 0) */
    uint32_t byte_end;    /* end offset in ui->text */
    int32_t  ctl_idx;     /* >= 0 if CLARUS_IT_CTL */
    bool     is_chunk_space; /* synthetic space from CLARUS_C_CHUNK_END(1) */
} zh_cp;

typedef struct zh_dec_stream {
    zh_cp   *v;
    uint32_t n;
    uint32_t cap;
    bool     pinyin_mode;
    bool     complete;
    uint32_t consumed_items;
    uint32_t consumed_bytes;
} zh_dec_stream;

typedef struct zh_syl {
    char    ph[8];
    uint8_t nph;
    uint8_t tone;       /* surface tone 0..4 */
    uint8_t lex_tone;   /* underlying lexical tone 0..4 */
    uint8_t stress;     /* 0..3 */
    uint8_t is_yi : 1;  /* source char U+4E00 一 */
    uint8_t is_bu : 1;  /* source char U+4E0D 不 */
    uint8_t lock_tone : 1; /* skip yī/bù sandhi (cardinal digits) */
} zh_syl;

typedef struct zh_word {
    zh_syl  *syl;
    uint16_t nsyl;
    uint16_t cap_syl;
    int8_t   level;          /* -1..4 for report */
    uint8_t  accent;         /* 0, 1, 2, 4 */
    uint8_t  emph;           /* 0, 1, 3 */
    uint8_t  wtype;
    uint8_t  wbrk;
    char     after[16];
    uint32_t chars;
    uint32_t chars_src;
    const int32_t *ctl_idx;
    uint32_t nctl;
    bool     pause_before_40;
    uint8_t  brk_pause_kind;
    int16_t  brk_ms;
    uint8_t  brk_in_phrase;
    char     brk_text[8];
    uint8_t  p_type;
    uint8_t  p_nuclear;
    uint8_t  p_tone;
    uint8_t  p_boundary;
    uint8_t  p_break;
    bool     ends_phrase;
    bool     ends_stretch;
} zh_word;

typedef struct zh_word_list {
    zh_word *w;
    uint32_t n;
    uint32_t cap;
    const int32_t *tail_ctl;
    uint32_t ntail_ctl;
    clarus_arena *arena;
} zh_word_list;

/* Character classification helpers */
static inline bool zh_is_han(uint32_t cp)
{
    return (cp >= 0x4E00u && cp <= 0x9FFFu) ||
           (cp >= 0x3400u && cp <= 0x4DBFu) ||
           (cp >= 0xF900u && cp <= 0xFAFFu) ||
           (cp >= 0x20000u && cp <= 0x2CEAFu);
}

static inline bool zh_is_ascii_alpha(uint32_t cp)
{
    return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z');
}

static inline bool zh_is_ascii_digit(uint32_t cp)
{
    return cp >= '0' && cp <= '9';
}

static inline bool zh_is_space_cp(uint32_t cp)
{
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0x3000u || cp == 0x00A0u;
}

/* Table / UTF-8 helpers (decode.c) */
size_t zh_utf8_encode(uint32_t cp, char out[4]);
int    zh_hex_row(const void *tab, size_t sz, uint32_t key_val, int hex_digits);
const char *zh_hanzi_cell(const zh_state *st, uint32_t cp, int col, size_t *len_out);
uint32_t zh_hanzi_simp(const zh_state *st, uint32_t cp);

int  zh_decode_input(const zh_state *st, const clarus_unit_in *in, clarus_arena *a, zh_dec_stream *out);

/* Pinyin & phonology helpers (pinyin.c) */
bool zh_pinyin_to_syl_ex(const char *py, size_t py_len, int tone, int lex_tone, bool is_typed_py, zh_syl *out);
bool zh_pinyin_to_syl(const char *py, size_t py_len, int tone, bool is_typed_py, zh_syl *out);
void zh_syl_apply_erhua(zh_syl *sy);
void zh_apply_coda_assim(zh_syl *prev, const zh_syl *next);
bool zh_parse_pinyin_list(const char *s, size_t n, bool is_typed, zh_word *dst, clarus_arena *a);

/* Lexicon, segmentation & disambiguation (lex.c) */
int  zh_lex_lookup(const zh_state *st, const uint32_t *cps, size_t ncp, int32_t *score_out, zh_pos_cat *pos_out);
bool zh_char_has_reading(const zh_state *st, uint32_t cp, const char *py_prefix, size_t len, int *tone_out);
int  zh_emit_han_run(const zh_state *st, const zh_cp *cps, uint32_t ncp,
                     const uint8_t *raw_text, uint32_t raw_len,
                     zh_word_list *wl, bool *pend_p40,
                     const zh_cp *next_ctx);
void zh_postprocess_words(const zh_state *st, zh_word_list *wl,
                          const uint32_t *orig_cps, uint32_t norig,
                          const zh_pos_cat *word_pos);

/* Normalization, numbers, dates, currencies, Latin, symbols, punctuation (norm.c) */
int  zh_process_stream(const zh_state *st, const zh_dec_stream *ds, const clarus_unit_in *in,
                       zh_word_list *wl, uint32_t *out_items, uint32_t *out_bytes);

/* Arena word list helpers */
zh_word *zh_wl_push(zh_word_list *wl);
zh_syl  *zh_word_add_syl(zh_word_list *wl, zh_word *w, const zh_syl *sy);

#endif /* CLARUS_ZH_INT_H */
