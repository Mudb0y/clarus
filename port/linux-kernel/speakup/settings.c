// SPDX-License-Identifier: GPL-2.0-only OR MIT
/*
 * settings.c -- the settings speech.efi left for the boot it started: its SpeechSettings variable,
 * volatile, under its protocol's GUID, readable at runtime (speech.efi's include/speech_protocol.h
 * says the format: ASCII, one name=value a line). GRUB's speech module changes them through
 * speech.efi, so they are GRUB's too. Read once, when the module loads.
 */
#include <linux/efi.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/version.h>

#include "speakup_clarus.h"

/* efivar_get_variable, under the efivars lock, from Linux 6.0; before, the runtime service itself */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 13, 0)
MODULE_IMPORT_NS("EFIVAR");
#elif LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0)
MODULE_IMPORT_NS(EFIVAR);
#endif

static efi_char16_t settings_name[] = L"SpeechSettings";
static efi_guid_t settings_guid = EFI_GUID(0xb6dd359e, 0x1720, 0x48ed,
					   0x90, 0x5f, 0xcb, 0x3c, 0x7a, 0x60, 0xe5, 0x2f);

enum { SETTINGS_MAX = 2048 };

/* speech.efi's parameter names (its engine_info.parameters) and Clarus's parameters */
static const struct {
	const char *name;
	clarus_param param;
} names[] = {
	{ "rate", CLARUS_PARAM_RATE }, { "pitch", CLARUS_PARAM_PITCH },
	{ "volume", CLARUS_PARAM_VOLUME }, { "pitch-range", CLARUS_PARAM_PITCH_RANGE },
	{ "text-mode", CLARUS_PARAM_TEXT_MODE }, { "gender", CLARUS_PARAM_GENDER },
	{ "head-size", CLARUS_PARAM_HEAD_SIZE }, { "roughness", CLARUS_PARAM_ROUGHNESS },
	{ "breathiness", CLARUS_PARAM_BREATHINESS }, { "read-years", CLARUS_PARAM_READ_YEARS },
	{ "abbreviations", CLARUS_PARAM_ABBREVIATIONS },
	{ "builtin-dictionary", CLARUS_PARAM_BUILTIN_DICTIONARY },
	{ "clarity", CLARUS_PARAM_CLARITY }, { "wideband", CLARUS_PARAM_WIDEBAND },
};

static void take(struct sc_boot *b, char *name, char *value)
{
	if (strcmp(name, "language") == 0) {
		strscpy(b->language, value, sizeof(b->language));
		return;
	}
	if (strcmp(name, "voice") == 0) {
		strscpy(b->voice, value, sizeof(b->voice));
		return;
	}
	for (size_t k = 0; k < ARRAY_SIZE(names); k++) {
		int v;

		if (strcmp(name, names[k].name) != 0 || kstrtoint(value, 10, &v) != 0)
			continue;
		b->has[names[k].param] = true;
		b->value[names[k].param] = v;
	}
}

static int read_variable(char *buf, unsigned long *size)
{
	u32 attr;
	efi_status_t st;

	if (!efi_enabled(EFI_RUNTIME_SERVICES))
		return -ENOENT;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0)
	if (efivar_lock() != 0)
		return -ENOENT;
	st = efivar_get_variable(settings_name, &settings_guid, &attr, size, buf);
	efivar_unlock();
#else
	if (!efi.get_variable)
		return -ENOENT;
	st = efi.get_variable(settings_name, &settings_guid, &attr, size, buf);
#endif
	return st == EFI_SUCCESS ? 0 : -ENOENT;
}

int sc_boot_read(struct sc_boot *b)
{
	unsigned long size = SETTINGS_MAX - 1;
	char *buf = kmalloc(SETTINGS_MAX, GFP_KERNEL);
	char *line, *rest;
	int err;

	memset(b, 0, sizeof(*b));
	if (!buf)
		return -ENOMEM;
	err = read_variable(buf, &size);
	if (err == 0) {
		buf[min_t(unsigned long, size, SETTINGS_MAX - 1)] = '\0';
		rest = buf;
		while ((line = strsep(&rest, "\n")) != NULL) {
			char *eq = strchr(line, '=');

			if (!eq)
				continue;
			*eq = '\0';
			take(b, strim(line), strim(eq + 1));
		}
		pr_info("speakup_clarus: speech.efi's settings: %s, voice %s\n",
			b->language[0] ? b->language : "(no language)", b->voice[0] ? b->voice : "(none)");
	}
	kfree(buf);
	return err;
}
