/*
 * tests/unit/t_realise_enus.c -- stage C through the real US English pack.
 *
 * Verifies phoneme-to-segment expansion and onset notes on representative English words:
 * `hat` (two segments and a pause: /h/ elided into a breathy onset note on the vowel), `ahead`
 * (three segments and a pause), `my` (three segments and a pause: diphthong split into two
 * sounds), `church` (five segments and a pause: affricates split into stop + fricative),
 * `Hello there.` (sounds `E l o D e r` and a pause, with `h` onset note), and initial vowels
 * carrying the `glottal` onset note. Phones use report notation (single-character symbols with
 * `.` and stress digits per syllable).
 */
#include "test.h"

#include <stdio.h>
#include <stdlib.h>

#include "base/arena.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "model/feat_schema.h"
#include "model/realise.h"
#include "utt/utt.h"

static clarus_langdata L;

static int ph(char c)
{
    return clarus_langdata_phoneme(&L, (const uint8_t *)&c, 1);
}

static int snd(const char *name)
{
    return clarus_langdata_sound(&L, (const uint8_t *)name, strlen(name));
}

/* A stretch of one phrase of the words `text`, each ".1hA.0t"-like (syllables with stress digits),
   separated by spaces; its closing pause is a boundary pause. */
static clarus_stretch *build(clarus_arena **a, const char *text)
{
    clarus_stretch *s = NULL;
    clarus_voice_state v;
    int p, w = -1, y = -1;

    CHECK_EQ(clarus_arena_create(a, 1 << 12, 1 << 24), 0);
    CHECK_EQ(clarus_stretch_new(*a, &s), 0);
    memset(&v, 0, sizeof v);
    v.preset = 1;
    v.rate_hz = 11025;
    CHECK(clarus_stretch_add_voice(s, &v) >= 0);
    s->close = CLARUS_CLOSE_SENTENCE;
    p = clarus_stretch_add_phrase(s);
    CHECK(p >= 0);
    for (const char *c = text; *c; c++) {
        if (w < 0 || *c == ' ') {
            w = clarus_stretch_add_word(s);
            s->word[w].phrase = 0;
            s->word[w].syl0 = (uint16_t)s->nsyl;
            s->phrase[p].nword++;
            y = -1;
            if (*c == ' ')
                continue;
        }
        if (*c == '.') {
            y = clarus_stretch_add_syl(s);
            s->syl[y].word = (uint16_t)w;
            s->syl[y].phone0 = (uint16_t)s->nphone;
            s->word[w].nsyl++;
        } else if (*c >= '0' && *c <= '2') {
            s->syl[y].stress = (uint8_t)(*c - '0');
        } else {
            int k = clarus_stretch_add_phone(s);

            CHECK(y >= 0 && ph(*c) >= 0);
            s->phone[k].ph = (uint16_t)ph(*c);
            s->phone[k].syl = (uint16_t)y;
            s->syl[y].nphone++;
        }
    }
    CHECK(clarus_stretch_add_break(s) >= 0);
    s->brk[0].kind = CLARUS_BK_SENTENCE;
    s->brk[0].pause = CLARUS_PAUSE_BOUNDARY;
    s->brk[0].phrase = CLARUS_NONE;
    s->brk[0].after_word = (uint16_t)w;
    s->brk[0].ctl = CLARUS_NONE;
    s->brk[0].ms = CLARUS_MS_MODEL;
    s->brk_final = 0;
    return s;
}

static int realise(clarus_stretch *s)
{
    for (uint32_t w = 0; w < s->nword; w++) {
        int rc = clarus_realise_word(&L, s, w, NULL);

        if (rc != 0)
            return rc;
    }
    return clarus_realise_close(&L, s);
}

/* The sounds of the plan, as names with the notes, e.g. "A+h t _". */
static void names(const clarus_stretch *s, char *out, size_t cap)
{
    size_t n = 0;

    out[0] = 0;
    for (uint32_t i = 0; i < s->nseg && n + 8 < cap; i++) {
        const clarus_seg *g = &s->seg[i];

        n += (size_t)snprintf(out + n, cap - n, "%s%s%s%s", i ? " " : "", g->kind == CLARUS_SEG_PHONE ? L.inv.sound[g->sound].name : "_",
                              g->onset == CLARUS_ONSET_H ? "+h" : g->onset == CLARUS_ONSET_GLOTTAL ? "+g" : "",
                              g->of == CLARUS_NONE ? "" : "/");
    }
}

static void word_gives(const char *text, const char *want)
{
    clarus_arena *a = NULL;
    clarus_stretch *s = build(&a, text);
    char got[256];
    const char *where = NULL;

    CHECK_EQ(realise(s), 0);
    names(s, got, sizeof got);
    if (strcmp(got, want) != 0)
        fprintf(stderr, "%s: gave \"%s\", expected \"%s\"\n", text, got, want);
    CHECK_STR(got, want);
    CHECK_EQ(clarus_stretch_check(&L.inv, s, CLARUS_CHK_PLAN, &where), 0);
    clarus_arena_destroy(a);
}

static void hello_there(void)
{
    clarus_arena *a = NULL;
    clarus_stretch *s = build(&a, ".2hE.1lo .1Der");
    static const struct { const char *sound; uint8_t stress, syl_pos, word_pos; } want[] = {
        { "E", 2, CLARUS_POS_ONLY,  CLARUS_POS_FIRST }, { "l", 1, CLARUS_POS_FIRST, CLARUS_POS_MID },
        { "o", 1, CLARUS_POS_LAST,  CLARUS_POS_LAST },  { "D", 1, CLARUS_POS_FIRST, CLARUS_POS_FIRST },
        { "e", 1, CLARUS_POS_MID,   CLARUS_POS_MID },   { "r", 1, CLARUS_POS_LAST,  CLARUS_POS_LAST }
    };

    CHECK_EQ(realise(s), 0);
    CHECK_EQ(s->nseg, 7);
    for (uint32_t i = 0; i < 6 && i < s->nseg; i++) {
        CHECK_STR(L.inv.sound[s->seg[i].sound].name, want[i].sound);
        CHECK_EQ(s->seg[i].stress, want[i].stress);
        CHECK_EQ(s->seg[i].syl_pos, want[i].syl_pos);
        CHECK_EQ(s->seg[i].word_pos, want[i].word_pos);
    }
    CHECK_EQ(s->seg[0].onset, CLARUS_ONSET_H);             /* the /h/ is in the lead of the vowel: its note */
    CHECK_EQ(s->seg[0].syl, 0);
    CHECK_EQ(s->seg[1].syl, 1);
    CHECK_EQ(s->seg[3].syl, 2);
    CHECK_EQ(s->seg[3].word, 1);
    CHECK_EQ(s->seg[6].kind, CLARUS_SEG_CLOSING_PAUSE);
    CHECK_EQ(s->seg[6].final, 1);
    CHECK_EQ(s->syl[0].nseg, 1);                        /* a syllable holds the segments of its sounds only */
    clarus_arena_destroy(a);
}

static void flap(void)
{
    clarus_arena *a = NULL;
    clarus_stretch *s = build(&a, ".1bH.0FR");              /* butter: the flap's note is a guess, of /t/ or /d/ */
    int t = ph('t'), d = ph('d');

    CHECK_EQ(realise(s), 0);
    CHECK_EQ(s->nseg, 5);
    CHECK_STR(L.inv.sound[s->seg[2].sound].name, "F");
    CHECK(s->seg[2].of == t || s->seg[2].of == d);
    CHECK_EQ(s->seg[0].of, CLARUS_NONE);
    clarus_arena_destroy(a);
}

int main(void)
{
    int found = 0, rc;

    for (int i = 0; i < clarus_lang_count() && !found; i++) {
        const clarus_lang *lg = clarus_lang_at(i);

        if (strcmp(lg->tag, "enus") == 0 &&
            clarus_langdata_open(&L, lg->pack, *lg->pack_size, clarus_feat_schema_at, NULL) == CLARUS_E_OK)
            found = 1;
    }
    CHECK(found);
    if (!found)
        return clarus_test_end();
    rc = clarus_realise_ready(&L);
    if (rc == CLARUS_E_DATA) {
        fprintf(stderr, "no realise model in the US English pack yet\n");
        return 77;
    }
    SKIP_IF_NOSYS(rc, "stage C is a stub");
    CHECK_EQ(rc, 0);

    CHECK(snd("E") > 0 && snd("a") > 0);
    word_gives(".1hAt", "A+h t _");                             /* two segments and a pause   */
    word_gives(".0x.1hEd", "x+g E+h d _");                      /* ahead: three and a pause; a vowel that begins a stretch is noted glottal */
    word_gives(".1mY", "m a y _");                              /* my: three and a pause      */
    word_gives(".1CRC", "t S R t S _");                         /* church: five and a pause   */
    word_gives(".1JHJ", "d Z H d Z _");                         /* judge                      */
    word_gives(".1bW", "b a w _");
    word_gives(".1bO", "b c y _");
    word_gives(".1hi", "i+h _");
    word_gives(".1at", "a+g t _");                              /* a vowel that begins a stretch */
    word_gives(".1ta", "t a _");
    hello_there();
    flap();
    free(NULL);
    return clarus_test_end();
}
