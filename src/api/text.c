/*
 * api/text.c -- text on its way in: lengths, well-formed UTF-8, and SSML documents read into
 * annotated text (ssml/ssml.h) with what the reader asks of the engine.
 */
#include <string.h>

#include "api/api_int.h"

#include "ssml/ssml.h"

size_t api_length(const char *text, size_t n)
{
    return n == CLARUS_NUL_TERMINATED ? strlen(text) : n;
}

/* The length of the well-formed UTF-8 sequence at s[0..n) (RFC 3629: no overlong forms, no
   surrogates, nothing above U+10FFFF), or 0. */
static size_t utf8_len(const uint8_t *s, size_t n)
{
    uint8_t b = s[0];
    size_t len;
    uint32_t cp, min;

    if (b < 0x80)
        return 1;
    if (b >= 0xC2 && b <= 0xDF) {
        len = 2; cp = b & 0x1Fu; min = 0x80;
    } else if (b >= 0xE0 && b <= 0xEF) {
        len = 3; cp = b & 0x0Fu; min = 0x800;
    } else if (b >= 0xF0 && b <= 0xF4) {
        len = 4; cp = b & 0x07u; min = 0x10000;
    } else {
        return 0;
    }
    if (n < len)
        return 0;
    for (size_t i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80)
            return 0;
        cp = cp << 6 | (s[i] & 0x3Fu);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
        return 0;
    return len;
}

int api_utf8_clean(const uint8_t *s, size_t n, clarus_buf *out)
{
    static const uint8_t replacement[3] = { 0xEF, 0xBF, 0xBD };
    size_t i = 0, run = 0;

    if (clarus_buf_reserve(out, n + 1) != 0)
        return CLARUS_E_NOMEM;
    while (i < n) {
        size_t len = utf8_len(s + i, n - i);

        if (len != 0) {
            i += len;
            continue;
        }
        if (clarus_buf_append(out, s + run, i - run) != 0 ||
            clarus_buf_append(out, replacement, sizeof replacement) != 0)
            return CLARUS_E_NOMEM;
        /* One replacement for a maximal ill-formed prefix: the lead byte and the continuation
           bytes that follow it. */
        i++;
        while (i < n && (s[i] & 0xC0) == 0x80)
            i++;
        run = i;
    }
    return clarus_buf_append(out, s + run, n - run);
}

/* ---- SSML ------------------------------------------------------------------------------------- */

typedef struct ssml_ctx {
    const api_lang *base;
} ssml_ctx;

static uint8_t env_features(void *ctx, uint32_t language)
{
    const api_lang *l = api_lang_by_id(language);

    (void)ctx;
    return l != NULL ? l->data.inv.facts->ssml_features : 0;
}

/* The longest entry of the language's "table/ipa" that s begins with (ssml/ssml.h). */
static size_t env_ipa(void *ctx, uint32_t language, const uint8_t *s, size_t n,
                      const uint8_t **sym, size_t *symlen)
{
    const api_lang *l = api_lang_by_id(language);
    const clarus_pk_dirent *ent;
    const clarus_pk_table *t;
    size_t best = 0;

    (void)ctx;
    if (l == NULL)
        return 0;
    ent = clarus_pack_find(&l->data.pack, "table/ipa");
    if (ent == NULL || ent->size < sizeof *t)
        return 0;
    t = (const clarus_pk_table *)clarus_pack_data(&l->data.pack, ent);
    if (t->ncol < 2)
        return 0;
    for (uint32_t r = 0; r < t->nrow; r++) {
        size_t klen = 0, vlen = 0;
        const uint8_t *key = clarus_pk_table_cell(t, ent->size, r, 0, &klen);
        const uint8_t *val;

        if (key == NULL || klen == 0 || klen <= best || klen > n || memcmp(key, s, klen) != 0)
            continue;
        val = clarus_pk_table_cell(t, ent->size, r, 1, &vlen);
        if (val == NULL)
            continue;
        best = klen;
        *sym = val;
        *symlen = vlen;
    }
    return best;
}

int api_ssml(const api_lang *language, int preset, int volume, const uint8_t *doc, size_t n,
             clarus_buf *out)
{
    enum { MAX = 64 };
    uint32_t ids[MAX];
    size_t count = api_lang_ids(ids, MAX);  /* xml:lang opens a language only when it is spoken */
    ssml_ctx ctx = { language };
    clarus_ssml_env env;

    memset(&env, 0, sizeof env);
    env.base_language = language->id;
    env.base_voice = preset;
    env.base_volume = volume;
    env.languages = ids;
    env.nlanguages = (int)count;
    env.ctx = &ctx;
    env.features = env_features;
    env.ipa = env_ipa;
    env.lenient = true;
    if (clarus_buf_reserve(out, 1) != 0)
        return CLARUS_E_NOMEM;
    return clarus_ssml_convert(&env, doc, n, out);
}
