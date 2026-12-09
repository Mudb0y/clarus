/*
 * gen_synth -- writes the synthesiser's tables as one C source file on standard output.
 *
 * Every table is generated in double precision from its analytical formula:
 *
 *   clarus_synth_pow2_20        round(2^14 * 2^(i/20)), i = 0..19
 *   clarus_synth_decay[rate]    round(2^15 * exp(-pi * bw / SR)), bw = 10..4000
 *   clarus_synth_cos[rate]      round(2^15 * cos(2 pi f / SR)), f = 10..5000
 *   clarus_synth_tilt[rate]     effective rows (A, B, C) of the tilt filter for tl = 1..35,
 *                            found by bisection between the four endpoints with three special-case
 *                            adjustments
 *   clarus_synth_flutter_sine   floor(6.5536 * sin(pi i / 100)), i = 0..49; [50] = 0
 *   clarus_synth_flutter_rate   round(2 pi f 2^15 / 1000), f = 12.7, 7.1, 4.7
 *
 * Only the two native rates (8000, 11025 Hz) and active tilt rows 1..35 are emitted.
 *
 * Before printing, self-checks verify anchor values across all tables and tilt search steps.
 * tests/unit/t_synth_tables.c independently checks the compiled tables and their hashes.
 *
 * C library and libm only.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define PI 3.14159265358979323846

enum { DECAY_N = 3991, COS_N = 4991, TILT_ROWS = 42, TILT_USED = 35 };

static const int rate_hz[2] = { 8000, 11025 };

static int failures;

static void expect_int(const char *what, long got, long want)
{
    if (got != want) {
        fprintf(stderr, "gen_synth: %s is %ld, expected %ld\n", what, got, want);
        failures++;
    }
}

static void expect_real(const char *what, double got, double want, double tol)
{
    if (!(fabs(got - want) <= tol)) {
        fprintf(stderr, "gen_synth: %s is %.9f, expected %.9f\n", what, got, want);
        failures++;
    }
}

/* round to nearest; no entry of any table is an exact half. */
static long nearest(double x)
{
    return (long)floor(x + 0.5);
}

/* ---- closed-form tables (pow2, decay, cosine, flutter) --------------------------------------- */

static long pow2_20(int i)              { return nearest(16384.0 * pow(2.0, (double)i / 20.0)); }
static long decay(int sr, int bw)       { return nearest(32768.0 * exp(-PI * (double)bw / (double)sr)); }
static long cosine(int sr, int f)       { return nearest(32768.0 * cos(2.0 * PI * (double)f / (double)sr)); }
static long flutter_sine(int i)         { return i >= 50 ? 0 : (long)floor(6.5536 * sin(PI * (double)i / 100.0)); }
static long flutter_rate(double f)      { return nearest(2.0 * PI * f * 32768.0 / 1000.0); }

/* ---- tilt filter ----------------------------------------------------------------------------- */

typedef struct design {
    double p1, p2;          /* the weights of y[n-1] and y[n-2]                    */
    double d300, d3000;     /* D(300) and D(3000)                                  */
    double T;               /* 20 log10(D(300) / D(3000)), dB                      */
} design;

typedef struct row {
    long a, b, c;           /* the stored row of 4.2                               */
    int  a_scale, b_scale;
} row;

static double D(double p1, double p2, double f, int sr)
{
    double phi = 2.0 * PI * f / (double)sr;
    double re = 1.0 - p1 * cos(phi) - p2 * cos(2.0 * phi);
    double im = p1 * sin(phi) + p2 * sin(2.0 * phi);
    return sqrt(re * re + im * im);
}

/* Two-pole tilt filter design for a bandwidth w, in hertz. */
static design design_of(double w, int sr)
{
    design d;
    double r = exp(-PI * w / (double)sr);
    double theta = 2.0 * PI * (3.0 * w / 8.0) / (double)sr;
    d.p1 = 2.0 * r * cos(theta);
    d.p2 = -r * r;
    d.d300 = D(d.p1, d.p2, 300.0, sr);
    d.d3000 = D(d.p1, d.p2, 3000.0, sr);
    d.T = 20.0 * log10(d.d300 / d.d3000);
    return d;
}

/* Stored tilt filter row for a bandwidth w: three fixed-point floors. */
static row row_of(double w, int sr)
{
    design d = design_of(w, sr);
    row q;
    q.a_scale = 0;
    q.a = (long)floor(d.d300 * 32768.0);
    q.b_scale = d.p1 >= 1.0 ? 1 : 0;
    q.b = (long)floor(d.p1 * 32768.0 / (q.b_scale ? 2.0 : 1.0));
    q.c = (long)floor(d.p2 * 32768.0);
    return q;
}

static const double tilt_ends[2][2] = {         /* fitted search bracket endpoints, lower and upper */
    { 402.58, 4515.84 },
    { 405.227, 5544.075 }
};

/*
 * Bisection search for tilt row tl at rate index ri with tolerance tol. Returns the midpoint
 * step count (from 1) and stores the bandwidth in *w, or 0 if 40 halvings do not meet tol
 * (in which case the row repeats the previous row).
 */
static int tilt_search(int ri, int tl, double tol, double *w)
{
    double lo = tilt_ends[ri][0], hi = tilt_ends[ri][1];

    for (int step = 1; step <= 40; step++) {
        double mid = (lo + hi) / 2.0;
        double e = design_of(mid, rate_hz[ri]).T + (double)tl;
        if (fabs(e) < tol) {
            *w = mid;
            return step;
        }
        if (e > 0.0)
            hi = mid;
        else
            lo = mid;
    }
    return 0;
}

/* Rows 1 to 41 of one rate, including the three special-case adjustments. rows[0] is unused. */
static void tilt_rows(int ri, row rows[TILT_ROWS], int steps[TILT_ROWS])
{
    for (int tl = 1; tl < TILT_ROWS; tl++) {
        double w = 0.0;
        /* Exception 1: 8,000 Hz, tl = 25, is found with half the tolerance. */
        double tol = (ri == 0 && tl == 25) ? 0.005 : 0.01;

        steps[tl] = tilt_search(ri, tl, tol, &w);
        if (steps[tl] != 0) {
            rows[tl] = row_of(w, rate_hz[ri]);
        } else if (tl > 1) {
            rows[tl] = rows[tl - 1];
        } else {
            fprintf(stderr, "gen_synth: the tilt search found no row 1 at %d Hz\n", rate_hz[ri]);
            failures++;
            rows[tl] = row_of(tilt_ends[ri][1], rate_hz[ri]);
        }
        /* Exceptions 2 and 3: 11,025 Hz, tl = 21 (b and c one count above the floors) and
           tl = 23 (b one count above). */
        if (ri == 1 && tl == 21) {
            rows[tl].b += 1;
            rows[tl].c += 1;
        }
        if (ri == 1 && tl == 23)
            rows[tl].b += 1;
    }
}

static long floor_div(long x, long d)       /* floor(x / d) for d > 0 */
{
    long q = x / d;
    return (x % d != 0 && x < 0) ? q - 1 : q;
}

/* Effective coefficients the synthesiser computes from a stored row (a_scale <= 2, b_scale <= 1). */
static void effective(const row *q, long abc[3])
{
    abc[0] = floor_div(q->a * (1L << q->a_scale), 4);
    abc[1] = 2 * floor_div(floor_div(q->b * (1L << q->b_scale), 2), 2);
    abc[2] = 4 * floor_div(q->c, 4);
}

static void expect_row(const char *what, const row *q, long a, long b, long c, int as, int bs,
                       long A, long B, long C)
{
    long abc[3];
    char name[96];

    effective(q, abc);
    snprintf(name, sizeof name, "%s, a", what);        expect_int(name, q->a, a);
    snprintf(name, sizeof name, "%s, b", what);        expect_int(name, q->b, b);
    snprintf(name, sizeof name, "%s, c", what);        expect_int(name, q->c, c);
    snprintf(name, sizeof name, "%s, a_scale", what);  expect_int(name, q->a_scale, as);
    snprintf(name, sizeof name, "%s, b_scale", what);  expect_int(name, q->b_scale, bs);
    snprintf(name, sizeof name, "%s, A", what);        expect_int(name, abc[0], A);
    snprintf(name, sizeof name, "%s, B", what);        expect_int(name, abc[1], B);
    snprintf(name, sizeof name, "%s, C", what);        expect_int(name, abc[2], C);
}

/* ---- self-check anchors ---------------------------------------------------------------------- */

static void self_check(row tilt[2][TILT_ROWS], int steps[2][TILT_ROWS])
{
    design d;
    row q;
    double w;

    /* pow2_20 */
    expect_int("POW2_20[0]", pow2_20(0), 16384);
    expect_int("POW2_20[10]", pow2_20(10), 23170);
    expect_int("POW2_20[12]", pow2_20(12), 24834);
    expect_int("POW2_20[19]", pow2_20(19), 31652);
    /* decay */
    expect_int("DECAY_8K at 10", decay(8000, 10), 32640);
    expect_int("DECAY_8K at 716", decay(8000, 716), 24737);
    expect_int("DECAY_8K at 4000", decay(8000, 4000), 6812);
    expect_int("DECAY_11K at 10", decay(11025, 10), 32675);
    expect_int("DECAY_11K at 2554", decay(11025, 2554), 15827);
    expect_int("DECAY_11K at 4000", decay(11025, 4000), 10482);
    /* cosine */
    expect_int("COS_8K at 10", cosine(8000, 10), 32767);
    expect_int("COS_8K at 1434", cosine(8000, 1434), 14091);
    expect_int("COS_8K at 2000", cosine(8000, 2000), 0);
    expect_int("COS_8K at 4000", cosine(8000, 4000), -32768);
    expect_int("COS_8K at 5000", cosine(8000, 5000), -23170);
    expect_int("COS_11K at 10", cosine(11025, 10), 32767);
    expect_int("COS_11K at 540", cosine(11025, 540), 31229);
    expect_int("COS_11K at 2000", cosine(11025, 2000), 13689);
    expect_int("COS_11K at 5000", cosine(11025, 5000), -31380);
    /* flutter_sine */
    expect_int("FLUTTER_SINE[4]", flutter_sine(4), 0);
    expect_int("FLUTTER_SINE[5]", flutter_sine(5), 1);
    expect_int("FLUTTER_SINE[37]", flutter_sine(37), 6);
    expect_int("FLUTTER_SINE[49]", flutter_sine(49), 6);
    expect_int("FLUTTER_SINE[50]", flutter_sine(50), 0);
    /* flutter_rate */
    expect_int("FLUTTER_RATE[0]", flutter_rate(12.7), 2615);
    expect_int("FLUTTER_RATE[1]", flutter_rate(7.1), 1462);
    expect_int("FLUTTER_RATE[2]", flutter_rate(4.7), 968);

    /* tilt filter design at two bandwidths */
    d = design_of(1000.0, 11025);
    expect_real("p1 at 11025 Hz, w = 1000", d.p1, 1.469882827, 1e-9);
    expect_real("p2 at 11025 Hz, w = 1000", d.p2, -0.565580055, 1e-9);
    expect_real("D(300) at 11025 Hz, w = 1000", d.d300, 0.103793871, 1e-9);
    expect_real("D(3000) at 11025 Hz, w = 1000", d.d3000, 1.740672575, 1e-9);
    expect_real("T at 11025 Hz, w = 1000", d.T, -24.490908, 1e-6);
    q = row_of(1000.0, 11025);
    expect_row("the row at 11025 Hz, w = 1000", &q, 3401, 24082, -18533, 0, 1, 850, 24082, -18536);
    d = design_of(3000.0, 8000);
    expect_real("p1 at 8000 Hz, w = 3000", d.p1, 0.390613672, 1e-9);
    expect_real("p2 at 8000 Hz, w = 3000", d.p2, -0.094780225, 1e-9);
    expect_real("D(300) at 8000 Hz, w = 3000", d.d300, 0.706272555, 1e-9);
    expect_real("D(3000) at 8000 Hz, w = 3000", d.d3000, 1.329033911, 1e-9);
    expect_real("T at 8000 Hz, w = 3000", d.T, -5.491275, 1e-6);
    q = row_of(3000.0, 8000);
    expect_row("the row at 8000 Hz, w = 3000", &q, 23143, 12799, -3106, 0, 0, 5785, 6398, -3108);

    /* tilt filter bisection search */
    w = (tilt_ends[1][0] + tilt_ends[1][1]) / 2.0;
    expect_real("the first midpoint at 11025 Hz", w, 2974.651, 1e-3);
    expect_real("T at the first midpoint, 11025 Hz", design_of(w, 11025).T, -7.4840, 1e-4);
    expect_int("midpoints for tl = 1 at 11025 Hz", tilt_search(1, 1, 0.01, &w), 9);
    expect_real("w for tl = 1 at 11025 Hz", w, 5534.0382, 1e-4);
    expect_real("T for tl = 1 at 11025 Hz", design_of(w, 11025).T, -1.00268, 1e-5);
    expect_int("midpoints for tl = 20 at 11025 Hz", tilt_search(1, 20, 0.01, &w), 7);
    expect_real("w for tl = 20 at 11025 Hz", w, 1328.6138, 1e-4);
    expect_real("T for tl = 20 at 11025 Hz", design_of(w, 11025).T, -20.00467, 1e-5);
    w = (tilt_ends[0][0] + tilt_ends[0][1]) / 2.0;
    expect_real("the first midpoint at 8000 Hz", w, 2459.21, 1e-2);
    expect_real("T at the first midpoint, 8000 Hz", design_of(w, 8000).T, -8.3126, 1e-4);
    expect_int("midpoints for tl = 1 at 8000 Hz", tilt_search(0, 1, 0.01, &w), 9);
    expect_real("w for tl = 1 at 8000 Hz", w, 4507.8063, 1e-4);
    expect_real("T for tl = 1 at 8000 Hz", design_of(w, 8000).T, -0.99983, 1e-5);
    expect_int("midpoints for tl = 20 at 8000 Hz", tilt_search(0, 20, 0.01, &w), 11);
    expect_real("w for tl = 20 at 8000 Hz", w, 1171.8078, 1e-4);
    expect_real("T for tl = 20 at 8000 Hz", design_of(w, 8000).T, -19.99479, 1e-5);
    /* T at the lower ends, which is why the last rows are copies */
    expect_real("T at the lower end, 8000 Hz", design_of(tilt_ends[0][0], 8000).T, -33.08, 5e-3);
    expect_real("T at the lower end, 11025 Hz", design_of(tilt_ends[1][0], 11025).T, -35.07, 5e-3);
    /* exception 1: the 9th midpoint is passed over and the 13th taken */
    expect_int("midpoints for tl = 25 at 8000 Hz, tolerance 0.01", tilt_search(0, 25, 0.01, &w), 9);
    expect_real("w of that midpoint", w, 844.434, 1e-3);
    expect_int("midpoints for tl = 25 at 8000 Hz", steps[0][25], 13);
    /* which rows the search finds and which are copies */
    for (int tl = 1; tl < TILT_ROWS; tl++) {
        char name[64];
        snprintf(name, sizeof name, "whether 8000 Hz row %d was found", tl);
        expect_int(name, steps[0][tl] != 0, tl <= 33);
        snprintf(name, sizeof name, "whether 11025 Hz row %d was found", tl);
        expect_int(name, steps[1][tl] != 0, tl <= 35);
    }

    /* tilt filter anchor rows, stored and effective */
    expect_row("TILT_COEF_8K row 1", &tilt[0][1], 31002, 2686, -951, 0, 0, 7750, 1342, -952);
    expect_row("TILT_COEF_8K row 33", &tilt[0][33], 2142, 27720, -23792, 0, 1, 535, 27720, -23792);
    expect_row("TILT_COEF_8K row 35", &tilt[0][35], 2142, 27720, -23792, 0, 1, 535, 27720, -23792);
    expect_row("TILT_COEF_8K row 41", &tilt[0][41], 2142, 27720, -23792, 0, 1, 535, 27720, -23792);
    expect_row("TILT_COEF_11K row 1", &tilt[1][1], 29039, 5123, -1399, 0, 0, 7259, 2560, -1400);
    expect_row("TILT_COEF_11K row 35", &tilt[1][35], 1183, 29051, -25956, 0, 1, 295, 29050, -25956);
    expect_row("TILT_COEF_11K row 41", &tilt[1][41], 1183, 29051, -25956, 0, 1, 295, 29050, -25956);
}

/* ---- output ---------------------------------------------------------------------------------- */

static void need_int16(const char *what, long v)
{
    if (v < -32768 || v > 32767) {
        fprintf(stderr, "gen_synth: %s = %ld does not fit sixteen bits\n", what, v);
        failures++;
    }
}

static void print_list(const long *v, int n, const char *indent)
{
    for (int i = 0; i < n; i++) {
        if (i % 12 == 0)
            printf("%s", indent);
        printf("%ld,%s", v[i], (i % 12 == 11 || i == n - 1) ? "\n" : " ");
    }
}

int main(void)
{
    static long buf[COS_N];
    static row tilt[2][TILT_ROWS];
    static int steps[2][TILT_ROWS];

    for (int ri = 0; ri < 2; ri++)
        tilt_rows(ri, tilt[ri], steps[ri]);
    self_check(tilt, steps);

    /* Every value must fit the sixteen bits it is stored in. */
    for (int i = 0; i < 20; i++)
        need_int16("POW2_20", pow2_20(i));
    for (int ri = 0; ri < 2; ri++) {
        for (int bw = 10; bw <= 4000; bw++)
            need_int16("DECAY", decay(rate_hz[ri], bw));
        for (int f = 10; f <= 5000; f++)
            need_int16("COS", cosine(rate_hz[ri], f));
        for (int tl = 1; tl <= TILT_USED; tl++) {
            long abc[3];
            effective(&tilt[ri][tl], abc);
            need_int16("a tilt coefficient", abc[0]);
            need_int16("a tilt coefficient", abc[1]);
            need_int16("a tilt coefficient", abc[2]);
        }
    }
    if (failures != 0) {
        fprintf(stderr, "gen_synth: %d check(s) failed; no table written\n", failures);
        return EXIT_FAILURE;
    }

    puts("/* Generated by tools/gen/gen_synth.c.");
    puts("   Do not edit: change the generator. Declared in synth/synth_int.h. */");
    puts("#include \"synth/synth_int.h\"");
    puts("");

    puts("const int16_t clarus_synth_pow2_20[CLARUS_SYNTH_POW2_N] = {");
    for (int i = 0; i < 20; i++)
        buf[i] = pow2_20(i);
    print_list(buf, 20, "    ");
    puts("};");
    puts("");

    puts("const int16_t clarus_synth_decay[CLARUS_SYNTH_RATES][CLARUS_SYNTH_DECAY_N] = {");
    for (int ri = 0; ri < 2; ri++) {
        printf("    {   /* %d Hz */\n", rate_hz[ri]);
        for (int bw = 10; bw <= 4000; bw++)
            buf[bw - 10] = decay(rate_hz[ri], bw);
        print_list(buf, DECAY_N, "        ");
        puts("    },");
    }
    puts("};");
    puts("");

    puts("const int16_t clarus_synth_cos[CLARUS_SYNTH_RATES][CLARUS_SYNTH_COS_N] = {");
    for (int ri = 0; ri < 2; ri++) {
        printf("    {   /* %d Hz */\n", rate_hz[ri]);
        for (int f = 10; f <= 5000; f++)
            buf[f - 10] = cosine(rate_hz[ri], f);
        print_list(buf, COS_N, "        ");
        puts("    },");
    }
    puts("};");
    puts("");

    puts("/* The effective rows (A, B, C); row 0 is not a filter (tl = 0 switches the filter off). */");
    puts("const int16_t clarus_synth_tilt[CLARUS_SYNTH_RATES][CLARUS_SYNTH_TILT_MAX + 1][3] = {");
    for (int ri = 0; ri < 2; ri++) {
        printf("    {   /* %d Hz */\n", rate_hz[ri]);
        puts("        { 0, 0, 0 },");
        for (int tl = 1; tl <= TILT_USED; tl++) {
            long abc[3];
            effective(&tilt[ri][tl], abc);
            printf("        { %ld, %ld, %ld },\n", abc[0], abc[1], abc[2]);
        }
        puts("    },");
    }
    puts("};");
    puts("");

    puts("const int16_t clarus_synth_flutter_sine[CLARUS_SYNTH_FLUTTER_N] = {");
    for (int i = 0; i <= 50; i++)
        buf[i] = flutter_sine(i);
    print_list(buf, 51, "    ");
    puts("};");
    puts("");

    printf("const int16_t clarus_synth_flutter_rate[3] = { %ld, %ld, %ld };\n",
           flutter_rate(12.7), flutter_rate(7.1), flutter_rate(4.7));

    return ferror(stdout) ? EXIT_FAILURE : EXIT_SUCCESS;
}
