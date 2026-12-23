/*
 * tests/unit/t_ssml_vectors.c -- SSML filter behaviour (ssml/ssml.h): XML/entity parsing, tag
 * filtering, attribute validation, language capability filtering, and inline annotation emission.
 * Uses test fixtures for the `ipa` and `features` callbacks.
 */
#include "ssml/ssml.h"
#include "test.h"

#include <stdlib.h>

#define EN 0x00010000u
#define DE 0x00040000u
#define FR 0x00030000u
#define ES 0x00020000u

static const uint32_t langs[] = { EN, 0x00010001u, ES, FR, DE };

static uint8_t features(void *ctx, uint32_t l)
{
    (void)ctx;
    switch (l >> 16) {
    case 1: case 3: case 4: return 31;      /* sayas, ipa, emphasis, pitch, rate */
    case 2: return CLARUS_SSML_EMPHASIS;
    default: return 0;
    }
}

/* Test IPA mapping fixture: h/l map to self, U+0259 to "x", "o"+U+028A to "o", U+02C8 to "1". */
static size_t ipa(void *ctx, uint32_t l, const uint8_t *s, size_t n, const uint8_t **sym, size_t *len)
{
    (void)ctx; (void)l;
    if (n >= 3 && s[0] == 'o' && s[1] == 0xCA && s[2] == 0x8A) { *sym = (const uint8_t *)"o"; *len = 1; return 3; }
    if (n >= 2 && s[0] == 0xC9 && s[1] == 0x99) { *sym = (const uint8_t *)"x"; *len = 1; return 2; }
    if (n >= 2 && s[0] == 0xCB && s[1] == 0x88) { *sym = (const uint8_t *)"1"; *len = 1; return 2; }
    if (s[0] == 'h' || s[0] == 'l') { *sym = s; *len = 1; return 1; }
    return 0;
}

static clarus_ssml_env env_for(uint32_t lang)
{
    clarus_ssml_env e;
    memset(&e, 0, sizeof e);
    e.base_language = lang;
    e.base_voice = 1;
    e.base_volume = 92;
    e.languages = langs;
    e.nlanguages = (int)CLARUS_COUNT(langs);
    e.features = features;
    e.ipa = ipa;
    return e;
}

static int failed_cases;

static int run(uint32_t lang, const char *doc, const char *want)
{
    clarus_ssml_env e = env_for(lang);
    clarus_buf      out = CLARUS_BUF_INIT;
    int          rc = clarus_ssml_convert(&e, (const uint8_t *)doc, strlen(doc), &out);
    const char  *got = out.p != NULL ? (const char *)out.p : "";

    if (rc == CLARUS_E_NOSYS) {
        clarus_buf_free(&out);
        return 1;
    }
    clarus_test_checks++;
    if (rc != 0 || strcmp(got, want) != 0) {
        clarus_test_failures++;
        failed_cases++;
        fprintf(stderr, "rc %d\n  doc:  %s\n  want: [%s]\n  got:  [%s]\n", rc, doc, want, got);
    }
    clarus_buf_free(&out);
    return 0;
}

#define S(body) "<speak version=\"1.0\" xml:lang=\"en-US\">" body "</speak>"

int main(void)
{
    {
        clarus_ssml_env e = env_for(EN);
        clarus_buf      o = CLARUS_BUF_INIT;
        int          rc = clarus_ssml_convert(&e, (const uint8_t *)"a", 1, &o);
        SKIP_IF_NOSYS(rc, "the SSML reader");
        clarus_buf_free(&o);
    }
    /* A9 */
    run(EN, S("Hello there."), "Hello there.");
    run(EN, "<speak version=\"1.0\">No language given.</speak>", "");
    run(EN, S("<prosody rate=\"slow\">One.</prosody>"), " `vs%-25 One. `vsmed ");
    run(EN, S("<prosody rate=\"200\">One.</prosody>"), " `vs58 One. `vsmed ");
    run(EN, S("<prosody rate=\"slow\" pitch=\"high\" volume=\"loud\">One.</prosody>"),
        " `vbst+6  `vs%-25  `vv90 One. `vbmed  `vsmed  `vv92 ");
    run(EN, S("<prosody rate=\"slow\">a<prosody rate=\"fast\">b</prosody>c</prosody>"),
        " `vs%-25 a `vs%+25 b `vsmed  `vs%-25 c `vsmed ");
    run(EN, S("<prosody volume=\"50\">a<prosody volume=\"80\">b</prosody>c</prosody>"),
        " `vv50 a `vv80 b `vv50 c `vv92 ");
    run(EN, S("<prosody volume=\"-10%\">One.</prosody>"), " `vv83 One. `vv92 ");
    run(EN, S("<prosody rate=\"nonsense\">One.</prosody>"), "");
    run(EN, S("<emphasis level=\"strong\">One</emphasis> two."), " `p1 `vs%-20 One `p1  `vsmed  two.");
    run(EN, S("<emphasis level=\"strong\">a<emphasis level=\"strong\">b</emphasis>c</emphasis>"),
        " `p1 `vs%-20 a `p1 `vs%-20 b `p1  `vsmed  `p1 `vs%-20 c `p1  `vsmed ");
    run(EN, S("<voice gender=\"female\">One.</voice>"), " `v2 One. `v1 ");
    run(EN, S("<voice gender=\"female\" age=\"30\" variant=\"1\">One.</voice>"), " `v6 One. `v1 ");
    run(EN, S("<prosody rate=\"slow\">a<voice gender=\"female\">b</voice>c</prosody>"),
        " `vs%-25 a `v2  `vv92  `vs%-25 b `v1  `vv92  `vs%-25 c `vsmed ");
    run(EN, S("<say-as interpret-as=\"cardinal\">MCMXCIX</say-as>"), " `card[1999]");
    run(EN, S("<say-as interpret-as=\"number\" format=\"telephone\" detail=\"punctuation\">555-1234</say-as>"),
        " `telpunc[555-1234]");
    run(EN, S("<say-as interpret-as=\"vxml:date\">\?\?\?\?0309</say-as>"), " `datemd[03/09]");
    run(EN, S("<say-as interpret-as=\"letters\">a A - and &amp; z</say-as>"),
        " `ts2 a `ts0    `ts2 A `ts0    `ts2 - `ts0    `ts2 a `ts0  n d   `ts2 & `ts0    z");
    run(EN, S("<phoneme alphabet=\"ipa\" ph=\"h\xC9\x99 lo\xCA\x8A\">two words</phoneme>"), " `[hx] `[lo]");
    run(EN, S("a<break time=\"2s\"/>b"), "a `p2000b");
    run(EN, S("a<mark name=\"here\"/>b"), "a `ui\"here\" b");
    run(EN, S("<audio src=\"beep.wav\">fallback</audio>"),
        " `aud\"BEGIN_AUDIO:beep.wav\" fallback `aud\"CLOSE_AUDIO:beep.wav\" ");
    run(EN, S("<p>One.</p><p>Two.</p>"), "One.Two.");
    run(EN, S("<p>One</p><p>Two</p>"), "One `p500Two `p500");
    run(EN, S("<metadata>hidden</metadata>shown"), "shown");
    run(EN, S("a &amp; b &lt; c &gt; d &quot;e&quot; &apos;f&apos;"), "a & b < c > d \"e\" 'f'");
    run(EN, S("  spaced  out  "), "  spaced  out  ");
    run(EN, S("One <p xml:lang=\"de-DE\">Zwei <s xml:lang=\"fr-FR\">trois</s> vier</p> five."),
        "One  `l4.0 Zwei  `l3.0 trois `p500 `l4.0  vier `p500 `l1.0  five.");
    run(EN, S("One <voice xml:lang=\"de-DE\" gender=\"female\">Zwei.</voice> three."),
        "One  `l4.0  `v2 Zwei. `l1.0  `v1  three.");
    run(EN, S("<p><prosody rate=\"slow\" pitch=\"high\"><emphasis level=\"strong\">Now</emphasis> then, "
              "<say-as interpret-as=\"cardinal\">42</say-as> of them<break time=\"500ms\"/> at "
              "<say-as interpret-as=\"vxml:time\">1430</say-as>.</prosody></p><p><voice gender=\"female\">"
              "And she said <sub alias=\"nothing at all\">nowt</sub>.</voice></p>"),
        " `vbst+6  `vs%-25  `p1 `vs%-20 Now `p1  `vsmed  `vs%-25  then,  `card[42] of them `p500 at  "
        "`time[1430]. `vbmed  `vsmed  `p500 `v2 And she said nothing at all. `v1  `p500");

    /* Castilian Spanish */
    run(ES, "<speak version=\"1.0\" xml:lang=\"es-ES\"><prosody pitch=\"high\" volume=\"soft\">x</prosody></speak>",
        " `vv50 x `vv92 ");
    run(ES, "<speak version=\"1.0\" xml:lang=\"es-ES\"><say-as interpret-as=\"cardinal\">12</say-as></speak>", "12");
    run(ES, "<speak version=\"1.0\" xml:lang=\"es-ES\"><phoneme alphabet=\"ipa\" ph=\"a\">x</phoneme></speak>", "");

    /* A3.3, A4, A5 */
    run(EN, S("&#65;&#xE9;&#x20AC;&#x1F600;&#0;&#xD800;"), "A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
    run(EN, S("a &#38;amp; b"), "a &amp; b");
    run(EN, S("a &foo; &amp b &AMP;"), "a &foo; &amp b &AMP;");
    run(EN, "x </speak> y", "x ");
    run(EN, S("a <p>b</s> c"), "a b");
    run(EN, S("a <b c"), "a ");
    run(EN, S("a <p>b c"), "a b c");
    run(EN, "Before. " S("Inside.") " After.", "Before. Inside. After.");
    run(EN, "<p>One</p><p>Two</p>", "One `p500Two `p500");
    run(EN, S("a < b <> c"), "a < b <> c");
    run(EN, S("a<!-- <b> -- -->b<?pi x?>c"), "abc");
    run(EN, "<!DOCTYPE speak [ <!ENTITY e \"x\"> ]>" S("y"), "y");
    run(EN, "<SPEAK VERSION=\"1.0\" XML:LANG=\"en-US\"><Prosody Rate=\"SLOW\">a</PROSODY></Speak>",
        " `vs%-25 a `vsmed ");
    run(EN, "<speak version='1.0' xml:lang='en-US'>q</speak>", "q");
    run(EN, S("a<![CDATA[x & <y>]]>b"), "ax & <y>b");
    run(EN, S("<nosuchtag>Unknown.</nosuchtag>"), "Unknown.");
    run(EN, "<speak version=\"1.1\" xml:lang=\"en-US\">q</speak>", "");
    run(EN, S("<sub alias=\"x\"><emphasis>y</emphasis></sub>"), "");
    run(EN, S("<metadata><foo>z</foo></metadata>k"), "k");
    run(EN, S("a<sub alias=\"x\">y</sub>b"), "axb");
    run(EN, S("<sub alias=\"a &amp; b\">q</sub>"), "a & b");

    /* A6.2, A6.4 */
    run(EN, S("<s>One</s>2 dogs"), "One `p500 2 dogs");
    run(EN, S("a<break time=\"1.5s\"/>b<break/>c<break strength=\"x-strong\"></break>d"),
        "a `p2000b `p500c `p1500d");
    run(EN, S("a<break time=\"-5s\"/>b"), "");
    run(EN, S("a<break time=\"301s\"/>"), "a `p300000");
    run(EN, S("<break time=\"1s\"/>2"), " `p1000 2");

    /* A6.11 */
    run(EN, S("<say-as interpret-as=\"cardinal\"></say-as>"), " `card[]");
    run(EN, S("<say-as interpret-as=\"cardinal\"> </say-as>"), " `card[0]");
    run(EN, S("<say-as interpret-as=\"cardinal\"> 12 </say-as><say-as interpret-as=\"cardinal\">1x</say-as>"),
        " `card[12] `card[1x]");
    run(EN, S("<say-as interpret-as=\"number\">123</say-as>"), " `ord[123]");
    run(EN, S("<say-as interpret-as=\"date\" format=\"MDY\"> 3/9/26 </say-as>"), " `datemdy[3/9/26]");
    run(EN, S("<say-as interpret-as=\"date\" format=\"dmy\"> 9/3/26 </say-as>"), " `datedmy[9/3/26]");
    run(EN, S("<say-as interpret-as=\"date\" format=\"ymd\"> 26/3/9 </say-as>"), " `dateymd[26/3/9]");
    run(EN, S("<say-as interpret-as=\"date\" format=\"ydm\"> 26/9/3 </say-as>"), " `dateydm[26/9/3]");
    run(EN, S("<say-as interpret-as=\"date\" format=\"my\"> 3/26 </say-as>"), " `datemy[3/26]");
    run(EN, S("<say-as interpret-as=\"date\" format=\"ym\"> 26/3 </say-as>"), " `dateym[26/3]");
    run(EN, S("<say-as interpret-as=\"date\" format=\"md\"> 3/9 </say-as>"), " `datemd[3/9]");
    run(EN, S("<say-as interpret-as=\"date\" format=\"dm\"> 9/3 </say-as>"), " `datedm[9/3]");
    run(EN, S("<say-as interpret-as=\"date\" format=\"d\"> 9 </say-as>"), " 9 ");
    run(EN, S("<say-as interpret-as=\"date\" format=\"m\"> 3 </say-as>"), " 3 ");
    run(EN, S("<say-as interpret-as=\"date\" format=\"y\"> 26 </say-as>"), " 26 ");
    run(EN, S("<say-as interpret-as=\"date\" format=\"dym\"> 9/26/3 </say-as>"), " 9/26/3 ");
    run(EN, S("<say-as interpret-as=\"date\">3/9/26</say-as>"), "3/9/26");
    run(EN, S("<say-as interpret-as=\"vxml:boolean\"> TRUE </say-as>"), " `bool[true]");
    run(EN, S("<say-as interpret-as=\"vxml:currency\"> $5 </say-as>"), " `cur[$5]");
    run(EN, S("<say-as interpret-as=\"vxml:date\">20260309</say-as>"), " `datemdy[03/09/2026]");
    run(EN, S("<say-as interpret-as=\"vxml:date\">\?\?\?\?03\?\?</say-as>"), "03");
    run(EN, S("<say-as interpret-as=\"vxml:date\">2026\?\?\?\?</say-as>"), "2026\?\?\?\?");
    run(EN, S("<say-as interpret-as=\"vxml:date\">20260309xx</say-as>"), " `datemdy[03/09/2026]");
    run(EN, S("<say-as interpret-as=\"digits\">123</say-as>4"), " 1 2 3 4");
    run(EN, S("<say-as interpret-as=\"digits\">12</say-as><break/>3"), " 1 2 `p500 3");
    run(EN, S("<say-as interpret-as=\"letters\">h\xC3\xA9</say-as>"), " h \xC3\xA9");
    run(EN, S("<say-as interpret-as=\"bogus\">x</say-as>"), "");
    run(EN, S("<say-as>x</say-as>"), "");
    run(ES, "<speak version=\"1.0\" xml:lang=\"es-ES\"><say-as interpret-as=\"bogus\">x</say-as></speak>", "");
    run(EN, S("<say-as interpret-as=\"number\" format=\"cardinal\">7</say-as>"), " `card[7]");

    /* A6.12 */
    run(EN, S("<prosody>x</prosody>"), "");
    run(EN, S("<prosody rate=\"fast\" duration=\"2s\">x</prosody>"), "");
    run(EN, S("<prosody pitch=\"+10Hz\" range=\"x-low\">x</prosody>"),
        " `vbhz+10  `vfst-12 x `vbmed  `vfmed ");
    run(EN, S("<prosody pitch=\"1000Hz\">x</prosody>"), " `vbhz422 x `vbmed ");
    run(EN, S("<prosody rate=\"70\">x</prosody>"), " `vs0 x `vsmed ");
    run(EN, S("<prosody volume=\"default\">x</prosody>"), "x");
    run(EN, S("<prosody volume=\"+50\">x</prosody>"), " `vv100 x `vv92 ");

    /* A6.14 */
    run(EN, S("<emphasis>a</emphasis><emphasis level=\"none\">b</emphasis><emphasis level=\"reduced\">c</emphasis>"),
        " `p1 a `p1  `0 b `00 c");
    run(EN, S("<prosody rate=\"slow\"><emphasis level=\"strong\">a</emphasis></prosody>"),
        " `vs%-25  `p1 `vs%-20 a `p1  `vsmed  `vs%-25  `vsmed ");

    /* A6.15 */
    run(EN, S("<voice name=\"x\">a</voice>"), "a");
    run(EN, S("<voice>a</voice>"), "");
    run(EN, S("<voice age=\"10\">a</voice>"), " `v3 a `v1 ");
    run(EN, S("<voice age=\"70\" gender=\"female\">a</voice>"), " `v7 a `v1 ");
    run(EN, S("<voice variant=\"2\">a</voice>"), " `v5 a `v1 ");

    /* A7 */
    run(EN, "<speak version=\"1.0\" xml:lang=\"de-DE\">Deutsch.</speak>", " `l4.0 Deutsch. `l1.0 ");
    run(EN, "<speak version=\"1.0\" xml:lang=\"zh\">Chinese.</speak>", "");
    run(EN, S("a<p xml:lang=\"zh\">b</p>c"), "ac");
    run(EN, S("a<prompt xml:lang=\"zh\">b</prompt>c"), "ac");
    run(EN, S("<p xml:lang=\"en-GB\">a.</p>"), " `l1.1 a. `l1.0 ");
    run(EN, S("<p xml:lang=\"zh\">a<s xml:lang=\"de\">b.</s></p>"), " `l4.0 b. `l1.0 ");
    run(EN, S("<prosody rate=\"nonsense\" xml:lang=\"zh\">x</prosody>"), "");

    /* A5.3 silent regions */
    run(EN, S("<p xml:lang=\"zh\"><prosody rate=\"bad\">a</prosody><break time=\"bad\"/></p>b"), "b");
    run(EN, S("<p xml:lang=\"zh\"><sub alias=\"q\">a</sub></p>b"), "b");
    run(EN, S("<p xml:lang=\"zh\"><speak>a</speak></p>b"), "");

    /* depth */
    {
        char *deep = malloc(8192);
        int   i;
        size_t n = 0;
        for (i = 0; i < 300; i++)
            n += (size_t)sprintf(deep + n, "<u>");
        run(EN, deep, "");
        n = 0;
        for (i = 0; i < 100; i++)
            n += (size_t)sprintf(deep + n, "<p>");
        n += (size_t)sprintf(deep + n, "x");
        run(EN, deep, "x");
        free(deep);
    }

    CHECK(clarus_ssml_looks_like_document((const uint8_t *)"a <?xml b", 9));
    CHECK(clarus_ssml_looks_like_document((const uint8_t *)"a <speak b", 10));
    CHECK(!clarus_ssml_looks_like_document((const uint8_t *)"a <SPEAK b", 10));
    CHECK(!clarus_ssml_looks_like_document((const uint8_t *)"<spea", 5));
    return clarus_test_end();
}
