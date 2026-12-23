/*
 * lang/langdata.c -- one language's compiled data, opened.
 * Contract: lang/langdata.h.
 *
 * Opening checks the section sizes against pack/schema.h. The compiler
 * sorts category codes by column and name. Check this once so older
 * packs and fixtures with arbitrary order keep first-match lookup.
 */
#include <string.h>

#include "lang/langdata.h"

const char *const clarus_model_name[CLARUS_MODEL_N] = {
    "model/realise", "model/timing", "model/pitch", "model/targets", "model/voice"
};

/* A section of fixed-size elements: its bytes, if it is there and its elements of `elem` bytes
   fit in it under the layout this library was built for. *out stays NULL for a section the pack
   lacks, which is no error. A single struct is a section of one element whatever its directory
   entry counts (the directory says 0 for a section that is no array). `exact`, if not 0, is the
   only count an array may have. */
static int clarus_ld_section(const clarus_pack *p, const char *name, size_t elem, bool array,
                          uint32_t exact, const void **out, uint32_t *count)
{
    const clarus_pk_dirent *de = clarus_pack_find(p, name);
    *out = NULL;
    if (count)
        *count = 0;
    if (de == NULL)
        return CLARUS_E_OK;
    uint32_t n = array ? de->count : 1;
    if (de->schema != CLARUS_PK_LAYOUT || (de->offset & 7u) != 0 || de->offset > p->size ||
        de->size > p->size - de->offset || (uint64_t)n * elem > de->size ||
        (exact != 0 && n != exact))
        return CLARUS_E_DATA;
    if (n == 0)
        return CLARUS_E_OK;              /* an array of nothing is a section the pack lacks */
    *out = clarus_pack_data(p, de);
    if (count)
        *count = n;
    return CLARUS_E_OK;
}

static int code_compare(const clarus_pk_code *row, const char *column, const char *name)
{
    int order = strncmp(row->column, column, sizeof row->column);
    return order ? order : strncmp(row->name, name, sizeof row->name);
}

int clarus_langdata_open(clarus_langdata *d, const void *bytes, size_t n, clarus_clm_schema schema, void *ctx)
{
    if (d == NULL)
        return CLARUS_E_ARG;
    memset(d, 0, sizeof *d);
    if (bytes == NULL)
        return CLARUS_E_ARG;
    int rc = clarus_pack_open(&d->pack, bytes, n);
    if (rc != CLARUS_E_OK) {
        memset(d, 0, sizeof *d);
        return rc;
    }

    const void *lang, *ph, *snd, *presets, *setup, *code, *charset;
    uint32_t nph, nsnd, nsetup, ncode;
    if ((rc = clarus_ld_section(&d->pack, "language", sizeof(clarus_pk_lang), false, 0, &lang, NULL)) != CLARUS_E_OK ||
        (rc = clarus_ld_section(&d->pack, "phonemes", sizeof(clarus_pk_phoneme), true, 0, &ph, &nph)) != CLARUS_E_OK ||
        (rc = clarus_ld_section(&d->pack, "sounds", sizeof(clarus_pk_sound), true, 0, &snd, &nsnd)) != CLARUS_E_OK ||
        (rc = clarus_ld_section(&d->pack, "presets", sizeof(clarus_pk_presets), false, 0, &presets, NULL)) != CLARUS_E_OK ||
        (rc = clarus_ld_section(&d->pack, "setup", sizeof(clarus_pk_setup), true, 0, &setup, &nsetup)) != CLARUS_E_OK ||
        (rc = clarus_ld_section(&d->pack, "codes", sizeof(clarus_pk_code), true, 0, &code, &ncode)) != CLARUS_E_OK ||
        (rc = clarus_ld_section(&d->pack, "charset", sizeof(clarus_pk_char), true, 256, &charset, NULL)) != CLARUS_E_OK) {
        memset(d, 0, sizeof *d);
        return rc;
    }
    /* Ids are sixteen bits with two values kept back (utt/utt.h CLARUS_NONE, CLARUS_OF_INSERTED). */
    if (nph > 0xFFFEu || nsnd > 0xFFFEu) {
        memset(d, 0, sizeof *d);
        return CLARUS_E_DATA;
    }
    d->inv.facts = lang;
    d->inv.phoneme = ph;
    d->inv.nphoneme = nph;
    d->inv.sound = snd;
    d->inv.nsound = nsnd;
    d->presets = presets;
    d->setup = setup;
    d->nsetup = nsetup;
    d->code = code;
    d->ncode = ncode;
    d->codes_sorted = true;
    for (uint32_t i = 1; i < ncode; i++)
        if (code_compare(d->code + i - 1, d->code[i].column, d->code[i].name) >= 0) {
            d->codes_sorted = false;
            break;
        }
    d->charset = charset;

#ifdef CLARUS_RULE_VM
    const clarus_pk_dirent *program = clarus_pack_find(&d->pack, CLARUS_SEG_PROGRAM);
    if (program && (program->count != nph ||
                    clarus_pack_find(&d->pack, "model/realise") || clarus_pack_find(&d->pack, "inv/seg") ||
                    clarus_seg_open(&d->segments, clarus_pack_data(&d->pack, program), program->size, nph, nsnd,
                                    program->schema))) {
        memset(d, 0, sizeof *d);
        return CLARUS_E_DATA;
    }
#endif
    for (int i = 0; i < CLARUS_MODEL_N; i++) {
        const clarus_pk_dirent *de = clarus_pack_find(&d->pack, clarus_model_name[i]);
        if (de == NULL)
            continue;
        if (de->offset > d->pack.size || de->size > d->pack.size - de->offset)
            rc = CLARUS_E_DATA;
        else
            rc = clarus_clm_open(&d->model[i], clarus_pack_data(&d->pack, de), de->size, schema, ctx);
        if (rc != CLARUS_E_OK) {
            memset(d, 0, sizeof *d);
            /* A model this library cannot read is malformed data, whatever the evaluator called
               it. (While the evaluator is a stub it says so, and that is passed on.) */
            return rc == CLARUS_E_NOSYS ? CLARUS_E_NOSYS : CLARUS_E_DATA;
        }
        d->has_model[i] = true;
    }
    return CLARUS_E_OK;
}

static const clarus_pk_code *code_find(const clarus_langdata *d, const char *column, const char *name)
{
    uint32_t lo = 0, hi = d->ncode;
    while (lo < hi) {
        uint32_t mid = d->codes_sorted ? lo + (hi - lo) / 2 : lo;
        int order = code_compare(d->code + mid, column, name);
        if (!order)
            return d->code + mid;
        if (d->codes_sorted && order > 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return NULL;
}

int clarus_langdata_code(const clarus_langdata *d, const char *column, const char *name, int32_t *number)
{
    if (d == NULL || column == NULL || name == NULL || number == NULL)
        return CLARUS_E_ARG;
    if (strlen(column) > sizeof d->code->column || strlen(name) > sizeof d->code->name)
        return CLARUS_E_DATA;
    const clarus_pk_code *row = code_find(d, column, name);
    if (!row)
        return CLARUS_E_DATA;
    *number = row->number;
    return CLARUS_E_OK;
}

int clarus_langdata_codes(const clarus_langdata *d, const clarus_code_field *fields, size_t count,
                          void *dst, size_t size)
{
    if (!d || !fields || !dst)
        return CLARUS_E_ARG;
    for (size_t i = 0; i < count; i++) {
        const clarus_code_field *f = &fields[i];
        if (f->offset + sizeof(int32_t) > size)
            return CLARUS_E_ARG;
        const clarus_pk_code *row = code_find(d, f->column, f->name);
        if (!row)
            return CLARUS_E_DATA;
        memcpy((char *)dst + f->offset, &row->number, sizeof row->number);
    }
    return CLARUS_E_OK;
}

int clarus_langdata_phoneme(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    if (d == NULL || s == NULL || n == 0 || n > sizeof d->inv.phoneme[0].sym)
        return -1;
    for (uint32_t i = 0; i < d->inv.nphoneme; i++) {
        const char *sym = d->inv.phoneme[i].sym;
        if (memcmp(sym, s, n) == 0 && (n == sizeof d->inv.phoneme[0].sym || sym[n] == 0))
            return (int)i;
    }
    return -1;
}

int clarus_langdata_sound(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    if (d == NULL || s == NULL || n == 0 || n >= sizeof d->inv.sound[0].name || d->inv.nsound == 0)
        return -1;
    if (n == 1 && s[0] == '_')
        return CLARUS_SOUND_PAUSE;     /* how every level file prints the pause, whatever its reply's name */
    for (uint32_t i = 0; i < d->inv.nsound; i++) {
        const char *name = d->inv.sound[i].name;
        if (memcmp(name, s, n) == 0 && name[n] == 0)
            return (int)i;
    }
    return -1;
}
