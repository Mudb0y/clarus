/*
 * lang/fi/src/fi.c -- Finnish readiness checks, byte classes, pack table lookups, and per-unit
 * word flags (see fi.h).
 */
#include <stdlib.h>
#include <string.h>

#include "fi.h"
#include "lang/langdata.h"
#include "pack/schema.h"

const clarus_pk_table *fi_table(const clarus_langdata *d, const char *name, size_t *size)
{
    char section[CLARUS_PACK_NAME_N];
    const clarus_pk_dirent *ent;

    if (d == NULL || strlen(name) + 7 >= sizeof section)
        return NULL;
    strcpy(section, "table/");
    strcat(section, name);
    ent = clarus_pack_find(&d->pack, section);
    if (ent == NULL || ent->size < sizeof(clarus_pk_table))
        return NULL;
    *size = ent->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, ent);
}

bool fi_is_letter(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].klass == CLARUS_CH_LETTER;
    return clarus_is_alpha(b);
}

bool fi_is_digit(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].klass == CLARUS_CH_DIGIT;
    return clarus_is_digit(b);
}

bool fi_is_upper(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return (d->charset[b].flags & CLARUS_CHF_UPPER) != 0;
    return clarus_is_upper(b);
}

uint8_t fi_lower(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].lower;
    return clarus_is_upper(b) ? (uint8_t)(b + 32) : b;
}

bool fi_conv(int item)
{
#ifdef __KERNEL__
    (void)item;                         /* no environment: every convention is on */
    return true;
#else
    const char *p = getenv("CLARUS_FI_OFF");

    while (p != NULL && *p != 0) {
        char *e;
        long v = strtol(p, &e, 10);

        if (e == p)
            break;
        if (v == item)
            return false;
        p = *e == ',' ? e + 1 : e;
    }
    return true;
#endif
}

/* ---- the reader's notes on the words ------------------------------------------------------------ */

fi_unit *fi_unit_of(clarus_front *fe)
{
    return (fi_unit *)clarus_front_user(fe);
}

void fi_note(clarus_front *fe, int word, unsigned flags)
{
    fi_unit *u = fi_unit_of(fe);

    if (u != NULL && word >= 0 && word < FI_MAX_WORDS) {
        u->flags[word] = (uint8_t)(u->flags[word] | flags);
        if ((unsigned)word >= u->nword)
            u->nword = (uint16_t)(word + 1);
    }
}

void fi_note_bounds(clarus_front *fe, int word, uint64_t mask)
{
    fi_unit *u = fi_unit_of(fe);

    if (u != NULL && word >= 0 && word < FI_MAX_WORDS)
        u->bound[word] = mask;
}

/* ---- readiness ----------------------------------------------------------------------------------- */

int fi_ready(const clarus_langdata *d)
{
    const clarus_pk_lang *facts = d != NULL ? d->inv.facts : NULL;
    size_t size;

    if (facts == NULL || (facts->id >> 16) != 9u)
        return CLARUS_E_DATA;
    if (fi_table(d, "sym", &size) == NULL || fi_table(d, "func", &size) == NULL ||
        fi_table(d, "rbnf", &size) == NULL || fi_table(d, "unit", &size) == NULL)
        return CLARUS_E_DATA;
    return 0;
}
