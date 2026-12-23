/* model/feat_schema.c -- the feature lists, as tables. Contract: model/feat_schema.h; the lists
   themselves are model/feat_list.h.

   This file is compiled into the engine and, a second time, into the host tool clarus-datac. It
   must go on including nothing but its own header (which includes base/base.h and pack/clm.h),
   the list header (which includes nothing) and the C library: no utt/, no lang/, nothing a host
   tool would have to drag in. */
#include <string.h>

#include "model/feat_list.h"
#include "model/feat_schema.h"

/* Store the names inline so the linker can put all five lists in read-only
   data. C allows an exact-width initializer to discard the terminating NUL. */
#define CLARUS_FS_FITS(id, spelling, ...) \
    _Static_assert(sizeof(spelling) <= sizeof(((clarus_featdef *)0)->name), "feature name too long: " spelling);
CLARUS_FL_REALISE(CLARUS_FS_FITS, CLARUS_FS_FITS)
CLARUS_FL_LOCAL(CLARUS_FS_FITS, CLARUS_FS_FITS)
CLARUS_FL_DUR(CLARUS_FS_FITS, CLARUS_FS_FITS)
CLARUS_FL_PAUSE(CLARUS_FS_FITS, CLARUS_FS_FITS)
CLARUS_FL_PITCH(CLARUS_FS_FITS, CLARUS_FS_FITS)
#undef CLARUS_FS_FITS

#define CLARUS_FS_C(id, name, dom, tier) { name, CLARUS_FK_CAT, CLARUS_FD_##dom, tier },
#define CLARUS_FS_I(id, name, tier)      { name, CLARUS_FK_INT, CLARUS_FD_NONE, tier },

static const clarus_featdef list_realise[] = { CLARUS_FL_REALISE(CLARUS_FS_C, CLARUS_FS_I) };
static const clarus_featdef list_local[]   = { CLARUS_FL_LOCAL(CLARUS_FS_C, CLARUS_FS_I) };
static const clarus_featdef list_dur[]     = { CLARUS_FL_DUR(CLARUS_FS_C, CLARUS_FS_I) };
static const clarus_featdef list_pause[]   = { CLARUS_FL_PAUSE(CLARUS_FS_C, CLARUS_FS_I) };
static const clarus_featdef list_pitch[]   = { CLARUS_FL_PITCH(CLARUS_FS_C, CLARUS_FS_I) };

#define CLARUS_COUNT_OF(a) ((int)(sizeof(a) / sizeof((a)[0])))
_Static_assert(CLARUS_COUNT_OF(list_realise) <= CLARUS_FEAT_MAX, "a feature list is longer than CLARUS_FEAT_MAX");
_Static_assert(CLARUS_COUNT_OF(list_local)   <= CLARUS_FEAT_MAX, "a feature list is longer than CLARUS_FEAT_MAX");
_Static_assert(CLARUS_COUNT_OF(list_dur)     <= CLARUS_FEAT_MAX, "a feature list is longer than CLARUS_FEAT_MAX");
_Static_assert(CLARUS_COUNT_OF(list_pause)   <= CLARUS_FEAT_MAX, "a feature list is longer than CLARUS_FEAT_MAX");
_Static_assert(CLARUS_COUNT_OF(list_pitch)   <= CLARUS_FEAT_MAX, "a feature list is longer than CLARUS_FEAT_MAX");

static const char domain_name[CLARUS_FD_N][10] = {
    "", "sound", "phoneme", "class", "place", "bool", "stress", "pos", "onset", "juncture",
    "code", "pause", "carry"
};

static const char set_name[CLARUS_FS_N][8] = { "realise", "local", "dur", "pause", "pitch" };

const char *clarus_featset_name(int set)
{
    if (set < 0 || set >= CLARUS_FS_N)
        return NULL;
    return set_name[set];
}

const char *clarus_feat_domain_name(int domain)
{
    if (domain <= CLARUS_FD_NONE || domain >= CLARUS_FD_N)
        return NULL;
    return domain_name[domain];
}

const clarus_featdef *clarus_feat_schema(clarus_featset set, int *count)
{
    const clarus_featdef *l = NULL;
    int n = 0;

    switch (set) {
    case CLARUS_FS_REALISE: l = list_realise; n = CLARUS_COUNT_OF(list_realise); break;
    case CLARUS_FS_LOCAL:   l = list_local;   n = CLARUS_COUNT_OF(list_local);   break;
    case CLARUS_FS_DUR:     l = list_dur;     n = CLARUS_COUNT_OF(list_dur);     break;
    case CLARUS_FS_PAUSE:   l = list_pause;   n = CLARUS_COUNT_OF(list_pause);   break;
    case CLARUS_FS_PITCH:   l = list_pitch;   n = CLARUS_COUNT_OF(list_pitch);   break;
    default:             break;
    }
    if (count)
        *count = n;
    return l;
}

int clarus_feat_index(clarus_featset set, const char *name)
{
    int n = 0;
    const clarus_featdef *f = clarus_feat_schema(set, &n);

    if (name == NULL)
        return -1;
    for (int i = 0; i < n; i++)
        if (strcmp(f[i].name, name) == 0)
            return i;
    return -1;
}

bool clarus_feat_schema_at(void *ctx, int set, int index, clarus_clm_feat *out)
{
    int n = 0;
    const clarus_featdef *f;

    (void)ctx;
    if (set < 0 || set >= CLARUS_FS_N)
        return false;
    f = clarus_feat_schema((clarus_featset)set, &n);
    if (index < 0 || index >= n)
        return false;
    out->name = f[index].name;
    out->kind = f[index].kind;
    out->domain = f[index].domain;
    return true;
}
