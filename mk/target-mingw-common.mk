# What a Windows build is, for both widths: included by mk/target-mingw64.mk and
# mk/target-mingw32.mk, which say WIN_PREFIX and WIN_BITS.
#
# The Makefile reads this where it reads TARGET, before it says what there is to build, so every
# list the Windows build changes is overridden here and every prerequisite that names a list the
# Makefile makes later is spelled out again. The build goes into build/<config>-<target>/ and
# builds its own host tools there, with the host's compiler (gcc, or the HOSTCC given on the command line).
#
# What a Windows build holds:
#   eci.dll         the library, the 72 names undecorated (a .def file and --kill-at), only the
#                   system's DLLs imported (the C runtime of the system, msvcrt, and kernel32)
#   libeci.dll.a    its import library, for programs of ours; a 32-bit one maps the decorated
#                   __stdcall names a mingw program asks for onto the undecorated ones
#   eci.ini         the two lines screen-reader add-ons expect beside the library
#   clarus.exe, tests/api/*.exe   run under Wine by `make check-wine` (tests/api/t_* are wrappers)
# The developer programs of tools/ and the unit tests are not built for Windows: they are tools of
# the host that builds, and the engine they test is the same source compiled the host's way.

# The shell of a cross build puts the last compiler it was given into $CC, so the host's is named.
ifneq ($(origin HOSTCC),command line)
HOSTCC := gcc
endif
ifneq ($(filter-out release debug,$(CONFIG)),)
$(error TARGET=$(TARGET) builds CONFIG=release or CONFIG=debug: the sanitisers are not for Windows)
endif

CC      := $(WIN_PREFIX)-gcc
AR      := $(WIN_PREFIX)-ar
WINDRES := $(WIN_PREFIX)-windres
DLLTOOL := $(WIN_PREFIX)-dlltool
NM      := $(WIN_PREFIX)-nm
OBJDUMP := $(WIN_PREFIX)-objdump
WINE    ?= wine

override B := $(B)-$(TARGET)

# -fPIC means nothing to a PE. Arithmetic is IEEE double on a 32-bit build as on the others: SSE2,
# never the x87's extended registers; and a thread started by the system has a stack that is
# aligned to four bytes only, so the compiler realigns where it needs more.
override CFLAGS_ALL := $(filter-out -fPIC,$(CFLAGS_ALL)) -DWIN32_LEAN_AND_MEAN
ifeq ($(WIN_BITS),32)
override CFLAGS_ALL += -msse2 -mfpmath=sse -mstackrealign
endif
LIBS := -lm
# Only the system's DLLs: the compiler's runtime goes into the library.
LDFLAGS += -static-libgcc

# Ensure ECICALLBACKCONV is __cdecl on 32-bit Windows builds in $(WIN_HDR)/eci.h.
WIN_HDR := $(B)/include
$(shell mkdir -p $(WIN_HDR) && sed 's/^\(# *define ECICALLBACKCONV\) __stdcall/\1 __cdecl/' include/eci.h > $(WIN_HDR)/eci.h.tmp \
    && { cmp -s $(WIN_HDR)/eci.h.tmp $(WIN_HDR)/eci.h && rm -f $(WIN_HDR)/eci.h.tmp || mv $(WIN_HDR)/eci.h.tmp $(WIN_HDR)/eci.h; })
INC_CORE := -I$(WIN_HDR) $(INC_CORE) -Iport/win32
INC_ECI_ONLY := -I$(WIN_HDR) $(INC_ECI_ONLY)
EXTRA_CORE_SRCS += port/win32/thread_win32.c port/win32/low32_win32.c
ifeq ($(WIN_BITS),32)
EXTRA_CORE_SRCS += port/win32/callback_win32.c
# The library calls the caller's callback through a thunk that keeps the stack pointer across the
# call, so both __stdcall and __cdecl callbacks return with an intact stack.
# The ECI layer says CLARUS_CALL_CALLBACK; here is what it means.
$(B)/obj/src/eci/%.o: CFLAGS_ALL += -include clarus_callback_win32.h
endif

# ---- the library ---------------------------------------------------------------------------------

CLARUS_TARGET_LIBECI := 1
override LIBECI := $(B)/eci.dll
WIN_IMPLIB := $(B)/libeci.dll.a
WIN_ECI_OBJS := $(patsubst %.c,$(B)/obj/%.o,$(wildcard src/eci/*.c))
# The objects that read the header are rebuilt when the copy of it changes (it is a different path
# from include/eci.h, which the dependency files of an earlier build name).
$(WIN_ECI_OBJS): $(WIN_HDR)/eci.h

# The 72 names, undecorated, in the order of src/eci/exports.txt.
$(B)/gen/eci.def: src/eci/exports.txt port/win32/gen-def.sh | $(B)/gen
	@port/win32/gen-def.sh dll $< > $@

# What the import library says: the names a program of ours asks for. On 32 bits a __stdcall
# function's symbol carries its argument size (_eciNew@0); the sizes are read from the objects.
$(B)/gen/eci-implib.def: src/eci/exports.txt port/win32/gen-def.sh $(WIN_ECI_OBJS) | $(B)/gen
	@port/win32/gen-def.sh implib $< $(NM) $(WIN_ECI_OBJS) > $@

# The version resource (port/win32/eci.rc) and the file the add-ons look for.
$(B)/obj/port/win32/eci_res.o: port/win32/eci.rc include/eci.h | $(B)/obj/port/win32
	$(WINDRES) -O coff --include-dir port/win32 $< -o $@
$(B)/obj/port/win32:
	@mkdir -p $@

$(B)/eci.ini: port/win32/eci.ini
	@mkdir -p $(@D)
	cp $< $@

ifeq ($(CONFIG),release)
WIN_LDOPT := -Wl,--gc-sections -Wl,-s
else
WIN_LDOPT :=
endif

$(LIBECI): $(WIN_ECI_OBJS) $(B)/libclarus.a $(B)/gen/eci.def $(B)/obj/port/win32/eci_res.o $(B)/eci.ini
	$(CC) -shared $(WIN_LDOPT) $(LDFLAGS) -o $@ $(WIN_ECI_OBJS) $(B)/obj/port/win32/eci_res.o $(B)/gen/eci.def $(B)/libclarus.a $(LIBS) \
	    -Wl,--kill-at -Wl,--enable-stdcall-fixup -Wl,--no-undefined -Wl,--dynamicbase -Wl,--nxcompat

$(WIN_IMPLIB): $(B)/gen/eci-implib.def
	$(DLLTOOL) --kill-at -D eci.dll -d $< -l $@

# ---- programs ------------------------------------------------------------------------------------

override CLI_BINS    := $(patsubst cli/%.c,$(B)/%.exe,$(wildcard cli/*.c))
override DEV_BINS    :=
override UNIT_TESTS  :=

$(B)/%.exe: cli/%.c $(WIN_HDR)/eci.h $(LIBECI) $(WIN_IMPLIB)
	@mkdir -p $(@D)
	$(CC) $(INC_ECI_ONLY) $(CFLAGS_ALL) -include port/win32/clarus_posix_compat.h $(WIN_LDOPT) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_IMPLIB)

# The interface tests are built as t_<name>.exe and each is called through a script that runs it
# under Wine, which is what tests/run.sh runs.
# They are POSIX programs: the shell has winpthreads for them (CLARUS_WINPTHREADS<bits>, flake.nix).
WIN_PTHREADS := $(CLARUS_WINPTHREADS$(WIN_BITS))
$(B)/tests/api/%.exe: tests/api/%.c tests/api/api.h $(WIN_HDR)/eci.h $(LIBECI) $(WIN_IMPLIB)
	@mkdir -p $(@D)
	$(CC) $(INC_ECI_ONLY) -I$(WIN_PTHREADS)/include $(CFLAGS_ALL) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_IMPLIB) \
	    -L$(WIN_PTHREADS)/lib -Wl,-Bstatic -lpthread -Wl,-Bdynamic

# A static pattern rule, so that it is this and not the Makefile's own rule for a test that is used.
override API_TESTS := $(patsubst tests/api/%.c,$(B)/tests/api/%,$(wildcard tests/api/t_*.c))
$(API_TESTS): $(B)/tests/api/%: $(B)/tests/api/%.exe port/win32/wine-run.sh
	@cp port/win32/wine-run.sh $@
	@chmod +x $@

# The tests of the port itself (port/win32/t_*.c), run under Wine like the interface tests: the
# version resource read through the system's own functions; and on 32 bits the call of the
# caller's callback, alone, and the library with a callback of each calling convention (the second
# only when the ECI layer makes its call through CLARUS_CALL_CALLBACK).
WIN_PORT_TESTS := $(B)/tests/port/t_version
ifeq ($(WIN_BITS),32)
WIN_PORT_TESTS += $(B)/tests/port/t_thunk
ifneq ($(shell grep -c CLARUS_CALL_CALLBACK src/eci/deliver.c),0)
WIN_PORT_TESTS += $(B)/tests/port/t_callback_conv
endif
endif
$(B)/tests/port/t_version.exe: port/win32/t_version.c $(WIN_HDR)/eci.h $(LIBECI) $(WIN_IMPLIB)
	@mkdir -p $(@D)
	$(CC) $(INC_ECI_ONLY) $(CFLAGS_ALL) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_IMPLIB) -lversion
$(B)/tests/port/t_thunk.exe: port/win32/t_thunk.c port/win32/clarus_callback_win32.h $(B)/obj/port/win32/callback_win32.o
	@mkdir -p $(@D)
	$(CC) -Iport/win32 $(CFLAGS_ALL) -Wno-pedantic $(LDFLAGS) -MMD -MP -MF $@.d $< $(B)/obj/port/win32/callback_win32.o -o $@
$(B)/tests/port/t_callback_conv.exe: port/win32/t_callback_conv.c $(WIN_HDR)/eci.h $(LIBECI) $(WIN_IMPLIB)
	@mkdir -p $(@D)
	$(CC) $(INC_ECI_ONLY) $(CFLAGS_ALL) -Wno-pedantic $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_IMPLIB)
$(WIN_PORT_TESTS): $(B)/tests/port/%: $(B)/tests/port/%.exe port/win32/wine-run.sh
	@cp port/win32/wine-run.sh $@
	@chmod +x $@

# `make TARGET=mingw32 check-wine`: the library as built, under Wine: the interface tests of
# tests/api, the tests of the port, and the command-line program against the build for this
# machine, sample for sample (the build for this machine is made first if it is not there).
.PHONY: check-wine
check-wine: all
	@$(MAKE) --no-print-directory TARGET= CONFIG=$(CONFIG) all
	@$(MAKE) --no-print-directory $(API_TESTS) $(WIN_PORT_TESTS)
	@env CLARUS_TEST_TIMEOUT="$(TEST_TIMEOUT)" CLARUS_NO_SKIP="$(STRICT)" \
	    WINE="$(WINE)" CLARUS_HOST_BUILD="build/$(CONFIG)" \
	    tests/run.sh $(B) $(API_TESTS) $(WIN_PORT_TESTS) port/win32/t_same_samples.sh

# `make TARGET=... check-pe`: the library read back as a caller sees it (port/win32/pecheck.py):
# the machine, exactly the names of src/eci/exports.txt and undecorated, the system's DLLs only,
# the version resource with its translation block and ProductName set to Clarus (not IBMECI),
# and the file beside the library.
.PHONY: check-pe
check-pe: $(LIBECI) $(B)/eci.ini
	python3 port/win32/pecheck.py --machine $(if $(filter 32,$(WIN_BITS)),x86,x64) \
	    --exports src/eci/exports.txt --version --forbid-product IBMECI \
	    --allow-import KERNEL32.dll --allow-import msvcrt.dll --ini $(B)/eci.ini $(LIBECI)

# `make TARGET=... dist-win`: the files a Windows user is given, in $(B)/dist and as
# $(B)/clarus-<target>.zip: the library, eci.ini beside it, clarus.exe, NOTICE, and the notice of
# every data set the packs of the build's languages name. A package whose notices do not cover
# its packs' manifests is refused (packaging/win-dist.sh).
.PHONY: dist-win
dist-win: all check-pe
	packaging/win-dist.sh "$(B)" "$(DATAC)" "$(LANGS)" "$(TARGET)"
