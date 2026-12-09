/*
 * tests/unit/phones_tsv.h -- read a language's phone inventory directly from its TSV data files.
 *
 * Reads lang/<tag>/data/phones.tsv and phones-features.tsv directly into pack/schema.h structures
 * without invoking clarus-datac or loading a compiled pack, used by unit tests to cross-check
 * compiled inventories against source tables.
 *
 * Everything is static inline so unit tests can include this header standalone.
 */
#ifndef CLARUS_PRON_PHONES_TSV_H
#define CLARUS_PRON_PHONES_TSV_H

#include <stdio.h>
#include <string.h>

#include "lang/langdata.h"
#include "pack/schema.h"

#define CLARUS_TSV_MAX 128         /* phonemes, and sounds, a language may have here */

typedef struct clarus_tsv_inv {
    clarus_pk_lang    facts;       /* the caller's: the two files hold no fact of the language */
    clarus_pk_phoneme phoneme[CLARUS_TSV_MAX];
    clarus_pk_sound   sound[CLARUS_TSV_MAX];
    uint32_t       nphoneme, nsound;
    uint8_t        phoneme_feat[CLARUS_TSV_MAX];   /* 1: phones-features.tsv had a row for it */
    uint8_t        sound_feat[CLARUS_TSV_MAX];
    char           err[200];    /* what was wrong, after a failed load */
} clarus_tsv_inv;

static inline int clarus_tsv_fail(clarus_tsv_inv *v, const char *file, int line, const char *what)
{
    snprintf(v->err, sizeof v->err, "%.120s:%d: %.60s", file, line, what);
    return -1;
}

/* Cuts a line at its tabs. Returns the number of fields, at most max. */
static inline int clarus_tsv_split(char *line, char *field[], int max)
{
    int n = 0;
    char *p = line;
    while (n < max) {
        field[n++] = p;
        char *t = strchr(p, '\t');
        if (t == NULL) break;
        *t = 0;
        p = t + 1;
    }
    return n;
}

/* Calls `each` with every word of a space-separated list; a hyphen is the empty list. */
static inline int clarus_tsv_words(const char *list, int (*each)(void *ctx, const char *word), void *ctx)
{
    if (strcmp(list, "-") == 0) return 0;
    char buf[96];
    if (strlen(list) >= sizeof buf) return -1;
    strcpy(buf, list);
    for (char *w = strtok(buf, " "); w != NULL; w = strtok(NULL, " "))
        if (each(ctx, w) != 0) return -1;
    return 0;
}

static inline int clarus_tsv_index(const char *const *names, int n, const char *word)
{
    for (int i = 0; i < n; i++)
        if (strcmp(names[i], word) == 0) return i;
    return -1;
}

static inline int clarus_tsv_phoneme_flag(void *ctx, const char *w)
{
    uint8_t *f = ctx;
    if (strcmp(w, "nucleus") == 0) *f |= CLARUS_PHF_NUCLEUS;
    else if (strcmp(w, "typable") == 0) *f |= CLARUS_PHF_TYPABLE;
    else if (strcmp(w, "report-only") == 0) *f |= CLARUS_PHF_REPORT_ONLY;
    else if (strcmp(w, "second") == 0) *f |= CLARUS_PHF_SECOND;
    else if (strcmp(w, "trailing") == 0) *f |= CLARUS_PHF_TRAILING;
    else return -1;
    return 0;
}

static inline int clarus_tsv_sound_flag(void *ctx, const char *w)
{
    uint8_t *f = ctx;
    if (strcmp(w, "reply") == 0) *f |= CLARUS_SNF_REPLY;
    else if (strcmp(w, "pause") == 0) *f |= CLARUS_SNF_PAUSE;
    else return -1;
    return 0;
}

static inline int clarus_tsv_feature_flag(void *ctx, const char *w)
{
    static const char *const names[] = { "voiced", "rounded", "nasalised", "long", "rhotic",
                                         "reduced", "lateral", "sibilant" };
    int i = clarus_tsv_index(names, (int)CLARUS_COUNT(names), w);
    if (i < 0) return -1;
    *(uint32_t *)ctx |= (uint32_t)CLARUS_FT_VOICED << i;
    return 0;
}

static inline int clarus_tsv_find_phoneme(const clarus_tsv_inv *v, const char *sym)
{
    for (uint32_t i = 0; i < v->nphoneme; i++)
        if (strncmp(v->phoneme[i].sym, sym, sizeof v->phoneme[i].sym) == 0) return (int)i;
    return -1;
}

/* By the name the file writes: the pause is "_" there, whatever its reply is called. */
static inline int clarus_tsv_find_sound(const clarus_tsv_inv *v, const char *name)
{
    for (uint32_t i = 0; i < v->nsound; i++) {
        if ((v->sound[i].flags & CLARUS_SNF_PAUSE) != 0) {
            if (strcmp(name, "_") == 0) return (int)i;
        } else if (strncmp(v->sound[i].name, name, sizeof v->sound[i].name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* One file. `features` chooses which of the two formats its rows have. */
static inline int clarus_tsv_read(clarus_tsv_inv *v, const char *path, int features)
{
    static const char *const classes[] = { "none", "vowel", "diphthong", "glide", "liquid", "nasal",
                                           "fricative", "affricate", "stop", "flap", "glottal",
                                           "syllabic", "pause" };
    static const char *const places[] = { "-", "labial", "labiodental", "dental", "alveolar",
                                          "postalveolar", "retroflex", "palatal", "velar", "uvular",
                                          "glottal" };
    static const char *const backs[] = { "-", "front", "central", "back" };
    FILE *f = fopen(path, "r");
    if (f == NULL) return clarus_tsv_fail(v, path, 0, "cannot be opened");

    char line[512];
    int no = 0, rc = 0, kind_ok = 0;
    while (rc == 0 && fgets(line, sizeof line, f) != NULL) {
        no++;
        size_t len = strlen(line);
        if (len == 0 || line[len - 1] != '\n') { rc = clarus_tsv_fail(v, path, no, "line too long, or no line end"); break; }
        line[len - 1] = 0;
        if (no == 1 && strcmp(line, "#: clarus-data 1") != 0) { rc = clarus_tsv_fail(v, path, no, "no provenance header"); break; }
        if (strncmp(line, "#: kind ", 8) == 0)
            kind_ok = strcmp(line + 8, features ? "features" : "inventory") == 0;
        if (line[0] == '#' || line[0] == 0) continue;
        if (!kind_ok) { rc = clarus_tsv_fail(v, path, no, "the header does not name the kind this file must have"); break; }

        char *fd[8];
        int nf = clarus_tsv_split(line, fd, 8);
        int phoneme = strcmp(fd[0], "phoneme") == 0;
        if (!phoneme && strcmp(fd[0], "sound") != 0) { rc = clarus_tsv_fail(v, path, no, "a row is a phoneme or a sound"); break; }

        if (!features) {
            if (nf != 3) { rc = clarus_tsv_fail(v, path, no, "three fields expected"); break; }
            size_t n = strlen(fd[1]);
            uint8_t flags = 0;
            if (phoneme) {
                if (v->nphoneme >= CLARUS_TSV_MAX || n == 0 || n > sizeof v->phoneme[0].sym) { rc = clarus_tsv_fail(v, path, no, "symbol empty or too long, or too many"); break; }
                if (clarus_tsv_find_phoneme(v, fd[1]) >= 0) { rc = clarus_tsv_fail(v, path, no, "symbol given twice"); break; }
                if (clarus_tsv_words(fd[2], clarus_tsv_phoneme_flag, &flags) != 0) { rc = clarus_tsv_fail(v, path, no, "unknown flag"); break; }
                clarus_pk_phoneme *p = &v->phoneme[v->nphoneme++];
                memset(p, 0, sizeof *p);
                memcpy(p->sym, fd[1], n);
                p->flags = flags;
            } else {
                char nm[8];
                if (strncmp(fd[1], "\\xA4", 4) == 0 && n == 4) { nm[0] = (char)0xA4; nm[1] = 0; n = 1; }
                else { memcpy(nm, fd[1], n < sizeof nm ? n + 1 : sizeof nm); nm[sizeof nm - 1] = 0; }
                if (v->nsound >= CLARUS_TSV_MAX || n == 0 || n >= sizeof v->sound[0].name) { rc = clarus_tsv_fail(v, path, no, "name empty or too long, or too many"); break; }
                if (clarus_tsv_find_sound(v, nm) >= 0) { rc = clarus_tsv_fail(v, path, no, "sound given twice"); break; }
                if (clarus_tsv_words(fd[2], clarus_tsv_sound_flag, &flags) != 0) { rc = clarus_tsv_fail(v, path, no, "unknown flag"); break; }
                if (((flags & CLARUS_SNF_PAUSE) != 0) != (v->nsound == 0) ||
                    ((flags & CLARUS_SNF_PAUSE) != 0) != ((unsigned char)nm[0] == 0xA4)) { rc = clarus_tsv_fail(v, path, no, "the pause is the first sound, written _, and the only one"); break; }
                clarus_pk_sound *s = &v->sound[v->nsound++];
                memset(s, 0, sizeof *s);
                memcpy(s->name, nm, n);
                s->flags = flags;
            }
            continue;
        }

        if (nf != 4) { rc = clarus_tsv_fail(v, path, no, "four fields expected"); break; }
        int at = phoneme ? clarus_tsv_find_phoneme(v, fd[1]) : clarus_tsv_find_sound(v, fd[1]);
        int klass = clarus_tsv_index(classes, (int)CLARUS_COUNT(classes), fd[2]);
        int place = 0, back = 0, height = 0;
        uint32_t feat = 0;
        if (at < 0) { rc = clarus_tsv_fail(v, path, no, "features for something the inventory does not have"); break; }
        if (strcmp(fd[3], "-") != 0) {
            char buf[160];
            if (strlen(fd[3]) >= sizeof buf) { rc = clarus_tsv_fail(v, path, no, "features too long"); break; }
            strcpy(buf, fd[3]);
            for (char *w = strtok(buf, " "); w != NULL && rc == 0; w = strtok(NULL, " ")) {
                int ok = 1;
                if (strncmp(w, "place=", 6) == 0) { place = clarus_tsv_index(places, (int)CLARUS_COUNT(places), w + 6); ok = place > 0; }
                else if (strncmp(w, "back=", 5) == 0) { back = clarus_tsv_index(backs, (int)CLARUS_COUNT(backs), w + 5); ok = back > 0; }
                else if (strncmp(w, "height=", 7) == 0) { height = w[7] - '0'; ok = height >= 1 && height <= 5 && w[8] == 0; }
                else ok = clarus_tsv_feature_flag(&feat, w) == 0;
                if (!ok) rc = clarus_tsv_fail(v, path, no, "unknown feature");
            }
            if (rc != 0) break;
        }
        if (klass < 1) { rc = clarus_tsv_fail(v, path, no, "unknown class"); break; }
        if ((phoneme ? v->phoneme_feat[at] : v->sound_feat[at]) != 0) { rc = clarus_tsv_fail(v, path, no, "features given twice"); break; }
        feat |= (uint32_t)place | (uint32_t)height << 4 | (uint32_t)back << 7;
        if (phoneme) {
            v->phoneme[at].klass = (uint8_t)klass;
            v->phoneme[at].feat = feat;
            v->phoneme_feat[at] = 1;
        } else {
            v->sound[at].klass = (uint8_t)klass;
            v->sound[at].feat = feat;
            v->sound_feat[at] = 1;
        }
    }
    fclose(f);
    return rc;
}

/* Reads DIR/phones.tsv and DIR/phones-features.tsv. 0, or -1 with v->err saying what was wrong.
   v->facts is left alone: set it before or after. Every symbol and sound must have features. */
static inline int clarus_tsv_load(clarus_tsv_inv *v, const char *dir)
{
    char path[512];
    clarus_pk_lang facts = v->facts;
    memset(v, 0, sizeof *v);
    v->facts = facts;
    snprintf(path, sizeof path, "%s/phones.tsv", dir);
    if (clarus_tsv_read(v, path, 0) != 0) return -1;
    if (v->nphoneme == 0 || v->nsound == 0) return clarus_tsv_fail(v, path, 0, "no phoneme, or no sound");
    snprintf(path, sizeof path, "%s/phones-features.tsv", dir);
    if (clarus_tsv_read(v, path, 1) != 0) return -1;
    for (uint32_t i = 0; i < v->nphoneme; i++)
        if (!v->phoneme_feat[i]) return clarus_tsv_fail(v, path, 0, "a phoneme has no features row");
    for (uint32_t i = 0; i < v->nsound; i++)
        if (!v->sound_feat[i]) return clarus_tsv_fail(v, path, 0, "a sound has no features row");
    return 0;
}

/* The opened view the engine's functions take, over an inventory read here: everything but the
   inventory is absent, as in a pack that holds nothing else. v must outlive *L. */
static inline void clarus_tsv_view(const clarus_tsv_inv *v, clarus_langdata *L)
{
    memset(L, 0, sizeof *L);
    L->inv.facts = &v->facts;
    L->inv.phoneme = v->phoneme;
    L->inv.nphoneme = v->nphoneme;
    L->inv.sound = v->sound;
    L->inv.nsound = v->nsound;
}

#endif /* CLARUS_PRON_PHONES_TSV_H */
