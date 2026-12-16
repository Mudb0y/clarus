/* The Polish reader supplies the words, stress and sound inventory. The voice
   fits the US source to that plan, returning one frame for each 5 ms request
   interval. All storage belongs to the stretch. */
#ifndef CLARUS_POLISH_H
#define CLARUS_POLISH_H

#include "lang/lang.h"
#include "model/feat.h"

typedef int32_t clarus_voice_frame[CLARUS_FRAME_N];

bool clarus_polish_voice(const clarus_langdata *pl, const clarus_stretch *s);
/* Forgets the US English data opened for the voice (clarus_core_release, before the packs go). */
void clarus_polish_release(void);
int clarus_polish_prepare(const clarus_langdata *pl, clarus_stretch *s, const clarus_lang_env *env,
                          const clarus_feat_watch *watch, clarus_voice_frame **frames, size_t *count);

#endif
