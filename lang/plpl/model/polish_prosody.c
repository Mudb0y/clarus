/* Fit US pitch movement to Polish stress, in semitones relative to the
   speaker. All time constants below are in 5 ms frames. */
#include "polish_int.h"

static const double pi = 3.141592653589793;

typedef struct nucleus {
    pl_sound p;
    uint32_t seg;
    int accent;
    bool stressed, anchor;
    double weight;
} nucleus;

typedef struct phrase {
    int lo, hi;
    int count, nuclear, first;
    bool question, terminal, excited, emphatic;
    double fast, reference;
    nucleus *vowel;
    double *base, *accent, *tmp;
} phrase;

static double ease(double x)
{
    x = unit(x);
    return x * x * (3 - 2 * x);
}

static double glide(double t, double start, double end)
{
    double x = unit((t - start) / fmax(0.1, end - start));
    return mix(x, ease(x), 0.58);
}

static double cosine(double x) { return 0.5 - 0.5 * cos(pi * unit(x)); }
static double soften(double x, double bound, double width)
{
    return bound + width * tanh((x - bound) / width);
}

/* Pad with the endpoints of this phrase, never with an adjacent pause. */
static void smooth(const phrase *p, const double *src, double *out, double width)
{
    double weight[18], total = 1;
    int radius = (int)ceil(3 * width); /* widest kernel is 5.5 frames */
    weight[0] = 1;
    for (int i = 1; i <= radius; i++) {
        weight[i] = bell(i / width);
        total += 2 * weight[i];
    }
    for (int t = p->lo; t < p->hi; t++) {
        double y = src[t];
        for (int k = 1; k <= radius; k++) {
            double left = src[t - k < p->lo ? p->lo : t - k];
            double right = src[t + k >= p->hi ? p->hi - 1 : t + k];
            y += (left + right) * weight[k];
        }
        out[t] = y / total;
    }
}

static void nuclei(phrase *p, const pl_voice *v, uint32_t i, uint32_t end)
{
    const clarus_stretch *s = v->s;
    p->count = 0;
    p->nuclear = p->first = -1;
    int last = -1;
    while (i < end) {
        uint32_t word = s->seg[i].word;
        if (word == CLARUS_NONE) {
            i++;
            continue;
        }
        int start = p->count, k = -1;
        int accent = s->word[word].accent;
        if (accent >= 3)
            p->emphatic = true;
        if (v->sound[i].weak)
            accent = -1;
        for (; i < end && s->seg[i].word == word; i++) {
            pl_sound a = v->sound[i];
            if (!vowel(a.symbol) || a.hi == a.lo)
                continue;
            bool stress = s->seg[i].stress == 1;
            if (stress) {
                if (k < 0)
                    k = p->count;
                if (accent == 2 && p->nuclear < 0)
                    p->nuclear = p->count;
                if (accent == 1 && p->first < 0)
                    p->first = p->count;
            }
            p->vowel[p->count++] = (nucleus){a, i, accent, stress, false, 0};
        }
        if (p->count == start)
            continue;
        if (k < 0)
            k = start;
        nucleus *a = &p->vowel[k];
        a->anchor = true;
        if (accent <= 0) {
            a->weight = -0.44;
        } else if (accent >= 3) {
            a->weight = 0.4;
            last = k;
        } else if (accent == 2) {
            a->weight = p->question ? 0 : 0.78;
        } else if (last < 0 || k - last >= 3) {
            a->weight = last < 0 ? 1.15 : 1;
            last = k;
        } else {
            a->weight = -0.29;
        }
    }
}

/* Move a late English crest onto the stressed penultimate vowel of a
   longer word. Leave the neighbouring vowel centres in place. */
static void align_pitch(phrase *p, pl_voice *v)
{
    double speed = limit((p->hi - p->lo) / (37.0 * p->count), 0.45, 1.30);
    smooth(p, v->pitch, p->base, 3 * speed);
    for (int i = 1; i + 1 < p->count; i++) {
        const nucleus *n = &p->vowel[i];
        const clarus_seg *g = v->s->seg;
        uint16_t w = g[n->seg].word;
        if (!n->stressed || g[n[-1].seg].word != w || g[n[1].seg].word != w ||
            (i + 2 < p->count && g[n[2].seg].word == w))
            continue;
        int left = (int)centre(n[-1].p), mid = (int)centre(n->p), end = (int)centre(n[1].p);
        int peak = mid;
        for (int t = mid + 1; t <= end; t++)
            if (p->base[t] > p->base[peak])
                peak = t;
        if (peak == mid)
            continue;
        double lead = fmin(peak - mid, nearest(10 * speed));
        for (int t = left; t < end; t++) {
            double height = t < mid ? (double)(t - left) / (mid - left) : (double)(end - t) / (end - mid);
            double offset = cosine(height);
            double x = fmin(end, t + lead * offset);
            int j = (int)x;
            p->base[t] = mix(p->base[j], p->base[j < end ? j + 1 : j], x - j) + 15 * offset;
        }
    }
    for (int t = p->lo; t < p->hi; t++) {
        double hz = p->base[t] / 10;
        if (hz < 91)
            hz = 83 + 8 * exp((hz - 91) / 8);
        double keep = p->question ? unit(1 - (p->hi - 1 - t) / (6 * speed)) : 0;
        p->base[t] = v->pitch[t] ? mix(10 * hz, v->pitch[t], keep) : 0;
    }
}

/* Place small valleys around widely spaced content accents. Smooth the
   interpolated offsets so this does not become periodic pitch modulation. */
static void emphasis(phrase *p)
{
    double left = p->lo, value = 0;
    int t = p->lo;
    for (int i = 0; i <= p->count; i++) {
        double right = p->hi, next = 0;
        if (i < p->count) {
            const nucleus *a = &p->vowel[i];
            right = centre(a->p);
            if (a->anchor) {
                next = a->weight;
                if (i == p->count - 1 && i > 0)
                    right -= 0.32 * (a->p.hi - a->p.lo);
            } else if (i + 1 < p->count && a[1].weight > 0) {
                next = -0.45;
            } else if (i && i + 1 < p->count && a[-1].weight > 0) {
                next = -0.3;
            } else {
                continue;
            }
        }
        for (; t < p->hi && t <= right; t++)
            p->tmp[t] = mix(value, next, cosine((t - left) / (right - left)));
        left = right;
        value = next;
    }
    smooth(p, p->tmp, p->accent, mix(5.5, 2.4, p->fast));
}

/* Expand the middle of the borrowed contour. Ease the extra accent away
   where the punctuation cue takes over. Keep the question rise intact. */
static void contour(phrase *p)
{
    double scale = mix(1.37, 1.3, p->fast) - (p->question ? 0.08 : 0);
    double depth = mix(1.32, 0.93, p->fast) * (p->question ? 0.85 : 1);
    bool terminal = p->terminal && p->nuclear >= 0 && !p->emphatic;
    int k = p->nuclear;
    double start = k > 0 ? centre(p->vowel[k - 1].p) : p->lo;
    pl_sound stress = p->vowel[k < 0 ? 0 : k].p;
    double end = mix(stress.lo, stress.hi, 0.1);
    double head = centre(p->first < 0 ? stress : p->vowel[p->first].p);
    for (int t = p->lo; t < p->hi; t++) {
        if (!p->base[t]) {
            p->tmp[t] = 0;
            continue;
        }
        double val = 12 * log2(p->base[t] / p->reference);
        double x = val + (scale - 1) * val / (1 + val * val / 20.25) + depth * p->accent[t];
        double tail = unit(1 - (p->hi - 1 - t) / mix(38, 18, p->fast));
        double low = -2.7 - 2.25 * tail;
        if (x > 3.9)
            x = soften(x, 3.9, 1.6);
        if (x < low)
            x = soften(x, low, 1.45);
        if (terminal) {
            double final = cosine((t - start) / fmax(1, end - start));
            double opening = bell((t - head) / mix(31, 14, p->fast));
            double keep = (1 - 0.75 * opening) * (1 - final);
            x = 12 * log2(mix(p->base[t] / p->reference, exp2(x / 12), keep));
            if (p->excited) {
                if (p->first < 0)
                    x += 0.8 * opening;
            } else {
                double crest = bell((t - centre(stress)) / mix(19, 9, p->fast));
                x = x * (1 - 0.13 * final) - 0.57 * final * crest;
            }
            double cap = p->excited ? 3.35 : 1.65;
            if (x > cap)
                x = mix(x, soften(x, cap, 1.4), opening);
        }
        p->tmp[t] = x;
    }
}

static void carry_accents(phrase *p)
{
    double width = mix(9, 4, p->fast);
    for (int t = p->lo; t < p->hi; t++)
        p->accent[t] = 0;
    for (int i = 0; i < p->count; i++) {
        const nucleus *n = &p->vowel[i];
        if (!n->stressed || n->accent != 1)
            continue;
        double mid = centre(n->p);
        int left = (int)fmax(p->lo, floor(mid - 3 * width));
        int right = (int)fmin(p->hi, floor(mid + 3 * width) + 1);
        for (int t = left; t < right; t++) {
            double x = (t - mid) / width;
            p->accent[t] += bell(x) * (0.54 + x);
        }
    }
    for (int t = p->lo; t < p->hi; t++) {
        double arch = sin(pi * (t - p->lo) / (p->hi - p->lo));
        p->tmp[t] += 1.02 * (0.30 + 1.01 * arch + 0.11 * p->tmp[t] + p->accent[t] * (1 - 0.38 * p->fast));
    }
}

static void voiced(const pl_voice *v, pl_sound s, int *a, int *b)
{
    int first = s.lo, last = s.hi - 1;
    while (first < last && v->level[first] < 39)
        first++;
    while (first < last && v->level[last] < 39)
        last--;
    *a = first < last ? first : s.lo;
    *b = first < last ? last : s.hi - 1;
}

typedef struct ending {
    int a, b, c, d; /* inclusive voiced windows of the stressed and final vowels */
    bool split;
} ending;

/* Use the US crest and release as the starting contour. A long unvoiced
   consonant between the last two vowels must not consume the whole fall. */
static void release(phrase *p, const pl_voice *v, ending e)
{
    int a = e.a, b = e.b, c = e.c, end = e.d;
    while (end + 1 < p->hi && end - e.d <= 0.43 * (e.d - c) && v->level[end + 1] >= 39)
        end++;
    bool ex = p->excited;
    int onset = (int)fmax(p->lo, a - nearest(mix(12, 6, p->fast)));
    int native = a;
    for (int t = a + 1; t <= b; t++)
        if (p->base[t] > p->base[native])
            native = t;
    double high = p->base[native], low = p->base[end];
    for (int t = (int)fmax(c, e.d - 2); t < end; t++)
        low = fmin(low, p->base[t]);
    double peak = mix(mix(a, b, e.split ? (ex ? 0.72 : 0.55) : (ex ? 0.43 : 0.28)), native, 0.22);
    double amount = (ex ? 1.02 : 1.2) * (1 - 0.18 * p->fast);
    double start = high + (ex ? -0.13 : -0.94) * amount;
    double crest = high + (ex ? 2.32 : 1.05) * amount;
    double finish = fmin(crest - 2.6, low + (ex ? 2.64 : 0.43) * amount);
    double before = (ex ? 0.25 : 0.39) + 0.18 * fmax(0, c - b) / fmax(1, end - b);
    for (int t = onset; t < p->hi; t++) {
        double target;
        if (t <= peak) {
            target = mix(start, crest, ease((t - a) / fmax(0.3, peak - a)));
        } else {
            double fall = glide(t, peak, end);
            if (e.split) {
                double bridge = pow(unit((t - peak) / fmax(1, c - peak)), 1.35);
                fall = before * bridge + (1 - before) * glide(t, c, end);
            }
            target = mix(crest, finish, fall);
        }
        double weight = (ex ? 0.9 : 0.74) * ease((t - onset) / fmax(1, a - onset));
        p->tmp[t] = mix(p->tmp[t], target, weight);
    }
}

/* A statement starts falling on the stressed vowel. An exclamation builds
   earlier and peaks on that vowel. Both settle into a lower register and
   lose voiced energy without weakening consonant noise. */
static void landing(phrase *p, pl_voice *v, ending e)
{
    int a = e.a, b = e.b, c = e.c, end = e.d, k = p->nuclear;
    while (end + 1 < p->hi && end - e.d < 0.5 * (e.d - c) && v->level[end + 1] >= 39)
        end++;
    double peak = p->tmp[a], tail = p->tmp[c];
    for (int t = a + 1; t <= b; t++)
        peak = fmax(peak, p->tmp[t]);
    for (int t = c + 1; t <= end; t++)
        tail = fmin(tail, p->tmp[t]);

    bool ex = p->excited, build = ex && k >= 2;
    double lead = k ? centre(p->vowel[k - 1].p) : p->lo;
    int first = build ? nearest(mix(lead, centre(p->vowel[k - 2].p), 0.8)) : (int)lead;
    double high, source, mid, low;
    if (ex) {
        high = (e.split ? 6.35 : 5.06) + 0.33 * (peak - 3.1) - 0.95 * p->fast - (k ? 0 : 0.55);
        source = 1.48 + 0.33 * (peak - 3.1);
        mid = mix(a, b, e.split ? 0.42 : 0.29);
        low = -6.26 + 0.46 * p->fast + 0.21 * (tail + 3);
    } else {
        high = 0.45 * (peak - 1) + (e.split ? -0.51 : 0.25) + 0.17 * p->fast + (k ? 0 : 0.91);
        source = high - 0.73;
        mid = e.split ? fmax(lead, a - 0.18 * (b - a)) : a + 0.10 * (b - a);
        low = -6.91 + 0.44 * p->fast + 0.19 * (tail + 4);
    }
    double turn = mix(b, c, ex ? 0.85 : 0.65);
    double fraction = ex ? 0.765 : 0.81;
    double start = mix(a, b, ex ? 0.48 : 0.24);
    for (int t = first; t < p->hi; t++) {
        if (!v->pitch[t])
            continue;
        double blend = ease((t - first) / fmax(1, (build ? lead : mid) - first));
        double target;
        if (t <= mid) {
            double rise = ease((t - lead) / fmax(1, mid - lead));
            target = mix(source, high, ex ? pow(rise, 1.7) : rise);
        } else {
            double amount = glide(t, mid, end);
            if (e.split) {
                double x = unit((t - mid) / fmax(1, turn - mid));
                double fall = mix(x, ease(x), ex ? 0.6 : 0.25);
                amount = fraction * fall + (1 - fraction) * glide(t, turn, end);
            }
            target = mix(high, low, amount);
        }
        p->tmp[t] = mix(p->tmp[t], target, blend * (0.96 - 0.10 * p->fast));
        if (v->level[t] < 35)
            continue;
        double fade = e.split ? 1.95 * ease((t - start) / fmax(1, b - start)) + 4.55 * glide(t, c, end)
                              : 3.35 * ease((t - mid) / fmax(1, end - mid));
        v->level[t] -= (1 - 0.5 * p->fast) * fade;
        if (ex)
            v->level[t] += (e.split ? 2.3 : 0.75) * bell((t - mid) / fmax(2, 0.42 * (b - a)));
    }

    /* Leave headroom for converging low formants at a → ł, as in działa. */
    const nucleus *n = &p->vowel[k];
    if (e.split && n->p.symbol == 'a' && v->sound[n->seg + 1].symbol == 'w') {
        int boundary = n->p.hi;
        for (int t = (int)fmax(a, boundary - 7); t < p->hi && t < boundary + 8; t++)
            if (v->level[t] >= 35)
                v->level[t] -= 3.5 * bell((t - boundary) / 2.3);
    }
}

static void expression(phrase *p, pl_voice *v)
{
    if ((!p->terminal && !p->excited) || p->nuclear < 0 || p->emphatic)
        return;
    ending e = { .split = p->nuclear != p->count - 1 };
    for (int t = p->lo; t < p->hi; t++)
        p->base[t] = p->tmp[t];
    if (p->excited)
        carry_accents(p);
    if (p->terminal) {
        voiced(v, p->vowel[p->nuclear].p, &e.a, &e.b);
        voiced(v, p->vowel[p->count - 1].p, &e.c, &e.d);
        release(p, v, e);
    }
    for (int t = p->lo; t < p->hi; t++)
        if (p->tmp[t] > 3.1)
            p->tmp[t] = soften(p->tmp[t], 3.1, 1.85);
    if (p->terminal)
        landing(p, v, e);
}

/* The first frames of a punctuation pause can be the voiced release. */
static void continue_tail(pl_voice *v, pl_sound pause)
{
    int last = pause.lo - 1;
    if (last < 0 || v->level[last] <= 0)
        return;
    static const int fields[] = { CLARUS_P_F1, CLARUS_P_F2, CLARUS_P_F3, CLARUS_P_F4,
                                  CLARUS_P_F5, CLARUS_P_TL, CLARUS_P_OQ };
    for (int t = pause.lo; t < pause.hi && v->level[t] > 0; t++) {
        v->pitch[t] = v->pitch[last];
        v->level[t] = fmin(v->level[t], fmax(0, v->level[last] - 2 - 4 * (t - pause.lo)));
        for (size_t j = 0; j < CLARUS_COUNT(fields); j++) {
            int k = fields[j];
            v->frames[t][k] = nearest(mix(v->frames[last][k], v->frames[t][k], unit(0.125 * (t - last))));
        }
    }
}

int clarus_pl_prosody(pl_voice *v)
{
    const clarus_stretch *s = v->s;
    nucleus *list = clarus_arena_alloc(s->arena, sizeof(nucleus) * s->nseg, _Alignof(nucleus));
    double *buf = clarus_arena_alloc(s->arena, 3 * sizeof(double) * v->count, _Alignof(double));
    if (!list || !buf)
        return CLARUS_E_LIMIT;
    bool excited = false;
    for (uint32_t j = 0; j < s->nphrase; j++)
        if (s->phrase[j].type == 5 || s->phrase[j].type == 6)
            excited = true;
    for (uint32_t i = 0; i < s->nseg;) {
        if (v->env->cancelled(v->env->ctx))
            return CLARUS_E_CANCELLED;
        const clarus_seg *g = &s->seg[i];
        if (g->phrase == CLARUS_NONE) {
            continue_tail(v, v->sound[i++]);
            continue;
        }
        uint32_t end = i + 1;
        while (end < s->nseg && s->seg[end].phrase == g->phrase)
            end++;
        int kind = s->phrase[g->phrase].type;
        const int32_t *voice = s->voice[g->voice].work;
        phrase p = {
            .lo = v->sound[i].lo, .hi = v->sound[end - 1].hi,
            .question = kind == 3 || kind == 4, .terminal = kind == 0 || kind == 5 || kind == 6,
            .excited = excited, .fast = unit((64 - voice[CLARUS_VW_SPEED]) / 40.0),
            .reference = voice[CLARUS_VW_PITCH] * 0.947,
            .vowel = list, .base = buf, .accent = buf + v->count, .tmp = buf + 2 * v->count,
        };
        nuclei(&p, v, i, end);
        if (p.count) {
            align_pitch(&p, v);
            emphasis(&p);
            contour(&p);
            expression(&p, v);
            for (int t = p.lo; t < p.hi; t++)
                if (v->pitch[t])
                    v->pitch[t] = p.reference * exp2(p.tmp[t] / 12);
        }
        i = end;
    }
    return 0;
}
