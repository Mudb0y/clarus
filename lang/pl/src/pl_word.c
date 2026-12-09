/*
 * lang/pl/src/pl_word.c -- Polish grapheme-to-phoneme, syllabification, and word stress.
 *
 * Contract: pl.h. Rules follow published descriptions of Polish orthography and phonology (cite
 * gussmann-2007, jassem-2003, ostaszewska-tambor-2000). Nothing here names an individual word:
 * every rule operates on classes of letters, sounds, or endings.
 *
 * THE STEPS, in this order:
 *   1. Letters to phones (lts): the digraphs and the soft series (ci si zi ni dzi, and the glide
 *      that stands for the i of a hard consonant before a vowel), the nasal vowels (one symbol
 *      each wherever they stand, the convention NASAL-BARE; with it left out, a vowel and
 *      the nasal consonant of the place of the next sound before a stop; before l and ł and at the
 *      end of a word the oral vowel for ę; a nasal vowel of its own before a fricative), au and eu
 *      as diphthongs and as two vowels where a prefix or a learned ending says so.
 *   2. Voicing within the word, right to left: an obstruent takes the voice of the obstruent after
 *      it, a word-final one is voiceless, and w and rz after a voiceless obstruent are voiceless.
 *   3. Syllables: round each vowel, the consonants between two vowels divided by the onsets
 *      Polish has (an obstruent and a liquid or glide; a sibilant and a stop).
 *   4. Stress: the last syllable but one, with the published exceptions (the endings -yka and
 *      -ika; the endings of the conditional and of the past that are not counted).
 * The word's group is printed as the report writes it, and read back by the shared reader.
 */
#include <string.h>

#include "pl.h"

enum { PW_MAX = 96, SYL_MAX = 40 };

/* flags of a phone */
enum {
    F_CODA   = 1u << 0,     /* belongs to the coda of the syllable before: the glide of au and eu, the
                               nasal consonant of a nasal vowel                                    */
    F_AFFR   = 1u << 1,     /* the first half of an affricate written as two phones (t L, d R)      */
    F_PROG   = 1u << 2,     /* w and rz: devoiced after a voiceless obstruent                       */
    F_ONGL   = 1u << 3      /* a glide that stands for the i before a vowel: onset of that vowel   */
};

typedef struct pw {
    char     ph[PW_MAX];
    uint8_t  fl[PW_MAX];
    int      n;
    unsigned off;       /* ablation bitmask (pl.h PLC_*); zero in normal engine operation */
} pw;

static bool vowel_ph(char c) { return c != 0 && strchr("ieEacuox", c) != NULL; }
static bool is_voiced(char c) { return c != 0 && strchr("bdgvzRZJD", c) != NULL; }
static bool is_voiceless(char c) { return c != 0 && strchr("ptkfsLSCTA", c) != NULL; }
static bool is_obstruent(char c) { return is_voiced(c) || is_voiceless(c); }

static char voice_of(char c)
{
    static const char vl[] = "ptkfsLSCT", vd[] = "bdgvzRZJD";
    const char *p = c != 0 ? strchr(vl, c) : NULL;

    return p != NULL ? vd[p - vl] : c;
}

static char devoice_of(char c)
{
    static const char vl[] = "ptkfsLSCT", vd[] = "bdgvzRZJD";
    const char *p = c != 0 ? strchr(vd, c) : NULL;

    return p != NULL ? vl[p - vd] : c;
}

/* ---- letters ---------------------------------------------------------------------------------- */

bool pl_is_vowel_letter(uint8_t b)
{
    return b == 'a' || b == 'e' || b == 'i' || b == 'o' || b == 'u' || b == 'y' || b == PL_O_ACUTE ||
           b == PL_A_OGONEK || b == PL_E_OGONEK;
}

bool pl_has_vowel(const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (pl_is_vowel_letter(s[i]))
            return true;
    return false;
}

uint8_t pl_base_letter(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL && d->charset[b].klass == CLARUS_CH_LETTER &&
        (d->charset[b].flags & CLARUS_CHF_OWN) == 0)
        return d->charset[b].base;
    return b;
}

/* The word's letters read as the alphabet of Polish: a letter of another language as its base letter,
   and the sharp s as two. Writes into s2; returns the length. */
static size_t normalise(const clarus_langdata *d, const uint8_t *s, size_t n, uint8_t *s2, size_t cap)
{
    size_t m = 0;

    for (size_t i = 0; i < n && m + 2 < cap; i++) {
        uint8_t b = s[i];

        if (b == 0xDF) {                    /* the sharp s */
            s2[m++] = 's';
            s2[m++] = 's';
            continue;
        }
        b = pl_base_letter(d, b);
        if ((b >= 'a' && b <= 'z') || b >= 0x80)
            s2[m++] = b;                    /* digits and the rest are not part of a word's sounds */
    }
    return m;
}

/* ---- 1. letters to phones ---------------------------------------------------------------------- */

static void put(pw *w, char c, unsigned fl)
{
    if (w->n < PW_MAX - 1) {
        w->ph[w->n] = c;
        w->fl[w->n] = (uint8_t)fl;
        w->n++;
    }
}

/* Is s[i..] the beginning of one of the letters of a vowel (a following i is then a glide's)? */
static bool vowel_at(const uint8_t *s, size_t m, size_t i)
{
    return i < m && pl_is_vowel_letter(s[i]);
}

/* The prefixes of native words that end in a vowel before a root that begins with u: after them au
   and eu are two vowels (zaufać, nauczyć), and not the diphthongs of borrowed words. */
static bool hiatus_prefix(const uint8_t *s, size_t m, size_t i)
{
    static const char *const pre[] = { "na", "za", "nie", "prze", "pra", "poza", NULL };

    for (int k = 0; pre[k] != NULL; k++) {
        size_t l = strlen(pre[k]);

        if (i + 1 == l && memcmp(s, pre[k], l) == 0 && i + 1 < m)     /* the vowel is the prefix's last letter */
            return true;
    }
    return false;
}

/* The learned endings in which eu is two vowels (the Latin -eum; the Greek -eusz). */
static bool hiatus_ending(const uint8_t *s, size_t m, size_t i)
{
    size_t rest = m - i;            /* s[i] is the e of eu */

    return (rest >= 3 && memcmp(s + i, "eum", 3) == 0 && (rest == 3 || (rest == 4 && s[i + 3] == 'y'))) ||
           (rest >= 4 && memcmp(s + i, "eusz", 4) == 0 && rest <= 5);
}

/* What follows the letter ę or ą at s[j..]: the nasal consonant of the place of the next sound, which the
   published descriptions of Polish give before a stop or an affricate (m before p b, n before t d c cz
   dz dż k g, ń before ć dź), 'L' for an oral vowel (before l and ł), and 0 for a nasal vowel of its own
   (before a fricative or a sonorant; cite jassem-2003). The velar nasal before k and g is n here: it is
   the realisation's to make a velar of it. */
static char nasal_cons(const uint8_t *s, size_t m, size_t j)
{
    uint8_t c = j < m ? s[j] : 0, c1 = j + 1 < m ? s[j + 1] : 0, c2 = j + 2 < m ? s[j + 2] : 0;

    switch (c) {
    case 'p': case 'b': return 'm';
    case 't': return 'n';
    case 'd':
        if (c1 == PL_Z_ACUTE || (c1 == 'z' && c2 == 'i'))
            return 'N';
        return 'n';
    case 'c':
        if (c1 == 'h')
            return 0;
        return c1 == 'i' ? 'N' : 'n';
    case PL_C_ACUTE: return 'N';
    case 'k': case 'g': return 'n';
    case 'l': case PL_L_STROKE: return 'L';
    default: return 0;
    }
}

/* The nasal vowel of ę or ą at letter i. */
static void nasal(pw *w, const uint8_t *s, size_t m, size_t i, bool e)
{
    char oral = e ? 'E' : 'c', nasalv = e ? 'o' : 'x', cons;

    if ((w->off & PLC_NASAL_BARE) == 0) {               /* NASAL-BARE: one symbol, wherever it stands */
        put(w, nasalv, 0);
        return;
    }
    if (i + 1 >= m) {                                   /* the end of the word: ę is oral, ą is not */
        put(w, e ? 'E' : 'x', 0);
        return;
    }
    cons = nasal_cons(s, m, i + 1);
    if (cons == 'L') {
        put(w, oral, 0);
    } else if (cons != 0) {
        put(w, oral, 0);
        put(w, cons, F_CODA);
    } else {
        put(w, nasalv, 0);
    }
}

/* A soft consonant letter or digraph at i, whose i is dropped before a vowel: the consonant `c`. Emits
   the consonant, and returns the index after what it used; the i after a soft consonant is kept as the
   vowel before a consonant and at the end. */
static size_t soft(pw *w, char c, const uint8_t *s, size_t m, size_t i, size_t used)
{
    size_t j = i + used;

    put(w, c, 0);
    if (j < m && s[j] == 'i' && vowel_at(s, m, j + 1))
        return j + 1;                                   /* the i only softens */
    return j;
}

static size_t hard_before_i(pw *w, char c, unsigned fl, const uint8_t *s, size_t m, size_t j)
{
    put(w, c, fl);
    if (j < m && s[j] == 'i' && vowel_at(s, m, j + 1)) {
        put(w, 'y', F_ONGL);                            /* a glide before the vowel */
        return j + 1;
    }
    return j;
}

static void lts(const uint8_t *s, size_t m, pw *w)
{
    size_t i = 0;

    while (i < m) {
        uint8_t c = s[i], c1 = i + 1 < m ? s[i + 1] : 0, c2 = i + 2 < m ? s[i + 2] : 0;

        switch (c) {
        case 'a':
            if (c1 == 'u' && !hiatus_prefix(s, m, i)) {
                put(w, 'a', 0);
                put(w, 'w', F_CODA);
                i += 2;
            } else {
                put(w, 'a', 0);
                i++;
            }
            break;
        case 'e':
            if (c1 == 'u' && !hiatus_prefix(s, m, i) && !hiatus_ending(s, m, i)) {
                put(w, 'E', 0);
                put(w, 'w', F_CODA);
                i += 2;
            } else {
                put(w, 'E', 0);
                i++;
            }
            break;
        case 'i':       put(w, 'i', 0); i++; break;
        case 'o':       put(w, 'c', 0); i++; break;
        case 'u':       put(w, 'u', 0); i++; break;
        case PL_O_ACUTE: put(w, 'u', 0); i++; break;
        case 'y':       put(w, 'e', 0); i++; break;
        case PL_A_OGONEK: nasal(w, s, m, i, false); i++; break;
        case PL_E_OGONEK: nasal(w, s, m, i, true); i++; break;

        case 'c':
            if (c1 == 'z') {
                put(w, 't', F_AFFR);
                put(w, 'L', 0);
                i += 2;
            } else if (c1 == 'h') {
                i = hard_before_i(w, 'A', 0, s, m, i + 2);
            } else if (c1 == 'i') {
                i = soft(w, 'C', s, m, i, 1);
            } else {
                put(w, 'T', 0);
                i++;
            }
            break;
        case PL_C_ACUTE: put(w, 'C', 0); i++; break;
        case 's':
            if (c1 == 'z') {
                if (w->n > 0 && (w->ph[w->n - 1] == 't' || w->ph[w->n - 1] == 'd') && (w->fl[w->n - 1] & F_AFFR) == 0 &&
                    (w->off & PLC_AFFR_SZ) == 0)
                    w->fl[w->n - 1] |= F_AFFR;          /* tsz, dsz: one affricate */
                put(w, 'L', 0);
                i += 2;
            } else if (c1 == 'i') {
                i = soft(w, 'S', s, m, i, 1);
            } else {
                put(w, 's', 0);
                i++;
            }
            break;
        case PL_S_ACUTE: put(w, 'S', 0); i++; break;
        case 'z':
            if (c1 == 'i')
                i = soft(w, 'Z', s, m, i, 1);
            else {
                put(w, 'z', 0);
                i++;
            }
            break;
        case PL_Z_ACUTE: put(w, 'Z', 0); i++; break;
        case PL_Z_DOT:   put(w, 'R', 0); i++; break;
        case 'r':
            if (c1 == 'z') {
                if (w->n > 0 && (w->ph[w->n - 1] == 't' || w->ph[w->n - 1] == 'd') && (w->off & PLC_AFFR_RZ) == 0)
                    w->fl[w->n - 1] |= F_AFFR;          /* trz, drz: the stop and the sibilant are one affricate */
                put(w, 'R', F_PROG);
                i += 2;
            } else {
                i = hard_before_i(w, 'r', 0, s, m, i + 1);
            }
            break;
        case 'd':
            if (c1 == 'z' && c2 == 'i')
                i = soft(w, 'J', s, m, i, 2);
            else if (c1 == 'z') {
                put(w, 'D', 0);
                i += 2;
            } else if (c1 == PL_Z_ACUTE) {
                put(w, 'J', 0);
                i += 2;
            } else if (c1 == PL_Z_DOT) {
                put(w, 'd', F_AFFR);
                put(w, 'R', 0);
                i += 2;
            } else {
                i = hard_before_i(w, 'd', 0, s, m, i + 1);
            }
            break;
        case 'n':
            if (c1 == 'i')
                i = soft(w, 'N', s, m, i, 1);
            else {
                put(w, 'n', 0);
                i++;
            }
            break;
        case PL_N_ACUTE: put(w, 'N', 0); i++; break;
        case 'h': i = hard_before_i(w, 'A', 0, s, m, i + 1); break;
        case 'j': put(w, 'y', 0); i++; break;
        case PL_L_STROKE: put(w, 'w', 0); i++; break;
        case 'l': i = hard_before_i(w, 'l', 0, s, m, i + 1); break;
        case 'w': i = hard_before_i(w, 'v', F_PROG, s, m, i + 1); break;
        case 'v': i = hard_before_i(w, 'v', F_PROG, s, m, i + 1); break;
        case 'p': i = hard_before_i(w, 'p', 0, s, m, i + 1); break;
        case 'b': i = hard_before_i(w, 'b', 0, s, m, i + 1); break;
        case 'm': i = hard_before_i(w, 'm', 0, s, m, i + 1); break;
        case 'f': i = hard_before_i(w, 'f', 0, s, m, i + 1); break;
        case 'k': i = hard_before_i(w, 'k', 0, s, m, i + 1); break;
        case 'g': i = hard_before_i(w, 'g', 0, s, m, i + 1); break;
        case 't': i = hard_before_i(w, 't', 0, s, m, i + 1); break;
        case 'x': put(w, 'k', 0); put(w, 's', 0); i++; break;
        case 'q': i++; break;                           /* silent */
        default: i++; break;
        }
    }
}

/* A dental stop before an affricate of one letter (c, dz, ć, dź) is the same affricate: the two are one
   long sound (cite jassem-2003, the assimilation of a stop to a following affricate). */
static void fuse(pw *w)
{
    if (w->off & PLC_FUSE)
        return;
    for (int i = 0; i + 1 < w->n; i++)
        if ((w->ph[i] == 't' || w->ph[i] == 'd') && (w->fl[i] & F_AFFR) == 0 && strchr("TDCJ", w->ph[i + 1]) != NULL)
            w->ph[i] = w->ph[i + 1];
}

/* ---- 2. voicing --------------------------------------------------------------------------------- */

static void voicing(pw *w)
{
    for (int i = w->n - 1; i >= 0; i--) {
        char c = w->ph[i];

        if (!is_obstruent(c))
            continue;
        if (i + 1 >= w->n) {                            /* the word's end */
            w->ph[i] = devoice_of(c);
            continue;
        }
        {
            char nx = w->ph[i + 1];

            /* an obstruent takes the voice of the obstruent after it, a cluster of the last of its
               members; w and rz do not give their voice away */
            if (is_obstruent(nx) && ((w->fl[i + 1] & F_PROG) == 0 || (w->off & PLC_PROG_TRIGGER)))
                w->ph[i] = is_voiced(nx) ? voice_of(c) : devoice_of(c);
        }
    }
    for (int i = 1; i < w->n; i++)                      /* w and rz after a voiceless obstruent */
        if ((w->fl[i] & F_PROG) && is_voiceless(w->ph[i - 1]) && is_voiced(w->ph[i]))
            w->ph[i] = devoice_of(w->ph[i]);
}

/* ---- 3. syllables ------------------------------------------------------------------------------- */

/* May sound b follow sound a in a word-internal syllable onset? Permitted onsets: a glide (y, w) after
   any consonant; a liquid (l, r) after an obstruent; and after s or z a stop, fricative, nasal, glide,
   or liquid. Everything else splits across the syllable boundary: stop + nasal (dn), palatal fricative +
   stop (szk), or affricate in second position (ść). */
static bool onset_pair(char a, char b, bool b_affricate, unsigned off)
{
    bool a_obstruent = is_obstruent(a), a_vowelish = vowel_ph(a);

    if (b_affricate || a_vowelish)
        return false;
    if ((b == 'y' || b == 'w') && (off & PLC_ONSET_GLIDE) == 0)
        return true;
    if ((b == 'l' || b == 'r') && a_obstruent && (off & PLC_ONSET_LIQUID) == 0)
        return true;
    if ((a == 's' || a == 'z') && strchr("ptkbdgfvAmnNlr", b) != NULL && (off & PLC_ONSET_SIBILANT) == 0)
        return true;
    return false;
}

typedef struct syl_t { int p0, p1; } syl_t;

/* The consonants [lo, hi) between two vowels as units: an affricate written as two phones is one. The
   index of the first phone of the onset of the next syllable. */
static int onset_start(const pw *w, int lo, int hi)
{
    int ustart[PW_MAX], nu = 0, cut;

    for (int i = lo; i < hi; i++) {
        ustart[nu++] = i;
        if ((w->fl[i] & F_AFFR) && i + 1 < hi)
            i++;
    }
    if (nu == 0)
        return hi;
    cut = nu - 1;                                       /* the last unit is always in the onset */
    while (cut > 0) {
        int pu = ustart[cut - 1], nx = ustart[cut];
        char a = w->ph[(w->fl[pu] & F_AFFR) ? pu + 1 : pu], b = w->ph[nx];

        if (!onset_pair(a, b, (w->fl[nx] & F_AFFR) != 0 || strchr("TDCJ", b) != NULL, w->off))
            break;
        cut--;
    }
    return ustart[cut];
}

/* Divides w into syllables; returns their number, with s[] their phone ranges. */
static int syllabify(const pw *w, syl_t *s, int cap)
{
    int nuc[SYL_MAX], nn = 0;

    for (int i = 0; i < w->n && nn < SYL_MAX; i++)
        if (vowel_ph(w->ph[i]))
            nuc[nn++] = i;
    if (nn == 0)
        return 0;
    if (nn > cap)
        nn = cap;
    for (int a = 0; a < nn; a++)
        s[a].p0 = a == 0 ? 0 : -1, s[a].p1 = a == nn - 1 ? w->n : -1;
    for (int a = 0; a + 1 < nn; a++) {
        int lo = nuc[a] + 1, hi = nuc[a + 1], cut;

        while (lo < hi && (w->fl[lo] & F_CODA))         /* the coda that goes with the vowel */
            lo++;
        cut = onset_start(w, lo, hi);
        s[a].p1 = cut;
        s[a + 1].p0 = cut;
    }
    return nn;
}

/* ---- 4. stress ---------------------------------------------------------------------------------- */

static bool ends_with(const uint8_t *s, size_t m, const char *e)
{
    size_t l = strlen(e);

    return m >= l && memcmp(s + m - l, e, l) == 0;
}

/* The syllables that the stress does not count: the endings of the conditional and the past that are
   words of their own written on (-bym, -byś, -by, -byśmy, -byście; -śmy, -ście) after a past form. */
static int clitic_syllables(const uint8_t *s, size_t m)
{
    static const struct { const char *e; int syl; } E[] = {
        { "by\x88my", 2 }, { "by\x88" "cie", 3 }, { "bym", 1 }, { "by\x88", 1 }, { "by", 1 },
        { "\x88my", 1 }, { "\x88" "cie", 2 }, { NULL, 0 } };

    for (int k = 0; E[k].e != NULL; k++) {
        size_t l = strlen(E[k].e);

        if (m > l + 1 && ends_with(s, m, E[k].e)) {
            /* the form before it must be a past participle: it ends in ł, ła, ło, li, ły (cite grammar) */
            size_t b = m - l;
            bool past = (b >= 1 && s[b - 1] == PL_L_STROKE) ||
                        (b >= 2 && s[b - 1] == 'a' && s[b - 2] == PL_L_STROKE) ||
                        (b >= 2 && s[b - 1] == 'o' && s[b - 2] == PL_L_STROKE) ||
                        (b >= 2 && s[b - 1] == 'i' && s[b - 2] == 'l') ||
                        (b >= 2 && s[b - 1] == 'y' && s[b - 2] == PL_L_STROKE) ||
                        (b >= 3 && s[b - 1] == 'm' && s[b - 2] == 'e' && s[b - 3] == PL_L_STROKE);
            if (past)
                return E[k].syl;
        }
    }
    return 0;
}

static int stressed_syllable(const uint8_t *s, size_t m, int nsyl)
{
    int skip = clitic_syllables(s, m);
    int st;

    if (nsyl <= 1)
        return 0;
    st = nsyl - 2 - skip;
    /* -yka and -ika (and -ykach...): the third syllable from the end (cite gussmann-2007) */
    if (skip == 0 && nsyl >= 3 &&
        (ends_with(s, m, "yka") || ends_with(s, m, "ika")))
        st = nsyl - 3;
    return st < 0 ? 0 : st;
}

/* ---- the word ------------------------------------------------------------------------------------ */

size_t pl_count_syllables(const uint8_t *s, size_t n)
{
    uint8_t s2[PW_MAX];
    size_t m;
    pw w;
    syl_t sy[SYL_MAX];

    m = normalise(NULL, s, n, s2, sizeof s2);
    memset(&w, 0, sizeof w);
    lts(s2, m, &w);
    return (size_t)syllabify(&w, sy, SYL_MAX);
}

int pl_word_group(const clarus_langdata *d, const uint8_t *s, size_t n, clarus_buf *out)
{
    return pl_word_group_off(d, s, n, 0, out);
}

int pl_word_group_off(const clarus_langdata *d, const uint8_t *s, size_t n, unsigned off, clarus_buf *out)
{
    uint8_t s2[PW_MAX];
    size_t m;
    pw w;
    syl_t sy[SYL_MAX];
    int ns, st;

    m = normalise(d, s, n, s2, sizeof s2);
    memset(&w, 0, sizeof w);
    w.off = off;
    lts(s2, m, &w);
    fuse(&w);
    voicing(&w);
    ns = syllabify(&w, sy, SYL_MAX);
    if (ns == 0)
        return CLARUS_E_DATA;
    st = stressed_syllable(s2, m, ns);
    for (int a = 0; a < ns; a++) {
        char head[3] = { '.', a == st ? '1' : '0', 0 };

        if (clarus_buf_append(out, head, 2) != 0 || clarus_buf_append(out, w.ph + sy[a].p0, (size_t)(sy[a].p1 - sy[a].p0)) != 0)
            return CLARUS_E_NOMEM;
    }
    return 0;
}

/* ---- the hook ----------------------------------------------------------------------------------- */

static int from_text(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *g, size_t n)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_pron p;
    int rc = clarus_pron_parse_as(L, CLARUS_PRON_REPORT, g, n, &p, clarus_front_arena(fe));

    if (rc < 0)
        return rc;
    if (rc == 0)
        return CLARUS_E_INTERNAL;
    return clarus_front_set_pron(fe, u, word, &p);
}

/* An annotation that left its syllables or its stress unwritten: what it wrote is kept; the syllables are
   made where it made none and a word with no stress digit gets the last but one (or the only) syllable. */
static int complete_given(clarus_front *fe, clarus_stretch *u, uint32_t word, const clarus_pron *g)
{
    const clarus_langdata *L = clarus_front_data(fe);
    pw w;
    syl_t sy[SYL_MAX];
    int ns, st = 0;
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;

    memset(&w, 0, sizeof w);
    for (uint16_t i = 0; i < g->nphone && w.n < PW_MAX - 1; i++)
        w.ph[w.n++] = L->inv.phoneme[g->phone[i]].sym[0];
    if (g->bounded) {
        ns = g->nsyl < SYL_MAX ? g->nsyl : SYL_MAX;
        for (int a = 0; a < ns; a++)
            sy[a].p0 = g->syl[a].phone0, sy[a].p1 = g->syl[a].phone0 + g->syl[a].nphone;
    } else {
        ns = syllabify(&w, sy, SYL_MAX);
    }
    if (ns == 0)
        return clarus_front_set_pron(fe, u, word, g);
    if (!g->marked)
        st = ns >= 2 ? ns - 2 : 0;
    for (int a = 0; a < ns; a++) {
        char head[2] = { '.', '0' };
        int digit = g->marked && g->bounded && g->syl[a].stress != CLARUS_PRON_UNMARKED ? g->syl[a].stress : (a == st ? 1 : 0);

        if (g->marked && !g->bounded) {                 /* digits on nuclei: find the one this syllable holds */
            digit = 0;
            for (int i = sy[a].p0; i < sy[a].p1; i++)
                if (g->mark[i] != CLARUS_PRON_UNMARKED && g->mark[i] != 0)
                    digit = g->mark[i];
        }
        head[1] = (char)('0' + (digit > 2 ? 0 : digit));
        if (clarus_buf_append(&b, head, 2) != 0 || clarus_buf_append(&b, w.ph + sy[a].p0, (size_t)(sy[a].p1 - sy[a].p0)) != 0) {
            clarus_buf_free(&b);
            return CLARUS_E_NOMEM;
        }
    }
    rc = from_text(fe, u, word, b.p, b.len);
    clarus_buf_free(&b);
    return rc;
}

int pl_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given)
{
    const clarus_langdata *L = clarus_front_data(fe);
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;

    if (given != NULL)
        return complete_given(fe, u, word, given);
    rc = clarus_front_root(fe, letters, n, &b);
    if (rc == 1) {
        clarus_buf t = CLARUS_BUF_INIT;

        if (b.len > 2 && b.p[0] == '`' && b.p[1] == '[') {
            size_t e = 2;

            while (e < b.len && b.p[e] != ']')
                e++;
            rc = from_text(fe, u, word, b.p + 2, e - 2);
            clarus_buf_free(&b);
            return rc;
        }
        rc = pl_word_group(L, b.p, b.len, &t);
        clarus_buf_free(&b);
        b = t;
    } else if (rc == 0) {
        rc = pl_word_group(L, letters, n, &b);
    }
    if (rc == 0 && b.len > 0)
        rc = from_text(fe, u, word, b.p, b.len);
    else if (rc == CLARUS_E_DATA)
        rc = 0;                                         /* a word with no vowel is left with no phones */
    clarus_buf_free(&b);
    return rc;
}
