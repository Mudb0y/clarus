/*
 * lang/ja/src/ja.h -- internal interface for the Japanese text converter (jajp).
 *
 * Implements its own pipeline directly (outside the shared Western front end):
 *   decode.c   Shift_JIS / EUC-JP / ISO-2022-JP decoding and kana/ASCII normalization
 *   lattice.c  Viterbi morphological lattice segmentation over UniDic tables
 *   kana.c     kana-to-mora phonological conversion
 *   number.c   numeric and counter phrase generation
 *   latin.c    Latin-letter spelling using dictionary katakana names
 *   phrase.c   accent-phrase grouping and pitch-accent combination rules
 *   unit.c     utterance unit segmentation, predicted pauses, and stretch construction
 */
#ifndef CLARUS_JA_H
#define CLARUS_JA_H

#include "base/arena.h"
#include "base/base.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "utt/utt.h"

/* ---- text ------------------------------------------------------------------------------------- */

typedef struct ja_text {
    uint32_t  *cp;          /* scalars                                                         */
    uint32_t  *src;         /* where each ends: the offset in its item of the byte after it     */
    size_t     n, cap;
    clarus_arena *arena;
} ja_text;

/* decode.c. Appends the characters of s[0..n), in the code set `code_set` (bits 8 to 15 of the
   language word: 0 Shift_JIS, 1 EUC-JP, 2 to 4 ISO-2022-JP); s[0] is byte src0 of its item, and
   each character's src is the offset after its last byte. 0 or CLARUS_E_NOMEM. */
int ja_decode(const clarus_langdata *L, int code_set, const uint8_t *s, size_t n, uint32_t src0,
              ja_text *out, uint32_t *nsrc);
/* Normalizes full-width ASCII to ASCII and half-width katakana (with voicing marks) to full-width, from `from`. */
int ja_normalise(ja_text *t, size_t from);

/* ---- the dictionary and the lattice (lattice.c) ------------------------------------------------ */

typedef struct ja_dict {
    const clarus_pk_table *dict, *cls, *conn, *unk, *chars;
    size_t dict_n, cls_n, conn_n, unk_n, chars_n;
    uint32_t nleft;         /* number of left classes in a row of connection costs              */
    bool binary_costs;      /* dense right classes and two-byte costs in the bundled table     */
    const uint8_t *accents; /* compact dictionary only: offsets then shared accent strings       */
    size_t accent_bytes;
    uint16_t naccents;
    unsigned off;           /* optional rule-disable mask (JA_CV_*; 0 in normal builds)         */
} ja_dict;

/* Optional rule toggles (JA_CV_* bitmask; zero in normal builds). */
enum {
    JA_CV_ADDRESS = 1u << 0,    /* only the final particles of address are phrases of their own     */
    JA_CV_SAHEN   = 1u << 1,    /* a verbal noun and suru are one phrase                            */
    JA_CV_TE      = 1u << 2,    /* an auxiliary verb joins a te form that has no accent             */
    JA_CV_CASEWA  = 1u << 3,    /* ni-wa, de-wa, ni-mo: the accent on the case particle             */
    JA_CV_NAMES   = 1u << 4,    /* a foreign name in katakana: the loanword accent                  */
    JA_CV_PAUSES  = 1u << 5,    /* the converter's pauses after wa and de only                      */
    JA_CV_BEING   = 1u << 6,    /* dekiru and nai at the head of a phrase lean, as suru and aru do   */
    JA_CV_TTE     = 1u << 7,    /* tte: the accent on the mora before it                            */
    JA_CV_TO      = 1u << 8,    /* to after a predicate with no accent: on the predicate's last mora */
    JA_CV_TERU    = 1u << 9,    /* teru, teta (te-aux said short): on their first mora              */
    JA_CV_JOIN    = 1u << 10    /* such a verb after a phrase with no accent joins it                */
};

int ja_dict_open(const clarus_langdata *L, ja_dict *d);

/* What a word of the path is, as the parts after the lattice need it. */
enum {
    JA_UNKNOWN = 1u << 0,   /* not in the dictionary: a word of its character class            */
    JA_DIGITS  = 1u << 1,   /* a run of digits                                                  */
    JA_LATIN   = 1u << 2    /* a run of Latin letters                                           */
};

typedef struct ja_morph {
    uint32_t b, e;          /* its characters in the text                                       */
    uint16_t lc, rc;        /* its classes                                                      */
    int32_t  cost;
    uint8_t  flags;         /* JA_*                                                             */
    bool     compact;       /* one byte per kana in pron, relative to CLARUS_PK_KANA          */
    char     tag[4];        /* part-of-speech tag                                               */
    const uint8_t *feat;    /* its left class's features: part of speech, conjugation, form     */
    size_t   nfeat;
    const uint8_t *pron;    /* katakana bytes; NULL: the written form's own kana                */
    size_t   npron;
    int      atype;         /* UniDic's accent type (the first where it gives several), -1 none */
    const uint8_t *acon;    /* the accent combination type, as the table writes it              */
    size_t   nacon;
    const uint8_t *amod;
    size_t   namod;
} ja_morph;

/* The cheapest path over t->cp[b..e). Appends the words to *out (an arena array that grows),
   *n words. 0, CLARUS_E_NOMEM or CLARUS_E_LIMIT. */
int ja_lattice(const ja_dict *d, const ja_text *t, size_t b, size_t e, clarus_arena *a,
               ja_morph **out, size_t *n);

/* The features of a class as the table writes them, and the field k (0 to 6) of them. */
bool ja_feat_field(const uint8_t *feat, size_t n, int k, const uint8_t **f, size_t *fn);
bool ja_feat_is(const ja_morph *m, int k, const char *s);
bool ja_dict_best(const ja_dict *d, const uint32_t *cp, size_t n, ja_morph *out);

/* ---- morae (kana.c) ---------------------------------------------------------------------------- */

enum { JA_MORA_PLAIN = 0, JA_MORA_N, JA_MORA_Q, JA_MORA_LONG };

typedef struct ja_mora {
    uint8_t kind;           /* JA_MORA_*                                                         */
    uint8_t nph;            /* phonemes of a plain mora: onset and vowel (at most three)         */
    int16_t ph[3];
} ja_mora;

/* The table keys below are independent of the IDs in a voice pack.
   Keep the five long vowels in the same order as their short forms. */
#define JA_PHONES(X) \
    X(a) X(i) X(u) X(e) X(o) X(A) X(I) X(U) X(E) X(O) X(N) \
    X(k) X(g) X(t) X(d) X(p) X(b) X(s) X(z) X(S) X(h) X(f) X(tS) X(ts) X(dZ) X(m) X(n) X(r) X(y) X(w)

#define JA_SLOT(symbol) JA_##symbol,
enum ja_phone { JA_none, JA_PHONES(JA_SLOT) JA_PHONE_COUNT };
#undef JA_SLOT

typedef struct ja_ids {
    int16_t ph[JA_PHONE_COUNT];
} ja_ids;

int ja_ids_open(const clarus_langdata *L, ja_ids *ids);

/* Appends the morae of a katakana (or hiragana) string, given as scalars. Returns the number
   appended, or CLARUS_E_LIMIT if more than cap would be needed. */
int ja_kana_morae(const ja_ids *ids, const uint32_t *k, size_t n, ja_mora *out, size_t cap);
/* Settles the small tsu of a phrase's morae: the consonant each doubles, and those with none to
   double dropped. Returns the new count. */
int ja_morae_close(const ja_ids *ids, ja_mora *mo, int n);
/* Readings have either one byte per kana or UTF-8. */
int ja_kana_bytes(const ja_ids *ids, const uint8_t *s, size_t n, bool compact, ja_mora *out, size_t cap);
static inline int ja_reading_morae(const ja_ids *ids, const ja_morph *m, ja_mora *out, size_t cap)
{
    return ja_kana_bytes(ids, m->pron, m->npron, m->compact, out, cap);
}
bool ja_is_kana(uint32_t c);
bool ja_is_kanji(uint32_t c);

/* ---- phrases (phrase.c) ----------------------------------------------------------------------- */

enum { JA_MAX_MORA = 96 };

typedef struct ja_phrase {
    ja_mora  mora[JA_MAX_MORA];
    int      nmora;
    int      nucleus;       /* the mora after which the pitch falls, from 1; 0 for none          */
    bool     dependent;     /* leans prosodically on the preceding accent phrase                */
    char     ends[8];       /* trailing particle/class key for pause insertion: "wa" "de" "ga"  */
    char     starts[8];     /* initial word class: "adj" "niadv" "adv"                          */
    char     cut[24];       /* boundary tag pair and leading chars ("N|V|...") for diagnostics  */
    uint16_t joins[16];     /* the morae at which a word of its own begins inside it, and ...   */
    char     jtag[16][24];  /* ... the same of the words on either side                          */
    int      njoin;
    uint32_t text_end;      /* the character after its last                                     */
} ja_phrase;

/* Groups the words m[0..n) into accent phrases with their accents and morae, appended to
   *out (*np, at most cap). 0 or an error. */
int ja_phrases(const ja_ids *ids, const ja_dict *d, const ja_text *t, const ja_morph *m, size_t n,
               ja_phrase *out, size_t cap, size_t *np);

/* number.c: the reading of the digits t->cp[b..e) and of the counter after them, as phrases. */
int ja_number(const ja_ids *ids, const ja_dict *d, const ja_text *t, const ja_morph *m, size_t n,
              size_t *used, ja_phrase *out, size_t cap, size_t *np);

/* latin.c: Latin letters read by their Japanese names (the dictionary's), one phrase. */
int ja_latin(const ja_ids *ids, const ja_dict *d, const ja_text *t, size_t b, size_t e, ja_phrase *out);

/* ---- the hooks (unit.c), which lang/jajp/src/lang_jajp.c puts in its table ------------------- */

int  ja_open(const clarus_lang *lang, const clarus_langdata *data, const clarus_lang_env *env, clarus_lang_state **out);
void ja_close(clarus_lang_state *st);
void ja_forget(clarus_lang_state *st);
int  ja_next_unit(clarus_lang_state *st, const clarus_unit_in *in, clarus_arena *a, clarus_unit_out *out);
int  ja_report(clarus_lang_state *st, const clarus_stretch *s, clarus_buf *out);
/* Returns the accent phrases of the last processed unit (valid until the next unit). */
const ja_phrase *ja_last_phrases(const clarus_lang_state *st, size_t *n);
/* Sets the optional rule-disable mask (JA_CV_*). */
void ja_conventions_off(clarus_lang_state *st, unsigned mask);

#endif /* CLARUS_JA_H */
