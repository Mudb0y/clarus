/*
 * tests/unit/plancut.h -- plain-text prosody plan line parser (relocated from tools/en-pros/
 * during standalone cleanup). Everything here is static and included directly by
 * tests/unit/t_enpros_plan.c.
 */
#ifndef CLARUS_EN_PROS_PLANCUT_H
#define CLARUS_EN_PROS_PLANCUT_H

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../../lang/en/src/accent.h"
#include "../../lang/en/src/phrase.h"

enum { MAXW = 4096, MAXLINE = 65536 };

static en_pw W[MAXW];
static en_pp P[MAXW];
static uint8_t low[MAXLINE];

static const char *acc_n[EN_ACC_N] = { "reduced", "weak", "unaccented", "minor", "accented", "nuclear", "heavy", "very-heavy" };
static const char *wt_n[EN_WT_N] = { "plain", "low", "step-low", "rise", "fall" };
static const char *we_n[EN_WE_N] = { "none", "emphasis", "shape", "very-heavy" };
static const char *pt_n[EN_PT_N] = { "statement", "comma", "semicolon", "yes-no", "double-question", "exclamation", "double-exclam", "or-question", "wh-question" };
static const char *pn_n[EN_PN_N] = { "high", "low", "address", "tag" };
static const char *pb_n[EN_PB_N] = { "phrase", "sentence", "slash" };
static const char *wb_n[EN_WB_N] = { "none", "clause", "subject" };

static bool is_letter(int c) { return isalpha(c) != 0; }

static bool ends_phrase(const char *m)
{
    return strpbrk(m, ",;:.?!()") != NULL || strstr(m, "--") != NULL;
}

static void add_mark(en_pw *w, char *mark, const char *s, size_t n)
{
    size_t have = strlen(mark);

    (void)w;
    while (n-- > 0 && have < 5)
        mark[have++] = *s++;
    mark[have] = 0;
}

/* One line into W and P; returns the number of words, or -1 if there are too many. */
static int cut(char *line, uint32_t *np, char marks[][6])
{
    uint32_t nw = 0, lo = 0;
    int8_t emph = EN_EMPH_NONE;
    uint8_t shape = 0;
    char *t = strtok(line, " \t\r\n");

    for (; t != NULL; t = strtok(NULL, " \t\r\n")) {
        size_t n = strlen(t);

        if (t[0] == '`') {                                  /* inline annotation */
            if (strcmp(t, "`00") == 0) { emph = -1; continue; }
            if (n == 2 && t[1] >= '0' && t[1] <= '4') { emph = (int8_t)(t[1] - '0'); continue; }
            if (n == 3 && t[1] == 'a' && strchr("hlsrfdHLSRFD", t[2]) != NULL) {
                shape = (uint8_t)tolower((unsigned char)t[2]);
                continue;
            }
            if (t[1] == '%' || t[1] == '/') {               /* a phrase-final tone, then a mark */
                size_t k = 1;
                uint8_t tone;

                while (k < n && t[k] == '%')
                    k++;
                tone = t[1] == '/' ? 4 : (uint8_t)(k - 1 <= 3 ? k - 1 : 0);
                if (t[1] == '/')
                    k = 2;
                if (nw > 0 && k < n && tone != 0) {
                    P[nw - 1].tone = tone;
                    add_mark(&W[nw - 1], marks[nw - 1], t + k, n - k);
                }
                continue;
            }
            continue;
        }
        for (size_t i = 0; i < n; ) {
            if (is_letter((unsigned char)t[i])) {
                size_t j = i;

                while (j < n && (is_letter((unsigned char)t[j]) ||
                                 (t[j] == '\'' && j + 1 < n && is_letter((unsigned char)t[j + 1]) && j > i)))
                    j++;
                if (nw >= MAXW || lo + (j - i) > MAXLINE)
                    return -1;
                for (size_t k = i; k < j; k++)
                    low[lo + k - i] = (uint8_t)tolower((unsigned char)t[k]);
                memset(&W[nw], 0, sizeof W[nw]);
                memset(&P[nw], 0, sizeof P[nw]);
                W[nw].s = low + lo, W[nw].n = (uint32_t)(j - i);
                W[nw].cap = isupper((unsigned char)t[i]) != 0;
                W[nw].emph = emph, W[nw].shape = shape;
                emph = EN_EMPH_NONE, shape = 0;
                marks[nw][0] = 0;
                lo += (uint32_t)(j - i);
                nw++;
                i = j;
            } else {
                size_t j = i;

                while (j < n && !is_letter((unsigned char)t[j]))
                    j++;
                if (nw > 0)
                    add_mark(&W[nw - 1], marks[nw - 1], t + i, j - i);
                i = j;
            }
        }
    }
    /* phrases: P[k] is filled from the words, a phrase per run up to a closing mark */
    {
        uint32_t k = 0, w0 = 0;
        en_pp ph[1];

        for (uint32_t i = 0; i < nw; i++) {
            if (ends_phrase(marks[i]) || i + 1 == nw) {
                memset(ph, 0, sizeof ph);
                ph->w0 = w0, ph->n = i + 1 - w0;
                memcpy(ph->mark, marks[i], 6);
                ph->tone = P[i].tone;
                P[k] = ph[0];                   /* k <= i, so nothing still needed is overwritten */
                k++;
                w0 = i + 1;
            }
        }
        *np = k;
    }
    return (int)nw;
}

#endif /* CLARUS_EN_PROS_PLANCUT_H */
