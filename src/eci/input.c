/*
 * eci/input.c -- text ingestion, index marks, synthesis modes, and phoneme generation.
 *
 * Every input chunk carries a snapshot of active settings at the moment it was added in both
 * synthesis modes. Only the delta between each snapshot and the engine's synced record goes to
 * the engine (allowing inline annotations to outlast their utterance without mutating getters),
 * except after full-resend events (creation, reset, copy onto voice 0, stop, or language switch).
 *
 * Mode 0 sends deltas and text immediately; mode 1 queues chunks + snapshots on the caller side
 * and replays them on eciSynthesize or eciGeneratePhonemes. Settings travel as clarus_ctl items
 * identical to parsed inline annotations.
 *
 * LATER-LINEAGE LANGUAGES (CLARUS_LF_LATER_LINEAGE: Finnish, Brazilian Portuguese) receive only
 * changed settings rather than full resends (docs/DESIGN.md):
 *   - new instance and reset start from preset 1 state silently and omit matching preset/voice
 *     items;
 *   - a language change keeps the synced record, since the engine keeps every setting across the
 *     switch (clarus_vstate_relang), so only what differs from it follows;
 *   - copy onto voice 0 resends only when changing the active preset index (voice.c);
 *   - stop restores default/synced record state cleanly.
 */
#include <stdlib.h>
#include <string.h>

#include "eci/eci_int.h"

#include "base/scratch.h"
#include "text/annot.h"
#include "units/units.h"

/* The control item each field of a snapshot travels as. */
static const uint16_t field_kind[ECI_S_N] = {
    [ECI_S_RATE] = CLARUS_C_RATE,              [ECI_S_WIDEBAND] = CLARUS_C_WIDEBAND,
    [ECI_S_PRESET] = CLARUS_C_VOICE_PRESET,
    [ECI_S_GENDER] = CLARUS_C_GENDER,          [ECI_S_HEAD] = CLARUS_C_HEAD,
    [ECI_S_PITCH] = CLARUS_C_PITCH,            [ECI_S_FLUCT] = CLARUS_C_FLUCT,
    [ECI_S_ROUGH] = CLARUS_C_ROUGH,            [ECI_S_BREATH] = CLARUS_C_BREATH,
    [ECI_S_SPEED] = CLARUS_C_SPEED,            [ECI_S_VOLUME] = CLARUS_C_VOLUME,
    [ECI_S_TEXT_MODE] = CLARUS_C_TEXT_MODE,    [ECI_S_NUMBER_MODE] = CLARUS_C_NUMBER_MODE,
    [ECI_S_ABBREV] = CLARUS_C_ABBREV,          [ECI_S_PHRASE_PRED] = CLARUS_C_PHRASE_PRED,
    [ECI_S_BUILTIN] = CLARUS_C_BUILTIN_DICT,   [ECI_S_PAUSE_MODE] = CLARUS_C_PAUSE_MODE,
    [ECI_S_WANT_PHON] = CLARUS_C_WANT_PHONEMES, [ECI_S_ROMANISER] = CLARUS_C_ROMANISER,
    [ECI_S_CLARITY] = CLARUS_C_CLARITY
};

/* The settings as they stand: what the next piece of input will be spoken under. */
void eci_snapshot(const eci_inst *in, eci_snap *s)
{
    int32_t hz = clarus_units_rate_hz(in->param[eciSampleRate]);

    memset(s, 0, sizeof *s);
    s->language = (uint32_t)in->param[eciLanguageDialect];
    s->v[ECI_S_RATE] = hz > 0 ? hz : 11025;
    s->v[ECI_S_WIDEBAND] = in->param[eciWideband];
    s->v[ECI_S_PRESET] = in->preset;
    for (int k = 0; k < 8; k++)
        s->v[ECI_S_VOICE0 + k] = in->voice[0].eng[k];
    s->v[ECI_S_TEXT_MODE] = in->param[eciTextMode];
    s->v[ECI_S_NUMBER_MODE] = in->param[eciNumberMode];
    s->v[ECI_S_ABBREV] = in->param[eciDictionary] == 0;     /* the parameter is inverted */
    s->v[ECI_S_PHRASE_PRED] = in->phrase_pred;
    s->v[ECI_S_BUILTIN] = in->param[eciBuiltInDict];
    s->v[ECI_S_PAUSE_MODE] = in->param[eciPauseMode];
    s->v[ECI_S_WANT_PHON] = in->param[eciWantPhonemeIndices];
    s->v[ECI_S_ROMANISER] = in->param[eciRomanizer];
    s->v[ECI_S_CLARITY] = in->param[eciClarity];
    s->annot = in->param[eciInputType] != 0;
    s->real = in->param[eciRealWorldUnits] != 0;
    s->force = in->resend;
}

/* Reset synced-state record for `language`: unknown initially so all settings resend, except
   later-lineage languages which begin silently at preset 1 / 11,025 Hz and only send diffs. */
void eci_sent_begin(eci_inst *in, uint32_t language)
{
    eci_langinfo li;

    memset(&in->sent, 0, sizeof in->sent);
    in->sent.language = language;
    if (eci_lang_info(language, &li) == 0 && (li.d.inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0) {
        in->sent.v[ECI_S_RATE] = 11025;
        in->sent.v[ECI_S_WIDEBAND] = 0;
        in->sent.v[ECI_S_PRESET] = 1;
        for (int k = 0; k < 8; k++)
            in->sent.v[ECI_S_VOICE0 + k] = li.d.presets->reported[0].v[k];
        in->sent.v[ECI_S_TEXT_MODE] = CLARUS_DEF_TEXT_MODE;
        in->sent.v[ECI_S_NUMBER_MODE] = CLARUS_DEF_NUMBER_MODE;
        in->sent.v[ECI_S_ABBREV] = CLARUS_DEF_ABBREVIATIONS;
        in->sent.v[ECI_S_PHRASE_PRED] = CLARUS_DEF_PHRASE_PRED;
        in->sent.v[ECI_S_BUILTIN] = CLARUS_DEF_BUILTIN_DICT;
        in->sent.v[ECI_S_PAUSE_MODE] = CLARUS_DEF_PAUSE_MODE;
        in->sent.v[ECI_S_WANT_PHON] = CLARUS_DEF_WANT_PHONEMES;
        in->sent.v[ECI_S_ROMANISER] = CLARUS_DEF_ROMANISER;
        in->sent.v[ECI_S_CLARITY] = CLARUS_DEF_CLARITY;
        in->sent.known = (1u << ECI_S_N) - 1;
    }
}

/* Enqueue one CLARUS_RT_INTERFACE control item (`src_len` matches canonical annotation length). */
static int send_item(eci_inst *in, const clarus_ctl *item)
{
    eci_cmd *c = eci_cmd_new(in, ECI_CMD_CTL, item->ptr, item->ptr != NULL ? item->len : 0);

    if (c == NULL)
        return CLARUS_E_NOMEM;
    c->ctl = *item;
    c->ctl.ptr = NULL;
    return eci_enqueue(in, c);
}

static int send_ctl(eci_inst *in, int kind, int32_t value)
{
    clarus_ctl item;

    memset(&item, 0, sizeof item);
    item.kind = (uint16_t)kind;
    item.form = CLARUS_F_ABS;
    item.value = value;
    item.src_len = clarus_annot_setting_len(kind, CLARUS_F_ABS, value);
    return send_item(in, &item);
}

/* resend_all's item list, on the scratch stack (base/scratch.h). */
struct resend_tmp {
    clarus_ctl items[64];
};

static int resend_all_with(eci_inst *in, const eci_snap *s, const eci_langinfo *li, struct resend_tmp *t)
{
    clarus_resend st;
    clarus_ctl *items = t->items;
    int n;

    memset(&st, 0, sizeof st);
    st.preset = s->v[ECI_S_PRESET];
    for (int k = 0; k < 8; k++)
        st.voice[k] = s->v[ECI_S_VOICE0 + k];
    st.rate_hz = s->v[ECI_S_RATE];
    st.wideband = (uint8_t)s->v[ECI_S_WIDEBAND];
    st.text_mode = (uint8_t)s->v[ECI_S_TEXT_MODE];
    st.number_mode = (uint8_t)s->v[ECI_S_NUMBER_MODE];
    st.abbreviations = (uint8_t)s->v[ECI_S_ABBREV];
    st.phrase_prediction = (uint8_t)s->v[ECI_S_PHRASE_PRED];
    st.builtin_dict = (uint8_t)s->v[ECI_S_BUILTIN];
    st.pause_mode = (uint8_t)s->v[ECI_S_PAUSE_MODE];
    st.want_phonemes = (uint8_t)s->v[ECI_S_WANT_PHON];
    st.romaniser = (uint8_t)s->v[ECI_S_ROMANISER];
    st.clarity = (uint8_t)s->v[ECI_S_CLARITY];
    n = clarus_annot_resend(&li->d, &st, items, (int)(sizeof t->items / sizeof t->items[0]));
    if (n < 0)
        return n;
    for (int i = 0; i < n; i++)
        if (send_item(in, &items[i]) != 0)
            return CLARUS_E_NOMEM;
    memcpy(in->sent.v, s->v, sizeof in->sent.v);
    in->sent.known = (1u << ECI_S_N) - 1;
    return n;
}

/* Everything again, as clarus_annot_resend orders it. Returns how many items went, or an error. */
static int resend_all(eci_inst *in, const eci_snap *s, const eci_langinfo *li)
{
    size_t mark = clarus_scratch_mark();
    struct resend_tmp *t = CLARUS_SCRATCH_NEW(struct resend_tmp, 1);
    int n = t != NULL ? resend_all_with(in, s, li, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return n;
}

/*
 * Synchronise engine settings before sending text under *s. Language switches first: a switch to a
 * standard language resets the synced state, while a switch to a later-lineage language keeps it,
 * as the engine keeps its settings across the switch. Standard languages resend all settings on
 * force or unknown state via clarus_annot_resend; later-lineage languages only send settings that
 * differ from recorded state (docs/DESIGN.md).
 */
static int push_settings(eci_inst *in, const eci_snap *s)
{
    eci_langinfo li;
    bool later;
    int sent = 0;

    if (s->language != in->sent.language) {
        if (send_ctl(in, CLARUS_C_LANGUAGE, (int32_t)s->language) != 0)
            return CLARUS_E_NOMEM;
        if (eci_lang_later(s->language))
            in->sent.language = s->language;
        else
            eci_sent_begin(in, s->language);
        sent++;
    }
    if (eci_lang_info(s->language, &li) != 0)
        return CLARUS_E_INTERNAL;
    later = (li.d.inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0;
    if (!later && (s->force || in->sent.known != (1u << ECI_S_N) - 1)) {
        int n = resend_all(in, s, &li);

        return n < 0 ? n : sent + n;
    }
    for (int i = 0; i < ECI_S_N; i++) {
        if (i == ECI_S_PRESET)
            continue;
        if ((in->sent.known & 1u << i) != 0 && in->sent.v[i] == s->v[i])
            continue;
        if (send_ctl(in, field_kind[i], s->v[i]) != 0)
            return CLARUS_E_NOMEM;
        in->sent.v[i] = s->v[i];
        in->sent.known |= 1u << i;
        sent++;
    }
    return sent;
}

/* ---- mirror inline annotations onto ECI state ------------------------------------------------- */

typedef struct mirror_ctx {
    eci_inst *in;
    bool      records;          /* update what the getters answer                                 */
    bool      sent;             /* update the record of what the engine was told                  */
    bool      real;
    bool      lang_changed;
    uint32_t  language;
} mirror_ctx;

static void note_sent(mirror_ctx *mc, int field, int32_t value)
{
    if (mc->sent) {
        mc->in->sent.v[field] = value;
        mc->in->sent.known |= 1u << field;
    }
}

static void set_param(eci_inst *in, int parameter, int32_t value)
{
    clarus_mutex_lock(&in->get_lock);
    in->param[parameter] = value;
    clarus_mutex_unlock(&in->get_lock);
}

static void mirror_seen(void *ctx, const clarus_ctl *c)
{
    mirror_ctx *mc = ctx;
    eci_inst *in = mc->in;
    int k = -1;

    switch (c->kind) {
    case CLARUS_C_GENDER: k = CLARUS_VP_GENDER; break;
    case CLARUS_C_HEAD:   k = CLARUS_VP_HEAD;   break;
    case CLARUS_C_PITCH:  k = CLARUS_VP_PITCH;  break;
    case CLARUS_C_FLUCT:  k = CLARUS_VP_FLUCT;  break;
    case CLARUS_C_ROUGH:  k = CLARUS_VP_ROUGH;  break;
    case CLARUS_C_BREATH: k = CLARUS_VP_BREATH; break;
    case CLARUS_C_SPEED:  k = CLARUS_VP_SPEED;  break;
    case CLARUS_C_VOLUME: k = CLARUS_VP_VOLUME; break;
    case CLARUS_C_VOICE_PRESET:
        /* Preset selected in text updates active preset tracking without changing voice getters. */
        if (mc->records)
            in->preset = c->value;
        note_sent(mc, ECI_S_PRESET, c->value);
        return;
    case CLARUS_C_TEXT_MODE:
        if (mc->records)
            set_param(in, eciTextMode, c->value);
        note_sent(mc, ECI_S_TEXT_MODE, c->value);
        return;
    case CLARUS_C_NUMBER_MODE:
        if (mc->records)
            set_param(in, eciNumberMode, c->value);
        note_sent(mc, ECI_S_NUMBER_MODE, c->value);
        return;
    case CLARUS_C_ABBREV:          /* in the text 1 means on; the parameter is the inverse */
        if (mc->records)
            set_param(in, eciDictionary, c->value == 0);
        note_sent(mc, ECI_S_ABBREV, c->value != 0);
        return;
    case CLARUS_C_PHRASE_PRED:     /* kept, not readable; the default of parameter 11 is not changed */
        if (mc->records)
            in->phrase_pred = c->value != 0;
        note_sent(mc, ECI_S_PHRASE_PRED, c->value != 0);
        return;
    case CLARUS_C_LANGUAGE:
        if (!eci_lang_usable((uint32_t)c->value, true))
            return;
        if (mc->records)
            (void)eci_set_language(in, (uint32_t)c->value);
        if (mc->sent)
            in->sent.language = (uint32_t)c->value;     /* the engine switches at the annotation */
        mc->lang_changed = true;
        mc->language = (uint32_t)c->value;
        return;
    default:
        return;
    }
    /* A voice parameter set to a number. Relative and named forms are not mirrored. */
    if (c->form == CLARUS_F_ABS || c->form == CLARUS_F_REAL) {
        int32_t eng = eci_voice_mirror(in, k, c->value, c->form == CLARUS_F_REAL, mc->records);

        if (eng >= 0)
            note_sent(mc, ECI_S_VOICE0 + k, eng);
    }
}

/* Scans a piece of text as input filtering will, under the language and units it will be read
   in, and follows a change of language as input filtering does. */
static void mirror(eci_inst *in, const uint8_t *s, size_t n, uint32_t language, bool real,
                   bool records, bool sent)
{
    mirror_ctx mc = { in, records, sent, real, false, language };
    size_t off = 0;

    while (off < n) {
        eci_langinfo li;
        clarus_annot_env env;
        size_t used;

        if (eci_lang_info(mc.language, &li) != 0)
            return;
        env.lang = &li.d;
        env.real_world_units = real;
        mc.lang_changed = false;
        used = clarus_annot_observe(&env, s + off, n - off, mirror_seen, &mc);
        if (used == 0 || !mc.lang_changed)
            return;
        off += used;
    }
}

/* ---- the mode-0 path --------------------------------------------------------------------------- */

/* One piece of input to the engine: its settings, then the piece. */
static int feed(eci_inst *in, const eci_snap *s, bool is_mark, int32_t index,
                const uint8_t *text, size_t n, unsigned flags)
{
    eci_cmd *c;

    if (push_settings(in, s) < 0)
        return CLARUS_E_NOMEM;
    if (is_mark) {
        c = eci_cmd_new(in, ECI_CMD_CTL, NULL, 0);
        if (c != NULL) {
            c->ctl.kind = CLARUS_C_MARK_INDEX;
            c->ctl.value = index;
            c->ctl.src_len = clarus_annot_setting_len(CLARUS_C_MARK_INDEX, CLARUS_F_ABS, index);
        }
    } else {
        c = eci_cmd_new(in, ECI_CMD_TEXT, text, n);
        if (c != NULL)
            c->flags = flags;
    }
    if (eci_enqueue(in, c) != 0)
        return CLARUS_E_NOMEM;
    in->uncommitted = true;
    /* The engine now has whatever the text's own annotations set. */
    if (!is_mark && (flags & CLARUS_TX_ANNOT) != 0)
        mirror(in, text, n, s->language, s->real != 0, false, true);
    return 0;
}

void eci_queue1_clear(eci_inst *in)
{
    eci_elem *e, *next;

    for (e = in->q1_head; e != NULL; e = next) {
        next = e->next;
        if (e->snap.force)
            in->resend = true;  /* the event it carried has still to be honoured */
        free(e);
    }
    in->q1_head = in->q1_tail = NULL;
}

/* Hands the mode-1 queue to the engine in order, each element under its own snapshot. */
static int queue1_replay(eci_inst *in)
{
    eci_elem *e;
    int rc = 0;

    while (rc == 0 && (e = in->q1_head) != NULL) {
        in->q1_head = e->next;
        if (in->q1_head == NULL)
            in->q1_tail = NULL;
        rc = feed(in, &e->snap, e->is_mark, e->index, e->text, e->n, e->flags);
        free(e);
    }
    if (rc != 0)
        eci_queue1_clear(in);
    return rc;
}

static int queue1_append(eci_inst *in, const eci_snap *s, bool is_mark, int32_t index,
                         const uint8_t *text, size_t n, unsigned flags)
{
    eci_elem *e = malloc(sizeof *e + n + 1);

    if (e == NULL)
        return CLARUS_E_NOMEM;
    e->next = NULL;
    e->snap = *s;
    e->is_mark = is_mark;
    e->index = index;
    e->flags = flags;
    e->n = n;
    if (n > 0)
        memcpy(e->text, text, n);
    e->text[n] = 0;
    if (in->q1_tail != NULL)
        in->q1_tail->next = e;
    else
        in->q1_head = e;
    in->q1_tail = e;
    return 0;
}

/* Mode 0 without an output buffer rejects text/marks while still pushing due setting updates. */
static int refuse_nowhere(eci_inst *in)
{
    eci_snap s;

    eci_snapshot(in, &s);
    if (push_settings(in, &s) > 0)
        in->uncommitted = true;
    in->resend = false;
    return 0;
}

int eci_do_add_text(eci_inst *in, const void *text)
{
    const uint8_t *s = text;
    clarus_buf read = CLARUS_BUF_INIT;
    eci_snap snap;
    size_t n;
    unsigned flags = 0;
    bool mode1 = in->param[eciSynthMode] == 1, claimed = false;
    int rc;

    if (s == NULL)
        return 0;
    if (!mode1 && in->out == NULL)
        return refuse_nowhere(in);
    n = strlen(text);

    /* Skip leading UTF-8 BOM except for script-converter languages whose raw bytes may collide. */
    if (n >= 3 && s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF
        && in->cur.d.inv.facts->encoding != CLARUS_ENC_CONVERTER) {
        s += 3;
        n -= 3;
    }

    rc = eci_filter_text(in, s, n, &read, &claimed);
    if (rc < 0) {
        clarus_buf_free(&read);
        return 0;
    }
    if (rc > 0) {               /* read as a document: what the reader wrote is UTF-8 */
        s = read.p != NULL ? read.p : (const uint8_t *)"";
        n = read.len;
        flags |= CLARUS_TX_UTF8;
        if (claimed)
            set_param(in, eciInputType, 1);     /* stays enabled after automatic SSML claim */
    }
    if (in->param[eciInputType] != 0)
        flags |= CLARUS_TX_ANNOT;
    if (in->param[eciRealWorldUnits] != 0)
        flags |= CLARUS_TX_REAL;

    if (n == 0) {               /* an empty string is accepted and adds nothing */
        clarus_buf_free(&read);
        return 1;
    }
    eci_snapshot(in, &snap);    /* before the text's own annotations move the records */
    if (mode1) {
        rc = queue1_append(in, &snap, false, 0, s, n, flags);
    } else {
        rc = queue1_replay(in); /* flush any queued mode-1 items first */
        if (rc == 0)
            rc = feed(in, &snap, false, 0, s, n, flags);
    }
    if (rc == 0) {
        in->resend = false;
        if ((flags & CLARUS_TX_ANNOT) != 0)
            mirror(in, s, n, snap.language, snap.real != 0, true, false);
    }
    clarus_buf_free(&read);
    return rc == 0;
}

int eci_do_insert_index(eci_inst *in, int index)
{
    eci_snap snap;
    int rc;

    eci_snapshot(in, &snap);
    if (in->param[eciSynthMode] == 1) {
        rc = queue1_append(in, &snap, true, index, NULL, 0, 0);
    } else {
        if (in->out == NULL)
            return refuse_nowhere(in);  /* no destination: discard mark cleanly */
        rc = queue1_replay(in);
        if (rc == 0)
            rc = feed(in, &snap, true, index, NULL, 0, 0);
    }
    if (rc == 0)
        in->resend = false;
    return rc == 0;
}

static int commit(eci_inst *in)
{
    eci_cmd *c = eci_cmd_new(in, ECI_CMD_COMMIT, NULL, 0);

    if (c == NULL)
        return CLARUS_E_NOMEM;
    if (eci_enqueue(in, c) != 0)
        return CLARUS_E_NOMEM;
    in->outstanding++;
    in->uncommitted = false;
    return 0;
}

int eci_do_synthesize(eci_inst *in)
{
    if (in->q1_head != NULL) {
        if (in->out == NULL) {
            /* No sample buffer: discard queue cleanly rather than leaving speaking stuck. */
            eci_queue1_clear(in);
            if (in->param[eciSynthMode] == 1)
                return 0;
        } else if (queue1_replay(in) != 0) {
            return 0;
        }
    }
    if (!in->uncommitted)
        return 1;               /* nothing was added since the last commit */
    return commit(in) == 0;
}

int eci_do_clear_input(eci_inst *in)
{
    eci_queue1_clear(in);       /* mode 0 has no such queue: nothing is discarded */
    return 1;
}

/*
 * eciGeneratePhonemes: switches output mode to CLARUS_OUT_PHONEMES, replays the mode-1 queue, and
 * delivers report bytes into caller's buffer without speaking.
 */
int eci_do_generate_phonemes(eci_inst *in, int room, void *buffer)
{
    short *out = in->out;
    eci_cmd *c;
    int rc;

    if (in->cb == NULL || in->param[eciSynthMode] != 1 || room < 2 || buffer == NULL)
        return 0;
    if (in->paused)
        return 0;               /* paused: behave consistently with eciSynchronize */
    if (in->q1_head == NULL)
        return 1;               /* an empty queue: nothing is delivered */

    in->phon = buffer;
    in->phon_room = room;
    in->out = NULL;
    c = eci_cmd_new(in, ECI_CMD_BEGIN, NULL, 0);
    rc = eci_enqueue(in, c);
    if (rc == 0) {
        in->uncommitted = true;
        rc = queue1_replay(in);
    }
    if (rc == 0)
        rc = commit(in);
    in->out = out;
    if (rc != 0) {
        eci_do_stop(in);
        in->phon = NULL;
        in->phon_room = 0;
        return 0;
    }
    eci_drain(in);
    in->phon = NULL;
    in->phon_room = 0;
    return 1;
}

/* eciTestPhrase: reset stream, select preset 1 onto voice 0, speak "1 2 3." and commit. */
int eci_do_test_phrase(eci_inst *in)
{
    eci_do_stop(in);
    (void)eci_do_copy_voice(in, 1, 0);
    if (!eci_do_add_text(in, "1 2 3."))
        return 0;
    return eci_do_synthesize(in);
}
