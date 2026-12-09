/*
 * text/pron_int.h -- the notation's reader and writers on storage and sinks of the caller's.
 *
 * The public functions of text/pron.h allocate in an arena and append to a buffer; what they do
 * is here, without either, so that it can be held by unit tests that need nothing but this
 * module, and so that a tool can read a pronunciation into arrays of its own.
 *
 * Private to src/text: besides pron.c only this module's own unit tests include it.
 */
#ifndef CLARUS_PRON_INT_H
#define CLARUS_PRON_INT_H

#include "text/pron.h"

/* Where a pronunciation is read into. A body of n bytes holds at most n phonemes and at most n
   written syllables, so arrays of n entries each are always enough. */
typedef struct clarus_pron_store {
    uint16_t     *phone;        /* cap_phone entries                 */
    uint8_t      *mark;         /* cap_phone entries                 */
    size_t        cap_phone;
    clarus_pron_syl *syl;          /* cap_syl entries                   */
    size_t        cap_syl;
} clarus_pron_store;

/* clarus_pron_parse_as on the caller's arrays: *out points into *st. 1, 0 (refused), CLARUS_E_ARG, or
   CLARUS_E_LIMIT if an array is too small. */
int clarus_pron_scan(const clarus_langdata *L, int how, const uint8_t *s, size_t n,
                  const clarus_pron_store *st, clarus_pron *out);

/* Where text is written to: n bytes at a time, in order. 0, or a negative error that the writer
   hands back unchanged after writing nothing more. */
typedef int (*clarus_pron_put)(void *ctx, const void *bytes, size_t n);

/* clarus_pron_print and clarus_report_write to a sink. */
int clarus_pron_print_to(const clarus_langdata *L, const clarus_stretch *s, uint32_t word,
                      clarus_pron_put put, void *ctx);
int clarus_report_write_to(const clarus_langdata *L, const clarus_stretch *s, clarus_pron_put put, void *ctx);

/* The phoneme id of the symbol sym[0..n) (without apostrophes) in L's alphabet, or -1. */
int clarus_pron_symbol(const clarus_langdata *L, const uint8_t *sym, size_t n);

#endif /* CLARUS_PRON_INT_H */
