/*
 * t_pitch_law -- the accent law of stage E (model/pitch.h; model/pitch_law.c).
 *
 * Part 1 holds the mechanism on synthetic small plans in the toy inventory of t_utt_fixture.h
 * (a vowel; b, a voiced stop; k, t, voiceless stops; s, a voiceless fricative; y, a glide). Each
 * plan isolates one accent/span rule, with expected targets derived directly from that rule.
 * Fixture pack codes: accented level 3, nuclear level 5.
 *
 * Part 2 holds the stage: with a model enabling the law, an item whose count agrees with the law
 * takes the law's heights (recorded in its rule), and an item whose count does not keeps the
 * trees'. The model is laid out by hand (t_clm_blob.h). Every number is synthetic.
 */
#include "test.h"
#include "t_feat_common.h"

#include "t_clm_blob.h"

#include "model/pitch.h"

static clarus_langdata L;

/* ---- part 1: plans by hand ------------------------------------------------------------------- */

static uint16_t sound_of(char c)
{
    switch (c) {
    case 'a': return FX_SN_A;
    case 'b': return FX_SN_B;
    case 'k': return FX_SN_K;
    case 's': return FX_SN_S;
    case 't': return FX_SN_T;
    case 'y': return FX_SN_Y;
    default:  return FX_SN_Q;
    }
}

/* A stretch of one or more phrases, from text such as "ta:-1 'ka.ba:3 | 'sa:5": words are
   separated by spaces and phrases by "|"; a word is its syllables joined by ".", a "'" before a
   syllable gives it primary stress, and ":N" is the word's accent level. Every phrase is of type
   `type`. Only what the law reads is filled in. */
static clarus_stretch *plan(clarus_arena *a, const char *text, int16_t type)
{
    clarus_stretch *s;
    char buf[256], *save = NULL;
    int p = -1;

    CHECK_EQ(clarus_stretch_new(a, &s), CLARUS_E_OK);
    snprintf(buf, sizeof buf, "| %s", text);
    for (char *tok = strtok_r(buf, " ", &save); tok != NULL; tok = strtok_r(NULL, " ", &save)) {
        char *colon;
        int w;

        if (strcmp(tok, "|") == 0) {
            p = clarus_stretch_add_phrase(s);
            CHECK(p >= 0);
            s->phrase[p].word0 = (uint16_t)s->nword;
            s->phrase[p].type = type;
            continue;
        }
        colon = strchr(tok, ':');
        CHECK(colon != NULL && p >= 0);
        *colon = 0;
        w = clarus_stretch_add_word(s);
        CHECK(w >= 0);
        s->word[w].phrase = (uint16_t)p;
        s->word[w].accent = (int16_t)atoi(colon + 1);
        s->word[w].syl0 = (uint16_t)s->nsyl;
        s->phrase[p].nword++;
        for (char *q = tok; *q; ) {
            int y = clarus_stretch_add_syl(s);

            CHECK(y >= 0);
            s->syl[y].word = (uint16_t)w;
            s->syl[y].seg0 = (uint16_t)s->nseg;
            if (*q == '\'') {
                s->syl[y].stress = 1;
                q++;
            }
            for (; *q && *q != '.'; q++) {
                int g = clarus_stretch_add_seg(s);

                CHECK(g >= 0);
                s->seg[g].kind = CLARUS_SEG_PHONE;
                s->seg[g].sound = sound_of(*q);
                s->seg[g].syl = (uint16_t)y;
                s->seg[g].word = (uint16_t)w;
                s->seg[g].phrase = (uint16_t)p;
                s->syl[y].nseg++;
            }
            if (*q == '.')
                q++;
            s->word[w].nsyl++;
        }
    }
    return s;
}

/* The law's targets for syllable y as text: "kind kind ...", "silent", or "-" for none. */
static const char *law_text(const clarus_stretch *s, uint32_t y)
{
    static char out[256];
    clarus_pitch_law_target t[16];
    int n = clarus_pitch_law_targets(&L, s, y, t, 16);

    if (n == CLARUS_PITCH_LAW_SILENT)
        return "silent";
    CHECK(n >= 0 && n <= 16);
    out[0] = 0;
    for (int i = 0; i < n; i++)
        snprintf(out + strlen(out), sizeof out - strlen(out), "%s%s", i ? " " : "",
                 clarus_pitch_law_kind_name(t[i].kind));
    return n ? out : "-";
}

/* The attributes of the target of `kind` that syllable y places, as text "a0 a1 a2 a3 a4". */
static const char *attr_text(const clarus_stretch *s, uint32_t y, int kind)
{
    static char out[64];
    clarus_pitch_law_target t[16];
    int n = clarus_pitch_law_targets(&L, s, y, t, 16);

    for (int i = 0; i < n && i < 16; i++)
        if (t[i].kind == kind) {
            snprintf(out, sizeof out, "%d %d %d %d %d", t[i].attr[0], t[i].attr[1], t[i].attr[2],
                     t[i].attr[3], t[i].attr[4]);
            return out;
        }
    return "none";
}

#define LAW(s, y, want) CHECK_STR(law_text(s, y), want)

static void part1(void)
{
    /* One pair for every case below: clang at -O0 gives each block its own, past the frame budget. */
    clarus_pitch_law_target t[16], o[16];
    clarus_arena *a;
    clarus_stretch *s;

    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 24), 0);

    /* The openings, both there: an unaccented one-syllable start before an accented word that
       begins with a voiceless consonant. The accent's low and its high on the stressed syllable,
       its high and the low after it on the next one; the accent ends on an unstressed syllable
       and the word after it is not accented, so a fall-back on that word's first syllable. The
       main accent's stressed syllable and what follows are the trees'. */
    s = plan(a, "ta:-1 'ka.ba:3 ba.'ta:0 sa.'ka:5", 0);
    LAW(s, 0, "i0 i1 i1c");
    LAW(s, 1, "l hsame pls");
    LAW(s, 2, "hnext pl plw plx");
    LAW(s, 3, "fb plx2");
    LAW(s, 4, "-");
    LAW(s, 5, "-");
    LAW(s, 6, "end");
    /* the accent is the phrase's first, two words are still to come (one of them at level 0),
       no clash, the first phrase of its stretch, type 0; the high has the third and fourth
       exchanged */
    CHECK_STR(attr_text(s, 1, CLARUS_LAW_L), "0 2 0 4 0");
    CHECK_STR(attr_text(s, 1, CLARUS_LAW_HSAME), "0 3 2 1 0");
    /* the openings: first phrase, type 0, not the only accent, a start of one syllable, a
       voiceless consonant */
    CHECK_STR(attr_text(s, 0, CLARUS_LAW_I0), "1 0 0 1 4");
    CHECK_STR(attr_text(s, 0, CLARUS_LAW_I1), "1 1 4 0 0");       /* the same, start and sound first */

    /* Second opening conditions: absent before a glide after a one-syllable start; absent when the
       start's first word is stressed after its first syllable; present after a two-syllable start
       regardless of following initial sound. */
    s = plan(a, "ta:-1 'ya.ka:3 'sa:5", 0);
    LAW(s, 0, "i0 i1");
    s = plan(a, "ta.'ka:-1 'ba.ka:3 'sa:5", 0);
    LAW(s, 0, "i0 i1");
    s = plan(a, "ta:-1 ka:-1 'ya.ka:3 'sa:5", 0);
    LAW(s, 0, "i0 i1 i1c");

    /* The early low: the first word is accented with two syllables before its stress; the copy
       of the low, since the word has a syllable before the stressed one. The phrase opens with
       its first accented word before that word's stress, so the opening on an accented first
       word (PITCH-4) is placed there too. */
    s = plan(a, "ta.ka.'sa.ba:3 'ka:5", 0);
    LAW(s, 0, "i0w early");
    LAW(s, 1, "-");
    LAW(s, 2, "lc l hsame pls");
    LAW(s, 3, "hnext pl plw plx");

    /* A clash and one word to come: the second accent's stressed syllable follows the first's.
       The first ends on its stressed syllable: its high is written there, with no low after it,
       and an open syllable has no fall-back. */
    s = plan(a, "'ka:3 'ta.ba:3 'sa:5", 0);
    LAW(s, 0, "l hsame hnext");
    LAW(s, 1, "l hsame pls");
    CHECK_STR(attr_text(s, 0, CLARUS_LAW_L), "0 2 0 4 0");
    CHECK_STR(attr_text(s, 1, CLARUS_LAW_L), "1 1 1 0 1");

    /* A word that ends on a stressed syllable with a final consonant: a fall-back there, unless
       the next word begins with a vowel. */
    s = plan(a, "'kas:3 ta.'ba:5", 0);
    LAW(s, 0, "l hsame hnext pls plw fb");
    s = plan(a, "'kas:3 a.'ba:5", 0);
    LAW(s, 0, "l hsame hnext pls plw");

    /* No fall-back on the next word when that word is the next accented one and is stressed on
       its first syllable; one when it is stressed later. */
    s = plan(a, "'ka.ta:3 'ba.sa:3 'sa:5", 0);
    LAW(s, 2, "l hsame pls");
    s = plan(a, "'ka.ta:3 ba.'sa:3 'sa:5", 0);
    LAW(s, 2, "fb plx2");

    /* Stressed three syllables from the end: the high is written by the second syllable after
       the stressed one; the low after the high stays on the first. */
    s = plan(a, "'ka.ta.ba:3 'sa:5", 0);
    LAW(s, 0, "l hsame pls");
    LAW(s, 1, "pl plw plx");
    LAW(s, 2, "hnext plx2");

    /* A new phrase starts the scheme again: in the second phrase the accent is first again, and
       the phrase is not its stretch's first. */
    s = plan(a, "'ka.ta:3 'sa:5 | ta:-1 'ka.ba:3 'sa:5", 0);
    LAW(s, 3, "i0 i1 i1c");
    CHECK_STR(attr_text(s, 4, CLARUS_LAW_L), "0 1 0 4 0");
    CHECK_STR(attr_text(s, 3, CLARUS_LAW_I0), "0 0 0 1 4");

    /* The place in the series: the accents after the first take four places, and from the sixth
       on alternate between the third and fourth. Nine accents, each one syllable apart. */
    s = plan(a, "'ka:3 ta:-1 'ka:3 ta:-1 'ka:3 ta:-1 'ka:3 ta:-1 'ka:3 ta:-1 'ka:3 ta:-1 'ka:3 ta:-1 "
                "'ka:3 ta:-1 'ka:3 ta:-1 'sa:5", 0);
    {
        static const char *const want[] = { "0", "1", "2", "3", "4", "3", "4", "3", "4" };

        for (int j = 0; j < 9; j++)
            CHECK(strncmp(attr_text(s, (uint32_t)(2 * j), CLARUS_LAW_L), want[j], 1) == 0);
        /* one unstressed syllable between: W = 1 */
        CHECK_STR(attr_text(s, 2, CLARUS_LAW_L), "1 2 0 1 1");
    }

    /* What stands between: two unstressed syllables, the earlier accent ending on its stressed
       one (V = W = 2: 3); the same with one stressed syllable between (W = 2 counts it twice); and
       an earlier accent with a syllable after its stressed one (V = W - 1 = 1: 2). */
    s = plan(a, "'ka:3 ta:-1 ta:-1 'ka:3 'sa:5", 0);
    CHECK_STR(attr_text(s, 3, CLARUS_LAW_L), "1 1 0 3 1");
    s = plan(a, "'ka:3 'ta:-1 'ka:3 'sa:5", 0);
    CHECK_STR(attr_text(s, 2, CLARUS_LAW_L), "1 1 1 3 1");
    s = plan(a, "'ka.ta:3 ta:-1 'ka:3 'sa:5", 0);
    CHECK_STR(attr_text(s, 3, CLARUS_LAW_L), "1 1 0 2 1");

    /* The low that may be missing: a later accent that begins with its stressed vowel straight
       after the accent before it. */
    {
        s = plan(a, "'kas:3 'a.ta:3 'sa:5", 0);
        CHECK_EQ(clarus_pitch_law_targets(&L, s, 1, t, 16), 3);           /* l? hsame pls? */
        CHECK(t[0].kind == CLARUS_LAW_L && t[0].optional);
        s = plan(a, "'kas:3 ta:-1 'a.ta:3 'sa:5", 0);
        CHECK_EQ(clarus_pitch_law_targets(&L, s, 2, t, 16), 3);
        CHECK(t[0].kind == CLARUS_LAW_L && !t[0].optional);
    }

    /* The end: the main accent's stressed syllable, the one after it, a later one and the last
       (slots 0, 1, 2, 3), with the phrase's codes and the main word's shape: no syllable before
       its stress, one sound before its vowel, an accent before it, no word after it. */
    s = plan(a, "'ka:3 'sa.ta.ba.ka:5", 0);
    LAW(s, 1, "end");
    CHECK_STR(attr_text(s, 1, CLARUS_LAW_END), "0 0 0 0 0");
    CHECK_STR(attr_text(s, 2, CLARUS_LAW_END), "1 0 0 0 0");
    CHECK_STR(attr_text(s, 3, CLARUS_LAW_END), "2 0 0 0 0");
    CHECK_STR(attr_text(s, 4, CLARUS_LAW_END), "3 0 0 0 0");
    {
        CHECK_EQ(clarus_pitch_law_targets(&L, s, 1, t, 16), 1);
        CHECK_EQ(t[0].attr[7], 3);              /* three syllables after the main stress */
        CHECK_EQ(t[0].attr[8], 0);              /* none before it in its word */
        CHECK_EQ(t[0].attr[9], 1);              /* one sound before its vowel */
        CHECK_EQ(t[0].attr[10], 2);             /* an accent before the main one */
        CHECK_EQ(t[0].attr[11], 0);             /* no word after it */
        CHECK_EQ(t[0].attr[12], -1);            /* no phrase after */
    }

    /* Lining up with a count (clarus_pitch_law_align): the low that may be missing is kept for a
       count of all the targets and dropped for one fewer; any other count says nothing. The end
       becomes as many targets as the count, each with the count and its rank. */
    {
        uint32_t all = (1u << CLARUS_LAW_KINDS) - 1, some = 1u << CLARUS_LAW_L | 1u << CLARUS_LAW_HSAME;

        s = plan(a, "'kas:3 'a.ta:3 'sa:5", 0);
        CHECK_EQ(clarus_pitch_law_targets(&L, s, 1, t, 16), 3);    /* l? hsame pls? */
        CHECK_EQ(clarus_pitch_law_align(t, 3, some, 2, o, 16), 2);
        CHECK_EQ(clarus_pitch_law_align(t, 3, some, 1, o, 16), 1);
        CHECK_EQ(o[0].kind, CLARUS_LAW_HSAME);
        CHECK_EQ(clarus_pitch_law_align(t, 3, some, 3, o, 16), CLARUS_PITCH_LAW_SILENT);
        CHECK_EQ(clarus_pitch_law_align(t, 3, some, -1, o, 16), CLARUS_PITCH_LAW_SILENT);
        /* An uncertain count must leave the candidates intact for a retry.
           Dropping the optional low then moves the high down into its slot. */
        memcpy(o, t, 3 * sizeof *t);
        CHECK_EQ(clarus_pitch_law_align(t, 3, some, -1, t, 16), CLARUS_PITCH_LAW_SILENT);
        CHECK(memcmp(o, t, 3 * sizeof *t) == 0);
        CHECK_EQ(clarus_pitch_law_align(t, 3, some, 1, t, 16), 1);
        CHECK_EQ(t[0].kind, CLARUS_LAW_HSAME);
        CHECK(memcmp(t[0].attr, o[1].attr, sizeof t[0].attr) == 0);
        /* With no optional targets, capacity alone can prevent alignment.
           Even a failure after filtering out the first candidate is atomic. */
        o[2].optional = false;
        memcpy(t, o, 3 * sizeof *o);
        uint32_t high_post = (1u << CLARUS_LAW_HSAME) | (1u << CLARUS_LAW_PLS);
        CHECK_EQ(clarus_pitch_law_align(t, 3, high_post, -1, t, 1), CLARUS_PITCH_LAW_SILENT);
        CHECK(memcmp(o, t, 3 * sizeof *t) == 0);
        CHECK_EQ(clarus_pitch_law_align(t, 3, high_post, -1, t, 2), 2);
        CHECK_EQ(t[0].kind, CLARUS_LAW_HSAME);
        CHECK_EQ(t[1].kind, CLARUS_LAW_PLS);
        s = plan(a, "'ka:3 'sa.ta:5", 0);
        CHECK_EQ(clarus_pitch_law_targets(&L, s, 1, t, 16), 1);
        CHECK_EQ(clarus_pitch_law_align(t, 1, all, 3, o, 16), 3);
        CHECK(o[2].kind == CLARUS_LAW_END && o[2].attr[CLARUS_LAW_END_COUNT] == 3 && o[2].attr[CLARUS_LAW_END_RANK] == 2);
        CHECK_EQ(clarus_pitch_law_align(t, 1, all, -1, o, 16), CLARUS_PITCH_LAW_SILENT);
        /* a language whose law has no end says nothing of an end syllable, whatever the count
           (it does not say "no target") */
        CHECK_EQ(clarus_pitch_law_align(t, 1, all & ~(1u << CLARUS_LAW_END), 0, o, 16), CLARUS_PITCH_LAW_SILENT);
        CHECK_EQ(clarus_pitch_law_align(t, 1, all & ~(1u << CLARUS_LAW_END), -1, o, 16), CLARUS_PITCH_LAW_SILENT);
        CHECK_EQ(clarus_pitch_law_align(t, 1, all, 3, t, 16), 3);
        for (int r = 0; r < 3; r++) {
            CHECK_EQ(t[r].kind, CLARUS_LAW_END);
            CHECK_EQ(t[r].attr[CLARUS_LAW_END_RANK], r);
            CHECK_EQ(t[r].attr[CLARUS_LAW_END_COUNT], 3);
            CHECK_EQ(t[r].tattr[0], r);
            CHECK_EQ(t[r].tattr[1], 3);
            CHECK(memcmp(t[r].attr, o[r].attr, sizeof t[r].attr) == 0);
            CHECK(memcmp(t[r].tattr, o[r].tattr, sizeof t[r].tattr) == 0);
        }
    }

    /* How our word class reads as a verb, by place (the fifth attribute of a high): not a verb
       (0); a verb that is the stretch's first word (1); the first word of a later phrase (2);
       after a closed-class word (3); after another word (4). */
    s = plan(a, "'ka:3 ta:-1 'ka:3 'ba:3 'sa:5 | 'ka:3 'sa:5", 0);
    s->word[0].wclass = CLARUS_WC_VERB;
    s->word[1].wclass = CLARUS_WC_FUNCTION;
    s->word[2].wclass = CLARUS_WC_VERB;
    s->word[3].wclass = CLARUS_WC_VERB;
    s->word[5].wclass = CLARUS_WC_VERB;
    CHECK_STR(attr_text(s, 0, CLARUS_LAW_HSAME), "0 3 2 1 1");
    CHECK_STR(attr_text(s, 2, CLARUS_LAW_HSAME), "1 3 2 1 3");
    CHECK_STR(attr_text(s, 3, CLARUS_LAW_HSAME), "2 3 1 1 4");
    CHECK_STR(attr_text(s, 5, CLARUS_LAW_HSAME), "0 3 1 0 2");
    s->word[2].wclass = CLARUS_WC_CONTENT;
    CHECK_STR(attr_text(s, 2, CLARUS_LAW_HSAME), "1 3 2 1 0");

    /* Where the law says nothing: an accented word with two primary stresses; no word at the
       nuclear level. */
    s = plan(a, "'ka.'ta:3 'sa:5", 0);
    LAW(s, 0, "silent");
    s = plan(a, "'ka.ta:3 'sa:3", 0);
    LAW(s, 0, "silent");

    clarus_arena_destroy(a);
}

/* ---- part 1b: accent law time spans (pitch.h) ------------------------------------------------- */

/* Times every segment of s: segment g starts at start[g] with lead lead[g], first piece fold[g]
   (0: one piece) and length dur[g]. */
static void time_plan(clarus_stretch *s, const int32_t *start, const int32_t *lead, const int32_t *fold,
                      const int32_t *dur)
{
    for (uint32_t g = 0; g < s->nseg; g++) {
        s->seg[g].start = start[g];
        s->seg[g].lead = lead[g];
        s->seg[g].fold = fold[g];
        s->seg[g].dur = dur[g];
        s->seg[g].timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET;
    }
}

static void part1b(void)
{
    clarus_arena *a;
    clarus_stretch *s;
    clarus_pitch_law_target t[16];
    int32_t sp[CLARUS_LAW_SPANS][2];
    /* k a . t a . s a, the second a's lead in two pieces */
    static const int32_t start[] = { 0, 30, 110, 150, 210, 240 };
    static const int32_t lead[]  = { 10, 20, 10, 20, 12, 18 };
    static const int32_t fold[]  = { 0, 0, 0, 8, 0, 0 };
    static const int32_t dur[]   = { 30, 80, 40, 60, 30, 70 };

    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 24), 0);
    s = plan(a, "'ka.ta:3 'sa:5", 0);
    time_plan(s, start, lead, fold, dur);
    CHECK_EQ(clarus_pitch_law_targets(&L, s, 0, t, 16), 3);              /* l hsame pls */
    CHECK_EQ(t[0].kind, CLARUS_LAW_L);
    CHECK_EQ(t[0].at_syl, 0);
    CHECK_EQ(clarus_pitch_law_spans(&L, s, &t[0], sp), CLARUS_E_OK);
    /* the vowel span of syllable 0: from the vowel's segment's start (the sound before is a
       consonant, the lead one piece) to the start of the next sound's own span */
    CHECK(sp[0][0] == 30 && sp[0][1] == 120);
    CHECK(sp[1][0] == 10 && sp[1][1] == 30);                            /* k's own span */
    CHECK(sp[2][0] == 0 && sp[2][1] == 30);                             /* k's whole segment */
    CHECK(sp[6][0] == 30 && sp[6][1] == 110);                           /* the vowel's segment */
    CHECK(sp[4][0] == -1);                                              /* an open syllable */
    /* The two retired spans are always -1; menu entries check S's first consonant (member 0), the
       Castilian span rule (17), and the Latin American rule (32), all finding k */
    CHECK(sp[CLARUS_LAW_SPAN_RETIRED][0] == -1 && sp[CLARUS_LAW_SPAN_RETIRED + 1][0] == -1);
    CHECK(sp[CLARUS_LAW_SPAN_MENU][0] == 10 && sp[CLARUS_LAW_SPAN_MENU][1] == 30);
    CHECK(sp[CLARUS_LAW_SPAN_MENU + 17][0] == 10 && sp[CLARUS_LAW_SPAN_MENU + 17][1] == 30);
    CHECK(sp[CLARUS_LAW_SPAN_MENU + 32][0] == 10 && sp[CLARUS_LAW_SPAN_MENU + 32][1] == 30);
    /* German nucleus start: after a voiceless stop that opens the syllable the vowel's lead is
       excluded (k: 30 + 20; t: 150 + 20, even if that lead is folded); after another sound the
       nucleus starts at the vowel segment (s: 240). Then the same vowel with its lead folded (the
       first piece, 6, is excluded) and with an h onset (the whole lead, 18). English starts alike. */
    CHECK_EQ(sp[CLARUS_LAW_SPAN_NUC_DE + 0][0], 50);
    CHECK_EQ(sp[CLARUS_LAW_SPAN_NUC_DE + 2][0], 170);
    CHECK_EQ(sp[CLARUS_LAW_SPAN_NUC_DE + 3][0], 240);
    CHECK_EQ(sp[CLARUS_LAW_SPAN_NUC_EN + 3][0], 240);
    {
        clarus_seg keep = s->seg[5];

        s->seg[5].fold = 6;
        CHECK_EQ(clarus_pitch_law_spans(&L, s, &t[0], sp), CLARUS_E_OK);
        CHECK_EQ(sp[CLARUS_LAW_SPAN_NUC_DE + 3][0], 246);
        s->seg[5].fold = 0;
        s->seg[5].onset = CLARUS_ONSET_H;
        CHECK_EQ(clarus_pitch_law_spans(&L, s, &t[0], sp), CLARUS_E_OK);
        CHECK_EQ(sp[CLARUS_LAW_SPAN_NUC_DE + 3][0], 258);
        s->seg[5] = keep;
        CHECK_EQ(clarus_pitch_law_spans(&L, s, &t[0], sp), CLARUS_E_OK);
    }
    /* the anchors: 0 S, 1 the syllable before (none: S is the phrase's first), 2 S + 1, 3 S + 2 */
    CHECK(sp[CLARUS_LAW_SPANS_PER][0] == -1);
    /* S + 1: its vowel's lead is in two pieces, so its vowel span starts at the division, and
       ends at the start of the next sound's own span */
    CHECK(sp[2 * CLARUS_LAW_SPANS_PER][0] == 158 && sp[2 * CLARUS_LAW_SPANS_PER][1] == 222);
    CHECK(sp[2 * CLARUS_LAW_SPANS_PER + 3][0] == 110 && sp[2 * CLARUS_LAW_SPANS_PER + 3][1] == 120);  /* t's lead */
    /* S + 2 is the main accent's syllable, still in the phrase */
    CHECK(sp[3 * CLARUS_LAW_SPANS_PER][0] == 240);
    /* the segment after the syllable as the engine has it then: its lead is settled but its
       start is not written yet; it starts where the segment before it ends */
    s->seg[2].start = 0;
    s->seg[2].timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL;
    CHECK_EQ(clarus_pitch_law_spans(&L, s, &t[0], sp), CLARUS_E_OK);
    CHECK(sp[0][0] == 30 && sp[0][1] == 120);                           /* S's vowel span ends at 120 */
    CHECK(sp[2 * CLARUS_LAW_SPANS_PER + 3][0] == 110 && sp[2 * CLARUS_LAW_SPANS_PER + 3][1] == 120);
    s->seg[2].start = 110;
    s->seg[2].timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET;
    /* a segment not yet timed gives no span */
    s->seg[3].timed = 0;
    CHECK_EQ(clarus_pitch_law_spans(&L, s, &t[0], sp), CLARUS_E_OK);
    CHECK(sp[2 * CLARUS_LAW_SPANS_PER][0] == -1);
    clarus_arena_destroy(a);
}

/* ---- part 1c: the menu of spans (pitch.h, CLARUS_LAW_SPAN_MENU) --------------------------------- */

/* Every segment lasts 100 ms with a lead of 10, so a sound's own span is [100 g + 10, 100 g + 100]
   and the span a menu member gives names its segment g (-1: none). */
static void even_times(clarus_stretch *s)
{
    for (uint32_t g = 0; g < s->nseg; g++) {
        s->seg[g].start = (int32_t)(100 * g);
        s->seg[g].lead = 10;
        s->seg[g].fold = 0;
        s->seg[g].dur = 100;
        s->seg[g].timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET;
    }
}

static int menu_seg(int32_t sp[CLARUS_LAW_SPANS][2], int m)
{
    const int32_t *v = sp[CLARUS_LAW_SPAN_MENU + m];

    return v[0] < 0 ? -1 : (v[0] - 10) / 100;
}

/* The spans of the first law target of syllable y (that syllable's accent's low). */
static void spans_of(clarus_stretch *s, uint32_t y, int32_t sp[CLARUS_LAW_SPANS][2])
{
    clarus_pitch_law_target t[16];

    CHECK(clarus_pitch_law_targets(&L, s, y, t, 16) >= 1);
    CHECK_EQ(clarus_pitch_law_spans(&L, s, &t[0], sp), CLARUS_E_OK);
}

/* A member is m = 10 window + r (pitch.h): r 0 and 1 pass over nothing and take the first or
   the last sound; r = 2 + 4 k + 2 p + f passes over liquids and glides (k 0) or nasals as well
   (k 1), takes the first (p 0) or the last (p 1), and when everything is passed over takes the
   scan's last sound (f 0) or S's first (f 1). Each check below tells one setting apart from
   its neighbour, so that a change to any one window, rule or member is seen (the integrator's
   third report: before this, none was). */
static void part1c(void)
{
    clarus_arena *a;
    clarus_stretch *s;
    int32_t sp[CLARUS_LAW_SPANS][2];
    const clarus_pk_sound *keep = L.inv.sound;
    clarus_pk_sound mine[16];

    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 24), 0);
    CHECK(L.inv.nsound <= 16);
    memcpy(mine, L.inv.sound, L.inv.nsound * sizeof mine[0]);
    mine[FX_SN_Q].klass = CLARUS_CL_NASAL;                 /* q stands for a nasal here */
    L.inv.sound = mine;

    /* t0 a1 q2 | k3 y4 a5 | q6 y7 a8 | s9 a10 */
    s = plan(a, "taq:-1 'kya:3 'qya:3 'sa:5", 0);
    even_times(s);
    spans_of(s, 1, sp);                                 /* S = kya: S holds k y, the phrase q k y */
    CHECK_EQ(menu_seg(sp, 0), 3);                       /* S, nothing passed over, first: k */
    CHECK_EQ(menu_seg(sp, 1), 4);                       /* the same, last: y */
    CHECK_EQ(menu_seg(sp, 4), 3);                       /* liquids and glides passed, last: k */
    CHECK_EQ(menu_seg(sp, 20), 2);                      /* the phrase, first: q */
    CHECK_EQ(menu_seg(sp, 21), 4);                      /* the phrase, last: y */
    CHECK_EQ(menu_seg(sp, 22), 2);                      /* liquids and glides passed, first: q */
    CHECK_EQ(menu_seg(sp, 26), 3);                      /* nasals passed as well, first: k */
    CHECK_EQ(menu_seg(sp, 30), 2);                      /* two sounds before the vowel: the phrase */
    spans_of(s, 2, sp);                                 /* S = qya: q and y may both be passed over */
    CHECK_EQ(menu_seg(sp, 6), 7);                       /* all passed, first, f 0: the scan's last, y */
    CHECK_EQ(menu_seg(sp, 7), 6);                       /* all passed, first, f 1: S's first, q */
    CHECK_EQ(menu_seg(sp, 8), 6);                       /* all passed, last, f 0: the scan's last, q */
    CHECK_EQ(menu_seg(sp, 2), 6);                       /* liquids and glides only: q is kept */

    /* t0 a1 | a2 b3 | k4 y5 a6 | s7 a8: S's word reaches back past S */
    s = plan(a, "ta:-1 ab.'kya:3 'sa:5", 0);
    even_times(s);
    spans_of(s, 2, sp);
    CHECK_EQ(menu_seg(sp, 0), 4);                       /* S: k */
    CHECK_EQ(menu_seg(sp, 10), 3);                      /* S's word, from after its a: b */

    /* t0 a1 s2 | a3 | s4 a5: S begins with its vowel */
    s = plan(a, "tas:-1 'a:3 'sa:5", 0);
    even_times(s);
    spans_of(s, 1, sp);
    CHECK_EQ(menu_seg(sp, 0), 2);                       /* S's window is empty: the sound before, s */
    CHECK_EQ(menu_seg(sp, 10), -1);                     /* S's word's window is empty: none */
    CHECK_EQ(menu_seg(sp, 20), 2);                      /* the phrase: s */
    CHECK_EQ(menu_seg(sp, 30), -1);                     /* fewer than two sounds: S's window, empty */

    /* t0 a1 s2 | k3 a4 | s5 a6: one sound before S's vowel */
    s = plan(a, "tas:-1 'ka:3 'sa:5", 0);
    even_times(s);
    spans_of(s, 1, sp);
    CHECK_EQ(menu_seg(sp, 20), 2);                      /* the phrase, first: s */
    CHECK_EQ(menu_seg(sp, 30), 3);                      /* one sound only: S's window, k */

    /* English nucleus end: k0 a1 y2 | a3 | s4 a5. The nucleus of ka-y runs over the glide; the
       next sound is a vowel. With that vowel's lead in one piece the nucleus ends at the vowel's
       segment (300); with it in two pieces, at the division (300 + 4). */
    s = plan(a, "'kay.a:3 'sa:5", 0);
    even_times(s);
    spans_of(s, 0, sp);
    CHECK_EQ(sp[CLARUS_LAW_SPAN_NUC_EN + 0][1], 300);
    s->seg[3].fold = 4;
    spans_of(s, 0, sp);
    CHECK_EQ(sp[CLARUS_LAW_SPAN_NUC_EN + 0][1], 304);

    /* Nasal vowel span end adjustment: a is a nasalised vowel and q (nasal) follows it.
       k0 a1 q2 | t3 a4 | s5 a6. */
    {
        clarus_pitch_law_target lt[16];

        mine[FX_SN_A].feat |= CLARUS_FT_NASALISED;
        s = plan(a, "'kaq.ta:3 'sa:5", 0);
        even_times(s);
        spans_of(s, 0, sp);
        CHECK_EQ(sp[0][1], 210);                                /* 705's: not over the nasal */
        CHECK_EQ(sp[CLARUS_LAW_SPAN_VS + 0][1], 210);              /* over neither */
        CHECK_EQ(sp[CLARUS_LAW_SPAN_VS + 1][1], 310);              /* over the nasal: to t's own span */
        CHECK(sp[CLARUS_LAW_SPAN_LASTSEG][0] == 610 && sp[CLARUS_LAW_SPAN_LASTSEG][1] == 700);  /* a6, a vowel */
        CHECK(sp[5 * CLARUS_LAW_SPANS_PER + 4][0] == -1);          /* the last anchor's last consonant: none */
        CHECK(clarus_pitch_law_targets(&L, s, 0, lt, 16) >= 1);
        CHECK_EQ(lt[0].tattr[29], 0);                           /* ta follows, unstressed */
        CHECK_EQ(lt[0].tattr[30], 0);                           /* S is its word's first */
        CHECK_EQ(lt[0].tattr[31], 0);                           /* a nasal after a nasalised vowel */
        mine[FX_SN_A].feat &= ~CLARUS_FT_NASALISED;
        CHECK(clarus_pitch_law_targets(&L, s, 0, lt, 16) >= 1);
        CHECK_EQ(lt[0].tattr[31], 1);                           /* after an oral vowel it closes S */
        spans_of(s, 0, sp);
        CHECK_EQ(sp[CLARUS_LAW_SPAN_VS + 1][1], 210);              /* and the span does not run over it */
        mine[FX_SN_A].feat |= CLARUS_FT_NASALISED;

        /* k0 a1 y2 | t3 a4 | s5 a6: a glide after the vowel */
        s = plan(a, "'kay.ta:3 'sa:5", 0);
        even_times(s);
        spans_of(s, 0, sp);
        CHECK_EQ(sp[0][1], 310);                                /* 705's: over the glide */
        CHECK_EQ(sp[CLARUS_LAW_SPAN_VS + 0][1], 210);              /* over neither */
        CHECK_EQ(sp[CLARUS_LAW_SPAN_VS + 1][1], 210);              /* the nasal setting alone: not */
        CHECK_EQ(sp[CLARUS_LAW_SPAN_VS + 2][1], 310);              /* over both */

        /* the next syllable is an accented word's stressed one */
        s = plan(a, "'ka:3 'sa:3 'ta:5", 0);
        CHECK(clarus_pitch_law_targets(&L, s, 0, lt, 16) >= 1);
        CHECK_EQ(lt[0].tattr[29], 1);
        /* the syllable before S, of S's word, holds the opening */
        s = plan(a, "ta.'ka:3 'sa:5", 0);
        CHECK(clarus_pitch_law_targets(&L, s, 1, lt, 16) >= 1);
        CHECK_EQ(lt[0].tattr[30], 1);
        mine[FX_SN_A].feat &= ~CLARUS_FT_NASALISED;
    }

    L.inv.sound = keep;
    clarus_arena_destroy(a);
}

/* ---- part 2: the stage ----------------------------------------------------------------------- */

static clarus_stretch *S;

/* The fixture's timed stretch, with its third syllable given primary stress: its second phrase
   is then an unaccented one-syllable start (syllable 2), an accented word stressed on its first
   syllable, a vowel, which ends on it (syllable 3), and the main accent (syllable 4). */
static void rebuild(void)
{
    static clarus_arena *a;

    if (a != NULL)
        clarus_arena_destroy(a);
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &S, CLARUS_CHK_TIMED), 0);
    S->syl[3].stress = 1;
}

static int const_tree(tb *b, const char *name, int v)
{
    return tb_out(b, name, CLM_O_TREE_INT, CLARUS_FS_PITCH, CLM_U_INT, tb_node(b, CLM_N_LEAF, 0, v, 0), 1, 1);
}

/* A law table of one row: any attributes give height h. */
static void law_table(tb *b, const char *name, int h)
{
    int16_t rec[1 + CLARUS_LAW_ATTRS + 1];
    uint32_t id;

    rec[0] = CLARUS_LAW_ATTRS;
    for (int k = 0; k < CLARUS_LAW_ATTRS; k++)
        rec[1 + k] = CLARUS_LAW_ANY;
    rec[1 + CLARUS_LAW_ATTRS] = (int16_t)h;
    id = tb_rec(b, rec, 1 + CLARUS_LAW_ATTRS + 1);
    tb_out(b, name, CLM_O_TREE_REC, CLARUS_FS_PITCH, CLM_U_INT, tb_node(b, CLM_N_LEAF, 0, (int32_t)id, 0), 1, 1);
}

/* A model in which items of roles f and o write `count` targets at 10, 30, ... ms into their
   first segment, the trees giving heights 11, 12, ...; with kinds != 0 the law has those kinds,
   decides the count where `by_law`, and its tables give 40 + 10 k to table k. */
static uint32_t own_kinds;          /* law.own of the next model */
static int i0_height = 40;          /* law-i0's one row: a height, or CLARUS_LAW_TREES */
static int l_v1 = -1;               /* >= 0: law-l in the first layout, one row keyed on its
                                       first attribute being l_v1 */
static int time_l = -1;             /* >= 0: a time table for the low, one row with this share */
static int time_span;
static bool linked_heights;

static uint8_t *model(int count, uint32_t kinds, int by_law, size_t *size)
{
    static const char *const roles[] = { "f", "o" };
    static const char *const tables[] = { "law-i0", "law-i1", "law-l", "law-h" };
    tb b;
    char name[32];
    int next = clarus_feat_index(CLARUS_FS_PITCH, "h_next");

    memset(&b, 0, sizeof b);
    if (linked_heights) {
        clarus_clm_feat f;
        CHECK(next >= 0);
        CHECK(clarus_feat_schema_at(NULL, CLARUS_FS_PITCH, next, &f));
        tb_use(&b, CLARUS_FS_PITCH, f.kind, f.domain, (uint32_t)next, "h_next");
        const_tree(&b, "h.next", 1);
    }
    for (int r = 0; r < 2; r++) {
        snprintf(name, sizeof name, "count-%s", roles[r]);
        const_tree(&b, name, count);
        for (int k = 0; k < 4; k++) {
            clarus_clm_tform tf = { CLARUS_AN_S, CLARUS_AN_S, 0, 1, 10 + 20 * k };
            int16_t rec[1];
            uint32_t id;

            snprintf(name, sizeof name, "h-%s%d", roles[r], k);
            if (linked_heights && k < r + 1) {
                /* The earlier rank needs exactly the next ranked answer.
                   Both an absent value and an accent override take entry 1. */
                uint32_t first = tb_node(&b, CLM_N_EQ, next, 12 + k, b.n[CLM_T_NODE] + 2);
                tb_node(&b, CLM_N_LEAF, 0, 11 + k, 0);
                tb_node(&b, CLM_N_LEAF, 0, 95, 1);
                tb_out(&b, name, CLM_O_TREE_INT, CLARUS_FS_PITCH, CLM_U_INT, first, 3, 2);
            } else {
                const_tree(&b, name, 11 + k);
            }
            rec[0] = (int16_t)tb_shape(&b, &tf, 1);
            id = tb_rec(&b, rec, 1);
            snprintf(name, sizeof name, "t-%s%d", roles[r], k);
            tb_out(&b, name, CLM_O_TREE_REC, CLARUS_FS_PITCH, CLM_U_INT, tb_node(&b, CLM_N_LEAF, 0, (int32_t)id, 0), 1, 1);
        }
    }
    if (kinds) {
        const_tree(&b, "law.kinds", (int)kinds);
        const_tree(&b, "law.count", by_law);
        const_tree(&b, "law.own", (int)own_kinds);
        if (time_l >= 0) {                      /* time-l: [16, any x 16, span, share] */
            int16_t rec[1 + 16 + 2];
            uint32_t id;

            rec[0] = 16;                        /* a time table's own layout, not a height table's */
            for (int q = 0; q < 16; q++)
                rec[1 + q] = CLARUS_LAW_ANY;
            rec[1 + 16] = (int16_t)time_span;
            rec[2 + 16] = (int16_t)time_l;
            id = tb_rec(&b, rec, 1 + 16 + 2);
            tb_out(&b, "time-l", CLM_O_TREE_REC, CLARUS_FS_PITCH, CLM_U_INT,
                   tb_node(&b, CLM_N_LEAF, 0, (int32_t)id, 0), 1, 1);
        }
        for (int k = 0; k < 4; k++)
            if (k == 2 && l_v1 >= 0) {          /* [8, l_v1, any x 7, 65] */
                int16_t rec[1 + CLARUS_LAW_ATTRS_V1 + 1];
                uint32_t id;

                rec[0] = CLARUS_LAW_ATTRS_V1;
                rec[1] = (int16_t)l_v1;
                for (int q = 1; q < CLARUS_LAW_ATTRS_V1; q++)
                    rec[1 + q] = CLARUS_LAW_ANY;
                rec[1 + CLARUS_LAW_ATTRS_V1] = 65;
                id = tb_rec(&b, rec, 1 + CLARUS_LAW_ATTRS_V1 + 1);
                tb_out(&b, tables[k], CLM_O_TREE_REC, CLARUS_FS_PITCH, CLM_U_INT,
                       tb_node(&b, CLM_N_LEAF, 0, (int32_t)id, 0), 1, 1);
            } else {
                int height = k == 0 ? i0_height : 40 + 10 * k;
                if (linked_heights && k == 2)
                    height = CLARUS_LAW_TREES;
                law_table(&b, tables[k], height);
            }
    }
    return tb_finish(&b, size);
}

/* Runs syllables 2 and 3 (the second phrase's first two) with the model; the heights the points
   came from are told by their rule's entry and by their values, which are those of the frame at
   the heights given. Returns the number of points of the two items in n2, n3. */
static void run(int count, uint32_t kinds, int by_law, clarus_point *p2, int *n2, clarus_point *p3, int *n3)
{
    static uint8_t *kept;
    clarus_pitch_state st;
    size_t size = 0;

    rebuild();
    free(kept);
    kept = model(count, kinds, by_law, &size);
    CHECK_EQ(clarus_clm_open(&L.model[CLARUS_MODEL_PITCH], kept, size, clarus_feat_schema_at, NULL), CLARUS_E_OK);
    L.has_model[CLARUS_MODEL_PITCH] = true;
    CHECK_EQ(clarus_pitch_model_law_kinds(&L), kinds);
    clarus_pitch_begin(&st);
    st.next_syl = 2;
    *n2 = clarus_pitch_syllable(&L, S, 2, &st, p2, CLARUS_PITCH_MAX, NULL);
    *n3 = clarus_pitch_syllable(&L, S, 3, &st, p3, CLARUS_PITCH_MAX, NULL);
}

static void part2(void)
{
    const uint32_t kinds = 1u << CLARUS_LAW_I0 | 1u << CLARUS_LAW_I1 | 1u << CLARUS_LAW_L | 1u << CLARUS_LAW_HSAME |
                           1u << CLARUS_LAW_HNEXT;
    clarus_point p2[CLARUS_PITCH_MAX], p3[CLARUS_PITCH_MAX], q2[CLARUS_PITCH_MAX], q3[CLARUS_PITCH_MAX];
    int n2, n3, m2, m3;

    /* the law of syllables 2 and 3 in the stretch the stage runs on */
    LAW(S, 2, "i0 i1");
    LAW(S, 3, "l hsame hnext");

    /* No law in the model: the trees, entries 0. */
    run(2, 0, 0, q2, &m2, q3, &m3);
    CHECK_EQ(m2, 2);
    CHECK_EQ(m3, 2);
    CHECK_EQ(q2[0].rule & 0xFFFFu, 0u);

    /* The law; the trees' count is 2. Syllable 2 has two law targets: its heights are the law's
       (40 and 50, entries CLARUS_PITCH_ENTRY_LAW), and so its values differ from the trees'. Syllable
       3 has three (l hsame hnext): the counts disagree and the trees' heights stand. */
    run(2, kinds, 0, p2, &n2, p3, &n3);
    CHECK_EQ(n2, 2);
    CHECK_EQ(n3, 2);
    CHECK_EQ(p2[0].rule & 0xFFFFu, CLARUS_PITCH_ENTRY_LAW);
    CHECK_EQ(p2[1].rule & 0xFFFFu, CLARUS_PITCH_ENTRY_LAW);
    CHECK(p2[0].v > q2[0].v && p2[1].v > q2[1].v);
    CHECK_EQ(p2[0].t, q2[0].t);                         /* the times are the trees' */
    CHECK_EQ(p3[0].rule & 0xFFFFu, 0u);
    CHECK_EQ(p3[0].v, q3[0].v);
    CHECK_EQ(p3[1].v, q3[1].v);

    /* The law decides the count: syllable 3 writes three, at the law's heights 60, 70, 70. */
    run(2, kinds, 1, p2, &n2, p3, &n3);
    CHECK_EQ(n3, 3);
    for (int r = 0; r < n3 && r < 3; r++)
        CHECK_EQ(p3[r].rule & 0xFFFFu, CLARUS_PITCH_ENTRY_LAW);
    CHECK(p3[1].v == p3[2].v && p3[0].v < p3[1].v);     /* 60, then the high's table twice */

    /* law.own: the law's targets of syllable 3 are made on syllable 3 itself, so their values are
       the frame's at that syllable's n with the heights 60, 70 and 70. */
    {
        clarus_pitch_item it;
        static const int32_t h[3] = { 60, 70, 70 };

        own_kinds = 1u << CLARUS_LAW_L | 1u << CLARUS_LAW_HSAME | 1u << CLARUS_LAW_HNEXT;
        run(2, kinds, 1, p2, &n2, p3, &n3);
        own_kinds = 0;
        CHECK_EQ(clarus_pitch_model_law_own(&L), 0u + (1u << CLARUS_LAW_L | 1u << CLARUS_LAW_HSAME | 1u << CLARUS_LAW_HNEXT));
        CHECK_EQ(clarus_pitch_item_of(&L, S, 3, false, NULL, &it), CLARUS_E_OK);
        CHECK_EQ(n3, 3);
        for (int r = 0; r < n3 && r < 3; r++)
            CHECK_EQ(p3[r].v, clarus_pitch_value(&it.frame, it.n, h[r]));
    }

    /* A table in the first layout is read by the first layout's attributes: syllable 3's low is
       its phrase's first accent, which that layout gives as 1 (the second gives its place in the
       series, 0). A row for 1 answers it; a row for 0 does not, and the trees decide. */
    l_v1 = 1;
    run(2, kinds, 1, p2, &n2, p3, &n3);
    CHECK_EQ(clarus_pitch_law_layout(&L), CLARUS_LAW_ATTRS_V1);
    CHECK_EQ(p3[0].rule & 0xFFFFu, CLARUS_PITCH_ENTRY_LAW);
    l_v1 = 0;
    run(2, kinds, 1, p2, &n2, p3, &n3);
    CHECK_EQ(p3[0].rule & 0xFFFFu, 0u);
    l_v1 = -1;

    /* A time table for the low: its time is the share of syllable 3's vowel span, rounded down,
       in place of the tree's (10 ms into the segment), and the other targets keep the trees'. */
    {
        clarus_pitch_law_target lt[16];
        int32_t sp[CLARUS_LAW_SPANS][2];

        time_l = 99;
        run(2, kinds, 1, p2, &n2, p3, &n3);
        time_l = -1;
        CHECK_EQ(clarus_pitch_law_targets(&L, S, 3, lt, 16), 3);
        CHECK_EQ(clarus_pitch_law_spans(&L, S, &lt[0], sp), CLARUS_E_OK);
        CHECK(sp[0][0] >= 0);
        CHECK_EQ(p3[0].t, sp[0][0] + (sp[0][1] - sp[0][0]) * 99 / 100);
        CHECK(p3[0].t != q3[0].t);
        CHECK_EQ(p3[1].t, q3[1].t);

        /* Synthesis computes a single interval. For every possible index,
           including both retired ones, compare it with full inspection.
           A missing interval must leave the caller's timestamp untouched. */
        clarus_clm saved = L.model[CLARUS_MODEL_PITCH];
        time_l = 37;
        for (int i = 0; i < CLARUS_LAW_SPANS; i++) {
            size_t size;
            clarus_ms ms = -1;
            time_span = i;
            uint8_t *bytes = model(2, kinds, 1, &size);
            CHECK_EQ(clarus_clm_open(&L.model[CLARUS_MODEL_PITCH], bytes, size, clarus_feat_schema_at, NULL), CLARUS_E_OK);
            int rc = clarus_pitch_law_time(&L, S, &lt[0], &ms);
            if (sp[i][0] < 0) {
                CHECK_EQ(rc, CLARUS_E_DATA);
                CHECK_EQ(ms, -1);
            } else {
                CHECK_EQ(rc, CLARUS_E_OK);
                CHECK_EQ(ms, sp[i][0] + (sp[i][1] - sp[i][0]) * time_l / 100);
            }
            free(bytes);
        }
        time_l = -1;
        time_span = 0;
        L.model[CLARUS_MODEL_PITCH] = saved;
    }

    /* A row that gives way to the trees: syllable 2's first target takes the trees' height (entry
       0, the same value as with no law), its second the law's. */
    i0_height = CLARUS_LAW_TREES;
    run(2, kinds, 0, p2, &n2, p3, &n3);
    i0_height = 40;
    CHECK_EQ(n2, 2);
    CHECK_EQ(p2[0].rule & 0xFFFFu, 0u);
    CHECK_EQ(p2[0].v, q2[0].v);
    CHECK_EQ(p2[1].rule & 0xFFFFu, CLARUS_PITCH_ENTRY_LAW);

    /* Each first target defers to the ranked model. In the second syllable
       the next value is 12 before the 50% override. In the third syllable
       two 70% overrides hide the 13 -> 12 -> 11 chain. */
    linked_heights = true;
    i0_height = CLARUS_LAW_TREES;
    run(2, kinds, 1, p2, &n2, p3, &n3);
    linked_heights = false;
    i0_height = 40;
    CHECK_EQ(n2, 2);
    CHECK_EQ(n3, 3);
    CHECK_EQ(p2[0].rule & 0xFFFFu, 0u);
    CHECK_EQ(p2[0].v, q2[0].v);
    CHECK_EQ(p2[1].rule & 0xFFFFu, CLARUS_PITCH_ENTRY_LAW);
    CHECK_EQ(p3[0].rule & 0xFFFFu, 0u);
    CHECK_EQ(p3[0].v, q3[0].v);
    CHECK_EQ(p3[1].rule & 0xFFFFu, CLARUS_PITCH_ENTRY_LAW);
    CHECK_EQ(p3[2].rule & 0xFFFFu, CLARUS_PITCH_ENTRY_LAW);

    /* Without the high written by the stressed syllable among its kinds, syllable 3 has two law
       targets (l hnext) and the trees' count agrees: the law's heights. */
    run(2, kinds & ~(1u << CLARUS_LAW_HSAME), 0, p2, &n2, p3, &n3);
    CHECK_EQ(n3, 2);
    CHECK_EQ(p3[0].rule & 0xFFFFu, CLARUS_PITCH_ENTRY_LAW);
}

int main(int argc, char **argv)
{
    if (argc < 2 || feat_lang(&L, argv[1], "core") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    CHECK(L.has_model[CLARUS_MODEL_PITCH] == false);       /* the fixture's pack has no pitch model */
    part1();
    part1b();
    part1c();
    rebuild();
    part2();
    return clarus_test_end();
}
