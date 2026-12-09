/*
 * lang/pt/src/address.c -- Brazilian Portuguese e-mail and web address reader.
 *
 * In an e-mail address, the local part up to its first full stop is spelled by letter names (with
 * subsequent parts read as normal tokens), followed by a comma pause, the name of the at sign, and
 * the host labels separated by the word for a full stop. In a web address, the scheme before :// is
 * spelled out and the remainder is read with punctuation marks named. Bare hostnames and filenames
 * without a scheme fall through to token.c, with full stops read between host labels.
 */
#include <string.h>

#include "lang/langdata.h"
#include "pack/schema.h"
#include "pt.h"
#include "pt_int.h"

static int at_sign(const uint8_t *s, uint32_t a, uint32_t b)
{
    for (uint32_t i = a; i < b; i++)
        if (s[i] == '@')
            return (int)i;
    return -1;
}

/* The local part of an address: the first piece spelled, the others read as tokens, with the word for the full stop. */
static int local_part(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b)
{
    uint32_t i = a;
    int rc;

    while (i < b && tok->s[i] != '.')
        i++;
    rc = i - a == 1 ? pt_letters(fe, tok->s, a, i) : pt_spell(fe, tok->s, a, i);
    if (rc != 0)
        return rc;
    if (i < b)
        return pt_core(fe, tok, i, b);
    return 0;
}

int pt_address(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    int at = at_sign(s, a, b), rc;
    uint32_t i;

    if (at > (int)a && (uint32_t)at + 1 < b) {
        bool letter = false;

        for (i = (uint32_t)at + 1; i < b; i++)
            if (pt_is_letter(d, s[i]))
                letter = true;
        if (letter) {
            if ((rc = local_part(fe, tok, a, (uint32_t)at)) != 0)
                return rc < 0 ? rc : 1;
            if ((rc = pt_brk(fe, CLARUS_BK_COMMA, ",", ",")) != 0)
                return rc;
            if ((rc = pt_emit_str(fe, "arroba")) != 0)
                return rc;
            rc = pt_core(fe, tok, (uint32_t)at + 1, b);
            return rc < 0 ? rc : 1;
        }
    }
    /* scheme:// */
    for (i = a; i + 2 < b && pt_is_letter(d, s[i]); i++)
        ;
    if (i > a && i + 2 < b && s[i] == ':' && s[i + 1] == '/' && s[i + 2] == '/') {
        if ((rc = pt_spell(fe, s, a, i)) != 0)
            return rc < 0 ? rc : 1;
        rc = pt_core(fe, tok, i, b);
        return rc < 0 ? rc : 1;
    }
    return 0;
}
