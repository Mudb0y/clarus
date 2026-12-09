/*
 * lang/pt/src/token.c -- Brazilian Portuguese token-core scanner: splits tokens into letter runs,
 * digit runs, and intervening symbols; names single/unpronounceable letters and symbols.
 *
 * Letter runs are read as words or spelled out if unpronounceable (no vowel, or all-caps with a
 * non-Portuguese shape). Digit runs delegate to num.c. Single letters are named except the three
 * standalone words (e, o, a). Letter names come from text-letters.tsv and symbol names from CLDR
 * annotations (text-cldr-annot.tsv), falling back to "símbolo".
 */
#include <string.h>

#include "lang/langdata.h"
#include "pack/schema.h"
#include "pt.h"
#include "pt_int.h"

enum { B_ELLIPSIS = 0x85, B_LSQUO = 0x91, B_RSQUO = 0x92, B_LDQUO = 0x93, B_RDQUO = 0x94, B_ENDASH = 0x96,
       B_EMDASH = 0x97, B_LAQUO = 0xAB, B_RAQUO = 0xBB };

static bool is_squote(uint8_t b) { return b == '\'' || b == B_LSQUO || b == B_RSQUO; }

static bool is_dquote(uint8_t b)
{
    return b == '"' || b == B_LDQUO || b == B_RDQUO || b == B_LAQUO || b == B_RAQUO;
}

bool pt_is_upper(const clarus_langdata *d, uint8_t b)
{
    return d->charset != NULL && (d->charset[b].flags & CLARUS_CHF_UPPER) != 0;
}

bool pt_is_vowel_letter(uint8_t c)
{
    switch (c) {
    case 'a': case 'e': case 'i': case 'o': case 'u':
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5: case 0xE8: case 0xE9: case 0xEA: case 0xEB:
    case 0xEC: case 0xED: case 0xEE: case 0xEF: case 0xF2: case 0xF3: case 0xF4: case 0xF5: case 0xF6:
    case 0xF9: case 0xFA: case 0xFB: case 0xFC:
        return true;
    default:
        return false;
    }
}

/* ---- the break and the tail --------------------------------------------------------------------- */

int pt_brk(clarus_front *fe, int kind, const char *mark, const char *text)
{
    return clarus_front_emit_break_text(fe, kind, CLARUS_MS_MODEL, mark, text);
}

static bool is_mark(uint8_t b)
{
    return b == '.' || b == ',' || b == ';' || b == ':' || b == '!' || b == '?' || b == B_ELLIPSIS;
}

static bool is_closer(uint8_t b) { return b == ')' || b == ']' || b == '}' || b == '>'; }

/* What a token's tail made: one break. The report prints the marks as typed (an ellipsis character
   prints none); the plan's text is the last byte of the tail. */
int pt_tail(clarus_front *fe, const clarus_tok *tok, uint32_t from)
{
    char mark[16], text[4];
    uint32_t nm = 0;
    int kind;
    bool strong = false, semi = false, any = false, closer = false, dots = true;

    for (uint32_t i = from; i < tok->len; i++) {
        uint8_t c = tok->s[i];

        if (is_closer(c))
            closer = true;
        if (!is_mark(c))
            continue;
        any = true;
        if (c == B_ELLIPSIS) {
            if (nm + 3 <= sizeof mark - 1) {
                memcpy(mark + nm, "...", 3);
                nm += 3;
            }
            continue;
        }
        if (nm < sizeof mark - 1)
            mark[nm++] = (char)c;
        if (c != '.')
            dots = false;
        if (c == '.' || c == '?' || c == '!' || c == ':')
            strong = true;
        else if (c == ';')
            semi = true;
    }
    mark[nm] = 0;
    if (tok->len <= from)
        return 0;
    text[0] = (char)tok->s[tok->len - 1];
    text[1] = 0;
    if (!any) {
        if (closer) {
            for (uint32_t i = from; i < tok->len; i++)
                if (is_closer(tok->s[i])) {
                    text[0] = (char)tok->s[i];
                    return pt_brk(fe, CLARUS_BK_COMMA, NULL, text);
                }
        }
        return 0;
    }
    if (nm >= 2 && dots)
        kind = CLARUS_BK_COMMA;
    else
        kind = strong ? CLARUS_BK_SENTENCE : semi ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA;
    if (tok->s[tok->len - 1] == B_ELLIPSIS)
        text[0] = '.';
    {
        uint32_t onlyell = 1;

        for (uint32_t i = from; i < tok->len; i++)
            if (tok->s[i] != B_ELLIPSIS)
                onlyell = 0;
        if (onlyell)
            return pt_brk(fe, kind, NULL, "...");
    }
    return pt_brk(fe, kind, mark, text);
}

/* ---- the tables --------------------------------------------------------------------------------- */

static const clarus_pk_table *table(const clarus_langdata *d, const char *name, size_t *size)
{
    char sect[40];
    const clarus_pk_dirent *e;

    if (d == NULL || strlen(name) > 30)
        return NULL;
    strcpy(sect, "table/");
    strcat(sect, name);
    e = clarus_pack_find(&d->pack, sect);
    if (e == NULL || e->size < sizeof(clarus_pk_table))
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
}

int pt_cell(const clarus_langdata *d, const char *tab, const uint8_t *key, size_t nk, uint32_t col,
                const uint8_t **out, size_t *n)
{
    size_t size = 0, len = 0;
    const clarus_pk_table *t = table(d, tab, &size);
    const uint8_t *f;
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, key, nk)) < 0)
        return 0;
    f = clarus_pk_table_cell(t, size, (uint32_t)row, col, &len);
    if (f == NULL || len == 0)
        return 0;
    *out = f;
    *n = len;
    return 1;
}

/* The currency whose CLDR symbol (a row CODE:symbol of text-cldr-currency.tsv) is written at s[a..b): the longest that fits.
   A symbol of letters alone is passed over: it could as well be a word or an abbreviation. Its three-letter code is put in
   code (with a nul) and the symbol's length in *n; 0 if none. */
int pt_currency_symbol(const clarus_langdata *d, const uint8_t *s, uint32_t a, uint32_t b, char code[4], uint32_t *n)
{
    size_t size = 0;
    const clarus_pk_table *t = table(d, "cldr-currency", &size);
    size_t best = 0;

    if (t == NULL || b <= a)
        return 0;
    for (uint32_t r = 0; r < t->nrow; r++) {
        size_t kl = 0, vl = 0;
        const uint8_t *k = clarus_pk_table_cell(t, size, r, 0, &kl), *v = clarus_pk_table_cell(t, size, r, 1, &vl);

        if (k == NULL || v == NULL || kl != 10 || memcmp(k + 3, ":symbol", 7) != 0 || vl == 0 || vl > b - a || vl <= best ||
            memcmp(v, s + a, vl) != 0)
            continue;
        {
            bool sign = false;

            for (size_t i = 0; i < vl; i++)
                if (!((v[i] >= 'A' && v[i] <= 'Z') || (v[i] >= 'a' && v[i] <= 'z')))
                    sign = true;
            if (!sign)
                continue;
        }
        best = vl;
        memcpy(code, k, 3);
        code[3] = 0;
    }
    *n = (uint32_t)best;
    return best != 0;
}

int pt_symbol_name(const clarus_langdata *d, uint8_t c, const uint8_t **name, size_t *n)
{
    return pt_cell(d, "cldr-annot", &c, 1, 1, name, n);
}

/* ---- the letters said by name ------------------------------------------------------------------- */

/* The letter a byte is, unaccented, and the mark it carries (0 none, 'c' cedilla, 'd' diaeresis, 'r' ring, 'n' the tilde of
   an n). A letter that is no letter of the alphabet gives 0. */
static uint8_t base_letter(const clarus_langdata *d, uint8_t b, char *mark)
{
    uint8_t l = pt_lower(d, b);

    *mark = 0;
    if (l >= 'a' && l <= 'z')
        return l;
    if (l == 0xE7) { *mark = 'c'; return 'c'; }
    if (l == 0xE4 || l == 0xEB || l == 0xEF || l == 0xF6 || l == 0xFC || l == 0xFF) { *mark = 'd'; return d->charset[l].base ? pt_lower(d, d->charset[l].base) : 0; }
    if (l == 0xE5) { *mark = 'r'; return 'a'; }
    if (d->charset != NULL && d->charset[l].base != 0)
        return pt_lower(d, d->charset[l].base);
    return 0;
}

/* One letter or digit said by name: the words of its name are emitted, each as a word and not read again as a token. */
static int say_name(clarus_front *fe, const uint8_t *nm, size_t n)
{
    size_t i = 0;
    int rc;

    while (i < n) {
        size_t j = i;

        while (j < n && nm[j] != ' ')
            j++;
        if (j > i) {
            rc = clarus_front_emit_word(fe, nm + i, j - i, CLARUS_EW_LETTER | CLARUS_EW_NO_ROOT);
            if (rc < 0)
                return rc;
        }
        i = j + 1;
    }
    return 0;
}

/* A letter said by name. `marks` names the mark of a letter that has one the language does not write (the cedilla, the
   diaeresis); `all_marks` the acute, grave, circumflex and tilde as well (the spelling modes). */
static int say_letter(clarus_front *fe, uint8_t b, bool all_marks)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *nm;
    size_t n;
    char mark;
    uint8_t l = base_letter(d, b, &mark);
    uint8_t lb = pt_lower(d, b);
    int rc;

    if (l == 0 || !pt_cell(d, "letters", &l, 1, 1, &nm, &n)) {
        if (pt_symbol_name(d, b, &nm, &n))
            return pt_emit_str(fe, "s\xEDmbolo");
        return pt_emit_str(fe, "s\xEDmbolo");
    }
    if ((rc = say_name(fe, nm, n)) < 0)
        return rc;
    if (mark != 0 || all_marks) {
        const char *key = NULL;
        uint8_t k[8];
        size_t kn;

        if (mark == 'c') key = "!cedil";
        else if (mark == 'd') key = "!diaer";
        else if (mark == 'r') key = "!ring";
        else if (all_marks) {
            switch (lb) {
            case 0xE1: case 0xE9: case 0xED: case 0xF3: case 0xFA: key = "!acute"; break;
            case 0xE0: case 0xE8: case 0xEC: case 0xF2: case 0xF9: key = "!grave"; break;
            case 0xE2: case 0xEA: case 0xEE: case 0xF4: case 0xFB: key = "!circ"; break;
            case 0xE3: case 0xF5: case 0xF1: key = "!tilde"; break;
            default: break;
            }
        }
        if (key != NULL) {
            kn = strlen(key);
            memcpy(k, key, kn);
            if (pt_cell(d, "letters", k, kn, 1, &nm, &n))
                return say_name(fe, nm, n);
        }
    }
    return 0;
}

/* Each letter and digit of s[a..b) said by name, in turn. */
int pt_spell(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    int rc;

    for (uint32_t i = a; i < b; i++) {
        if (is_squote(s[i]))
            continue;
        if (pt_is_letter(d, s[i]))
            rc = say_letter(fe, s[i], false);
        else if (pt_is_digit(d, s[i])) {
            rc = pt_say_digits(fe, s + i, 1);
        } else
            rc = 0;
        if (rc < 0)
            return rc;
    }
    return 0;
}

/* ---- capitals that cannot be a word ------------------------------------------------------------- */

/* Consonant letters of a word in small letters; y and w are consonants here. */
static bool cons(uint8_t c) { return !pt_is_vowel_letter(c); }

static bool is_liquid(uint8_t c) { return c == 'l' || c == 'r'; }

static bool is_stop_f(uint8_t c)
{
    return c == 'p' || c == 'b' || c == 't' || c == 'd' || c == 'c' || c == 'k' || c == 'g' || c == 'f' || c == 'v' || c == 'q';
}

/* Is the cluster w[0..n) of consonants one the syllable can begin with: a consonant, a stop or f or v and a liquid, one
   of the digraphs ch lh nh, and the few clusters of Greek-derived words (ps, pn, gn, mn, tm). */
static bool onset_ok(const uint8_t *w, size_t n)
{
    if (n == 1)
        return true;
    if (n == 2) {
        if (is_stop_f(w[0]) && is_liquid(w[1]))
            return !(w[0] == 'd' && w[1] == 'l') && !(w[0] == 'v' && w[1] == 'l');
        if (w[1] == 'h' && (w[0] == 'c' || w[0] == 'l' || w[0] == 'n'))
            return true;
        if ((w[0] == 'p' && (w[1] == 's' || w[1] == 'n')) || (w[0] == 'g' && w[1] == 'n') ||
            (w[0] == 'm' && w[1] == 'n') || (w[0] == 't' && w[1] == 'm'))
            return true;
        if (w[0] == 's' && w[1] == 'h')
            return true;
        return false;
    }
    if (n == 3)
        return (w[0] == 's' && is_stop_f(w[1]) && is_liquid(w[2]) && w[1] != 'v' && w[1] != 'f') ||
               (w[0] == 'c' && w[1] == 'h' && is_liquid(w[2]));
    return false;
}

/* Whether a lowercase all-caps run w can be read as a Portuguese word: contains a vowel, any
   initial consonant cluster is a valid Portuguese onset, and ends in at most one consonant. */
static bool word_shaped(const uint8_t *w, size_t n)
{
    size_t i = 0, e = n;

    while (i < n && cons(w[i]))
        i++;
    if (i == n)
        return false;                                   /* no vowel */
    if (i > 0 && !onset_ok(w, i))
        return false;
    while (e > 0 && cons(w[e - 1]))
        e--;
    if (e == 0)
        return false;
    if (n - e >= 2)
        return false;                                   /* two consonants at the end */
    {
        bool consonant = false;

        for (size_t k = 0; k < n; k++)
            if (cons(w[k]))
                consonant = true;
        return consonant;                               /* a token of vowels alone is spelled */
    }
}

/* ---- a run of letters --------------------------------------------------------------------------- */

/* The letters s[a..b) (a run of letters and the apostrophes inside it) as a word, or spelled. `lone`: the run is the whole token. */
static int run_letters(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b, bool lone, bool with_digits)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint8_t buf[256];
    uint32_t m = 0;
    bool allcap = true, vowel = false;
    int rc;

    for (uint32_t i = a; i < b && m < sizeof buf; i++) {
        if (is_squote(s[i]))
            continue;
        if (!pt_is_upper(d, s[i]))
            allcap = false;
        buf[m] = pt_lower(d, s[i]);
        if (pt_is_vowel_letter(buf[m]))
            vowel = true;
        m++;
    }
    if (m == 0)
        return 0;
    if (lone && allcap && (rc = pt_roman(fe, s, a, b, true)) != 0)
        return rc < 0 ? rc : 0;
    if (m == 1) {
        if ((buf[0] == 'a' || buf[0] == 'e' || buf[0] == 'o') && (lone || !allcap))
            goto as_word;
        if (lone && pt_func_class(d, buf, 1) != PT_C_NONE)
            goto as_word;                               /* a letter that is a word of the grammar by itself */
        return say_letter(fe, buf[0], false);
    }
    if (!vowel || pt_word_syllables(buf, m) == 0)
        return pt_spell(fe, buf, 0, m);
    if (allcap && (with_digits || !word_shaped(buf, m)))
        return pt_spell(fe, buf, 0, m);                 /* capitals next to digits are letters: A4, B52 and the like */
as_word:
    rc = clarus_front_emit_word(fe, buf, m, 0);
    return rc < 0 ? rc : 0;
}

int pt_letters(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b)
{
    return run_letters(fe, s, a, b, true, false);
}

/* ---- symbols and the marks between the runs ------------------------------------------------------- */

/* The name of a mark or symbol: the grammar's name of a punctuation mark where text-letters.tsv has one (rule punct),
   else CLDR's annotation; false for a character neither names. */
static bool mark_name(const clarus_langdata *d, uint8_t c, const uint8_t **nm, size_t *n)
{
    uint8_t key[3] = { 'p', ':', c };

    return pt_cell(d, "letters", key, 3, 1, nm, n) || pt_symbol_name(d, c, nm, n);
}

/* Speak a punctuation mark/symbol between letters by its table name, or "símbolo" if unnamed. */
static int say_symbol(clarus_front *fe, uint8_t c)
{
    const uint8_t *nm;
    size_t n;

    if (mark_name(clarus_front_data(fe), c, &nm, &n))
        return clarus_front_emit_text(fe, nm, n, PT_SKIP_ALL);
    return pt_emit_str(fe, "s\xEDmbolo");
}

static bool silent(uint8_t c)
{
    return is_squote(c) || is_dquote(c) || c == '(' || c == ')' || c == '[' || c == ']' || c == '{' || c == '}' ||
           c == 0xA1 || c == 0xBF || c == '!' || c == '?' || c == B_ELLIPSIS || c == B_ENDASH;
}

/* ---- the scanner ---------------------------------------------------------------------------------- */

int pt_core(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    uint32_t i = a;
    int rc;
    bool has_digit = false;

    for (uint32_t k = a; k < b; k++)
        if (pt_is_digit(d, s[k]))
            has_digit = true;
    while (i < b) {
        uint8_t c = s[i];

        if (pt_is_letter(d, c)) {
            uint32_t j = i + 1;

            while (j < b && (pt_is_letter(d, s[j]) || (is_squote(s[j]) && j + 1 < b && pt_is_letter(d, s[j + 1]))))
                j++;
            if ((rc = run_letters(fe, s, i, j, i == a && j == b, has_digit)) != 0)
                return rc;
            i = j;
            continue;
        }
        if (pt_is_digit(d, c) || ((c == '+' || c == '-') && i == a && i + 1 < b && pt_is_digit(d, s[i + 1]))) {
            uint32_t e = i;

            rc = pt_num_at(fe, s, i, b, &e);
            if (rc < 0)
                return rc;
            if (rc > 0 && e > i) {
                i = e;
                continue;
            }
        }
        if (is_squote(c)) {
            i++;
            continue;
        }
        if (c == ',') {
            if ((rc = pt_brk(fe, CLARUS_BK_COMMA, ",", ",")) != 0)
                return rc;
        } else if (c == ';') {
            if ((rc = pt_brk(fe, CLARUS_BK_SEMICOLON, ";", ";")) != 0)
                return rc;
        } else if (c == B_EMDASH) {
            if (i > a && i + 1 < b && (rc = pt_brk(fe, CLARUS_BK_COMMA, NULL, "\x97")) != 0)
                return rc;
        } else if (c == '-') {
            bool pl = i > a && pt_is_letter(d, s[i - 1]), pd = i > a && pt_is_digit(d, s[i - 1]);
            bool nl = i + 1 < b && pt_is_letter(d, s[i + 1]), nd = i + 1 < b && pt_is_digit(d, s[i + 1]);

            if (pd && nd) {
                if ((rc = pt_emit_str(fe, "h\xED" "fen")) != 0)
                    return rc;
            } else if (!((pl || pd) && (nl || nd))) {
                if ((rc = pt_emit_str(fe, "h\xED" "fen")) != 0)
                    return rc;
            }
        } else if (!silent(c) && d->charset != NULL && d->charset[c].klass != CLARUS_CH_SPACE && d->charset[c].klass != CLARUS_CH_OTHER) {
            if ((rc = say_symbol(fe, c)) != 0)
                return rc;
        }
        i++;
    }
    return 0;
}

/* ---- the spoken name of a character -------------------------------------------------------------- */

/* A letter's name as text: the name of the letter, and in the spelling modes the name of the mark it carries. */
static int letter_text(const clarus_langdata *d, uint8_t b, clarus_buf *out)
{
    const uint8_t *nm;
    size_t n;
    char mark;
    uint8_t l = base_letter(d, b, &mark), lb = pt_lower(d, b);
    const char *key = NULL;
    int rc;

    if (l == 0 || !pt_cell(d, "letters", &l, 1, 1, &nm, &n))
        return clarus_buf_append(out, "s\xEDmbolo", 7);
    if ((rc = clarus_buf_append(out, nm, n)) != 0)
        return rc;
    if (mark == 'c') key = "!cedil";
    else if (mark == 'd') key = "!diaer";
    else if (mark == 'r') key = "!ring";
    else
        switch (lb) {
        case 0xE1: case 0xE9: case 0xED: case 0xF3: case 0xFA: key = "!acute"; break;
        case 0xE0: case 0xE8: case 0xEC: case 0xF2: case 0xF9: key = "!grave"; break;
        case 0xE2: case 0xEA: case 0xEE: case 0xF4: case 0xFB: key = "!circ"; break;
        case 0xE3: case 0xF5: key = "!tilde"; break;
        default: break;
        }
    if (key != NULL && pt_cell(d, "letters", (const uint8_t *)key, strlen(key), 1, &nm, &n)) {
        if ((rc = clarus_buf_putc(out, ' ')) != 0 || (rc = clarus_buf_append(out, nm, n)) != 0)
            return rc;
    }
    return 0;
}

/* The spoken name of one character, for the spelling modes and for a refused annotation read aloud: a letter by its name and
   its mark, a digit by its cardinal, a symbol by CLDR's name. */
int pt_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *nm;
    size_t n;
    pt_nc c;

    (void)mode;
    if (pt_is_letter(d, ch))
        return letter_text(d, ch, out);
    if (pt_is_digit(d, ch)) {
        if (pt_nc_init(&c, d, out) != 0)
            return CLARUS_E_DATA;
        pt_nc_digits(&c, &ch, 1);
        return c.err;
    }
    if (d->charset != NULL && (d->charset[ch].klass == CLARUS_CH_SPACE || d->charset[ch].klass == CLARUS_CH_OTHER))
        return 0;
    if (mark_name(d, ch, &nm, &n))
        return clarus_buf_append(out, nm, n);
    return clarus_buf_append(out, "s\xEDmbolo", 7);
}
