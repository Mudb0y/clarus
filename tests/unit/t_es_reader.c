/*
 * tests/unit/t_es_reader.c -- the reader of Spanish (lang/es/src/reader.c), run through the front end as the
 * engine runs it, in both dialects: how a token is cut, what the marks in it do (the breaks they make and
 * the end of a sentence), the inverted marks, the letters said by name, the capitals said as words or
 * spelled, the Roman numerals, the pieces of an e-mail address, and the abbreviation dictionary. The
 * expectations are what the orthography requires of a mark and a token (RAE and ASALE, Ortografia 2010, by
 * chapter) or, marked `self`, local policy choices where the orthography leaves options. Inputs
 * use constructed test tokens.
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

/* what the front end made of a text: its words joined by spaces, and for each break `|` and the mark
   (`.` a sentence end, `,` a comma's break; a sentence end is written `/` after the mark) */
static void read_text(const char *text, char *out, size_t cap)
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
        char piece[64];
        const char *f1;
        size_t k;

        if (strncmp(line, "word\t", 5) == 0) {
            f1 = line + 5;
            k = strcspn(f1, "\t");
            snprintf(piece, sizeof piece, "%s%.*s", n != 0 ? " " : "", (int)k, f1);
        } else if (strncmp(line, "break\t", 6) == 0) {
            char kind[16], mark[16];

            if (sscanf(line, "break\t%15s\t%*s\t%15s", kind, mark) != 2)
                continue;
            if (strcmp(kind, "mode") == 0 || strcmp(kind, "commit") == 0)
                continue;
            snprintf(piece, sizeof piece, " |%s", strcmp(mark, "-") == 0 ? "" : mark);
            if (strcmp(kind, "sentence") == 0)
                strncat(piece, "/", sizeof piece - strlen(piece) - 1);
        } else {
            continue;
        }
        if (n + strlen(piece) + 1 < cap) {
            memcpy(out + n, piece, strlen(piece) + 1);
            n += strlen(piece);
        }
    }
    clarus_buf_free(&b);
}

static void check(const char *input, const char *want)
{
    char got[512];

    read_text(input, got, sizeof got);
    if (strcmp(got, want) != 0)
        fprintf(stderr, "t_es_reader: '%s' read as '%s', wanted '%s'\n", input, got, want);
    CHECK_STR(got, want);
}

static void both(void)
{
    /* rule Ortografia ch. III: a comma breaks, a stop ends the sentence */
    check("tabulo, tabula.", "tabulo |, tabula |./");
    /* rule Ortografia ch. III: `?` and `!` end a sentence before a word that does not begin with a small letter */
    check("tabulo? Tabula.", "tabulo |?/ tabula |./");
    check("tabulo? tabula.", "tabulo |? tabula |./");
    /* rule Ortografia ch. III: the inverted marks open a question or an exclamation and break inside a sentence */
    check("\xbftabulo?", "tabulo |?/");
    check("tabulo \xbftabula?", "tabulo |\xbf tabula |?/");
    /* rule Ortografia ch. III: a hyphen joins, a slash between letters is said */
    check("tabulo-tabula", "tabulo tabula");
    check("tabulo/tabula", "tabulo barra tabula");
    /* rule Ortografia ch. I: a letter alone, in capitals, is named; the names of the vowels A, E, O, U and Y are words */
    check("B", "be");
    check("A tabulo", "a tabulo");
    /* rule phonotactics (NGLE, Fonetica y fonologia 8): a token with no vowel is spelled */
    check("tbl", "te be ele");
    /* rule phonotactics: capitals of a shape no word of the language has are spelled; the others are words */
    check("TBL", "te be ele");
    check("TABU", "tabu");
    /* rule Ortografia: dotted initials are named letter by letter, their stops silent */
    check("J.R.", "jota erre");
    /* self: Roman numerals II to IV and VII to IX are ordinals, XI to XXXIX cardinals; I V X VI need a word of two
       letters or more written with a capital before them (convention I1) */
    check("tabulo III", "tabulo tercero");
    check("tabulo XVII", "tabulo diecisiete");
    check("Tabulo X", "tabulo d\xe9" "cimo");
    check("tabulo X", "tabulo equis");
    check("Tabula VI", "tabula sexta");
    /* convention K1 (self): the piece of an address before the @ is spelled, the domain read, a hyphen in it said */
    check("ab@tab-ulo.es", "a be arroba tab guion ulo punto es");
    /* rule NGLE 21: letters that stand before digits are named */
    check("ab4", "a be cuatro");
    check("4ab", "cuatro ab");
    /* rule Ortografia: brackets break and say nothing */
    check("tabulo (tabula) tabulo", "tabulo |( tabula |) tabulo");
}

static void with_dictionary(void)
{
    /* the abbreviation dictionary on: the CLDR's short names are expanded, units after a number in its plural */
    F.ts.abbreviations = 1;
    check("8 cm", "ocho cent\xedmetros");
    check("1 dm", "un dec\xedmetro");
    check("31 h", "treinta y una horas");
    check("jue.", "jueves |./");
    check("12 ene", "doce enero");
    F.ts.abbreviations = 0;
    check("8 cm", "ocho ce eme");
}

int main(void)
{
    open_lang("eses");
    both();
    with_dictionary();
    close_lang();
    open_lang("esus");
    both();
    with_dictionary();
    close_lang();
    return clarus_test_end();
}
