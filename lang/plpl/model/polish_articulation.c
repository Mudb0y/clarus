/* Localise the US source on the Polish clock. Parameters here are frame
   positions (seam/frame.h), frequencies in Hz and relative levels in dB. */
#include "polish_int.h"

#define P(name) CLARUS_P_##name
#define F(name) f[P(name)]
#define L(name) local[P(name)]

static void hiss(int32_t *f, char c, double edge)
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
    double w = unit((F(AF) - 30) / 18.0) * unit(edge / 1.6);
    for (size_t j = 0; j < CLARUS_COUNT(field); j++) {
        int k = field[j];
        if (target[row][j]) {
            int base = !f[k] && k >= P(A1F) && k <= P(AB) ? 28 : f[k];
            f[k] = nearest(mix(base, target[row][j], w));
        }
    }
    F(AF) = nearest(F(AF) + w * adjust[(unsigned char)c]);
}

/* The Polish controls used in the blend. The voiced tap has one short
   closure. A nasal vowel gradually couples to the nasal pole and zero. */
static void polish_frame(int32_t *f, char a, char c, int j, int n, bool stress, bool final)
{
    double edge = fmin(j + 0.5, n - j - 0.5), w = unit(edge / 3);
    double pos = (j + 0.5) / n;
    if (strchr("LRZSszA", c) && F(AF) > 30)
        hiss(f, c, edge);
    if (c == 'r') {
        static const int hz[] = {412, 1410, 2450, 3470, 4050};
        static const int pole[] = {P(F1), P(F2), P(F3), P(F4), P(F5)};
        for (size_t k = 0; k < CLARUS_COUNT(pole); k++)
            f[pole[k]] = nearest(mix(f[pole[k]], hz[k], 0.90 * w));
        double tap = bell((j + 0.5 - 0.5 * n) / 1.04);
        F(AV) = nearest(mix(F(AV), 52 - 19 * tap, unit(1.5 * w)));
        F(AH) = nearest(mix(F(AH), 30 - 13 * tap, w));
        F(AF) = nearest(F(AF) * (1 - w));
    }
    if (F(AV) <= 0)
        return;
    if (c == 'N') {
        F(FNP) = nearest(mix(F(FNP), 272, w * 0.79));
        F(FNZ) = nearest(mix(F(FNZ), 465, w * 0.8));
        F(F1) = nearest(mix(F(F1), 350, w * 0.75));
        F(AV) = nearest(F(AV) - w * 2.7);
    }
    static const int hz[128][2] = {
        ['a']={587,1310}, ['E']={448,1600}, ['c']={478,1060}, ['e']={374,1570},
        ['i']={306,2115}, ['u']={372,995}, ['o']={480,1670}, ['x']={500,1010},
        ['w']={392,935}, ['y']={338,2050}, ['l']={380,1450},
    };
    static const double db[128] = {
        ['a']=4.1, ['E']=0.6, ['c']=-2, ['e']=-1.3, ['i']=-4.3, ['u']=-5.9,
        ['x']=-1, ['w']=2.2, ['y']=-1.5, ['l']=-0.7,
    };
    unsigned k = (unsigned char)c;
    if (!hz[k][0])
        return;
    double f1 = hz[k][0], f2 = hz[k][1], gain = db[k];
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
        F(AH) = nearest(F(AH) + w * 1.5);
    double strength = w * unit(F(AV) / 43.0);
    double amount = strength * (vowel(c) ? 0.78 : 0.55);
    double av = F(AV) + (gain + (vowel(c) ? (stress ? 0.8 : -0.4) : 0)) * strength;
    double second = mix(F(F2), f2, amount);
    if (vowel(c) && strchr("SZ", a) && j < 6)
        second += 110 * (1 - j / 6.0);
    if (vowel(c) && strchr("LR", a) && j < 5)
        second -= 135 * (1 - j / 5.0);
    if (strchr("ox", c) && pos > 0.5) {
        double tail = unit((pos - 0.5) * 2.8);
        F(FNP) = nearest(mix(F(FNP), 265, tail));
        F(FNZ) = nearest(mix(F(FNZ), 515, tail));
        second = mix(second, 1050, tail * 0.45);
        av -= tail * 2;
    }
    if (final && vowel(c))
        av -= (2 + 4 * pos) * strength;
    F(F1) = nearest(mix(F(F1), f1, amount));
    F(F2) = nearest(second);
    F(AV) = nearest(av);
}

static void oral_vowel(int32_t *f, const int32_t *local, double *level, char a, char c, char b,
                       int j, int n, int lead, bool statement)
{
    static const int hz[128][2] = {
        ['a']={681,1340}, ['E']={525,1700}, ['e']={380,1530},
        ['c']={520,1030}, ['i']={291,2180}, ['u']={319,920},
    };
    static const double db[128] = { ['a']=1.3, ['E']=0.45, ['e']=-0.8, ['c']=0.25, ['i']=-1.7, ['u']=-2.8 };
    unsigned k = (unsigned char)c;
    double second = F(F2);
    if (*level > 0) {
        int f2 = hz[k][1];
        if (strchr("SZNy", a))
            f2 += c == 'a' ? 185 : c == 'E' ? 155 : strchr("cu", c) ? 176 : 0;
        if (strchr("LR", a) && c == 'E')
            f2 -= 125;
        if (b == 'y' && c == 'a')
            f2 += 82;
        double w = unit((j + 1) / fmax(2, lead / 5.0));
        F(F1) = nearest(mix(F(F1), hz[k][0], w * 0.9));
        second = mix(second, f2, w * 0.92);
        *level += db[k] * w;
        if (c == 'c')
            F(B1) = nearest(mix(F(B1), 150, w * 0.53));
        if (c == 'u') {
            *level = fmin(*level, 53);
            if (b == '_' && statement)
                *level -= 3.0 * j / n;
        }
    }
    if (strchr("SZLRA", a) && j < 5)
        second = mix(second, L(F2), 0.8 * (1 - j / 5.0));
    F(F2) = nearest(second);
}

static void blend(int32_t *f, int32_t *local, double *level, const clarus_seg *g,
                  char a, char c, char b, int j, int n, bool statement)
{
    double w = unit(fmin((j + 0.5) / 3, (n - j - 0.5) / 2));
    if (strchr("SZLRANr", c) || g->of != CLARUS_NONE || (strchr("dt", c) && strchr("LR", b))) {
        /* Keep the English glottal source and Polish consonant place. */
        for (int k = P(AH); k < CLARUS_FRAME_N; k++)
            f[k] = local[k];
        *level = L(AV);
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
            if (*level < 30 && L(AV) > *level) {
                *level = L(AV);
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
            *level = L(AV);
        } else {
            oral_vowel(f, local, level, a, c, b, j, n, g->lead, statement);
        }
    } else if (c == 'y') {
        F(F2) = nearest(mix(F(F2), L(F2), 0.68 * w));
        if (vowel(a)) {
            F(F1) = nearest(mix(F(F1), L(F1), 0.72));
            if (b == '_')
                *level -= (double)j / n;
        }
    } else if (strchr("bdg", c) && L(AV) > 35 && *level < 35) {
        *level = fmin(39, L(AV));
    } else if (strchr("ptk", c) && F(AF) > 45) {
        F(AF) = nearest(mix(F(AF), L(AF), 0.61));
    } else if (c == 'w' && b != '_') {
        F(F1) = nearest(mix(F(F1), L(F1), w * 0.64));
        F(F2) = nearest(mix(F(F2), L(F2), w * 0.52));
    } else if (c == 'l') {
        F(F2) = nearest(mix(F(F2), L(F2), 0.75 * w));
    } else if (c == 'w' && *level > 0) {
        *level -= w * 2 + 2.0 * j / n;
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
    double a = v->level[p->lo - 1], b = v->level[p->hi];
    if (fmin(a, b) < 39)
        return;
    bool drop = false;
    for (int t = p->lo; t < p->hi; t++) {
        if (local[t][P(AV)] < 39)
            return;
        if (v->level[t] < fmin(a, b) - 12)
            drop = true;
    }
    if (!drop)
        return;
    for (int t = p->lo; t < p->hi; t++) {
        double u = (t - p->lo + 1.0) / (p->hi - p->lo + 1.0);
        double level = mix(a, b, u) - 2 * sin(3.141592653589793 * u);
        v->level[t] = fmax(v->level[t], fmin(level, local[t][P(AV)]));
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
