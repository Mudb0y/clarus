/*
 * lang/ko/src/ko.h -- Korean (kokr, 0x000A0000) script-converter text front end.
 *
 * Pipeline stages:
 *   1. decode.c  -- CP949/UHC (code_set 0, WHATWG index-euc-kr) and UTF-16LE (code_set 8) to Unicode
 *                   scalars with caller byte offsets; UTF-8 cell reader for CLDR tables.
 *   2. hanja.c   -- Unihan kHangul lookup (table/hanja) and Sino-Korean 두음법칙 / 不 alternation.
 *   3. num.c     -- Numerals, dates, colon times, native/Sino counters, currencies, %, ℃, fractions.
 *   4. latin.c   -- Latin letter spelling vs direct reading, Compatibility Jamo, symbols.
 *   5. phon.c    -- Hangul Jamo decomposition, ordered cross-syllable Korean phonology, word stress.
 *   6. phrase.c  -- Prosodic phrase/word codes and 30/110/250/600 ms boundary pause rules.
 *   7. ko.c      -- clarus_lang_ops, user dictionary hooks, -A/-ctl handling, stretch/unit construction.
 */
#ifndef CLARUS_KO_H
#define CLARUS_KO_H

#include "base/arena.h"
#include "base/base.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/pron.h"
#include "utt/utt.h"

extern const clarus_lang_ops clarus_ko_lang_ops;

/* Cached phoneme inventory indices for Korean (lang/kokr/data/phones.tsv). */
typedef struct ko_ph {
    uint16_t a, A, e, E, i, I, o, O, u, U;
    uint16_t y, w, W;
    uint16_t k, t, p, c, g, d, b, J;
    uint16_t kh, th, ph, ch;
    uint16_t kk, tt, pp, ss, SS, cc;
    uint16_t s, S, n, m, ng, r, l, h;
} ko_ph;

/* Cached table descriptors and prosodic code values loaded at ko_open. */
typedef struct ko_tables {
    const clarus_pk_table *euckr, *hanja;
    const clarus_pk_table *cldr_spell, *cldr_sym, *cldr_months, *cldr_days;
    const clarus_pk_table *cldr_cur, *cldr_units, *cldr_annot;
    size_t euckr_n, hanja_n;
    size_t cldr_spell_n, cldr_sym_n, cldr_months_n, cldr_days_n;
    size_t cldr_cur_n, cldr_units_n, cldr_annot_n;

    int32_t wa_weak, wa_nuclear, wa_heavy, wa_very_heavy;
    int32_t wt_plain, wt_final, wt_step_low, wt_rise, wt_comma, wt_fall;
    int32_t ws_none, we_none, wb_none;
    int32_t pt_stmt, pt_comma, pt_medial, pt_semi, pt_q, pt_qq, pt_ex, pt_exx;
    int32_t pn_comma, pn_medial, pn_stmt, pn_q, pn_ex, pn_weak;
    int32_t pp_low, pp_high;
    int32_t pb_low, pb_rising;
    int32_t pk_phrase, pk_sentence;
} ko_tables;

/* Decoded Unicode scalar stream with ending byte offset inside the current item. */
typedef struct ko_text {
    uint32_t  *cp;
    uint32_t  *src;
    size_t     n, cap;
    clarus_arena *arena;
} ko_text;

enum {
    KO_SYL_HANJA      = 1u << 0, /* originated from a Hanja character (Sino-Korean rules) */
    KO_SYL_TOKEN      = 1u << 1, /* first syllable after a space inside a prosodic group */
    KO_SYL_NATIVE_NUM = 1u << 2, /* part of native Korean numeral */
    KO_SYL_WORD_SPLIT = 1u << 3, /* begins a new surface word `[...]` without intervening space */
    KO_SYL_NUM        = 1u << 4  /* word is a numeral or numeric counter (w_type=comma) */
};

/* Intermediate Hangul syllable prior to surface phoneme lowering. */
typedef struct ko_syl {
    uint8_t L;     /* 0..18 Choseong, or 0xFF if direct phoneme override */
    uint8_t V;     /* 0..20 Jungseong */
    uint8_t T;     /* 0..27 Jongseong (0 = none) */
    uint8_t flags; /* KO_SYL_* */
    uint8_t n_extra;
    uint16_t raw_cp; /* original Hangul or 0 */
    uint8_t aux_L;   /* auxiliary coda carried if split (unused=0xFF) */
} ko_syl;

/* Lowered syllable ready for clarus_stretch emission. */
enum { KO_MAX_SYL_PH = 6 };
typedef struct ko_surf_syl {
    uint16_t ph[KO_MAX_SYL_PH];
    uint8_t  nph;
    uint8_t  stress;
} ko_surf_syl;

/* Maximum words / syllables per Korean stretch buffer (forced close caps are smaller). */
enum {
    KO_MAX_WORDS = 256,
    KO_MAX_SYLS  = 1024
};

/* Surface word produced from text normalization + phonology before prosodic phrasing. */
typedef struct ko_word_buf {
    uint16_t syl0, nsyl;
    uint32_t raw_start, raw_end; /* scalar span [raw_start, raw_end) in decoded ko_text */
    uint8_t  end_L;              /* original last Hangul L before phonology (for particle check) */
    uint8_t  end_V;
    uint8_t  end_T;
    uint8_t  is_pron : 1;        /* came from clarus_pron annotation/dict */
    uint8_t  is_letter : 1;      /* came from letter/symbol spelling */
    uint8_t  from_hanja : 1;
    uint8_t  unspaced_next : 1;  /* no whitespace after this word before next word */
    uint8_t  adv_pause : 1;      /* lexical/particle adverbial 30ms trigger after word */
    uint8_t  obj_comma : 1;      /* -을/-를 object marker (w_type=comma, p_nuclear=comma, p_phrase=low) */
    uint8_t  after_len;
    char     after[16];
    uint8_t  punct_bk;           /* CLARUS_BK_* if followed by punctuation */
    bool     punct_end;          /* sentence ending punctuation */
    bool     punct_ellipsis;     /* ... or similar rising interior boundary */
    int16_t  accent_override;    /* -1 if default, else explicit w_accent */
    int8_t   level;              /* report emphasis level (default 1) */
} ko_word_buf;

/* Helper buffer for building sequences of Hangul syllables cleanly in an arena. */
typedef struct ko_syl_vec {
    ko_syl    *v;
    size_t     n, cap;
    clarus_arena *arena;
} ko_syl_vec;

/* ---- decode.c ---- */
void ko_tables_init(const clarus_langdata *L, ko_tables *tb);
int  ko_ph_init(const clarus_langdata *L, ko_ph *ph);
int  ko_decode(const ko_tables *tb, int code_set, const uint8_t *s, size_t n, uint32_t src0,
               ko_text *out, bool *bom_seen);
uint32_t ko_utf8_next(const uint8_t *s, size_t n, size_t *pos);
int  ko_append_utf8_hangul(ko_syl_vec *out, const uint8_t *utf8, size_t len, uint8_t flags);
bool ko_is_ws(uint32_t cp);
bool ko_is_hangul(uint32_t cp);
bool ko_is_compat_jamo(uint32_t cp);
bool ko_is_hanja(uint32_t cp);
bool ko_is_ascii_alpha(uint32_t cp);
bool ko_is_ascii_digit(uint32_t cp);
uint32_t ko_norm_fullwidth(uint32_t cp);
int  ko_syl_push(ko_syl_vec *v, uint8_t L, uint8_t V, uint8_t T, uint8_t flags);
int  ko_syl_push_cp(ko_syl_vec *v, uint32_t cp, uint8_t flags);

/* ---- hanja.c ---- */
uint32_t ko_hanja_base(const ko_tables *tb, uint32_t cp);
int  ko_hanja_convert(const ko_tables *tb, const uint32_t *cps, size_t n, ko_syl_vec *out);

/* ---- num.c ---- */
int  ko_num_sino_word(uint64_t val, ko_syl_vec *out);
int  ko_num_native_attr(uint32_t val, ko_syl_vec *out);
int  ko_num_native_noun(uint32_t val, ko_syl_vec *out);
size_t ko_split_unit_particle(const uint32_t *cps, size_t n);
bool ko_is_native_counter(const uint32_t *cps, size_t n);
size_t ko_try_number_span(const ko_tables *tb, const uint32_t *cps, size_t n,
                          ko_syl_vec *out, bool *need_split_word);

/* ---- latin.c ---- */
int  ko_latin_token(const ko_ph *ph, const uint32_t *cps, size_t n, clarus_arena *a,
                    ko_surf_syl *out_syls, size_t *out_nsyl, bool *out_is_letter, ko_syl_vec *out_hg);
int  ko_compat_jamo_read(uint32_t cp, ko_syl_vec *out);
int  ko_symbol_read(const ko_tables *tb, uint32_t cp, ko_syl_vec *out);

/* ---- phon.c ---- */
void ko_phon_apply(ko_syl *syls, size_t n);
void ko_phon_realise(const ko_ph *ph, const ko_syl *syls, size_t n,
                     ko_surf_syl *out, bool stress_word_boundaries);
void ko_stress_word(ko_surf_syl *syls, size_t n);

/* ---- phrase.c ---- */
void ko_phrase_classify_word(const uint32_t *word_cps, size_t wn, ko_word_buf *w);
void ko_phrase_assign_stretch(const ko_tables *tb, clarus_stretch *s, const ko_word_buf *wb,
                              bool ended, uint8_t close_bk, const char *close_mark, bool close_ellipsis);

#endif /* CLARUS_KO_H */
