/*
 * callback_win32.c -- the call to the caller's callback on 32-bit Windows.
 *
 * A caller built against a classic ECI header without an explicit calling convention registers a
 * __cdecl callback (which leaves four arguments on the stack for the caller to clean up); a
 * caller built against a header specifying __stdcall registers a callback that pops its own
 * arguments. This thunk serves both: the stack pointer is saved in the frame pointer and restored
 * after the call regardless of what the callback did to it. (Callee-saved registers including
 * %ebp are preserved under both conventions.) It is written in assembly because compiler-generated
 * calls commit to one convention, and accessing locals via %esp would break across a mismatch.
 */
#if defined(_WIN32) && defined(__i386__)

__asm__(
    ".text\n"
    ".globl _clarus_win32_call_callback\n"
    "_clarus_win32_call_callback:\n"
    "    pushl %ebp\n"
    "    movl  %esp, %ebp\n"
    "    pushl 24(%ebp)\n"          /* data  */
    "    pushl 20(%ebp)\n"          /* param */
    "    pushl 16(%ebp)\n"          /* message */
    "    pushl 12(%ebp)\n"          /* handle */
    "    call  *8(%ebp)\n"          /* the callback */
    "    movl  %ebp, %esp\n"        /* whatever it did with the arguments */
    "    popl  %ebp\n"
    "    ret\n"                     /* __cdecl: our own caller takes its five words off */
);

#else
typedef int clarus_callback_win32_c_is_for_32_bit_windows_only;
#endif
