/*
 * text/front_int.h -- shared internals for the shared front end (front.c, front_unit.c).
 * Not a public contract: nothing outside src/text/front*.c includes it.
 */
#ifndef CLARUS_FRONT_INT_H
#define CLARUS_FRONT_INT_H

#include <string.h>

#include "text/annot.h"
#include "text/dict.h"
#include "text/front.h"

enum {
    FR_DEPTH_MAX   = 6,         /* replacement text inside replacement text                       */
    FR_MATCH_MAX   = CLARUS_DICT_MATCH_MAX,
    FR_MODE_ANN    = CLARUS_FRONT_MODE_TOKEN,     /* the pause mode's annotation and its space        */
    FR_MODE_ANN_AT_END = 5,     /* byte/char offset added by the implicit trailing pause
                                   annotation beyond the last word's own count                    */
    FR_MARK_MAX    = 15,        /* the longest mark a break keeps (the report prints a whole group)  */
    FR_UNITS_STEPS = 1 << 22    /* a budget on the work of one unit: every loop is bounded         */
};

/* Bits of a skip mask: bit v is volume v (CLARUS_DICT_MAIN ...). */
#define FR_SKIP(v) (1u << (v))

typedef struct fr_word {
    const uint8_t *letters;
    uint32_t       n;
    uint32_t       flags;           /* CLARUS_EW_* */
    uint8_t        has_pron;
    uint8_t        shape;
    clarus_pron       pron;            /* arrays in the unit's arena */
    int32_t        chars;
    uint32_t       src_off, src_len;
    uint8_t        cap;             /* its text began with a capital letter (clarus_front_word_text) */
} fr_word;

typedef struct fr_break {
    uint8_t  kind, pause, in_phrase;
    uint8_t  mark[FR_MARK_MAX + 1]; /* the punctuation the report prints after the word */
    uint8_t  text[CLARUS_PAUSE_TEXT_N];
    int32_t  ms, chars;
    int32_t  ctl;                   /* index into the unit's items, or -1 */
} fr_break;

enum { FR_EV_WORD = 0, FR_EV_BREAK, FR_EV_CTL };
typedef struct fr_ev { uint8_t type; uint32_t idx; } fr_ev;

/* A token taken in by the reader. */
typedef struct fr_tok {
    clarus_tok        t;               /* what a hook sees (text tokens) */
    const clarus_ctl *ctl;             /* a control item (then t.s is NULL) */
    uint32_t       c_start, c_end;  /* the count before the token's own bytes, and at its end */
    uint32_t       c_word_end;      /* the count at the end of its body (differs in pause mode 2) */
    uint32_t       u_len;           /* what it counts while it waits */
    uint32_t       ws_after;        /* the white space after it as written (every space counts) */
    uint32_t       after_item, after_off;       /* where the input stands after it */
    uint8_t        no_chars;        /* a pause made by it has no count (an annotation tight against text) */
    uint8_t        mode_ann;        /* pause mode 2 writes its annotation before this token's marks */
    uint8_t        virt;            /* the pause mode's annotation at the end of the text */
    uint8_t        followed_by_space;
} fr_tok;

struct clarus_front {
    const clarus_lang      *lang;
    const clarus_langdata  *L;
    clarus_lang_env         env;
    const clarus_front_ops *hooks;
    void                *user;
    /* between units */
    uint32_t             head_n, head_c;    /* a closing setting heads the next unit: N, and chars */
    /* in a unit */
    clarus_arena           *a;
    const clarus_unit_in   *in;
    clarus_text_state       ts;
    uint8_t              ts_pause_mode;     /* the pause mode at the start of the unit */
    unsigned             skip;              /* volumes replacement text may not be looked in */
    int                  depth;
    bool                 failed_nomem;

    fr_word  *word;   uint32_t nword, cap_word;
    fr_break *brk;    uint32_t nbrk, cap_brk;
    clarus_ctl  *ctl;    uint32_t nctl, cap_ctl;
    fr_ev    *ev;     uint32_t nev, cap_ev;

    /* the token being worked on */
    const fr_tok *cur;
    uint32_t      cur_word0;                /* nword when it began */
    uint32_t      cur_marks;                /* marks kept with it */
    uint32_t      cur_len_override;
    bool          has_len_override;
    uint8_t       pending_shape;
    bool          xclose;                   /* a closing setting inside a translation */
    clarus_ctl       xclose_ctl;

    uint32_t      cur_c_end;                /* the count at the end of what the token was read as */
    uint32_t      cur_brk0;                 /* nbrk when it began */
    uint32_t      tok_word0;                /* nword when the (replacement) token being read began */
    const clarus_tok *tok_src;                 /* that token, for the capital of a word */
    uint32_t      tok_pos;                  /* how far into it the words emitted have been found */
    struct fr_rs *rs;                       /* the unit reader's state while a unit is read */
    clarus_tok       prev;                     /* the text token worked on before the current one */
    bool          has_prev;
    fr_tok       *cons;                     /* tokens the current one's reading consumed */
    uint32_t      ncons, cap_cons;

    bool          in_fallback;
    bool          stop_used;               /* a carried key with its full stop took the token */
    bool          cancelled_seen;
    uint32_t      steps;
};

/* ---- vectors in the unit's arena ------------------------------------------------------------ */

static inline void *fr_grow(clarus_arena *a, void *old, uint32_t n, uint32_t *cap, size_t size)
{
    if (n < *cap)
        return old;
    {
        uint32_t ncap = *cap == 0 ? 16 : *cap * 2;
        void *p = clarus_arena_alloc(a, (size_t)ncap * size, 8);

        if (p == NULL)
            return NULL;
        if (n != 0)
            memcpy(p, old, (size_t)n * size);
        *cap = ncap;
        return p;
    }
}

#define FR_APPEND(fe, arr, n, cap, T) \
    ((fe)->arr = fr_grow((fe)->a, (fe)->arr, (fe)->n, &(fe)->cap, sizeof(T)), \
     (fe)->arr == NULL ? NULL : &(fe)->arr[(fe)->n++])

/* ---- shared between the two files ------------------------------------------------------------ */

bool fr_is_space(const clarus_langdata *L, uint8_t b);
bool fr_is_mark_byte(const clarus_langdata *L, uint8_t b);
uint32_t fr_body_len(const clarus_langdata *L, const uint8_t *s, uint32_t len);
const char *fr_break_name(int kind);

/* The language ops' next_unit (front_unit.c). */
int fr_next_unit(clarus_lang_state *st, const clarus_unit_in *in, clarus_arena *a, clarus_unit_out *out);

/* One text token through the dictionaries and the language's reading (front.c). */
int fr_token(clarus_front *fe, const clarus_tok *tok, unsigned skip, int depth);
/* One control item met in the stream or in replacement text (front.c). origin 1: replacement text. */
int fr_ctl(clarus_front *fe, const clarus_ctl *c, int origin, int32_t chars);
/* The pause kinds the mark of a token makes by default, and the marks of a token a hook did not read. */
int fr_default_marks(clarus_front *fe, const uint8_t *punct, uint32_t n);

#endif /* CLARUS_FRONT_INT_H */
