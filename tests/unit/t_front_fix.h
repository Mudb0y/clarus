/*
 * tests/unit/t_front_fix.h -- what the tests of the input filter and the shared front end share: a
 * language made of the build's US English alphabet and no text analysis of its own (the hooks of
 * a test), a dictionary of entries a test sets, an input stream, and a loop that reads a text
 * through clarus_input_text and clarus_front_words, unit by unit, as the engine does.
 *
 * Not a test itself.
 */
#ifndef CLARUS_T_FRONT_FIX_H
#define CLARUS_T_FRONT_FIX_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "base/arena.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "text/annot.h"
#include "text/dict.h"
#include "text/front.h"
#include "text/input.h"

enum { FX_ENTRIES = 32 };

typedef struct fx_entry { int volume; char key[160]; char tr[512]; } fx_entry;

typedef struct fx {
    clarus_langdata    L;
    clarus_lang        lang;
    clarus_lang_state *st;
    clarus_lang_state *st_ready;       /* opened with the language's own `open` (the ready hook asked), or NULL */
    clarus_input      *in;
    clarus_arena      *arena;
    fx_entry        entry[FX_ENTRIES];
    int             nentry;
    int             dict_calls;
    int             consumed_mode;
    clarus_text_state  ts;
    unsigned        flags;
    uint32_t        utt, index;
    void           *pack_mem;       /* a pack read from a file, freed with the rest */
} fx;

static inline void fx_add(fx *f, int volume, const char *key, const char *tr)
{
    fx_entry *e = &f->entry[f->nentry++];

    e->volume = volume;
    snprintf(e->key, sizeof e->key, "%s", key);
    snprintf(e->tr, sizeof e->tr, "%s", tr);
}

static inline int fx_dict(void *ctx, int volume, const uint8_t *key, size_t n, clarus_buf *out)
{
    fx *f = ctx;

    f->dict_calls++;
    for (int i = f->nentry - 1; i >= 0; i--)
        if (f->entry[i].volume == volume && strlen(f->entry[i].key) == n && memcmp(f->entry[i].key, key, n) == 0)
            return clarus_buf_append(out, f->entry[i].tr, strlen(f->entry[i].tr)) == 0 ? 1 : CLARUS_E_NOMEM;
    return 0;
}

static inline bool fx_never(void *ctx) { (void)ctx; return false; }

/* The data of a pack file (NULL: the build's US English), a language of its own with `hooks`
   (NULL: every hook missing). */
static inline int fx_open_file(fx *f, const clarus_front_ops *hooks, const char *path)
{
    const clarus_lang *base = clarus_lang_find(0x00010000u);
    clarus_lang_env env;
    const void *bytes;
    size_t size;
    int rc;

    memset(f, 0, sizeof *f);
    CHECK(base != NULL);
    if (base == NULL)
        return CLARUS_E_STATE;
    bytes = base->pack;
    size = *base->pack_size;
    if (path != NULL) {
        FILE *fp = fopen(path, "rb");
        long n;
        uint8_t *mem;

        CHECK(fp != NULL);
        if (fp == NULL)
            return CLARUS_E_IO;
        fseek(fp, 0, SEEK_END);
        n = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        /* A pack is aligned to 8 bytes, which malloc's alignment covers on every platform;
           aligned_alloc is not in every C library (Windows' has none). */
        mem = malloc(n > 0 ? (size_t)n : 1);
        CHECK(mem != NULL && fread(mem, 1, (size_t)n, fp) == (size_t)n);
        fclose(fp);
        bytes = mem;
        size = (size_t)n;
        f->pack_mem = mem;
    }
    rc = clarus_langdata_open(&f->L, bytes, size, NULL, NULL);
    CHECK_EQ(rc, 0);
    if (rc != 0)
        return rc;
    f->lang = *base;
    f->lang.hooks = hooks;
    f->lang.ops = &clarus_front_lang_ops;
    memset(&env, 0, sizeof env);
    env.ctx = f;
    env.dict = fx_dict;
    env.cancelled = fx_never;
    rc = clarus_front_open_any(&f->lang, &f->L, &env, &f->st);
    CHECK_EQ(rc, 0);
    if (f->lang.ops->open(&f->lang, &f->L, &env, &f->st_ready) != 0)
        f->st_ready = NULL;
    CHECK_EQ(clarus_input_create(&f->in), 0);
    CHECK_EQ(clarus_arena_create(&f->arena, 1 << 16, 1 << 26), 0);
    f->ts.pause_mode = 0;
    f->ts.builtin_dict = 0;
    f->consumed_mode = 0;
    f->utt = 1;
    return rc;
}

static inline int fx_open(fx *f, const clarus_front_ops *hooks) { return fx_open_file(f, hooks, NULL); }

static inline void fx_close(fx *f)
{
    if (f->st_ready != NULL)
        f->lang.ops->close(f->st_ready);
    if (f->st != NULL)
        f->lang.ops->close(f->st);
    clarus_input_destroy(f->in);
    clarus_arena_destroy(f->arena);
    free(f->pack_mem);
    memset(f, 0, sizeof *f);
}

static inline int fx_feed(fx *f, const char *text)
{
    size_t used = 0;
    int mode = clarus_input_text_mode(f->in, f->ts.text_mode);

    return clarus_input_text(f->in, &f->L, 0, (const uint8_t *)text, strlen(text), f->flags, mode, &used);
}

/* The items of the stream as a unit's input. */
static inline void fx_unit_in(fx *f, bool complete, clarus_unit_in *ui)
{
    memset(ui, 0, sizeof *ui);
    ui->item = clarus_input_items(f->in, &ui->nitem, &ui->text, &ui->first_byte);
    ui->complete = complete;
    ui->ts = f->ts;
    ui->utt = f->utt;
    ui->index = f->index;
}

/* One unit as clarus_front_words reports it, appended to *out, and consumed from the stream. Returns
   what clarus_front_words returns. */
static inline int fx_words(fx *f, bool complete, clarus_buf *out)
{
    clarus_unit_in ui;
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;
    const char *p;
    unsigned items = 0, bytes = 0;

    fx_unit_in(f, complete, &ui);
    if (ui.nitem == 0)
        return 0;
    clarus_arena_reset(f->arena);
    rc = clarus_front_words(f->st, &ui, f->arena, &b);
    if (rc == 1) {
        /* the line, which begins a line: a word "used" has a line "word\tused\t..." before it */
        p = strncmp((const char *)b.p, "used\t", 5) == 0 ? (const char *)b.p : strstr((const char *)b.p, "\nused\t");
        if (p != NULL && *p == '\n')
            p++;
        CHECK(p != NULL);
        if (p != NULL && sscanf(p, "used\t%u\t%u", &items, &bytes) == 2)
            clarus_input_consume(f->in, items, bytes);
        if (out != NULL)
            clarus_buf_append(out, b.p, b.len);
    }
    clarus_buf_free(&b);
    return rc;
}

/* Everything the stream holds, committed: the lines of every unit, joined. */
static inline int fx_all(fx *f, clarus_buf *out)
{
    int rc;
    int guard = 0;

    while (!clarus_input_empty(f->in) && guard++ < 1000) {
        rc = fx_words(f, true, out);
        if (rc != 1)
            return rc;
        f->index++;
    }
    return 0;
}

/* The number of lines of `kind` ("word") in `text`, before its first "close" line when upto_close. */
static inline int fx_count(const char *text, const char *kind, bool upto_close)
{
    int n = 0;
    size_t kl = strlen(kind);

    for (const char *p = text; *p != 0;) {
        if (upto_close && strncmp(p, "close\t", 6) == 0)
            break;
        if (strncmp(p, kind, kl) == 0 && p[kl] == '\t')
            n++;
        p = strchr(p, '\n');
        if (p == NULL)
            break;
        p++;
    }
    return n;
}

/* The words and marks of every unit, as a case line writes them: a space between words, a mark
   written against the word before it, a pause annotation as typed. */
static inline const char *fx_compact(const char *got)
{
    static char out[8192];
    size_t n = 0;

    out[0] = 0;
    for (const char *p = got; *p != 0;) {
        const char *e = strchr(p, '\n');
        char kind[16], a[160], b[160], c[160], d[160];
        size_t len = e != NULL ? (size_t)(e - p) : strlen(p);
        char line[256];

        if (len >= sizeof line)
            len = sizeof line - 1;
        memcpy(line, p, len);
        line[len] = 0;
        a[0] = b[0] = c[0] = d[0] = 0;
        if (sscanf(line, "%15[a-z]\t%159[^\t]\t%159[^\t]\t%159[^\t]\t%159[^\t]", kind, a, b, c, d) >= 2) {
            if (strcmp(kind, "word") == 0) {
                n += (size_t)snprintf(out + n, sizeof out - n, "%s%s", n != 0 ? " " : "", a);
            } else if (strcmp(kind, "break") == 0 && strcmp(c, "-") != 0 && c[0] != 0) {
                bool pause = c[0] == '`';

                n += (size_t)snprintf(out + n, sizeof out - n, "%s%s", pause && n != 0 ? " " : "", c);
            }
        }
        if (e == NULL)
            break;
        p = e + 1;
    }
    return out;
}


#endif /* CLARUS_T_FRONT_FIX_H */
