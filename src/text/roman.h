/* Standard Roman numerals. Context, case and reading belong to each language. */
#ifndef CLARUS_TEXT_ROMAN_H
#define CLARUS_TEXT_ROMAN_H

#include <stddef.h>
#include <stdint.h>

/* Uppercase I through MMMCMXCIX, or zero for any other spelling. */
unsigned clarus_roman(const uint8_t *s, size_t n);

#endif
