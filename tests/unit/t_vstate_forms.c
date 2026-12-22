/*
 * tests/unit/t_vstate_forms.c -- voice state (model/vstate.h): starting defaults, the eight
 * in-text presets, working internal values (roughness, pitch, speed, volume), every form of voice
 * annotation, and scaled-rational later-lineage mode (constructed in memory via CLARUS_LF_LATER_LINEAGE).
 */
#include <math.h>
#include <stdlib.h>

#include "test.h"
#include "lang/lang.h"
#include "model/vstate.h"
#include "units/units.h"

static clarus_langdata en, fi;
static clarus_pk_lang fi_facts;
static clarus_pk_presets fi_presets;

static clarus_ctl mk(int kind, int form, int value)
{
    clarus_ctl c;
    memset(&c, 0, sizeof c);
    c.kind = (uint16_t)kind;
    c.form = (uint16_t)form;
    c.value = value;
    return c;
}

static int app(const clarus_langdata *L, clarus_voice_state *s, int kind, int form, int value)
{
    clarus_ctl c = mk(kind, form, value);
    return clarus_vstate_apply(L, s, &c);
}

/* a fresh US English voice after an in-text preset, so that it is the language's preset in force */
static void voice(clarus_voice_state *s, int preset)
{
    CHECK_EQ(clarus_vstate_init(&en, 11025, s), 0);
    CHECK(app(&en, s, CLARUS_C_VOICE_PRESET, 0, preset) >= 0);
}

static int baseline(clarus_voice_state *s, int kind, int form, int value)
{
    CHECK(app(&en, s, kind, form, value) >= 0);
    return s->v[CLARUS_VP_PITCH];
}

int main(void)
{
    const clarus_lang *lang = clarus_lang_find(0x00010000);
    clarus_voice_state s;
    static const int intext[8][8] = {
        { 0, 50, 65, 30, 0, 0, 50, 92 }, { 1, 50, 81, 30, 0, 50, 50, 100 }, { 1, 22, 93, 35, 0, 0, 50, 90 },
        { 0, 86, 56, 47, 0, 0, 50, 93 }, { 0, 50, 69, 34, 0, 0, 70, 92 }, { 1, 56, 89, 35, 0, 40, 70, 95 },
        { 1, 45, 68, 30, 3, 40, 50, 90 }, { 0, 30, 61, 44, 18, 20, 50, 90 } };

    CHECK(lang != NULL);
    if (lang == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_langdata_open(&en, lang->pack, *lang->pack_size, NULL, NULL), 0);
    CHECK_EQ(clarus_vstate_ready(&en), 0);

    /* defaults for a fresh instance and the eight in-text presets */
    CHECK_EQ(clarus_vstate_init(&en, 11025, &s), 0);
    for (int i = 0; i < 8; i++)
        CHECK_EQ(s.v[i], intext[0][i]);
    CHECK_EQ(s.preset, 1);
    CHECK_EQ(s.rate_hz, 11025);
    CHECK_EQ(s.fresh, 0);
    CHECK_EQ(clarus_vstate_init(&en, 44100, &s), 0);
    CHECK_EQ(s.rate_hz, 11025);
    for (int n = 1; n <= 8; n++) {
        clarus_voice_state t;
        voice(&t, n);
        for (int i = 0; i < 8; i++)
            CHECK_EQ(t.v[i], intext[n - 1][i]);
        CHECK_EQ(t.preset, n);
        for (int i = 0; i < 8; i++)
            CHECK_EQ(t.base[i], intext[n - 1][i]);
    }
    {   /* a preset that repeats what is in force is not a change; a different one is */
        clarus_voice_state t;
        voice(&t, 1);
        CHECK_EQ(app(&en, &t, CLARUS_C_VOICE_PRESET, 0, 1), 0);
        CHECK_EQ(app(&en, &t, CLARUS_C_VOICE_PRESET, 0, 2), 1);
        CHECK_EQ(app(&en, &t, CLARUS_C_VOICE_PRESET, 0, 9), CLARUS_E_ARG);
        CHECK_EQ(app(&en, &t, CLARUS_C_PAUSE, 0, 5), CLARUS_E_ARG);
    }

    /* plain numbers: clamped at the top, and a repeat reports no change */
    voice(&s, 1);
    CHECK_EQ(app(&en, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 50), 0);
    CHECK_EQ(app(&en, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 300), 1);
    CHECK_EQ(s.v[CLARUS_VP_SPEED], 250);
    CHECK_EQ(s.work[CLARUS_VW_SPEED], 2);
    CHECK_EQ(app(&en, &s, CLARUS_C_PITCH, CLARUS_F_ABS, 300), 1);
    CHECK_EQ(s.v[CLARUS_VP_PITCH], 100);
    CHECK_EQ(s.work[CLARUS_VW_PITCH], 4221);
    CHECK_EQ(app(&en, &s, CLARUS_C_GENDER, CLARUS_F_ABS, 1), 1);
    CHECK_EQ(app(&en, &s, CLARUS_C_RATE, 0, 8000), 1);
    CHECK_EQ(s.rate_hz, 8000);
    CHECK_EQ(app(&en, &s, CLARUS_C_RATE, 0, 8000), 0);
    /* real-world units: 200 wpm is engine speed 58, 118 Hz maps to baseline 65 */
    CHECK(app(&en, &s, CLARUS_C_SPEED, CLARUS_F_REAL, 200) >= 0);
    CHECK_EQ(s.v[CLARUS_VP_SPEED], 58);
    CHECK(app(&en, &s, CLARUS_C_PITCH, CLARUS_F_REAL, 118) >= 0);
    CHECK_EQ(s.v[CLARUS_VP_PITCH], 65);
    CHECK(app(&en, &s, CLARUS_C_VOLUME, CLARUS_F_REAL, 65535) >= 0);
    CHECK_EQ(s.v[CLARUS_VP_VOLUME], 100);

    /* internal working values: roughness, reference pitch, speed, volume */
    for (int r = 0; r <= 100; r++) {
        voice(&s, 1);
        app(&en, &s, CLARUS_C_ROUGH, CLARUS_F_ABS, r);
        CHECK_EQ(s.work[CLARUS_VW_ROUGH], (int)floor(0.4 * r + 1e-9));
    }
    {
        static const int pit[][2] = { { 0, 400 }, { 50, 786 }, { 65, 1189 }, { 81, 2038 }, { 100, 4221 } };
        for (size_t i = 0; i < CLARUS_COUNT(pit); i++) {
            voice(&s, 1);
            app(&en, &s, CLARUS_C_PITCH, CLARUS_F_ABS, pit[i][0]);
            CHECK_EQ(s.work[CLARUS_VW_PITCH], pit[i][1]);
        }
        for (int b = 0; b <= 100; b++) {
            voice(&s, 1);
            app(&en, &s, CLARUS_C_PITCH, CLARUS_F_ABS, b);
            CHECK_EQ(s.work[CLARUS_VW_PITCH], (int)floor(351.1128 + 48.8990 * pow(2.0, 0.063064 * b) + 0.5));
        }
    }
    for (int v = 0; v <= 100; v++) {
        voice(&s, 1);
        app(&en, &s, CLARUS_C_VOLUME, CLARUS_F_ABS, v);
        if (v == 0) {
            CHECK_EQ(s.work[CLARUS_VW_GAIN], 100);
            CHECK_EQ(s.work[CLARUS_VW_VOLUME], 0);
        } else if (v <= 80) {
            CHECK_EQ(s.work[CLARUS_VW_GAIN], (int)floor(1.25 * v));
            CHECK_EQ(s.work[CLARUS_VW_VOLUME], 100);
        } else {
            CHECK_EQ(s.work[CLARUS_VW_GAIN], 100);
            CHECK_EQ(s.work[CLARUS_VW_VOLUME], (int)floor(100 + 8.5 * (v - 80)));
        }
    }
    voice(&s, 1);
    app(&en, &s, CLARUS_C_VOLUME, CLARUS_F_ABS, 100);
    CHECK_EQ(s.work[CLARUS_VW_VOLUME], 270);
    app(&en, &s, CLARUS_C_VOLUME, CLARUS_F_ABS, 62);
    CHECK_EQ(s.work[CLARUS_VW_GAIN], 77);
    for (int sp = 0; sp <= 250; sp++) {
        voice(&s, 1);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_ABS, sp);
        CHECK_EQ(s.work[CLARUS_VW_SPEED], clarus_units_speed_pct(sp));
    }
    voice(&s, 1);
    CHECK_EQ(s.work[CLARUS_VW_SPEED], 100);
    CHECK_EQ(s.work[CLARUS_VW_GENDER], 0);
    CHECK_EQ(s.work[CLARUS_VW_HEAD], 50);
    CHECK_EQ(s.work[CLARUS_VW_RANGE], 30);
    CHECK_EQ(s.work[CLARUS_VW_BREATH], 0);

    /* 07 2.6, names: the pitch names are positions from the preset's baseline */
    {
        static const int xlo[8] = { 48, 67, 80, 35, 53, 76, 51, 42 };
        static const int hi[8]  = { 75, 90, 100, 67, 79, 98, 78, 72 };
        for (int n = 1; n <= 8; n++) {
            voice(&s, n);
            CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_XLO), xlo[n - 1]);
            voice(&s, n);
            CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_HI), hi[n - 1]);
            voice(&s, n);
            app(&en, &s, CLARUS_C_PITCH, CLARUS_F_ABS, 40);
            CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_MED), intext[n - 1][2]);
        }
        voice(&s, 1);
        CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_LO), 53);
        voice(&s, 1);
        CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_XHI), 79);
        voice(&s, 2);
        CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_XLO), 67);
        CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_XHI), 93);   /* ignores the current value */
        voice(&s, 1);
        app(&en, &s, CLARUS_C_PITCH, CLARUS_F_ABS, 80);
        CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_XLO), 48);
        CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_NAMED, CLARUS_NM_XHI), 79);
    }
    /* fluctuation and speed names: the others are fixed numbers, med is the preset's */
    {
        static const int fl[5] = { 10, 20, 30, 60, 90 }, spd[5] = { 0, 20, 50, 70, 100 };
        for (int k = 0; k < 5; k++) {
            voice(&s, 1);
            app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_ABS, 50);
            app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_NAMED, k);
            CHECK_EQ(s.v[CLARUS_VP_FLUCT], fl[k]);
            app(&en, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 80);
            app(&en, &s, CLARUS_C_SPEED, CLARUS_F_NAMED, k);
            CHECK_EQ(s.v[CLARUS_VP_SPEED], spd[k]);
        }
        voice(&s, 4);
        app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_NAMED, CLARUS_NM_MED);
        CHECK_EQ(s.v[CLARUS_VP_FLUCT], 47);
        voice(&s, 5);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 80);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_NAMED, CLARUS_NM_MED);
        CHECK_EQ(s.v[CLARUS_VP_SPEED], 70);
    }
    /* hertz: 40 -> 8 ... 422 -> 100; below 40 gives 8 */
    {
        static const int hz[][2] = { { 40, 8 }, { 60, 37 }, { 80, 51 }, { 100, 59 }, { 120, 65 }, { 150, 72 },
                                     { 200, 80 }, { 250, 87 }, { 300, 91 }, { 400, 99 }, { 422, 100 }, { 5, 8 },
                                     { 42, 8 }, { 414, 100 }, { 5000, 100 } };
        for (size_t i = 0; i < CLARUS_COUNT(hz); i++) {
            voice(&s, 1);
            CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_HERTZ, hz[i][0]), hz[i][1]);
        }
        voice(&s, 3);                                           /* independent of the voice */
        CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_HERTZ, 120), 65);
    }
    /* hertz, signed: a change from the current baseline */
    {
        static const int rel[][4] = { { 65, 20, 74 }, { 65, -20, 50 }, { 80, 20, 85 }, { 80, -20, 74 },
                                      { 40, 20, 60 } };
        for (size_t i = 0; i < CLARUS_COUNT(rel); i++) {
            voice(&s, 1);
            app(&en, &s, CLARUS_C_PITCH, CLARUS_F_ABS, rel[i][0]);
            CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_HERTZ_REL, rel[i][1]), rel[i][2]);   /* exact: twice */
        }
    }
    /* percent and semitones on the baseline */
    {
        static const int pc[][3] = { { 65, 10, 71 }, { 65, 25, 78 }, { 65, 50, 88 }, { 65, 100, 100 },
                                     { 65, -10, 58 }, { 65, -25, 43 }, { 65, -50, 8 }, { 40, 10, 49 },
                                     { 40, -10, 27 }, { 80, 10, 86 }, { 80, -10, 74 } };
        static const int st[][3] = { { 65, -1, 58 }, { 65, -2, 54 }, { 65, -6, 35 }, { 65, -12, 8 },
                                     { 65, 1, 66 }, { 65, 2, 72 }, { 65, 6, 85 }, { 80, 1, 83 },
                                     { 80, -1, 75 }, { 80, -6, 58 }, { 40, 1, 42 }, { 40, -1, 28 },
                                     { 65, 11, 8 }, { 65, 12, 8 }, { 65, 13, 8 }, { 65, 24, 75 }, { 80, 6, 8 } };
        static const int ab[][2] = { { 40, 52 }, { 50, 72 }, { 60, 88 }, { 3, 8 }, { 0, 8 } };
        for (size_t i = 0; i < CLARUS_COUNT(pc); i++) {
            voice(&s, 1);
            app(&en, &s, CLARUS_C_PITCH, CLARUS_F_ABS, pc[i][0]);
            CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_PERCENT, pc[i][1]), pc[i][2]);       /* exact: twice */
        }
        for (size_t i = 0; i < CLARUS_COUNT(st); i++) {
            voice(&s, 1);
            app(&en, &s, CLARUS_C_PITCH, CLARUS_F_ABS, st[i][0]);
            CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_SEMITONE_REL, st[i][1]), st[i][2]);
        }
        for (size_t i = 0; i < CLARUS_COUNT(ab); i++) {
            voice(&s, 1);
            CHECK_EQ(baseline(&s, CLARUS_C_PITCH, CLARUS_F_SEMITONE, ab[i][0]), ab[i][1]);
        }
    }
    /* fluctuation: hertz in voice 1 and 4, percent of the preset's value */
    {
        static const int hz[][2] = { { 0, 29 }, { 5, 32 }, { 10, 35 }, { 20, 40 }, { 40, 51 }, { 80, 73 } };
        for (size_t i = 0; i < CLARUS_COUNT(hz); i++) {
            voice(&s, 1);
            app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_HERTZ, hz[i][0]);
            CHECK_EQ(s.v[CLARUS_VP_FLUCT], hz[i][1]);
            app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_ABS, 50);               /* not on the current value */
            app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_HERTZ, hz[i][0]);
            CHECK_EQ(s.v[CLARUS_VP_FLUCT], hz[i][1]);
        }
        voice(&s, 4);
        app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_HERTZ, 20);
        CHECK_EQ(s.v[CLARUS_VP_FLUCT], 59);
        voice(&s, 1);
        app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_PERCENT, 50);
        CHECK_EQ(s.v[CLARUS_VP_FLUCT], 80);
        app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_ABS, 50);
        app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_PERCENT, 50);
        CHECK_EQ(s.v[CLARUS_VP_FLUCT], 80);
        app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_PERCENT, 100);
        CHECK_EQ(s.v[CLARUS_VP_FLUCT], 100);
        app(&en, &s, CLARUS_C_FLUCT, CLARUS_F_PERCENT, -50);
        CHECK_EQ(s.v[CLARUS_VP_FLUCT], 0);
    }
    /* speed: percent of the preset's speed (to the hundredth), words a minute */
    {
        static const int pc[][2] = { { 10, 55 }, { 50, 75 }, { 100, 100 }, { -10, 45 }, { -50, 25 } };
        for (size_t i = 0; i < CLARUS_COUNT(pc); i++) {
            voice(&s, 1);
            app(&en, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 80);
            app(&en, &s, CLARUS_C_SPEED, CLARUS_F_PERCENT, pc[i][0]);
            CHECK_EQ(s.v[CLARUS_VP_SPEED], pc[i][1]);
            CHECK_EQ(s.work[CLARUS_VW_SPEED], clarus_units_speed_pct(pc[i][1]));
        }
        voice(&s, 1);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_PERCENT, 25);                /* 62.5: between two integers */
        CHECK_EQ(s.v[CLARUS_VP_SPEED], 62);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_PERCENT, -25);
        CHECK_EQ(s.v[CLARUS_VP_SPEED], 38);                             /* 37.5: the part cut is toward zero */
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_PERCENT, -3);                /* 48.5 */
        CHECK_EQ(s.v[CLARUS_VP_SPEED], 49);
        CHECK_EQ(s.work[CLARUS_VW_SPEED], 100);
        voice(&s, 5);                                                /* 67.9 and 51.5 of speed 70 and 50 */
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_PERCENT, -3);
        CHECK_EQ(s.v[CLARUS_VP_SPEED], 68);
        voice(&s, 1);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_PERCENT, 3);
        CHECK_EQ(s.v[CLARUS_VP_SPEED], 51);
        voice(&s, 5);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_PERCENT, 10);
        CHECK_EQ(s.v[CLARUS_VP_SPEED], 77);
    }
    {
        static const int wpm[][2] = { { 20, 56 }, { 50, 66 }, { 75, 74 }, { 100, 80 }, { 140, 90 },
                                      { 150, 95 }, { 176, 100 }, { 300, 100 } };
        for (size_t i = 0; i < CLARUS_COUNT(wpm); i++) {
            voice(&s, 1);
            app(&en, &s, CLARUS_C_SPEED, CLARUS_F_WPM, wpm[i][0]);
            CHECK(abs(s.v[CLARUS_VP_SPEED] - wpm[i][1]) <= 1);
        }
        voice(&s, 1);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_WPM, 0);
        CHECK_EQ(s.v[CLARUS_VP_SPEED], 50);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 80);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_WPM_REL, 10);
        CHECK(abs(s.v[CLARUS_VP_SPEED] - 53) <= 1);                     /* from the preset's, not the current */
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_WPM_REL, -10);
        CHECK(abs(s.v[CLARUS_VP_SPEED] - 45) <= 1);
        /* speeds below 71 wpm clamp to 71 (from speed 50, WPM offset -106) */
        voice(&s, 1);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_WPM_REL, -105);
        CHECK(s.v[CLARUS_VP_SPEED] < 71);
        app(&en, &s, CLARUS_C_SPEED, CLARUS_F_WPM_REL, -106);
        CHECK_EQ(s.v[CLARUS_VP_SPEED], 71);
    }

    /* a change of language keeps the eight numbers and the preset, replaces the base */
    voice(&s, 2);
    app(&en, &s, CLARUS_C_PITCH, CLARUS_F_ABS, 40);
    {
        clarus_voice_state t = s;
        CHECK_EQ(clarus_vstate_relang(&en, &t), 0);
        CHECK(memcmp(t.v, s.v, sizeof t.v) == 0);
        CHECK(memcmp(t.work, s.work, sizeof t.work) == 0);
        CHECK_EQ(t.preset, 2);
    }

    /* scaled-rational mode (CLARUS_LF_LATER_LINEAGE), constructed in memory */
    memset(&fi, 0, sizeof fi);
    memset(&fi_facts, 0, sizeof fi_facts);
    fi_facts.id = 0x00090000;
    fi_facts.flags = CLARUS_LF_LATER_LINEAGE;
    fi_presets = *en.presets;
    fi.inv.facts = &fi_facts;
    fi.presets = &fi_presets;
    CHECK_EQ(clarus_vstate_init(&fi, 11025, &s), 0);
    CHECK_EQ(s.fresh, 1);
    CHECK_EQ(s.frac, 1);
    CHECK_EQ(s.work[CLARUS_VW_VOLUME], 20200);                         /* volume 92 */
    /* initial state: default pitch is 1189.15 tenths rather than baseline 65's 1190.4891 until
       explicitly set; non-pitch settings preserve fresh=1 */
    CHECK_EQ(s.v[CLARUS_VP_PITCH], 65);
    CHECK_EQ(s.work[CLARUS_VW_PITCH], 11891500);
    {
        clarus_voice_state t = s;
        app(&fi, &t, CLARUS_C_SPEED, CLARUS_F_ABS, 80);
        app(&fi, &t, CLARUS_C_FLUCT, CLARUS_F_ABS, 50);
        app(&fi, &t, CLARUS_C_GENDER, CLARUS_F_ABS, 1);
        app(&fi, &t, CLARUS_C_VOLUME, CLARUS_F_ABS, 50);
        app(&fi, &t, CLARUS_C_RATE, CLARUS_F_ABS, 8000);
        CHECK_EQ(t.fresh, 1);
        CHECK_EQ(t.work[CLARUS_VW_PITCH], 11891500);
        app(&fi, &t, CLARUS_C_VOICE_PRESET, CLARUS_F_ABS, 1);          /* a preset states the pitch */
        CHECK_EQ(t.fresh, 0);
        CHECK_EQ(t.work[CLARUS_VW_PITCH] / 10000, 1190);
    }
    /* The later Mandarin voices start at 69. An explicit request for
       the same pitch must agree with the initial working pitch. */
    {
        clarus_voice_state t;
        fi_presets.fresh.v[CLARUS_VP_PITCH] = 69;
        CHECK_EQ(clarus_vstate_init(&fi, 11025, &t), 0);
        int32_t initial = t.work[CLARUS_VW_PITCH];
        CHECK(initial > s.work[CLARUS_VW_PITCH]);
        app(&fi, &t, CLARUS_C_PITCH, CLARUS_F_ABS, 69);
        CHECK_EQ(initial, t.work[CLARUS_VW_PITCH]);
        fi_presets.fresh.v[CLARUS_VP_PITCH] = 65;
    }
    /* stating the baseline, even as the 65 in force, ends it, and it does not come back */
    CHECK_EQ(app(&fi, &s, CLARUS_C_PITCH, CLARUS_F_ABS, 65), 1);
    CHECK_EQ(s.fresh, 0);
    CHECK_EQ(s.work[CLARUS_VW_PITCH] / 10000, 1190);
    app(&fi, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 50);
    CHECK_EQ(s.work[CLARUS_VW_PITCH] / 10000, 1190);
    {
        static const int fl[][2] = { { 0, 400 }, { 1, 402 }, { 64, 1154 }, { 100, 4230 } };
        for (size_t i = 0; i < CLARUS_COUNT(fl); i++) {
            app(&fi, &s, CLARUS_C_PITCH, CLARUS_F_ABS, fl[i][0]);
            CHECK_EQ(s.work[CLARUS_VW_PITCH] / 10000, fl[i][1]);
        }
    }
    app(&fi, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 49);
    CHECK_EQ(s.work[CLARUS_VW_SPEED], 104);
    app(&fi, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 50);
    CHECK_EQ(s.work[CLARUS_VW_SPEED], 100);
    app(&fi, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 76);
    CHECK_EQ(s.work[CLARUS_VW_SPEED], 60);
    app(&fi, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 77);
    CHECK_EQ(s.work[CLARUS_VW_SPEED], 60);
    app(&fi, &s, CLARUS_C_SPEED, CLARUS_F_ABS, 75);
    CHECK_EQ(s.work[CLARUS_VW_SPEED], clarus_units_pct_tab[62]);
    app(&fi, &s, CLARUS_C_VOLUME, CLARUS_F_ABS, 81);
    CHECK_EQ(s.work[CLARUS_VW_VOLUME], 10850);
    app(&fi, &s, CLARUS_C_VOLUME, CLARUS_F_ABS, 100);
    CHECK_EQ(s.work[CLARUS_VW_VOLUME], 27000);
    app(&fi, &s, CLARUS_C_VOLUME, CLARUS_F_ABS, 0);
    CHECK_EQ(s.work[CLARUS_VW_GAIN], 0);
    CHECK_EQ(s.work[CLARUS_VW_VOLUME], 10000);
    {   /* a change of language into the later lineage: the baseline's pitch, not the start's */
        clarus_voice_state t;
        voice(&t, 3);
        CHECK_EQ(clarus_vstate_relang(&fi, &t), 0);
        CHECK_EQ(t.fresh, 0);                                       /* relang clears fresh flag */
        CHECK_EQ(t.v[CLARUS_VP_PITCH], 93);
        CHECK_EQ(t.work[CLARUS_VW_PITCH] / 10000, (int)floor(351.1024 + 48.8976 * pow(2.0, 0.0631 * 93)));
    }
    return clarus_test_end();
}
