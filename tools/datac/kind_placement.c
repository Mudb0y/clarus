/* Syllable contours. A point has a reference segment, one or two
   anchors relative to it and an optional signed displacement. */
#include <stdio.h>
#include <string.h>

#include "dc_select.h"
#include "model/pitch.h"

static const struct { const char *name; uint8_t id; } anchors[] = {
    { "start", CLARUS_AN_S },
    { "lead-end", CLARUS_AN_A },
    { "split", CLARUS_AN_F },
    { "release", CLARUS_AN_R },
    { "end", CLARUS_AN_B },
    { "previous-lead", CLARUS_AN_PA },
    { "next-lead", CLARUS_AN_NA },
    { "next-end", CLARUS_AN_NB },
    { "second-lead", CLARUS_AN_N2A },
    { "second-end", CLARUS_AN_N2B },
    { "third-lead", CLARUS_AN_N3A },
    { "following-lead", CLARUS_AN_YNA },
    { "syllable-start", CLARUS_AN_YS },
    { "syllable-end", CLARUS_AN_YB },
    { "nucleus-lead", CLARUS_AN_NUA },
    { "nucleus-end", CLARUS_AN_NUB },
    { "word-start", CLARUS_AN_WS },
    { "word-end", CLARUS_AN_WB },
};

static int anchor(const char *text, size_t n)
{
    for (unsigned i = 0; i < CLARUS_COUNT(anchors); i++)
        if (n == strlen(anchors[i].name) && !memcmp(anchors[i].name, text, n))
            return anchors[i].id;
    return -1;
}

static const char *anchor_name(int id)
{
    for (unsigned i = 0; i < CLARUS_COUNT(anchors); i++)
        if (anchors[i].id == id)
            return anchors[i].name;
    return clarus_clm_anchor_name(id);
}

/* Authors number the points in a contour from one. Model output
   suffixes count from zero and retain their compact role codes. */
const char *dc_rank_output(clarus_datac *dc, const char *role, char kind)
{
    static const struct { const char *name, *code; } roles[] = {
        { "ordinary", "o" }, { "first", "f" }, { "only", "fl" },
        { "nuclear", "n" }, { "final", "l" }, { "nuclear-final", "nl" }
    };
    const char *dot = strchr(role, '.');
    if (!dot || dot[1] < '1' || dot[1] > '0' + CLARUS_PITCH_RANKS || dot[2])
        return NULL;
    for (unsigned i = 0; i < CLARUS_COUNT(roles); i++) {
        if (strlen(roles[i].name) == (size_t)(dot - role) && !memcmp(role, roles[i].name, (size_t)(dot - role))) {
            char name[8];
            snprintf(name, sizeof name, "%c-%s%c", kind, roles[i].code, dot[1] - 1);
            return clarus_datac_strdup(dc, name);
        }
    }
    return NULL;
}

struct dc_span {
    dc_span *next;
    const char *name;
    int base, start, end;
};

static const dc_span *find_span(const dc_span *p, const char *name)
{
    for (; p; p = p->next)
        if (!strcmp(p->name, name))
            return p;
    return NULL;
}

static int reference_segment(const char *text)
{
    if (!strcmp(text, "before"))
        return CLARUS_PITCH_BASE_BEFORE;
    if (!strcmp(text, "first"))
        return CLARUS_PITCH_BASE_FIRST;
    return CLARUS_PITCH_BASE_NUCLEUS;
}

static bool endpoints(const char *s, bool pair, int *x, int *y)
{
    const char *to = strstr(s, "..");
    if ((to != NULL) != pair)
        return false;
    *x = anchor(s, to ? (size_t)(to - s) : strlen(s));
    *y = to ? anchor(to + 2, strlen(to + 2)) : *x;
    return *x >= 0 && *y >= 0 && (!pair || *x != *y);
}

bool dc_define_span(clarus_datac *dc, dc_span **spans, char **w, int n)
{
    if ((n != 3 && n != 4) || *w[1] == '$' || find_span(*spans, w[1]))
        return false;
    int base = reference_segment(w[2]), x, y;
    if ((n == 3) != (base == CLARUS_PITCH_BASE_NUCLEUS) || !endpoints(w[n - 1], true, &x, &y))
        return false;
    dc_span *p = clarus_datac_alloc(dc, sizeof *p);
    *p = (dc_span){ *spans, w[1], base, x, y };
    *spans = p;
    return true;
}

/* Parse without modifying the input. One line can apply to several roles. */
bool dc_placement_action(dc_action *a, const dc_span *spans, char **w, int n)
{
    if (!n)
        return false;
    int base = reference_segment(w[0]);
    int i = base != CLARUS_PITCH_BASE_NUCLEUS;
    if (i >= n)
        return false;
    int pct = 0;
    const char *s = w[i++];
    size_t digits = strspn(s, "0123456789");
    if (digits) {
        if (digits > 2 || s[0] == '0' || strcmp(s + digits, "%") || i >= n)
            return false;
        for (size_t j = 0; j < digits; j++)
            pct = 10 * pct + s[j] - '0';
        s = w[i++];
    }
    int x, y;
    if (*s == '$') {
        const dc_span *p = find_span(spans, s + 1);
        if (!p || !pct || base != CLARUS_PITCH_BASE_NUCLEUS)
            return false;
        base = p->base;
        x = p->start;
        y = p->end;
    } else if (!endpoints(s, pct != 0, &x, &y)) {
        return false;
    }
    int32_t offset = 0;
    if (i < n) {
        s = w[i++];
        if (*s != '+' && *s != '-')
            return false;
        size_t len = strspn(s + 1, "0123456789");
        if (!len || len > 10 || strcmp(s + 1 + len, "ms"))
            return false;
        char value[12];
        if (*s == '+')
            s++;
        else
            len++;
        memcpy(value, s, len);
        value[len] = 0;
        long long v;
        if (!clarus_datac_int(value, INT32_MIN, INT32_MAX, &v))
            return false;
        offset = (int32_t)v;
    }
    a->width = 2;
    a->values[1] = (int16_t)base;
    a->time = (clarus_clm_tform){ (uint8_t)x, (uint8_t)y, (uint8_t)pct, pct ? 100 : 1, offset };
    return i == n;
}

void dc_explain_placement(int base, const clarus_clm_tform *tf)
{
    printf("  place ");
    if (base == CLARUS_PITCH_BASE_FIRST)
        printf("first ");
    else if (base == CLARUS_PITCH_BASE_BEFORE)
        printf("before ");
    if (tf->num)
        printf("%u%% %s..", (unsigned)tf->num, anchor_name(tf->a));
    printf("%s", anchor_name(tf->b));
    if (tf->offset)
        printf(" %+dms", (int)tf->offset);
    putchar('\n');
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    for (int i = 0; i < nfile; i++) {
        if (file[i]->kind_arg) {
            clarus_datac_error(dc, file[i], 0, "unexpected placement argument");
            return -1;
        }
        if (dc_parse_scalar(dc, file[i], 0, 1, DC_PLACEMENT) < 0)
            return -1;
    }
    return 0;
}

const clarus_datac_kind clarus_datac_kind_placement = { "placement", CLARUS_DP_SETUP, compile, NULL };
