/*
 * tests/unit/t_input_text.c -- input filtering (text/input.h): single-byte charset classes,
 * tidying, annotations, brackets, end-of-piece handling, mid-stream language changes, text modes
 * followed through the output items, and bounded stream memory.
 *
 * The charset of lang/enus/data is checked against the expected character-class tables below.
 */
#include "t_front_fix.h"

static bool in_list(int b, const int *list)
{
    for (; *list >= 0; list++)
        if (*list == b)
            return true;
    return false;
}

/* Bytes treated identically to ASCII space in Western single-byte encodings:
   0x01..0x1F, 0x7F, 0x81..0x84, 0x86..0x89, 0x8B, 0x8D..0x90, 0x9B, and 0x9D..0x9F. */
static const int space_bytes[] = {
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11,
    0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x7F,
    0x81, 0x82, 0x83, 0x84, 0x86, 0x87, 0x88, 0x89, 0x8B, 0x8D, 0x8E, 0x8F, 0x90, 0x9B, 0x9D, 0x9E, 0x9F, -1
};
static const int apostrophe_bytes[] = { 0x91, 0x92, -1 };
/* by their Unicode general category (Zs and Cf; rule CLASS-0 of tools/front/mkcharset.py): the no-break
   space and the soft hyphen are spaces in the language's reading */
static const int language_space[] = { 0xA0, 0xAD, -1 };

static void classes(const clarus_langdata *L)
{
    CHECK(L->charset != NULL);
    if (L->charset == NULL)
        return;
    for (int b = 1; b < 256; b++) {
        int want = in_list(b, space_bytes) ? 0x20 : in_list(b, apostrophe_bytes) ? 0x27 : b;

        if (L->charset[b].tidy != want)
            fprintf(stderr, "byte 0x%02X tidies to 0x%02X, expected 0x%02X\n", b, L->charset[b].tidy, want);
        CHECK_EQ(L->charset[b].tidy, want);
        if (in_list(b, space_bytes) || in_list(b, language_space))
            CHECK_EQ(L->charset[b].klass, CLARUS_CH_SPACE);
    }
    for (int b = '0'; b <= '9'; b++)
        CHECK_EQ(L->charset[b].klass, CLARUS_CH_DIGIT);
    for (int b = 'a'; b <= 'z'; b++) {
        CHECK_EQ(L->charset[b].klass, CLARUS_CH_LETTER);
        CHECK_EQ(L->charset[b - 32].klass, CLARUS_CH_LETTER);
        CHECK_EQ(L->charset[b - 32].lower, b);
        CHECK(L->charset[b - 32].flags & CLARUS_CHF_UPPER);
        CHECK(!(L->charset[b].flags & CLARUS_CHF_UPPER));
    }
    /* an accented letter that is not English's own is a letter, read as the plain one (06 s 17) */
    CHECK_EQ(L->charset[0xE9].klass, CLARUS_CH_LETTER);
    CHECK_EQ(L->charset[0xE9].base, 'e');
    CHECK_EQ(L->charset[0xC9].lower, 0xE9);
    CHECK_EQ(L->charset[0xE6].base, 'a');
    CHECK(!(L->charset[0xE9].flags & CLARUS_CHF_OWN));
    /* a letter is what its category (Lu, Ll) says: the thorns and y with diaeresis are letters, and a
       capital has its small letter */
    CHECK_EQ(L->charset[0xFE].klass, CLARUS_CH_LETTER);
    CHECK_EQ(L->charset[0xDE].klass, CLARUS_CH_LETTER);
    CHECK_EQ(L->charset[0xDE].lower, 0xFE);
    CHECK_EQ(L->charset[0xFF].klass, CLARUS_CH_LETTER);
    CHECK_EQ(L->charset[0xFF].base, 'y');
    /* no scalar stands for two bytes */
    for (int a = 0; a < 256; a++)
        for (int c = a + 1; c < 256; c++)
            if (L->charset[a].scalar != 0)
                CHECK(L->charset[a].scalar != L->charset[c].scalar);
    /* allowed byte set for Western user dictionary keys */
    for (int b = 0; b < 256; b++) {
        bool want = (b >= 0x20 && b <= 0x7E) || b == 0x80 || b == 0x81 || b == 0x85 || b == 0x8A || b == 0x8C ||
                    (b >= 0x93 && b <= 0x9A) || b == 0x9C || b == 0x9D || (b >= 0xA0 && b <= 0xFE);

        CHECK_EQ((L->charset[b].flags & CLARUS_CHF_DICT_OK) != 0, want);
    }
}

typedef struct snap { size_t n; const clarus_item *it; const uint8_t *text; size_t first; } snap;

static snap look(const clarus_input *in)
{
    snap s;

    s.it = clarus_input_items(in, &s.n, &s.text, &s.first);
    return s;
}

/* The text of item i, as a C string in a small ring of buffers. */
static const char *tx(const snap *s, size_t i)
{
    static char ring[8][512];
    static int k;
    char *b = ring[k++ & 7];
    size_t n = s->it[i].len < 511 ? s->it[i].len : 511;

    memcpy(b, s->text + s->it[i].off, n);
    b[n] = 0;
    return b;
}

static void one_text(fx *f, const char *in, const char *want, int mode)
{
    size_t used = 0;
    snap s;

    clarus_input_clear(f->in);
    CHECK_EQ(clarus_input_text(f->in, &f->L, 0, (const uint8_t *)in, strlen(in), 0, mode, &used), 0);
    CHECK_EQ(used, strlen(in));
    s = look(f->in);
    CHECK(s.n >= 1);
    if (s.n >= 1) {
        CHECK(!s.it[0].is_ctl);
        if (strcmp(tx(&s, 0), want) != 0)
            fprintf(stderr, "'%s' became '%s', expected '%s'\n", in, tx(&s, 0), want);
        CHECK_STR(tx(&s, 0), want);
    }
}

int main(void)
{
    static fx f;
    int rc = fx_open(&f, NULL);

    if (rc != 0)
        return clarus_test_end();
    SKIP_IF_NOSYS(clarus_input_ready(), "text/input");
    classes(&f.L);

    /* tidying: each byte between two words, whole alphabet */
    for (int b = 1; b < 256; b++) {
        uint8_t t[5] = { 't', 'a', (uint8_t)b, 'a', 0 };
        size_t used = 0;
        snap s;

        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, t, 4, 0, 0, &used), 0);
        s = look(f.in);
        if (s.n < 1) {
            CHECK(!"a text item");
            continue;
        }
        CHECK_EQ(s.it[0].len, 4);
        CHECK_EQ(s.text[s.it[0].off + 2], f.L.charset[b].tidy);
    }

    /* runs of spaces are preserved so offset accounting sees each one */
    one_text(&f, "one  two\n\nthree \n four", "one  two three  four", 0);

    /* annotations: obeyed when asked, text when not */
    {
        size_t used = 0;
        snap s;
        const char *a = "one `p300 two";

        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)a, strlen(a), CLARUS_TX_ANNOT, 0, &used), 0);
        s = look(f.in);
        CHECK_EQ(s.n, 4);
        if (s.n == 4) {
            CHECK_STR(tx(&s, 0), "one ");
            CHECK(s.it[1].is_ctl && s.it[1].ctl.kind == CLARUS_C_PAUSE);
            CHECK_EQ(s.it[1].ctl.value, 300);
            CHECK_EQ(s.it[1].ctl.src_len, 5);
            CHECK_EQ(s.it[1].ctl.route, CLARUS_RT_TEXT);
            CHECK_EQ(s.it[1].ctl.space_taken, 1);       /* the space after it went with it */
            CHECK_STR(tx(&s, 2), "two");
            CHECK(s.it[3].is_ctl && s.it[3].ctl.kind == CLARUS_C_CHUNK_END);
            CHECK_EQ(s.it[3].ctl.value, 0);             /* it did not end in a space */
        }
        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)a, strlen(a), 0, 0, &used), 0);
        s = look(f.in);
        CHECK_EQ(s.n, 2);
        if (s.n == 2)
            CHECK_STR(tx(&s, 0), "one `p300 two");

        /* a backslash before a backquote suppresses annotation parsing */
        a = "A \\`p300 two ";
        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)a, strlen(a), CLARUS_TX_ANNOT, 0, &used), 0);
        s = look(f.in);
        CHECK_EQ(s.n, 2);
        if (s.n == 2) {
            CHECK_STR(tx(&s, 0), "A \\`p300 two ");
            CHECK_EQ(s.it[1].ctl.value, 1);             /* it ended in a space */
        }

        /* a malformed one stays text */
        a = "one `q two";
        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)a, strlen(a), CLARUS_TX_ANNOT, 0, &used), 0);
        s = look(f.in);
        CHECK_EQ(s.n, 2);

        /* two annotations, a piece that is nothing else, and an empty piece */
        a = "`vs50 `p100";
        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)a, strlen(a), CLARUS_TX_ANNOT, 0, &used), 0);
        s = look(f.in);
        CHECK_EQ(s.n, 3);
        if (s.n == 3) {
            CHECK_EQ(s.it[0].ctl.kind, CLARUS_C_SPEED);
            CHECK_EQ(s.it[1].ctl.kind, CLARUS_C_PAUSE);
            CHECK_EQ(s.it[2].ctl.value, 0);
        }
        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)"", 0, CLARUS_TX_ANNOT, 0, &used), 0);
        CHECK(clarus_input_empty(f.in));
    }

    /* brackets: short parentheticals convert to round parentheses, byte for byte */
    one_text(&f, "one [two] three", "one (two) three", 0);
    one_text(&f, "one {two} three", "one (two) three", 0);
    one_text(&f, "one <two> three", "one (two) three", 0);
    one_text(&f, "x[0] and y", "x[0] and y", 0);
    one_text(&f, "a < b > c", "a < b > c", 0);
    one_text(&f, "<b>bold</b>", "<b>bold</b>", 0);
    one_text(&f, "one [two three", "one [two three", 0);
    one_text(&f, "one [two] three", "one [two] three", 3);        /* not outside text mode 0 */

    /* the end of a piece: the value says whether it ended in white space as given */
    {
        size_t used = 0;
        snap s;

        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)"Hel", 3, 0, 0, &used), 0);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)"lo\t", 3, 0, 0, &used), 0);
        s = look(f.in);
        CHECK_EQ(s.n, 4);
        if (s.n == 4) {
            CHECK_STR(tx(&s, 0), "Hel");
            CHECK_EQ(s.it[1].ctl.kind, CLARUS_C_CHUNK_END);
            CHECK_EQ(s.it[1].ctl.value, 0);
            CHECK_EQ(s.it[3].ctl.value, 1);
        }
    }

    /* the text mode, followed through the items of a piece and of the pieces before it */
    {
        size_t used = 0;
        clarus_ctl c;
        const char *a = "`ts3 one [two] three";

        CHECK_EQ(clarus_input_text_mode(f.in, 2), 2);
        clarus_input_clear(f.in);
        memset(&c, 0, sizeof c);
        c.kind = CLARUS_C_TEXT_MODE;
        c.value = 1;
        CHECK_EQ(clarus_input_ctl(f.in, &c), 0);
        CHECK_EQ(clarus_input_text_mode(f.in, 0), 1);
        c.value = 0;
        CHECK_EQ(clarus_input_ctl(f.in, &c), 0);
        CHECK_EQ(clarus_input_text_mode(f.in, 2), 0);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)a, strlen(a), CLARUS_TX_ANNOT, 0, &used), 0);
        CHECK_EQ(clarus_input_text_mode(f.in, 0), 3);
        {
            snap s = look(f.in);

            CHECK_EQ(s.n, 5);
            if (s.n == 5)
                CHECK_STR(tx(&s, 3), "one [two] three");   /* mode 3 came with the annotation */
        }
    }

    /* a change of language stops the filter; the rest is taken by a second call */
    {
        size_t used = 0;
        const char *a = "one `l1.0 two [x]";
        snap s;

        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)a, strlen(a), CLARUS_TX_ANNOT, 0, &used), 0);
        CHECK_EQ(used, 10);                                 /* up to and with the annotation and its space */
        s = look(f.in);
        CHECK_EQ(s.n, 2);
        if (s.n == 2) {
            CHECK_STR(tx(&s, 0), "one ");
            CHECK_EQ(s.it[1].ctl.kind, CLARUS_C_LANGUAGE);
            CHECK_EQ(s.it[1].ctl.value, 0x00010000);
        }
        clarus_input_drop_language(f.in);
        s = look(f.in);
        CHECK_EQ(s.n, 1);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)a + used, strlen(a) - used, CLARUS_TX_ANNOT, 0, &used), 0);
        s = look(f.in);
        CHECK_EQ(s.n, 3);                                   /* "one ", "two [x]", the end */
    }

    /* items are consumed in whole and in part, and what was consumed is given back */
    {
        size_t used = 0, n;
        const char *a = "alpha beta `p1 gamma ";
        snap s;

        clarus_input_clear(f.in);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, (const uint8_t *)a, strlen(a), CLARUS_TX_ANNOT, 0, &used), 0);
        clarus_input_consume(f.in, 0, 6);
        s = look(f.in);
        CHECK_EQ(s.first, 6);
        n = s.n;
        clarus_input_consume(f.in, 1, 0);
        s = look(f.in);
        CHECK_EQ(s.n, n - 1);
        CHECK(s.it[0].is_ctl);
        clarus_input_consume(f.in, 100, 0);
        CHECK(clarus_input_empty(f.in));
    }

    /* memory is bounded: a long text taken a unit at a time never keeps what was taken */
    {
        size_t used = 0, nitem, first;
        const uint8_t *text;
        clarus_buf big = CLARUS_BUF_INIT;

        clarus_input_clear(f.in);
        for (int i = 0; i < 20000; i++)
            clarus_buf_append(&big, "word `p1 ", 9);
        CHECK_EQ(clarus_input_text(f.in, &f.L, 0, big.p, big.len, CLARUS_TX_ANNOT, 0, &used), 0);
        for (int i = 0; i < 15000; i++) {
            clarus_input_items(f.in, &nitem, &text, &first);
            if (nitem == 0)
                break;
            clarus_input_consume(f.in, 1, 0);
        }
        clarus_input_items(f.in, &nitem, &text, &first);
        CHECK(nitem > 0 && nitem < 40000 - 14000);
        {
            const clarus_item *it = clarus_input_items(f.in, &nitem, &text, &first);

            CHECK(it != NULL);
            for (size_t i = 0; i < nitem && i < 50; i++)
                if (!it[i].is_ctl)
                    CHECK(memcmp(text + it[i].off, "word ", 5) == 0);
        }
        clarus_buf_free(&big);
    }

    fx_close(&f);
    return clarus_test_end();
}
