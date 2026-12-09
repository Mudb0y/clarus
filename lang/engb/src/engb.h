/*
 * lang/engb/src/engb.h -- British English additions to the shared English text analysis (en.h).
 */
#ifndef CLARUS_LANG_ENGB_H
#define CLARUS_LANG_ENGB_H

#include "en.h"

/* Run shared English across-word sandhi (`en_sandhi`), followed by British linking /r/. */
int engb_sandhi(clarus_front *fe, clarus_stretch *u);

#endif
