/*
 * t_version.c -- reads clarus.dll's version resource through the Win32 version API: verifies the
 * translation block, the product name, and that FileVersion and the fixed version are the
 * library's own (clarus_version_string(), then ".0"). Run as t_version BUILD_DIR under Wine; exit 0
 * on a pass.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "clarus.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; fprintf(stderr, "t_version.c:%d: failed: %s\n", __LINE__, #c); } } while (0)

static const char *query(const void *block, const char *translation, const char *name)
{
    char path[128];
    char *value = NULL;
    UINT len = 0;

    snprintf(path, sizeof path, "\\StringFileInfo\\%s\\%s", translation, name);
    if (!VerQueryValueA((LPVOID)block, path, (LPVOID *)&value, &len) || value == NULL)
        return NULL;
    return value;
}

int main(int argc, char **argv)
{
    char file[600], tr[16], want[32];
    DWORD dummy, size;
    void *block;
    struct { WORD lang, cp; } *trans = NULL;
    UINT tlen = 0;
    const char *product, *fv, *name;
    uint32_t v = clarus_version();      /* the library of this build, through its import library */

    snprintf(file, sizeof file, "%s\\clarus.dll", argc > 1 ? argv[1] : ".");
    for (char *p = file; *p; p++)
        if (*p == '/')
            *p = '\\';
    size = GetFileVersionInfoSizeA(file, &dummy);
    if (size == 0) {
        fprintf(stderr, "no version information in %s\n", file);
        return 1;
    }
    block = malloc(size);
    if (block == NULL || !GetFileVersionInfoA(file, 0, size, block)) {
        fprintf(stderr, "the version information of %s cannot be read\n", file);
        return 1;
    }
    /* The translation block: without one the strings cannot be looked up. */
    CHECK(VerQueryValueA(block, "\\VarFileInfo\\Translation", (LPVOID *)&trans, &tlen) && trans != NULL && tlen >= 4);
    if (trans == NULL || tlen < 4)
        return 1;
    snprintf(tr, sizeof tr, "%04x%04x", trans[0].lang, trans[0].cp);
    product = query(block, tr, "ProductName");
    fv = query(block, tr, "FileVersion");
    name = query(block, tr, "OriginalFilename");
    snprintf(want, sizeof want, "%s.0", clarus_version_string());
    CHECK(product != NULL && strcmp(product, "Clarus") == 0);
    CHECK(name != NULL && strcmp(name, "clarus.dll") == 0);
    CHECK(fv != NULL && strcmp(fv, want) == 0);
    CHECK(v == CLARUS_VERSION);         /* the header and the library are of one version */
    {
        VS_FIXEDFILEINFO *fixed = NULL;
        UINT flen = 0;

        CHECK(VerQueryValueA(block, "\\", (LPVOID *)&fixed, &flen) && fixed != NULL);
        CHECK(fixed != NULL && fixed->dwFileVersionMS == ((v >> 16) << 16 | ((v >> 8) & 0xFF)) &&
              fixed->dwFileVersionLS == (v & 0xFF) << 16);
    }
    if (fails != 0)
        return 1;
    printf("the version resource reads back: ProductName %s, version %s, translation %s\n", product, fv, tr);
    return 0;
}
