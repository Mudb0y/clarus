/*
 * lang/de/src/word.c -- German grapheme-to-phoneme conversion, syllabification, and lexical stress
 * (de_pronounce and de_word_group).
 *
 * Rules follow standard descriptions of German phonology (Wiese 1996; Kohler 1999; Duden
 * Aussprachewörterbuch; Eisenberg 2020):
 *
 *   1. Morpheme splitting (morph.c) identifies prefixes, stems, and suffixes so onset `st`/`sp`
 *      and initial `h` behave correctly and morpheme stress is determined.
 *   2. Graphemes map to Kohler 1999 phoneme symbols (final devoicing, `ch`, `s`, `v`, `ig`;
 *      vowel length from following consonants, diphthongs, lengthening `h`).
 *   3. Phonemes syllabify via Maximal Onset (single intervocalic consonant to next syllable;
 *      clusters cut before longest legal German onset).
 *   4. Stress rules assign primary stress to native stems, loan suffixes, or separable prefixes,
 *      with compound primary/secondary stress and rhythmic secondary stress when primary >= 3rd syl.
 *   5. Vowel reduction shortens unstressed closed syllables and reduces unstressed post-tonic `e`
 *      (`er`, `en`, `el`, `em`).
 */
#include <string.h>

#include "base/scratch.h"
#include "de.h"

enum { MAXU = 112, MAXS = 40 };

unsigned de_conv_off;

#define ON(c) ((de_conv_off & (c)) == 0)

/* the vowel's length by what follows it in the letters */
enum { LEN_SHORT = 0, LEN_LONG = 1, LEN_CLOSED = 2, LEN_FIXED = 3 };

typedef struct unit {
    char    s[4];               /* the phoneme's symbol, without apostrophes                       */
    uint8_t nuc;                /* a nucleus                                                       */
    uint8_t src, src_end;       /* the letters [src, src_end) it was read from                     */
    uint8_t len;                /* LEN_*, for a vowel                                              */
    uint8_t letter;             /* the vowel letter (a e i o u ä ö ü y), 0 for a diphthong         */
    uint8_t syl;                /* its syllable                                                    */
    uint8_t stress;             /* the syllable's digit, on the nucleus                            */
    uint8_t dead;               /* dropped by a reduction                                          */
    uint8_t ons;                /* an sch that begins a syllable with the t or p after it           */
} unit;

typedef struct dword {
    uint8_t  Lt[DE_MAX_WORD + 2];
    int      n;
    uint8_t  mb[DE_MAX_WORD + 2];       /* a piece begins before letter i                            */
    uint8_t  pk[DE_MAX_WORD + 2];       /* the kind of the piece letter i is in                      */
    uint8_t  part[DE_MAX_WORD + 2];     /* the part letter i is in                                   */
    de_morph m;
    int      nparts;
    int      part_from[DE_MAX_PIECES + 1], part_to[DE_MAX_PIECES + 1];
    unit     u[MAXU];
    int      nu;
    int      nsyl;
    int      syl_nuc[MAXS];             /* the unit that is the nucleus of syllable k                */
    bool     cap, func;
    uint8_t  weak_part[DE_MAX_PIECES + 1];      /* a part that bears no stress (a number word's und)        */
    int      nforce;                            /* the parts the caller divided the word into, or 0         */
    int      force_from[DE_MAX_PIECES + 1];
    const clarus_langdata *L;
} dword;

/* ---- letters ----------------------------------------------------------------------------------- */

#define A_UML 0xE4
#define O_UML 0xF6
#define U_UML 0xFC
#define SS    0xDF

static bool isv(int c)
{
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y' || c == A_UML ||
           c == O_UML || c == U_UML;
}

/* Normalizes a Windows-1252 letter to German lowercase; maps foreign accents to their plain letter. */
static int norm(int c)
{
    if (c >= 'A' && c <= 'Z')
        c += 'a' - 'A';
    if ((c >= 'a' && c <= 'z') || c == A_UML || c == O_UML || c == U_UML || c == SS)
        return c;
    if (c >= 0xE0 && c <= 0xE5)
        return 'a';
    if (c == 0xE6)
        return A_UML;
    if (c == 0xE7)
        return 'c';
    if (c >= 0xE8 && c <= 0xEB)
        return 'e';
    if (c >= 0xEC && c <= 0xEF)
        return 'i';
    if (c == 0xF1)
        return 'n';
    if (c >= 0xF2 && c <= 0xF5)
        return 'o';
    if (c == 0x9C)
        return O_UML;
    if (c >= 0xF9 && c <= 0xFB)
        return 'u';
    if (c == 0xFD || c == 0xFF)
        return U_UML;
    return 0;
}

static int at(const dword *w, int i)
{
    return i >= 0 && i < w->n ? w->Lt[i] : 0;
}

static bool mstart(const dword *w, int i)              /* a piece (or the word) begins at letter i */
{
    return i == 0 || (i < w->n && w->mb[i]);
}

static bool eq(const dword *w, int from, int to, const char *s)
{
    size_t k = strlen(s);

    if (from < 0 || to > w->n || (size_t)(to - from) != k)
        return false;
    for (size_t i = 0; i < k; i++)
        if (w->Lt[from + (int)i] != (uint8_t)s[i])
            return false;
    return true;
}

/* ---- the classes of prefixes (Eisenberg 2020, the structure of the word) ---------------------- */

/* Prefixes that do not take primary stress: inseparable verbal prefixes (be-, ge-, er-, ver-, zer-,
   ent-, emp-), Latinate prefixes before a stem (pro-, kon-, kom-, re-, de-, dis-), inseparable
   prepositional prefixes (wider-, unter-, wieder-), and non-noun über- and hinter- (Eisenberg 2020). */
static bool prefix_weak(const dword *w, int from, int to)
{
    static const char *const list[] = { "be", "ge", "er", "ver", "zer", "ent", "emp", "pro", "kon", "kom",
                                        "re", "de", "dis", "wider", "unter", "wieder" };
    static const char *const verbal[] = { "\xFC" "ber", "hinter" };

    for (size_t i = 0; i < sizeof list / sizeof *list; i++)
        if (eq(w, from, to, list[i]))
            return true;
    if (!w->cap && ON(DE_C_VERBAL_PREFIX))
        for (size_t i = 0; i < sizeof verbal / sizeof *verbal; i++)
            if (eq(w, from, to, verbal[i]))
                return true;
    return false;
}

/* ---- the division ------------------------------------------------------------------------------- */

/* An inseparable prefix is one only before a stem that has a vowel of its own, once the ending of the word
   is taken off: gehen, gebe, geht, erste, Berg, Ente have the letters of a prefix and no prefix (Eisenberg
   2020 on the structure of the word). Such a piece is a part of the stem. */
static void fix_prefixes(dword *w)
{
    static const char *const weak[] = { "ge", "be", "er", "ver", "zer", "ent", "emp" };
    static const char *const ending[] = { "ten", "en", "es", "em", "er", "st", "te", "e", "t", "n", "s" };

    if (!ON(DE_C_PREFIX_STEM))
        return;
    for (int k = 0; k < w->m.n; k++) {
        de_piece *p = &w->m.piece[k];
        int e = w->n, r_end, best = 0;
        bool is_weak = false, vowel = false;

        if (p->kind != DE_P_PRE)
            continue;
        for (size_t i = 0; i < sizeof weak / sizeof *weak; i++)
            if (eq(w, p->from, p->to, weak[i]))
                is_weak = true;
        if (!is_weak)
            continue;
        for (int j = k + 1; j < w->m.n; j++)
            if (w->m.piece[j].first) {
                e = w->m.piece[j].from;
                break;
            }
        for (size_t i = 0; i < sizeof ending / sizeof *ending; i++) {
            int l = (int)strlen(ending[i]);

            if (l > best && e - p->to > l && eq(w, e - l, e, ending[i]))
                best = l;
        }
        r_end = e - best;
        for (int j = p->to; j < r_end; j++)
            if (isv(w->Lt[j]))
                vowel = true;
        if (vowel)
            continue;
        p->kind = DE_P_STEM;
        if (k + 1 < w->m.n && !w->m.piece[k + 1].first) {
            p->to = w->m.piece[k + 1].to;
            for (int j = k + 1; j + 1 < w->m.n; j++)
                w->m.piece[j] = w->m.piece[j + 1];
            w->m.n--;
        } else {
            p->to = (uint8_t)e;
        }
    }
}

/* Returns 0, or CLARUS_E_NOMEM when the division of the word had no scratch memory. */
static int analyse(dword *w)
{
    if (w->nforce > 0) {
        /* the caller gave the parts: each is one stem piece and one part of a compound */
        w->m.n = 0;
        for (int k = 0; k < w->nforce && w->m.n < DE_MAX_PIECES; k++) {
            de_piece *p = &w->m.piece[w->m.n++];

            p->from = (uint8_t)w->force_from[k];
            p->to = (uint8_t)(k + 1 < w->nforce ? w->force_from[k + 1] : w->n);
            p->kind = DE_P_STEM;
            p->first = 1;
        }
    } else {
        if (de_morph_split(de_morph_pack_lookup, w->L, &de_morph_default, w->Lt, (size_t)w->n, &w->m) < 0)
            return CLARUS_E_NOMEM;
        fix_prefixes(w);
    }
    memset(w->mb, 0, sizeof w->mb);
    w->nparts = 0;
    for (int k = 0; k < w->m.n; k++) {
        const de_piece *p = &w->m.piece[k];

        if (p->from > 0)
            w->mb[p->from] = 1;
        if (p->first) {
            w->part_from[w->nparts] = p->from;
            if (w->nparts > 0)
                w->part_to[w->nparts - 1] = p->from;
            w->nparts++;
        }
        for (int i = p->from; i < p->to; i++) {
            w->pk[i] = p->kind;
            w->part[i] = (uint8_t)(w->nparts > 0 ? w->nparts - 1 : 0);
        }
    }
    if (w->nparts == 0) {
        w->nparts = 1;
        w->part_from[0] = 0;
    }
    w->part_to[w->nparts - 1] = w->n;
    return 0;
}

/* ---- letters to units ------------------------------------------------------------------------ */

static void put(dword *w, const char *sym, int src, int src_end, int nuc, int len, int letter)
{
    unit *u;

    if (w->nu >= MAXU)
        return;
    u = &w->u[w->nu++];
    memset(u, 0, sizeof *u);
#ifdef __KERNEL__
    strscpy_pad(u->s, sym, sizeof u->s);    /* the kernel's: at most 3 bytes, the rest zeros */
#else
    strncpy(u->s, sym, 3);
#endif
    u->nuc = (uint8_t)nuc;
    u->src = (uint8_t)src;
    u->src_end = (uint8_t)src_end;
    u->len = (uint8_t)len;
    u->letter = (uint8_t)letter;
}

/* How many consonants follow a vowel that ends at letter i, within its piece: none (a vowel or the end
   of the piece follows at once), one followed by a vowel, one at the end of the piece, or two or more.
   *h is set when a lengthening h follows. */
enum { C_NONE = 0, C_OPEN1 = 1, C_MANY = 2, C_END1 = 3 };

static int after_vowel(const dword *w, int i, bool *h)
{
    int count = 0, j = i;

    *h = false;
    if (at(w, j) == 'h' && !mstart(w, j)) {
        *h = true;
        return C_NONE;
    }
    if (ON(DE_C_STOP_END) && j < w->n && !mstart(w, j) && (at(w, j) == 'b' || at(w, j) == 'd' || at(w, j) == 'g')) {
        /* a stop and an inflectional t or s that end the piece (lebt, Krebs, Obst): one consonant of the stem */
        int r = j + 1, re = j + 1;

        while (re < w->n && !mstart(w, re))
            re++;
        if ((re - r == 1 && (at(w, r) == 't' || at(w, r) == 's')) ||
            (re - r == 2 && at(w, r) == 's' && at(w, r + 1) == 't'))
            return C_END1;
    }
    if (ON(DE_C_ERD) && at(w, j - 1) == 'e' && at(w, j) == 'r' && at(w, j + 1) == 'd' && j + 1 < w->n && !mstart(w, j + 1))
        return C_OPEN1;                                 /* Erde, werden, Pferd: e before rd is long */
    {
        int c = at(w, j);

        /* a b, d or g that the ending -t or -s makes a final stop of: the stem's single consonant */
        if (ON(DE_C_STOP_END) && (c == 'b' || c == 'd' || c == 'g') && !mstart(w, j)) {
            int a1 = at(w, j + 1), a2 = at(w, j + 2), a3 = at(w, j + 3);
            bool t1 = (a1 == 't' || a1 == 's') && (j + 2 >= w->n || mstart(w, j + 2));
            bool t2 = ((a1 == 's' && a2 == 't') || (a1 == 't' && a2 == 's')) && (j + 3 >= w->n || mstart(w, j + 3));

            (void)a3;
            if ((t1 || t2) && !(c == 'd' && a1 == 't'))
                return C_END1;
        }
    }
    while (j < w->n && !mstart(w, j) && !isv(at(w, j))) {
        int c = at(w, j), d = at(w, j + 1), e = at(w, j + 2);
        int step = 1, add = 1;

        if (c == 's' && d == 'c' && e == 'h') { step = 3; add = ON(DE_C_SCH_TWO) ? 2 : 1; }
        else if (c == 'c' && d == 'h' && e != 's') {
            step = 2;
            add = ON(DE_C_ACH_U) ? (at(w, j - 1) == 'u' && j == i ? 1 : 2) : 1;
        }
        else if (c == 'c' && d == 'k') { step = 2; add = 2; }
        else if (c == 't' && d == 'z') { step = 2; add = 2; }
        else if (c == 'p' && d == 'f') { step = 2; add = 2; }
        else if ((c == 'p' || c == 't' || c == 'r' || c == 's') && d == 'h') { step = 2; add = 1; }
        else if (c == 'x' || c == 'q') { add = 2; }
        else if (d == c && c != 'h') { step = 2; add = 2; }
        count += add;
        j += step;
        if (count >= 2)
            return C_MANY;
    }
    if (count == 0)
        return C_NONE;
    if (j >= w->n || mstart(w, j))
        return C_END1;
    return C_OPEN1;
}

/* The sounds of a vowel group. */
static void vowel(dword *w, int *pi)
{
    int i = *pi, c = at(w, i), d = at(w, i + 1);
    bool h = false;
    bool same = !mstart(w, i + 1);
    /* beide and its inflections start with ei, not a be- prefix. */
    if (i == 1 && eq(w, 0, 4, "beid"))
        same = true;
    int len, end = i + 1;
    const char *lo = NULL, *sh = NULL;

    if (same && ((c == 'e' || c == 'a') && (d == 'i' || d == 'y'))) {
        put(w, "aj", i, i + 2, 1, LEN_FIXED, 0);
        *pi = i + 2;
        return;
    }
    if (same && ((c == 'e' && d == 'u') || (c == A_UML && d == 'u'))) {
        put(w, "oj", i, i + 2, 1, LEN_FIXED, 0);
        *pi = i + 2;
        return;
    }
    if (same && c == 'a' && d == 'u') {
        put(w, "aw", i, i + 2, 1, LEN_FIXED, 0);
        *pi = i + 2;
        return;
    }
    if (ON(DE_C_ION_GLIDE) && c == 'i' && d == 'o' && at(w, i + 2) == 'n' && i > 0 && !isv(at(w, i - 1)) &&
        at(w, i - 1) != 't' && (i + 3 >= w->n || mstart(w, i + 3))) {
        put(w, "j", i, i + 1, 0, 0, 0);             /* -ion after a consonant: the glide of Million */
        *pi = i + 1;
        return;
    }
    if (same && c == 'i' && d == 'e') {
        put(w, "i", i, i + 2, 1, LEN_FIXED, 'i');
        *pi = at(w, i + 2) == 'h' && !mstart(w, i + 2) ? i + 3 : i + 2;
        return;
    }
    if (same && d == c && (c == 'a' || c == 'e' || c == 'o')) {
        char s[2] = { (char)c, 0 };

        put(w, s, i, i + 2, 1, LEN_FIXED, c);
        *pi = i + 2;
        return;
    }
    switch (after_vowel(w, i + 1, &h)) {
    case C_NONE: case C_OPEN1: len = LEN_LONG; break;
    case C_END1: len = LEN_CLOSED; break;
    default: len = LEN_SHORT; break;
    }
    switch (c) {
    case 'a': lo = "a"; sh = "A"; break;
    case 'e': lo = "e"; sh = "E"; break;
    case 'i': lo = "i"; sh = "I"; break;
    case 'o': lo = "o"; sh = "O"; break;
    case 'u': lo = "u"; sh = "U"; break;
    case A_UML: lo = "E:"; sh = "E"; break;
    case O_UML: lo = "oe"; sh = "OE"; break;
    default: lo = "y"; sh = "Y"; break;          /* ü and y */
    }
    if (h) {
        end = i + 2;                /* the lengthening h is read with the vowel and not sounded */
        len = LEN_LONG;
    }
    put(w, len == LEN_SHORT ? sh : lo, i, end, 1, len, c);
    *pi = end;
}

static bool front_vowel(int c)
{
    return c == 'e' || c == 'i' || c == A_UML || c == O_UML || c == U_UML || c == 'y';
}

/* A b, d or g that begins a piece, or that stands before l or r and a vowel, is the beginning of a syllable
   and is voiced (Brot, Drei, Glas, Gnade, Zebra). `at` is the letter after it. */
static bool onset_cluster(const dword *w, int at_i, bool piece_start)
{
    int c = at(w, at_i);

    if (piece_start)
        return c != 0;
    return (c == 'l' || c == 'r') && isv(at(w, at_i + 1)) && !mstart(w, at_i + 1);
}

static void g2p(dword *w)
{
    int i = 0, n = w->n;

    w->nu = 0;
    while (i < n) {
        int c = w->Lt[i], d = at(w, i + 1), e = at(w, i + 2), f = at(w, i + 3);
        bool ms = mstart(w, i);
        bool d_in = !mstart(w, i + 1);       /* the next letter is in the same piece */

        if (isv(c)) {
            if (c == 'y' && ms && isv(d) && d_in) {
                put(w, "j", i, i + 1, 0, 0, 0);
                i++;
                continue;
            }
            vowel(w, &i);
            continue;
        }
        switch (c) {
        case 'b': {
            int adv = d == 'b' && d_in ? 2 : 1;
            int nx = at(w, i + adv);
            bool coda = i + adv >= n || mstart(w, i + adv) || !isv(nx);

            if (coda && onset_cluster(w, i + adv, ms))
                coda = false;

            put(w, coda ? "p" : "b", i, i + adv, 0, 0, 0);
            i += adv;
            break;
        }
        case 'c':
            if (d == 'h' && d_in) {
                if (e == 's' && !mstart(w, i + 2) && f != 'c') {        /* chs */
                    put(w, "k", i, i + 2, 0, 0, 0);
                } else if (ms && (e == 'a' || e == 'o' || e == 'u' || e == 'l' || e == 'r')) {
                    put(w, "k", i, i + 2, 0, 0, 0);
                } else if (!ms && e == 'e' && f == 'n' && i + 4 == n && w->cap) {
                    put(w, "X", i, i + 2, 0, 0, 0);                       /* the diminutive -chen of a noun */
                } else {
                    int p = at(w, i - 1);
                    bool back = !ms && (p == 'a' || p == 'o' || p == 'u');

                    put(w, back ? "x" : "X", i, i + 2, 0, 0, 0);
                }
                i += 2;
                break;
            }
            if (d == 'k' && d_in) {
                put(w, "k", i, i + 2, 0, 0, 0);
                i += 2;
                break;
            }
            put(w, front_vowel(d) ? "T" : "k", i, i + 1, 0, 0, 0);
            i++;
            break;
        case 'd': {
            int adv = 1;
            bool coda;

            if (d == 's' && e == 'c' && f == 'h') {
                put(w, "J", i, i + 4, 0, 0, 0);
                i += 4;
                break;
            }
            if (d == 't' && d_in) {
                put(w, "t", i, i + 2, 0, 0, 0);
                i += 2;
                break;
            }
            if (d == 'd' && d_in)
                adv = 2;
            coda = i + adv >= n || mstart(w, i + adv) || !isv(at(w, i + adv));
            if (coda && onset_cluster(w, i + adv, ms))
                coda = false;
            put(w, coda ? "t" : "d", i, i + adv, 0, 0, 0);
            i += adv;
            break;
        }
        case 'f': {
            int adv = d == 'f' && d_in ? 2 : 1;

            put(w, "f", i, i + adv, 0, 0, 0);
            i += adv;
            break;
        }
        case 'g': {
            int adv = d == 'g' && d_in ? 2 : 1;
            bool coda = i + adv >= n || mstart(w, i + adv) || !isv(at(w, i + adv));

            if (coda && onset_cluster(w, i + adv, ms))
                coda = false;
            put(w, coda ? "k" : "g", i, i + adv, 0, 0, 0);
            i += adv;
            break;
        }
        case 'h':
            if (isv(d) || ms)
                put(w, "h", i, i + 1, 0, 0, 0);
            i++;
            break;
        case 'j':
            put(w, "j", i, i + 1, 0, 0, 0);
            i++;
            break;
        case 'k': {
            int adv = d == 'k' && d_in ? 2 : 1;

            put(w, "k", i, i + adv, 0, 0, 0);
            i += adv;
            break;
        }
        case 'l': {
            int adv = d == 'l' && d_in ? 2 : 1;

            put(w, "l", i, i + adv, 0, 0, 0);
            i += adv;
            break;
        }
        case 'm': {
            int adv = d == 'm' && d_in ? 2 : 1;

            put(w, "m", i, i + adv, 0, 0, 0);
            i += adv;
            break;
        }
        case 'n':
            if (d == 'g' && d_in) {
                put(w, "G", i, i + 2, 0, 0, 0);
                i += 2;
                break;
            }
            if (d == 'k' && d_in) {
                put(w, "G", i, i + 1, 0, 0, 0);
                i++;
                break;
            }
            {
                int adv = d == 'n' && d_in ? 2 : 1;

                put(w, "n", i, i + adv, 0, 0, 0);
                i += adv;
            }
            break;
        case 'p':
            if (d == 'f' && d_in) {
                put(w, "P", i, i + 2, 0, 0, 0);
                i += 2;
            } else if (d == 'h' && d_in) {
                put(w, "f", i, i + 2, 0, 0, 0);
                i += 2;
            } else {
                int adv = d == 'p' && d_in ? 2 : 1;

                put(w, "p", i, i + adv, 0, 0, 0);
                i += adv;
            }
            break;
        case 'q':
            put(w, "k", i, i + 1, 0, 0, 0);
            put(w, "v", i, i + 1, 0, 0, 0);
            i += d == 'u' && d_in ? 2 : 1;
            break;
        case 'r': {
            int adv = (d == 'r' || d == 'h') && d_in ? 2 : 1;

            put(w, "r", i, i + adv, 0, 0, 0);
            i += adv;
            break;
        }
        case 's':
            if (d == 'c' && e == 'h' && (d_in || (i == 2 && at(w, 0) == 'l' && at(w, 1) == O_UML))) {
                put(w, "S", i, i + 3, 0, 0, 0);
                i += 3;
                break;
            }
            if (ms && (d == 'p' || d == 't') && d_in) {
                put(w, "S", i, i + 1, 0, 0, 0);
                w->u[w->nu - 1].ons = 1;
                i++;
                break;
            }
            if (d == 's' && d_in) {
                put(w, "s", i, i + 2, 0, 0, 0);
                i += 2;
                break;
            }
            put(w, isv(d) && d_in ? "z" : "s", i, i + 1, 0, 0, 0);
            i++;
            break;
        case SS:
            put(w, "s", i, i + 1, 0, 0, 0);
            i++;
            break;
        case 't':
            if (d == 's' && e == 'c' && f == 'h') {
                put(w, "C", i, i + 4, 0, 0, 0);
                i += 4;
                break;
            }
            if (d == 'z' && d_in) {
                put(w, "T", i, i + 2, 0, 0, 0);
                i += 2;
                break;
            }
            if (d == 'h' && d_in) {
                put(w, "t", i, i + 2, 0, 0, 0);
                i += 2;
                break;
            }
            if (d == 'i' && (e == 'o' || e == 'a') && !ms && d_in && !mstart(w, i + 2)) {
                put(w, "T", i, i + 1, 0, 0, 0);
                put(w, "j", i + 1, i + 2, 0, 0, 0);
                i += 2;
                break;
            }
            {
                int adv = d == 't' && d_in ? 2 : 1;

                put(w, "t", i, i + adv, 0, 0, 0);
                i += adv;
            }
            break;
        case 'v': {
            int p = at(w, i - 1);
            bool medial = !ms && (isv(p) || p == 'l' || p == 'r' || p == 'n');

            put(w, medial ? "v" : "f", i, i + 1, 0, 0, 0);
            i++;
            break;
        }
        case 'w':
            put(w, "v", i, i + 1, 0, 0, 0);
            i++;
            break;
        case 'x':
            put(w, "k", i, i + 1, 0, 0, 0);
            put(w, "s", i, i + 1, 0, 0, 0);
            i++;
            break;
        case 'z': {
            int adv = d == 'z' && d_in ? 2 : 1;

            put(w, "T", i, i + adv, 0, 0, 0);
            i += adv;
            break;
        }
        default:
            i++;
            break;
        }
    }
    /* -ig before a consonant or the end of a piece, and before the suffixes -keit and -lich: the
       ich-sound (Kohler 1999) */
    for (int k = 0; k + 1 < w->nu; k++) {
        unit *a = &w->u[k], *b = &w->u[k + 1];

        if (a->nuc && a->letter == 'i' && b->s[0] == 'k' && b->s[1] == 0 && b->src_end == b->src + 1 &&
            at(w, b->src) == 'g') {
            int nx = at(w, b->src_end);

            if (b->src_end >= n || mstart(w, b->src_end) || nx == 'k' || nx == 'l' || nx == 's' || nx == 't') {
                strcpy(b->s, "X");
                if (a->len == LEN_LONG || a->len == LEN_CLOSED)
                    strcpy(a->s, "I");
                a->len = LEN_FIXED;
            }
        }
    }
}

/* ---- syllables ------------------------------------------------------------------------------- */

static bool obstruent(const char *s)
{
    return strchr("pbtdkgfvS", s[0]) != NULL && s[1] == 0;
}

static bool liquid(const char *s)
{
    return (s[0] == 'l' || s[0] == 'r') && s[1] == 0;
}

/* A cluster of two consonants that may begin a syllable between vowels. */
static bool onset2(const unit *a, const unit *b)
{
    if (a->s[1] != 0 || b->s[1] != 0)
        return false;
    if (obstruent(a->s) && liquid(b->s) && a->s[0] != 'v')
        return true;
    if (a->s[0] == 'S' && strchr("mnv", b->s[0]) != NULL)
        return true;
    if (a->s[0] == 'k' && b->s[0] == 'v')
        return true;
    if ((a->s[0] == 'l' || a->s[0] == 'T') && b->s[0] == 'j')           /* Million, Optionen */
        return true;
    return false;
}

/* Gives every unit its syllable: the nuclei are the syllables, a consonant before the first nucleus
   belongs to the first, one after the last to the last, and a cluster between two is cut before its
   longest legal onset (a single consonant; two that make an obstruent and a liquid; st before a
   vowel). */
static void syllabify(dword *w)
{
    int nuc[MAXS], nn = 0, k;

    for (k = 0; k < w->nu && nn < MAXS; k++)
        if (!w->u[k].dead && w->u[k].nuc)
            nuc[nn++] = k;
    w->nsyl = nn;
    for (k = 0; k < nn; k++)
        w->syl_nuc[k] = nuc[k];
    if (nn == 0)
        return;
    for (k = 0; k < w->nu; k++)
        w->u[k].syl = 0;
    for (k = 0; k < nn; k++)
        w->u[nuc[k]].syl = (uint8_t)k;
    for (int s = 0; s + 1 < nn; s++) {
        int a = nuc[s], b = nuc[s + 1];
        int cl = 0, idx[MAXU], onset;

        for (k = a + 1; k < b; k++)
            if (!w->u[k].dead)
                idx[cl++] = k;
        if (cl == 0)
            continue;
        if (cl >= 2 && onset2(&w->u[idx[cl - 2]], &w->u[idx[cl - 1]]))
            onset = 2;
        else if (cl >= 2 && strcmp(w->u[idx[cl - 2]].s, "s") == 0 && strcmp(w->u[idx[cl - 1]].s, "t") == 0)
            onset = 2;
        else
            onset = 1;
        if (w->nforce > 0 && mstart(w, w->u[b].src) && w->u[b].src > 0)
            onset = 0;                                  /* a marked part that begins with a vowel takes none of the consonants
                                                           before it: each part of a compound is a phonological word of its
                                                           own, and no syllable crosses into it (Wiese 1996, ch. 3) */
        for (int j = 1; j < cl; j++)
            if (mstart(w, w->u[idx[j]].src)) {          /* the consonants a piece begins with are its onset */
                if (cl - j > onset)
                    onset = cl - j;
                break;
            }
        /* Intervocalic ng closes the first syllable (Einstellungen). */
        if (cl == 1 && strcmp(w->u[idx[0]].s, "G") == 0)
            onset = 0;
        while (onset < cl && onset > 0 && w->u[idx[cl - onset - 1]].ons)
            onset++;
        for (k = 0; k < cl - onset; k++)
            w->u[idx[k]].syl = (uint8_t)s;
        for (; k < cl; k++)
            w->u[idx[k]].syl = (uint8_t)(s + 1);
    }
    for (k = nuc[nn - 1] + 1; k < w->nu; k++)
        w->u[k].syl = (uint8_t)(nn - 1);
}

/* ---- stress ------------------------------------------------------------------------------------- */

/* The first syllable whose nucleus's letters begin in [from, to); -1 if none. */
static int syl_from(const dword *w, int from, int to)
{
    for (int s = 0; s < w->nsyl; s++) {
        const unit *u = &w->u[w->syl_nuc[s]];

        if (u->src >= from && u->src < to)
            return s;
    }
    return -1;
}

static int syl_count_in(const dword *w, int from, int to)
{
    int c = 0;

    for (int s = 0; s < w->nsyl; s++) {
        const unit *u = &w->u[w->syl_nuc[s]];

        if (u->src >= from && u->src < to)
            c++;
    }
    return c;
}

/* A pronominal adverb: da- or dar- (wo-, wor-) and a preposition, whose stress is on the preposition
   (Eisenberg 2013, the pronominal adverbs). The length of the prefix, or 0. */
static int pronominal_prefix(const dword *w, int from, int to)
{
    static const char *const pre[] = { "dar", "da", "wor", "wo", "war" };

    for (size_t i = 0; i < sizeof pre / sizeof *pre; i++) {
        int pl = (int)strlen(pre[i]);

        if (ON(DE_C_PRONOMINAL) && to - from > pl + 1 && eq(w, from, from + pl, pre[i]) &&
            de_is_preposition(w->L, w->Lt + from + pl, (size_t)(to - from - pl)))
            return pl;
    }
    return 0;
}

/* Does the part [from, to) end in a suffix that bears the stress (a loan suffix), looking through an
   inflectional ending, and which syllable is that? -1 if not. Eisenberg 2020 on word stress: -ion, -ität,
   -ieren, -ik, -ur, -ei, -ist, -ant, -ent, -ie draw the stress to themselves, and -isch draws it to the
   syllable before it. */
static int loan_suffix_syl(const dword *w, int from, int to)
{
    static const struct { const char *s; int shift; int before; } suf[] = {
        { "ion", 0, 1 }, { "ität", 0, 1 }, { "ier", 0, 1 }, { "ik", 0, 1 }, { "ur", 0, 1 }, { "ei", 0, 1 },
        { "ist", 0, 1 }, { "ant", 0, 1 }, { "ent", 0, 1 }, { "ie", 0, 1 }, { "ia", 0, 1 }, { "isch", -1, 2 }
    };
    size_t nsuf = sizeof suf / sizeof *suf - (ON(DE_C_ISCH) ? 0 : 1);
    static const char *const infl[] = { "", "e", "en", "er", "es", "s", "n", "em", "t", "te", "ten" };

    for (size_t a = 0; a < sizeof infl / sizeof *infl; a++) {
        int il = (int)strlen(infl[a]);

        if (il > 0 && !eq(w, to - il, to, infl[a]))
            continue;
        for (size_t b = 0; b < nsuf; b++) {
            int sl = (int)strlen(suf[b].s);
            int start = to - il - sl;

            if (start < from || !eq(w, start, start + sl, suf[b].s))
                continue;
            if (!ON(DE_C_IA) && strcmp(suf[b].s, "ia") == 0)
                continue;
            {
                bool at_unit = false;               /* the suffix begins where a sound does, not inside a diphthong (zweier) */

                for (int k = 0; k < w->nu; k++)
                    if (w->u[k].src == start)
                        at_unit = true;
                if (!at_unit)
                    continue;
            }
            if (syl_count_in(w, from, start) < suf[b].before)
                continue;                       /* the suffix is the whole stem: nothing to draw it from */
            for (int s = 0; s < w->nsyl; s++) {
                const unit *u = &w->u[w->syl_nuc[s]];

                if (u->src >= start && u->src < to - il)
                    return s + suf[b].shift;
            }
        }
    }
    return -1;
}

/* Gives every syllable of the word its digit. */
static void stress(dword *w)
{
    int digit[MAXS];

    for (int s = 0; s < w->nsyl; s++)
        digit[s] = 0;
    if (w->nsyl == 0)
        return;
    for (int p = 0; p < w->nparts; p++) {
        int from = w->part_from[p], to = w->part_to[p];
        int stem_from = from, ps, first_pre_syl = -1, ls;
        bool sep_prefix = false;

        bool pron = false;

        if (p == 0) {
            int pl = pronominal_prefix(w, from, to);

            if (pl > 0) {
                stem_from = from + pl;              /* da(r)- and a preposition: the stress is on the preposition */
                pron = true;
            }
        }
        for (int k = 0; k < w->m.n && !pron; k++) {
            const de_piece *pc = &w->m.piece[k];

            if (pc->from < from || pc->from >= to)
                continue;
            if (pc->kind != DE_P_PRE || pc->from != stem_from)
                break;
            if (!prefix_weak(w, pc->from, pc->to) && syl_count_in(w, pc->from, pc->to) > 0 &&
                syl_count_in(w, pc->to, to) > 0) {
                sep_prefix = true;
                if (first_pre_syl < 0)
                    first_pre_syl = syl_from(w, pc->from, pc->to);
            }
            stem_from = pc->to;
        }
        if (stem_from == from && p == 0) {
            int pl = pronominal_prefix(w, from, to);

            if (pl > 0)
                stem_from = from + pl;
        }
        if (w->nforce > 0 && p < w->nforce && w->weak_part[p])
            continue;
        ps = syl_from(w, stem_from, to);
        if (ps < 0)
            ps = syl_from(w, from, to);
        if (ps < 0)
            continue;
        ls = loan_suffix_syl(w, stem_from, to);
        if (ls >= 0) {
            ps = ls;
            sep_prefix = false;
        }
        if (p == 0) {
            if (sep_prefix && first_pre_syl >= 0) {
                digit[first_pre_syl] = 1;
                if (digit[ps] == 0)
                    digit[ps] = 2;
            } else {
                digit[ps] = 1;
            }
        } else if (digit[ps] == 0) {
            digit[ps] = 2;
        }
    }
    {
        int first = syl_from(w, 0, w->n), pri = -1;

        for (int s = 0; s < w->nsyl; s++)
            if (digit[s] == 1) {
                pri = s;
                break;
            }
        if (first >= 0 && pri >= 2 && digit[first] == 0) {
            const de_piece *pc = &w->m.piece[0];

            if (!(pc->kind == DE_P_PRE && prefix_weak(w, pc->from, pc->to)))
                digit[first] = 2;
        }
    }
    /* Lexical stress overrides apparent prefixes and productive endings.
       The entry is a stem so its inflections inherit the same stress. */
    static const struct { const char *stem; uint8_t primary; } stems[] = {
        { "arbeit", 0 }, { "beid", 0 }, { "zur\xFC""ck", 1 }, { "kalender", 1 },
        { "nat\xFCrlich", 1 }, { "minut", 1 }, { "berlin", 1 }, { "computer", 1 },
        { "men\xFC", 1 }, { "internet", 0 }, { "familie", 1 }, { "direkt", 1 },
        { "zusammen", 1 }, { "vorbei", 1 }, { "nachdem", 1 }
    };
    for (size_t j = 0; j < sizeof stems / sizeof stems[0]; j++) {
        int len = (int)strlen(stems[j].stem);
        if (stems[j].primary >= w->nsyl || !eq(w, 0, len, stems[j].stem))
            continue;
        for (int s = 0; s < w->nsyl; s++)
            if (digit[s] == 1 || s < 2)
                digit[s] = 0;
        digit[stems[j].primary] = 1;
        break;
    }
    if (w->nsyl >= 2 && (eq(w, w->n - 3, w->n, "mal") || eq(w, w->n - 4, w->n, "mals")) &&
        digit[0] == 1 && !eq(w, 0, w->n, "normal"))
        digit[w->nsyl - 1] = 2;
    for (int s = 0; s < w->nsyl; s++)
        w->u[w->syl_nuc[s]].stress = (uint8_t)digit[s];
}

/* ---- what the stress decides --------------------------------------------------------------------- */

static void short_form(unit *u)
{
    switch (u->letter) {
    case 'a': strcpy(u->s, "A"); break;
    case 'e': strcpy(u->s, "E"); break;
    case 'i': strcpy(u->s, "I"); break;
    case 'o': strcpy(u->s, "O"); break;
    case 'u': strcpy(u->s, "U"); break;
    case A_UML: strcpy(u->s, "E"); break;
    case O_UML: strcpy(u->s, "OE"); break;
    default: strcpy(u->s, "Y"); break;
    }
}

/* Closed-syllable vowels stay long when stressed (Tag) and shorten in unstressed suffixes,
   monosyllabic function words, and prefixes (Wiese 1996); optional DE_C_* flags control refinements. */
static void finish_vowels(dword *w, unsigned flags)
{
    bool func1 = (flags & DE_WG_FUNC) != 0 && w->nsyl == 1;

    for (int k = 0; k < w->nu; k++) {
        unit *u = &w->u[k];
        int kind;
        bool r_next, last_r;

        if (!u->nuc || u->letter == 0 || u->len == LEN_FIXED)
            continue;
        /* Length belongs to the stem, even before an inflection or
           inside a compound. The spelling alone is ambiguous here. */
        int j = u->src;
        if (u->letter == 'a') {
            if (eq(w, j - 1, j + 3, "nach") || eq(w, j - 1, j + 2, "mal") ||
                eq(w, j - 3, j + 3, "sprach") || eq(w, j - 1, j + 2, "sag") ||
                (j == 1 && eq(w, 0, 2, "da") && pronominal_prefix(w, 0, w->n) > 0)) {
                strcpy(u->s, "a");
                continue;
            }
            if (eq(w, j - 1, j + 4, "datei") || eq(w, j - 2, j + 3, "stadt") ||
                eq(w, j - 3, j + 2, "monat") || eq(w, j - 1, j + 4, "kalen") ||
                eq(w, j - 1, j + 3, "nat\xFC") || eq(w, 0, w->n, "aber") || eq(w, 0, w->n, "etwas")) {
                strcpy(u->s, "A");
                continue;
            }
        }
        if (u->letter == 'e' && (eq(w, j - 2, j + 3, "brech") || eq(w, j - 3, j + 3, "sprech"))) {
            strcpy(u->s, "E");
            continue;
        }
        if (u->letter == 'o' && eq(w, j - 3, j + 2, "schon")) {
            strcpy(u->s, "o");
            continue;
        }
        kind = w->pk[u->src];
        if (ON(DE_C_IG_SHORT) && u->stress == 0 && u->letter == 'i' && k + 2 < w->nu && strcmp(w->u[k + 1].s, "g") == 0 &&
            w->u[k + 2].nuc) {
            strcpy(u->s, "I");                          /* the suffix -ig- before a vowel */
            continue;
        }
        if (u->len == LEN_CLOSED) {
            bool weakq = u->stress == 0 || (ON(DE_C_FUNC_SHORT) && func1) || (ON(DE_C_PREFIX_SHORT) && kind == DE_P_PRE);

            if (!weakq)
                continue;
            if (ON(DE_C_LONG_AO) && u->stress == 0 && kind != DE_P_PRE && !func1 && w->nsyl > 1 &&
                (u->letter == 'a' || u->letter == O_UML || u->letter == 'o' || u->letter == A_UML))
                continue;                               /* the unstressed a, o and ä of -al, -am, -os keep their length */
            r_next = k + 1 < w->nu && strcmp(w->u[k + 1].s, "r") == 0;
            last_r = r_next && k + 2 == w->nu;
            if (last_r)
                continue;                               /* before a final r the vowel stays long */
            if (r_next && kind == DE_P_PRE && u->letter != 'e')
                continue;                               /* a prefix before r: vor- long, her- short */
            if (u->letter == 'e' && k + 2 == w->nu && (w->u[k + 1].s[0] == 'n' || w->u[k + 1].s[0] == 'm') &&
                w->u[k + 1].s[1] == 0)
                continue;                               /* e before a final n or m */
            short_form(u);
        } else if (ON(DE_C_FINAL_A) && u->stress == 0 && u->letter == 'a' && u->len == LEN_LONG && k + 1 == w->nu && w->nsyl > 1) {
            strcpy(u->s, "A");                          /* a final unstressed a */
        } else if (ON(DE_C_OPEN_A) && u->stress == 0 && u->letter == 'a' && u->len == LEN_LONG && k + 2 < w->nu &&
                   !w->u[k + 1].nuc && w->u[k + 2].nuc && w->u[k + 2].letter != 'e' && w->u[k + 2].letter != 0 && kind != DE_P_PRE) {
            strcpy(u->s, "A");                          /* an unstressed a before a consonant and a full vowel */
        }
    }
}

/* An unstressed e after the stress of its part is a schwa; with an r after it that no vowel follows,
   the vocalised r. A prefix be- or ge- is b@ or g@. */
static void reduce(dword *w)
{
    for (int k = 0; k < w->nu; k++) {
        unit *u = &w->u[k];
        int part, from, to;
        bool after_stress = false;

        if (!u->nuc || u->dead || u->stress != 0 || u->letter != 'e' || u->len == LEN_FIXED)
            continue;
        part = w->part[u->src];
        from = w->part_from[part];
        to = w->part_to[part];
        for (int t = 0; t < u->syl; t++) {
            const unit *v = &w->u[w->syl_nuc[t]];

            if (v->src >= from && v->src < to && (v->stress == 1 || (part > 0 && v->stress == 2)))
                after_stress = true;
        }
        if (w->pk[u->src] == DE_P_PRE && w->nsyl > 1) {
            int ps = u->src;

            while (ps > 0 && !w->mb[ps])
                ps--;
            if (ps == u->src - 1 && u->src_end == ps + 2 && (eq(w, ps, ps + 2, "be") || eq(w, ps, ps + 2, "ge")) &&
                (u->src_end >= w->n || w->mb[u->src_end])) {
                strcpy(u->s, "@");
                continue;
            }
        }
        if (k + 1 < w->nu && strcmp(w->u[k + 1].s, "r") == 0 && !w->u[k + 1].dead && w->pk[u->src] == DE_P_PRE &&
            w->u[k + 1].src_end < w->n && w->mb[w->u[k + 1].src_end] && w->u[k + 1].src >= 2 &&
            (k + 2 >= w->nu || !w->u[k + 2].nuc)) {
            /* a prefix that ends in -er (unter-, uber-, hinter-, wider-): the vocalised r */
            int pe = w->u[k + 1].src_end, ps = u->src;

            while (ps > 0 && !w->mb[ps])
                ps--;
            if (pe - ps >= 4) {
                strcpy(u->s, "R");
                w->u[k + 1].dead = 1;
                continue;
            }
        }
        if (!after_stress || w->pk[u->src] == DE_P_PRE)
            continue;
        if (k + 1 < w->nu && strcmp(w->u[k + 1].s, "r") == 0 && !w->u[k + 1].dead &&
            (k + 2 >= w->nu || !w->u[k + 2].nuc)) {
            strcpy(u->s, "R");
            w->u[k + 1].dead = 1;
            continue;
        }
        strcpy(u->s, "@");
    }
}

/* ---- printing ----------------------------------------------------------------------------------- */

static int print(const dword *w, clarus_buf *out)
{
    int cur = -1;
    char tmp[2];

    for (int k = 0; k < w->nu; k++) {
        const unit *u = &w->u[k];
        size_t sl;

        if (u->dead)
            continue;
        if ((int)u->syl != cur) {
            cur = u->syl;
            tmp[0] = '.';
            tmp[1] = (char)('0' + w->u[w->syl_nuc[cur]].stress);
            if (clarus_buf_append(out, tmp, 2) != 0)
                return CLARUS_E_NOMEM;
        }
        sl = strlen(u->s);
        if (sl > 1) {
            if (clarus_buf_append(out, "'", 1) != 0 || clarus_buf_append(out, u->s, sl) != 0 ||
                clarus_buf_append(out, "'", 1) != 0)
                return CLARUS_E_NOMEM;
        } else if (clarus_buf_append(out, u->s, sl) != 0) {
            return CLARUS_E_NOMEM;
        }
    }
    return 0;
}

static clarus_buf *trace_out;      /* set by de_word_trace: where the units of the word are written, or NULL */

static int word_group(const clarus_langdata *L, const uint8_t *letters, size_t n, unsigned flags, clarus_buf *out);

int de_word_group(const clarus_langdata *L, const uint8_t *letters, size_t n, unsigned flags, clarus_buf *out)
{
    return word_group(L, letters, n, flags, out);
}

/* Produces the word's report group plus a per-syllable trace table (`S <TAB> src <TAB> end <TAB>
   symbol <TAB> letter <TAB> stress <TAB> length class`). */
int de_word_trace(const clarus_langdata *L, const uint8_t *letters, size_t n, unsigned flags, clarus_buf *group, clarus_buf *trace)
{
    int rc;

    trace_out = trace;
    rc = word_group(L, letters, n, flags, group);
    trace_out = NULL;
    return rc;
}

static int word_group_with(const clarus_langdata *L, const uint8_t *letters, size_t n, unsigned flags,
                           clarus_buf *out, dword *w)
{
    int rc;

    memset(w, 0, sizeof *w);
    if (n > 0 && letters[0] == '^') {
        /* a word of a number or the name of a letter (num.c, symbol.c): its parts are the parts the caller marked,
           and a part is not divided again */
        w->nforce = 1;
        w->force_from[0] = 0;
    }
    for (size_t i = 0; i < n && w->n < DE_MAX_WORD; i++) {
        int c = norm(letters[i]);

        if (c != 0) {
            w->Lt[w->n++] = (uint8_t)c;
        } else if ((letters[i] == '=' || letters[i] == '~') && w->n > 0 && w->nforce < DE_MAX_PIECES) {
            /* '=' begins a part of a compound, '~' one that bears no stress (num.c) */
            if (w->nforce == 0) {
                w->force_from[0] = 0;
                w->nforce = 1;
            }
            if (letters[i] == '=' && w->nforce > 0 && w->force_from[w->nforce - 1] == w->n)
                continue;                       /* an empty part */
            if (letters[i] == '=')
                w->force_from[w->nforce++] = w->n;
            else
                w->weak_part[w->nforce - 1] = 1;
        }
    }
    if (w->n == 0)
        return CLARUS_E_DATA;
    w->L = L;
    w->cap = (flags & DE_WG_CAP) != 0;
    w->func = (flags & DE_WG_FUNC) != 0;
    if ((rc = analyse(w)) != 0)
        return rc;
    g2p(w);
    syllabify(w);
    if (w->nsyl == 0)
        return CLARUS_E_DATA;
    stress(w);
    if ((flags & DE_WG_WEAK) != 0 && w->nsyl == 1)
        w->u[w->syl_nuc[0]].stress = 0;         /* an unaccented function word of one syllable */
    finish_vowels(w, flags);
    reduce(w);
    syllabify(w);
    if (trace_out != NULL) {
        for (int sy = 0; sy < w->nsyl; sy++) {
            const unit *u = &w->u[w->syl_nuc[sy]];
            char line[96];
            int k = snprintf(line, sizeof line, "S\t%d\t%d\t%s\t%c\t%d\t%d\n", u->src, u->src_end, u->s, u->letter != 0 ? u->letter : '-',
                             u->stress, u->len);

            if (k > 0 && clarus_buf_append(trace_out, line, (size_t)k) != 0)
                return CLARUS_E_NOMEM;
        }
    }
    return print(w, out);
}

/* The word's dword is on the scratch stack (base/scratch.h). */
static int word_group(const clarus_langdata *L, const uint8_t *letters, size_t n, unsigned flags,
                      clarus_buf *out)
{
    size_t mark = clarus_scratch_mark();
    dword *w = CLARUS_SCRATCH_NEW(dword, 1);
    int rc = w != NULL ? word_group_with(L, letters, n, flags, out, w) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* ---- the hook ----------------------------------------------------------------------------------- */

static int set_from_text(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *s, size_t n)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_pron p;
    int rc = clarus_pron_parse_as(L, CLARUS_PRON_REPORT, s, n, &p, clarus_front_arena(fe));

    if (rc < 0)
        return rc;
    if (rc == 0)
        return CLARUS_E_INTERNAL;
    return clarus_front_set_pron(fe, u, word, &p);
}

/* Completes an annotated pronunciation that omitted syllable boundaries or stress marks: preserves
   given syllables, inserts missing syllable cuts via Maximal Onset, and places primary stress on
   the first long or closed syllable (or final syllable if all are open and short) when no stress was given. */
static bool is_nucleus(const clarus_langdata *L, uint16_t id)
{
    uint8_t k = id < L->inv.nphoneme ? L->inv.phoneme[id].klass : 0;

    return k == CLARUS_CL_VOWEL || k == CLARUS_CL_DIPHTHONG || k == CLARUS_CL_SYLLABIC;
}

enum { MAXP = 96 };

/* complete_given's large temporaries, on the scratch stack (base/scratch.h) */
struct given_tmp {
    uint16_t ph[MAXP];
    uint8_t  mk[MAXP], syl_of[MAXP];
    int      nuc[MAXS], first[MAXS + 1], stress[MAXS];
};

static int complete_given_with(clarus_front *fe, const clarus_pron *g, clarus_buf *out, struct given_tmp *t)
{
    const clarus_langdata *L = clarus_front_data(fe);
    uint16_t *ph = t->ph;
    uint8_t *mk = t->mk, *syl_of = t->syl_of;
    int np = 0, nsyl = 0, *nuc = t->nuc, *first = t->first, *stress = t->stress;
    bool written = false;

    for (uint16_t s = 0; s < g->nsyl; s++)
        for (uint16_t j = 0; j < g->syl[s].nphone && np < MAXP; j++) {
            ph[np] = g->phone[g->syl[s].phone0 + j];
            mk[np] = g->mark != NULL ? g->mark[g->syl[s].phone0 + j] : CLARUS_PRON_UNMARKED;
            syl_of[np] = (uint8_t)(g->bounded ? s : 0);
            if (mk[np] != CLARUS_PRON_UNMARKED && is_nucleus(L, ph[np]))
                written = true;
            np++;
        }
    if (np == 0)
        return CLARUS_E_DATA;
    /* syllables: the written ones, or one for each nucleus with the consonants between cut before the last */
    if (g->bounded) {
        for (int i = 0; i < np; i++) {
            if (i == 0 || syl_of[i] != syl_of[i - 1]) {
                if (nsyl >= MAXS)
                    break;
                first[nsyl] = i;
                nuc[nsyl] = -1;
                nsyl++;
            }
            if (nuc[nsyl - 1] < 0 && is_nucleus(L, ph[i]))
                nuc[nsyl - 1] = i;
        }
    } else {
        int prev_nuc = -1;

        for (int i = 0; i < np; i++) {
            if (!is_nucleus(L, ph[i]))
                continue;
            if (nsyl >= MAXS)
                break;
            if (prev_nuc < 0) {
                first[nsyl] = 0;
            } else {
                int between = i - prev_nuc - 1;

                first[nsyl] = between == 0 ? i : i - 1;     /* a lone consonant, or the last of a cluster, begins it */
            }
            nuc[nsyl] = i;
            nsyl++;
            prev_nuc = i;
        }
    }
    if (nsyl == 0)
        return CLARUS_E_DATA;
    first[nsyl] = np;
    for (int k = 0; k < nsyl; k++) {
        stress[k] = nuc[k] >= 0 && mk[nuc[k]] != CLARUS_PRON_UNMARKED ? mk[nuc[k]] : 0;
    }
    if (!written) {
        int pick = -1;

        for (int k = 0; k < nsyl && pick < 0; k++) {
            const clarus_pk_phoneme *v = nuc[k] >= 0 ? &L->inv.phoneme[ph[nuc[k]]] : NULL;
            bool closed = k + 1 < nsyl ? !is_nucleus(L, ph[first[k + 1]]) && first[k + 1] - nuc[k] > 1 : first[k + 1] - nuc[k] > 1;
            bool lng = v != NULL && ((v->feat & CLARUS_FT_LONG) != 0 || v->klass == CLARUS_CL_DIPHTHONG);

            if (v != NULL && (lng || closed))
                pick = k;
        }
        if (pick < 0)
            pick = nsyl > 1 && !g->bounded ? nsyl - 1 : 0;
        stress[pick] = 1;
    }
    for (int k = 0; k < nsyl; k++) {
        char d[4] = { '.', (char)('0' + stress[k]), 0, 0 };

        if (clarus_buf_append(out, d, 2) != 0)
            return CLARUS_E_NOMEM;
        for (int i = first[k]; i < first[k + 1]; i++) {
            const char *sym = L->inv.phoneme[ph[i]].sym;
            size_t sl = strnlen(sym, 6);

            if (sl > 1 && clarus_buf_append(out, "'", 1) != 0)
                return CLARUS_E_NOMEM;
            if (clarus_buf_append(out, sym, sl) != 0)
                return CLARUS_E_NOMEM;
            if (sl > 1 && clarus_buf_append(out, "'", 1) != 0)
                return CLARUS_E_NOMEM;
        }
    }
    return 0;
}

static int complete_given(clarus_front *fe, const clarus_pron *g, clarus_buf *out)
{
    size_t mark = clarus_scratch_mark();
    struct given_tmp *t = CLARUS_SCRATCH_NEW(struct given_tmp, 1);
    int rc = t != NULL ? complete_given_with(fe, g, out, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

int de_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;

    if (given != NULL) {
        rc = complete_given(fe, given, &b);
        if (rc == 0 && b.len > 0)
            rc = set_from_text(fe, u, word, b.p, b.len);
        clarus_buf_free(&b);
        return rc;
    }
    {
        bool cap = false;
        const uint8_t *lt = NULL;
        size_t ln = 0;
        unsigned fl = 0;

        (void)clarus_front_word_text(fe, word, &lt, &ln, &cap);
        if (word < u->nword && u->word[word].level == -1)
            fl |= DE_WG_WEAK;
        if (cap)
            fl |= DE_WG_CAP;
        if (de_is_function(L, letters, n))
            fl |= DE_WG_FUNC;
        if (de_is_function_word(L, letters, n))
            fl |= DE_WG_FUNC;
        rc = de_word_group(L, letters, n, fl, &b);
    }
    if (rc == 0 && b.len > 0)
        rc = set_from_text(fe, u, word, b.p, b.len);
    else if (rc == CLARUS_E_DATA) {
        clarus_pron none;

        memset(&none, 0, sizeof none);  /* a word nothing can read is left with no phones, where it stands */
        rc = clarus_front_set_pron(fe, u, word, &none);
    }
    clarus_buf_free(&b);
    return rc;
}
