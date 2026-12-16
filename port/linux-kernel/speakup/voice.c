// SPDX-License-Identifier: GPL-2.0-only OR MIT
/*
 * voice.c -- the Clarus engines: the driver's, made when its thread starts and called from that
 * thread alone, and the one set aside for a panic (panic.c). clarus_engine_cancel may come from
 * anywhere. Speakup's variables, 0..9, are mapped onto Clarus's parameters; Speakup's text is pushed
 * as it comes and its indexes become Clarus's marks.
 *
 * speech.efi's settings (settings.c) are Clarus's own: its language and voice are the driver's to
 * start with, its rate, pitch, inflection and volume become Speakup's nearest values, and its other
 * parameters are applied as they are: the voice's (gender, head size, roughness, breathiness) while
 * Speakup's voice is speech.efi's, and the reading parameters always.
 */
#include <linux/kernel.h>
#include <linux/string.h>

#include "clarus.h"
#include "speakup_clarus.h"

/* Speakup's 0..9 onto Clarus's rate, 0..250: 5, Speakup's default, is about 230 words a minute,
   and 9 as fast as is still clear. */
static const int32_t rate_of[10] = { 10, 20, 30, 40, 55, 70, 90, 115, 145, 185 };

static int pitch_of(int32_t base, int s) { return clamp(base + (clamp(s, 0, 9) - 5) * 8, 0, 100); }
static int range_of(int s) { return clamp(s, 0, 9) * 100 / 9; }
static int volume_of(int s) { return 10 + clamp(s, 0, 9) * 10; }

static int on_event(void *user, const clarus_event *ev)
{
	struct sc_voice *v = user;

	switch (ev->type) {
	case CLARUS_EVENT_AUDIO:
		return v->play(v->ctx, ev->samples, ev->sample_count) != 0 ? CLARUS_STOP : CLARUS_CONTINUE;
	case CLARUS_EVENT_MARK:
		if (v->reached)
			v->reached(v->ctx, ev->id);
		return CLARUS_CONTINUE;
	default:
		return CLARUS_CONTINUE;
	}
}

static int status_errno(clarus_status st)
{
	switch (st) {
	case CLARUS_OK:
		return 0;
	case CLARUS_ERR_CANCELLED:
		return -EINTR;
	case CLARUS_ERR_OUT_OF_MEMORY:
		return -ENOMEM;
	default:
		return -EIO;
	}
}

/* the parameters that are not the voice's, which speech.efi's settings set whatever the voice */
static const clarus_param reading[] = {
	CLARUS_PARAM_TEXT_MODE, CLARUS_PARAM_READ_YEARS, CLARUS_PARAM_ABBREVIATIONS,
	CLARUS_PARAM_BUILTIN_DICTIONARY, CLARUS_PARAM_CLARITY,
};

int sc_voice_init(struct sc_voice *v, const char *language, unsigned int rate)
{
	clarus_status st = clarus_engine_new(language, &v->engine);

	if (st == CLARUS_ERR_UNSUPPORTED) {
		pr_warn("speakup_clarus: no language %s in this build, speaking the default\n", language);
		st = clarus_engine_new(NULL, &v->engine);
	}
	if (st != CLARUS_OK) {
		pr_err("speakup_clarus: no engine: %s\n", clarus_status_string(st));
		v->engine = NULL;
		return status_errno(st);
	}
	clarus_engine_set_handler(v->engine, on_event, v);
	if (v->boot) {
		for (size_t k = 0; k < ARRAY_SIZE(reading); k++)
			if (v->boot->has[reading[k]])
				clarus_engine_set_param(v->engine, reading[k], v->boot->value[reading[k]]);
		if (v->boot->has[CLARUS_PARAM_WIDEBAND])
			clarus_engine_set_param(v->engine, CLARUS_PARAM_WIDEBAND,
						v->boot->value[CLARUS_PARAM_WIDEBAND]);
	}
	return sc_voice_set_rate(v, rate);
}

void sc_voice_exit(struct sc_voice *v)
{
	clarus_engine_free(v->engine);
	v->engine = NULL;
}

int sc_voice_set_rate(struct sc_voice *v, unsigned int rate)
{
	return status_errno(clarus_engine_set_param(v->engine, CLARUS_PARAM_SAMPLE_RATE, (int32_t)rate));
}

/* speech.efi's voice, if it is a voice of the engine's language */
static const clarus_voice *boot_voice(struct sc_voice *v, const struct sc_boot *b)
{
	const clarus_language *lang = clarus_engine_language(v->engine);

	return b && b->voice[0] && lang ? clarus_language_find_voice(lang, b->voice) : NULL;
}

void sc_voice_apply(struct sc_voice *v, const struct sc_settings *s)
{
	static const clarus_param own[] = { CLARUS_PARAM_GENDER, CLARUS_PARAM_HEAD_SIZE,
					    CLARUS_PARAM_ROUGHNESS, CLARUS_PARAM_BREATHINESS };
	const clarus_language *lang = clarus_engine_language(v->engine);
	const clarus_voice *want = lang ? clarus_language_voice(lang, (size_t)s->voice) : NULL;
	const clarus_voice *cur;

	/* the voice first: it sets every voice parameter, which the others then adjust */
	if (want && want != clarus_engine_voice(v->engine)) {
		clarus_engine_set_voice(v->engine, want);
		if (want == boot_voice(v, v->boot))
			for (size_t k = 0; k < ARRAY_SIZE(own); k++)
				if (v->boot->has[own[k]])
					clarus_engine_set_param(v->engine, own[k], v->boot->value[own[k]]);
	}
	cur = clarus_engine_voice(v->engine);
	clarus_engine_set_param(v->engine, CLARUS_PARAM_RATE, rate_of[clamp(s->rate, 0, 9)]);
	clarus_engine_set_param(v->engine, CLARUS_PARAM_PITCH, pitch_of(cur ? cur->pitch : 50, s->pitch));
	clarus_engine_set_param(v->engine, CLARUS_PARAM_PITCH_RANGE, range_of(s->inflection));
	clarus_engine_set_param(v->engine, CLARUS_PARAM_VOLUME, volume_of(s->vol));
}

/* the 0..9 whose value is nearest want */
static int nearest(int (*of)(int), int32_t want)
{
	int best = 0;

	for (int s = 1; s <= 9; s++)
		if (abs(of(s) - want) < abs(of(best) - want))
			best = s;
	return best;
}

static int rate_at(int s) { return rate_of[s]; }

void sc_boot_settings(const struct sc_boot *b, const char *language, struct sc_settings *s)
{
	const clarus_language *lang = clarus_language_find(language);
	const clarus_voice *bv = lang && b && b->voice[0] ? clarus_language_find_voice(lang, b->voice) : NULL;
	int32_t base = bv ? bv->pitch : 50;

	if (!b)
		return;
	if (bv)
		s->voice = (int)bv->index;
	if (b->has[CLARUS_PARAM_RATE])
		s->rate = nearest(rate_at, b->value[CLARUS_PARAM_RATE]);
	if (b->has[CLARUS_PARAM_PITCH]) {
		int best = 0;

		for (int k = 1; k <= 9; k++)
			if (abs(pitch_of(base, k) - b->value[CLARUS_PARAM_PITCH]) <
			    abs(pitch_of(base, best) - b->value[CLARUS_PARAM_PITCH]))
				best = k;
		s->pitch = best;
	}
	if (b->has[CLARUS_PARAM_PITCH_RANGE])
		s->inflection = nearest(range_of, b->value[CLARUS_PARAM_PITCH_RANGE]);
	if (b->has[CLARUS_PARAM_VOLUME])
		s->vol = nearest(volume_of, b->value[CLARUS_PARAM_VOLUME]);
}

int sc_voice_text(struct sc_voice *v, const char *text, size_t n)
{
	return status_errno(clarus_engine_push_text(v->engine, text, n, 0));
}

int sc_voice_mark(struct sc_voice *v, int index)
{
	return status_errno(clarus_engine_push_mark(v->engine, index));
}

int sc_voice_finish(struct sc_voice *v)
{
	return status_errno(clarus_engine_finish(v->engine));
}

int sc_voice_speak(struct sc_voice *v, const char *text)
{
	return status_errno(clarus_engine_speak(v->engine, text, CLARUS_NUL_TERMINATED, 0));
}

void sc_voice_cancel(struct sc_voice *v)
{
	if (v->engine)
		clarus_engine_cancel(v->engine);
}
