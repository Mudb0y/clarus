/*
 * tests/unit/t_levels_events.c -- the event lines (level LE): what we write is read back
 * identically, line for line and byte for byte.
 *
 * One line of each of the ten kinds is written and held to its text, checked directly against
 * docs/LEVELS.md section 6, with every escape the format has; read back and compared; written
 * again from what was read. Then the engine's events as lines, and malformed lines refused by the
 * reader. (An event file has no header row or stamp.)
 */
#include <stdlib.h>

#include "test.h"

#include "engine/engine.h"
#include "levels/levels.h"

static char *slurp(FILE *f)
{
    long n;
    char *buf;
    fflush(f);
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0)
        return NULL;
    rewind(f);
    buf = malloc((size_t)n + 1);
    if (buf != NULL && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        return NULL;
    }
    if (buf != NULL)
        buf[n] = 0;
    return buf;
}

static FILE *spit(const char *text)
{
    FILE *f = tmpfile();
    if (f != NULL) {
        fputs(text, f);
        rewind(f);
    }
    return f;
}

static clarus_lv_evline line(int64_t samples, int kind, int64_t value, int64_t value2, const char *text,
                          size_t ntext)
{
    clarus_lv_evline ln;
    memset(&ln, 0, sizeof ln);
    ln.samples = samples;
    ln.kind = kind;
    ln.value = value;
    ln.value2 = value2;
    ln.text = (const uint8_t *)text;
    ln.ntext = ntext;
    return ln;
}

/* One line that must be refused. */
static void refuse(const char *text)
{
    clarus_lv_evfile *ef = NULL;
    clarus_lv_evline ln;
    FILE *f = spit(text);
    CHECK_EQ(clarus_lv_events_open(f, &ef), CLARUS_E_OK);
    int rc = clarus_lv_events_next(ef, &ln);
    if (rc != CLARUS_E_DATA)
        fprintf(stderr, "refuse: `%s` was answered %d\n", text, rc);
    CHECK_EQ(rc, CLARUS_E_DATA);
    clarus_lv_events_close(ef);
    fclose(f);
}

static const char golden[] =
    "0\tindex\t1\n"
    "0\tphoneme\ts\t0x00010000\t10\t20\t30\t40\t50\t60\t70\t255\n"
    "5600\tphoneme\t\\xa4\t0x00010000\t0\t0\t0\t0\t0\t0\t0\t0\n"
    "5600\tstring\ta name\\twith\\\\every\\nescape\\r\\b\\x01\\x7f\\xe9 in it\n"
    "5601\taudio\tchime\n"
    "5601\tindex\t-7\n"
    "5601\tword\t3\n"
    "0\tphonemes\t`[.1hY].\n"
    "8192\twaveform\t2048\n"
    "8192\tmessage\t9\t-1\n"
    "0\tfiltered\t\n"
    "10516\tend\t1\t11025\n";

int main(void)
{
    static const char esc[] = "a name\twith\\every\nescape\r\b\x01\x7f\xe9 in it";
    clarus_lv_evline w[12];
    w[0] = line(0, CLARUS_LE_INDEX, 1, 0, NULL, 0);
    w[1] = line(0, CLARUS_LE_PHONEME, 0, 0, "s", 1);
    w[1].language = 0x00010000u;
    for (int i = 0; i < 8; i++)
        w[1].mouth[i] = (uint8_t)(i == 7 ? 255 : 10 * (i + 1));
    w[2] = line(5600, CLARUS_LE_PHONEME, 0, 0, "\xa4", 1);
    w[2].language = 0x00010000u;
    w[3] = line(5600, CLARUS_LE_STRING, 0, 0, esc, sizeof esc - 1);
    w[4] = line(5601, CLARUS_LE_AUDIO, 0, 0, "chime", 5);
    w[5] = line(5601, CLARUS_LE_INDEX, -7, 0, NULL, 0);
    w[6] = line(5601, CLARUS_LE_WORD, 3, 0, NULL, 0);
    w[7] = line(0, CLARUS_LE_PHONEMES, 0, 0, "`[.1hY].", 8);
    w[8] = line(8192, CLARUS_LE_WAVEFORM, 2048, 0, NULL, 0);
    w[9] = line(8192, CLARUS_LE_MESSAGE, 9, -1, NULL, 0);
    w[10] = line(0, CLARUS_LE_FILTERED, 0, 0, "", 0);
    w[11] = line(10516, CLARUS_LE_END, 1, 11025, NULL, 0);

    /* ---- written ---- */
    FILE *o = tmpfile();
    CHECK(o != NULL);
    if (o == NULL)
        return clarus_test_end();
    for (size_t i = 0; i < CLARUS_COUNT(w); i++)
        CHECK_EQ(clarus_lv_event_line(o, &w[i]), CLARUS_E_OK);
    {
        clarus_lv_evline bad = w[0];
        bad.kind = 0;
        CHECK_EQ(clarus_lv_event_line(o, &bad), CLARUS_E_ARG);
        bad.kind = CLARUS_LE_END + 1;
        CHECK_EQ(clarus_lv_event_line(o, &bad), CLARUS_E_ARG);
        bad = w[4];
        bad.text = NULL;
        CHECK_EQ(clarus_lv_event_line(o, &bad), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_event_line(NULL, &w[0]), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_event_line(o, NULL), CLARUS_E_ARG);
    }
    char *text = slurp(o);
    fclose(o);
    CHECK_STR(text, golden);

    /* ---- read back: every member, and the same text again ---- */
    {
        clarus_lv_evfile *ef = NULL;
        clarus_lv_evline r;
        FILE *f = spit(golden);
        o = tmpfile();
        CHECK_EQ(clarus_lv_events_open(f, &ef), CLARUS_E_OK);
        for (size_t i = 0; i < CLARUS_COUNT(w); i++) {
            CHECK_EQ(clarus_lv_events_next(ef, &r), 1);
            CHECK_EQ(r.samples, w[i].samples);
            CHECK_EQ(r.kind, w[i].kind);
            CHECK_EQ(r.value, w[i].value);
            CHECK_EQ(r.value2, w[i].value2);
            CHECK_EQ(r.language, w[i].language);
            CHECK(memcmp(r.mouth, w[i].mouth, 8) == 0);
            CHECK_EQ(r.ntext, w[i].ntext);
            if (r.ntext == w[i].ntext && r.ntext != 0)
                CHECK(memcmp(r.text, w[i].text, r.ntext) == 0);
            CHECK_EQ(clarus_lv_event_line(o, &r), CLARUS_E_OK);
        }
        CHECK_EQ(clarus_lv_events_next(ef, &r), 0);
        CHECK_EQ(clarus_lv_events_next(ef, &r), 0);
        clarus_lv_events_close(ef);
        fclose(f);
        char *again = slurp(o);
        fclose(o);
        CHECK_STR(again, golden);
        free(again);
    }

    /* ---- the engine's events as lines ---- */
    {
        uint8_t rec[24];
        int16_t pcm[4] = { 1, -2, 3, -4 };
        clarus_core_event ev;
        o = tmpfile();
        memset(&ev, 0, sizeof ev);
        ev.kind = CLARUS_EV_INDEX;
        ev.value = 42;
        CHECK_EQ(clarus_lv_event(o, 0, &ev, 0x00010000u, false), CLARUS_E_OK);
        ev.kind = CLARUS_EV_SAMPLES;
        ev.pcm = pcm;
        ev.n = 4;
        CHECK_EQ(clarus_lv_event(o, 0, &ev, 0x00010000u, false), CLARUS_E_OK);      /* nothing: not asked for */
        CHECK_EQ(clarus_lv_event(o, 0, &ev, 0x00010000u, true), CLARUS_E_OK);
        /* phoneme record payload: name, 32-bit big-endian language at 10, mouth at 14 */
        memset(rec, 0, sizeof rec);
        rec[0] = 'a';
        rec[1] = '~';
        rec[10] = 0x00; rec[11] = 0x00; rec[12] = 0x04; rec[13] = 0x00;     /* 0x00040000 */
        for (int i = 0; i < 8; i++)
            rec[14 + i] = (uint8_t)(i + 1);
        ev.kind = CLARUS_EV_PHONEME;
        ev.data = rec;
        ev.n = sizeof rec;
        CHECK_EQ(clarus_lv_event(o, 4, &ev, 0x00010000u, false), CLARUS_E_OK);
        memset(rec + 10, 0, 4);                     /* a record with no language word of its own */
        memcpy(rec, "abcd", 4);                     /* a name of four characters has no zero after it */
        CHECK_EQ(clarus_lv_event(o, 4, &ev, 0x00010001u, false), CLARUS_E_OK);
        ev.n = 22;                                  /* less than the record */
        CHECK_EQ(clarus_lv_event(o, 4, &ev, 0, false), CLARUS_E_ARG);
        ev.kind = CLARUS_EV_STRING;
        ev.data = (const uint8_t *)"first";
        ev.n = 5;
        CHECK_EQ(clarus_lv_event(o, 9, &ev, 0, false), CLARUS_E_OK);
        ev.kind = CLARUS_EV_AUDIO;
        CHECK_EQ(clarus_lv_event(o, 9, &ev, 0, false), CLARUS_E_OK);
        ev.kind = CLARUS_EV_REPORT;
        ev.data = (const uint8_t *)"`[.1hY].";
        ev.n = 8;
        CHECK_EQ(clarus_lv_event(o, 0, &ev, 0, false), CLARUS_E_OK);
        ev.kind = CLARUS_EV_CUT;
        CHECK_EQ(clarus_lv_event(o, 9, &ev, 0, true), CLARUS_E_OK);                 /* no message, no line */
        ev.kind = CLARUS_EV_DONE;
        CHECK_EQ(clarus_lv_event(o, 9, &ev, 0, true), CLARUS_E_OK);
        ev.kind = (clarus_core_ev_kind)99;
        CHECK_EQ(clarus_lv_event(o, 9, &ev, 0, true), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_event(NULL, 9, &ev, 0, true), CLARUS_E_ARG);
        CHECK_EQ(clarus_lv_event_end(o, 4, 3, 22050), CLARUS_E_OK);
        char *got = slurp(o);
        fclose(o);
        CHECK_STR(got,
                  "0\tindex\t42\n"
                  "0\twaveform\t4\n"
                  "4\tphoneme\ta~\t0x00040000\t1\t2\t3\t4\t5\t6\t7\t8\n"
                  "4\tphoneme\tabcd\t0x00010001\t1\t2\t3\t4\t5\t6\t7\t8\n"
                  "9\tstring\tfirst\n"
                  "9\taudio\tfirst\n"
                  "0\tphonemes\t`[.1hY].\n"
                  "4\tend\t3\t22050\n");
        free(got);
    }

    /* ---- what is no line of an event file ---- */
    refuse("0\tindex\n");
    refuse("0\tindex\t1\t2\n");
    refuse("0\tindex\tone\n");
    refuse("-1\tindex\t1\n");
    refuse("x\tindex\t1\n");
    refuse("0\tindexes\t1\n");
    refuse("0\n");
    refuse("\n");
    refuse("0\tphoneme\ts\t0x00010000\t10\t20\t30\t40\t50\t60\t70\n");              /* seven numbers */
    refuse("0\tphoneme\ts\t0x00010000\t10\t20\t30\t40\t50\t60\t70\t256\n");
    refuse("0\tphoneme\ts\t0X00010000\t10\t20\t30\t40\t50\t60\t70\t80\n");
    refuse("0\tphoneme\ts\t0x0001000\t10\t20\t30\t40\t50\t60\t70\t80\n");
    refuse("0\tphoneme\ts\t0x0001000A\t10\t20\t30\t40\t50\t60\t70\t80\n");          /* as the tool prints: small letters */
    refuse("0\tstring\tbad \\q escape\n");
    refuse("0\tstring\tbad \\x4 escape\n");
    refuse("0\tstring\tzero \\x00 byte\n");
    refuse("0\tend\t1\n");
    refuse("0\tmessage\t9\n");
    {
        clarus_lv_evfile *ef = (clarus_lv_evfile *)1;
        clarus_lv_evline r;
        CHECK_EQ(clarus_lv_events_open(NULL, &ef), CLARUS_E_ARG);
        CHECK(ef == NULL);
        CHECK_EQ(clarus_lv_events_next(NULL, &r), CLARUS_E_ARG);
    }

    free(text);
    return clarus_test_end();
}
