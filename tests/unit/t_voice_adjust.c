/*
 * tests/unit/t_voice_adjust.c -- voice parameter adjustment rules: head size, female remap,
 * 8,000 Hz frequency caps, bandwidth rows, source-track idle values, and whisper noise. The
 * arithmetic uses the synthetic packs under tests/vectors/voice/packs, and checks against built
 * language voice models where available.
 */
#include "test.h"
#include "t_voice_common.h"

static clarus_langdata T, LT;

/* One point of a track at a value, adjusted under a voice; the value it comes back with. */
static int32_t adj(const clarus_langdata *L, int g, int H, int r, int y, int rate, int track, int32_t v)
{
    clarus_voice_state st = voice_of(g, H, 65, 30, r, y, 50, 92, rate);
    clarus_point p;

    memset(&p, 0, sizeof p);
    p.track = (uint8_t)track;
    p.v = v;
    p.seg = 1;
    CHECK_EQ(clarus_voice_adjust(L, &st, &p, 1, 1), 1);
    return p.v;
}

/* A segment of two points, a tilt of 0 and a voicing amplitude: what the tilt becomes. */
static int32_t tilt(const clarus_langdata *L, int g, int H, int y, int rate, int32_t av)
{
    clarus_voice_state st = voice_of(g, H, 65, 30, 0, y, 50, 92, rate);
    clarus_point p[3];

    memset(p, 0, sizeof p);
    p[0].track = CLARUS_T_TL; p[0].v = 0;  p[0].seg = 4;
    p[1].track = CLARUS_T_AV; p[1].v = av; p[1].seg = 4;
    p[2].track = CLARUS_T_AV; p[2].v = 50; p[2].seg = 9;       /* another segment's voicing is not this one's */
    CHECK_EQ(clarus_voice_adjust(L, &st, p, 3, 3), 3);
    return p[0].v;
}

static void head_size(void)
{
    /* 6.1: P_H = 125 - tdiv(H, 2): 125 at 0 and 1, 100 at 50 and 51, 75 at 100; F' = tdiv(F P_H, 100) */
    CHECK_EQ(adj(&T, 0, 0, 0, 0, 11025, CLARUS_T_F1, 1000), 1250);
    CHECK_EQ(adj(&T, 0, 1, 0, 0, 11025, CLARUS_T_F1, 1001), 1251);
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 11025, CLARUS_T_F2, 1777), 1777);
    CHECK_EQ(adj(&T, 0, 51, 0, 0, 11025, CLARUS_T_F2, 1777), 1777);
    CHECK_EQ(adj(&T, 0, 100, 0, 0, 11025, CLARUS_T_F3, 2500), 1875);
    CHECK_EQ(adj(&T, 0, 70, 0, 0, 11025, CLARUS_T_F1, 333), 333 * 90 / 100);
    /* the later lineage: 125 - ceil(H/2), skipped at 50, floored: 124 at 1, 100 at 49, 99 at 51 */
    CHECK_EQ(adj(&LT, 0, 1, 0, 0, 11025, CLARUS_T_F1, 1000), 1240);
    CHECK_EQ(adj(&LT, 0, 49, 0, 0, 11025, CLARUS_T_F1, 1000), 1000);
    CHECK_EQ(adj(&LT, 0, 51, 0, 0, 11025, CLARUS_T_F1, 1000), 990);
    CHECK_EQ(adj(&LT, 0, 50, 0, 0, 11025, CLARUS_T_F1, 1234), 1234);
    CHECK_EQ(adj(&LT, 0, 0, 0, 0, 11025, CLARUS_T_F2, 2300), 2875);       /* 2300 * 125 / 100 */
    /* nothing else moves with the head size of a male voice above 40 */
    CHECK_EQ(adj(&T, 0, 100, 0, 0, 11025, CLARUS_T_B3, 150), 150);
    CHECK_EQ(adj(&T, 0, 100, 0, 0, 11025, CLARUS_T_A2F, 44), 44);
}

static void female_and_caps(void)
{
    /* the toy remap: F1..F3 110 per cent (after head size); F4 120 per cent up to 3000, above it the
       female idle value 4200; F5 120 up to 4000, above it 4600 */
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_F1, 1000), 1100);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_F3, 2500), 2750);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_F4, 3000), 3600);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_F4, 3001), 4200);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_F5, 4000), 4800);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_F5, 4001), 4600);
    /* the order: head size first, then the remap (1000 at H = 100 is 750, then 825) */
    CHECK_EQ(adj(&T, 1, 100, 0, 0, 11025, CLARUS_T_F1, 1000), 825);
    /* a male F4 at the male idle value is idle, and the female voice's idle is 4200, which goes
       through head size and the remap like any target */
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_F4, 3600), 4200);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_F5, 3900), 4600);      /* the male idle F5, replaced by the female one */
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_F5, 3800), 4560);      /* a sound's own, at 120 per cent */
    CHECK_EQ(adj(&T, 1, 100, 0, 0, 11025, CLARUS_T_F4, 3600), 4200);     /* 4200 * 75 / 100 = 3150, above the edge */
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 11025, CLARUS_T_F4, 3600), 3600);      /* a male voice's idle is the default's */
    /* 6.3: at 8,000 Hz F3 is at most 3600 and F4 at most 3900, after the two steps before */
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 8000, CLARUS_T_F3, 3700), 3600);
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 8000, CLARUS_T_F3, 3500), 3500);
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 8000, CLARUS_T_F4, 4000), 3900);
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 8000, CLARUS_T_F4, 3800), 3800);
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 8000, CLARUS_T_F5, 4600), 4600);       /* F5 is not capped */
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 11025, CLARUS_T_F3, 3700), 3700);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 8000, CLARUS_T_F3, 3400), 3600);       /* 3400 * 110 / 100 = 3740, capped */
}

static void bandwidths(void)
{
    /* 7.2, the examples of the specification: a male idle B5 of 260 is 2080 at H <= 40, and an idle
       B4 of 330 is 495 at 8,000 Hz */
    CHECK_EQ(adj(&T, 0, 40, 0, 0, 11025, CLARUS_T_B5, 260), 2080);
    CHECK_EQ(adj(&T, 0, 41, 0, 0, 11025, CLARUS_T_B5, 260), 260);
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 8000, CLARUS_T_B4, 330), 495);
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 11025, CLARUS_T_B4, 330), 330);
    /* a female voice: B4 times 1.6 at H <= 40 (a sound's own value), and no multiple of B5 */
    CHECK_EQ(adj(&T, 1, 40, 0, 0, 11025, CLARUS_T_B4, 400), 640);
    CHECK_EQ(adj(&T, 1, 41, 0, 0, 11025, CLARUS_T_B4, 400), 400);
    CHECK_EQ(adj(&T, 1, 40, 0, 0, 11025, CLARUS_T_B5, 123), 123);
    /* 8,000 Hz female: B4 is 1000, B3 by head size */
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 8000, CLARUS_T_B4, 400), 1000);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 8000, CLARUS_T_B3, 200), 400);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 8000, CLARUS_T_B3, 300), 500);
    CHECK_EQ(adj(&T, 1, 35, 0, 0, 8000, CLARUS_T_B3, 200), 800);
    CHECK_EQ(adj(&T, 1, 35, 0, 0, 8000, CLARUS_T_B3, 300), 1000);
    CHECK_EQ(adj(&T, 1, 20, 0, 0, 8000, CLARUS_T_B3, 300), 2400);
    CHECK_EQ(adj(&T, 1, 20, 0, 0, 8000, CLARUS_T_B3, 500), 3000);
    CHECK_EQ(adj(&T, 1, 20, 0, 0, 11025, CLARUS_T_B3, 300), 300);
    /* B1 and B2 are touched by no row */
    CHECK_EQ(adj(&T, 0, 20, 0, 0, 8000, CLARUS_T_B2, 77), 77);
    CHECK_EQ(adj(&T, 1, 20, 0, 0, 8000, CLARUS_T_B1, 77), 77);
    /* the idle value of a class takes the place of the male one: the toy's B1 is 120 / 300 / 200 / 350 */
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 11025, CLARUS_T_B1, 120), 120);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_B1, 120), 300);
    CHECK_EQ(adj(&T, 1, 20, 0, 0, 11025, CLARUS_T_B1, 120), 200);        /* a small female voice */
    CHECK_EQ(adj(&T, 1, 50, 0, 100, 11025, CLARUS_T_B1, 120), 350);      /* a female whisper */
    CHECK_EQ(adj(&T, 1, 20, 0, 100, 11025, CLARUS_T_B1, 120), 200);      /* a small female voice keeps its own */
    CHECK_EQ(adj(&T, 0, 50, 0, 100, 11025, CLARUS_T_B1, 120), 120);      /* a male whisper keeps the male values */
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_B1, 121), 121);        /* a value of a sound's own is not idle */
    /* and then the rows: the small female idle B4 is 500 before the 1.6 that the rows make of it */
    CHECK_EQ(adj(&T, 1, 20, 0, 0, 11025, CLARUS_T_B4, 330), 800);
}

static void source(void)
{
    /* 8.1: the open quotient, male 56 + 43 tdiv(y, 100): 99 at y = 100; female 100, 85 or 70 by NF */
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 11025, CLARUS_T_OQ, 56), 56);
    CHECK_EQ(adj(&T, 0, 50, 0, 99, 11025, CLARUS_T_OQ, 56), 56);
    CHECK_EQ(adj(&T, 0, 50, 0, 100, 11025, CLARUS_T_OQ, 56), 99);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_OQ, 56), 100);
    CHECK_EQ(adj(&T, 1, 40, 0, 50, 11025, CLARUS_T_OQ, 56), 85);
    CHECK_EQ(adj(&T, 1, 50, 0, 50, 8000, CLARUS_T_OQ, 56), 85);
    CHECK_EQ(adj(&T, 1, 40, 0, 0, 8000, CLARUS_T_OQ, 56), 70);
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 11025, CLARUS_T_OQ, 18), 18);          /* a glottalised onset's own value */
    /* the later lineage's male quotient is floor(56 + 43 y / 100): 57 at 3, 73 at 40, 98 at 99, 99 at 100 */
    CHECK_EQ(adj(&LT, 0, 50, 0, 3, 11025, CLARUS_T_OQ, 56), 57);
    CHECK_EQ(adj(&LT, 0, 50, 0, 40, 11025, CLARUS_T_OQ, 56), 73);
    CHECK_EQ(adj(&LT, 0, 50, 0, 99, 11025, CLARUS_T_OQ, 56), 98);
    CHECK_EQ(adj(&LT, 0, 50, 0, 100, 11025, CLARUS_T_OQ, 56), 99);
    /* 8.2: the tilt, in a voiced sound: male tdiv(35 y, 100), female tdiv(36 y, 100), times 0.8 for a
       female voice at 8,000 Hz, 18 more for a small female voice */
    CHECK_EQ(tilt(&T, 0, 50, 0, 11025, 40), 0);
    CHECK_EQ(tilt(&T, 0, 50, 100, 11025, 40), 35);
    CHECK_EQ(tilt(&T, 0, 50, 99, 11025, 40), 34);
    CHECK_EQ(tilt(&T, 1, 50, 100, 11025, 40), 36);
    CHECK_EQ(tilt(&T, 1, 50, 100, 8000, 40), 28);
    CHECK_EQ(tilt(&T, 1, 20, 0, 11025, 40), 18);
    CHECK_EQ(tilt(&T, 1, 20, 100, 8000, 40), 28 + 18);
    CHECK_EQ(tilt(&T, 0, 50, 100, 8000, 40), 35);                      /* the rate does not touch a male voice */
    /* a tilt of 0 in a sound with no voicing is the sound's own and stays 0 */
    CHECK_EQ(tilt(&T, 0, 50, 100, 11025, 0), 0);
    /* the aspiration: male 34 + tdiv(20 y, 100), female tdiv(50 y, 100), times 0.8 at 8,000 Hz */
    CHECK_EQ(adj(&T, 0, 50, 0, 0, 11025, CLARUS_T_AH, 34), 34);
    CHECK_EQ(adj(&T, 0, 50, 0, 100, 11025, CLARUS_T_AH, 34), 54);
    CHECK_EQ(adj(&T, 1, 50, 0, 0, 11025, CLARUS_T_AH, 34), 0);
    CHECK_EQ(adj(&T, 1, 50, 0, 100, 11025, CLARUS_T_AH, 34), 50);
    CHECK_EQ(adj(&T, 1, 50, 0, 100, 8000, CLARUS_T_AH, 34), 40);
    CHECK_EQ(adj(&T, 0, 50, 0, 40, 11025, CLARUS_T_AH, 45), 45);          /* a sound's own aspiration */
    /* 8.4: DI is tdiv(2 r, 5): 0 for r <= 2, 20 at 50, 40 at 100, and a sound's own is not touched */
    CHECK_EQ(adj(&T, 0, 50, 2, 0, 11025, CLARUS_T_DI, 0), 0);
    CHECK_EQ(adj(&T, 0, 50, 3, 0, 11025, CLARUS_T_DI, 0), 1);
    CHECK_EQ(adj(&T, 0, 50, 50, 0, 11025, CLARUS_T_DI, 0), 20);
    CHECK_EQ(adj(&T, 1, 50, 100, 0, 11025, CLARUS_T_DI, 0), 40);
    CHECK_EQ(adj(&T, 0, 50, 100, 0, 11025, CLARUS_T_DI, 100), 100);
    /* 8.3: a whisper has no voicing, whatever it was */
    CHECK_EQ(adj(&T, 0, 50, 0, 100, 11025, CLARUS_T_AV, 47), 0);
    CHECK_EQ(adj(&T, 1, 50, 0, 99, 11025, CLARUS_T_AV, 47), 47);
}

static void other_tracks_and_errors(void)
{
    static const int unchanged[] = { CLARUS_T_AF, CLARUS_T_A1F, CLARUS_T_A3F, CLARUS_T_A5F, CLARUS_T_AB, CLARUS_T_FNP, CLARUS_T_FNZ,
                                     CLARUS_T_FL, CLARUS_T_FTP, CLARUS_T_FTZ, CLARUS_T_F0 };
    clarus_voice_state st = voice_of(1, 20, 65, 30, 50, 100, 50, 92, 8000);
    clarus_point p[2];

    for (size_t i = 0; i < sizeof unchanged / sizeof *unchanged; i++)
        CHECK_EQ(adj(&T, 1, 20, 50, 100, 8000, unchanged[i], 1234), 1234);
    memset(p, 0, sizeof p);
    p[0].track = CLARUS_T_F1; p[0].v = 500;
    p[1].track = CLARUS_T_B1; p[1].v = 120;
    CHECK_EQ(clarus_voice_adjust(&T, &st, p, 2, 1), CLARUS_E_LIMIT);        /* more points than room */
    CHECK_EQ(clarus_voice_adjust(&T, &st, p, 0, 0), 0);
    CHECK_EQ(clarus_voice_adjust(&T, &st, p, 2, 2), 2);
    CHECK_EQ(p[0].v, 632);                      /* 500 -> 575 at H = 20 -> 632 by the toy's 110 per cent */
    CHECK_EQ(p[1].v, 200);                      /* the small female voice's idle B1, whispering or not */
    st = voice_of(1, 120, 65, 30, 0, 0, 50, 92, 8000);
    CHECK_EQ(clarus_voice_adjust(&T, &st, p, 2, 2), CLARUS_E_ARG);
}

/* One point of a track at value d under a voice, by a code (model/voice.h). */
static int32_t code(int g, int H, int r, int y, int rate, int track, int form, int k, int c, int32_t d)
{
    clarus_voice_state st = voice_of(g, H, 65, 30, r, y, 50, 92, rate);
    int32_t out = -12345;

    CHECK_EQ(clarus_voice_code(&T, &st, track, form, k, c, d, &out), 0);
    return out;
}

static void codes(void)
{
    enum { LIN = CLARUS_VC_LIN, IB = CLARUS_VC_IDLE_BASE << 4, I11 = CLARUS_VC_IDLE_11K << 4,
           IZ = CLARUS_VC_IDLE_ZERO << 4, T11 = CLARUS_VC_TILT_11K << 4, IL = CLARUS_VC_IDLE_LOW << 4,
           UM = CLARUS_VC_UNMAPPED << 4, IO = CLARUS_VC_IDLE_OWN << 4, FL = CLARUS_VC_FLOOR << 4 };
    clarus_voice_state st;
    int32_t out;

    /* which voices ask for codes at all */
    st = voice_of(0, 20, 65, 30, 0, 0, 50, 92, 8000);
    CHECK(!clarus_voice_coded(&st));
    st = voice_of(1, 50, 65, 30, 0, 0, 50, 92, 11025);
    CHECK(clarus_voice_coded(&st));
    st = voice_of(0, 50, 65, 30, 1, 0, 50, 92, 11025);
    CHECK(clarus_voice_coded(&st));
    st = voice_of(0, 50, 65, 30, 0, 1, 50, 92, 11025);
    CHECK(clarus_voice_coded(&st));
    /* KEEP: the point as it is, through the laws but taking no idle value in its place */
    CHECK_EQ(code(0, 50, 0, 40, 11025, CLARUS_T_AH, CLARUS_VC_KEEP, 0, 0, 34), 34);
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_B1, CLARUS_VC_KEEP, 0, 0, 120), 120);
    CHECK_EQ(code(0, 20, 0, 0, 11025, CLARUS_T_B5, CLARUS_VC_KEEP, 0, 0, 260), 2080);     /* 7.2: 8 B at H <= 40 */
    CHECK_EQ(code(0, 100, 0, 0, 11025, CLARUS_T_F2, CLARUS_VC_KEEP, 0, 0, 2000), 1500);   /* 6.1: P_H 75 */
    CHECK_EQ(code(0, 50, 0, 0, 8000, CLARUS_T_F4, CLARUS_VC_KEEP, 0, 0, 4400), 3900);     /* 6.3 */
    /* ABS: k in place of d, through the laws */
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_FNP, CLARUS_VC_ABS, 250, 0, 200), 250);
    CHECK_EQ(code(1, 50, 0, 0, 8000, CLARUS_T_B4, CLARUS_VC_ABS, 400, 0, 330), 1000);    /* 7.2: female B4 at 8,000 */
    /* LIN on d: a fixed change, and the compensation of 8.2 in steps of T / 40 */
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_AV, LIN, -2, 0, 50), 48);
    CHECK_EQ(code(0, 50, 0, 50, 11025, CLARUS_T_AH, LIN, 0, -24, 47), 47 - 17 * 24 / 40); /* T = 17 */
    CHECK_EQ(code(1, 50, 0, 50, 11025, CLARUS_T_AH, LIN, 0, -24, 47), 47 - 18 * 24 / 40); /* T = 18 */
    CHECK_EQ(code(1, 50, 0, 50, 8000, CLARUS_T_AH, LIN, 0, -24, 47), 47 - 14 * 24 / 40);  /* T = 0.8 x 18 */
    CHECK_EQ(code(1, 50, 0, 50, 8000, CLARUS_T_AH, LIN | T11, 0, -24, 47), 47 - 18 * 24 / 40);
    CHECK_EQ(code(0, 50, 0, 99, 11025, CLARUS_T_AF, LIN, -10, -60, 40), 0);           /* never below 0 */
    /* LIN on the idle value (8.1, 8.2, 8.4, 7.1, 6.2) */
    CHECK_EQ(code(0, 50, 0, 40, 11025, CLARUS_T_TL, LIN | IB, 0, 0, 0), 14);
    CHECK_EQ(code(1, 50, 0, 50, 11025, CLARUS_T_TL, LIN | IB, 1, 0, 0), 19);
    CHECK_EQ(code(1, 50, 0, 50, 8000, CLARUS_T_TL, LIN | IB, 1, 0, 0), 15);           /* 0.8 x 18, + 1 */
    CHECK_EQ(code(1, 50, 0, 50, 8000, CLARUS_T_TL, LIN | IB | I11, 1, 0, 0), 19);
    CHECK_EQ(code(1, 50, 0, 50, 8000, CLARUS_T_TL, LIN | IB | T11, 0, 8, 0), 14 + 18 * 8 / 40);
    CHECK_EQ(code(1, 20, 0, 0, 11025, CLARUS_T_TL, LIN | IB, 2, 0, 0), 20);           /* the small female's 18 */
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_AH, LIN | IB, 3, 0, 34), 3);
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_AH, LIN | IB | IZ, 3, 0, 34), 0);      /* no offset without the idle value */
    CHECK_EQ(code(1, 50, 0, 30, 11025, CLARUS_T_AH, LIN | IB | IZ, 3, 0, 34), 18);
    CHECK_EQ(code(1, 50, 0, 30, 11025, CLARUS_T_AH, LIN | IB, -20, 0, 34), 0);
    CHECK_EQ(code(0, 50, 30, 0, 11025, CLARUS_T_DI, LIN | IB, 0, 0, 0), 12);
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_OQ, LIN | IB, 0, 0, 56), 100);
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_B1, LIN | IB, 200, 0, 270), 500);      /* the toy's female idle 300 */
    CHECK_EQ(code(1, 20, 0, 0, 11025, CLARUS_T_B4, LIN | IB, 0, 0, 330), 800);        /* 500, then 1.6 B */
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_F4, LIN | IB, 0, 0, 3600), 4200);      /* the female idle F4 */
    CHECK_EQ(code(0, 50, 0, 0, 11025, CLARUS_T_F5, LIN | IB, 0, 0, 3900), 3900);
    /* THIRD: a glottalised onset's OQ */
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_OQ, CLARUS_VC_THIRD, 0, 0, 18), 33);
    CHECK_EQ(code(1, 50, 0, 0, 8000, CLARUS_T_OQ, CLARUS_VC_THIRD, 0, 0, 18), 28);
    /* IDLE_LOW: no offset while the idle level is below 10 */
    CHECK_EQ(code(1, 50, 0, 10, 11025, CLARUS_T_AH, LIN | IB | IL, 3, 0, 34), 0);     /* idle 5 */
    CHECK_EQ(code(1, 50, 0, 20, 11025, CLARUS_T_AH, LIN | IB | IL, -2, 0, 34), 8);    /* idle 10 */
    CHECK_EQ(code(1, 50, 0, 20, 8000, CLARUS_T_AH, LIN | IB | IL, -2, 0, 34), 0);     /* idle 8 */
    CHECK_EQ(code(1, 50, 0, 20, 8000, CLARUS_T_AH, LIN | IB | IL | I11, -2, 0, 34), 8);
    /* IDLE_OWN: c while the idle value is 0, then max(0, idle + k); no tilt term */
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_TL, LIN | IB | IO, 5, 15, 0), 15);     /* idle 0 */
    CHECK_EQ(code(1, 50, 0, 2, 11025, CLARUS_T_TL, LIN | IB | IO, 5, 15, 0), 15);     /* idle 0 */
    CHECK_EQ(code(1, 50, 0, 3, 11025, CLARUS_T_TL, LIN | IB | IO, 5, 15, 0), 6);      /* idle 1 */
    CHECK_EQ(code(1, 50, 0, 50, 11025, CLARUS_T_TL, LIN | IB | IO, 5, 15, 0), 23);    /* idle 18 */
    CHECK_EQ(code(1, 50, 0, 50, 8000, CLARUS_T_TL, LIN | IB | IO, 5, 15, 0), 19);     /* idle 14 */
    CHECK_EQ(code(1, 50, 0, 3, 11025, CLARUS_T_TL, LIN | IB | IO, -4, 15, 0), 0);
    /* FLOOR: c while the idle value is 0 whatever k, then max(c, idle + k) */
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_AH, LIN | IB | FL, 6, 3, 34), 3);      /* not 6 */
    CHECK_EQ(code(1, 50, 0, 2, 11025, CLARUS_T_AH, LIN | IB | FL, 6, 3, 34), 7);      /* idle 1 */
    CHECK_EQ(code(1, 50, 0, 6, 11025, CLARUS_T_AH, LIN | IB | FL, -2, 3, 34), 3);     /* idle 3: 1 */
    CHECK_EQ(code(1, 50, 0, 50, 11025, CLARUS_T_AH, LIN | IB | FL, -2, 3, 34), 23);   /* idle 25 */
    CHECK_EQ(code(1, 50, 0, 50, 8000, CLARUS_T_AH, LIN | IB | FL, -2, 3, 34), 18);    /* idle 20 */
    CHECK_EQ(code(1, 50, 0, 4, 8000, CLARUS_T_AH, LIN | IB | FL | I11, 6, 3, 34), 8); /* idle 2, not 1 */
    /* BREATH: d while the tilt is 0, then d + k + tdiv(idle + c, 10) */
    CHECK_EQ(code(1, 50, 0, 0, 11025, CLARUS_T_AH, CLARUS_VC_BREATH, -5, 0, 35), 35);
    CHECK_EQ(code(1, 50, 0, 2, 11025, CLARUS_T_AH, CLARUS_VC_BREATH, -5, 0, 35), 35);     /* tilt 0 */
    CHECK_EQ(code(1, 50, 0, 40, 11025, CLARUS_T_AH, CLARUS_VC_BREATH, -5, 0, 35), 32);    /* idle 20 */
    CHECK_EQ(code(1, 50, 0, 40, 11025, CLARUS_T_AH, CLARUS_VC_BREATH, -5, 4, 35), 32);
    CHECK_EQ(code(1, 50, 0, 50, 11025, CLARUS_T_AH, CLARUS_VC_BREATH, -5, 4, 35), 32);    /* idle 25: 29 / 10 */
    CHECK_EQ(code(1, 50, 0, 50, 11025, CLARUS_T_AH, CLARUS_VC_BREATH, -5, 5, 35), 33);
    CHECK_EQ(code(0, 50, 0, 50, 11025, CLARUS_T_AH, CLARUS_VC_BREATH, -5, 0, 35), 34);    /* male idle 44 */
    CHECK_EQ(code(1, 50, 0, 40, 8000, CLARUS_T_AH, CLARUS_VC_BREATH, -5, 0, 35), 31);     /* idle 16 */
    CHECK_EQ(code(1, 50, 0, 40, 8000, CLARUS_T_AH, CLARUS_VC_BREATH | I11, -5, 0, 35), 32);
    /* UNMAPPED: head size and the caps, no remap, F4 and F5 no more than the idle value */
    CHECK_EQ(code(1, 56, 0, 0, 8000, CLARUS_T_F5, LIN | IB | UM, 0, 0, 3900), 4462);  /* 4600 x 0.97 */
    CHECK_EQ(code(1, 45, 0, 0, 8000, CLARUS_T_F5, LIN | IB | UM, 0, 0, 3900), 4600);  /* not 4738 */
    CHECK_EQ(code(1, 50, 0, 0, 8000, CLARUS_T_F5, LIN | IB, 0, 0, 3900), 4600);
    CHECK_EQ(code(1, 90, 0, 0, 8000, CLARUS_T_F4, LIN | IB | UM, 0, 0, 3800), 3360);  /* 4200 x 0.8 */
    CHECK_EQ(code(1, 30, 0, 0, 8000, CLARUS_T_F4, LIN | IB | UM, 0, 0, 3800), 3900);  /* the cap */
    /* what is refused */
    st = voice_of(1, 50, 65, 30, 0, 0, 50, 92, 11025);
    CHECK_EQ(clarus_voice_code(&T, &st, CLARUS_T_AF, LIN | IB, 0, 0, 40, &out), CLARUS_E_ARG);   /* AF has no idle value */
    CHECK_EQ(clarus_voice_code(&T, &st, CLARUS_T_OQ, CLARUS_VC_N, 0, 0, 56, &out), CLARUS_E_ARG);
    st = voice_of(1, 50, 65, 30, 0, 0, 50, 92, 22050);
    CHECK_EQ(clarus_voice_code(&T, &st, CLARUS_T_OQ, CLARUS_VC_KEEP, 0, 0, 56, &out), CLARUS_E_ARG);
}

/* The language of the build that has a voice model: values worked out by hand from the model's own
   forms and tables, and the shape of what was measured. */
static void real(void)
{
    clarus_langdata R;
    const clarus_clm *m;

    if (voice_real(&R, "enus") != 0 || !R.has_model[CLARUS_MODEL_VOICE])
        return;
    m = &R.model[CLARUS_MODEL_VOICE];
    CHECK_EQ(clarus_voice_ready(&R), 0);
    /* The female remap of the model's own forms (tests/expected/enus/voice.clm), worked out by hand for
       inputs of our own at head size 50, where the head-size factor (125 - 50 / 2) / 100 is 1.
       remap1 (F1): the percentage is 125, but 118 when F < 651, 110 when F < 501 and 107 when
       F < 351, and the output is trunc(F p / 100):
         F1 = 500: 110 %, 500 * 110 / 100 = 550          F1 = 501: 118 %, 501 * 118 / 100 = 591.18 -> 591
       remap4 (F4): the percentage is 115, but 120 when F < 3001; then trunc(F p / 100); then 4200
       whatever it was when F >= 3651:
         F4 = 3650: 3650 * 115 / 100 = 4197.5 -> 4197    F4 = 3651: 4200 */
    CHECK_EQ(adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F1, 500), 550);
    CHECK_EQ(adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F1, 501), 591);
    CHECK_EQ(adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F4, 3650), 4197);
    CHECK_EQ(adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F4, 3651), 4200);
    /* The bandwidth rows, inputs of our own that are no idle value (the male idle of B5 is 260 and
       of B4 330, by the model's table idle_t, row 0): a male B5 at head size 40 or below is eight
       times itself, 8 * 200 = 1600; a male B4 at 8,000 Hz is one and a half times itself,
       15 * 240 / 10 = 360. And the male idle B2 of the table is 100 and the female one 200
       (row 1), so a B2 of 100 stays 100 in a male voice and becomes 200 in a female one. */
    CHECK_EQ(adj(&R, 0, 40, 0, 0, 11025, CLARUS_T_B5, 200), 1600);
    CHECK_EQ(adj(&R, 0, 50, 0, 0, 8000, CLARUS_T_B4, 240), 360);
    CHECK_EQ(adj(&R, 0, 50, 0, 0, 11025, CLARUS_T_B2, 100), 100);
    CHECK_EQ(adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_B2, 100), 200);
    /* 6.2: the male idle F4 and F5 are 3600 and 3900; the female ones are the fixed values of their
       top bands, so an F4 or F5 far above every edge comes out as the idle one at head size 50 */
    CHECK_EQ(adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F4, 3600), adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F4, 4999));
    CHECK_EQ(adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F5, 3900), adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F5, 4999));
    CHECK(adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F4, 3600) > 3600);
    /* 6.2: "every percentage lies between 105 and 125", in every band: below 2,600 Hz for all five;
       and the functions jump at an edge, so tdiv(p F, 100) of a whole p is the whole of the rule */
    for (int n = 0; n < 5; n++)
        for (int F = 101; F <= 2600; F++) {
            int32_t out = adj(&R, 1, 50, 0, 0, 11025, CLARUS_T_F1 + n, F);
            CHECK(out * 100 >= (int64_t)F * 105 && out * 100 < (int64_t)F * 126);
        }
    /* 7.1: every idle value is a multiple of ten between 100 and 1000 Hz */
    for (int cls = 0; cls < 4; cls++)
        for (int col = 1; col <= 5; col++) {
            int32_t args[2] = { cls, col }, v = 0;
            CHECK_EQ(clarus_clm_form(m, clarus_clm_find(m, "idle"), args, 2, &v), 0);
            CHECK(v >= 100 && v <= 1000 && v % 10 == 0);
        }
    /* 3: in US English volume 0 is silence: multiplier 0 and G0 at its base */
    {
        clarus_voice_state st = voice_of(0, 50, 65, 30, 0, 0, 50, 0, 11025);
        clarus_setup s;
        CHECK_EQ(clarus_voice_setup(&R, &st, &s), 0);
        CHECK_EQ(s.volume, 0);
        CHECK_EQ(s.G0, 4);
    }
}

static void binding(void)
{
    const clarus_clm *m = &T.model[CLARUS_MODEL_VOICE];
    int idle = clarus_clm_find(m, "idle");
    CHECK(clarus_clm_form_grid(m, idle, 0, 4, 1, 7) != NULL);
    CHECK(clarus_clm_form_grid(m, idle, 0, 4, 0, 7) == NULL);
    CHECK(clarus_clm_form_grid(m, idle, 1, 4, 1, 7) == NULL);
    CHECK(clarus_clm_form_grid(m, idle, 0, 4, 1, 6) == NULL);
    CHECK(clarus_clm_form_grid(m, idle, 0, 0, 1, 7) == NULL);
    CHECK(clarus_clm_form_grid(m, -1, 0, 4, 1, 7) == NULL);
    CHECK(clarus_clm_form_grid(m, clarus_clm_find(m, "remap1"), 0, 4, 1, 7) == NULL);
    clarus_voice_bind(&T);
    clarus_voice_bind(&LT);
    CHECK(T.bound_voice == m->blob && T.voice_idle != NULL);
    for (int i = 0; i < 28; i++) {
        int32_t args[2] = { i / 7, 1 + i % 7 }, expected = 0;
        CHECK_EQ(clarus_clm_form(m, idle, args, 2, &expected), 0);
        CHECK_EQ(T.voice_idle[i], expected);
    }
    /* A replacement model must never read the previous binding.
       Make any accidental reuse visible even for identical fixtures. */
    clarus_langdata copy = T;
    static const int32_t wrong[28] = { 0 };
    copy.voice_idle = wrong;
    copy.voice_remap[0] = UINT8_MAX;
    copy.model[CLARUS_MODEL_VOICE] = LT.model[CLARUS_MODEL_VOICE];
    CHECK_EQ(adj(&copy, 1, 50, 0, 0, 11025, CLARUS_T_B2, 100), 200);
    CHECK_EQ(adj(&copy, 1, 50, 0, 0, 11025, CLARUS_T_F1, 500),
             adj(&LT, 1, 50, 0, 0, 11025, CLARUS_T_F1, 500));
    copy.has_model[CLARUS_MODEL_VOICE] = false;
    clarus_voice_bind(&copy);
    CHECK(!copy.bound_voice && !copy.voice_idle);
}

int main(int argc, char **argv)
{

    if (argc < 2 || voice_toy(&T, argv[1], "toy", 0) != 0 || voice_toy(&LT, argv[1], "toy", 1) != 0) {
        fprintf(stderr, "cannot open the fixture packs of the voice\n");
        return 1;
    }
    head_size();
    female_and_caps();
    bandwidths();
    source();
    other_tracks_and_errors();
    codes();
    binding();
    female_and_caps();
    bandwidths();
    codes();
    real();
    return clarus_test_end();
}
