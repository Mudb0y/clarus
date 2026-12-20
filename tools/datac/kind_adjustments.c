/* Shared target spans and voice adjustments in named sound contexts.
   Each track keeps its own output, values and diagnostic numbers. */
#include <string.h>

#include "dc_select.h"
#include "model/feat.h"
#include "model/voice.h"

typedef struct group {
    struct group *next;
    const char *name;
    int n;
    int32_t *members;
} group;

static int sound(const clarus_datac *dc, const char *name)
{
    if (!strcmp(name, "pause"))
        return dc->nsound ? CLARUS_SOUND_PAUSE : -1;
    if (!strcmp(name, "edge"))
        return CLARUS_FEAT_EDGE;
    uint8_t bytes[64];
    int n = clarus_datac_unescape(name, bytes, sizeof bytes);
    return n > 0 ? clarus_datac_sound(dc, bytes, (size_t)n) : -1;
}

static group *lookup(group *groups, const char *name)
{
    for (; groups; groups = groups->next)
        if (!strcmp(groups->name, name))
            return groups;
    return NULL;
}

static bool define_group(clarus_datac *dc, group **groups, char **w, int n)
{
    if (n < 3 || lookup(*groups, w[1]) || sound(dc, w[1]) >= 0)
        return false;
    bool context = !strcmp(w[2], "context-except");
    bool except = context || !strcmp(w[2], "except");
    int first = except ? 3 : 2;
    if (n <= first)
        return false;
    bool *seen = clarus_datac_alloc(dc, ((size_t)dc->nsound + 1) * sizeof *seen);
    for (int i = first; i < n; i++) {
        int k = sound(dc, w[i]);
        if (k == CLARUS_FEAT_EDGE)
            k = dc->nsound;
        if (k < 0 || seen[k] || (except && k == dc->nsound))
            return false;
        seen[k] = true;
    }
    group *g = clarus_datac_alloc(dc, sizeof *g);
    g->name = w[1];
    g->next = *groups;
    g->members = clarus_datac_alloc(dc, ((size_t)dc->nsound + 1) * sizeof *g->members);
    for (int k = 0; k < dc->nsound; k++)
        if (seen[k] != except)
            g->members[g->n++] = k;
    if (seen[dc->nsound] || context)
        g->members[g->n++] = CLARUS_FEAT_EDGE;
    *groups = g;
    return g->n > 0;
}

/* Return a positive predicate and its required polarity. */
static bool condition(clarus_datac *dc, group *groups, char *token, dc_predicate *t, bool *yes)
{
    char *eq = strchr(token, '=');
    if (!eq || eq == token || !eq[1])
        return false;
    *yes = eq[-1] != '!';
    if (!*yes)
        eq[-1] = 0;
    *eq = 0;
    const char *arg = eq + 1;
    t->op = CLM_N_EQ;
    if (!strcmp(token, "voice")) {
        t->name = "v_class";
        t->op = CLM_N_LT;
        t->arg = !strcmp(arg, "female") ? 1 : !strcmp(arg, "small-or-whisper") ? 2 : 0;
        *yes = !*yes;
        return t->arg != 0;
    }
    if (!strcmp(token, "next-stress")) {
        t->name = "stress_next";
        t->arg = 0;
        return !strcmp(arg, "none");
    }
    if (!strcmp(token, "syllable") || !strcmp(token, "phrase")) {
        t->name = !strcmp(token, "syllable") ? "pos_syl" : "pos_phrase";
        if (!strcmp(arg, "mid,last")) {
            static int32_t tail[] = { CLARUS_POS_MID, CLARUS_POS_LAST };
            t->op = CLM_N_IN;
            t->members = tail;
            t->n = 2;
            return true;
        }
        t->arg = !strcmp(arg, "only") ? CLARUS_POS_ONLY : CLARUS_POS_FIRST;
        return !strcmp(arg, "only") || !strcmp(arg, "first");
    }
    if (!strcmp(token, "onset")) {
        t->name = "onset";
        t->arg = CLARUS_ONSET_NONE;
        return !strcmp(arg, "none");
    }
    if (!strcmp(token, "next-join")) {
        t->name = "ju_after";
        t->arg = CLARUS_JU_NONE;
        return !strcmp(arg, "none");
    }
    if (!strcmp(token, "join")) {
        t->name = "ju_before";
        if (!strcmp(arg, "syllable")) {
            t->arg = CLARUS_JU_SYLLABLE;
            return true;
        }
        static int32_t internal[] = { CLARUS_JU_NONE, CLARUS_JU_SYLLABLE };
        static int32_t same_or_pause[] = { CLARUS_JU_NONE, CLARUS_JU_PAUSE };
        static int32_t with_word[] = { CLARUS_JU_NONE, CLARUS_JU_WORD, CLARUS_JU_PAUSE };
        t->op = CLM_N_IN;
        t->members = !strcmp(arg, "internal") ? internal :
                     !strcmp(arg, "none,pause") ? same_or_pause :
                     !strcmp(arg, "none,word,pause") ? with_word : NULL;
        t->n = t->members == with_word ? 3 : 2;
        return t->members != NULL;
    }
    t->name = !strcmp(token, "sound") ? "snd" : !strcmp(token, "after") ? "snd_prev" :
              !strcmp(token, "before") ? "snd_next" : NULL;
    if (!t->name)
        return false;
    group *g = lookup(groups, arg);
    if (g) {
        t->op = CLM_N_IN;
        t->members = g->members;
        t->n = g->n;
        return true;
    }
    t->arg = sound(dc, arg);
    return t->arg >= 0 && t->arg <= INT16_MAX;
}

static bool add_test(dc_select *s, clm_case *row, dc_predicate t, bool yes)
{
    unsigned i = 0;
    while (i < s->header.terms) {
        const dc_predicate *p = s->tests + i;
        if (!strcmp(p->name, t.name) && p->op == t.op && p->arg == t.arg &&
            p->n == t.n && (!t.n || !memcmp(p->members, t.members, (size_t)t.n * sizeof *t.members)))
            break;
        i++;
    }
    if (i == CLM_SELECT_MAX || (row->mask & (1u << i)))
        return false;
    if (i == s->header.terms)
        s->tests[s->header.terms++] = t;
    row->mask |= (uint16_t)(1u << i);
    if (yes)
        row->bits |= (uint16_t)(1u << i);
    return true;
}

static bool action(char *token, const char *name, dc_action *a)
{
    char *times = strchr(token, '*');
    if (times && strcmp(times, "*2"))
        return false;
    if (times)
        *times = 0;
    int form, k = 0;
    if (!strcmp(token, "keep"))
        form = CLARUS_VC_KEEP;
    else if (!strcmp(token, "idle")) {
        if (name[0] == 'F' && name[1] == 'N')
            return false;
        form = CLARUS_VC_LIN | (CLARUS_VC_IDLE_BASE << 4);
    } else {
        long long hz;
        size_t n = strlen(token);
        if (n < 4 || (name[0] != 'F' && name[0] != 'B') ||
            (*token != '+' && *token != '-') || strcmp(token + n - 2, "Hz"))
            return false;
        token[n - 2] = 0;
        if (!clarus_datac_int(token + 1, 1, *token == '-' ? 32768 : 32767, &hz))
            return false;
        form = CLARUS_VC_LIN;
        k = *token == '-' ? -(int)hz : (int)hz;
    }
    a->width = times ? 6 : 3;
    for (int i = 0; i < a->width; i += 3) {
        a->values[i] = (int16_t)form;
        a->values[i + 1] = (int16_t)k;
    }
    return true;
}

/* A held level writes two endpoints or no points. Keep the two
   anchors explicit so an edit can introduce a new measured span. */
static bool level(char *token, const char *name, int16_t *value)
{
    size_t n = strlen(token);
    long long v;
    if (strcmp(name, "FL")) {
        if (n <= 2 || strcmp(token + n - 2, "Hz"))
            return false;
        token[n - 2] = 0;
    }
    if (!clarus_datac_int(token, 0, INT16_MAX, &v))
        return false;
    *value = (int16_t)v;
    return true;
}

static bool hold(dc_select **tracks, int count, unsigned row, char **w, int n)
{
    bool omit = !strcmp(w[0], "omit");
    int start = 0, end = 0;
    if (omit) {
        if (n != 1)
            return false;
    } else {
        char *to = strstr(w[0], "..");
        if (!to)
            return false;
        *to = 0;
        to += 2;
        start = !strcmp(w[0], "start") ? CLARUS_AN_S : !strcmp(w[0], "transition-end") ? CLARUS_AN_A : -1;
        end = !strcmp(to, "release") ? CLARUS_AN_R : !strcmp(to, "syllable-end") ? CLARUS_AN_YB : -1;
        if (start < 0 || end < 0)
            return false;
    }
    for (int j = 0; j < count; j++) {
        dc_action *a = tracks[j]->actions + row;
        a->width = omit ? 1 : 3;
        a->start = (uint8_t)start;
        a->end = (uint8_t)end;
        a->values[1] = a->values[2] = tracks[j]->level;
    }
    unsigned seen = 0;
    for (int k = 1; k < n; k++) {
        char *eq = strchr(w[k], '=');
        if (!eq)
            return false;
        *eq = 0;
        int j = 0;
        while (j < count && strcmp(tracks[j]->name, w[k]))
            j++;
        if (j == count || (seen & (1u << j)))
            return false;
        dc_action *a = tracks[j]->actions + row;
        if (!level(eq + 1, tracks[j]->name, &a->values[1]))
            return false;
        a->values[2] = a->values[1];
        seen |= 1u << j;
    }
    return true;
}

static dc_select *begin(clarus_datac *dc, const clarus_datac_file *f, int line, char *name, bool shaped)
{
    static const char *const tracks[] = { "FNP", "FNZ", "OQ", "DI", "B1", "B2", "B3", "B4", "B5", NULL };
    static const char *const held[] = { "FL", "FTP", "FTZ", NULL };
    char output[16];
    int16_t value = 0;
    if (shaped) {
        char *eq = strchr(name, '=');
        if (!eq)
            return NULL;
        *eq = 0;
        if (dc_name_find(held, name) < 0 || !level(eq + 1, name, &value))
            return NULL;
        snprintf(output, sizeof output, "%s", name);
    } else {
        if (dc_name_find(tracks, name) < 0)
            return NULL;
        snprintf(output, sizeof output, "%s.voice", name);
    }
    for (dc_select *s = dc->adjustments; s; s = s->next)
        if (!strcmp(s->name, output))
            return NULL;
    dc_select *s = clarus_datac_alloc(dc, sizeof *s);
    s->file = f;
    s->shaped = shaped;
    s->level = value;
    s->name = clarus_datac_strdup(dc, output);
    s->line = line;
    s->next = dc->adjustments;
    dc->adjustments = s;
    return s;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    const clarus_datac_file *f = file[0];
    group *groups = NULL;
    dc_select *tracks[3];
    int count = 0;
    if (nfile != 1 || f->kind_arg) {
        clarus_datac_error(dc, f, 0, "expected one voice adjustments file");
        return -1;
    }
    for (int i = 0; i < f->nline; i++) {
        int line = f->line[i].no;
        char *w[128];
        int n = clarus_datac_words(f->line[i].text, w, CLARUS_COUNT(w));
        if (!n || (n > 0 && *w[0] == '#'))
            continue;
        if (n < 0)
            goto bad;
        if (!count && !strcmp(w[0], "group")) {
            if (!define_group(dc, &groups, w, n))
                goto bad;
            continue;
        }
        bool shaped = !strcmp(w[0], "hold");
        if (!count && n >= 2 && (shaped ? n <= 4 : !strcmp(w[0], "adjust") && n <= 3)) {
            count = n - 1;
            for (int j = 0; j < count; j++)
                if (!(tracks[j] = begin(dc, f, line, w[j + 1], shaped)))
                    goto bad;
            continue;
        }
        bool last = !strcmp(w[0], "otherwise");
        int arrow = 1;
        while (arrow < n && strcmp(w[arrow], "->"))
            arrow++;
        if (!count || arrow + 1 >= n || (last ? arrow != 1 : (strcmp(w[0], "when") || arrow < 2)) ||
            (!tracks[0]->shaped && n - arrow - 1 != count) || tracks[0]->header.rules == UINT8_MAX)
            goto bad;
        unsigned r = tracks[0]->header.rules;
        for (int k = 1; k < arrow; k++) {
            dc_predicate t = { 0 };
            bool yes;
            if (!condition(dc, groups, w[k], &t, &yes))
                goto bad;
            for (int j = 0; j < count; j++)
                if (!add_test(tracks[j], &tracks[j]->rules[r], t, yes))
                    goto bad;
        }
        if (tracks[0]->shaped && !hold(tracks, count, r, w + arrow + 1, n - arrow - 1))
            goto bad;
        for (int j = 0; j < count; j++) {
            dc_select *s = tracks[j];
            if (!s->shaped && !action(w[arrow + 1 + j], s->name, &s->actions[r]))
                goto bad;
            s->lines[r] = line;
            s->header.rules++;
        }
        if (last)
            count = 0;
        continue;
    bad:
        clarus_datac_error(dc, f, line, "invalid voice adjustment, group or track");
        return -1;
    }
    if (count || !dc->adjustments)
        clarus_datac_error(dc, f, 0, "expected an adjustment ending with otherwise");
    return dc->nerror ? -1 : 0;
}

const clarus_datac_kind clarus_datac_kind_adjustments = { "adjustments", CLARUS_DP_SETUP, compile, NULL };
