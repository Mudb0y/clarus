/*
 * tests/unit/t_fr_cases.c -- the cases of French (lang/frfr/cases, lang/frca/cases; format in
 * lang/enus/cases/README) through the runner of FRONT's t_front_cases.c.
 *
 * French has a report writer of its own (lang/fr/src/report.c: a liaison consonant is the last
 * syllable of its word in a report and the first of the next word's in the plan), so its language
 * operations are not the front end's and t_front_cases.c leaves it to its own tests. This test
 * includes that runner's functions and opens each French dialect twice without relying on the
 * ready hook for report-only cases.
 */
int front_cases_main(int argc, char **argv);
#define main front_cases_main
#include "t_front_cases.c"
#undef main

int main(void)
{
    static fx f;

    for (int i = 0; i < clarus_lang_count(); i++) {
        const clarus_lang *lg = clarus_lang_at(i);
        char dir[128];
        stats st = { 0, 0, 0 };
        clarus_lang_env env;
        DIR *probe;

        if ((lg->id >> 16) != 3u)
            continue;
        snprintf(dir, sizeof dir, "lang/%s/cases", lg->tag);
        if ((probe = opendir(dir)) == NULL)
            continue;
        closedir(probe);
        CHECK_EQ(clarus_langdata_open(&f.L, lg->pack, *lg->pack_size, NULL, NULL), 0);
        f.lang = *lg;
        memset(&env, 0, sizeof env);
        env.ctx = &f;
        env.dict = fx_dict;
        env.cancelled = fx_never;
        CHECK_EQ(clarus_front_open_any(&f.lang, &f.L, &env, &f.st), 0);
        CHECK_EQ(clarus_front_open_any(&f.lang, &f.L, &env, &f.st_ready), 0);
        CHECK_EQ(clarus_input_create(&f.in), 0);
        CHECK_EQ(clarus_arena_create(&f.arena, 1 << 16, 1 << 26), 0);
        run_dir(&f, dir, &st);
        printf("%s: %d cases, %d pending, %d failed\n", lg->tag, st.run, st.pending, st.failed);
        CHECK(st.run > 0);
        f.lang.ops->close(f.st_ready);
        f.lang.ops->close(f.st);
        clarus_input_destroy(f.in);
        clarus_arena_destroy(f.arena);
        memset(&f, 0, sizeof f);
    }
    return clarus_test_end();
}
