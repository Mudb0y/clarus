/*
 * tests/unit/t_ja_text.c -- the Japanese romaniser (lang/ja/src): its decoding held to the WHATWG
 * Encoding Standard's decoders, and its cases (the .tsv files of lang/jajp/cases), which the shared case runner
 * leaves to a language with a reader of its own.
 *
 * Decoding: each expectation matches the WHATWG decoder for the encoding (Shift_JIS, EUC-JP,
 * ISO-2022-JP; JIS X 0208 index pointer = 94 * (row - 1) + (cell - 1)), dropping invalid leading
 * bytes and incomplete trailing sequences. Cases: CP932 escaped input bytes are run through a
 * fresh state across units, and the written report is compared against each case's expectation.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "../../lang/ja/src/ja.h"
#include "text/input.h"
#include "text/pron.h"

static clarus_langdata L;
static const clarus_lang *lang;

/* The scalars the decoder and the normaliser make of bytes in a code set, written U+XXXX each. */
static void decoded(int code_set, const char *bytes, size_t n, char *out, size_t cap)
{
    clarus_arena *a;
    ja_text t;
    out[0] = 0;
    if (clarus_arena_create(&a, 1 << 12, 1 << 20) != 0)
        return;
    memset(&t, 0, sizeof t);
    t.arena = a;
    if (ja_decode(&L, code_set, (const uint8_t *)bytes, n, 0, &t, NULL) == 0 && ja_normalise(&t, 0) == 0) {
        size_t o = 0;
        for (size_t i = 0; i < t.n && o + 8 < cap; i++)
            o += (size_t)snprintf(out + o, cap - o, "%sU+%04X", i ? " " : "", (unsigned)t.cp[i]);
    }
    clarus_arena_destroy(a);
}

static void expect_dec(int line, int code_set, const char *bytes, size_t n, const char *want)
{
    char got[256];
    decoded(code_set, bytes, n, got, sizeof got);
    clarus_test_checks++;
    if (strcmp(got, want) != 0) {
        clarus_test_failures++;
        fprintf(stderr, "%s:%d: decoded as \"%s\", wanted \"%s\"\n", __FILE__, line, got, want);
    }
}

#define DEC(cs, lit, want) expect_dec(__LINE__, cs, lit, sizeof lit - 1, want)

static int no_dict(void *ctx, int volume, const uint8_t *key, size_t n, clarus_buf *out)
{
    (void)ctx; (void)volume; (void)key; (void)n; (void)out;
    return 0;
}

static bool never(void *ctx) { (void)ctx; return false; }

/* The report of a text, as the cases' runner makes it. */
static int report(const uint8_t *text, size_t n, clarus_buf *out)
{
    clarus_lang_env env;
    clarus_lang_state *st;
    clarus_input *in;
    clarus_arena *a;
    clarus_text_state ts;
    size_t used = 0;
    int rc = 0, guard = 0;
    memset(&env, 0, sizeof env);
    env.dict = no_dict;
    env.cancelled = never;
    memset(&ts, 0, sizeof ts);
    if (lang->ops->open(lang, &L, &env, &st) != 0)
        return -1;
    if (clarus_input_create(&in) != 0 || clarus_arena_create(&a, 1 << 16, 1 << 27) != 0)
        return -1;
    if (clarus_input_text(in, &L, 0, text, n, 0, clarus_input_text_mode(in, 0), &used) != 0)
        rc = -1;
    while (rc == 0 && !clarus_input_empty(in) && guard++ < 100) {
        clarus_unit_in ui;
        clarus_unit_out uo;
        memset(&ui, 0, sizeof ui);
        ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
        ui.complete = true;
        ui.ts = ts;
        ui.utt = 1;
        if (ui.nitem == 0)
            break;
        clarus_arena_reset(a);
        memset(&uo, 0, sizeof uo);
        rc = lang->ops->next_unit(st, &ui, a, &uo);
        if (rc < 0)
            break;
        rc = 0;
        if (uo.stretch != NULL) {
            const char *where = NULL;
            CHECK_EQ(clarus_stretch_check(&L.inv, uo.stretch, CLARUS_CHK_TEXT, &where), 0);
            if (lang->ops->report(st, uo.stretch, out) < 0)
                rc = -1;
        }
        if (uo.items == 0 && uo.bytes <= ui.first_byte)
            break;
        clarus_input_consume(in, uo.items, uo.bytes);
    }
    lang->ops->close(st);
    clarus_input_destroy(in);
    clarus_arena_destroy(a);
    return rc;
}

static size_t unescape(const char *s, uint8_t *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; s[i] && o < cap; i++) {
        unsigned v;
        if (s[i] == '\\' && s[i + 1] == 'x' && sscanf(s + i + 2, "%2x", &v) == 1) {
            out[o++] = (uint8_t)v;
            i += 3;
        } else
            out[o++] = (uint8_t)s[i];
    }
    return o;
}

static int cases(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[4096];
    int n = 0, lineno = 0;
    if (f == NULL)
        return -1;
    while (fgets(line, sizeof line, f) != NULL) {
        lineno++;
        if (line[0] == '#' || line[0] == '!' || line[0] == '\n')
            continue;
        line[strcspn(line, "\r\n")] = 0;
        char *in = line, *want = strchr(line, '\t');
        if (want == NULL)
            continue;
        *want++ = 0;
        char *src = strchr(want, '\t');
        if (src != NULL)
            *src = 0;
        uint8_t text[1024];
        size_t tn = unescape(in, text, sizeof text);
        clarus_buf got = CLARUS_BUF_INIT;
        clarus_test_checks++;
        if (report(text, tn, &got) != 0 || got.len != strlen(want) || memcmp(got.p, want, got.len) != 0) {
            clarus_test_failures++;
            fprintf(stderr, "%s:%d: reported %.*s, wanted %s\n", path, lineno, (int)got.len,
                    got.p ? (const char *)got.p : "", want);
        }
        clarus_buf_free(&got);
        n++;
    }
    fclose(f);
    return n;
}

/* Check reading order, an accent change and a spelling which supplies
   its own kana. Both the standalone and embedded layouts are valid. */
static void readings(void)
{
    ja_dict d;
    ja_morph m;
    const uint32_t today[] = { 0x4eca, 0x65e5 };          /* 今日 */
    const uint32_t eat[] = { 0x98df, 0x3079 };            /* 食べ */
    const uint32_t ice[] = { 0x30a2, 0x30a4, 0x30b9 };    /* アイス */
    const uint8_t reading[] = { 0x2d, 0x67, 0x7c };       /* キョー, relative to U+3080 */
    int rc = ja_dict_open(&L, &d);
    CHECK_EQ(rc, 0);
    if (rc)
        return;
    bool ok = ja_dict_best(&d, today, 2, &m);
    CHECK(ok);
    if (ok) {
        CHECK(m.pron && (m.compact ?
              m.npron == sizeof reading && !memcmp(m.pron, reading, sizeof reading) :
              m.npron == sizeof "キョー" - 1 && !memcmp(m.pron, "キョー", m.npron)));
        CHECK_EQ(m.atype, 1);
        CHECK(m.nacon == 2 && !memcmp(m.acon, "C3", 2));
    }
    ok = ja_dict_best(&d, eat, 2, &m);
    CHECK(ok);
    if (ok) {
        CHECK_EQ(m.atype, 2);
        CHECK(m.namod == 4 && !memcmp(m.amod, "M4@1", 4));
    }
    ok = ja_dict_best(&d, ice, 3, &m);
    CHECK(ok && !m.pron && !m.npron && m.atype == 1);
}

/* A small glide joins the preceding i-row mora. Affricates keep their
   own palatal sound and supply just the stop when doubled. */
static void kana(void)
{
    ja_ids ids;
    ja_mora m[8];
    int rc = ja_ids_open(&L, &ids);
    CHECK_EQ(rc, 0);
    if (rc)
        return;

    const uint32_t glides[] = { u'き', u'ゃ', u'ッ', u'チ', u'ュ', u'ー', u'ン', u'ッ' };
    int n = ja_kana_morae(&ids, glides, 8, m, 8);
    CHECK_EQ(n, 6);
    if (n != 6)
        return;
    CHECK_EQ(ja_morae_close(&ids, m, n), 5);
    CHECK(m[0].nph == 3 && m[0].ph[0] == ids.ph[JA_k] && m[0].ph[1] == ids.ph[JA_y] &&
          m[0].ph[2] == ids.ph[JA_a]);
    CHECK(m[1].kind == JA_MORA_Q && m[1].nph == 1 && m[1].ph[0] == ids.ph[JA_t]);
    CHECK(m[2].nph == 2 && m[2].ph[0] == ids.ph[JA_tS] && m[2].ph[1] == ids.ph[JA_u]);
    CHECK(m[3].kind == JA_MORA_LONG);
    CHECK(m[4].kind == JA_MORA_N && m[4].nph == 1 && m[4].ph[0] == ids.ph[JA_N]);

    /* A small vowel replaces u in fu, stays separate after ku, and
       takes two output slots for the special ye reading. */
    const uint32_t small[] = { u'フ', u'ァ', u'ク', u'ァ', u'ヤ', u'ェ' };
    n = ja_kana_morae(&ids, small, 6, m, 8);
    CHECK_EQ(n, 5);
    if (n != 5)
        return;
    CHECK(m[0].nph == 2 && m[0].ph[0] == ids.ph[JA_f] && m[0].ph[1] == ids.ph[JA_a]);
    CHECK(m[1].nph == 2 && m[1].ph[0] == ids.ph[JA_k] && m[1].ph[1] == ids.ph[JA_u]);
    CHECK(m[2].nph == 1 && m[2].ph[0] == ids.ph[JA_a]);
    CHECK(m[3].nph == 1 && m[3].ph[0] == ids.ph[JA_i]);
    CHECK(m[4].nph == 1 && m[4].ph[0] == ids.ph[JA_e]);
    CHECK_EQ(ja_kana_morae(&ids, small, 6, m, 4), CLARUS_E_LIMIT);
}

int main(void)
{
    lang = clarus_lang_find(0x00080000);
    if (lang == NULL) {
        printf("t_ja_text: Japanese is not in this build\n");
        return clarus_test_end();
    }
    CHECK_EQ(clarus_langdata_open(&L, lang->pack, *lang->pack_size, NULL, NULL), 0);

    /* Shift_JIS: a two-byte character, one byte of ASCII, a half-width katakana */
    DEC(0, "\x82\xA0", "U+3042");                       /* row 4, cell 2: hiragana a */
    DEC(0, "a\x82\xA0" "b", "U+0061 U+3042 U+0062");
    DEC(0, "\x88\x9F", "U+4E9C");                       /* row 16, cell 1: the first kanji of level 1 */
    DEC(0, "\xB1", "U+30A2");                           /* half-width a, made full-width */
    DEC(0, "\xB6\xDE", "U+30AC");                       /* half-width ka and the voicing mark: ga */
    DEC(0, "\x82\x60", "U+0041");                       /* full-width A, made ASCII */
    /* dropped: a byte that cannot begin a character, and a lead byte at the end */
    DEC(0, "\xFF\x82\xA0", "U+3042");
    DEC(0, "\x82\xA0\x82", "U+3042");
    /* EUC-JP: the same character in its two bytes, and a half-width katakana after 0x8E */
    DEC(1, "\xA4\xA2", "U+3042");
    DEC(1, "\x8E\xB1", "U+30A2");
    /* ISO-2022-JP: JIS X 0208 after its escape, ASCII after its own */
    DEC(2, "\x1B$B$\"\x1B(Bx", "U+3042 U+0078");

    readings();
    kana();
    int n = cases("lang/jajp/cases/report.tsv");
    CHECK(n > 0);
    printf("t_ja_text: %d cases\n", n);
    return clarus_test_end();
}
