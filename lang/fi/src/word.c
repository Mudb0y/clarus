/*
 * lang/fi/src/word.c -- Finnish grapheme-to-phoneme conversion, syllabification, and lexical stress.
 *
 * Implements standard Finnish orthography (Suomi et al. 2008; Karlsson 2018): phonemic letter
 * values, geminates and long vowels, closing diphthongs (`i`, `u`, `y`) vs. hiatus, Maximal Onset
 * syllabification, primary stress on the first syllable, and secondary stress on compound parts.
 */
#include <string.h>

#include "base/scratch.h"
#include "fi.h"
#include "lang/langdata.h"
#include "text/dict.h"
#include "text/pron.h"

/* ---- the sounds of one word ------------------------------------------------------------------- */

enum { W_MAX = 160, K_CONS = 0, K_VOWEL = 1, K_CLOSER = 2 };

typedef struct snd {
    char    s[4];           /* the symbol, without apostrophes ("a", "a:", "ao", "S")            */
    uint8_t kind;           /* K_*                                                              */
    uint8_t syl;            /* 1: begins a syllable                                              */
    uint8_t stress;         /* of a vowel: 0, 1, 2                                               */
    uint8_t bnd;            /* 1: the first sound of a component of a compound, after the first  */
} snd;

typedef struct word {
    snd     p[W_MAX];
    uint8_t n;
} word;

static void add(word *w, const char *s, uint8_t kind)
{
    if (w->n < W_MAX) {
        snd *x = &w->p[w->n++];

        memset(x, 0, sizeof *x);
        size_t k = strlen(s) < sizeof x->s - 1 ? strlen(s) : sizeof x->s - 1;

        memcpy(x->s, s, k);
        x->kind = kind;
    }
}

/* Normalizes a Windows-1252 byte to lowercase Finnish symbols (`A`=ä, `O`=ö, `@`=å, `$`=š),
   stripping foreign diacritics and expanding ligatures. Returns bytes written (0, 1, or 2). */
static int norm(uint8_t c, char out[2])
{
    switch (c) {
    case 0xE4: case 0xE6: out[0] = 'A'; return 1;                   /* a-umlaut, ae */
    case 0xF6: case 0x9C: out[0] = 'O'; return 1;                   /* o-umlaut, oe */
    case 0xE5: out[0] = '@'; return 1;
    case 0x9A: out[0] = '$'; return 1;
    case 0xDF: out[0] = 's'; out[1] = 's'; return 2;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: out[0] = 'a'; return 1;
    case 0xE7: out[0] = 'c'; return 1;
    case 0xE8: case 0xE9: case 0xEA: case 0xEB: out[0] = 'e'; return 1;
    case 0xEC: case 0xED: case 0xEE: case 0xEF: out[0] = 'i'; return 1;
    case 0xF0: out[0] = 'd'; return 1;
    case 0xF1: out[0] = 'n'; return 1;
    case 0xF2: case 0xF3: case 0xF4: case 0xF5: case 0xF8: out[0] = 'o'; return 1;
    case 0xF9: case 0xFA: case 0xFB: case 0xFC: out[0] = 'u'; return 1;
    case 0xFD: case 0xFF: out[0] = 'y'; return 1;
    default:
        if (c >= 'a' && c <= 'z') { out[0] = (char)c; return 1; }
        if (c >= 'A' && c <= 'Z') { out[0] = (char)(c + 32); return 1; }
        return 0;
    }
}

static bool is_v(char c) { return c != 0 && strchr("aeiouyAO@", c) != NULL; }

static const char *vowel_sym(char c, bool lng)
{
    switch (c) {
    case 'a': return lng ? "a:" : "a";
    case 'e': return lng ? "e:" : "e";
    case 'i': return lng ? "i:" : "i";
    case 'o': return lng ? "o:" : "o";
    case 'u': return lng ? "u:" : "u";
    case 'y': return lng ? "y:" : "y";
    case 'A': return lng ? "A:" : "A";
    case 'O': return lng ? "O:" : "O";
    default:  return "ao";
    }
}

/* Letter to sound over the reduced letters l[0..n). */
static void lts(const char *l, int n, word *w)
{
    int i = 0;

    while (i < n) {
        char c = l[i], nx = i + 1 < n ? l[i + 1] : 0;
        bool first = w->n == 0;         /* no sound has been made yet */

        if (is_v(c)) {
            if (c == '@') {
                add(w, "ao", K_VOWEL);
                i++;
            } else if (nx == c) {
                add(w, vowel_sym(c, true), K_VOWEL);
                i += 2;
            } else if (nx == 'i' || nx == 'u' || nx == 'y') {
                add(w, vowel_sym(c, false), K_VOWEL);
                add(w, nx == 'i' ? "I" : nx == 'u' ? "U" : "Y", K_CLOSER);
                i += 2;
            } else {
                add(w, vowel_sym(c, false), K_VOWEL);
                i++;
            }
            continue;
        }
        i++;
        switch (c) {
        case 'c':
            add(w, "k", K_CONS);
            break;
        case 'q':
            add(w, "k", K_CONS);
            if (nx == 'u' && i + 1 < n && is_v(l[i + 1])) {     /* qu before a vowel is kw */
                add(w, "w", K_CONS);
                i++;
            }
            break;
        case 'x':
            add(w, "k", K_CONS);
            add(w, "s", K_CONS);
            break;
        case '$':
            add(w, "S", K_CONS);
            break;
        case 'n':
            if (nx == 'g') {            /* ng is the velar nasal, one sound */
                add(w, "G", K_CONS);
                i++;
            } else if (nx == 'k') {     /* so is n before k */
                add(w, "G", K_CONS);
            } else {
                add(w, "n", K_CONS);
            }
            break;
        case 's':
            if (nx == 'h') {            /* sh is the sibilant, anywhere */
                add(w, "S", K_CONS);
                i++;
            } else {
                add(w, "s", K_CONS);
            }
            break;
        case 'p':
            if (nx == 'h' && first) {   /* ph at the start of a word is f */
                add(w, "f", K_CONS);
                i++;
            } else {
                add(w, "p", K_CONS);
            }
            break;
        case 'r':
            if (nx == 'r') {            /* a doubled r is one long trill */
                add(w, "R", K_CONS);
                i++;
            } else {
                add(w, "r", K_CONS);
            }
            break;
        case 'z':
            if (nx == 'h') {            /* zh is the voiced sibilant */
                add(w, "Z", K_CONS);
                i++;
                break;
            }
            add(w, "z", K_CONS);
            if (nx == 'z')
                i++;                    /* zz is no longer than z */
            break;
        case 'h':
            if (first && !is_v(nx))
                break;                  /* an initial h before a consonant is silent */
            add(w, "h", K_CONS);
            break;
        default: {
            char s[2] = { c, 0 };

            add(w, s, K_CONS);
            break;
        }
        }
        /* an h right after a word-initial consonant is silent */
        if (first && c != 'h' && i < n && l[i] == 'h' && w->n == 1)
            i++;
    }
}

/* Legal syllable-initial consonant clusters for loanwords (Karlsson 2018): stop/f + r,
   non-dental stop/f + l, kv, s + k/l/p/t, and s + stop + liquid; native rule uses last consonant. */
static bool onset_ok(const snd *c, int k)
{
    char a = c[0].s[0], b = k > 1 ? c[1].s[0] : 0, d = k > 2 ? c[2].s[0] : 0;

    if (k == 1)
        return true;
    if (!fi_conv(1))
        return false;               /* the native rule: the syllable begins at the last consonant */
    for (int i = 0; i < k; i++)
        if (strlen(c[i].s) != 1)
            return false;
    if (k == 2) {
        if (b == 'r' && strchr("bdfgkpt", a) != NULL)
            return true;
        if (b == 'l' && strchr("bfgkp", a) != NULL)
            return true;
        if (a == 'k' && b == 'v')
            return true;
        return a == 's' && strchr("klpt", b) != NULL;
    }
    if (k == 3 && a == 's') {
        if (d == 'r' && strchr("kpt", b) != NULL)
            return true;
        return d == 'l' && strchr("kp", b) != NULL;
    }
    return false;
}

bool fi_onset_ok(const uint8_t *s, size_t k)
{
    snd c[3];

    if (k == 0 || k > 3)
        return false;
    memset(c, 0, sizeof c);
    for (size_t i = 0; i < k; i++) {
        c[i].s[0] = (char)s[i];
        c[i].kind = K_CONS;
    }
    return onset_ok(c, (int)k);
}

/* Syllables: a syllable begins at each vowel but the first, or, with consonants before it, where
   the longest run of them that may begin a syllable (onset_ok) begins. Stress: the first syllable. */
static void syllabify(word *w)
{
    int last_v = -1;

    for (int i = 0; i < w->n; i++) {
        snd *x = &w->p[i];

        if (x->kind != K_VOWEL)
            continue;
        if (last_v < 0) {
            w->p[0].syl = 1;
            x->stress = 1;
        } else {
            int first_after = last_v + 1;
            int split = i, m, cut = -1;

            while (first_after < w->n && w->p[first_after].kind == K_CLOSER)
                first_after++;
            for (int j = first_after; j <= i; j++)
                if (w->p[j].bnd) {
                    cut = j;
                    break;
                }
            if (cut >= 0) {                 /* a component begins here: so does the syllable */
                split = cut;
                x->stress = 2;
            } else {
                m = i - first_after;
                for (int k = m < 3 ? m : 3; k >= 1; k--)
                    if (onset_ok(&w->p[i - k], k)) {
                        split = i - k;
                        break;
                    }
                x->stress = 0;
            }
            w->p[split].syl = 1;
        }
        last_v = i;
        if (i + 1 < w->n && w->p[i + 1].kind == K_CLOSER)
            last_v = i + 1;
    }
}

static int print(const word *w, clarus_buf *out)
{
    int rc;

    for (int i = 0; i < w->n; i++) {
        const snd *x = &w->p[i];

        if (x->syl) {
            int k = i;
            char head[3] = { '.', '0', 0 };

            while (k < w->n && w->p[k].kind != K_VOWEL)
                k++;
            head[1] = (char)('0' + (k < w->n ? w->p[k].stress : 0));
            if ((rc = clarus_buf_append(out, head, 2)) < 0)
                return rc;
        }
        if (strlen(x->s) > 1) {
            if ((rc = clarus_buf_append(out, "'", 1)) < 0 || (rc = clarus_buf_append(out, x->s, strlen(x->s))) < 0 ||
                (rc = clarus_buf_append(out, "'", 1)) < 0)
                return rc;
        } else if ((rc = clarus_buf_append(out, x->s, 1)) < 0) {
            return rc;
        }
    }
    return 0;
}

static int read_word(const uint8_t *letters, size_t n, uint64_t bounds, word *w)
{
    char l[2 * W_MAX + 2];
    int m = 0, cut[64], ncut = 0;

    memset(w, 0, sizeof *w);
    for (size_t i = 0; i < n && m < W_MAX; i++) {
        if (i > 0 && i < 64 && (bounds >> i & 1) != 0 && m > 0 && ncut < 64)
            cut[ncut++] = m;
        m += norm(letters[i], l + m);
    }
    while (m > 1 && l[m - 1] == 'h' && is_v(l[m - 2]))
        m--;                            /* an h after the last vowel of a word is silent */
    {
        int from = 0;

        for (int c = 0; c <= ncut; c++) {
            int to = c < ncut ? cut[c] : m, before = w->n;

            if (to > m)
                to = m;
            if (to > from)
                lts(l + from, to - from, w);
            if (c > 0 && w->n > before)
                w->p[before].bnd = 1;
            from = to;
        }
    }
    for (int i = 0; i < w->n; i++)
        if (w->p[i].kind == K_VOWEL) {
            syllabify(w);
            return 0;
        }
    return CLARUS_E_DATA;
}

/* ---- the words of a number written in words ------------------------------------------------------------ */

/* A numeral written as a word is made of the components of the spelling out of numbers (CLDR 49's rule sets of
   Finnish: the units, the tens, the teens, the hundreds, the thousands): its stem forms are the vocabulary those
   rule sets have, in the cases that they list. A word that is made of such components from its first letter to
   its last, with no more than a short ending after the last, is divided before each component after the first,
   as the words of a number read from digits are (num.c). Returns the mask of the letters at which one begins. */
static uint64_t numeral_bounds(const uint8_t *letters, size_t n)
{
    static const char stems[][9] = {
        "kahdeksa", "seitsemA", "yhdeksA", "kymmen", "toista", "tuhante", "tuhat", "tuhan", "kahde", "kaksi", "kolme",
        "neljA", "viide", "viite", "viisi", "kuude", "kuute", "kuusi", "yhde", "yhte", "yksi", "sata", "sada", "sato"
    };
    char l[2 * W_MAX + 2];
    int m = 0, p = 0, comps = 0;
    uint64_t mask = 0;

    if (n < 8 || n > 60)
        return 0;
    for (size_t i = 0; i < n && m < W_MAX; i++)
        m += norm(letters[i], l + m);
    if ((size_t)m != n)
        return 0;
    while (p < m) {
        int best = 0;

        for (unsigned k = 0; k < sizeof stems / sizeof stems[0]; k++) {
            int e = (int)strlen(stems[k]);

            if (e > best && p + e <= m && memcmp(l + p, stems[k], (size_t)e) == 0)
                best = e;
        }
        if (best > 0) {
            if (comps > 0) {
                if (p >= 64)
                    return 0;
                mask |= (uint64_t)1 << p;
            }
            comps++;
            p += best;
            continue;
        }
        if (comps == 0)
            return 0;                   /* it does not begin with a component */
        /* letters of an ending: only so many, before the next component or the end of the word */
        {
            int q = p;

            while (q < m && q - p < 7) {
                bool begins = false;

                for (unsigned k = 0; k < sizeof stems / sizeof stems[0] && !begins; k++) {
                    int e = (int)strlen(stems[k]);

                    begins = q + e <= m && memcmp(l + q, stems[k], (size_t)e) == 0;
                }
                if (begins)
                    break;
                q++;
            }
            if (q < m && q - p >= 7)
                return 0;
            p = q;
        }
    }
    return comps >= 2 ? mask : 0;
}

/* ---- where a compound divides, by rule ---------------------------------------------------------------- */

/* Vowel-harmony compound boundary detector (Karlsson 2018; Suomi et al. 2008): detects words
   mixing back (a, o, u) and front (ä, ö, y) vowels and returns a bitmask of split points. */
static bool is_back(char c) { return c == 'a' || c == 'o' || c == 'u'; }
static bool is_front(char c) { return c == 'A' || c == 'O' || c == 'y'; }

/* The letters at which a syllable nucleus begins, as lts reads them: a doubled vowel is one, and so is a
   vowel and a closing i, u or y after it. */
static int nuclei(const char *l, int m, int pos[W_MAX])
{
    int k = 0;

    for (int i = 0; i < m; i++) {
        char c = l[i], nx = i + 1 < m ? l[i + 1] : 0;

        if (!is_v(c))
            continue;
        pos[k++] = i;
        if (c != '@' && (nx == c || nx == 'i' || nx == 'u' || nx == 'y'))
            i++;
    }
    return k;
}

/* The letter at which the syllable of nucleus pos begins (not before from). */
static int syl_start(const char *l, int from, int pos)
{
    int k = pos, split = pos, run;

    while (k > from && !is_v(l[k - 1]))
        k--;
    run = pos - k;
    for (int c = run < 3 ? run : 3; c >= 1; c--) {
        snd tmp[3];

        memset(tmp, 0, sizeof tmp);
        for (int t = 0; t < c; t++) {
            tmp[t].s[0] = l[pos - c + t];
            tmp[t].kind = K_CONS;
        }
        if (onset_ok(tmp, c)) {
            split = pos - c;
            break;
        }
    }
    return split;
}

/* compound_bounds's large temporaries, on the scratch stack (base/scratch.h) */
struct bounds_tmp {
    char l[2 * W_MAX + 2];
    int  nu[W_MAX];
};

static uint64_t compound_bounds_with(const uint8_t *letters, size_t n, struct bounds_tmp *t)
{
    char *l = t->l;
    int m = 0, start = 0, from = 0, np, *nu = t->nu;
    uint64_t mask = 0;

    if (n < 6 || n > 60)
        return 0;
    for (size_t i = 0; i < n && m < W_MAX; i++)
        m += norm(letters[i], l + m);
    if ((size_t)m != n)
        return 0;
    for (int i = 0; i < m; i++)
        if (strchr("bcfqwxz$@", l[i]) != NULL || (l[i] == 'g' && (i == 0 || l[i - 1] != 'n')))
            return 0;
    /* Vowel harmony alone cannot find a boundary when both parts
       share the same vowels. Match stems so case endings and consonant
       gradation on the second part do not change its secondary stress. */
#define PARTS(left, right) { left right, sizeof(left right) - 1, sizeof(left) - 1 }
    static const struct { char stem[17]; uint8_t len, cut; } compounds[] = {
        PARTS("sala", "san"), PARTS("haku", "tulo"), PARTS("tyO", "pOyt"),
        PARTS("nAppAimistO", "asetu"), PARTS("verkko", "siv"),
        PARTS("sAhkO", "post"), PARTS("vieritys", "palk"), PARTS("valinta", "ruu"),
        PARTS("tiedosto", "nim"), PARTS("vAli", "leh"), PARTS("osoite", "riv"),
        PARTS("ilmoitus", "alue"), PARTS("aloitus", "valik"), PARTS("pAA", "siv"), PARTS("koti", "siv"),
        PARTS("kuu", "kau"), PARTS("elo", "kuv"), PARTS("esi", "merk"), PARTS("viikon", "lop"),
        PARTS("vaihto", "eh"), PARTS("yhteis", "ty"), PARTS("loppu", "tulo"), PARTS("jalka", "pall"),
        PARTS("puheen", "joht"), PARTS("pAA", "minist"), PARTS("toimitus", "joht"),
        PARTS("kansan", "edust"), PARTS("asian", "tunt"), PARTS("mielen", "kiint"),
        PARTS("ulko", "puol"), PARTS("ulko", "mai"), PARTS("kilo", "metr"), PARTS("mieli", "pid"),
        PARTS("tammi", "kuu"), PARTS("helmi", "kuu"), PARTS("maalis", "kuu"), PARTS("huhti", "kuu"),
        PARTS("touko", "kuu"), PARTS("kesA", "kuu"), PARTS("heinA", "kuu"), PARTS("elo", "kuu"),
        PARTS("syys", "kuu"), PARTS("loka", "kuu"), PARTS("marras", "kuu"), PARTS("joulu", "kuu")
    };
#undef PARTS
    for (size_t j = 0; j < sizeof compounds / sizeof compounds[0]; j++) {
        size_t len = compounds[j].len;
        if (len <= n && memcmp(l, compounds[j].stem, len) == 0)
            return (uint64_t)1 << compounds[j].cut;
    }
    np = nuclei(l, m, nu);
    for (;;) {
        char first = 0;
        int j = -1, last_a = -1, cut = -1, k0;

        for (int i = from; i < m; i++) {
            char c = l[i];

            if (!is_back(c) && !is_front(c))
                continue;
            if (first == 0)
                first = is_back(c) ? 'B' : 'F';
            else if ((first == 'B') != is_back(c)) {
                j = i;
                break;
            }
            last_a = i;
        }
        if (j < 0 || last_a < 0)
            break;
        for (k0 = 0; k0 < np && nu[k0] <= last_a; k0++)
            ;                           /* the first nucleus after the last vowel of the first harmony */
        for (int k = k0; k < np && nu[k] <= j; k++) {
            int c = syl_start(l, last_a + 1, nu[k]), left = 0;

            for (int q = 0; q < np; q++)
                left += nu[q] < c && nu[q] >= start;
            if (left >= 2) {
                cut = c;
                break;
            }
        }
        if (cut < 0 && j == last_a + 1) {       /* the change is inside a diphthong */
            int left = 0;

            for (int q = 0; q < np; q++)
                left += nu[q] < j && nu[q] >= start;
            if (left >= 2)
                cut = j;
        }
        if (cut <= start || cut >= 64)
            break;
        mask |= (uint64_t)1 << cut;
        start = cut;
        from = j;
    }
    return mask;
}

/* Without scratch memory for its letters there is no division: 0, as for a word of one harmony. */
static uint64_t compound_bounds(const uint8_t *letters, size_t n)
{
    size_t mark = clarus_scratch_mark();
    struct bounds_tmp *t = CLARUS_SCRATCH_NEW(struct bounds_tmp, 1);
    uint64_t mask = t != NULL ? compound_bounds_with(letters, n, t) : 0;

    clarus_scratch_release(mark);
    return mask;
}

/* The word is on the scratch stack (base/scratch.h); without room for it the count is 0, as for a word that
   cannot be read. */
int fi_nsyl(const uint8_t *letters, size_t n, uint64_t bounds)
{
    size_t mark = clarus_scratch_mark();
    word *w = CLARUS_SCRATCH_NEW(word, 1);
    int k = 0;

    if (w != NULL && read_word(letters, n, bounds, w) == 0)
        for (int i = 0; i < w->n; i++)
            k += w->p[i].kind == K_VOWEL;
    clarus_scratch_release(mark);
    return k;
}

/* The word is on the scratch stack (base/scratch.h). */
int fi_word_group(const uint8_t *letters, size_t n, uint64_t bounds, clarus_buf *out)
{
    size_t mark = clarus_scratch_mark();
    word *w = CLARUS_SCRATCH_NEW(word, 1);
    int rc = w != NULL ? read_word(letters, n, bounds, w) : CLARUS_E_NOMEM;

    if (rc == 0)
        rc = print(w, out);
    clarus_scratch_release(mark);
    return rc;
}

/* ---- the hook ------------------------------------------------------------------------------------ */

/* The group of a report, with its brackets, into the word, by the parser the report is read with. */
static int set_from_group(clarus_front *fe, clarus_stretch *u, uint32_t word_i, const uint8_t *s, size_t n)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_pron p;
    int rc = clarus_pron_parse_as(L, CLARUS_PRON_REPORT, s, n, &p, clarus_front_arena(fe));

    if (rc < 0)
        return rc;
    if (rc == 0)
        return CLARUS_E_INTERNAL;
    return clarus_front_set_pron(fe, u, word_i, &p);
}

/* A pronunciation annotation that left boundaries or stress unwritten: what it wrote is kept, the
   syllables are made where it made none, a word with no digit written has its first syllable
   primary and the others unstressed. */
/* complete_given's large temporaries, on the scratch stack (base/scratch.h) */
struct given_tmp {
    word    w;
    uint8_t keep[W_MAX];
};

static int complete_given_with(const clarus_langdata *L, const clarus_pron *g, clarus_buf *out,
                               struct given_tmp *t)
{
    word *w = &t->w;

    memset(w, 0, sizeof *w);
    for (uint16_t s = 0; s < g->nsyl; s++)
        for (uint16_t j = 0; j < g->syl[s].nphone; j++) {
            uint16_t id = g->phone[g->syl[s].phone0 + j];
            const char *sym;
            snd *x;

            if (id >= L->inv.nphoneme || w->n >= W_MAX)
                return CLARUS_E_INTERNAL;
            sym = L->inv.phoneme[id].sym;
            add(w, sym, strcmp(sym, "I") == 0 || strcmp(sym, "U") == 0 || strcmp(sym, "Y") == 0 ? K_CLOSER :
                        (L->inv.phoneme[id].flags & CLARUS_PHF_NUCLEUS) ? K_VOWEL : K_CONS);
            x = &w->p[w->n - 1];
            x->syl = (uint8_t)(g->bounded && j == 0);
            if (x->kind == K_VOWEL) {
                uint8_t mk = g->mark != NULL ? g->mark[g->syl[s].phone0 + j] : CLARUS_PRON_UNMARKED;

                x->stress = mk == CLARUS_PRON_UNMARKED ? 0 : mk;
            }
        }
    if (w->n == 0)
        return CLARUS_E_INTERNAL;
    if (!g->bounded) {
        uint8_t *keep = t->keep;

        for (int i = 0; i < w->n; i++)
            keep[i] = w->p[i].stress;
        syllabify(w);
        for (int i = 0; i < w->n; i++)
            w->p[i].stress = w->p[i].kind == K_VOWEL ? keep[i] : 0;
    } else {
        w->p[0].syl = 1;
    }
    if (!g->marked) {
        for (int i = 0; i < w->n; i++)
            if (w->p[i].kind == K_VOWEL) {
                w->p[i].stress = 1;
                break;
            }
    }
    return print(w, out);
}

static int complete_given(const clarus_langdata *L, const clarus_pron *g, clarus_buf *out)
{
    size_t mark = clarus_scratch_mark();
    struct given_tmp *t = CLARUS_SCRATCH_NEW(struct given_tmp, 1);
    int rc = t != NULL ? complete_given_with(L, g, out, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

int fi_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word_i, const uint8_t *letters, size_t n,
                 const clarus_pron *given)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_buf b = CLARUS_BUF_INIT, g = CLARUS_BUF_INIT;
    int rc;

    if (given != NULL) {
        rc = complete_given(L, given, &b);
    } else {
        rc = clarus_front_root(fe, letters, n, &b);
        if (rc == 1 && b.len > 2 && b.p[0] == '`' && b.p[1] == '[') {
            size_t e = 2;

            while (e < b.len && b.p[e] != ']')
                e++;
            rc = set_from_group(fe, u, word_i, b.p + 2, e - 2);
            clarus_buf_free(&b);
            return rc;
        }
        if (rc == 1) {
            rc = fi_word_group(b.p, b.len, 0, &g);
        } else if (rc == 0) {
            fi_unit *un = fi_unit_of(fe);
            uint64_t bounds = un != NULL && word_i < FI_MAX_WORDS ? un->bound[word_i] : 0;

            if (bounds == 0 && (un == NULL || word_i >= FI_MAX_WORDS || (un->flags[word_i] & FI_WF_NUMBER) == 0)) {
                const uint8_t *wl;
                size_t wn;
                bool cap = false;

                bounds = fi_conv(13) ? numeral_bounds(letters, n) : 0;
                if (bounds == 0 && fi_conv(7) && (clarus_front_word_text(fe, word_i, &wl, &wn, &cap) != 0 || !cap || word_i == 0))
                    bounds = compound_bounds(letters, n);
            }
            rc = fi_word_group(letters, n, bounds, &g);
        }
        clarus_buf_free(&b);
        b = g;
        g = (clarus_buf)CLARUS_BUF_INIT;
    }
    if (rc == 0 && b.len > 0)
        rc = set_from_group(fe, u, word_i, b.p, b.len);
    else if (rc == CLARUS_E_DATA)
        rc = 0;                     /* a word nothing can read is left with no phones */
    clarus_buf_free(&b);
    clarus_buf_free(&g);
    return rc;
}
