/*
 * tests/unit/t_pron_notation.c -- the acceptance rules of docs/NOTATION.md for every notation, and
 * print then parse is the identity.
 *
 * Reads tests/vectors/pron/notations.tsv and notations-own.tsv (additional edge cases, source
 * `self`), each naming the rule of docs/NOTATION.md it checks.
 * For each `accept` row the form is read as a user's annotation and the answer compared; for each
 * `group` row the form is read as a report group, written again through clarus_pron_print and
 * compared with itself, and, where it says `typed`, read as typed as well.
 */
#include "test.h"
#include "t_pron_fix.h"

typedef struct lang_entry {
    char    tag[8];
    fx_lang f;
    int     have;
} lang_entry;

static lang_entry langs[16];
static int        nlangs;
static clarus_tsv_inv enus_inv;
static clarus_langdata enus_L;

static lang_entry *entry(const char *tag)
{
    for (int i = 0; i < nlangs; i++)
        if (strcmp(langs[i].tag, tag) == 0) return &langs[i];
    CHECK(nlangs < 16);
    lang_entry *e = &langs[nlangs++];
    memset(e, 0, sizeof *e);
    snprintf(e->tag, sizeof e->tag, "%s", tag);
    fx_lang_begin(&e->f, tag);
    return e;
}

static const clarus_langdata *lang_of(const char *tag)
{
    if (strcmp(tag, "enus") == 0) {
        return &enus_L;     /* the notation of US English over its real inventory */
    }
    return &entry(tag)->f.L;
}

static void add_symbols(fx_lang *f, char *list, unsigned flags)
{
    if (strcmp(list, "-") == 0) return;
    /* a symbol of several characters is written between apostrophes, with no space inside */
    for (char *w = strtok(list, " "); w != NULL; w = strtok(NULL, " ")) {
        size_t n = strlen(w);
        if (n > 2 && w[0] == '\'' && w[n - 1] == '\'') { w[n - 1] = 0; w++; }
        fx_lang_symbol(f, w, flags);
    }
}

static int run(const char *path)
{
    FILE *fp = fopen(path, "r");
    CHECK(fp != NULL);
    if (fp == NULL) return 0;
    char line[512];
    int no = 0, cases = 0;
    while (fgets(line, sizeof line, fp) != NULL) {
        no++;
        line[strcspn(line, "\n")] = 0;
        if (line[0] == '#' || line[0] == 0) continue;
        char *fd[6];
        int nf = clarus_tsv_split(line, fd, 6);
        if (nf < 3) { fprintf(stderr, "%s:%d: short row\n", path, no); CHECK(nf >= 3); continue; }
        const char *kind = fd[0];
        if (strcmp(kind, "symbols") == 0 || strcmp(kind, "report-only") == 0) {
            if (strcmp(fd[1], "enus") == 0) continue;
            lang_entry *e = entry(fd[1]);
            unsigned rep = strcmp(kind, "report-only") == 0 ? CLARUS_PHF_REPORT_ONLY : 0;
            if (rep) {
                add_symbols(&e->f, fd[2], CLARUS_PHF_REPORT_ONLY);
                if (nf > 3) add_symbols(&e->f, fd[3], CLARUS_PHF_REPORT_ONLY | CLARUS_PHF_NUCLEUS);
            } else {
                add_symbols(&e->f, fd[2], CLARUS_PHF_TYPABLE);
                add_symbols(&e->f, fd[3], CLARUS_PHF_TYPABLE | CLARUS_PHF_NUCLEUS);
            }
            continue;
        }
        if (nf < 4) continue;
        const clarus_langdata *L = lang_of(fd[1]);
        static fx_pron p, q;
        static fx_stretch stv;
        static fx_out o, o2, o3;
        if (strcmp(kind, "accept") == 0) {
            int want = strcmp(fd[3], "yes") == 0;
            int rc = fx_scan(L, CLARUS_PRON_TYPED, fd[2], &p);
            if (rc != want) fprintf(stderr, "%s:%d: %s \"%s\": got %d, want %d\n", path, no, fd[1], fd[2], rc, want);
            CHECK_EQ(rc, want);
            cases++;
        } else if (strcmp(kind, "group") == 0) {
            int rc = fx_scan(L, CLARUS_PRON_REPORT, fd[2], &p);
            if (rc != 1) { fprintf(stderr, "%s:%d: %s group \"%s\" not read\n", path, no, fd[1], fd[2]); CHECK_EQ(rc, 1); continue; }
            fx_stretch *st = &stv;
            fx_begin(st);
            fx_word_of(st, &p.p, 1, "");
            fx_end(st);
            fx_clear(&o);
            CHECK_EQ(clarus_pron_print_to(L, &st->s, 0, fx_put, &o), 0);
            char want[160];
            snprintf(want, sizeof want, "`[%s]", fd[2]);
            const char *got = o.z;
            if (strcmp(got, want) != 0) {
                /* a form without full stops or digits is printed with them: compare as read */
                size_t n = strlen(got);
                int ok = n > 3 && got[0] == '`' && got[1] == '[' && got[n - 1] == ']';
                char inner[160];
                if (ok) { memcpy(inner, got + 2, n - 3); inner[n - 3] = 0; }
                ok = ok && fx_scan(L, CLARUS_PRON_REPORT, inner, &q) == 1;

                if (ok) {
                    fx_show(L, &q.p, &o2);
                    fx_show(L, &p.p, &o3);
                    if (strcmp(o2.z, o3.z) != 0) ok = 0;
                }
                if (!ok) fprintf(stderr, "%s:%d: %s \"%s\" printed as %s\n", path, no, fd[1], fd[2], got);
                CHECK(ok);
            }
            if (strcmp(fd[3], "typed") == 0) {
                int rc2 = fx_scan(L, CLARUS_PRON_TYPED, fd[2], &p);
                if (rc2 != 1) fprintf(stderr, "%s:%d: %s \"%s\" not accepted as typed\n", path, no, fd[1], fd[2]);
                CHECK_EQ(rc2, 1);
            }
            cases++;
        }
    }
    fclose(fp);
    return cases;
}

int main(void)
{
    const clarus_notation *n = clarus_notation_find("enus");
    CHECK(n != NULL);
    clarus_notation_facts(n, &enus_inv.facts);
    CHECK_EQ(clarus_tsv_load(&enus_inv, "lang/enus/data"), 0);
    if (enus_inv.err[0]) fprintf(stderr, "%s\n", enus_inv.err);
    clarus_tsv_view(&enus_inv, &enus_L);

    int a = run("tests/vectors/pron/notations.tsv");
    int b = run("tests/vectors/pron/notations-own.tsv");
    printf("%d cases that name a rule, %d recorded as our own\n", a, b);
    CHECK(a > 200);
    return clarus_test_end();
}
