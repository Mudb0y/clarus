/*
 * lang/fr/src/word.c -- French grapheme-to-phoneme conversion, mute-e elision, syllabification,
 * lexical stress, and liaison.
 *
 * Implements standard French orthography and phonology (Tranel 1987, Fougeron and Smith 1993,
 * Walker 2001, Catach 1980, Grevisse and Goosse 2016): nasal vowels before non-doubled nasals,
 * `ill` (/ij/ after consonant, /j/ after vowel), soft `c`/`g`, prevocalic `ti`, pronounced vs.
 * silent final consonants, mute-e dropping under the law of three consonants, Maximal Onset
 * syllabification (single consonant or obstruent+liquid), stress (final non-schwa syllable,
 * secondary on initial syllable of >= 3 syllables, unstressed monosyllabic closed classes),
 * Canadian French vowel/affricate rules, and cross-word liaison/enchaînement carry-over.
 */
#include <string.h>


#include "base/scratch.h"
#include "fr.h"
#include "lang/langdata.h"
#include "pack/schema.h"

/* ---- the phones --------------------------------------------------------------------------- */

enum {
    P_p, P_b, P_t, P_d, P_k, P_g, P_f, P_v, P_s, P_z, P_S, P_Z, P_m, P_n, P_nj, P_ng, P_l, P_r,
    P_j, P_w, P_H, P_T, P_D,
    V_i, V_e, V_E, V_a, V_c, V_o, V_u, V_y, V_eu, V_oe, V_x, V_an, V_En, V_on, V_oen,
    V_I, V_Y, V_U, V_A, V_AE,
    V_long,                         /* the long vowels follow, in the order of LONG_OF               */
    P_COUNT = V_long + 14
};

static const char *const pname[P_COUNT] = {
    "p", "b", "t", "d", "k", "g", "f", "v", "s", "z", "S", "Z", "m", "n", "nj", "ng", "l", "r",
    "j", "w", "H", "T", "D",
    "i", "e", "E", "a", "c", "o", "u", "y", "eu", "oe", "x", "a~", "E~", "o~", "oe~",
    "I", "Y", "U", "A", "@E",
    "i:", "e:", "E:", "a:", "c:", "o:", "u:", "y:", "eu:", "oe:", "a~:", "E~:", "o~:", "oe~:"
};

/* Long counterpart of a short Canadian French vowel, or -1. */
static int long_of(int s)
{
    switch (s) {
    case V_i: return V_long + 0;   case V_e: return V_long + 1;   case V_E: return V_long + 2;
    case V_a: return V_long + 3;   case V_c: return V_long + 4;   case V_o: return V_long + 5;
    case V_u: return V_long + 6;   case V_y: return V_long + 7;   case V_eu: return V_long + 8;
    case V_oe: return V_long + 9;  case V_an: return V_long + 10; case V_En: return V_long + 11;
    case V_on: return V_long + 12; case V_oen: return V_long + 13;
    default: return -1;
    }
}

/* Phone flags: weak e, final mute e, liaison consonant, held schwa, and Canadian French vowel
   orthography markers (long e spelling, letter a, -ss-, circumflex â). */
enum { PF_WEAK = 1, PF_FINALE = 2, PF_LATENT = 4, PF_HOLD = 8, PF_LONGSP = 16, PF_LTRA = 32, PF_ASS = 64, PF_CIRC = 128 };

typedef struct fl_ph { uint8_t s, f, g; } fl_ph;

/* g: more of the spelling's flags */
enum { PG_DBL = 1, PG_ATION = 2 };

enum { MAXPH = 96, MAXW = 80 };

typedef struct wctx {
    uint8_t  w[MAXW + 2];           /* the letters, normalised                                  */
    int      n;
    fl_ph    ph[MAXPH];
    int      np;
    bool     ca;                    /* Canadian French                                           */
    int      coda_carried;          /* consonants of the closing coda handed to the next word, and the first */
    int      coda_first;
    int      lat;                   /* the latent consonant of the spelling, or -1               */
    bool     verb_ent;              /* a final -ent that is a verb's: silent                     */
    bool     mono;                  /* the word has one vowel letter                             */
    bool     weak;                  /* a word of a function class                                */
    bool     numeral;               /* a number word of table/num (CLDR's cardinals), or its plural */
    bool     vend;                  /* a verb form whose last s, t, x, d are silent endings (FI_VEND) */
    fl_ctx  *c;
} wctx;

static bool is_vowel_sym(int s) { return s >= V_i; }

bool fl_vowel_letter(uint8_t c)
{
    switch (c) {
    case 'a': case 'e': case 'i': case 'o': case 'u': case 'y':
    case 0xE0: case 0xE2: case 0xE4: case 0xE8: case 0xE9: case 0xEA: case 0xEB:
    case 0xEE: case 0xEF: case 0xF4: case 0xF6: case 0xF9: case 0xFB: case 0xFC: case 0xFF:
    case 1:                         /* the ligature oe, normalised to 1                         */
        return true;
    default:
        return false;
    }
}

static int at(const wctx *x, int i) { return i >= 0 && i < x->n ? x->w[i] : 0; }
#define L(k) at(x, i + (k))

static bool isv(int c) { return c != 0 && fl_vowel_letter((uint8_t)c); }
static bool iscons(int c) { return c >= 'a' && c <= 'z' && !isv(c); }

static void put(wctx *x, int s, int f)
{
    if (x->np < MAXPH) {
        x->ph[x->np].s = (uint8_t)s;
        x->ph[x->np].f = (uint8_t)f;
        x->ph[x->np].g = 0;
        x->np++;
    }
}

static void put_g(wctx *x, int s, int f, int g)
{
    put(x, s, f);
    if (x->np > 0 && x->ph[x->np - 1].s == s)
        x->ph[x->np - 1].g = (uint8_t)g;
}

/* ---- normalising -------------------------------------------------------------------------- */

static bool is_apos(uint8_t c) { return c == '\'' || c == 0x92 || c == 0x91 || c == 0xB4; }

/* Normalizes Windows-1252 letters: preserves French accents, strips foreign diacritics, and maps `œ` to byte 1. */
static int fold(uint8_t c, uint8_t out[2])
{
    switch (c) {
    case 0xE1: case 0xE3: case 0xE5: out[0] = 'a'; return 1;
    case 0xEC: case 0xED: out[0] = 'i'; return 1;
    case 0xF2: case 0xF3: case 0xF5: case 0xF8: out[0] = 'o'; return 1;
    case 0xFA: out[0] = 'u'; return 1;
    case 0xF1: out[0] = 'n'; return 1;
    case 0xF0: out[0] = 'd'; return 1;
    case 0xDF: out[0] = 's'; out[1] = 's'; return 2;
    case 0x9A: out[0] = 's'; return 1;
    case 0x9C: out[0] = 1; return 1;
    case 0xE6: out[0] = 'a'; out[1] = 'e'; return 2;
    default: out[0] = c; return 1;
    }
}

/* ---- the letters into phones --------------------------------------------------------------- */

/* Does a nasal vowel stand here: the letter at i+k is n or m, and what follows is not a vowel
   letter and not the same letter again? (A final mute e counts as a vowel letter: une.) */
static bool nasal_next(const wctx *x, int i, int k)
{
    int c = L(k);

    if (c != 'n' && c != 'm')
        return false;
    if (isv(L(k + 1)) || L(k + 1) == c)
        return false;
    return true;
}

/* Is the last letter of the word (index n - 1) a letter of the sequence w[i..)? */
static bool at_end(const wctx *x, int i, int len) { return i + len == x->n; }

/* The number of vowel letters before position i, silent u after q and g not counted. */
static int vowels_before(const wctx *x, int i)
{
    int k = 0;

    for (int j = 0; j < i; j++)
        if (isv(x->w[j]) && !(x->w[j] == 'u' && j > 0 && (x->w[j - 1] == 'q' || x->w[j - 1] == 'g') &&
                              (j + 1 < x->n && (x->w[j + 1] == 'e' || x->w[j + 1] == 'i' || x->w[j + 1] == 'y' ||
                                                x->w[j + 1] == 0xE9 || x->w[j + 1] == 0xE8 || x->w[j + 1] == 0xEA))))
            k++;
    return k;
}

static bool is_obs(int s) { return s <= P_v; }              /* p b t d k g f v                    */
static bool is_liq(int s) { return s == P_l || s == P_r; }
static bool is_glide(int s) { return s == P_j || s == P_w || s == P_H; }

/* The sound of an eu spelling: closed before a sounded consonant (peur, jeune), open elsewhere. */
static int eu_sound(const wctx *x, int i, int len)
{
    int j = i + len;                    /* the letter after the vowel                              */
    int c = at(x, j);

    if (c == 0)
        return V_eu;                    /* peu, feu                                                */
    if (c == 's' && (j + 1 == x->n || (j + 1 < x->n && x->w[j + 1] == 'e')))
        return V_eu;                    /* the final -s is mute (bleus, feux...) and -se is z      */
    if (c == 'x' || c == 'z' || c == 't' || c == 'd')
        return V_eu;                    /* mute final letters; -te, -de before a vowel is open     */
    if (c == 's' || c == 'z')
        return V_eu;
    if (c == 'r' && isv(at(x, j + 1)) && at(x, j + 1) != 'e')
        return V_eu;                    /* euro: r begins the next syllable, the eu is open           */
    return V_oe;
}

/* The glide or vowel i before a vowel letter: after an obstruent-and-liquid cluster the i is a
   syllable of its own followed by the glide (crier, plier), after a single consonant a glide. */
static void i_before_vowel(wctx *x)
{
    int k = x->np;

    if (k > 0 && x->ph[k - 1].s == P_j)
        return;                                         /* after ill: the glide is made already   */

    if (k >= 2 && is_obs(x->ph[k - 2].s) && is_liq(x->ph[k - 1].s)) {
        put(x, V_i, 0);
        put(x, P_j, 0);
    } else if (k == 0 || (k >= 1 && !is_vowel_sym(x->ph[k - 1].s))) {
        put(x, P_j, 0);
    } else {
        put(x, V_i, 0);
        put(x, P_j, 0);
    }
}

/* Is the stretch of letters from i to the end of the word a mute ending, as in -e, -es, -ent of a
   verb? Returns the number of letters of a mute ending, 0 if none. */
static int mute_ending(const wctx *x, int i)
{
    if (L(0) == 'e' && at_end(x, i, 1))
        return 1;
    if (L(0) == 'e' && L(1) == 's' && at_end(x, i, 2) && vowels_before(x, i) >= 1)
        return 2;
    if (L(0) == 'e' && L(1) == 'n' && L(2) == 't' && at_end(x, i, 3) && x->verb_ent)
        return 3;
    return 0;
}

/* A consonant letter at the end of the word. Returns the number of letters used, or 0 if the
   letter is not a final one in this sense. Sets x->lat for a silent consonant. */
static int final_consonant(wctx *x, int i)
{
    int c = L(0), p = i > 0 ? x->w[i - 1] : 0;
    bool sounded;

    if (!iscons(c) && c != 'y')
        return 0;
    if (c == 'h')
        return at_end(x, i, 1) ? 1 : 0;
    if (x->vend) {
        /* a form of a verb of a class with the attribute vend: its last letters s, t, x, d are the
           written endings of the verb, which are not said (riegel-2016, the written and the spoken
           endings of the verb); the last of them is the liaison consonant */
        int k = i, last = 0;

        while (k < x->n && (x->w[k] == 's' || x->w[k] == 't' || x->w[k] == 'x' || x->w[k] == 'd'))
            last = x->w[k++];
        if (k == x->n && k > i) {
            x->lat = last == 't' || last == 'd' ? P_t : P_z;
            return k - i;
        }
    }
    if (L(1) == 's' && at_end(x, i, 2) && (c == 't' || c == 'd' || c == 'p' || c == 'r' || c == 'l' || c == 'n' ||
                                           c == 'c' || c == 'g' || c == 'm' || c == 'b' || c == 'f' || c == 'k')) {
        /* plural or verb -s after a consonant letter: the letter is sounded as it would be alone
           for c, r, f, l, k, b; mute with the s for the others */
        if (c == 't' || c == 'd' || c == 'p' || c == 'g' || c == 'm') {
            x->lat = P_z;
            return 2;
        }
        return 0;                      /* the consonant is read by its own rule, then the s       */
    }
    if (c == 'p' && L(1) == 't' && x->numeral)
        return 1;           /* a p before t in a number word is silent (Grevisse and Goosse 2016, the numerals) */
    if (!at_end(x, i, 1))
        return 0;
    switch (c) {
    case 's':
        sounded = false;                                           /* the final s of a plural or a verb  */
        (void)sounded;
        x->lat = P_z;
        return 1;
    case 'x': case 'z':
        x->lat = P_z;
        return 1;
    case 'd':
        x->lat = P_t;
        return 1;
    case 'g':
        if (p == 'n' && i >= 2 && x->w[i - 2] == 'i')
            return 0;                                              /* -ing: a word of English          */
        x->lat = P_k;
        return 1;
    case 'p':
        x->lat = P_p;
        return 1;
    case 't':
        if (p == 'c' || p == 'f' || p == 'l' || p == 'p' || p == 'q' || p == 'x')
            return 0;
        if (p == 's')                                              /* -st: both said                   */
            return 0;
        x->lat = P_t;
        return 1;
    case 'c':
        if (p == 'n' || p == 'r')                                  /* blanc, porc                     */
            return 1;
        return 0;
    case 'b':
        if (p == 'm')
            return 1;
        return 0;
    default:
        return 0;
    }
}

/* The sound-letters after the e at i, up to the next vowel letter or the end: do two or more
   consonants stand there (a closed syllable), the digraphs ch ph th sh gn counting as one and an
   obstruent with a liquid as the start of the next syllable? A lone final consonant closes. */
static bool e_closed(const wctx *x, int i)
{
    int k = i + 1, cnt = 0, first = 0, second = 0;

    while (k < x->n && iscons(x->w[k])) {
        int c1 = x->w[k], c2 = at(x, k + 1);

        if (c1 == 'x') {
            cnt += 2;                                   /* x is two sounds                        */
            if (cnt <= 2) first = 'k';
            k++;
            continue;
        }
        if (cnt == 0) first = c1;
        else if (cnt == 1) second = c1;
        cnt++;
        if (c2 == 'h' && (c1 == 'c' || c1 == 'p' || c1 == 't' || c1 == 's' || c1 == 'g'))
            k++;
        else if (c1 == 'g' && c2 == 'n')
            k++;
        else if (c1 == c2)
            return true;                                /* a double consonant                     */
        k++;
    }
    if (cnt == 0)
        return false;
    if (k >= x->n && cnt == 1)
        return true;                                    /* a lone final consonant closes          */
    if (cnt == 1)
        return false;
    if (cnt == 2 && (second == 'l' || second == 'r') && strchr("pbtdkgcfv", first) != NULL && first != 0)
        return false;                                   /* obstruent and liquid begin the next    */
    return true;
}

/* ---- scanning ------------------------------------------------------------------------------ */

static void scan(wctx *x)
{
    int i = 0, n = x->n;

    while (i < n) {
        int c = x->w[i];
        int m;

        /* the end of the word: mute endings and silent final consonants */
        if (c == 'e' && (m = mute_ending(x, i)) != 0) {
            if (m == 2)
                x->lat = P_z;
            if (m == 3)
                x->lat = P_t;
            put(x, V_x, PF_FINALE);
            i += m;
            continue;
        }
        if (iscons(c) || c == 'y') {
            if ((m = final_consonant(x, i)) != 0) {
                i += m;
                continue;
            }
        }

        switch (c) {
        case 'a': case 0xE0: case 0xE2: case 0xE4:
            if (c == 'a' && L(1) == 'i') {
                if (nasal_next(x, i, 2)) {
                    put(x, V_En, 0);
                    i += 3;
                    break;
                }
                if (L(2) == 'l' && (at_end(x, i, 3) || L(3) == 'l')) {  /* -ail, -aill: travail         */
                    put(x, V_a, 0);
                    put(x, P_j, 0);
                    i += L(3) == 'l' ? 4 : 3;
                    break;
                }
                put(x, (at_end(x, i, 2) && FL_CONV(FL_C_AI)) ? V_e : V_E,          /* a final -ai: C-AI */
                    (!at_end(x, i, 2) && iscons(L(2)) && L(2) != 'm' && L(2) != 'n' && isv(L(3))) ? PF_LONGSP : 0);   /* maison, aider */
                i += 2;
                break;
            }
            if (c == 'a' && L(1) == 'u') {
                put(x, V_o, 0);
                i += 2;
                break;
            }
            if (c == 'a' && L(1) == 0xEE) {                          /* aî: plaît                     */
                put(x, V_E, PF_LONGSP);
                i += 2;
                break;
            }
            if (c == 'a' && L(1) == 'y' && isv(L(2))) {
                put(x, V_E, 0);
                put(x, P_j, 0);
                i += 2;
                break;
            }
            if (c == 'a' && nasal_next(x, i, 1)) {
                put(x, V_an, 0);
                i += 2;
                break;
            }
            put_g(x, V_a, c == 0xE2 ? PF_CIRC : (c == 'a' && L(1) == 's' && L(2) == 's') ? PF_ASS : PF_LTRA,
                  (c == 'a' && L(1) == 't' && L(2) == 'i' && isv(L(3))) ? PG_ATION : 0);
            i++;
            break;

        case 0xE9:
            put(x, V_e, 0);
            i++;
            break;
        case 0xE8: case 0xEA: case 0xEB:
            put(x, V_E, c == 0xEA ? PF_LONGSP : 0);
            i++;
            break;
        case 'e': {
            int nxt = L(1);

            if (nxt == 'a' && L(2) == 'u') {
                put(x, V_o, 0);
                i += 3;
                break;
            }
            if (nxt == 'u') {
                put(x, eu_sound(x, i, 2), 0);
                i += 2;
                break;
            }
            if (nxt == 'i' && L(2) == 'l' && (L(3) == 'l' || at_end(x, i, 3))) {     /* soleil, abeille */
                put(x, V_E, 0);
                put(x, P_j, 0);
                i += L(3) == 'l' ? 4 : 3;
                break;
            }
            if (nxt == 'i') {
                if (nasal_next(x, i, 2)) {
                    put(x, V_En, 0);
                    i += 3;
                } else {
                    put(x, V_E, 0);
                    i += 2;
                }
                break;
            }
            if (nxt == 'y' && isv(L(2))) {
                put(x, V_E, 0);
                put(x, P_j, 0);
                i += 2;
                break;
            }
            if (nxt == 'm' && L(2) == 'm') {                         /* emm: femme, évidemment       */
                put(x, V_a, 0);
                put(x, P_m, 0);
                i += 3;
                break;
            }
            if (nasal_next(x, i, 1)) {                              /* en, em                       */
                if (nxt == 'n' && i > 0 && (x->w[i - 1] == 'i' || x->w[i - 1] == 0xE9) && (at_end(x, i, 2) || true)) {
                    put(x, V_En, 0);                                /* ien, éen                     */
                } else {
                    put(x, V_an, 0);
                }
                i += 2;
                break;
            }
            if (nxt == 'r' && L(2) == 's' && at_end(x, i, 3) && !x->mono) {   /* -ers                         */
                put(x, V_e, 0);
                x->lat = P_z;
                i += 3;
                break;
            }
            if (nxt == 'r' && at_end(x, i, 2)) {                    /* -er                          */
                if (x->mono) {
                    put(x, V_E, 0);
                    put(x, P_r, 0);
                } else {
                    put(x, V_e, 0);
                    x->lat = P_r;
                }
                i += 2;
                break;
            }
            if (nxt == 'z' && at_end(x, i, 2)) {                    /* -ez                          */
                put(x, V_e, 0);
                x->lat = P_z;
                i += 2;
                break;
            }
            if (nxt == 's' && at_end(x, i, 2) && x->mono) {         /* les, des, mes ...            */
                put(x, V_e, 0);
                x->lat = P_z;
                i += 2;
                break;
            }
            if (nxt == 't' && at_end(x, i, 2)) {                    /* -et                          */
                put(x, V_E, 0);
                x->lat = P_t;
                i += 2;
                break;
            }
            if (nxt == 'd' && at_end(x, i, 2)) {
                put(x, V_e, 0);
                x->lat = P_t;
                i += 2;
                break;
            }
            if (e_closed(x, i)) {
                put_g(x, V_E, (nxt == 'r' && L(2) == 'r') ? PF_LONGSP : 0,
                      (iscons(nxt) && nxt == L(2) && nxt != 'r' && nxt != 'm' && nxt != 'n' && nxt != 'l' && i <= 1) ? PG_DBL : 0);   /* closed syllable */
                i++;
                break;
            }
            put(x, V_oe, PF_WEAK);                                  /* open syllable: may drop      */
            i++;
            break;
        }
        case 1:                                                     /* the ligature oe              */
            put(x, eu_sound(x, i, L(1) == 'u' ? 2 : 1), 0);
            i += L(1) == 'u' ? 2 : 1;
            break;

        case 'i': case 0xEE: case 0xEF:
            if (c == 'i' && L(1) == 'l' && L(2) == 'l' && x->numeral) {
                put(x, V_i, 0);     /* ill in a number word is /il/ (Grevisse and Goosse 2016, the numerals) */
                put(x, P_l, 0);
                i += 3;
                break;
            }
            if (c == 'i' && L(1) == 'l' && L(2) == 'l') {
                if (i == 0) {
                    put(x, V_i, 0);
                    put(x, P_l, 0);
                } else if (isv(x->w[i - 1])) {
                    put(x, P_j, 0);
                } else {
                    put(x, V_i, 0);
                    put(x, P_j, 0);
                }
                i += 3;
                break;
            }
            if (c == 'i' && L(1) == 'l' && at_end(x, i, 2) && i > 0 && isv(x->w[i - 1])) {
                put(x, P_j, 0);                                     /* travail, soleil              */
                i += 2;
                break;
            }
            if (c == 'i' && nasal_next(x, i, 1)) {
                put(x, V_En, 0);
                i += 2;
                break;
            }
            if (c == 'i' && i > 0 && L(1) == 'e' && (at_end(x, i, 2) || (L(2) == 's' && at_end(x, i, 3)))) {
                put(x, V_i, 0);                                     /* -ie, -ies: the e is mute     */
                if (L(2) == 's')
                    x->lat = P_z;
                i += at_end(x, i, 2) ? 2 : 3;
                break;
            }
            if (c == 'i' && isv(L(1)) && L(1) != 'i' && true) {
                if (i > 0 && isv(x->w[i - 1]) && !(x->w[i - 1] == 'u' && i >= 2 && (x->w[i - 2] == 'q' || x->w[i - 2] == 'g'))) {
                    put(x, V_i, 0);
                    i++;
                    break;
                }
                i_before_vowel(x);
                i++;
                break;
            }
            put(x, V_i, 0);
            i++;
            break;

        case 'o': case 0xF4: case 0xF6:
            if (c == 'o' && L(1) == 'i') {
                put(x, P_w, 0);
                if (L(2) == 'n' && !isv(L(3)) && L(3) != 'n') {
                    put(x, V_En, 0);
                    i += 3;
                } else {
                    put(x, V_a, 0);
                    i += 2;
                }
                break;
            }
            if (c == 'o' && L(1) == 'y' && isv(L(2))) {
                put(x, P_w, 0);
                put(x, V_a, 0);
                put(x, P_j, 0);
                i += 2;
                break;
            }
            if (c == 'o' && (L(1) == 0xF9 || L(1) == 0xFB)) {        /* où, coûter                    */
                put(x, V_u, 0);
                i += 2;
                break;
            }
            if (c == 'o' && L(1) == 'u') {
                if (isv(L(2)) && L(2) != 'u') {
                    put(x, P_w, 0);
                } else {
                    put(x, V_u, 0);
                }
                i += 2;
                break;
            }
            if (c == 'o' && nasal_next(x, i, 1)) {
                put(x, V_on, 0);
                i += 2;
                break;
            }
            if (c == 0xF4) {
                put(x, V_o, 0);
                i++;
                break;
            }
            {
                /* o is closed (o) at the end of the word, before a silent final consonant and before
                   a lone s between vowels; open (c) elsewhere */
                bool close = false;
                int j = i + 1;

                if (j >= n)
                    close = true;
                else if (L(1) == 's' && isv(L(2)))
                    close = true;
                else if (L(1) == 'z')
                    close = true;
                else if (j + 1 == n && (L(1) == 's' || L(1) == 't' || L(1) == 'x' || L(1) == 'p' || L(1) == 'd' || L(1) == 'z'))
                    close = true;
                else if (L(1) == 's' && at_end(x, i, 2))
                    close = true;
                put(x, close ? V_o : V_c, 0);
                i++;
            }
            break;

        case 'u': case 0xF9: case 0xFB: case 0xFC:
            if (c == 'u' && i > 0 && (x->w[i - 1] == 'q' || x->w[i - 1] == 'g') &&
                (L(1) == 'e' || L(1) == 'i' || L(1) == 'y' || L(1) == 0xE9 || L(1) == 0xE8 || L(1) == 0xEA)) {
                i++;                                                /* qu, gu: the u is silent      */
                break;
            }
            if (c == 'u' && L(1) == 'm' && at_end(x, i, 2) && i > 0 && (x->w[i - 1] == 'i' || x->w[i - 1] == 'e')) {
                put(x, V_c, 0);
                put(x, P_m, 0);
                i += 2;
                break;
            }
            if (c == 'u' && nasal_next(x, i, 1)) {
                put(x, V_oen, 0);
                i += 2;
                break;
            }
            if (c == 'u' && isv(L(1)) && L(1) != 'u') {
                if (L(1) == 'i' && nasal_next(x, i, 2)) {
                    put(x, P_H, 0);
                    put(x, V_En, 0);
                    i += 3;
                    break;
                }
                put(x, P_H, 0);
                i++;
                break;
            }
            put(x, V_y, 0);
            i++;
            break;

        case 'y':
            if (isv(L(1)) && i > 0 && isv(x->w[i - 1])) {            /* between vowels: i j or j      */
                /* the vowel before has made its sound; for ay, oy, uy, ey it added the glide */
                put(x, P_j, 0);
                i++;
                break;
            }
            if (i == 0 && isv(L(1))) {
                put(x, P_j, 0);
                i++;
                break;
            }
            if (nasal_next(x, i, 1)) {
                put(x, V_En, 0);
                i += 2;
                break;
            }
            put(x, V_i, 0);
            i++;
            break;

        case 'b':
            put(x, P_b, 0);
            i += L(1) == 'b' ? 2 : 1;
            break;
        case 'c':
            if (L(1) == 'h') {
                put(x, P_S, 0);
                i += 2;
            } else if (L(1) == 'k') {
                put(x, P_k, 0);
                i += 2;
            } else if (L(1) == 'c' && (L(2) == 'e' || L(2) == 'i' || L(2) == 'y' || L(2) == 0xE9 || L(2) == 0xE8 || L(2) == 0xEA)) {
                put(x, P_k, 0);
                put(x, P_s, 0);
                i += 2;
            } else if (L(1) == 'e' || L(1) == 'i' || L(1) == 'y' || L(1) == 0xE9 || L(1) == 0xE8 || L(1) == 0xEA ||
                       L(1) == 0xEB || L(1) == 0xEE || L(1) == 0xEF) {
                put(x, P_s, 0);
                i++;
            } else {
                put(x, P_k, 0);
                i += L(1) == 'c' ? 2 : 1;
            }
            break;
        case 0xE7:
            put(x, P_s, 0);
            i++;
            break;
        case 'd':
            put(x, P_d, 0);
            i += L(1) == 'd' ? 2 : 1;
            break;
        case 'f':
            put(x, P_f, 0);
            i += L(1) == 'f' ? 2 : 1;
            break;
        case 'g':
            if (L(1) == 't' && i > 0 && x->w[i - 1] == 'n') {       /* vingt, longtemps: mute g     */
                i++;
                break;
            }
            if (L(1) == 'n' && i > 0) {
                put(x, P_nj, 0);
                i += 2;
            } else if (L(1) == 'e' && (L(2) == 'a' || L(2) == 'o')) {
                put(x, P_Z, 0);
                i += 2;
            } else if (L(1) == 'e' || L(1) == 'i' || L(1) == 'y' || L(1) == 0xE9 || L(1) == 0xE8 || L(1) == 0xEA ||
                       L(1) == 0xEE || L(1) == 0xEF) {
                put(x, P_Z, 0);
                i++;
            } else if (L(1) == 'g') {
                if (L(2) == 'e' || L(2) == 'i' || L(2) == 'y') {
                    put(x, P_g, 0);
                    put(x, P_Z, 0);
                } else {
                    put(x, P_g, 0);
                }
                i += 2;
            } else if (L(1) == 'u' && (L(2) == 'e' || L(2) == 'i' || L(2) == 'y' || L(2) == 0xE9 || L(2) == 0xE8 || L(2) == 0xEA)) {
                put(x, P_g, 0);
                i += 2;                                             /* gu before e, i, y            */
            } else if (L(1) == 'n' && i == 0) {
                put(x, P_g, 0);
                i++;
            } else if (L(1) == 'h') {
                put(x, P_g, 0);
                i += 2;
            } else {
                put(x, P_g, 0);
                i++;
            }
            break;
        case 'h':
            i++;
            break;
        case 'j':
            put(x, P_Z, 0);
            i++;
            break;
        case 'k':
            put(x, P_k, 0);
            i++;
            break;
        case 'l':
            put(x, P_l, 0);
            i += L(1) == 'l' ? 2 : 1;
            break;
        case 'm':
            put(x, P_m, 0);
            i += L(1) == 'm' ? 2 : 1;
            break;
        case 'n':
            put(x, P_n, 0);
            i += L(1) == 'n' ? 2 : 1;
            break;
        case 'p':
            if (L(1) == 'h') {
                put(x, P_f, 0);
                i += 2;
            } else if (L(1) == 't' && i > 0 && x->w[i - 1] == 'm') {
                i++;                                                /* compter: the p is mute       */
            } else {
                put(x, P_p, 0);
                i += L(1) == 'p' ? 2 : 1;
            }
            break;
        case 'q':
            put(x, P_k, 0);
            i += L(1) == 'u' ? 2 : 1;
            break;
        case 'r':
            if (L(1) == 'h' && i == 0) {
                put(x, P_r, 0);
                i += 2;
                break;
            }
            put(x, P_r, 0);
            i += L(1) == 'r' ? 2 : 1;
            break;
        case 's':
            if (L(1) == 'c' && (L(2) == 'e' || L(2) == 'i' || L(2) == 'y' || L(2) == 0xE9 || L(2) == 0xE8 || L(2) == 0xEA)) {
                put(x, P_s, 0);
                i += 2;
            } else if (L(1) == 'c' && L(2) == 'h') {
                put(x, P_S, 0);
                i += 3;
            } else if (L(1) == 'h') {
                put(x, P_S, 0);
                i += 2;
            } else if (L(1) == 's') {
                put(x, P_s, 0);
                i += 2;
            } else if (i > 0 && isv(x->w[i - 1]) && isv(L(1))) {
                put(x, P_z, 0);
                i++;
            } else {
                put(x, P_s, 0);
                i++;
            }
            break;
        case 't':
            if (L(1) == 'h') {
                put(x, P_t, 0);
                i += 2;
            } else if (L(1) == 't') {
                put(x, P_t, 0);
                i += 2;
            } else if (L(1) == 'i' && isv(L(2)) && L(2) != 'i' && i > 0 && x->w[i - 1] != 's' && x->w[i - 1] != 'x' &&
                       ((L(2) == 'o' && L(3) == 'n') || (L(2) == 'e' && (L(3) == 'l' || (L(3) == 'u' && L(4) == 'x'))) ||
                        (L(2) == 'a' && L(3) == 'l') || (L(2) == 'e' && L(3) == 'n' && !at_end(x, i, 4)))) {
                put(x, P_s, 0);                                     /* nation, essentiel, initial   */
                i++;
            } else {
                put(x, P_t, 0);
                i++;
            }
            break;
        case 'v':
            put(x, P_v, 0);
            i++;
            break;
        case 'w':
            put(x, P_w, 0);
            i++;
            break;
        case 'x':
            if (i > 0 && x->w[i - 1] == 'e' && i == 1 && isv(L(1))) {
                put(x, P_g, 0);
                put(x, P_z, 0);
            } else if (x->numeral && i > 0 && isv(L(1))) {
                put(x, P_s, 0);     /* an x between vowels in a number word is s (Grevisse and Goosse 2016, the numerals) */
            } else if (L(1) == 'i' && L(2) == 0xE8 && L(3) == 'm') {
                put(x, P_z, 0);                                     /* deuxième, sixième, dixième     */
            } else {
                put(x, P_k, 0);
                put(x, P_s, 0);
            }
            i++;
            break;
        case 'z':
            put(x, P_z, 0);
            i += L(1) == 'z' ? 2 : 1;
            break;
        default:
            i++;
            break;
        }
    }
}

/* ---- the mute e, syllables, stress ---------------------------------------------------------- */

static bool phone_cons(const wctx *x, int k) { return !is_vowel_sym(x->ph[k].s); }

/* The law of three consonants: a weak e between consonants goes where dropping it leaves fewer than
   three together; the e of the first syllable stays. The final mute e becomes the reduced vowel
   after an obstruent and a liquid at the end of the word and goes otherwise; a word that is one
   e alone keeps it, as the reduced vowel. */
static void mute_e(wctx *x)
{
    int nv = 0;
    int first_vowel = -1;

    for (int k = 0; k < x->np; k++)
        if (is_vowel_sym(x->ph[k].s) && !(x->ph[k].f & PF_FINALE)) {
            nv++;
            if (first_vowel < 0)
                first_vowel = k;
        }
    for (int k = 0; k < x->np; k++) {
        fl_ph *p = &x->ph[k];

        if (p->f & PF_FINALE) {
            bool drop = true;

            if (nv == 0) {
                p->s = V_oe;                                        /* le, de, que: the schwa kept  */
                p->f = PF_HOLD;
                drop = false;
            } else if (x->ca) {
                drop = true;                                        /* Canadian French says no final schwa ... */
                if (k >= 2 && x->ph[k - 1].s == P_k && phone_cons(x, k - 2))
                    drop = false, p->f = 0;                         /* ... but after a consonant and k: presque */
            } else if (k >= 2 && phone_cons(x, k - 1) && phone_cons(x, k - 2) && is_obs(x->ph[k - 2].s) && is_liq(x->ph[k - 1].s) &&
                       k >= 3 && is_vowel_sym(x->ph[k - 3].s)) {
                p->f = 0;                                           /* table: the x syllable        */
                drop = false;
            } else if (k >= 3 && phone_cons(x, k - 1) && phone_cons(x, k - 2) && is_obs(x->ph[k - 2].s) && is_liq(x->ph[k - 1].s) &&
                       phone_cons(x, k - 3)) {
                p->f = 0;                                           /* arbre, centre                */
                drop = false;
            }
            if (drop) {
                memmove(p, p + 1, (size_t)(x->np - k - 1) * sizeof *p);
                x->np--;
                k--;
            }
            continue;
        }
        if (p->f & PF_WEAK) {
            int cb = 0, ca = 0;

            if (k == first_vowel)
                continue;
            for (int j = k - 1; j >= 0 && phone_cons(x, j); j--)
                cb++;
            for (int j = k + 1; j < x->np && phone_cons(x, j) && !(x->ph[j].f & PF_FINALE); j++)
                ca++;
            if (k + 1 < x->np && is_vowel_sym(x->ph[k + 1].s))
                continue;
            if (k + 1 >= x->np)
                continue;
            if (cb + ca >= 3 || cb == 0) {
                p->f = 0;
                continue;
            }
            memmove(p, p + 1, (size_t)(x->np - k - 1) * sizeof *p);
            x->np--;
            k--;
        }
    }
}

static bool onset2(int a, int b)
{
    if (is_obs(a) && is_liq(b))
        return !(b == P_l && (a == P_t || a == P_d));              /* tl and dl are not onsets          */
    if (a == P_s && (b == P_p || b == P_t || b == P_k))
        return true;
    return is_glide(b) && !is_vowel_sym(a);
}

static bool onset3(int a, int b, int c)
{
    if (a == P_s && (b == P_p || b == P_t || b == P_k) && is_liq(c))
        return true;
    if (onset2(a, b) && is_glide(c) && is_liq(b))
        return true;
    return false;
}

/* The syllable of each phone: syl[k] = index of the syllable it belongs to; a consonant that follows
   the last vowel closes it. Returns the number of syllables. */
static int syllabify(const wctx *x, int *syl, int *nuc, int maxnuc)
{
    int nn = 0;

    for (int k = 0; k < x->np; k++)
        if (is_vowel_sym(x->ph[k].s) && nn < maxnuc)
            nuc[nn++] = k;
    if (nn == 0) {
        for (int k = 0; k < x->np; k++)
            syl[k] = 0;
        return 0;
    }
    for (int k = 0; k < nuc[0]; k++)
        syl[k] = 0;
    for (int s = 0; s < nn; s++) {
        int from = nuc[s] + 1, to = s + 1 < nn ? nuc[s + 1] : x->np;
        int run = to - from;

        syl[nuc[s]] = s;
        if (s + 1 == nn) {
            for (int k = from; k < to; k++)
                syl[k] = s;                                         /* the coda of the last syllable */
            break;
        }
        {
            int on = run == 0 ? 0 : 1;                              /* a lone consonant goes forward */

            if (run >= 3 && onset3(x->ph[to - 3].s, x->ph[to - 2].s, x->ph[to - 1].s))
                on = 3;
            else if (run >= 2 && onset2(x->ph[to - 2].s, x->ph[to - 1].s))
                on = 2;
            else if (run >= 1)
                on = 1;
            for (int k = from; k < to - on; k++)
                syl[k] = s;
            for (int k = to - on; k < to; k++)
                syl[k] = s + 1;
        }
    }
    return nn;
}

/* Pretonic vowel harmony: open mid /E/ raises to close /e/ before a syllable with a close vowel
   (aimé, blessé, payé; Tranel 1987 ch. 3). */
static void harmony(wctx *x, const int *syl, int nsyl)
{
    for (int k = 0; k < x->np; k++) {
        if (x->ph[k].s != V_E || syl[k] + 1 >= nsyl)
            continue;
        if (k + 1 < x->np && syl[k + 1] == syl[k])
            continue;                                   /* a closed syllable keeps its open vowel */
        for (int j = k + 1; j < x->np; j++) {
            if (!is_vowel_sym(x->ph[j].s))
                continue;
            if (x->ph[j].s == V_e || x->ph[j].s == V_i || x->ph[j].s == V_y || x->ph[j].s == V_u)
                x->ph[k].s = V_e;
            break;
        }
    }
}

/* Canadian French alveolar affrication: /t/, /d/ before high front vowels or /H/ become /T/, /D/. */
static void ca_affricates(wctx *x)
{
    for (int k = 0; k + 1 < x->np; k++)
        if ((x->ph[k].s == P_t || x->ph[k].s == P_d) &&
            (x->ph[k + 1].s == V_i || x->ph[k + 1].s == V_y || x->ph[k + 1].s == P_H))
            x->ph[k].s = x->ph[k].s == P_t ? P_T : P_D;
}

/* Canadian French vowel lengthening, laxing, and /a/ backing rules (Walker 1984; Dumas 1987):
   vowels lengthen before single coda /r, z, Z, v/ (or /vr/) with high vowels tense; other stressed
   closed syllables (and unaccented closed monosyllables) lax high vowels; /o/, nasals, and stressed
   /eu, oe/ lengthen outside secondary stress/weak position; /a/ backs before -ss-/-z-, in final
   stressed -r/silent codas, and in â; long /E:/ follows orthographic markers. */
static void ca_vowels(wctx *x, const int *syl, const int *stress, int nsyl, bool weak)
{
    for (int k = 0; k < x->np; k++) {
        int s = x->ph[k].s, ncoda = 0, c1 = -1, c2 = -1;
        bool closed, lengthen, stressed = false, last_syl, silent_after;

        if (!is_vowel_sym(s) || s == V_x)
            continue;
        for (int j = k + 1; j < x->np && syl[j] == syl[k]; j++) {
            if (ncoda == 0)
                c1 = x->ph[j].s;
            else if (ncoda == 1)
                c2 = x->ph[j].s;
            ncoda++;
        }
        if (k + 1 == x->np || syl[k + 1] != syl[k]) {
            /* the syllable ends here, or the word's closing consonants went into the next word */
            if (x->coda_carried > 0 && k + 1 == x->np) {
                ncoda = x->coda_carried;
                c1 = x->coda_first;
                c2 = -1;
            }
        }
        if (ncoda > 0 && is_vowel_sym(c1))
            ncoda = 0;
        closed = ncoda > 0;
        stressed = stress[syl[k]] == 1;
        last_syl = syl[k] + 1 == nsyl || (syl[k] + 2 == nsyl && x->ph[x->np - 1].s == V_x);
        silent_after = x->coda_carried == 0 && (k + 1 == x->np || (k + 2 == x->np && x->ph[k + 1].s == V_x));
        lengthen = ncoda == 1 ? (c1 == P_r || c1 == P_z || c1 == P_Z || c1 == P_v)
                              : ncoda == 2 && c1 == P_v && c2 == P_r;

        if (s == V_a || s == V_A) {
            bool dark = FL_CONV(FL_C_CA_A) &&                       /* C-CA-A */
                        ((x->ph[k].f & (PF_CIRC | PF_ASS)) != 0 || (s == V_a && ncoda == 1 && c1 == P_z));

            if (!dark && FL_CONV(FL_C_CA_A) && stressed && last_syl && (x->ph[k].f & PF_LTRA) != 0 && (silent_after || (ncoda == 1 && c1 == P_r)))
                dark = true;                    /* la, par, chat, retard: the last syllable */
            if (!dark && FL_CONV(FL_C_CA_A) && stressed && last_syl && ncoda == 1 && c1 == P_r && k > 0 && x->ph[k - 1].s == P_w)
                dark = true;                    /* voir, avoir, espoir: oi before r in the last syllable */
            if (dark) {
                x->ph[k].s = V_A;
                continue;
            }
            if (FL_CONV(FL_C_CA_LEN) && ((stressed && ncoda == 1 && (c1 == P_Z || c1 == P_v)) || (x->ph[k].g & PG_ATION) != 0))
                x->ph[k].s = V_long + 3;        /* a long a: courage, boive, the a of -ation */
            continue;
        }
        if (s == V_E) {
            if ((FL_CONV(FL_C_CA_E) && (x->ph[k].f & PF_LONGSP) != 0 && !weak) ||
                (FL_CONV(FL_C_CA_LEN) && stressed && lengthen && (c1 == P_r || c1 == P_z || c1 == P_Z)))
                x->ph[k].s = (uint8_t)long_of(V_E);
            else if (FL_CONV(FL_C_CA_E) && (x->ph[k].g & PG_DBL) != 0 && !stressed && !weak)
                x->ph[k].s = V_e;               /* e before a doubled consonant, not in the accented syllable */
            continue;
        }
        if (s == V_i || s == V_y || s == V_u) {
            if (lengthen && stressed && FL_CONV(FL_C_CA_LEN)) {
                x->ph[k].s = (uint8_t)long_of(s);
            } else if (closed && ((stressed && !lengthen) || (weak && nsyl == 1)) && FL_CONV(FL_C_CA)) {
                x->ph[k].s = s == V_i ? V_I : s == V_y ? V_Y : V_U;
            }
            continue;
        }
        if (s == V_c) {
            if (stressed && lengthen && c1 == P_r && FL_CONV(FL_C_CA_LEN))
                x->ph[k].s = (uint8_t)long_of(V_c);
            continue;
        }
        if (s == V_o || s == V_an || s == V_En || s == V_on || s == V_oen) {
            if (stress[syl[k]] != 2 && !weak && FL_CONV(FL_C_CA_LEN))
                x->ph[k].s = (uint8_t)long_of(s);
            continue;
        }
        if ((s == V_eu || s == V_oe) && stressed && !weak && FL_CONV(FL_C_CA_LEN))
            x->ph[k].s = (uint8_t)long_of(s);
    }
}

/* ---- the elided clitics ---------------------------------------------------------------------- */

/* Phonemes for elided French clitics (monosyllabic clitics and qu- compounds including quelqu' before un/une). */
static int clitic(const uint8_t *w, int n, fl_ph *out)
{
    static const struct { const char *s; uint8_t ph[6]; } t[] = {
        { "l", { P_l, 255 } }, { "d", { P_d, 255 } }, { "j", { P_Z, 255 } }, { "m", { P_m, 255 } },
        { "t", { P_t, 255 } }, { "s", { P_s, 255 } }, { "n", { P_n, 255 } }, { "c", { P_s, 255 } },
        { "qu", { P_k, 255 } },
        { "jusqu", { P_Z, V_y, P_s, P_k, 255 } }, { "lorsqu", { P_l, V_c, P_r, P_s, P_k, 255 } },
        { "puisqu", { P_p, P_H, V_i, P_s, P_k, 255 } }, { "quoiqu", { P_k, P_w, V_a, P_k, 255 } },
        { "quelqu", { P_k, V_E, P_l, P_k, 255 } },
    };

    for (size_t k = 0; k < sizeof t / sizeof t[0]; k++) {
        size_t m = strlen(t[k].s);

        if ((size_t)n == m && memcmp(w, t[k].s, m) == 0) {
            int np = 0;

            while (t[k].ph[np] != 255) {
                out[np].s = t[k].ph[np];
                out[np].f = 0;
                out[np].g = 0;
                np++;
            }
            return np;
        }
    }
    return -1;
}

/* ---- printing ---------------------------------------------------------------------------------- */

static int print_sym(clarus_buf *out, int s)
{
    const char *nm = pname[s];

    if (nm[1] == 0)
        return clarus_buf_append(out, nm, 1);
    if (clarus_buf_putc(out, '\'') != 0 || clarus_buf_append(out, nm, strlen(nm)) != 0)
        return CLARUS_E_NOMEM;
    return clarus_buf_putc(out, '\'');
}

static int compound_pron(const clarus_langdata *d, const uint8_t *w, size_t n, fl_ctx *c, clarus_buf *out);

/* fl_word_pron's large temporaries, on the scratch stack (base/scratch.h) */
struct pron_tmp {
    wctx    x;
    int     syl[MAXPH], nuc[MAXPH], stress[MAXPH];
    uint8_t norm[MAXW + 2];
};

static int word_pron_with(const clarus_langdata *d, const uint8_t *w0, size_t n0, fl_ctx *c, clarus_buf *out,
                          struct pron_tmp *t)
{
    wctx *x = &t->x;
    bool pausal = false;
    fl_ph pre[8];
    int npre = 0, nsyl;
    int *syl = t->syl, *nuc = t->nuc;
    uint8_t *norm = t->norm;
    size_t nn = 0, cut = 0;
    bool function_word, liaison_class, hyph = false, pure_clitic;

    for (size_t i = 1; i + 1 < n0; i++)
        if (w0[i] == '-' && w0[i - 1] != '-' && w0[i + 1] != '-' && c != NULL)
            return compound_pron(d, w0, n0, c, out);
    memset(x, 0, sizeof *x);
    x->lat = -1;
    x->c = c;
    if (n0 > 1 && w0[n0 - 1] == '-') {
        hyph = true;                                                /* a verb before -il, -on, -y   */
        n0--;
    }
    /* normalise, and find an apostrophe that ends an elided clitic */
    for (size_t i = 0; i < n0 && nn < MAXW; i++) {
        uint8_t f[2];

        if (is_apos(w0[i])) {
            int k = clitic(norm, (int)nn, pre);

            if (cut == 0 && k > 0) {
                npre = k;
                cut = nn;
                nn = 0;
            }
            continue;
        }
        if (w0[i] == '-' && i + 1 < n0)
            continue;
        {
            int m = fold(w0[i], f);

            for (int j = 0; j < m && nn < MAXW; j++)
                norm[nn++] = f[j];
        }
    }
    (void)cut;
    memcpy(x->w, norm, nn);
    x->n = (int)nn;
    x->mono = vowels_before(x, x->n) <= 1;
    x->numeral = x->n > 0 && (fl_numeral_word(d, x->w, (size_t)x->n) ||
                            (x->n > 2 && x->w[x->n - 1] == 's' && fl_numeral_word(d, x->w, (size_t)x->n - 1)));
    {
        char cls[16];
        unsigned fi = x->n > 0 ? fl_func_info(d, x->w, (size_t)x->n, cls) : 0;

        function_word = (fi & FI_WEAK) != 0 || (npre > 0 && x->n == 0);      /* an elided clitic is one */
        pausal = (fi & FI_PAUSAL) != 0;
        x->vend = (fi & FI_VEND) != 0;
        liaison_class = (fi & FI_LIA) != 0;
        if (fi == 0 && x->n > 3) {
            /* the feminine and plural of a prenominal adjective make the liaison as it does */
            static const int cutn[] = { 2, 1 };

            for (size_t k = 0; k < 2 && !liaison_class; k++) {
                int m = x->n - cutn[k];

                if (m >= 3 && ((k == 0 && x->w[m] == 'e' && x->w[m + 1] == 's') || (k == 1 && (x->w[m] == 's' || x->w[m] == 'e')))) {
                    unsigned f2 = fl_func_info(d, x->w, (size_t)m, cls);

                    liaison_class = (f2 & FI_LIA) != 0 && strcmp(cls, "adj-pre") == 0;
                }
            }
        }
    }
    /* a verb in -ent: after a plural subject pronoun, a negation or a relative, or in -aient */
    if (c != NULL && x->n >= 3 && x->w[x->n - 3] == 'e' && x->w[x->n - 2] == 'n' && x->w[x->n - 1] == 't') {
        if (x->n >= 5 && x->w[x->n - 5] == 'a' && x->w[x->n - 4] == 'i')
            x->verb_ent = true;
        else if (x->n >= 6 && x->w[x->n - 4] == x->w[x->n - 5] && x->w[x->n - 4] != 'm' && iscons(x->w[x->n - 4]))
            x->verb_ent = true;                                     /* prennent, mettent             */
        else if (c->prev != NULL) {
            static const char *const subj[] = { "ils", "elles", "qui", "ne", "n", "les", "se", "s", "y" };

            for (size_t k = 0; k < sizeof subj / sizeof subj[0]; k++)
                if (strlen(subj[k]) == c->nprev && memcmp(subj[k], c->prev, c->nprev) == 0)
                    x->verb_ent = true;
        }
        if (x->verb_ent && x->n < 5)
            x->verb_ent = false;                                    /* "ent" alone is not a verb    */
    }
    x->ca = c != NULL && c->dialect == FL_CA;
    x->weak = function_word;
    scan(x);
    mute_e(x);
    if (x->ca && FL_CONV(FL_C_CA))
        ca_affricates(x);                                          /* C-CA */
    if (x->lat < 0 && liaison_class && x->n >= 2 && x->w[x->n - 1] == 'n' && x->np > 0 &&
        (x->ph[x->np - 1].s == V_an || x->ph[x->np - 1].s == V_En || x->ph[x->np - 1].s == V_on || x->ph[x->np - 1].s == V_oen))
        x->lat = P_n;                                               /* un, on, en, bon: the n of the nasal */
    /* a numeral of the attribute pausal (table/func): its last consonant is said before a pause and a
       vowel and is silent before a consonant (Grevisse and Goosse 2016, the pronunciation of the cardinal
       numerals); a ten in a compound keeps its t before a consonant (C-NUMJOIN) */
    if ((pausal || (c != NULL && c->force_lat)) && x->np > 0) {
        bool follow = c != NULL && !c->brk_after && c->next != NULL && c->nnext > 0;
        bool vowel_after = follow && (fl_vowel_letter(c->next[0]) || c->next[0] == 'h' || c->next[0] == 0x9C || c->next[0] == 0xE6);

        if (pausal && x->lat >= 0 && !vowel_after && !follow) {
            put(x, x->lat == P_z ? P_s : x->lat, 0);                /* said at a pause                 */
            x->lat = -1;
        } else if (pausal && follow && !vowel_after && x->lat < 0 && !is_vowel_sym(x->ph[x->np - 1].s)) {
            x->np--;                                                /* a sounded last consonant: silent before a consonant */
        } else if (c != NULL && c->force_lat && follow && !vowel_after && x->lat == P_t) {
            put(x, P_t, 0);                                         /* vingt-deux, vingt-cinq          */
            x->lat = -1;
        }
    }
    /* the clitic's sounds go in front */
    if (npre > 0 && npre + x->np < MAXPH) {
        memmove(&x->ph[npre], &x->ph[0], (size_t)x->np * sizeof x->ph[0]);
        memcpy(&x->ph[0], pre, (size_t)npre * sizeof pre[0]);
        x->np += npre;
    }
    if (x->np == 0)
        return CLARUS_E_DATA;
    /* a pure-consonant elided clitic attaches its consonants to the following word's first syllable */
    pure_clitic = npre > 0 && x->n == 0;
    for (int k = 0; k < x->np && pure_clitic; k++)
        if (is_vowel_sym(x->ph[k].s))
            pure_clitic = false;
    /* what the word hands to the next: the consonants of a dropped final schwa syllable, and the
       liaison consonant, both carried into the next word's first syllable */
    if (c != NULL) {
        c->ncarry_out = 0;
        c->carry_out_latent = false;
    }
    if (c != NULL && !c->brk_after && c->next != NULL && c->nnext > 0) {
        int nx = c->next[0];
        bool vowel_next = fl_vowel_letter((uint8_t)nx) || nx == 'h' || nx == 0x9C || nx == 0xE6;
        bool lia_ok = true;

        if (x->n == 2 && x->w[0] == 'e' && x->w[1] == 't')
            lia_ok = false;                                         /* `et` never triggers liaison */
        if (!c->in_compound && fl_func_info(d, x->w, (size_t)x->n, NULL) != 0 && c->nnext > 0) {
            size_t e = 0;

            while (e < c->nnext && c->next[e] != '-')
                e++;
            if (fl_numeral_word(d, c->next, e) && fl_func_info(d, x->w, (size_t)x->n, NULL) != 0) {
                char cl[16];

                fl_func_info(d, x->w, (size_t)x->n, cl);
                if (strcmp(cl, "num") == 0)
                    lia_ok = false;                                 /* a numeral before a numeral: cent un   */
            }
        }
        if (vowel_next) {
            if (x->np >= 2 && x->ph[x->np - 1].s == V_x && is_vowel_sym(x->ph[x->np - 1].s) && FL_CONV(FL_C_CARRY)) {
                int run = 0, on;                                    /* a dropped final schwa: C-CARRY */

                for (int k = x->np - 2; k >= 0 && !is_vowel_sym(x->ph[k].s); k--)
                    run++;
                on = run >= 3 && onset3(x->ph[x->np - 4].s, x->ph[x->np - 3].s, x->ph[x->np - 2].s) ? 3
                   : run >= 2 && onset2(x->ph[x->np - 3].s, x->ph[x->np - 2].s) ? 2 : run >= 1 ? 1 : 0;
                if (run - on >= 0 && x->np - 1 - run > 0) {
                    for (int k = 0; k < on && c->ncarry_out < FL_CARRY_MAX; k++)
                        c->carry_out[c->ncarry_out++] = x->ph[x->np - 1 - on + k].s;
                    x->np -= on + 1;
                }
            }
            /* the consonants that close the last syllable go with the vowel that begins the next word
               (the consonantal linking: C-CARRY; an elided clitic of consonants alone always does) */
            if (FL_CONV(FL_C_CARRY) || pure_clitic) {
                int run = 0;

                for (int k = x->np - 1; k >= 0 && !is_vowel_sym(x->ph[k].s); k--)
                    run++;
                bool use_lat = x->lat >= 0 && lia_ok && (liaison_class || hyph);

                if (run > 0 && run <= 3 && (run < x->np || pure_clitic) && c->ncarry_out == 0 && !use_lat) {
                    x->coda_carried = run;
                    x->coda_first = x->ph[x->np - run].s;
                    for (int k = 0; k < run && c->ncarry_out < FL_CARRY_MAX; k++)
                        c->carry_out[c->ncarry_out++] = x->ph[x->np - run + k].s;
                    x->np -= run;
                }
            }
            if (x->lat >= 0 && lia_ok && (liaison_class || hyph) && c->ncarry_out < FL_CARRY_MAX) {
                c->carry_out[c->ncarry_out++] = x->lat;
                c->carry_out_latent = true;
            }
        }
    }
    if (c != NULL && c->ncarry_in > 0 && x->np + c->ncarry_in < MAXPH) {
        memmove(&x->ph[c->ncarry_in], &x->ph[0], (size_t)x->np * sizeof x->ph[0]);
        for (int k = 0; k < c->ncarry_in; k++) {
            x->ph[k].s = (uint8_t)c->carry_in[k];
            x->ph[k].f = 0;
        }
        x->np += c->ncarry_in;
    }
    if (x->np == 0 && pure_clitic)
        return 0;                                                   /* nothing is left to say for it */
    nsyl = syllabify(x, syl, nuc, MAXPH);
    if (nsyl == 0)
        return CLARUS_E_DATA;
    if (!x->ca || !FL_CONV(FL_C_CA))
        harmony(x, syl, nsyl);                                      /* Canada makes none: C-CA */

    /* stress: the last syllable that is not the reduced-vowel syllable of a final cluster; a
       monosyllable of a closed class is unstressed; the first syllable of three or more is 2 */
    {
        int last = nsyl - 1, nsylc = nsyl;
        int *stress = t->stress;

        if (x->ph[nuc[last]].s == V_x && nsyl >= 2 && nuc[last] == x->np - 1) {
            last--;
            nsylc--;
        }
        for (int s = 0; s < nsyl; s++)
            stress[s] = 0;
        /* in Canada the stress digit of a monosyllable follows its level once the plan has one (C-STRESS) */
        if (!(nsyl == 1 && (c != NULL && c->have_level && x->ca && FL_CONV(FL_C_STRESS) ? c->level == -1 : function_word)))
            stress[last] = 1;
        if (nsylc >= 3 && last > 0)
            stress[0] = 2;

        if (x->ca)
            ca_vowels(x, syl, stress, nsyl, c != NULL && c->have_level && c->level == -1);

        /* print */
        {
            int cur = -1;

            for (int k = 0; k < x->np; k++) {
                if (syl[k] != cur) {
                    if (clarus_buf_putc(out, '.') != 0)
                        return CLARUS_E_NOMEM;
                    cur = syl[k];
                }
                if (is_vowel_sym(x->ph[k].s)) {
                    if (clarus_buf_putc(out, (char)('0' + stress[syl[k]])) != 0)
                        return CLARUS_E_NOMEM;
                }
                if (print_sym(out, x->ca && x->ph[k].s == V_oe && (x->ph[k].f & PF_HOLD) ? V_AE : x->ph[k].s) != 0)
                    return CLARUS_E_NOMEM;
            }
        }
    }
    return 0;
}

int fl_word_pron(const clarus_langdata *d, const uint8_t *w0, size_t n0, fl_ctx *c, clarus_buf *out)
{
    size_t mark = clarus_scratch_mark();
    struct pron_tmp *t = CLARUS_SCRATCH_NEW(struct pron_tmp, 1);
    int rc = t != NULL ? word_pron_with(d, w0, n0, c, out, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* Hyphenated compound numerals (`vingt-deux`, `quatre-vingt-dix-neuf`): spoken as one prosodic group
   with internal linking rules (ten keeps final /t/ before consonant, schwa before d/tr, liaison before h),
   full schwa on non-final parts, primary stress on final syllable, secondary on initial if >= 3 syl. */
/* compound_pron's large temporaries, on the scratch stack (base/scratch.h) */
struct compound_tmp {
    char acc[512];
    char seg[160];
};

static int compound_with(const clarus_langdata *d, const uint8_t *w, size_t n, fl_ctx *c, clarus_buf *out,
                         struct compound_tmp *tm)
{
    enum { MAXC = 8 };
    const uint8_t *cs[MAXC];
    size_t cl[MAXC];
    int nc = 0;
    char *acc = tm->acc;
    size_t na = 0;
    int ci[FL_CARRY_MAX], nci = 0;
    bool lat = false;
    size_t from = 0;

    for (size_t i = 0; i <= n && nc < MAXC; i++)
        if (i == n || w[i] == '-') {
            if (i > from) {
                cs[nc] = w + from;
                cl[nc] = i - from;
                nc++;
            }
            from = i + 1;
        }
    for (int k = 0; k < nc; k++) {
        fl_ctx t = *c;
        clarus_buf g = CLARUS_BUF_INIT;
        int rc;
        const char *p;
        size_t m;
        char *seg = tm->seg;

        t.prev = k > 0 ? cs[k - 1] : c->prev;
        t.nprev = k > 0 ? cl[k - 1] : c->nprev;
        t.next = k + 1 < nc ? cs[k + 1] : c->next;
        t.nnext = k + 1 < nc ? cl[k + 1] : c->nnext;
        t.brk_after = k + 1 < nc ? false : c->brk_after;
        t.force_lat = k + 1 < nc && FL_CONV(FL_C_NUMJOIN);
        t.in_compound = k + 1 < nc;
        if (k > 0 && cl[k] == 5 && memcmp(cs[k], "vingt", 5) == 0 && cl[k - 1] == 6 && memcmp(cs[k - 1], "quatre", 6) == 0) {
            t.brk_after = true;                                 /* quatre-vingt: no t of its own          */
            t.force_lat = false;
        }
        t.have_level = k + 1 == nc && c->have_level;
        t.ncarry_in = k > 0 ? nci : c->ncarry_in;
        t.carry_in_latent = k > 0 ? lat : c->carry_in_latent;
        for (int q = 0; q < t.ncarry_in; q++)
            t.carry_in[q] = k > 0 ? ci[q] : c->carry_in[q];
        rc = fl_word_pron(d, cs[k], cl[k], &t, &g);
        if (rc != 0 && rc != CLARUS_E_DATA) {
            clarus_buf_free(&g);
            return rc;
        }
        nci = t.ncarry_out;
        lat = t.carry_out_latent;
        for (int q = 0; q < nci; q++)
            ci[q] = t.carry_out[q];
        if (k + 1 == nc) {
            c->ncarry_out = t.ncarry_out;
            c->carry_out_latent = t.carry_out_latent;
            for (int q = 0; q < nci; q++)
                c->carry_out[q] = t.carry_out[q];
        }
        p = (const char *)g.p;
        m = g.len;
        if (m == 0 || m + 8 >= sizeof tm->seg) {
            clarus_buf_free(&g);
            continue;
        }
        memcpy(seg, p, m);
        seg[m] = 0;
        clarus_buf_free(&g);
        /* the join with what stands before */
        if (na > 0 && acc[na - 1] == 't' && FL_CONV(FL_C_NUMJOIN)) {
            const bool ca = fl_dialect_of(d) == FL_CA;

            if (seg[0] == '.' && seg[1] == 'H') {
                na--;
                memmove(seg + 2, seg + 1, strlen(seg));         /* .H -> .tH, an affricate in Canada */
                seg[1] = ca ? 'T' : 't';
            } else if (ca && seg[0] == '.' && seg[1] != 'n' && seg[1] != 'm' && !(seg[1] >= '0' && seg[1] <= '2') &&
                       (seg[1] == 'd' || seg[1] == 'k' || seg[1] == 's' || seg[1] == 't' || seg[1] == 'p' || seg[1] == 'b')) {
                acc[na - 1] = 'n';                              /* Canada: a nasal consonant takes the place of t */
            } else if (ca && seg[0] == '.' && seg[1] == 'n') {
                na--;                                           /* before n there is none: vingt-neuf             */
            } else if (!ca && seg[0] == '.' && (seg[1] == 'd' || (seg[1] == 't' && seg[2] == 'r'))) {
                /* a schwa keeps t and d (or tr) apart before a rounded vowel: vingt-deux, trente-trois */
                const char *v = seg + (seg[1] == 'd' ? 2 : 3);

                while (*v >= '0' && *v <= '2')
                    v++;
                if (na + 8 < sizeof tm->acc && (v[0] == 'u' || v[0] == 'w' || v[0] == 'o' || v[0] == 'c' || v[0] == 'y' ||
                                            (v[0] == '\'' && (v[1] == 'e' || v[1] == 'o')))) {
                    na--;
                    memcpy(acc + na, ".t0'oe'", 7);
                    na += 7;
                }
            }
        }
        if (k + 1 == nc && k > 0 && FL_CONV(FL_C_NUMJOIN)) {
            /* the last part of a compound keeps no reduced vowel: its consonants close the syllable before */
            size_t sl = strlen(seg), dot = sl;

            while (dot > 0 && seg[dot - 1] != '.')
                dot--;
            if (dot > 1 && sl >= 3 && seg[sl - 1] == 'x' && (seg[sl - 2] == '0' || seg[sl - 2] == '1') && sl - dot >= 4) {
                memmove(seg + dot - 1, seg + dot, sl - dot - 2);
                seg[sl - 3] = 0;
            }
        }
        /* the reduced vowel of a part that is not the last is the full one */
        if (k + 1 < nc && FL_CONV(FL_C_NUMJOIN))
            for (char *q = seg; *q != 0; q++)
                if (*q == 'x' && (q == seg || q[-1] != '\''))
                    memmove(q + 4, q + 1, strlen(q)), memcpy(q, "'oe'", 4);
        if (na + strlen(seg) + 1 >= sizeof tm->acc)
            break;
        memcpy(acc + na, seg, strlen(seg));
        na += strlen(seg);
    }
    /* the stress of the group */
    {
        int digits = 0, at = 0;

        for (size_t q = 0; q < na; q++)
            if (acc[q] >= '0' && acc[q] <= '2')
                digits++;
        for (size_t q = 0; q < na; q++)
            if (acc[q] >= '0' && acc[q] <= '2') {
                acc[q] = at == digits - 1 ? '1' : (at == 0 && digits >= 3) ? '2' : '0';
                at++;
            }
    }
    if (na == 0)
        return CLARUS_E_DATA;
    return clarus_buf_append(out, acc, na) == 0 ? 0 : CLARUS_E_NOMEM;
}

static int compound_pron(const clarus_langdata *d, const uint8_t *w, size_t n, fl_ctx *c, clarus_buf *out)
{
    size_t mark = clarus_scratch_mark();
    struct compound_tmp *tm = CLARUS_SCRATCH_NEW(struct compound_tmp, 1);
    int rc = tm != NULL ? compound_with(d, w, n, c, out, tm) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* ---- the hook ---------------------------------------------------------------------------------- */

/* What the word before `word` hands into it: filled into *in (carry_in, ncarry_in, carry_in_latent). */
static void carry_into(clarus_front *fe, const clarus_langdata *d, clarus_stretch *u, uint32_t word, fl_ctx *in)
{
    const uint8_t *pl, *nl = NULL;
    size_t pn, nn = 0;
    fl_ctx c;
    clarus_buf b = CLARUS_BUF_INIT;
    bool cap;

    in->ncarry_in = 0;
    in->carry_in_latent = false;
    if (word == 0 || u == NULL || u->word[word].nbrk_before != 0 || u->word[word].phrase != u->word[word - 1].phrase)
        return;
    if (clarus_front_word_text(fe, word - 1, &pl, &pn, &cap) != 0 || pn == 0 || clarus_front_word_text(fe, word, &nl, &nn, &cap) != 0)
        return;
    if (u->word[word - 1].flags & CLARUS_W_PRON)
        return;
    memset(&c, 0, sizeof c);
    c.dialect = fl_dialect_of(d);
    c.next = nl;
    c.nnext = nn;
    c.brk_after = (u->word[word - 1].flags & CLARUS_W_LETTER) != 0;
    if (word >= 2 && clarus_front_word_text(fe, word - 2, &c.prev, &c.nprev, &cap) != 0)
        c.prev = NULL;
    c.cap = cap;
    if (clarus_front_word_text(fe, word - 1, &pl, &pn, &cap) == 0)
        c.cap = cap;
    if (fl_word_pron(d, pl, pn, &c, &b) == 0) {
        for (int k = 0; k < c.ncarry_out; k++)
            in->carry_in[k] = c.carry_out[k];
        in->ncarry_in = c.ncarry_out;
        in->carry_in_latent = c.carry_out_latent;
    }
    clarus_buf_free(&b);
}

int fl_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given)
{
    const clarus_langdata *d = clarus_front_data(fe);
    fl_ctx c;
    clarus_buf b = CLARUS_BUF_INIT;
    clarus_pron p;
    int rc;
    bool cap;

    if (given != NULL || n == 0)
        return CLARUS_E_NOSYS;
    memset(&c, 0, sizeof c);
    c.dialect = fl_dialect_of(d);
    carry_into(fe, d, u, word, &c);
    {
        const uint8_t *tl;
        size_t tn;

        if (clarus_front_word_text(fe, word, &tl, &tn, &cap) == 0)
            c.cap = cap;
    }
    if (word > 0 && clarus_front_word_text(fe, word - 1, &c.prev, &c.nprev, &cap) != 0)
        c.prev = NULL;
    if (u != NULL && word + 1 < u->nword) {
        if (clarus_front_word_text(fe, word + 1, &c.next, &c.nnext, &cap) != 0)
            c.next = NULL;
        c.brk_after = u->word[word + 1].nbrk_before != 0 || u->word[word + 1].phrase != u->word[word].phrase;
    } else {
        c.brk_after = true;
    }
    c.brk_before = u != NULL && u->word[word].nbrk_before != 0;
    if (u != NULL && (u->word[word].flags & CLARUS_W_LETTER) != 0)
        c.brk_after = true;                                         /* a digit said by name stands alone    */
    if (u != NULL) {
        c.have_level = true;
        c.level = u->word[word].level;
    }
    rc = fl_word_pron(d, letters, n, &c, &b);
    if (rc == CLARUS_E_DATA || (rc == 0 && b.len == 0)) {
        clarus_pron none;

        memset(&none, 0, sizeof none);                              /* nothing to say for it: no syllable   */
        clarus_buf_free(&b);
        return clarus_front_set_pron(fe, u, word, &none);
    }
    if (rc == 0 && b.len > 0) {
        rc = clarus_pron_parse_as(d, CLARUS_PRON_REPORT, b.p, b.len, &p, clarus_front_arena(fe));
        if (rc > 0)
            rc = clarus_front_set_pron(fe, u, word, &p);
        else if (rc == 0)
            rc = CLARUS_E_INTERNAL;
    }
    clarus_buf_free(&b);
    return rc < 0 ? rc : 0;
}

/* Prepends carried liaison/enchaînement consonants to the first syllable of each receiving word,
   marking `reserved[0]` and CLARUS_PH_LATENT as needed after all word pronunciations are resolved. */
int fl_sandhi_carry(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);

    for (uint32_t w = 1; w < u->nword; w++) {
        const clarus_word *wd = &u->word[w];
        fl_ctx in;

        if (wd->nsyl == 0)
            continue;
        memset(&in, 0, sizeof in);
        carry_into(fe, d, u, w, &in);
        const uint8_t *pl;
        size_t pn;
        bool cl = false, cap;

        if (in.ncarry_in > 0 && clarus_front_word_text(fe, w - 1, &pl, &pn, &cap) == 0 && pn > 0 && pl[pn - 1] == '\'')
            cl = true;                                              /* the sounds of an elided clitic stay in the group */
        for (int k = 0; k < in.ncarry_in; k++) {
            clarus_phone *p = &u->phone[u->syl[wd->syl0].phone0 + (uint32_t)k];

            p->reserved[0] = cl ? 2 : 1;
            if (k + 1 == in.ncarry_in && in.carry_in_latent)
                p->flags |= CLARUS_PH_LATENT;
        }
    }
    return 0;
}
