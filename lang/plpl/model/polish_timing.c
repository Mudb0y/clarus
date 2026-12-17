/* Fit US syllable rhythm to Polish timing, then restore local phone lengths.
   See docs/polish.md for the source of the duration and spectral targets. */
#include "polish_int.h"
#include "model/dur.h"

static int predict(const clarus_langdata *lang, clarus_stretch *s, const clarus_lang_env *env,
                   const clarus_feat_watch *watch)
{
    clarus_dur_state state;
    clarus_dur_begin(&state);
    for (uint32_t i = 0; i < s->nseg; i++) {
        const clarus_seg *g = &s->seg[i];
        if (g->kind == CLARUS_SEG_PHONE && i != s->syl[g->syl].seg0)
            continue;
        if (env->cancelled(env->ctx))
            return CLARUS_E_CANCELLED;
        int rc = g->kind == CLARUS_SEG_PHONE
               ? clarus_dur_syllable(lang, s, g->syl, &state, NULL, watch)
               : clarus_dur_pause(lang, s, i, &state, NULL, watch);
        if (rc != 0)
            return rc;
    }
    return 0;
}

/* Scale the pieces separately, by the exact ratio num / den, so that a
   piece landing on a half rounds to even and not by the ratio's rounding.
   Preserve even a one-millisecond transition so the release and the formant
   targets keep their original anchors. */
static int scale(int ms, int64_t num, int64_t den)
{
    if (!ms)
        return 0;
    int n = nearest(clarus_q_ratio(ms * num, den));
    return n < 1 ? 1 : n;
}

static void resize(clarus_seg *g, int64_t num, int64_t den)
{
    int main = scale(g->dur - g->lead - g->tail, num, den);
    int lead = scale(g->lead - g->fold, num, den);
    g->fold = scale(g->fold, num, den);
    g->lead = g->fold + lead;
    g->tail = scale(g->tail, num, den);
    g->dur = g->lead + main + g->tail;
}

/* The Polish to US duration ratio of segments i to end, as a fraction (1 where either is 0). */
typedef struct fraction { int64_t num, den; } fraction;

static fraction ratio(const clarus_stretch *s, const clarus_stretch *proxy, uint32_t i, uint32_t end)
{
    int64_t pl = 0, us = 0;
    for (; i < end; i++) {
        pl += s->seg[i].dur;
        us += proxy->seg[i].dur;
    }
    return pl && us ? (fraction){ pl, us } : (fraction){ 1, 1 };
}

static void rhythm(clarus_stretch *s, const clarus_stretch *proxy)
{
    for (uint32_t i = 0; i < s->nseg;) {
        uint32_t end = i + 1;
        while (end < s->nseg && s->seg[end].phrase == s->seg[i].phrase)
            end++;
        if (s->seg[i].phrase == CLARUS_NONE) {
            i = end;
            continue;
        }
        fraction tempo = ratio(s, proxy, i, end);
        while (i < end) {
            uint32_t next = i + 1;
            while (next < end && s->seg[next].syl == s->seg[i].syl)
                next++;
            /* 0.30 + 0.70 tempo / local, held exactly as a fraction, limited to [0.78, 1.22] */
            fraction local = ratio(s, proxy, i, next);
            int64_t num = 3 * tempo.den * local.num + 7 * tempo.num * local.den;
            int64_t den = 10 * tempo.den * local.num;
            if (100 * num < 78 * den)
                num = 78, den = 100;
            else if (100 * num > 122 * den)
                num = 122, den = 100;
            for (; i < next; i++)
                if (s->seg[i].kind == CLARUS_SEG_PHONE)
                    resize(&s->seg[i], num, den);
        }
    }
}

static void split_position(uint8_t *a, uint8_t *b)
{
    *b = *a == CLARUS_POS_ONLY || *a == CLARUS_POS_LAST ? CLARUS_POS_LAST : CLARUS_POS_MID;
    *a = *a == CLARUS_POS_ONLY || *a == CLARUS_POS_FIRST ? CLARUS_POS_FIRST : CLARUS_POS_MID;
}

static int assign(const clarus_langdata *pl, clarus_seg *g, char c)
{
    int id = clarus_langdata_sound(pl, (const uint8_t *)&c, 1);
    if (id < 0)
        return CLARUS_E_DATA;
    g->sound = (uint16_t)id;
    return 0;
}

/* In a word, split ę/ą before a stop into an oral vowel and a homorganic
   closure. Work from the original segments so each syllable is indexed once. */
static int nasals(const clarus_langdata *pl, clarus_stretch *s)
{
    clarus_seg *old = s->seg;
    uint32_t count = s->nseg;
    s->seg = NULL;
    s->nseg = s->cap_seg = 0;
    for (uint32_t i = 0; i < count; i++) {
        int at = clarus_stretch_add_seg(s);
        if (at < 0)
            return at;
        clarus_seg *g = &s->seg[at];
        *g = old[i];
        if (g->kind != CLARUS_SEG_PHONE)
            continue;
        clarus_syl *sy = &s->syl[g->syl];
        if (g->syl_pos == CLARUS_POS_ONLY || g->syl_pos == CLARUS_POS_FIRST)
            sy->seg0 = (uint16_t)at;
        char c = symbol(pl, g);
        if (c != 'o' && c != 'x')
            continue;
        bool final = g->word_pos == CLARUS_POS_ONLY || g->word_pos == CLARUS_POS_LAST;
        char next = i + 1 < count ? symbol(pl, &old[i + 1]) : '_';
        if (final ? c == 'x' : !strchr("ptkbdglw", next))
            continue;
        if (assign(pl, g, c == 'o' ? 'E' : 'c') < 0)
            return CLARUS_E_DATA;
        if (final || next == 'l' || next == 'w')
            continue;

        int extra = clarus_stretch_add_seg(s);
        if (extra < 0)
            return extra;
        g = &s->seg[at]; /* append may have moved the array */
        clarus_seg *n = &s->seg[extra];
        *n = *g;
        uint16_t of = old[i + 1].of;
        bool soft = of < pl->inv.nphoneme && strchr("CJ", pl->inv.phoneme[of].sym[0]);
        char nasal = strchr("pb", next) ? 'm' : strchr("kg", next) ? 'G' : soft ? 'N' : 'n';
        if (assign(pl, n, nasal) < 0)
            return CLARUS_E_DATA;
        n->of = CLARUS_NONE;
        n->onset = CLARUS_ONSET_NONE;
        n->dur = nearest(clarus_q_ratio((int64_t)g->dur * 56, 100));
        if (n->dur < 12)
            n->dur = 12;
        n->lead = nearest(clarus_q_ratio((int64_t)n->dur * 27, 100));
        n->fold = n->tail = 0;
        split_position(&g->syl_pos, &n->syl_pos);
        split_position(&g->word_pos, &n->word_pos);
        split_position(&g->phrase_pos, &n->phrase_pos);
        sy->nseg++;
    }
    return 0;
}

/* Milliseconds at the reference rate, unstressed and stressed. */
static const uint8_t length[128][2] = {
    ['a'] = {70,80}, ['i'] = {60,70}, ['e'] = {50,56}, ['E'] = {59,66}, ['c'] = {60,72},
    ['u'] = {62,70}, ['x'] = {90,105}, ['o'] = {85,94}, ['r'] = {50,58}, ['w'] = {60,62},
    ['y'] = {50,53}, ['S'] = {110,120}, ['L'] = {96,100}, ['R'] = {82,90}, ['Z'] = {94,105},
    ['s'] = {90,100}, ['m'] = {70,78}, ['n'] = {63,68}, ['p'] = {76,80}, ['d'] = {60,65},
    ['t'] = {70,72}, ['k'] = {70,77}, ['A'] = {85,98}, ['l'] = {60,65}, ['N'] = {55,58},
    ['G'] = {54,58}, ['v'] = {59,64}, ['z'] = {76,80}, ['b'] = {68,70}, ['g'] = {65,67},
};

static bool affricate(char a, char b) { return (a == 't' && b == 'L') || (a == 'd' && b == 'R'); }

static void retime(clarus_stretch *s, clarus_seg *g, char a, char c, char b, bool last,
                   fx rate, fx stretch)
{
    int target = length[(unsigned char)c][g->stress == 1];
    if (!target || !g->dur)
        return;
    fx weight = vowel(c) ? K(60, 100) : K(48, 100);
    if (g->of != CLARUS_NONE) {
        target = strchr("dt", c) ? 44 : 56;
        weight = K(58, 100);
    } else if (affricate(a, c) || affricate(c, b)) {
        target = strchr("dt", c) ? 46 : 61;
    } else if (c == 'i' && a == 'Z' && b == 'S') {
        target = 44;
        weight = K(88, 100);
    } else if (vowel(c) && b == 'y') {
        target = 57;
        weight = K(86, 100);
    } else if (c == 'y' && vowel(a)) {
        target = 53;
        weight = K(72, 100);
    } else if (strchr("wynl", c) && I(g->dur) < rate * 45) {
        weight = K(60, 100);
    } else if (strchr("ptk", c) && a == '_') {
        weight = K(8, 100);
    }
    if (last) {
        int floor_ms = b == '_' ? (strchr("aiu", c) ? 99 : 87) : 70;
        if (target < floor_ms)
            target = floor_ms;
        weight = K(45, 100);
    }
    fx goal = I(target);
    if (vowel(c) && s->word[g->word].accent == -1)
        goal = clarus_q_ratio((int64_t)target * 86, 100);
    if (strchr("ylwrn", c))
        stretch += K(25, 1000);
    int ms = nearest(mul(mix(I(g->dur), mul(rate, goal), weight), stretch));
    resize(g, ms, g->dur);
    if (vowel(c) && g->lead && !g->fold && !g->tail && g->dur > g->lead) {
        int hi = nearest(rate * 28), half = nearest(clarus_q_ratio(g->dur, 2));
        if (half < hi)
            hi = half;
        if (hi < 1)
            hi = 1;
        g->lead = g->lead < 1 ? 1 : g->lead > hi ? hi : g->lead;
    }
}

int clarus_pl_timing(const clarus_langdata *pl, const clarus_langdata *us, clarus_stretch *s,
                     clarus_stretch *proxy, const clarus_lang_env *env, const clarus_feat_watch *watch)
{
    int rc = predict(pl, s, env, watch);
    if (rc != 0 || (rc = predict(us, proxy, env, NULL)) != 0)
        return rc;
    rhythm(s, proxy);
    if ((rc = nasals(pl, s)) != 0)
        return rc;

    int64_t elapsed = 0;
    int vowels = 0;
    for (uint32_t i = 0; i < s->nseg; i++) {
        if (s->seg[i].kind == CLARUS_SEG_PHONE)
            elapsed += s->seg[i].dur;
        vowels += vowel(symbol(pl, &s->seg[i]));
    }
    fx rate = limit(clarus_q_pow(clarus_q_ratio(elapsed, 185 * (int64_t)(vowels > 1 ? vowels : 1)), K(3, 4)),
                    K(35, 100), K(19, 10));
    fx tempo = clarus_q_ratio(1000 * (int64_t)vowels, elapsed > 1 ? elapsed : 1);
    int64_t clock = 0;
    for (uint32_t i = 0; i < s->nseg;) {
        uint32_t end = i, last = s->nseg;
        while (end < s->nseg && s->seg[end].phrase == s->seg[i].phrase) {
            if (vowel(symbol(pl, &s->seg[end])))
                last = end;
            end++;
        }
        for (; i < end; i++) {
            clarus_seg *g = &s->seg[i];
            if (g->kind == CLARUS_SEG_PHONE) {
                char a = i ? symbol(pl, &s->seg[i - 1]) : '_';
                char b = i + 1 < s->nseg ? symbol(pl, &s->seg[i + 1]) : '_';
                int speed = s->voice[g->voice].v[CLARUS_VP_SPEED];
                fx stretch = ONE + mul(limit(K(65, 1000) + mul(K(1, 10), tempo - K(565, 100)), 0, K(115, 1000)),
                                       unit(ONE - clarus_q_ratio(speed > 58 ? speed - 58 : 58 - speed, 55)));
                retime(s, g, a, symbol(pl, g), b, i == last, rate, stretch);
            }
            g->start = (clarus_ms)clock;
            clock += g->dur;
            if (clock > INT32_MAX - 5)
                return CLARUS_E_LIMIT;
        }
    }
    return 0;
}
