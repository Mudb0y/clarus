/*
 * text/pron.c -- pronunciation notation parser/formatter and shared phoneme report writer/reader.
 * Contract: text/pron.h.
 *
 * Summary of notation acceptance rules:
 *
 *   symbols          one character, or an apostrophe-quoted multi-character symbol; a quoted
 *                    single character is that character; languages with CLARUS_LF_QUOTED_FIRST take
 *                    any other quoted group as its first character; unknown symbols refuse
 *   apostrophes      unmatched apostrophes and empty quoted pairs refuse
 *   digits           0 and 1, plus 2 where the language supports secondary stress (others refuse)
 *   which syllable   a digit belongs to the next nucleus written after it; the last digit before
 *                    a nucleus wins; a digit after the last nucleus is dropped
 *   at the vowel     with CLARUS_LF_STRESS_AT_VOWEL (French), the digit must stand directly before
 *                    the nucleus; anywhere else (including a second digit or trailing digit) refuses
 *   underscore       the French latent consonant mark (`_`): valid only after a final consonant
 *   full stops       before the first phoneme and after the last they bound nothing; one directly
 *                    before the closing bracket is also reported as a trailing sentence stop
 *   doubled stops    collapsed to one boundary, except where written boundaries are preserved
 *   no nucleus       in the word: refuses. In a written syllable: refuses where boundaries are
 *                    taken as written (e.g. German and Finnish refuse `[ta.t]), tolerated otherwise
 *   needs marks      Finnish (CLARUS_LF_NEEDS_BOUNDS) and Brazilian Portuguese (CLARUS_LF_NEEDS_PRIMARY);
 *                    see needs_marks below
 */
#include <string.h>

#include "text/pron.h"
#include "text/pron_int.h"

static uint32_t lang_flags(const clarus_langdata *L)
{
    return L->inv.facts ? L->inv.facts->flags : 0u;
}

static size_t sym_len(const clarus_pk_phoneme *p)
{
    size_t n = 0;
    while (n < sizeof p->sym && p->sym[n] != 0) n++;
    return n;
}

/* A short vowel, for what a trailing symbol (CLARUS_PHF_TRAILING) may follow: a nucleus symbol that is
   written as one character and is not itself trailing. A long vowel or a diphthong written as a
   multi-character symbol is not one. */
static bool short_vowel(const clarus_langdata *L, uint32_t ph)
{
    if (ph >= L->inv.nphoneme) return false;
    const clarus_pk_phoneme *p = &L->inv.phoneme[ph];
    return (p->flags & CLARUS_PHF_NUCLEUS) != 0 && (p->flags & CLARUS_PHF_TRAILING) == 0 && sym_len(p) == 1;
}

static bool is_nucleus(const clarus_langdata *L, uint32_t ph)
{
    return ph < L->inv.nphoneme && (L->inv.phoneme[ph].flags & CLARUS_PHF_NUCLEUS) != 0;
}

/* The language's alphabets are a few dozen symbols of at most six bytes: a scan is enough, and it
   keeps this module from needing anything of the pack but its layout. */
int clarus_pron_symbol(const clarus_langdata *L, const uint8_t *sym, size_t n)
{
    if (L == NULL || sym == NULL || L->inv.phoneme == NULL) return -1;
    if (n == 0 || n > sizeof L->inv.phoneme[0].sym) return -1;
    for (uint32_t i = 0; i < L->inv.nphoneme; i++) {
        const clarus_pk_phoneme *p = &L->inv.phoneme[i];
        if (sym_len(p) == n && memcmp(p->sym, sym, n) == 0) return (int)i;
    }
    return -1;
}

/* ---- reading a pronunciation ------------------------------------------------------------------ */

typedef struct scan {
    const clarus_langdata   *L;
    const clarus_pron_store *st;
    size_t nphone, nsyl;
    size_t syl0;                /* the first phoneme of the syllable being written */
} scan;

/* Ends the written syllable in hand, if it holds a phoneme. Its digit is its first nucleus's,
   unless tone-stress notation supplied `<T><S>` for the syllable. */
static int close_syl(scan *sc, bool tone_stress, int syl_tone, int syl_stress)
{
    if (sc->nphone == sc->syl0) return 0;
    if (sc->nsyl >= sc->st->cap_syl) return CLARUS_E_LIMIT;
    clarus_pron_syl *y = &sc->st->syl[sc->nsyl++];
    y->phone0 = (uint16_t)sc->syl0;
    y->nphone = (uint16_t)(sc->nphone - sc->syl0);
    if (tone_stress) {
        y->stress = (uint8_t)syl_stress;
        y->tone = (uint8_t)syl_tone;
    } else {
        uint8_t stress = CLARUS_PRON_UNMARKED;
        for (size_t i = sc->syl0; i < sc->nphone; i++) {
            if (is_nucleus(sc->L, sc->st->phone[i])) { stress = sc->st->mark[i]; break; }
        }
        y->stress = stress;
        y->tone = 0;
    }
    sc->syl0 = sc->nphone;
    return 0;
}

/* The nuclei a written syllable holds, by the rule of the nucleus (pack/schema.h): a vowel the
   inventory flags as a second half, directly after the syllable's nucleus, is that nucleus's and
   not another. */
static size_t nuclei_in(const scan *sc, const clarus_pron_syl *y)
{
    size_t k = 0;
    int role = CLARUS_NUC_NONE;
    for (size_t i = 0; i < y->nphone; i++) {
        role = clarus_nucleus_role(&sc->L->inv, sc->st->phone[y->phone0 + i], role);
        k += role == CLARUS_NUC_HEAD;
    }
    return k;
}

/*
 * The two languages that require explicit stress or boundary marks:
 *
 *   Finnish (CLARUS_LF_NEEDS_BOUNDS): refuses a word in which no nucleus is marked 1 and whose LAST
 *   written syllable holds more than one nucleus. `[tata], `[ta.tata] and `[t0atata] refuse;
 *   `[ta.ta], `[tata.ta] and `[t1atata] are accepted.
 *
 *   Brazilian Portuguese (CLARUS_LF_NEEDS_PRIMARY): refuses words with more than one nucleus when
 *   none of them is marked 1. A 1 after the last nucleus marks nothing: `[tata1] refuses.
 */
static bool needs_marks(const scan *sc, uint32_t lf, size_t nnucleus, bool primary)
{
    if (primary) return false;
    if ((lf & CLARUS_LF_NEEDS_PRIMARY) != 0 && nnucleus > 1) return true;
    if ((lf & CLARUS_LF_NEEDS_BOUNDS) != 0 && sc->nsyl > 0 &&
        nuclei_in(sc, &sc->st->syl[sc->nsyl - 1]) > 1) return true;
    return false;
}

int clarus_pron_scan(const clarus_langdata *L, int how, const uint8_t *s, size_t n,
                  const clarus_pron_store *st, clarus_pron *out)
{
    if (L == NULL || st == NULL || out == NULL || (s == NULL && n != 0)) return CLARUS_E_ARG;
    if (how != CLARUS_PRON_TYPED && how != CLARUS_PRON_REPORT) return CLARUS_E_ARG;
    if (st->phone == NULL || st->mark == NULL || st->syl == NULL) return CLARUS_E_ARG;
    if (L->inv.phoneme == NULL || L->inv.nphoneme == 0) return CLARUS_E_DATA;
    if (n > 0xFFFFu) return CLARUS_E_LIMIT;

    const uint32_t lf = lang_flags(L);
    const bool typed = how == CLARUS_PRON_TYPED;
    const bool at_vowel = (lf & CLARUS_LF_STRESS_AT_VOWEL) != 0;
    const bool strict = typed && (lf & CLARUS_LF_STRICT_SYLS) != 0;
    const bool no_digits = (lf & CLARUS_LF_NO_DIGITS) != 0;
    const bool tone_stress = (lf & CLARUS_LF_TONE_STRESS) != 0;

    scan sc = { L, st, 0, 0, 0 };
    int    pending = -1;            /* a digit waiting for its nucleus                         */
    int    syl_tone = 0;            /* tone digit for CLARUS_LF_TONE_STRESS                       */
    int    syl_stress = 0;          /* stress digit for CLARUS_LF_TONE_STRESS                     */
    bool   digit_last = false;      /* the character before this one was a digit               */
    bool   phone_last = false;      /* the token before this one was a phoneme                 */
    bool   syl_digit = false;       /* a digit has been written since the last full stop       */
    bool   stop_seen = false;
    bool   stop_after_phone = false;
    bool   primary = false;
    int    role = CLARUS_NUC_NONE;     /* of the phoneme before this one, in its written syllable;
                                       a full stop or a digit stands between and breaks it   */
    size_t nnucleus = 0;
    uint8_t bounded = 0, trailing = 0, marked = 0, latent = 0;
    size_t i0 = (tone_stress && n > 0 && s[0] == '+') ? 1 : 0;

    for (size_t i = i0; i < n; i++) {
        uint8_t c = s[i];

        if (c == '.') {
            if (typed && at_vowel && digit_last) return 0;
            if (tone_stress && syl_digit && sc.nphone == sc.syl0) return 0;
            if (sc.nphone > sc.syl0) {
                int rc = close_syl(&sc, tone_stress, syl_tone, syl_stress);
                if (rc < 0) return rc;
            } else if (strict && (stop_seen || syl_digit)) {
                return 0;           /* nothing, or only a digit, between two stops */
            }
            stop_seen = true;
            role = CLARUS_NUC_NONE;
            stop_after_phone = sc.nphone > 0;
            syl_digit = digit_last = phone_last = false;
            syl_tone = syl_stress = 0;
            if (i + 1 == n && sc.nphone > 0) trailing = 1;
            continue;
        }

        if (c >= '0' && c <= '9') {
            if (no_digits) return 0;
            if (tone_stress) {
                if (sc.nphone != sc.syl0 || syl_digit) return 0;
                if (i + 1 >= n || s[i + 1] < '0' || s[i + 1] > '9') return 0;
                int tv = c - '0', sv = s[i + 1] - '0';
                if (tv > 4 || sv > 3) return 0;
                syl_tone = tv;
                syl_stress = sv;
                syl_digit = digit_last = true;
                phone_last = false;
                role = CLARUS_NUC_NONE;
                i++;
                continue;
            }
            int v = c - '0';
            if ((lf & CLARUS_LF_PITCH_ACCENT) != 0) v = (v == 1);
            else if (v > 2 || (v == 2 && (lf & CLARUS_LF_STRESS_2) == 0)) return 0;
            if (typed && at_vowel && digit_last) return 0;
            pending = v;
            role = CLARUS_NUC_NONE;
            digit_last = syl_digit = true;
            phone_last = false;
            continue;
        }

        if (c == '_') {
            if (!typed && !at_vowel && i + 1 < n && s[i + 1] == 'W') {
                i++;
                c = s[i];
            } else {
                if (!at_vowel || i + 1 != n || !phone_last) return 0;
                if (is_nucleus(L, st->phone[sc.nphone - 1])) return 0;
                latent = 1;
                continue;
            }
        }

        int id;
        if (c == '\'') {
            size_t j = i + 1;
            while (j < n && s[j] != '\'') j++;
            if (j == n || j == i + 1) return 0;
            id = clarus_pron_symbol(L, s + i + 1, j - i - 1);
            if (id < 0 && (lf & CLARUS_LF_QUOTED_FIRST) != 0) id = clarus_pron_symbol(L, s + i + 1, 1);
            i = j;
        } else {
            id = clarus_pron_symbol(L, &c, 1);
        }
        if (id < 0) return 0;

        const clarus_pk_phoneme *ph = &L->inv.phoneme[id];
        if (typed && ((ph->flags & CLARUS_PHF_TYPABLE) == 0 || (ph->flags & CLARUS_PHF_REPORT_ONLY) != 0))
            return 0;
        if (typed && (ph->flags & CLARUS_PHF_TRAILING) != 0 &&
            !(phone_last && short_vowel(L, st->phone[sc.nphone - 1])))
            return 0;                   /* a trailing symbol stands only straight after a short vowel */
        role = clarus_nucleus_role(&L->inv, (uint32_t)id, role);
        const bool nuc = role != CLARUS_NUC_NONE;
        if (typed && at_vowel && digit_last && !nuc) return 0;
        if (sc.nphone >= st->cap_phone) return CLARUS_E_LIMIT;

        st->phone[sc.nphone] = (uint16_t)id;
        st->mark[sc.nphone] = CLARUS_PRON_UNMARKED;
        if (role == CLARUS_NUC_HEAD) {
            nnucleus++;
            if (tone_stress) {
                st->mark[sc.nphone] = (uint8_t)syl_stress;
                if (syl_digit) marked = 1;
                if (syl_stress == 1) primary = true;
            } else if (pending >= 0) {
                st->mark[sc.nphone] = (uint8_t)pending;
                marked = 1;
                if (pending == 1) primary = true;
                pending = -1;
            }
        }
        if (stop_after_phone) bounded = 1;
        sc.nphone++;
        digit_last = false;
        phone_last = true;
    }

    if (typed && at_vowel && digit_last) return 0;
    if (tone_stress && syl_digit && sc.nphone == sc.syl0) return 0;
    if (strict && sc.nphone == sc.syl0 && syl_digit) return 0;     /* a last syllable of digits alone */
    {
        int rc = close_syl(&sc, tone_stress, syl_tone, syl_stress);
        if (rc < 0) return rc;
    }
    if (sc.nphone == 0) return 0;

    if (typed) {
        if (nnucleus == 0 && (lf & CLARUS_LF_PITCH_ACCENT) == 0) return 0;
        if (strict) {
            for (size_t y = 0; y < sc.nsyl; y++)
                if (nuclei_in(&sc, &st->syl[y]) == 0) return 0;
        }
        if (needs_marks(&sc, lf, nnucleus, primary)) return 0;
    }

    out->phone = st->phone;
    out->syl = st->syl;
    out->mark = st->mark;
    out->nphone = (uint16_t)sc.nphone;
    out->nsyl = (uint16_t)sc.nsyl;
    out->bounded = bounded;
    out->trailing_stop = trailing;
    out->marked = marked;
    out->latent = latent;
    return 1;
}

int clarus_pron_parse_as(const clarus_langdata *L, int how, const uint8_t *s, size_t n, clarus_pron *out,
                      clarus_arena *a)
{
    if (L == NULL || out == NULL || a == NULL || (s == NULL && n != 0)) return CLARUS_E_ARG;
    if (n > 0xFFFFu) return CLARUS_E_LIMIT;

    /* At most one phoneme a byte, and one written syllable a phoneme. */
    const size_t cap = n != 0 ? n : 1;
    clarus_pron_store st;
    st.phone = clarus_arena_alloc(a, cap * sizeof *st.phone, _Alignof(uint16_t));
    st.mark = clarus_arena_alloc(a, cap, 1);
    st.syl = clarus_arena_alloc(a, cap * sizeof *st.syl, _Alignof(clarus_pron_syl));
    if (st.phone == NULL || st.mark == NULL || st.syl == NULL)
        return clarus_arena_capped(a) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
    st.cap_phone = st.cap_syl = cap;
    return clarus_pron_scan(L, how, s, n, &st, out);
}

int clarus_pron_parse(const clarus_langdata *L, const uint8_t *s, size_t n, clarus_pron *out, clarus_arena *a)
{
    return clarus_pron_parse_as(L, CLARUS_PRON_TYPED, s, n, out, a);
}

/* ---- writing ---------------------------------------------------------------------------------- */

typedef struct sink {
    clarus_pron_put put;
    void        *ctx;
    int          err;           /* the first error the sink answered; nothing is written after it */
} sink;

static void emit(sink *k, const void *bytes, size_t n)
{
    if (k->err != 0 || n == 0) return;
    int rc = k->put(k->ctx, bytes, n);
    if (rc < 0) k->err = rc;
}

static void emit_str(sink *k, const char *z) { emit(k, z, strlen(z)); }

/* True if the syllable lies inside the stretch's arrays. */
static bool syl_ok(const clarus_stretch *s, const clarus_syl *y)
{
    return (uint32_t)y->phone0 + y->nphone <= s->nphone;
}

static bool syl_has_nucleus(const clarus_langdata *L, const clarus_stretch *s, const clarus_syl *y)
{
    for (uint32_t i = 0; i < y->nphone; i++)
        if (is_nucleus(L, s->phone[y->phone0 + i].ph)) return true;
    return false;
}

static int group(const clarus_langdata *L, const clarus_stretch *s, uint32_t word, sink *k)
{
    const uint32_t lf = lang_flags(L);
    const bool at_vowel = (lf & CLARUS_LF_STRESS_AT_VOWEL) != 0;
    const bool no_digits = (lf & CLARUS_LF_NO_DIGITS) != 0;
    const bool tone_stress = (lf & CLARUS_LF_TONE_STRESS) != 0;
    const clarus_word *w = &s->word[word];
    if ((uint32_t)w->syl0 + w->nsyl > s->nsyl) return CLARUS_E_INTERNAL;

    /* A word after one that ends in a consonant standing alone opens without its full stop. */
    bool open = true;
    if (word > 0) {
        const clarus_word *pw = &s->word[word - 1];
        if (pw->nsyl != 0 && (uint32_t)pw->syl0 + pw->nsyl <= s->nsyl) {
            const clarus_syl *last = &s->syl[pw->syl0 + pw->nsyl - 1];
            if (syl_ok(s, last) && last->nphone != 0 && !syl_has_nucleus(L, s, last)) open = false;
        }
    }

    emit_str(k, tone_stress ? "`[+" : "`[");
    for (uint32_t y = 0; y < w->nsyl; y++) {
        const clarus_syl *sy = &s->syl[w->syl0 + y];
        if (!syl_ok(s, sy) || sy->stress > 3) return CLARUS_E_INTERNAL;
        if (tone_stress && sy->tone > 4) return CLARUS_E_INTERNAL;

        char digit = (char)('0' + sy->stress);
        if ((lf & CLARUS_LF_PITCH_ACCENT) != 0 && sy->tone != 0) digit = '1';

        /* Where the digit stands: at the head of the syllable, or before its nucleus (and a
           syllable with no nucleus then has none). */
        uint32_t at = 0;
        if (at_vowel) {
            at = sy->nphone;
            for (uint32_t i = 0; i < sy->nphone; i++)
                if (is_nucleus(L, s->phone[sy->phone0 + i].ph)) { at = i; break; }
        }

        if (open || y != 0) emit(k, ".", 1);
        if (tone_stress) {
            char ts[2] = { (char)('0' + sy->tone), (char)('0' + sy->stress) };
            emit(k, ts, 2);
        } else if (!no_digits && !at_vowel && sy->nphone == 0) {
            emit(k, &digit, 1);
        }
        for (uint32_t i = 0; i < sy->nphone; i++) {
            const clarus_phone *p = &s->phone[sy->phone0 + i];
            if (p->ph >= L->inv.nphoneme) return CLARUS_E_INTERNAL;
            const clarus_pk_phoneme *def = &L->inv.phoneme[p->ph];
            const size_t n = sym_len(def);
            if (n == 0) return CLARUS_E_DATA;
            if (!no_digits && !tone_stress && i == at) emit(k, &digit, 1);
            if (n == 1) {
                emit(k, def->sym, 1);
            } else {
                emit(k, "'", 1);
                emit(k, def->sym, n);
                emit(k, "'", 1);
            }
            if ((p->flags & CLARUS_PH_LATENT) != 0) emit(k, "_", 1);
        }
    }
    emit(k, "]", 1);
    return 0;
}

int clarus_pron_print_to(const clarus_langdata *L, const clarus_stretch *s, uint32_t word,
                      clarus_pron_put put, void *ctx)
{
    if (L == NULL || s == NULL || put == NULL || word >= s->nword) return CLARUS_E_ARG;
    if (L->inv.phoneme == NULL) return CLARUS_E_DATA;
    sink k = { put, ctx, 0 };
    int rc = group(L, s, word, &k);
    return rc < 0 ? rc : k.err;
}

/* The echo of one control item: a space, a backquote and the annotation, or nothing. */
static void echo(sink *k, const clarus_ctl *c)
{
    switch (c->kind) {
    case CLARUS_C_PAUSE: {
        char buf[16];
        size_t n = sizeof buf;
        uint32_t v = c->value > 0 ? (uint32_t)c->value : 0u;
        do { buf[--n] = (char)('0' + v % 10u); v /= 10u; } while (v != 0);
        emit_str(k, " `p");
        emit(k, buf + n, sizeof buf - n);
        break;
    }
    case CLARUS_C_ACCENT_SHAPE:
        if (clarus_is_alpha(c->value)) {
            const char letter = (char)c->value;
            emit_str(k, " `a");
            emit(k, &letter, 1);
        }
        break;
    case CLARUS_C_PHRASE_TONE:
        if (c->value >= 1 && c->value <= 3) {
            emit_str(k, " `");
            emit(k, "%%%", (size_t)c->value);
        }
        break;
    default:
        break;
    }
}

/*
 * Count how many control items between word `w` and the next (nc items from c0) stood before
 * the punctuation printed after the word, inferred from the stretch fields.
 */
static uint32_t before_mark(const clarus_stretch *s, uint32_t w, uint32_t c0, uint32_t nc)
{
    uint32_t n = 0;
    const clarus_word *word = &s->word[w];

    /* A phrase tone acts only on a mark that follows it: the one that acted stood before it. */
    if (word->phrase < s->nphrase) {
        const clarus_phrase *p = &s->phrase[word->phrase];
        if (p->final_tone != 0 && p->nword != 0 && (uint32_t)p->word0 + p->nword - 1 == w) {
            for (uint32_t i = nc; i-- > 0; ) {
                const clarus_ctl *c = &s->ctl[c0 + i];
                if (c->kind == CLARUS_C_PHRASE_TONE && c->value == p->final_tone) { n = i + 1; break; }
            }
        }
    }

    /* Pause annotations, up to the first pause after the word that lies between phrases. If that
       one is the mark's own, everything after it was written after the mark; if it is itself a
       pause annotation, it stood before the mark and took the place of the mark's pause. */
    for (uint32_t b = 0; b < s->nbrk; b++) {
        const clarus_break *br = &s->brk[b];
        if (br->after_word != w) continue;
        const bool between = br->in_phrase == 0;
        if (between && br->pause != CLARUS_PAUSE_ANNOTATION) break;
        if (br->ctl != CLARUS_NONE && br->ctl >= c0 && br->ctl - c0 < nc && br->ctl - c0 + 1 > n)
            n = br->ctl - c0 + 1;
        if (between) break;
    }
    return n;
}

int clarus_report_write_to(const clarus_langdata *L, const clarus_stretch *s, clarus_pron_put put, void *ctx)
{
    if (L == NULL || s == NULL || put == NULL) return CLARUS_E_ARG;
    if (L->inv.phoneme == NULL) return CLARUS_E_DATA;
    if ((uint32_t)s->tail_ctl0 + s->ntail_ctl > s->nctl) return CLARUS_E_INTERNAL;

    const bool spaced = (lang_flags(L) & CLARUS_LF_SPACE_GROUPS) != 0;
    sink k = { put, ctx, 0 };
    uint32_t done = 0;          /* items of the coming span already echoed, before a mark */

    for (uint32_t w = 0; w < s->nword; w++) {
        const clarus_word *word = &s->word[w];
        if ((uint32_t)word->ctl0 + word->nctl > s->nctl) return CLARUS_E_INTERNAL;
        for (uint32_t i = done; i < word->nctl; i++) echo(&k, &s->ctl[word->ctl0 + i]);

        if (spaced) emit(&k, " ", 1);
        switch (word->level) {
        case -1: emit_str(&k, "`00 "); break;
        case 0:  emit_str(&k, "`0 ");  break;
        case 2:  emit_str(&k, "`2 ");  break;
        case 3:  emit_str(&k, "`3 ");  break;
        case 4:  emit_str(&k, "`4 ");  break;
        default: break;         /* level 1: nothing is printed */
        }
        int rc = group(L, s, w, &k);
        if (rc < 0) return rc;

        done = 0;
        if (word->after[0] != 0) {
            uint32_t c0 = s->tail_ctl0, nc = s->ntail_ctl;
            if (w + 1 < s->nword) {
                c0 = s->word[w + 1].ctl0;
                nc = s->word[w + 1].nctl;
                if (c0 + nc > s->nctl) return CLARUS_E_INTERNAL;
            }
            done = before_mark(s, w, c0, nc);
            for (uint32_t i = 0; i < done; i++) echo(&k, &s->ctl[c0 + i]);
            size_t n = 0;
            while (n < sizeof word->after && word->after[n] != 0) n++;
            emit(&k, word->after, n);
        }
    }
    for (uint32_t i = done; i < s->ntail_ctl; i++) echo(&k, &s->ctl[s->tail_ctl0 + i]);
    return k.err;
}

static int put_buf(void *ctx, const void *bytes, size_t n)
{
    return clarus_buf_append(ctx, bytes, n);
}

int clarus_pron_print(const clarus_langdata *L, const clarus_stretch *s, uint32_t word, clarus_buf *out)
{
    if (out == NULL) return CLARUS_E_ARG;
    return clarus_pron_print_to(L, s, word, put_buf, out);
}

int clarus_report_write(const clarus_langdata *L, const clarus_stretch *s, clarus_buf *out)
{
    if (out == NULL) return CLARUS_E_ARG;
    return clarus_report_write_to(L, s, put_buf, out);
}

/* ---- reading a report ------------------------------------------------------------------------- */

static bool is_mark(uint8_t c)
{
    return c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?';
}

int clarus_report_next(const uint8_t *s, size_t n, size_t *pos, clarus_report_item *it)
{
    if (pos == NULL || it == NULL || (s == NULL && n != 0)) return CLARUS_E_ARG;
    size_t i = *pos;
    int level = 1;

    memset(it, 0, sizeof *it);
    it->level = 1;
    for (;;) {
        while (i < n && (s[i] == ' ' || s[i] == '\b')) i++;
        if (i >= n) {
            *pos = n;
            return 0;
        }
        size_t j;
        if (s[i] == '`') {
            if (i + 1 >= n) return CLARUS_E_DATA;
            const uint8_t d = s[i + 1];
            if (d == '[') {
                for (j = i + 2; j < n && s[j] != ']'; j++) { }
                if (j == n) return CLARUS_E_DATA;
                it->kind = CLARUS_RK_WORD;
                it->level = (int8_t)level;
                it->text = s + i + 2;
                it->len = j - (i + 2);
                *pos = j + 1;
                return 1;
            }
            if (clarus_is_digit(d)) {          /* an emphasis mark: it governs the group after it */
                for (j = i + 1; j < n && clarus_is_digit(s[j]); j++) { }
                if (j - i == 3 && s[i + 1] == '0' && s[i + 2] == '0') level = -1;
                else if (j - i == 2 && d <= '4') level = d - '0';
                else return CLARUS_E_DATA;
                if (j >= n || s[j] != ' ') return CLARUS_E_DATA;
                i = j;
                continue;
            }
            if (d == 'p') {
                for (j = i + 2; j < n && clarus_is_digit(s[j]); j++) { }
                if (j == i + 2) return CLARUS_E_DATA;
            } else if (d == 'a') {
                if (i + 2 >= n || !clarus_is_alpha(s[i + 2])) return CLARUS_E_DATA;
                j = i + 3;
            } else if (d == '%') {
                for (j = i + 1; j < n && s[j] == '%'; j++) { }
            } else {
                return CLARUS_E_DATA;
            }
            it->kind = CLARUS_RK_ECHO;
            it->text = s + i + 1;
            it->len = j - (i + 1);
            *pos = j;
            return 1;
        }
        if (is_mark(s[i])) {
            for (j = i; j < n && is_mark(s[j]); j++) { }
            it->kind = CLARUS_RK_PUNCT;
            it->text = s + i;
            it->len = j - i;
            *pos = j;
            return 1;
        }
        /* Anything else is the remainder of a headless pronunciation group. */
        for (j = i; j < n && s[j] != ']' && s[j] != '`'; j++) { }
        if (j == n || s[j] != ']') return CLARUS_E_DATA;
        it->kind = CLARUS_RK_WORD;
        it->level = (int8_t)level;
        it->headless = 1;
        it->text = s + i;
        it->len = j - i;
        *pos = j + 1;
        return 1;
    }
}
