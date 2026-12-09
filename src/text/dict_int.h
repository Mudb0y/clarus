/*
 * text/dict_int.h -- what the files of the dictionary module share and nobody else sees.
 *
 * dict.c holds a set and its volumes; dict_file.c reads and writes files. A file is read to its
 * end before the volume is touched, so the loader collects its entries in a batch, outside the
 * set's lock, and hands the batch over in one step.
 *
 * Private to src/text (and to tests/unit/t_dict_*).
 */
#ifndef CLARUS_DICT_INT_H
#define CLARUS_DICT_INT_H

#include "text/dict.h"

/* CLARUS_DICT_OK; CLARUS_DICT_ACCESS for a number outside 0..3; CLARUS_DICT_BAD_VOLUME for a volume in
   0..3 that `volumes` does not have. */
int clarus_dict_volume_check(int volume, unsigned volumes);

typedef struct clarus_dict_node clarus_dict_node;     /* one entry, allocated, not yet in a volume */

typedef struct clarus_dict_batch {
    clarus_dict_node  *head;
    clarus_dict_node **tail;
    size_t          n;
} clarus_dict_batch;

void clarus_dict_batch_init(clarus_dict_batch *b);

/* Appends an entry: a key of 1..CLARUS_DICT_KEY_MAX bytes and a translation of 1..CLARUS_DICT_TR_MAX.
   0, CLARUS_E_NOMEM, or CLARUS_E_ARG for a length outside those. */
int  clarus_dict_batch_add(clarus_dict_batch *b, const uint8_t *key, size_t kn,
                        const uint8_t *tr, size_t tn);

void clarus_dict_batch_free(clarus_dict_batch *b);

/* Puts every entry of the batch into the volume, in order, each replacing the entry with its key
   if there is one: all of them, in one step as any other thread sees it, or on CLARUS_DICT_NOMEM
   none. The batch is empty afterwards either way. The volume number must be valid. */
int  clarus_dict_apply(clarus_dictset *d, int volume, clarus_dict_batch *b);

#endif /* CLARUS_DICT_INT_H */
