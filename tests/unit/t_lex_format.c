/*
 * t_lex_format -- the lexicon file's grammar and the section's layout, each held to what
 * docs/FORMATS.md and src/text/lexdata.h say of it.
 *
 * The compiler (tools/datac/kind_lexicon.c, included here) is given lines it must take and lines
 * it must refuse, each refusal with a reason and without effect on what it holds; and a lexicon
 * of two words is compiled and compared byte for byte with the section written out by hand from
 * the layout, so that the layout in the header is the layout in the pack.
 */
#include <stdlib.h>

#include "test.h"
#include "text/lex_int.h"

#include "../../tools/datac/kind_lexicon.c"

static char err[200];

static int line(clarus_lexc *c, const clarus_lexc_opts *o, const char *s)
{
    err[0] = 0;
    return clarus_lexc_line(c, o, (const uint8_t *)s, strlen(s), err, sizeof err);
}

/* The line is refused, with a reason. */
#define REFUSED(c, o, s) do { \
        CHECK_EQ(line((c), (o), (s)), CLARUS_E_DATA); \
        CHECK(err[0] != 0); \
    } while (0)

/* The pronunciation number `which` of the word, as a string; "" if there is none. */
static const char *said(const clarus_lx_view *v, const char *word, int which, uint32_t *tag)
{
    static char buf[CLARUS_LX_PRON_MAX + 1];
    clarus_lx_hit  hit;

    buf[0] = 0;
    if (clarus_lx_find(v, (const uint8_t *)word, strlen(word), which, &hit) > 0) {
        memcpy(buf, hit.pron, hit.plen);
        buf[hit.plen] = 0;
        if (tag != NULL) *tag = hit.tag;
    }
    return buf;
}

static bool no_dollar(void *ctx, const uint8_t *pron, size_t n)
{
    (void)ctx;
    return memchr(pron, '$', n) == NULL;
}

static void test_packed_readings(void)
{
    /* car has two variants. cat retains a prefix of the second, and
       cats has a longer pronunciation with that same prefix. */
    uint8_t packed[] = {
        'C','L','L','X', 3,0,0,0, 0,0,0,0, 3,0,0,0, 4,0,0,0, 4,0,0,0, 1,0,0,0, 0,0,0,0,
        36,0,0,0,
        3,'c','a','r', 0x83, 128+'k'-64, 'a'-64, 'r'-64,
        0x11, 64+'A'-64,
        0x21,'t', 0x21, 192+'t'-64,
        0x31,'s', 0x7f,3,1, 's'-64
    };
    packed[8] = sizeof packed;
    clarus_lx_view view;
    clarus_lx_hit hit;
    uint32_t tag = 1;
    CHECK_EQ(clarus_lx_open(&view, packed, sizeof packed), 0);
    CHECK_EQ(clarus_lx_validate(&view), 0);
    CHECK_STR(said(&view, "car", 0, &tag), ".1kar");
    CHECK_EQ(tag, 0u);
    CHECK_STR(said(&view, "car", 1, NULL), ".1k.0A");
    CHECK_STR(said(&view, "cat", 0, NULL), ".1k.0A.2t");
    CHECK_STR(said(&view, "cats", 0, NULL), ".1k.0A.2ts");
    CHECK_EQ(clarus_lx_find(&view, (const uint8_t *)"car", 3, 2, &hit), CLARUS_E_ARG);
    CHECK_EQ(clarus_lx_find(&view, (const uint8_t *)"cars", 4, 0, NULL), 0);
    for (size_t n = 36; n < sizeof packed; n++) {
        view.size = (uint32_t)n;
        CHECK_EQ(clarus_lx_validate(&view), CLARUS_E_DATA);
    }
    view.size = sizeof packed;
    packed[sizeof packed - 2] = CLARUS_LX_PHONES;
    CHECK_EQ(clarus_lx_validate(&view), CLARUS_E_DATA);
    packed[sizeof packed - 2] = 1;
    packed[40] = 0x93; /* no prefix at a block start */
    CHECK_EQ(clarus_lx_find(&view, (const uint8_t *)"car", 3, 0, &hit), CLARUS_E_DATA);
    CHECK_EQ(clarus_lx_validate(&view), CLARUS_E_DATA);
}

int main(void)
{
    test_packed_readings();
    static const uint8_t by_hand[] = {
        'C', 'L', 'L', 'X',  1, 0, 0, 0,  67, 0, 0, 0,      /* magic, version, size              */
        2, 0, 0, 0,  3, 0, 0, 0,  2, 0, 0, 0,               /* two words, three entries, longest */
        0, 0, 0, 0,  0, 0, 0, 0,
        40, 0, 0, 0,  52, 0, 0, 0,                          /* the index: "ab", then "b"         */
        2, 1, 'a', 'b',  2, 0,  4, 0,  '.', '1', 'A', 'b',  /* ab: one entry, tag 2              */
        1, 2, 'b',  0, 0,  2, 0,  'b', 'i',                 /* b: two entries, as they came      */
                    1, 0,  2, 0,  'b', 'e'
    };
    clarus_lexc_opts cited = { true, NULL, NULL };
    clarus_lexc_opts picky = { false, no_dollar, NULL };
    clarus_lexc_stat stat;
    clarus_lx_view   v;
    clarus_lexc     *c;
    uint8_t      *sec = NULL;
    size_t        size = 0;
    uint32_t      tag = 99, no = 0;
    int           i;

    /* ---- the layout, byte for byte ---- */
    c = clarus_lexc_new();
    CHECK(c != NULL);
    if (c == NULL) return clarus_test_end();
    CHECK_EQ(line(c, NULL, "b\tbi"), 0);
    CHECK_EQ(line(c, NULL, "ab\t.1Ab\t2"), 0);
    CHECK_EQ(line(c, NULL, "b\tbe\t1"), 0);
    CHECK_EQ(line(c, NULL, "b\tbi\t0"), 0);                 /* said before: dropped */
    CHECK_EQ(clarus_lexc_finish(c, &sec, &size, &stat, err, sizeof err), 0);
    CHECK_EQ(size, sizeof by_hand);
    CHECK(sec != NULL && size == sizeof by_hand && memcmp(sec, by_hand, size) == 0);
    CHECK_EQ(stat.nword, 2);
    CHECK_EQ(stat.nentry, 3);
    CHECK_EQ(stat.ndup, 1);
    free(sec);
    clarus_lexc_free(c);

    /* The run-time reads the hand-written bytes as that lexicon. */
    CHECK_EQ(clarus_lx_open(&v, by_hand, sizeof by_hand), 0);
    CHECK_EQ(clarus_lx_validate(&v), 0);
    CHECK_STR(said(&v, "ab", 0, &tag), ".1Ab");
    CHECK_EQ(tag, 2);
    CHECK_STR(said(&v, "b", 0, &tag), "bi");
    CHECK_EQ(tag, 0);
    CHECK_STR(said(&v, "b", 1, &tag), "be");
    CHECK_EQ(tag, 1);
    CHECK_EQ(clarus_lx_find(&v, (const uint8_t *)"a", 1, 0, NULL), 0);
    CHECK_EQ(clarus_lx_find(&v, (const uint8_t *)"abc", 3, 0, NULL), 0);
    CHECK_EQ(clarus_lx_find(&v, (const uint8_t *)"B", 1, 0, NULL), 0);     /* the caller folds case */

    /* ---- lines that are taken ---- */
    c = clarus_lexc_new();
    CHECK_EQ(line(c, NULL, ""), 0);
    CHECK_EQ(line(c, NULL, "# a comment\twith a tab"), 0);
    CHECK_EQ(line(c, NULL, "#: kind lexicon"), 0);
    CHECK_EQ(line(c, NULL, "\r"), 0);
    CHECK_EQ(line(c, NULL, "one\t.1wHn\r"), 0);                         /* a file with CR LF line ends */
    CHECK_EQ(line(c, NULL, "two\t.1tu\t65535"), 0);
    CHECK_EQ(line(c, NULL, "two\t.1tu\t65535\tcite:a dictionary, 1900"), 0);  /* cited where it need not be */
    CHECK_EQ(line(c, &cited, "three\t.1Tri\tcite:x"), 0);
    CHECK_EQ(line(c, &cited, "three\t.1Tri\t7\tcite:the same, as a verb"), 0);
    CHECK_EQ(line(c, &picky, "o'clock\t.0x.1klak"), 0);
    CHECK_EQ(line(c, NULL, "caf\xE9\t.0kA.1fe"), 0);                    /* a byte above 0x7F */

    /* ---- lines that are refused, each leaving the lexicon as it was ---- */
    REFUSED(c, NULL, "alone");                              /* no tab */
    REFUSED(c, NULL, "\t.1a");                              /* no word */
    REFUSED(c, NULL, "word\t");                             /* no pronunciation */
    REFUSED(c, NULL, "two words\t.1a");                     /* white space in the word */
    REFUSED(c, NULL, " word\t.1a");
    REFUSED(c, NULL, "word\t.1a .0b");                      /* and in the pronunciation */
    REFUSED(c, NULL, "word\t.1a ");
    REFUSED(c, NULL, "wo\x01rd\t.1a");                      /* a control character */
    REFUSED(c, NULL, "word\t.1a\x7F");
    REFUSED(c, NULL, "word\t.1a\t");                        /* an empty third field */
    REFUSED(c, NULL, "word\t.1a\t65536");                   /* a tag out of range */
    REFUSED(c, NULL, "word\t.1a\t123456");
    REFUSED(c, NULL, "word\t.1a\t-1");
    REFUSED(c, NULL, "word\t.1a\tnoun");                    /* a tag is a number */
    REFUSED(c, NULL, "word\t.1a\tcite:");                   /* a citation of nothing */
    REFUSED(c, NULL, "word\t.1a\tcite:x\t3");               /* the citation is the last field */
    REFUSED(c, NULL, "word\t.1a\t3\t4");
    REFUSED(c, NULL, "word\t.1a\t3\tcite:x\textra");
    REFUSED(c, &cited, "word\t.1a");                        /* hand-written, and no source */
    REFUSED(c, &cited, "word\t.1a\t3");
    REFUSED(c, &picky, "word\t.1a$");                       /* the caller's own test of a pronunciation */
    {
        static char big[CLARUS_LX_WORD_MAX + CLARUS_LX_PRON_MAX + 8];

        memset(big, 'a', CLARUS_LX_WORD_MAX + 1);              /* a word of 256 bytes */
        strcpy(big + CLARUS_LX_WORD_MAX + 1, "\t.1a");
        REFUSED(c, NULL, big);
        strcpy(big + CLARUS_LX_WORD_MAX, "\t.1a");             /* of 255: taken */
        CHECK_EQ(line(c, NULL, big), 0);
        strcpy(big, "w\t");
        memset(big + 2, 'a', CLARUS_LX_PRON_MAX + 1);          /* a pronunciation of 1024 bytes */
        big[2 + CLARUS_LX_PRON_MAX + 1] = 0;
        REFUSED(c, NULL, big);
        big[2 + CLARUS_LX_PRON_MAX] = 0;                       /* of 1023: taken */
        CHECK_EQ(line(c, NULL, big), 0);
    }
    CHECK_EQ(clarus_lexc_add(c, (const uint8_t *)"w", 1, (const uint8_t *)"a", 1, CLARUS_LX_TAG_MAX + 1u, err, sizeof err),
             CLARUS_E_DATA);
    CHECK_EQ(clarus_lexc_add(c, NULL, 1, (const uint8_t *)"a", 1, 0, err, sizeof err), CLARUS_E_ARG);
    CHECK_EQ(clarus_lexc_line(c, NULL, (const uint8_t *)"word", 4, NULL, 0), CLARUS_E_DATA);   /* nowhere to say why */
    {
        char tiny[8];

        memset(tiny, 'X', sizeof tiny);
        CHECK_EQ(clarus_lexc_line(c, NULL, (const uint8_t *)"word", 4, tiny, 4), CLARUS_E_DATA);
        CHECK_EQ(tiny[3], 0);                               /* cut to the room given, and ended */
        CHECK_EQ(tiny[4], 'X');
    }

    CHECK_EQ(clarus_lexc_finish(c, &sec, &size, &stat, err, sizeof err), 0);
    CHECK_EQ(stat.nword, 7);            /* one two three o'clock café aaa...a w: no refused line left a trace */
    CHECK_EQ(stat.nentry, 8);
    CHECK_EQ(stat.ndup, 1);             /* "two" said twice; its citation is not part of the entry */
    CHECK_EQ(clarus_lx_open(&v, sec, size), 0);
    CHECK_EQ(clarus_lx_validate(&v), 0);
    CHECK_EQ(v.max_word, CLARUS_LX_WORD_MAX);
    CHECK_STR(said(&v, "one", 0, NULL), ".1wHn");           /* the carriage return is not part of it */
    CHECK_STR(said(&v, "two", 0, &tag), ".1tu");
    CHECK_EQ(tag, CLARUS_LX_TAG_MAX);
    CHECK_STR(said(&v, "three", 0, &tag), ".1Tri");
    CHECK_EQ(tag, 0);
    CHECK_STR(said(&v, "three", 1, &tag), ".1Tri");         /* the same sounds under another tag: kept */
    CHECK_EQ(tag, 7);
    CHECK_STR(said(&v, "caf\xE9", 0, NULL), ".0kA.1fe");
    CHECK_STR(said(&v, "word", 0, NULL), "");
    free(sec);
    clarus_lexc_free(c);

    /* ---- a whole file: where it was refused; a last line with no line feed ---- */
    {
        static const char good[] = "#: clarus-data 1\n#: kind lexicon\n\nfour\t.1fcr\r\nfive\t.1fYv";
        static const char bad[]  = "# x\nfour\t.1fcr\n\nfive .1fYv\nsix\t.1sIks\n";

        c = clarus_lexc_new();
        CHECK_EQ(clarus_lexc_text(c, NULL, (const uint8_t *)good, sizeof good - 1, &no, err, sizeof err), 0);
        CHECK_EQ(clarus_lexc_text(c, NULL, (const uint8_t *)bad, sizeof bad - 1, &no, err, sizeof err), CLARUS_E_DATA);
        CHECK_EQ(no, 4);
        CHECK(err[0] != 0);
        CHECK_EQ(clarus_lexc_text(c, NULL, NULL, 0, &no, err, sizeof err), 0);
        CHECK_EQ(clarus_lexc_finish(c, &sec, &size, &stat, err, sizeof err), 0);
        CHECK_EQ(stat.nword, 2);        /* four (twice the same) and five: nothing after the refusal */
        CHECK_EQ(stat.ndup, 1);
        CHECK_EQ(clarus_lx_open(&v, sec, size), 0);
        CHECK_STR(said(&v, "five", 0, NULL), ".1fYv");
        CHECK_STR(said(&v, "six", 0, NULL), "");
        free(sec);
        clarus_lexc_free(c);
    }

    /* ---- a word has at most 255 pronunciations ---- */
    for (i = 0; i < 2; i++) {
        char s[32];
        int  k, n = CLARUS_LX_VARIANTS_MAX + i;

        c = clarus_lexc_new();
        for (k = 0; k < n; k++) {
            sprintf(s, "many\t.1a%d", k);
            CHECK_EQ(line(c, NULL, s), 0);
        }
        CHECK_EQ(line(c, NULL, "many\t.1a0"), 0);           /* one said twice does not count */
        CHECK_EQ(clarus_lexc_finish(c, &sec, &size, &stat, err, sizeof err), i == 0 ? 0 : CLARUS_E_DATA);
        if (i == 0) {
            CHECK_EQ(stat.nentry, CLARUS_LX_VARIANTS_MAX);
            CHECK_EQ(clarus_lx_open(&v, sec, size), 0);
            CHECK_EQ(clarus_lx_validate(&v), 0);
            CHECK_STR(said(&v, "many", 254, NULL), ".1a254");
        } else {
            CHECK(sec == NULL && err[0] != 0);
        }
        free(sec);
        clarus_lexc_free(c);
    }
    clarus_lexc_free(NULL);

    /* ---- version 2: blocked front-coded layout, tags, long words/prons, corruption ---- */
    {
        char bigpron[200], wordbuf[40], linebuf[260];

        c = clarus_lexc_new();
        CHECK(c != NULL);
        for (int k = 0; k < 40; k++) {
            sprintf(wordbuf, "prefix_%02d_word", k);
            if (k == 17) {
                memset(bigpron, 'p', 100);
                bigpron[100] = 0;
                sprintf(linebuf, "%s\t%s\t42", wordbuf, bigpron);
                CHECK_EQ(line(c, NULL, linebuf), 0);
            } else {
                sprintf(linebuf, "%s\t.1p%d", wordbuf, k);
                CHECK_EQ(line(c, NULL, linebuf), 0);
                if (k % 5 == 0) {
                    sprintf(linebuf, "%s\t.2alt%d\t%d", wordbuf, k, k + 1);
                    CHECK_EQ(line(c, NULL, linebuf), 0);
                }
            }
        }
        /* Long shared prefix (>14 bytes) and long suffix (>15 bytes) to exercise 0xFF escape. */
        CHECK_EQ(line(c, NULL, "superlongsharedprefix_aaaaaaaaaaaaaaaaaa\t.1a"), 0);
        CHECK_EQ(line(c, NULL, "superlongsharedprefix_bbbbbbbbbbbbbbbbbb\t.1b"), 0);
        CHECK_EQ(clarus_lexc_finish_v2(c, &sec, &size, &stat, err, sizeof err), 0);
        CHECK(sec != NULL);
        CHECK_EQ(clarus_lx_open(&v, sec, size), 0);
        CHECK_EQ(v.version, CLARUS_LX_VERSION_V2);
        CHECK_EQ(clarus_lx_validate(&v), 0);
        for (int k = 0; k < 40; k++) {
            sprintf(wordbuf, "prefix_%02d_word", k);
            if (k == 17) {
                memset(bigpron, 'p', 100);
                bigpron[100] = 0;
                CHECK_STR(said(&v, wordbuf, 0, &tag), bigpron);
                CHECK_EQ(tag, 42u);
            } else {
                sprintf(bigpron, ".1p%d", k);
                CHECK_STR(said(&v, wordbuf, 0, &tag), bigpron);
                CHECK_EQ(tag, 0u);
                if (k % 5 == 0) {
                    sprintf(bigpron, ".2alt%d", k);
                    CHECK_STR(said(&v, wordbuf, 1, &tag), bigpron);
                    CHECK_EQ(tag, (uint32_t)(k + 1));
                    CHECK_EQ(clarus_lx_find(&v, (const uint8_t *)wordbuf, strlen(wordbuf), 0, NULL), 2);
                }
            }
        }
        CHECK_STR(said(&v, "superlongsharedprefix_aaaaaaaaaaaaaaaaaa", 0, NULL), ".1a");
        CHECK_STR(said(&v, "superlongsharedprefix_bbbbbbbbbbbbbbbbbb", 0, NULL), ".1b");
        CHECK_STR(said(&v, "prefix_00_wor", 0, NULL), "");
        CHECK_STR(said(&v, "prefix_99_word", 0, NULL), "");
        CHECK_STR(said(&v, "aaa", 0, NULL), "");
        /* Truncation refused cleanly. */
        CHECK_EQ(clarus_lx_open(&v, sec, size - 1), CLARUS_E_DATA);
        free(sec);
        clarus_lexc_free(c);

        /* Empty v2 lexicon */
        c = clarus_lexc_new();
        CHECK_EQ(clarus_lexc_finish_v2(c, &sec, &size, &stat, err, sizeof err), 0);
        CHECK_EQ(clarus_lx_open(&v, sec, size), 0);
        CHECK_EQ(clarus_lx_validate(&v), 0);
        CHECK_EQ(clarus_lx_find(&v, (const uint8_t *)"a", 1, 0, NULL), 0);
        free(sec);
        clarus_lexc_free(c);
    }

    return clarus_test_end();
}
