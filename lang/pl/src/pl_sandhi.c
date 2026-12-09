/*
 * lang/pl/src/pl_sandhi.c -- Polish across-word voicing assimilation.
 *
 * Contract: pl.h. The only change between words is the voicing of an obstruent at the end of a word
 * before a word that begins with a voiced obstruent: the whole final run of obstruents takes the voice
 * (kot gryzie: the t is a d), the voiced ones among them kept as they are, and a word that begins with
 * w or a sonorant or a vowel leaves the final obstruents voiceless as the word gives them
 * (cite jassem-2003, gussmann-2007). Between words of one phrase only: a break stops it.
 */
#include <string.h>

#include "pl.h"

static int ph(const clarus_langdata *d, char c)
{
    return clarus_langdata_phoneme(d, (const uint8_t *)&c, 1);
}

static bool in_set(const clarus_langdata *d, uint16_t id, const char *set)
{
    for (const char *s = set; *s != 0; s++) {
        int p = ph(d, *s);

        if (p >= 0 && (uint16_t)p == id)
            return true;
    }
    return false;
}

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

int pl_sandhi(clarus_front *fe, clarus_stretch *u)
{
    static const char vl[] = "ptkfsLSCT", vd[] = "bdgvzRZJD";
    const clarus_langdata *d = clarus_front_data(fe);

    if (d == NULL || u == NULL)
        return CLARUS_E_ARG;
    int32_t weak = 0;

    if (clarus_langdata_code(d, "w_accent", "weak", &weak) != 0)
        return CLARUS_E_DATA;
    /* a word of one syllable at the unaccented level loses its stress, unless it ends its phrase */
    for (uint32_t w = 0; w < u->nword; w++) {
        const clarus_word *x = &u->word[w];
        bool last = w + 1 >= u->nword || u->word[w + 1].phrase != x->phrase;

        if (x->accent == weak && !last && !(x->flags & CLARUS_W_PRON) && x->nsyl == 1 && (uint32_t)x->syl0 < u->nsyl)
            u->syl[x->syl0].stress = 0;
    }
    for (uint32_t w = 0; w + 1 < u->nword; w++) {
        uint32_t p0, p1, q0, q1;

        if (u->word[w].phrase != u->word[w + 1].phrase || u->word[w + 1].nbrk_before != 0)
            continue;
        phones_of(u, w, &p0, &p1);
        phones_of(u, w + 1, &q0, &q1);
        if (p1 == p0 || q1 == q0 || !in_set(d, u->phone[q0].ph, "bdgzRZDJ"))
            continue;
        {   /* a word that begins with rz is not a voiced obstruent here, as w is not (rz after a pause is voiced
               like ż, but it does not give its voice away: the same rule as inside a word) */
            const uint8_t *l;
            size_t n;
            bool cap;

            if (clarus_front_word_text(fe, w + 1, &l, &n, &cap) == 0 && n >= 2 && l[0] == 'r' && l[1] == 'z')
                continue;
        }
        for (uint32_t i = p1; i > p0; i--) {
            uint16_t id = u->phone[i - 1].ph;
            const char *s;
            bool done = true;

            if (in_set(d, id, vd))
                continue;                       /* already voiced: the run goes on */
            for (s = vl; *s != 0; s++)
                if (in_set(d, id, (const char[]){ *s, 0 })) {
                    int v = ph(d, vd[s - vl]);

                    if (v >= 0)
                        u->phone[i - 1].ph = (uint16_t)v;
                    done = false;
                    break;
                }
            if (done)
                break;                          /* a vowel or a sonorant ends the run of obstruents */
        }
    }
    return 0;
}
