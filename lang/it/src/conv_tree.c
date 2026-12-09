/*
 * lang/it/src/conv_tree.c -- binary orthographic decision trees for Italian stressed mid-vowel
 * quality (`e`/`E` in it_tree_e, `o`/`c` in it_tree_o) when unmarked by a written accent.
 *
 * Node fields: question kind, argument, `yes` child, `no` child; leaves have yes < 0 and label in s[0].
 * Question kinds:
 *   n: letters after vowel; f: word-final letters; p: letters before vowel;
 *   s: syllable count (5 = five+); e: stressed syllable from end (4 = fourth+);
 *   l: length from vowel to end (6 = six+); v: ends in vowel; i: word-initial vowel;
 *   u: word is in closed-class table (text-func.tsv).
 */
#include "it.h"

const it_node it_tree_e[] = {
    { 'p', 1, "m", 142, 1 },
    { 'n', 1, "n", 115, 2 },
    { 'p', 1, "i", 106, 3 },
    { 'l', 1, "3", 81, 4 },
    { 'u', 1, "0", 6, 5 },
    { 0, 0, "e", -1, -1 },    /* support 50, held 46: 39 right */
    { 'n', 1, "t", 72, 7 },
    { 'n', 2, "st", 67, 8 },
    { 'l', 1, "5", 58, 9 },
    { 'f', 3, "sse", 57, 10 },
    { 'n', 1, "g", 54, 11 },
    { 'f', 4, "ezza", 53, 12 },
    { 'e', 1, "1", 52, 13 },
    { 'f', 2, "mo", 51, 14 },
    { 'n', 2, "rl", 50, 15 },
    { 's', 1, "2", 41, 16 },
    { 'l', 1, "2", 40, 17 },
    { 'n', 2, "ll", 37, 18 },
    { 'n', 2, "bb", 34, 19 },
    { 'f', 2, "so", 33, 20 },
    { 'p', 1, "r", 32, 21 },
    { 'n', 2, "rn", 31, 22 },
    { 'n', 2, "rt", 30, 23 },
    { 'n', 2, "ss", 29, 24 },
    { 'p', 1, "t", 28, 25 },
    { 's', 1, "3", 27, 26 },
    { 0, 0, "E", -1, -1 },    /* support 28, held 17: 12 right */
    { 0, 0, "e", -1, -1 },    /* support 57, held 32: 18 right */
    { 0, 0, "E", -1, -1 },    /* support 28, held 10: 8 right */
    { 0, 0, "E", -1, -1 },    /* support 45, held 24: 18 right */
    { 0, 0, "E", -1, -1 },    /* support 39, held 26: 22 right */
    { 0, 0, "E", -1, -1 },    /* support 30, held 16: 15 right */
    { 0, 0, "E", -1, -1 },    /* support 31, held 16: 7 right */
    { 0, 0, "E", -1, -1 },    /* support 28, held 16: 16 right */
    { 's', 1, "4", 36, 35 },
    { 0, 0, "E", -1, -1 },    /* support 31, held 18: 18 right */
    { 0, 0, "E", -1, -1 },    /* support 26, held 12: 12 right */
    { 'f', 2, "lo", 39, 38 },
    { 0, 0, "E", -1, -1 },    /* support 43, held 24: 24 right */
    { 0, 0, "E", -1, -1 },    /* support 35, held 20: 20 right */
    { 0, 0, "E", -1, -1 },    /* support 50, held 31: 31 right */
    { 'n', 1, "l", 49, 42 },
    { 'f', 1, "a", 48, 43 },
    { 'f', 1, "o", 47, 44 },
    { 'f', 1, "i", 46, 45 },
    { 0, 0, "E", -1, -1 },    /* support 25, held 21: 10 right */
    { 0, 0, "E", -1, -1 },    /* support 26, held 16: 10 right */
    { 0, 0, "E", -1, -1 },    /* support 37, held 24: 18 right */
    { 0, 0, "E", -1, -1 },    /* support 36, held 19: 15 right */
    { 0, 0, "e", -1, -1 },    /* support 25, held 13: 8 right */
    { 0, 0, "e", -1, -1 },    /* support 26, held 13: 11 right */
    { 0, 0, "e", -1, -1 },    /* support 28, held 11: 8 right */
    { 0, 0, "e", -1, -1 },    /* support 30, held 18: 14 right */
    { 0, 0, "e", -1, -1 },    /* support 35, held 20: 18 right */
    { 'n', 2, "gn", 56, 55 },
    { 0, 0, "e", -1, -1 },    /* support 43, held 21: 13 right */
    { 0, 0, "e", -1, -1 },    /* support 34, held 17: 17 right */
    { 0, 0, "e", -1, -1 },    /* support 29, held 16: 15 right */
    { 'n', 1, "v", 66, 59 },
    { 'f', 1, "o", 63, 60 },
    { 'e', 1, "2", 62, 61 },
    { 0, 0, "E", -1, -1 },    /* support 28, held 13: 7 right */
    { 0, 0, "e", -1, -1 },    /* support 47, held 26: 15 right */
    { 's', 1, "3", 65, 64 },
    { 0, 0, "e", -1, -1 },    /* support 25, held 13: 11 right */
    { 0, 0, "e", -1, -1 },    /* support 27, held 11: 7 right */
    { 0, 0, "e", -1, -1 },    /* support 48, held 26: 25 right */
    { 's', 1, "3", 71, 68 },
    { 'p', 1, "r", 70, 69 },
    { 0, 0, "E", -1, -1 },    /* support 25, held 16: 15 right */
    { 0, 0, "E", -1, -1 },    /* support 27, held 8: 8 right */
    { 0, 0, "E", -1, -1 },    /* support 55, held 36: 36 right */
    { 'l', 1, "4", 74, 73 },
    { 0, 0, "E", -1, -1 },    /* support 56, held 21: 13 right */
    { 'f', 2, "te", 80, 75 },
    { 'f', 4, "etti", 79, 76 },
    { 'f', 3, "tto", 78, 77 },
    { 0, 0, "e", -1, -1 },    /* support 43, held 29: 25 right */
    { 0, 0, "e", -1, -1 },    /* support 62, held 34: 33 right */
    { 0, 0, "e", -1, -1 },    /* support 32, held 14: 14 right */
    { 0, 0, "e", -1, -1 },    /* support 29, held 13: 10 right */
    { 's', 1, "2", 101, 82 },
    { 'p', 1, "l", 100, 83 },
    { 'n', 1, "t", 97, 84 },
    { 'n', 1, "v", 94, 85 },
    { 'n', 1, "s", 91, 86 },
    { 'f', 2, "mo", 88, 87 },
    { 0, 0, "e", -1, -1 },    /* support 48, held 24: 12 right */
    { 's', 1, "5", 90, 89 },
    { 0, 0, "e", -1, -1 },    /* support 32, held 18: 18 right */
    { 0, 0, "e", -1, -1 },    /* support 26, held 9: 9 right */
    { 's', 1, "3", 93, 92 },
    { 0, 0, "e", -1, -1 },    /* support 35, held 20: 18 right */
    { 0, 0, "e", -1, -1 },    /* support 52, held 26: 26 right */
    { 'f', 2, "va", 96, 95 },
    { 0, 0, "e", -1, -1 },    /* support 32, held 16: 16 right */
    { 0, 0, "e", -1, -1 },    /* support 42, held 25: 25 right */
    { 'p', 1, "r", 99, 98 },
    { 0, 0, "e", -1, -1 },    /* support 62, held 39: 38 right */
    { 0, 0, "e", -1, -1 },    /* support 49, held 28: 28 right */
    { 0, 0, "e", -1, -1 },    /* support 30, held 20: 12 right */
    { 'f', 1, "e", 105, 102 },
    { 'n', 1, "r", 104, 103 },
    { 0, 0, "e", -1, -1 },    /* support 60, held 39: 19 right */
    { 0, 0, "e", -1, -1 },    /* support 25, held 18: 13 right */
    { 0, 0, "e", -1, -1 },    /* support 26, held 20: 15 right */
    { 'p', 2, "li", 114, 107 },
    { 'l', 1, "3", 109, 108 },
    { 0, 0, "E", -1, -1 },    /* support 45, held 29: 26 right */
    { 'f', 1, "e", 113, 110 },
    { 's', 1, "3", 112, 111 },
    { 0, 0, "E", -1, -1 },    /* support 42, held 26: 26 right */
    { 0, 0, "E", -1, -1 },    /* support 26, held 13: 13 right */
    { 0, 0, "E", -1, -1 },    /* support 34, held 22: 21 right */
    { 0, 0, "E", -1, -1 },    /* support 28, held 7: 3 right */
    { 'l', 1, "4", 125, 116 },
    { 'e', 1, "3", 122, 117 },
    { 'p', 1, "i", 121, 118 },
    { 'l', 1, "3", 120, 119 },
    { 0, 0, "e", -1, -1 },    /* support 34, held 20: 13 right */
    { 0, 0, "e", -1, -1 },    /* support 48, held 27: 22 right */
    { 0, 0, "E", -1, -1 },    /* support 29, held 17: 16 right */
    { 's', 1, "4", 124, 123 },
    { 0, 0, "E", -1, -1 },    /* support 36, held 24: 17 right */
    { 0, 0, "E", -1, -1 },    /* support 31, held 9: 9 right */
    { 's', 1, "2", 141, 126 },
    { 'f', 1, "o", 136, 127 },
    { 'n', 3, "nte", 135, 128 },
    { 'f', 1, "e", 134, 129 },
    { 'n', 3, "nti", 131, 130 },
    { 0, 0, "E", -1, -1 },    /* support 112, held 48: 47 right */
    { 's', 1, "4", 133, 132 },
    { 0, 0, "E", -1, -1 },    /* support 35, held 19: 19 right */
    { 0, 0, "E", -1, -1 },    /* support 31, held 7: 7 right */
    { 0, 0, "E", -1, -1 },    /* support 30, held 20: 19 right */
    { 0, 0, "E", -1, -1 },    /* support 110, held 59: 58 right */
    { 'f', 4, "endo", 138, 137 },
    { 0, 0, "E", -1, -1 },    /* support 32, held 14: 11 right */
    { 's', 1, "3", 140, 139 },
    { 0, 0, "E", -1, -1 },    /* support 57, held 21: 21 right */
    { 0, 0, "E", -1, -1 },    /* support 57, held 31: 29 right */
    { 0, 0, "E", -1, -1 },    /* support 68, held 48: 40 right */
    { 'n', 2, "nt", 150, 143 },
    { 'n', 2, "tt", 149, 144 },
    { 'l', 1, "4", 146, 145 },
    { 0, 0, "e", -1, -1 },    /* support 52, held 30: 19 right */
    { 's', 1, "3", 148, 147 },
    { 0, 0, "E", -1, -1 },    /* support 26, held 17: 10 right */
    { 0, 0, "E", -1, -1 },    /* support 29, held 17: 14 right */
    { 0, 0, "e", -1, -1 },    /* support 37, held 24: 20 right */
    { 'p', 2, "am", 156, 151 },
    { 'f', 2, "te", 153, 152 },
    { 0, 0, "e", -1, -1 },    /* support 65, held 35: 35 right */
    { 'p', 2, "em", 155, 154 },
    { 0, 0, "e", -1, -1 },    /* support 44, held 29: 25 right */
    { 0, 0, "e", -1, -1 },    /* support 28, held 14: 14 right */
    { 'f', 4, "ento", 158, 157 },
    { 0, 0, "e", -1, -1 },    /* support 127, held 76: 74 right */
    { 0, 0, "e", -1, -1 },    /* support 51, held 23: 22 right */
};

const it_node it_tree_o[] = {
    { 'l', 1, "3", 60, 1 },
    { 'n', 2, "nt", 59, 2 },
    { 'n', 2, "nd", 58, 3 },
    { 'n', 2, "rs", 57, 4 },
    { 'n', 1, "l", 50, 5 },
    { 'f', 2, "no", 47, 6 },
    { 'n', 1, "t", 44, 7 },
    { 'f', 2, "io", 41, 8 },
    { 'f', 2, "ia", 40, 9 },
    { 'l', 1, "5", 33, 10 },
    { 'n', 1, "r", 26, 11 },
    { 'e', 1, "3", 25, 12 },
    { 'n', 2, "ss", 24, 13 },
    { 's', 1, "1", 23, 14 },
    { 'n', 2, "st", 22, 15 },
    { 's', 1, "2", 17, 16 },
    { 0, 0, "o", -1, -1 },    /* support 58, held 26: 19 right */
    { 'v', 1, "1", 19, 18 },
    { 0, 0, "c", -1, -1 },    /* support 25, held 14: 6 right */
    { 'f', 1, "i", 21, 20 },
    { 0, 0, "c", -1, -1 },    /* support 46, held 33: 17 right */
    { 0, 0, "c", -1, -1 },    /* support 28, held 22: 13 right */
    { 0, 0, "c", -1, -1 },    /* support 39, held 29: 18 right */
    { 0, 0, "c", -1, -1 },    /* support 32, held 20: 16 right */
    { 0, 0, "c", -1, -1 },    /* support 29, held 22: 20 right */
    { 0, 0, "o", -1, -1 },    /* support 29, held 19: 11 right */
    { 'p', 1, "p", 32, 27 },
    { 'p', 1, "c", 31, 28 },
    { 's', 1, "2", 30, 29 },
    { 0, 0, "o", -1, -1 },    /* support 30, held 11: 4 right */
    { 0, 0, "c", -1, -1 },    /* support 38, held 31: 19 right */
    { 0, 0, "c", -1, -1 },    /* support 43, held 25: 23 right */
    { 0, 0, "c", -1, -1 },    /* support 33, held 22: 21 right */
    { 's', 1, "2", 39, 34 },
    { 's', 1, "3", 38, 35 },
    { 's', 1, "5", 37, 36 },
    { 0, 0, "c", -1, -1 },    /* support 26, held 8: 8 right */
    { 0, 0, "c", -1, -1 },    /* support 25, held 13: 13 right */
    { 0, 0, "c", -1, -1 },    /* support 34, held 14: 14 right */
    { 0, 0, "c", -1, -1 },    /* support 58, held 35: 19 right */
    { 0, 0, "c", -1, -1 },    /* support 40, held 32: 27 right */
    { 'l', 1, "4", 43, 42 },
    { 0, 0, "c", -1, -1 },    /* support 28, held 15: 14 right */
    { 0, 0, "c", -1, -1 },    /* support 26, held 10: 10 right */
    { 's', 1, "3", 46, 45 },
    { 0, 0, "c", -1, -1 },    /* support 38, held 23: 20 right */
    { 0, 0, "c", -1, -1 },    /* support 36, held 23: 23 right */
    { 'n', 1, "r", 49, 48 },
    { 0, 0, "c", -1, -1 },    /* support 31, held 19: 9 right */
    { 0, 0, "o", -1, -1 },    /* support 25, held 17: 13 right */
    { 'p', 1, "c", 56, 51 },
    { 'n', 2, "lt", 55, 52 },
    { 'f', 1, "o", 54, 53 },
    { 0, 0, "o", -1, -1 },    /* support 42, held 23: 10 right */
    { 0, 0, "c", -1, -1 },    /* support 25, held 10: 7 right */
    { 0, 0, "o", -1, -1 },    /* support 30, held 19: 12 right */
    { 0, 0, "o", -1, -1 },    /* support 32, held 14: 10 right */
    { 0, 0, "o", -1, -1 },    /* support 38, held 19: 16 right */
    { 0, 0, "o", -1, -1 },    /* support 39, held 19: 19 right */
    { 0, 0, "o", -1, -1 },    /* support 37, held 22: 22 right */
    { 's', 1, "2", 88, 61 },
    { 'f', 1, "a", 85, 62 },
    { 'n', 1, "n", 78, 63 },
    { 'n', 2, "re", 75, 64 },
    { 'n', 1, "s", 70, 65 },
    { 'n', 2, "ri", 69, 66 },
    { 's', 1, "3", 68, 67 },
    { 0, 0, "c", -1, -1 },    /* support 34, held 22: 19 right */
    { 0, 0, "c", -1, -1 },    /* support 38, held 23: 16 right */
    { 0, 0, "o", -1, -1 },    /* support 65, held 30: 30 right */
    { 's', 1, "4", 74, 71 },
    { 'n', 2, "so", 73, 72 },
    { 0, 0, "o", -1, -1 },    /* support 38, held 15: 14 right */
    { 0, 0, "o", -1, -1 },    /* support 32, held 21: 18 right */
    { 0, 0, "o", -1, -1 },    /* support 57, held 34: 33 right */
    { 's', 1, "3", 77, 76 },
    { 0, 0, "o", -1, -1 },    /* support 75, held 38: 38 right */
    { 0, 0, "o", -1, -1 },    /* support 63, held 37: 37 right */
    { 'p', 3, "uzi", 84, 79 },
    { 'p', 1, "i", 83, 80 },
    { 's', 1, "3", 82, 81 },
    { 0, 0, "o", -1, -1 },    /* support 26, held 13: 11 right */
    { 0, 0, "o", -1, -1 },    /* support 53, held 32: 32 right */
    { 0, 0, "o", -1, -1 },    /* support 382, held 175: 174 right */
    { 0, 0, "o", -1, -1 },    /* support 32, held 13: 11 right */
    { 'n', 1, "s", 87, 86 },
    { 0, 0, "c", -1, -1 },    /* support 52, held 35: 28 right */
    { 0, 0, "o", -1, -1 },    /* support 48, held 27: 25 right */
    { 'n', 1, "r", 96, 89 },
    { 'p', 1, "u", 95, 90 },
    { 'f', 1, "a", 94, 91 },
    { 'f', 1, "o", 93, 92 },
    { 0, 0, "c", -1, -1 },    /* support 51, held 29: 16 right */
    { 0, 0, "c", -1, -1 },    /* support 26, held 19: 14 right */
    { 0, 0, "c", -1, -1 },    /* support 31, held 24: 16 right */
    { 0, 0, "c", -1, -1 },    /* support 46, held 36: 32 right */
    { 0, 0, "o", -1, -1 },    /* support 26, held 17: 13 right */
};
