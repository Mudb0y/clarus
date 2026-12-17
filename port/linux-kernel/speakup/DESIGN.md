# speakup_clarus: speech for Linux from the first moments of boot

A Linux kernel module that is a Speakup synthesizer: Speakup reads the
console, and this module speaks what it reads, with Clarus, through ALSA. It
speaks the initramfs, the emergency shell, a failing `init=`, and the panic
that follows one, before any userspace screen reader can run, and hands the
sound card to userspace when one starts.

It is built with DKMS on any distribution, or into the kernel by a patch,
from the same sources. Everything in it is C compiled by the kernel's own
build, so every security mitigation the kernel is configured with applies to
it.

## 1. What it is made of

| Part | What it does |
|---|---|
| Speakup (in mainline Linux) | Reads the console: boot messages, the emergency shell, everything on a virtual terminal. Puts the text in its synth buffer for the synthesizer. |
| `speakup_clarus` | The synthesizer driver: takes Speakup's text, synthesizes it, plays it. |
| Clarus, with its kernel port (`port/linux-kernel`) | The engine: C11, MIT, compiled into the module. |
| ALSA (in mainline Linux) | The sound card, whichever it is: HD Audio, USB, SOF and SoundWire, with all of Linux's own drivers and quirks. |

The module's files, in `port/linux-kernel/speakup/`:

| File | What it holds |
|---|---|
| `main.c` | The synthesizer: Speakup's driver structure, its variables, the thread, flushing, indexes, handover, the module parameters. |
| `voice.c` | The engine: Speakup's text and commands into Clarus, Speakup's 0–9 scales into Clarus's units. |
| `pcm.c` | The sound card: finding, opening and setting up a playback PCM from inside the kernel, the continuous stream, and the panic writer. |
| `panic.c` | The panic notifier and its engine (section 6). |
| `settings.c` | speech.efi's settings, from its EFI variable (section 7). |
| `Kbuild.speakup` | The module's objects and the Speakup headers it builds with (section 2). |
| `dist/` | The init system units, the initramfs integrations and the NixOS module (sections 9 and 10). |

## 2. Building

Clarus's `zig build kernel-src` writes the module's whole source tree: the
engine, the languages chosen with `-Dlangs=...` (their data already compiled
to C), the kernel port, this module, the self-test and the tools. Nothing in it
needs Zig or a host tool. The nightly release carries it as
`clarus-nightly-kernel-src.tar.gz`. `make KDIR=...` in it builds
`speakup_clarus.ko` and the self-test `clarus_selftest.ko` (`CLARUS_SELFTEST=n`
leaves the self-test out).

The module includes Speakup's own headers (`spk_priv.h`, `speakup.h` and the
headers they include), which are in Speakup's directory of the kernel source,
`drivers/accessibility/speakup/`, and not among a kernel's installed headers.
`Kbuild.speakup` uses them from the kernel tree it builds against, when that
tree is a full source tree. A distribution's headers package has no copy, so
`port/linux-kernel/tools/fetch-speakup-headers.sh` (which `make` runs first)
fetches that release's files from kernel.org's stable tree into
`speakup-headers/<release>/`; `SPEAKUP_SRC=` names another copy. The module is
always built against the headers of the kernel it is for, never against a copy
of its own.

### DKMS

`make dkms VERSION=...` writes the DKMS package (`dkms/speakup-clarus-<version>`):
the tree and a `dkms.conf` whose pre-build step fetches the Speakup headers for
the kernel being built for. DKMS then builds it against each installed kernel
with that kernel's Kbuild: its compiler, flags and configuration.

`port/linux-kernel/tools/install.sh`, run as root, does the rest: the DKMS
package, built for every installed kernel with its headers (`KERNELS=` names
them instead), the handover unit for the init system (section 9), the
initramfs integration for the initramfs tool (section 10), and new initramfs
images. `install.sh --uninstall` takes it all away.

### Built into the kernel

`port/linux-kernel/tools/make-kernel-patch.sh <linux tree>` copies the tree
into `drivers/accessibility/speakup/clarus/`, with its own Kbuild and its own
Kconfig entry `SPEAKUP_SYNTH_CLARUS` (tristate; it depends on `SPEAKUP`,
`SND_PCM` and a little-endian kernel, 32-bit or 64-bit). Set it to `m` or `y`.

The script is meant to work on any kernel from 5.10 on, without a patch per
version. It changes Speakup's own files by one marked line each, found by what
the files say rather than by line number:
- Speakup's Kconfig sources the entry before its `endif # SPEAKUP`, else
  before its `endmenu`, else at its end. Since the entry depends on `SPEAKUP`
  itself, any of those places is correct.
- Speakup's Makefile gains `obj-$(CONFIG_SPEAKUP_SYNTH_CLARUS) += clarus/`.

Running it again changes nothing but the sources. `--remove` restores the
tree exactly, and `--diff` writes the same change as a patch for `patch -p1`.
What differs between kernel versions in the C is handled there, by
`LINUX_VERSION_CODE`. All three modes, and the directory compiling in-tree as
`y` and `m`, have been checked on each of the kernels in section 11.

Built in, speech can start when Speakup initialises, before any initramfs
exists, provided Speakup, ALSA and the sound card's driver are built in too
(`SPEAKUP=y`, `SND=y`, `SND_HDA_INTEL=y` or the card's driver), and with it
whatever the codec sits on (its I2C, SPI or SoundWire controller, its pin
controller, its multi-function core). Firmware the card needs can stay in the
initramfs, which the initramfs integrations (section 10) fill with what
built-in drivers declare: the firmware loader waits for the initramfs to be
unpacked (`wait_for_initramfs`), and built-in drivers probe after it is
scheduled. `EXTRA_FIRMWARE` serves a kernel booted without one.
`make-kernel-patch.sh --builtin <tree>` sets a tree's `.config` that way: the
drivers the initramfs integrations take (section 10) are built in instead,
except ISA's, which built in would probe I/O ports at every boot, and
`make olddefconfig` keeps as modules those that depend on a module outside
them (a GPU's HDMI audio, a Chromebook's embedded controller, Qualcomm's
SLIMbus). `make-kernel-patch.sh --check <.config>` reports which of those a
configuration lacks.

## 3. The Clarus kernel port

`port/linux-kernel/README` describes it. In short:

- **The C library surface:** `port/linux-kernel/include` supplies the C
  headers under their own names, each function mapped onto the kernel's own
  equivalent: `string.h` onto `linux/string.h`, `snprintf` onto the kernel's,
  `malloc` and the rest onto `kvmalloc`/`kvrealloc`/`kvfree`, C11 atomics onto
  `atomic_t`. What the kernel lacks, Clarus's kernel build does without
  (`strncpy` is `strscpy_pad` there).
- **No floating point.** All of Clarus computes in integers, with
  `src/base/fxmath.h` standing in for `<math.h>`, so nothing needs
  `kernel_fpu_begin()`, which cannot be used in panic context.
- **A bounded stack.** No frame reaches 1024 bytes (2048 under KASAN, whose
  redzones grow every frame), and no recursion deepens with its input. Large
  temporaries come from the engine's scratch stack, allocated when the engine
  is made.
- **Memory** for the panic engine (section 6) comes from a pool reserved when
  the module loads: `clarus_kernel_pool_begin` and `_end`.
- **Unloading:** `clarus_kernel_release` frees the languages' unpacked data,
  which Clarus otherwise keeps for as long as it is loaded.

## 4. Text in, audio out

One kernel thread, `speakup_clarus`, owns the engine.

1. Speakup puts the text in its synth buffer, as for its software
   synthesizer, with commands among it (`\x01`, an optional sign, a number
   and a letter: a variable, or an index), and wakes `speakup_event`. The
   thread waits on that, takes what the buffer holds, a phrase at a time, and
   applies the commands as it meets them.
2. The thread gives the text to Clarus, which synthesizes on the thread and
   hands back each block of samples.
3. The thread writes the block to the PCM (`__snd_pcm_lib_xfer`, as ALSA's OSS
   emulation does), which sleeps while the buffer is full.
4. Speakup's flush (a key pressed) clears its buffer and sets
   `speakup_info.flushing`. The thread notices it at the next block, cancels
   the utterance, drops what the card has queued (`SNDRV_PCM_IOCTL_DROP`, then
   `PREPARE`), and waits for text again.
5. Speakup's indexes (its say-all asks which has been spoken) become Clarus
   marks, which arrive with the audio before them. The thread notes where in
   the stream each falls and answers `get_index` with the last one the device
   has played (from `SNDRV_PCM_IOCTL_DELAY`). The module parameter `index`
   shows it too.

Speakup's voice variables appear, as for every Speakup synthesizer, under
`/sys/accessibility/speakup/clarus/`: `rate`, `pitch`, `inflection` (the pitch
range), `vol`, `voice` (Clarus's voices of the language) and `punct`. Each is
Speakup's 0–9 scale onto Clarus's parameters (`voice.c`).

## 5. The sound card

### Finding it

The thread plays through the first PCM playback device that will play, or
the one the module parameters `card` and `device` name. Sound drivers often
probe after the module loads, so until it finds one the thread looks again
every half second; Speakup's text waits in its buffer meanwhile, and is
spoken once a card is there. If the card goes away (unplugged, or its driver
unbound), the thread lets it go and looks again.

### Opening it

The PCM is opened as ALSA's OSS emulation opens one from inside the kernel
(`snd_pcm_open_substream`), with an anonymous file (`anon_inode_getfile`)
registered with the card to carry the open, since no device node is involved:
this works before `/dev` exists. The file's release removes it from the card,
so a card disconnected while open is let go of in ALSA's own order.

It is set up with ALSA's own parameter refinement (`snd_pcm_hw_refine` and
the interval helpers): 16-bit, mono where the device has it, else stereo with
each sample doubled, at the rate the module parameter `sample_rate` asks for
(48000) or the nearest the device has. Periods are about 20 ms, four to the
buffer. The mixer's playback switches and volumes (`Master`, `PCM`,
`Speaker`, `Headphone` and others) are turned on, at three quarters of their
range, since a card is muted until userspace sets it up.

The stream runs continuously, playing silence when there is nothing to say,
as speech.efi's does: the stop threshold and the silence fill are ALSA's
boundary, so the stream never stops on underrun. That keeps the DMA engine
running, which section 6 relies on.

## 6. Speaking a panic

The driver registers on the panic notifier chain (the module parameter
`panic_speech`, on by default). At a panic the other processors are stopped,
interrupts are off, and the thread may have been stopped in the middle of an
utterance, holding its engine. So the panic path uses only what was set aside
for it when the module loaded:

- a second Clarus engine, made at load, with an 8 MB pool reserved for what
  it allocates while speaking;
- the running PCM's DMA buffer (`runtime->dma_area`) and the driver's
  `pointer` operation, which reads the hardware position without sleeping.

It synthesizes `Kernel panic.` and the panic's message, and writes the samples
into the DMA buffer just ahead of the hardware position, so that the
still-running DMA engine plays them, spinning while it waits for room. It
gives up if the position stops moving. It is best effort: a panic in the sound
driver itself, or before the card is open, is silent.

## 7. Settings from the firmware

speech.efi records its settings (the language, the voice, and each parameter
in Clarus's units), whenever they change, in the EFI variable `SpeechSettings`
under its protocol's GUID (`b6dd359e-1720-48ed-905f-cb3c7a60e52f`): volatile,
readable at runtime, as `name=value` lines of ASCII. GRUB's speech module
changes them through the protocol, so they are GRUB's settings too. Volatile
variables last until the next reset, so Linux finds the settings of the boot
it came from.

The module reads the variable when it loads (through `efivar_get_variable`,
or `efi.get_variable` before Linux 6.0) and starts with that language and
voice, Speakup's variables set to the nearest of their 0–9 steps, and Clarus's
reading parameters as they were. Speakup's variables override it afterwards;
the module parameter `language` overrides the language.

## 8. Security mitigations

Every part of the module is C compiled by the kernel's Kbuild, with the
kernel's compiler and configuration:

- **objtool** validates it, as all kernel code, and produces what the
  mitigations below need (return sites, retpoline sites, IBT seal lists, ORC
  unwind data).
- **IBT:** every indirect branch target gets its `ENDBR`; IBT stays on.
- **Retpolines and return thunks** (`MITIGATION_RETPOLINE`,
  `MITIGATION_RETHUNK`, `MITIGATION_SLS`) are applied to it.
- **The stack protector, FORTIFY_SOURCE, zeroed stacks**, **KASAN, UBSAN,
  KFENCE, lockdep and kmemleak** work on it as on any kernel code (section 11
  says which have been tried).
- **kCFI** applies when the kernel is built with Clang and `CFI_CLANG`.

There are no pre-built objects, no code from another compiler, and no window
where a mitigation is turned off.

## 9. Handing over to userspace

The module gives up the sound card on either of two signals. Neither names
a program.

1. **Speakup changes synthesizer.** A screen reader that runs through
   Speakup (espeakup, for example) selects its own synthesizer when it
   starts. Speakup then calls this driver's `release`.
2. **The handover switch,** `/sys/module/speakup_clarus/parameters/handover`,
   for screen readers that do not use Speakup (fenrir, Orca). Writing `1`
   to it hands over; writing `0` takes the card back.

Handing over cancels speech and closes the PCM, so userspace (PipeWire,
PulseAudio, a screen reader using ALSA directly) can open it. Selecting
`clarus` as Speakup's synthesizer again opens the card again.

When the switch is written is the system's choice. The module ships a
systemd unit that writes it once the system is starting its logins
(`dist/systemd`): `After=basic.target`,
`Before=getty-pre.target display-manager.service systemd-user-sessions.service`,
wanted by `multi-user.target`, and that writes `0` again when it stops: at
shutdown, and when the system is isolated to `rescue.target` or
`emergency.target`, so those shells get speech back.

The unit keeps systemd's default dependencies, which make it require
`sysinit.target`. `sysinit.target` conflicts with `emergency.target`, so a
boot that fails into emergency mode (a unit's `OnFailure=emergency.target`)
cancels the unit with it, and the emergency shell keeps speech; a rescue boot
never pulls in `multi-user.target`. Both were tested: an fstab entry for a
missing device leaves the card with speakup_clarus in the emergency shell,
and a normal boot hands it over before the login prompts. The same is
shipped for OpenRC (`dist/openrc`) and as a plain script for other init
systems (`dist/sh`).

## 10. Distributions

Nothing in the module or speech.efi knows about a distribution. What differs
between them is how a module reaches the initramfs, so the package carries
the integration for each (`dist/`), each adding `speakup`, `speakup_clarus`,
and the sound drivers the machine uses (with their firmware), and loading
`speakup_clarus` first. Each takes the same classes of drivers, as the tool
selects them (the machine's in a host-only image, all of them in a generic
one):

- every sound driver (`sound/`);
- what codecs sit on, which no codec driver depends on by symbol, so that no
  tool brings it by dependency: the I2C and SPI controllers
  (`drivers/i2c/busses`, `drivers/spi`), SoundWire (`drivers/soundwire`), the
  pin controllers that carry codecs' reset and jack lines (`drivers/pinctrl`),
  and the multi-function cores whose functions include a codec or such a
  controller, such as Cirrus's, Wolfson's and Intel's LPSS (`drivers/mfd`);
- the firmware each declares: the tools take a module's from its file, and
  the integrations take a built-in driver's from the kernel's
  `modules.builtin.modinfo`;
- Sound Open Firmware's DSP firmware and topologies, files and the links
  that name many of them, wherever a vendor keeps them (`*/sof*`), when SOF
  drivers are in the image or built in: SOF's drivers load them without
  declaring them, and a probe without them would leave the card unbound for
  the whole session.

The tools:


- **dracut** (Fedora, openSUSE, others): the dracut module
  `90speakup-clarus`, loading it from its first cmdline hook.
- **mkinitcpio** (Arch): the hook `speakup-clarus`, loading it as an early
  hook, or through `modules-load.d` with the systemd hook. It adds drivers as
  the `block` hook adds storage drivers (`add_checked_modules`): the
  machine's after `autodetect`, every one without it, as in a live ISO's
  generic image.
- **initramfs-tools** (Debian, Ubuntu): a hook and an `init-top` script.
- **NixOS:** a package and a module (`dist/nixos`), with
  `boot.extraModulePackages` and `boot.initrd.kernelModules`.

## 11. Tests

`port/linux-kernel/tests` boots a kernel in QEMU with an initramfs of its own
(`init.c`, which runs a scenario script) and an Intel HD Audio device whose
output is recorded. `qemu-run.py` fails a run on any oops, warning, KASAN,
UBSAN or lockdep report, or leak kmemleak finds; `wav-speech.py` shows where
the recording has speech. The scenarios:

- `selftest`: the engine's samples against the hosted library's
  (`expected-selftest.txt`);
- `features`: speaking, flushing, indexes, both kinds of handover, Speakup
  switched to its software synthesizer and back, then a panic, spoken;
- `torture`: random bytes and malformed commands, storms of flushes,
  variable writes (out of range too), handovers and synthesizer switches,
  the card's driver unbound while playing, six writers at once, unloading
  while speaking, allocations failed in the thread and while loading (fault
  injection), and the self-test after all of it;
- `panic-idle` and `panic-speaking`: a panic with the card silent, and in the
  middle of an utterance;
- `efi-settings`: speech.efi's variable as the module reads it.

`run-matrix.sh` builds the module against each kernel `fetch-mainline.sh`
fetches (Ubuntu's mainline builds) with every warning an error, and runs the
scenarios on it.

So far:

- Built and run on Linux 7.4-rc7, 7.3.9, 7.3.8, 6.18.68, 6.12.122, 6.6.165,
  6.1.195, 5.15.227 and 5.10.276.
- Run under a kernel with KASAN, UBSAN, KFENCE, lockdep, the atomic-sleep
  checks, kmemleak and fault injection, built in-tree by
  `make-kernel-patch.sh`.
- Installed by `install.sh` on Arch and booted, through mkinitcpio, with the
  systemd unit handing over.
- Booted through dracut.
- Booted from GRUB with speech.efi, OVMF and the settings variable.
- Built by NixOS's package.

Not yet tried: initramfs-tools on Debian or Ubuntu, OpenRC, kCFI (Clang), LTO,
and real hardware.

## 12. What it does not cover

- As a module: anything before the initramfs loads it, such as a kernel that
  cannot find its initramfs. Built in (section 2), only what happens before
  Speakup and the sound driver initialise.
- A panic before the sound card is open, or inside the sound driver.
- Machines whose sound card needs firmware the initramfs lacks.
- Big-endian kernels (Clarus's packs are little-endian, read in place).
