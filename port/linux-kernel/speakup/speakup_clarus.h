/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * speakup_clarus.h -- what the parts of speakup_clarus share: the Speakup synthesizer driver and its
 * thread (main.c), the Clarus engines (voice.c), the sound card (pcm.c), panic speech (panic.c) and
 * the settings speech.efi left (settings.c). See DESIGN.md.
 */
#ifndef SPEAKUP_CLARUS_H
#define SPEAKUP_CLARUS_H

#include <linux/fs.h>
#include <linux/types.h>
#include <sound/core.h>
#include <sound/pcm.h>

#include "clarus.h"

/* ---- the sound card (pcm.c) -------------------------------------------------------------------- */

struct sc_pcm {
	struct snd_card *card;
	struct snd_pcm_substream *substream;
	struct file *file;
	unsigned int rate;		/* frames a second, as the device runs */
	unsigned int channels;		/* 1, or 2 with the mono samples doubled */
	snd_pcm_uframes_t period;	/* frames */
	s16 *frame_buf;			/* channels * period samples, for doubling */
	s16 *silence;			/* channels * period zero samples */
	u64 written;			/* frames written since the stream was last prepared */
	snd_pcm_uframes_t panic_at;	/* panic writing: the frame of the buffer written next */
};

/* Opens the first playback PCM that will open (or card/device, when >= 0) for 16-bit samples, at
   the rate nearest `want` it takes, and starts it playing silence: it then runs until it is closed,
   so that its DMA engine runs too (panic.c relies on it). 0, -ENODEV if there is none yet, or
   another error. */
int sc_pcm_open(struct sc_pcm *p, int card, int device, unsigned int want);
/* Plays n mono samples, blocking while the device's buffer is full. 0 or a negative error; the
   device is gone (-ENODEV, -EBADFD) when it was unplugged or its driver unbound. */
int sc_pcm_write(struct sc_pcm *p, const s16 *samples, size_t n);
/* How many of the frames written have been played, from the device's own count. */
u64 sc_pcm_played(struct sc_pcm *p);
/* Drops what is queued, at once, and plays silence again. */
void sc_pcm_drop(struct sc_pcm *p);
void sc_pcm_close(struct sc_pcm *p);
static inline bool sc_pcm_is_open(const struct sc_pcm *p) { return p->substream != NULL; }

/* At a panic: writes mono samples into the running stream's buffer just ahead of the device,
   waiting (spinning) while it is full, without sleeping, locking or calling the sound driver beyond
   its pointer operation; then (sc_pcm_panic_end) silence over the whole buffer once played, so that
   the device plays nothing more. 0, or -ETIME if the device has stopped. */
int sc_pcm_panic_begin(struct sc_pcm *p);
int sc_pcm_panic_write(struct sc_pcm *p, const s16 *samples, size_t n);
void sc_pcm_panic_end(struct sc_pcm *p);

/* ---- the engines (voice.c) --------------------------------------------------------------------- */

/* Speakup's own variables, as the driver last had them: 0..9, as Speakup's are, and the voice as an
   index into the language's voices. */
struct sc_settings {
	int rate, pitch, inflection, vol, voice;
};

enum { SC_PARAMS = 64 };		/* above every clarus_param */

/* What speech.efi left for the boot it started (settings.c): its language, its voice, and its
   parameters in Clarus's own units, each with whether it was given. */
struct sc_boot {
	char language[32];
	char voice[64];
	bool has[SC_PARAMS];		/* by clarus_param */
	int32_t value[SC_PARAMS];
};

struct sc_voice {
	clarus_engine *engine;
	const struct sc_boot *boot;	/* NULL, or applied over the voice it names */
	/* the handler's: each block of samples (non-zero stops the utterance), each mark reached */
	int (*play)(void *ctx, const s16 *samples, size_t n);
	void (*reached)(void *ctx, int index);
	void *ctx;
};

int  sc_voice_init(struct sc_voice *v, const char *language, unsigned int rate);
void sc_voice_exit(struct sc_voice *v);
/* The settings, applied to the open utterance from here on. */
void sc_voice_apply(struct sc_voice *v, const struct sc_settings *s);
/* Adds UTF-8 text, or a mark, to the open utterance; finish speaks the rest. Each returns 0, or
   -EINTR when the utterance was stopped. speak is the whole of an utterance at once. */
int  sc_voice_text(struct sc_voice *v, const char *text, size_t n);
int  sc_voice_mark(struct sc_voice *v, int index);
int  sc_voice_finish(struct sc_voice *v);
int  sc_voice_speak(struct sc_voice *v, const char *text);
/* Stops the utterance in progress and forgets the open one; safe from any context. */
void sc_voice_cancel(struct sc_voice *v);
/* Changes the output rate, between utterances. */
int  sc_voice_set_rate(struct sc_voice *v, unsigned int rate);
/* The Speakup settings nearest the boot settings' rate, pitch, inflection, volume and voice (a voice
   of `language`), over s. */
void sc_boot_settings(const struct sc_boot *b, const char *language, struct sc_settings *s);

/* ---- the boot's settings (settings.c) ---------------------------------------------------------- */

/* Reads speech.efi's SpeechSettings variable. 0, or -ENOENT when there is none (no firmware
   runtime services, no speech.efi, or another firmware). */
int  sc_boot_read(struct sc_boot *b);

/* ---- panic speech (panic.c) -------------------------------------------------------------------- */

/* Sets aside an engine and memory for speaking a panic, and registers on the panic notifier chain.
   pcm is the driver's stream, used only while it is open. */
int  sc_panic_init(const char *language, const struct sc_boot *boot, struct sc_pcm *pcm);
void sc_panic_exit(void);
/* The settings the panic engine speaks with, kept up to date by the driver's thread. */
void sc_panic_settings(const struct sc_settings *s);

#endif /* SPEAKUP_CLARUS_H */
