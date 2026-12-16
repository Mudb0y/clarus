// SPDX-License-Identifier: GPL-2.0-only OR MIT
/*
 * main.c -- speakup_clarus, a Speakup synthesizer that speaks with Clarus through ALSA.
 *
 * Speakup puts what it wants said in its synth buffer: text, as 16-bit characters, with commands
 * among it, each \x01, an optional sign, a number and a letter (the synth_fmt of a variable below,
 * or the index command), and a newline where a phrase ends. Speakup does not call the driver to
 * speak: the driver's own thread, speakup_clarus, waits on speakup_event, takes what the buffer
 * holds, and speaks it. It is the one thread that calls Clarus (voice.c) and plays (pcm.c), in
 * process context, where both may sleep.
 *
 * Stopping. A key pressed in Speakup flushes: Speakup clears the buffer and sets
 * speakup_info.flushing. The thread notices it at the next block of audio, stops the utterance,
 * drops what the sound card has queued, and waits for the next text.
 *
 * Indexes. Speakup's say-all asks which of the indexes it put in the text has been spoken
 * (get_index). Each becomes a Clarus mark, which arrives with the audio before it; the thread
 * notes where in the stream it falls and reports it once the device has played that far.
 *
 * Handing over, on either of two signals, neither naming a program (DESIGN.md, section 9): Speakup
 * choosing another synthesizer (release), or 1 written to the handover parameter, for a screen
 * reader that does not use Speakup. The thread then lets the sound card go and Speakup's text is
 * dropped; 0 written takes the card back.
 */
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/version.h>
#include <linux/wait.h>

#include "spk_priv.h"
#include "speakup.h"

#include "clarus_kernel.h"
#include "speakup_clarus.h"

#define DRV_VERSION "0.2"

/* ---- the variables ---------------------------------------------------------------------------- */

enum { DIRECT_ID, CAPS_START_ID, CAPS_STOP_ID, PAUSE_ID, RATE_ID, PITCH_ID, INFLECTION_ID, VOL_ID,
       PUNCT_ID, VOICE_ID, V_LAST_VAR_ID, NB_ID };

/* The letters of the commands are the driver's own: Speakup writes them into the buffer as each
   variable changes, and the thread reads them back (command()). */
static struct var_t vars[NB_ID] = {
	[DIRECT_ID]     = { DIRECT, .u.n = { NULL, 0, 0, 1, 0, 0, NULL } },
	[CAPS_START_ID] = { CAPS_START, .u.s = { "\x01+3p" } },
	[CAPS_STOP_ID]  = { CAPS_STOP, .u.s = { "\x01-3p" } },
	[PAUSE_ID]      = { PAUSE, .u.n = { "\x01P" } },
	[RATE_ID]       = { RATE, .u.n = { "\x01%ds", 5, 0, 9, 0, 0, NULL } },
	[PITCH_ID]      = { PITCH, .u.n = { "\x01%dp", 5, 0, 9, 0, 0, NULL } },
	[INFLECTION_ID] = { INFLECTION, .u.n = { "\x01%dr", 5, 0, 9, 0, 0, NULL } },
	[VOL_ID]        = { VOL, .u.n = { "\x01%dv", 5, 0, 9, 0, 0, NULL } },
	[PUNCT_ID]      = { PUNCT, .u.n = { "\x01%db", 0, 0, 3, 0, 0, NULL } },
	[VOICE_ID]      = { VOICE, .u.n = { "\x01%do", 0, 0, 7, 0, 0, NULL } },
	V_LAST_VAR
};

/* /sys/accessibility/speakup/clarus/ */
static struct kobj_attribute caps_start_attribute = __ATTR(caps_start, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute caps_stop_attribute = __ATTR(caps_stop, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute pitch_attribute = __ATTR(pitch, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute inflection_attribute = __ATTR(inflection, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute punct_attribute = __ATTR(punct, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute rate_attribute = __ATTR(rate, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute voice_attribute = __ATTR(voice, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute vol_attribute = __ATTR(vol, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute delay_time_attribute = __ATTR(delay_time, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute direct_attribute = __ATTR(direct, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute full_time_attribute = __ATTR(full_time, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute jiffy_delta_attribute = __ATTR(jiffy_delta, 0644, spk_var_show, spk_var_store);
static struct kobj_attribute trigger_time_attribute = __ATTR(trigger_time, 0644, spk_var_show, spk_var_store);

static struct attribute *synth_attrs[] = {
	&caps_start_attribute.attr, &caps_stop_attribute.attr, &pitch_attribute.attr,
	&inflection_attribute.attr, &punct_attribute.attr, &rate_attribute.attr,
	&voice_attribute.attr, &vol_attribute.attr, &delay_time_attribute.attr,
	&direct_attribute.attr, &full_time_attribute.attr, &jiffy_delta_attribute.attr,
	&trigger_time_attribute.attr, NULL,
};

/* ---- module parameters ------------------------------------------------------------------------ */

static char *language;
module_param(language, charp, 0444);
MODULE_PARM_DESC(language, "The language to speak, a BCP 47 tag (default: speech.efi's, else en-US).");
static int card = -1, device = -1;
module_param(card, int, 0444);
MODULE_PARM_DESC(card, "The sound card to play on (default: the first that will play).");
module_param(device, int, 0444);
MODULE_PARM_DESC(device, "The PCM device of that card (default: the first that will play).");
static unsigned int sample_rate = 48000;
module_param(sample_rate, uint, 0444);
MODULE_PARM_DESC(sample_rate, "The rate to play at, if the card has it (default 48000).");
static bool panic_speech = true;
module_param(panic_speech, bool, 0444);
MODULE_PARM_DESC(panic_speech, "Speak a kernel panic (default 1).");

/* ---- the driver ------------------------------------------------------------------------------- */

static int sc_probe(struct spk_synth *synth);
static void sc_release(struct spk_synth *synth);
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 11, 0)
static void sc_release_old(void);	/* Speakup's release took no synthesizer before 5.11 */
#endif
static int sc_is_alive(struct spk_synth *synth);
static unsigned char sc_get_index(struct spk_synth *synth);

/* Started as soon as it is added, built in or not (Speakup's SYNTH_START is 0 for a synthesizer
   built into the kernel, which then waits for speakup.synth=): the point is speech from the first. */
static struct spk_synth synth_clarus = {
	.name = "clarus",
	.version = DRV_VERSION,
	.long_name = "Clarus",
	.init = "",
	.procspeech = '\n',
	.startup = 1,
	.checkval = SYNTH_CHECK,
	.vars = vars,
	.probe = sc_probe,
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 11, 0)
	.release = sc_release,
#else
	.release = sc_release_old,
#endif
	.is_alive = sc_is_alive,
	.get_index = sc_get_index,
	.indexing = {
		.command = "\x01%di",
		.lowindex = 1,
		.highindex = 5,
		.currindex = 1,
	},
	.attributes = {
		.attrs = synth_attrs,
		.name = "clarus",
	},
};

module_param_named(start, synth_clarus.startup, short, 0444);
MODULE_PARM_DESC(start, "Start the synthesizer once it is loaded (default 1).");

static struct task_struct *thread;
static struct sc_pcm pcm;
static struct sc_voice voice;
static struct sc_boot boot;
static const char *speaking_language;
static bool stopping;
static int last_index;			/* the last index played; 0 once Speakup has read it */
static int played_index;		/* the last index played, for anyone to read */
module_param_named(index, played_index, int, 0444);
MODULE_PARM_DESC(index, "The last of Speakup's indexes whose speech has been played.");

/* ---- handing over ----------------------------------------------------------------------------- */

static bool handover;

static int handover_set(const char *val, const struct kernel_param *kp)
{
	bool on;
	int err = kstrtobool(val, &on);

	if (err)
		return err;
	WRITE_ONCE(handover, on);
	if (on)
		sc_voice_cancel(&voice);
	wake_up_interruptible_all(&speakup_event);
	return 0;
}

static int handover_get(char *buf, const struct kernel_param *kp)
{
	return sysfs_emit(buf, "%d\n", READ_ONCE(handover) ? 1 : 0);
}

static const struct kernel_param_ops handover_ops = {
	.set = handover_set,
	.get = handover_get,
};
module_param_cb(handover, &handover_ops, NULL, 0644);
MODULE_PARM_DESC(handover, "1: give the sound card up, for a screen reader of userspace; 0: take it back.");

/* ---- indexes ---------------------------------------------------------------------------------- */

/* the indexes waiting for their audio to be played, each with the frame of the stream it ends at */
enum { MARKS = 16 };
static struct { u64 at; int index; } marks[MARKS];
static unsigned int marks_head, marks_n;

static void marks_clear(void)
{
	marks_head = marks_n = 0;
}

/* Reports the marks whose audio the device has played. */
static void marks_played(void)
{
	u64 played;

	if (marks_n == 0)
		return;
	played = sc_pcm_played(&pcm);
	while (marks_n > 0 && marks[marks_head].at <= played) {
		WRITE_ONCE(last_index, marks[marks_head].index);
		WRITE_ONCE(played_index, marks[marks_head].index);
		marks_head = (marks_head + 1) % MARKS;
		marks_n--;
	}
}

/* ---- what the engine says --------------------------------------------------------------------- */

static int on_play(void *ctx, const s16 *samples, size_t n)
{
	int err;

	if (READ_ONCE(speakup_info.flushing) || READ_ONCE(stopping) || READ_ONCE(handover))
		return 1;
	err = sc_pcm_write(&pcm, samples, n);
	if (err < 0) {
		pr_warn("speakup_clarus: the sound card stopped (%d); looking for one again\n", err);
		sc_pcm_close(&pcm);
		return 1;
	}
	marks_played();
	return 0;
}

static void on_reached(void *ctx, int index)
{
	if (marks_n == MARKS) {			/* the oldest is spoken by now, near enough */
		WRITE_ONCE(last_index, marks[marks_head].index);
		marks_head = (marks_head + 1) % MARKS;
		marks_n--;
	}
	marks[(marks_head + marks_n) % MARKS].at = pcm.written;
	marks[(marks_head + marks_n) % MARKS].index = index;
	marks_n++;
}

/* ---- the thread ------------------------------------------------------------------------------- */

struct reader {
	struct sc_settings set;
	char text[512];			/* UTF-8 not yet given to the engine */
	size_t n;
	bool open;			/* an utterance is open in the engine */
	/* a command being read: after \x01, its sign and number so far */
	bool in_cmd;
	int sign, num;
	bool has_num;
};

static int push_text(struct reader *r)
{
	int err = 0;

	if (r->n != 0) {
		err = sc_voice_text(&voice, r->text, r->n);
		r->n = 0;
		r->open = true;
	}
	return err;
}

static int finish(struct reader *r)
{
	int err = push_text(r);

	if (err == 0 && r->open)
		err = sc_voice_finish(&voice);
	r->open = false;
	return err;
}

static void put_utf8(struct reader *r, u16 ch)
{
	if (ch < 0x80) {
		r->text[r->n++] = (char)ch;
	} else if (ch < 0x800) {
		r->text[r->n++] = (char)(0xc0 | (ch >> 6));
		r->text[r->n++] = (char)(0x80 | (ch & 0x3f));
	} else {
		r->text[r->n++] = (char)(0xe0 | (ch >> 12));
		r->text[r->n++] = (char)(0x80 | ((ch >> 6) & 0x3f));
		r->text[r->n++] = (char)(0x80 | (ch & 0x3f));
	}
}

static int *setting_of(struct sc_settings *s, u16 letter)
{
	switch (letter) {
	case 's': return &s->rate;
	case 'p': return &s->pitch;
	case 'r': return &s->inflection;
	case 'v': return &s->vol;
	case 'o': return &s->voice;
	default: return NULL;
	}
}

/* The letter that ends a command: a setting (absolute, or relative with a sign), an index, or
   something the driver does not do (punctuation is Speakup's own; pauses are left to Clarus). */
static int command(struct reader *r, u16 letter)
{
	int *v = setting_of(&r->set, letter);
	int err;

	if (letter == 'i') {
		if (!r->has_num)
			return 0;
		err = push_text(r);
		r->open = true;
		return err ?: sc_voice_mark(&voice, r->num);
	}
	if (!v || !r->has_num)
		return 0;
	err = push_text(r);			/* the change applies to what follows it */
	if (err)
		return err;
	*v = r->sign != 0 ? *v + r->sign * r->num : r->num;
	sc_voice_apply(&voice, &r->set);
	sc_panic_settings(&r->set);
	return 0;
}

static int take(struct reader *r, u16 ch)
{
	if (r->in_cmd) {
		if ((ch == '+' || ch == '-') && !r->has_num && r->sign == 0) {
			r->sign = ch == '+' ? 1 : -1;
			return 0;
		}
		if (ch >= '0' && ch <= '9') {
			if (r->num < 100000)
				r->num = r->num * 10 + (ch - '0');
			r->has_num = true;
			return 0;
		}
		r->in_cmd = false;
		return command(r, ch);
	}
	if (ch == 0x01) {
		r->in_cmd = true;
		r->sign = r->num = 0;
		r->has_num = false;
		return 0;
	}
	if (ch == '\n' || ch == '\r')
		return finish(r);
	if (ch < 0x20 && ch != '\t')
		return 0;
	if (r->n + 3 > sizeof(r->text)) {
		int err = push_text(r);

		if (err)
			return err;
	}
	put_utf8(r, ch);
	return 0;
}

static bool has_text(void)
{
	unsigned long flags;
	bool yes;

	spin_lock_irqsave(&speakup_info.spinlock, flags);
	yes = synth_current() == &synth_clarus && (!synth_buffer_empty() || speakup_info.flushing);
	spin_unlock_irqrestore(&speakup_info.spinlock, flags);
	return yes;
}

/* Waits until Speakup has text for this driver, or flushes, or the thread is to stop or hand over;
   with marks waiting to be played, a fiftieth of a second at most, to report them as they are. */
static void wait_for_text(void)
{
	DEFINE_WAIT(wait);

	for (;;) {
		prepare_to_wait(&speakup_event, &wait, TASK_INTERRUPTIBLE);
		if (kthread_should_stop() || READ_ONCE(handover) || has_text())
			break;
		if (marks_n > 0) {
			schedule_timeout(msecs_to_jiffies(20));
			marks_played();
			if (marks_n > 0)
				continue;
		} else {
			schedule();
		}
	}
	finish_wait(&speakup_event, &wait);
}

/* Drops what is in hand and what the sound card has queued. */
static void flushed(struct reader *r)
{
	unsigned long flags;

	spin_lock_irqsave(&speakup_info.spinlock, flags);
	speakup_info.flushing = 0;
	spin_unlock_irqrestore(&speakup_info.spinlock, flags);
	sc_voice_cancel(&voice);
	if (r->open)
		sc_voice_finish(&voice);	/* says CANCELLED once, closing the utterance */
	r->open = false;
	r->n = 0;
	r->in_cmd = false;
	marks_clear();
	sc_pcm_drop(&pcm);
}

/* Handed over: the card let go, Speakup's text dropped (with alive 0, Speakup clears its buffer
   rather than fill it), until 0 is written to the parameter or the thread is stopped. */
static void handed_over(struct reader *r)
{
	flushed(r);
	sc_pcm_close(&pcm);
	synth_clarus.alive = 0;
	pr_info("speakup_clarus: handed the sound card over\n");
	while (!kthread_should_stop() && READ_ONCE(handover))
		wait_event_interruptible(speakup_event, kthread_should_stop() || !READ_ONCE(handover));
	synth_clarus.alive = 1;
	if (!kthread_should_stop())
		pr_info("speakup_clarus: taking the sound card back\n");
}

static int sc_thread(void *unused)
{
	struct reader *r = kzalloc(sizeof(*r), GFP_KERNEL);
	u16 chunk[128];
	bool waiting = false;

	if (!r)
		return -ENOMEM;
	/* the defaults: Speakup registers the variables, giving each its default, only after probe has
	   started this thread, and writes their commands into the buffer as they change after that */
	r->set = (struct sc_settings){ vars[RATE_ID].u.n.default_val, vars[PITCH_ID].u.n.default_val,
				       vars[INFLECTION_ID].u.n.default_val, vars[VOL_ID].u.n.default_val,
				       vars[VOICE_ID].u.n.default_val };
	voice.boot = &boot;
	voice.play = on_play;
	voice.reached = on_reached;
	if (sc_voice_init(&voice, speaking_language, sample_rate) != 0)
		goto out;
	sc_voice_apply(&voice, &r->set);
	sc_panic_settings(&r->set);

	while (!kthread_should_stop()) {
		unsigned long flags;
		size_t got = 0;
		bool empty;
		int err = 0;

		if (READ_ONCE(handover)) {
			handed_over(r);
			continue;
		}
		/* the card first: text waits in Speakup's buffer until there is one to play it on */
		if (!sc_pcm_is_open(&pcm)) {
			err = sc_pcm_open(&pcm, card, device, sample_rate);
			if (err != 0) {
				if (!waiting)
					pr_info("speakup_clarus: no sound card to play on yet (%d); waiting for one\n", err);
				waiting = true;
				schedule_timeout_interruptible(msecs_to_jiffies(500));
				continue;
			}
			waiting = false;
			sc_voice_set_rate(&voice, pcm.rate);
		}
		wait_for_text();
		if (kthread_should_stop())
			break;
		if (READ_ONCE(handover))
			continue;
		if (READ_ONCE(speakup_info.flushing)) {
			flushed(r);
			continue;
		}
		spin_lock_irqsave(&speakup_info.spinlock, flags);
		while (got < ARRAY_SIZE(chunk) && !synth_buffer_empty())
			chunk[got++] = synth_buffer_getc();
		empty = synth_buffer_empty();
		spin_unlock_irqrestore(&speakup_info.spinlock, flags);

		for (size_t i = 0; i < got && err == 0; i++)
			err = take(r, chunk[i]);
		if (err == 0 && empty)
			err = finish(r);	/* nothing more for now: say what there is */
		if (empty)
			speakup_start_ttys();	/* Speakup stops the ttys when its buffer is full */
		if (err == -EINTR || READ_ONCE(speakup_info.flushing))
			flushed(r);
	}
	sc_voice_cancel(&voice);
	if (r->open)
		sc_voice_finish(&voice);
	sc_voice_exit(&voice);
out:
	marks_clear();
	sc_pcm_close(&pcm);
	kfree(r);
	return 0;
}

/* ---- Speakup's calls -------------------------------------------------------------------------- */

static int sc_probe(struct spk_synth *synth)
{
	WRITE_ONCE(stopping, false);
	thread = kthread_run(sc_thread, NULL, "speakup_clarus");
	if (IS_ERR(thread)) {
		int err = PTR_ERR(thread);

		thread = NULL;
		return err;
	}
	synth->alive = 1;		/* so that Speakup keeps what it says until there is a card */
	return 0;
}

/* Speakup chose another synthesizer, or the module goes: stop, and let the card go. */
static void sc_release(struct spk_synth *synth)
{
	synth->alive = 0;
	WRITE_ONCE(stopping, true);
	sc_voice_cancel(&voice);
	if (thread) {
		kthread_stop(thread);
		thread = NULL;
	}
}

#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 11, 0)
static void sc_release_old(void)
{
	sc_release(&synth_clarus);
}
#endif

static int sc_is_alive(struct spk_synth *synth)
{
	return synth->alive;
}

static unsigned char sc_get_index(struct spk_synth *synth)
{
	int index = READ_ONCE(last_index);

	WRITE_ONCE(last_index, 0);
	return (unsigned char)index;
}

/* ---- the module ------------------------------------------------------------------------------- */

static int __init sc_init(void)
{
	struct sc_settings s = { vars[RATE_ID].u.n.default_val, vars[PITCH_ID].u.n.default_val,
				 vars[INFLECTION_ID].u.n.default_val, vars[VOL_ID].u.n.default_val,
				 vars[VOICE_ID].u.n.default_val };
	int err;

	/* speech.efi's settings, if it started this boot: its language unless one was asked for, and
	   its voice, rate, pitch, inflection and volume as Speakup's starting values */
	sc_boot_read(&boot);
	speaking_language = language ? language : boot.language[0] ? boot.language : "en-US";
	sc_boot_settings(&boot, speaking_language, &s);
	vars[RATE_ID].u.n.default_val = s.rate;
	vars[PITCH_ID].u.n.default_val = s.pitch;
	vars[INFLECTION_ID].u.n.default_val = s.inflection;
	vars[VOL_ID].u.n.default_val = s.vol;
	vars[VOICE_ID].u.n.default_val = s.voice;
	if (panic_speech) {
		err = sc_panic_init(speaking_language, &boot, &pcm);
		if (err)
			pr_warn("speakup_clarus: a panic will not be spoken (%d)\n", err);
	}
	err = synth_add(&synth_clarus);
	if (err) {
		sc_panic_exit();
		clarus_kernel_release();
	}
	return err;
}

static void __exit sc_exit(void)
{
	synth_remove(&synth_clarus);	/* stops the thread, which frees its engine */
	sc_panic_exit();
	clarus_kernel_release();
}

module_init(sc_init);
module_exit(sc_exit);

MODULE_DESCRIPTION("Speakup synthesizer speaking with the Clarus engine through ALSA");
MODULE_LICENSE("Dual MIT/GPL");
MODULE_VERSION(DRV_VERSION);
