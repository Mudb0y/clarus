/* Compile against include/eci.h and tests/eci/api.h, with enus, fifi, ptbr and kokr. */
#include "api.h"

static void record_switch(ECILanguageDialect target, int fast, rec *r)
{
    ECIHand h = eciNewEx(eciGeneralAmericanEnglish);
    ECIHand ref = eciNewEx(target);
    if (h == NULL || ref == NULL)
        exit(1);
    rec_init(r, h, 1024);
    if (fast) {
        CHECK(eciSetVoiceParam(h, 0, eciSpeed, 124) >= 0);
        CHECK(eciSetVoiceParam(h, 0, eciPitchBaseline, 95) >= 0);
    }
    say(h, "hello.");
    rec_clear(r);
    CHECK_EQ(eciSetParam(h, eciLanguageDialect, target), eciGeneralAmericanEnglish);
    for (int k = 0; k < 8; k++) {
        int want = eciGetVoiceParam(ref, 0, (ECIVoiceParam)k);
        CHECK(eciSetVoiceParam(h, 0, (ECIVoiceParam)k, want) >= 0);
    }
    say(h, "12345.");
    eciDelete(h);
    eciDelete(ref);
}

int main(void)
{
    const ECILanguageDialect langs[] = {eciStandardFinnish, eciBrazilianPortuguese, eciStandardKorean};
    for (size_t i = 0; i < sizeof langs / sizeof langs[0]; i++) {
        rec a, b;
        record_switch(langs[i], 0, &a);
        record_switch(langs[i], 1, &b);
        printf("Dialect %x, normal and fast history: %zu %zu samples\n", (unsigned)langs[i], a.n, b.n);
        CHECK(a.n > 0 && same_pcm(&a, &b));
        rec_free(&a);
        rec_free(&b);
    }
    return finish("ECI language switching passed");
}
