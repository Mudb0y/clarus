/*
 * lang/ko/src/ko.c -- Korean (kokr, 0x000A0000) script-converter entry point & unit builder.
 *
 * Implements clarus_lang_ops (open, close, forget, next_unit) over the shared engine unit stream:
 *   - Supports code_set 0 (CP949/UHC) and code_set 8 (UTF-16LE, 0x000a0800).
 *   - Enforces utterance splitting (~123 1-syl / ~70 4-syl / 368-629 byte forced breaks).
 *   - Consults user dictionaries (ext, main) via env.dict before rule conversion.
 *   - Handles -A inline pronunciations (`[...]), pauses (`pN), voice/head settings, and
 *     reading-state annotations uniformly.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ko.h"

struct clarus_lang_state {
    const clarus_langdata *L;
    clarus_lang_env        env;
    ko_tables           tb;
    ko_ph               ph;
};

/* Unit forced-break ceilings (bytes, word count, syllable count). */
enum {
    KO_FORCED_WORDS = 123,
    KO_FORCED_SYLS  = 280,
    KO_FORCED_BYTES = 629
};

static int add_ctl_copy(clarus_stretch *s, clarus_arena *a, const clarus_ctl *c)
{
    clarus_ctl cp = *c;

    if (cp.ptr != NULL && cp.len != 0) {
        void *p = clarus_arena_alloc(a, cp.len, 1);
        if (p == NULL)
            return clarus_arena_capped(a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
        memcpy(p, cp.ptr, cp.len);
        cp.ptr = p;
    } else {
        cp.ptr = NULL;
        cp.len = 0;
    }
    return clarus_stretch_add_ctl(s, &cp);
}

static int apply_reading(clarus_text_state *ts, const clarus_ctl *c)
{
    switch (c->kind) {
    case CLARUS_C_TEXT_MODE:    ts->text_mode = (uint8_t)c->value; return 1;
    case CLARUS_C_NUMBER_MODE:  ts->number_mode = (uint8_t)c->value; return 1;
    case CLARUS_C_ABBREV:       ts->abbreviations = (uint8_t)c->value; return 1;
    case CLARUS_C_PHRASE_PRED:  ts->phrase_prediction = (uint8_t)c->value; return 1;
    case CLARUS_C_BUILTIN_DICT: ts->builtin_dict = (uint8_t)c->value; return 1;
    case CLARUS_C_PAUSE_MODE:   ts->pause_mode = (uint8_t)c->value; return 1;
    case CLARUS_C_ROMANISER:    ts->romaniser = (uint8_t)c->value; return 1;
    case CLARUS_C_CLARITY:      ts->clarity = (uint8_t)c->value; return 1;
    default:                 return 0;
    }
}

static int ko_open(const clarus_lang *lang, const clarus_langdata *data, const clarus_lang_env *env,
                   clarus_lang_state **out)
{
    clarus_lang_state *st;
    int rc;

    (void)lang;
    if (data == NULL || out == NULL)
        return CLARUS_E_ARG;
    *out = NULL;
    st = calloc(1, sizeof *st);
    if (st == NULL)
        return CLARUS_E_NOMEM;
    st->L = data;
    if (env != NULL)
        st->env = *env;
    ko_tables_init(data, &st->tb);
    if ((rc = ko_ph_init(data, &st->ph)) != 0) {
        free(st);
        return rc;
    }
    *out = st;
    return 0;
}

static void ko_close(clarus_lang_state *st)
{
    free(st);
}

static void ko_forget(clarus_lang_state *st)
{
    (void)st;
}

/* Length in decoded scalars of punctuation at cps[0..n). */
static size_t punct_at(const uint32_t *cps, size_t n, uint8_t *bk_out, bool *is_end,
                       bool *is_ellipsis, char mark_out[8])
{
    uint32_t c;

    *is_end = false;
    *is_ellipsis = false;
    mark_out[0] = '\0';
    if (n == 0)
        return 0;
    c = ko_norm_fullwidth(cps[0]);

    /* Ellipsis ... or .. or U+2026 */
    if (cps[0] == 0x2026u) {
        size_t len = 1;
        while (len < n && cps[len] == 0x2026u)
            len++;
        *bk_out = CLARUS_BK_COMMA;
        *is_ellipsis = true;
        strcpy(mark_out, "...");
        return len;
    }
    if (c == '.' && n >= 2 && ko_norm_fullwidth(cps[1]) == '.') {
        size_t len = 2;
        while (len < n && ko_norm_fullwidth(cps[len]) == '.')
            len++;
        *bk_out = CLARUS_BK_COMMA;
        *is_ellipsis = true;
        strcpy(mark_out, "...");
        return len;
    }

    if (c == '.' || c == '!' || c == '?') {
        size_t len = 1;
        if (c == '.' && n > 1 &&
            (ko_is_ascii_digit(ko_norm_fullwidth(cps[1])) || ko_is_ascii_alpha(ko_norm_fullwidth(cps[1]))))
            return 0;
        while (len < n) {
            uint32_t nx = ko_norm_fullwidth(cps[len]);
            if (nx == '.' || nx == '!' || nx == '?')
                len++;
            else
                break;
        }
        *bk_out = CLARUS_BK_SENTENCE;
        *is_end = true;
        if (c == '?' && len >= 2)
            strcpy(mark_out, "??");
        else if (c == '!' && len >= 2)
            strcpy(mark_out, "!!");
        else {
            mark_out[0] = (char)c;
            mark_out[1] = '\0';
        }
        return len;
    }
    if (c == ':' || c == ';') {
        *bk_out = (c == ';') ? CLARUS_BK_SEMICOLON : CLARUS_BK_SENTENCE;
        *is_end = true;
        mark_out[0] = (char)c;
        mark_out[1] = '\0';
        return 1;
    }
    if (c == ',') {
        *bk_out = CLARUS_BK_COMMA;
        strcpy(mark_out, ",");
        return 1;
    }
    if (cps[0] == 0x3002u) { /* 。 */
        *bk_out = CLARUS_BK_SENTENCE;
        *is_end = true;
        strcpy(mark_out, ".");
        return 1;
    }
    if (cps[0] == 0x3001u) { /* 、 */
        *bk_out = CLARUS_BK_COMMA;
        strcpy(mark_out, ",");
        return 1;
    }
    return 0;
}

static bool is_decorative_punct(uint32_t cp)
{
    uint32_t c = ko_norm_fullwidth(cp);
    return c == '"' || c == '\'' || c == '(' || c == ')' || c == '[' || c == ']' ||
           c == '{' || c == '}' || c == '<' || c == '>' ||
           cp == 0x00B7u || /* middle dot interpunct · */
           cp == 0x2018u || cp == 0x2019u || cp == 0x201Cu || cp == 0x201Du ||
           cp == 0x300Cu || cp == 0x300Du || cp == 0x300Eu || cp == 0x300Fu ||
           cp == 0x300Au || cp == 0x300Bu || cp == 0x3008u || cp == 0x3009u ||
           cp == 0x3010u || cp == 0x3011u || cp == 0xFF62u || cp == 0xFF63u;
}

/* Word work state passed to emission helpers to keep stack usage minimal. */
typedef struct ko_build_ctx {
    const clarus_langdata *L;
    const ko_tables    *tb;
    const ko_ph        *ph;
    clarus_stretch        *s;
    clarus_arena          *a;
    ko_word_buf        *wb;
    ko_surf_syl        *surf;
    uint32_t            pending_ctl0, pending_nctl;
    uint16_t            pending_brk0, pending_nbrk;
    uint32_t            tokens; /* count before grouping for forced stretch breaks */
    int16_t             next_accent;
    int8_t              next_level;
} ko_build_ctx;

static int emit_surf_word(ko_build_ctx *ctx, const ko_surf_syl *syls, size_t nsyl,
                          const ko_word_buf *meta)
{
    clarus_stretch *s = ctx->s;
    int pi, wi;
    clarus_word *w;
    clarus_phrase *p;

    if (nsyl == 0 || s->nword >= KO_MAX_WORDS || s->nsyl + nsyl > KO_MAX_SYLS)
        return 0;
    if ((pi = clarus_stretch_add_phrase(s)) < 0)
        return pi;
    if ((wi = clarus_stretch_add_word(s)) < 0)
        return wi;

    p = &s->phrase[pi];
    p->word0 = (uint16_t)wi;
    p->nword = 1;

    w = &s->word[wi];
    w->phrase = (uint16_t)pi;
    w->syl0 = (uint16_t)s->nsyl;
    w->chars = CLARUS_NO_CHARS;
    w->chars_src = CLARUS_NO_CHARS;
    w->ctl0 = (uint16_t)ctx->pending_ctl0;
    w->nctl = (uint16_t)ctx->pending_nctl;
    w->nbrk_before = (uint8_t)ctx->pending_nbrk;
    w->brk_before = ctx->pending_nbrk != 0 ? ctx->pending_brk0 : 0;
    w->level = ctx->next_level;
    w->accent = ctx->next_accent;
    if (meta->is_pron)
        w->flags |= CLARUS_W_PRON;
    if (meta->is_letter)
        w->flags |= CLARUS_W_LETTER;

    ctx->wb[wi] = *meta;
    ctx->wb[wi].level = ctx->next_level;
    if (ctx->next_accent != ctx->tb->wa_nuclear)
        ctx->wb[wi].accent_override = ctx->next_accent;
    else
        ctx->wb[wi].accent_override = -1;

    for (size_t y = 0; y < nsyl; y++) {
        int yi = clarus_stretch_add_syl(s);
        clarus_syl *sy;
        if (yi < 0)
            return yi;
        sy = &s->syl[yi];
        sy->word = (uint16_t)wi;
        sy->phone0 = (uint16_t)s->nphone;
        sy->stress = syls[y].stress;
        sy->tone = 0;
        sy->nphone = syls[y].nph;
        w->nsyl++;
        for (uint8_t k = 0; k < syls[y].nph; k++) {
            int p_id = clarus_stretch_add_phone(s);
            if (p_id < 0)
                return p_id;
            s->phone[p_id].ph = syls[y].ph[k];
            s->phone[p_id].syl = (uint16_t)yi;
        }
    }

    ctx->next_accent = (int16_t)ctx->tb->wa_nuclear;
    ctx->next_level = 1;
    ctx->pending_ctl0 = s->nctl;
    ctx->pending_nctl = 0;
    ctx->pending_nbrk = 0;
    return wi;
}

static int emit_pron(ko_build_ctx *ctx, const clarus_pron *pr, bool is_pron_annot)
{
    ko_word_buf meta;
    size_t ns = pr->nsyl < 64 ? pr->nsyl : 64;

    memset(&meta, 0, sizeof meta);
    meta.is_pron = is_pron_annot ? 1u : 0u;
    meta.accent_override = -1;
    for (size_t y = 0; y < ns; y++) {
        ko_surf_syl *sy = &ctx->surf[y];
        uint8_t np = pr->syl[y].nphone < KO_MAX_SYL_PH ? pr->syl[y].nphone : KO_MAX_SYL_PH;
        memset(sy, 0, sizeof *sy);
        sy->nph = np;
        for (uint8_t k = 0; k < np; k++)
            sy->ph[k] = pr->phone[pr->syl[y].phone0 + k];
    }
    ko_stress_word(ctx->surf, ns);
    return emit_surf_word(ctx, ctx->surf, ns, &meta);
}

static int emit_syl_vec(ko_build_ctx *ctx, ko_syl_vec *hg, const uint32_t *word_cps,
                        size_t wn, bool is_letter, bool from_hanja)
{
    size_t w0 = 0;

    if (hg->n == 0)
        return 0;
    ko_phon_apply(hg->v, hg->n);
    ko_phon_realise(ctx->ph, hg->v, hg->n, ctx->surf, true);

    while (w0 < hg->n) {
        size_t w1 = w0 + 1;
        ko_word_buf meta;
        int wi;

        while (w1 < hg->n && (hg->v[w1].flags & KO_SYL_WORD_SPLIT) == 0)
            w1++;
        memset(&meta, 0, sizeof meta);
        meta.is_letter = is_letter ? 1u : 0u;
        meta.from_hanja = from_hanja ? 1u : 0u;
        meta.accent_override = -1;
        if (w1 < hg->n)
            meta.unspaced_next = 1;
        if (w0 == 0 && w1 == hg->n && wn > 0)
            ko_phrase_classify_word(word_cps, wn, &meta);
        else if (hg->n - w0 > 0) {
            uint32_t tail_cps[64];
            size_t tn = (w1 - w0) < 64 ? (w1 - w0) : 64;
            for (size_t i = 0; i < tn; i++)
                tail_cps[i] = hg->v[w0 + i].raw_cp;
            ko_phrase_classify_word(tail_cps, tn, &meta);
        }
        if ((hg->v[w0].flags & KO_SYL_NUM) != 0)
            meta.obj_comma = 1;
        wi = emit_surf_word(ctx, ctx->surf + w0, w1 - w0, &meta);
        if (wi < 0)
            return wi;
        w0 = w1;
    }
    return 0;
}

static int append_30ms_break(ko_build_ctx *ctx)
{
    clarus_stretch *s = ctx->s;
    int bi;

    if (s->nword == 0 || ctx->pending_nbrk > 0)
        return 0;
    bi = clarus_stretch_add_break(s);
    if (bi < 0)
        return bi;
    s->brk[bi].kind = CLARUS_BK_PREDICTED;
    s->brk[bi].pause = CLARUS_PAUSE_BOUNDARY;
    s->brk[bi].in_phrase = 0;
    s->brk[bi].phrase = CLARUS_NONE;
    s->brk[bi].after_word = (uint16_t)(s->nword - 1);
    s->brk[bi].ctl = CLARUS_NONE;
    s->brk[bi].ms = CLARUS_MS_MODEL;
    s->brk[bi].chars = CLARUS_NO_CHARS;
    ctx->pending_brk0 = (uint16_t)bi;
    ctx->pending_nbrk = 1;
    return 0;
}

static size_t split_unit_particle(const uint32_t *cps, size_t n)
{
    static const char *const UNITS[] = {
        "피트", "미터", "킬로", "센티", "달러", "유로",
        "년", "월", "일", "시", "분", "초", "개", "살", "달", "권", "장", "대", "번", "층", "도", "원"
    };
    static const char *const SUFS[] = {
        "입니다", "이에요", "이야", "이다", "에서", "부터", "까지", "으로",
        "에", "은", "는", "이", "가", "을", "를", "로", "도", "만", "야", "째", "과", "와", "의"
    };
    for (size_t i = 0; i < sizeof UNITS / sizeof UNITS[0]; i++) {
        const uint8_t *p = (const uint8_t *)UNITS[i];
        size_t ulen = strlen(UNITS[i]), pos = 0, ucnt = 0;
        bool ok = true;
        while (pos < ulen) {
            uint32_t c = ko_utf8_next(p, ulen, &pos);
            if (ucnt >= n || cps[ucnt] != c) {
                ok = false;
                break;
            }
            ucnt++;
        }
        if (!ok || ucnt >= n)
            continue;
        for (size_t j = 0; j < sizeof SUFS / sizeof SUFS[0]; j++) {
            const uint8_t *sp = (const uint8_t *)SUFS[j];
            size_t slen = strlen(SUFS[j]), spos = 0, scnt = 0;
            bool sok = true;
            while (spos < slen) {
                uint32_t c = ko_utf8_next(sp, slen, &spos);
                if (ucnt + scnt >= n || cps[ucnt + scnt] != c) {
                    sok = false;
                    break;
                }
                scnt++;
            }
            if (sok && ucnt + scnt == n)
                return ucnt;
        }
    }
    return 0;
}

/* A short stretch of ordinary Hangul shares one stress pattern. Run
   sandhi on its syllables together, including at a space. Keep explicit
   readings, numbers, symbols and punctuation outside the group. */
enum { KO_GROUP_SYLS = 18 };

static int flush_group(ko_build_ctx *ctx, ko_syl_vec *group)
{
    if (!group->n)
        return 0;
    int rc = emit_syl_vec(ctx, group, NULL, 0, false, false);
    group->n = 0;
    return rc;
}

static int process_decoded_text(ko_build_ctx *ctx, clarus_lang_state *st, const clarus_text_state *ts,
                                const ko_text *dec, unsigned code_set, const uint8_t *raw_item,
                                size_t raw_start, size_t *pos_out, bool *ended_out,
                                uint8_t *close_bk, char close_mark[8], bool *close_ellipsis)
{
    size_t p = 0;
    size_t n = dec->n;
    const uint32_t *cps = dec->cp;
    ko_syl_vec group = { NULL, 0, 0, ctx->a };

    while (p < n && !*ended_out) {
        uint8_t bk = 0;
        bool is_end = false, is_ellip = false;
        char mk[8];
        size_t pl;

        if (st->env.cancelled != NULL && st->env.cancelled(st->env.ctx))
            return CLARUS_E_CANCELLED;

        if (group.n && (cps[p] != ' ' || p + 1 >= n || !ko_is_hangul(cps[p + 1]))) {
            int rc = flush_group(ctx, &group);
            if (rc != 0)
                return rc;
        }
        while (p < n && (ko_is_ws(cps[p]) || is_decorative_punct(cps[p])))
            p++;
        if (p >= n)
            break;

        if ((pl = punct_at(cps + p, n - p, &bk, &is_end, &is_ellip, mk)) != 0) {
            if (ctx->s->nword > 0) {
                clarus_word *lw = &ctx->s->word[ctx->s->nword - 1];
                ko_word_buf *lwb = &ctx->wb[ctx->s->nword - 1];
                int bi = clarus_stretch_add_break(ctx->s);
                if (bi < 0)
                    return bi;
                ctx->s->brk[bi].kind = bk;
                ctx->s->brk[bi].pause = CLARUS_PAUSE_BOUNDARY;
                ctx->s->brk[bi].in_phrase = 0;
                ctx->s->brk[bi].phrase = CLARUS_NONE;
                ctx->s->brk[bi].after_word = (uint16_t)(ctx->s->nword - 1);
                ctx->s->brk[bi].ctl = CLARUS_NONE;
                ctx->s->brk[bi].ms = CLARUS_MS_MODEL;
                ctx->s->brk[bi].chars = CLARUS_NO_CHARS;
                snprintf((char *)ctx->s->brk[bi].text, CLARUS_PAUSE_TEXT_N, "%s", mk);
                snprintf((char *)lw->after, sizeof lw->after, "%s", mk);
                snprintf(lwb->after, sizeof lwb->after, "%s", mk);
                lwb->punct_bk = bk;
                lwb->punct_end = is_end;
                lwb->punct_ellipsis = is_ellip;
                if (is_end) {
                    *ended_out = true;
                    *close_bk = bk;
                    *close_ellipsis = is_ellip;
                    snprintf(close_mark, 8, "%s", mk);
                    ctx->s->brk_final = (uint16_t)bi;
                } else {
                    if (ctx->pending_nbrk == 0)
                        ctx->pending_brk0 = (uint16_t)bi;
                    ctx->pending_nbrk++;
                }
            }
            p += pl;
            while (p < n && (ko_is_ws(cps[p]) || is_decorative_punct(cps[p])))
                p++;
            if (*ended_out)
                break;
            continue;
        }

        /* Check forced break before emitting next token if stretch already exceeds limits. */
        if (ctx->tokens >= KO_FORCED_WORDS - 4 || ctx->s->nword >= KO_FORCED_WORDS - 4 ||
            ctx->s->nsyl + group.n >= KO_FORCED_SYLS - 16 ||
            (p > 0 && dec->src[p - 1] - raw_start >= KO_FORCED_BYTES)) {
            *ended_out = true;
            *close_bk = CLARUS_BK_FORCED;
            break;
        }

        /* Scan non-whitespace token up to next whitespace, decorative mark, or sentence/clause punct. */
        size_t t0 = p, t1 = p;
        while (t1 < n && !ko_is_ws(cps[t1])) {
            /* Ignore inline middle dot · inside a word (skip later in decomposition). */
            if (cps[t1] == 0x00B7u) {
                t1++;
                continue;
            }
            if (is_decorative_punct(cps[t1]))
                break;
            /* Keep thousands comma inside digits (1,000) attached to the numeric token. */
            if (ko_norm_fullwidth(cps[t1]) == ',' && t1 > t0 && t1 + 3 < n &&
                ko_is_ascii_digit(cps[t1 - 1]) && ko_is_ascii_digit(cps[t1 + 1]) &&
                ko_is_ascii_digit(cps[t1 + 2]) && ko_is_ascii_digit(cps[t1 + 3]) &&
                (t1 + 4 >= n || !ko_is_ascii_digit(cps[t1 + 4]))) {
                t1++;
                continue;
            }
            /* Keep colon inside HH:MM time (09:05, 13:30) attached to the numeric token. */
            if (ko_norm_fullwidth(cps[t1]) == ':' && t1 > t0 && t1 + 2 < n &&
                ko_is_ascii_digit(cps[t1 - 1]) && ko_is_ascii_digit(cps[t1 + 1]) &&
                ko_is_ascii_digit(cps[t1 + 2]) &&
                (t1 + 3 >= n || (!ko_is_ascii_digit(cps[t1 + 3]) && cps[t1 + 3] != ':'))) {
                t1++;
                continue;
            }
            /* Stop before punctuation unless '.' is inside decimal/date like 3.14 or 2025.06.10 */
            if (punct_at(cps + t1, n - t1, &bk, &is_end, &is_ellip, mk) != 0)
                break;
            if (ko_norm_fullwidth(cps[t1]) == '.' && t1 > t0 && t1 + 1 < n &&
                ko_is_ascii_digit(cps[t1 - 1]) && ko_is_ascii_digit(cps[t1 + 1])) {
                t1++;
                continue;
            }
            if (ko_norm_fullwidth(cps[t1]) == '.' && t1 + 1 >= n)
                break;
            t1++;
        }
        if (t1 == t0) {
            p++;
            continue;
        }

        ctx->tokens++;

        /* Check user dictionaries (ext then main) when the text is CP949 or UTF-8 (whose keys are in
           the same form) and raw byte range available. */
        bool dict_hit = false;
        clarus_pron pr;
        if (st->env.dict != NULL && (code_set == 0 || code_set == CLARUS_CS_UTF8) && t1 > t0) {
            size_t boff0 = (t0 == 0) ? raw_start : dec->src[t0 - 1];
            size_t boff1 = dec->src[t1 - 1];
            if (boff1 > boff0 && boff1 - boff0 <= 128) {
                clarus_buf tr = CLARUS_BUF_INIT;
                int drc = st->env.dict(st->env.ctx, 3 /* CLARUS_DICT_EXT */, raw_item + boff0,
                                       boff1 - boff0, &tr);
                if (drc == 0)
                    drc = st->env.dict(st->env.ctx, 0 /* CLARUS_DICT_MAIN */, raw_item + boff0,
                                       boff1 - boff0, &tr);
                if (drc > 0 && tr.len > 0) {
                    const uint8_t *inner = tr.p;
                    size_t ilen = tr.len;
                    if (ilen >= 3 && inner[0] == '`' && inner[1] == '[' && inner[ilen - 1] == ']') {
                        inner += 2;
                        ilen -= 3;
                    }
                    dict_hit = clarus_pron_parse(ctx->L, inner, ilen, &pr, ctx->a) == 1 && pr.nsyl > 0;
                }
                clarus_buf_free(&tr);
            }
        }

        bool plain = !dict_hit && t1 - t0 <= KO_GROUP_SYLS && !ctx->pending_nctl &&
                     ctx->next_level == 1 && ctx->next_accent == ctx->tb->wa_nuclear;
        for (size_t j = t0; plain && j < t1; j++)
            plain = ko_is_hangul(cps[j]);
        if (group.n && (!plain || group.n + t1 - t0 > KO_GROUP_SYLS)) {
            int rc = flush_group(ctx, &group);
            if (rc != 0)
                return rc;
        }
        /* Add 30 ms boundary pause before this token if previous word triggers it and no punct pause sits there. */
        if (!group.n && ctx->s->nword > 0 && ctx->wb[ctx->s->nword - 1].adv_pause && !ctx->pending_nbrk) {
            int rc = append_30ms_break(ctx);
            if (rc != 0)
                return rc;
        }
        (void)ts;

        if (plain) {
            for (size_t j = t0; j < t1; j++) {
                int rc = ko_syl_push_cp(&group, cps[j], j == t0 && group.n ? KO_SYL_TOKEN : 0);
                if (rc != 0)
                    return rc;
            }
            p = t1;
            continue;
        }
        if (dict_hit) {
            int rc = emit_pron(ctx, &pr, false);
            if (rc < 0)
                return rc;
        } else {
            /* Decompose token cps[t0..t1) into Hangul syllable vec / Latin direct runs. */
            ko_syl_vec hg = { NULL, 0, 0, ctx->a };
            size_t j = t0;
            bool force_split_next = false;

            while (j < t1) {
                uint32_t ch = cps[j];

                /* Try numeric/date/time/currency/percentage span */
                if (ko_is_ascii_digit(ch) || ch == '$' || ch == 0x20A9u || ch == 0x20ACu ||
                    ch == 0x00A3u || ch == 0x00A5u || (ch == '-' && j + 1 < t1 && ko_is_ascii_digit(cps[j + 1]))) {
                    size_t num_before = hg.n;
                    bool split_after = false;
                    size_t nused = ko_try_number_span(ctx->tb, cps + j, t1 - j, &hg, &split_after);
                    if (nused > 0) {
                        for (size_t z = num_before; z < hg.n; z++)
                            hg.v[z].flags |= KO_SYL_NUM;
                        if ((force_split_next || num_before > 0) && hg.n > num_before)
                            hg.v[num_before].flags |= KO_SYL_WORD_SPLIT;
                        force_split_next = split_after;
                        j += nused;
                        continue;
                    }
                }

                /* Hangul run */
                if (ko_is_hangul(ch)) {
                    size_t rb = hg.n;
                    size_t h0 = j;
                    while (j < t1 && ko_is_hangul(cps[j]))
                        j++;
                    size_t split_at = force_split_next ? split_unit_particle(cps + h0, j - h0) : 0;
                    for (size_t k = h0; k < j; k++) {
                        bool is_counter_word = force_split_next && (split_at == 0 || k - h0 < split_at);
                        uint8_t fl = ((k == h0 && force_split_next) || (split_at > 0 && k - h0 == split_at))
                                   ? KO_SYL_WORD_SPLIT : 0;
                        if (is_counter_word)
                            fl |= KO_SYL_NUM;
                        int rc = ko_syl_push_cp(&hg, cps[k], fl);
                        if (rc != 0)
                            return rc;
                    }
                    (void)rb;
                    force_split_next = false;
                    continue;
                }

                /* Hanja run */
                if (ko_is_hanja(ch)) {
                    size_t h0 = j;
                    size_t rb = hg.n;
                    while (j < t1 && ko_is_hanja(cps[j]))
                        j++;
                    if (ko_hanja_convert(ctx->tb, cps + h0, j - h0, &hg) != 0)
                        return CLARUS_E_NOMEM;
                    if (force_split_next && hg.n > rb)
                        hg.v[rb].flags |= KO_SYL_WORD_SPLIT;
                    force_split_next = false;
                    continue;
                }

                /* Latin run */
                if (ko_is_ascii_alpha(ch)) {
                    /* Flush any preceding Hangul in token cleanly before Condition B or letter spelling */
                    if (hg.n > 0) {
                        if (emit_syl_vec(ctx, &hg, NULL, 0, false, false) < 0)
                            return CLARUS_E_NOMEM;
                        hg.n = 0;
                    }
                    size_t a0 = j;
                    while (j < t1 && ko_is_ascii_alpha(cps[j]))
                        j++;
                    size_t l_nsyl = 0;
                    bool is_let = false;
                    ko_syl_vec l_hg = { NULL, 0, 0, ctx->a };
                    if (ko_latin_token(ctx->ph, cps + a0, j - a0, ctx->a, ctx->surf,
                                       &l_nsyl, &is_let, &l_hg) != 0)
                        return CLARUS_E_NOMEM;
                    if (is_let) {
                        if (emit_syl_vec(ctx, &l_hg, NULL, 0, true, false) < 0)
                            return CLARUS_E_NOMEM;
                    } else if (l_nsyl > 0) {
                        ko_word_buf meta;
                        memset(&meta, 0, sizeof meta);
                        meta.accent_override = -1;
                        if (emit_surf_word(ctx, ctx->surf, l_nsyl, &meta) < 0)
                            return CLARUS_E_NOMEM;
                    }
                    force_split_next = false;
                    continue;
                }

                /* Compatibility Jamo */
                if (ko_is_compat_jamo(ch)) {
                    size_t jb = hg.n;
                    if (ko_compat_jamo_read(ch, &hg) != 0)
                        return CLARUS_E_NOMEM;
                    if (force_split_next && hg.n > jb)
                        hg.v[jb].flags |= KO_SYL_WORD_SPLIT;
                    force_split_next = false;
                    j++;
                    continue;
                }

                /* Silent interpunct joiner · inside Hangul compound words (수집·보관 -> [수집뽀관]) */
                if (ch == 0x00B7u) {
                    j++;
                    continue;
                }

                /* Other symbol */
                {
                    size_t sb = hg.n;
                    if (ko_symbol_read(ctx->tb, ch, &hg) != 0)
                        return CLARUS_E_NOMEM;
                    if (hg.n > sb) {
                        if (force_split_next || sb > 0)
                            hg.v[sb].flags |= KO_SYL_WORD_SPLIT;
                        force_split_next = true;
                    }
                    j++;
                }
            }

            if (hg.n > 0) {
                bool from_h = (hg.v[0].flags & KO_SYL_HANJA) != 0;
                if (emit_syl_vec(ctx, &hg, cps + t0, t1 - t0, false, from_h) < 0)
                    return CLARUS_E_NOMEM;
            }
        }
        p = t1;
    }

    *pos_out = p;
    return flush_group(ctx, &group);
}

static int ko_next_unit(clarus_lang_state *st, const clarus_unit_in *in, clarus_arena *a, clarus_unit_out *out)
{
    clarus_text_state ts;
    clarus_stretch *s;
    ko_build_ctx ctx;
    bool ended = false, has_closing = false, close_ellipsis = false, bom_seen = false;
    clarus_ctl closing;
    size_t cons_items = 0, cons_bytes = 0;
    uint8_t close_bk = CLARUS_BK_SENTENCE;
    char close_mark[8] = { 0 };
    int rc;

    if (st == NULL || in == NULL || a == NULL || out == NULL)
        return CLARUS_E_ARG;
    memset(out, 0, sizeof *out);
    memset(&closing, 0, sizeof closing);
    ts = in->ts;

    if ((rc = clarus_stretch_new(a, &s)) != 0)
        return rc;
    s->utt = in->utt;
    s->index = in->index;

    memset(&ctx, 0, sizeof ctx);
    ctx.L = st->L;
    ctx.tb = &st->tb;
    ctx.ph = &st->ph;
    ctx.s = s;
    ctx.a = a;
    ctx.wb = clarus_arena_alloc(a, KO_MAX_WORDS * sizeof *ctx.wb, _Alignof(ko_word_buf));
    ctx.surf = clarus_arena_alloc(a, KO_MAX_SYLS * sizeof *ctx.surf, _Alignof(ko_surf_syl));
    if (ctx.wb == NULL || ctx.surf == NULL)
        return clarus_arena_capped(a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
    ctx.next_accent = (int16_t)st->tb.wa_nuclear;
    ctx.next_level = 1;

    for (size_t i = 0; i < in->nitem && !ended && !has_closing; i++) {
        const clarus_item *it = &in->item[i];

        if (it->is_ctl) {
            if (st->env.cancelled != NULL && st->env.cancelled(st->env.ctx))
                return CLARUS_E_CANCELLED;
            if (clarus_ctl_closes(it->ctl.kind)) {
                has_closing = true;
                closing = it->ctl;
                closing.ptr = NULL;
                closing.len = 0;
                cons_items = i + 1;
                cons_bytes = 0;
                break;
            }
            if (it->ctl.kind == CLARUS_C_NOP || it->ctl.kind == CLARUS_C_CHUNK_END) {
                cons_items = i + 1;
                cons_bytes = 0;
                continue;
            }
            apply_reading(&ts, &it->ctl);
            if (it->ctl.kind == CLARUS_C_EMPHASIS) {
                if (it->ctl.value <= 0) {
                    ctx.next_accent = (int16_t)st->tb.wa_weak;
                    ctx.next_level = 0;
                } else if (it->ctl.value >= 2) {
                    ctx.next_accent = (int16_t)it->ctl.value;
                    ctx.next_level = (int8_t)(it->ctl.value > 4 ? 4 : it->ctl.value);
                } else {
                    ctx.next_accent = (int16_t)st->tb.wa_nuclear;
                    ctx.next_level = 1;
                }
            }
            if (it->ctl.kind == CLARUS_C_PAUSE || it->ctl.kind == CLARUS_C_HEAD) {
                int bi = clarus_stretch_add_break(s);
                int ci;
                if (bi < 0)
                    return bi;
                if ((ci = add_ctl_copy(s, a, &it->ctl)) < 0)
                    return ci;
                s->brk[bi].kind = it->ctl.kind == CLARUS_C_HEAD ? CLARUS_BK_HEAD_SIZE : CLARUS_BK_ANNOT;
                s->brk[bi].pause = it->ctl.kind == CLARUS_C_HEAD ? CLARUS_PAUSE_VOICE : CLARUS_PAUSE_ANNOTATION;
                s->brk[bi].in_phrase = s->nphrase > 0 ? 1 : 0;
                s->brk[bi].phrase = s->nphrase > 0 ? (uint16_t)(s->nphrase - 1) : CLARUS_NONE;
                s->brk[bi].after_word = s->nword > 0 ? (uint16_t)(s->nword - 1) : CLARUS_NONE;
                s->brk[bi].ctl = (uint16_t)ci;
                s->brk[bi].ms = it->ctl.kind == CLARUS_C_PAUSE ? it->ctl.value : 0;
                s->brk[bi].chars = CLARUS_NO_CHARS;
                if (ctx.pending_nbrk == 0)
                    ctx.pending_brk0 = (uint16_t)bi;
                ctx.pending_nbrk++;
                /* the pause's item is among the items of the word after it, or of the tail, as
                   every other item is (utt.h): a pause names an item of its word's run */
                if (ctx.pending_nctl == 0)
                    ctx.pending_ctl0 = (uint32_t)ci;
                ctx.pending_nctl++;
                cons_items = i + 1;
                cons_bytes = 0;
                continue;
            }
            if (it->ctl.kind == CLARUS_C_PRON || it->ctl.kind == CLARUS_C_SAYAS) {
                clarus_pron pr;
                if (it->ctl.kind == CLARUS_C_PRON &&
                    clarus_pron_parse(st->L, it->ctl.ptr, it->ctl.len, &pr, a) == 1 && pr.nsyl > 0) {
                    if ((rc = emit_pron(&ctx, &pr, true)) < 0)
                        return rc;
                } else {
                    /* Refused annotation or say-as fallback -> emit vowel syllable or decode text */
                    ko_surf_syl fb;
                    ko_word_buf meta;
                    memset(&fb, 0, sizeof fb);
                    fb.ph[0] = st->ph.a;
                    fb.nph = 1;
                    fb.stress = 1;
                    memset(&meta, 0, sizeof meta);
                    meta.accent_override = -1;
                    if ((rc = emit_surf_word(&ctx, &fb, 1, &meta)) < 0)
                        return rc;
                }
                cons_items = i + 1;
                cons_bytes = 0;
                continue;
            }
            {
                int ci = add_ctl_copy(s, a, &it->ctl);
                if (ci < 0)
                    return ci;
                if (ctx.pending_nctl == 0)
                    ctx.pending_ctl0 = (uint32_t)ci;
                ctx.pending_nctl++;
            }
            cons_items = i + 1;
            cons_bytes = 0;
            continue;
        }

        /* Text item */
        {
            const uint8_t *base = in->text + it->off;
            size_t k = i == 0 ? in->first_byte : 0;
            ko_text dec = { NULL, NULL, 0, 0, a };
            size_t pos_done = 0;

            if (k < it->len) {
                if ((rc = ko_decode(&st->tb, it->code_set, base + k, it->len - k,
                                    (uint32_t)k, &dec, &bom_seen)) != 0)
                    return rc;
                if ((rc = process_decoded_text(&ctx, st, &ts, &dec, it->code_set, base, k,
                                               &pos_done, &ended, &close_bk, close_mark,
                                               &close_ellipsis)) != 0)
                    return rc;
            }
            if (!ended || pos_done >= dec.n) {
                cons_items = i + 1;
                cons_bytes = 0;
            } else {
                cons_items = i;
                cons_bytes = pos_done > 0 ? dec.src[pos_done - 1] : k;
            }
        }
    }

    if (!ended && !has_closing && !in->complete)
        return 0;

    if (ended && cons_bytes == 0) {
        while (cons_items < in->nitem) {
            const clarus_item *it = &in->item[cons_items];
            if (!it->is_ctl) {
                const uint8_t *base = in->text + it->off;
                size_t z = 0;
                while (z < it->len && (base[z] == ' ' || base[z] == '\t' || base[z] == '\n' || base[z] == '\r'))
                    z++;
                if (z < it->len)
                    break;
                cons_items++;
            } else if (it->ctl.kind == CLARUS_C_CHUNK_END) {
                cons_items++;
            } else if (clarus_ctl_is_mark(it->ctl.kind)) {
                int ci = add_ctl_copy(s, a, &it->ctl);
                if (ci < 0)
                    return ci;
                if (s->ntail_ctl == 0)
                    s->tail_ctl0 = (uint16_t)ci;
                s->ntail_ctl++;
                cons_items++;
            } else {
                break;
            }
        }
    }

    out->items = cons_items;
    out->bytes = cons_bytes;
    out->ts = ts;

    if (s->nword == 0) {
        if (s->nctl != 0 || has_closing) {
            clarus_ctl *p = clarus_arena_alloc(a, (s->nctl + 1u) * sizeof *p, _Alignof(clarus_ctl));
            if (p == NULL)
                return clarus_arena_capped(a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
            if (s->nctl != 0)
                memcpy(p, s->ctl, s->nctl * sizeof *p);
            out->npending = s->nctl;
            if (has_closing)
                p[out->npending++] = closing;
            out->pending_ctl = p;
        }
        out->stretch = NULL;
        return 1;
    }

    if (s->ntail_ctl == 0 && ctx.pending_nctl != 0) {
        s->tail_ctl0 = (uint16_t)ctx.pending_ctl0;
        s->ntail_ctl = (uint16_t)ctx.pending_nctl;
    }

    if (s->brk_final == CLARUS_NONE) {
        int bi = clarus_stretch_add_break(s);
        if (bi < 0)
            return bi;
        s->brk[bi].kind = has_closing ? CLARUS_BK_SETTING : (ended ? close_bk : CLARUS_BK_COMMIT);
        s->brk[bi].pause = CLARUS_PAUSE_BOUNDARY;
        s->brk[bi].in_phrase = 0;
        s->brk[bi].phrase = CLARUS_NONE;
        s->brk[bi].after_word = (uint16_t)(s->nword - 1);
        s->brk[bi].ctl = CLARUS_NONE;
        s->brk[bi].ms = CLARUS_MS_MODEL;
        s->brk[bi].chars = CLARUS_NO_CHARS;
        s->brk_final = (uint16_t)bi;
    }

    ko_phrase_assign_stretch(&st->tb, s, ctx.wb, ended,
                             has_closing ? CLARUS_BK_SETTING : close_bk, close_mark, close_ellipsis);

    s->close = has_closing ? CLARUS_CLOSE_SETTING
             : (ended ? (close_bk == CLARUS_BK_SEMICOLON ? CLARUS_CLOSE_SEMICOLON
                         : (close_bk == CLARUS_BK_FORCED ? CLARUS_CLOSE_FORCED : CLARUS_CLOSE_SENTENCE))
                      : CLARUS_CLOSE_COMMIT);
    if (has_closing) {
        s->has_closing = 1;
        s->closing = closing;
    }

    {
        const char *where = NULL;
        if ((rc = clarus_stretch_check(&st->L->inv, s, CLARUS_CHK_TEXT, &where)) != 0)
            return rc;
    }
    out->stretch = s;
    return 1;
}

const clarus_lang_ops clarus_ko_lang_ops = {
    ko_open,
    ko_close,
    ko_forget,
    ko_next_unit,
    NULL
};
