/*
 * lang/engb/src/engb.c -- British English across-word sandhi: linking/intrusive /r/.
 *
 * Inserts word-final /r/ before a vowel-initial following word in the same phrase whenever the
 * preceding word ends in a linking vowel from `engb_links` (after shared `en_sandhi` has run).
 */
#include <string.h>

#include "engb.h"
#include "utt/utt.h"

/* The last phones after which an r is heard before a vowel: the vowels of the centring and the
   open-mid back and central kind (symbols of this language's alphabet). */
static const char engb_links[] = "xRac";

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

/* Puts phoneme ph after the last phone of word w, in that word's last syllable. */
static int append_phone(clarus_stretch *u, uint32_t w, uint16_t ph)
{
    const clarus_word *x = &u->word[w];
    uint32_t s = (uint32_t)x->syl0 + x->nsyl - 1, at;
    int rc = clarus_stretch_add_phone(u);

    if (rc < 0)
        return rc;
    at = (uint32_t)u->syl[s].phone0 + u->syl[s].nphone;
    memmove(u->phone + at + 1, u->phone + at, (size_t)(u->nphone - 1 - at) * sizeof *u->phone);
    memset(&u->phone[at], 0, sizeof u->phone[at]);
    u->phone[at].ph = ph;
    u->phone[at].syl = (uint16_t)s;
    u->syl[s].nphone++;
    for (uint32_t k = s + 1; k < u->nsyl; k++)
        u->syl[k].phone0++;
    return 0;
}

int engb_sandhi(clarus_front *fe, clarus_stretch *u)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint16_t links[sizeof engb_links];
    int nlinks = 0, r;
    int rc = en_sandhi(fe, u);

    if (rc != 0 || d == NULL)
        return rc;
    r = clarus_langdata_phoneme(d, (const uint8_t *)"r", 1);
    for (size_t i = 0; r >= 0 && i + 1 < sizeof engb_links; i++) {
        int p = clarus_langdata_phoneme(d, (const uint8_t *)engb_links + i, 1);
        if (p >= 0)
            links[nlinks++] = (uint16_t)p;
    }
    for (uint32_t w = 0; r >= 0 && w + 1 < u->nword; w++) {
        uint32_t p0, p1, q0, q1;
        bool linked = false;

        if (u->word[w].phrase != u->word[w + 1].phrase)
            continue;
        if ((u->word[w].flags & CLARUS_W_PRON) != 0 || u->word[w + 1].nbrk_before != 0)
            continue;
        phones_of(u, w, &p0, &p1);
        phones_of(u, w + 1, &q0, &q1);
        if (p1 == p0 || q1 == q0 || !is_nucleus(d, u->phone[q0].ph))
            continue;
        for (int k = 0; k < nlinks; k++)
            linked = linked || u->phone[p1 - 1].ph == links[k];
        if (linked && (rc = append_phone(u, w, (uint16_t)r)) != 0)
            return rc;
    }
    return 0;
}
