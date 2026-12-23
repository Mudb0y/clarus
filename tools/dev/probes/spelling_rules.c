/*
 * Native English spelling experiment. Only the comparison probe links this.
 * The engine still supplies word parsing, syllabification and clitics.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "clarus.h"
#include "text/affix.h"
#include "text/lex_int.h"
#include "../../../lang/en/src/word.h"

struct group { uint16_t name, members; };
struct exception { uint16_t key, us, gb; };
struct grapheme { uint16_t key, left, right, us, weak_us, gb, weak_gb, accent; };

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

static const char *irregular(const char *s, bool gb)
{
    for (const struct exception *p = exceptions; p->key; p++)
        if (!strcmp(pool + p->key, s))
            return pool + (gb ? p->gb : p->us);
    return NULL;
}

static bool vowel(char c)
{
    return c && strchr("aeiouy", c);
}

static bool has_vowel(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (vowel(s[i])) return true;
    return false;
}

/* A single consonant after a short written vowel usually doubles
   before an ending. A single spelling suggests a dropped e instead
   (hoping vs hopping). Also restore the e of charge and dance. */
static bool restore_e(const char *s, size_t m, const en_affix *a)
{
    if (m < 3) return false;
    char c = s[m - 1], prev = s[m - 2];
    if (c == 'r' && a->kind == EN_END_PAST && prev == 'a') return true;
    if (vowel(c) || strchr("wxyr", c))
        return false;
    if (a->kind != EN_END_PAST && strncmp(s + m, "ing", 3) &&
        (strncmp(s + m, "er", 2) || !strchr("aiou", prev)))
        return false;
    if (c == 'c' && prev != c) return true;
    if (c == 'g' && strchr("rd", prev)) return true;
    return vowel(prev) && !vowel(s[m - 3]);
}

/* Try the engine's endings in author order. Protect digraphs such as
   ee in seed and short words without a pronounceable stem. */
static const en_affix *ending(char *s)
{
    size_t n = strlen(s);
    for (unsigned j = en_clitic_count; j < en_ending_count; j++) {
        const en_affix *a = en_endings + j;
        if (n < a->length + a->min_stem) continue;
        size_t m = n - a->length;
        const char *end = s + m;
        if (memcmp(end, en_affix_data + a->offset, a->length) ||
            !has_vowel(s, m))
            continue;

        char last = s[m - 1];
        /* Leave a terminal vowel next to -tion visible to the
           long vowel patterns in short stems (station, motion). */
        if ((last == 'a' || last == 'o') && !strcmp(end, "tion"))
            continue;
        if (last == 'e' && !has_vowel(s, m - 1))
            continue;
        if (a->kind == EN_END_PLURAL && a->length == 1 &&
            (strchr("sui", last) || n < 4))
            continue;
        if (*end == 'e' && strchr("aeou", last) &&
            (a->kind != EN_END_PAST || last != 'e'))
            continue;

        /* Restore y after a consonant, and keep the silent e of a
           plural unless it belongs to a sibilant ending. */
        bool inflect = a->kind == EN_END_PLURAL || a->kind == EN_END_PAST;
        if (last == 'i' && m > 2 && !vowel(s[m - 2]) &&
            (inflect || !strcmp(end, "ly") || !strcmp(end, "ness"))) {
            s[m - 1] = 'y';
        } else if (a->kind == EN_END_PAST && last == 'e') {
            m++;
        } else if (a->kind == EN_END_PLURAL && a->length == 2) {
            if (!strchr("sxz", last) && !(last == 'h' && m >= 2 && strchr("sc", s[m - 2])))
                m++;
        } else if (restore_e(s, m, a)) {
            s[m++] = 'e';
        }
        s[m] = 0;
        return a;
    }
    return NULL;
}

/* Inflect the last sound, irrespective of how many letters produced it. */
static bool inflect(reading *out, const en_affix *a, bool gb, char final)
{
    char c = out->text[out->len - 1];
    if (a->kind == EN_END_PLURAL) {
        if (strchr("szSZCJ", c)) return append(out, "0Xz");
        return append(out, strchr("ptkfT", c) ? "s" : "z");
    }
    if (a->kind == EN_END_PAST) {
        if (c == 't' || c == 'd') return append(out, "0Xd");
        return append(out, strchr("pkfTsSC", c) ? "t" : "d");
    }
    const char *base = en_affix_data + a->offset;
    const char *us = base + a->length;
    const char *sound = gb && a->gb ? base + a->gb : us;
    /* Restore front-vowel context across the stem boundary. */
    if (final == 'g' && c == 'g' && *base == 'i' && a->mode == EN_END_PRE)
        out->text[out->len - 1] = 'J';
    if (final == 'c' && c == 'k' && *base == 'i' && a->mode == EN_END_PRE) {
        if (!strncmp(base, "ian", 3) || !strncmp(base, "ial", 3)) {
            out->text[out->len - 1] = 'S';
            sound = base[2] == 'n' ? "0xn" : "0xl";
        } else if (!strncmp(base, "ity", 3)) {
            out->text[out->len - 1] = 's';
        }
    }
    /* Restore citation forms before the normal word rules raise
       unstressed vowels in -ing and closed coronal syllables. */
    size_t from = out->len;
    if (!append(out, sound)) return false;
    for (size_t j = from; j < out->len; j++) {
        char *p = out->text + j;
        if (*p == 'I' && p[1] == 'G') *p = 'X';
        else if (*p == 'X' && (p[1] == 'n' || (p[1] == 's' && !p[2]))) *p = 'x';
        else if (gb && *p == 'R' && j > from && p[-1] == '0') *p = 'x';
    }
    return true;
}

static bool has_nucleus(const char *sound)
{
    while (*sound)
        if (en_is_nucleus((uint8_t)*sound++)) return true;
    return false;
}

/* Locate vowels before choosing strong and reduced readings. Move
   primary stress to the last stem vowel for a pre-stressed suffix,
   leaving a secondary at the start if a weak vowel separates them. */
static bool stem(const char *s, bool gb, unsigned mode, reading *out)
{
    uint16_t code[EN_W_MAX];
    unsigned count = 0, first = EN_W_MAX, next = EN_W_MAX, last = 0, vowels = 0;
    const char *known = irregular(s, gb);
    if (known) return append(out, known);

    for (size_t i = 0; s[i]; ) {
        const struct grapheme *r = match(s, i);
        if (!r) return false;
        if (has_nucleus(pool + r->us)) {
            if (vowels == 0) first = count;
            if (vowels == 1) next = count;
            vowels++;
            last = count;
        }
        code[count++] = (uint16_t)(r - steps);
        i += strlen(pool + r->key);
    }
    if (!vowels) return false;
    unsigned initial = steps[code[first]].accent;
    unsigned ending = steps[code[last]].accent;
    bool prefix = vowels > 1 && (initial == ACCENT_WEAK || initial == ACCENT_SECONDARY);
    bool final = mode == EN_END_PRE || (mode == EN_END_HEAVY && count - last > 2) ||
                 ending == ACCENT_TONIC;
    unsigned primary = final ? last : prefix ? next : first;
    for (unsigned i = 0; i < count; i++) {
        const struct grapheme *r = steps + code[i];
        bool main = i == primary && mode != EN_END_DEMOTE;
        bool secondary = i == first && (prefix ? initial == ACCENT_SECONDARY :
                         mode == EN_END_DEMOTE || (final && vowels > 2));
        if (i == last && i != primary && ending == ACCENT_COMPOUND)
            secondary = true;
        if (main && !append(out, "1")) return false;
        if (secondary && !append(out, "2")) return false;
        unsigned full = gb ? r->gb : r->us;
        unsigned weak = gb ? r->weak_gb : r->weak_us;
        if (!append(out, pool + (main || secondary ? full : weak)))
            return false;
    }
    return true;
}

static bool pronounce(char *word, bool gb, reading *out)
{
    const en_affix *ends[2];
    unsigned mode = EN_END_KEEP, count = 0;
    while (count < 2 && !irregular(word, gb)) {
        const en_affix *a = ending(word);
        if (!a) break;
        ends[count++] = a;
        if (a->mode != EN_END_KEEP) {
            mode = a->mode;
            break;
        }
    }
    if (!stem(word, gb, mode, out)) return false;
    char final = word[strlen(word) - 1];
    while (count) {
        const en_affix *a = ends[--count];
        if (!inflect(out, a, gb, final)) return false;
        final = en_affix_data[a->offset + a->length - 1];
    }
    return true;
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
    if (!pronounce(word, dialect == EN_GB, &out))
        return CLARUS_E_LIMIT;
    if (sink->rule)
        sink->rule(sink->ctx, 0, (uint32_t)n, 0);
    return sink->emit(sink->ctx, (const uint8_t *)out.text, out.len);
}
