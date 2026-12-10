/* lang/en/src/address.c -- English e-mail/web addresses, hostnames, filenames, and paths.
   Contract: en.h.

   Splits addresses into pronounceable labels and named separators using text-sym.tsv (dropping any
   trailing " sign", e.g. at sign -> "at") and text-punct-names.tsv for full stops (hyphens in
   filenames are silent). Labels are spoken as words when pronounceable (`caps_sayable`), else
   spelled letter by letter. Recognized TLDs (text-abbr-tld.tsv) spell two-letter ccTLDs and speak
   or spell generic TLDs based on syllable structure (`caps_sayable_strict`); unknown dotted tails
   spell 1-2 letter extensions, look up 3-letter extensions in the lexicon, and treat longer ones as
   normal letter tokens. */
#include "abbrev_int.h"
#include "text/lex.h"
#include "text/pron.h"

static bool alnum_(const clarus_langdata *d, uint8_t c) { return ab_is_letter(d, c) || ab_is_digit(c); }

/* The name of the mark c in an address: the name of the mode that names every mark, a final
   " sign" dropped; a full stop, its name inside a token. 0 if it has none. */
static int say_mark(clarus_front *fe, uint8_t c)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *nm = NULL;
    size_t n = 0;

    if (c == '.') {
        ab_tab t = ab_table(d, "punct-names");

        nm = ab_cell(&t, ab_find(&t, &c, 1), 1, &n);
    } else if (!sym_name(d, c, 2, &nm, &n)) {
        nm = NULL;
    }
    if (nm == NULL || n == 0)
        return 0;
    if (n > 5 && memcmp(nm + n - 5, " sign", 5) == 0)
        n -= 5;
    return ab_say_bytes(fe, nm, n, AB_SKIP(CLARUS_DICT_MAIN) | AB_SKIP(CLARUS_DICT_ABBV));
}

/* Dot between hostname labels, spoken with minor emphasis (unlike dots in filenames, local parts,
   or paths). */
static int say_host_dot(clarus_front *fe)
{
    int rc = clarus_front_emit_emphasis(fe, 0);

    return rc < 0 ? rc : say_mark(fe, '.');
}

/* Spoken "at" for e-mail addresses: uses weak-stressed `.0At` with reduced-accent emphasis. */
static int say_at(clarus_front *fe)
{
    static const uint8_t at_pron[] = ".0At";
    clarus_pron p;
    int rc;

    if (clarus_pron_parse(clarus_front_data(fe), at_pron, sizeof at_pron - 1, &p, clarus_front_arena(fe)) <= 0)
        return say_mark(fe, '@');
    if ((rc = clarus_front_emit_emphasis(fe, -1)) < 0)
        return rc;
    rc = clarus_front_emit_pron(fe, &p);
    return rc < 0 ? rc : 0;
}

/* The class of a top-level domain of the IANA list: 'c' a country, 'g' generic, 0 not one. */
static int tld_class(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    ab_tab t = ab_table(d, "tld");
    uint8_t low[64];
    const uint8_t *c;
    size_t cn = 0;

    if (n == 0 || n > sizeof low)
        return 0;
    for (size_t i = 0; i < n; i++)
        low[i] = ab_lower(d, s[i]);
    c = ab_cell(&t, ab_find(&t, low, n), 1, &cn);
    return c == NULL || cn == 0 ? 0 : c[0] == 'c' ? 'c' : 'g';
}

static bool lexicon_holds(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t low[64];

    if (n == 0 || n > sizeof low || clarus_lex_words(d) <= 0)
        return false;
    for (size_t i = 0; i < n; i++)
        low[i] = ab_base(d, ab_lower(d, s[i]));
    return clarus_lex_has(d, low, n);
}

/* One label or extension. A label of one or two letters that follows a dot is a code (a country, a
   short extension) and is named by its letters; any other run of letters is a word when it can be said
   and its letters when it cannot. `tail`: the last label of a host or the extension of a file: a
   top-level domain or an extension by the rules above, and a sayable run with letters after it that
   no syllable can hold is cut (docx is doc and X). */
static int say_label(clarus_front *fe, const uint8_t *s, size_t n, bool code, bool tail)
{
    const clarus_langdata *d = clarus_front_data(fe);
    bool letters = true;

    for (size_t i = 0; i < n; i++)
        if (!ab_is_letter(d, s[i]))
            letters = false;
    if (letters && n >= 1 && (n == 1 || (code && n <= 2) || !caps_sayable(d, s, n)))
        return ab_say_spelled(fe, s, n);
    if (letters && tail) {
        int cls = tld_class(d, s, n);

        if (cls == 'c' || (cls == 'g' && !caps_sayable_strict(d, s, n)) ||
            (cls == 0 && n == 3 && !lexicon_holds(d, s, n)))
            return ab_say_spelled(fe, s, n);
        if (cls != 0 || n == 3)
            return ab_say_part(fe, s, n) < 0 ? CLARUS_E_INTERNAL : 0;
    }
    if (letters && tail && !caps_sayable_strict(d, s, n))
        return caps_cut(fe, s, n) < 0 ? CLARUS_E_INTERNAL : 0;
    return ab_say_part(fe, s, n) < 0 ? CLARUS_E_INTERNAL : 0;
}

/* Digits one at a time. */
static int say_digits(clarus_front *fe, const uint8_t *s, size_t n)
{
    int rc = 0;

    for (size_t i = 0; i < n && rc >= 0; i++)
        rc = ab_say_text(fe, (char[]){ (char)s[i], 0 }, 0);
    return rc;
}

/* The text of a name, a path or a query: runs of letters and digits between separators.
   `hyphen`: whether a hyphen is named (in an address) or silent (in a file name). Returns 0 or an
   error. */
enum { DOT_NONE = 0, DOT_LAST, DOT_ALL };       /* which dots of a name carry the minor accent */

static int say_name(clarus_front *fe, const uint8_t *s, size_t n, bool hyphen, int dots)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t i = 0, last_dot = n;
    int rc = 0;

    for (size_t k = 0; k < n; k++)
        if (s[k] == '.')
            last_dot = k;

    while (i < n && rc >= 0) {
        uint8_t c = s[i];

        if (alnum_(d, c)) {
            size_t j = i;
            bool after_dot = i > 0 && s[i - 1] == '.';
            bool last;

            while (j < n && alnum_(d, s[j]))
                j++;
            last = j == n || s[j] == '/' || s[j] == '?' || s[j] == ':' || s[j] == '#' || s[j] == '.';
            rc = say_label(fe, s + i, j - i, after_dot, after_dot && last);
            i = j;
            continue;
        }
        switch (c) {
        case '.':
            /* leading dots before a slash are silent: ./go.sh, ../lib */
            if (!(i + 1 < n && (s[i + 1] == '/' || s[i + 1] == '.'))) {
                if (dots == DOT_ALL || (dots == DOT_LAST && i == last_dot))
                    rc = say_host_dot(fe);
                else
                    rc = say_mark(fe, c);
            }
            break;
        case '-': if (hyphen) rc = say_mark(fe, c); break;
        case '/': if (i + 1 < n) rc = say_mark(fe, c); break;
        default: rc = say_mark(fe, c); break;              /* a mark the table has no name for is silent */
        }
        i++;
    }
    return rc;
}

/* host[:port] and path, after any scheme. */
static int say_host_and_path(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t i = 0, host_end;
    int rc = 0;

    while (i < n && s[i] != '/' && s[i] != '?' && s[i] != ':' && s[i] != '#')
        i++;
    host_end = i;
    /* a numeric host: each group a number and the word dot */
    {
        bool numeric = host_end > 0;

        for (size_t k = 0; k < host_end; k++)
            if (!ab_is_digit(s[k]) && s[k] != '.')
                numeric = false;
        if (numeric) {
            size_t a = 0;

            for (size_t k = 0; k <= host_end && rc >= 0; k++)
                if (k == host_end || s[k] == '.') {
                    if (k > a)
                        rc = ab_say_bytes(fe, s + a, k - a, 0);
                    if (k < host_end && rc >= 0)
                        rc = say_host_dot(fe);
                    a = k + 1;
                }
            goto rest;
        }
    }
    if (host_end > 0) {
        size_t a = 0;

        for (size_t k = 0; k <= host_end && rc >= 0; k++)
            if (k == host_end || s[k] == '.') {
                if (k > a) {
                    bool tail = k == host_end && a > 0;

                    rc = say_label(fe, s + a, k - a, a > 0, tail);
                }
                if (k < host_end && rc >= 0)
                    rc = say_host_dot(fe);
                a = k + 1;
            }
    }
rest:
    if (rc < 0 || host_end >= n)
        return rc;
    /* a port, then the path and the query */
    i = host_end;
    if (s[i] == ':' && i + 1 < n && ab_is_digit(s[i + 1])) {
        size_t j = i + 1;

        rc = say_mark(fe, ':');
        while (j < n && ab_is_digit(s[j]))
            j++;
        if (rc >= 0)
            rc = ab_say_bytes(fe, s + i + 1, j - i - 1, 0);
        i = j;
    }
    (void)d;
    return rc < 0 ? rc : say_name(fe, s + i, n - i, true, DOT_NONE);
}

/* Speak URL scheme letter-by-letter, pause at `:`, speak the two slashes, then handle host/path. */
static int url_with_scheme(clarus_front *fe, const uint8_t *s, size_t n, size_t colon)
{
    int rc;

    if ((rc = ab_say_spelled(fe, s, colon)) < 0)
        return rc;
    if ((rc = clarus_front_emit_break(fe, CLARUS_BK_SENTENCE, CLARUS_MS_MODEL, ":")) < 0)
        return rc;
    if ((rc = say_mark(fe, '/')) < 0 || (rc = say_mark(fe, '/')) < 0)
        return rc;
    return say_host_and_path(fe, s + colon + 3, n - colon - 3);
}

/* Return true if the host's final label (before `/`, `?`, `#`, or end) has length 2 or 3, which
   triggers a minor break before `@` in e-mail addresses. */
static bool short_last_label(const clarus_langdata *d, const uint8_t *host, size_t n)
{
    size_t e = 0, b;

    while (e < n && host[e] != '/' && host[e] != '?' && host[e] != '#')
        e++;
    b = e;
    while (b > 0 && alnum_(d, host[b - 1]))
        b--;
    return e - b >= 2 && e - b <= 3;
}

/* Read `user@host`: spell/read local part, emit optional minor break and weak "at" (for 2-3 char
   last host label; otherwise read local part and "at" as plain words), then read host. */
static int email(clarus_front *fe, const uint8_t *s, size_t n, size_t at)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t a = 0;
    bool plain = true;
    const bool short_tld = short_last_label(d, s + at + 1, n - at - 1);
    int rc = 0;

    for (size_t k = 0; k < at; k++)
        if (!ab_is_letter(d, s[k]))
            plain = false;
    if (plain && short_tld) {
        rc = ab_say_spelled(fe, s, at);
    } else {
        for (size_t k = 0; k <= at && rc >= 0; k++) {
            uint8_t c = k < at ? s[k] : 0;

            if (k == at || !alnum_(d, c)) {
                size_t j = a;

                while (j < k) {
                    size_t e = j;
                    bool dig = ab_is_digit(s[j]);

                    while (e < k && ab_is_digit(s[e]) == dig)
                        e++;
                    rc = dig ? say_digits(fe, s + j, e - j) : say_label(fe, s + j, e - j, false, false);
                    if (rc < 0)
                        return rc;
                    j = e;
                }
                if (k < at && (c == '.' || c == '_' || c == '-' || c == '+'))
                    rc = say_mark(fe, c);
                a = k + 1;
            }
        }
    }
    if (rc < 0)
        return rc;
    if (short_tld) {
        if ((rc = clarus_front_emit_break(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, ",")) < 0 || (rc = say_at(fe)) < 0)
            return rc;
    } else if ((rc = ab_say_bytes(fe, (const uint8_t *)"at", 2, AB_SKIP(CLARUS_DICT_MAIN) | AB_SKIP(CLARUS_DICT_ABBV))) < 0) {
        return rc;
    }
    if (!short_tld)                             /* its dots are the plain word dot */
        return say_name(fe, s + at + 1, n - at - 1, true, DOT_NONE);
    return say_host_and_path(fe, s + at + 1, n - at - 1);
}

static bool all_digits_span(const uint8_t *s, size_t a, size_t b)
{
    if (a >= b)
        return false;
    for (size_t i = a; i < b; i++)
        if (!ab_is_digit(s[i]))
            return false;
    return true;
}

/* Does s[0..n) look like a host name or a file name: pieces of letters, digits, underscores and
   hyphens joined by single dots, the last of letters only (optionally followed by numeric version
   segments like .so.1), in small letters or in capitals? */
static bool name_with_extension(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    size_t last_dot = n, pieces = 1, end = n;
    bool lower_last = true, upper_last = true;

    for (size_t i = 0; i < n; i++) {
        if (s[i] == '.') {
            if (i == 0 || i + 1 == n || s[i - 1] == '.')
                return false;
        } else if (!alnum_(d, s[i]) && s[i] != '_' && s[i] != '-') {
            return false;
        }
    }
    /* Strip trailing numeric version segments (.1, .1.2) for versioned shared libraries (libfoo.so.1). */
    while (end > 0) {
        size_t dot = end;

        while (dot > 0 && s[dot - 1] != '.')
            dot--;
        if (dot == 0 || !all_digits_span(s, dot, end))
            break;
        end = dot - 1;
    }
    for (size_t i = 0; i < end; i++)
        if (s[i] == '.') {
            last_dot = i;
            pieces++;
        }
    if (pieces < 2 || end - last_dot - 1 > 5)
        return false;
    for (size_t i = last_dot + 1; i < end; i++) {
        if (!ab_is_letter(d, s[i]))
            return false;
        if (ab_is_upper(d, s[i]))
            lower_last = false;
        else
            upper_last = false;
    }
    return lower_last || upper_last;
}

int addr_try(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, i;
    int rc;

    if (n < 2)
        return 0;
    /* scheme://host */
    for (i = 0; i + 3 < n && ab_is_letter(d, s[i]); i++)
        ;
    if (i > 0 && i + 3 <= n && s[i] == ':' && s[i + 1] == '/' && s[i + 2] == '/' && i + 3 < n && i <= 6) {
        rc = url_with_scheme(fe, s, n, i);
        return rc < 0 ? rc : 1;
    }
    /* user@host.tld */
    for (i = 0; i < n && s[i] != '@'; i++)
        ;
    if (i > 0 && i + 1 < n) {
        bool dot = false;

        for (size_t k = i + 1; k < n; k++)
            if (s[k] == '.' && k + 1 < n && s[k - 1] != '@')
                dot = true;
        if (dot) {
            rc = email(fe, s, n, i);
            return rc < 0 ? rc : 1;
        }
    }
    /* host.tld/path, host.tld, file.ext, ./path, /path, C:\path. A dotted name with a path or a
       query after it is a host when its last label is a top-level domain. */
    {
        size_t h = 0, last = 0;
        bool dotted = false;

        while (h < n && s[h] != '/' && s[h] != '?' && s[h] != '#' && s[h] != ':')
            h++;
        for (size_t k = 0; k < h; k++)
            if (s[k] == '.' && k > 0 && k + 1 < h) {
                dotted = true;
                last = k + 1;
            }
        if (dotted && h < n && name_with_extension(d, s, h) && tld_class(d, s + last, h - last) != 0) {
            rc = say_host_and_path(fe, s, n);
            return rc < 0 ? rc : 1;
        }
    }
    if (s[0] == '/' || (s[0] == '.' && n > 1 && (s[1] == '/' || s[1] == '.')) || (s[0] == '~' && n > 1 && s[1] == '/')) {
        rc = say_name(fe, s, n, false, DOT_LAST);
        return rc < 0 ? rc : 1;
    }
    /* Leading-dot names and dotfiles (.NET, .bashrc, .gitignore, .env, .tar.gz). */
    if (s[0] == '.' && n >= 2 && ab_is_letter(d, s[1])) {
        bool ok = true;

        for (size_t k = 1; k < n && ok; k++) {
            if (s[k] == '.') {
                if (k + 1 == n || s[k - 1] == '.')
                    ok = false;
            } else if (!alnum_(d, s[k]) && s[k] != '_' && s[k] != '-') {
                ok = false;
            }
        }
        if (ok) {
            if ((rc = say_mark(fe, '.')) < 0)
                return rc;
            rc = say_name(fe, s + 1, n - 1, false, DOT_NONE);
            return rc < 0 ? rc : 1;
        }
    }
    /* 2- or 3-letter all-caps prefix before ".NET" (ASP.NET, ADO.NET, VB.NET): spell prefix. */
    if (n >= 6 && n <= 7 && memcmp(s + n - 4, ".NET", 4) == 0) {
        size_t pn = n - 4;
        bool caps = true;

        for (size_t k = 0; k < pn; k++)
            if (!ab_is_letter(d, s[k]) || !ab_is_upper(d, s[k]))
                caps = false;
        if (caps) {
            if ((rc = ab_say_spelled(fe, s, pn)) < 0 || (rc = say_host_dot(fe)) < 0)
                return rc;
            rc = ab_say_part(fe, s + n - 3, 3);
            return rc < 0 ? rc : 1;
        }
    }
    if (n > 3 && ab_is_letter(d, s[0]) && s[1] == ':' && s[2] == '\\') {
        if ((rc = ab_say_letter(fe, s[0])) < 0 ||
            (rc = clarus_front_emit_break(fe, CLARUS_BK_SENTENCE, CLARUS_MS_MODEL, ":")) < 0)
            return rc;
        rc = say_name(fe, s + 2, n - 2, false, DOT_LAST);
        return rc < 0 ? rc : 1;
    }
    if (name_with_extension(d, s, n)) {
        /* single letters between dots are initials, and short dotted degrees (Ph.D, Ed.D, LL.M,
           M.Sc) are abbreviations: caps_try reads both */
        bool initials = true, degree = true, has_single_upper = false;
        size_t pieces = 0;

        for (size_t k = 0; k < n; k += 2)
            if (!ab_is_letter(d, s[k]) || (k + 1 < n && s[k + 1] != '.'))
                initials = false;
        for (size_t k = 0; k < n && degree;) {
            size_t rl = 0;

            while (k + rl < n && ab_is_letter(d, s[k + rl]))
                rl++;
            if (rl == 0 || rl > 2 || !ab_is_upper(d, s[k])) {
                degree = false;
                break;
            }
            if (rl == 1)
                has_single_upper = true;
            pieces++;
            k += rl;
            if (k < n) {
                if (s[k] != '.' || k + 1 == n)
                    degree = false;
                k++;
            }
        }
        if (initials || (degree && pieces >= 2 && has_single_upper))
            return 0;
        {
            size_t ld = n;

            for (size_t k = 0; k < n; k++)
                if (s[k] == '.')
                    ld = k;
            /* a name whose last label is a top-level domain is a host: every dot of it; any other is
               a file's, and the dot before its extension */
            rc = say_name(fe, s, n, false, ld + 1 < n && tld_class(d, s + ld + 1, n - ld - 1) != 0 ? DOT_ALL : DOT_LAST);
        }
        return rc < 0 ? rc : 1;
    }
    return 0;
}
