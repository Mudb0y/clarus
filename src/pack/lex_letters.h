/*
 * pack/lex_letters.h -- spelling contexts for the embedded English dictionary.
 * Each choice supplies zero, one or two packed phone symbols. A word's
 * exact dictionary reading selects the choice at compile time.
 */
#ifndef CLARUS_PACK_LEX_LETTERS_H
#define CLARUS_PACK_LEX_LETTERS_H

#include "pack/lex_prefix.h"

enum {
    LX_LETTERS = 27,        /* apostrophe and a-z */
    LX_GRAPHEMES = 31,      /* longer spellings keep the short codec */
    LX_CONTEXTS = 4 * LX_LETTERS * (LX_LETTERS + 1),
    LX_LITERAL = 255,
    LX_ESCAPE = 15
};

/* The optional probability stream only codes the existing choice
   numbers. The compiler and reader use the same spelling and phones
   up to the current letter, including any copied prefix. */
typedef struct clarus_letter_stream clarus_letter_stream;
int clarus_letter_open(clarus_letter_stream **out, const uint8_t *src, size_t len);
void clarus_letter_close(clarus_letter_stream *s);
bool clarus_letter_done(const clarus_letter_stream *s);
unsigned clarus_letter_drop(clarus_letter_stream *s, const uint8_t *word, unsigned len,
                            unsigned shared, unsigned drop);
unsigned clarus_letter_rank(clarus_letter_stream *s, const uint8_t *word, unsigned len,
                            unsigned i, unsigned group, const uint8_t *phone, unsigned n,
                            unsigned choices, unsigned rank);
#ifdef CLARUS_HOST_TOOL
size_t clarus_letter_flush(clarus_letter_stream *s, uint8_t *dst, size_t capacity);
#endif

static inline unsigned clarus_letter(uint8_t c)
{
    if (c == '\'')
        return 0;
    return c >= 'a' && c <= 'z' ? 1u + c - 'a' : LX_LETTERS;
}

/* The previous letter determines the position group. The following
   letter distinguishes pairs such as th and sh from a final t or s.
   Reject any unrecognised character before indexing a choice list. */
static inline unsigned clarus_letter_group(const uint8_t *word, unsigned n, unsigned i)
{
    unsigned here = clarus_letter(word[i]);
    unsigned next = i + 1 == n ? LX_LETTERS : clarus_letter(word[i + 1]);
    if (here >= LX_LETTERS || (next == LX_LETTERS && i + 1 != n))
        return LX_CONTEXTS;
    unsigned group = 0;
    if (i) {
        uint8_t c = word[i - 1];
        bool vowel = c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y';
        group = c == word[i] ? 1 : vowel ? 2 : 3;
    }
    return (group * LX_LETTERS + here) * (LX_LETTERS + 1) + next;
}

#endif
