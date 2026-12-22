/*
 * lang/it/src/word.c -- Italian grapheme-to-phoneme conversion, syllabification, and lexical stress.
 *
 * Implements standard Italian orthography and phonology (Kramer 2009; Rogers and d'Arcangeli 2004;
 * Canepari 1999; Serianni 1989): letter and digraph rules, palatal `i`, glides, syllabification,
 * stress by written accent or suffix table (conv_tab.c), mid-vowel height via decision trees
 * (conv_tree.c), and z voicing. Optional rule groups can be disabled via the `off` bitmask.
 */
#include <string.h>

#include "base/scratch.h"
#include "it.h"

enum { MAXL = 96, MAXP = 128, K_C = 0, K_V = 1, K_G = 2 };

/* Optional rule bitmask flags. */
enum {
    CV_STRESS_ENDING = 1u << 0,         /* stress from the ending, where the position is not the penult   */
    CV_MID_VOWEL     = 1u << 1,         /* open or closed e and o under stress, by what follows           */
    CV_Z_VOICE       = 1u << 2,         /* z and zz voiced or voiceless                                   */
    CV_FINAL_Y       = 1u << 6          /* a y after a consonant at the end of a word is the vowel i      */
};

typedef struct wp {
    uint8_t ph[MAXP];                   /* the phoneme symbols                                            */
    uint8_t kind[MAXP];                 /* K_C, K_V (a nucleus) or K_G (a glide)                           */
    uint8_t acc[MAXP];                  /* a written accent on this vowel: 1                              */
    uint8_t force[MAXP];                /* the written accent fixed this vowel's quality                  */
    uint8_t coda[MAXP];                 /* a glide that closes the syllable of the vowel before it        */
    uint8_t pre[MAXP];                  /* the phone belongs to an elided word before an apostrophe       */
    uint8_t lpos[MAXP];                 /* the index of the letter it was read from                       */
    int     n, cur;
} wp;

static bool vl(uint8_t c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u'; }
static bool fr(uint8_t c) { return c == 'e' || c == 'i'; }

static void emit(wp *w, uint8_t ph, uint8_t kind, uint8_t acc, uint8_t force, uint8_t coda)
{
    if (w->n >= MAXP)
        return;
    w->ph[w->n] = ph;
    w->kind[w->n] = kind;
    w->acc[w->n] = acc;
    w->force[w->n] = force;
    w->coda[w->n] = coda;
    w->pre[w->n] = 0;
    w->lpos[w->n] = (uint8_t)w->cur;
    w->n++;
}

/* A letter of Windows-1252 as its plain small letter and its written accent: 'g' grave, 'a' acute,
   0 none (a circumflex or a diaeresis does not mark anything in Italian). 0 for a byte that is no letter. */
static uint8_t plain(uint8_t c, uint8_t *acc)
{
    *acc = 0;
    if (c >= 'A' && c <= 'Z')           /* the number 1 is emitted in capitals (num.c emit) */
        c = (uint8_t)(c + 32);
    if (c >= 'a' && c <= 'z')
        return c;
    switch (c) {
    case 0xE0: *acc = 'g'; return 'a';
    case 0xE1: *acc = 'a'; return 'a';
    case 0xE2: case 0xE4: case 0xE3: case 0xE5: return 'a';
    case 0xE8: *acc = 'g'; return 'e';
    case 0xE9: *acc = 'a'; return 'e';
    case 0xEA: case 0xEB: return 'e';
    case 0xEC: *acc = 'g'; return 'i';
    case 0xED: *acc = 'a'; return 'i';
    case 0xEE: case 0xEF: return 'i';
    case 0xF2: *acc = 'g'; return 'o';
    case 0xF3: *acc = 'a'; return 'o';
    case 0xF4: case 0xF6: case 0xF5: return 'o';
    case 0xF9: *acc = 'g'; return 'u';
    case 0xFA: *acc = 'a'; return 'u';
    case 0xFB: case 0xFC: return 'u';
    case 0xE7: return 's';              /* c cedilla */
    case 0xF1: return 'n';
    case 0xDF: return 's';              /* sharp s */
    case 0xE6: case 0x9C: return 'e';   /* ae, oe */
    case 0xF8: return 'o';
    case 0xF0: return 'd';
    case 0xFE: return 't';
    case 0xFD: case 0xFF: return 'i';
    default: return 0;
    }
}

/* A letter of Windows-1252, small or capital, as its plain small letter; 0 if it is no letter of the alphabet. */
uint8_t it_base_letter(uint8_t c)
{
    uint8_t acc;

    if (c >= 'A' && c <= 'Z')
        c = (uint8_t)(c + 32);
    else if (c >= 0xC0 && c <= 0xDE && c != 0xD7)
        c = (uint8_t)(c + 32);
    else if (c == 0x8C)
        c = 0x9C;
    return plain(c, &acc);
}

/* ---- letters to sounds ------------------------------------------------------------------------ */

static int tab_prefix(const it_rule *t, const uint8_t *key, size_t n, int dflt);

static bool voiced_cons(uint8_t c) { return c != 0 && strchr("bdglmnrv", c) != NULL; }

static bool spelling(const uint8_t *s, int n, const char *word)
{
    return (size_t)n == strlen(word) && memcmp(s, word, (size_t)n) == 0;
}

/* A stressed i in hiatus is often unwritten. Productive -logia,
   -nomia and -grafia and common -ia stems retain a separate syllable. */
static bool hiatus_i(const uint8_t *s, int n, int i)
{
    if (i + 2 != n)
        return false;
    if (s[i + 1] == 'o')
        return spelling(s, n, "invio") || spelling(s, n, "rinvio") || spelling(s, n, "avvio");
    if (s[i + 1] != 'a' && s[i + 1] != 'e')
        return false;
    static const char *const stems[] = {
        "log", "nom", "graf", "metr", "batter", "librer", "poliz", "teor", "categor",
        "compagn", "energ", "democraz", "malatt", "garanz", "agenz", "farmac"
    };
    for (size_t j = 0; j < sizeof stems / sizeof stems[0]; j++) {
        size_t k = strlen(stems[j]);
        if (k <= (size_t)i && !memcmp(s + i - k, stems[j], k))
            return true;
    }
    return spelling(s, n, "maria");
}

static void g2p(const uint8_t *L, const uint8_t *A, int n, int cs, unsigned off, wp *w)
{
    bool pal = false;                   /* the grapheme before was a palatal: an i after it is silent */
    bool marked = false;
    bool hiatus = false;                /* a word of two vowel letters, the first an i or u: two syllables */

    /* A stressed i or u before another vowel is a syllable of its own, not a glide (krammer-2009 chapter 2,
       serianni-1989 on diphthong and hiatus). Before the stress is known this can be applied only where the
       stress is certain: a word of exactly two vowel letters, with no written accent, has the default stress
       on its first vowel, the penultimate. An i after c, g or s and a u after q or g are spelling, not vowels. */
    {
        int nv = 0, v1 = -1;

        for (int i = cs; i < n; i++)
            if (vl(L[i])) {
                if (nv == 0)
                    v1 = i;
                nv++;
            }
        hiatus = nv == 2 && v1 + 1 < n && vl(L[v1 + 1]) && A[v1] == 0 && A[v1 + 1] == 0 &&
                 (L[v1] == 'i' || L[v1] == 'u') &&
                 !(v1 > 0 && ((L[v1] == 'u' && (L[v1 - 1] == 'q' || L[v1 - 1] == 'g')) ||
                              (L[v1] == 'i' && strchr("cgs", L[v1 - 1]) != NULL)));
    }

    for (int i = 0; i < n;) {
        uint8_t c = L[i];
        uint8_t x1 = i + 1 < n ? L[i + 1] : 0, x2 = i + 2 < n ? L[i + 2] : 0, x3 = i + 3 < n ? L[i + 3] : 0;
        bool npal = false;
        int step = 1;
        int pv = w->n > 0 ? w->kind[w->n - 1] : -1;

        w->cur = i;
        if (i == cs && !marked) {
            for (int k = 0; k < w->n; k++)
                w->pre[k] = 1;
            marked = true;
        }
        switch (c) {
        case 'a':
            emit(w, 'a', K_V, A[i] != 0, 0, 0);
            break;
        case 'e':
            emit(w, A[i] == 'g' ? 'E' : 'e', K_V, A[i] != 0, A[i] != 0, 0);
            break;
        case 'o':
            emit(w, A[i] == 'g' ? 'c' : 'o', K_V, A[i] != 0, A[i] != 0, 0);
            break;
        case 'i':
            if (A[i] != 0) {
                emit(w, 'i', K_V, 1, 0, 0);
            } else if ((i >= cs && hiatus_i(L + cs, n - cs, i - cs)) ||
                       (i - cs == 1 && n - cs > 3 && L[cs] == 'b' && x1 == 'o')) {
                emit(w, 'i', K_V, 0, 0, 0);
            } else if (pal && vl(x1)) {
                /* silent: the i of ci, gi, sci, gli before a vowel only shows the palatal */
            } else if (hiatus) {
                emit(w, 'i', K_V, 0, 0, 0);
            } else if (vl(x1)) {
                emit(w, 'y', K_G, 0, 0, 0);
            } else if (pv == K_V && x1 != 0) {
                emit(w, 'y', K_G, 0, 0, 1);         /* ai, ei, oi before a consonant: a diphthong */
            } else {
                emit(w, 'i', K_V, 0, 0, 0);         /* and at the end of a word the i is a syllable */
            }
            break;
        case 'u':
            if (i - cs == 4 && spelling(L + cs, n - cs, "computer"))
                emit(w, 'y', K_G, 0, 0, 0);
            if (A[i] != 0) {
                emit(w, 'u', K_V, 1, 0, 0);
            } else if (hiatus) {
                emit(w, 'u', K_V, 0, 0, 0);
            } else if (vl(x1)) {
                emit(w, 'w', K_G, 0, 0, 0);
            } else if (pv == K_V && (w->ph[w->n - 1] == 'a' || w->ph[w->n - 1] == 'e' || w->ph[w->n - 1] == 'E') &&
                       !w->acc[w->n - 1] ) {
                emit(w, 'w', K_G, 0, 0, 1);          /* au, eu */
            } else {
                emit(w, 'u', K_V, 0, 0, 0);
            }
            break;
        case 'c':
            if (x1 == 'c') {
                if (fr(x2)) { emit(w, 'C', K_C, 0, 0, 0); emit(w, 'C', K_C, 0, 0, 0); step = 2; npal = true; }
                else if (x2 == 'h') { emit(w, 'k', K_C, 0, 0, 0); emit(w, 'k', K_C, 0, 0, 0); step = 3; }
                else { emit(w, 'k', K_C, 0, 0, 0); emit(w, 'k', K_C, 0, 0, 0); step = 2; }
            } else if (x1 == 'h' || x1 == 'k') {
                emit(w, 'k', K_C, 0, 0, 0);
                step = 2;
            } else if (fr(x1)) {
                emit(w, 'C', K_C, 0, 0, 0);
                npal = true;
            } else {
                emit(w, 'k', K_C, 0, 0, 0);
            }
            break;
        case 'g':
            if (x1 == 'g') {
                if (fr(x2)) { emit(w, 'J', K_C, 0, 0, 0); emit(w, 'J', K_C, 0, 0, 0); step = 2; npal = true; }
                else if (x2 == 'h') { emit(w, 'g', K_C, 0, 0, 0); emit(w, 'g', K_C, 0, 0, 0); step = 3; }
                else { emit(w, 'g', K_C, 0, 0, 0); emit(w, 'g', K_C, 0, 0, 0); step = 2; }
            } else if (x1 == 'h') {
                emit(w, 'g', K_C, 0, 0, 0);
                step = 2;
            } else if (x1 == 'l' && x2 == 'i' && (vl(x3) || x3 == 0)) {
                emit(w, 'L', K_C, 0, 0, 0);
                step = 2;
                npal = x3 != 0;
            } else if (x1 == 'n') {
                emit(w, 'N', K_C, 0, 0, 0);
                step = 2;
            } else if (fr(x1)) {
                emit(w, 'J', K_C, 0, 0, 0);
                npal = true;
            } else {
                emit(w, 'g', K_C, 0, 0, 0);
            }
            break;
        case 'q':
            emit(w, 'k', K_C, 0, 0, 0);
            break;
        case 'h':
            break;
        case 's':
            if (x1 == 'c' && fr(x2)) {
                emit(w, 'S', K_C, 0, 0, 0);
                step = 2;
                npal = true;
            } else if (x1 == 'c' && x2 == 'h') {
                emit(w, 's', K_C, 0, 0, 0);
                emit(w, 'k', K_C, 0, 0, 0);
                step = 3;
            } else if (x1 == 's') {
                emit(w, 's', K_C, 0, 0, 0);
                emit(w, 's', K_C, 0, 0, 0);
                step = 2;
            } else if (x1 == 'h') {
                emit(w, 'S', K_C, 0, 0, 0);
                step = 2;
            } else if (pv >= 0 && pv != K_C && vl(x1)) {
                emit(w, 'z', K_C, 0, 0, 0);     /* s between vowels is voiced (canepari-1999, rogers-darcangeli-2004) */
            } else if (voiced_cons(x1)) {
                emit(w, 'z', K_C, 0, 0, 0);
            } else {
                emit(w, 's', K_C, 0, 0, 0);
            }
            break;
        case 'z': {
            bool tt = false;

            if (x1 == 'z') {
                uint8_t z = (off & CV_Z_VOICE) ? 'T' : (uint8_t)tab_prefix(it_tab_z, L + i, (size_t)(n - i), 'T');

                emit(w, z, K_C, 0, 0, 0);
                emit(w, z, K_C, 0, 0, 0);
                step = 2;
            } else {
                tt = (off & CV_Z_VOICE) ? false : tab_prefix(it_tab_z, L + i, (size_t)(n - i), 'D') == 'T';
                emit(w, tt ? 'T' : 'D', K_C, 0, 0, 0);
            }
            break;
        }
        case 'b': case 'd': case 'f': case 'l': case 'm': case 'p': case 't': case 'v':
            if (c == 'd' && x1 == 'j') {
                emit(w, 'J', K_C, 0, 0, 0);
                emit(w, 'J', K_C, 0, 0, 0);
                step = 2;
            } else if ((c == 'p' || c == 't') && x1 == 'h') {
                emit(w, c, K_C, 0, 0, 0);
                step = 2;
            } else if (x1 == c) {
                emit(w, c, K_C, 0, 0, 0);
                emit(w, c, K_C, 0, 0, 0);
                step = 2;
            } else {
                emit(w, c, K_C, 0, 0, 0);
            }
            break;
        case 'n':
            if (x1 == 'n') {
                emit(w, 'n', K_C, 0, 0, 0);
                emit(w, 'n', K_C, 0, 0, 0);
                step = 2;
            } else {
                emit(w, 'n', K_C, 0, 0, 0);
            }
            break;
        case 'r':
            if (x1 == 'r') {
                emit(w, 'R', K_C, 0, 0, 0);
                step = 2;
            } else {
                emit(w, 'r', K_C, 0, 0, 0);
            }
            break;
        case 'k':
            emit(w, 'k', K_C, 0, 0, 0);
            break;
        case 'w':
            if (spelling(L + cs, n - cs, "password"))
                emit(w, 'w', K_G, 0, 0, 0);
            else
                emit(w, 'v', K_C, 0, 0, 0);
            break;
        case 'x':
            emit(w, 'k', K_C, 0, 0, 0);
            emit(w, 's', K_C, 0, 0, 0);
            break;
        case 'y':
            if (!(off & CV_FINAL_Y) && pv == K_C && x1 == 0)  /* final y after a consonant is vowel /i/ */
                emit(w, 'i', K_V, 0, 0, 0);
            else
                emit(w, 'y', K_G, 0, 0, 0);
            break;
        case 'j':
            emit(w, 'J', K_C, 0, 0, 0);
            break;
        default:
            break;
        }
        pal = npal;
        i += step;
    }
    if (!marked && cs >= n)
        for (int k = 0; k < w->n; k++)
            w->pre[k] = 1;
}

/* ---- syllables -------------------------------------------------------------------------------- */

static bool onset2(uint8_t a, uint8_t b)
{
    if (strchr("pbtdkgfv", a) != NULL && (b == 'l' || b == 'r'))
        return true;
    if (a == 's' || a == 'z')
        return strchr("ptkfbdgvmnlr", b) != NULL;
    if (a == 'p' && (b == 's' || b == 'n'))
        return true;
    return false;
}

static bool onset3(uint8_t a, uint8_t b, uint8_t c)
{
    return (a == 's' || a == 'z') && strchr("ptkbdg", b) != NULL && (c == 'l' || c == 'r');
}

/* sylstart[j] is the index of the first phone of syllable j; returns the number of syllables. */
static int syllabify(const wp *w, int *sylstart, int *nucleus)
{
    int nuc[MAXP], m = 0;

    for (int i = 0; i < w->n; i++)
        if (w->kind[i] == K_V)
            nuc[m++] = i;
    for (int j = 0; j < m; j++) {
        nucleus[j] = nuc[j];
        if (j == 0) {
            sylstart[0] = 0;
            continue;
        }
        {
            int a = nuc[j - 1] + 1, b = nuc[j];
            int c0, c1, k, t;

            while (a < b && w->coda[a])         /* a glide that closes the syllable before */
                a++;
            c0 = a;
            c1 = b;
            while (c1 > c0 && w->kind[c1 - 1] == K_G)   /* glides before the vowel open its syllable */
                c1--;
            k = c1 - c0;
            if (k == 0) {
                sylstart[j] = c1;
                continue;
            }
            t = 1;
            if (k >= 2 && w->ph[c1 - 2] != w->ph[c1 - 1] && onset2(w->ph[c1 - 2], w->ph[c1 - 1])) {
                t = 2;
                if (k >= 3 && w->ph[c1 - 3] != w->ph[c1 - 2] && onset3(w->ph[c1 - 3], w->ph[c1 - 2], w->ph[c1 - 1]))
                    t = 3;
            }
            sylstart[j] = c1 - t;
        }
    }
    return m;
}

/* ---- stress ------------------------------------------------------------------------------------ */

/* Suffix rule lookup (conv_tab.c): first matching suffix determines the outcome. */
static int tab_find(const it_rule *t, const uint8_t *key, size_t n, int dflt)
{
    for (; t->pat != NULL; t++) {
        size_t k = strlen(t->pat);

        if (k <= n && memcmp(t->pat, key + n - k, k) == 0)
            return t->label;
    }
    return dflt;
}

/* The same for a table whose patterns are prefixes of the key. */
static int tab_prefix(const it_rule *t, const uint8_t *key, size_t n, int dflt)
{
    for (; t->pat != NULL; t++) {
        size_t k = strlen(t->pat);

        if (k <= n && memcmp(t->pat, key, k) == 0)
            return t->label;
    }
    return dflt;
}

/* The syllable that bears the stress, counted from the end (1 is the last), for a word of at least
   two syllables that has no written accent: the penultimate (Serianni 1989), but for the endings
   the table of convention 0 names. */
static int stress_pos(const uint8_t *s, int n, int nsyl, unsigned off)
{
    int pos = (off & CV_STRESS_ENDING) ? 2 : tab_find(it_tab_stress, s, (size_t)n, 2);

    if (!(off & CV_STRESS_ENDING)) {
        static const it_rule lexical[] = {
            { "menu", 1 }, { "password", 2 }, { "ricerca", 2 }, { "ricerche", 2 }, { "parola", 2 }, { "parole", 2 },
            { "uomini", 3 }, { "subito", 3 }, { "abito", 3 }, { "internet", 3 },
            { "pagina", 3 }, { "pagine", 3 }, { "modifica", 3 }, { "modifiche", 3 },
            { "elimina", 3 }, { "eliminano", 4 }, { "paragrafo", 3 }, { "paragrafi", 3 },
            { "numero", 3 }, { "numeri", 3 }, { "verifica", 3 }, { "notifica", 3 },
            { "notifiche", 3 }, { "codice", 3 }, { "codici", 3 }, { "musica", 3 },
            { "ultimo", 3 }, { "ultima", 3 }, { "pubblico", 3 }, { "pubblica", 3 }
        };
        for (size_t j = 0; j < sizeof lexical / sizeof lexical[0]; j++)
            if (spelling(s, n, lexical[j].pat))
                return lexical[j].label > nsyl ? nsyl : lexical[j].label;
        if ((n >= 2 && s[n - 2] == 'i' && hiatus_i(s, n, n - 2)) ||
            (n >= 5 && (!memcmp(s + n - 5, "edere", 5) || !memcmp(s + n - 5, "apere", 5))))
            pos = 2;
    }
    return pos > nsyl ? nsyl : pos;
}

/* Context passed to the stressed mid-vowel decision trees (conv_tree.c): lowercase letters L[0..nl),
   post-apostrophe offset `cs`, vowel position `lp`, syllable count `ns`, and stress index from end `fe`. */
typedef struct mid_ctx {
    const uint8_t *L;
    int            cs, lp, nl, ns, fe;
    bool           func;
} mid_ctx;

static bool tree_asks(const it_node *q, const mid_ctx *c)
{
    const uint8_t *rest = c->L + c->lp, *pre = c->L + c->cs;
    int nrest = c->nl - c->lp, npre = c->lp - c->cs, k = q->n;

    switch (q->kind) {
    case 'n': return k == 0 ? nrest == 1 : nrest >= 1 + k && memcmp(rest + 1, q->s, (size_t)k) == 0;
    case 'f': return nrest >= k && memcmp(rest + nrest - k, q->s, (size_t)k) == 0;
    case 'p': return npre >= k && memcmp(pre + npre - k, q->s, (size_t)k) == 0;
    case 's': return (c->ns > 5 ? 5 : c->ns) == q->s[0] - '0';
    case 'e': return (c->fe > 4 ? 4 : c->fe) == q->s[0] - '0';
    case 'l': return (nrest > 6 ? 6 : nrest) == q->s[0] - '0';
    case 'v': return (vl(rest[nrest - 1]) ? 1 : 0) == q->s[0] - '0';
    case 'i': return (npre == 0 ? 1 : 0) == q->s[0] - '0';
    case 'u': return (c->func ? 1 : 0) == q->s[0] - '0';
    default:  return false;
    }
}

static uint8_t tree_label(const it_node *t, const mid_ctx *c)
{
    int k = 0;

    while (t[k].yes >= 0)
        k = tree_asks(&t[k], c) ? t[k].yes : t[k].no;
    return (uint8_t)t[k].s[0];
}

static uint8_t mid_vowel(uint8_t v, const mid_ctx *c, unsigned off)
{
    if (off & CV_MID_VOWEL)
        return v == 'e' ? 'E' : 'c';
    /* Lexical vowel quality before falling back to spelling. */
    static const it_rule quality[] = {
        { "con", 'o' }, { "sono", 'o' }, { "come", 'o' }, { "lo", 'o' }, { "solo", 'o' },
        { "sola", 'o' }, { "soli", 'o' }, { "sole", 'o' }, { "ancora", 'o' }, { "lavoro", 'o' },
        { "noi", 'o' }, { "voi", 'o' }, { "nome", 'o' }, { "nomi", 'o' }, { "dove", 'o' },
        { "voce", 'o' }, { "voci", 'o' }, { "roma", 'o' }, { "dodici", 'o' }, { "allora", 'o' },
        { "volta", 'c' }, { "volte", 'c' }, { "parola", 'c' }, { "parole", 'c' }, { "uomini", 'c' },
        { "era", 'E' }, { "sei", 'E' }, { "lei", 'E' }, { "certo", 'E' }, { "treno", 'E' },
        { "premi", 'E' }, { "leggi", 'E' }, { "mele", 'E' }, { "problema", 'E' },
        { "ricerca", 'e' }, { "ricerche", 'e' }, { "vedere", 'e' }, { "sapere", 'e' }
    };
    for (size_t j = 0; j < sizeof quality / sizeof quality[0]; j++)
        if (spelling(c->L + c->cs, c->nl - c->cs, quality[j].pat))
            return (uint8_t)quality[j].label;
    return tree_label(v == 'e' ? it_tree_e : it_tree_o, c);
}

/* ---- the word ------------------------------------------------------------------------------------ */

int it_word_pron(const uint8_t *letters, size_t n, unsigned off, clarus_buf *out)
{
    return it_word_pron_ex(letters, n, off, out, NULL);
}

/* The large temporaries of a word's reading, on the scratch stack (base/scratch.h) */
struct pron_tmp {
    wp   w;
    int  sylstart[MAXP], nuc[MAXP];
    char buf[3 * MAXP + 4];
};

static int word_pron_with(const uint8_t *letters, size_t n, unsigned off, clarus_buf *out, it_word_info *info,
                          struct pron_tmp *t)
{
    uint8_t L[MAXL], A[MAXL];
    int nl = 0, cs = 0, nsyl, *sylstart = t->sylstart, *nuc = t->nuc, stressed = -1;
    int content0 = 0;
    size_t last_apos = (size_t)-1;
    wp *w = &t->w;
    char *buf = t->buf;
    size_t o = 0;

    for (size_t i = 0; i < n; i++)
        if (letters[i] == '\'' && i + 1 < n)
            last_apos = i;
    for (size_t i = 0; i < n && nl < MAXL; i++) {
        uint8_t acc, b;

        if (letters[i] == '\'') {
            if (i == last_apos)
                cs = nl;
            continue;
        }
        b = plain(letters[i], &acc);
        if (b == 0)
            continue;
        L[nl] = b;
        A[nl] = acc;
        nl++;
    }
    if (last_apos == (size_t)-1)
        cs = 0;
    memset(w, 0, sizeof *w);
    g2p(L, A, nl, cs, off, w);
    nsyl = syllabify(w, sylstart, nuc);
    if (nsyl == 0)
        return CLARUS_E_DATA;
    /* the syllables of the word after the last apostrophe */
    for (content0 = 0; content0 < nsyl && w->pre[nuc[content0]]; content0++)
        ;
    if (content0 >= nsyl)
        content0 = nsyl - 1;
    {
        int nc = nsyl - content0;

        /* a written accent decides, the last one when there are several */
        for (int j = nsyl - 1; j >= content0; j--)
            if (w->acc[nuc[j]]) {
                stressed = j;
                break;
            }
        if (stressed < 0) {
            int pos = nc == 1 ? 1 : stress_pos(L + cs, nl - cs, nc, off);

            stressed = nsyl - pos;
        }
    }
    if (info != NULL) {
        memset(info, 0, sizeof *info);
        info->nl = nl;
        memcpy(info->L, L, (size_t)nl);
        info->cs = cs;
        info->nsyl = nsyl;
        info->stressed = stressed;
        info->written_accent = 0;
        for (int j = 0; j < nsyl && j < 64; j++) {
            info->lpos[j] = w->lpos[nuc[j]];
            info->written_accent |= w->acc[nuc[j]];
        }
        info->pre_syl = content0;
    }
    if (stressed >= 0 && !w->force[nuc[stressed]] && (w->ph[nuc[stressed]] == 'e' || w->ph[nuc[stressed]] == 'o')) {
        mid_ctx mc = { L, cs, w->lpos[nuc[stressed]], nl, nsyl - content0, nsyl - stressed, (off & IT_W_FUNC) != 0 };

        w->ph[nuc[stressed]] = mid_vowel(w->ph[nuc[stressed]], &mc, off);
    }
    for (int j = 0; j < nsyl; j++) {
        int e = j + 1 < nsyl ? sylstart[j + 1] : w->n;

        buf[o++] = '.';
        buf[o++] = j == stressed ? '1' : '0';
        for (int k = sylstart[j]; k < e && o + 2 < sizeof t->buf; k++)
            buf[o++] = (char)w->ph[k];
    }
    return clarus_buf_append(out, buf, o) == 0 ? 0 : CLARUS_E_NOMEM;
}

int it_word_pron_ex(const uint8_t *letters, size_t n, unsigned off, clarus_buf *out, it_word_info *info)
{
    size_t mark = clarus_scratch_mark();
    struct pron_tmp *t = CLARUS_SCRATCH_NEW(struct pron_tmp, 1);
    int rc = t != NULL ? word_pron_with(letters, n, off, out, info, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* ---- the hook -------------------------------------------------------------------------------------- */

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

/* ---- the completion of a written pronunciation --------------------------------------------------- */

static bool nucleus_sym(uint8_t c) { return c != 0 && strchr("aeEioucy", c) != NULL && c != 'y'; }

/* Completes an annotated pronunciation missing syllable boundaries or stress: inserts syllables via
   Italian onset rules and places unmarked stress on the penult (or single syllable). */
/* complete_given's large temporaries, on the scratch stack (base/scratch.h) */
struct given_tmp {
    wp      w;
    int     sylstart[MAXP], nuc[MAXP], bounds[MAXP];
    uint8_t mark[MAXP];
    char    buf[3 * MAXP + 4];
};

static int complete_given_with(clarus_front *fe, clarus_stretch *u, uint32_t word, const clarus_pron *g,
                               struct given_tmp *t)
{
    const clarus_langdata *L = clarus_front_data(fe);
    wp *w = &t->w;
    int *sylstart = t->sylstart, *nuc = t->nuc, nsyl, stressed = -1;
    uint8_t *mark = t->mark;
    char *buf = t->buf;
    size_t o = 0;
    int *bounds = t->bounds, nb = 0;

    memset(w, 0, sizeof *w);
    for (uint16_t s = 0; s < g->nsyl; s++)
        for (uint16_t j = 0; j < g->syl[s].nphone; j++) {
            uint16_t id = g->phone[g->syl[s].phone0 + j];
            uint8_t c;

            if (id >= L->inv.nphoneme || w->n >= MAXP)
                return CLARUS_E_INTERNAL;
            c = (uint8_t)L->inv.phoneme[id].sym[0];
            if (j == 0 && s > 0)
                bounds[nb++] = w->n;
            w->ph[w->n] = c;
            w->kind[w->n] = nucleus_sym(c) ? K_V : (c == 'y' || c == 'w') ? K_G : K_C;
            mark[w->n] = g->mark != NULL ? g->mark[g->syl[s].phone0 + j] : (uint8_t)CLARUS_PRON_UNMARKED;
            w->n++;
        }
    if (w->n == 0)
        return 0;
    nsyl = syllabify(w, sylstart, nuc);
    if (nsyl == 0)
        return 0;
    if (g->bounded) {                   /* the writer's boundaries stand: a syllable begins where one was written */
        int k = 0, ns = 0;

        for (int i = 0; i < w->n; i++)
            if (i == 0 || (k < nb && bounds[k] == i)) {
                sylstart[ns++] = i;
                if (i != 0)
                    k++;
            }
        nsyl = ns;
    }
    for (int j = 0; j < nsyl; j++) {
        int e = j + 1 < nsyl ? sylstart[j + 1] : w->n;

        for (int i = sylstart[j]; i < e; i++)
            if (w->kind[i] == K_V && mark[i] == 1)
                stressed = j;
    }
    if (stressed < 0 && !g->marked)
        stressed = nsyl >= 2 ? nsyl - 2 : 0;
    for (int j = 0; j < nsyl; j++) {
        int e = j + 1 < nsyl ? sylstart[j + 1] : w->n;

        buf[o++] = '.';
        buf[o++] = j == stressed ? '1' : '0';
        for (int k = sylstart[j]; k < e && o + 2 < sizeof t->buf; k++)
            buf[o++] = (char)w->ph[k];
    }
    return set_from_text(fe, u, word, (const uint8_t *)buf, o);
}

static int complete_given(clarus_front *fe, clarus_stretch *u, uint32_t word, const clarus_pron *g)
{
    size_t mark = clarus_scratch_mark();
    struct given_tmp *t = CLARUS_SCRATCH_NEW(struct given_tmp, 1);
    int rc = t != NULL ? complete_given_with(fe, u, word, g, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

int it_words_ready(const clarus_langdata *d)
{
    return d == NULL ? CLARUS_E_ARG : 0;
}

int it_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;

    if (given != NULL)
        return complete_given(fe, u, word, given);
    rc = clarus_front_root(fe, letters, n, &b);
    if (rc == 1 && b.len > 2 && b.p[0] == '`' && b.p[1] == '[') {
        size_t e = 2;

        while (e < b.len && b.p[e] != ']')
            e++;
        rc = set_from_text(fe, u, word, b.p + 2, e - 2);
        clarus_buf_free(&b);
        return rc;
    }
    if (rc == 1) {                      /* a stem the caller's root dictionary respelled */
        clarus_buf t = CLARUS_BUF_INIT;

        rc = it_word_pron(b.p, b.len, 0, &t);
        clarus_buf_free(&b);
        b = t;
    } else if (rc == 0) {
        bool letter = word < u->nword && (u->word[word].flags & CLARUS_W_LETTER) != 0;

        rc = it_word_pron(letters, n, !letter && it_function_word(clarus_front_data(fe), letters, n) ? IT_W_FUNC : 0, &b);
    }
    if (rc == 0 && b.len > 0)
        rc = set_from_text(fe, u, word, b.p, b.len);
    else if (rc == CLARUS_E_DATA)
        rc = 0;                         /* a word with no vowel is left with no phones */
    clarus_buf_free(&b);
    return rc;
}
