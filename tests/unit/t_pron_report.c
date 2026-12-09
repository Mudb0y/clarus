/*
 * tests/unit/t_pron_report.c -- the report writer on hand-built stretches, covering each notation
 * family's formatting rules, and the report reader (clarus_report_next) round-tripping words and
 * punctuation marks in order.
 */
#include "test.h"
#include "t_pron_fix.h"

static const char *writes(const clarus_langdata *L, const fx_stretch *f)
{
    static fx_out o;
    return fx_report(L, f, &o);
}

/* A word of one pronunciation read from `body` (report form), printed after it. */
static void word(fx_stretch *f, const clarus_langdata *L, const char *body, int level, const char *after)
{
    static fx_pron p;
    CHECK_EQ(fx_scan(L, CLARUS_PRON_REPORT, body, &p), 1);
    fx_word_of(f, &p.p, level, after);
}

static int read_all(const char *report, char *kinds, size_t cap)
{
    size_t pos = 0, n = 0, len = strlen(report);
    clarus_report_item it;
    int rc;
    while ((rc = clarus_report_next((const uint8_t *)report, len, &pos, &it)) == 1 && n + 1 < cap)
        kinds[n++] = it.kind == CLARUS_RK_WORD ? 'w' : it.kind == CLARUS_RK_PUNCT ? 'p' : 'e';
    kinds[n] = 0;
    return rc;
}

int main(void)
{
    static clarus_tsv_inv inv;
    static clarus_langdata L;
    static fx_stretch f;
    char kinds[32];

    const clarus_notation *en = clarus_notation_find("enus");
    CHECK(en != NULL);
    clarus_notation_facts(en, &inv.facts);
    CHECK_EQ(clarus_tsv_load(&inv, "lang/enus/data"), 0);
    clarus_tsv_view(&inv, &L);

    /* "Hello there." formats as `2 `[.2hE.1lo]`0 `[.1Der]. */
    fx_begin(&f);
    word(&f, &L, ".2hE.1lo", 2, "");
    word(&f, &L, ".1Der", 0, ".");
    fx_end(&f);
    CHECK_STR(writes(&L, &f), "`2 `[.2hE.1lo]`0 `[.1Der].");
    CHECK_EQ(read_all(writes(&L, &f), kinds, sizeof kinds), 0);
    CHECK_STR(kinds, "wwp");

    /* punctuation follows its word; level 00 for -1 */
    fx_begin(&f);
    word(&f, &L, ".1ma.0mx", -1, ",");
    word(&f, &L, ".1no", 1, ".");
    fx_end(&f);
    CHECK_STR(writes(&L, &f), "`00 `[.1ma.0mx],`[.1no].");

    /* pause, accent shape, and phrase tone annotations echoed inline */
    fx_begin(&f);
    fx_ctl(&f, CLARUS_C_PAUSE, 100);
    word(&f, &L, ".1ma.0mx", 1, "");
    fx_ctl(&f, CLARUS_C_ACCENT_SHAPE, 'q');
    word(&f, &L, ".1no", 1, "");
    fx_ctl(&f, CLARUS_C_PAUSE, 25);
    fx_end(&f);
    CHECK_STR(writes(&L, &f), " `p100`[.1ma.0mx] `aq`[.1no] `p25");

    fx_begin(&f);
    word(&f, &L, ".1no", 1, "");
    fx_ctl(&f, CLARUS_C_PHRASE_TONE, 2);
    fx_end(&f);
    CHECK_STR(writes(&L, &f), "`[.1no] `%%");
    CHECK_EQ(read_all(writes(&L, &f), kinds, sizeof kinds), 0);
    CHECK_STR(kinds, "we");

    /* a refusal: a report is not a report */
    {
        size_t pos = 0;
        clarus_report_item it;
        const char *bad = "`[.1no";
        CHECK_EQ(clarus_report_next((const uint8_t *)bad, strlen(bad), &pos, &it), CLARUS_E_DATA);
        pos = 0;
        CHECK_EQ(clarus_report_next((const uint8_t *)"", 0, &pos, &it), 0);
        pos = 0;
        const char *bs = "`[.1no]\b ,\b ";
        CHECK_EQ(clarus_report_next((const uint8_t *)bs, strlen(bs), &pos, &it), 1);
        CHECK_EQ(it.kind, CLARUS_RK_WORD);
        CHECK_EQ(clarus_report_next((const uint8_t *)bs, strlen(bs), &pos, &it), 1);
        CHECK_EQ(it.kind, CLARUS_RK_PUNCT);
        CHECK_EQ(clarus_report_next((const uint8_t *)bs, strlen(bs), &pos, &it), 0);
    }

    /* French writes the digit before the vowel, marks a latent consonant, and leaves the full stop
       out of a word that follows a lone consonant: les amis */
    {
        static fx_lang fr;
        fx_lang_begin(&fr, "frfr");
        fx_lang_symbols(&fr, "l z m", "e a i");
        fx_begin(&f);
        word(&f, &fr.L, ".l0e.z_", 1, "");
        word(&f, &fr.L, "0a.m1i", 2, "");
        fx_end(&f);
        CHECK_STR(writes(&fr.L, &f), "`[.l0e.z_]`2 `[0a.m1i]");
    }

    /* Finnish puts a space before every group, including the first */
    {
        static fx_lang fi;
        fx_lang_begin(&fi, "fifi");
        fx_lang_symbols(&fi, "t k", "a i");
        fx_begin(&f);
        word(&f, &fi.L, ".1ta.0ka", 1, "");
        word(&f, &fi.L, ".1ki", 1, ".");
        fx_end(&f);
        CHECK_STR(writes(&fi.L, &f), " `[.1ta.0ka] `[.1ki].");
    }

    /* Korean omits stress digits inside [...] and puts a space before each group */
    {
        static fx_lang ko;
        fx_lang_begin(&ko, "kokr");
        fx_lang_symbols(&ko, "k n d kh ng", "a i");
        fx_begin(&f);
        fx_word(&f, 1, "");
        fx_syl(&f, 2); fx_phones(&f, &ko.L, "k a");
        fx_syl(&f, 1); fx_phones(&f, &ko.L, "n a");
        fx_word(&f, 1, ".");
        fx_syl(&f, 1); fx_phones(&f, &ko.L, "kh a ng");
        fx_end(&f);
        CHECK_STR(writes(&ko.L, &f), " `[.ka.na] `[.'kh'a'ng'].");
        CHECK_EQ(read_all(writes(&ko.L, &f), kinds, sizeof kinds), 0);
        CHECK_STR(kinds, "wwp");
    }

    /* Mandarin writes `[+.<T><S>...]` with space-separated groups */
    {
        static fx_lang zh;
        fx_lang_begin(&zh, "zhcn");
        fx_lang_symbols(&zh, "n h S j", "i W R E");
        fx_begin(&f);
        word(&f, &zh.L, "+.31ni.33hW", 2, "");
        word(&f, &zh.L, "+.41SR.43jE", 2, ".");
        fx_end(&f);
        CHECK_STR(writes(&zh.L, &f), " `2 `[+.31ni.33hW] `2 `[+.41SR.43jE].");
        CHECK_EQ(read_all(writes(&zh.L, &f), kinds, sizeof kinds), 0);
        CHECK_STR(kinds, "wwp");
    }
    return clarus_test_end();
}
