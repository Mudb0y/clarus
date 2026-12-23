/*
 * Native English spelling experiment. Only the comparison probe links this.
 * The engine still supplies word parsing, syllabification and clitics.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "clarus.h"
#include "text/lex_int.h"
#include "../../../lang/en/src/word.h"

struct group { uint16_t name, members; };
struct exception { uint16_t key, us, gb; };
struct grapheme { uint16_t key, left, right, us, weak_us, gb, weak_gb; };

#include "spelling_data.h"

typedef struct {
    char text[EN_W_MAX * 2 + 1];  /* at most one stress digit per phone */
    size_t len;
} reading;

static bool append(reading *out, const char *s)
{
    size_t n = strlen(s);
    if (n >= sizeof out->text - out->len)
        return false;
    memcpy(out->text + out->len, s, n + 1);
    out->len += n;
    return true;
}

/* The compiler reverses the context to the left of the brackets. */
static bool context(const char *s, size_t i, const char *pattern, bool left)
{
    while (*pattern) {
        char p = *pattern++;
        if (p == '^') return i == 0;
        if (p == '$') return !s[i];
        if (left && !i) return false;
        char c = left ? s[--i] : s[i++];
        if (!c) return false;
        if (c == p) continue;
        const struct group *g = groups;
        while (g->name && g->name != p) g++;
        if (!g->name || !strchr(pool + g->members, c))
            return false;
    }
    return true;
}

static const struct grapheme *match(const char *s, size_t i)
{
    unsigned letter = (unsigned)(s[i] - 'a');
    if (letter < 26) {
        for (unsigned j = start[letter]; j < start[letter + 1]; j++) {
            const struct grapheme *r = steps + j;
            size_t n = strlen(pool + r->key);
            if (!strncmp(s + i, pool + r->key, n) &&
                context(s, i, pool + r->left, true) &&
                context(s, i + n, pool + r->right, false))
                return r;
        }
    }
    return NULL;
}

static bool stem(const char *s, bool gb, reading *out)
{
    for (const struct exception *p = exceptions; p->key; p++)
        if (!strcmp(pool + p->key, s))
            return append(out, pool + (gb ? p->gb : p->us));

    bool stressed = false;
    for (size_t i = 0; s[i]; ) {
        const struct grapheme *r = match(s, i);
        if (!r) return false;
        const char *full = pool + (gb ? r->gb : r->us);
        const char *weak = pool + (gb ? r->weak_gb : r->weak_us);
        bool vowel = false;
        for (const char *c = full; *c; c++)
            vowel |= en_is_nucleus((uint8_t)*c);
        if (vowel && !append(out, stressed ? "0" : "1"))
            return false;
        if (!append(out, stressed ? weak : full))
            return false;
        stressed |= vowel;
        i += strlen(pool + r->key);
    }
    return stressed;
}

int trial_spell(const uint8_t *letters, size_t n, en_dialect dialect, const clarus_lt_sink *sink)
{
    char word[EN_W_MAX + 1];
    size_t m = 0;
    reading out = {{0}, 0};
    if (!n || n > EN_W_MAX)
        return CLARUS_E_LIMIT;
    for (size_t i = 0; i < n; i++) {
        if (letters[i] == '\'') continue;
        if (letters[i] < 'a' || letters[i] > 'z') return CLARUS_E_LIMIT;
        word[m++] = (char)letters[i];
    }
    word[m] = 0;
    if (!stem(word, dialect == EN_GB, &out))
        return CLARUS_E_LIMIT;
    if (sink->rule)
        sink->rule(sink->ctx, 0, (uint32_t)n, 0);
    return sink->emit(sink->ctx, (const uint8_t *)out.text, out.len);
}
