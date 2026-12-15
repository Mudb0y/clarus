/*
 * lang/zh/src/zh.c -- shared Mandarin (zhcn/zhtw) front-end driver (`clarus_zh_lang_ops`):
 * lifecycle, phoneme/code table initialization, pronunciation annotations (`[+...]`), and
 * assembly of `clarus_stretch` objects.
 */
#include <stdlib.h>
#include <string.h>

#include "zh.h"
#include "zh_int.h"

static void find_table(const clarus_langdata *L, const char *name, const void **ptr, size_t *sz)
{
    const clarus_pk_dirent *de = clarus_pack_find(&L->pack, name);
    if (de == NULL || de->size == 0) {
        *ptr = NULL;
        *sz = 0;
        return;
    }
    *ptr = clarus_pack_data(&L->pack, de);
    *sz = de->size;
}

static int zh_open(const clarus_lang *lang, const clarus_langdata *data, const clarus_lang_env *env,
                   clarus_lang_state **out)
{
    zh_state *st;

    if (out == NULL)
        return CLARUS_E_ARG;
    *out = NULL;
    if (lang == NULL || data == NULL || data->inv.facts == NULL)
        return CLARUS_E_DATA;

    st = calloc(1, sizeof *st);
    if (st == NULL)
        return CLARUS_E_NOMEM;
    st->lang = lang;
    st->L = data;
    if (env != NULL)
        st->env = *env;
    st->is_tw = (data->inv.facts->id == ZH_LANG_ZHTW);

    find_table(data, "table/gb2312", &st->tab.gb2312, &st->tab.gb2312_sz);
    find_table(data, "table/big5",   &st->tab.big5,   &st->tab.big5_sz);
    find_table(data, "table/hanzi",  &st->tab.hanzi,  &st->tab.hanzi_sz);
    find_table(data, "table/lex",    &st->tab.lex,    &st->tab.lex_sz);
    find_table(data, "table/sym",    &st->tab.sym,    &st->tab.sym_sz);

    for (size_t i = 0; i < 128; i++)
        st->ph_ascii[i] = -1;
    for (uint32_t i = 0; i < data->inv.nphoneme; i++) {
        const char *sym = data->inv.phoneme[i].sym;
        if (sym[0] != '\0' && sym[1] == '\0' && (unsigned char)sym[0] < 128u)
            st->ph_ascii[(unsigned char)sym[0]] = (int16_t)i;
    }

    (void)clarus_langdata_code(data, "p_type", "statement",      &st->c_stmt);
    (void)clarus_langdata_code(data, "p_type", "comma",          &st->c_comma);
    (void)clarus_langdata_code(data, "p_type", "semicolon",      &st->c_semi);
    (void)clarus_langdata_code(data, "p_type", "yes-no",         &st->c_yesno);
    (void)clarus_langdata_code(data, "p_type", "double-question",&st->c_dblq);
    (void)clarus_langdata_code(data, "p_type", "exclamation",    &st->c_excl);
    (void)clarus_langdata_code(data, "p_type", "double-exclam",  &st->c_dblex);
    (void)clarus_langdata_code(data, "p_type", "pause-comma",    &st->c_pause_comma);

    *out = (clarus_lang_state *)st;
    return 0;
}

static void zh_close(clarus_lang_state *state)
{
    free(state);
}

static void zh_forget(clarus_lang_state *state)
{
    (void)state;
}

static int add_ctl(clarus_stretch *s, const clarus_ctl *c)
{
    return clarus_stretch_add_ctl(s, c);
}

static int build_stretch(const zh_state *st, const clarus_unit_in *in, const zh_word_list *wl,
                         clarus_arena *a, clarus_stretch **out_s)
{
    clarus_stretch *s = NULL;
    int rc;

    *out_s = NULL;
    if (wl->n == 0)
        return 0;

    rc = clarus_stretch_new(a, &s);
    if (rc < 0)
        return rc;

    int ph_idx = clarus_stretch_add_phrase(s);
    if (ph_idx < 0)
        return ph_idx;
    s->phrase[ph_idx].word0 = 0;

    for (uint32_t w = 0; w < wl->n; w++) {
        const zh_word *zw = &wl->w[w];
        int wi = clarus_stretch_add_word(s);
        if (wi < 0)
            return wi;

        clarus_word *wd = &s->word[wi];
        wd->phrase = (uint16_t)ph_idx;
        wd->accent = zw->accent;
        wd->level = zw->level;
        wd->emph = zw->emph;
        wd->type = zw->wtype;
        wd->brk = zw->wbrk;
        wd->chars = zw->chars;
        wd->chars_src = zw->chars_src;
        memcpy(wd->after, zw->after, sizeof wd->after);
        wd->syl0 = (uint16_t)s->nsyl;
        wd->nsyl = zw->nsyl;

        /* Control items & optional `p40 pause before this word */
        wd->ctl0 = (uint16_t)s->nctl;
        uint16_t brk0 = (uint16_t)s->nbrk;
        uint16_t nbrk_before = 0;

        for (uint8_t k = 0; k < zw->nctl; k++) {
            int ci = add_ctl(s, &in->item[zw->ctl_idx[k]].ctl);
            if (ci < 0) return ci;
            wd->nctl++;
        }

        if (zw->pause_before_40 && w > 0) {
            clarus_ctl pc;
            memset(&pc, 0, sizeof pc);
            pc.kind = CLARUS_C_PAUSE;
            pc.value = 40;
            int ci = add_ctl(s, &pc);
            if (ci < 0) return ci;
            wd->nctl++;

            int bi = clarus_stretch_add_break(s);
            if (bi < 0) return bi;
            s->brk[bi].kind = CLARUS_BK_ANNOT;
            s->brk[bi].after_word = (uint16_t)(w - 1u);
            s->brk[bi].pause = CLARUS_PAUSE_ANNOTATION;
            s->brk[bi].ms = 40;
            s->brk[bi].ctl = (uint16_t)ci;
            s->brk[bi].in_phrase = 1;
            s->brk[bi].phrase = (uint16_t)ph_idx;
            s->brk[bi].chars = zw->chars;
            s->brk[bi].chars_src = 0;
            strcpy((char *)s->brk[bi].text, "`p40");
            nbrk_before++;
        }

        /* Add any phrase/comma boundary pause emitted AFTER word (w - 1) */
        if (w > 0 && wl->w[w - 1u].brk_pause_kind != 0u) {
            const zh_word *pw = &wl->w[w - 1u];
            int bi = clarus_stretch_add_break(s);
            if (bi < 0) return bi;
            s->brk[bi].after_word = (uint16_t)(w - 1u);
            s->brk[bi].pause = pw->brk_pause_kind;
            s->brk[bi].ms = pw->brk_ms;
            s->brk[bi].ctl = CLARUS_NONE;
            s->brk[bi].in_phrase = pw->brk_in_phrase;
            s->brk[bi].phrase = pw->brk_in_phrase ? (uint16_t)ph_idx : CLARUS_NONE;
            s->brk[bi].chars = pw->chars;
            s->brk[bi].chars_src = 0;
            memcpy(s->brk[bi].text, pw->brk_text, sizeof s->brk[bi].text);
            nbrk_before++;
        }
        if (nbrk_before > 0) {
            wd->brk_before = brk0;
            wd->nbrk_before = nbrk_before;
        }

        /* Syllables & phones */
        for (uint16_t y = 0; y < zw->nsyl; y++) {
            const zh_syl *zy = &zw->syl[y];
            int si = clarus_stretch_add_syl(s);
            if (si < 0) return si;
            s->syl[si].word = (uint16_t)wi;
            s->syl[si].tone = zy->tone;
            s->syl[si].stress = zy->stress;
            s->syl[si].phone0 = (uint16_t)s->nphone;
            s->syl[si].nphone = zy->nph;

            for (uint8_t p = 0; p < zy->nph; p++) {
                int16_t ph_id = ((unsigned char)zy->ph[p] < 128u) ? st->ph_ascii[(unsigned char)zy->ph[p]] : -1;
                if (ph_id < 0)
                    ph_id = st->ph_ascii['a'];
                int pi = clarus_stretch_add_phone(s);
                if (pi < 0) return pi;
                s->phone[pi].ph = ph_id >= 0 ? (uint16_t)ph_id : 0u;
                s->phone[pi].syl = (uint16_t)si;
            }
        }

        s->phrase[ph_idx].nword++;
        if (zw->ends_phrase || zw->ends_stretch) {
            s->phrase[ph_idx].type = zw->p_type;
            s->phrase[ph_idx].nuclear = zw->p_nuclear;
            s->phrase[ph_idx].tone = zw->p_tone;
            s->phrase[ph_idx].boundary = zw->p_boundary;
            s->phrase[ph_idx].brk = zw->p_break;
            if (!zw->ends_stretch && w + 1u < wl->n) {
                ph_idx = clarus_stretch_add_phrase(s);
                if (ph_idx < 0) return ph_idx;
                s->phrase[ph_idx].word0 = (uint16_t)(w + 1u);
            }
        }
    }

    /* Final closing pause after last word */
    {
        const zh_word *lw = &wl->w[wl->n - 1u];
        s->close = lw->ends_stretch ? CLARUS_CLOSE_SENTENCE : CLARUS_CLOSE_FORCED;
        int bi = clarus_stretch_add_break(s);
        if (bi < 0) return bi;
        s->brk[bi].after_word = (uint16_t)(wl->n - 1u);
        s->brk[bi].pause = lw->brk_pause_kind ? lw->brk_pause_kind : CLARUS_PAUSE_BOUNDARY;
        s->brk[bi].ms = lw->brk_ms ? lw->brk_ms : 500;
        s->brk[bi].ctl = CLARUS_NONE;
        s->brk[bi].in_phrase = 0;
        s->brk[bi].phrase = CLARUS_NONE;
        s->brk[bi].chars = lw->chars;
        s->brk[bi].chars_src = 0;
        if (lw->brk_text[0] != '\0')
            memcpy(s->brk[bi].text, lw->brk_text, sizeof s->brk[bi].text);
        else
            strcpy((char *)s->brk[bi].text, ".");
        s->brk_final = (uint16_t)bi;
    }

    if (wl->ntail_ctl > 0) {
        s->tail_ctl0 = (uint16_t)s->nctl;
        for (uint8_t k = 0; k < wl->ntail_ctl; k++) {
            int ci = add_ctl(s, &in->item[wl->tail_ctl[k]].ctl);
            if (ci < 0) return ci;
            s->ntail_ctl++;
        }
    }

    *out_s = s;
    return 0;
}

/* The input is consumed before the core reads these controls. Keep the payloads
   in the arena as well as the controls themselves. */
static int ctl_unit(const clarus_unit_in *in, size_t count, clarus_arena *a, clarus_unit_out *out)
{
    size_t n = 0;
    clarus_ctl *p = clarus_arena_alloc(a, count * sizeof *p, _Alignof(clarus_ctl));
    if (p == NULL)
        return clarus_arena_capped(a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
    for (size_t i = 0; i < count; i++) {
        const clarus_item *it = &in->item[i];

        if (!it->is_ctl || it->ctl.kind == CLARUS_C_CHUNK_END)
            continue;
        p[n] = it->ctl;
        if (p[n].ptr != NULL && p[n].len != 0) {
            void *copy = clarus_arena_alloc(a, p[n].len, 1);
            if (copy == NULL)
                return clarus_arena_capped(a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
            memcpy(copy, p[n].ptr, p[n].len);
            p[n].ptr = copy;
        } else {
            p[n].ptr = NULL;
            p[n].len = 0;
        }
        n++;
    }
    out->pending_ctl = p;
    out->npending = n;
    out->items = count;
    out->bytes = 0;
    out->stretch = NULL;
    return 1;
}

/* True if the bytes hold nothing but white space. */
static bool blank(const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\n' && s[i] != '\r')
            return false;
    return true;
}

/*
 * A change of language with no text before it: the unit is the control items up to and including
 * it, handed back as pending (lang/lang.h), so that the engine switches language. The stream reader
 * stops at a change of language and leaves it for the next unit, which would otherwise wait at it
 * for ever. Returns 1 when handed back, 0 when text comes first, or an error.
 */
static int lead_language_change(const clarus_unit_in *in, clarus_arena *a, clarus_unit_out *out)
{
    size_t k;

    for (k = 0; k < in->nitem; k++) {
        const clarus_item *it = &in->item[k];

        if (it->is_ctl) {
            /* An explicit pronunciation is speech, even with no text. */
            if (it->ctl.kind == CLARUS_C_PRON)
                return 0;
            if (it->ctl.kind == CLARUS_C_LANGUAGE)
                break;
            continue;
        }
        size_t from = it->off < in->first_byte ? in->first_byte : it->off;
        if (from < (size_t)it->off + it->len && !blank(in->text + from, it->off + it->len - from))
            return 0;
    }
    if (k == in->nitem)
        return 0;
    return ctl_unit(in, k + 1, a, out);
}

static int zh_next_unit(clarus_lang_state *state, const clarus_unit_in *in, clarus_arena *arena,
                        clarus_unit_out *out)
{
    zh_state *st = (zh_state *)state;
    zh_dec_stream ds;
    zh_word_list wl;
    int rc;

    if (st == NULL || in == NULL || arena == NULL || out == NULL)
        return CLARUS_E_ARG;
    memset(out, 0, sizeof *out);
    out->ts = in->ts;

    if (st->env.cancelled != NULL && st->env.cancelled(st->env.ctx))
        return CLARUS_E_CANCELLED;
    if (in->nitem == 0)
        return 0;
    if ((rc = lead_language_change(in, arena, out)) != 0)
        return rc;

    rc = zh_decode_input(st, in, arena, &ds);
    if (rc < 0)
        return rc;

    memset(&wl, 0, sizeof wl);
    wl.arena = arena;
    uint32_t items_u = 0, bytes_u = 0;
    rc = zh_process_stream(st, &ds, in, &wl, &items_u, &bytes_u);
    out->items = items_u;
    out->bytes = bytes_u;
    if (rc < 0)
        return rc;

    if (wl.n > 0) {
        rc = build_stretch(st, in, &wl, arena, &out->stretch);
        if (rc < 0)
            return rc;
    }
    if (out->stretch != NULL)
        return 1;
    /* out->bytes is where the input's first item now begins: progress only where it moved. */
    if (out->items > 0 || out->bytes != in->first_byte)
        return 1;
    if (!in->complete)
        return 0;
    /* Committed, and nothing more to say: if what is left is control items alone (those after the
       last sentence), they are one unit of control items only, which goes on alone and is taken,
       as lang/lang.h has it; left in the input, they would stand ahead of the next utterance. */
    for (size_t k = 0; k < in->nitem; k++)
        if (!in->item[k].is_ctl)
            return 0;
    return ctl_unit(in, in->nitem, arena, out);
}

const clarus_lang_ops clarus_zh_lang_ops = {
    .open      = zh_open,
    .close     = zh_close,
    .forget    = zh_forget,
    .next_unit = zh_next_unit,
    .report    = NULL,
};
