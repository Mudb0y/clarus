/* lang/en/src/sandhi.c -- across-word phonological sandhi and weak-form vowel/stress rules.
   Contract: en.h.

   Rules (one-word look-ahead, two for passive "used to"):
     - monosyllabic function words at `reduced` or `weak` lose stress unless phrase-final;
       polysyllabic words preserve lexical stress;
     - weak forms ending in an open vowel (`the`, `to`, `a`, `into`, `onto`) select prevocalic
       i/u (roach-2009 ch. 12; for `to` in US English, before unstressed vowels only) or
       preconsonantal x/X;
     - semi-auxiliaries before `to` (quirk-1985 ch. 3: `have`/`has`/`had`, `used`, `supposed`)
       undergo regressive coda devoicing (roach-2009 ch. 13: -> f/s/t/st);
     - US English only: word-final t/d after a vowel, or a vowel and r, flaps to F before a
       vowel-initial word in the same phrase.
   Words marked `reduced` that lack a weak form (e.g. non-lexicon or annotated words) revert to
   `weak`. */
#include "phrase.h"

#include <string.h>

static bool is_nucleus(const clarus_langdata *d, uint16_t ph)
{
    return ph < d->inv.nphoneme && (d->inv.phoneme[ph].flags & CLARUS_PHF_NUCLEUS) != 0;
}

/* The first and the one past the last phone of word w, or an empty range. */
static void phones_of(const clarus_stretch *u, uint32_t w, uint32_t *p0, uint32_t *p1)
{
    const clarus_word *x = &u->word[w];

    *p0 = *p1 = 0;
    if (x->nsyl == 0 || (uint32_t)x->syl0 + x->nsyl > u->nsyl)
        return;
    *p0 = u->syl[x->syl0].phone0;
    *p1 = (uint32_t)u->syl[x->syl0 + x->nsyl - 1].phone0 + u->syl[x->syl0 + x->nsyl - 1].nphone;
    if (*p1 > u->nphone || *p0 > *p1)
        *p0 = *p1 = 0;
}

static int ph(const clarus_langdata *d, char c)
{
    return clarus_langdata_phoneme(d, (const uint8_t *)&c, 1);
}

static bool ph_is(const clarus_langdata *d, uint16_t id, const char *set)
{
    for (const char *s = set; *s != 0; s++) {
        int p = ph(d, *s);
        if (p >= 0 && (uint16_t)p == id)
            return true;
    }
    return false;
}

/* The vowel of an open weak syllable after consonant c, before a word that begins with phone q
   whose first syllable has stress st; -1 to leave it as it is. */
static int open_vowel(const clarus_langdata *d, uint16_t c, uint16_t q, int st, bool us)
{
    bool after_t = ph_is(d, c, "tF"), after_dh = ph_is(d, c, "D");

    if (!after_t && !after_dh)
        return -1;
    if (is_nucleus(d, q)) {
        if (after_dh)
            return ph(d, 'i');
        /* to open: "too" in British English, a short "ih" before a stressed vowel in US */
        return !us || st == 0 ? ph(d, 'u') : ph(d, 'X');
    }
    /* British English keeps schwa (`x`) before every consonant after both /D/ and /t/. */
    if (!us)
        return ph(d, 'x');
    if (after_dh)
        return ph(d, 'X');
    /* after t: x before the alveolar, palatal and velar obstruents and nasals and y; X before the
       labials, the dental fricatives, the liquids, h and w */
    return ph_is(d, q, "tdszSZCJnkgGNy") ? ph(d, 'x') : ph(d, 'X');
}

/* "It is used to write" is passive and keeps /zd/. Habitual "used to
   write" and "is used to writing" (accustomed) still have /st/. A verb
   like "bring" has no separate -ing syllable. */
static bool passive_used(const clarus_stretch *u, const en_pw *pw, uint32_t w)
{
    const en_pw *verb;
    uint8_t prev;

    if (w == 0 || w + 2 >= u->nword || pw[w].n != 4 || memcmp(pw[w].s, "used", 4) != 0 ||
        u->word[w - 1].phrase != u->word[w].phrase || u->word[w + 2].phrase != u->word[w].phrase)
        return false;
    prev = pw[w - 1].cls;
    verb = &pw[w + 2];
    return (prev == EN_C_BE || prev == EN_C_BE_SG || prev == EN_C_BE_NEG) &&
           u->word[w + 2].wclass == CLARUS_WC_VERB &&
           !(u->word[w + 2].nsyl > 1 && verb->n >= 3 && memcmp(verb->s + verb->n - 3, "ing", 3) == 0);
}

/* The rules of one word w, in the order the file's head gives them. */
static void one_word(const clarus_langdata *d, clarus_stretch *u, const en_pw *pw, uint32_t w,
                     int32_t reduced, int32_t weak, bool us, bool clear)
{
    const int t = ph(d, 't'), dd = ph(d, 'd'), flap = ph(d, 'F');
    clarus_word *x = &u->word[w];
    bool last = w + 1 >= u->nword || u->word[w + 1].phrase != x->phrase;
    bool fn = (x->accent == reduced || x->accent == weak) && !(x->flags & CLARUS_W_PRON);
    uint32_t p0, p1, q0, q1, v;

    phones_of(u, w, &p0, &p1);
    /* A reduced object pronoun still has an unstressed vowel at the end of
       a US phrase ("see it", "tell them"). Full pronouns keep final stress. */
    if (fn && x->nsyl == 1 && (uint32_t)x->syl0 < u->nsyl &&
        (!last || (us && x->accent == reduced && pw != NULL &&
                   (pw[w].cls == EN_C_PRO_IT || pw[w].cls == EN_C_PRO_OBJ))))
        u->syl[x->syl0].stress = 0;
    /* US English: flap initial /t/ of unstressed "to" after a stressed vowel in the same phrase,
       provided no explicit pause separates the two words and clarity mode is off. */
    if (us && !clear && fn && w > 0 && u->word[w - 1].phrase == x->phrase && x->nbrk_before == 0 &&
        flap >= 0 && t >= 0 &&
        pw != NULL && pw[w].n == 2 && pw[w].s[0] == 't' && pw[w].s[1] == 'o' &&
        p1 - p0 >= 2 && u->phone[p0].ph == (uint16_t)t && is_nucleus(d, u->phone[p0 + 1].ph) &&
        u->syl[x->syl0].stress == 0) {
        const clarus_word *pv = &u->word[w - 1];
        uint32_t r0, r1;

        phones_of(u, w - 1, &r0, &r1);
        if (r1 > r0 && is_nucleus(d, u->phone[r1 - 1].ph) &&
            u->syl[pv->syl0 + pv->nsyl - 1].stress == 1)
            u->phone[p0].ph = (uint16_t)flap;
    }
    if (last)
        return;
    phones_of(u, w + 1, &q0, &q1);
    if (q1 == q0)
        return;
    if (fn && p1 - p0 >= 2 && u->syl[x->syl0 + x->nsyl - 1].stress == 0 &&
        (ph_is(d, u->phone[p1 - 1].ph, "xX") ||
         (ph_is(d, u->phone[p1 - 1].ph, "u") && ph_is(d, u->phone[p1 - 2].ph, "t")))) {
        const clarus_word *y = &u->word[w + 1];
        bool ylast = w + 2 >= u->nword || u->word[w + 2].phrase != y->phrase;
        int st = y->nsyl != 0 && (uint32_t)y->syl0 < u->nsyl ? u->syl[y->syl0].stress : 0;
        int nv;

        if (y->nsyl == 1 && !ylast && !(y->flags & CLARUS_W_PRON) &&
            (y->accent == reduced || y->accent == weak))
            st = 0;                     /* it loses its stress when its turn comes, above */
        nv = open_vowel(d, u->phone[p1 - 2].ph, u->phone[q0].ph, st, us);
        if (nv >= 0)
            u->phone[p1 - 1].ph = (uint16_t)nv;
    }
    /* a semi-auxiliary before the infinitive marker: its final run of voiced obstruents is
       devoiced (the rules of the head of the file), unless annotated or separated by a pause */
    if (pw != NULL && !(x->flags & CLARUS_W_PRON) && u->word[w + 1].nbrk_before == 0 &&
        (pw[w].cls == EN_C_MAIN_HAVE || (pw[w].attr & EN_A_SEMI)) &&
        pw[w + 1].n == 2 && pw[w + 1].s[0] == 't' && pw[w + 1].s[1] == 'o' &&
        !passive_used(u, pw, w)) {
        static const char voiced[] = "bdgvDzZJ", voiceless[] = "ptkfTsSC";

        for (uint32_t i = p1; i > p0; i--) {
            int k = -1;
            for (int j = 0; voiced[j] != 0 && k < 0; j++)
                if (ph_is(d, u->phone[i - 1].ph, (const char[]){ voiced[j], 0 }))
                    k = j;
            if (k < 0)
                break;
            if (ph(d, voiceless[k]) >= 0)
                u->phone[i - 1].ph = (uint16_t)ph(d, voiceless[k]);
        }
    }
    if (!us || clear || (x->flags & CLARUS_W_PRON) || u->word[w + 1].nbrk_before != 0 ||
        t < 0 || dd < 0 || flap < 0 || p1 - p0 < 2)
        return;
    /* guard against double flapping across a single reduced vowel (e.g. needed it, accredit a) */
    if (p1 - p0 >= 3 && u->phone[p1 - 3].ph == (uint16_t)flap)
        return;
    /* after a vowel and its r as well (start of, part of, hard of hearing), as inside a word
       (party) */
    v = p1 - 2;
    if (v > p0 && ph_is(d, u->phone[v].ph, "r") && is_nucleus(d, u->phone[v - 1].ph))
        v--;
    if ((u->phone[p1 - 1].ph == (uint16_t)t || u->phone[p1 - 1].ph == (uint16_t)dd) &&
        is_nucleus(d, u->phone[v].ph) && !ph_is(d, u->phone[v].ph, "NML") &&
        is_nucleus(d, u->phone[q0].ph))
        u->phone[p1 - 1].ph = (uint16_t)flap;
}

int en_sandhi(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const clarus_text_state *ts = clarus_front_state(fe);
    int32_t reduced = 0, weak = 0;
    en_pw *pw;
    bool us, clear;
    int rc;

    if (d == NULL || u == NULL)
        return CLARUS_E_ARG;
    if (clarus_langdata_code(d, "w_accent", "reduced", &reduced) != 0 ||
        clarus_langdata_code(d, "w_accent", "weak", &weak) != 0)
        return CLARUS_E_DATA;
    pw = en_pros_words(fe, u, &rc);
    if (rc != 0)
        return rc;
    us = en_dialect_of(fe) == EN_US;
    clear = ts != NULL && ts->clarity >= 1;
    for (uint32_t w = 0; w < u->nword; w++) {
        clarus_word *x = &u->word[w];
        bool weakened = false;
        uint32_t p0, p1;

        if (x->accent != reduced)
            continue;
        phones_of(u, w, &p0, &p1);
        for (uint32_t i = p0; i < p1; i++)
            weakened = weakened || ph_is(d, u->phone[i].ph, "xXR");
        if (p1 - p0 >= 2 && ph_is(d, u->phone[p1 - 1].ph, "u") && ph_is(d, u->phone[p1 - 2].ph, "t"))
            weakened = true;            /* into: its last syllable is the weak form of to below */
        /* the reduced level is the weak form's (before the rules below give the and to their
           prevocalic vowels, which are weak forms too); and a contraction is at the weak level
           whatever its vowel (a convention over the class of contractions) */
        if (!weakened || (x->flags & CLARUS_W_PRON) || (pw != NULL && pw[w].cls == EN_C_CONTR))
            x->accent = (int16_t)weak;
    }
    for (uint32_t w = 0; w < u->nword; w++)
        one_word(d, u, pw, w, reduced, weak, us, clear);
    return 0;
}
