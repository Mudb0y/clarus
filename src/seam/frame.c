/* seam/frame.c -- the names and positions of a frame's 62 numbers and of the 28 driven tracks.
   Contract: seam/frame.h. */
#include <string.h>

#include "seam/frame.h"

const char *const clarus_frame_name[CLARUS_FRAME_N] = {
    "UI",
    "F0", "AV", "OQ", "TL", "FL", "DI", "AH", "AF",
    "F1", "B1", "DF1", "DB1",
    "F2", "B2", "F3", "B3", "F4", "B4", "F5", "B5",
    "F6", "B6", "F7", "B7", "F8", "B8",
    "FNP", "BNP", "FNZ", "BNZ", "FTP", "BTP", "FTZ", "BTZ",
    "A1F", "A2F", "A3F", "A4F", "A5F", "A6F", "A7F", "A8F",
    "AB",
    "B1F", "B2F", "B3F", "B4F", "B5F", "B6F", "B7F", "B8F",
    "ANV", "A1V", "A2V", "A3V", "A4V", "A5V", "A6V", "A7V", "A8V",
    "ATV"
};

const uint8_t clarus_track_pos[CLARUS_TRACK_N] = {
    CLARUS_P_F0, CLARUS_P_AV, CLARUS_P_OQ, CLARUS_P_TL, CLARUS_P_FL, CLARUS_P_DI, CLARUS_P_AH, CLARUS_P_AF,
    CLARUS_P_F1, CLARUS_P_F2, CLARUS_P_F3, CLARUS_P_F4, CLARUS_P_F5,
    CLARUS_P_B1, CLARUS_P_B2, CLARUS_P_B3, CLARUS_P_B4, CLARUS_P_B5,
    CLARUS_P_FNP, CLARUS_P_FNZ, CLARUS_P_FTP, CLARUS_P_FTZ,
    CLARUS_P_A1F, CLARUS_P_A2F, CLARUS_P_A3F, CLARUS_P_A4F, CLARUS_P_A5F,
    CLARUS_P_AB
};

int clarus_frame_track(int pos)
{
    for (int t = 0; t < CLARUS_TRACK_N; t++)
        if (clarus_track_pos[t] == pos)
            return t;
    return -1;
}

int clarus_frame_find(const char *name)
{
    if (name == NULL)
        return -1;
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        if (strcmp(clarus_frame_name[p], name) == 0)
            return p;
    return -1;
}

bool clarus_setup_equal(const clarus_setup *a, const clarus_setup *b)
{
    if (a->SR != b->SR || a->NF != b->NF || a->RS != b->RS || a->GV != b->GV || a->GH != b->GH ||
        a->GF != b->GF || a->G0 != b->G0 || a->OS != b->OS || a->time_scale != b->time_scale ||
        a->volume != b->volume)
        return false;
    for (int p = 0; p < CLARUS_FRAME_N; p++)
        if (a->konst[p] != b->konst[p])
            return false;
    return true;
}
