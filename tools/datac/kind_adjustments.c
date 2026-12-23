/* Ordered contexts for timing, pitch, target spans and voice adjustments.
   Each program keeps its own output, values and diagnostic numbers. */
#include <string.h>

#include "dc_select.h"
#include "model/feat.h"
#include "model/voice.h"
#include "utt/utt.h"

int dc_group_sound(const clarus_datac *dc, const char *name)
{
    if (!strcmp(name, "pause"))
        return dc->nsound ? (int)CLARUS_SOUND_PAUSE : -1;
    if (!strcmp(name, "notyet"))
        return CLARUS_FEAT_NOTYET;
    if (!strcmp(name, "edge"))
        return CLARUS_FEAT_EDGE;
    uint8_t bytes[64];
    int n = clarus_datac_unescape(name, bytes, sizeof bytes);
    return n > 0 ? clarus_datac_sound(dc, bytes, (size_t)n) : -1;
}

static dc_group *lookup(dc_group *groups, const char *name)
{
    for (; groups; groups = groups->next)
        if (!strcmp(groups->name, name))
            return groups;
    return NULL;
}

static bool define_group(clarus_datac *dc, dc_group **groups, char **w, int n)
{
    if (n < 3 || lookup(*groups, w[1]) || dc_group_sound(dc, w[1]) >= 0 || !strcmp(w[1], "unlisted") || strchr(w[1], ','))
        return false;
    bool context = !strcmp(w[2], "context-except");
    bool except = context || !strcmp(w[2], "except");
    int first = except ? 3 : 2;
    if (n <= first)
        return false;
    bool *seen = clarus_datac_alloc(dc, ((size_t)dc->nsound + 1) * sizeof *seen);
    bool notyet = false;
    for (int i = first; i < n; i++) {
        int k = dc_group_sound(dc, w[i]);
        if (k == CLARUS_FEAT_NOTYET) {
            if (notyet || except)
                return false;
            notyet = true;
            continue;
        }
        if (k == CLARUS_FEAT_EDGE)
            k = dc->nsound;
        if (k < 0 || seen[k] || (except && k == dc->nsound))
            return false;
        seen[k] = true;
    }
    dc_group *g = clarus_datac_alloc(dc, sizeof *g);
    g->name = w[1];
    g->next = *groups;
    g->members = clarus_datac_alloc(dc, ((size_t)dc->nsound + 2) * sizeof *g->members);
    for (int k = 0; k < dc->nsound; k++)
        if (seen[k] != except)
            g->members[g->n++] = k;
    if (notyet)
        g->members[g->n++] = CLARUS_FEAT_NOTYET;
    if (seen[dc->nsound] || context)
        g->members[g->n++] = CLARUS_FEAT_EDGE;
    *groups = g;
    return g->n > 0;
}

/* Enum names follow the feature order used in the utterance.
   Use the same names when explaining set membership. */
static const char *const joins[] = { "none", "syllable", "word", "phrase", "pause", "edge", NULL };
static const char *const positions[] = { "only", "first", "mid", "last", NULL };
static const char *const onsets[] = { "none", "h", "glottal", "hh", NULL };
static const char *const stresses[] = { "none", "primary", "secondary", "mandarin", NULL };
static const char *const classes[] = {
    "none", "vowel", "diphthong", "glide", "liquid", "nasal", "fricative",
    "affricate", "stop", "flap", "glottal", "syllabic", "pause", NULL
};
static const char *const pauses[] = { "none", "boundary", "annotation", "voice", NULL };
static const char *const places[] = {
    "none", "labial", "labiodental", "dental", "alveolar", "postalveolar",
    "retroflex", "palatal", "velar", "uvular", "glottal", NULL
};
static const char *const carries[] = { "before", "on", "after-one", "after-two", NULL };
static const char *const boolean[] = { "no", "yes", NULL };
static const struct {
    const char *word, *feature;
    const char *const *labels;
} fields[] = {
    /* Keep the sound window first and in order for relative patterns. */
    { "two-back", "snd_prev2", NULL }, { "after", "snd_prev", NULL },
    { "sound", "snd", NULL }, { "before", "snd_next", NULL }, { "two-ahead", "snd_next2", NULL },
    { "three-ahead", "snd_next3", NULL },
    { "join", "ju_before", joins }, { "next-join", "ju_after", joins },
    { "syllable", "pos_syl", positions }, { "word", "pos_word", positions },
    { "phrase", "pos_phrase", positions },
    { "onset", "onset", onsets }, { "next-onset", "onset_next", onsets },
    { "stress", "stress", stresses }, { "next-stress", "stress_next", stresses },
    { "previous-stress", "stress_prev", stresses }, { "class", "cls", classes },
    { "stress-two-back", "stress_prev2", stresses }, { "stress-two-ahead", "stress_next2", stresses },
    { "next-pause", "pause_after", pauses }, { "carry", "carry", carries },
    { "previous-class", "cls_prev", classes }, { "next-class", "cls_next", classes },
    { "nucleus", "nucleus", boolean }, { "same-syllable-ahead", "same_syl_next2", boolean },
    { "same-syllable-before", "same_syl_prev", boolean },
    { "same-word-before", "same_word_prev", boolean }, { "same-word-after", "same_word_next", boolean },
    { "same-word-ahead", "same_word_next2", boolean }, { "place", "place", places },
    { "next-closing", "closing_next", boolean }, { "first-word", "w_first", boolean },
    { "last-syllable", "syl_last", boolean }, { "pause-kind", "kind", pauses },
    { "last-word", "w_last", boolean }
};

static const struct {
    const char *word, *feature;
    bool milliseconds;
} thresholds[] = {
    { "syllable-size", "syl_nseg", false }, { "word-size", "w_nsyl", false },
    { "syllable-index", "syl_in_word", false }, { "syllable-from-end", "syl_from_end", false },
    { "tone", "tone", false }, { "previous-tone", "tone_prev", false }, { "next-tone", "tone_next", false },
    { "formants", "v_nf", false }, { "duration", "dur", true },
    { "fold", "fold", true }, { "interior", "interior", true }, { "next-transition", "next_lead", true }, { "next-duration", "next_dur", true },
    { "pause-length", "pause_ms", true }, { "transition", "lead", true }, { "tail", "tail", true },
    { "syllables-left", "syl_to_end", false }, { "words-left", "w_to_end", false },
    { "segment-index", "seg_in_syl", false }, { "previous-duration", "prev_dur", true },
    { "phrase-syllables", "p_nsyl", false }, { "phrase-words", "p_nword", false },
    { "phrase-index", "p_index", false }, { "head-size", "v_head", false }, { "mark", "mark", false }
};

const char *const *dc_adjustment_labels(const char *feature)
{
    if (!strcmp(feature, "prev_stress"))
        return stresses;
    if (!strcmp(feature, "prev_cls") || !strcmp(feature, "coda_cls") ||
        !strcmp(feature, "next_cls") || !strcmp(feature, "onset_cls"))
        return classes;
    if (!strcmp(feature, "p_last") || !strcmp(feature, "same_phrase"))
        return boolean;
    for (size_t i = 0; i < CLARUS_COUNT(fields); i++)
        if (!strcmp(fields[i].feature, feature))
            return fields[i].labels;
    return NULL;
}

static int phoneme(const clarus_datac *dc, const char *name)
{
    if (!strcmp(name, "inserted"))
        return CLARUS_OF_INSERTED;
    if (!strcmp(name, "edge"))
        return CLARUS_FEAT_EDGE;
    uint8_t bytes[64];
    int n = clarus_datac_unescape(name, bytes, sizeof bytes);
    return n > 0 ? clarus_datac_phoneme(dc, bytes, (size_t)n) : -1;
}

/* Marker for a list of language-specific signed category codes. */
static const char *const numeric_codes[] = { NULL };

static bool accent_level(const char *feature)
{
    return !strcmp(feature, "w_accent") || !strcmp(feature, "w_accent_prev") ||
           !strcmp(feature, "accent_prev") || !strcmp(feature, "accent_next") ||
           !strncmp(feature, "acc_syl", 7);
}

static bool insert_member(dc_predicate *t, int k, size_t capacity)
{
    if ((size_t)t->n >= capacity)
        return false;
    int j = t->n;
    while (j && t->members[j - 1] > k) {
        t->members[j] = t->members[j - 1];
        j--;
    }
    if (j && t->members[j - 1] == k)
        return false;
    t->members[j] = k;
    t->n++;
    return true;
}

static dc_group *sound_group(clarus_datac *dc, dc_group *local, const char *name)
{
    dc_group *g = lookup(local, name);
    return g ? g : lookup(dc->sound_groups, name);
}

static bool members(clarus_datac *dc, dc_predicate *t, char *arg, const char *const *labels,
                    dc_group *local, bool *yes)
{
    bool phone = !strcmp(t->name, "of");
    size_t count = 1;
    for (char *p = arg; *p; p++)
        count += *p == ',';
    t->members = clarus_datac_alloc(dc, count * sizeof *t->members);
    bool unlisted = false;
    bool mixed = !labels && !phone && count > 1;
    while (arg) {
        char *next = strchr(arg, ',');
        if (next)
            *next++ = 0;
        if (!labels && !phone && !strcmp(arg, "unlisted")) {
            if (unlisted)
                return false;
            unlisted = true;
            arg = next;
            continue;
        }
        /* A comma list can include local or shared sound groups.
           Allocate the full domain only when expanding the first
           group. A sound cannot occur twice, even via two groups. */
        dc_group *g = mixed ? sound_group(dc, local, arg) : NULL;
        if (g) {
            size_t limit = (size_t)dc->nsound + 2;  /* notyet, edge */
            if (count < limit) {
                int32_t *expanded = clarus_datac_alloc(dc, limit * sizeof *expanded);
                memcpy(expanded, t->members, (size_t)t->n * sizeof *expanded);
                t->members = expanded;
                count = limit;
            }
            for (int i = 0; i < g->n; i++)
                if (!insert_member(t, g->members[i], count))
                    return false;
            arg = next;
            continue;
        }
        int k;
        if (labels == numeric_codes) {
            long long code;
            int32_t named;
            const char *column = accent_level(t->name) ? "w_accent" : t->name;
            if (clarus_datac_int(arg, INT16_MIN, INT16_MAX, &code))
                k = (int)code;
            else if (clarus_datac_code(dc, column, arg, &named) && named >= INT16_MIN && named <= INT16_MAX)
                k = (int)named;
            else if (!strcmp(t->name, "w_accent_prev") && !strcmp(arg, "edge"))
                k = CLARUS_FEAT_EDGE;
            else
                return false;
        } else {
            k = labels ? dc_name_find(labels, arg) : phone ? phoneme(dc, arg) : dc_group_sound(dc, arg);
            if ((labels == stresses || labels == classes || labels == onsets) && !strcmp(arg, "edge"))
                k = CLARUS_FEAT_EDGE;
            if (!*arg || k < 0)
                return false;
        }
        if (!insert_member(t, k, count))
            return false;
        arg = next;
    }
    if (unlisted) {
        /* Complement within the inventory plus the edge sentinel.
           Flip the test to include every other int32_t value. */
        int32_t *inverse = clarus_datac_alloc(dc, ((size_t)dc->nsound + 1) * sizeof *inverse);
        int n = 0, j = 0;
        for (int i = 0; i <= dc->nsound; i++) {
            int k = i == dc->nsound ? CLARUS_FEAT_EDGE : i;
            if (j < t->n && t->members[j] == k)
                j++;
            else
                inverse[n++] = k;
        }
        /* An explicit notyet would duplicate the unlisted set. */
        if (!n || j != t->n)
            return false;
        t->members = inverse;
        t->n = n;
        *yes = !*yes;
    }
    if (t->n == 1 && t->members[0] <= INT16_MAX) {
        t->arg = t->members[0];
        t->n = 0;
        t->members = NULL;
    } else {
        t->op = CLM_N_IN;
    }
    return true;
}

static bool pitch_group(clarus_datac *dc, dc_group **groups, char **w, int n)
{
    if (n != 3 || lookup(*groups, w[1]) || *w[1] == '$' || strchr(w[1], ','))
        return false;
    bool levels = !strcmp(w[0], "levels"), yes = true;
    dc_predicate t = { .name = levels ? "w_accent" : "prev_cls" };
    if (!members(dc, &t, w[2], levels ? numeric_codes : classes, NULL, &yes))
        return false;
    dc_group *g = clarus_datac_alloc(dc, sizeof *g);
    g->name = w[1];
    g->levels = levels;
    g->n = t.n ? t.n : 1;
    g->members = t.members ? t.members : clarus_datac_alloc(dc, sizeof *g->members);
    if (!t.n)
        g->members[0] = t.arg;
    g->next = *groups;
    *groups = g;
    return true;
}

static char *threshold_value(char *arg, bool *yes)
{
    if (!strncmp(arg, "under-", 6))
        return arg + 6;
    if (!strncmp(arg, "at-least-", 9)) {
        *yes = !*yes;
        return arg + 9;
    }
    return NULL;
}

/* Keep both cut points of an inclusive interval for diagnostic reuse. */
static bool interval(dc_predicate *t, char *arg, bool *yes, int *upper, int minimum, int limit)
{
    char *end = strstr(arg, "..");
    if (end) {
        *end = 0;
        end += 2;
    }
    long long lo, hi;
    if (!clarus_datac_int(arg, minimum, limit - 1, &lo) ||
        !clarus_datac_int(end ? end : arg, lo, limit - 1, &hi))
        return false;
    t->arg = (int)lo;
    *yes = false;
    *upper = (int)hi + 1;
    return true;
}

/* Pitch observes a syllable at a time. In particular, previous-class
   refers to the segment before the syllable, and durations are already
   normalized to the reference speaking rate. */
static bool pitch_condition(clarus_datac *dc, dc_group *groups, const char *key, char *arg, bool ranked,
                            dc_predicate *t, bool *yes, int *upper)
{
    static const struct {
        const char *key, *feature;
        const char *const *labels;
    } categories[] = {
        { "pause-after", "pause_after", pauses }, { "emphasis", "w_emph", boolean },
        { "stress", "stress", stresses }, { "previous-class", "prev_cls", classes },
        { "coda-class", "coda_cls", classes }, { "word-type", "w_type", numeric_codes },
        { "word-accent", "w_accent", numeric_codes }, { "previous-accent", "accent_prev", numeric_codes },
        { "accent-two-ahead", "acc_syl2", numeric_codes }, { "accent-three-ahead", "acc_syl3", numeric_codes },
        { "phrase-type", "p_type", numeric_codes }, { "break", "p_break", numeric_codes },
        { "boundary-tone", "p_boundary", numeric_codes }, { "nuclear-tone", "p_nuclear", numeric_codes },
        { "phrase-tone", "p_phrase", numeric_codes }, { "word-step", "w_step", numeric_codes },
        { "word-break", "w_break", numeric_codes }, { "next-accent", "accent_next", numeric_codes },
        { "accent-one-ahead", "acc_syl1", numeric_codes }, { "word-position", "pos_word", positions },
        { "previous-stress", "stress_prev", stresses }, { "next-stress", "stress_next", stresses },
        { "onset-class", "onset_cls", classes }, { "next-class", "next_cls", classes },
        { "first-word", "w_first", boolean }, { "last-word", "w_last", boolean },
        { "final-phrase", "p_last", boolean }, { "same-phrase", "same_phrase", boolean }
    };
    if (!ranked && (!strcmp(key, "targets") || !strcmp(key, "accent-kind") ||
                       !strcmp(key, "emphasis") || !strcmp(key, "pause-after")))
        return false;
    for (size_t i = 0; i < CLARUS_COUNT(categories); i++) {
        if (strcmp(key, categories[i].key))
            continue;
        t->name = categories[i].feature;
        if (*arg == '$') {
            dc_group *g = lookup(groups, arg + 1);
            if (!g || (g->levels ? !accent_level(t->name) : categories[i].labels != classes))
                return false;
            t->op = CLM_N_IN;
            t->members = g->members;
            t->n = g->n;
            return true;
        }
        return members(dc, t, arg, categories[i].labels, NULL, yes);
    }
    static const struct { const char *key, *feature, *suffix; } scales[] = {
        { "targets", "item_count", "" }, { "accent-kind", "law_kind", "" },
        { "syllable-duration", "syl_dur", "ms" }, { "nucleus-duration", "nuc_dur", "ms" },
        { "target-gap", "last_dt", "ms" }, { "last-height", "last_h", "%" },
        { "last-high", "last_high", "%" }, { "last-class", "last_class", "" },
        { "syllable-size", "nseg", "" }, { "accents-so-far", "accents_so_far", "" },
        { "syllables-to-accent", "syl_to_accent", "" }, { "phrase-syllables", "p_nsyl", "" },
        { "phrase-words", "p_nword", "" }, { "phrase-index", "p_index", "" },
        { "syllable-in-phrase", "syl_in_phrase", "" }, { "word-in-phrase", "w_in_phrase", "" },
        { "words-left", "w_to_end", "" }, { "word-class", "w_class", "" },
        { "onset-size", "onset_n", "" }, { "pre-nucleus", "pre_dur", "ms" },
        { "pause-length", "pause_ms", "ms" }, { "syllables-left", "syl_to_end", "" },
        { "syllables-to-stress", "syl_to_stress", "" }, { "accents-left", "acc_to_come", "" },
        { "word-size", "w_nsyl", "" }, { "syllable-in-word", "syl_in_word", "" },
        { "syllable-from-end", "syl_from_end", "" }, { "tone", "tone", "" },
        { "next-tone", "tone_next", "" }, { "previous-tone", "tone_prev", "" }
    };
    for (size_t i = 0; i < CLARUS_COUNT(scales); i++) {
        if (strcmp(key, scales[i].key))
            continue;
        size_t n = strlen(arg), suffix = strlen(scales[i].suffix);
        if (n <= suffix || strcmp(arg + n - suffix, scales[i].suffix))
            return false;
        arg[n - suffix] = 0;
        int limit = ranked ? UINT16_MAX : INT16_MAX;
        t->name = scales[i].feature;
        t->op = CLM_N_LT;
        if (upper && *yes && arg[0] >= '0' && arg[0] <= '9')
            return interval(t, arg, yes, upper, 0, limit);
        arg = threshold_value(arg, yes);
        if (!arg)
            return false;
        long long v;
        if (!strcmp(key, "word-class") && !strcmp(arg, "content"))
            v = CLARUS_WC_CONTENT;
        else if (!strcmp(key, "word-class") && !strcmp(arg, "verb"))
            v = CLARUS_WC_VERB;
        else if (upper && !strcmp(key, "previous-tone") && !strcmp(arg, "edge"))
            v = CLARUS_FEAT_EDGE;
        else if (!clarus_datac_int(arg, 0, limit, &v))
            return false;
        t->arg = (int)v;
        return true;
    }
    return false;
}

/* Return a positive predicate and its required polarity. */
static bool condition(clarus_datac *dc, dc_group *groups, char *token, dc_predicate *t, bool *yes, int *upper,
                      enum dc_section_kind section)
{
    if (section == DC_HEIGHTS && !strncmp(token, "next-height", 11)) {
        char *op = token + 11;
        size_t n = strlen(op);
        if (n < 3 || op[n - 1] != '%')
            return false;
        op[n - 1] = 0;
        t->op = CLM_N_LT;
        t->name = "h_next";
        if (*op == '=')
            return interval(t, op + 1, yes, upper, INT16_MIN, INT16_MAX);
        *yes = *op == '<';
        long long v;
        if ((!*yes && strncmp(op, ">=", 2)) ||
            !clarus_datac_int(op + (*yes ? 1 : 2), INT16_MIN, INT16_MAX, &v))
            return false;
        t->arg = (int)v;
        return true;
    }
    char *eq = strchr(token, '=');
    if (!eq || eq == token || !eq[1])
        return false;
    *yes = eq[-1] != '!';
    if (!*yes)
        eq[-1] = 0;
    *eq = 0;
    char *arg = eq + 1;
    t->op = CLM_N_EQ;
    if (section == DC_OWNERSHIP || section == DC_COUNTS || section == DC_PLACEMENT || section == DC_HEIGHTS)
        return pitch_condition(dc, groups, token, arg, section == DC_PLACEMENT || section == DC_HEIGHTS, t, yes, upper);
    if (!strcmp(token, "voice")) {
        t->name = "v_class";
        if (!strcmp(arg, "regular-female")) {
            t->arg = 1;
            return true;
        }
        t->op = CLM_N_LT;
        t->arg = !strcmp(arg, "female") ? 1 : !strcmp(arg, "small-or-whisper") ? 2 : 0;
        *yes = !*yes;
        return t->arg != 0;
    }
    if (!strcmp(token, "phoneme")) {
        t->name = "of";
        return members(dc, t, arg, NULL, NULL, yes);
    }
    static const struct { const char *word, *feature; } codes[] = {
        { "word-accent", "w_accent" }, { "word-type", "w_type" }, { "word-step", "w_step" },
        { "phrase-tone", "p_phrase" }, { "phrase-type", "p_type" }, { "nuclear-tone", "p_nuclear" },
        { "boundary-tone", "p_boundary" }, { "break", "p_break" },
        { "previous-accent", "w_accent_prev" }, { "emphasis", "w_emph" }, { "word-break", "w_break" }
    };
    for (size_t i = 0; i < CLARUS_COUNT(codes); i++) {
        if (strcmp(token, codes[i].word))
            continue;
        t->name = codes[i].feature;
        return members(dc, t, arg, numeric_codes, NULL, yes);
    }
    if (!strcmp(token, "rate")) {
        t->name = "v_rate8k";
        t->arg = 0;
        *yes = !*yes;
        return !strcmp(arg, "8k");
    }
    for (size_t i = 0; i < CLARUS_COUNT(thresholds); i++) {
        if (strcmp(token, thresholds[i].word))
            continue;
        long long k;
        size_t n = strlen(arg);
        if (thresholds[i].milliseconds) {
            if (n < 2 || strcmp(arg + n - 2, "ms"))
                return false;
            arg[n - 2] = 0;
        }
        int limit = section == DC_RHYTHM ? UINT16_MAX : INT16_MAX;
        /* An inclusive count interval uses a pair of existing thresholds.
           This keeps the cut points available for diagnostic reuse. */
        if (upper && *yes && arg[0] >= '0' && arg[0] <= '9' &&
            (section == DC_BANDS || section == DC_GLOTTAL || section == DC_FRICATION || section == DC_TILT ||
             section == DC_EXCITATION || section == DC_RHYTHM ||
             !strcmp(token, "phrase-syllables") || !strcmp(token, "phrase-words") || !strcmp(token, "phrase-index"))) {
            t->name = thresholds[i].feature;
            t->op = CLM_N_LT;
            return interval(t, arg, yes, upper, 0, limit);
        }
        arg = threshold_value(arg, yes);
        if (!arg)
            return false;
        if (!clarus_datac_int(arg, 0, limit, &k)) {
            static const struct { const char *name; int byte; } marks[] = {
                { "exclamation", '!' }, { "quote", '"' }, { "close-parenthesis", ')' },
                { "comma", ',' }, { "hyphen", '-' }, { "period", '.' }, { "colon", ':' },
                { "semicolon", ';' }, { "question", '?' }, { "grave", 96 }
            };
            if (strcmp(token, "mark"))
                return false;
            size_t j = 0;
            while (j < CLARUS_COUNT(marks) && strcmp(marks[j].name, arg))
                j++;
            if (j == CLARUS_COUNT(marks))
                return false;
            k = marks[j].byte;
        }
        t->name = thresholds[i].feature;
        t->op = CLM_N_LT;
        t->arg = (int)k;
        return true;
    }
    for (size_t i = 0; i < CLARUS_COUNT(fields); i++) {
        if (strcmp(token, fields[i].word))
            continue;
        t->name = fields[i].feature;
        const char *const *labels = fields[i].labels;
        dc_group *g = labels ? NULL : sound_group(dc, groups, arg);
        if (g) {
            t->op = CLM_N_IN;
            t->members = g->members;
            t->n = g->n;
            return true;
        }
        char internal[] = "none,syllable";
        if (labels == joins && !strcmp(arg, "internal"))
            arg = internal;
        return members(dc, t, arg, labels, groups, yes);
    }
    return false;
}

static bool append_test(dc_select *s, dc_clause *row, dc_predicate t, bool yes, unsigned inherited)
{
    unsigned i = dc_select_test(s, &t, false);
    if (i == CLM_EXT_SIGN)
        return false;
    uint16_t op = (uint16_t)(i | (yes ? 0 : DC_NEGATE));
    for (unsigned j = 0; j < row->n; j++)
        if ((row->ops[j] & DC_TEST_ID) == i)
            return j < inherited && row->ops[j] == op;
    if (row->n == CLM_STREAM)
        return false;
    row->ops[row->n++] = op;
    return true;
}

static bool add_test(dc_select *s, dc_clause *row, dc_predicate t, bool yes)
{
    return append_test(s, row, t, yes, 0);
}

/* A precise interval can share an edge with its enclosing scope. For
   example, word-size=4 inside word-size=under-5 adds only the lower
   bound. Require at least one new edge and reject local duplicates. */
static bool add_condition(dc_select *s, dc_clause *row, dc_predicate t, bool yes, int upper, unsigned inherited)
{
    if (upper == INT32_MIN)
        return add_test(s, row, t, yes);
    unsigned n = row->n;
    if (!append_test(s, row, t, yes, inherited))
        return false;
    t.arg = upper;
    return append_test(s, row, t, true, inherited) && row->n != n;
}

/* A fixed third uses the offset calibrated at the written idle value.
   A plain third follows the chosen voice even at other idle values. */
static bool quotient(char *token, int16_t *point)
{
    if (!strcmp(token, "third")) {
        point[0] = CLARUS_VC_THIRD;
        return true;
    }
    if (!strncmp(token, "idle", 4) && (token[4] == '+' || token[4] == '-')) {
        long long amount;
        if (token[5] < '0' || token[5] > '9' || !clarus_datac_int(token + 5, 1, 100, &amount))
            return false;
        point[0] = CLARUS_VC_LIN | (CLARUS_VC_IDLE_BASE << 4);
        point[1] = (int16_t)(token[4] == '-' ? -amount : amount);
        return true;
    }
    bool third = !strncmp(token, "third(", 6);
    size_t n = strlen(token);
    long long value;
    if (!n || (!third && strncmp(token, "tilt(", 5)) || token[n - 1] != ')')
        return false;
    token[n - 1] = 0;
    if (!clarus_datac_int(token + (third ? 6 : 5), third ? 3 : 1, third ? 100 : INT16_MAX, &value))
        return false;
    if (third) {
        point[0] = CLARUS_VC_LIN | (CLARUS_VC_IDLE_BASE << 4);
        point[1] = (int16_t)(value / 3 - value);
    } else {
        point[0] = CLARUS_VC_LIN;
        point[2] = (int16_t)value;
    }
    return true;
}

static bool level_offset(char *token, int16_t *value)
{
    size_t n = strlen(token);
    long long magnitude;
    if (n < 4 || (*token != '+' && *token != '-') || token[1] < '0' || token[1] > '9' ||
        strcmp(token + n - 2, "dB"))
        return false;
    token[n - 2] = 0;
    if (!clarus_datac_int(token + 1, 1, *token == '-' ? 32768 : INT16_MAX, &magnitude))
        return false;
    *value = (int16_t)(*token == '-' ? -magnitude : magnitude);
    return true;
}

/* A signed level adjusts the measured point. set(...) replaces it.
   The tilt term uses the same integer scaling as open quotient. */
static bool amplitude(char *token, int16_t *point)
{
    size_t n = strlen(token);
    long long value;
    bool full = !strncmp(token, "full-tilt(", 10);
    if (full || !strncmp(token, "tilt(", 5)) {
        char *end = strchr(token, ')');
        if (!end)
            return false;
        *end++ = 0;
        char *coefficient = token + (full ? 10 : 5);
        char *base = strchr(coefficient, '@');
        long long calibration = 0;
        if (base) {
            *base++ = 0;
            if (!clarus_datac_int(base, 1, INT16_MAX, &calibration))
                return false;
        }
        if (!clarus_datac_int(coefficient, -60, 60, &value) || !value)
            return false;
        point[0] = CLARUS_VC_LIN | (full ? CLARUS_VC_TILT_11K << 4 : 0);
        if (*end) {
            if (base || !level_offset(end, point + 1))
                return false;
        } else {
            /* Round the calibration independently of the live voice term. */
            long long offset = calibration * value / 40;
            if (offset < INT16_MIN || offset > INT16_MAX)
                return false;
            point[1] = (int16_t)offset;
        }
        point[2] = (int16_t)value;
        return true;
    }
    if (n <= 7 || strncmp(token, "set(", 4) || strcmp(token + n - 3, "dB)")) {
        point[0] = CLARUS_VC_LIN;
        return level_offset(token, point + 1);
    }
    token[n - 3] = 0;
    if (!clarus_datac_int(token + 4, 0, INT16_MAX, &value))
        return false;
    point[0] = CLARUS_VC_ABS;
    point[1] = (int16_t)value;
    return true;
}

/* At idle zero, both modifiers supply the written value. At nonzero
   idle only a floor still affects the result. The third operand holds
   either that level or a tilt coefficient, never both. */
static bool idle_level(char *token, int16_t *point)
{
    static const struct { const char *name; int flag; } bases[] = {
        { "idle-from(10dB)", CLARUS_VC_IDLE_LOW },
        { "nonzero-idle", CLARUS_VC_IDLE_ZERO },
        { "full-idle", CLARUS_VC_IDLE_11K },
        { "idle", 0 }
    };
    size_t i = 0;
    while (i < CLARUS_COUNT(bases) && strncmp(token, bases[i].name, strlen(bases[i].name)))
        i++;
    if (i == CLARUS_COUNT(bases))
        return amplitude(token, point);
    int flags = CLARUS_VC_IDLE_BASE | bases[i].flag;
    token += strlen(bases[i].name);
    if (!strncmp(token, "+tilt(", 6)) {
        if (bases[i].flag || !amplitude(token + 1, point))
            return false;
        point[0] |= CLARUS_VC_IDLE_BASE << 4;
        return true;
    }
    char *mod = strchr(token, '@');
    if (mod) {
        if (bases[i].flag)
            return false;
        *mod++ = 0;
        bool floor = !strncmp(mod, "floor(", 6);
        if (!floor && strncmp(mod, "zero(", 5))
            return false;
        mod += floor ? 6 : 5;
        size_t n = strlen(mod);
        long long value;
        if (n < 4 || strcmp(mod + n - 3, "dB)"))
            return false;
        mod[n - 3] = 0;
        if (!clarus_datac_int(mod, 0, INT16_MAX, &value))
            return false;
        point[2] = (int16_t)value;
        flags |= floor ? CLARUS_VC_FLOOR : CLARUS_VC_IDLE_OWN;
    }
    point[0] = (int16_t)(CLARUS_VC_LIN | (flags << 4));
    return !*token || level_offset(token, point + 1);
}

/* When full-rate tilt is positive, add the signed offset and a
   truncated tenth of the adjusted idle aspiration. At zero keep
   the measured point, even when the idle aspiration is nonzero. */
static bool breath(char *token, int16_t *point)
{
    size_t n = strlen(token);
    if (n < 10 || strcmp(token + n - 2, "))"))
        return false;
    token[n - 2] = 0;
    char *offset = token + 7;
    char *idle = strstr(offset, "+tenth(idle");
    if (!idle)
        return false;
    *idle = 0;
    idle += strlen("+tenth(idle");
    point[0] = CLARUS_VC_BREATH;
    return level_offset(offset, point + 1) && (!*idle || level_offset(idle, point + 2));
}

enum point_kind {
    NO_SEQUENCE, UPPER, OPEN_QUOTIENT, IRREGULARITY, FRICATION, TOTAL_FRICATION, VOICING, SPECTRAL_TILT, ASPIRATION
};

static enum point_kind sequence_kind(const char *name)
{
    if (!strcmp(name, "F4.voice") || !strcmp(name, "F5.voice"))
        return UPPER;
    if (!strcmp(name, "OQ.voice"))
        return OPEN_QUOTIENT;
    if (!strcmp(name, "DI.voice"))
        return IRREGULARITY;
    if (!strcmp(name, "AF.voice"))
        return TOTAL_FRICATION;
    if (!strcmp(name, "AH.voice"))
        return ASPIRATION;
    if (!strcmp(name, "AV.voice"))
        return VOICING;
    if (!strcmp(name, "TL.voice"))
        return SPECTRAL_TILT;
    if (name[0] == 'A')
        return FRICATION;
    return NO_SEQUENCE;
}

/* Point counts include repeats and points inherited from outer scopes. */
static const int point_limits[] = {
    [UPPER] = 2, [OPEN_QUOTIENT] = 4, [IRREGULARITY] = 4,
    [FRICATION] = 5, [TOTAL_FRICATION] = 6, [SPECTRAL_TILT] = 8,
    [VOICING] = DC_MAX_POINTS, [ASPIRATION] = DC_MAX_POINTS
};

static bool sequence(char *token, enum point_kind kind, dc_action *a)
{
    const int idle = CLARUS_VC_LIN | (CLARUS_VC_IDLE_BASE << 4);
    bool level = kind == FRICATION || kind == TOTAL_FRICATION || kind == VOICING;
    bool source = kind == SPECTRAL_TILT || kind == ASPIRATION;
    if ((kind == UPPER || level || source) && !strcmp(token, "shared")) {
        a->width = 0;
        return true;
    }
    int limit = point_limits[kind];
    a->width = 0;
    do {
        char *next = strchr(token, ',');
        if (next)
            *next++ = 0;
        char *times = strchr(token, '*');
        int repeat = 1;
        if (times) {
            long long count;
            if (times[1] < '1' || times[1] > '9' || !clarus_datac_int(times + 1, 2, limit, &count))
                return false;
            repeat = (int)count;
            *times = 0;
        }
        if (a->width / 3 + repeat > limit)
            return false;
        int16_t point[3] = { 0 };
        if (!strcmp(token, "keep"))
            point[0] = CLARUS_VC_KEEP;
        else if (kind == ASPIRATION && !strncmp(token, "breath(", 7)) {
            if (!breath(token, point))
                return false;
        } else if (source) {
            if (!idle_level(token, point))
                return false;
        } else if (level) {
            if (!amplitude(token, point))
                return false;
        } else if (!strcmp(token, "idle"))
            point[0] = (int16_t)idle;
        else if (kind == UPPER && !strcmp(token, "idle-capped"))
            point[0] = (int16_t)(idle | (CLARUS_VC_UNMAPPED << 4));
        else if (kind != OPEN_QUOTIENT || !quotient(token, point))
            return false;
        for (int i = 0; i < repeat; i++) {
            memcpy(a->values + a->width, point, sizeof point);
            a->width += 3;
        }
        token = next;
    } while (token);
    return true;
}

static bool action(char *token, const char *name, dc_action *a)
{
    enum point_kind kind = sequence_kind(name);
    if (kind != NO_SEQUENCE)
        return sequence(token, kind, a);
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
        bool idle = name[0] == 'B' && !strncmp(token, "idle", 4);
        if (idle)
            token += 4;
        long long hz;
        size_t n = strlen(token);
        if (n < 4 || (name[0] != 'F' && name[0] != 'B') ||
            (*token != '+' && *token != '-') || strcmp(token + n - 2, "Hz"))
            return false;
        token[n - 2] = 0;
        if (!clarus_datac_int(token + 1, 1, *token == '-' ? 32768 : 32767, &hz))
            return false;
        form = CLARUS_VC_LIN | (idle ? CLARUS_VC_IDLE_BASE << 4 : 0);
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

static dc_select *begin(clarus_datac *dc, const clarus_datac_file *f, int line, char *name, bool shaped,
                        dc_select **list)
{
    static const char *const tracks[] = { "FNP", "FNZ", "OQ", "DI", "F4", "F5", "B1", "B2", "B3", "B4", "B5",
                                         "A2F", "A3F", "A4F", "A5F", "AF", "AV", "TL", "AH", NULL };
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
    for (dc_select *s = *list; s; s = s->next)
        if (!strcmp(s->name, output))
            return NULL;
    dc_select *s = clarus_datac_alloc(dc, sizeof *s);
    s->dc = dc;
    s->file = f;
    s->shaped = shaped;
    s->level = value;
    s->name = clarus_datac_strdup(dc, output);
    s->line = line;
    s->next = *list;
    *list = s;
    return s;
}

/* A recurring first-bandwidth calibration. The small and whisper
   classes reduce the idle value by two thirds of the regular shift.
   Compile both exact values so the runtime needs no arithmetic. */
static bool narrow(dc_select *s, unsigned r, char *arg)
{
    size_t n = strlen(arg);
    long long hz;
    if (strcmp(s->name, "B1.voice") || r + 1 >= UINT16_MAX || n < 13 || strcmp(arg + n - 5, "Hz)*2"))
        return false;
    arg[n - 5] = 0;
    if (!clarus_datac_int(arg + 7, 1, 32768, &hz) || hz % 3)
        return false;
    s->rules[r + 1] = s->rules[r];
    dc_predicate regular = { .name = "v_class", .op = CLM_N_LT, .arg = 2 };
    if (!add_test(s, &s->rules[r], regular, true) ||
        (s->rules[r + 1].n && !add_test(s, &s->rules[r + 1], regular, false)))
        return false;
    for (unsigned j = 0; j < 2; j++) {
        dc_action *a = &s->actions[r + j];
        a->width = 6;
        a->values[0] = a->values[3] = CLARUS_VC_LIN | (CLARUS_VC_IDLE_BASE << 4);
        a->values[1] = a->values[4] = (int16_t)(j ? -(hz / 3 * 2) : -hz);
    }
    return true;
}

/* A scope adds its conditions to each enclosed row. It costs no
   stack or control instructions at synthesis time. Each nested
   scope must add at least one new predicate. */
enum { MAX_COLUMNS = 4, MAX_BANDS = 9 };

typedef struct scope {
    struct scope *parent;
    dc_clause prefix[MAX_BANDS];
    unsigned first;
    char *surround;
    int line;
    bool closed;
} scope;

/* Resolve the gap in a sequence such as keep*4,...,idle*2 when
   leaving the scope. This also covers nested scopes and patterns.
   An empty action delegates the whole track and cannot fill a gap. */
static bool surround_points(dc_select *s, unsigned first, char *token)
{
    enum point_kind kind = sequence_kind(s->name);
    char *gap = strstr(token, "...");
    dc_action left = { 0 }, right = { 0 };
    if (kind == NO_SEQUENCE || !gap)
        return false;
    if (gap != token) {
        if (gap[-1] != ',')
            return false;
        gap[-1] = 0;
        if (!sequence(token, kind, &left) || !left.width)
            return false;
    }
    if (gap[3] && (gap[3] != ',' || !sequence(gap + 4, kind, &right) || !right.width))
        return false;
    if (!left.width && !right.width)
        return false;
    for (unsigned j = first; j < s->header.rules; j++) {
        dc_action *a = &s->actions[j];
        int width = left.width + a->width + right.width;
        if (!a->width || width > 3 * point_limits[kind])
            return false;
        size_t unit = sizeof *a->values;
        memmove(a->values + left.width, a->values, unit * a->width);
        memcpy(a->values, left.values, unit * left.width);
        memcpy(a->values + left.width + a->width, right.values, unit * right.width);
        a->width = width;
    }
    return true;
}

/* Expand a named decision at its point of use. Keep the original
   row locations so inspection still points to the actions. */
typedef struct pattern {
    struct pattern *next;
    const char *name;
    dc_select *columns;
    bool closed;
} pattern;

static pattern *find_pattern(pattern *p, const char *name)
{
    while (p && strcmp(p->name, name))
        p = p->next;
    return p;
}

/* Only sound predicates can move. A shifted test must still name a
   sound in the feature window, from two back to three ahead. */
static bool shift_sound(dc_predicate *t, int shift)
{
    for (int i = 0; i < 6; i++)
        if (!strcmp(fields[i].feature, t->name) && i + shift >= 0 && i + shift < 6) {
            t->name = fields[i + shift].feature;
            return true;
        }
    return false;
}

static void reserve_rows(dc_select *s, unsigned need)
{
    if (need <= s->rule_cap)
        return;
    unsigned cap = s->rule_cap ? s->rule_cap * 2 : 8;
    if (cap < need)
        cap = need;
    dc_clause *rules = clarus_datac_alloc(s->dc, cap * sizeof *rules);
    dc_action *actions = s->result == DC_RECORD ? clarus_datac_alloc(s->dc, cap * sizeof *actions) : NULL;
    int *lines = clarus_datac_alloc(s->dc, cap * sizeof *lines);
    if (s->header.rules) {
        memcpy(rules, s->rules, s->header.rules * sizeof *rules);
        if (actions)
            memcpy(actions, s->actions, s->header.rules * sizeof *actions);
        memcpy(lines, s->lines, s->header.rules * sizeof *lines);
    }
    s->rules = rules;
    s->actions = actions;
    s->lines = lines;
    s->rule_cap = cap;
}

static bool apply_pattern(const pattern *p, dc_select *dst, const dc_clause *prefix, int shift)
{
    const dc_select *src = p->columns;
    while (src && dst->result != DC_COUNT && !dc_ranked(dst) && strcmp(src->name, dst->name))
        src = src->next;
    if (!src || dst->header.rules + src->header.rules > UINT16_MAX)
        return false;
    reserve_rows(dst, dst->header.rules + src->header.rules);
    for (const dc_decline_run *run = src->runs; run; run = run->next) {
        dc_decline_run *copy = clarus_datac_alloc(dst->dc, sizeof *copy);
        *copy = *run;
        copy->row += dst->header.rules;
        copy->next = dst->runs;
        dst->runs = copy;
    }
    for (unsigned i = 0; i < src->header.rules; i++) {
        unsigned r = dst->header.rules++;
        dc_clause *row = dst->rules + r;
        if (prefix)
            *row = *prefix;
        for (unsigned j = 0; j < src->rules[i].n; j++) {
            unsigned op = src->rules[i].ops[j];
            dc_predicate t = src->tests[op & DC_TEST_ID];
            if ((shift && !shift_sound(&t, shift)) || !add_test(dst, row, t, !(op & DC_NEGATE)))
                return false;
        }
        if (dst->result == DC_COUNT || dst->result == DC_HEIGHT)
            row->result = src->rules[i].result;
        else
            dst->actions[r] = src->actions[i];
        dst->lines[r] = src->lines[i];
    }
    return true;
}

enum dc_section_kind dc_timing_section(const char *name)
{
    if (!strcmp(name, "pauses")) return DC_PAUSES;
    if (!strcmp(name, "transitions")) return DC_TRANSITIONS;
    if (!strcmp(name, "pieces")) return DC_PIECES;
    return DC_ADJUSTMENTS;
}

static dc_select *scalar_program(clarus_datac *dc, const clarus_datac_file *f, int line,
                                 const char *name, int32_t unit, enum dc_section_kind section)
{
    static const struct {
        enum dc_section_kind section;
        const char *word, *output;
        int result;
        bool scaled;
    } programs[] = {
        { DC_PAUSES, "closing", "pause.lead", DC_LENGTH, true },
        { DC_PAUSES, "punctuation", "pause.mark", DC_LENGTH, true },
        { DC_PAUSES, "boundary", "pause.nominal", DC_LENGTH, false },
        { DC_PAUSES, "voice-change", "pause.voice", DC_LENGTH, false },
        { DC_TRANSITIONS, "transition-parts", "split", DC_SPLIT, false },
        { DC_TRANSITIONS, "transition-target", "lead.target", DC_TARGET, false },
        { DC_PIECES, "release", "tail", DC_LENGTH, true },
        { DC_RHYTHM, "transition", "lead", DC_DURATION, true },
        { DC_RHYTHM, "consonant", "span", DC_DURATION, true },
        { DC_RHYTHM, "nucleus", "nucleus", DC_DURATION, true },
        { DC_OWNERSHIP, "ordinary", "d-o", DC_OWNER, false },
        { DC_OWNERSHIP, "nuclear", "d-n", DC_OWNER, false },
        { DC_OWNERSHIP, "nuclear-final", "d-nl", DC_OWNER, false },
        { DC_COUNTS, "ordinary", "count-o", DC_COUNT, false },
        { DC_COUNTS, "first", "count-f", DC_COUNT, false },
        { DC_COUNTS, "nuclear", "count-n", DC_COUNT, false },
        { DC_COUNTS, "final", "count-l", DC_COUNT, false },
        { DC_COUNTS, "nuclear-final", "count-nl", DC_COUNT, false },
        { DC_COUNTS, "only", "count-fl", DC_COUNT, false }
    };
    const char *output;
    int result = DC_RECORD;
    bool scaled = false;
    if (section == DC_PLACEMENT || section == DC_HEIGHTS) {
        result = section == DC_HEIGHTS ? DC_HEIGHT : DC_RECORD;
        output = dc_rank_output(dc, name, section == DC_HEIGHTS ? 'h' : 't');
        if (!output)
            return NULL;
    } else {
        size_t i = 0;
        while (i < CLARUS_COUNT(programs) && (programs[i].section != section || strcmp(programs[i].word, name)))
            i++;
        if (i == CLARUS_COUNT(programs))
            return NULL;
        output = programs[i].output;
        result = programs[i].result;
        scaled = programs[i].scaled;
    }
    bool pitch = section == DC_OWNERSHIP || section == DC_COUNTS || section == DC_PLACEMENT || section == DC_HEIGHTS;
    dc_select **list = pitch ? &dc->pitch_programs : &dc->timing_programs;
    for (dc_select *p = *list; p; p = p->next)
        if (!strcmp(output, p->name))
            return NULL;
    dc_select *s = clarus_datac_alloc(dc, sizeof *s);
    s->dc = dc;
    s->file = f;
    s->line = line;
    s->name = output;
    s->placement = section == DC_PLACEMENT;
    s->result = result;
    s->units = scaled ? unit : 1;
    s->next = *list;
    *list = s;
    return s;
}

/* Zero on the closing track asks the duration engine to consult
   punctuation. Never round a written time to the nearest model tick. */
static bool piece_length(const dc_select *s, char *word, uint32_t *value)
{
    bool closing = !strcmp(s->name, "pause.lead");
    bool release = !strcmp(s->name, "tail");
    if ((closing && !strcmp(word, "punctuation")) || (release && !strcmp(word, "none"))) {
        *value = 0;
        return true;
    }
    size_t n = strlen(word);
    if (n < 3 || strcmp(word + n - 2, "ms"))
        return false;
    word[n - 2] = 0;
    if (*word < '0' || *word > '9' || strspn(word, "0123456789.") != n - 2)
        return false;
    char *point = strchr(word, '.');
    int fraction = 0;
    if (point) {
        if (point[1] < '0' || point[1] > '9' || point[2])
            return false;
        fraction = point[1] - '0';
        *point = 0;
    }
    long long ms;
    if (!clarus_datac_int(word, 0, INT32_MAX, &ms))
        return false;
    int64_t deciticks = (int64_t)fraction * s->units;
    int64_t ticks = ms * s->units + deciticks / 10;
    if (deciticks % 10 || ticks > INT32_MAX || ((closing || release) && !ticks))
        return false;
    *value = (uint32_t)ticks;
    return true;
}

typedef struct length_name {
    struct length_name *next;
    const char *name;
    uint32_t value;
} length_name;

static length_name *find_length(length_name *names, const char *name)
{
    for (; names; names = names->next)
        if (!strcmp(name, names->name))
            return names;
    return NULL;
}

/* Both named lengths and contextual offsets use exact language ticks. */
static bool shifted_length(const dc_select *s, uint32_t base, bool subtract, char *amount, uint32_t *value)
{
    uint32_t delta;
    if (!piece_length(s, amount, &delta) || (subtract ? delta > base : delta > INT32_MAX - base))
        return false;
    *value = subtract ? base - delta : base + delta;
    return true;
}

/* A hyphen in a name is only a minus sign when a number follows it. */
static bool duration_value(const dc_select *s, length_name *names, char *word, uint32_t *value)
{
    if (*word >= '0' && *word <= '9')
        return piece_length(s, word, value);
    char *op = strchr(word, '+');
    if (!op) {
        op = strrchr(word, '-');
        if (op && (op[1] < '0' || op[1] > '9'))
            op = NULL;
    }
    bool subtract = op && *op == '-';
    if (op)
        *op++ = 0;
    length_name *base = find_length(names, word);
    if (!base)
        return false;
    if (op)
        return shifted_length(s, base->value, subtract, op, value);
    *value = base->value;
    return true;
}

/* One percentage point is 1/100 of a pitch window. Resolve the
   difference before emitting the two ordinary ranked-height answers.
   The condition is last so the two branches retain their entry order. */
static bool height_step(dc_select *s, const clarus_datac_file *f, unsigned r, int line,
                        char **answer, dc_group *groups)
{
    char *op = answer[1];
    size_t n = strlen(op);
    if (r + 1 >= UINT16_MAX || strcmp(f->kind_arg, "percent") ||
        n < 4 || (*op != '+' && *op != '-') || strcmp(op + n - 2, "pp") ||
        strspn(op + 1, "0123456789") != n - 3)
        return false;
    op[n - 2] = 0;
    long long delta;
    dc_clause *row = s->rules + r;
    row[1] = *row;
    if (!clarus_datac_int(op + 1, 1, 2 * INT16_MAX, &delta) ||
        !dc_height_action(f, answer, 1, 1, 0, false, NULL, &row[1].result))
        return false;
    long long selected = (int32_t)row[1].result + (*op == '-' ? -delta : delta);
    if (selected < -INT16_MAX || selected > INT16_MAX)
        return false;
    row->result = (uint32_t)selected;
    dc_predicate t = { 0 };
    bool yes;
    int upper = INT32_MIN;
    if (!condition(s->dc, groups, answer[3], &t, &yes, &upper, DC_HEIGHTS) || !add_test(s, row, t, yes))
        return false;
    if (upper != INT32_MIN) {
        t.arg = upper;
        if (!add_test(s, row, t, true))
            return false;
    }
    s->lines[r + 1] = line;
    s->header.rules++;
    return true;
}

/* A named tonal curve varies over one coordinate. Preserve the
   surrounding conditions and the source line for every interpolated
   point. The final row inherits any fallback outside the role's valid
   geometry, just as a handwritten by-role clause would. */
static bool height_run(dc_select *s, unsigned r, int line, char **answer, int n, dc_decline *curves)
{
    bool lengths = !strcmp(answer[n - 2], "lengths");
    char *start = answer[n - 1], *end = strstr(start, "..");
    if (strcmp(s->file->kind_arg, "tonal") || (!lengths && strcmp(answer[n - 2], "positions")) || !end)
        return false;
    *end = 0;
    long long lo, hi;
    if (!clarus_datac_int(start, lengths ? 1 : 0, UINT16_MAX - 1, &lo) ||
        !clarus_datac_int(end + 2, lo + 1, UINT16_MAX, &hi) ||
        hi - lo >= CLM_EXT_SIGN || r + (unsigned)(hi - lo) >= UINT16_MAX)
        return false;
    dc_clause row = s->rules[r];
    if (!dc_height_action(s->file, answer, n - 3, 1, 0, false, curves, &row.result) || !(row.result >> 16))
        return false;
    dc_decline_run *run = clarus_datac_alloc(s->dc, sizeof *run);
    *run = (dc_decline_run){ s->runs, r, (int)lo, (int)hi, lengths };
    s->runs = run;
    reserve_rows(s, r + (unsigned)(hi - lo) + 1);
    for (int i = run->lo; i <= run->hi; i++, r++) {
        s->rules[r] = row;
        s->lines[r] = line;
        if (i < run->hi) {
            dc_predicate t = { .name = lengths ? "p_nsyl" : "syl_in_phrase", .op = CLM_N_LT, .arg = i + 1 };
            if (!add_test(s, &s->rules[r], t, true))
                return false;
            s->header.rules++;
        }
    }
    return true;
}

/* Share a measured timing contrast across different base lengths. The
   predicate is interned at the use site, just like an inline condition. */
typedef struct duration_change {
    struct duration_change *next;
    const char *name;
    dc_predicate test;
    int upper;
    bool yes;
    int32_t shift;
    uint32_t num, den;
} duration_change;

static duration_change *find_change(duration_change *changes, const char *name)
{
    for (; changes; changes = changes->next)
        if (!strcmp(changes->name, name))
            return changes;
    return NULL;
}

static bool read_change(dc_select *s, duration_change *change, char *amount, char *test, dc_group *groups)
{
    if (*amount == '*') {
        char *slash = strchr(++amount, '/');
        if (!slash)
            return false;
        *slash++ = 0;
        long long num, den;
        if (amount[strspn(amount, "0123456789")] || slash[strspn(slash, "0123456789")] ||
            !clarus_datac_int(amount, 1, INT32_MAX, &num) || !clarus_datac_int(slash, 1, INT32_MAX, &den))
            return false;
        change->num = (uint32_t)num;
        change->den = (uint32_t)den;
    } else {
        uint32_t ticks;
        if ((*amount != '+' && *amount != '-') || !piece_length(s, amount + 1, &ticks))
            return false;
        change->shift = *amount == '-' ? -(int32_t)ticks : (int32_t)ticks;
    }
    change->upper = INT32_MIN;
    return condition(s->dc, groups, test, &change->test, &change->yes, &change->upper, DC_RHYTHM);
}

/* A contextual adjustment supplies both outcomes. Keep the unmodified
   duration in the second row, which wins if the extra test fails. */
static bool duration_action(dc_select *s, length_name *names, unsigned r, int line,
                            char **answer, const duration_change *change)
{
    char *token = answer[0];
    if (!change && strncmp(token, "by-head(", 8))
        return duration_value(s, names, token, &s->rules[r].result);
    if (r + 1 >= UINT16_MAX)
        return false;
    dc_clause *row = s->rules + r;
    row[1] = *row;
    dc_predicate cut = { 0 };
    bool yes = true;
    int upper = INT32_MIN;
    if (change) {
        if (!duration_value(s, names, token, &row[1].result))
            return false;
        /* Operands are at most INT32_MAX. Round once to a language tick,
           with halves going to the longer duration. */
        int64_t base = row[1].result;
        int64_t result = change->den ? (base * change->num + change->den / 2) / change->den
                                     : base + change->shift;
        if (result < 0 || result > INT32_MAX)
            return false;
        row->result = (uint32_t)result;
        cut = change->test;
        yes = change->yes;
        upper = change->upper;
    } else {
        char *small = token + 8;
        char *large = strchr(small, ',');
        size_t n = strlen(token);
        if (!large || token[n - 1] != ')')
            return false;
        token[n - 1] = 0;
        *large++ = 0;
        cut = (dc_predicate){ .name = "v_head", .op = CLM_N_LT, .arg = 65 };
        if (!duration_value(s, names, small, &row->result) ||
            !duration_value(s, names, large, &row[1].result))
            return false;
    }
    if (!add_condition(s, row, cut, yes, upper, row->n))
        return false;
    s->lines[r + 1] = line;
    s->header.rules++;
    return true;
}

/* The pause and local feature vectors name the two immediate neighbors
   differently. In source, after and before always refer to the same sides. */
static const char *pause_feature(const char *name)
{
    if (!strcmp(name, "snd_prev")) return "prev_snd";
    if (!strcmp(name, "snd_next")) return "next_snd";
    if (!strcmp(name, "stress_prev")) return "prev_stress";
    if (!strcmp(name, "cls_prev")) return "prev_cls";
    return name;
}

static bool is_formant(const char *name)
{
    return name[0] == 'F' && name[1] >= '1' && name[1] <= '5' && !name[2];
}

/* Remove the final comma and positive millisecond threshold of a call. */
static int take_minimum(char *token)
{
    char *cut = strrchr(token, ',');
    if (!cut)
        return 0;
    *cut++ = 0;
    size_t n = strlen(cut);
    if (n < 4 || strcmp(cut + n - 3, "ms)"))
        return 0;
    cut[n - 3] = 0;
    long long ms;
    return clarus_datac_int(cut, 1, INT16_MAX, &ms) ? (int)ms : 0;
}

/* These measured envelopes change only their first time. For a duration
   below the threshold start at A. Otherwise start 1 ms after S.
   Retain the tested duration and both time forms for diagnostic probes. */
static bool timed_attack(dc_select *s, unsigned r, int line, const dc_timed_level *levels,
                         char **words, int n)
{
    char *part = words[1] + 7;
    int ms = take_minimum(part);
    if (!ms || r + 1 >= UINT16_MAX)
        return false;
    dc_predicate cut = { .op = CLM_N_LT, .arg = ms };
    if (!strcmp(part, "transition"))
        cut.name = "lead";
    else if (!strcmp(part, "interior"))
        cut.name = "interior";
    else if (!strcmp(part, "duration"))
        cut.name = "dur";
    else
        return false;

    /* Parse the levels and all subsequent times only once. */
    memcpy(words[1], "A", 2);
    if (!dc_timed_action(&s, 1, r, line, levels, words, n, true))
        return false;
    dc_action *a = &s->actions[r];
    if (a->width < 2)
        return false;
    s->rules[r + 1] = s->rules[r];
    if (!add_test(s, &s->rules[r], cut, true))
        return false;
    a[1] = *a;
    size_t bytes = (size_t)(a->width - 1) * sizeof *a->points;
    a[1].points = clarus_datac_alloc(s->dc, bytes);
    memcpy(a[1].points, a->points, bytes);
    a[1].points[0] = (clarus_clm_tform){ CLARUS_AN_S, CLARUS_AN_S, 0, 1, 1 };
    s->lines[r + 1] = line;
    s->header.rules++;
    return true;
}

static bool short_glide(dc_select *s, unsigned r, int ms)
{
    dc_action *a = &s->actions[r];
    if (a->values[1] == a->values[2])
        return false;
    int32_t sum = (int32_t)a->values[1] + a->values[2];
    a->values[1] = a->values[2] = (int16_t)(sum / 2);
    dc_predicate short_part = { .name = "interior", .op = CLM_N_LT, .arg = ms };
    return add_test(s, &s->rules[r], short_part, true);
}

/* Short interiors collapse a measured glide to its mean. Emit the
   threshold first so the original condition still supplies the long
   case, including an unconditional fallback at the end of the level. */
static bool formant_glide(dc_select *s, unsigned r, char *token, const dc_frequency *frequencies)
{
    int ms = take_minimum(token);
    if (!ms || r + 1 >= UINT16_MAX || !dc_formant_level(s->actions + r, token, frequencies))
        return false;
    s->actions[r + 1] = s->actions[r];
    s->rules[r + 1] = s->rules[r];
    return short_glide(s, r, ms);
}

/* A voice uses four formants at 8 kHz, five otherwise, minus one for
   a small head (fill_local_more). Expand the two comparisons in their
   original order, including for independent diagnostic inputs. A short
   glide uses the ordinary mean only after the under-four case. */
static bool reduced_formants(dc_select *s, unsigned r, int line, char *token, bool alternate,
                             int part, const dc_frequency *frequencies)
{
    dc_action pair[2] = { 0 };
    int ms = 0;
    if (alternate) {
        if (!strncmp(token, "glide(", 6)) {
            token += 6;
            if (!(ms = take_minimum(token)))
                return false;
        }
        if (!dc_formant_alternate(pair, token, frequencies, part, false))
            return false;
    } else {
        char *at = strchr(token, '@');
        if (at) {
            *at++ = 0;
            if (!dc_band_span(pair, at))
                return false;
        }
        if (!dc_formant_level(pair, token, frequencies))
            return false;
    }

    unsigned second = r + 1 + (ms != 0);
    unsigned last = second + alternate;
    if (last >= UINT16_MAX)
        return false;
    for (unsigned i = r + 1; i <= last; i++) {
        s->rules[i] = s->rules[r];
        s->lines[i] = line;
    }
    s->actions[r] = s->actions[second] = pair[0];
    if (alternate)
        s->actions[last] = pair[1];
    dc_predicate nf = { .name = "v_nf", .op = CLM_N_LT, .arg = 4 };
    dc_predicate rate = { .name = "v_rate8k", .op = CLM_N_EQ, .arg = 0 };
    if (!add_test(s, &s->rules[r], nf, true))
        return false;
    if (ms) {
        s->actions[r + 1] = pair[1];
        if (!short_glide(s, r + 1, ms))
            return false;
    }
    nf.arg = 5;
    if (!add_test(s, &s->rules[second], nf, true) ||
        !add_test(s, &s->rules[second], rate, true))
        return false;
    s->header.rules += last - r;
    return true;
}

static dc_select *begin_track(clarus_datac *dc, const clarus_datac_file *f, int line,
                             const char *name, dc_select **list)
{
    for (dc_select *p = *list; p; p = p->next)
        if (!strcmp(p->name, name))
            return NULL;
    dc_select *s = clarus_datac_alloc(dc, sizeof *s);
    s->dc = dc;
    s->file = f;
    s->name = name;
    s->line = line;
    s->next = *list;
    *list = s;
    return s;
}

/* Every track needs both decisions. Coalesce their test dictionaries
   and keep the original line of each answer for inspection. */
static int join_bands(clarus_datac *dc, const clarus_datac_file *f, dc_select *levels, dc_select *spans)
{
    while (levels) {
        dc_select *s = levels;
        levels = s->next;
        dc_select **link = &spans;
        while (*link && strcmp(s->name, (*link)->name))
            link = &(*link)->next;
        dc_select *span = *link;
        if (!span || span->header.rules + s->header.rules > UINT16_MAX) {
            clarus_datac_error(dc, f, s->line, "missing or oversized span for %s", s->name);
            return -1;
        }
        *link = span->next;
        s->shaped = true;
        s->band = clarus_datac_alloc(dc, sizeof *s->band);
        s->band->split = s->header.rules;
        reserve_rows(s, s->header.rules + span->header.rules);
        for (unsigned j = 0; j < span->header.rules; j++) {
            unsigned r = s->header.rules++;
            const dc_clause *src = span->rules + j;
            for (unsigned k = 0; k < src->n; k++) {
                unsigned op = src->ops[k];
                if (!add_test(s, &s->rules[r], span->tests[op & DC_TEST_ID], !(op & DC_NEGATE))) {
                    clarus_datac_error(dc, f, span->lines[j], "too many band conditions");
                    return -1;
                }
            }
            s->actions[r] = span->actions[j];
            s->lines[r] = span->lines[j];
        }
        s->next = dc->adjustments;
        dc->adjustments = s;
    }
    if (spans) {
        clarus_datac_error(dc, f, spans->line, "missing level for %s", spans->name);
        return -1;
    }
    return 0;
}

static int parse_programs(clarus_datac *dc, const clarus_datac_file *f, int first, int32_t unit, enum dc_section_kind section)
{
    dc_group *groups = NULL;
    dc_span *spans = NULL;
    length_name *lengths = NULL;
    duration_change *changes = NULL;
    scope *current = NULL;
    pattern *patterns = NULL;
    bool defining = false, started = false;
    bool scalar = section != DC_ADJUSTMENTS;
    bool contour = section == DC_COUNTS || section == DC_PLACEMENT || section == DC_HEIGHTS;
    bool pitch = section == DC_OWNERSHIP || contour;
    dc_select *tracks[MAX_BANDS];
    dc_select *band_levels = NULL, *band_spans = NULL;
    dc_select *profiles = NULL;
    dc_decline *curves = NULL;
    bool profile = false;
    bool band_span = false;
    dc_frequency *frequencies = NULL;
    bool tilt = section == DC_TILT;
    bool excitation = section == DC_EXCITATION;
    bool db = tilt || excitation || section == DC_FRICATION;
    bool timed = db || section == DC_GLOTTAL;
    dc_timed_level *levels = NULL;
    int count = 0;
    dc_alternatives arms = { 0 };
    for (int i = first; i < f->nline; i += !arms.next) {
        int line = f->line[i].no;
        char *w[128];
        int n = dc_rule_words(dc, &arms, f->line[i].text, w, CLARUS_COUNT(w));
        if (!n || (n > 0 && *w[0] == '#'))
            continue;
        if (n < 0)
            goto bad;
        if (!count && !pitch && !strcmp(w[0], "group")) {
            if (!define_group(dc, &groups, w, n))
                goto bad;
            continue;
        }
        if (!count && section == DC_PLACEMENT && !strcmp(w[0], "span")) {
            if (!dc_define_span(dc, &spans, w, n))
                goto bad;
            continue;
        }
        if (!count && contour && (!strcmp(w[0], "classes") || !strcmp(w[0], "levels"))) {
            if (!pitch_group(dc, &groups, w, n))
                goto bad;
            continue;
        }
        if (!count && timed) {
            static const char *const source[] = { "OQ", "DI", NULL };
            static const char *const noise[] = { "A1F", "A2F", "A3F", "A4F", "A5F", "AB", NULL };
            const char *keyword = tilt ? "tilt" : excitation ? "excitation" : db ? "frication" : "glottal";
            int columns = (tilt || excitation) ? 1 : db ? DC_LEVEL_COLUMNS : 2;
            if (strcmp(w[0], keyword) || n < 2 || n > columns + 1)
                goto bad;
            levels = NULL;
            count = n - 1;
            for (int j = 0; j < count; j++) {
                const char *name = w[j + 1];
                bool allowed = tilt ? !strcmp(name, "TL") :
                               excitation ? !strcmp(name, "AH") || !strcmp(name, "AV") :
                               db ? dc_name_find(noise, name) >= 0 || (count == 1 && !strcmp(name, "AF")) :
                               dc_name_find(source, name) >= 0;
                if (!allowed)
                    goto bad;
                dc_select *s = begin_track(dc, f, line, name, &dc->adjustments);
                if (!s)
                    goto bad;
                s->shaped = s->timed = true;
                tracks[j] = s;
            }
            started = true;
            continue;
        }
        if (!count && section == DC_BANDS && !strcmp(w[0], "frequency")) {
            if (!dc_frequency_add(dc, &frequencies, w, n))
                goto bad;
            continue;
        }
        if (!count && section == DC_BANDS) {
            band_span = !strcmp(w[0], "span");
            if ((!band_span && strcmp(w[0], "level")) || n < 2 || n > MAX_BANDS + 1)
                goto bad;
            count = n - 1;
            for (int j = 0; j < count; j++) {
                static const char *const names[] = { "B1", "B2", "B3", "B4", "B5", "FNP", "FNZ", "F1", "F2", "F3", "F4", "F5", NULL };
                if (dc_name_find(names, w[j + 1]) < 0)
                    goto bad;
                tracks[j] = begin_track(dc, f, line, w[j + 1], band_span ? &band_spans : &band_levels);
                if (!tracks[j])
                    goto bad;
            }
            started = true;
            continue;
        }
        if (!count && section == DC_HEIGHTS && !strcmp(w[0], "decline")) {
            if (strcmp(f->kind_arg, "tonal") || n != 4 || !dc_define_decline(dc, &curves, w, line))
                goto bad;
            continue;
        }
        if (!count && section == DC_HEIGHTS && !strcmp(w[0], "contour")) {
            if (strcmp(f->kind_arg, "tonal") || n < 2 || n > MAX_COLUMNS + 1)
                goto bad;
            count = n - 1;
            for (int j = 0; j < count; j++) {
                const char *name = dc_rank_output(dc, w[1 + j], 'h');
                if (!name || !(tracks[j] = begin_track(dc, f, line, name, &profiles)))
                    goto bad;
                tracks[j]->result = DC_HEIGHT;
            }
            profile = true;
            continue;
        }
        if (!count && scalar && !(contour && !strcmp(w[0], "pattern"))) {
            enum dc_section_kind next = dc_timing_section(w[0]);
            if (n == 1 && next > section && started) {
                section = next;
                started = false;
                continue;
            }
            if (n > (contour ? MAX_COLUMNS : 1))
                goto bad;
            for (int j = 0; j < n; j++) {
                if (!(tracks[j] = scalar_program(dc, f, line, w[j], unit, section)))
                    goto bad;
                tracks[j]->curves = curves;
                dc_select **link = &profiles;
                while (*link && strcmp((*link)->name, tracks[j]->name))
                    link = &(*link)->next;
                if (*link) {
                    tracks[j]->contour = *link;
                    *link = (*link)->next;
                    tracks[j]->contour->next = NULL;
                }
            }
            started = true;
            lengths = NULL;
            count = n;
            continue;
        }
        if (!count && !strcmp(w[0], "pattern")) {
            if ((contour ? n != 2 : n < 3 || n > MAX_COLUMNS + 2) || find_pattern(patterns, w[1]))
                goto bad;
            pattern *p = clarus_datac_alloc(dc, sizeof *p);
            p->name = w[1];
            p->next = patterns;
            patterns = p;
            defining = true;
            current = clarus_datac_alloc(dc, sizeof *current);
            if (contour) {
                dc_select *s = clarus_datac_alloc(dc, sizeof *s);
                s->dc = dc;
                s->name = p->name;
                s->file = f;
                s->line = line;
                s->placement = section == DC_PLACEMENT;
                s->result = s->placement ? DC_RECORD : section == DC_HEIGHTS ? DC_HEIGHT : DC_COUNT;
                p->columns = tracks[0] = s;
                count = 1;
                continue;
            }
            count = n - 2;
            for (int j = 0; j < count; j++)
                if (!(tracks[j] = begin(dc, f, line, w[j + 2], false, &p->columns)))
                    goto bad;
            continue;
        }
        bool shaped = !strcmp(w[0], "hold");
        if (!count && n >= 2 && (shaped ? n <= 4 : !strcmp(w[0], "adjust") && n <= MAX_COLUMNS + 1)) {
            count = n - 1;
            for (int j = 0; j < count; j++)
                if (!(tracks[j] = begin(dc, f, line, w[j + 1], shaped, &dc->adjustments)))
                    goto bad;
            continue;
        }
        if (!count)
            goto bad;
        unsigned r = tracks[0]->header.rules;
        if (timed && !strcmp(w[0], "level")) {
            if (r || current || !dc_timed_level_add(tracks[0], &levels, w, n, count, db))
                goto bad;
            continue;
        }
        if (section == DC_RHYTHM && !strcmp(w[0], "adjustment")) {
            if (n != 5 || current || r || strcmp(w[3], "if") || find_length(lengths, w[1]) ||
                find_change(changes, w[1]) || *w[1] < 'a' || *w[1] > 'z' ||
                w[1][strspn(w[1], "abcdefghijklmnopqrstuvwxyz-")])
                goto bad;
            duration_change *c = clarus_datac_alloc(dc, sizeof *c);
            if (!read_change(tracks[0], c, w[2], w[4], groups))
                goto bad;
            c->name = w[1];
            c->next = changes;
            changes = c;
            continue;
        }
        if ((tracks[0]->result == DC_LENGTH || section == DC_RHYTHM) && !strcmp(w[0], "length")) {
            if (n != 3 || current || r || find_length(lengths, w[1]) || find_change(changes, w[1]) ||
                !strcmp(w[1], "punctuation") ||
                !strcmp(w[1], "none") ||
                *w[1] < 'a' || *w[1] > 'z' ||
                w[1][strspn(w[1], section == DC_RHYTHM ? "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_@~:"
                                                       : "abcdefghijklmnopqrstuvwxyz-")])
                goto bad;
            length_name *l = clarus_datac_alloc(dc, sizeof *l);
            if (!piece_length(tracks[0], w[2], &l->value) || !l->value)
                goto bad;
            l->name = w[1];
            l->next = lengths;
            lengths = l;
            continue;
        }
        if (!strcmp(w[0], "end")) {
            if (n != 1 || !current || current->first == r)
                goto bad;
            if (current->surround && !surround_points(tracks[0], current->first, current->surround)) {
                line = current->line;
                goto bad;
            }
            if (!current->parent && defining) {
                patterns->closed = current->closed;
                defining = false;
                count = 0;
            }
            current = current->parent;
            continue;
        }
        if ((current && current->closed) || r == UINT16_MAX)
            goto bad;
        if (!strcmp(w[0], "apply")) {
            if (profile || (scalar && (!contour || n != 2)))
                goto bad;
            long long shift = 0;
            int end = n;
            if (n >= 4 && !strcmp(w[n - 2], "->")) {
                if (count != 1)
                    goto bad;
                end -= 2;
            }
            if (end != 2 && (end != 4 || strcmp(w[2], "at") || !clarus_datac_int(w[3], -2, 3, &shift)))
                goto bad;
            pattern *p = find_pattern(patterns, w[1]);
            if (!p || defining || tracks[0]->shaped)
                goto bad;
            for (int j = 0; j < count; j++)
                if (!apply_pattern(p, tracks[j], current ? &current->prefix[j] : NULL, (int)shift))
                    goto bad;
            if (end < n && !surround_points(tracks[0], r, w[n - 1]))
                goto bad;
            /* An unconditional last row ends this scope. Otherwise
               a miss continues with the next row in the caller. */
            if (p->closed) {
                if (current)
                    current->closed = true;
                else
                    count = 0;
            }
            continue;
        }
        bool within = !strcmp(w[0], "within");
        bool last = !strcmp(w[0], "otherwise");
        bool alternate = !strcmp(w[0], "alternate");
        int part = 0, tests_from = 1;
        char *base = NULL;
        bool reverse = false;
        int arrow = 1;
        while (arrow < n && strcmp(w[arrow], "->"))
            arrow++;
        duration_change local = { 0 };
        const duration_change *change = NULL;
        if (section == DC_RHYTHM && n == arrow + 5 && !strcmp(w[arrow + 3], "if")) {
            if (!read_change(tracks[0], &local, w[arrow + 2], w[arrow + 4], groups))
                goto bad;
            change = &local;
        } else if (section == DC_RHYTHM && n == arrow + 4 && !strcmp(w[arrow + 2], "with")) {
            change = find_change(changes, w[arrow + 3]);
            if (!change)
                goto bad;
        }
        if (alternate) {
            const char *name = tracks[0]->name;
            if (section != DC_BANDS || band_span || count != 1 || r + 1 >= UINT16_MAX ||
                !is_formant(name) || name[1] == '1' || arrow != n || n < 4)
                goto bad;
            if (strcmp(w[2], "when") && strcmp(w[2], "unless")) {
                if (n < 5 || (strcmp(w[1], "first") && strcmp(w[1], "last")))
                    goto bad;
                part = !strcmp(w[1], "first") ? 1 : 2;
                tests_from++;
            }
            base = w[tests_from++];
            reverse = !strcmp(w[tests_from], "unless");
            if (!reverse && strcmp(w[tests_from], "when"))
                goto bad;
            tests_from++;
            last = true;  /* This statement supplies both outcomes. */
        } else if (within) {
            if (arrow < 2 || (arrow != n && (scalar || arrow + 2 != n || count != 1 || tracks[0]->shaped)))
                goto bad;
        } else if (arrow + 1 >= n || (last ? arrow != 1 : (strcmp(w[0], "when") || arrow < 2)) ||
                   (!change && section != DC_PLACEMENT && section != DC_HEIGHTS && !tracks[0]->shaped &&
                    n - arrow - 1 != (section == DC_BANDS ? (band_span ? 1 : count) : scalar ? 1 : count))) {
            goto bad;
        }
        bool reduced = tests_from + 1 == arrow && !strcmp(w[tests_from], "formants=reduced");
        if (reduced) {
            if (section != DC_BANDS || band_span || count != 1 || within || reverse ||
                !is_formant(tracks[0]->name) || tracks[0]->name[1] == '1')
                goto bad;
            tests_from = arrow;
        }
        scope *child = within ? clarus_datac_alloc(dc, sizeof *child) : NULL;
        dc_clause *row[MAX_BANDS];
        for (int j = 0; j < count; j++) {
            if (!within)
                reserve_rows(tracks[j], r + (reduced ? 4 : 2));
            row[j] = within ? &child->prefix[j] : &tracks[j]->rules[r];
            if (current)
                *row[j] = current->prefix[j];
        }
        for (int k = tests_from; k < arrow; k++) {
            dc_predicate t = { 0 };
            bool yes;
            int upper = INT32_MIN;
            bool intervals = section == DC_PAUSES || section == DC_RHYTHM || section == DC_BANDS || timed || contour;
            if (!condition(dc, groups, w[k], &t, &yes, intervals ? &upper : NULL, section))
                goto bad;
            if (section == DC_PAUSES && strcmp(tracks[0]->name, "pause.lead"))
                t.name = pause_feature(t.name);
            for (int j = 0; j < count; j++) {
                unsigned inherited = current ? current->prefix[j].n : 0;
                if (!add_condition(tracks[j], row[j], t, yes, upper, inherited))
                    goto bad;
            }
        }
        if (within) {
            if (arrow != n)
                child->surround = w[arrow + 1];
            child->line = line;
            child->parent = current;
            child->first = r;
            current = child;
            continue;
        }
        if (timed) {
            char **answer = w + arrow + 1;
            int width = n - arrow - 1;
            if ((excitation || tilt) && width >= 2 && !strncmp(answer[1], "attack(", 7)) {
                if (count != 1 || !timed_attack(tracks[0], r, line, levels, answer, width))
                    goto bad;
            } else if (!dc_timed_action(tracks, count, r, line, levels, answer, width, db)) {
                goto bad;
            }
        } else if (tracks[0]->shaped && !hold(tracks, count, r, w + arrow + 1, n - arrow - 1)) {
            goto bad;
        }
        for (int j = 0; j < count; j++) {
            dc_select *s = tracks[j];
            if (section == DC_BANDS) {
                if (reduced) {
                    if (!reduced_formants(s, r, line, alternate ? base : w[arrow + 1],
                                          alternate, part, frequencies))
                        goto bad;
                } else if (alternate) {
                    if (!dc_formant_alternate(s->actions + r, base, frequencies, part, reverse))
                        goto bad;
                    if (current)
                        s->rules[r + 1] = current->prefix[j];
                    s->lines[r + 1] = line;
                    s->header.rules++;
                } else if (band_span) {
                    if (!dc_band_span(&s->actions[r], w[arrow + 1]))
                        goto bad;
                } else {
                    char *token = w[arrow + 1 + j];
                    char *at = strchr(token, '@');
                    if (at) {
                        *at++ = 0;
                        if (!dc_band_span(&s->actions[r], at))
                            goto bad;
                    }
                    dc_action *a = &s->actions[r];
                    bool formant = is_formant(s->name);
                    if (formant && s->name[1] != '5' && !strcmp(token, "omit")) {
                        if (at)
                            goto bad;
                        a->width = 1;    /* Only the index of the empty shape. */
                    } else if (formant) {
                        if (!strncmp(token, "glide(", 6)) {
                            if (count != 1 || !formant_glide(s, r, token + 6, frequencies))
                                goto bad;
                            s->lines[r + 1] = line;
                            s->header.rules++;
                        } else if (!dc_formant_level(a, token, frequencies)) {
                            goto bad;
                        }
                    } else {
                        if (!level(token, s->name, a->values + 1))
                            goto bad;
                        a->values[2] = a->values[1];
                    }
                }
            } else if (section == DC_PLACEMENT) {
                if (!dc_placement_action(&s->actions[r], spans, w + arrow + 1, n - arrow - 1))
                    goto bad;
            } else if (section == DC_COUNTS) {
                long long targets;
                if (!clarus_datac_int(w[arrow + 1], 0, CLM_MAX_COUNT, &targets))
                    goto bad;
                row[j]->result = (uint32_t)targets;
            } else if (section == DC_OWNERSHIP) {
                if (!strcmp(w[arrow + 1], "previous"))
                    row[j]->result = 1;
                else if (strcmp(w[arrow + 1], "current"))
                    goto bad;
            } else if (section == DC_TRANSITIONS) {
                bool split = s->result == DC_SPLIT;
                const char *value = w[arrow + 1];
                if (!strcmp(value, split ? "divided" : "on"))
                    row[j]->result = 1;
                else if (strcmp(value, split ? "single" : "off"))
                    goto bad;
            } else if (section == DC_HEIGHTS) {
                if (count == 1 && n >= arrow + 6 && !strcmp(w[n - 3], "for")) {
                    if ((!s->contour && !defining) || !height_run(s, r, line, w + arrow + 1, n - arrow - 1, curves))
                        goto bad;
                } else if (count == 1 && n == arrow + 5 && !strcmp(w[arrow + 3], "if")) {
                    if (!height_step(s, f, r, line, w + arrow + 1, groups))
                        goto bad;
                } else if (!dc_height_action(f, w + arrow + 1, n - arrow - 1, count, j, profile, curves, &row[j]->result)) {
                    goto bad;
                }
            } else if (section == DC_RHYTHM) {
                if (!duration_action(s, lengths, r, line, w + arrow + 1, change))
                    goto bad;
            } else if (scalar && !s->timed) {
                length_name *l = find_length(lengths, w[arrow + 1]);
                if (l)
                    row[j]->result = l->value;
                else if (!piece_length(s, w[arrow + 1], &row[j]->result))
                    goto bad;
            } else if (!s->shaped && !strncmp(w[arrow + 1 + j], "narrow(", 7)) {
                if (count != 1 || !narrow(s, r, w[arrow + 1]))
                    goto bad;
                s->lines[r + 1] = line;
                s->header.rules++;
            } else if (!s->shaped && !action(w[arrow + 1 + j], s->name, &s->actions[r])) {
                goto bad;
            }
            s->lines[r] = line;
            s->header.rules++;
        }
        if (last) {
            if (current)
                current->closed = true;
            else {
                if (timed)
                    for (int j = 0; j < count; j++)
                        if (!dc_timed_finish(tracks[j]))
                            goto bad;
                profile = false;
                count = 0;
            }
        }
        continue;
    bad:
        clarus_datac_error(dc, f, line, "%s", tilt ? "invalid tilt track, level, condition or time" :
                           excitation ? "invalid excitation track, level, condition or time" :
                           db ? "invalid frication track, level, condition or time" :
                           section == DC_GLOTTAL ? "invalid glottal track, level, condition or time" :
                           section == DC_BANDS ? "invalid acoustic band, condition, span or frequency" :
                           section == DC_HEIGHTS ? "invalid pitch height, condition or units" :
                           section == DC_PLACEMENT ? "invalid pitch placement, condition or time" :
                           section == DC_COUNTS ? "invalid pitch count rule, condition or target count" :
                           section == DC_OWNERSHIP ? "invalid pitch ownership rule, condition or syllable" :
                           section == DC_PIECES ? "invalid release rule, condition or length" :
                           section == DC_RHYTHM ? "invalid duration rule, condition or length" :
                           section == DC_TRANSITIONS ? "invalid transition rule, condition or result" :
                           section == DC_PAUSES ? "invalid pause rule, condition or length" :
                           "invalid voice adjustment, group or track");
        return -1;
    }
    for (dc_decline *c = curves; c; c = c->next)
        if (!c->used)
            clarus_datac_error(dc, f, c->line, "unused decline curve '%s'", c->name);
    if (profiles)
        clarus_datac_error(dc, f, profiles->line, "contour needs a following height program for %s", profiles->name);
    if (count || (scalar ? !started : !dc->adjustments))
        clarus_datac_error(dc, f, 0, "expected %s ending with otherwise", tilt ? "a tilt program" :
                           excitation ? "an excitation program" :
                           db ? "a frication program" :
                           section == DC_GLOTTAL ? "a glottal program" :
                           section == DC_BANDS ? "a level and span" :
                           section == DC_HEIGHTS ? "a pitch height" :
                           section == DC_PLACEMENT ? "a pitch placement" :
                           section == DC_COUNTS ? "a pitch count rule" :
                           section == DC_OWNERSHIP ? "a pitch ownership rule" : scalar ? "a timing rule" : "an adjustment");
    if (section == DC_BANDS && !dc->nerror)
        return join_bands(dc, f, band_levels, band_spans);
    return dc->nerror ? -1 : 0;
}

int dc_parse_scalar(clarus_datac *dc, const clarus_datac_file *f, int first, int32_t unit, enum dc_section_kind section)
{
    int rc = parse_programs(dc, f, first, unit, section);
    if (rc < 0 && (section == DC_OWNERSHIP || section == DC_COUNTS || section == DC_PLACEMENT || section == DC_HEIGHTS))
        dc->pitch_programs = NULL;
    else if (rc < 0 && (section == DC_BANDS || section == DC_GLOTTAL || section == DC_FRICATION || section == DC_TILT || section == DC_EXCITATION))
        dc->adjustments = NULL;
    else if (rc < 0)
        dc->timing_programs = NULL;
    return rc;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    if (nfile != 1 || file[0]->kind_arg) {
        clarus_datac_error(dc, file[0], 0, "expected one voice adjustments file");
        return -1;
    }
    return parse_programs(dc, file[0], 0, 0, DC_ADJUSTMENTS);
}

const clarus_datac_kind clarus_datac_kind_adjustments = { "adjustments", CLARUS_DP_SETUP, compile, NULL };
