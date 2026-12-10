/*
 * port/darwin/nodelete_darwin.c -- what -z nodelete does for libeci.so.1 on ELF, for the dylib.
 *
 * ld64 has no such flag, so when the library is loaded it opens itself once more with
 * RTLD_NODELETE: a later dlclose by the host never unmaps it, and a worker thread can never find
 * its code gone. Linked into libeci.1.dylib only (mk/host-darwin.mk), never into libclarus.a.
 */
/* dladdr, RTLD_NOLOAD and RTLD_NODELETE are hidden under _POSIX_C_SOURCE alone. */
#define _DARWIN_C_SOURCE 1

#include <dlfcn.h>
#include <stddef.h>

void clarus_darwin_nodelete(void) __attribute__((constructor, visibility("hidden")));

void clarus_darwin_nodelete(void)
{
    Dl_info self;
    if (dladdr((const void *)&clarus_darwin_nodelete, &self) != 0 && self.dli_fname != NULL)
        (void)dlopen(self.dli_fname, RTLD_LAZY | RTLD_NOLOAD | RTLD_NODELETE);
}
