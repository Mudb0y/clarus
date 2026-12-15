/*
 * tests/unit/t_voice_common.h -- what the tests of the voice share: the toy languages made of the
 * fixture packs of tests/vectors/voice/packs (synthetic tables testing the voice math in
 * isolation), a voice state builder, and a helper to look up a built language by tag.
 */
#ifndef CLARUS_T_VOICE_COMMON_H
#define CLARUS_T_VOICE_COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lang/lang.h"
#include "lang/langdata.h"
#include "model/voice.h"

static uint8_t *voice_kept[4];
static int voice_nkept;

/* The pack file <build>/tests/packs/voice-<name>.pack opened as a language; later != 0 gives it the
   later lineage's flag. 0 or -1. */
static inline int voice_toy(clarus_langdata *L, const char *build, const char *name, int later)
{
    clarus_pk_lang *facts = calloc(1, sizeof *facts);       /* kept for the life of the process, like the pack */
    char path[512];
    FILE *fp;
    long n;
    uint8_t *buf;

    snprintf(path, sizeof path, "%s/tests/packs/voice-%s.pack", build, name);
    if ((fp = fopen(path, "rb")) == NULL)
        return -1;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    buf = malloc(n > 0 ? (size_t)n : 1);
    if (buf == NULL || fread(buf, 1, (size_t)n, fp) != (size_t)n) {
        fclose(fp);
        free(buf);
        return -1;
    }
    fclose(fp);
    if (voice_nkept < 4)
        voice_kept[voice_nkept++] = buf;
    if (clarus_langdata_open(L, buf, (size_t)n, NULL, NULL) != CLARUS_E_OK)
        return -1;
    if (facts == NULL)
        return -1;
    facts->period_ms = later ? 1 : 5;
    facts->flags = later ? CLARUS_LF_LATER_LINEAGE : 0;
    L->inv.facts = facts;
    return 0;
}

/* The language of the build with this tag. 0 or -1. */
static inline int voice_real(clarus_langdata *L, const char *tag)
{
    for (int i = 0; i < clarus_lang_count(); i++) {
        const clarus_lang *lg = clarus_lang_at(i);
        if (lg != NULL && strcmp(lg->tag, tag) == 0)
            return clarus_langdata_open(L, lg->pack, *lg->pack_size, NULL, NULL) == CLARUS_E_OK ? 0 : -1;
    }
    return -1;
}

static inline clarus_voice_state voice_of(int g, int H, int b, int f, int r, int y, int s, int v, int rate)
{
    clarus_voice_state st;
    memset(&st, 0, sizeof st);
    st.v[0] = g; st.v[1] = H; st.v[2] = b; st.v[3] = f; st.v[4] = r; st.v[5] = y; st.v[6] = s; st.v[7] = v;
    st.rate_hz = rate;
    return st;
}

#endif
