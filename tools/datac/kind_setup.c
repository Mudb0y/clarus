/*
 * tools/datac/kind_setup.c -- kind `setup`: the set-up of each preset voice at each native rate,
 * as it was read back (setup.tsv): the nine settings of configure, the volume multiplier, and
 * the value of every frame position no track drives. Writes the section "setup" (pack/schema.h
 * clarus_pk_setup, one for each voice and rate).
 *
 * The kind is bounded so setup data remains compact (pack/schema.h): rows cover the
 * language's eight presets at 8000 or 11025 Hz, at most sixteen entries total.
 * Grammar: docs/FORMATS.md.
 */
#include <string.h>

#include "datac_int.h"
#include "seam/frame.h"

static const char *const cfg_name[] = { "SR", "NF", "RS", "GV", "GH", "GF", "G0", "OS", "time_scale", NULL };

enum { SETUP_ROWS_MAX = 16 };           /* eight presets at two native rates */

/* The eight numbers are those of one of the language's presets, as the interface reports it or
   as the voice annotation selects it. */
static bool is_preset(const clarus_pk_presets *P, const clarus_pk_voice *v)
{
    for (int n = 0; n < 8; n++)
        if (memcmp(&P->reported[n], v, sizeof *v) == 0 || memcmp(&P->intext[n], v, sizeof *v) == 0)
            return true;
    return false;
}

/* A set-up being read: what has been said of it so far. */
typedef struct setup_state {
    clarus_pk_setup s;
    int          line;              /* of its 'voice' row */
    bool         voice_ok;          /* its eight numbers were read */
    bool         cfg[9], volume, konst[CLARUS_FRAME_N];
} setup_state;

static void finish(clarus_datac *dc, const clarus_datac_file *f, const setup_state *st)
{
    for (int k = 0; k < 9; k++)
        if (!st->cfg[k])
            clarus_datac_error(dc, f, st->line, "the set-up lacks the setting %s", cfg_name[k]);
    if (!st->volume)
        clarus_datac_error(dc, f, st->line, "the set-up lacks its volume");
    /* Totality: every position no track drives is copied from the set-up into every frame. */
    for (int p = 1; p < CLARUS_FRAME_N; p++)
        if (!dc_frame_driven(p) && !st->konst[p])
            clarus_datac_error(dc, f, st->line, "the set-up lacks a value for frame position %s", dc_frame_name(p));
    if (st->cfg[0] && st->s.cfg[0] != st->s.rate_hz)
        clarus_datac_error(dc, f, st->line, "the set-up was read at %d Hz and its SR is %d",
                        (int)st->s.rate_hz, (int)st->s.cfg[0]);
    if (st->cfg[1] && (st->s.cfg[1] < 1 || st->s.cfg[1] > 8))
        clarus_datac_error(dc, f, st->line, "NF is the number of formants, 1 to 8");
}

/* "NAME=VALUE": true with the name cut off and the value read. */
static bool pair(char *word, long long *value)
{
    char *eq = strchr(word, '=');

    if (eq == NULL)
        return false;
    *eq = '\0';
    return clarus_datac_int(eq + 1, INT32_MIN, INT32_MAX, value);
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int errors = clarus_datac_errors(dc);
    const clarus_pk_presets *presets = clarus_datac_presets(dc);
    clarus_pk_setup *all;
    setup_state *st = clarus_datac_alloc(dc, sizeof *st);
    int n = 0, cap = 0;

    if (presets == NULL) {
        clarus_datac_error(dc, file[nfile - 1], 0, "a set-up is that of one of the language's presets, and "
                        "no file of kind presets was given");
        return -1;
    }
    for (int i = 0; i < nfile; i++)
        cap += file[i]->nline;
    all = clarus_datac_alloc(dc, (size_t)(cap + 1) * sizeof *all);

    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];
        bool open = false;

        for (int j = 0; j <= f->nline; j++) {
            clarus_datac_line *l = j < f->nline ? &f->line[j] : NULL;
            char *fld[11], *w[CLARUS_FRAME_N + 1];
            int nf, nw;
            long long v;

            if (l != NULL && clarus_datac_skip(l))
                continue;
            nf = l != NULL ? clarus_datac_split(l->text, fld, 11) : 0;
            if (l == NULL || strcmp(fld[0], "voice") == 0) {
                if (open) {                 /* the set-up before this row is complete */
                    finish(dc, f, st);
                    if (st->voice_ok && !is_preset(presets, &st->s.voice))
                        clarus_datac_error(dc, f, st->line, "this voice is none of the language's presets: a "
                                        "set-up is stored for the eight presets and for no other voice");
                    if (n == SETUP_ROWS_MAX)
                        clarus_datac_error(dc, f, st->line, "a %dth set-up: there are eight presets and two "
                                        "native rates, so %d at most", SETUP_ROWS_MAX + 1, SETUP_ROWS_MAX);
                    for (int k = 0; k < n; k++)
                        if (memcmp(&all[k].voice, &st->s.voice, sizeof st->s.voice) == 0 &&
                            all[k].rate_hz == st->s.rate_hz)
                            clarus_datac_error(dc, f, st->line, "this voice at this rate already has a set-up");
                    if (n < cap)
                        all[n++] = st->s;
                    open = false;
                }
                if (l == NULL)
                    break;
                memset(st, 0, sizeof *st);
                st->line = l->no;
                open = true;
                if (nf != 10) {
                    clarus_datac_error(dc, f, l->no, "'voice' is followed by the eight voice numbers and the rate");
                    continue;
                }
                st->voice_ok = true;
                for (int k = 0; k < 8; k++) {
                    if (!clarus_datac_int(fld[k + 1], 0, dc_voice_max[k], &v)) {
                        clarus_datac_error(dc, f, l->no, "%s '%s' is outside its published range 0..%d",
                                        dc_voice_name[k], fld[k + 1], dc_voice_max[k]);
                        st->voice_ok = false;
                    } else {
                        st->s.voice.v[k] = (int16_t)v;
                    }
                }
                if (!clarus_datac_int(fld[9], 8000, 11025, &v) || (v != 8000 && v != 11025))
                    clarus_datac_error(dc, f, l->no, "'%s' is not a native rate: a set-up is stored at 8000 "
                                    "and at 11025 Hz and at no other", fld[9]);
                else
                    st->s.rate_hz = (int32_t)v;
                continue;
            }
            if (!open) {
                clarus_datac_error(dc, f, l->no, "a set-up begins with its 'voice' row");
                continue;
            }
            if (nf != 2) {
                clarus_datac_error(dc, f, l->no, "a row is 'cfg', 'volume' or 'konst', a tab, and its values");
                continue;
            }
            if (strcmp(fld[0], "volume") == 0) {
                if (st->volume || !clarus_datac_int(fld[1], INT32_MIN, INT32_MAX, &v))
                    clarus_datac_error(dc, f, l->no, "the volume is one whole number, given once");
                else
                    st->s.volume = (int32_t)v;
                st->volume = true;
                continue;
            }
            if (strcmp(fld[0], "cfg") != 0 && strcmp(fld[0], "konst") != 0) {
                clarus_datac_error(dc, f, l->no, "a row begins 'voice', 'cfg', 'volume' or 'konst', not '%s'", fld[0]);
                continue;
            }
            nw = clarus_datac_words(fld[1], w, CLARUS_FRAME_N + 1);
            if (nw < 1)
                clarus_datac_error(dc, f, l->no, "the row gives no value");
            for (int k = 0; k < nw; k++) {
                int at;

                if (!pair(w[k], &v)) {
                    clarus_datac_error(dc, f, l->no, "'%s' is not NAME=VALUE with a whole number", w[k]);
                    continue;
                }
                if (fld[0][0] == 'c') {
                    at = dc_name_find(cfg_name, w[k]);
                    if (at < 0)
                        clarus_datac_error(dc, f, l->no, "'%s' is not a setting of the synthesiser (SR, NF, "
                                        "RS, GV, GH, GF, G0, OS, time_scale)", w[k]);
                    else if (st->cfg[at])
                        clarus_datac_error(dc, f, l->no, "the setting %s is given twice", w[k]);
                    else
                        st->s.cfg[at] = (int32_t)v;
                    if (at >= 0)
                        st->cfg[at] = true;
                } else {
                    at = dc_frame_find(w[k]);
                    if (at < 0)
                        clarus_datac_error(dc, f, l->no, "'%s' is not a position of the frame", w[k]);
                    else if (at == CLARUS_P_UI || dc_frame_driven(at))
                        clarus_datac_error(dc, f, l->no, "%s is %s: the set-up has no value for it", w[k],
                                        at == CLARUS_P_UI ? "the frame period" : "driven by a track");
                    else if (st->konst[at])
                        clarus_datac_error(dc, f, l->no, "frame position %s is given twice", w[k]);
                    else
                        st->s.konst[at] = (int32_t)v;
                    if (at >= 0)
                        st->konst[at] = true;
                }
            }
        }
    }
    if (n == 0)
        clarus_datac_error(dc, file[nfile - 1], 0, "no set-up in the file");
    if (clarus_datac_errors(dc) != errors)
        return -1;
    return clarus_datac_emit(dc, "setup", all, (size_t)n * sizeof *all, (uint32_t)n, CLARUS_PK_LAYOUT);
}

static void dump(const clarus_pack *p, const char *arg)
{
    const clarus_pk_dirent *d = clarus_pack_find(p, "setup");
    const clarus_pk_setup *s;

    (void)arg;
    if (d == NULL || d->size != (size_t)d->count * sizeof *s)
        return;
    s = clarus_pack_data(p, d);
    for (uint32_t i = 0; i < d->count; i++) {
        const char *sep = "";

        printf("voice");
        for (int k = 0; k < 8; k++)
            printf("\t%d", s[i].voice.v[k]);
        printf("\t%d\ncfg\t", (int)s[i].rate_hz);
        for (int k = 0; k < 9; k++)
            printf("%s%s=%d", k > 0 ? " " : "", cfg_name[k], (int)s[i].cfg[k]);
        printf("\nvolume\t%d\nkonst\t", (int)s[i].volume);
        for (int k = 1; k < CLARUS_FRAME_N; k++)
            if (!dc_frame_driven(k)) {
                printf("%s%s=%d", sep, dc_frame_name(k), (int)s[i].konst[k]);
                sep = " ";
            }
        printf("\n");
    }
}

const clarus_datac_kind clarus_datac_kind_setup = { "setup", CLARUS_DP_SETUP, compile, dump };
