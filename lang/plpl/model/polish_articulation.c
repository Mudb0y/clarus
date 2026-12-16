/* Localise the US source on the Polish clock. Parameters here are frame
   positions (seam/frame.h), frequencies in Hz and relative levels in dB. */
#include "polish_int.h"

#define P(name) CLARUS_P_##name
#define F(name) f[P(name)]
#define L(name) local[P(name)]

static void hiss(int32_t *f, char c, fx edge)
{
    /* sz/ż, ś/ź, s/z and ch use different parallel noise resonators.
       An amplitude of zero means off. Interpolate from the audible floor. */
    static const int field[] = { P(F2), P(F3), P(F4), P(F5), P(A2F), P(A3F), P(A4F),
                                 P(A5F), P(A7F), P(B2F), P(B3F), P(B4F), P(B5F), P(AB) };
    static const int target[][14] = {
        {1550,2960,3460,4470,38,64,63,52,40,  0,400,515,930, 0},
        {2200,2670,3630,4450,48,66,55,46,34,  0,320,680,830, 0},
        {   0,   0,   0,4830, 0, 0, 0,51,36,  0,  0,  0,720, 0},
        {1510,2360,   0,   0,59,58, 0, 0, 0,510,700,  0,  0,41},
    };
    static const int adjust[128] = { ['S']=5, ['L']=3, ['Z']=1, ['R']=-1, ['s']=-8, ['z']=-5, ['A']=-11 };
    int row = strchr("LR", c) ? 0 : strchr("SZ", c) ? 1 : strchr("sz", c) ? 2 : 3;
    fx w = mul(unit(clarus_q_ratio(F(AF) - 30, 18)), unit(dvd(edge, K(16, 10))));
    for (size_t j = 0; j < CLARUS_COUNT(field); j++) {
        int k = field[j];
        if (target[row][j]) {
            int base = !f[k] && k >= P(A1F) && k <= P(AB) ? 28 : f[k];
            f[k] = nearest(mix(I(base), I(target[row][j]), w));
        }
    }
    F(AF) = nearest(I(F(AF)) + w * adjust[(unsigned char)c]);
}

/* The Polish controls used in the blend. The voiced tap has one short
   closure. A nasal vowel gradually couples to the nasal pole and zero. */
static void polish_frame(int32_t *f, char a, char c, int j, int n, bool stress, bool final)
{
    fx edge = fmin_q(clarus_q_ratio(2 * j + 1, 2), clarus_q_ratio(2 * (n - j) - 1, 2));
    fx w = unit(dvd(edge, I(3)));
    fx pos = clarus_q_ratio(2 * j + 1, 2 * n);
    if (strchr("LRZSszA", c) && F(AF) > 30)
        hiss(f, c, edge);
    if (c == 'r') {
        static const int hz[] = {412, 1410, 2450, 3470, 4050};
        static const int pole[] = {P(F1), P(F2), P(F3), P(F4), P(F5)};
        for (size_t k = 0; k < CLARUS_COUNT(pole); k++)
            f[pole[k]] = nearest(mix(I(f[pole[k]]), I(hz[k]), mul(K(90, 100), w)));
        fx tap = bell(dvd(clarus_q_ratio(2 * j + 1 - n, 2), K(104, 100)));
        F(AV) = nearest(mix(I(F(AV)), I(52) - 19 * tap, unit(mul(K(15, 10), w))));
        F(AH) = nearest(mix(I(F(AH)), I(30) - 13 * tap, w));
        F(AF) = nearest((ONE - w) * F(AF));
    }
    if (F(AV) <= 0)
        return;
    if (c == 'N') {
        F(FNP) = nearest(mix(I(F(FNP)), I(272), mul(w, K(79, 100))));
        F(FNZ) = nearest(mix(I(F(FNZ)), I(465), mul(w, K(8, 10))));
        F(F1) = nearest(mix(I(F(F1)), I(350), mul(w, K(75, 100))));
        F(AV) = nearest(I(F(AV)) - mul(w, K(27, 10)));
    }
    static const int hz[128][2] = {
        ['a']={587,1310}, ['E']={448,1600}, ['c']={478,1060}, ['e']={374,1570},
        ['i']={306,2115}, ['u']={372,995}, ['o']={480,1670}, ['x']={500,1010},
        ['w']={392,935}, ['y']={338,2050}, ['l']={380,1450},
    };
    /* dB, in tenths */
    static const int8_t db[128] = {
        ['a']=41, ['E']=6, ['c']=-20, ['e']=-13, ['i']=-43, ['u']=-59,
        ['x']=-10, ['w']=22, ['y']=-15, ['l']=-7,
    };
    unsigned k = (unsigned char)c;
    if (!hz[k][0])
        return;
    int f1 = hz[k][0], f2 = hz[k][1];
    fx gain = clarus_q_ratio(db[k], 10);
    if (strchr("SZyN", a)) {
        if (strchr("Eo", c)) {
            f1 = 430;
            f2 = 1810;
        } else if (c == 'a') {
            f1 = 586;
            f2 = 1500;
        } else if (strchr("cu", c)) {
            f2 += 150;
        }
    } else if (strchr("LR", a) && strchr("Eo", c)) {
        f2 = 1520;
    }
    if (F(AH) > 0)
        F(AH) = nearest(I(F(AH)) + mul(w, K(15, 10)));
    fx strength = mul(w, unit(clarus_q_ratio(F(AV), 43)));
    fx amount = mul(strength, vowel(c) ? K(78, 100) : K(55, 100));
    fx av = I(F(AV)) + mul(gain + (vowel(c) ? (stress ? K(8, 10) : -K(4, 10)) : 0), strength);
    fx second = mix(I(F(F2)), I(f2), amount);
    if (vowel(c) && strchr("SZ", a) && j < 6)
        second += clarus_q_ratio(110 * (6 - j), 6);
    if (vowel(c) && strchr("LR", a) && j < 5)
        second -= clarus_q_ratio(135 * (5 - j), 5);
    if (strchr("ox", c) && pos > ONE / 2) {
        fx tail = unit(mul(pos - ONE / 2, K(28, 10)));
        F(FNP) = nearest(mix(I(F(FNP)), I(265), tail));
        F(FNZ) = nearest(mix(I(F(FNZ)), I(515), tail));
        second = mix(second, I(1050), mul(tail, K(45, 100)));
        av -= 2 * tail;
    }
    if (final && vowel(c))
        av -= mul(I(2) + 4 * pos, strength);
    F(F1) = nearest(mix(I(F(F1)), I(f1), amount));
    F(F2) = nearest(second);
    F(AV) = nearest(av);
}

static void oral_vowel(int32_t *f, const int32_t *local, fx *level, char a, char c, char b,
                       int j, int n, int lead, bool statement)
{
    static const int hz[128][2] = {
        ['a']={681,1340}, ['E']={525,1700}, ['e']={380,1530},
        ['c']={520,1030}, ['i']={291,2180}, ['u']={319,920},
    };
    /* dB, in hundredths */
    static const int16_t db[128] = { ['a']=130, ['E']=45, ['e']=-80, ['c']=25, ['i']=-170, ['u']=-280 };
    unsigned k = (unsigned char)c;
    fx second = I(F(F2));
    if (*level > 0) {
        int f2 = hz[k][1];
        if (strchr("SZNy", a))
            f2 += c == 'a' ? 185 : c == 'E' ? 155 : strchr("cu", c) ? 176 : 0;
        if (strchr("LR", a) && c == 'E')
            f2 -= 125;
        if (b == 'y' && c == 'a')
            f2 += 82;
        fx w = unit(dvd(I(j + 1), fmax_q(I(2), clarus_q_ratio(lead, 5))));
        F(F1) = nearest(mix(I(F(F1)), I(hz[k][0]), mul(w, K(9, 10))));
        second = mix(second, I(f2), mul(w, K(92, 100)));
        *level += mul(clarus_q_ratio(db[k], 100), w);
        if (c == 'c')
            F(B1) = nearest(mix(I(F(B1)), I(150), mul(w, K(53, 100))));
        if (c == 'u') {
            *level = fmin_q(*level, I(53));
            if (b == '_' && statement)
                *level -= clarus_q_ratio(3 * j, n);
        }
    }
    if (strchr("SZLRA", a) && j < 5)
        second = mix(second, I(L(F2)), clarus_q_ratio(4 * (5 - j), 25));
    F(F2) = nearest(second);
}

static void blend(int32_t *f, int32_t *local, fx *level, const clarus_seg *g,
                  char a, char c, char b, int j, int n, bool statement)
{
    fx w = unit(fmin_q(clarus_q_ratio(2 * j + 1, 6), clarus_q_ratio(2 * (n - j) - 1, 4)));
    if (strchr("SZLRANr", c) || g->of != CLARUS_NONE || (strchr("dt", c) && strchr("LR", b))) {
        /* Keep the English glottal source and Polish consonant place. */
        for (int k = P(AH); k < CLARUS_FRAME_N; k++)
            f[k] = local[k];
        *level = I(L(AV));
        if (c == 'r')
            F(TL) = 0;
        if (c == 'A' && F(AF) > 35) {
            F(A2F) += 3;
            F(AB) = F(AB) > 5 ? F(AB) - 5 : 0;
        }
        if (strchr("SZLR", c) && F(AF) > 48)
            F(AF)++;
    } else if (vowel(c)) {
        if (strchr("ptk", a)) {
            if (*level < I(30) && I(L(AV)) > *level) {
                *level = I(L(AV));
                F(AH) = L(AH);
                F(AF) = L(AF);
            }
            if (5 * j < g->lead && F(AH) > 35)
                F(AH) = 35;
        }
        if (strchr("AZSLR", a) && j < 6) {
            static const int noise[] = {P(AF), P(A2F), P(A3F), P(A4F), P(A5F), P(A7F), P(AB)};
            for (size_t k = 0; k < CLARUS_COUNT(noise); k++)
                f[noise[k]] = local[noise[k]];
        }
        if (strchr("ox", c)) {
            for (int k = P(FNP); k <= P(BNZ); k++)
                f[k] = local[k];
            F(F1) = L(F1);
            F(F2) = L(F2);
            *level = I(L(AV));
        } else {
            oral_vowel(f, local, level, a, c, b, j, n, g->lead, statement);
        }
    } else if (c == 'y') {
        F(F2) = nearest(mix(I(F(F2)), I(L(F2)), mul(K(68, 100), w)));
        if (vowel(a)) {
            F(F1) = nearest(mix(I(F(F1)), I(L(F1)), K(72, 100)));
            if (b == '_')
                *level -= clarus_q_ratio(j, n);
        }
    } else if (strchr("bdg", c) && L(AV) > 35 && *level < I(35)) {
        *level = fmin_q(I(39), I(L(AV)));
    } else if (strchr("ptk", c) && F(AF) > 45) {
        F(AF) = nearest(mix(I(F(AF)), I(L(AF)), K(61, 100)));
    } else if (c == 'w' && b != '_') {
        F(F1) = nearest(mix(I(F(F1)), I(L(F1)), mul(w, K(64, 100))));
        F(F2) = nearest(mix(I(F(F2)), I(L(F2)), mul(w, K(52, 100))));
    } else if (c == 'l') {
        F(F2) = nearest(mix(I(F(F2)), I(L(F2)), mul(K(75, 100), w)));
    } else if (c == 'w' && *level > 0) {
        *level -= 2 * w + clarus_q_ratio(2 * j, n);
    }
}

/* The US onset of /j/ can restart voicing between two voiced vowels.
   Bridge a deep drop only within one word, and only while the Polish
   model confirms continuous voicing. Leave a slight dip in the glide. */
static void glide(pl_voice *v, clarus_voice_frame *local, uint32_t i)
{
    const pl_sound *p = &v->sound[i];
    const clarus_seg *g = &v->s->seg[i];
    if (p->symbol != 'y' || !vowel(p[-1].symbol) || !vowel(p[1].symbol) ||
        g[-1].word != g->word || g[1].word != g->word || p->lo == p->hi ||
        p[-1].lo == p->lo || p[1].hi == p->hi)
        return;
    fx a = v->level[p->lo - 1], b = v->level[p->hi];
    if (fmin_q(a, b) < I(39))
        return;
    bool drop = false;
    for (int t = p->lo; t < p->hi; t++) {
        if (local[t][P(AV)] < 39)
            return;
        if (v->level[t] < fmin_q(a, b) - I(12))
            drop = true;
    }
    if (!drop)
        return;
    for (int t = p->lo; t < p->hi; t++) {
        fx u = clarus_q_ratio(t - p->lo + 1, p->hi - p->lo + 1);
        fx level = mix(a, b, u) - 2 * clarus_q_sinpi(u);
        v->level[t] = fmax_q(v->level[t], fmin_q(level, I(local[t][P(AV)])));
    }
}

void clarus_pl_articulate(pl_voice *v, clarus_voice_frame *local)
{
    const clarus_stretch *s = v->s;
    for (uint32_t i = 0; i < s->nseg; i++) {
        const clarus_seg *g = &s->seg[i];
        pl_sound p = v->sound[i];
        char c = p.symbol;
        if (c == '_')
            continue;
        char a = i ? v->sound[i - 1].symbol : '_';
        char b = i + 1 < s->nseg ? v->sound[i + 1].symbol : '_';
        bool statement = s->phrase[g->phrase].type == 0;
        for (int t = p.lo; t < p.hi; t++) {
            int j = t - p.lo, n = p.hi - p.lo;
            polish_frame(local[t], a, c, j, n, g->stress == 1, b == '_' && statement);
            blend(v->frames[t], local[t], &v->level[t], g, a, c, b, j, n, statement);
        }
    }
}

void clarus_pl_glides(pl_voice *v, clarus_voice_frame *local)
{
    for (uint32_t i = 1; i + 1 < v->s->nseg; i++)
        glide(v, local, i);
}
