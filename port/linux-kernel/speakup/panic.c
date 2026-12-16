// SPDX-License-Identifier: GPL-2.0-only OR MIT
/*
 * panic.c -- speaking a panic. At a panic the other CPUs are stopped, interrupts are off, and the
 * driver's thread may have been stopped in the middle of an utterance, holding its engine. So the
 * panic uses only what was set aside for it when the module loaded: a second Clarus engine, whose
 * language was opened then, and memory for it to allocate from (clarus_kernel.h), and the driver's
 * running stream, which it writes into directly (pcm.c). It says "Kernel panic" and the panic's
 * reason, then lets the device play silence. Best effort: a panic before the sound card is open,
 * after the card has been handed over, or in the sound driver itself, is silent.
 */
#include <linux/atomic.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/notifier.h>
#include <linux/version.h>
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 14, 0)
#include <linux/panic_notifier.h>	/* split out of linux/kernel.h in 5.14 */
#endif
#include <linux/slab.h>
#include <linux/string.h>

#include "clarus_kernel.h"
#include "speakup_clarus.h"

/* what the engine allocates in a panic's few seconds of speech, with room to spare */
enum { POOL_BYTES = 8 << 20, MESSAGE_MAX = 400 };

static struct sc_voice voice;
static struct sc_pcm *pcm;
static void *pool;
static struct sc_settings settings;
static atomic_t spoken;
static char message[MESSAGE_MAX];

static int panic_play(void *ctx, const s16 *samples, size_t n)
{
	return sc_pcm_panic_write(ctx, samples, n) != 0;
}

static int on_panic(struct notifier_block *nb, unsigned long event, void *data)
{
	const char *why = data;
	struct sc_settings now = settings;	/* the thread's last, the other CPUs stopped now */

	if (!pcm || !sc_pcm_is_open(pcm) || atomic_xchg(&spoken, 1) != 0)
		return NOTIFY_DONE;
	if (sc_pcm_panic_begin(pcm) != 0)
		return NOTIFY_DONE;
	snprintf(message, sizeof(message), "Kernel panic. %s", why ? why : "");
	clarus_kernel_pool_begin(pool, POOL_BYTES);
	voice.ctx = pcm;
	if (sc_voice_set_rate(&voice, pcm->rate) == 0) {
		sc_voice_apply(&voice, &now);
		sc_voice_speak(&voice, message);
	}
	clarus_kernel_pool_end();
	sc_pcm_panic_end(pcm);
	return NOTIFY_DONE;
}

static struct notifier_block panic_block = {
	.notifier_call = on_panic,
	.priority = 0,
};

int sc_panic_init(const char *language, const struct sc_boot *boot, struct sc_pcm *stream)
{
	int err;

	pool = kvmalloc(POOL_BYTES, GFP_KERNEL);
	if (!pool)
		return -ENOMEM;
	voice.boot = boot;
	voice.play = panic_play;
	voice.reached = NULL;
	err = sc_voice_init(&voice, language, 48000);
	if (err) {
		kvfree(pool);
		pool = NULL;
		return err;
	}
	pcm = stream;
	atomic_set(&spoken, 0);
	atomic_notifier_chain_register(&panic_notifier_list, &panic_block);
	return 0;
}

void sc_panic_exit(void)
{
	if (!pool)
		return;
	atomic_notifier_chain_unregister(&panic_notifier_list, &panic_block);
	pcm = NULL;
	sc_voice_exit(&voice);
	kvfree(pool);
	pool = NULL;
}

void sc_panic_settings(const struct sc_settings *s)
{
	settings = *s;
}
