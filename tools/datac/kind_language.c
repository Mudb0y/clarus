/*
 * tools/datac/kind_language.c -- kind `language`: the facts of a language (language.tsv).
 * Writes the section "language" (pack/schema.h clarus_pk_lang). Grammar: docs/FORMATS.md.
 */
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"

static const char *const key_name[] = {
    "id", "tag", "period_ms", "encoding", "dict_volumes", "ssml_features", "flags", NULL
};
enum { K_ID, K_TAG, K_PERIOD, K_ENCODING, K_VOLUMES, K_SSML, K_FLAGS, K_N };

static const char *const encoding_name[] = { "cp1252", "utf8-mapped", "converter", NULL };
static const char *const volume_name[] = { "main", "root", "abbv", "ext", NULL };
static const char *const flag_name[] = {
    "later-lineage", "stress-at-vowel", "space-groups", "stress-2", "needs-bounds", "needs-primary",
    "romaniser", "pitch-accent", "quoted-first", "strict-syllables", "no-digits", "tone-stress", NULL
};
_Static_assert(CLARUS_LF_TONE_STRESS == 1u << 11, "a name for every CLARUS_LF_* flag, in bit order");

/* A field of names, each a bit by its place in `list`; "-" is none. */
static bool name_bits(clarus_datac *dc, const clarus_datac_file *f, int line, char *text,
                      const char *const *list, const char *what, uint32_t *bits)
{
    char *w[32];
    int n = clarus_datac_words(text, w, 32);

    *bits = 0;
    if (n < 1) {
        clarus_datac_error(dc, f, line, "no %s given: write the names, or - for none", what);
        return false;
    }
    if (n == 1 && strcmp(w[0], "-") == 0)
        return true;
    for (int i = 0; i < n; i++) {
        int b = dc_name_find(list, w[i]);

        if (b < 0) {
            clarus_datac_error(dc, f, line, "'%s' is not one of the %s", w[i], what);
            return false;
        }
        *bits |= 1u << b;
    }
    return true;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    clarus_pk_lang L;
    bool seen[K_N] = { false };
    const clarus_datac_file *last = file[nfile - 1];
    int errors = clarus_datac_errors(dc);

    memset(&L, 0, sizeof L);
    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];

        for (int j = 0; j < f->nline; j++) {
            clarus_datac_line *l = &f->line[j];
            char *fld[3];
            long long v;
            uint32_t bits;
            int k;

            if (clarus_datac_skip(l))
                continue;
            if (clarus_datac_split(l->text, fld, 3) != 2) {
                clarus_datac_error(dc, f, l->no, "a row is a key, a tab and its value");
                continue;
            }
            k = dc_name_find(key_name, fld[0]);
            if (k < 0) {
                clarus_datac_error(dc, f, l->no, "'%s' is not a fact of a language", fld[0]);
                continue;
            }
            if (seen[k]) {
                clarus_datac_error(dc, f, l->no, "'%s' is given twice", fld[0]);
                continue;
            }
            seen[k] = true;
            switch (k) {
            case K_ID:
                if (!clarus_datac_int(fld[1], 0, 0xFFFFFFFFLL, &v) || (v & 0xFF00) != 0)
                    clarus_datac_error(dc, f, l->no, "id is the published language word with its "
                                    "code-set byte nought, as 0x00010000");
                else
                    L.id = (uint32_t)v;
                break;
            case K_TAG:
                if (strcmp(fld[1], f->lang) != 0)
                    clarus_datac_error(dc, f, l->no, "tag '%s' is not the file's own language '%s'", fld[1], f->lang);
                else
                    memcpy(L.tag, fld[1], strlen(fld[1]));      /* at most 7: the header was held to it */
                break;
            case K_PERIOD:
                if (!clarus_datac_int(fld[1], 1, 5, &v) || (v != 1 && v != 5))
                    clarus_datac_error(dc, f, l->no, "period_ms is 5, or 1 for the later lineage");
                else
                    L.period_ms = (uint8_t)v;
                break;
            case K_ENCODING: {
                int e = dc_name_find(encoding_name, fld[1]);

                if (e < 0)
                    clarus_datac_error(dc, f, l->no, "encoding is cp1252, utf8-mapped or converter");
                else
                    L.encoding = (uint8_t)e;
                break;
            }
            case K_VOLUMES:
                if (name_bits(dc, f, l->no, fld[1], volume_name, "dictionary volumes (main, root, abbv, ext)", &bits))
                    L.dict_volumes = (uint8_t)bits;
                break;
            case K_SSML:
                if (!clarus_datac_int(fld[1], 0, 255, &v))
                    clarus_datac_error(dc, f, l->no, "ssml_features is the bits of src/ssml/ssml.h as a "
                                    "number from 0 to 255");
                else
                    L.ssml_features = (uint8_t)v;
                break;
            default:
                if (name_bits(dc, f, l->no, fld[1], flag_name, "language flags", &bits))
                    L.flags = bits;
                break;
            }
        }
    }
    for (int k = K_ID; k <= K_ENCODING; k++)
        if (!seen[k])
            clarus_datac_error(dc, last, 0, "the language's facts lack '%s'", key_name[k]);
    if (clarus_datac_errors(dc) != errors)
        return -1;
    if ((L.period_ms == 1) != ((L.flags & CLARUS_LF_LATER_LINEAGE) != 0))
        clarus_datac_error(dc, last, 0, "a period of 1 ms and the flag later-lineage go together: the "
                        "later lineage has both and no other language has either");
    if (L.encoding == CLARUS_ENC_CONVERTER && !(L.flags & CLARUS_LF_ROMANISER))
        clarus_datac_error(dc, last, 0, "encoding converter needs the flag romaniser");
    if (clarus_datac_errors(dc) != errors)
        return -1;
    dc->lang = L;
    dc->has_lang = true;
    return clarus_datac_emit(dc, "language", &L, sizeof L, 0, CLARUS_PK_LAYOUT);
}

static void dump(const clarus_pack *p, const char *arg)
{
    const clarus_pk_dirent *d = clarus_pack_find(p, "language");
    const clarus_pk_lang *L;
    const char *sep;

    (void)arg;
    if (d == NULL || d->size != sizeof *L)
        return;
    L = clarus_pack_data(p, d);
    printf("id\t0x%08X\n", (unsigned)L->id);
    printf("tag\t%.8s\n", L->tag);
    printf("period_ms\t%d\n", L->period_ms);
    printf("encoding\t%s\n", L->encoding < 3 ? encoding_name[L->encoding] : "?");
    printf("dict_volumes\t");
    sep = "";
    for (int b = 0; volume_name[b] != NULL; b++)
        if ((L->dict_volumes >> b) & 1) {
            printf("%s%s", sep, volume_name[b]);
            sep = " ";
        }
    printf("%s\n", *sep == '\0' ? "-" : "");
    printf("ssml_features\t%d\n", L->ssml_features);
    printf("flags\t");
    sep = "";
    for (int b = 0; flag_name[b] != NULL; b++)
        if ((L->flags >> b) & 1u) {
            printf("%s%s", sep, flag_name[b]);
            sep = " ";
        }
    printf("%s\n", *sep == '\0' ? "-" : "");
}

const clarus_datac_kind clarus_datac_kind_language = { "language", CLARUS_DP_FACTS, compile, dump };
