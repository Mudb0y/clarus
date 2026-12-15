/*
 * Text filter callback protocol: registration numbers 0..19, duplicate registration, attribute
 * queries, eciNewFilter refused while active work exists, activation, unregistration,
 * eciGetFilteredText preserving caller buffer, and automatic SSML string mark re-offer behavior.
 */
#include "api.h"

/* Filter factory callback typed equivalently to PGETFILTEROBJECT. */
static int reoffered;

static int answer_mark_later(rec *r, int msg, long param)
{
    (void)r; (void)param;
    if (msg == eciStringIndexReply && !reoffered) {
        reoffered = 1;
        return 0;                               /* offer it again: the name must survive */
    }
    return 1;
}

int main(void)
{
    ECIHand h = new_reading_or_skip();
    int (ECICALL *reader)(unsigned int, void **) = ssmlFilterGetObject;
    PGETFILTEROBJECT entry;
    ECIFilterAttrib about;
    ECIFilterHand f;
    char *out = NULL;
    rec r;

    memcpy(&entry, &reader, sizeof entry);      /* the library reads the entry point through it */
    memset(&about, 0x5A, sizeof about);
    for (unsigned id = 0; id < 20; id++)
        CHECK_EQ(eciRegisterFilter(h, id, &entry, &about, ECIFalse), 0);
    CHECK_EQ(eciRegisterFilter(h, 20, &entry, &about, ECIFalse), 6);
    CHECK_EQ(eciRegisterFilter(h, 0xffffffffu, &entry, &about, ECIFalse), 6);
    CHECK_EQ(eciRegisterFilter(h, 3, &entry, &about, ECIFalse), 5);     /* registered already */
    CHECK(strcmp(about.eciFilterName, "IBM SSML Filter") == 0);
    CHECK_EQ(about.language, 0);
    for (unsigned id = 1; id < 20; id++)
        CHECK_EQ(eciUnregisterFilter(h, id, &about), 0);
    CHECK(eciNewFilter(h, 5, ECITrue) == NULL);                  /* unregistered */
    CHECK_EQ(eciDeleteFilter(h, NULL), 0);

    rec_init(&r, h, 1024);
    CHECK_EQ(eciAddText(h, "Outstanding"), 1);
    CHECK(eciNewFilter(h, 0, ECITrue) == NULL);                  /* anything outstanding */
    CHECK_EQ(eciStop(h), 1);
    f = eciNewFilter(h, 0, ECITrue);
    CHECK(f != NULL);
    CHECK_EQ(eciActivateFilter(h, f), 0);
    CHECK_EQ(eciDeactivateFilter(h, f), 0);
    CHECK_EQ(eciSetFilter(h, f), 0);
    CHECK_EQ(eciDeactivateFilter(h, f), 0);
    CHECK_EQ(eciUpdateFilter(h, f, "a", "b"), 0);

    /* converting without speaking; the caller's document is not written to (12.4) */
    {
        char doc[] = "<speak version=\"1.0\" xml:lang=\"en-US\">Hello <mark name=\"m1\"/> &amp; goodbye.</speak>";
        char copy[sizeof doc];

        memcpy(copy, doc, sizeof doc);
        CHECK_EQ(eciGetFilteredText(h, f, doc, &out), 0);
        CHECK(out != NULL);
        CHECK(memcmp(doc, copy, sizeof doc) == 0);
    }
    CHECK(eciDeleteFilter(h, f) == NULL);
    CHECK_EQ(eciUnregisterFilter(h, 0, &about), 0);
    CHECK(eciNewFilter(h, 0, ECITrue) == NULL);

    /* automatic reading: a document is claimed, its mark is message 5, parameter 1 becomes 1 */
    CHECK_EQ(eciRegisterFilter(h, 7, &entry, &about, ECITrue), 0);
    CHECK_EQ(eciGetParam(h, eciInputType), 0);
    r.answer = answer_mark_later;
    say(h, "<speak version=\"1.0\" xml:lang=\"en-US\">Before <mark name=\"here\"/> after.</speak>");
    {
        int marks = 0;

        for (size_t i = 0; i < r.nev; i++)
            if (r.evs[i].msg == eciStringIndexReply) {
                marks++;
                CHECK(strcmp(r.evs[i].name, "here") == 0);
            }
#if CLARUS_NO_LOW32
        CHECK_EQ(marks, 0);                     /* a name has no address to go to (api.h) */
#else
        CHECK_EQ(marks, 1);
        CHECK(reoffered);
#endif
    }
    CHECK_EQ(eciGetParam(h, eciInputType), 1);
    rec_clear(&r);
    say(h, "Plain text later is not touched.");
    CHECK(r.n > 0);
    CHECK_EQ(eciGetParam(h, eciInputType), 1);
    eciDelete(h);
    rec_free(&r);
    return finish("text filter protocol ok");
}
