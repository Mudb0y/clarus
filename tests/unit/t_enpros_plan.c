/*
 * tests/unit/t_enpros_plan.c -- the accent and phrase rules of English (lang/en/src/accent.c) held
 * to the plan cases of lang/enus/cases/pros-plan.txt in `zig build test`. Each case is an input and
 * assertions about the prosody categories, derived from the rule named in its source field. The
 * input is segmented into words and phrases via plancut.h, and the rules run with US English's
 * function-word table and pack codes. A case marked pending must fail until fixed.
 */
#include <stdlib.h>

#include "test.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "plancut.h"

#define CASES "lang/enus/cases/pros-plan.txt"

static char line[MAXLINE], input[MAXLINE];
static char marks[MAXW][6];

/* The phrase category `key` of phrase p, by our names, into out. */
static void phrase_value(const char *key, const en_pp *p, char *out, size_t cap)
{
    static const char *const bnd_n[] = { "low", "rising" };

    if (strcmp(key, "ptype") == 0) snprintf(out, cap, "%s", pt_n[p->type]);
    else if (strcmp(key, "pnuc") == 0) snprintf(out, cap, "%s", pn_n[p->nuc]);
    else if (strcmp(key, "bnd") == 0) snprintf(out, cap, "%s", p->bnd < 2 ? bnd_n[p->bnd] : "?");
    else snprintf(out, cap, "%s", pb_n[p->brk]);
}

static bool word_is(const en_pw *w, const char *s, size_t n)
{
    return w->n == n && memcmp(w->s, s, n) == 0;
}

/* Does one assertion hold of the words W[0..nw) and phrases P[0..np)? *why says what was found. */
static bool holds(const char *a, uint32_t nw, uint32_t np, char *why, size_t cap)
{
    const char *eq = strchr(a, '=');
    char key[32], want[512], got[1024];
    size_t kn;

    got[0] = 0;
    if (eq == NULL || (kn = (size_t)(eq - a)) >= sizeof key) {
        snprintf(why, cap, "not an assertion");
        return false;
    }
    memcpy(key, a, kn);
    key[kn] = 0;
    snprintf(want, sizeof want, "%s", eq + 1);
    if (strcmp(key, "nuclear") == 0 || strcmp(key, "unaccented") == 0) {
        uint8_t acc = strcmp(key, "nuclear") == 0 ? EN_ACC_NUCLEAR : EN_ACC_UNACCENTED;

        for (uint32_t i = 0; i < nw; i++)
            if (W[i].acc == acc)
                snprintf(got + strlen(got), sizeof got - strlen(got), "%s%.*s", got[0] ? "," : "",
                         (int)W[i].n, (const char *)W[i].s);
        snprintf(why, cap, "%s", got);
        if (acc == EN_ACC_NUCLEAR)
            return strcmp(got, want) == 0;
        for (char *t = strtok(want, ","); t != NULL; t = strtok(NULL, ",")) {
            bool found = false;

            for (uint32_t i = 0; i < nw && !found; i++)
                found = W[i].acc == acc && word_is(&W[i], t, strlen(t));
            if (!found)
                return false;
        }
        return true;
    }
    if (strcmp(key, "ptype") == 0 || strcmp(key, "pnuc") == 0 || strcmp(key, "bnd") == 0 ||
        strcmp(key, "brk") == 0) {
        for (uint32_t k = 0; k < np; k++) {
            char v[32];

            phrase_value(key, &P[k], v, sizeof v);
            snprintf(got + strlen(got), sizeof got - strlen(got), "%s%s", k ? "," : "", v);
        }
        snprintf(why, cap, "%s", got);
        return strcmp(got, want) == 0;
    }
    if (strncmp(key, "acc:", 4) == 0 || strncmp(key, "mark:", 5) == 0) {
        bool mark = key[0] == 'm';
        const char *wd = key + (mark ? 5 : 4);

        for (uint32_t i = 0; i < nw; i++)
            if (word_is(&W[i], wd, strlen(wd))) {
                const char *v = mark ? (W[i].brk < EN_WB_N ? wb_n[W[i].brk] : "?") : acc_n[W[i].acc];

                snprintf(why, cap, "%s", v);
                return strcmp(v, want) == 0;
            }
        snprintf(why, cap, "no such word");
        return false;
    }
    snprintf(why, cap, "not an assertion: %s", key);
    return false;
}

int main(int argc, char **argv)
{
    const clarus_lang *lg = NULL;
    clarus_langdata d;
    FILE *fp;
    int ncase = 0, npend = 0;
    unsigned long ln = 0;

    (void)argc;
    (void)argv;
    (void)wt_n;
    (void)we_n;
    for (int i = 0; i < clarus_lang_count(); i++)
        if (strcmp(clarus_lang_at(i)->tag, "enus") == 0) lg = clarus_lang_at(i);
    if (lg == NULL) {
        printf("US English is not in this build: no plan case to run\n");
        return 0;
    }
    CHECK(clarus_langdata_open(&d, lg->pack, *lg->pack_size, NULL, NULL) == 0);
    fp = fopen(CASES, "r");
    CHECK(fp != NULL);
    if (fp == NULL || clarus_test_failures != 0)
        return clarus_test_end();
    while (fgets(line, sizeof line, fp) != NULL) {
        char *f[8], *save = NULL, why[1024], asserts[2048];
        int nf = 0;
        bool pending = false, passed = true;
        uint32_t np = 0;
        int nw;

        ln++;
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == 0 || line[0] == '#')
            continue;
        for (char *t = strtok_r(line, "\t", &save); t != NULL && nf < 8; t = strtok_r(NULL, "\t", &save))
            f[nf++] = t;
        CHECK(nf >= 3);
        if (nf < 3)
            continue;
        for (int k = 3; k < nf; k++)
            pending = pending || strncmp(f[k], "pending:", 8) == 0;
        snprintf(input, sizeof input, "%s", f[0]);
        snprintf(asserts, sizeof asserts, "%s", f[1]);
        nw = cut(input, &np, marks);
        CHECK(nw > 0);
        if (nw <= 0)
            continue;
        CHECK(en_pros_plan(en_func_lookup_pack, &d, W, (uint32_t)nw, P, np, true) == 0);
        ncase++;
        npend += pending;
        {
            char *s2 = NULL;

            for (char *a = strtok_r(asserts, ";", &s2); a != NULL; a = strtok_r(NULL, ";", &s2)) {
                while (*a == ' ') a++;
                if (!holds(a, (uint32_t)nw, np, why, sizeof why)) {
                    passed = false;
                    if (!pending)
                        fprintf(stderr, "%s:%lu: %s: %s (got %s)\n", CASES, ln, f[0], a, why);
                }
            }
        }
        if (pending && passed)
            fprintf(stderr, "%s:%lu: %s: passes, but is marked pending; take the mark off\n", CASES, ln, f[0]);
        CHECK(pending ? !passed : passed);
    }
    fclose(fp);
    printf("%d plan cases, %d of them pending\n", ncase, npend);
    CHECK(ncase > 0);
    return clarus_test_end();
}
