/*
 * seam/marks.c -- mark placement state machine (contract in seam/marks.h).
 *
 * Every queued mark stores the exact utterance sample index it is due at, ordered by sample
 * index and FIFO within the same sample. Immediate marks (T == G) are assigned sample N so they
 * precede any later-queued marks waiting for future samples.
 *
 * Instance-lifetime queue grows as needed without shrinking.
 *
 * CLARUS_SEAM_PLANT: fault injection switch (5 = measure mark distance from G alone, ignoring K).
 */
#include <stdlib.h>
#include <string.h>

#include "seam/marks.h"

#ifndef CLARUS_SEAM_PLANT
#define CLARUS_SEAM_PLANT 0
#endif

enum { CLARUS_MARKS_FIRST_CAP = 16 };

typedef struct clarus_qmark {
    int64_t  due;       /* the sample of the utterance it is due at */
    clarus_mark mk;
} clarus_qmark;

struct clarus_marks {
    int64_t    N;       /* samples produced so far in the utterance            */
    clarus_ms     K;       /* the time the last mark was placed at                */
    clarus_qmark *q;       /* q[head .. head + n): the waiting marks, by due      */
    size_t     head, n, cap;
};

int clarus_marks_create(clarus_marks **out)
{
    if (out == NULL)
        return CLARUS_E_ARG;
    *out = calloc(1, sizeof **out);
    return *out != NULL ? 0 : CLARUS_E_NOMEM;
}

void clarus_marks_destroy(clarus_marks *m)
{
    if (m == NULL)
        return;
    free(m->q);
    free(m);
}

void clarus_marks_reset(clarus_marks *m)
{
    if (m == NULL)
        return;
    m->N = 0;
    m->K = 0;
    m->head = 0;
    m->n = 0;
}

void clarus_marks_stretch(clarus_marks *m)
{
    if (m != NULL)
        m->K = 0;
}

/* Makes room for one more mark at the back of the queue. */
static int reserve(clarus_marks *m)
{
    if (m->head + m->n < m->cap)
        return 0;
    if (m->head != 0) {                     /* room in front: move the queue down */
        memmove(m->q, m->q + m->head, m->n * sizeof *m->q);
        m->head = 0;
        return 0;
    }
    size_t cap = m->cap != 0 ? m->cap * 2 : CLARUS_MARKS_FIRST_CAP;
    if (cap > SIZE_MAX / sizeof *m->q)
        return CLARUS_E_NOMEM;
    clarus_qmark *q = realloc(m->q, cap * sizeof *q);
    if (q == NULL)
        return CLARUS_E_NOMEM;
    m->q = q;
    m->cap = cap;
    return 0;
}

int clarus_marks_place(clarus_marks *m, const clarus_mark *mk, clarus_ms E, clarus_ms G, int32_t rate_hz)
{
    if (m == NULL || mk == NULL || rate_hz <= 0)
        return CLARUS_E_ARG;
    int rc = reserve(m);
    if (rc != 0)
        return rc;

    /* T = max(E, K, G): the time the mark stands for. B = max(K, G): where its distance is
       measured from. Both on the clock of the stretch E and G belong to. */
#if CLARUS_SEAM_PLANT == 5
    clarus_ms B = G;
#else
    clarus_ms B = m->K > G ? m->K : G;
#endif
    clarus_ms T = E > B ? E : B;
    if (T < m->K)
        T = m->K;

    clarus_qmark *q = m->q + m->head;
    int64_t    due;
    if (T == G) {
        due = m->N;                         /* nothing is outstanding: at once */
    } else {
        int64_t d = clarus_sdiv64(((int64_t)T - B) * rate_hz, 1000);
        int64_t from = m->N;                /* after N if no mark is waiting ... */
        if (m->n != 0 && q[m->n - 1].due > from)
            from = q[m->n - 1].due;         /* ... else after the mark queued before it */
        due = from + d;
    }

    /* Behind every mark due at the same sample or an earlier one. */
    size_t i = m->n;
    while (i > 0 && q[i - 1].due > due) {
        q[i] = q[i - 1];
        i--;
    }
    q[i].due = due;
    q[i].mk = *mk;
    m->n++;
    m->K = T;
    return 0;
}

uint32_t clarus_marks_room(const clarus_marks *m)
{
    if (m == NULL || m->n == 0)
        return UINT32_MAX;
    int64_t room = m->q[m->head].due - m->N;
    if (room <= 0)
        return 0;
    return room < (int64_t)UINT32_MAX ? (uint32_t)room : UINT32_MAX - 1;
}

void clarus_marks_advance(clarus_marks *m, uint32_t n)
{
    if (m != NULL)
        m->N += n;
}

static void pop(clarus_marks *m, clarus_mark *out)
{
    if (out != NULL)
        *out = m->q[m->head].mk;
    m->head++;
    m->n--;
    if (m->n == 0)
        m->head = 0;
}

bool clarus_marks_due(clarus_marks *m, clarus_mark *out)
{
    if (m == NULL || m->n == 0 || m->q[m->head].due > m->N)
        return false;
    pop(m, out);
    return true;
}

bool clarus_marks_drain(clarus_marks *m, clarus_mark *out)
{
    if (m == NULL || m->n == 0)
        return false;
    pop(m, out);
    return true;
}

int64_t clarus_marks_samples(const clarus_marks *m)
{
    return m != NULL ? m->N : 0;
}
