/*
 * lang/es/src/es.c -- Spanish pack readiness checks (see es.h).
 */
#include "es.h"

int es_letters_ready(const clarus_langdata *d)
{
    return d != NULL && clarus_pack_find(&d->pack, "table/letters") != NULL ? 0 : CLARUS_E_DATA;
}

int es_ready(const clarus_langdata *d)
{
    const clarus_pk_lang *facts = d != NULL ? d->inv.facts : NULL;
    int rc;

    if (facts == NULL || (facts->id >> 16) != 2u)
        return CLARUS_E_DATA;
    if ((rc = es_reader_ready(d)) != 0)
        return rc;
    if ((rc = es_letters_ready(d)) != 0)
        return rc;
    if ((rc = es_num_ready(d)) != 0)
        return rc;
    if ((rc = es_words_ready(d)) != 0)
        return rc;
    return es_pros_ready(d);
}
