/*
 * tests/unit/t_pron_second.c -- the three things a notation reader asks of an inventory beyond
 * which symbols are vowels, each on an inventory made by hand (no pack, no language data):
 *
 *   `second`   a vowel flagged so, directly after a syllable's nucleus, is that nucleus's second
 *              half and not a nucleus of its own (pack/schema.h, THE RULE OF THE NUCLEUS): the
 *              reader counts nuclei by it, so a language that asks for a mark on a word of more
 *              than one nucleus does not ask it of a diphthong written as two vowels
 *   `trailing` a symbol a typed annotation takes only directly after a short vowel: a nucleus
 *              symbol written as one character that is not itself trailing, in the same written
 *              syllable; a report read back is not held to it
 *   strict syllables (languages that take syllable boundaries as written) refuse a last
 *              syllable of a full stop and digits with no phoneme
 */
#include "test.h"
#include "t_pron_fix.h"

static const char *show(const clarus_langdata *L, int how, const char *body)
{
    static fx_pron p;
    static fx_out o;

    if (fx_scan(L, how, body, &p) != 1) return "refused";
    return fx_show(L, &p.p, &o);
}

static void second(void)
{
    /* Portuguese asks a word of more than one nucleus for a 1 */
    static fx_lang pt, plain;
    fx_lang_begin(&pt, "ptbr");
    fx_lang_symbols(&pt, "t k", "a i");
    fx_lang_symbol(&pt, "x", CLARUS_PHF_TYPABLE | CLARUS_PHF_NUCLEUS | CLARUS_PHF_SECOND);
    fx_lang_begin(&plain, "ptbr");
    fx_lang_symbols(&plain, "t k", "a i x");

    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "tax"), "tax");               /* one nucleus: no mark asked */
    CHECK_STR(show(&plain.L, CLARUS_PRON_TYPED, "tax"), "refused");        /* two, and none marked */
    CHECK_STR(show(&plain.L, CLARUS_PRON_TYPED, "1tax"), "t1ax");
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "1tax"), "t1ax");
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "txx"), "txx");               /* a nucleus, then its second half */
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "taxx"), "refused");          /* a vowel after a second half: another */
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "1taxx"), "t1axx");
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "taxi"), "refused");
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "ta.x"), "refused");          /* at the head of a syllable: a nucleus */
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "1ta.x"), "t1a.x +b");
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "ta0x"), "refused");          /* a digit stands between: not directly */
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "ta1x"), "ta1x");             /* and the digit is the second one's */
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "1ta.0ka"), "t1a.k0a +b");
    CHECK_STR(show(&pt.L, CLARUS_PRON_TYPED, "ta.ka"), "refused");
    CHECK_STR(show(&pt.L, CLARUS_PRON_REPORT, "ta.x"), "ta.x +b");            /* a report is not held to marks */

    /* Finnish refuses a word, with no 1 in it, whose last written syllable holds more than one
       nucleus: a vowel and its second half are one */
    static fx_lang fi2, fi_plain;
    fx_lang_begin(&fi2, "fifi");
    fx_lang_symbols(&fi2, "t k", "a i");
    fx_lang_symbol(&fi2, "x", CLARUS_PHF_TYPABLE | CLARUS_PHF_NUCLEUS | CLARUS_PHF_SECOND);
    fx_lang_begin(&fi_plain, "fifi");
    fx_lang_symbols(&fi_plain, "t k", "a i x");
    CHECK_STR(show(&fi2.L, CLARUS_PRON_TYPED, "tax"), "tax");
    CHECK_STR(show(&fi_plain.L, CLARUS_PRON_TYPED, "tax"), "refused");
    CHECK_STR(show(&fi2.L, CLARUS_PRON_TYPED, "ta.kax"), "ta.kax +b");
    CHECK_STR(show(&fi2.L, CLARUS_PRON_TYPED, "ta.kaxa"), "refused");
    CHECK_STR(show(&fi2.L, CLARUS_PRON_TYPED, "ta.kaxx"), "refused");

    /* the stress of a syllable is its first nucleus's digit */
    static fx_pron p;
    CHECK_EQ(fx_scan(&pt.L, CLARUS_PRON_TYPED, "t1ax.k0a", &p), 1);
    CHECK_EQ(p.p.nsyl, 2);
    CHECK_EQ(p.p.syl[0].nphone, 3);
    CHECK_EQ(p.p.syl[0].stress, 1);
    CHECK_EQ(p.p.syl[1].stress, 0);
}

static void trailing(void)
{
    /* Finnish: a, e, i, o, u, y, A, O are short; "a:" and "ao" are written as several characters;
       I, U and Y trail */
    static fx_lang fi;
    fx_lang_begin(&fi, "fifi");
    fx_lang_symbols(&fi, "t k", "a e i o u y A O");
    fx_lang_symbol(&fi, "a:", CLARUS_PHF_TYPABLE | CLARUS_PHF_NUCLEUS);
    fx_lang_symbol(&fi, "ao", CLARUS_PHF_TYPABLE | CLARUS_PHF_NUCLEUS);
    fx_lang_symbol(&fi, "I", CLARUS_PHF_TYPABLE | CLARUS_PHF_TRAILING);
    fx_lang_symbol(&fi, "U", CLARUS_PHF_TYPABLE | CLARUS_PHF_TRAILING);
    fx_lang_symbol(&fi, "Y", CLARUS_PHF_TYPABLE | CLARUS_PHF_TRAILING);

    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "taIt"), "taIt");
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "tyUt"), "tyUt");
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "1tAYt"), "t1AYt");
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "1taI"), "t1aI");
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "Ita"), "refused");           /* at the start of a syllable */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "tIa"), "refused");           /* after a consonant */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "ta.It"), "refused");         /* the syllable's own head */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "t'a:'It"), "refused");       /* after a long vowel */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "t'ao'It"), "refused");       /* after a symbol of two characters */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "taIUt"), "refused");         /* after another trailing one */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "ta1It"), "refused");         /* not directly: a digit between */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, "I"), "refused");
    /* a report that is read back is not held to it, and what it holds is kept */
    CHECK_STR(show(&fi.L, CLARUS_PRON_REPORT, "t'a:'It"), "t'a:'It");
    CHECK_STR(show(&fi.L, CLARUS_PRON_REPORT, "Ita"), "Ita");
}

static void strict(void)
{
    static fx_lang fi, es;
    fx_lang_begin(&fi, "fifi");
    fx_lang_symbols(&fi, "t k", "a i");
    fx_lang_begin(&es, "eses");                 /* does not take syllables as written */
    fx_lang_symbols(&es, "t k", "a i");

    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, ".1ta.0"), "refused");        /* a last syllable of a stop and a digit */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, ".1ta.2"), "refused");
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, ".0.0ta"), "refused");        /* and one in the middle (already) */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, ".1ta.0.1ka"), "refused");
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, ".1ta2"), "t1a");          /* a digit after the last vowel: kept off */
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, ".1ta."), "t1a +t");
    CHECK_STR(show(&fi.L, CLARUS_PRON_TYPED, ".1ta.0ka"), "t1a.k0a +b");
    CHECK_STR(show(&es.L, CLARUS_PRON_TYPED, ".1ta.0"), "t1a");         /* the others ignore it */
}

static void no_digits(void)
{
    static fx_lang ko;
    static fx_pron p;
    fx_lang_begin(&ko, "kokr");
    fx_lang_symbols(&ko, "k n d kh ch ng", "a i");

    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, ".ka.na.da"), "ka.na.da +b");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, "ka"), "ka");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, "'k'a"), "ka");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, ".'kh'a.'ng'"), "'kh'a.'ng' +b");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, ".a"), "a");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, ".ka."), "ka +t");
    /* any digit, bare consonant, invalid colon/underscore/quote refused */
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, ".1ka"), "refused");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, "0ka"), "refused");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, "ka2"), "refused");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, ".9ka"), "refused");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, "k"), "refused");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, ".'ng'"), "refused");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, ".ka:"), "refused");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, "ka_"), "refused");
    CHECK_STR(show(&ko.L, CLARUS_PRON_TYPED, "+.ka"), "refused");
    /* unmarked stress in parsed syllables */
    CHECK_EQ(fx_scan(&ko.L, CLARUS_PRON_TYPED, ".ka.'ch'i", &p), 1);
    CHECK_EQ(p.p.nsyl, 2);
    CHECK_EQ(p.p.syl[0].stress, CLARUS_PRON_UNMARKED);
    CHECK_EQ(p.p.syl[1].stress, CLARUS_PRON_UNMARKED);
    CHECK_EQ(p.p.syl[0].tone, 0);
    /* report reading also rejects digits */
    CHECK_STR(show(&ko.L, CLARUS_PRON_REPORT, ".ka.'kh'a"), "ka.'kh'a +b");
    CHECK_STR(show(&ko.L, CLARUS_PRON_REPORT, ".1ka"), "refused");
}

static void tone_stress(void)
{
    static fx_lang zh;
    static fx_pron p;
    fx_lang_begin(&zh, "zhcn");
    fx_lang_symbols(&zh, "m b n h", "a i W");

    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11ma"), "11ma");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.00ma"), "00ma");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.43ma.22ba"), "43ma.22ba +b");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, ".31ni.33hW"), "31ni.33hW +b");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+11ma"), "11ma");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "11ma"), "11ma");
    /* zero digits default tone=0, stress=0 */
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+ma"), "00ma");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "ma"), "00ma");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+ma.11ba"), "00ma.11ba +b");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11ma.ba"), "11ma.00ba +b");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11'b'a"), "11ba");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11ma."), "11ma +t");
    /* single digit, >2 digits, out-of-range, misplaced digits, bare consonants refused */
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.1ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, ".1ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+1ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11ma.2ba"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.111ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.51ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.90ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.14ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.15ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+m11a"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11m2a"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11ma1"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11.22ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11ma.22"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11b"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "b"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, "+.11ma+"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_TYPED, ".+11ma"), "refused");
    /* verify parsed fields */
    CHECK_EQ(fx_scan(&zh.L, CLARUS_PRON_TYPED, "+.31ni.43hW.ma", &p), 1);
    CHECK_EQ(p.p.nsyl, 3);
    CHECK_EQ(p.p.syl[0].tone, 3);
    CHECK_EQ(p.p.syl[0].stress, 1);
    CHECK_EQ(p.p.syl[1].tone, 4);
    CHECK_EQ(p.p.syl[1].stress, 3);
    CHECK_EQ(p.p.syl[2].tone, 0);
    CHECK_EQ(p.p.syl[2].stress, 0);
    /* report reading accepts valid forms and rejects single/out-of-range digits */
    CHECK_STR(show(&zh.L, CLARUS_PRON_REPORT, "+.31ni.33hW"), "31ni.33hW +b");
    CHECK_STR(show(&zh.L, CLARUS_PRON_REPORT, "+.1ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_REPORT, "+.51ma"), "refused");
    CHECK_STR(show(&zh.L, CLARUS_PRON_REPORT, "+.14ma"), "refused");
}

int main(void)
{
    second();
    trailing();
    strict();
    no_digits();
    tone_stress();
    return clarus_test_end();
}
