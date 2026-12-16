/*
 * dict_file_kernel.c -- text/dict.h's dictionary files for the Linux kernel, in place of
 * src/text/dict_file.c, which a kernel build leaves out: the kernel has no files for a library to
 * open (kernel code is not to read or write files by path), so a dictionary reaches a kernel engine
 * through the API from memory (clarus_dict_set), and loading or saving one by path is refused as a
 * file that cannot be opened is.
 */
#include "text/dict_int.h"

int clarus_dictset_load(clarus_dictset *d, int volume, unsigned volumes,
                        const char *path, const clarus_pk_char *charset)
{
    (void)d; (void)volume; (void)volumes; (void)path; (void)charset;
    return CLARUS_DICT_ACCESS;
}

int clarus_dictset_save(clarus_dictset *d, int volume, unsigned volumes, const char *path)
{
    (void)d; (void)volume; (void)volumes; (void)path;
    return CLARUS_DICT_ACCESS;
}
