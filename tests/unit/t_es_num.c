/*
 * tests/unit/t_es_num.c -- the number reader of Spanish (lang/es/src/num.c), run through the front end as
 * the engine runs it, in both dialects. A case marked `rule` holds what a published source requires: the
 * grammar of the numbers (RAE and ASALE, Nueva gramatica, ch. 21: the words of the cardinals and the
 * ordinals, `un` and `una` before a noun, `mil` never `un mil`, `de` after a count of millions of a thing)
 * or the CLDR 49 data the reader takes its words from (the spell-out rules, the names of signs and units,
 * day periods). A case marked `self` records a local choice where grammar rules allow multiple
 * valid forms. All inputs are synthetic test numbers.
 */
#include "t_front_fix.h"

static fx F;

static int open_lang(const char *tag)
{
    const clarus_lang *lg = NULL;
    clarus_lang_env env;

    for (int i = 0; i < clarus_lang_count(); i++)
        if (strcmp(clarus_lang_at(i)->tag, tag) == 0)
            lg = clarus_lang_at(i);
    CHECK(lg != NULL);
    if (lg == NULL)
        return -1;
    memset(&F, 0, sizeof F);
    CHECK_EQ(clarus_langdata_open(&F.L, lg->pack, *lg->pack_size, NULL, NULL), 0);
    F.lang = *lg;
    memset(&env, 0, sizeof env);
    env.ctx = &F;
    env.dict = fx_dict;
    env.cancelled = fx_never;
    CHECK_EQ(clarus_front_open_any(&F.lang, &F.L, &env, &F.st), 0);
    CHECK_EQ(clarus_input_create(&F.in), 0);
    CHECK_EQ(clarus_arena_create(&F.arena, 1 << 16, 1 << 26), 0);
    return 0;
}

static void close_lang(void)
{
    F.lang.ops->close(F.st);
    clarus_input_destroy(F.in);
    clarus_arena_destroy(F.arena);
}

/* the words of a text, joined by spaces; a break is `|` followed by its mark */
static void said(const char *text, char *out, size_t cap)
{
    clarus_buf b = CLARUS_BUF_INIT;
    char *line, *save;
    size_t n = 0;

    clarus_input_clear(F.in);
    F.index = 0;
    out[0] = 0;
    CHECK_EQ(fx_feed(&F, text), 0);
    CHECK_EQ(fx_all(&F, &b), 0);
    clarus_buf_putc(&b, 0);
    for (line = strtok_r((char *)b.p, "\n", &save); line != NULL; line = strtok_r(NULL, "\n", &save)) {
        if (strncmp(line, "word\t", 5) == 0) {
            const char *w = line + 5;
            size_t k = strcspn(w, "\t");

            if (n + k + 2 < cap) {
                if (n != 0)
                    out[n++] = ' ';
                memcpy(out + n, w, k);
                n += k;
                out[n] = 0;
            }
        }
    }
    clarus_buf_free(&b);
}

static void check(const char *input, const char *want)
{
    char got[512];

    said(input, got, sizeof got);
    if (strcmp(got, want) != 0)
        fprintf(stderr, "t_es_num: '%s' read as '%s', wanted '%s'\n", input, got, want);
    CHECK_STR(got, want);
}

static void both(void)
{
    /* rule NGLE 21, CLDR spell-out: the cardinals */
    check("7", "siete");
    check("17", "diecisiete");
    check("38", "treinta y ocho");
    check("34", "treinta y cuatro");
    check("100500", "cien mil quinientos");     /* cien before mil */
    check("1450", "mil cuatrocientos cincuenta"); /* never `un mil` */
    check("31000", "treinta y un mil");
    check("1300000", "un mill\xf3n trescientos mil");
    check("6000000", "seis millones");
    check("4000000000", "cuatro mil millones");
    /* rule NGLE 21: un before a masculine noun, una before a feminine one */
    check("1 tabulo", "un tabulo");
    check("1 tabula", "una tabula");
    check("71 tabulas", "setenta y una tabulas");
    check("301 tabulas", "trescientas una tabulas");
    check("301 tabulos", "trescientos un tabulos");
    /* rule NGLE 21: a hundred is `cien` alone and `ciento` before other numbers */
    check("100 tabulas", "cien tabulas");
    check("140 tabulas", "ciento cuarenta tabulas");
    /* self: a number begun with a nought, or of thirteen digits or more, is read digit by digit */
    check("0042", "cero cero cuatro dos");
    check("4455667788991", "cuatro cuatro cinco cinco seis seis siete siete ocho ocho nueve nueve un");
    /* rule CLDR spell-out (x,x: coma; -x: menos) and the CLDR's name of the plus sign */
    check("9,81", "nueve coma ochenta y uno");
    check("-13", "menos trece");
    check("+12", "signo m\xe1s doce");
    /* rule CLDR: the percent sign after a number is the long name of the unit */
    check("35%", "treinta y cinco por ciento");
    /* rule NGLE 21, CLDR spell-out: ordinals agree with their sign in gender */
    check("8\xba", "octavo");
    check("7\xaa", "s\xe9ptima");
    check("17\xba", "decimos\xe9ptimo");
    check("41\xba", "cuadrag\xe9simo primero");
    check("su 3\xba cumplea\xf1os", "su tercer cumplea\xf1os");
    /* rule NGLE 21: dates are said day, `de`, month, `del`, year */
    check("17/3/2011", "diecisiete de marzo del dos mil once");
    check("28/2/1987", "veintiocho de febrero del mil novecientos ochenta y siete");
    /* rule NGLE 21: a year of two digits is said as the number it is */
    check("9/4/07", "nueve de abril del siete");
    /* rule NGLE 21: the hour is feminine, minutes follow `y`, the article is not said twice */
    check("5:35", "las cinco y treinta y cinco");
    check("1:50", "la una y cincuenta");
    check("18:00", "las dieciocho");
    check("desde las 22:10", "desde las veintid\xf3s y diez");
    /* rule CLDR: the part of the day after AM or PM is the day period of the hour */
    check("4:25 PM", "las cuatro y veinticinco de la tarde");
    check("10:20 AM", "las diez y veinte de la ma\xf1" "ana");
    check("8:40 PM", "las ocho y cuarenta de la noche");
    /* rule NGLE 21: money is the amount and the name of the currency in the number's plural; `de` after millions */
    check("8 \x80", "ocho euros");
    check("31 \x80", "treinta y un euros");
    check("$3000000", "tres millones de d\xf3lares");
    check("\x80" "1", "un euro");
    /* rule Ortografia ch. III: a hyphen between two numbers is said by the name of the mark */
    check("14-19", "catorce guion diecinueve");
    /* self (convention G7): between two years of four digits it is a range, said with `a` */
    check("1936-1939", "mil novecientos treinta y seis a mil novecientos treinta y nueve");
    /* rule CLDR: a sum, its signs said by the CLDR's names */
    check("3 + 5 = 8", "tres signo m\xe1s cinco igual ocho");
    /* rule CLDR: the degree sign after a number is the long name of the unit, one or other */
    check("18\xb0" "F", "dieciocho grados efe");
    check("-1\xb0", "menos uno grado");
}

static void castilian(void)
{
    /* rule Ortografia (numerical expressions): a full stop between groups of three digits is a thousands mark in Castile, a comma the decimal one */
    check("7.000", "siete mil");
    check("45.678,12", "cuarenta y cinco mil seiscientos setenta y ocho coma doce");
    check("7,000", "siete coma cero cero cero");
    /* self (convention G1): a space groups thousands in Castile */
    check("7 000", "siete mil");
    check("654 321", "seiscientos cincuenta y cuatro mil trescientos veintiuno");
    check("21 43 65", "veintiuno cuarenta y tres sesenta y cinco");
    /* self (convention G2): the hour with a full stop or an h, in Castile only */
    check("11.45", "las once y cuarenta y cinco");
    check("6h15", "las seis y quince");
    /* self (convention G5): a string of eight digits that is a date, in Castile only */
    check("20180923", "veintitr\xe9s de septiembre del dos mil dieciocho");
    /* self (convention G4): three groups of three digits, said digit by digit */
    check("678 901 234", "seis siete ocho nueve cero uno dos tres cuatro");
}

static void latin(void)
{
    check("7,000", "siete mil");
    check("45,678", "cuarenta y cinco mil seiscientos setenta y ocho");
    check("7.000", "siete punto cero cero cero");
    check("9.81", "nueve punto ochenta y uno");
    check("11.45", "once punto cuarenta y cinco");
    check("7 000", "siete cero cero cero");
    check("20180923", "veinte millones ciento ochenta mil novecientos veintitr\xe9s");
}

int main(void)
{
    open_lang("eses");
    both();
    castilian();
    close_lang();
    open_lang("esus");
    both();
    latin();
    close_lang();
    return clarus_test_end();
}
