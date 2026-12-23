/*
 * The vocabulary of the seam: 62 frame positions in frame-file column order, 28 driven tracks,
 * and the set-up comparison that decides a flush.
 */
#include "seam/frame.h"
#include "test.h"

int main(void)
{
    CHECK_EQ(CLARUS_FRAME_N, 62);
    CHECK_EQ(CLARUS_TRACK_N, 28);
    for (int p = 0; p < CLARUS_FRAME_N; p++) {
        CHECK(memchr(clarus_frame_name[p], 0, sizeof clarus_frame_name[p]) != NULL);
        CHECK_EQ(clarus_frame_find(clarus_frame_name[p]), p);
    }

    /* The ends and a few landmarks of the column order. */
    CHECK_STR(clarus_frame_name[0], "UI");
    CHECK_STR(clarus_frame_name[1], "F0");
    CHECK_STR(clarus_frame_name[8], "AF");
    CHECK_STR(clarus_frame_name[9], "F1");
    CHECK_STR(clarus_frame_name[12], "DB1");
    CHECK_STR(clarus_frame_name[26], "B8");
    CHECK_STR(clarus_frame_name[27], "FNP");
    CHECK_STR(clarus_frame_name[34], "BTZ");
    CHECK_STR(clarus_frame_name[35], "A1F");
    CHECK_STR(clarus_frame_name[43], "AB");
    CHECK_STR(clarus_frame_name[44], "B1F");
    CHECK_STR(clarus_frame_name[52], "ANV");
    CHECK_STR(clarus_frame_name[61], "ATV");
    CHECK_EQ(CLARUS_P_ATV, 61);
    CHECK_EQ(clarus_frame_find("F3"), CLARUS_P_F3);
    CHECK_EQ(clarus_frame_find("f3"), -1);
    CHECK_EQ(clarus_frame_find("UI"), 0);

    /* Every track drives a distinct position, never the period, and the map inverts. */
    int driven[CLARUS_FRAME_N] = { 0 };
    for (int t = 0; t < CLARUS_TRACK_N; t++) {
        int p = clarus_track_pos[t];
        CHECK(p > 0 && p < CLARUS_FRAME_N);
        CHECK_EQ(driven[p], 0);
        driven[p] = 1;
        CHECK_EQ(clarus_frame_track(p), t);
    }
    int n = 0;
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        n += driven[p];
    CHECK_EQ(n, 28);
    CHECK_EQ(clarus_frame_track(CLARUS_P_UI), -1);
    CHECK_EQ(clarus_frame_track(CLARUS_P_DF1), -1);
    CHECK_EQ(clarus_frame_track(CLARUS_P_ATV), -1);
    CHECK_STR(clarus_frame_name[clarus_track_pos[CLARUS_T_F0]], "F0");
    CHECK_STR(clarus_frame_name[clarus_track_pos[CLARUS_T_B5]], "B5");
    CHECK_STR(clarus_frame_name[clarus_track_pos[CLARUS_T_FTZ]], "FTZ");
    CHECK_STR(clarus_frame_name[clarus_track_pos[CLARUS_T_A5F]], "A5F");
    CHECK_STR(clarus_frame_name[clarus_track_pos[CLARUS_T_AB]], "AB");

    /* A set-up differs if any one member does. */
    clarus_setup a, b;
    memset(&a, 0, sizeof a);
    a.SR = 11025; a.NF = 5; a.RS = 8; a.GV = -5; a.GH = 6; a.G0 = 4; a.time_scale = 100; a.volume = 202;
    b = a;
    CHECK(clarus_setup_equal(&a, &b));
    b.NF = 4;
    CHECK(!clarus_setup_equal(&a, &b));
    b = a; b.volume = 270;
    CHECK(!clarus_setup_equal(&a, &b));
    b = a; b.konst[CLARUS_P_B3F] = 350;
    CHECK(!clarus_setup_equal(&a, &b));

    return clarus_test_end();
}
