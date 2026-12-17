/*
 * clarus_selftest.c -- a kernel module that speaks a sentence in each of a few languages into
 * memory when it is loaded, and logs a hash of the audio of each (FNV-1a over the samples) and how
 * many samples there were, so that the kernel build of Clarus can be held to the hosted build's
 * output: `clarus-stage -L TAG -w x.wav -- TEXT` on the host gives the same samples. It then fails
 * to load (-ENOEXEC after a successful run), so that nothing stays resident; its log is the result.
 *
 * Built by the Kbuild of `zig build kernel-src` (port/linux-kernel/README).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>

#include "clarus.h"
#include "clarus_kernel.h"

MODULE_LICENSE("Dual MIT/GPL");
MODULE_DESCRIPTION("Clarus text-to-speech engine self-test: synthesizes to memory and logs hashes");

typedef struct tally {
    u64    hash;
    u64    samples;
    u32    rate;
} tally;

static int on_event(void *user, const clarus_event *ev)
{
    tally *t = user;

    if (ev->type == CLARUS_EVENT_AUDIO) {
        const u8 *p = ev->samples;
        size_t n = ev->sample_count * sizeof(int16_t);

        for (size_t i = 0; i < n; i++) {
            t->hash ^= p[i];
            t->hash *= 1099511628211ull;
        }
        t->samples += ev->sample_count;
        t->rate = ev->sample_rate;
    }
    return CLARUS_CONTINUE;
}

static const struct {
    const char *tag, *text;
} cases[] = {
    { "en-US", "The quick brown fox jumps over the lazy dog on 15 December 2026." },
    { "de-DE", "Der Bundesverfassungsgerichtspr\xc3\xa4sident sprach um 12:30 Uhr." },
    { "fi-FI", "Hyv\xc3\xa4\xc3\xa4 huomenta, t\xc3\xa4n\xc3\xa4\xc3\xa4n on kaunis p\xc3\xa4iv\xc3\xa4." },
    { "zh-CN", "\xe4\xbb\x8a\xe5\xa4\xa9\xe6\x98\xaf\xe4\xb8\x80\xe4\xb8\xaa\xe5\xa5\xbd\xe6\x97\xa5\xe5\xad\x90\xe3\x80\x82" },
    /* Polish voice 1, whose model (lang/plpl/model) fits the US source to Polish stress */
    { "pl-PL", "Dzi\xc5\x9b pojedziemy nad morze. Czy pojedziemy jutro?" },
};

static int __init clarus_selftest_init(void)
{
    int failed = 0;

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        clarus_engine *e = NULL;
        tally t = { 1469598103934665603ull, 0, 0 };
        clarus_status st = clarus_engine_new(cases[i].tag, &e);

        if (st == CLARUS_OK)
            st = clarus_engine_set_handler(e, on_event, &t);
        if (st == CLARUS_OK)
            st = clarus_engine_speak(e, cases[i].text, CLARUS_NUL_TERMINATED, 0);
        clarus_engine_free(e);
        if (st != CLARUS_OK) {
            pr_err("clarus_selftest: %s: %s\n", cases[i].tag, clarus_status_string(st));
            failed++;
            continue;
        }
        pr_info("clarus_selftest: %s: %llu samples at %u Hz, hash %016llx\n", cases[i].tag,
                (unsigned long long)t.samples, t.rate, (unsigned long long)t.hash);
    }
    clarus_kernel_release();        /* the module goes now, its init refused: nothing stays behind */
    pr_info("clarus_selftest: %s\n", failed == 0 ? "passed" : "FAILED");
    return failed == 0 ? -ENOEXEC : -EINVAL;
}

module_init(clarus_selftest_init);
