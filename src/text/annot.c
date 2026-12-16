/*
 * text/annot.c -- backquote annotation lexer and canonical setting formatter (text/annot.h).
 *
 * After a backquote (`), either a well-formed annotation follows and is consumed whole, or the
 * backquote is treated as literal text (returning 0). Voice-parameter calculations live in
 * model/vstate.c.
 *
 * Layer 4. Pure functions.
 */
#include <string.h>

#include "lang/lang.h"
#include "text/annot.h"
#include "text/pron.h"
#include "units/units.h"

static bool is_ws(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/* Reads decimal digits from p; stores the value (saturating at 2,000,000,000) and returns how many
   there were. */
static size_t digits(const uint8_t *p, const uint8_t *end, int32_t *value)
{
    int64_t v = 0;
    size_t n = 0;

    while (p + n < end && clarus_is_digit(p[n])) {
        v = v * 10 + (p[n] - '0');
        if (v > 2000000000)
            v = 2000000000;
        n++;
    }
    *value = (int32_t)v;
    return n;
}

static bool starts(const uint8_t *p, const uint8_t *end, const char *s)
{
    size_t n = strlen(s);

    return (size_t)(end - p) >= n && memcmp(p, s, n) == 0;
}

/* Only US/UK English, German, metropolitan French, and Japanese recognise `vbhz; other languages
   read the text literally. */
static bool hertz_baseline_ok(const clarus_langdata *L)
{
    uint32_t id, family, dialect;

    if (L == NULL || L->inv.facts == NULL)
        return true;
    id = L->inv.facts->id;
    family = id >> 16;
    dialect = id & 0xffffu;
    return family == 1 || family == 4 || family == 8 || (family == 3 && dialect == 0);
}

static int fill(clarus_ctl *out, int kind, int form, int32_t value, size_t len)
{
    memset(out, 0, sizeof *out);
    out->kind = (uint16_t)kind;
    out->form = (uint16_t)form;
    out->value = value;
    out->src_len = (uint32_t)len;
    out->route = CLARUS_RT_TEXT;
    return (int)len;
}

static int payload(clarus_ctl *out, const uint8_t *s, size_t n, clarus_arena *a)
{
    uint8_t *copy = clarus_arena_alloc(a, n, 1);

    if (copy == NULL)
        return clarus_arena_capped(a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
    if (n != 0)
        memcpy(copy, s, n);
    out->ptr = copy;
    out->len = (uint32_t)n;
    return 0;
}

/* ---- voice settings -------------------------------------------------------------------------- */

static const char *const names_pitch[5] = { "xlo", "lo", "med", "hi", "xhi" };
static const char *const names_speed[5] = { "xslow", "slow", "med", "fast", "xfast" };

/* p points at the backquote of `v<letter>...; returns the whole annotation's length, or 0. */
static int lex_voice_param(const clarus_annot_env *env, const uint8_t *p, const uint8_t *end, clarus_ctl *out)
{
    const uint8_t *q = p + 2;           /* the parameter's letter, after the backquote and the v */
    static const struct { char letter; int kind, vparam; } P[8] = {
        { 'b', CLARUS_C_PITCH, CLARUS_VP_PITCH },   { 'f', CLARUS_C_FLUCT, CLARUS_VP_FLUCT },
        { 'h', CLARUS_C_HEAD, CLARUS_VP_HEAD },     { 'r', CLARUS_C_ROUGH, CLARUS_VP_ROUGH },
        { 'y', CLARUS_C_BREATH, CLARUS_VP_BREATH }, { 'v', CLARUS_C_VOLUME, CLARUS_VP_VOLUME },
        { 's', CLARUS_C_SPEED, CLARUS_VP_SPEED },   { 'g', CLARUS_C_GENDER, CLARUS_VP_GENDER } };
    int kind = -1, vparam = -1;
    const uint8_t *r = q + 1;           /* after the letter */
    int32_t v;
    size_t nd;
    bool sign = false, minus = false;

    for (int i = 0; i < 8; i++)
        if (q[0] == (uint8_t)P[i].letter) {
            kind = P[i].kind;
            vparam = P[i].vparam;
        }
    if (kind < 0)
        return 0;

    if (vparam == CLARUS_VP_PITCH || vparam == CLARUS_VP_FLUCT || vparam == CLARUS_VP_SPEED) {
        const char *const *names = vparam == CLARUS_VP_SPEED ? names_speed : names_pitch;
        int found = -1;
        size_t nl = 0;

        for (int i = 0; i < 5; i++)
            if (starts(r, end, names[i]) && strlen(names[i]) > nl) {
                found = i;
                nl = strlen(names[i]);
            }
        if (found >= 0)
            return fill(out, kind, CLARUS_F_NAMED, found, (size_t)(r - p) + nl);
        /* signed or unsigned numbers after a unit */
        {
            int form_abs = -1, form_rel = -1;
            const uint8_t *u = NULL;

            if (vparam != CLARUS_VP_SPEED && starts(r, end, "hz") && (vparam != CLARUS_VP_PITCH || hertz_baseline_ok(env->lang))) {
                u = r + 2;
                form_abs = CLARUS_F_HERTZ;
                form_rel = CLARUS_F_HERTZ_REL;
            } else if (vparam != CLARUS_VP_SPEED && starts(r, end, "st")) {
                u = r + 2;
                form_abs = CLARUS_F_SEMITONE;
                form_rel = CLARUS_F_SEMITONE_REL;
            } else if (vparam == CLARUS_VP_SPEED && starts(r, end, "wpm")) {
                u = r + 3;
                form_abs = CLARUS_F_WPM;
                form_rel = CLARUS_F_WPM_REL;
            } else if (starts(r, end, "%")) {
                u = r + 1;
                form_abs = form_rel = CLARUS_F_PERCENT;
            }
            if (u != NULL) {
                if (u < end && (*u == '+' || *u == '-')) {
                    sign = true;
                    minus = *u == '-';
                    u++;
                }
                nd = digits(u, end, &v);
                if (nd == 0)
                    return 0;
                if (minus)
                    v = -v;
                return fill(out, kind, sign ? form_rel : form_abs, v, (size_t)(u + nd - p));
            }
        }
    }

    /* a plain number; a plus sign is accepted and ignored, a minus sign makes it no annotation */
    if (r < end && *r == '+')
        r++;
    nd = digits(r, end, &v);
    if (nd == 0)
        return 0;
    {
        size_t len = (size_t)(r + nd - p);
        bool real = env->real_world_units && (vparam == CLARUS_VP_PITCH || vparam == CLARUS_VP_SPEED || vparam == CLARUS_VP_VOLUME);

        if (vparam == CLARUS_VP_GENDER) {
            if (v > 1)
                return 0;
        } else if (real) {
            int32_t top = vparam == CLARUS_VP_PITCH ? 422 : vparam == CLARUS_VP_SPEED ? 1297 : 65535;
            if (v > top)
                v = top;
        } else {
            int32_t top = vparam == CLARUS_VP_SPEED ? 250 : 100;
            if (v > top)
                v = top;
        }
        return fill(out, kind, real ? CLARUS_F_REAL : CLARUS_F_ABS, v, len);
    }
}

/* ---- the bracketed readers ------------------------------------------------------------------- */

static int reader_kind(const uint8_t *kw, size_t n)
{
    static const struct { const char *name; int kind; } R[] = {
        { "ord", CLARUS_SA_ORD }, { "card", CLARUS_SA_CARD }, { "tel", CLARUS_SA_TEL }, { "telpunc", CLARUS_SA_TELPUNC },
        { "cur", CLARUS_SA_CUR }, { "bool", CLARUS_SA_BOOL }, { "datemdy", CLARUS_SA_DATE_MDY },
        { "datedmy", CLARUS_SA_DATE_DMY }, { "dateymd", CLARUS_SA_DATE_YMD }, { "dateydm", CLARUS_SA_DATE_YDM },
        { "datemy", CLARUS_SA_DATE_MY }, { "dateym", CLARUS_SA_DATE_YM }, { "datemd", CLARUS_SA_DATE_MD },
        { "datedm", CLARUS_SA_DATE_DM }, { "dated", CLARUS_SA_DATE_D }, { "datem", CLARUS_SA_DATE_M },
        { "datey", CLARUS_SA_DATE_Y } };

    if (n >= 4 && memcmp(kw, "time", 4) == 0)
        return CLARUS_SA_TIME;
    for (size_t i = 0; i < CLARUS_COUNT(R); i++)
        if (strlen(R[i].name) == n && memcmp(R[i].name, kw, n) == 0)
            return R[i].kind;
    return -1;
}

/* q points at the first letter after the backquote. Returns the length after the backquote, 0 when
   no reader is meant, or an error. *handled says whether a reader keyword was met at all. */
static int lex_reader(const uint8_t *q, const uint8_t *end, clarus_ctl *out, clarus_arena *a, bool *handled)
{
    size_t n = 0;
    int kind;
    const uint8_t *open, *close;

    *handled = false;
    while (q + n < end && (clarus_is_lower(q[n]) || clarus_is_digit(q[n])))
        n++;
    kind = reader_kind(q, n);
    if (kind < 0)
        return 0;
    open = q + n;
    if (open < end && is_ws(*open)) {              /* the keyword is swallowed, the text read as text */
        *handled = true;
        return fill(out, CLARUS_C_NOP, 0, 0, n + 1);
    }
    if (open >= end || *open != '[')
        return 0;
    *handled = true;
    for (close = open + 1; close < end && *close != ']'; close++)
        ;
    if (close >= end || close == open + 1)
        return 0;                                  /* unclosed or empty: read out */
    {
        int len = fill(out, CLARUS_C_SAYAS, kind, kind, (size_t)(close + 1 - q) + 1);
        int rc = payload(out, open + 1, (size_t)(close - open - 1), a);

        return rc != 0 ? rc : len;
    }
}

/* ---- the lexer ------------------------------------------------------------------------------- */

/* A pronunciation following adjacent text (after a letter, digit, or punctuation rather than
   whitespace) is accepted when every alphabetic run within it matches normal word casing:
   all lowercase, all uppercase, or initial capital followed by lowercase (e.g. `[.1kat], `[.1Der],
   `[.1AT], `[.1ka.1Ta] are valid; mixed cases like `[.1kAt] or `[.1TAk] require leading whitespace).
   Dots, digits, and non-letters split runs. */
static bool plain_case_runs(const uint8_t *s, const uint8_t *e)
{
    while (s < e) {
        int up = 0, lo = 0;
        bool first_up = false;

        if (!clarus_is_alpha(*s)) {
            s++;
            continue;
        }
        for (; s < e && clarus_is_alpha(*s); s++) {
            if (clarus_is_upper(*s)) {
                if (up + lo == 0)
                    first_up = true;
                up++;
            } else {
                lo++;
            }
        }
        if (up > 0 && lo > 0 && !(up == 1 && first_up))
            return false;
    }
    return true;
}

/* Valid characters immediately following a pronunciation closing bracket: whitespace, standard
   punctuation, ASCII/CP1252 separator symbols below, and apostrophe (0x27, 0x91, 0x92, 0xB4)
   followed by end/separator or `s`/`S` + end/separator. */
static bool is_apostrophe(int c) { return c == '\'' || c == 0x91 || c == 0x92 || c == 0xB4; }

static bool pron_sep(int c)
{
    if (c <= 0x20 || c == 0x7F || is_apostrophe(c))
        return true;
    if (c >= 0x81 && c <= 0x9F)
        return c != 0x8A && c != 0x8C && c != 0x93 && c != 0x95 && c != 0x98 && c != 0x9A &&
               c != 0x9C && c != 0x80;
    return strchr(",.;!?()\"&+-/:=>\\]_}", c) != NULL || c == 0xA0 || c == 0xAD || c == 0xAE;
}

static bool pron_follow_ok(const uint8_t *c, const uint8_t *end)
{
    if (!is_apostrophe(*c))
        return pron_sep(*c);
    if (c + 1 >= end || pron_sep(c[1]))
        return true;
    if (c[1] == 's' || c[1] == 'S')
        return c + 2 >= end || pron_sep(c[2]);
    return false;
}

static int lex(const clarus_annot_env *env, const uint8_t *p, const uint8_t *end, bool at_word_start,
               clarus_ctl *out, clarus_arena *a);

static int lex_inner(const clarus_annot_env *env, const uint8_t *p, const uint8_t *end, bool at_word_start,
                     clarus_ctl *out, clarus_arena *a);
/* p[0] and p[1] are backquotes. Two together say nothing, unless the second begins an annotation
   (or is itself the first of two that say nothing), in which case the first is a character and the
   caller goes on at the second; a pronunciation after a backquote is not read (measured). So each
   backquote of a run is decided by the one after it, and the last by what follows the run.

   The rule is applied as a walk to the end of the run and back rather than by a call per backquote,
   so that a run of any length costs no stack: from p, the walk goes on while the next character is
   a backquote not followed by '['; the backquote it stops at is read on its own, and each one before
   it, last first, is then nothing (2) if the one after it was not read, and a character (0) if it was. */
static int backquotes(const clarus_annot_env *env, const uint8_t *p, const uint8_t *end, bool at_word_start,
                      clarus_ctl *out, clarus_arena *a)
{
    const uint8_t *k = p;
    clarus_ctl probe;
    int rc;

    while (k + 1 < end && k[1] == '`' && !(k + 2 < end && k[2] == '['))
        k++;
    if (k + 1 >= end)
        rc = 0;                         /* the run ends the text: the last backquote is a character */
    else if (k[1] == '`')
        rc = fill(k == p ? out : &probe, CLARUS_C_NOP, 0, 0, 2);   /* before a pronunciation */
    else
        rc = lex_inner(env, k, end, k == p && at_word_start, k == p ? out : &probe, a);
    for (; k > p; k--) {                /* the backquote at k - 1, decided by the one at k */
        if (rc != 0)
            rc = rc < 0 ? rc : 0;
        else
            rc = fill(k - 1 == p ? out : &probe, CLARUS_C_NOP, 0, 0, 2);
    }
    return rc;
}

static int lex_inner(const clarus_annot_env *env, const uint8_t *p, const uint8_t *end, bool at_word_start,
                     clarus_ctl *out, clarus_arena *a)
{
    const uint8_t *q = p + 1;           /* after the backquote */
    int32_t v;
    size_t nd;

    if (q >= end)
        return 0;
    switch (*q) {
    case '`':                           /* two together say nothing; unless an annotation follows */
        return backquotes(env, p, end, at_word_start, out, a);
    case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8': case '9':
        if (q[0] == '0' && q + 2 < end && q[1] == '0' && is_ws(q[2]))
            return fill(out, CLARUS_C_EMPHASIS, 0, -1, 3);
        if (q + 1 < end && is_ws(q[1]))
            return q[0] <= '4' ? fill(out, CLARUS_C_EMPHASIS, 0, q[0] - '0', 2) : fill(out, CLARUS_C_NOP, 0, 0, 2);
        return 0;
    case 'p':
        if (q + 1 < end && q[1] == 'p') {
            nd = digits(q + 2, end, &v);
            return nd == 0 || v > 1 ? 0 : fill(out, CLARUS_C_PHRASE_PRED, 0, v, 2 + 1 + nd);
        }
        nd = digits(q + 1, end, &v);
        if (nd == 0)
            return 0;
        return v == 0 ? fill(out, CLARUS_C_NOP, 0, 0, 2 + nd) : fill(out, CLARUS_C_PAUSE, 0, v, 2 + nd);
    case 'v':
        if (q + 1 >= end)
            return 0;
        if (clarus_is_digit(q[1])) {
            nd = digits(q + 1, end, &v);
            if (v >= 1 && v <= 8)
                return fill(out, CLARUS_C_VOICE_PRESET, 0, v, 2 + nd);
            if (v == 9)
                return fill(out, CLARUS_C_NOP, 0, 0, 2 + nd);
            return 0;
        }
        return lex_voice_param(env, p, end, out);
    case 't':
    case 'd':
    case 'o':
    case 'c':
    case 'b': {
        bool handled;
        int rc = lex_reader(q, end, out, a, &handled);

        if (handled || rc != 0)
            return rc;
        if (q[0] == 't' && q + 1 < end && (q[1] == 's' || q[1] == 'y')) {
            nd = digits(q + 2, end, &v);
            if (nd == 0)
                return 0;
            if (q[1] == 's')
                return v <= 3 ? fill(out, CLARUS_C_TEXT_MODE, 0, v, 3 + nd) : 0;
            return v <= 1 ? fill(out, CLARUS_C_NUMBER_MODE, 0, v, 3 + nd) : 0;
        }
        if (q[0] == 'd' && q + 1 < end && q[1] == 'a') {
            nd = digits(q + 2, end, &v);
            return nd == 0 || v > 1 ? 0 : fill(out, CLARUS_C_ABBREV, 0, v, 3 + nd);
        }
        return 0;
    }
    case 'u':
    case 'a': {
        bool mark_audio = q[0] == 'a' && starts(q, end, "aud\"");
        bool mark_str = q[0] == 'u' && starts(q, end, "ui\"");

        if (mark_audio || mark_str) {
            const uint8_t *open = q + (mark_audio ? 4 : 3), *close;
            int len, rc;

            for (close = open; close < end && *close != '"'; close++)
                ;
            if (close >= end)
                return 0;
            len = fill(out, mark_audio ? CLARUS_C_MARK_AUDIO : CLARUS_C_MARK_STRING, 0, 0, (size_t)(close + 1 - p));
            rc = payload(out, open, (size_t)(close - open), a);
            return rc != 0 ? rc : len;
        }
        if (q[0] == 'a' && q + 2 < end) {
            static const char shapes[] = "hlsrfdHLSRFD";
            int c = q[1];

            if (c != 0 && strchr(shapes, c) != NULL && is_ws(q[2]))
                return fill(out, CLARUS_C_ACCENT_SHAPE, 0, c | 0x20, 3);
        }
        return 0;
    }
    case '[': {
        const uint8_t *close;
        clarus_pron pr;
        int rc, len;

        if (env->lang == NULL)
            return 0;
        for (close = q + 1; close < end && *close != ']'; close++)
            ;
        if (close >= end)
            return 0;
        if (!at_word_start && !plain_case_runs(q + 1, close))
            return 0;                   /* tight against what stands before: see plain_case_runs */
        if (close + 1 < end && !pron_follow_ok(close + 1, end))
            return 0;
        rc = clarus_pron_parse(env->lang, q + 1, (size_t)(close - q - 1), &pr, a);
        if (rc == CLARUS_E_NOSYS)
            rc = 1;                     /* the notation's parser is still a stub: nothing to refuse by */
        if (rc <= 0)
            return rc < 0 ? rc : 0;
        len = fill(out, CLARUS_C_PRON, 0, 0, (size_t)(close + 1 - p));
        rc = payload(out, q + 1, (size_t)(close - q - 1), a);
        return rc != 0 ? rc : len;
    }
    case '%': {
        size_t n = 0;

        while (q + n < end && q[n] == '%')
            n++;
        return n <= 3 ? fill(out, CLARUS_C_PHRASE_TONE, 0, (int32_t)n, 1 + n) : 0;
    }
    case '/':
        return fill(out, CLARUS_C_PHRASE_TONE, 0, 4, 2);
    case 'l': {
        int32_t fam, dia = 0, code = 0;
        const uint8_t *r = q + 1;
        size_t n = digits(r, end, &fam);

        if (n == 0)
            return 0;
        r += n;
        if (r + 1 < end && *r == '.' && clarus_is_digit(r[1])) {
            r += 1;
            r += digits(r, end, &dia);
            if (r + 1 < end && *r == '.' && clarus_is_digit(r[1])) {
                r += 1;
                r += digits(r, end, &code);
            }
        }
        /* Unsupported or out-of-range language tags consume the tag cleanly as a no-op. */
        if (fam > 18 || dia > 1 || code > 255 || clarus_lang_find(((uint32_t)fam << 16) | (uint32_t)dia) == NULL)
            return fill(out, CLARUS_C_NOP, 0, 0, (size_t)(r - p));
        return fill(out, CLARUS_C_LANGUAGE, 0, (int32_t)(((uint32_t)fam << 16) | ((uint32_t)code << 8) | (uint32_t)dia),
                    (size_t)(r - p));
    }
    case 'e': {                         /* legacy engine-tuning escapes: consumed silently */
        static const char *const kw[] = { "esp", "espr", "esr", "einp" };

        for (size_t i = 0; i < CLARUS_COUNT(kw); i++)
            if (starts(q, end, kw[i]) && q + strlen(kw[i]) < end &&
                (q[strlen(kw[i])] == '0' || q[strlen(kw[i])] == '1'))
                return fill(out, CLARUS_C_NOP, 0, 0, 1 + strlen(kw[i]) + 1);
        if (starts(q, end, "epf")) {
            nd = digits(q + 3, end, &v);
            return nd ? fill(out, CLARUS_C_NOP, 0, 0, 4 + nd) : 0;
        }
        return 0;
    }
    case 'f':
    case 'g':
        if (starts(q, end, "fa") || starts(q, end, "fd") || starts(q, end, "gfa") || starts(q, end, "gfd")) {
            size_t k = q[0] == 'g' ? 3 : 2;

            nd = digits(q + k, end, &v);
            return nd ? fill(out, CLARUS_C_NOP, 0, 0, 1 + k + nd) : 0;
        }
        return 0;
    default:
        return 0;
    }
}

static int lex(const clarus_annot_env *env, const uint8_t *p, const uint8_t *end, bool at_word_start,
               clarus_ctl *out, clarus_arena *a)
{
    if (p >= end || *p != '`')
        return 0;
    return lex_inner(env, p, end, at_word_start, out, a);
}

int clarus_annot_lex(const clarus_annot_env *env, const uint8_t *p, const uint8_t *end, bool at_word_start,
                  clarus_ctl *out, clarus_arena *a)
{
    clarus_annot_env none = { NULL, false };

    if (env == NULL)
        env = &none;
    if (p == NULL || end == NULL || out == NULL || a == NULL)
        return 0;
    return lex(env, p, end, at_word_start, out, a);
}

size_t clarus_annot_observe(const clarus_annot_env *env, const uint8_t *text, size_t n,
                         void (*seen)(void *ctx, const clarus_ctl *item), void *ctx)
{
    clarus_arena *a = NULL;
    size_t i = 0;

    if (text == NULL || seen == NULL || clarus_arena_create(&a, 4096, 1u << 20) != 0)
        return n;
    while (i < n) {
        clarus_ctl item;
        int len;

        if (text[i] != '`' || (i > 0 && text[i - 1] == '\\')) {
            i++;
            continue;
        }
        clarus_arena_reset(a);
        len = clarus_annot_lex(env, text + i, text + n, i == 0 || is_ws(text[i - 1]), &item, a);
        if (len <= 0) {
            i++;
            continue;
        }
        seen(ctx, &item);
        i += (size_t)len;
        if (item.kind == CLARUS_C_LANGUAGE) {
            clarus_arena_destroy(a);
            return i;
        }
    }
    clarus_arena_destroy(a);
    return n;
}

/* ---- canonical annotation lengths for interface control items ------------------------------ */

static uint32_t ndigits(int32_t v)
{
    uint32_t n = 1;

    if (v < 0)
        v = -v;
    while (v >= 10) {
        v /= 10;
        n++;
    }
    return n;
}

uint32_t clarus_annot_setting_len(int kind, int form, int32_t value)
{
    (void)form;
    switch (kind) {
    case CLARUS_C_VOICE_PRESET:
        return 2 + ndigits(value);
    case CLARUS_C_SPEED: case CLARUS_C_PITCH: case CLARUS_C_FLUCT: case CLARUS_C_VOLUME: case CLARUS_C_GENDER:
    case CLARUS_C_HEAD: case CLARUS_C_ROUGH: case CLARUS_C_BREATH:
    case CLARUS_C_TEXT_MODE: case CLARUS_C_NUMBER_MODE: case CLARUS_C_ABBREV: case CLARUS_C_PHRASE_PRED:
        return 3 + ndigits(value);
    case CLARUS_C_PAUSE:
        return 2 + ndigits(value);
    default:
        return 0;           /* a mark, the rate, wideband, the built-in dictionary, the pause mode,
                               phoneme replies, the romaniser: counted as nothing */
    }
}

int clarus_annot_resend(const clarus_langdata *L, const clarus_resend *st, clarus_ctl *out, int cap)
{
    static const int voice_kind[8] = { CLARUS_C_GENDER, CLARUS_C_HEAD, CLARUS_C_PITCH, CLARUS_C_FLUCT, CLARUS_C_ROUGH,
                                       CLARUS_C_BREATH, CLARUS_C_SPEED, CLARUS_C_VOLUME };
    int32_t reading[11][2];
    int n = 0;

    if (L == NULL || st == NULL || out == NULL)
        return CLARUS_E_ARG;
    if (L->inv.facts != NULL && (L->inv.facts->flags & CLARUS_LF_LATER_LINEAGE))
        return 0;
    /* the reading settings, the rate and wideband; then the preset; then voice 0, volume last */
    reading[0][0] = CLARUS_C_TEXT_MODE;    reading[0][1] = st->text_mode;
    reading[1][0] = CLARUS_C_NUMBER_MODE;  reading[1][1] = st->number_mode;
    reading[2][0] = CLARUS_C_ABBREV;       reading[2][1] = st->abbreviations;
    reading[3][0] = CLARUS_C_PHRASE_PRED;  reading[3][1] = st->phrase_prediction;
    reading[4][0] = CLARUS_C_BUILTIN_DICT; reading[4][1] = st->builtin_dict;
    reading[5][0] = CLARUS_C_PAUSE_MODE;   reading[5][1] = st->pause_mode;
    reading[6][0] = CLARUS_C_WANT_PHONEMES; reading[6][1] = st->want_phonemes;
    reading[7][0] = CLARUS_C_ROMANISER;    reading[7][1] = st->romaniser;
    reading[8][0] = CLARUS_C_CLARITY;      reading[8][1] = st->clarity;
    reading[9][0] = CLARUS_C_RATE;         reading[9][1] = st->rate_hz;
    reading[10][0] = CLARUS_C_WIDEBAND;    reading[10][1] = st->wideband;
    if (cap < 20)
        return CLARUS_E_LIMIT;
    for (int i = 0; i < 11; i++)
        out[n++] = (clarus_ctl){ .kind = (uint16_t)reading[i][0], .value = reading[i][1],
                              .src_len = clarus_annot_setting_len(reading[i][0], CLARUS_F_ABS, reading[i][1]),
                              .route = CLARUS_RT_INTERFACE };
    out[n++] = (clarus_ctl){ .kind = CLARUS_C_VOICE_PRESET, .value = st->preset,
                          .src_len = clarus_annot_setting_len(CLARUS_C_VOICE_PRESET, CLARUS_F_ABS, st->preset),
                          .route = CLARUS_RT_INTERFACE };
    for (int i = 0; i < 8; i++)
        out[n++] = (clarus_ctl){ .kind = (uint16_t)voice_kind[i], .value = st->voice[i],
                              .src_len = clarus_annot_setting_len(voice_kind[i], CLARUS_F_ABS, st->voice[i]),
                              .route = CLARUS_RT_INTERFACE };
    return n;
}
