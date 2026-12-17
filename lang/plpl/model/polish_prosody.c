/* Fit US pitch movement to Polish stress, in semitones relative to the
   speaker. All time constants below are in 5 ms frames. Fixed point
   throughout (polish_int.h). */
#include "polish_int.h"

typedef struct nucleus {
    pl_sound p;
    uint32_t seg;
    int accent;
    bool stressed, anchor;
    fx weight;
} nucleus;

typedef struct phrase {
    int lo, hi;
    int count, nuclear, first;
    bool question, terminal, excited, emphatic;
    fx fast, reference;
    nucleus *vowel;
    fx *base, *accent, *tmp;
} phrase;

static fx ease(fx x)
{
    x = unit(x);
    return mul(mul(x, x), I(3) - 2 * x);
}

static fx glide(fx t, fx start, fx end)
{
    fx x = unit(dvd(t - start, fmax_q(K(1, 10), end - start)));
    return mix(x, ease(x), K(58, 100));
}

static fx cosine(fx x) { return (ONE - clarus_q_cospi(unit(x))) / 2; }
static fx soften(fx x, fx bound, fx width)
{
    return bound + mul(width, clarus_q_tanh(dvd(x - bound, width)));
}

/* Pad with the endpoints of this phrase, never with an adjacent pause. */
static void smooth(const phrase *p, const fx *src, fx *out, fx width)
{
    fx weight[18], total = ONE;
    int radius = (int)clarus_q_ceil_int(3 * width); /* widest kernel is 5.5 frames */
    weight[0] = ONE;
    for (int i = 1; i <= radius; i++) {
        weight[i] = bell(dvd(I(i), width));
        total += 2 * weight[i];
    }
    for (int t = p->lo; t < p->hi; t++) {
        fx y = src[t];
        for (int k = 1; k <= radius; k++) {
            fx left = src[t - k < p->lo ? p->lo : t - k];
            fx right = src[t + k >= p->hi ? p->hi - 1 : t + k];
            y += mul(left + right, weight[k]);
        }
        out[t] = dvd(y, total);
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
            a->weight = -K(44, 100);
        } else if (accent >= 3) {
            a->weight = K(4, 10);
            last = k;
        } else if (accent == 2) {
            a->weight = p->question ? 0 : K(78, 100);
        } else if (last < 0 || k - last >= 3) {
            a->weight = last < 0 ? K(115, 100) : ONE;
            last = k;
        } else {
            a->weight = -K(29, 100);
        }
    }
}

/* Move a late English crest onto the stressed penultimate vowel of a
   longer word. Leave the neighbouring vowel centres in place. */
CLARUS_NOINLINE static void align_pitch(phrase *p, pl_voice *v)
{
    fx speed = limit(clarus_q_ratio(p->hi - p->lo, 37 * (int64_t)p->count), K(45, 100), K(130, 100));
    smooth(p, v->pitch, p->base, 3 * speed);
    for (int i = 1; i + 1 < p->count; i++) {
        const nucleus *n = &p->vowel[i];
        const clarus_seg *g = v->s->seg;
        uint16_t w = g[n->seg].word;
        if (!n->stressed || g[n[-1].seg].word != w || g[n[1].seg].word != w ||
            (i + 2 < p->count && g[n[2].seg].word == w))
            continue;
        int left = trunc_int(centre(n[-1].p)), mid = trunc_int(centre(n->p)), end = trunc_int(centre(n[1].p));
        int peak = mid;
        for (int t = mid + 1; t <= end; t++)
            if (p->base[t] > p->base[peak])
                peak = t;
        if (peak == mid)
            continue;
        fx lead = fmin_q(I(peak - mid), I(nearest(10 * speed)));
        for (int t = left; t < end; t++) {
            fx height = t < mid ? clarus_q_ratio(t - left, mid - left) : clarus_q_ratio(end - t, end - mid);
            fx offset = cosine(height);
            fx x = fmin_q(I(end), I(t) + mul(lead, offset));
            int j = trunc_int(x);
            p->base[t] = mix(p->base[j], p->base[j < end ? j + 1 : j], x - I(j)) + 15 * offset;
        }
    }
    for (int t = p->lo; t < p->hi; t++) {
        fx hz = dvd(p->base[t], I(10));
        if (hz < I(91))
            hz = I(83) + 8 * clarus_q_exp(dvd(hz - I(91), I(8)));
        fx keep = p->question ? unit(ONE - dvd(I(p->hi - 1 - t), 6 * speed)) : 0;
        p->base[t] = v->pitch[t] ? mix(10 * hz, v->pitch[t], keep) : 0;
    }
}

/* Place small valleys around widely spaced content accents. Smooth the
   interpolated offsets so this does not become periodic pitch modulation. */
static void emphasis(phrase *p)
{
    fx left = I(p->lo), value = 0;
    int t = p->lo;
    for (int i = 0; i <= p->count; i++) {
        fx right = I(p->hi), next = 0;
        if (i < p->count) {
            const nucleus *a = &p->vowel[i];
            right = centre(a->p);
            if (a->anchor) {
                next = a->weight;
                if (i == p->count - 1 && i > 0)
                    right -= clarus_q_ratio(32 * (int64_t)(a->p.hi - a->p.lo), 100);
            } else if (i + 1 < p->count && a[1].weight > 0) {
                next = -K(45, 100);
            } else if (i && i + 1 < p->count && a[-1].weight > 0) {
                next = -K(3, 10);
            } else {
                continue;
            }
        }
        for (; t < p->hi && I(t) <= right; t++)
            p->tmp[t] = mix(value, next, cosine(dvd(I(t) - left, right - left)));
        left = right;
        value = next;
    }
    smooth(p, p->tmp, p->accent, mix(K(55, 10), K(24, 10), p->fast));
}

/* Expand the middle of the borrowed contour. Ease the extra accent away
   where the punctuation cue takes over. Keep the question rise intact. */
CLARUS_NOINLINE static void contour(phrase *p)
{
    fx scale = mix(K(137, 100), K(13, 10), p->fast) - (p->question ? K(8, 100) : 0);
    fx depth = mul(mix(K(132, 100), K(93, 100), p->fast), p->question ? K(85, 100) : ONE);
    bool terminal = p->terminal && p->nuclear >= 0 && !p->emphatic;
    int k = p->nuclear;
    fx start = k > 0 ? centre(p->vowel[k - 1].p) : I(p->lo);
    pl_sound stress = p->vowel[k < 0 ? 0 : k].p;
    fx end = mix(I(stress.lo), I(stress.hi), K(1, 10));
    fx head = centre(p->first < 0 ? stress : p->vowel[p->first].p);
    for (int t = p->lo; t < p->hi; t++) {
        if (!p->base[t]) {
            p->tmp[t] = 0;
            continue;
        }
        fx val = 12 * clarus_q_log2_ratio(p->base[t], p->reference);
        fx x = val + dvd(mul(scale - ONE, val), ONE + dvd(mul(val, val), K(2025, 100))) + mul(depth, p->accent[t]);
        fx tail = unit(ONE - dvd(I(p->hi - 1 - t), mix(I(38), I(18), p->fast)));
        fx low = -K(27, 10) - mul(K(225, 100), tail);
        if (x > K(39, 10))
            x = soften(x, K(39, 10), K(16, 10));
        if (x < low)
            x = soften(x, low, K(145, 100));
        if (terminal) {
            fx final = cosine(dvd(I(t) - start, fmax_q(ONE, end - start)));
            fx opening = bell(dvd(I(t) - head, mix(I(31), I(14), p->fast)));
            fx keep = mul(ONE - mul(K(75, 100), opening), ONE - final);
            x = 12 * clarus_q_log2(mix(dvd(p->base[t], p->reference), clarus_q_exp2(dvd(x, I(12))), keep));
            if (p->excited) {
                if (p->first < 0)
                    x += mul(K(8, 10), opening);
            } else {
                fx crest = bell(dvd(I(t) - centre(stress), mix(I(19), I(9), p->fast)));
                x = mul(x, ONE - mul(K(13, 100), final)) - mul(mul(K(57, 100), final), crest);
            }
            fx cap = p->excited ? K(335, 100) : K(165, 100);
            if (x > cap)
                x = mix(x, soften(x, cap, K(14, 10)), opening);
        }
        p->tmp[t] = x;
    }
}

static void carry_accents(phrase *p)
{
    fx width = mix(I(9), I(4), p->fast);
    for (int t = p->lo; t < p->hi; t++)
        p->accent[t] = 0;
    for (int i = 0; i < p->count; i++) {
        const nucleus *n = &p->vowel[i];
        if (!n->stressed || n->accent != 1)
            continue;
        fx mid = centre(n->p);
        int left = (int)clarus_q_floor_int(mid - 3 * width);
        int right = (int)clarus_q_floor_int(mid + 3 * width) + 1;
        if (left < p->lo)
            left = p->lo;
        if (right > p->hi)
            right = p->hi;
        for (int t = left; t < right; t++) {
            fx x = dvd(I(t) - mid, width);
            p->accent[t] += mul(bell(x), K(54, 100) + x);
        }
    }
    for (int t = p->lo; t < p->hi; t++) {
        fx arch = clarus_q_sinpi(clarus_q_ratio(t - p->lo, p->hi - p->lo));
        p->tmp[t] += mul(K(102, 100), K(30, 100) + mul(K(101, 100), arch) + mul(K(11, 100), p->tmp[t]) +
                                          mul(p->accent[t], ONE - mul(K(38, 100), p->fast)));
    }
}

static void voiced(const pl_voice *v, pl_sound s, int *a, int *b)
{
    int first = s.lo, last = s.hi - 1;
    while (first < last && v->level[first] < I(39))
        first++;
    while (first < last && v->level[last] < I(39))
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
    while (end + 1 < p->hi && I(end - e.d) <= clarus_q_ratio(43 * (int64_t)(e.d - c), 100) &&
           v->level[end + 1] >= I(39))
        end++;
    bool ex = p->excited;
    int onset = a - nearest(mix(I(12), I(6), p->fast));
    if (onset < p->lo)
        onset = p->lo;
    int native = a;
    for (int t = a + 1; t <= b; t++)
        if (p->base[t] > p->base[native])
            native = t;
    fx high = p->base[native], low = p->base[end];
    for (int t = c > e.d - 2 ? c : e.d - 2; t < end; t++)
        low = fmin_q(low, p->base[t]);
    fx peak = mix(mix(I(a), I(b), e.split ? (ex ? K(72, 100) : K(55, 100)) : (ex ? K(43, 100) : K(28, 100))),
                  I(native), K(22, 100));
    fx amount = mul(ex ? K(102, 100) : K(12, 10), ONE - mul(K(18, 100), p->fast));
    fx start = high + mul(ex ? -K(13, 100) : -K(94, 100), amount);
    fx crest = high + mul(ex ? K(232, 100) : K(105, 100), amount);
    fx finish = fmin_q(crest - K(26, 10), low + mul(ex ? K(264, 100) : K(43, 100), amount));
    fx before = (ex ? K(25, 100) : K(39, 100)) +
                clarus_q_muldiv(K(18, 100), I(c - b > 0 ? c - b : 0), I(end - b > 1 ? end - b : 1));
    for (int t = onset; t < p->hi; t++) {
        fx target;
        if (I(t) <= peak) {
            target = mix(start, crest, ease(dvd(I(t - a), fmax_q(K(3, 10), peak - I(a)))));
        } else {
            fx fall = glide(I(t), peak, I(end));
            if (e.split) {
                fx bridge = clarus_q_pow(unit(dvd(I(t) - peak, fmax_q(ONE, I(c) - peak))), K(135, 100));
                fall = mul(before, bridge) + mul(ONE - before, glide(I(t), I(c), I(end)));
            }
            target = mix(crest, finish, fall);
        }
        fx weight = mul(ex ? K(9, 10) : K(74, 100), ease(clarus_q_ratio(t - onset, a - onset > 1 ? a - onset : 1)));
        p->tmp[t] = mix(p->tmp[t], target, weight);
    }
}

/* A statement starts falling on the stressed vowel. An exclamation builds
   earlier and peaks on that vowel. Both settle into a lower register and
   lose voiced energy without weakening consonant noise. */
static void landing(phrase *p, pl_voice *v, ending e)
{
    int a = e.a, b = e.b, c = e.c, end = e.d, k = p->nuclear;
    while (end + 1 < p->hi && 2 * (end - e.d) < e.d - c && v->level[end + 1] >= I(39))
        end++;
    fx peak = p->tmp[a], tail = p->tmp[c];
    for (int t = a + 1; t <= b; t++)
        peak = fmax_q(peak, p->tmp[t]);
    for (int t = c + 1; t <= end; t++)
        tail = fmin_q(tail, p->tmp[t]);

    bool ex = p->excited, build = ex && k >= 2;
    fx lead = k ? centre(p->vowel[k - 1].p) : I(p->lo);
    int first = build ? nearest(mix(lead, centre(p->vowel[k - 2].p), K(8, 10))) : trunc_int(lead);
    fx high, source, mid, low;
    if (ex) {
        high = (e.split ? K(635, 100) : K(506, 100)) + mul(K(33, 100), peak - K(31, 10)) - mul(K(95, 100), p->fast) -
               (k ? 0 : K(55, 100));
        source = K(148, 100) + mul(K(33, 100), peak - K(31, 10));
        mid = mix(I(a), I(b), e.split ? K(42, 100) : K(29, 100));
        low = -K(626, 100) + mul(K(46, 100), p->fast) + mul(K(21, 100), tail + I(3));
    } else {
        high = mul(K(45, 100), peak - ONE) + (e.split ? -K(51, 100) : K(25, 100)) + mul(K(17, 100), p->fast) +
               (k ? 0 : K(91, 100));
        source = high - K(73, 100);
        mid = e.split ? fmax_q(lead, I(a) - clarus_q_ratio(18 * (int64_t)(b - a), 100))
                      : I(a) + clarus_q_ratio(b - a, 10);
        low = -K(691, 100) + mul(K(44, 100), p->fast) + mul(K(19, 100), tail + I(4));
    }
    fx turn = mix(I(b), I(c), ex ? K(85, 100) : K(65, 100));
    fx fraction = ex ? K(765, 1000) : K(81, 100);
    fx start = mix(I(a), I(b), ex ? K(48, 100) : K(24, 100));
    for (int t = first; t < p->hi; t++) {
        if (!v->pitch[t])
            continue;
        fx blend = ease(dvd(I(t - first), fmax_q(ONE, (build ? lead : mid) - I(first))));
        fx target;
        if (I(t) <= mid) {
            fx rise = ease(dvd(I(t) - lead, fmax_q(ONE, mid - lead)));
            target = mix(source, high, ex ? clarus_q_pow(rise, K(17, 10)) : rise);
        } else {
            fx amount = glide(I(t), mid, I(end));
            if (e.split) {
                fx x = unit(dvd(I(t) - mid, fmax_q(ONE, turn - mid)));
                fx fall = mix(x, ease(x), ex ? K(6, 10) : K(25, 100));
                amount = mul(fraction, fall) + mul(ONE - fraction, glide(I(t), turn, I(end)));
            }
            target = mix(high, low, amount);
        }
        p->tmp[t] = mix(p->tmp[t], target, mul(blend, K(96, 100) - mul(K(10, 100), p->fast)));
        if (v->level[t] < I(35))
            continue;
        fx fade = e.split ? mul(K(195, 100), ease(dvd(I(t) - start, fmax_q(ONE, I(b) - start)))) +
                                mul(K(455, 100), glide(I(t), I(c), I(end)))
                          : mul(K(335, 100), ease(dvd(I(t) - mid, fmax_q(ONE, I(end) - mid))));
        v->level[t] -= mul(ONE - mul(K(5, 10), p->fast), fade);
        if (ex)
            v->level[t] += mul(e.split ? K(23, 10) : K(75, 100),
                               bell(dvd(I(t) - mid, fmax_q(I(2), clarus_q_ratio(42 * (int64_t)(b - a), 100)))));
    }

    /* Leave headroom for converging low formants at a → ł, as in działa. */
    const nucleus *n = &p->vowel[k];
    if (e.split && n->p.symbol == 'a' && v->sound[n->seg + 1].symbol == 'w') {
        int boundary = n->p.hi;
        for (int t = a > boundary - 7 ? a : boundary - 7; t < p->hi && t < boundary + 8; t++)
            if (v->level[t] >= I(35))
                v->level[t] -= mul(K(35, 10), bell(dvd(I(t - boundary), K(23, 10))));
    }
}

CLARUS_NOINLINE static void expression(phrase *p, pl_voice *v)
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
        if (p->tmp[t] > K(31, 10))
            p->tmp[t] = soften(p->tmp[t], K(31, 10), K(185, 100));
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
        v->level[t] = fmin_q(v->level[t], fmax_q(0, v->level[last] - I(2) - I(4 * (t - pause.lo))));
        for (size_t j = 0; j < CLARUS_COUNT(fields); j++) {
            int k = fields[j];
            v->frames[t][k] = nearest(mix(I(v->frames[last][k]), I(v->frames[t][k]), unit(clarus_q_ratio(t - last, 8))));
        }
    }
}

int clarus_pl_prosody(pl_voice *v)
{
    const clarus_stretch *s = v->s;
    nucleus *list = clarus_arena_alloc(s->arena, sizeof(nucleus) * s->nseg, _Alignof(nucleus));
    fx *buf = clarus_arena_alloc(s->arena, 3 * sizeof(fx) * v->count, _Alignof(fx));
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
            .excited = excited, .fast = unit(clarus_q_ratio(64 - voice[CLARUS_VW_SPEED], 40)),
            .reference = clarus_q_ratio((int64_t)voice[CLARUS_VW_PITCH] * 947, 1000),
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
                    v->pitch[t] = mul(p.reference, clarus_q_exp2(dvd(p.tmp[t], I(12))));
        }
        i = end;
    }
    return 0;
}
