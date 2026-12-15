/*
 * t_eci_version.c -- reads eci.dll (-Deci)'s version resource through the Win32 version API: verifies the
 * translation block, that ProductName is set to Clarus (not IBMECI), and that FileVersion
 * matches eciVersion(). Run as t_eci_version BUILD_DIR on Windows; exit 0 on a pass.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "eci.h"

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
    char file[600], tr[16], ver[32] = "";
    DWORD dummy, size;
    void *block;
    struct { WORD lang, cp; } *trans = NULL;
    UINT tlen = 0;
    const char *product, *fv;

    snprintf(file, sizeof file, "%s\\eci.dll", argc > 1 ? argv[1] : ".");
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
    CHECK(product != NULL);
    CHECK(product != NULL && _stricmp(product, "IBMECI") != 0);
    CHECK(product != NULL && strcmp(product, "Clarus") == 0);
    CHECK(fv != NULL);
    eciVersion(ver);        /* the library of this build, through its import library */
    CHECK(fv != NULL && strcmp(fv, ver) == 0);
    CHECK(strcmp(ver, "7.0.0.0") == 0);
    {
        VS_FIXEDFILEINFO *fixed = NULL;
        UINT flen = 0;

        CHECK(VerQueryValueA(block, "\\", (LPVOID *)&fixed, &flen) && fixed != NULL);
        CHECK(fixed != NULL && fixed->dwFileVersionMS == 0x00070000 && fixed->dwFileVersionLS == 0);
    }
    if (fails != 0)
        return 1;
    printf("the version resource reads back: ProductName %s, version %s, translation %s\n",
           product, fv, tr);
    return 0;
}
