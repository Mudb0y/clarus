/* base/sayas.c -- bracketed reader names and date field positions. */
#include "base/sayas.h"

const char clarus_sayas_name[CLARUS_SA_TIME + 1][8] = {
    [CLARUS_SA_ORD] = "ord", [CLARUS_SA_CARD] = "card", [CLARUS_SA_TEL] = "tel",
    [CLARUS_SA_TELPUNC] = "telpunc", [CLARUS_SA_CUR] = "cur", [CLARUS_SA_BOOL] = "bool",
    [CLARUS_SA_DATE_MDY] = "datemdy", [CLARUS_SA_DATE_DMY] = "datedmy",
    [CLARUS_SA_DATE_YMD] = "dateymd", [CLARUS_SA_DATE_YDM] = "dateydm",
    [CLARUS_SA_DATE_MY] = "datemy", [CLARUS_SA_DATE_YM] = "dateym",
    [CLARUS_SA_DATE_MD] = "datemd", [CLARUS_SA_DATE_DM] = "datedm",
    [CLARUS_SA_DATE_D] = "dated", [CLARUS_SA_DATE_M] = "datem", [CLARUS_SA_DATE_Y] = "datey",
    [CLARUS_SA_TIME] = "time"
};

clarus_date_fields clarus_date_order(int kind)
{
    clarus_date_fields f = { -1, -1, -1, 0 };

    if (kind >= CLARUS_SA_DATE_MDY && kind <= CLARUS_SA_DATE_Y) {
        const char *order = clarus_sayas_name[kind] + 4;

        for (; order[f.count]; f.count++) {
            switch (order[f.count]) {
            case 'd': f.day = f.count; break;
            case 'm': f.month = f.count; break;
            case 'y': f.year = f.count; break;
            }
        }
    }
    return f;
}
