/*
 * ssml/ssml.c -- SSML document-to-annotation conversion engine.
 *
 * Maintains an open-element stack recording previous state per element so closing tags unwind
 * nested changes cleanly (numeric attributes revert to enclosing scope, while pitch/range/rate
 * reset to neutral and re-apply remaining open elements).
 *
 * Specific behaviours:
 *   - closing a strong emphasis element re-emits open enclosing pause-level emphasis elements
 *     (strong/moderate), not word-accent levels;
 *   - only `voice` elements re-apply open prosody across language changes (`p`, `s`, `speak` do not);
 *   - `sub` or `phoneme` inside a silent region suppresses its content and exits cleanly;
 *   - entities inside attributes/text follow standard XML decoding without double-unescaping.
 *
 * Layer 4.
 */
#include "ssml/ssml_int.h"
#include "utt/ctl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the stack of open elements --------------------------------------------------------------- */

typedef enum {
    FK_UNKNOWN,         /* an element the reader does not know: transparent                         */
    FK_PASS,            /* a known element passed over whole in a silent region                     */
    FK_SPEAK,           /* speak, p, s, paragraph, sentence, prompt: they enter a language          */
    FK_PLAIN,           /* break, mark, hidden content: nothing to do at the end                    */
    FK_AUDIO, FK_SAYAS, FK_PROSODY, FK_EMPHASIS, FK_VOICE
} frame_kind;

typedef enum {
    SA_NONE, SA_NUMBER, SA_TRIM, SA_BOOL, SA_DATE, SA_SPELL
} sayas_mode;

typedef struct frame {
    frame_kind kind;
    size_t     na, nb;              /* the name in the document, for matching the end tag         */
    bool       sentence;            /* SPEAK: a p, s, paragraph or sentence (pause at its close)  */
    uint32_t   lang_prev;           /* the language in force outside this element                 */
    bool       hides;               /* the element hid its content (hidden was raised)            */
    ssml_tok   tok;                 /* AUDIO: its tag, for the source at the end tag              */
    char       ann[3][SSML_ANN_MAX]; /* prosody: pitch, range, rate as this element wrote them    */
    bool       has[3];
    int        vol_prev;
    int        emph;                /* 0 transparent, 1 strong, 2 moderate, 3 word accent         */
    int        voice_prev;
    bool       voice_wrote;
    sayas_mode sa;
    bool       sa_done;             /* DATE: the first run has been treated                       */
    bool       sa_close;            /* a "]" is written at the end                                */
} frame;

typedef struct reader {
    const clarus_ssml_env *env;
    const uint8_t      *doc;
    ssml_text           out;
    bool                err;        /* A5.4: the document is empty                                */
    bool                oom;
    int                 hidden;
    uint32_t            lang;       /* the language in force; 0 for one the build lacks or none   */
    uint32_t            told;       /* the language the engine was last told                      */
    int                 voice;
    int                 vol;
    int                 guard;      /* 0, 1 after a pause, 2 after a spelled run                  */
    int                 depth;
    frame               st[CLARUS_SSML_MAX_DEPTH];
} reader;

static bool lang_avail(const reader *r, uint32_t w)
{
    int i;
    if (w == 0)
        return false;
    if (w == r->env->base_language)
        return true;
    for (i = 0; i < r->env->nlanguages; i++)
        if (r->env->languages[i] == w)
            return true;
    return false;
}

static uint8_t feat(const reader *r)
{
    return r->env->features != NULL ? r->env->features(r->env->ctx, r->lang) : 0;
}

static bool silent(const reader *r)
{
    return !lang_avail(r, r->lang);
}

static bool writable(const reader *r)
{
    return !r->err && r->hidden == 0 && !silent(r);
}

/* Writes, if writing is on. A pause or a spelled run guards the next thing against a digit. */
static void put(reader *r, const void *b, size_t n)
{
    if (n == 0 || !writable(r))
        return;
    if (r->guard != 0 && *(const uint8_t *)b >= '0' && *(const uint8_t *)b <= '9')
        ssml_text_putc(&r->out, ' ');
    r->guard = 0;
    ssml_text_put(&r->out, b, n);
    if (r->out.oom)
        r->oom = true;
}

static void puts_(reader *r, const char *s)
{
    put(r, s, strlen(s));
}

/* " `" + ann + " ", the shape of every annotation that stands between two words. */
static void put_ann(reader *r, const char *ann)
{
    char buf[SSML_ANN_MAX + 8];
    snprintf(buf, sizeof buf, " %s ", ann);
    puts_(r, buf);
}

static void put_vol(reader *r, int v)
{
    char buf[SSML_ANN_MAX];
    snprintf(buf, sizeof buf, "`vv%d", v);
    put_ann(r, buf);
}

/* ---- attributes ------------------------------------------------------------------------------- */

typedef struct val { ssml_text t; bool present; } val;

/* Fetches attribute `name` of the tag, decoded, into *v. */
static void attr(const reader *r, const ssml_tok *t, const char *name, val *v)
{
    ssml_scan s;
    size_t    a, b;
    s.doc = r->doc;
    s.n = SIZE_MAX / 2;
    s.pos = 0;
    v->t.len = 0;
    v->present = ssml_attr_find(&s, t, name, &a, &b);
    if (v->present)
        ssml_decode(r->doc + a, b - a, &v->t);
}

static bool is_digits(const uint8_t *s, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9')
            return false;
    return true;
}

/* ---- languages -------------------------------------------------------------------------------- */

static void reapply(reader *r);

static void put_lang(reader *r, uint32_t w)
{
    char buf[40];
    snprintf(buf, sizeof buf, " `l%u.%u ", (unsigned)(w >> 16), (unsigned)(w & 0xffu));
    puts_(r, buf);
}

/* Enters the language of an xml:lang value (A7.1): returns whether an annotation was written. */
static bool enter_lang(reader *r, const val *v)
{
    size_t before = r->out.len;
    r->lang = ssml_lang_of(v->t.p, v->t.len);
    if (!lang_avail(r, r->lang))
        r->lang = 0;
    if (r->lang != 0 && r->lang != r->told && writable(r)) {
        put_lang(r, r->lang);
        r->told = r->lang;
    }
    return r->out.len != before;
}

/* Leaves it: the annotation for the language now in force is written when it is not the one the
   engine holds. Returns whether one was written. */
static bool leave_lang(reader *r, uint32_t prev)
{
    size_t before = r->out.len;
    r->lang = prev;
    if (lang_avail(r, r->lang) && r->lang != r->told && writable(r)) {
        put_lang(r, r->lang);
        r->told = r->lang;
    }
    return r->out.len != before;
}

/* ---- prosody re-application ------------------------------------------------------------------- */

static int open_prosody(const reader *r)
{
    int i, n = 0;
    for (i = 0; i < r->depth; i++)
        n += r->st[i].kind == FK_PROSODY;
    return n;
}

static void emit_open(reader *r, int which)
{
    int i;
    for (i = 0; i < r->depth; i++)
        if (r->st[i].kind == FK_PROSODY && r->st[i].has[which])
            put_ann(r, r->st[i].ann[which]);
}

/* A6.15: a voice or language annotation loads a whole preset, so what the open prosody elements
   set is written again. */
static void reapply(reader *r)
{
    uint8_t f = feat(r);
    if (f & CLARUS_SSML_PITCH) {
        emit_open(r, 0);
        emit_open(r, 1);
        if (open_prosody(r) > 0)
            put_vol(r, r->vol);
    }
    if (f & CLARUS_SSML_RATE)
        emit_open(r, 2);
}

/* ---- text ------------------------------------------------------------------------------------- */

static void spell(reader *r, const uint8_t *s, size_t n)
{
    size_t i = 0;
    while (n > 0 && ssml_is_space(s[n - 1]))
        n--;
    while (i < n && ssml_is_space(s[i]))
        i++;
    while (i < n) {
        size_t k = ssml_char_len(s + i, n - i);
        if (k == 1 && (s[i] == 'a' || s[i] == 'A' || s[i] == '-' || s[i] == '&')) {
            puts_(r, " `ts2 ");
            put(r, s + i, 1);
            puts_(r, " `ts0 ");
        } else {
            puts_(r, " ");
            put(r, s + i, k);
        }
        i += k;
    }
    r->guard = 2;
}

static void treat_date(reader *r, const uint8_t *s, size_t n)
{
    size_t         a, m, i, nf = 0;
    const uint8_t *p;
    bool           py, pm, pd;
    char           buf[16], fmt[4], flds[3][8];

    for (a = 0; a < n && s[a] == ' '; a++)
        ;
    m = n - a;
    if (n < 8 || n > 12 || m < 8) {
        put(r, s, n);
        return;
    }
    p = s + a;
    py = is_digits(p, 4);
    pm = is_digits(p + 4, 2);
    pd = is_digits(p + 6, 2);
    if (!pm) {
        put(r, s, n);
        return;
    }
    if (!py && !pd) {
        put(r, p + 4, 2);
        return;
    }
    fmt[0] = 'm';
    memcpy(flds[nf++], "\0\0\0\0\0\0\0", 7);
    memcpy(flds[0], p + 4, 2);
    i = 1;
    if (pd) {
        fmt[i++] = 'd';
        memset(flds[nf], 0, 8);
        memcpy(flds[nf++], p + 6, 2);
    }
    if (py) {
        fmt[i++] = 'y';
        memset(flds[nf], 0, 8);
        memcpy(flds[nf++], p, 4);
    }
    fmt[i] = 0;
    snprintf(buf, sizeof buf, " `date%s[", fmt);
    puts_(r, buf);
    for (i = 0; i < nf; i++) {
        if (i > 0)
            puts_(r, "/");
        puts_(r, flds[i]);
    }
    puts_(r, "]");
}

static void treat(reader *r, frame *f, const uint8_t *s, size_t n)
{
    size_t a = 0, b = n, i;

    switch (f->sa) {
    case SA_SPELL:
        spell(r, s, n);
        return;
    case SA_DATE:
        if (f->sa_done)
            put(r, s, n);
        else {
            f->sa_done = true;
            treat_date(r, s, n);
        }
        return;
    case SA_NUMBER: {
        int32_t v;
        char    num[16];
        while (b > a && ssml_is_space(s[b - 1]))
            b--;
        while (a < b && ssml_is_space(s[a]))
            a++;
        if (a < b && s[a] >= '0' && s[a] <= '9') {
            if (is_digits(s + a, b - a))
                put(r, s + a, b - a);
            else
                put(r, s, n);
        } else if (ssml_roman(s + a, b - a, &v)) {
            snprintf(num, sizeof num, "%ld", (long)v);
            puts_(r, num);
        } else {
            put(r, s, n);
        }
        return;
    }
    case SA_TRIM:
    case SA_BOOL:
        while (b > a && ssml_is_space(s[b - 1]))
            b--;
        while (a < b && ssml_is_space(s[a]))
            a++;
        for (i = a; i < b; i++) {
            uint8_t c = s[i];
            if (f->sa == SA_BOOL && c >= 'A' && c <= 'Z')
                c = (uint8_t)(c + 32);
            put(r, &c, 1);
        }
        return;
    case SA_NONE:
    default:
        put(r, s, n);
    }
}

static void text(reader *r, const uint8_t *raw, size_t n, bool literal)
{
    ssml_text d = { NULL, 0, 0, false };
    int       i;

    if (literal)
        ssml_text_put(&d, raw, n);
    else
        ssml_decode(raw, n, &d);
    if (d.oom)
        r->oom = true;
    else if (d.len > 0 && writable(r)) {
        frame *f = NULL;
        for (i = r->depth - 1; i >= 0 && f == NULL; i--)
            if (r->st[i].kind == FK_SAYAS)
                f = &r->st[i];
        if (f != NULL)
            treat(r, f, d.p, d.len);
        else
            put(r, d.p, d.len);
    }
    ssml_text_free(&d);
}

/* ---- elements --------------------------------------------------------------------------------- */

static bool name_is(const reader *r, const ssml_tok *t, const char *w)
{
    return ssml_ieq(r->doc + t->a, t->b - t->a, w);
}

static bool is_known(const reader *r, const ssml_tok *t)
{
    static const char *const known[] = {
        "speak", "p", "s", "paragraph", "sentence", "prompt", "break", "mark", "audio", "desc",
        "metadata", "sub", "phoneme", "say-as", "prosody", "emphasis", "voice"
    };
    size_t i;
    for (i = 0; i < CLARUS_COUNT(known); i++)
        if (name_is(r, t, known[i]))
            return true;
    return false;
}

static void ipa_words(reader *r, const uint8_t *s, size_t n)
{
    size_t i = 0;
    const clarus_ssml_env *e = r->env;
    while (i < n) {
        ssml_text w = { NULL, 0, 0, false };
        while (i < n && s[i] == ' ')
            i++;
        while (i < n && s[i] != ' ') {
            const uint8_t *sym = NULL;
            size_t symlen = 0, k = 0;
            if (e->ipa != NULL)
                k = e->ipa(e->ctx, r->lang, s + i, n - i, &sym, &symlen);
            if (k == 0 || k > n - i)
                k = ssml_char_len(s + i, n - i);
            else if (sym != NULL)
                ssml_text_put(&w, sym, symlen);
            i += k;
        }
        if (w.len > 0) {
            puts_(r, " `[");
            put(r, w.p, w.len);
            puts_(r, "]");
        }
        if (w.oom)
            r->oom = true;
        ssml_text_free(&w);
    }
}

static void open_say_as(reader *r, frame *f, const ssml_tok *t)
{
    val         kind = { { NULL, 0, 0, false }, false }, fmt = kind, det = kind;
    const char *open = NULL;
    char        dbuf[24];
    bool        spelling = false;
    const uint8_t *k;
    size_t      kn;

    f->kind = FK_SAYAS;
    f->sa = SA_NUMBER;
    attr(r, t, "interpret-as", &kind);
    attr(r, t, "format", &fmt);
    attr(r, t, "detail", &det);
    k = kind.t.p;
    kn = kind.t.len;
#define KIND(w) ssml_ieq(k, kn, w)
    if (!kind.present) {
        r->err = true;
    } else if (KIND("letters") || KIND("digits") || KIND("vxml:digits")) {
        f->sa = SA_SPELL;
        spelling = true;
    } else if (KIND("cardinal") || KIND("vxml:number")) {
        open = " `card[";
    } else if (KIND("ordinal")) {
        open = " `ord[";
    } else if (KIND("number")) {
        if (fmt.present && ssml_ieq(fmt.t.p, fmt.t.len, "cardinal"))
            open = " `card[";
        else if (fmt.present && ssml_ieq(fmt.t.p, fmt.t.len, "telephone"))
            open = det.present && ssml_ieq(det.t.p, det.t.len, "punctuation") ? " `telpunc[" : " `tel[";
        else
            open = " `ord[";
    } else if (KIND("vxml:phone")) {
        open = " `telpunc[";
    } else if (KIND("vxml:time")) {
        open = " `time[";
    } else if (KIND("date")) {
        /* SSML accepts only the multi-field date formats. */
        f->sa = SA_NONE;
        for (int i = CLARUS_SA_DATE_MDY; fmt.present && i <= CLARUS_SA_DATE_DM; i++)
            if (ssml_ieq(fmt.t.p, fmt.t.len, clarus_sayas_name[i] + 4)) {
                snprintf(dbuf, sizeof dbuf, " `%s[", clarus_sayas_name[i]);
                open = dbuf;
                f->sa = SA_TRIM;
                break;
            }
    } else if (KIND("vxml:boolean")) {
        f->sa = SA_BOOL;
        open = " `bool[";
    } else if (KIND("vxml:currency")) {
        f->sa = SA_TRIM;
        open = " `cur[";
    } else if (KIND("vxml:date")) {
        f->sa = SA_DATE;
    } else {
        r->err = true;
        f->sa = SA_NONE;
    }
#undef KIND
    if (!spelling && !(feat(r) & CLARUS_SSML_SAYAS)) {
        f->sa = SA_NONE;
        open = NULL;
    }
    if (open != NULL) {
        f->sa_close = writable(r);
        puts_(r, open);
    }
    ssml_text_free(&kind.t);
    ssml_text_free(&fmt.t);
    ssml_text_free(&det.t);
}

static void open_prosody_el(reader *r, frame *f, const ssml_tok *t)
{
    static const char *const nm[3] = { "pitch", "range", "rate" };
    static const int  which[3] = { 'b', 'f', 's' };
    uint8_t ft = feat(r);
    bool    any = false;
    int     k, nv = r->vol;
    val     v = { { NULL, 0, 0, false }, false };

    f->kind = FK_PROSODY;
    f->vol_prev = r->vol;
    for (k = 0; k < 3; k++) {
        attr(r, t, nm[k], &v);
        if (!v.present)
            continue;
        any = true;
        if (!(ft & (k == 2 ? CLARUS_SSML_RATE : CLARUS_SSML_PITCH)))
            continue;
        f->has[k] = ssml_prosody_ann(which[k], v.t.p, v.t.len, f->ann[k]) > 0;
        if (!f->has[k])
            r->err = true;
    }
    attr(r, t, "volume", &v);
    if (v.present) {
        any = true;
        nv = ssml_volume(v.t.p, v.t.len, r->vol);
        if (nv < 0) {
            r->err = true;
            nv = r->vol;
        }
    }
    attr(r, t, "duration", &v);
    if (v.present)
        r->err = true;
    attr(r, t, "contour", &v);
    if (v.present || !any)
        r->err = true;
    for (k = 0; k < 3; k++)
        if (f->has[k])
            put_ann(r, f->ann[k]);
    if (nv != r->vol) {
        put_vol(r, nv);
        r->vol = nv;
    }
    ssml_text_free(&v.t);
}

static void open_voice(reader *r, frame *f, const ssml_tok *t)
{
    val           l = { { NULL, 0, 0, false }, false }, g = l, a = l, n = l, vr = l;
    ssml_voice_req q;
    bool          wrote;
    int           nv;

    f->kind = FK_VOICE;
    attr(r, t, "xml:lang", &l);
    attr(r, t, "gender", &g);
    attr(r, t, "age", &a);
    attr(r, t, "name", &n);
    attr(r, t, "variant", &vr);
    memset(&q, 0, sizeof q);
    if (n.present) { q.name = n.t.p; q.name_len = n.t.len; }
    if (g.present) { q.gender = g.t.p; q.gender_len = g.t.len; }
    if (a.present) { q.age = a.t.p; q.age_len = a.t.len; }
    if (vr.present) { q.variant = vr.t.p; q.variant_len = vr.t.len; }
    if (!l.present && !g.present && !a.present && !n.present && !vr.present)
        r->err = true;
    f->voice_prev = r->voice;
    wrote = l.present ? enter_lang(r, &l) : false;
    nv = ssml_voice_select(r->voice, &q);
    if (nv != r->voice && writable(r)) {
        char buf[16];
        snprintf(buf, sizeof buf, " `v%d ", nv);
        puts_(r, buf);
        r->voice = nv;
        wrote = true;
    }
    f->voice_wrote = wrote;
    if (wrote)
        reapply(r);
    ssml_text_free(&l.t);
    ssml_text_free(&g.t);
    ssml_text_free(&a.t);
    ssml_text_free(&n.t);
    ssml_text_free(&vr.t);
}

/* Opens the element; false when reading must stop (nested too deep). */
static bool open_elem(reader *r, const ssml_tok *t)
{
    frame *f;
    val    v = { { NULL, 0, 0, false }, false }, v2 = v;
    bool   sil, known_el;

    if (r->depth >= CLARUS_SSML_MAX_DEPTH) {
        r->err = true;                  /* nesting limit exceeded */
        return false;
    }
    f = &r->st[r->depth];
    memset(f, 0, sizeof *f);
    f->na = t->a;
    f->nb = t->b;
    f->tok = *t;
    f->kind = FK_UNKNOWN;
    f->lang_prev = r->lang;
    known_el = is_known(r, t);
    sil = silent(r);
    r->depth++;

#define IS(w) name_is(r, t, w)
    if (r->hidden > 0 && known_el && !IS("metadata")) {
        r->err = true;
    } else if (IS("speak") || IS("p") || IS("s") || IS("paragraph") || IS("sentence") || IS("prompt")) {
        f->kind = FK_SPEAK;
        f->sentence = !IS("speak") && !IS("prompt");
        attr(r, t, "xml:lang", &v);
        if (IS("speak")) {
            attr(r, t, "version", &v2);
            if (r->env->lenient) {
                if (v2.present && (v2.t.len != 3 || (memcmp(v2.t.p, "1.0", 3) != 0 && memcmp(v2.t.p, "1.1", 3) != 0)))
                    r->err = true;
            } else if (!v.present || !v2.present || v2.t.len != 3 || memcmp(v2.t.p, "1.0", 3) != 0) {
                r->err = true;
            }
        }
        if (v.present)
            enter_lang(r, &v);
    } else if (IS("voice")) {
        open_voice(r, f, t);
    } else if (IS("metadata") || IS("desc")) {
        f->kind = FK_PLAIN;
        f->hides = true;
        r->hidden++;
    } else if (IS("sub") || IS("phoneme")) {
        f->kind = FK_PLAIN;
        if (!sil) {
            if (IS("sub")) {
                attr(r, t, "alias", &v);
                if (!v.present)
                    r->err = true;
                else
                    put(r, v.t.p, v.t.len);
            } else {
                bool ibm = true, ok = true;
                attr(r, t, "alphabet", &v2);
                if (v2.present) {
                    if (ssml_ieq(v2.t.p, v2.t.len, "ipa"))
                        ibm = false;
                    else if (!ssml_ieq(v2.t.p, v2.t.len, "ibm"))
                        ok = false;
                }
                attr(r, t, "ph", &v);
                if (!ok || !v.present)
                    r->err = true;
                else if (ibm) {
                    puts_(r, " `[");
                    put(r, v.t.p, v.t.len);
                    puts_(r, "]");
                } else if (!(feat(r) & CLARUS_SSML_PHONEME))
                    r->err = true;
                else
                    ipa_words(r, v.t.p, v.t.len);
            }
        }
        f->hides = true;
        r->hidden++;
    } else if (sil && known_el) {
        /* break, mark, audio, say-as, prosody, emphasis: passed over whole (A5.3). */
        f->kind = FK_PASS;
    } else if (IS("break")) {
        long ms = 500;
        f->kind = FK_PLAIN;
        attr(r, t, "time", &v);
        if (!v.present)
            attr(r, t, "strength", &v);
        if (v.present)
            ms = ssml_break_ms(v.t.p, v.t.len);
        if (ms < 0)
            r->err = true;
        else {
            char buf[32];
            snprintf(buf, sizeof buf, " `p%ld", ms);
            puts_(r, buf);
            if (writable(r))
                r->guard = 1;
        }
    } else if (IS("mark")) {
        f->kind = FK_PLAIN;
        attr(r, t, "name", &v);
        if (!v.present)
            r->err = true;
        else {
            puts_(r, " `ui\"");
            put(r, v.t.p, v.t.len);
            puts_(r, "\" ");
        }
    } else if (IS("audio")) {
        f->kind = FK_AUDIO;
        attr(r, t, "src", &v);
        if (!v.present)
            r->err = true;
        else if (v.t.len > 0) {
            puts_(r, " `aud\"BEGIN_AUDIO:");
            put(r, v.t.p, v.t.len);
            puts_(r, "\" ");
        }
    } else if (IS("say-as")) {
        open_say_as(r, f, t);
    } else if (IS("prosody")) {
        open_prosody_el(r, f, t);
    } else if (IS("emphasis")) {
        f->kind = FK_EMPHASIS;
        if (feat(r) & CLARUS_SSML_EMPHASIS) {
            attr(r, t, "level", &v);
            if (v.present && ssml_ieq(v.t.p, v.t.len, "strong")) {
                f->emph = 1;
                puts_(r, " `p1 `vs%-20 ");
            } else if (v.present && ssml_ieq(v.t.p, v.t.len, "none")) {
                f->emph = 3;
                puts_(r, " `0 ");
            } else if (v.present && ssml_ieq(v.t.p, v.t.len, "reduced")) {
                f->emph = 3;
                puts_(r, " `00 ");
            } else {
                f->emph = 2;
                puts_(r, " `p1 ");
            }
        }
    }
#undef IS
    ssml_text_free(&v.t);
    ssml_text_free(&v2.t);
    return true;
}

static void pause_if_needed(reader *r)
{
    size_t n = r->out.len;
    if (n == 0 || !writable(r))
        return;
    while (n > 0 && (r->out.p[n - 1] == ' ' || r->out.p[n - 1] == '\t' || r->out.p[n - 1] == '\r' ||
                     r->out.p[n - 1] == '\n'))
        n--;
    if (n == 0)
        return;
    switch (r->out.p[n - 1]) {
    case '.': case ',': case ';': case '!': case '?': case ':':
        break;
    default:
        puts_(r, " `p500");
        r->guard = 1;
    }
}

static void close_elem(reader *r)
{
    /* The element is taken off first: what is re-applied is what stays open. */
    frame me = r->st[r->depth - 1];
    int   k;

    r->depth--;
    if (me.hides)
        r->hidden--;

    switch (me.kind) {
    case FK_SPEAK:
        if (me.sentence)
            pause_if_needed(r);
        leave_lang(r, me.lang_prev);
        break;
    case FK_AUDIO: {
        val v = { { NULL, 0, 0, false }, false };
        attr(r, &me.tok, "src", &v);
        if (v.present && v.t.len > 0) {
            puts_(r, " `aud\"CLOSE_AUDIO:");
            put(r, v.t.p, v.t.len);
            puts_(r, "\" ");
        }
        ssml_text_free(&v.t);
        break;
    }
    case FK_SAYAS:
        if (me.sa_close)
            puts_(r, "]");
        break;
    case FK_PROSODY:
        for (k = 0; k < 3; k++) {
            static const char *const neutral[3] = { "`vbmed", "`vfmed", "`vsmed" };
            if (me.has[k]) {
                put_ann(r, neutral[k]);
                emit_open(r, k);
            }
        }
        if (me.vol_prev != r->vol)
            put_vol(r, me.vol_prev);
        r->vol = me.vol_prev;
        break;
    case FK_EMPHASIS:
        if (me.emph == 1) {
            int i;
            puts_(r, " `p1 ");
            put_ann(r, "`vsmed");
            emit_open(r, 2);
            for (i = 0; i < r->depth; i++)
                if (r->st[i].kind == FK_EMPHASIS) {
                    if (r->st[i].emph == 1)
                        puts_(r, " `p1 `vs%-20 ");
                    else if (r->st[i].emph == 2)
                        puts_(r, " `p1 ");
                }
        } else if (me.emph == 2) {
            puts_(r, " `p1 ");
        }
        break;
    case FK_VOICE: {
        bool wrote = leave_lang(r, me.lang_prev);
        if (r->voice != me.voice_prev) {
            if (writable(r)) {
                char buf[16];
                snprintf(buf, sizeof buf, " `v%d ", me.voice_prev);
                puts_(r, buf);
                wrote = true;
            }
            r->voice = me.voice_prev;
        }
        if (wrote)
            reapply(r);
        break;
    }
    default:
        break;
    }
}

static bool end_matches(const reader *r, const ssml_tok *t)
{
    const frame *top;
    size_t       i, n = t->b - t->a;
    if (r->depth == 0)
        return false;
    top = &r->st[r->depth - 1];
    if (top->nb - top->na != n)
        return false;
    for (i = 0; i < n; i++) {
        uint8_t x = r->doc[top->na + i], y = r->doc[t->a + i];
        if (x >= 'A' && x <= 'Z') x = (uint8_t)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (uint8_t)(y + 32);
        if (x != y)
            return false;
    }
    return true;
}

/* ---- the reader ------------------------------------------------------------------------------- */

int ssml_read(const clarus_ssml_env *env, const uint8_t *doc, size_t n, ssml_text *out)
{
    reader   *r;
    ssml_scan sc;
    ssml_tok  t;
    int       rc = 0;
    bool      stop = false;

    if (env == NULL || (doc == NULL && n > 0) || out == NULL)
        return CLARUS_E_ARG;
    r = calloc(1, sizeof *r);
    if (r == NULL)
        return CLARUS_E_NOMEM;
    r->env = env;
    r->doc = doc;
    r->lang = r->told = env->base_language;
    r->voice = env->base_voice;
    r->vol = env->base_volume;
    sc.doc = doc;
    sc.n = n;
    sc.pos = 0;

    while (!stop && !r->err && !r->oom) {
        ssml_scan_next(&sc, &t);
        switch (t.kind) {
        case SSML_TOK_EOF:
        case SSML_TOK_BAD:
            stop = true;
            break;
        case SSML_TOK_NOTHING:
            break;
        case SSML_TOK_TEXT:
            text(r, doc + t.a, t.b - t.a, false);
            break;
        case SSML_TOK_CDATA:
            text(r, doc + t.a, t.b - t.a, true);
            break;
        case SSML_TOK_START:
            if (!open_elem(r, &t))
                stop = true;
            else if (t.empty && !r->err)
                close_elem(r);
            break;
        case SSML_TOK_END:
            if (end_matches(r, &t))
                close_elem(r);
            else
                stop = true;
            break;
        }
    }
    if (r->oom)
        rc = CLARUS_E_NOMEM;
    else if (!r->err) {
        ssml_text_put(out, r->out.p, r->out.len);
        if (out->oom)
            rc = CLARUS_E_NOMEM;
    }
    ssml_text_free(&r->out);
    free(r);
    return rc;
}

int clarus_ssml_convert(const clarus_ssml_env *env, const uint8_t *doc, size_t n, clarus_buf *out)
{
    ssml_text t = { NULL, 0, 0, false };
    int       rc;

    if (out == NULL)
        return CLARUS_E_ARG;
    rc = ssml_read(env, doc, n, &t);
    if (rc == 0 && t.len > 0)
        rc = clarus_buf_append(out, t.p, t.len);
    ssml_text_free(&t);
    return rc;
}

bool clarus_ssml_looks_like_document(const uint8_t *s, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (n - i >= 5 && memcmp(s + i, "<?xml", 5) == 0)
            return true;
        if (n - i >= 6 && memcmp(s + i, "<speak", 6) == 0)
            return true;
    }
    return false;
}
