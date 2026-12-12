# What a Windows build is, for every architecture: included by mk/target-mingw64.mk,
# mk/target-mingw32.mk and mk/target-mingwarm64.mk, which say WIN_PREFIX, WIN_BITS and WIN_ARCH,
# and WIN_ZIG=1 for a build made with `zig cc` (ARM64: mingw-w64's GCC has no such target).
#
# The Makefile reads this where it reads TARGET, before it says what there is to build, so every
# list the Windows build changes is overridden here and every prerequisite that names a list the
# Makefile makes later is spelled out again. The build goes into build/<config>-<target>/ and
# builds its own host tools there, with the host's compiler (gcc, or the HOSTCC given on the command line).
#
# What a Windows build holds:
#   clarus.dll        the library: exactly the names of src/api/exports.txt (a .def file), only the
#                     system's DLLs imported (the C runtime of the system, msvcrt, and kernel32),
#                     a version resource
#   libclarus.dll.a   its import library
#   clarus.exe, tests/api/*.exe   run under Wine by `make check-wine` (tests/api/t_* are wrappers)
# and with ECI=1 the deprecated ECI library too:
#   eci.dll         the 72 names undecorated (a .def file and --kill-at)
#   libeci.dll.a    its import library; a 32-bit one maps the decorated __stdcall names a mingw
#                   program asks for onto the undecorated ones
#   eci.ini         the two lines screen-reader add-ons expect beside the library
#   clarus-events.exe, tests/eci/*.exe
# The developer programs of tools/ and the unit tests are not built for Windows: they are tools of
# the host that builds, and the engine they test is the same source compiled the host's way.

# The shell of a cross build puts the last compiler it was given into $CC, so the host's is named.
ifneq ($(origin HOSTCC),command line)
HOSTCC := gcc
endif
ifneq ($(filter-out release debug,$(CONFIG)),)
$(error TARGET=$(TARGET) builds CONFIG=release or CONFIG=debug: the sanitisers are not for Windows)
endif

ifeq ($(WIN_ZIG),1)
# zig cc: clang with mingw-w64's headers and runtime (the UCRT) for the target, built on first use
# into the build directory's own cache. It compiles the .rc files itself (WINDRES is not used).
ZIG     ?= zig
CC      := $(ZIG) cc -target $(WIN_ZIG_TARGET)
AR      := $(ZIG) ar
DLLTOOL := $(ZIG) dlltool
NM      := $(if $(CLARUS_LLVM_BIN),$(CLARUS_LLVM_BIN)/llvm-nm,llvm-nm)
WINDRES :=
else
CC      := $(WIN_PREFIX)-gcc
AR      := $(WIN_PREFIX)-ar
WINDRES := $(WIN_PREFIX)-windres
DLLTOOL := $(WIN_PREFIX)-dlltool
NM      := $(WIN_PREFIX)-nm
OBJDUMP := $(WIN_PREFIX)-objdump
endif
WINE    ?= wine

override B := $(B)-$(TARGET)
WIN_ECI := $(strip $(ECI))
ifneq ($(and $(filter 1,$(WIN_ZIG)),$(WIN_ECI)),)
$(error TARGET=$(TARGET) builds clarus.dll only: the deprecated ECI library is not made for it)
endif
WIN_ARCH ?= $(if $(filter 32,$(WIN_BITS)),x86,x64)
# The system DLLs a library may import: msvcrt's C runtime for mingw-w64's GCC, the UCRT (through
# its api-ms-win-crt-* sets) for zig's.
WIN_SYSTEM_DLLS := KERNEL32.dll $(if $(filter 1,$(WIN_ZIG)),api-ms-win-crt-*.dll,msvcrt.dll)
ifeq ($(WIN_ZIG),1)
export ZIG_GLOBAL_CACHE_DIR := $(abspath $(B))/zig-cache
export ZIG_LOCAL_CACHE_DIR  := $(abspath $(B))/zig-cache
endif

# -fPIC means nothing to a PE. Arithmetic is IEEE double on a 32-bit build as on the others: SSE2,
# never the x87's extended registers; and a thread started by the system has a stack that is
# aligned to four bytes only, so the compiler realigns where it needs more.
override CFLAGS_ALL := $(filter-out -fPIC,$(CFLAGS_ALL)) -DWIN32_LEAN_AND_MEAN
ifeq ($(WIN_BITS),32)
override CFLAGS_ALL += -msse2 -mfpmath=sse -mstackrealign
endif
LIBS := -lm
# Only the system's DLLs: the compiler's runtime goes into the library (zig's always does).
ifneq ($(WIN_ZIG),1)
LDFLAGS += -static-libgcc
endif

INC_CORE := $(INC_CORE) -Iport/win32
EXTRA_CORE_SRCS += port/win32/thread_win32.c port/win32/low32_win32.c
ifeq ($(WIN_BITS),32)
# The ECI layer calls the caller's callback through a thunk that keeps the stack pointer across
# the call, so both __stdcall and __cdecl callbacks return with an intact stack (port/win32/t_thunk.c
# holds it on its own, in every 32-bit build).
EXTRA_CORE_SRCS += port/win32/callback_win32.c
endif

ifeq ($(CONFIG),release)
WIN_LDOPT := -Wl,--gc-sections -Wl,-s
else
WIN_LDOPT :=
endif

# The objects the resources are compiled to.
$(B)/obj/port/win32:
	@mkdir -p $@

# ---- the library ---------------------------------------------------------------------------------

CLARUS_TARGET_LIBCLARUS := 1
override LIBCLARUS := $(B)/clarus.dll
WIN_CLARUS_IMPLIB := $(B)/libclarus.dll.a
WIN_API_OBJS := $(patsubst %.c,$(B)/obj/%.o,$(wildcard src/api/*.c))
# CFLAGS_ALL is overridden above, so the Makefile's own addition for these objects would be
# ignored: CLARUS_API is dllexport while the library itself is compiled, dllimport for its callers.
$(WIN_API_OBJS): override CFLAGS_ALL += -DCLARUS_BUILDING_LIBRARY

# The names of src/api/exports.txt, in its order. The functions are __cdecl on both widths, so the
# names are the plain ones and the linker writes the import library as it links.
$(B)/gen/clarus.def: src/api/exports.txt port/win32/gen-def.sh | $(B)/gen
	@port/win32/gen-def.sh dll $< > $@

# The version resource: compiled by windres, or by zig cc as it links.
ifeq ($(WIN_ZIG),1)
WIN_CLARUS_RES := port/win32/clarus.rc
else
WIN_CLARUS_RES := $(B)/obj/port/win32/clarus_res.o
$(WIN_CLARUS_RES): port/win32/clarus.rc | $(B)/obj/port/win32
	$(WINDRES) -O coff $< -o $@
endif

$(LIBCLARUS): $(WIN_API_OBJS) $(B)/libclarus-core.a $(B)/gen/clarus.def $(WIN_CLARUS_RES)
	$(CC) -shared $(WIN_LDOPT) $(LDFLAGS) -o $@ $(WIN_API_OBJS) $(WIN_CLARUS_RES) $(B)/gen/clarus.def \
	    $(B)/libclarus-core.a $(LIBS) -Wl,--out-implib,$(WIN_CLARUS_IMPLIB) \
	    -Wl,--no-undefined -Wl,--dynamicbase -Wl,--nxcompat

$(WIN_CLARUS_IMPLIB): $(LIBCLARUS) ;

# ---- the ECI library (ECI=1) ---------------------------------------------------------------------

ifneq ($(WIN_ECI),)
# Ensure ECICALLBACKCONV is __cdecl on 32-bit Windows builds in $(WIN_HDR)/eci.h.
WIN_HDR := $(B)/include
$(shell mkdir -p $(WIN_HDR) && sed 's/^\(# *define ECICALLBACKCONV\) __stdcall/\1 __cdecl/' include/eci.h > $(WIN_HDR)/eci.h.tmp \
    && { cmp -s $(WIN_HDR)/eci.h.tmp $(WIN_HDR)/eci.h && rm -f $(WIN_HDR)/eci.h.tmp || mv $(WIN_HDR)/eci.h.tmp $(WIN_HDR)/eci.h; })
INC_CORE := -I$(WIN_HDR) $(INC_CORE)
WIN_INC_ECI := -I$(WIN_HDR) -Iinclude
ifeq ($(WIN_BITS),32)
# The ECI layer says CLARUS_CALL_CALLBACK; here is what it means.
$(B)/obj/src/eci/%.o: CFLAGS_ALL += -include clarus_callback_win32.h
endif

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

$(B)/eci.ini: port/win32/eci.ini
	@mkdir -p $(@D)
	cp $< $@

$(LIBECI): $(WIN_ECI_OBJS) $(B)/libclarus-core.a $(B)/gen/eci.def $(B)/obj/port/win32/eci_res.o $(B)/eci.ini
	$(CC) -shared $(WIN_LDOPT) $(LDFLAGS) -o $@ $(WIN_ECI_OBJS) $(B)/obj/port/win32/eci_res.o $(B)/gen/eci.def $(B)/libclarus-core.a $(LIBS) \
	    -Wl,--kill-at -Wl,--enable-stdcall-fixup -Wl,--no-undefined -Wl,--dynamicbase -Wl,--nxcompat

$(WIN_IMPLIB): $(B)/gen/eci-implib.def
	$(DLLTOOL) --kill-at -D eci.dll -d $< -l $@
endif

# ---- programs ------------------------------------------------------------------------------------

override CLI_BINS     := $(patsubst cli/%.c,$(B)/%.exe,$(wildcard cli/*.c))
override ECI_CLI_BINS := $(if $(WIN_ECI),$(patsubst cli/eci/%.c,$(B)/%.exe,$(wildcard cli/eci/*.c)))
override DEV_BINS     :=
override UNIT_TESTS   :=

$(B)/%.exe: cli/%.c $(LIBCLARUS) $(WIN_CLARUS_IMPLIB)
	@mkdir -p $(@D)
	$(CC) -Iinclude $(CFLAGS_ALL) -include port/win32/clarus_posix_compat.h $(WIN_LDOPT) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_CLARUS_IMPLIB)

ifneq ($(WIN_ECI),)
$(B)/%.exe: cli/eci/%.c $(WIN_HDR)/eci.h $(LIBECI) $(WIN_IMPLIB)
	@mkdir -p $(@D)
	$(CC) $(WIN_INC_ECI) $(CFLAGS_ALL) -include port/win32/clarus_posix_compat.h $(WIN_LDOPT) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_IMPLIB)
endif

# The interface tests are built as t_<name>.exe and each is called through a script that runs it
# under Wine, which is what tests/run.sh runs.
# They are POSIX programs: the shell has winpthreads for them (CLARUS_WINPTHREADS<bits>, flake.nix),
# and port/win32/clarus_posix_compat.h has what else they use that mingw's C library lacks.
WIN_PTHREADS := $(CLARUS_WINPTHREADS$(WIN_BITS))
$(B)/tests/api/%.exe: tests/api/%.c $(LIBCLARUS) $(WIN_CLARUS_IMPLIB)
	@mkdir -p $(@D)
	$(CC) -Iinclude -I$(WIN_PTHREADS)/include $(CFLAGS_ALL) -include port/win32/clarus_posix_compat.h $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_CLARUS_IMPLIB) \
	    -L$(WIN_PTHREADS)/lib -Wl,-Bstatic -lpthread -Wl,-Bdynamic

# A static pattern rule, so that it is this and not the Makefile's own rule for a test that is used.
override API_TESTS := $(patsubst tests/api/%.c,$(B)/tests/api/%,$(wildcard tests/api/t_*.c))
$(API_TESTS): $(B)/tests/api/%: $(B)/tests/api/%.exe port/win32/wine-run.sh
	@cp port/win32/wine-run.sh $@
	@chmod +x $@

ifneq ($(WIN_ECI),)
$(B)/tests/eci/%.exe: tests/eci/%.c tests/eci/api.h $(WIN_HDR)/eci.h $(LIBECI) $(WIN_IMPLIB)
	@mkdir -p $(@D)
	$(CC) $(WIN_INC_ECI) -I$(WIN_PTHREADS)/include $(CFLAGS_ALL) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_IMPLIB) \
	    -L$(WIN_PTHREADS)/lib -Wl,-Bstatic -lpthread -Wl,-Bdynamic
override ECI_TESTS := $(patsubst tests/eci/%.c,$(B)/tests/eci/%,$(wildcard tests/eci/t_*.c))
$(ECI_TESTS): $(B)/tests/eci/%: $(B)/tests/eci/%.exe port/win32/wine-run.sh
	@cp port/win32/wine-run.sh $@
	@chmod +x $@
else
override ECI_TESTS :=
endif

# The tests of the port itself (port/win32/t_*.c), run under Wine like the interface tests: the
# version resource of clarus.dll read through the system's own functions; on 32 bits the call of
# a caller's callback through the thunk, alone; and with ECI=1 the version resource of eci.dll and,
# on 32 bits, that library with a callback of each calling convention (only when the ECI layer
# makes its call through CLARUS_CALL_CALLBACK).
WIN_PORT_TESTS := $(B)/tests/port/t_version
ifeq ($(WIN_BITS),32)
WIN_PORT_TESTS += $(B)/tests/port/t_thunk
endif
ifneq ($(WIN_ECI),)
WIN_PORT_TESTS += $(B)/tests/port/t_eci_version
ifeq ($(WIN_BITS),32)
ifneq ($(shell grep -c CLARUS_CALL_CALLBACK src/eci/deliver.c),0)
WIN_PORT_TESTS += $(B)/tests/port/t_callback_conv
endif
endif
endif
$(B)/tests/port/t_version.exe: port/win32/t_version.c $(LIBCLARUS) $(WIN_CLARUS_IMPLIB)
	@mkdir -p $(@D)
	$(CC) -Iinclude $(CFLAGS_ALL) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_CLARUS_IMPLIB) -lversion
$(B)/tests/port/t_thunk.exe: port/win32/t_thunk.c port/win32/clarus_callback_win32.h $(B)/obj/port/win32/callback_win32.o
	@mkdir -p $(@D)
	$(CC) -Iport/win32 $(CFLAGS_ALL) -Wno-pedantic $(LDFLAGS) -MMD -MP -MF $@.d $< $(B)/obj/port/win32/callback_win32.o -o $@
ifneq ($(WIN_ECI),)
$(B)/tests/port/t_eci_version.exe: port/win32/t_eci_version.c $(WIN_HDR)/eci.h $(LIBECI) $(WIN_IMPLIB)
	@mkdir -p $(@D)
	$(CC) $(WIN_INC_ECI) $(CFLAGS_ALL) $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_IMPLIB) -lversion
$(B)/tests/port/t_callback_conv.exe: port/win32/t_callback_conv.c $(WIN_HDR)/eci.h $(LIBECI) $(WIN_IMPLIB)
	@mkdir -p $(@D)
	$(CC) $(WIN_INC_ECI) $(CFLAGS_ALL) -Wno-pedantic $(LDFLAGS) -MMD -MP -MF $@.d $< -o $@ $(WIN_IMPLIB)
endif
$(WIN_PORT_TESTS): $(B)/tests/port/%: $(B)/tests/port/%.exe port/win32/wine-run.sh
	@cp port/win32/wine-run.sh $@
	@chmod +x $@

# `make TARGET=mingw32 check-wine`: the library as built, under Wine: the interface tests of
# tests/api (and tests/eci with ECI=1), the tests of the port, and the command-line program against
# the build for this machine, sample for sample (the build for this machine is made first if it is
# not there, with the host's compiler: the shell's $CC is a cross compiler).
.PHONY: check-wine
ifeq ($(WIN_ARCH),arm64)
check-wine:
	@echo "check-wine: Wine here runs x86 and x64 programs; an ARM64 build is checked with check-pe" >&2
	@exit 1
else
check-wine: all
	@$(MAKE) --no-print-directory TARGET= CONFIG=$(CONFIG) CC="$(HOSTCC)" AR=ar all
	@$(MAKE) --no-print-directory $(API_TESTS) $(ECI_TESTS) $(WIN_PORT_TESTS)
	@env CLARUS_TEST_TIMEOUT="$(TEST_TIMEOUT)" CLARUS_NO_SKIP="$(STRICT)" \
	    WINE="$(WINE)" CLARUS_HOST_BUILD="build/$(CONFIG)" \
	    tests/run.sh $(B) $(API_TESTS) $(ECI_TESTS) $(WIN_PORT_TESTS) port/win32/t_same_samples.sh
endif

# `make TARGET=... check-pe`: the libraries read back as a caller sees them (port/win32/pecheck.py):
# the machine, exactly the names of the export list and undecorated, the system's DLLs only, the
# version resource with its translation block and ProductName set to Clarus; for eci.dll (ECI=1)
# not IBMECI, and the file beside it.
.PHONY: check-pe
check-pe: $(LIBCLARUS) $(if $(WIN_ECI),$(LIBECI) $(B)/eci.ini)
	python3 port/win32/pecheck.py --machine $(WIN_ARCH) \
	    --exports src/api/exports.txt --version --forbid-product IBMECI \
	    $(addprefix --allow-import ,$(WIN_SYSTEM_DLLS)) $(LIBCLARUS)
ifneq ($(WIN_ECI),)
	python3 port/win32/pecheck.py --machine $(if $(filter 32,$(WIN_BITS)),x86,x64) \
	    --exports src/eci/exports.txt --version --forbid-product IBMECI \
	    --allow-import KERNEL32.dll --allow-import msvcrt.dll --ini $(B)/eci.ini $(LIBECI)
endif

# `make TARGET=... dist-win`: the files a Windows user is given, in $(B)/dist and as
# $(B)/clarus-<target>.zip: the library, its header and import library, clarus.exe, NOTICE, and the
# notice of every data set the packs of the build's languages name (with ECI=1, eci.dll and eci.ini
# as well). A package whose notices do not cover its packs' manifests is refused
# (packaging/win-dist.sh).
.PHONY: dist-win
dist-win: all check-pe
	packaging/win-dist.sh "$(B)" "$(DATAC)" "$(LANGS)" "$(TARGET)" "$(WIN_ECI)"
