/*
 * lang/fi/src/num.c -- Finnish number and formatted-token expansion.
 *
 * Vocabulary comes from Unicode CLDR spell-out rules (table/num, nominative and ten cases),
 * evaluated with soft-hyphen compound joining and space word boundaries.
 *
 * Handles cardinals (<= 15 digits; longer or leading-zero strings read digit by digit), ordinals,
 * decimals with comma or point, dot thousands grouping, colon-separated case suffixes (`3:ssa`),
 * d.m.yyyy dates, h:mm times, percentages, and currency/symbol signs. Cardinals and ordinals
 * inflect for the inferred case of a following word (except four-digit numbers 1000..2499).
 */
#include <stdio.h>
#include <string.h>

#include "base/scratch.h"
#include "fi.h"
#include "lang/langdata.h"
#include "pack/schema.h"

enum { NB_MAX = 1024, JOIN = 0xAD };

typedef struct nb {
    uint8_t s[NB_MAX];
    size_t  n;
} nb;

static void put(nb *o, uint8_t c)
{
    if (o->n < NB_MAX - 1)
        o->s[o->n++] = c;
}

/* ---- the rule sets ------------------------------------------------------------------------------- */

static const uint8_t *ruleset(const clarus_langdata *d, const uint8_t *name, size_t nlen, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = fi_table(d, "rbnf", &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, name, nlen)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

typedef struct rule {
    uint64_t       base;
    const uint8_t *text;
    size_t         len;
} rule;

/* The rule of the set for n: the last whose base is not above n. */
static bool pick(const uint8_t *set, size_t len, uint64_t n, rule *r)
{
    size_t i = 0;
    bool found = false;

    while (i < len) {
        size_t e = i;
        uint64_t b = 0;
        size_t k = i;

        while (e < len && set[e] != '\n')
            e++;
        while (k < e && set[k] >= '0' && set[k] <= '9')
            b = b * 10 + (uint64_t)(set[k++] - '0');
        if (k < e && set[k] == ':' && k > i && b <= n) {
            r->base = b;
            r->text = set + k + 1 + (k + 1 < e && set[k + 1] == ' ' ? 1 : 0);
            r->len = e - (size_t)(r->text - set);
            found = true;
        }
        i = e + 1;
    }
    return found;
}

static int spell(const clarus_langdata *d, const uint8_t *name, size_t nlen, uint64_t n, nb *o, int depth);

/* The name between the percent signs of `<%%name<`, `>%name>` and `=%name=`: the set without its `spellout-`. */
static void set_name(const uint8_t *p, size_t len, const uint8_t **name, size_t *nlen)
{
    while (len > 0 && *p == '%') {
        p++;
        len--;
    }
    if (len > 9 && memcmp(p, "spellout-", 9) == 0) {
        p += 9;
        len -= 9;
    }
    *name = p;
    *nlen = len;
}

/* Evaluates a CLDR spell-out rule set, optionally separating words after thousands and before
   `tuhatta` when the quotient is a multiple of ten (other than 10, 110, ...). */
static int spell(const clarus_langdata *d, const uint8_t *name, size_t nlen, uint64_t n, nb *o, int depth)
{
    size_t slen;
    const uint8_t *set = ruleset(d, name, nlen, &slen);
    rule r = { 0, NULL, 0 };
    uint64_t div = 1, q, rem;
    size_t i;
    bool opt = false, skip = false;
    bool thousands;

    if (set == NULL || depth > 8 || !pick(set, slen, n, &r))
        return CLARUS_E_DATA;
    while (div * 10 <= r.base)
        div *= 10;
    q = clarus_udiv64(n, div);
    rem = clarus_umod64(n, div);
    thousands = r.base >= 1000 && r.base < 1000000;
    for (i = 0; i < r.len; i++) {
        uint8_t c = r.text[i];

        if (c == '[') {
            opt = true;
            skip = rem == 0;
            continue;
        }
        if (c == ']') {
            opt = false;
            skip = false;
            continue;
        }
        if (skip)
            continue;
        if ((c == '<' || c == '>') && i + 1 < r.len) {
            uint64_t v = c == '<' ? q : rem;
            const uint8_t *nm = name;
            size_t nl = nlen;

            if (r.text[i + 1] == c) {
                i++;
            } else if (r.text[i + 1] == '%') {
                size_t e = i + 1;

                while (e < r.len && r.text[e] != c)
                    e++;
                set_name(r.text + i + 1, e - i - 1, &nm, &nl);
                i = e;
            }
            if (c == '>' && thousands && opt && fi_conv(4) && o->n > 0 && o->s[o->n - 1] == JOIN)
                o->s[o->n - 1] = ' ';       /* what follows the thousands is a word of its own */
            else if (o->n > 0 && o->s[o->n - 1] >= 'a')
                put(o, JOIN);               /* a part of the number's word begins here */
            {
                int rc = spell(d, nm, nl, v, o, depth + 1);

                if (rc != 0)
                    return rc;
            }
            if (i + 1 < r.len && (uint8_t)r.text[i + 1] >= 'a' && o->n > 0 && o->s[o->n - 1] >= 'a')
                put(o, JOIN);               /* and where the next literal part does */
            continue;
        }
        if (c == '=' && i + 1 < r.len) {
            size_t e = i + 1;
            const uint8_t *nm;
            size_t nl;
            int rc;

            while (e < r.len && r.text[e] != '=')
                e++;
            set_name(r.text + i + 1, e - i - 1, &nm, &nl);
            rc = spell(d, nm, nl, n, o, depth + 1);
            if (rc != 0)
                return rc;
            i = e;
            continue;
        }
        if (c == JOIN && fi_conv(5) && thousands && r.base >= 2000 && q % 10 == 0 && q % 100 != 10 && q != 0 &&
            i > 0 && r.text[i - 1] == '<')
            c = ' ';                        /* tuhatta stands apart from a quotient of tens or hundreds */
        put(o, c);
    }
    return 0;
}

/* ---- saying a spelled number --------------------------------------------------------------------- */

/* ---- the words of one numeric expression ---------------------------------------------------------- */

/* Multi-word numeric expression boundaries: the first word keeps standard accent, intermediate
   words deaccent, and the last word takes nuclear accent. */
static void ex_begin(clarus_front *fe)
{
    fi_unit *u = fi_unit_of(fe);

    if (u != NULL) {
        u->ex_first = u->ex_last = -1;
        u->skip = 0;
        u->ncons = 0;
    }
}

static void ex_note(clarus_front *fe, int word, unsigned flags)
{
    fi_unit *u = fi_unit_of(fe);

    fi_note(fe, word, FI_WF_NUMBER | flags);
    if (u != NULL) {
        if (u->ex_first < 0)
            u->ex_first = (int16_t)word;
        u->ex_last = (int16_t)word;
    }
}

static void ex_end(clarus_front *fe)
{
    fi_unit *u = fi_unit_of(fe);

    if (u != NULL && u->ex_first >= 0) {
        fi_note(fe, u->ex_first, FI_WF_NUM_FIRST);
        fi_note(fe, u->ex_last, FI_WF_NUM_LAST);
    }
}

/* A break in the middle of the expression makes two phrases: each is a number of its own to the accent. */
static void ex_cut(clarus_front *fe)
{
    fi_unit *u = fi_unit_of(fe);

    ex_end(fe);
    if (u != NULL)
        u->ex_first = u->ex_last = -1;
}

/* The words of the spelled text, emitted one by one and noted as the words of one number. w is room for
   one word, NB_MAX letters, on the scratch stack. */
static int say_text_with(clarus_front *fe, const nb *o, uint8_t *w)
{
    size_t i = 0;
    int rc = 0;

    while (i < o->n && rc >= 0) {
        size_t j = i;
        size_t m = 0;
        uint64_t mask = 0;

        while (j < o->n && o->s[j] != ' ') {
            if (o->s[j] != JOIN)
                w[m++] = o->s[j];
            else if (m > 0 && m < 64)
                mask |= (uint64_t)1 << m;       /* the seam of two parts of the number's word */
            j++;
        }
        if (m > 0) {
            rc = clarus_front_emit_word(fe, w, m, CLARUS_EW_NO_ROOT);
            if (rc >= 0) {
                fi_note_bounds(fe, rc, mask & ~((uint64_t)1 << (m < 64 ? m : 63)));
                ex_note(fe, rc, 0);
            }
        }
        i = j + 1;
    }
    return rc < 0 ? rc : 0;
}

static int say_text(clarus_front *fe, const nb *o)
{
    size_t mark = clarus_scratch_mark();
    uint8_t *w = CLARUS_SCRATCH_NEW(uint8_t, NB_MAX);
    int rc = w != NULL ? say_text_with(fe, o, w) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* The spelled text (an nb) is on the scratch stack (base/scratch.h). */
static int say_set(clarus_front *fe, const char *set, uint64_t n)
{
    size_t mark = clarus_scratch_mark();
    nb *o = CLARUS_SCRATCH_NEW(nb, 1);
    int rc = CLARUS_E_NOMEM;

    if (o != NULL) {
        o->n = 0;
        rc = spell(clarus_front_data(fe), (const uint8_t *)set, strlen(set), n, o, 0);
        if (rc == 0)
            rc = say_text(fe, o);
    }
    clarus_scratch_release(mark);
    return rc;
}

static int say_word(clarus_front *fe, const char *w, unsigned note)
{
    int rc = clarus_front_emit_word(fe, (const uint8_t *)w, strlen(w), CLARUS_EW_NO_ROOT);

    if (rc >= 0)
        ex_note(fe, rc, note);
    return rc < 0 ? rc : 0;
}

/* A name from the table of units: key like `percent:one:nominative`. */
static const uint8_t *unit_word(const clarus_langdata *d, const char *key, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = fi_table(d, "unit", &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, key, strlen(key))) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

/* Says the word of the table of units under `key` (CLDR 49's words: text-num-unit.tsv), as a word of the
   number. */
static int say_word(clarus_front *fe, const char *w, unsigned note);
static int say_char_name(clarus_front *fe, uint8_t ch);

static int say_unit(clarus_front *fe, const char *key)
{
    size_t n = 0;
    const uint8_t *w = unit_word(clarus_front_data(fe), key, &n);
    char buf[48];

    if (w == NULL || n == 0 || n >= sizeof buf)
        return CLARUS_E_DATA;
    memcpy(buf, w, n);
    buf[n] = 0;
    return say_word(fe, buf, 0);
}

/* ---- the case of a number, from the word after it --------------------------------------------------- */

/* Infers grammatical case from a word's final letters (Karlsson 2018): inessive, elative,
   adessive, ablative, allative, translative, essive; final -n gives genitive (or illative after a
   doubled vowel); for ordinals, final -a/-ä after vowel/j/t gives partitive. */
static const char *case_of(const clarus_langdata *d, const uint8_t *s, size_t n, bool ordinal)
{
    uint8_t w[40];
    size_t m = 0, k = 0;
    static const struct { const char *end; const char *suffix; } ends[] = {
        { "ssa", "inessive" }, { "ss" "\344", "inessive" }, { "sta", "elative" }, { "st" "\344", "elative" },
        { "lla", "adessive" }, { "ll" "\344", "adessive" }, { "lta", "ablative" }, { "lt" "\344", "ablative" },
        { "lle", "allative" }, { "ksi", "translative" }, { "na", "essive" }, { "n" "\344", "essive" }
    };

    while (k < n && !fi_is_letter(d, s[k]) && (s[k] == '(' || s[k] == '"' || s[k] == '\'' ||
                                                  s[k] == FI_B_LDQUO || s[k] == FI_B_LAQUO))
        k++;
    for (; k < n && (fi_is_letter(d, s[k]) || s[k] == ':') && m < sizeof w; k++)
        if (s[k] != ':')                        /* kg:sta ends as the letters after the colon do */
            w[m++] = fi_lower(d, s[k]);
    if (m < 3)
        return NULL;
    for (unsigned i = 0; i < sizeof ends / sizeof ends[0]; i++) {
        size_t e = strlen(ends[i].end);

        if (m > e && memcmp(w + m - e, ends[i].end, e) == 0)
            return ends[i].suffix;
    }
    if (w[m - 1] == 'n') {
        uint8_t v = w[m - 2];
        bool vowel = strchr("aeiouy", v) != NULL || v == 0xE4 || v == 0xF6;

        if (vowel && m > 3 && w[m - 3] == v)
            return "illative";                      /* -aan, -een, -iin, ... */
        return "genitive";
    }
    if (ordinal && (w[m - 1] == 'a' || w[m - 1] == 0xE4)) {
        uint8_t v = w[m - 2];

        if (strchr("aeiouyj", v) != NULL || v == 't' || v == 0xE4 || v == 0xF6)
            return "partitive";
    }
    return NULL;
}

/* The case a bare ending names (what follows the colon in `3:ssa`), or NULL if it is no case ending. The
   endings are the case endings of the singular as the grammar lists them (Karlsson 2018, the cases of the
   noun): the inessive, elative, adessive, ablative, allative, translative and essive in both harmonies, the
   genitive n, the illative as a long vowel or h and a vowel with n, the partitive a, ta and tta in both
   harmonies, and the partitive of the plural, ia. *ordinal is always false: no ending makes the number
   an ordinal by itself. */
static const char *ending_case_o(const clarus_langdata *d, const uint8_t *s, size_t n, bool *ordinal)
{
    static const struct { const char *end, *cs; } list[] = {
        { "ssa", "inessive" }, { "ss" "\344", "inessive" }, { "sta", "elative" }, { "st" "\344", "elative" },
        { "lla", "adessive" }, { "ll" "\344", "adessive" }, { "lta", "ablative" }, { "lt" "\344", "ablative" },
        { "lle", "allative" }, { "ksi", "translative" }, { "na", "essive" }, { "n" "\344", "essive" },
        { "n", "genitive" },
        { "aan", "illative" }, { "een", "illative" }, { "iin", "illative" }, { "oon", "illative" },
        { "uun", "illative" }, { "yyn", "illative" }, { "\xE4\xE4n", "illative" }, { "\xF6\xF6n", "illative" },
        { "han", "illative" }, { "hen", "illative" }, { "hin", "illative" }, { "hon", "illative" },
        { "hun", "illative" }, { "hyn", "illative" }, { "h" "\344n", "illative" }, { "h" "\366n", "illative" },
        { "a", "partitive" }, { "\xE4", "partitive" }, { "ta", "partitive" }, { "t" "\344", "partitive" },
        { "tta", "partitive" }, { "tt" "\344", "partitive" }, { "ia", "partitive" }, { "i" "\344", "partitive" }
    };
    uint8_t w[8];

    *ordinal = false;
    if (n == 0 || n > sizeof w)
        return NULL;
    for (size_t i = 0; i < n; i++)
        w[i] = fi_lower(d, s[i]);
    for (unsigned i = 0; i < sizeof list / sizeof list[0]; i++)
        if (strlen(list[i].end) == n && memcmp(list[i].end, w, n) == 0)
            return list[i].cs;
    return NULL;
}

bool fi_case_ending(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    bool o;

    return ending_case_o(d, s, n, &o) != NULL;
}

static const char *ending_case(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    bool o;
    const char *c = ending_case_o(d, s, n, &o);

    return o ? NULL : c;
}

static void next_word(clarus_front *fe, const uint8_t **s, size_t *n)
{
    fi_unit *u = fi_unit_of(fe);

    *s = NULL;
    *n = 0;
    if (u != NULL && u->after != NULL && u->after_n > 0)
        return;                                 /* the word a hyphen joins to a number gives it no case (90-luvun) */
    if (u != NULL && u->skip > 0) {
        clarus_tok t;

        if (clarus_front_peek(fe, 1 + u->skip, &t) == 1) {
            *s = t.s;
            *n = t.len;
        }
        return;
    }
    (void)clarus_front_next_token(fe, s, n);
}

/* The name of the set for the cardinal or the ordinal in the case of the word after the number. */
static void set_for(clarus_front *fe, bool ordinal, bool year, char out[40])
{
    const uint8_t *s;
    size_t n;
    const char *cs = NULL;

    if (!year) {
        next_word(fe, &s, &n);
        if (s != NULL)
            cs = case_of(clarus_front_data(fe), s, n, ordinal);
    }
    snprintf(out, 40, "%s%s%s", ordinal ? "ordinal" : "cardinal", cs != NULL ? "-" : "", cs != NULL ? cs : "");
}


/* ---- parsing ------------------------------------------------------------------------------------ */

static bool all_digits(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    if (n == 0)
        return false;
    for (size_t i = 0; i < n; i++)
        if (!fi_is_digit(d, s[i]))
            return false;
    return true;
}

static uint64_t value_of(const uint8_t *s, size_t n)
{
    uint64_t v = 0;

    for (size_t i = 0; i < n; i++)
        v = v * 10 + (uint64_t)(s[i] - '0');
    return v;
}

/* The set `base` of a case: "cardinal" and "genitive" make "cardinal-genitive"; a NULL or empty case is the base. */
static void set_name_of(char out[40], const char *base, const char *cs)
{
    snprintf(out, 40, "%s%s%s", base, cs != NULL && *cs != 0 ? "-" : "", cs != NULL ? cs : "");
}

/* The case a set's name ends in, "" for none (the other way round from set_name_of). */
static const char *case_in(const char *set)
{
    const char *h = strchr(set, '-');

    return h != NULL ? h + 1 : "";
}

static int say_digits(clarus_front *fe, const uint8_t *s, size_t n, const char *cs)
{
    char set[40];

    set_name_of(set, "cardinal", cs);
    for (size_t i = 0; i < n; i++) {
        int rc = say_set(fe, set, (uint64_t)(s[i] - '0'));

        if (rc != 0)
            return rc;
    }
    return 0;
}

/* A whole number written as digits, in the set `set`: as a number, or digit by digit when it has a leading
   nought or more than fifteen digits. */
static int say_whole_in(clarus_front *fe, const uint8_t *s, size_t n, const char *set)
{
    if ((n > 1 && s[0] == '0') || n > 15)
        return say_digits(fe, s, n, case_in(set));
    return say_set(fe, set, value_of(s, n));
}

/* The set of a number, `base` in the case of the next word unless it is a year of four digits. */
static void set_of(clarus_front *fe, const uint8_t *s, size_t n, bool ordinal, char out[40])
{
    bool year = n == 4 && s[0] >= '1' && s[0] <= '2' && (s[0] == '1' || s[1] <= '4') && !ordinal;

    set_for(fe, ordinal, year, out);
}

static int say_sign(clarus_front *fe, uint8_t sign)
{
    /* the minus is the word CLDR's cardinal rule set puts before a negative number, the plus the sign's
       CLDR name */
    return sign == 0 ? 0 : sign == '-' ? say_unit(fe, "minus:one:nominative") : say_char_name(fe, '+');
}

/* The digits after a decimal mark: one or two digits are a number, three or more digit by digit after a
   comma; after a point one, two or at least four are a number (a leading nought gives the digits one by
   one) and a comma's two digits with a nought first lose it. */
static int say_fraction(clarus_front *fe, const uint8_t *f, size_t n, bool point, bool int_zero, const char *cs)
{
    char set[40];
    bool number;

    set_name_of(set, "cardinal", cs);
    if (point)
        number = f[0] != '0' && (n <= 2 || n >= 4 || int_zero) && n <= 15;
    else
        number = int_zero ? f[0] != '0' && n <= 15 : n <= 2;
    if (number)
        return say_set(fe, set, value_of(f, n));
    return say_digits(fe, f, n, cs);
}

static int say_decimal(clarus_front *fe, const uint8_t *ip, size_t in, const uint8_t *fp, size_t fn, bool point,
                       const char *cs)
{
    char set[40];
    bool zero = ip[0] == '0';
    int rc;

    if (zero && !point) {                       /* the comma after a nought is a break, not a mark */
        rc = in == 1 ? say_set(fe, "cardinal", 0) : say_digits(fe, ip, in, "");
        if (rc != 0)
            return rc;
        ex_cut(fe);
        if (clarus_front_emit_break_text(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, ",", ",") < 0)
            return CLARUS_E_NOMEM;
        return say_fraction(fe, fp, fn, false, true, cs);
    }
    set_name_of(set, "cardinal", point ? "" : cs);
    /* the comma is the word of CLDR's rule for a decimal number, the point the CLDR name of the full stop */
    if ((rc = say_whole_in(fe, ip, in, set)) != 0 ||
        (rc = point ? say_char_name(fe, '.') : say_unit(fe, "decimal:one:nominative")) != 0)
        return rc;
    return say_fraction(fe, fp, fn, point, in == 1 && zero, cs);
}

/* The next token after the expression (offset tokens beyond the first it has taken in), or NULL. */
static bool next_tok(clarus_front *fe, unsigned beyond, clarus_tok *t)
{
    return clarus_front_peek(fe, (int)(beyond + 1), t) == 1;
}

/* Takes in the tokens it has read: the last one's marks are the reader's to write. */
static int take_in(clarus_front *fe, unsigned n)
{
    fi_unit *u = fi_unit_of(fe);
    clarus_tok last;

    if (n == 0 || u == NULL)
        return 0;
    if (clarus_front_peek(fe, (int)n, &last) != 1)
        return CLARUS_E_INTERNAL;
    if (clarus_front_consume(fe, n) != 0)
        return CLARUS_E_INTERNAL;
    u->ncons = (uint8_t)n;
    u->last = last;
    return 0;
}

/* ---- what follows a number: a sign for percent, degrees or euro ------------------------------------ */

static int say_name_words(clarus_front *fe, const char *nm);

typedef enum { FOL_NONE = 0, FOL_PCT, FOL_DEG, FOL_EURO, FOL_SECT, FOL_UNIT } fol_kind;

typedef struct follow {
    fol_kind       kind;
    const char    *cs;                  /* the case of the ending after a colon, "" for none        */
    const uint8_t *ending;              /* the ending as written                                    */
    size_t         ending_n;
    const uint8_t *letters;             /* the letters after a degree sign                          */
    size_t         letters_n;
    const uint8_t *one, *other;         /* the names of a unit for the number one and for another   */
    size_t         one_n, other_n;
} follow;

/* Is the text a sign that a number is followed by: the percent sign, the degree sign (with the letters
   joined to it) or the euro sign, alone or with a colon and a case ending? */
static follow follow_of(const clarus_langdata *d, const uint8_t *s, size_t n, bool dict)
{
    follow f;
    size_t i = 1;

    memset(&f, 0, sizeof f);
    f.cs = "";
    if (n == 0)
        return f;
    if (dict && fi_is_letter(d, s[0])) {                /* an abbreviation of a unit, with the dictionary on */
        size_t size, k = 0;
        const clarus_pk_table *t = fi_table(d, "abbr-unit", &size);
        int row;

        while (k < n && s[k] != ':')
            k++;
        if (t == NULL || (row = clarus_pk_table_find(t, size, s, k)) < 0)
            return f;
        f.one = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &f.one_n);
        f.other = clarus_pk_table_cell(t, size, (uint32_t)row, 2, &f.other_n);
        if (f.one == NULL || f.other == NULL)
            return f;
        f.kind = FOL_UNIT;
        if (k < n) {
            const char *c;

            if (k + 1 >= n || (c = ending_case(d, s + k + 1, n - k - 1)) == NULL) {
                f.kind = FOL_NONE;
                return f;
            }
            f.cs = c;
            f.ending = s + k + 1;
            f.ending_n = n - k - 1;
        }
        return f;
    }
    if (s[0] == '%')
        f.kind = FOL_PCT;
    else if (s[0] == 0xB0)
        f.kind = FOL_DEG;
    else if (s[0] == 0x80)
        f.kind = FOL_EURO;
    else if (s[0] == 0xA7) {
        f.kind = FOL_SECT;
        while (i < n && s[i] == 0xA7)
            i++;
    } else
        return f;
    if (f.kind == FOL_DEG) {
        f.letters = s + 1;
        while (i < n && fi_is_letter(d, s[i]))
            i++;
        f.letters_n = i - 1;
    }
    if (i < n) {
        const char *c;

        if (s[i] != ':' || i + 1 >= n || (c = ending_case(d, s + i + 1, n - i - 1)) == NULL || (f.kind == FOL_DEG && f.letters_n == 0)) {
            f.kind = FOL_NONE;
            return f;
        }
        f.cs = c;
        f.ending = s + i + 1;
        f.ending_n = n - i - 1;
    }
    return f;
}

/* The word for the sign after a number that is exactly one, or after another number. */
static int say_follow(clarus_front *fe, const follow *f, bool one)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t wl = 0;
    const uint8_t *w = NULL;
    uint8_t buf[40];
    int rc;

    if (f->kind == FOL_PCT && f->ending_n > 0) {
        /* CLDR's form of the case where it gives one; else the stem (CLDR's genitive less its n: Karlsson
           2018, the stem of a noun) and the ending as written */
        char key[48];
        size_t m = 0;
        const uint8_t *g;

        snprintf(key, sizeof key, "percent:one:%s", f->cs);
        if ((w = unit_word(d, key, &wl)) == NULL && (g = unit_word(d, "percent:one:genitive", &m)) != NULL &&
            m > 1 && m < 30) {
            memcpy(buf, g, m - 1);
            m--;
            for (size_t i = 0; i < f->ending_n && m < sizeof buf; i++)
                buf[m++] = fi_lower(d, f->ending[i]);
            w = buf;
            wl = m;
        }
    } else if (f->kind == FOL_SECT) {
        /* the section sign by its CLDR name, in the nominative */
        return say_char_name(fe, 0xA7);
    } else if (f->kind == FOL_UNIT) {
        size_t m;

        if (f->ending_n > 0) {          /* the ending as written, on the name for one */
            m = f->one_n < 30 ? f->one_n : 30;
            memcpy(buf, f->one, m);
            for (size_t i = 0; i < f->ending_n && m < sizeof buf; i++)
                buf[m++] = fi_lower(d, f->ending[i]);
            w = buf;
            wl = m;
        } else if (one) {
            w = f->one;
            wl = f->one_n;
        } else {
            w = f->other;
            wl = f->other_n;
        }
    } else if (f->kind == FOL_PCT) {
        w = unit_word(d, one ? "percent:one:nominative" : "percent:other:partitive", &wl);
    } else if (f->kind == FOL_EURO) {
        w = unit_word(d, one ? "euro:one:nominative" : "euro:other:nominative", &wl);
    } else if (f->kind == FOL_DEG) {
        w = unit_word(d, one ? "degree:one:nominative" : "degree:other:nominative", &wl);
    }
    if (w == NULL)
        return 0;
    rc = clarus_front_emit_word(fe, w, wl, CLARUS_EW_NO_ROOT);
    if (rc < 0)
        return rc;
    ex_note(fe, rc, 0);
    for (size_t i = 0; i < f->letters_n; i++) {
        char nm[4];
        const char *name;

        nm[0] = (char)fi_lower(d, f->letters[i]);
        nm[1] = 0;
        name = nm[0] >= 'a' && nm[0] <= 'z' ? fi_letter_name((uint8_t)nm[0]) : NULL;
        if (name == NULL)
            continue;
        if (i + 1 == f->letters_n && f->ending_n > 0) {      /* the ending is the last name's */
            char tail[40];
            size_t m = strlen(name);

            memcpy(tail, name, m < 24 ? m : 24);
            m = m < 24 ? m : 24;
            for (size_t q = 0; q < f->ending_n && m < sizeof tail - 1; q++)
                tail[m++] = (char)fi_lower(d, f->ending[q]);
            tail[m] = 0;
            rc = say_name_words(fe, tail);
        } else {
            rc = say_name_words(fe, name);
        }
        if (rc != 0)
            return rc;
    }
    return 0;
}

/* The words of a character's name, as words of the expression being read. */
static int say_char_name(clarus_front *fe, uint8_t ch)
{
    size_t n, i = 0;
    const uint8_t *nm = fi_sym_name(clarus_front_data(fe), ch, &n);

    while (nm != NULL && i < n) {
        size_t j = i;
        int rc;

        while (j < n && nm[j] != ' ')
            j++;
        if (j > i) {
            rc = clarus_front_emit_word(fe, nm + i, j - i, CLARUS_EW_NO_ROOT);
            if (rc < 0)
                return rc;
            ex_note(fe, rc, 0);
        }
        i = j + 1;
    }
    return 0;
}

/* The words of a name given as text, as words of the expression being read. */
static int say_name_words(clarus_front *fe, const char *nm)
{
    size_t n = strlen(nm), i = 0;

    while (i < n) {
        size_t j = i;
        int rc;

        while (j < n && nm[j] != ' ')
            j++;
        if (j > i) {
            rc = clarus_front_emit_word(fe, (const uint8_t *)nm + i, j - i, CLARUS_EW_NO_ROOT);
            if (rc < 0)
                return rc;
            ex_note(fe, rc, 0);
        }
        i = j + 1;
    }
    return 0;
}

/* The cents of an amount of euros: the cent sign's CLDR name (text-sym.tsv), after a number other than one in
   the partitive, which Karlsson 2018 (the partitive of a noun whose stem ends in a short vowel) makes by
   adding a or a-umlaut by the vowel harmony of the word. */
static int say_cents(clarus_front *fe, bool one)
{
    size_t n = 0;
    const uint8_t *nm = fi_sym_name(clarus_front_data(fe), 0xA2, &n);
    char buf[48];
    bool front = true;

    if (nm == NULL || n == 0 || n + 2 > sizeof buf || memchr(nm, ' ', n) != NULL)
        return CLARUS_E_DATA;
    memcpy(buf, nm, n);
    if (!one && strchr("aeiouy\344\366", buf[n - 1]) != NULL) {
        for (size_t i = 0; i < n; i++)
            if (buf[i] == 'a' || buf[i] == 'o' || buf[i] == 'u')
                front = false;
        buf[n++] = front ? (char)0xE4 : 'a';
    }
    buf[n] = 0;
    return say_name_words(fe, buf);
}

/* The next token as a follower of the number (percent, degrees, euro), `beyond` tokens having been taken in. */
static follow next_follow(clarus_front *fe, unsigned beyond)
{
    clarus_tok nt;
    follow none;

    memset(&none, 0, sizeof none);
    none.cs = "";
    if (!next_tok(fe, beyond, &nt))
        return none;
    return follow_of(clarus_front_data(fe), nt.s, nt.body, clarus_front_state(fe)->abbreviations != 0);
}

/* The sign after a plain number (joined to it, `jf`, or in the next token, `nf`) is said after the number; the
   token it was in is taken in. */
static int say_after(clarus_front *fe, const follow *jf, const follow *nf, bool one, unsigned beyond)
{
    int rc;

    if (jf->kind != FOL_NONE)
        return say_follow(fe, jf, one);
    if (nf->kind != FOL_NONE) {
        if ((rc = say_follow(fe, nf, one)) != 0)
            return rc;
        return take_in(fe, beyond + 1);
    }
    return take_in(fe, beyond);
}

/* Compound fraction expression: numerator cardinal + denominator ordinal + inflected `osa`
   (Karlsson 2018), joined into one word at component boundaries. */
static void part_word(const char *cs, char out[16])
{
    static const struct { const char *cs, *end; } ends[] = {
        { "genitive", "n" }, { "inessive", "ssa" }, { "elative", "sta" }, { "illative", "an" },
        { "adessive", "lla" }, { "ablative", "lta" }, { "allative", "lle" }, { "essive", "na" },
        { "translative", "ksi" }
    };
    const char *e = "a";                        /* the partitive after a number other than one */

    for (unsigned i = 0; i < sizeof ends / sizeof ends[0]; i++)
        if (strcmp(ends[i].cs, cs) == 0)
            e = ends[i].end;
    snprintf(out, 16, "osa%s", e);
}

static int say_fraction_word_with(clarus_front *fe, uint64_t a, uint64_t b, const char *cs, nb *o)
{
    const clarus_langdata *d = clarus_front_data(fe);
    int rc;

    o->n = 0;
    if ((rc = spell(d, (const uint8_t *)"cardinal", 8, a, o, 0)) != 0)
        return rc;
    /* a numerator that ends in the word for tens stands apart from the denominator, as the thousands do */
    if (o->n >= 8 && memcmp(o->s + o->n - 8, "kymment\xE4", 8) == 0)
        put(o, ' ');
    else
        put(o, JOIN);
    if ((rc = spell(d, (const uint8_t *)"ordinal", 7, b, o, 0)) != 0)
        return rc;
    put(o, JOIN);
    {
        char pw[16];

        part_word(cs, pw);
        for (const char *p = pw; *p != 0; p++)
            put(o, (uint8_t)*p);
    }
    return say_text(fe, o);
}

/* The spelled text (an nb) is on the scratch stack (base/scratch.h). */
static int say_fraction_word(clarus_front *fe, uint64_t a, uint64_t b, const char *cs)
{
    size_t mark = clarus_scratch_mark();
    nb *o = CLARUS_SCRATCH_NEW(nb, 1);
    int rc = o != NULL ? say_fraction_word_with(fe, a, b, cs, o) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* digits '/' digits ... : a fraction, and a slash and the next fraction or number after it */
static int say_slashes(clarus_front *fe, const uint8_t *s, size_t n, uint8_t sign, const char *cs)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t i = 0;
    int rc;

    if ((rc = say_sign(fe, sign)) != 0)
        return rc;
    while (i < n) {
        size_t a = i, b, c;

        while (i < n && fi_is_digit(d, s[i]))
            i++;
        b = i;
        if (i < n && s[i] == '/' && i + 1 < n && fi_is_digit(d, s[i + 1])) {
            size_t j = i + 1;

            while (j < n && fi_is_digit(d, s[j]))
                j++;
            c = j;
            if (b - a > 6 || c - b - 1 > 6 || (s[a] == '0' && b - a > 1) || value_of(s + b + 1, c - b - 1) == 0)
                return CLARUS_E_DATA;
            rc = say_fraction_word(fe, value_of(s + a, b - a), value_of(s + b + 1, c - b - 1), c == n ? cs : "");
            i = c;
        } else {
            char set[40];

            set_name_of(set, "cardinal", "");
            rc = say_whole_in(fe, s + a, b - a, set);
        }
        if (rc != 0)
            return rc;
        if (i < n && s[i] == '/') {
            if ((rc = say_char_name(fe, '/')) != 0)
                return rc;
            i++;
        }
    }
    return 0;
}

static int try_number(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, k;
    bool stop = tok->len == tok->body + 1 && s[n] == '.';
    uint8_t sign = 0;
    char set[40];
    follow jf, nf;
    int rc;

    bool forced_ord = tok->len > tok->body + 1 && s[n] == '.' && (s[n + 1] == ',' || s[n + 1] == '!' || s[n + 1] == '?') &&
                      tok->len == tok->body + 2;

    if (n == 0)
        return 0;
    /* the marks after the number are the reader's to write; only a stop is the number's own: it makes the
       number an ordinal where the next word does not begin a sentence (and always before a comma, an
       exclamation mark or a question mark) */
    if ((s[0] == '-' || s[0] == '+') && n > 1 && fi_is_digit(d, s[1])) {
        sign = s[0];
        s++;
        n--;
    }
    if (n == 2 && s[0] == '<' && s[1] == '3' && sign == 0) {      /* the heart is said as its number */
        rc = say_set(fe, "cardinal", 3);
        return rc != 0 ? rc : 1;
    }
    if (n == 1 && s[0] == '%' && sign == 0) {          /* the sign alone is said in the partitive */
        follow f = follow_of(d, s, n, false);

        rc = say_follow(fe, &f, false);
        return rc != 0 ? rc : 1;
    }
    if (n == 1 && (s[0] == 0xBD || s[0] == 0xBC || s[0] == 0xBE)) {
        {
            char fs[40];

            set_for(fe, false, false, fs);
            rc = say_fraction_word(fe, s[0] == 0xBE ? 3 : 1, s[0] == 0xBD ? 2 : 4, case_in(fs));
        }
        return rc != 0 ? rc : 1;
    }
    if (!fi_is_digit(d, s[0]))
        return 0;
    memset(&jf, 0, sizeof jf);
    jf.cs = "";
    for (size_t i = 1; i < n; i++)
        if (s[i] == '%' || s[i] == 0xB0 || s[i] == 0x80 || s[i] == 0xA7) {
            follow f = follow_of(d, s + i, n - i, false);

            if (f.kind != FOL_NONE) {
                jf = f;
                n = i;
            }
            break;
        }
    nf = jf.kind == FOL_NONE && tok->len == tok->body ? next_follow(fe, 0) : jf;
    if (jf.kind == FOL_NONE && tok->len != tok->body) {
        memset(&nf, 0, sizeof nf);
        nf.cs = "";
    }
    for (k = 0; k < n && fi_is_digit(d, s[k]); k++)
        ;
    if (k == n) {
        clarus_tok nt;
        bool ordinal = false, whole_token = tok->len == tok->body;
        uint8_t buf[40];
        size_t m = n;
        unsigned groups = 0;

        /* a group of one to three digits followed by tokens of exactly three digits: one number */
        if (whole_token && n <= 3 && sign == 0) {
            memcpy(buf, s, n);
            uint32_t end = tok->src_off + tok->len;

            while (next_tok(fe, groups, &nt) && nt.body == 3 && all_digits(d, nt.s, 3) && m + 3 < sizeof buf &&
                   nt.src_off == end + 1) {
                bool more = nt.len == nt.body;

                end = nt.src_off + nt.len;
                memcpy(buf + m, nt.s, 3);
                m += 3;
                groups++;
                if (!more)
                    break;
            }
        }
        if (groups > 0) {
            fi_unit *un = fi_unit_of(fe);
            follow gf = jf.kind != FOL_NONE ? jf : next_follow(fe, groups);

            if (un != NULL)
                un->skip = (uint8_t)groups;
            if (gf.kind != FOL_NONE)
                set_name_of(set, "cardinal", jf.kind != FOL_NONE ? "" : gf.cs);
            else
                set_of(fe, buf, m, false, set);
            if ((rc = say_whole_in(fe, buf, m, set)) != 0)
                return rc;
            if ((rc = say_after(fe, &jf, &gf, false, groups)) != 0)
                return rc;
            if (un != NULL)
                un->skip = 0;
            return 1;
        }
        if (stop && next_tok(fe, 0, &nt)) {
            uint32_t q = 0;

            while (q < nt.len && (nt.s[q] == '(' || nt.s[q] == '"' || nt.s[q] == FI_B_LDQUO || nt.s[q] == FI_B_LAQUO))
                q++;
            ordinal = q >= nt.len || !fi_is_upper(d, nt.s[q]);
        }
        if (forced_ord)
            ordinal = true;
        {
            fi_unit *un = fi_unit_of(fe);
            bool one = n == 1 && s[0] == '1' && sign == 0;
            bool fol = nf.kind != FOL_NONE && !stop;

            if (fol) {
                if (un != NULL && jf.kind == FOL_NONE)
                    un->skip = 1;
                set_name_of(set, "cardinal", jf.kind != FOL_NONE ? "" : nf.cs);
            } else {
                set_of(fe, s, n, ordinal && sign == 0, set);
            }
            if ((rc = say_sign(fe, sign)) != 0)
                return rc;
            if ((rc = say_whole_in(fe, s, n, set)) != 0)
                return rc;
            if (fol) {
                rc = say_after(fe, &jf, &nf, one, 0);
                if (un != NULL)
                    un->skip = 0;
                if (rc != 0)
                    return rc;
            }
            return 1;
        }
    }
    /* digits, then a separator */
    if (s[k] == ',' && all_digits(d, s + k + 1, n - k - 1)) {
        fi_unit *un = fi_unit_of(fe);
        bool fol = nf.kind != FOL_NONE;
        size_t fnn = n - k - 1;

        if (fol && un != NULL && jf.kind == FOL_NONE)
            un->skip = 1;
        if (fol)
            set_name_of(set, "cardinal", jf.kind != FOL_NONE ? "" : nf.cs);
        else
            set_of(fe, s, k, false, set);
        if ((rc = say_sign(fe, sign)) != 0)
            return rc;
        if (fol && nf.kind == FOL_EURO && fnn == 2 && sign == 0) {      /* euros and cents */
            bool zero = k == 1 && s[0] == '0';
            uint64_t cents = value_of(s + k + 1, 2), euros = value_of(s, k);

            if (!zero) {
                if ((rc = say_whole_in(fe, s, k, set)) != 0 || (rc = say_follow(fe, &nf, euros == 1)) != 0)
                    return rc;
            }
            if ((rc = say_set(fe, "cardinal", cents)) != 0 || (rc = say_cents(fe, cents == 1)) != 0)
                return rc;
            if (jf.kind == FOL_NONE && (rc = take_in(fe, 1)) != 0)
                return rc;
            if (un != NULL)
                un->skip = 0;
            return 1;
        }
        rc = say_decimal(fe, s, k, s + k + 1, fnn, false, case_in(set));
        if (rc != 0)
            return rc;
        if (fol) {
            rc = say_after(fe, &jf, &nf, false, 0);
            if (un != NULL)
                un->skip = 0;
            if (rc != 0)
                return rc;
        }
        return 1;
    }
    if (s[k] == '/' && k + 1 < n && fi_is_digit(d, s[k + 1])) {
        bool ok = true;

        for (size_t i = 0; i < n; i++)
            ok = ok && (fi_is_digit(d, s[i]) || s[i] == '/');
        if (ok && s[n - 1] != '/') {
            {
                char fs[40];

                set_for(fe, false, false, fs);
                rc = say_slashes(fe, s, n, sign, case_in(fs));
            }
            return rc == CLARUS_E_DATA ? 0 : rc != 0 ? rc : 1;
        }
        return 0;
    }
    if ((s[k] == '-' || s[k] == FI_B_ENDASH) && k + 1 < n && fi_is_digit(d, s[k + 1]) && sign == 0) {
        uint8_t dash = s[k];
        size_t parts = 1, i = 0, p0 = 0;
        bool ok = true;

        for (i = 0; i < n; i++) {
            if (s[i] == dash)
                parts++;
            else if (!fi_is_digit(d, s[i]))
                ok = false;
        }
        if (!ok || s[n - 1] == dash)
            return 0;
        for (i = 0; i <= n; i++) {
            if (i == n || s[i] == dash) {
                size_t len = i - p0;
                bool last = i == n;
                char st[40];
                int idx = 0;

                if (len == 0 || len > 15)
                    return 0;
                if (last)
                    set_of(fe, s + p0, len, false, st);
                else
                    set_name_of(st, "cardinal", "");
                if ((rc = say_whole_in(fe, s + p0, len, st)) != 0)
                    return rc;
                if (!last) {
                    size_t nxt = i + 1, nl = 0;

                    while (nxt + nl < n && s[nxt + nl] != dash)
                        nl++;
                    for (size_t q = 0; q < p0; q++)
                        idx += s[q] == dash;
                    /* the dash between two numbers by its CLDR name */
                    if (parts == 2) {
                        if (dash == '-' && !(len == 4 && nl == 4) && (rc = say_char_name(fe, dash)) != 0)
                            return rc;
                    } else if (idx >= 1 && (rc = say_char_name(fe, dash)) != 0) {
                        return rc;
                    }
                }
                p0 = i + 1;
            }
        }
        return 1;
    }
    if (s[k] == '.') {
        size_t j = k + 1, groups = 0;
        bool ok = k >= 1 && k <= 3 && !(k == 1 && s[0] == '0');

        /* d.ddd.ddd: thousands, three digits to a group */
        for (; ok && j < n;) {
            size_t g = j;

            while (g < n && fi_is_digit(d, s[g]))
                g++;
            if (g - j != 3 || (g < n && s[g] != '.'))
                ok = false;
            groups++;
            j = g < n ? g + 1 : n;
        }
        if (ok && groups > 0) {
            uint8_t buf[32];
            size_t m = 0;

            for (size_t i = 0; i < n && m < sizeof buf; i++)
                if (s[i] != '.')
                    buf[m++] = s[i];
            set_of(fe, buf, m, false, set);
            if ((rc = say_sign(fe, sign)) != 0 || (rc = say_whole_in(fe, buf, m, set)) != 0)
                return rc;
            return 1;
        }
        /* d.m.y a date */
        {
            size_t a = k, b = a + 1;

            while (b < n && fi_is_digit(d, s[b]))
                b++;
            if (a >= 1 && a <= 2 && b < n && s[b] == '.' && b - a - 1 >= 1 && b - a - 1 <= 2 &&
                all_digits(d, s + b + 1, n - b - 1) && (n - b - 1 == 2 || n - b - 1 == 4)) {
                uint64_t day = value_of(s, a), mon = value_of(s + a + 1, b - a - 1);

                if (day <= 39 && mon <= 19 && sign == 0) {
                    if ((rc = say_set(fe, "ordinal", day)) != 0 || (rc = say_set(fe, "ordinal-partitive", mon)) != 0)
                        return rc;
                    if (n - b - 1 == 4) {
                        rc = say_set(fe, "cardinal", value_of(s + b + 1, 4));
                    } else {
                        rc = say_digits(fe, s + b + 1, 2, "");
                    }
                    return rc != 0 ? rc : 1;
                }
            }
        }
        /* more than two groups, not a date: the groups of thousands are numbers, a point stands between the numbers
           (the address 192.168.0.1 is two numbers with a point between and then two more) */
        {
            size_t dots = 0;
            bool okd = true;

            for (size_t i = 0; i < n; i++) {
                if (s[i] == '.')
                    dots++;
                else if (!fi_is_digit(d, s[i]))
                    okd = false;
            }
            if (okd && dots >= 2 && s[n - 1] != '.' && sign == 0) {
                size_t i = 0;
                char st[40];

                while (i < n) {
                    size_t a = i, len;
                    uint8_t buf[40];
                    size_t m = 0;

                    while (i < n && s[i] != '.')
                        i++;
                    if (i - a > 3)
                        okd = false;
                    memcpy(buf, s + a, i - a < sizeof buf ? i - a : sizeof buf);
                    m = i - a;
                    while (i + 4 <= n && s[i] == '.' && all_digits(d, s + i + 1, 3) && (i + 4 == n || s[i + 4] == '.') &&
                           m + 3 <= sizeof buf && m <= 3 * 4) {
                        memcpy(buf + m, s + i + 1, 3);
                        m += 3;
                        i += 4;
                    }
                    len = m;
                    if (!okd || len == 0 || len > 15)
                        return 0;
                    if (i >= n)
                        set_of(fe, buf, len, false, st);
                    else
                        set_name_of(st, "cardinal", "");
                    if ((rc = say_whole_in(fe, buf, len, st)) != 0)
                        return rc;
                    if (i < n) {
                        if ((rc = say_char_name(fe, '.')) != 0)
                            return rc;
                        i++;
                    }
                }
                return 1;
            }
        }
        /* d.d, d.dd, d.dddd: a point */
        if (all_digits(d, s + k + 1, n - k - 1) && (n - k - 1 <= 2 || n - k - 1 >= 3)) {
            const char *cs;
            fi_unit *un = fi_unit_of(fe);
            bool fol = nf.kind != FOL_NONE;

            if (fol && un != NULL && jf.kind == FOL_NONE)
                un->skip = 1;
            if (fol)
                set_name_of(set, "cardinal", jf.kind != FOL_NONE ? "" : nf.cs);
            else
                set_of(fe, s + k + 1, n - k - 1, false, set);
            cs = case_in(set);
            if ((rc = say_sign(fe, sign)) != 0)
                return rc;
            rc = say_decimal(fe, s, k, s + k + 1, n - k - 1, true, cs);
            if (rc != 0)
                return rc;
            if (fol) {
                rc = say_after(fe, &jf, &nf, false, 0);
                if (un != NULL)
                    un->skip = 0;
                if (rc != 0)
                    return rc;
            }
            return 1;
        }
        return 0;
    }
    if (s[k] == ':' && k + 1 < n) {
        size_t m = n - k - 1;

        /* a case ending: the number in that case, whole */
        if (!fi_is_digit(d, s[k + 1])) {
            bool ord = false;
            const char *cs = ending_case_o(d, s + k + 1, m, &ord);

            if (cs != NULL && all_digits(d, s, k) && !(s[0] == '0' && k > 1) && sign == 0) {
                snprintf(set, sizeof set, "%s-%s", ord ? "ordinal" : "cardinal", cs);
                rc = say_set(fe, set, value_of(s, k));
                return rc != 0 ? rc : 1;
            }
            return 0;
        }
        /* numbers with colons between: h:mm is a time, said with nothing between; any other pair of numbers
           has the word for the colon between; of three the first colon is silent */
        {
            size_t g0[3], g1[3], ng = 0, i = 0;
            bool ok = sign == 0;

            while (ok && i <= n && ng < 3) {
                size_t a = i;

                while (i < n && fi_is_digit(d, s[i]))
                    i++;
                if (i == a || i - a > 15) {
                    ok = false;
                    break;
                }
                g0[ng] = a;
                g1[ng++] = i;
                if (i == n)
                    break;
                if (s[i] != ':') {
                    ok = false;
                    break;
                }
                i++;
            }
            if (!ok || i != n)
                return 0;
            {
                bool time = g1[1] - g0[1] == 2 && g1[0] - g0[0] <= 2 && value_of(s + g0[0], g1[0] - g0[0]) <= 29 &&
                            value_of(s + g0[1], 2) <= 59;
                char st[40];

                set_name_of(st, "cardinal", "");
                for (size_t gi = 0; gi < ng; gi++) {
                    size_t len = g1[gi] - g0[gi];
                    uint64_t v = value_of(s + g0[gi], len);

                    if (gi == ng - 1 && ng == 2 && !time)
                        set_of(fe, s + g0[gi], len, false, st);
                    if (time && gi == 0 && len == 2 && v == 0)
                        ;                               /* an hour 00 is dropped */
                    else if (time && gi == 1 && v == 0)
                        rc = say_digits(fe, s + g0[gi], 2, "");
                    else if (len > 1 && s[g0[gi]] == '0' && !(time && gi == 1))
                        rc = say_digits(fe, s + g0[gi], len, "");
                    else
                        rc = say_set(fe, st, v);
                    if (rc != 0)
                        return rc;
                    if (gi + 1 < ng) {
                        bool silent = (gi == 0 && (time || ng == 3));

                        if (ng == 3 && gi == 0)
                            silent = true;
                        if (!silent && (rc = say_char_name(fe, ':')) != 0)
                            return rc;
                    }
                }
            }
            return 1;
        }
    }
    return 0;
}

int fi_try_number(clarus_front *fe, const clarus_tok *tok)
{
    int rc;

    ex_begin(fe);
    rc = try_number(fe, tok);
    if (rc > 0)
        ex_end(fe);
    return rc;
}
