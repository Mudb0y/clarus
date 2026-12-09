/*
 * tools/datac/kind_inventory.c -- kind `inventory`: the alphabet of the pronunciation notation
 * and the segment sounds (phones.tsv). Fills the tables the sections "phonemes" and "sounds" are
 * written from (pack/schema.h clarus_pk_phoneme, clarus_pk_sound); the compiler writes them once the
 * kinds `features` and `mouth` have said what they have to say of the same sounds.
 * Grammar: docs/FORMATS.md.
 */
#include <string.h>

#include "datac_int.h"

static const char *const phoneme_flag[] = { "nucleus", "typable", "report-only", "second", "trailing", NULL };
static const char *const sound_flag[] = { "reply", "pause", NULL };

static bool flags_of(clarus_datac *dc, const clarus_datac_file *f, int line, char *text,
                     const char *const *list, uint8_t *out)
{
    char *w[8];
    int n = clarus_datac_words(text, w, 8);

    *out = 0;
    if (n < 1) {
        clarus_datac_error(dc, f, line, "no flags given: write the names, or - for none");
        return false;
    }
    if (n == 1 && strcmp(w[0], "-") == 0)
        return true;
    for (int i = 0; i < n; i++) {
        int b = dc_name_find(list, w[i]);

        if (b < 0) {
            clarus_datac_error(dc, f, line, "'%s' is not a flag here", w[i]);
            return false;
        }
        *out |= (uint8_t)(1u << b);
    }
    return true;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int errors = clarus_datac_errors(dc);
    int rows = 0;

    for (int i = 0; i < nfile; i++)
        rows += file[i]->nline;
    dc->phoneme = clarus_datac_alloc(dc, (size_t)(rows + 1) * sizeof *dc->phoneme);
    dc->sound = clarus_datac_alloc(dc, (size_t)(rows + 1) * sizeof *dc->sound);
    dc->nphoneme = dc->nsound = 0;

    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];

        for (int j = 0; j < f->nline; j++) {
            clarus_datac_line *l = &f->line[j];
            char *fld[4];
            uint8_t name[8], flags;
            int len;

            if (clarus_datac_skip(l))
                continue;
            if (clarus_datac_split(l->text, fld, 4) != 3) {
                clarus_datac_error(dc, f, l->no, "a row is 'phoneme' or 'sound', a symbol or a name, and flags");
                continue;
            }
            len = clarus_datac_unescape(fld[1], name, sizeof name);
            if (strcmp(fld[0], "phoneme") == 0) {
                clarus_pk_phoneme *ph = &dc->phoneme[dc->nphoneme];

                if (len < 1 || len > (int)sizeof ph->sym - 1) {
                    clarus_datac_error(dc, f, l->no, "a symbol is 1 to %d bytes", (int)sizeof ph->sym - 1);
                    continue;
                }
                if (clarus_datac_phoneme(dc, name, (size_t)len) >= 0) {
                    clarus_datac_error(dc, f, l->no, "symbol '%s' is declared twice", fld[1]);
                    continue;
                }
                if (!flags_of(dc, f, l->no, fld[2], phoneme_flag, &flags))
                    continue;
                if ((flags & CLARUS_PHF_TYPABLE) && (flags & CLARUS_PHF_REPORT_ONLY)) {
                    clarus_datac_error(dc, f, l->no, "symbol '%s' cannot be both typable and report-only", fld[1]);
                    continue;
                }
                if ((flags & CLARUS_PHF_SECOND) && !(flags & CLARUS_PHF_NUCLEUS)) {
                    clarus_datac_error(dc, f, l->no, "symbol '%s' is flagged second but is not a nucleus: only a "
                                    "vowel can be the second half of a two-vowel nucleus", fld[1]);
                    continue;
                }
                if ((flags & CLARUS_PHF_TRAILING) && (flags & CLARUS_PHF_NUCLEUS)) {
                    clarus_datac_error(dc, f, l->no, "symbol '%s' is flagged trailing and is a nucleus: a "
                                    "trailing symbol stands after a nucleus and is never one (a second "
                                    "half of a two-vowel nucleus is flagged second)", fld[1]);
                    continue;
                }
                memcpy(ph->sym, name, (size_t)len);
                ph->flags = flags;
                dc->nphoneme++;
            } else if (strcmp(fld[0], "sound") == 0) {
                clarus_pk_sound *sn = &dc->sound[dc->nsound];

                if (len < 1 || len > (int)sizeof sn->name - 1) {
                    clarus_datac_error(dc, f, l->no, "a sound's name is 1 to %d bytes", (int)sizeof sn->name - 1);
                    continue;
                }
                if (!flags_of(dc, f, l->no, fld[2], sound_flag, &flags))
                    continue;
                /* Looked up by its bytes alone: "_" is a second name of the pause, not a name a
                   sound may take for itself. */
                if (len == 1 && name[0] == '_') {
                    clarus_datac_error(dc, f, l->no, "'_' is how level files print the pause; a sound is "
                                    "declared by the name its reply carries");
                    continue;
                }
                if (clarus_datac_sound(dc, name, (size_t)len) >= 0) {
                    clarus_datac_error(dc, f, l->no, "sound '%s' is declared twice", fld[1]);
                    continue;
                }
                if (((flags & CLARUS_SNF_PAUSE) != 0) != (dc->nsound == CLARUS_SOUND_PAUSE)) {
                    clarus_datac_error(dc, f, l->no, "the pause is the first sound declared and the only "
                                    "one with the flag 'pause': sound 0 is always the pause");
                    continue;
                }
                memcpy(sn->name, name, (size_t)len);
                sn->flags = flags;
                dc->nsound++;
            } else {
                clarus_datac_error(dc, f, l->no, "a row begins 'phoneme' or 'sound', not '%s'", fld[0]);
            }
        }
    }
    if (dc->nphoneme == 0 || dc->nsound == 0)
        clarus_datac_error(dc, file[nfile - 1], 0, "an inventory has at least one symbol and the pause");
    if (dc->nphoneme > 32767 || dc->nsound > 32767)
        clarus_datac_error(dc, file[nfile - 1], 0, "an inventory has at most 32767 symbols and 32767 sounds");
    if (clarus_datac_errors(dc) != errors)
        return -1;
    dc->has_inventory = true;
    return 0;
}

static void print_flags(uint8_t flags, const char *const *list)
{
    const char *sep = "";

    for (int b = 0; list[b] != NULL; b++)
        if ((flags >> b) & 1) {
            printf("%s%s", sep, list[b]);
            sep = " ";
        }
    printf("%s\n", *sep == '\0' ? "-" : "");
}

static void dump(const clarus_pack *p, const char *arg)
{
    const clarus_pk_dirent *dp = clarus_pack_find(p, "phonemes"), *ds = clarus_pack_find(p, "sounds");

    (void)arg;
    if (dp != NULL && dp->size == (size_t)dp->count * sizeof(clarus_pk_phoneme)) {
        const clarus_pk_phoneme *ph = clarus_pack_data(p, dp);

        for (uint32_t i = 0; i < dp->count; i++) {
            printf("phoneme\t");
            dc_print_escaped(stdout, ph[i].sym, strnlen(ph[i].sym, sizeof ph[i].sym));
            printf("\t");
            print_flags(ph[i].flags, phoneme_flag);
        }
    }
    if (ds != NULL && ds->size == (size_t)ds->count * sizeof(clarus_pk_sound)) {
        const clarus_pk_sound *sn = clarus_pack_data(p, ds);

        for (uint32_t i = 0; i < ds->count; i++) {
            printf("sound\t");
            dc_print_escaped(stdout, sn[i].name, strnlen(sn[i].name, sizeof sn[i].name));
            printf("\t");
            print_flags(sn[i].flags, sound_flag);
        }
    }
}

const clarus_datac_kind clarus_datac_kind_inventory = { "inventory", CLARUS_DP_INVENTORY, compile, dump };
