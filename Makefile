# Clarus -- build.
#
# Everything runs inside the dev shell; outside it there is no compiler:
#     nix develop -c make            build the library, the command-line program and the tools
#     nix develop -c make check      build and run every test
#     nix develop -c make ECI=1      the same, with the deprecated ECI compatibility library too
#
# The build is non-recursive and takes whatever exists: adding a source file, a test, a table
# generator, a data file, a data-compiler back end or a whole language to the directory it belongs
# in builds and runs it without editing a list here. Every path is relative to the directory make
# is run in, which is the top of a checkout. docs/DESIGN.md describes the targets.

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

# ---- configuration ---------------------------------------------------------------------------

CONFIG ?= release
# The languages a full build has, in the order eciGetAvailableLanguages answers; the first is the
# default.
LANG_ORDER := enus engb dede eses esus frfr frca itit plpl jajp fifi ptbr kokr zhcn zhtw
# The languages of this build: by default every language of that list that has a lang/<tag>/module.mk.
# A language joins the build by having that file; nothing here is edited to add one.
LANGS  ?= $(foreach l,$(LANG_ORDER),$(if $(wildcard lang/$(l)/module.mk),$(l)))
override LANGS := $(strip $(LANGS))
# Set WERROR=1 to make every warning an error (CI does).
WERROR ?=
# Tests that may not skip. Empty: a skip with an accepted reason is a skip. 1: no test may skip.
# Otherwise a list of path fragments: a test whose path holds one of them may not skip.
STRICT ?=
# A name for a build made with other flags: it gets a build directory of its own.
#   make VARIANT=broken CFLAGS=-DCLARUS_PLANT=3
VARIANT ?=
# A platform other than the host's ELF one: mk/target-<name>.mk is read and may set CC, flags,
# EXTRA_CORE_SRCS and the rules for the libraries (it then defines CLARUS_TARGET_LIBCLARUS, and
# CLARUS_TARGET_LIBECI for the ECI library).
TARGET ?=
# Seconds a single test may run before `make check` counts it as failed (tests/run.sh).
TEST_TIMEOUT ?= 120
# Set ECI=1 to build the ECI compatibility layer as well: libeci.so.1 (include/eci.h), its tests
# and clarus-events. It is deprecated, off by default, and will be removed; new code uses
# libclarus (include/clarus.h).
ECI ?=

HOSTCC ?= $(CC)
B      := build/$(CONFIG)$(if $(strip $(VARIANT)),-$(strip $(VARIANT)))

# -fno-sanitize-recover: undefined behaviour ends the test with a failure instead of a message.
# -U_FORTIFY_SOURCE: a toolchain that turns fortification on warns about it in every file at -O0.
# -DCLARUS_SANITIZE_<what>: says in the source which sanitiser watches this build, for the two things
# that have to know: a thread's stack is four times as large under one (base/thread.h), and the
# test of the sanitisers themselves expects the fault it commits to be caught
# (tests/unit/t_base_sanitize.c). No compiler has a macro of its own for all three.
OPT_release := -Os -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fmerge-all-constants
OPT_debug   := -O0 -g -U_FORTIFY_SOURCE
OPT_asan    := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer \
               -DCLARUS_SANITIZE_ADDRESS -DCLARUS_SANITIZE_UNDEFINED
OPT_tsan    := -O1 -g -fsanitize=thread -DCLARUS_SANITIZE_THREAD
OPT_cov     := -O0 -g -U_FORTIFY_SOURCE --coverage
LDOPT_release := -Wl,--gc-sections -Wl,-O1 -Wl,--strip-all
LDOPT_debug   :=
LDOPT_asan    :=
LDOPT_tsan    :=
LDOPT_cov     :=
ifeq ($(origin OPT_$(CONFIG)),undefined)
$(error CONFIG must be release, debug, asan, tsan or cov (got "$(CONFIG)"))
endif
ifeq ($(strip $(LANGS)),)
$(error no language to build: LANGS is empty and no lang/<tag>/module.mk exists)
endif

WARN     := -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wvla
# Stack frame budget (omitted under the sanitisers, which enlarge frames).
ifeq ($(filter asan tsan,$(CONFIG)),)
WARN     += -Wframe-larger-than=8192
endif
STD      := -std=c11 -D_POSIX_C_SOURCE=200809L
SAN      := $(filter -fsanitize=% -fno-sanitize-recover=% --coverage,$(OPT_$(CONFIG)))
# -ffp-contract=off: the few places that compute in double (table generators; the rate converter's
# weights) must give the same integers on every host, so no multiply-add is ever fused.
CFLAGS_ALL := $(STD) $(WARN) $(OPT_$(CONFIG)) -ffp-contract=off -fPIC -fvisibility=hidden $(if $(WERROR),-Werror) $(CFLAGS)
HOSTCFLAGS := $(STD) $(WARN) -O2 -ffp-contract=off $(if $(WERROR),-Werror) $(CFLAGS)
INC_CORE := -Iinclude -Isrc
INC_PUBLIC := -Iinclude
INC_LANG :=
LIBS     := -lm -lpthread
EXTRA_CORE_SRCS :=

ifneq ($(strip $(TARGET)),)
include mk/target-$(strip $(TARGET)).mk
endif

# ---- what there is to build ------------------------------------------------------------------

# A language's module.mk states build facts about it; today one: LANG_SHARED_<tag>, the
# directories under lang/ whose src/ it shares with other languages.
-include $(foreach l,$(LANGS),lang/$(l)/module.mk)
PACK_NONEMPTY := $(foreach l,$(LANGS),$(if $(wildcard lang/$(l)/data/*.tsv lang/$(l)/data/*.clm lang/$(l)/data/*.dict),$(l)))
PACK_EMPTY    := $(filter-out $(PACK_NONEMPTY),$(LANGS))
lang_dirs = $(sort $(1) $(foreach l,$(1),$(LANG_SHARED_$(l))))
lang_objs = $(patsubst %.c,$(B)/obj/%.o,$(foreach l,$(call lang_dirs,$(1)),$(wildcard lang/$(l)/src/*.c))) \
            $(foreach l,$(filter $(PACK_EMPTY),$(1)),$(B)/obj/gen/pack_$(l).o)

# A language's own sources include the headers of the directories it shares by bare name
# (#include "en.h"), so each lang/<tag>/src object is compiled with -Ilang/<d>/src for every <d>
# of LANG_SHARED_<tag>. A shared directory's own sources find their headers beside them.
define LANG_INC_RULE
$$(B)/obj/lang/$(1)/src/%.o: INC_LANG := $$(foreach d,$$(LANG_SHARED_$(1)),-Ilang/$$(d)/src)
endef
$(foreach l,$(LANGS),$(eval $(call LANG_INC_RULE,$(l))))

# The engine core: everything below the public interfaces. src/levels is for tools and tests only.
CORE_DIRS := base seam synth resample pack units utt lang text model ssml engine
COMMON_SRCS := $(foreach d,$(CORE_DIRS),$(wildcard src/$(d)/*.c)) $(EXTRA_CORE_SRCS)
DEV_SRCS  := $(wildcard src/levels/*.c)
API_SRCS  := $(wildcard src/api/*.c)
ECI_SRCS  := $(wildcard src/eci/*.c)

# Table generators: every tools/gen/gen_<name>.c is a host program that prints one C source file;
# the build runs it and compiles what it printed into the core.
GENTAB_BINS := $(patsubst tools/gen/%.c,$(B)/host/%,$(wildcard tools/gen/gen_*.c))
GENTAB_SRCS := $(patsubst tools/gen/%.c,$(B)/gen/%.c,$(wildcard tools/gen/gen_*.c))
GENTAB_OBJS := $(patsubst tools/gen/%.c,$(B)/obj/gen/%.o,$(wildcard tools/gen/gen_*.c))
.SECONDARY: $(GENTAB_SRCS)

COMMON_OBJS := $(COMMON_SRCS:%.c=$(B)/obj/%.o) $(GENTAB_OBJS)
CORE_OBJS := $(COMMON_OBJS) $(call lang_objs,$(LANGS)) $(B)/obj/gen/packs_bundle.o $(B)/obj/gen/lang_registry.o
DEV_OBJS  := $(DEV_SRCS:%.c=$(B)/obj/%.o)
API_OBJS  := $(API_SRCS:%.c=$(B)/obj/%.o)
ECI_OBJS  := $(ECI_SRCS:%.c=$(B)/obj/%.o)

# cli/*.c are programs over libclarus; cli/eci/*.c are programs over the ECI layer (ECI=1).
CLI_BINS  := $(patsubst cli/%.c,$(B)/%,$(wildcard cli/*.c))
ECI_CLI_BINS := $(patsubst cli/eci/%.c,$(B)/%,$(wildcard cli/eci/*.c))
DEV_BINS  := $(patsubst tools/dev/%.c,$(B)/tools/%,$(wildcard tools/dev/*.c))
DATAC     := $(B)/host/clarus-datac
# The data compiler holds the engine's own feature schema, pack format and model evaluator, so
# that it checks a model against exactly what the library will evaluate it with.
# Those three sources, and the back ends, may use src/base (the layer rule allows it), so the
# base library is compiled into the host tool too, less its two platform files (threads and low
# memory), which a compiler of data files has no use for.
DATAC_BASE := $(filter-out src/base/thread.c src/base/low32.c,$(wildcard src/base/*.c))
DATAC_SRCS := $(wildcard tools/datac/*.c src/pack/*.c) src/model/feat_schema.c src/seam/frame.c $(DATAC_BASE)
# A back end includes the header of the section it compiles, wherever that lives (seam/frame.h,
# text/dict*.h, text/lex*.h ...), so the compiler is rebuilt when any header of src/ changes.
DATAC_HDRS := $(wildcard tools/datac/*.h src/*/*.h)
# Fixture packs for tests: every tests/vectors/<module>/packs/<name>/ holding data files is
# compiled by clarus-datac into $(B)/tests/packs/<module>-<name>.pack, a pack as a file, which a
# test opens by that path under the build directory it is given.
FIXTURE_DIRS  := $(patsubst %/,%,$(sort $(dir $(wildcard tests/vectors/*/packs/*/*.tsv \
                   tests/vectors/*/packs/*/*.clm tests/vectors/*/packs/*/*.dict))))
fixture_pack   = $(B)/tests/packs/$(word 3,$(subst /, ,$(1)))-$(notdir $(1)).pack
FIXTURE_PACKS := $(foreach d,$(FIXTURE_DIRS),$(call fixture_pack,$(d)))
# Unit tests: every tests/unit/t_*.c.
UNIT_TESTS := $(patsubst tests/unit/%.c,$(B)/tests/unit/%,$(wildcard tests/unit/t_*.c))
# Interface tests: tests/api/t_*.c over libclarus; tests/eci/t_*.c over libeci (ECI=1).
API_TESTS  := $(patsubst tests/api/%.c,$(B)/tests/api/%,$(wildcard tests/api/t_*.c))
ECI_TESTS  := $(patsubst tests/eci/%.c,$(B)/tests/eci/%,$(wildcard tests/eci/t_*.c))
# Tests that are scripts: the structure checks, any tests/*/t_<name>.sh, and any
# tests/vectors/<module>/t_<name>.sh. Those of the ECI layer run only in a build that has it.
ECI_SCRIPT_TESTS := tools/dev/check-exports.sh tests/cli/t_events.sh tests/cli/t_session.sh \
                    tests/cli/t_recode.sh tests/selfhash/t_twopaths.sh
SCRIPT_TESTS := $(sort $(wildcard tools/dev/check-*.sh) $(wildcard tests/*/t_*.sh) \
                  $(wildcard tests/vectors/*/t_*.sh))
ifeq ($(strip $(ECI)),)
SCRIPT_TESTS := $(filter-out $(ECI_SCRIPT_TESTS),$(SCRIPT_TESTS))
ECI_TESTS :=
ECI_CLI_BINS :=
endif

# libclarus.so.1 is the library; the two archives are internal to the tree (the core, and the
# level files the developer tools and unit tests use).
LIBCLARUS     := $(B)/libclarus.so.1
LIBCORE       := $(B)/libclarus-core.a
LIBCLARUSDEV  := $(B)/libclarusdev.a
LIBECI     := $(B)/libeci.so.1

.PHONY: all lib cli tools speechd check clean help FORCE

all: lib cli tools

lib:   $(LIBCLARUS) $(if $(strip $(ECI)),$(LIBECI))
cli:   $(CLI_BINS) $(ECI_CLI_BINS)
tools: $(DEV_BINS) $(DATAC) $(GENTAB_BINS)

# ---- objects ----------------------------------------------------------------------------------

$(B)/obj/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(INC_CORE) $(INC_LANG) $(CFLAGS_ALL) -MMD -MP -c $< -o $@

$(B)/obj/gen/%.o: $(B)/gen/%.c
	@mkdir -p $(@D)
	$(CC) $(INC_CORE) $(CFLAGS_ALL) -MMD -MP -c $< -o $@

$(API_OBJS): CFLAGS_ALL += -DCLARUS_BUILDING_LIBRARY
$(ECI_OBJS): CFLAGS_ALL += -DECI_BUILDING_LIBRARY

# ---- generated sources -------------------------------------------------------------------------

$(B)/gen:
	@mkdir -p $@

# The registry follows LANGS; rewritten only when its content would change.
$(B)/gen/lang_registry.c: FORCE | $(B)/gen
	@tools/dev/gen-registry.sh $(LANGS) > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

# The version scripts are generated from the lists of the exported names.
$(B)/gen/clarus.map: src/api/exports.txt tools/dev/gen-map.sh | $(B)/gen
	@tools/dev/gen-map.sh $< CLARUS_1 > $@
$(B)/gen/eci.map: src/eci/exports.txt tools/dev/gen-map.sh | $(B)/gen
	@tools/dev/gen-map.sh $< > $@

# A generated table: run the generator, keep what it printed.
$(B)/gen/gen_%.c: $(B)/host/gen_% | $(B)/gen
	$< > $@

# The data compiler's back ends: one tools/datac/kind_<name>.c per kind of data file, found by
# name and listed for the compiler's dispatch table.
$(B)/gen/datac_kinds.inc: FORCE | $(B)/gen
	@tools/dev/gen-datac-kinds.sh > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

# The list of objects an archive is made of, rewritten only when the list changes. An archive
# depends on its list, so a source file that was removed or renamed leaves no object behind in it.
define OBJLIST_RULE
$$(B)/gen/$(1).objs: FORCE | $$(B)/gen
	@printf '%s\n' $$($(2)) > $$@.tmp
	@if cmp -s $$@.tmp $$@; then rm -f $$@.tmp; else mv $$@.tmp $$@; fi
endef
$(eval $(call OBJLIST_RULE,core,CORE_OBJS))
$(eval $(call OBJLIST_RULE,dev,DEV_OBJS))

# A language's pack: compiled from its data files by clarus-datac, or empty while it has none.
# Non-empty packs are compiled in parallel to .pack files and bundled into one deduplicated pool.
define PACK_RULE
DATA_$(1) := $$(sort $$(wildcard lang/$(1)/data/*.tsv lang/$(1)/data/*.clm lang/$(1)/data/*.dict))
ifeq ($$(DATA_$(1)),)
$$(B)/gen/pack_$(1).c: tools/dev/gen-empty-pack.sh | $$(B)/gen
	@tools/dev/gen-empty-pack.sh $(1) > $$@
else
$$(B)/gen/pack_$(1).pack: $$(DATA_$(1)) $$(DATAC) | $$(B)/gen
	$$(DATAC) -o $$@ $$(DATA_$(1))
endif
endef
$(foreach l,$(LANGS),$(eval $(call PACK_RULE,$(l))))

.SECONDARY: $(foreach l,$(PACK_NONEMPTY),$(B)/gen/pack_$(l).pack) $(B)/gen/packs_bundle.c

$(B)/gen/packs_bundle.c: $(foreach l,$(PACK_NONEMPTY),$(B)/gen/pack_$(l).pack) $(B)/gen/lang_registry.c $(DATAC) | $(B)/gen
	$(DATAC) --bundle -o $@ $(foreach l,$(PACK_NONEMPTY),$(l)=$(B)/gen/pack_$(l).pack)

# ---- libraries ---------------------------------------------------------------------------------

$(LIBCORE): $(CORE_OBJS) $(B)/gen/core.objs
	@rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

$(LIBCLARUSDEV): $(DEV_OBJS) $(B)/gen/dev.objs
	@rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

# libclarus.so.1: the API of include/clarus.h and as much of the core as it uses; exactly the
# names of src/api/exports.txt visible, in version node CLARUS_1.
ifndef CLARUS_TARGET_LIBCLARUS
$(LIBCLARUS): $(API_OBJS) $(LIBCORE) $(B)/gen/clarus.map
	$(CC) -shared $(SAN) $(LDOPT_$(CONFIG)) -Wl,-soname,libclarus.so.1 -Wl,--version-script=$(B)/gen/clarus.map \
	    $(if $(SAN),,-Wl,-z,defs) $(LDFLAGS) -o $@ $(API_OBJS) $(LIBCORE) $(LIBS)
	@ln -sf libclarus.so.1 $(B)/libclarus.so
endif

# libeci.so.1 (ECI=1): the ECI layer and as much of the core as it uses; exactly the 72 names
# visible. -z nodelete: dlclose never unmaps the library, so a worker thread can never find its
# code gone.
ifndef CLARUS_TARGET_LIBECI
$(LIBECI): $(ECI_OBJS) $(LIBCORE) $(B)/gen/eci.map
	$(CC) -shared $(SAN) $(LDOPT_$(CONFIG)) -Wl,-soname,libeci.so.1 -Wl,--version-script=$(B)/gen/eci.map \
	    -Wl,-z,nodelete $(if $(SAN),,-Wl,-z,defs) $(LDFLAGS) -o $@ $(ECI_OBJS) $(LIBCORE) $(LIBS)
	@ln -sf libeci.so.1 $(B)/libeci.so
	@ln -sf libeci.so.1 $(B)/eci.so
endif

# The Speech Dispatcher module (speechd/build.sh): built here on request and by its test,
# never by `all`, which would fail where Speech Dispatcher is absent.
speechd: $(LIBCLARUS)
	speechd/build.sh $(B)

# The NVDA add-on (nvda/build.sh), in `nix develop .#windows`: clarus.dll for 32-bit, 64-bit and
# ARM64 Windows (each `make TARGET=... dist-win`) with the driver, as
# $(B)-nvda/clarus-<version>.nvda-addon. NVDA_ADDON_VERSION is the library's version unless given.
# `make check-nvda` then runs the add-on's driver under Wine in Windows Python, 32-bit and 64-bit
# (nvda/check-wine.sh), against the add-on's own clarus.dll.
CLARUS_VERSION_STRING := $(shell awk '/^.define CLARUS_VERSION_(MAJOR|MINOR|PATCH) /{printf "%s%s", s, $$3; s="."}' include/clarus.h)
NVDA_ADDON_VERSION ?= $(CLARUS_VERSION_STRING)
NVDA_TARGETS := mingw32 mingw64 mingwarm64
.PHONY: nvda-addon check-nvda
nvda-addon:
	@for t in $(NVDA_TARGETS); do $(MAKE) --no-print-directory TARGET=$$t dist-win || exit 1; done
	nvda/build.sh $(B)-nvda "$(NVDA_ADDON_VERSION)" $(B)-mingw32/dist $(B)-mingw64/dist $(B)-mingwarm64/dist
check-nvda: nvda-addon
	@CLARUS_TEST_TIMEOUT="$(TEST_TIMEOUT)" CLARUS_NO_SKIP="$(STRICT)" CLARUS_NVDA_ADDON="$(B)-nvda/addon" \
	    CLARUS_WIN_BUILDS="$(B)-mingw32 $(B)-mingw64" tests/run.sh $(B) nvda/check-wine.sh

# `make check-arm64`, in `nix develop .#windows`: the engine as zig's clang compiles it for ARM64 (the
# compiler of TARGET=mingwarm64), built as a static Linux program and run under qemu-aarch64 on the
# texts of port/win32/t_same_samples.sh, sample for sample against this machine's build. Wine here
# cannot run the ARM64 Windows library; the code in it is the same.
ZIG          ?= zig
QEMU_AARCH64 ?= qemu-aarch64
A64_VARIANT  := $(if $(strip $(VARIANT)),$(strip $(VARIANT))-)aarch64
A64_B        := build/$(CONFIG)-$(A64_VARIANT)
.PHONY: check-arm64
check-arm64: all
	@ZIG_GLOBAL_CACHE_DIR="$(abspath $(A64_B))/zig-cache" ZIG_LOCAL_CACHE_DIR="$(abspath $(A64_B))/zig-cache" \
	    $(MAKE) --no-print-directory TARGET= VARIANT=$(A64_VARIANT) CC="$(ZIG) cc -target aarch64-linux-musl" \
	    HOSTCC="$(HOSTCC)" AR="$(ZIG) ar" lib
	ZIG_GLOBAL_CACHE_DIR="$(abspath $(A64_B))/zig-cache" ZIG_LOCAL_CACHE_DIR="$(abspath $(A64_B))/zig-cache" \
	    $(ZIG) cc -target aarch64-linux-musl -static $(STD) -O2 -ffp-contract=off $(INC_PUBLIC) cli/clarus.c \
	    $(A64_B)/obj/src/api/*.o $(A64_B)/libclarus-core.a -lm -o $(A64_B)/clarus-static
	@CLARUS_TEST_TIMEOUT="$(TEST_TIMEOUT)" CLARUS_NO_SKIP="$(STRICT)" CLARUS_HOST_BUILD="$(B)" \
	    CLARUS_RUN="$(QEMU_AARCH64)" CLARUS_PROGRAM="$(A64_B)/clarus-static" CLARUS_SAME_WHAT="ARM64 (qemu)" \
	    tests/run.sh $(A64_B) port/win32/t_same_samples.sh

# `make dist-linux`, in `nix develop .#windows`: libclarus.so.1, clarus and the Speech Dispatcher
# module sd_clarus for x86-64 and ARM64 Linux, as zig's clang builds them against glibc
# $(LINUX_GLIBC), so that they run on any distribution with that glibc or a later one (a build made
# in a nix shell asks for the nix store's loader and libc, and runs nowhere else). The module is
# linked against the module library of Speech Dispatcher 0.12 of each architecture
# (LINUX_SPEECHD_<arch>, nixpkgs' speechd-minimal). packaging/linux-dist.sh checks each build and
# packages it with an installer as build/<config>-linux-<arch>/clarus-linux-<arch>.tar.gz.
# `make check-linux-dist` runs each package's clarus and sd_clarus through the loader of nixpkgs'
# glibc for its architecture (packaging/linux-run.sh; under qemu when it is not this machine's)
# against this machine's build, and (on this machine's architecture) its install.sh. Under qemu the
# module's test takes about a minute and a half on a fast machine: these tests get five times
# TEST_TIMEOUT.
LINUX_ARCHS ?= x86_64 aarch64
LINUX_GLIBC ?= 2.28
LINUX_SPEECHD_x86_64  ?= $(CLARUS_SPEECHD_X86_64)
LINUX_SPEECHD_aarch64 ?= $(CLARUS_SPEECHD_AARCH64)
HOST_ARCH     := $(shell uname -m)
linux_variant = $(if $(strip $(VARIANT)),$(strip $(VARIANT))-)linux-$(1)
linux_b       = build/$(CONFIG)-$(call linux_variant,$(1))
linux_zig     = ZIG_GLOBAL_CACHE_DIR="$(abspath $(call linux_b,$(1)))/zig-cache" \
                ZIG_LOCAL_CACHE_DIR="$(abspath $(call linux_b,$(1)))/zig-cache"
.PHONY: dist-linux check-linux-dist
dist-linux:
	@$(foreach a,$(LINUX_ARCHS),test -n "$(LINUX_SPEECHD_$(a))" || { echo "dist-linux: no Speech Dispatcher" \
	    "for $(a) to build the module against: LINUX_SPEECHD_$(a), which nix develop .#windows sets" >&2; exit 1; };)
	@$(foreach a,$(LINUX_ARCHS),\
	    $(call linux_zig,$(a)) $(MAKE) --no-print-directory TARGET= ECI= VARIANT=$(call linux_variant,$(a)) \
	        CC="$(ZIG) cc -target $(a)-linux-gnu.$(LINUX_GLIBC)" HOSTCC="$(HOSTCC)" AR="$(ZIG) ar" lib cli && \
	    $(call linux_zig,$(a)) CC="$(ZIG) cc -target $(a)-linux-gnu.$(LINUX_GLIBC)" WERROR="$(WERROR)" \
	        speechd/build.sh "$(call linux_b,$(a))" "$(LINUX_SPEECHD_$(a))" && \
	    packaging/linux-dist.sh "$(call linux_b,$(a))" "$(call linux_b,$(a))/host/clarus-datac" "$(LANGS)" \
	        $(a) $(LINUX_GLIBC) &&) true
check-linux-dist: all dist-linux
	@test -n "$$CLARUS_GLIBC_X86_64" && test -n "$$CLARUS_GLIBC_AARCH64" || { echo "check-linux-dist:" \
	    "CLARUS_GLIBC_X86_64 and CLARUS_GLIBC_AARCH64 name the glibcs to run the packages with;" \
	    "nix develop .#windows sets them" >&2; exit 1; }
	@$(foreach a,$(LINUX_ARCHS),\
	    CLARUS_TEST_TIMEOUT="$$(( $(TEST_TIMEOUT) * 5 ))" CLARUS_NO_SKIP="$(STRICT)" CLARUS_HOST_BUILD="$(B)" \
	    CLARUS_LINUX_ARCH=$(a) CLARUS_LINUX_SPEECHD="$(LINUX_SPEECHD_$(a))" CLARUS_RUN=packaging/linux-run.sh \
	    CLARUS_PROGRAM="$(call linux_b,$(a))/dist/bin/clarus" CLARUS_SAME_WHAT="$(a) Linux package" \
	    tests/run.sh $(call linux_b,$(a)) port/win32/t_same_samples.sh packaging/t_linux_module.sh \
	        $(if $(filter $(HOST_ARCH),$(a)),packaging/t_linux_install.sh) &&) true

# ---- programs ----------------------------------------------------------------------------------

# cli/*.c see the published header and nothing else. The library is looked for beside the program
# (the build directory) and in ../lib (an installed tree, or a package of packaging/linux-dist.sh).
$(B)/%: cli/%.c $(LIBCLARUS)
	@mkdir -p $(@D)
	$(CC) $(INC_PUBLIC) $(CFLAGS_ALL) $(SAN) $(LDOPT_$(CONFIG)) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBCLARUS) \
	    -Wl,-rpath,'$$ORIGIN:$$ORIGIN/../lib'

$(B)/%: cli/eci/%.c $(LIBECI)
	@mkdir -p $(@D)
	$(CC) $(INC_PUBLIC) $(CFLAGS_ALL) $(SAN) $(LDOPT_$(CONFIG)) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBECI) -Wl,-rpath,'$$ORIGIN'

# tools/dev/*.c are developer programs over the engine core; not installed.
$(B)/tools/%: tools/dev/%.c $(LIBCLARUSDEV) $(LIBCORE)
	@mkdir -p $(@D)
	$(CC) $(INC_CORE) $(CFLAGS_ALL) $(SAN) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBCLARUSDEV) $(LIBCORE) $(LIBS)

# Host tools: the data compiler (every file of tools/datac in one program, with the engine's
# feature schema, pack format and model evaluator) and the table generators (one program per
# tools/gen/gen_*.c). C library and libm only; warnings are held as in the engine.
$(DATAC): $(DATAC_SRCS) $(DATAC_HDRS) $(B)/gen/datac_kinds.inc
	@mkdir -p $(@D)
	$(HOSTCC) $(INC_CORE) -Itools/datac -I$(B)/gen $(HOSTCFLAGS) -DCLARUS_HOST_TOOL $(filter %.c,$^) -o $@ -lm

# A generator may include base/base.h and the header of the module whose table it prints.
$(B)/host/gen_%: tools/gen/gen_%.c
	@mkdir -p $(@D)
	$(HOSTCC) $(INC_CORE) $(HOSTCFLAGS) -DCLARUS_HOST_TOOL -MMD -MP -MF $@.d $< -o $@ -lm

# A fixture pack: the data files of one tests/vectors/<module>/packs/<name>/ as a pack in a file.
define FIXTURE_RULE
$(call fixture_pack,$(1)): $$(sort $$(wildcard $(1)/*.tsv $(1)/*.clm $(1)/*.dict)) $$(DATAC)
	@mkdir -p $$(@D)
	$$(DATAC) -o $$@ $$(filter-out $$(DATAC),$$^)
endef
$(foreach d,$(FIXTURE_DIRS),$(eval $(call FIXTURE_RULE,$(d))))

# ---- tests -------------------------------------------------------------------------------------

$(B)/tests/unit/%: tests/unit/%.c tests/unit/test.h $(LIBCLARUSDEV) $(LIBCORE)
	@mkdir -p $(@D)
	$(CC) $(INC_CORE) -Itests/unit $(CFLAGS_ALL) $(SAN) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBCLARUSDEV) $(LIBCORE) $(LIBS)

$(B)/tests/api/%: tests/api/%.c $(LIBCLARUS)
	@mkdir -p $(@D)
	$(CC) $(INC_PUBLIC) $(CFLAGS_ALL) $(SAN) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBCLARUS) -Wl,-rpath,'$$ORIGIN/../..' $(LIBS)

$(B)/tests/eci/%: tests/eci/%.c $(LIBECI)
	@mkdir -p $(@D)
	$(CC) $(INC_PUBLIC) $(CFLAGS_ALL) $(SAN) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBECI) -Wl,-rpath,'$$ORIGIN/../..' $(LIBS)

# Every test is run with the build directory as its one argument, from the top of the checkout,
# with a time limit.
check: all $(UNIT_TESTS) $(API_TESTS) $(ECI_TESTS) $(FIXTURE_PACKS)
	@CLARUS_TEST_TIMEOUT="$(TEST_TIMEOUT)" CLARUS_NO_SKIP="$(STRICT)" tests/run.sh $(B) $(UNIT_TESTS) $(API_TESTS) $(ECI_TESTS) $(SCRIPT_TESTS)

# ---- housekeeping ------------------------------------------------------------------------------

clean:
	rm -rf build

help:
	@echo "targets: all (default), lib, cli, tools, speechd, check, clean;"
	@echo "         in nix develop .#windows: nvda-addon, check-nvda, check-arm64, dist-linux, check-linux-dist"
	@echo "variables: CONFIG=release|debug|asan|tsan|cov  LANGS=\"enus ...\"  VARIANT=name"
	@echo "           TARGET=name  WERROR=1  STRICT=1  ECI=1  TEST_TIMEOUT=seconds  CC=  HOSTCC=  CFLAGS=  LDFLAGS="
	@echo "languages of this build: $(LANGS)"

FORCE:

-include $(CORE_OBJS:.o=.d) $(DEV_OBJS:.o=.d) $(API_OBJS:.o=.d) $(ECI_OBJS:.o=.d)
-include $(UNIT_TESTS:=.d) $(API_TESTS:=.d) $(ECI_TESTS:=.d) $(DEV_BINS:=.d) $(CLI_BINS:=.d) $(ECI_CLI_BINS:=.d) $(GENTAB_BINS:=.d)
