/*
 * ssml/ssml_value.c -- pure integer parsers for SSML attribute values (breaks, prosody, say-as
 * formats, Roman numerals, voice attributes, and xml:lang tags).
 *
 * Keywords match case-insensitively; `Hz` and `st` are case-sensitive while `ms` and `s` are
 * case-insensitive. Numbers beyond signed 32-bit range saturate cleanly.
 */
#include <stdio.h>
#include <string.h>

#include "ssml/ssml_int.h"

static int32_t clamp32(int64_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : (int32_t)v;
}

/* ---- numbers (A6.13) -------------------------------------------------------------------------- */

bool ssml_number(const uint8_t *s, size_t n, int *sign, int32_t *value, size_t *used)
{
    size_t  i = 0, whole;
    int64_t v = 0;

    *sign = 0;
    if (i < n && (s[i] == '+' || s[i] == '-'))
        *sign = s[i++] == '+' ? 1 : -1;
    whole = i;
    for (; i < n && clarus_is_digit(s[i]); i++)
        v = clamp32(v * 10 + (s[i] - '0'), 0, INT32_MAX);
    whole = i - whole;
    if (i < n && s[i] == '.') {
        size_t j = i + 1;
        while (j < n && clarus_is_digit(s[j]))
            j++;
        if (whole == 0 && j == i + 1)
            return false;               /* a point with digits on neither side */
        if (j > i + 1 && s[i + 1] >= '5')
            v = clamp32(v + 1, 0, INT32_MAX);
        i = j;
    } else if (whole == 0) {
        return false;
    }
    *value = (int32_t)v;
    *used = i;
    return true;
}

/* ---- break (A6.4) ----------------------------------------------------------------------------- */

int32_t ssml_break_ms(const uint8_t *s, size_t n)
{
    static const struct { const char *word; int32_t ms; } words[] = {
        { "none", 0 }, { "x-weak", 1 }, { "x-small", 1 }, { "weak", 250 }, { "small", 250 },
        { "medium", 500 }, { "strong", 1000 }, { "large", 1000 }, { "x-strong", 1500 },
        { "x-large", 1500 }
    };
    size_t  i, used;
    int     sign;
    int32_t v;

    for (i = 0; i < CLARUS_COUNT(words); i++)
        if (ssml_ieq(s, n, words[i].word))
            return words[i].ms;
    if (!ssml_number(s, n, &sign, &v, &used) || sign != 0)
        return -1;
    /* The limit is applied after the unit. */
    if (ssml_ieq(s + used, n - used, "ms"))
        return clamp32(v, 0, 300000);
    if (ssml_ieq(s + used, n - used, "s"))
        return clamp32((int64_t)v * 1000, 0, 300000);
    return -1;
}

/* ---- prosody (A6.12) -------------------------------------------------------------------------- */

static bool unit_is(const uint8_t *s, size_t n, const char *unit)
{
    return strlen(unit) == n && memcmp(s, unit, n) == 0;
}

int ssml_wpm_to_speed(int32_t wpm)
{
    int32_t want = clamp32(wpm, 70, 1297), best_d = INT32_MAX;
    int     v, best = 0;

    /* The interface's own curve from the speed setting to words a minute; the setting whose words
       a minute lie nearest, the lower setting where two are equally near. */
    for (v = 0; v <= 250; v++) {
        int32_t w = (14 * v * v + 1406 * v + 70250 + 500) / 1000;
        int32_t d = w > want ? w - want : want - w;
        if (d < best_d) {
            best_d = d;
            best = v;
        }
    }
    return best;
}

size_t ssml_prosody_ann(int which, const uint8_t *s, size_t n, char *ann)
{
    static const struct { const char *word; const char *pitch; const char *rate; } words[] = {
        { "x-high", "st+12", NULL }, { "high", "st+6", NULL }, { "low", "st-6", NULL },
        { "x-low", "st-12", NULL }, { "medium", "med", "med" }, { "default", "med", "med" },
        { "x-slow", NULL, "%-50" }, { "slow", NULL, "%-25" }, { "fast", NULL, "%+25" },
        { "x-fast", NULL, "%+50" }
    };
    const bool     rate = which == 's';
    const uint8_t *unit;
    size_t  i, used, ulen;
    int     sign, len = 0;
    int32_t v;
    char    sg;

    for (i = 0; i < CLARUS_COUNT(words); i++) {
        const char *tail = rate ? words[i].rate : words[i].pitch;
        if (tail != NULL && ssml_ieq(s, n, words[i].word)) {
            len = snprintf(ann, SSML_ANN_MAX, "`v%c%s", which, tail);
            return (size_t)len;
        }
    }
    if (!ssml_number(s, n, &sign, &v, &used))
        return 0;
    unit = s + used;
    ulen = n - used;
    sg = sign < 0 ? '-' : '+';
    if (unit_is(unit, ulen, "%")) {
        /* A percentage with no sign is an increase. */
        len = snprintf(ann, SSML_ANN_MAX, "`v%c%%%c%ld", which, sg, (long)v);
    } else if (rate) {
        if (ulen != 0)
            return 0;
        if (sign == 0)                  /* a plain number is words a minute */
            len = snprintf(ann, SSML_ANN_MAX, "`vs%d", ssml_wpm_to_speed(v));
        else
            len = snprintf(ann, SSML_ANN_MAX, "`vswpm%c%ld", sg, (long)v);
    } else if (unit_is(unit, ulen, "Hz")) {
        if (sign != 0)
            len = snprintf(ann, SSML_ANN_MAX, "`v%chz%c%ld", which, sg, (long)v);
        else                            /* the baseline has limits; the fluctuation has none */
            len = snprintf(ann, SSML_ANN_MAX, "`v%chz%ld", which,
                           (long)(which == 'b' ? clamp32(v, 40, 422) : v));
    } else if (unit_is(unit, ulen, "st")) {
        if (sign == 0)
            return 0;                   /* semitones are relative: they need their sign */
        len = snprintf(ann, SSML_ANN_MAX, "`v%cst%c%ld", which, sg, (long)v);
    } else {
        return 0;
    }
    return len > 0 && len < SSML_ANN_MAX ? (size_t)len : 0;
}

int ssml_volume(const uint8_t *s, size_t n, int in_force)
{
    static const struct { const char *word; int volume; } words[] = {
        { "silent", 0 }, { "x-soft", 30 }, { "soft", 50 }, { "medium", 80 }, { "loud", 90 },
        { "x-loud", 100 }, { "default", 92 }
    };
    size_t  i, used;
    int     sign;
    int32_t v;
    int64_t c = in_force;

    for (i = 0; i < CLARUS_COUNT(words); i++)
        if (ssml_ieq(s, n, words[i].word))
            return words[i].volume;
    if (!ssml_number(s, n, &sign, &v, &used))
        return -1;
    if (used == n) {
        if (sign == 0)
            return clamp32(v, 0, 100);
        if (sign > 0)
            return c + v > 100 ? 100 : (int)(c + v);
        return c - v < 0 ? 0 : (int)(c - v);
    }
    if (unit_is(s + used, n - used, "%")) {
        int64_t d = clarus_sdiv64(c * v, 100);  /* floor: neither is negative */
        return clamp32(sign < 0 ? c - d : c + d, 0, 100);
    }
    return -1;
}

/* ---- Roman numerals (A6.11) ------------------------------------------------------------------- */

bool ssml_roman(const uint8_t *s, size_t n, int32_t *value)
{
    int64_t total = 0;
    int32_t prev = 0;
    size_t  i;

    for (i = 0; i < n; i++) {
        int32_t v;
        switch (s[i]) {
        case 'I': case 'i': v = 1; break;
        case 'V': case 'v': v = 5; break;
        case 'X': case 'x': v = 10; break;
        case 'L': case 'l': v = 50; break;
        case 'C': case 'c': v = 100; break;
        case 'D': case 'd': v = 500; break;
        case 'M': case 'm': v = 1000; break;
        default: return false;
        }
        /* Each letter adds its value; one worth more than the letter before it adds its value
           less twice that letter's. Left to right, and nothing else is checked. */
        total = clamp32(total + (i > 0 && v > prev ? v - 2 * prev : v), 0, INT32_MAX);
        prev = v;
    }
    *value = (int32_t)total;
    return true;
}

/* ---- xml:lang (A7.1) -------------------------------------------------------------------------- */

static bool is_sep(int c)
{
    return c == '-' || c == '_';
}

uint32_t ssml_lang_of(const uint8_t *s, size_t n)
{
    /* The published language words: the family in the upper half, the dialect in the low byte. */
    static const struct { const char *code; uint32_t word; const char *other; uint32_t other_word; } langs[] = {
        { "EN", 0x00010000u, "GB UK AU CA IE IN IO VG ZA", 0x00010001u },
        { "ES", 0x00020000u, "MX", 0x00020001u },
        { "FR", 0x00030000u, "CA", 0x00030001u },
        { "DE", 0x00040000u, "", 0 },
        { "IT", 0x00050000u, "", 0 },
        { "PT", 0x00070000u, "", 0 },
        { "JA", 0x00080000u, "", 0 },
        { "FI", 0x00090000u, "", 0 },
        { "PL", 0x00110000u, "", 0 }
    };
    char   v[5];
    size_t i;

    /*
     * Language code: 2 letters optionally followed by separator + 1..2 subtag characters. Rejects
     * leading/trailing or repeated separators cleanly.
     */
    if (n < 2 || n > 5 || n == 3)
        return 0;
    for (i = 0; i < n; i++)
        v[i] = (char)(clarus_is_lower(s[i]) ? s[i] - ('a' - 'A') : s[i]);
    if (n > 2 && (!is_sep(v[2]) || is_sep(v[3]) || (n == 5 && is_sep(v[4]))))
        return 0;
    for (i = 0; i < CLARUS_COUNT(langs); i++) {
        const char *o;
        if (memcmp(v, langs[i].code, 2) != 0)
            continue;
        /* The second part matters only where it is one of the listed two-letter codes. */
        if (n == 5)
            for (o = langs[i].other; *o != '\0'; o += o[2] == ' ' ? 3 : 2)
                if (memcmp(v + 3, o, 2) == 0)
                    return langs[i].other_word;
        return langs[i].word;
    }
    return 0;
}

/* ---- voice (A6.15) ---------------------------------------------------------------------------- */

enum { G_NONE, G_MALE, G_FEMALE };

/* The reader's own idea of the eight standard voices, which is not the published one for the
   last two, and is kept because the choice of a voice depends on it (A6.15, A10). */
static int reader_gender(int voice)
{
    switch (voice) {
    case 1: case 3: case 4: case 5: case 7: return G_MALE;
    case 2: case 6: case 8: return G_FEMALE;
    default: return G_NONE;
    }
}

/* Digits only: true, with the value (saturating). The empty string counts, as nought. */
static bool digits_only(const uint8_t *s, size_t n, int32_t *value)
{
    int64_t v = 0;
    size_t  i;
    for (i = 0; i < n; i++) {
        if (!clarus_is_digit(s[i]))
            return false;
        v = clamp32(v * 10 + (s[i] - '0'), 0, INT32_MAX);
    }
    *value = (int32_t)v;
    return true;
}

int ssml_voice_select(int c, const ssml_voice_req *q)
{
    int     g = G_NONE, t = c, from;
    int32_t age, variant;

    /* A name is looked up among the voice names the reader knows, and it knows none. */
    if (q->name != NULL)
        return c;
    if (q->gender != NULL) {
        if (ssml_ieq(q->gender, q->gender_len, "male"))
            g = G_MALE;
        else if (ssml_ieq(q->gender, q->gender_len, "female"))
            g = G_FEMALE;
    }
    if (q->age != NULL) {
        if (!digits_only(q->age, q->age_len, &age))
            return c;                   /* whatever the other attributes say */
        if (g == G_NONE)
            g = reader_gender(c);
        if (age <= 14)
            t = 3;
        else if (age <= 59)
            t = g == G_MALE ? 1 : 2;
        else
            t = g == G_MALE ? 8 : 7;
    } else if (g != G_NONE) {
        switch (c) {
        case 1: case 2: case 4: case 5: case 6: t = g == G_MALE ? 1 : 2; break;
        case 7: case 8: t = g == G_MALE ? 8 : 7; break;
        case 3: t = 3; break;
        default: return c;
        }
    }
    if (q->variant != NULL && digits_only(q->variant, q->variant_len, &variant)) {
        /* The step is taken from the target, but from the voice in force when that is already a
           variant of the target. */
        from = t;
        if (((c == 4 || c == 5) && t == 1) || (c == 6 && t == 2))
            from = c;
        switch (from * 10 + (variant == 1 || variant == 2 ? (int)variant : 0)) {
        case 11: return 4;
        case 12: return 5;
        case 21: return 6;
        case 41: return 1;
        case 42: return 5;
        case 51: return 1;
        case 52: return 4;
        case 61: return 2;
        default: break;                 /* every other combination: no step */
        }
    }
    return t;
}
