/*
 * tests/unit/t_input_recode.c -- recoding between a caller's encoding and a language's alphabet
 * (text/input.h): identity for a Windows-1252 language, UTF-8 mapped through the charset table for
 * a byte-encoded UTF-8-capable language (using a test Polish charset fixture) and round-tripped
 * letter for letter, malformed UTF-8 preserved as raw bytes, and SSML UTF-8 decoding for a
 * single-byte language.
 */
#include "t_front_fix.h"

static const struct { uint8_t byte; uint32_t scalar; } polish[] = {
    { 0x82, 0x0105 }, { 0x83, 0x0107 }, { 0x84, 0x0119 }, { 0x85, 0x0142 }, { 0x86, 0x0144 },
    { 0x87, 0x015B }, { 0x88, 0x017A }, { 0x89, 0x017C }, { 0x90, 0x0104 }, { 0x91, 0x0106 },
    { 0x92, 0x0118 }, { 0x93, 0x0141 }, { 0x94, 0x0143 }, { 0x95, 0x015A }, { 0x96, 0x0179 },
    { 0x97, 0x017B }, { 0xF3, 0x00F3 }, { 0xD3, 0x00D3 }, { 0xE9, 0x00E9 }, { 0x80, 0x20AC }, { 0x98, 0x0434 }
};

static void make_polish(clarus_langdata *L, clarus_pk_lang *facts, clarus_pk_char cs[256])
{
    memset(L, 0, sizeof *L);
    memset(facts, 0, sizeof *facts);
    memset(cs, 0, 256 * sizeof *cs);
    facts->encoding = CLARUS_ENC_UTF8_MAPPED;
    for (int b = 0; b < 256; b++)
        cs[b].lower = cs[b].base = cs[b].tidy = (uint8_t)b;
    for (int b = 1; b < 0x80; b++)
        cs[b].scalar = (uint32_t)b;
    for (size_t i = 0; i < CLARUS_COUNT(polish); i++)
        cs[polish[i].byte].scalar = polish[i].scalar;
    L->inv.facts = facts;
    L->charset = cs;
}

static void utf8_of(uint32_t cp, uint8_t *o, int *n)
{
    if (cp < 0x80) { o[0] = (uint8_t)cp; *n = 1; }
    else if (cp < 0x800) { o[0] = (uint8_t)(0xC0 | cp >> 6); o[1] = (uint8_t)(0x80 | (cp & 0x3F)); *n = 2; }
    else { o[0] = (uint8_t)(0xE0 | cp >> 12); o[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (uint8_t)(0x80 | (cp & 0x3F)); *n = 3; }
}

static bool same(const clarus_buf *b, const char *s, size_t n)
{
    return b->len == n && (n == 0 || memcmp(b->p, s, n) == 0);
}

int main(void)
{
    static fx f;
    clarus_langdata P;
    clarus_pk_lang pf;
    clarus_pk_char pc[256];
    clarus_buf b = CLARUS_BUF_INIT;

    if (fx_open(&f, NULL) != 0)
        return clarus_test_end();
    SKIP_IF_NOSYS(clarus_input_ready(), "text/input");
    make_polish(&P, &pf, pc);

    /* Windows-1252: the identity, every byte, and the flag changes nothing for bytes that are not UTF-8 */
    {
        uint8_t all[255];

        for (int i = 0; i < 255; i++)
            all[i] = (uint8_t)(i + 1);
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&f.L, all, sizeof all, false, &b), 0);
        CHECK(same(&b, (const char *)all, sizeof all));
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_out(&f.L, all, sizeof all, &b), 0);
        CHECK(same(&b, (const char *)all, sizeof all));
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&f.L, (const uint8_t *)"caf\xE9", 4, true, &b), 0);
        CHECK(same(&b, "caf\xE9", 4));                      /* a lone high byte: not UTF-8, so bytes */
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&f.L, (const uint8_t *)"caf\xC3\xA9", 5, true, &b), 0);
        CHECK(same(&b, "caf\xE9", 4));                      /* the SSML rule: decoded */
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&f.L, (const uint8_t *)"caf\xC3\xA9", 5, false, &b), 0);
        CHECK(same(&b, "caf\xC3\xA9", 5));                  /* raw CP1252 passes UTF-8 bytes unchanged without SSML flag */
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&f.L, (const uint8_t *)"a\xCE\xB1" "b", 4, true, &b), 0);
        CHECK(same(&b, "a b", 3));                          /* no byte stands for it: a space */
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&f.L, (const uint8_t *)"\xE2\x82\xAC", 3, true, &b), 0);
        CHECK(same(&b, "\x80", 1));                         /* the euro is 0x80 */
    }

    /* Polish: every letter of the alphabet goes in as one byte and comes out as its UTF-8 */
    for (size_t i = 0; i < CLARUS_COUNT(polish); i++) {
        uint8_t u[4];
        int n;

        utf8_of(polish[i].scalar, u, &n);
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&P, u, (size_t)n, false, &b), 0);
        CHECK(b.len == 1 && b.p[0] == polish[i].byte);
        {
            clarus_buf o = CLARUS_BUF_INIT;

            CHECK_EQ(clarus_recode_out(&P, b.p, b.len, &o), 0);
            CHECK(same(&o, (const char *)u, (size_t)n));
            clarus_buf_free(&o);
        }
    }

    /* a whole text: the letters, ASCII round them, and a letter counts one byte */
    {
        const char *t = "\xC5\xBC\xC3\xB3\xC5\x82w jest, \xC4\x84";            /* żółw jest, Ą */
        clarus_buf o = CLARUS_BUF_INIT;

        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&P, (const uint8_t *)t, strlen(t), false, &b), 0);
        CHECK_EQ(b.len, 12);
        CHECK(b.p[0] == 0x89 && b.p[1] == 0xF3 && b.p[2] == 0x85 && b.p[3] == 'w');
        CHECK_EQ(clarus_recode_out(&P, b.p, b.len, &o), 0);
        CHECK(same(&o, t, strlen(t)));
        clarus_buf_free(&o);
    }

    /* invalid UTF-8 is passed through as raw bytes unchanged */
    {
        const char *t = "\xC5\xBC\xC3\xB3 stray\xE9";                           /* one lone high byte */

        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&P, (const uint8_t *)t, strlen(t), false, &b), 0);
        CHECK(same(&b, t, strlen(t)));
        t = "ab\xF8\x88\x80\x80\x80";                                           /* a five-byte lead */
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&P, (const uint8_t *)t, strlen(t), false, &b), 0);
        CHECK(same(&b, t, strlen(t)));
        t = "ab\xC5";                                                           /* cut short */
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&P, (const uint8_t *)t, strlen(t), false, &b), 0);
        CHECK(same(&b, t, strlen(t)));
        t = "";
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&P, (const uint8_t *)t, 0, false, &b), 0);
        CHECK_EQ(b.len, 0);
    }

    /* a language with no alphabet table, and a converter language, copy */
    {
        clarus_langdata none;
        clarus_pk_lang cf;

        memset(&none, 0, sizeof none);
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&none, (const uint8_t *)"\xC5\xBC", 2, true, &b), 0);
        CHECK(same(&b, "\xC5\xBC", 2));
        memset(&cf, 0, sizeof cf);
        cf.encoding = CLARUS_ENC_CONVERTER;
        P.inv.facts = &cf;
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_in(&P, (const uint8_t *)"\xC5\xBC", 2, true, &b), 0);
        CHECK(same(&b, "\xC5\xBC", 2));
        clarus_buf_clear(&b);
        CHECK_EQ(clarus_recode_out(&P, (const uint8_t *)"\x89", 1, &b), 0);
        CHECK(same(&b, "\x89", 1));
    }

    clarus_buf_free(&b);
    fx_close(&f);
    return clarus_test_end();
}
