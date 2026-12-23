/*
 * base/sayas.h -- reader keywords shared by plain text annotations and SSML.
 * The order of the fields describes the input, independent of how any
 * language reads it aloud. The names fit in eight bytes including the NUL.
 */
#ifndef CLARUS_SAYAS_H
#define CLARUS_SAYAS_H

/* Bracketed say-as annotation kinds. */
typedef enum clarus_sayas_kind {
    CLARUS_SA_ORD, CLARUS_SA_CARD, CLARUS_SA_TEL, CLARUS_SA_TELPUNC, CLARUS_SA_CUR, CLARUS_SA_BOOL,
    CLARUS_SA_DATE_MDY, CLARUS_SA_DATE_DMY, CLARUS_SA_DATE_YMD, CLARUS_SA_DATE_YDM, CLARUS_SA_DATE_MY,
    CLARUS_SA_DATE_YM, CLARUS_SA_DATE_MD, CLARUS_SA_DATE_DM, CLARUS_SA_DATE_D, CLARUS_SA_DATE_M, CLARUS_SA_DATE_Y,
    CLARUS_SA_TIME
} clarus_sayas_kind;

/* The letters after "date" are the order of the fields in the input. Each language
   decides which values it accepts and how to speak them. Missing fields have index -1. */
extern const char clarus_sayas_name[CLARUS_SA_TIME + 1][8];
typedef struct clarus_date_fields {
    int day, month, year, count;
} clarus_date_fields;

clarus_date_fields clarus_date_order(int kind);    /* count is zero for a non-date reader */

#endif
