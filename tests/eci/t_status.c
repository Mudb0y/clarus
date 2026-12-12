/*
 * The status of an instance: eciProgStatus, eciErrorMessage and eciClearErrors.
 *
 * To a caller that has not asked, the three are inert whatever happened on the instance:
 * eciProgStatus answers 0 and eciErrorMessage leaves its buffer untouched. Every call still
 * returns success.
 *
 * A black-box test: it sees the library through eci.h and nothing else.
 */
#include "api.h"

static const char good[] = "Status one two.";

/* CLARUS_ECI_STATUS set to v, or taken away for NULL. */
static void want(const char *v)
{
#ifdef _WIN32
    char b[64];

    snprintf(b, sizeof b, "CLARUS_ECI_STATUS=%s", v != NULL ? v : "");
    (void)_putenv(b);
#else
    if (v != NULL)
        (void)setenv("CLARUS_ECI_STATUS", v, 1);
    else
        (void)unsetenv("CLARUS_ECI_STATUS");
#endif
}

/* eciErrorMessage left the buffer as it was. */
static int untouched(ECIHand h)
{
    char b[256];

    memset(b, 0x5A, sizeof b);
    eciErrorMessage(h, b);
    for (size_t i = 0; i < sizeof b; i++)
        if (b[i] != 0x5A)
            return 0;
    return 1;
}

int main(void)
{
    ECIHand h;
    rec r;
    char msg[256];

    want(NULL);
    h = new_reading_or_skip();
    rec_init(&r, h, 1024);

    /* ---- not asked: inert, whatever happened ---- */
    say(h, good);
    CHECK(r.n > 0);
    CHECK_EQ(eciProgStatus(h), 0);
    CHECK(untouched(h));
    eciClearErrors(h);
    CHECK_EQ(eciProgStatus(NULL_ECI_HAND), 0);

    /* ---- asked ---- */
    want("1");
    rec_clear(&r);
    say(h, good);
    CHECK_EQ(eciProgStatus(h), 0);
    CHECK(untouched(h));
    CHECK_EQ(eciProgStatus(NULL_ECI_HAND), 0);
    eciErrorMessage(NULL_ECI_HAND, msg);
    eciDelete(h);
    rec_free(&r);
    return finish("the status is inert unless asked for");
}
