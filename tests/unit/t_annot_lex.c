/*
 * tests/unit/t_annot_lex.c -- the annotation lexer (text/annot.h): every form accepted and
 * refused, with real-world units on and off, the two backquotes, the stricter annotations, a
 * pronunciation's payload being its text, the scan that keeps the getters in step and stops
 * at a change of language, and the lengths counted for clarus_annot_resend.
 */
#include "test.h"
#include "lang/lang.h"
#include "text/annot.h"
#include "text/pron.h"

static clarus_langdata en;
static clarus_arena *arena;
static bool real;

/* Lexes the annotation at the start of s (a backquote); returns its length, and fills *c. */
static int lex(const char *s, clarus_ctl *c)
{
    clarus_annot_env env = { &en, real };
    size_t n = strlen(s);

    memset(c, 0x5a, sizeof *c);
    return clarus_annot_lex(&env, (const uint8_t *)s, (const uint8_t *)s + n, true, c, arena);
}

/* A form that is accepted whole: its length is the string's, and the item is as given. */
static void acc(const char *s, int kind, int form, int value)
{
    clarus_ctl c;
    int n = lex(s, &c);

    clarus_test_checks++;
    if (n != (int)strlen(s) || c.kind != kind || c.form != form || c.value != value ||
        c.src_len != (uint32_t)n || c.route != CLARUS_RT_TEXT) {
        clarus_test_failures++;
        fprintf(stderr, "%s:%d: `%s` gave length %d kind %d form %d value %d src_len %u (want %d: %d %d %d)\n",
                __FILE__, __LINE__, s, n, c.kind, c.form, c.value, c.src_len, (int)strlen(s), kind, form, value);
    }
}

static void refused(const char *s)
{
    clarus_ctl c;
    int n = lex(s, &c);

    clarus_test_checks++;
    if (n != 0) {
        clarus_test_failures++;
        fprintf(stderr, "%s:%d: `%s` should not be an annotation but gave length %d\n", __FILE__, __LINE__, s, n);
    }
}

/* Accepted, but only the first `len` bytes belong to it (the rest is text that follows). */
static void prefix(const char *s, int len, int kind, int form, int value)
{
    clarus_ctl c;
    int n = lex(s, &c);

    CHECK_EQ(n, len);
    CHECK_EQ(c.kind, kind);
    CHECK_EQ(c.form, form);
    CHECK_EQ(c.value, value);
}

typedef struct seen { int n; int kind[16]; int value[16]; } seen;

static void note(void *ctx, const clarus_ctl *c)
{
    seen *s = ctx;

    if (s->n < 16) {
        s->kind[s->n] = c->kind;
        s->value[s->n] = c->value;
        s->n++;
    }
}

int main(void)
{
    const clarus_lang *lang = clarus_lang_find(0x00010000);
    clarus_ctl c;

    CHECK(lang != NULL);
    if (lang == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_langdata_open(&en, lang->pack, *lang->pack_size, NULL, NULL), 0);
    CHECK_EQ(clarus_arena_create(&arena, 1 << 16, 1 << 24), 0);

    /* 2.1 and 2.3 to 2.5: emphasis, pause, voices */
    prefix("`1 yes", 2, CLARUS_C_EMPHASIS, 0, 1);
    prefix("`00 yes", 3, CLARUS_C_EMPHASIS, 0, -1);
    prefix("`0\tyes", 2, CLARUS_C_EMPHASIS, 0, 0);
    prefix("`4 x", 2, CLARUS_C_EMPHASIS, 0, 4);
    prefix("`7 x", 2, CLARUS_C_NOP, 0, 0);
    refused("`4yes");   refused("`4.");  refused("`1");  refused("`10 x");  refused("`01 x");  refused("`000 x");
    acc("`p100", CLARUS_C_PAUSE, 0, 100);
    prefix("`p100three", 5, CLARUS_C_PAUSE, 0, 100);
    acc("`p0", CLARUS_C_NOP, 0, 0);
    acc("`p70000", CLARUS_C_PAUSE, 0, 70000);
    refused("`p");  refused("`p-5");  refused("`q");
    acc("`v1", CLARUS_C_VOICE_PRESET, 0, 1);
    acc("`v8", CLARUS_C_VOICE_PRESET, 0, 8);
    acc("`v9", CLARUS_C_NOP, 0, 0);
    refused("`v0");  refused("`v10");  refused("`v");  refused("`vz5");

    /* 2.6: plain numbers, clamped at the top; gender 0 or 1 */
    acc("`vs20", CLARUS_C_SPEED, CLARUS_F_ABS, 20);
    acc("`vs300", CLARUS_C_SPEED, CLARUS_F_ABS, 250);
    acc("`vb300", CLARUS_C_PITCH, CLARUS_F_ABS, 100);
    acc("`vs+10", CLARUS_C_SPEED, CLARUS_F_ABS, 10);
    acc("`vv0", CLARUS_C_VOLUME, CLARUS_F_ABS, 0);
    acc("`vh60", CLARUS_C_HEAD, CLARUS_F_ABS, 60);
    acc("`vr20", CLARUS_C_ROUGH, CLARUS_F_ABS, 20);
    acc("`vy99", CLARUS_C_BREATH, CLARUS_F_ABS, 99);
    acc("`vf100", CLARUS_C_FLUCT, CLARUS_F_ABS, 100);
    acc("`vg1", CLARUS_C_GENDER, CLARUS_F_ABS, 1);
    refused("`vg2");  refused("`vs-1");  refused("`vs");  refused("`VS20");  refused("`vq1");
    refused("`vvlo");  refused("`vhhi");  refused("`vv%+25");  refused("`vrmed");
    prefix("`vs70Mama", 5, CLARUS_C_SPEED, CLARUS_F_ABS, 70);
    prefix("`vs30`vv40", 5, CLARUS_C_SPEED, CLARUS_F_ABS, 30);
    prefix("`vs30 x", 5, CLARUS_C_SPEED, CLARUS_F_ABS, 30);
    /* names */
    acc("`vbxlo", CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_XLO);
    acc("`vblo", CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_LO);
    acc("`vbmed", CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_MED);
    acc("`vbhi", CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_HI);
    acc("`vbxhi", CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_XHI);
    acc("`vfxhi", CLARUS_C_FLUCT, CLARUS_F_NAMED, CLARUS_NM_XHI);
    acc("`vsxslow", CLARUS_C_SPEED, CLARUS_F_NAMED, 0);
    acc("`vsslow", CLARUS_C_SPEED, CLARUS_F_NAMED, 1);
    acc("`vsmed", CLARUS_C_SPEED, CLARUS_F_NAMED, 2);
    acc("`vsfast", CLARUS_C_SPEED, CLARUS_F_NAMED, 3);
    acc("`vsxfast", CLARUS_C_SPEED, CLARUS_F_NAMED, 4);
    refused("`vshi");  refused("`vbslow");
    /* hertz, percent, semitones, words a minute */
    acc("`vbhz120", CLARUS_C_PITCH, CLARUS_F_HERTZ, 120);
    acc("`vbhz+20", CLARUS_C_PITCH, CLARUS_F_HERTZ_REL, 20);
    acc("`vbhz-20", CLARUS_C_PITCH, CLARUS_F_HERTZ_REL, -20);
    acc("`vfhz20", CLARUS_C_FLUCT, CLARUS_F_HERTZ, 20);
    acc("`vs%+10", CLARUS_C_SPEED, CLARUS_F_PERCENT, 10);
    acc("`vs%-50", CLARUS_C_SPEED, CLARUS_F_PERCENT, -50);
    acc("`vs%25", CLARUS_C_SPEED, CLARUS_F_PERCENT, 25);
    acc("`vf%+50", CLARUS_C_FLUCT, CLARUS_F_PERCENT, 50);
    acc("`vb%-10", CLARUS_C_PITCH, CLARUS_F_PERCENT, -10);
    acc("`vbst+6", CLARUS_C_PITCH, CLARUS_F_SEMITONE_REL, 6);
    acc("`vbst-1", CLARUS_C_PITCH, CLARUS_F_SEMITONE_REL, -1);
    acc("`vbst40", CLARUS_C_PITCH, CLARUS_F_SEMITONE, 40);
    acc("`vfst+3", CLARUS_C_FLUCT, CLARUS_F_SEMITONE_REL, 3);
    acc("`vswpm100", CLARUS_C_SPEED, CLARUS_F_WPM, 100);
    acc("`vswpm+10", CLARUS_C_SPEED, CLARUS_F_WPM_REL, 10);
    acc("`vswpm-10", CLARUS_C_SPEED, CLARUS_F_WPM_REL, -10);
    refused("`vbhz");  refused("`vbhz+");  refused("`vs%");  refused("`vswpm");  refused("`vsst5");
    refused("`vvhz5");
    prefix("`vswpm1x0", 7, CLARUS_C_SPEED, CLARUS_F_WPM, 1);          /* digits end where they end */
    /* real-world units: a plain number of speed, pitch and volume is a real-world one */
    real = true;
    acc("`vs200", CLARUS_C_SPEED, CLARUS_F_REAL, 200);
    acc("`vs3000", CLARUS_C_SPEED, CLARUS_F_REAL, 1297);
    acc("`vb120", CLARUS_C_PITCH, CLARUS_F_REAL, 120);
    acc("`vv65535", CLARUS_C_VOLUME, CLARUS_F_REAL, 65535);
    acc("`vh60", CLARUS_C_HEAD, CLARUS_F_ABS, 60);
    acc("`vg1", CLARUS_C_GENDER, CLARUS_F_ABS, 1);
    acc("`vbhi", CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_HI);
    real = false;
    acc("`vs200", CLARUS_C_SPEED, CLARUS_F_ABS, 200);

    /* 2.7: text mode, number mode, dictionary, phrase prediction */
    acc("`ts0", CLARUS_C_TEXT_MODE, 0, 0);
    acc("`ts3", CLARUS_C_TEXT_MODE, 0, 3);
    acc("`ty0", CLARUS_C_NUMBER_MODE, 0, 0);
    acc("`ty1", CLARUS_C_NUMBER_MODE, 0, 1);
    acc("`da1", CLARUS_C_ABBREV, 0, 1);
    acc("`pp1", CLARUS_C_PHRASE_PRED, 0, 1);
    acc("`pp0", CLARUS_C_PHRASE_PRED, 0, 0);
    refused("`ts4");  refused("`ty2");  refused("`da2");  refused("`pp2");  refused("`ts");  refused("`pp");
    /* 2.8: marks */
    {
        const char *s = "`ui\"a b\"";
        CHECK_EQ(lex(s, &c), 7 + 1);
        CHECK_EQ(c.kind, CLARUS_C_MARK_STRING);
        CHECK_EQ(c.len, 3);
        CHECK(memcmp(c.ptr, "a b", 3) == 0);
        CHECK_EQ(lex("`ui\"\"", &c), 5);
        CHECK_EQ(c.len, 0);
        CHECK_EQ(lex("`aud\"snd\"x", &c), 9);
        CHECK_EQ(c.kind, CLARUS_C_MARK_AUDIO);
        CHECK(memcmp(c.ptr, "snd", 3) == 0);
        refused("`ui\"abc");  refused("`ui");  refused("`ui5");  refused("`aud");  refused("`aud\"x");
    }
    /* 2.10 and 2.11 */
    acc("`%", CLARUS_C_PHRASE_TONE, 0, 1);
    acc("`%%", CLARUS_C_PHRASE_TONE, 0, 2);
    acc("`%%%", CLARUS_C_PHRASE_TONE, 0, 3);
    acc("`/", CLARUS_C_PHRASE_TONE, 0, 4);
    refused("`%%%%");
    prefix("`ah x", 3, CLARUS_C_ACCENT_SHAPE, 0, 'h');
    prefix("`aL x", 3, CLARUS_C_ACCENT_SHAPE, 0, 'l');
    prefix("`as\tx", 3, CLARUS_C_ACCENT_SHAPE, 0, 's');
    prefix("`ar x", 3, CLARUS_C_ACCENT_SHAPE, 0, 'r');
    prefix("`af x", 3, CLARUS_C_ACCENT_SHAPE, 0, 'f');
    prefix("`ad x", 3, CLARUS_C_ACCENT_SHAPE, 0, 'd');
    refused("`ah");  refused("`ahx");  refused("`ax x");  refused("`ahh x");
    /* 2.12: the bracketed readers */
    {
        static const struct { const char *s; int kind; } R[] = {
            { "`ord[21]", CLARUS_SA_ORD }, { "`card[1999]", CLARUS_SA_CARD }, { "`tel[(914) 555-1234]", CLARUS_SA_TEL },
            { "`telpunc[555-1234]", CLARUS_SA_TELPUNC }, { "`cur[$5.50]", CLARUS_SA_CUR }, { "`bool[true]", CLARUS_SA_BOOL },
            { "`datemdy[3/4/1999]", CLARUS_SA_DATE_MDY }, { "`datedmy[3/4/1999]", CLARUS_SA_DATE_DMY },
            { "`dateymd[1999/3/4]", CLARUS_SA_DATE_YMD }, { "`dateydm[1999/3/4]", CLARUS_SA_DATE_YDM },
            { "`datemy[3/1999]", CLARUS_SA_DATE_MY }, { "`dateym[3/1999]", CLARUS_SA_DATE_YM },
            { "`datemd[3/4]", CLARUS_SA_DATE_MD }, { "`datedm[3/4]", CLARUS_SA_DATE_DM }, { "`dated[3]", CLARUS_SA_DATE_D },
            { "`datem[3]", CLARUS_SA_DATE_M }, { "`datey[1999]", CLARUS_SA_DATE_Y }, { "`time[3:45]", CLARUS_SA_TIME },
            { "`timehms24[15:45:10]", CLARUS_SA_TIME } };
        for (int kind = 0; kind <= CLARUS_SA_TIME; kind++)
            CHECK(memchr(clarus_sayas_name[kind], 0, sizeof clarus_sayas_name[kind]) != NULL);
        for (size_t i = 0; i < CLARUS_COUNT(R); i++) {
            int n = lex(R[i].s, &c);
            const char *open = strchr(R[i].s, '[');
            clarus_date_fields f = clarus_date_order(R[i].kind);

            CHECK_EQ(n, (int)strlen(R[i].s));
            CHECK_EQ(c.kind, CLARUS_C_SAYAS);
            CHECK_EQ(c.value, R[i].kind);
            CHECK_EQ(c.len, strlen(open) - 2);
            CHECK(memcmp(c.ptr, open + 1, c.len) == 0);
            if (strncmp(R[i].s, "`date", 5) == 0) {
                const char *order = R[i].s + 5;

                CHECK_EQ(f.count, open - order);
                for (int j = 0; j < f.count; j++)
                    CHECK_EQ(order[j] == 'd' ? f.day : order[j] == 'm' ? f.month : f.year, j);
            } else {
                CHECK_EQ(f.count, 0);
            }
        }
        CHECK_EQ(clarus_date_order(-1).count, 0);
        CHECK_EQ(clarus_date_order(CLARUS_SA_TIME + 1).count, 0);
        CHECK_EQ(lex("`ord[5], x", &c), 7);
        refused("`ord[]");  refused("`ord[5");  refused("`ord");  refused("`ordx[5]");
        prefix("`ord [5]", 4, CLARUS_C_NOP, 0, 0);     /* the keyword is swallowed without a sound */
        prefix("`ord\t[5]", 4, CLARUS_C_NOP, 0, 0);
    }
    /* 2.9: a pronunciation: at the start of a word, followed by what 07 says, its payload its text */
    {
        clarus_annot_env env = { &en, false };
        const char *t = "`[hElo] x";
        int n = clarus_annot_lex(&env, (const uint8_t *)t, (const uint8_t *)t + strlen(t), true, &c, arena);
        clarus_pron pr;
        int ok = clarus_pron_parse(&en, (const uint8_t *)"hElo", 4, &pr, arena);

        if (ok == CLARUS_E_NOSYS)
            ok = 1;
        CHECK_EQ(n > 0, ok > 0);
        if (n > 0) {
            CHECK_EQ(n, 7);
            CHECK_EQ(c.kind, CLARUS_C_PRON);
            CHECK_EQ(c.len, 4);
            CHECK(memcmp(c.ptr, "hElo", 4) == 0);
            CHECK_EQ(c.src_len, 7);
            CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)"`[hElo]", (const uint8_t *)"`[hElo]" + 7, true, &c, arena), 7);
            CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)"`[hElo].", (const uint8_t *)"`[hElo]." + 8, true, &c, arena), 7);
            CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)"`[hElo]'s", (const uint8_t *)"`[hElo]'s" + 9, true, &c, arena), 7);
            CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)"`[hElo])", (const uint8_t *)"`[hElo])" + 8, true, &c, arena), 7);
        }
        /* never in the middle of a word, never with a letter tight after the bracket, never unclosed */
        CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)t, (const uint8_t *)t + strlen(t), false, &c, arena), 0);
        CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)"`[hElo]x", (const uint8_t *)"`[hElo]x" + 8, true, &c, arena), 0);
        CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)"`[hElo", (const uint8_t *)"`[hElo" + 6, true, &c, arena), 0);
        CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)"`[hElo]`p5", (const uint8_t *)"`[hElo]`p5" + 10, true, &c, arena), 0);
    }
    /* 2.9 as measured: what is read when a pronunciation does not stand at the start of a word is
       held in t_front_unit (it needs a language with phonemes). A pronunciation after a backquote
       is not read: two backquotes are nothing and the bracket after them is text. */
    {
        clarus_annot_env env = { &en, false };
        {
            const char *t = "``[.1kat] x";                    /* two backquotes, then text */
            CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)t, (const uint8_t *)t + strlen(t), true, &c, arena), 2);
            CHECK_EQ(c.kind, CLARUS_C_NOP);
        }
    }
    /* 2.1: two backquotes say nothing; one before an annotation is itself read aloud */
    acc("``", CLARUS_C_NOP, 0, 0);
    prefix("`` double", 2, CLARUS_C_NOP, 0, 0);
    refused("``vs20");
    refused("`");
    {
        clarus_ctl d;
        clarus_annot_env env = { &en, false };
        const char *t = "``vs20";
        CHECK_EQ(clarus_annot_lex(&env, (const uint8_t *)t + 1, (const uint8_t *)t + 6, false, &d, arena), 5);
        CHECK_EQ(d.kind, CLARUS_C_SPEED);
    }
    /* legacy formatting annotations are consumed as no-ops; remaining annotations are read */
    acc("`esp0", CLARUS_C_NOP, 0, 0);
    acc("`esp1", CLARUS_C_NOP, 0, 0);
    acc("`espr0", CLARUS_C_NOP, 0, 0);
    acc("`esr0", CLARUS_C_NOP, 0, 0);
    acc("`esr1", CLARUS_C_NOP, 0, 0);
    acc("`einp1", CLARUS_C_NOP, 0, 0);
    acc("`epf10", CLARUS_C_NOP, 0, 0);
    acc("`gfa1", CLARUS_C_NOP, 0, 0);
    acc("`gfd0", CLARUS_C_NOP, 0, 0);
    acc("`fa1", CLARUS_C_NOP, 0, 0);
    acc("`fd2", CLARUS_C_NOP, 0, 0);
    refused("`esr2");  refused("`esp");  refused("`i5");  refused("`g5");
    /* the language form: a change for a language the build has, the code-set byte carried; for
       one it lacks, or numbers out of range, nothing changes and nothing is said (01 10.4) */
    acc("`l1", CLARUS_C_LANGUAGE, 0, 0x00010000);
    acc("`l1.0", CLARUS_C_LANGUAGE, 0, 0x00010000);
    acc("`l1.0.1", CLARUS_C_LANGUAGE, 0, 0x00010100);
    refused("`L1.0");  refused("`l");  refused("`l 1");
    acc("`l19", CLARUS_C_NOP, 0, 0);  acc("`l1.2", CLARUS_C_NOP, 0, 0);  acc("`l260.0", CLARUS_C_NOP, 0, 0);
    if (clarus_lang_find(0x00040000) == NULL)
        acc("`l4.0", CLARUS_C_NOP, 0, 0);

    /* the observer: well-formed annotations in order, stopping at a change of language */
    {
        clarus_annot_env env = { &en, false };
        seen s1 = { 0 };
        const char *t = "A `vs20 b `vb300 \\`p9 `ts2 `q ``";
        size_t k = clarus_annot_observe(&env, (const uint8_t *)t, strlen(t), note, &s1);

        CHECK_EQ(k, strlen(t));
        CHECK_EQ(s1.n, 4);                      /* the speed, the pitch, the text mode, the doubled quote;
                                                   not the escaped one */
        CHECK_EQ(s1.kind[0], CLARUS_C_SPEED);
        CHECK_EQ(s1.value[0], 20);
        CHECK_EQ(s1.kind[1], CLARUS_C_PITCH);
        CHECK_EQ(s1.value[1], 100);
        CHECK_EQ(s1.kind[2], CLARUS_C_TEXT_MODE);
        {
            seen s2 = { 0 };
            const char *u = "x `vs20 `l1.0 `vs30";
            size_t m = clarus_annot_observe(&env, (const uint8_t *)u, strlen(u), note, &s2);

            CHECK_EQ(s2.n, 2);
            CHECK_EQ(s2.kind[1], CLARUS_C_LANGUAGE);
            CHECK_EQ(m, (size_t)(strstr(u, " `vs30") - u));
            CHECK_EQ(clarus_annot_observe(&env, (const uint8_t *)"", 0, note, &s2), 0);
        }
    }

    /* the lengths counted for clarus_annot_resend */
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_VOLUME, CLARUS_F_ABS, 92), 5);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_VOLUME, CLARUS_F_ABS, 100), 6);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_VOLUME, CLARUS_F_ABS, 5), 4);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_GENDER, CLARUS_F_ABS, 1), 4);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_HEAD, CLARUS_F_ABS, 70), 5);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_VOICE_PRESET, CLARUS_F_ABS, 2), 3);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_NUMBER_MODE, CLARUS_F_ABS, 0), 4);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_ABBREV, CLARUS_F_ABS, 1), 4);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_PAUSE, CLARUS_F_ABS, 1), 3);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_MARK_INDEX, CLARUS_F_ABS, 123), 0);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_WIDEBAND, CLARUS_F_ABS, 1), 0);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_CLARITY, CLARUS_F_ABS, 1), 0);
    CHECK_EQ(clarus_annot_setting_len(CLARUS_C_RATE, CLARUS_F_ABS, 8000), 0);
    {
        clarus_resend st = { .preset = 1, .voice = { 0, 50, 65, 30, 0, 0, 50, 92 }, .rate_hz = 11025,
                          .number_mode = 1, .builtin_dict = 1, .pause_mode = 1 };
        clarus_ctl out[24];
        int n = clarus_annot_resend(&en, &st, out, 24);
        uint32_t tail;

        CHECK_EQ(n, 20);
        CHECK_EQ(clarus_annot_resend(&en, &st, out, 19), CLARUS_E_LIMIT);
        CHECK_EQ(out[11].kind, CLARUS_C_VOICE_PRESET);
        for (int i = 0; i < 8; i++)
            CHECK_EQ(out[12 + i].value, st.voice[i]);
        CHECK_EQ(out[12].kind, CLARUS_C_GENDER);                   /* gender first ... */
        CHECK_EQ(out[19].kind, CLARUS_C_VOLUME);                   /* ... volume last */
        for (int i = 0; i < n; i++) {
            CHECK_EQ(out[i].route, CLARUS_RT_INTERFACE);
            CHECK_EQ(out[i].form, CLARUS_F_ABS);
            CHECK_EQ(out[i].src_len, clarus_annot_setting_len(out[i].kind, CLARUS_F_ABS, out[i].value));
        }
        /* the first word of a new instance's first text stands six characters on: the volume's
           five and the space after it; the last closing setting restarts the count */
        tail = out[19].src_len + 1;
        CHECK_EQ(tail, 6);
        st.voice[7] = 100;
        CHECK_EQ(clarus_annot_resend(&en, &st, out, 24), 20);
        CHECK_EQ(out[19].src_len + 1, 7);
        /* a later-lineage language is sent nothing unasked */
        {
            clarus_langdata fi = en;
            clarus_pk_lang facts = *en.inv.facts;

            facts.flags |= CLARUS_LF_LATER_LINEAGE;
            fi.inv.facts = &facts;
            CHECK_EQ(clarus_annot_resend(&fi, &st, out, 24), 0);
        }
    }
    clarus_arena_destroy(arena);
    return clarus_test_end();
}
