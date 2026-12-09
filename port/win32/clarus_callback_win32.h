/*
 * clarus_callback_win32.h -- put in front of the ECI layer's sources of a 32-bit Windows build
 * (mk/target-mingw-common.mk, -include). It says what CLARUS_CALL_CALLBACK means there: the call of
 * port/win32/callback_win32.c, which serves a __cdecl callback and a __stdcall one alike. Where
 * this header is not read the ECI layer's own definition is a plain call.
 */
#ifndef CLARUS_CALLBACK_WIN32_H
#define CLARUS_CALLBACK_WIN32_H

extern int __attribute__((cdecl)) clarus_win32_call_callback(void *fn, void *handle, int message,
                                                          long param, void *data);

#define CLARUS_CALL_CALLBACK(cb, handle, message, param, data) \
    clarus_win32_call_callback(__extension__ (void *)(cb), (void *)(handle), (int)(message), (long)(param), (void *)(data))

#endif
