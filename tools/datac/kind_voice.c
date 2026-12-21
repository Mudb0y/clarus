/* Compile voice settings and piecewise formant shifts to checked CLM
   tables and arithmetic. The renderer needs no new instruction format. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "datac_int.h"
#include "seam/frame.h"

enum { BANDS = CLARUS_CLM_STEPS_MAX - 1, CLASSES = 4, REST = 7, FORMANTS = 5 };
static const char *const classes[] = { "male", "female", "small-female", "whisper", NULL };

typedef struct location {
    const clarus_datac_file *file;
    int line;
} location;

typedef struct shift {
    location at;
    int count, percent[BANDS], high[BANDS], above, hold;
} shift;

typedef struct voice_rules {
    location fixed[CLARUS_FRAME_N], idle[CLASSES], zero;
    int value[CLARUS_FRAME_N], rest[CLASSES][REST], volume;
    shift formant[FORMANTS];
} voice_rules;

/* Decimal, optionally with a mandatory unit. Keep all source values
   within the ranges used by the frame and form arithmetic. */
static bool number(const char *s, const char *unit, int low, int high, int *out)
{
    size_t n = strspn(s, "0123456789");
    if (!n || n > 5 || strcmp(s + n, unit))
        return false;
    int v = 0;
    for (size_t i = 0; i < n; i++)
        v = v * 10 + s[i] - '0';
    if (v < low || v > high)
        return false;
    *out = v;
    return true;
}

static bool fixed_column(int p)
{
    return p > 0 && clarus_frame_track(p) < 0 && p != CLARUS_P_DF1 && p != CLARUS_P_BTZ &&
           p != CLARUS_P_B3F && p != CLARUS_P_B4F && p != CLARUS_P_B5F;
}

/* Each "through" bound is inclusive. A final hold is tested on
   the input frequency, even if the scaled frequency is higher. */
static bool parse_shift(shift *s, char **w, int n)
{
    int prev = 0;
    for (int i = 0; i < n; i += 3) {
        if (s->count == BANDS || !number(w[i], "%", 1, 300, &s->percent[s->count]))
            return false;
        int k = s->count++;
        if (i + 1 == n)
            return true;
        if (i + 3 >= n)
            return false;
        if (!strcmp(w[i + 1], "hold-above"))
            return i + 4 == n && s->count < BANDS &&
                   number(w[i + 2], "Hz", prev + 1, 32767, &s->above) &&
                   number(w[i + 3], "Hz", 1, 32767, &s->hold);
        if (strcmp(w[i + 1], "through") || !number(w[i + 2], "Hz", prev + 1, 32767, &s->high[k]))
            return false;
        prev = s->high[k];
    }
    return false;
}

static void read_voice(clarus_datac *dc, clarus_datac_file *f, voice_rules *v)
{
    for (int j = 0; j < f->nline; j++) {
        clarus_datac_line *l = &f->line[j];
        if (clarus_datac_skip(l))
            continue;
        location at = { f, l->no };
        char *w[32];
        int n = clarus_datac_words(l->text, w, CLARUS_COUNT(w));
        if (n == 0)
            continue;
        if (n >= 2 && !strcmp(w[0], "fixed")) {
            for (int i = 1; i < n; i++) {
                char *eq = strchr(w[i], '=');
                if (eq)
                    *eq++ = 0;
                int p = clarus_frame_find(w[i]);
                if (!eq || !fixed_column(p) || v->fixed[p].file || !number(eq, "", 0, 32767, &v->value[p])) {
                    clarus_datac_error(dc, f, l->no, "expected a unique fixed frame column and value, got '%s'", w[i]);
                    return;
                }
                v->fixed[p] = at;
            }
        } else if (n == REST + 2 && !strcmp(w[0], "rest")) {
            int c = dc_name_find(classes, w[1]);
            if (c < 0 || v->idle[c].file) {
                clarus_datac_error(dc, f, l->no, "unknown or repeated rest class '%s'", w[1]);
                return;
            }
            v->idle[c] = at;
            for (int i = 0; i < REST; i++)
                if (!number(w[i + 2], "Hz", 1, 32767, &v->rest[c][i])) {
                    clarus_datac_error(dc, f, l->no, "expected a positive rest frequency in Hz");
                    return;
                }
        } else if (n == 2 && !strcmp(w[0], "volume-zero")) {
            if (v->zero.file || (strcmp(w[1], "mute") && strcmp(w[1], "attenuate"))) {
                clarus_datac_error(dc, f, l->no, "give volume-zero once with mute or attenuate");
                return;
            }
            v->zero = at;
            v->volume = !strcmp(w[1], "mute") ? 0 : 100;
        } else if (n >= 3 && !strcmp(w[0], "female")) {
            int k;
            if (w[1][0] != 'F' || strlen(w[1]) != 2 || !number(w[1] + 1, "", 1, FORMANTS, &k) ||
                v->formant[k - 1].at.file || !parse_shift(&v->formant[k - 1], w + 2, n - 2)) {
                clarus_datac_error(dc, f, l->no, "expected one female F1..F5 curve per formant with increasing "
                                   "Hz bounds, percentages and at most eight steps");
                return;
            }
            v->formant[k - 1].at = at;
        } else {
            clarus_datac_error(dc, f, l->no, "expected fixed, rest, volume-zero or female with its arguments");
            return;
        }
    }
}

/* Emit ordinary model source into the compiler arena, keeping original
   line numbers. No files are created and authors need no second tool. */
static void emit(clarus_datac *dc, clarus_datac_file *m, int no, const char *fmt, ...)
{
    char text[128];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (len < 0 || (size_t)len >= sizeof text) {
        clarus_datac_error(dc, m, no, "internal error generating voice program");
        return;
    }
    m->line[m->nline++] = (clarus_datac_line){ clarus_datac_strdup(dc, text), (size_t)len, no };
}

static int band(const shift *s, int hz)
{
    int i = 0;
    while (i + 1 < s->count && hz > s->high[i])
        i++;
    return s->percent[i];
}

static void lower(clarus_datac *dc, clarus_datac_file *m, const voice_rules *v)
{
    /* Upper bound includes a row and a probe per frame column, all
       rest cells, the form bodies and six probes per formant. */
    static const int probe[] = { 300, 1000, 2000, 3000, 3600, 4200 };
    size_t limit = 32 + 2 * CLARUS_FRAME_N + CLASSES * (1 + REST) +
                   FORMANTS * (2 + CLARUS_CLM_STEPS_MAX + CLARUS_COUNT(probe));
    m->line = clarus_datac_alloc(dc, limit * sizeof *m->line);
    m->nline = 0;
    m->kind_arg = "voice";
    emit(dc, m, 0, "table konst_t int");
    for (int p = 1; p < CLARUS_FRAME_N; p++)
        if (fixed_column(p))
            emit(dc, m, v->fixed[p].line, "row %d %d", p, v->value[p]);
    emit(dc, m, 0, "end");
    emit(dc, m, 0, "form konst 1");
    emit(dc, m, 0, "lookup konst_t $0");
    emit(dc, m, 0, "end");
    emit(dc, m, 0, "table idle_t int");
    emit(dc, m, 0, "cols 1 2 3 4 5 6 7");
    for (int c = 0; c < CLASSES; c++) {
        const int *r = v->rest[c];
        emit(dc, m, v->idle[c].line, "row %d %d %d %d %d %d %d %d", c, r[0], r[1], r[2], r[3], r[4], r[5], r[6]);
    }
    emit(dc, m, 0, "end");
    emit(dc, m, 0, "form idle 2");
    emit(dc, m, 0, "lookup idle_t $0 $1");
    emit(dc, m, 0, "end");
    emit(dc, m, v->zero.line, "form vol0 0");
    emit(dc, m, v->zero.line, "add %d", v->volume);
    emit(dc, m, v->zero.line, "end");
    for (int k = 0; k < FORMANTS; k++) {
        const shift *s = &v->formant[k];
        int line = s->at.line, base = s->percent[s->count - 1];
        emit(dc, m, line, "form remap%d 1", k + 1);
        emit(dc, m, line, "clamp %d %d", base, base);
        for (int j = s->count - 2; j >= 0; j--)
            emit(dc, m, line, "select $0 %d %d x", s->high[j] + 1, s->percent[j]);
        emit(dc, m, line, "scale $0 100");
        if (s->hold)
            emit(dc, m, line, "select $0 %d x %d", s->above + 1, s->hold);
        emit(dc, m, line, "end");
    }
    /* Preserve the original self-test order. Compute expected values
       directly from the bands, independently of the VM's instruction order. */
    for (int p = 1; p <= CLARUS_P_F8; p++)
        if (fixed_column(p))
            emit(dc, m, v->fixed[p].line, "check konst $0=%d -> %d", p, v->value[p]);
    for (int c = 0; c < CLASSES; c++)
        for (int j = 0; j < 5; j++)
            emit(dc, m, v->idle[c].line, "check idle $0=%d $1=%d -> %d", c, j + 1, v->rest[c][j]);
    for (int c = 0; c < 2; c++)
        for (int j = 5; j < REST; j++)
            emit(dc, m, v->idle[c].line, "check idle $0=%d $1=%d -> %d", c, j + 1, v->rest[c][j]);
    emit(dc, m, v->zero.line, "check vol0 -> %d", v->volume);
    for (int k = 0; k < FORMANTS; k++) {
        const shift *s = &v->formant[k];
        for (size_t j = 0; j < CLARUS_COUNT(probe); j++) {
            int hz = probe[j];
            int answer = s->hold && hz > s->above ? s->hold : hz * band(s, hz) / 100;
            emit(dc, m, s->at.line, "check remap%d $0=%d -> %d", k + 1, hz, answer);
        }
    }
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int errors = clarus_datac_errors(dc);
    voice_rules *v = clarus_datac_alloc(dc, sizeof *v);
    clarus_datac_file *local = NULL;
    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];
        if (f->kind_arg)
            clarus_datac_error(dc, f, 0, "voice takes no kind argument");
        if (strcmp(f->lang, "-")) {
            if (local)
                clarus_datac_error(dc, f, 0, "a language has one voice source");
            local = f;
        } else if (f->noutput)
            clarus_datac_error(dc, f, 0, "give output measurements in the language's voice source");
        read_voice(dc, f, v);
    }
    if (clarus_datac_errors(dc) != errors)
        return -1;
    if (!local) {
        clarus_datac_error(dc, file[0], 0, "missing language-specific voice source");
        return -1;
    }
    for (int p = 1; p < CLARUS_FRAME_N; p++)
        if (fixed_column(p) && !v->fixed[p].file)
            clarus_datac_error(dc, local, 0, "missing fixed column %s", clarus_frame_name[p]);
    for (int c = 0; c < CLASSES; c++)
        if (!v->idle[c].file)
            clarus_datac_error(dc, local, 0, "missing rest values for %s", classes[c]);
    if (!v->zero.file)
        clarus_datac_error(dc, local, 0, "missing volume-zero");
    for (int k = 0; k < FORMANTS; k++)
        if (!v->formant[k].at.file)
            clarus_datac_error(dc, local, 0, "missing female F%d", k + 1);
    if (clarus_datac_errors(dc) != errors)
        return -1;
    clarus_datac_file *m = clarus_datac_alloc(dc, sizeof *m);
    *m = *local;
    dc->voice = v;
    lower(dc, m, v);
    if (clarus_datac_errors(dc) != errors)
        return -1;
    return dc_compile_models(dc, &m, 1);
}

void dc_explain_voice(const clarus_datac *dc, const char *output, const int32_t *args)
{
    const voice_rules *v = dc->voice;
    if (!v)
        return;
    location at = v->zero;
    if (!strcmp(output, "konst")) {
        at = v->fixed[args[0]];
        printf("fixed %s\n", clarus_frame_name[args[0]]);
    } else if (!strcmp(output, "idle")) {
        at = v->idle[args[0]];
        int col = args[1];
        printf("rest %s %c%d\n", classes[args[0]], col <= 5 ? 'B' : 'F', col <= 5 ? col : col - 2);
    } else if (!strncmp(output, "remap", 5)) {
        const shift *s = &v->formant[output[5] - '1'];
        at = s->at;
        if (s->hold && args[0] > s->above)
            printf("female F%c hold %dHz above %dHz\n", output[5], s->hold, s->above);
        else
            printf("female F%c %dHz at %d%%\n", output[5], (int)args[0], band(s, args[0]));
    } else {
        printf("volume-zero %s\n", v->volume ? "attenuate" : "mute");
    }
    printf("%s:%d\n", at.file->path, at.line);
}

const clarus_datac_kind clarus_datac_kind_voice = { "voice", CLARUS_DP_MODELS, compile, NULL };
