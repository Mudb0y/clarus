/*
 * lang/ja/src/latin.c -- Latin-letter sequences read by Japanese letter names from UniDic.
 *
 * Looks up each Latin letter in table/dict (text-dict.tsv) by its uppercase or lowercase key
 * and spells sequences letter by letter. Acronym accent falls on the first mora of the last
 * letter's name (Kubozono 2015, ch. 8).
 */
#include <string.h>

#include "ja.h"

/* The dictionary's name of the letter c ('a' to 'z'): its morae into out, and their number; 0
   when the dictionary has no name for it; below 0 on an error. */
static int letter_name(const ja_ids *ids, const ja_dict *d, uint32_t c, ja_mora *out, size_t cap)
{
    const uint32_t keys[2] = { c - 0x20, c };   /* upper case first, then lower case */
    for (size_t i = 0; i < 2; i++) {
        ja_morph m;
        if (ja_dict_best(d, &keys[i], 1, &m) && m.pron != NULL && m.npron > 0)
            return ja_kana_morae_utf8(ids, m.pron, m.npron, out, cap);
    }
    return 0;
}

int ja_latin(const ja_ids *ids, const ja_dict *d, const ja_text *t, size_t b, size_t e, ja_phrase *out)
{
    memset(out, 0, sizeof *out);
    int last_start = 0;
    for (size_t i = b; i < e; i++) {
        uint32_t c = t->cp[i] | 0x20;
        if (c < 'a' || c > 'z')
            continue;
        int k = letter_name(ids, d, c, out->mora + out->nmora, (size_t)(JA_MAX_MORA - out->nmora));
        if (k < 0)
            break;
        if (k == 0)
            continue;                       /* no name in the dictionary: the letter is passed over */
        last_start = out->nmora;
        out->nmora += k;
    }
    if (out->nmora == 0)
        return 0;
    out->nucleus = last_start + 1;
    return 0;
}
