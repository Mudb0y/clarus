/*
 * tests/unit/langcheck.h -- structural verification of language registries, packs, notations,
 * and alphabets, included by tests/unit/t_langnext_langs.c.
 *
 * Checks for every language in the build that has an inventory:
 *   - registry listing preserves canonical ID order and resolves every language word;
 *   - pack facts match tests/unit/notations.h;
 *   - every typable symbol is accepted in at least one test frame, every report-only symbol is
 *     refused when typed and accepted in report mode, and unknown/foreign characters are refused;
 *   - the four standard voice presets match across all standard languages;
 *   - UTF-8-mapped languages (Polish) round-trip letter encoding;
 *   - opening an engine without prosody models fails cleanly.
 */
#ifndef CLARUS_LANGCHECK_H
#define CLARUS_LANGCHECK_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/arena.h"
#include "engine/engine.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "model/feat_schema.h"
#include "text/input.h"
#include "text/pron.h"
#include "notations.h"

static int failures;

#define FAIL(...) do { failures++; fprintf(stderr, "langcheck: " __VA_ARGS__); fputc('\n', stderr); } while (0)

/* Canonical order of the fifteen registry language words. */
static const uint32_t reference_order[] = {
    0x00010000u, 0x00010001u, 0x00040000u, 0x00020000u, 0x00020001u, 0x00030000u, 0x00030001u,
    0x00050000u, 0x00110000u, 0x00080000u, 0x00090000u, 0x00070000u,
    0x000A0000u, 0x00060000u, 0x00060001u
};

typedef struct lang_view {
    const clarus_lang *lang;
    clarus_langdata    d;
    void           *bytes;      /* the pack read from a file, or NULL */
} lang_view;

static clarus_arena *arena;

static int open_view(lang_view *v, const clarus_lang *lang, const char *file)
{
    const void *p = lang->pack;
    size_t n = *lang->pack_size;

    memset(v, 0, sizeof *v);
    v->lang = lang;
    if (file != NULL) {
        FILE *f = fopen(file, "rb");
        long len;

        if (f == NULL || fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
            FAIL("cannot read %s", file);
            if (f != NULL) fclose(f);
            return -1;
        }
        n = (size_t)len;
        v->bytes = malloc(n ? n : 1);
        if (v->bytes == NULL || fread(v->bytes, 1, n, f) != n) {
            FAIL("cannot read %s", file);
            fclose(f);
            return -1;
        }
        fclose(f);
        p = v->bytes;
    }
    return clarus_langdata_open(&v->d, p, n, clarus_feat_schema_at, NULL);
}

static const clarus_pk_lang *facts_of(const lang_view *v) { return v->d.inv.facts; }

static size_t sym_len(const clarus_pk_phoneme *p)
{
    size_t n = 0;

    while (n < sizeof p->sym && p->sym[n] != 0)
        n++;
    return n;
}

/* The symbol as a user types it: a multi-character one between apostrophes. */
static size_t typed(const clarus_pk_phoneme *p, char *out)
{
    size_t n = sym_len(p);

    if (n == 1) {
        out[0] = p->sym[0];
        return 1;
    }
    out[0] = '\'';
    memcpy(out + 1, p->sym, n);
    out[n + 1] = '\'';
    return n + 2;
}

static bool has_symbol(const lang_view *v, const char *s, size_t n)
{
    return clarus_langdata_phoneme(&v->d, (const uint8_t *)s, n) >= 0;
}

static int parse(const lang_view *v, int how, const char *s, size_t n)
{
    clarus_pron out;

    clarus_arena_reset(arena);
    return clarus_pron_parse_as(&v->d, how, (const uint8_t *)s, n, &out, arena);
}

/* Syllable probe frames for pronunciation notation testing (covering stress-before-vowel,
   unmarked/tonal, and digitless notations) with vowel V and consonant C around symbol X. */
#define NFRAMES 8
static void frames(const clarus_pk_lang *f, const char *V, const char *C, const char *X, char out[NFRAMES][96])
{
    if (f != NULL && (f->flags & CLARUS_LF_NO_DIGITS)) {
        snprintf(out[0], 96, ".%s.%s%s", V, X, V);
        snprintf(out[1], 96, ".%s%s%s", C, X, C);
        snprintf(out[2], 96, ".%s%s%s", C, V, X);
        snprintf(out[3], 96, ".%s%s.%s%s", C, V, C, X);
        snprintf(out[4], 96, ".%s.%s%s", V, X, V);
        snprintf(out[5], 96, ".%s%s%s", C, X, C);
        snprintf(out[6], 96, ".%s.%s%s%s", V, C, V, X);
        snprintf(out[7], 96, ".%s", X);
        return;
    }
    if (f != NULL && (f->flags & CLARUS_LF_TONE_STRESS)) {
        snprintf(out[0], 96, "+.11%s.00%s%s", V, X, V);
        snprintf(out[1], 96, "+.11%s%s%s", C, X, C);
        snprintf(out[2], 96, "+.11%s%s%s", C, V, X);
        snprintf(out[3], 96, "+.11%s%s.00%s%s", C, V, C, X);
        snprintf(out[4], 96, ".11%s.00%s%s", V, X, V);
        snprintf(out[5], 96, "+.%s%s%s", C, X, C);
        snprintf(out[6], 96, ".%s%s%s", C, V, X);
        snprintf(out[7], 96, "+.11%s", X);
        return;
    }
    snprintf(out[0], 96, ".1%s.0%s%s", V, X, V);
    snprintf(out[1], 96, ".1%s%s%s", C, X, C);
    snprintf(out[2], 96, ".1%s%s%s", C, V, X);
    snprintf(out[3], 96, ".1%s%s.0%s%s", C, V, C, X);
    snprintf(out[4], 96, ".0%s.%s1%s", V, X, V);
    snprintf(out[5], 96, ".%s1%s%s", C, X, C);
    snprintf(out[6], 96, ".0%s.%s1%s%s", V, C, V, X);
    snprintf(out[7], 96, ".1%s", X);
}

/* Is X accepted when typed in at least one frame? */
static bool accepted_anywhere(const lang_view *v, const char *V, const char *C, const char *X)
{
    char f[NFRAMES][96];

    frames(facts_of(v), V, C, X, f);
    for (int i = 0; i < NFRAMES; i++)
        if (parse(v, CLARUS_PRON_TYPED, f[i], strlen(f[i])) == 1)
            return true;
    return false;
}

static void pick_frame_symbols(const lang_view *v, char *V, char *C)
{
    V[0] = C[0] = 0;
    for (uint32_t i = 0; i < v->d.inv.nphoneme; i++) {
        const clarus_pk_phoneme *p = &v->d.inv.phoneme[i];

        if (sym_len(p) != 1 || !(p->flags & CLARUS_PHF_TYPABLE))
            continue;
        if ((p->flags & CLARUS_PHF_NUCLEUS) && p->sym[0] == 'a')
            V[0] = 'a', V[1] = 0;
        if (!(p->flags & CLARUS_PHF_NUCLEUS) && p->sym[0] == 't')
            C[0] = 't', C[1] = 0;
    }
    for (uint32_t i = 0; i < v->d.inv.nphoneme && (V[0] == 0 || C[0] == 0); i++) {
        const clarus_pk_phoneme *p = &v->d.inv.phoneme[i];

        if (sym_len(p) != 1 || !(p->flags & CLARUS_PHF_TYPABLE))
            continue;
        if (V[0] == 0 && (p->flags & CLARUS_PHF_NUCLEUS))
            V[0] = p->sym[0], V[1] = 0;
        if (C[0] == 0 && !(p->flags & CLARUS_PHF_NUCLEUS))
            C[0] = p->sym[0], C[1] = 0;
    }
}

/* Symbols emitted in phoneme reports that are rejected when typed directly in annotations. */
static const struct { const char *tag, *symbols; } report_only[] = {
    { "plpl", " A x " },
    { "frca", " C J @E x: " }
};

static void check_report_only(const lang_view *v)
{
    const char *tag = v->lang->tag, *want = "";

    for (size_t k = 0; k < CLARUS_COUNT(report_only); k++)
        if (strcmp(report_only[k].tag, tag) == 0)
            want = report_only[k].symbols;
    for (uint32_t i = 0; i < v->d.inv.nphoneme; i++) {
        const clarus_pk_phoneme *p = &v->d.inv.phoneme[i];
        char name[16], pat[24];
        bool listed;

        snprintf(name, sizeof name, "%.*s", (int)sym_len(p), p->sym);
        snprintf(pat, sizeof pat, " %s ", name);
        listed = strstr(want, pat) != NULL;
        if (listed != ((p->flags & CLARUS_PHF_REPORT_ONLY) != 0))
            FAIL("%s: the symbol %s is %sreport-only, 06 says it is %s", tag, name,
                 (p->flags & CLARUS_PHF_REPORT_ONLY) ? "" : "not ", listed ? "report-only" : "typable");
    }
}

static void check_notation(const lang_view *v, const lang_view *all, int nall)
{
    const char *tag = v->lang->tag;
    const clarus_pk_lang *f = facts_of(v);
    char V[2], C[2];
    uint32_t ntypable = 0, nreport = 0;

    pick_frame_symbols(v, V, C);
    if (V[0] == 0 || C[0] == 0) {
        FAIL("%s: no vowel or no consonant to build a frame with", tag);
        return;
    }
    for (uint32_t i = 0; i < v->d.inv.nphoneme; i++) {
        const clarus_pk_phoneme *p = &v->d.inv.phoneme[i];
        char x[16], f2[NFRAMES][96];
        size_t xn = typed(p, x);

        x[xn] = 0;
        if (!(p->flags & (CLARUS_PHF_TYPABLE | CLARUS_PHF_REPORT_ONLY)))
            FAIL("%s: the symbol %s is neither typable nor report-only", tag, x);
        {   /* the class says what the symbol is (phones-features.tsv, from the IPA chart): a vowel, a
               diphthong or a syllabic consonant is what may be a nucleus, and nothing else is */
            bool vowelish = p->klass == CLARUS_CL_VOWEL || p->klass == CLARUS_CL_DIPHTHONG || p->klass == CLARUS_CL_SYLLABIC;

            if (vowelish != ((p->flags & CLARUS_PHF_NUCLEUS) != 0))
                FAIL("%s: the symbol %s has class %d and %s a nucleus", tag, x, p->klass,
                     (p->flags & CLARUS_PHF_NUCLEUS) ? "is" : "is not");
        }
        if (p->flags & CLARUS_PHF_TYPABLE) {
            ntypable++;
            if (!accepted_anywhere(v, V, C, x))
                FAIL("%s: the symbol %s is typable and no frame accepts it", tag, x);
            /* alone in a syllable it is a nucleus, or the syllable is refused for want of one */
            frames(f, V, C, x, f2);
            /* Japanese accepts a consonant alone */
            if (!(f->flags & CLARUS_LF_PITCH_ACCENT) &&
                (parse(v, CLARUS_PRON_TYPED, f2[7], strlen(f2[7])) == 1) != ((p->flags & CLARUS_PHF_NUCLEUS) != 0))
                FAIL("%s: the symbol %s %s a nucleus but the notation %s it alone", tag, x,
                     (p->flags & CLARUS_PHF_NUCLEUS) ? "is" : "is not",
                     (p->flags & CLARUS_PHF_NUCLEUS) ? "refuses" : "accepts");
        } else if (p->flags & CLARUS_PHF_REPORT_ONLY) {
            nreport++;
            if (accepted_anywhere(v, V, C, x))
                FAIL("%s: the symbol %s is report-only and a frame accepts it typed", tag, x);
            frames(f, V, C, x, f2);
            if (parse(v, CLARUS_PRON_REPORT, f2[1], strlen(f2[1])) != 1)
                FAIL("%s: the report-only symbol %s is not read in a report", tag, x);
        }
    }
    if (ntypable == 0)
        FAIL("%s: no typable symbol", tag);
    (void)nreport;
    if (f->flags & CLARUS_LF_NO_DIGITS) {
        char bad[32];
        snprintf(bad, sizeof bad, ".1%s", V);
        if (parse(v, CLARUS_PRON_TYPED, bad, strlen(bad)) == 1)
            FAIL("%s: no-digits notation accepts %s", tag, bad);
    } else if (f->flags & CLARUS_LF_TONE_STRESS) {
        char bad[3][32];
        snprintf(bad[0], sizeof bad[0], "+.1%s", V);
        snprintf(bad[1], sizeof bad[1], "+.51%s", V);
        snprintf(bad[2], sizeof bad[2], "+.14%s", V);
        for (int k = 0; k < 3; k++)
            if (parse(v, CLARUS_PRON_TYPED, bad[k], strlen(bad[k])) == 1)
                FAIL("%s: tone-stress notation accepts %s", tag, bad[k]);
    }
    if (f->flags & CLARUS_LF_QUOTED_FIRST)
        return;                         /* a quoted group is taken as its first character */

    /* every other printable character is refused in every frame */
    for (int c = 0x21; c < 0x7F; c++) {
        char x[2] = { (char)c, 0 }, g[NFRAMES][96];

        if (c == '.' || c == '\'' || (c >= '0' && c <= '9'))
            continue;                   /* the notation's own */
        if (c == '_' && (f->flags & CLARUS_LF_STRESS_AT_VOWEL))
            continue;                   /* the Frenches' latent consonant */
        if (has_symbol(v, x, 1))
            continue;
        frames(f, V, C, x, g);
        for (int k = 0; k < NFRAMES; k++)
            if (parse(v, CLARUS_PRON_TYPED, g[k], strlen(g[k])) == 1)
                FAIL("%s: the character %c is no symbol and the frame %s accepts it", tag, c, g[k]);
    }
    /* every symbol of another language that is not this one's is refused in every frame */
    for (int m = 0; m < nall; m++) {
        const lang_view *o = &all[m];

        if (o->lang == v->lang || o->d.inv.phoneme == NULL)
            continue;
        for (uint32_t i = 0; i < o->d.inv.nphoneme; i++) {
            const clarus_pk_phoneme *p = &o->d.inv.phoneme[i];
            char x[16], g[NFRAMES][96];
            size_t xn = typed(p, x);

            x[xn] = 0;
            if (has_symbol(v, p->sym, sym_len(p)))
                continue;
            frames(f, V, C, x, g);
            for (int k = 0; k < NFRAMES; k++)
                if (parse(v, CLARUS_PRON_TYPED, g[k], strlen(g[k])) == 1)
                    FAIL("%s: the symbol %s of %s is not %s's and the frame %s accepts it", tag, x,
                         o->lang->tag, tag, g[k]);
        }
    }
}

static void check_facts(const lang_view *v)
{
    const char *tag = v->lang->tag;
    const clarus_pk_lang *f = facts_of(v);
    const clarus_notation *n = clarus_notation_find(tag);
    clarus_pk_lang want;

    if (f == NULL) {
        FAIL("%s: the pack has no language facts", tag);
        return;
    }
    if (f->id != v->lang->id)
        FAIL("%s: the facts say 0x%08X, the registry 0x%08X", tag, (unsigned)f->id, (unsigned)v->lang->id);
    if (strncmp(f->tag, tag, sizeof f->tag) != 0)
        FAIL("%s: the facts name the tag %.8s", tag, f->tag);
    if (n == NULL) {
        FAIL("%s: no row in the notation table", tag);
        return;
    }
    clarus_notation_facts(n, &want);
    if (f->flags != n->flags)
        FAIL("%s: flags 0x%X, the notation table has 0x%X", tag, (unsigned)f->flags, (unsigned)n->flags);
    if (f->period_ms != n->period_ms)
        FAIL("%s: period %d ms, the notation table has %d", tag, f->period_ms, n->period_ms);
    if (f->encoding != n->encoding)
        FAIL("%s: encoding %d, the notation table has %d", tag, f->encoding, n->encoding);
}

static int same_voice(const clarus_pk_voice *a, const clarus_pk_voice *b)
{
    return memcmp(a->v, b->v, sizeof a->v) == 0;
}

static void check_presets(const lang_view *v, const lang_view *first)
{
    const char *tag = v->lang->tag;
    const clarus_pk_presets *P = v->d.presets, *Q = first->d.presets;
    static const int common[4] = { 1, 2, 3, 7 };    /* voices 2, 3, 4, 8 */

    if (P == NULL) {
        FAIL("%s: no presets", tag);
        return;
    }
    for (int i = 0; i < 8; i++)
        if (P->reported[i].v[0] > 1 || P->reported[i].v[6] < 0 || P->reported[i].v[6] > 250)
            FAIL("%s: reported voice %d is outside the published ranges", tag, i + 1);
    for (int i = 0; i < 7; i++) {
        if (i >= 1 && i <= 3)
            continue;                   /* 2, 3 and 4 are the common ones, below */
        if (i == 0 && strcmp(tag, "jajp") == 0)
            continue;                   /* Japanese voice 1 differs */
        if (!same_voice(&P->intext[i], &P->reported[i]))
            FAIL("%s: voice %d: the annotation and the interface differ", tag, i + 1);
    }
    for (int k = 0; k < 4; k++)
        if (Q != NULL && !same_voice(&P->intext[common[k]], &Q->intext[common[k]]))
            FAIL("%s: the annotation's voice %d is not the common one of %s", tag, common[k] + 1, first->lang->tag);
    if ((P->fresh_differs != 0) != ((facts_of(v)->flags & CLARUS_LF_LATER_LINEAGE) != 0))
        FAIL("%s: the fresh voice and the lineage disagree", tag);
}

/* Polish: the nine letters and their capitals go in as UTF-8 and come out as it. */
static void check_recoding(const lang_view *v)
{
    static const char *const letters[] = {
        "\xC4\x85", "\xC4\x87", "\xC4\x99", "\xC5\x82", "\xC5\x84", "\xC3\xB3", "\xC5\x9B", "\xC5\xBA", "\xC5\xBC",
        "\xC4\x84", "\xC4\x86", "\xC4\x98", "\xC5\x81", "\xC5\x83", "\xC3\x93", "\xC5\x9A", "\xC5\xB9", "\xC5\xBB"
    };
    const char *tag = v->lang->tag;

    if (facts_of(v)->encoding != CLARUS_ENC_UTF8_MAPPED)
        return;
    for (size_t i = 0; i < sizeof letters / sizeof letters[0]; i++) {
        clarus_buf in = CLARUS_BUF_INIT, back = CLARUS_BUF_INIT;
        const clarus_pk_char *c;

        if (clarus_recode_in(&v->d, (const uint8_t *)letters[i], strlen(letters[i]), false, &in) != 0 || in.len != 1) {
            FAIL("%s: letter %zu does not come in as one byte", tag, i);
        } else {
            c = &v->d.charset[in.p[0]];
            if (c->klass != CLARUS_CH_LETTER || !(c->flags & CLARUS_CHF_OWN))
                FAIL("%s: letter %zu is not an own letter", tag, i);
            if (clarus_recode_out(&v->d, in.p, in.len, &back) != 0 || back.len != strlen(letters[i]) ||
                memcmp(back.p, letters[i], back.len) != 0)
                FAIL("%s: letter %zu does not come out as it went in", tag, i);
            if (i >= 9 && v->d.charset[in.p[0]].lower == in.p[0])
                FAIL("%s: capital %zu is its own small letter", tag, i);
        }
        clarus_buf_free(&in);
        clarus_buf_free(&back);
    }
}

static void check_probe(const lang_view *v)
{
    const char *tag = v->lang->tag;
    bool models = false;
    int rc = clarus_engine_probe(v->lang->id);

    for (int i = 0; i < CLARUS_MODEL_N; i++)
        models = models || v->d.has_model[i];
    if (!models && rc == 0)
        FAIL("%s: an engine can be made for a language with no models", tag);
}

static int run_parse(const lang_view *v)
{
    char line[4096];

    while (fgets(line, sizeof line, stdin) != NULL) {
        size_t n = strlen(line);

        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            n--;
        printf("%d\n", parse(v, CLARUS_PRON_TYPED, line, n) == 1);
    }
    return 0;
}


/* Runs the checks over every language of the build. With parse_tag, instead reads lines from
   standard input and answers for that language (see langcheck.c). Answers 0 when every check
   holds, 1 when one failed, 2 when the checks could not be run. override_tag's pack is read from
   override_file in place of the language's own. */
static int langcheck_run(const char *override_tag, const char *override_file, const char *parse_tag)
{
    lang_view *all;
    int n = clarus_lang_count(), nall = 0, prev = -1;

    if (clarus_arena_create(&arena, 1u << 16, 1u << 22) != 0)
        return 2;
    all = calloc((size_t)n + 1, sizeof *all);
    if (all == NULL)
        return 2;
    for (int i = 0; i < n; i++) {
        const clarus_lang *lg = clarus_lang_at(i);
        const char *file = override_tag != NULL && strcmp(override_tag, lg->tag) == 0 ? override_file : NULL;
        int rc;

        if (strcmp(lg->tag, "zz") == 0)
            continue;           /* the toy language of the test build is nobody's skeleton */
        rc = open_view(&all[nall], lg, file);
        if (rc != 0) {
            FAIL("%s: the pack does not open (%d)", lg->tag, rc);
            continue;
        }
        if (parse_tag != NULL && strcmp(parse_tag, lg->tag) == 0)
            return run_parse(&all[nall]);
        nall++;
    }
    if (parse_tag != NULL) {
        fprintf(stderr, "langcheck: %s is not a language of this build\n", parse_tag);
        return 2;
    }

    /* Verify canonical registry ordering and lookup by language ID. */
    for (int i = 0; i < n; i++) {
        const clarus_lang *lg = clarus_lang_at(i);
        int at = -1;

        if (strcmp(lg->tag, "zz") == 0)
            continue;
        for (int k = 0; k < (int)CLARUS_COUNT(reference_order); k++)
            if (reference_order[k] == lg->id)
                at = k;
        if (at < 0)
            FAIL("%s: 0x%08X is not a recognised registry language ID", lg->tag, (unsigned)lg->id);
        else if (at <= prev)
            FAIL("%s: listed out of canonical registry order", lg->tag);
        prev = at > prev ? at : prev;
        if (clarus_lang_find(lg->id) != lg)
            FAIL("%s: not found by its word", lg->tag);
    }
    for (int i = 0; i < nall; i++) {
        lang_view *v = &all[i];

        if (v->d.inv.phoneme == NULL || v->d.inv.facts == NULL) {
            FAIL("%s: the pack has no inventory", v->lang->tag);
            continue;
        }
        check_facts(v);
        check_report_only(v);
        check_notation(v, all, nall);
        check_presets(v, &all[0]);
        check_recoding(v);
        check_probe(v);
    }
    if (failures == 0)
        printf("langcheck: %d languages, all checks hold\n", nall);
    free(all);
    return failures == 0 ? 0 : 1;
}

#endif /* CLARUS_LANGCHECK_H */
