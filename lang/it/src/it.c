/*
 * lang/it/src/it.c -- Italian pack readiness checks (see it.h).
 */
#include "it.h"

int it_ready(const clarus_langdata *d)
{
    const clarus_pk_lang *facts = d != NULL ? d->inv.facts : NULL;
    int rc;

    if (facts == NULL || (facts->id >> 16) != 5u)
        return CLARUS_E_DATA;
    if ((rc = it_reader_ready(d)) != 0)
        return rc;
    if ((rc = it_words_ready(d)) != 0)
        return rc;
    return it_pros_ready(d);
}
