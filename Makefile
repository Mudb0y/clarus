# Clarus -- build.
#
# Everything runs inside the dev shell; outside it there is no compiler:
#     nix develop -c make            build the library, the command-line program and the tools
#     nix develop -c make check      build and run every test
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
# EXTRA_CORE_SRCS and the rule for the library (it then defines CLARUS_TARGET_LIBECI).
TARGET ?=
# Seconds a single test may run before `make check` counts it as failed (tests/run.sh).
TEST_TIMEOUT ?= 120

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
HOSTCFLAGS := $(STD) $(WARN) -O1 -ffp-contract=off $(if $(WERROR),-Werror) $(CFLAGS)
INC_CORE := -Iinclude -Isrc
INC_ECI_ONLY := -Iinclude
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

# The engine core: everything below the ECI layer. src/levels is for tools and tests only.
CORE_DIRS := base seam synth resample pack units utt lang text model ssml engine
COMMON_SRCS := $(foreach d,$(CORE_DIRS),$(wildcard src/$(d)/*.c)) $(EXTRA_CORE_SRCS)
DEV_SRCS  := $(wildcard src/levels/*.c)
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
ECI_OBJS  := $(ECI_SRCS:%.c=$(B)/obj/%.o)

CLI_BINS  := $(patsubst cli/%.c,$(B)/%,$(wildcard cli/*.c))
DEV_BINS  := $(patsubst tools/dev/%.c,$(B)/tools/%,$(wildcard tools/dev/*.c))
DATAC     := $(B)/host/clarus-datac
# The data compiler holds the engine's own feature schema, pack format and model evaluator, so
# that it checks a model against exactly what the library will evaluate it with.
# Those three sources, and the back ends, may use src/base (the layer rule allows it), so the
# base library is compiled into the host tool too, less its two platform files (threads and low
# memory), which a compiler of data files has no use for.
DATAC_BASE := $(filter-out src/base/thread.c src/base/low32.c,$(wildcard src/base/*.c))
DATAC_SRCS := $(wildcard tools/datac/*.c) src/model/feat_schema.c src/seam/frame.c src/pack/pack.c src/pack/clm.c $(DATAC_BASE)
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
API_TESTS  := $(patsubst tests/api/%.c,$(B)/tests/api/%,$(wildcard tests/api/t_*.c))
# Tests that are scripts: the structure checks, any tests/*/t_<name>.sh, and any
# tests/vectors/<module>/t_<name>.sh.
SCRIPT_TESTS := $(sort $(wildcard tools/dev/check-*.sh) $(wildcard tests/*/t_*.sh) \
                  $(wildcard tests/vectors/*/t_*.sh))

LIBCLARUS     := $(B)/libclarus.a
LIBCLARUSDEV  := $(B)/libclarusdev.a
LIBECI     := $(B)/libeci.so.1

.PHONY: all lib cli tools speechd check clean help FORCE

all: lib cli tools

lib:   $(LIBECI)
cli:   $(CLI_BINS)
tools: $(DEV_BINS) $(DATAC) $(GENTAB_BINS)

# ---- objects ----------------------------------------------------------------------------------

$(B)/obj/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(INC_CORE) $(INC_LANG) $(CFLAGS_ALL) -MMD -MP -c $< -o $@

$(B)/obj/gen/%.o: $(B)/gen/%.c
	@mkdir -p $(@D)
	$(CC) $(INC_CORE) $(CFLAGS_ALL) -MMD -MP -c $< -o $@

$(ECI_OBJS): CFLAGS_ALL += -DECI_BUILDING_LIBRARY

# ---- generated sources -------------------------------------------------------------------------

$(B)/gen:
	@mkdir -p $@

# The registry follows LANGS; rewritten only when its content would change.
$(B)/gen/lang_registry.c: FORCE | $(B)/gen
	@tools/dev/gen-registry.sh $(LANGS) > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

# The version script is generated from the one list of the 72 exported names.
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

$(LIBCLARUS): $(CORE_OBJS) $(B)/gen/core.objs
	@rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

$(LIBCLARUSDEV): $(DEV_OBJS) $(B)/gen/dev.objs
	@rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

# libeci.so.1: the ECI layer and as much of the core as it uses; exactly the 72 names visible.
# -z nodelete: dlclose never unmaps the library, so a worker thread can never find its code gone.
ifndef CLARUS_TARGET_LIBECI
$(LIBECI): $(ECI_OBJS) $(LIBCLARUS) $(B)/gen/eci.map
	$(CC) -shared $(SAN) $(LDOPT_$(CONFIG)) -Wl,-soname,libeci.so.1 -Wl,--version-script=$(B)/gen/eci.map \
	    -Wl,-z,nodelete $(if $(SAN),,-Wl,-z,defs) $(LDFLAGS) -o $@ $(ECI_OBJS) $(LIBCLARUS) $(LIBS)
	@ln -sf libeci.so.1 $(B)/libeci.so
	@ln -sf libeci.so.1 $(B)/eci.so
endif

# The Speech Dispatcher module (speechd/build.sh): built here on request and by its test,
# never by `all`, which would fail where Speech Dispatcher is absent.
speechd: $(LIBECI)
	speechd/build.sh $(B)

# ---- programs ----------------------------------------------------------------------------------

# cli/*.c see the published header and nothing else.
$(B)/%: cli/%.c $(LIBECI)
	@mkdir -p $(@D)
	$(CC) $(INC_ECI_ONLY) $(CFLAGS_ALL) $(SAN) $(LDOPT_$(CONFIG)) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBECI) -Wl,-rpath,'$$ORIGIN'

# tools/dev/*.c are developer programs over the engine core; not installed.
$(B)/tools/%: tools/dev/%.c $(LIBCLARUSDEV) $(LIBCLARUS)
	@mkdir -p $(@D)
	$(CC) $(INC_CORE) $(CFLAGS_ALL) $(SAN) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBCLARUSDEV) $(LIBCLARUS) $(LIBS)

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

$(B)/tests/unit/%: tests/unit/%.c tests/unit/test.h $(LIBCLARUSDEV) $(LIBCLARUS)
	@mkdir -p $(@D)
	$(CC) $(INC_CORE) -Itests/unit $(CFLAGS_ALL) $(SAN) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBCLARUSDEV) $(LIBCLARUS) $(LIBS)

$(B)/tests/api/%: tests/api/%.c $(LIBECI)
	@mkdir -p $(@D)
	$(CC) $(INC_ECI_ONLY) $(CFLAGS_ALL) $(SAN) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(LIBECI) -Wl,-rpath,'$$ORIGIN/../..' $(LIBS)

# Every test is run with the build directory as its one argument, from the top of the checkout,
# with a time limit.
check: all $(UNIT_TESTS) $(API_TESTS) $(FIXTURE_PACKS)
	@CLARUS_TEST_TIMEOUT="$(TEST_TIMEOUT)" CLARUS_NO_SKIP="$(STRICT)" tests/run.sh $(B) $(UNIT_TESTS) $(API_TESTS) $(SCRIPT_TESTS)

# ---- housekeeping ------------------------------------------------------------------------------

clean:
	rm -rf build

help:
	@echo "targets: all (default), lib, cli, tools, speechd, check, clean"
	@echo "variables: CONFIG=release|debug|asan|tsan|cov  LANGS=\"enus ...\"  VARIANT=name"
	@echo "           TARGET=name  WERROR=1  STRICT=1  TEST_TIMEOUT=seconds  CC=  HOSTCC=  CFLAGS=  LDFLAGS="
	@echo "languages of this build: $(LANGS)"

FORCE:

-include $(CORE_OBJS:.o=.d) $(DEV_OBJS:.o=.d) $(ECI_OBJS:.o=.d)
-include $(UNIT_TESTS:=.d) $(API_TESTS:=.d) $(DEV_BINS:=.d) $(CLI_BINS:=.d) $(GENTAB_BINS:=.d)
