/*
 * tests/unit/t_feat_common.h -- what the tests of the feature extractor share: a language made of
 * the toy inventory of t_utt_fixture.h and the codes of a fixture pack, and the hand-made stretch.
 * Every number is constructed for test coverage.
 */
#ifndef CLARUS_T_FEAT_COMMON_H
#define CLARUS_T_FEAT_COMMON_H

#include <stdio.h>
#include <stdlib.h>

#include "t_utt_fixture.h"

#include "lang/langdata.h"
#include "model/feat.h"
#include "model/feat_schema.h"
#include "pack/pack.h"

static inline uint8_t *feat_slurp(const char *path, size_t *size)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *buf;
    long n;

    if (fp == NULL)
        return NULL;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    buf = malloc(n > 0 ? (size_t)n : 1);
    if (buf == NULL || fread(buf, 1, (size_t)n, fp) != (size_t)n) {
        fclose(fp);
        free(buf);
        return NULL;
    }
    fclose(fp);
    *size = (size_t)n;
    return buf;
}

/* The packs the tests have read stay allocated until the process ends and are kept reachable
   from here, which is what the leak check asks. */
static uint8_t *feat_kept[8];
static int feat_nkept;

/* The toy language whose codes are those of <build>/tests/packs/feat-<name>.pack. 0 or -1. */
static inline int feat_lang(clarus_langdata *L, const char *build, const char *name)
{
    char path[512];
    size_t size = 0;
    uint8_t *bytes;

    snprintf(path, sizeof path, "%s/tests/packs/feat-%s.pack", build, name);
    bytes = feat_slurp(path, &size);
    if (bytes == NULL)
        return -1;
    if (feat_nkept < 8)
        feat_kept[feat_nkept++] = bytes;
    if (clarus_langdata_open(L, bytes, size, clarus_feat_schema_at, NULL) != CLARUS_E_OK)
        return -1;
    L->inv = fx_inventory();
    return 0;
}

#endif
