# An Apple host (macOS): read by the Makefile when `uname -s` says Darwin and no TARGET is given.
#
# The build is the ELF one with the link steps a Mach-O needs:
#   libeci.1.dylib  the library, install name @rpath/libeci.1.dylib, exactly the 72 names exported
#                   (an exported-symbols list made from src/eci/exports.txt, in place of the
#                   version script), with libeci.dylib beside it for -leci
#   programs        find the library beside themselves through @loader_path, as $ORIGIN does on ELF
# Undefined names are an error by default, as -z defs makes them on ELF. ld64 has no -z nodelete;
# port/darwin/nodelete_darwin.c, linked into the library, does the same.
# A 64-bit Apple process has its bottom 4 GiB reserved (__PAGEZERO), so the pool of base/low32.h
# is empty there and the three callback messages that carry an address are not sent.

CLARUS_TARGET_LIBECI := 1
override LIBECI := $(B)/libeci.1.dylib
ORIGIN_RPATH := @loader_path
DARWIN_NODELETE_OBJ := $(B)/obj/port/darwin/nodelete_darwin.o

# The names, each with the underscore a Mach-O symbol carries.
$(B)/gen/eci.exp: src/eci/exports.txt | $(B)/gen
	@sed -e '/^[[:space:]]*$$/d' -e '/^#/d' -e 's/^/_/' $< > $@

# This file is read before the Makefile makes its lists, so the prerequisites are spelled out.
DARWIN_ECI_OBJS := $(patsubst %.c,$(B)/obj/%.o,$(wildcard src/eci/*.c))

$(LIBECI): $(DARWIN_ECI_OBJS) $(DARWIN_NODELETE_OBJ) $(B)/libclarus.a $(B)/gen/eci.exp
	$(CC) -dynamiclib $(SAN) -install_name @rpath/libeci.1.dylib \
	    -compatibility_version 1 -current_version 1 \
	    -Wl,-exported_symbols_list,$(B)/gen/eci.exp \
	    $(LDFLAGS) -o $@ $(DARWIN_ECI_OBJS) $(DARWIN_NODELETE_OBJ) $(B)/libclarus.a $(LIBS)
	@ln -sf libeci.1.dylib $(B)/libeci.dylib
