/*
 * lang/pt/src/word.c -- Brazilian Portuguese grapheme-to-phoneme conversion, syllabification, and stress.
 *
 * Derives word pronunciations from the 1990 orthography and published Brazilian Portuguese phonology
 * (Cristofaro Silva 1999, Barbosa and Albano 2004, Mateus and d'Andrade 2000, Bisol 2005), using
 * orthographic class rules for unstressed and stressed mid-vowel quality.
 *
 * Pipeline:
 *   1. segment letters into syllable nuclei, glides, and consonants;
 *   2. insert epenthetic vowels after non-coda stops before consonants or word-finally;
 *   3. divide items into syllables;
 *   4. locate primary stress from written accents or word endings;
 *   5. resolve vowel qualities and palatalize t/d before /i/;
 *   6. format syllable stress digits and phoneme symbols per text/pron.h.
 */
#include <string.h>

#include "base/scratch.h"
#include "pt.h"
#include "pt_int.h"

enum { MAXL = 96, MAXI = 160 };

enum { MK_NONE = 0, MK_ACUTE, MK_CIRC, MK_TILDE, MK_GRAVE, MK_DIAER, MK_CEDIL, MK_NTILDE };
enum { K_V = 1, K_C, K_G };         /* a nucleus; a consonant or a glide that begins a syllable; a glide that ends one */

typedef struct { uint8_t ch, mk; } let;

typedef struct {
    char    sym[4];                 /* the phoneme's symbol; a vowel's until step 5 is its base letter  */
    uint8_t kind;
    uint8_t ltr;                    /* a vowel: the base letter a e i o u                               */
    uint8_t mk;                     /* a vowel: the mark it was written with                            */
    uint8_t nasal;
    uint8_t epen;                   /* put in by step 2                                                 */
    uint8_t onglide;                /* a consonant that is the glide of a w or y beginning a syllable   */
    uint8_t syl;                    /* begins a syllable                                                */
    uint8_t pos;                    /* the letter it stands on                                          */
    uint8_t stress;                 /* a vowel: 0, 1, 2                                                 */
    uint8_t before;                 /* the letter that follows its letters, or 0                        */
} item;

typedef struct {
    let  l[MAXL];
    int  n;
    item it[MAXI];
    int  ni;
} wrk;

/* ---- letters ------------------------------------------------------------------------------------- */

static bool decode(uint8_t b, let *x)
{
    x->mk = MK_NONE;
    if (b >= 'A' && b <= 'Z')
        b = (uint8_t)(b + 32);
    if (b >= 'a' && b <= 'z') {
        x->ch = b;
        return true;
    }
    switch (b) {
    case 0xE0: x->ch = 'a'; x->mk = MK_GRAVE; return true;
    case 0xE1: x->ch = 'a'; x->mk = MK_ACUTE; return true;
    case 0xE2: x->ch = 'a'; x->mk = MK_CIRC; return true;
    case 0xE3: x->ch = 'a'; x->mk = MK_TILDE; return true;
    case 0xE4: x->ch = 'a'; x->mk = MK_DIAER; return true;
    case 0xE7: x->ch = 'c'; x->mk = MK_CEDIL; return true;
    case 0xE8: x->ch = 'e'; x->mk = MK_GRAVE; return true;
    case 0xE9: x->ch = 'e'; x->mk = MK_ACUTE; return true;
    case 0xEA: x->ch = 'e'; x->mk = MK_CIRC; return true;
    case 0xEB: x->ch = 'e'; x->mk = MK_DIAER; return true;
    case 0xEC: x->ch = 'i'; x->mk = MK_GRAVE; return true;
    case 0xED: x->ch = 'i'; x->mk = MK_ACUTE; return true;
    case 0xEE: x->ch = 'i'; x->mk = MK_CIRC; return true;
    case 0xEF: x->ch = 'i'; x->mk = MK_DIAER; return true;
    case 0xF1: x->ch = 'n'; x->mk = MK_NTILDE; return true;
    case 0xF2: x->ch = 'o'; x->mk = MK_GRAVE; return true;
    case 0xF3: x->ch = 'o'; x->mk = MK_ACUTE; return true;
    case 0xF4: x->ch = 'o'; x->mk = MK_CIRC; return true;
    case 0xF5: x->ch = 'o'; x->mk = MK_TILDE; return true;
    case 0xF6: x->ch = 'o'; x->mk = MK_DIAER; return true;
    case 0xF9: x->ch = 'u'; x->mk = MK_GRAVE; return true;
    case 0xFA: x->ch = 'u'; x->mk = MK_ACUTE; return true;
    case 0xFB: x->ch = 'u'; x->mk = MK_CIRC; return true;
    case 0xFC: x->ch = 'u'; x->mk = MK_DIAER; return true;
    default: return false;
    }
}

static bool isv(const wrk *w, int j)
{
    if (j < 0 || j >= w->n)
        return false;
    switch (w->l[j].ch) {
    case 'a': case 'e': case 'i': case 'o': case 'u': return true;
    default: return false;
    }
}

static int ch_at(const wrk *w, int j) { return j >= 0 && j < w->n ? w->l[j].ch : 0; }
static int mk_at(const wrk *w, int j) { return j >= 0 && j < w->n ? w->l[j].mk : 0; }
static bool is_ei(const wrk *w, int j) { return ch_at(w, j) == 'e' || ch_at(w, j) == 'i'; }

static void put(wrk *w, const char *sym, int kind, int pos)
{
    item *x;

    if (w->ni >= MAXI)
        return;
    x = &w->it[w->ni++];
    memset(x, 0, sizeof *x);
#ifdef __KERNEL__
    strscpy_pad(x->sym, sym, sizeof x->sym);    /* the kernel's: at most 3 bytes, the rest zeros */
#else
    strncpy(x->sym, sym, 3);
#endif
    x->kind = (uint8_t)kind;
    x->pos = (uint8_t)pos;
}

static item *put_v(wrk *w, int ltr, int mk, int nasal, int pos)
{
    char s[2] = { (char)ltr, 0 };

    put(w, s, K_V, pos);
    if (w->ni == 0 || w->it[w->ni - 1].kind != K_V)
        return NULL;
    w->it[w->ni - 1].ltr = (uint8_t)ltr;
    w->it[w->ni - 1].mk = (uint8_t)mk;
    w->it[w->ni - 1].nasal = (uint8_t)nasal;
    return &w->it[w->ni - 1];
}

/* ---- step 1: the letters into items -------------------------------------------------------------- */

/* Is the i or u at j, after a vowel, the second half of a diphthong? It is not when it carries an
   accent, or when it ends the word's syllable with a consonant that closes it (l m n r z): cair, ruim. */
static bool glide_ok(const wrk *w, int j)
{
    int c = ch_at(w, j), nx = ch_at(w, j + 1);

    if (c != 'i' && c != 'u')
        return false;
    if (w->l[j].mk == MK_ACUTE || w->l[j].mk == MK_CIRC)
        return false;
    if ((nx == 'l' || nx == 'm' || nx == 'n' || nx == 'r' || nx == 'z') && !isv(w, j + 2) &&
        !(nx == 'n' && ch_at(w, j + 2) == 'h'))
        return false;
    return true;
}

/* A vowel letter followed by m or n which a consonant or the end of the word follows is nasal. */
static bool nasal_after(const wrk *w, int j)
{
    int c = ch_at(w, j + 1);

    if (c != 'm' && c != 'n')
        return false;
    if (isv(w, j + 2))
        return false;
    if (ch_at(w, j + 2) == 'h')
        return false;
    return true;
}

static void scan(wrk *w)
{
    int i = 0;

    while (i < w->n) {
        int c = w->l[i].ch, mk = w->l[i].mk, nx = ch_at(w, i + 1), nn = ch_at(w, i + 2);

        if (isv(w, i)) {
            bool nas = mk == MK_TILDE;
            int adv = 1;
            item *v;

            /* The nasal diphthong in muito and its inflections has
               no spelling mark. Keep the following t in the next syllable. */
            if (c == 'u' && i == 1 && ch_at(w, 0) == 'm' && nx == 'i' && nn == 't' &&
                (ch_at(w, 4) == 'o' || ch_at(w, 4) == 'a') &&
                (w->n == 5 || (w->n == 6 && ch_at(w, 5) == 's'))) {
                if (!put_v(w, c, mk, true, i))
                    return;
                put(w, "Y", K_G, i + 1);
                i += 2;
                continue;
            }
            /* Preserve hiatus in infinitives in -uir (excluir).
               Before a stressed a, u often begins the onset (atual). */
            if (c == 'u' && (mk == MK_NONE || mk == MK_DIAER) && i > 0 && !isv(w, i - 1) &&
                ((nx == 'i' && !(nn == 'r' && i + 3 == w->n)) || nx == 'o' ||
                 (nx == 'a' && (nn == 'l' || nn == 'r' || nn == 'c' || nn == 'd'))) && w->l[i + 1].mk == MK_NONE) {
                put(w, "w", K_C, i);
                w->it[w->ni - 1].onglide = 1;
                i++;
                continue;
            }
            if (!nas && nasal_after(w, i)) {
                nas = true;
                adv = 2;
            }
            v = put_v(w, c, mk, nas, i);
            if (v == NULL)
                return;
            i += adv;
            v->before = (uint8_t)ch_at(w, i);
            if (adv == 2 && c == 'a' && ch_at(w, i - 1) == 'm' && i >= w->n) {
                put(w, "W", K_G, i - 1);                /* the verb ending -am */
            } else if (nas && c == 'a' && mk == MK_TILDE && ch_at(w, i) == 'o') {
                put(w, "W", K_G, i);                    /* -ao */
                i++;
            } else if (nas && mk == MK_TILDE && (ch_at(w, i) == 'e' || (ch_at(w, i) == 'i' && glide_ok(w, i)))) {
                put(w, "Y", K_G, i);                    /* ae oe ai */
                i++;
            } else if (!nas && (ch_at(w, i) == 'i' || ch_at(w, i) == 'u') && glide_ok(w, i) &&
                       mk_at(w, i) != MK_DIAER && c != ch_at(w, i) && !(c == 'u' && ch_at(w, i) == 'i')) {
                put(w, ch_at(w, i) == 'i' ? "y" : "w", K_G, i);
                i++;
            } else if (c == 'a' && mk == MK_NONE && !nas && i == 1 && ch_at(w, 1) == 'o' && w->l[1].mk == MK_NONE &&
                       (w->n == 2 || (w->n == 3 && ch_at(w, 2) == 's'))) {
                put(w, "w", K_G, i);                    /* the contraction ao */
                i++;
            }
            continue;
        }

        switch (c) {
        case 'b': put(w, "b", K_C, i); break;
        case 'c':
            if (mk == MK_CEDIL) {
                put(w, "s", K_C, i);
            } else if (nx == 'h') {
                put(w, "S", K_C, i);
                i++;
            } else if (nx == 'c' && (nn == 'e' || nn == 'i')) {
                put(w, "k", K_C, i);
                put(w, "s", K_C, i + 1);
                i += 2;
            } else if (is_ei(w, i + 1)) {
                put(w, "s", K_C, i);
            } else {
                put(w, "k", K_C, i);
                if (nx == 'c')
                    i++;
            }
            break;
        case 'd': put(w, "d", K_C, i); break;
        case 'f': put(w, "f", K_C, i); break;
        case 'g':
            if (is_ei(w, i + 1)) {
                put(w, "Z", K_C, i);
            } else if (nx == 'u' && is_ei(w, i + 2) && w->l[i + 1].mk != MK_DIAER) {
                put(w, "g", K_C, i);
                i++;                                    /* the u is silent */
            } else if (nx == 'u' && w->l[i + 1].mk == MK_DIAER && isv(w, i + 2)) {
                put(w, "g", K_C, i);
                put(w, "w", K_C, i + 1);
                w->it[w->ni - 1].onglide = 1;
                i++;
            } else if (nx == 'u' && (nn == 'a' || nn == 'o') && w->l[i + 1].mk == MK_NONE) {
                put(w, "g", K_C, i);
                put(w, "w", K_C, i + 1);
                w->it[w->ni - 1].onglide = 1;
                i++;
            } else {
                put(w, "g", K_C, i);
            }
            break;
        case 'h': break;
        case 'j': put(w, "Z", K_C, i); break;
        case 'k': put(w, "k", K_C, i); break;
        case 'l':
            if (nx == 'h') {
                put(w, "ly", K_C, i);
                i++;
            } else if (isv(w, i + 1)) {
                put(w, "l", K_C, i);
            } else {
                put(w, "w", K_G, i);                    /* l closing a syllable */
            }
            break;
        case 'm': put(w, "m", K_C, i); break;
        case 'n':
            if (mk == MK_NTILDE) {
                put(w, "N", K_C, i);
            } else if (nx == 'h') {
                put(w, "N", K_C, i);
                i++;
            } else {
                put(w, "n", K_C, i);
            }
            break;
        case 'p': put(w, "p", K_C, i); break;
        case 'q':
            if (nx == 'u' && is_ei(w, i + 2) && w->l[i + 1].mk != MK_DIAER) {
                put(w, "k", K_C, i);
                i++;
            } else if (nx == 'u' && (nn == 'a' || nn == 'o' || w->l[i + 1].mk == MK_DIAER)) {
                put(w, "k", K_C, i);
                put(w, "w", K_C, i + 1);
                w->it[w->ni - 1].onglide = 1;
                i++;
            } else {
                put(w, "k", K_C, i);
            }
            break;
        case 'r':
            if (nx == 'r') {
                put(w, "R", K_C, i);
                i++;
            } else if (i == 0 || ch_at(w, i - 1) == 'n' || ch_at(w, i - 1) == 'l' || ch_at(w, i - 1) == 's') {
                put(w, "R", K_C, i);
            } else {
                put(w, "r", K_C, i);
            }
            break;
        case 's':
            if (nx == 's') {
                put(w, "s", K_C, i);
                i++;
            } else if (nx == 'c' && (nn == 'e' || nn == 'i')) {
                put(w, "s", K_C, i);
                i++;
            } else if (nx == 'c' && w->l[i + 1].mk == MK_CEDIL) {
                put(w, "s", K_C, i);
                i++;
            } else if (i == 0 || (!isv(w, i - 1) && ch_at(w, i - 1) != 'h') || i + 1 >= w->n) {
                put(w, "s", K_C, i);
            } else if (isv(w, i + 1)) {
                put(w, "z", K_C, i);
            } else {
                switch (nx) {
                case 'b': case 'd': case 'g': case 'v': case 'z': case 'm': case 'n': case 'l': case 'r': case 'j':
                    put(w, "z", K_C, i);
                    break;
                default:
                    put(w, "s", K_C, i);
                    break;
                }
            }
            break;
        case 't': put(w, "t", K_C, i); break;
        case 'v': put(w, "v", K_C, i); break;
        case 'w': put(w, "w", K_C, i); break;
        case 'x':
            if (i == 3 && nx == 'i' && nn == 'm' && ch_at(w, 0) == 'p' && ch_at(w, 1) == 'r' && ch_at(w, 2) == 'o') {
                put(w, "s", K_C, i);                    /* próximo */
            } else if (i == 1 && ch_at(w, 0) == 'e' && w->l[0].mk == MK_NONE) {
                put(w, isv(w, i + 1) ? "z" : "s", K_C, i);
            } else if (nx == 'c' && (nn == 'e' || nn == 'i')) {
                put(w, "s", K_C, i);
                i++;
            } else if (i + 1 >= w->n) {
                put(w, "k", K_C, i);
                put(w, "s", K_C, i);
            } else if (!isv(w, i + 1)) {
                put(w, "s", K_C, i);                    /* before a consonant: texto, sexto */
            } else {
                put(w, "S", K_C, i);
            }
            break;
        case 'y':
            if (isv(w, i + 1))
                put(w, "y", K_C, i);
            else
                (void)put_v(w, 'i', MK_NONE, 0, i);
            break;
        case 'z':
            put(w, i + 1 >= w->n ? "s" : "z", K_C, i);
            break;
        default: break;
        }
        i++;
    }
}

/* ---- steps 2 and 3: the epenthetic vowel and the syllables ---------------------------------------- */

static bool stop_sym(const char *s)
{
    return s[1] == 0 && strchr("bdkgpt", s[0]) != NULL;
}

static void insert(wrk *w, int at, const item *x)
{
    if (w->ni >= MAXI)
        return;
    memmove(w->it + at + 1, w->it + at, (size_t)(w->ni - at) * sizeof *w->it);
    w->it[at] = *x;
    w->ni++;
}

static void epenthesis(wrk *w)
{
    for (int j = 1; j < w->ni; j++) {
        const item *a = &w->it[j], *p = &w->it[j - 1];
        item e;
        bool want = false;

        if (a->kind != K_C || !stop_sym(a->sym))
            continue;
        if (p->kind != K_V && p->kind != K_G)
            continue;
        if (j + 1 < w->ni) {
            const item *b = &w->it[j + 1];

            if (b->kind == K_C && !b->onglide && strcmp(b->sym, "l") != 0 && strcmp(b->sym, "r") != 0)
                want = true;
            if (b->kind == K_G && strcmp(b->sym, "w") == 0 && j + 1 < w->ni)       /* l closing a syllable */
                want = w->it[j + 1].pos > 0 && ch_at(w, w->it[j + 1].pos) == 'l';
        } else {
            want = true;                                /* a final stop */
        }
        if (!want)
            continue;
        memset(&e, 0, sizeof e);
        strcpy(e.sym, "i");
        e.kind = K_V;
        e.ltr = 'i';
        e.epen = 1;
        e.pos = a->pos;
        insert(w, j + 1, &e);
        j++;
    }
}

static bool obstruent(const char *s)
{
    return s[1] == 0 && strchr("pbtdkgfv", s[0]) != NULL;
}

static void syllabify(wrk *w)
{
    int prev_nuc = -1;

    for (int j = 0; j < w->ni; j++)
        w->it[j].syl = 0;
    if (w->ni > 0)
        w->it[0].syl = 1;
    for (int j = 0; j < w->ni; j++) {
        int k, c0, c1, start;

        if (w->it[j].kind != K_V)
            continue;
        if (prev_nuc < 0) {
            prev_nuc = j;
            continue;
        }
        /* the glides after the previous vowel, and an l that closes its syllable, stay with it; what
           is left up to this vowel are the consonants */
        c0 = prev_nuc + 1;
        c1 = j;
        while (c0 < c1 && w->it[c0].kind == K_G)
            c0++;
        k = c1 - c0;
        if (k == 0) {
            start = j;
        } else if (k == 1) {
            start = c0;
        } else {
            const item *a = &w->it[c1 - 2], *b = &w->it[c1 - 1];

            start = c1 - 1;
            if (b->onglide || (obstruent(a->sym) && (strcmp(b->sym, "l") == 0 || strcmp(b->sym, "r") == 0)))
                start = c1 - 2;
            if (strcmp(a->sym, "t") == 0 && strcmp(b->sym, "l") == 0)
                start = c1 - 2;
            if (start < c0)
                start = c0;
        }
        if (start > 0)
            w->it[start].syl = 1;
        prev_nuc = j;
    }
}

/* ---- step 4: the stressed syllable ---------------------------------------------------------------- */

static bool ends_with(const wrk *w, const char *s)
{
    int m = (int)strlen(s);

    if (m > w->n)
        return false;
    for (int k = 0; k < m; k++) {
        const let *x = &w->l[w->n - m + k];
        if (x->ch != (uint8_t)s[k] || x->mk != MK_NONE)
            return false;
    }
    return true;
}

/* The index in w->it of the nucleus that carries the primary stress, or -1. */
static int stressed(const wrk *w, int *nnuc)
{
    int nuc[MAXI], n = 0, pick = -1;

    for (int j = 0; j < w->ni; j++)
        if (w->it[j].kind == K_V && !w->it[j].epen)
            nuc[n++] = j;
    *nnuc = n;
    if (n == 0)
        return -1;
    for (int k = 0; k < n; k++)
        if (w->it[nuc[k]].mk == MK_ACUTE || w->it[nuc[k]].mk == MK_CIRC)
            pick = nuc[k];
    if (pick >= 0)
        return pick;
    for (int k = 0; k < n; k++)
        if (w->it[nuc[k]].mk == MK_TILDE)
            pick = nuc[k];
    if (pick >= 0)
        return pick;
    if (n == 1)
        return nuc[0];
    /* by the ending of the word */
    if (ends_with(w, "a") || ends_with(w, "e") || ends_with(w, "o") || ends_with(w, "as") || ends_with(w, "es") ||
        ends_with(w, "os") || ends_with(w, "am") || ends_with(w, "em") || ends_with(w, "ens"))
        return nuc[n - 2];
    return nuc[n - 1];
}

/* ---- step 5: the vowels --------------------------------------------------------------------------- */

/* Determine stressed e/o quality without a written accent: close before diphthong glide (ei, eu, oi,
   ou) or following closing contexts (nasals, palatal/alveolar contexts, -er/-or); open otherwise. */
static bool cedilla(const wrk *w, int j) { return j >= 0 && j < w->n && w->l[j].ch == 'c' && w->l[j].mk == MK_CEDIL; }

static const char *mid_stressed(const wrk *w, const item *x, bool last_syl, bool diph)
{
    int p = x->pos, nx = ch_at(w, p + 1), nn = ch_at(w, p + 2);

    if (x->ltr == 'o') {
        if (ends_with(w, "sobre") || ends_with(w, "hoje") || ends_with(w, "foram") ||
            ends_with(w, "todo") || ends_with(w, "toda") || ends_with(w, "todos") || ends_with(w, "todas") ||
            ends_with(w, "novo") || ends_with(w, "novos") || ends_with(w, "corpo") || ends_with(w, "flores"))
            return "o";
        if (ends_with(w, "ione") || ends_with(w, "nome") || ends_with(w, "nomes"))
            return "c";
    } else {
        if (ends_with(w, "oeste"))
            return "E";
        if (ends_with(w, "este") || ends_with(w, "estes") || ends_with(w, "esse") || ends_with(w, "esses") ||
            ends_with(w, "teve") || ends_with(w, "internet"))
            return "e";
        if (ends_with(w, "pelo") || ends_with(w, "pelos") || ends_with(w, "deseja") ||
            ends_with(w, "velho") || ends_with(w, "dez"))
            return "E";
    }
    if (diph)
        return x->ltr == 'e' ? "e" : "o";
    if (x->ltr == 'e') {
        if (nx == 'm' || nx == 'n' || nx == 'z' || nx == 'j' || nx == 'd' || cedilla(w, p + 1))
            return "e";
        if (nx == 'l' && (nn == 'h' || nn == 'e' || nn == 'o'))
            return "e";
        if (nx == 's' && nn != 's' && isv(w, p + 2))
            return "e";                                 /* before a single s between vowels */
        if (nx == 's' && nn == 'm')
            return "e";
        if (last_syl && nx == 'r' && p + 2 >= w->n)
            return "e";                                 /* infinitive -er */
        return "E";
    }
    if (nx == 'm' || nx == 'n' || isv(w, p + 1))
        return "o";                                     /* before a nasal consonant or in hiatus */
    if (last_syl && nx == 'r' && p + 2 >= w->n)
        return "o";
    return "c";
}

static void vowels(wrk *w, int stress_at, int nnuc, unsigned flags)
{
    int k = 0, last_nuc = -1;

    for (int j = 0; j < w->ni; j++)
        if (w->it[j].kind == K_V && !w->it[j].epen)
            last_nuc = j;
    for (int j = 0; j < w->ni; j++) {
        item *x = &w->it[j];
        bool st, post, last, glide_after, func1, coda_liquid;
        const char *s;

        if (x->kind != K_V || x->epen)
            continue;
        k++;
        func1 = (flags & PT_F_FUNC) && nnuc == 1;
        coda_liquid = nnuc == 1 && (ch_at(w, x->pos + 1) == 'r' || ch_at(w, x->pos + 1) == 'l');
        st = j == stress_at && !(func1 && !coda_liquid);
        post = stress_at >= 0 && j > stress_at;
        last = j == last_nuc;
        glide_after = j + 1 < w->ni && w->it[j + 1].kind == K_G &&
                      (isv(w, w->it[j + 1].pos) || w->it[j + 1].sym[0] == 'Y' || w->it[j + 1].sym[0] == 'W');
        if (x->nasal) {
            const char *n = x->ltr == 'a' ? "a~" : x->ltr == 'e' ? "e~" : x->ltr == 'i' ? "i~" : x->ltr == 'o' ? "o~" : "u~";

            strcpy(x->sym, n);
            continue;
        }
        switch (x->ltr) {
        case 'a':
            strcpy(x->sym, "a");
            break;
        case 'e':
            if (x->mk == MK_ACUTE) s = "E";
            else if (x->mk == MK_CIRC) s = "e";
            else if (st) s = mid_stressed(w, x, last, glide_after);
            else if ((post || last || stress_at < 0 || func1) && !glide_after && !coda_liquid) s = "i";
            else s = "e";
            strcpy(x->sym, s);
            break;
        case 'o':
            if (x->mk == MK_ACUTE) s = "c";
            else if (x->mk == MK_CIRC) s = "o";
            else if (st) s = mid_stressed(w, x, last, glide_after);
            else if ((post || last || stress_at < 0 || func1) && !glide_after && !coda_liquid) s = "u";
            else s = "o";
            strcpy(x->sym, s);
            break;
        case 'i': strcpy(x->sym, "i"); break;
        case 'u': strcpy(x->sym, "u"); break;
        default: break;
        }
    }
    (void)k;
    (void)nnuc;
    /* t and d before an i sound */
    for (int j = 0; j + 1 < w->ni; j++) {
        item *a = &w->it[j], *b = &w->it[j + 1];

        if (a->kind != K_C || b->kind != K_V)
            continue;
        if (strcmp(b->sym, "i") != 0 && strcmp(b->sym, "i~") != 0)
            continue;
        if (strcmp(a->sym, "t") == 0)
            strcpy(a->sym, "C");
        else if (strcmp(a->sym, "d") == 0)
            strcpy(a->sym, "J");
    }
}

/* ---- the whole word ------------------------------------------------------------------------------- */

/* Map non-Portuguese Latin letters in foreign names to fallback ASCII spellings via Unicode decomposition. */
static int foreign(uint8_t b, uint8_t out[2])
{
    switch (b) {
    case 0xE5: out[0] = 'a'; return 1;                          /* a with a ring */
    case 0xE6: out[0] = 'a'; out[1] = 'e'; return 2;            /* the ligature ae */
    case 0xF8: out[0] = 'o'; return 1;                          /* o with a stroke */
    case 0xDF: out[0] = 's'; out[1] = 's'; return 2;            /* sharp s */
    case 0xFD: case 0xFF: out[0] = 'y'; return 1;
    case 0xF0: out[0] = 'd'; return 1;
    case 0xFE: out[0] = 't'; out[1] = 'h'; return 2;
    case 0x9C: out[0] = 'o'; out[1] = 'e'; return 2;            /* the ligature oe */
    case 0x9A: out[0] = 's'; return 1;
    case 0x9E: out[0] = 'z'; return 1;
    default: return 0;
    }
}

static bool load(wrk *w, const uint8_t *s, size_t n)
{
    memset(w, 0, sizeof *w);
    for (size_t i = 0; i < n && w->n < MAXL; i++) {
        let x;
        uint8_t f[2];
        int k;

        if (decode(s[i], &x))
            w->l[w->n++] = x;
        else if ((k = foreign(s[i], f)) != 0)
            for (int j = 0; j < k && w->n < MAXL; j++) {
                x.ch = f[j];
                x.mk = MK_NONE;
                w->l[w->n++] = x;
            }
    }
    return w->n > 0;
}

static void build(wrk *w, unsigned flags, int *stress_at, int *nnuc)
{
    scan(w);
    epenthesis(w);
    syllabify(w);
    *stress_at = stressed(w, nnuc);
    if ((flags & PT_F_WEAK) && *nnuc == 1)
        *stress_at = -1;
    vowels(w, *stress_at, *nnuc, flags);
}

/* The words of the functions below are worked on the scratch stack (base/scratch.h): a wrk is large. */

static int stress_pos_with(const uint8_t *letters, size_t n, int *marked, wrk *w)
{
    int st, nn;

    if (!load(w, letters, n))
        return -1;
    build(w, 0, &st, &nn);
    if (st < 0)
        return -1;
    if (marked != NULL)
        *marked = w->it[st].mk == MK_ACUTE || w->it[st].mk == MK_CIRC || w->it[st].mk == MK_TILDE;
    return w->it[st].pos;
}

int pt_word_stress_pos(const uint8_t *letters, size_t n, int *marked)
{
    size_t mark = clarus_scratch_mark();
    wrk *w = CLARUS_SCRATCH_NEW(wrk, 1);
    /* With no room for the work, the word is said to have no stressed vowel: -1, the one answer
       that is no position (and *marked is left as it is, as it is for a word with no stress). */
    int pos = w != NULL ? stress_pos_with(letters, n, marked, w) : -1;

    clarus_scratch_release(mark);
    return pos;
}

static int syllables_with(const uint8_t *letters, size_t n, wrk *w)
{
    int st, nn;

    if (!load(w, letters, n))
        return 0;
    build(w, 0, &st, &nn);
    return nn;
}

int pt_word_syllables(const uint8_t *letters, size_t n)
{
    size_t mark = clarus_scratch_mark();
    wrk *w = CLARUS_SCRATCH_NEW(wrk, 1);
    /* With no room for the work the count is 0, what a word with no vowel gets: the function has no
       error to report. */
    int nn = w != NULL ? syllables_with(letters, n, w) : 0;

    clarus_scratch_release(mark);
    return nn;
}

static int append_sym(clarus_buf *out, const char *sym)
{
    int rc;

    if (sym[1] != 0) {
        if ((rc = clarus_buf_putc(out, '\'')) != 0)
            return rc;
        if ((rc = clarus_buf_append(out, sym, strlen(sym))) != 0)
            return rc;
        return clarus_buf_putc(out, '\'');
    }
    return clarus_buf_putc(out, sym[0]);
}

/* pt_word_pron's large temporaries, on the scratch stack (base/scratch.h). */
struct pron_tmp {
    wrk w;
    int stress_of[MAXI];
};

static int pron_with(const uint8_t *letters, size_t n, unsigned flags, clarus_buf *out, struct pron_tmp *tmp)
{
    wrk *w = &tmp->w;
    int *stress_of = tmp->stress_of;
    int st, nn, rc, first_nuc = -1, before = 0;

    if (!load(w, letters, n))
        return CLARUS_E_DATA;
    build(w, flags, &st, &nn);
    if (nn == 0)
        return CLARUS_E_DATA;
    /* every nucleus: its stress digit; the first of a word with three syllables or more before the stressed gets 2 */
    for (int j = 0; j < w->ni; j++)
        if (w->it[j].kind == K_V) {
            if (first_nuc < 0)
                first_nuc = j;
            stress_of[j] = j == st ? 1 : 0;
        }
    if (st >= 0 && !(flags & PT_F_NOSEC)) {
        for (int j = 0; j < st; j++)
            if (w->it[j].kind == K_V)
                before++;
        /* Adverbs in -mente retain the accent of the adjective as
           secondary stress. Epenthetic vowels do not count as nuclei. */
        if (ends_with(w, "mente") && nn >= 4) {
            int stem = -1, prev = -1;
            for (int j = 0; j < st; j++)
                if (w->it[j].kind == K_V && !w->it[j].epen) {
                    prev = stem;
                    stem = j;
                }
            int end = ch_at(w, w->n - 6);
            int secondary = (end == 'l' || end == 'z' || end == 'r') ? stem : prev;
            if (ends_with(w, "rapidamente"))
                secondary = first_nuc;
            if (secondary >= 0)
                stress_of[secondary] = 2;
        } else if (before >= 3)
            stress_of[first_nuc] = 2;
    }
    {
        int cur = 0;

        for (int j = 0; j < w->ni; j++) {
            const item *x = &w->it[j];

            if (x->syl) {
                int d = 0, k;

                for (k = j; k < w->ni; k++) {
                    if (w->it[k].kind == K_V) {
                        d = stress_of[k];
                        break;
                    }
                    if (k > j && w->it[k].syl)
                        break;
                }
                if ((rc = clarus_buf_putc(out, '.')) != 0 || (rc = clarus_buf_putc(out, (char)('0' + d))) != 0)
                    return rc;
                cur++;
            }
            if ((rc = append_sym(out, x->sym)) != 0)
                return rc;
        }
        (void)cur;
    }
    return 0;
}

int pt_word_pron(const uint8_t *letters, size_t n, unsigned flags, clarus_buf *out)
{
    size_t mark = clarus_scratch_mark();
    struct pron_tmp *tmp = CLARUS_SCRATCH_NEW(struct pron_tmp, 1);
    int rc = tmp != NULL ? pron_with(letters, n, flags, out, tmp) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* ---- the hook ------------------------------------------------------------------------------------- */

int pt_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_buf b = CLARUS_BUF_INIT;
    clarus_pron p;
    unsigned flags = 0;
    int32_t weak = 0;
    int rc;

    if (given != NULL)
        return CLARUS_E_NOSYS;
    if (clarus_langdata_code(L, "w_accent", "weak", &weak) == 0 && word < u->nword && u->word[word].accent == weak)
        flags |= PT_F_WEAK;
    if (!(word < u->nword && (u->word[word].flags & CLARUS_W_LETTER)) && pt_func_class(L, letters, n) != PT_C_NONE)
        flags |= PT_F_FUNC;
    rc = pt_word_pron(letters, n, flags, &b);
    if (rc != 0) {
        clarus_buf_free(&b);
        return rc == CLARUS_E_DATA ? 0 : rc;
    }
    rc = clarus_pron_parse_as(L, CLARUS_PRON_REPORT, b.p, b.len, &p, clarus_front_arena(fe));
    clarus_buf_free(&b);
    if (rc < 0)
        return rc;
    if (rc == 0)
        return CLARUS_E_INTERNAL;
    return clarus_front_set_pron(fe, u, word, &p);
}
