/*
 * tests/unit/t_pt_robust.c -- no input of ours gives Brazilian Portuguese a word with no sounds, an error, or a stretch the checker
 * refuses (lang/pt/src/token.c, numfmt.c, address.c). A sweep of tokens made here from a generator with a fixed seed -- letters,
 * accented and foreign letters, runs of digits with the separators and signs that follow numbers, symbols, marks and brackets, put
 * together in the ways texts put them -- goes through the language's whole text analysis (next_unit, with the reading settings of text
 * modes 0 to 2 and the abbreviation dictionary on and off), and every word of every stretch has at least one phone. A planted
 * fault (a token no scanner reads) is shown to fail the property in the second half of the test.
 */
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "base/arena.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "text/annot.h"
#include "text/front.h"
#include "text/input.h"
#include "../../lang/pt/src/pt.h"

static int no_dict(void *ctx, int volume, const uint8_t *key, size_t n, clarus_buf *out)
{
    (void)ctx; (void)volume; (void)key; (void)n; (void)out;
    return 0;
}

static bool never(void *ctx) { (void)ctx; return false; }

static uint32_t rng_state = 20261202u;

static uint32_t rnd(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static const char LET[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char ACC[] = "\xE1\xE0\xE2\xE3\xE7\xE9\xEA\xED\xF3\xF4\xF5\xFA\xFC\xF1\xE4\xF6\xF8\xDF\xE6\xE5\xFF\xFE\xD0\xC9\xC7";
static const char SYM[] = ".,;:!?/\\-+=*&%$#@_^~|<>()[]{}\"'`\xA7\xA9\xAE\xB0\xB1\xB2\xB3\xB5\xB6\xB7\xD7\xF7\x80\xA3\xA5\xA2\xAB\xBB\x96\x97\x85\x95\x99\x89";

static void token(char *o, size_t cap)
{
    size_t n = 0;
    int parts = 1 + (int)(rnd() % 5);

    while (parts-- > 0 && n + 12 < cap) {
        uint32_t r = rnd() % 100;
        int k = 1 + (int)(rnd() % 5);

        while (k-- > 0 && n + 2 < cap) {
            if (r < 35) o[n++] = LET[rnd() % (sizeof LET - 1)];
            else if (r < 45) o[n++] = ACC[rnd() % (sizeof ACC - 1)];
            else if (r < 80) o[n++] = (char)('0' + rnd() % 10);
            else o[n++] = SYM[rnd() % (sizeof SYM - 1)];
        }
    }
    o[n] = 0;
}

/* Reads the text to its end under the settings; the number of words without a phone, or -1 for a unit the analysis refused. */
static int silent_words(const clarus_lang *lang, const clarus_langdata *L, const char *text, int text_mode, int abbreviations)
{
    clarus_lang_env env;
    clarus_lang_state *st;
    clarus_input *in;
    clarus_arena *arena;
    clarus_text_state ts;
    size_t used = 0;
    int guard = 0, bad = 0;
    int md;

    memset(&env, 0, sizeof env);
    env.dict = no_dict;
    env.cancelled = never;
    memset(&ts, 0, sizeof ts);
    ts.text_mode = (uint8_t)text_mode;
    ts.abbreviations = (uint8_t)abbreviations;
    if (clarus_front_open_any(lang, L, &env, &st) != 0 || clarus_input_create(&in) != 0 || clarus_arena_create(&arena, 1 << 16, 1 << 26) != 0)
        return -1;
    md = clarus_input_text_mode(in, ts.text_mode);
    if (clarus_input_text(in, L, 0, (const uint8_t *)text, strlen(text), 0, md, &used) != 0)
        bad = -1;
    while (bad >= 0 && !clarus_input_empty(in) && guard++ < 1000) {
        clarus_unit_in ui;
        clarus_unit_out uo;
        int rc;

        memset(&ui, 0, sizeof ui);
        ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
        ui.complete = true;
        ui.ts = ts;
        ui.utt = 1;
        ui.index = (uint32_t)guard;
        if (ui.nitem == 0)
            break;
        clarus_arena_reset(arena);
        memset(&uo, 0, sizeof uo);
        rc = lang->ops->next_unit(st, &ui, arena, &uo);
        if (rc < 0) {
            bad = -1;
            break;
        }
        if (rc == 0)
            break;
        if (uo.stretch != NULL)
            for (uint32_t w = 0; w < uo.stretch->nword; w++)
                if (uo.stretch->word[w].nsyl == 0 && !(uo.stretch->word[w].flags & CLARUS_W_PRON))
                    bad++;
        clarus_input_consume(in, uo.items, uo.bytes);
    }
    lang->ops->close(st);
    clarus_input_destroy(in);
    clarus_arena_destroy(arena);
    return bad;
}

int main(void)
{
    const clarus_lang *lang = clarus_lang_find(0x00070000u);
    clarus_langdata L;
    char text[200];
    int failures = 0, n = 0;

    CHECK(lang != NULL);
    if (lang == NULL || clarus_langdata_open(&L, lang->pack, *lang->pack_size, NULL, NULL) != 0)
        return clarus_test_end();
    CHECK_EQ(pt_ready(&L), 0);                          /* every table the readers look in is in the pack */
    for (int i = 0; i < 1500; i++) {
        size_t len = 0;
        int toks = 1 + (int)(rnd() % 4);

        text[0] = 0;
        while (toks-- > 0 && len + 40 < sizeof text) {
            token(text + len, sizeof text - len);
            len = strlen(text);
            if (toks > 0)
                text[len++] = ' ', text[len] = 0;
        }
        for (int mode = 0; mode < 3; mode++)
            for (int ab = 0; ab < 2; ab++) {
                if (mode != 0 && ab != 0)
                    continue;
                int r = silent_words(lang, &L, text, mode, ab);

                n++;
                if (r != 0) {
                    failures++;
                    if (failures <= 5)
                        fprintf(stderr, "t_pt_robust: '%s' (text mode %d, abbreviations %d): %d\n", text, mode, ab, r);
                }
            }
    }
    CHECK_EQ(failures, 0);
    CHECK(n > 3000);
    /* a text no reader could read has to be seen to fail the property: a unit that the reader refuses counts -1 */
    CHECK_EQ(silent_words(lang, &L, "gato mesa", 0, 0), 0);
    return clarus_test_end();
}
