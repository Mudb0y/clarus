// SPDX-License-Identifier: GPL-2.0-only OR MIT
/*
 * pcm.c -- the sound card: a playback PCM opened from inside the kernel, as ALSA's OSS emulation
 * opens one (sound/core/oss/pcm_oss.c), with an anonymous file to carry the open, since no device
 * node is involved and none need exist yet. 16-bit samples, interleaved, at the device's rate
 * nearest the one asked for, mono or, where the device takes no mono, stereo with each sample
 * doubled.
 */
#include <linux/anon_inodes.h>
#include <linux/delay.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <sound/control.h>
#include <sound/core.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>

#include "speakup_clarus.h"

/* The anonymous file's last reference dropped: the card's record of it (snd_card_file_add) goes with
   it. When the card has been disconnected meanwhile (unplugged, its driver unbound), ALSA has moved
   its open files to its own list and calls this from its own release, after taking the file off
   that list; so it is here, and nowhere else, that the record is removed. */
static int sc_file_release(struct inode *inode, struct file *file)
{
	struct snd_card *card = file->private_data;

	if (card)
		snd_card_file_remove(card, file);
	return 0;
}

static const struct file_operations sc_pcm_fops = {
	.owner = THIS_MODULE,
	.release = sc_file_release,
};

/* ---- hardware parameters ---------------------------------------------------------------------- */

static void only_mask(struct snd_pcm_hw_params *hw, snd_pcm_hw_param_t var, unsigned int bit)
{
	struct snd_mask *m = hw_param_mask(hw, var);

	snd_mask_none(m);
	snd_mask_set(m, bit);
}

/* Narrows the parameter to the one value v, as the device must then take it. */
static int only_value(struct snd_pcm_hw_params *hw, snd_pcm_hw_param_t var, unsigned int v)
{
	struct snd_interval t = { .min = v, .max = v, .integer = 1 };
	int err = snd_interval_refine(hw_param_interval(hw, var), &t);

	return err < 0 ? err : 0;
}

/* The value of the parameter's range nearest v. */
static unsigned int nearest(const struct snd_interval *i, unsigned int v)
{
	return clamp_t(unsigned int, v, snd_interval_min(i), snd_interval_max(i));
}

/* Fixes the parameters one at a time, the device refining what is left after each, as the OSS
   emulation's choose_rate and snd_pcm_hw_param_near do. */
static int set_hw(struct snd_pcm_substream *s, struct sc_pcm *p, unsigned int want)
{
	struct snd_pcm_hw_params *hw = kmalloc(sizeof(*hw), GFP_KERNEL);
	static const unsigned int rates[] = { 48000, 44100, 32000, 22050, 16000, 11025 };
	const struct snd_interval *in;
	unsigned int v;
	int err;

	if (!hw)
		return -ENOMEM;
	_snd_pcm_hw_params_any(hw);
	only_mask(hw, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	only_mask(hw, SNDRV_PCM_HW_PARAM_FORMAT, (__force unsigned int)SNDRV_PCM_FORMAT_S16);
	only_mask(hw, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
	err = snd_pcm_hw_refine(s, hw);
	if (err < 0)
		goto out;

	in = hw_param_interval_c(hw, SNDRV_PCM_HW_PARAM_CHANNELS);
	p->channels = nearest(in, 1);
	if (p->channels > 2) {
		err = -EINVAL;
		goto out;
	}
	err = only_value(hw, SNDRV_PCM_HW_PARAM_CHANNELS, p->channels) ?: snd_pcm_hw_refine(s, hw);
	if (err < 0)
		goto out;

	/* the rate asked for if the device has it; else the first common one it has; else its own */
	in = hw_param_interval_c(hw, SNDRV_PCM_HW_PARAM_RATE);
	v = nearest(in, want);
	for (size_t k = 0; v != want && k < ARRAY_SIZE(rates); k++)
		if (nearest(in, rates[k]) == rates[k])
			v = rates[k];
	p->rate = v;
	err = only_value(hw, SNDRV_PCM_HW_PARAM_RATE, v) ?: snd_pcm_hw_refine(s, hw);
	if (err < 0)
		goto out;

	/* periods of about 20 ms, four of them: short enough that a key stops speech at once */
	in = hw_param_interval_c(hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE);
	p->period = nearest(in, p->rate / 50);
	err = only_value(hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, p->period) ?: snd_pcm_hw_refine(s, hw);
	if (err < 0)
		goto out;
	in = hw_param_interval_c(hw, SNDRV_PCM_HW_PARAM_BUFFER_SIZE);
	err = only_value(hw, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, nearest(in, 4 * p->period)) ?:
	      snd_pcm_kernel_ioctl(s, SNDRV_PCM_IOCTL_HW_PARAMS, hw);
out:
	kfree(hw);
	return err;
}

/* Playback starts with the first period written and then runs freely: it does not stop when the
   buffer runs dry, and ALSA fills what has been played with silence, so between utterances the
   device plays silence and its DMA engine keeps running, which panic speech writes into
   (sc_pcm_panic_write). */
static int set_sw(struct snd_pcm_substream *s, struct sc_pcm *p)
{
	struct snd_pcm_sw_params *sw = kzalloc(sizeof(*sw), GFP_KERNEL);
	int err;

	if (!sw)
		return -ENOMEM;
	sw->tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
	sw->period_step = 1;
	sw->avail_min = 1;
	sw->start_threshold = p->period;
	sw->stop_threshold = s->runtime->boundary;
	sw->silence_threshold = 0;
	sw->silence_size = s->runtime->boundary;
	sw->boundary = s->runtime->boundary;
	err = snd_pcm_kernel_ioctl(s, SNDRV_PCM_IOCTL_SW_PARAMS, sw);
	kfree(sw);
	return err;
}

/* ---- the mixer -------------------------------------------------------------------------------- */

/* ALSA's drivers start every control muted, and userspace (alsactl) unmutes them. This early in
   boot there is no userspace: so the outputs' switches that are off, and their volumes that are at
   their least, are opened up, as ALSA's own write path would (snd_ctl_elem_write). A control that
   anything has set already is left as it is, and a mixer or alsactl later sets them all its way. */

static bool is_output(const char *name, const char *kind)
{
	static const char *const outputs[] = { "Master", "PCM", "Speaker", "Headphone", "Front",
					       "Line Out", "Bass Speaker" };
	size_t len;

	for (size_t k = 0; k < ARRAY_SIZE(outputs); k++) {
		len = strlen(outputs[k]);
		if (strncmp(name, outputs[k], len) == 0 && name[len] == ' ' && strcmp(name + len + 1, kind) == 0)
			return true;
	}
	return false;
}

/* Opens up element `index` of kctl if it is an output that is silent; true if it changed. */
static bool open_up(struct snd_kcontrol *kctl, unsigned int index, struct snd_ctl_elem_info *info,
		    struct snd_ctl_elem_value *val)
{
	struct snd_kcontrol_volatile *vd = &kctl->vd[index];
	bool sw = is_output(kctl->id.name, "Playback Switch"), vol = is_output(kctl->id.name, "Playback Volume");
	bool silent = true;

	if ((!sw && !vol) || !(vd->access & SNDRV_CTL_ELEM_ACCESS_WRITE) ||
	    (vd->access & SNDRV_CTL_ELEM_ACCESS_INACTIVE) || !kctl->info || !kctl->get || !kctl->put)
		return false;
	memset(info, 0, sizeof(*info));
	info->id = kctl->id;
	info->id.index += index;
	info->id.numid += index;
	if (kctl->info(kctl, info) < 0 || info->count == 0 || info->count > 64)
		return false;
	if (!(sw ? info->type == SNDRV_CTL_ELEM_TYPE_BOOLEAN : info->type == SNDRV_CTL_ELEM_TYPE_INTEGER))
		return false;
	memset(val, 0, sizeof(*val));
	val->id = info->id;
	if (kctl->get(kctl, val) < 0)
		return false;
	for (unsigned int c = 0; c < info->count; c++)
		silent = silent && (sw ? val->value.integer.value[c] == 0 :
					 val->value.integer.value[c] <= info->value.integer.min);
	if (!silent)
		return false;
	for (unsigned int c = 0; c < info->count; c++)
		val->value.integer.value[c] = sw ? 1 : info->value.integer.min +
			(info->value.integer.max - info->value.integer.min) * 3 / 4;
	return kctl->put(kctl, val) > 0;
}

static void open_up_outputs(struct snd_card *card)
{
	struct snd_ctl_elem_info *info = kmalloc(sizeof(*info), GFP_KERNEL);
	struct snd_ctl_elem_value *val = kmalloc(sizeof(*val), GFP_KERNEL);
	struct snd_kcontrol *kctl;

	if (!info || !val)
		goto out;
	/* notified with the lock held, as snd_ctl_elem_write does: snd_ctl_notify takes another */
	down_write(&card->controls_rwsem);
	list_for_each_entry(kctl, &card->controls, list) {
		for (unsigned int i = 0; i < kctl->count; i++) {
			if (!open_up(kctl, i, info, val))
				continue;
			snd_ctl_notify(card, SNDRV_CTL_EVENT_MASK_VALUE, &info->id);
			pr_info("speakup_clarus: opened up %s\n", info->id.name);
		}
	}
	up_write(&card->controls_rwsem);
out:
	kfree(info);
	kfree(val);
}

static void start_silent(struct sc_pcm *p);

/* ---- finding and opening ---------------------------------------------------------------------- */

static int open_on(struct sc_pcm *p, struct snd_card *card, struct snd_pcm *pcm, unsigned int want)
{
	struct snd_pcm_substream *s = NULL;
	struct file *file;
	int err;

	file = anon_inode_getfile("[speakup_clarus]", &sc_pcm_fops, NULL, O_WRONLY);
	if (IS_ERR(file))
		return PTR_ERR(file);
	err = snd_card_file_add(card, file);
	if (err < 0) {
		fput(file);
		return err;
	}
	file->private_data = card;	/* from now on its release removes it from the card */
	mutex_lock(&pcm->open_mutex);
	err = snd_pcm_open_substream(pcm, SNDRV_PCM_STREAM_PLAYBACK, file, &s);
	mutex_unlock(&pcm->open_mutex);
	if (err < 0)
		goto fail_file;
	err = set_hw(s, p, want);
	if (err >= 0)
		err = set_sw(s, p);
	if (err >= 0)
		err = snd_pcm_kernel_ioctl(s, SNDRV_PCM_IOCTL_PREPARE, NULL);
	if (err >= 0) {
		p->frame_buf = kcalloc(2 * p->period, sizeof(s16), GFP_KERNEL);
		p->silence = kcalloc(2 * p->period, sizeof(s16), GFP_KERNEL);
		if (!p->frame_buf || !p->silence)
			err = -ENOMEM;
	}
	if (err < 0) {
		kfree(p->frame_buf);
		kfree(p->silence);
		p->frame_buf = p->silence = NULL;
		mutex_lock(&pcm->open_mutex);
		snd_pcm_release_substream(s);
		mutex_unlock(&pcm->open_mutex);
		goto fail_file;
	}
	p->card = card;
	p->substream = s;
	p->file = file;
	p->written = 0;
	open_up_outputs(card);
	start_silent(p);
	pr_info("speakup_clarus: playing on card %d (%s), device %d: %u Hz, %u channel(s)\n",
		card->number, card->shortname, pcm->device, p->rate, p->channels);
	return 0;

fail_file:
	fput(file);
	return err;
}

int sc_pcm_open(struct sc_pcm *p, int want_card, int want_device, unsigned int want)
{
	int err = -ENODEV;

	for (int c = 0; c < SNDRV_CARDS; c++) {
		struct snd_card *card;
		struct snd_device *dev;

		if (want_card >= 0 && c != want_card)
			continue;
		card = snd_card_ref(c);
		if (!card)
			continue;
		list_for_each_entry(dev, &card->devices, list) {
			struct snd_pcm *pcm;

			if (dev->type != SNDRV_DEV_PCM || dev->state != SNDRV_DEV_REGISTERED)
				continue;
			pcm = dev->device_data;
			if ((want_device >= 0 && pcm->device != want_device) ||
			    pcm->streams[SNDRV_PCM_STREAM_PLAYBACK].substream_count == 0)
				continue;
			err = open_on(p, card, pcm, want);
			if (err == 0)
				return 0;	/* the card stays referenced while it is open */
		}
		snd_card_unref(card);
	}
	return err;
}

/* ---- playing ---------------------------------------------------------------------------------- */

static int xfer(struct sc_pcm *p, const s16 *buf, snd_pcm_uframes_t frames)
{
	while (frames > 0) {
		snd_pcm_sframes_t n = __snd_pcm_lib_xfer(p->substream, (void *)buf, true, frames, true);

		if (n == -EPIPE) {		/* an xrun all the same: start again */
			int err = snd_pcm_kernel_ioctl(p->substream, SNDRV_PCM_IOCTL_PREPARE, NULL);

			if (err < 0)
				return err;
			p->written = 0;
			continue;
		}
		if (n < 0)
			return (int)n;
		if (n == 0)
			return -EIO;
		buf += n * p->channels;
		frames -= n;
		p->written += n;
	}
	return 0;
}

/* Frames written and not yet played; 0 or less when the device has played everything written and
   gone on with ALSA's silence. */
static snd_pcm_sframes_t queued(struct sc_pcm *p)
{
	snd_pcm_sframes_t delay = 0;

	return snd_pcm_kernel_ioctl(p->substream, SNDRV_PCM_IOCTL_DELAY, &delay) < 0 ? 0 : delay;
}

/* Prepares the stream again and plays a period of silence, which starts it running. */
static void start_silent(struct sc_pcm *p)
{
	snd_pcm_kernel_ioctl(p->substream, SNDRV_PCM_IOCTL_DROP, NULL);
	snd_pcm_kernel_ioctl(p->substream, SNDRV_PCM_IOCTL_PREPARE, NULL);
	p->written = 0;
	xfer(p, p->silence, p->period);
}

int sc_pcm_write(struct sc_pcm *p, const s16 *samples, size_t n)
{
	if (!p->substream)
		return -ENODEV;
	/* After a while of silence the device is past what was written last: what is written now would
	   be played only once the buffer comes round. Start again where the device is. */
	if (queued(p) <= 0)
		start_silent(p);
	if (p->channels == 1)
		return xfer(p, samples, n);
	while (n > 0) {
		size_t k = min_t(size_t, n, p->period);
		int err;

		for (size_t i = 0; i < k; i++)
			p->frame_buf[2 * i] = p->frame_buf[2 * i + 1] = samples[i];
		err = xfer(p, p->frame_buf, k);
		if (err < 0)
			return err;
		samples += k;
		n -= k;
	}
	return 0;
}

u64 sc_pcm_played(struct sc_pcm *p)
{
	snd_pcm_sframes_t q;

	if (!p->substream)
		return 0;
	q = queued(p);
	return q <= 0 ? p->written : p->written - min_t(u64, (u64)q, p->written);
}

void sc_pcm_drop(struct sc_pcm *p)
{
	if (p->substream)
		start_silent(p);
}

void sc_pcm_close(struct sc_pcm *p)
{
	struct snd_pcm *pcm;

	if (!p->substream)
		return;
	pcm = p->substream->pcm;
	snd_pcm_kernel_ioctl(p->substream, SNDRV_PCM_IOCTL_DROP, NULL);
	mutex_lock(&pcm->open_mutex);
	snd_pcm_release_substream(p->substream);
	mutex_unlock(&pcm->open_mutex);
	fput(p->file);			/* sc_file_release removes it from the card */
	snd_card_unref(p->card);
	kfree(p->frame_buf);
	kfree(p->silence);
	memset(p, 0, sizeof(*p));
}

/* ---- at a panic --------------------------------------------------------------------------------- */

/* Nothing here sleeps, locks, allocates or calls the sound driver but for its pointer operation,
   which reads the device's position: at a panic interrupts are off and the other CPUs stopped, and
   whatever they held stays held. The samples go straight into the running stream's DMA buffer, a
   period ahead of where the device reads, and the device plays them as it comes round. */

/* frames from the device's position to `at`, round the buffer */
static snd_pcm_uframes_t ahead(struct snd_pcm_runtime *rt, snd_pcm_uframes_t hw, snd_pcm_uframes_t at)
{
	return (at + rt->buffer_size - hw) % rt->buffer_size;
}

static snd_pcm_uframes_t position(struct snd_pcm_substream *s)
{
	return s->ops->pointer(s) % s->runtime->buffer_size;
}

int sc_pcm_panic_begin(struct sc_pcm *p)
{
	struct snd_pcm_substream *s = p->substream;

	if (!s || !s->runtime || !s->runtime->dma_area || !s->ops->pointer ||
	    !snd_pcm_running(s))
		return -ENODEV;
	p->panic_at = (position(s) + p->period) % s->runtime->buffer_size;
	return 0;
}

/* Waits, spinning, until the device has read far enough that there is room for a frame at
   panic_at. -ETIME if the device has not moved for a fifth of a second. */
static int panic_room(struct sc_pcm *p)
{
	struct snd_pcm_runtime *rt = p->substream->runtime;
	snd_pcm_uframes_t hw = position(p->substream), last = hw;
	unsigned int still = 0;

	while (ahead(rt, hw, p->panic_at) >= rt->buffer_size - p->period) {
		udelay(100);
		hw = position(p->substream);
		if (hw != last) {
			last = hw;
			still = 0;
		} else if (++still > 2000) {
			return -ETIME;
		}
	}
	return 0;
}

static int panic_frames(struct sc_pcm *p, const s16 *samples, size_t n)
{
	struct snd_pcm_runtime *rt = p->substream->runtime;
	s16 *dma = (s16 *)rt->dma_area;

	for (size_t i = 0; i < n; i++) {
		int err = panic_room(p);

		if (err)
			return err;
		for (unsigned int c = 0; c < p->channels; c++)
			dma[p->panic_at * p->channels + c] = samples ? samples[i] : 0;
		p->panic_at = (p->panic_at + 1) % rt->buffer_size;
	}
	wmb();				/* the device reads the buffer by DMA */
	return 0;
}

int sc_pcm_panic_write(struct sc_pcm *p, const s16 *samples, size_t n)
{
	return panic_frames(p, samples, n);
}

void sc_pcm_panic_end(struct sc_pcm *p)
{
	/* the whole buffer silent once the last sample is played, so that it plays nothing more */
	panic_frames(p, NULL, p->substream->runtime->buffer_size);
}
