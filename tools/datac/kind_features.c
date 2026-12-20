/*
 * tools/datac/kind_features.c -- kind `features`: the class and the feature word of every symbol
 * and sound of the inventory (phones-features.tsv), which go into the sections "phonemes" and
 * "sounds" beside what the kind `inventory` declared. Grammar: docs/FORMATS.md.
 */
#include <string.h>

#include "datac_int.h"

static const char *const back_name[] = { "none", "front", "central", "back", NULL };
static const char *const bit_name[] = {     /* CLARUS_FT_VOICED (bit 9) and up, in bit order */
    "voiced", "rounded", "nasalised", "long", "rhotic", "reduced", "lateral", "sibilant", NULL
};
_Static_assert(CLARUS_FT_VOICED == 1u << 9 && CLARUS_FT_SIBILANT == 1u << 16, "a name for every feature bit");

/* Shared sound groups test the same words the features file supplies.
   Each mask must select a previously unused attribute. */
bool dc_sound_filter(const char *token, uint32_t *mask, uint32_t *value)
{
    int b;
    long long v;
    uint32_t field, want;
    if (!strncmp(token, "place=", 6) && (b = dc_name_find(dc_place_name, token + 6)) >= 0) {
        field = 15u;
        want = (uint32_t)b;
    } else if (!strncmp(token, "height=", 7) && clarus_datac_int(token + 7, 1, 5, &v)) {
        field = 7u << 4;
        want = (uint32_t)v << 4;
    } else if (!strncmp(token, "back=", 5) && (b = dc_name_find(back_name, token + 5)) > 0) {
        field = 3u << 7;
        want = (uint32_t)b << 7;
    } else {
        bool negative = token[0] == '!';
        b = dc_name_find(bit_name, token + negative);
        if (b < 0)
            return false;
        field = 1u << (9 + b);
        want = negative ? 0 : field;
    }
    if (*mask & field)
        return false;
    *mask |= field;
    *value |= want;
    return true;
}

static bool feature_word(clarus_datac *dc, const clarus_datac_file *f, int line, char *text, uint32_t *out)
{
    char *w[16];
    int n = clarus_datac_words(text, w, 16);
    uint32_t word = 0;
    bool ok = true;

    if (n < 1) {
        clarus_datac_error(dc, f, line, "no features given: write them, or - for none");
        return false;
    }
    if (n == 1 && strcmp(w[0], "-") == 0) {
        *out = 0;
        return true;
    }
    for (int i = 0; i < n; i++) {
        uint32_t used = word;
        if (*w[i] == '!' || !dc_sound_filter(w[i], &used, &word)) {
            clarus_datac_error(dc, f, line, "'%s' is not a feature, or is given twice (place=, height=1..5, "
                            "back=front|central|back, voiced, rounded, nasalised, long, rhotic, reduced, "
                            "lateral, sibilant)", w[i]);
            ok = false;
        }
    }
    *out = word;
    return ok;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int errors = clarus_datac_errors(dc);
    const clarus_datac_file *last = file[nfile - 1];
    bool *said_ph, *said_sn;

    if (!dc->has_inventory) {
        clarus_datac_error(dc, last, 0, "features are said of an inventory, and no file of kind "
                        "inventory was given");
        return -1;
    }
    said_ph = clarus_datac_alloc(dc, (size_t)dc->nphoneme * sizeof *said_ph);
    said_sn = clarus_datac_alloc(dc, (size_t)dc->nsound * sizeof *said_sn);
    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];

        for (int j = 0; j < f->nline; j++) {
            clarus_datac_line *l = &f->line[j];
            char *fld[5];
            uint8_t name[8];
            uint32_t word;
            int len, id, klass;
            bool sound;

            if (clarus_datac_skip(l))
                continue;
            if (clarus_datac_split(l->text, fld, 5) != 4) {
                clarus_datac_error(dc, f, l->no, "a row is 'phoneme' or 'sound', the symbol or name, a "
                                "class, and features");
                continue;
            }
            sound = strcmp(fld[0], "sound") == 0;
            if (!sound && strcmp(fld[0], "phoneme") != 0) {
                clarus_datac_error(dc, f, l->no, "a row begins 'phoneme' or 'sound', not '%s'", fld[0]);
                continue;
            }
            len = clarus_datac_unescape(fld[1], name, sizeof name);
            id = len < 1 ? -1 : sound ? clarus_datac_sound(dc, name, (size_t)len)
                                      : clarus_datac_phoneme(dc, name, (size_t)len);
            if (id < 0) {
                clarus_datac_error(dc, f, l->no, "%s '%s' is not declared in the inventory", fld[0], fld[1]);
                continue;
            }
            if (sound ? said_sn[id] : said_ph[id]) {
                clarus_datac_error(dc, f, l->no, "%s '%s' already has its class and features", fld[0], fld[1]);
                continue;
            }
            klass = dc_name_find(dc_class_name, fld[2]);
            if (klass < 0) {
                clarus_datac_error(dc, f, l->no, "'%s' is not a class of sound", fld[2]);
                continue;
            }
            if (!feature_word(dc, f, l->no, fld[3], &word))
                continue;
            if (sound) {
                if ((klass == CLARUS_CL_PAUSE) != ((dc->sound[id].flags & CLARUS_SNF_PAUSE) != 0)) {
                    clarus_datac_error(dc, f, l->no, "the class pause is the pause's, and the pause has no other");
                    continue;
                }
                dc->sound[id].klass = (uint8_t)klass;
                dc->sound[id].feat = word;
                said_sn[id] = true;
            } else {
                dc->phoneme[id].klass = (uint8_t)klass;
                dc->phoneme[id].feat = word;
                said_ph[id] = true;
            }
        }
    }
    /* Totality: a model tests these classes and features as sets, so every symbol and every
       sound has to have been given them. */
    for (int i = 0; i < dc->nphoneme; i++)
        if (!said_ph[i])
            clarus_datac_error(dc, last, 0, "symbol '%.*s' of the inventory has no class and features",
                            (int)sizeof dc->phoneme[i].sym, dc->phoneme[i].sym);
    for (int i = 0; i < dc->nsound; i++)
        if (!said_sn[i])
            clarus_datac_error(dc, last, 0, "sound '%.*s' of the inventory has no class and features",
                            (int)sizeof dc->sound[i].name, dc->sound[i].name);
    dc->has_features = clarus_datac_errors(dc) == errors;
    return dc->has_features ? 0 : -1;
}

static void print_row(const char *what, const char *name, size_t cap, unsigned klass, uint32_t word)
{
    const char *sep = "";

    printf("%s\t", what);
    dc_print_escaped(stdout, name, strnlen(name, cap));
    printf("\t%s\t", klass <= CLARUS_CL_PAUSE ? dc_class_name[klass] : "?");
    if (CLARUS_FT_PLACE(word) != 0 && CLARUS_FT_PLACE(word) <= CLARUS_PL_GLOTTAL) {
        printf("place=%s", dc_place_name[CLARUS_FT_PLACE(word)]);
        sep = " ";
    }
    if (CLARUS_FT_HEIGHT(word) != 0) {
        printf("%sheight=%u", sep, (unsigned)CLARUS_FT_HEIGHT(word));
        sep = " ";
    }
    if (CLARUS_FT_BACK(word) != 0) {
        printf("%sback=%s", sep, back_name[CLARUS_FT_BACK(word)]);
        sep = " ";
    }
    for (int b = 0; bit_name[b] != NULL; b++)
        if ((word >> (9 + b)) & 1u) {
            printf("%s%s", sep, bit_name[b]);
            sep = " ";
        }
    printf("%s\n", *sep == '\0' ? "-" : "");
}

static void dump(const clarus_pack *p, const char *arg)
{
    const clarus_pk_dirent *dp = clarus_pack_find(p, "phonemes"), *ds = clarus_pack_find(p, "sounds");
    const clarus_pk_phoneme *ph = NULL;
    const clarus_pk_sound *sn = NULL;
    uint32_t nph = 0, nsn = 0;
    bool any = false;

    (void)arg;
    if (dp != NULL && dp->size == (size_t)dp->count * sizeof *ph) {
        ph = clarus_pack_data(p, dp);
        nph = dp->count;
    }
    if (ds != NULL && ds->size == (size_t)ds->count * sizeof *sn) {
        sn = clarus_pack_data(p, ds);
        nsn = ds->count;
    }
    /* Nothing was said of an inventory whose every class and feature word is still nought. */
    for (uint32_t i = 0; i < nph; i++)
        any = any || ph[i].klass != 0 || ph[i].feat != 0;
    for (uint32_t i = 0; i < nsn; i++)
        any = any || sn[i].klass != 0 || sn[i].feat != 0;
    if (!any)
        return;
    for (uint32_t i = 0; i < nph; i++)
        print_row("phoneme", ph[i].sym, sizeof ph[i].sym, ph[i].klass, ph[i].feat);
    for (uint32_t i = 0; i < nsn; i++)
        print_row("sound", sn[i].name, sizeof sn[i].name, sn[i].klass, sn[i].feat);
}

const clarus_datac_kind clarus_datac_kind_features = { "features", CLARUS_DP_ATTRIBUTES, compile, dump };
