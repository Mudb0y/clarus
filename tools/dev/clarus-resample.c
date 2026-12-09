/*
 * clarus-resample -- the rate converter by itself.
 *
 * Reads a synthesiser 32-bit PCM stream (signed little-endian, headerless: as written by
 * `clarus-synth --raw32`), resamples it to the requested output rate as the engine does for one
 * utterance (push everything, then flush), and writes a 16-bit WAV file (docs/DESIGN.md).
 *
 *   clarus-resample -R RATE [-o WAV] [--marks N,N,...] RAW32
 *       -R        the output rate: 11026..48000, or a code 2..6 of ECI sample-rate parameter 5
 *       --marks   print, for each synthesiser sample position, the output position it maps to
 *
 * Not installed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "resample/resample.h"

static void le32(unsigned char *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i)); }
static void le16(unsigned char *p, uint32_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }

static int usage(void)
{
    fputs("usage: clarus-resample -R RATE [-o WAV] [--marks N,N,...] RAW32\n", stderr);
    return 2;
}

int main(int argc, char **argv)
{
    const char *wav = NULL, *marks = NULL, *file = NULL;
    long rate = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-R") && i + 1 < argc) {
            rate = strtol(argv[++i], NULL, 10);
            static const long code[] = { 8000, 11025, 22050, 16000, 32000, 44100, 48000 };
            if (rate >= 2 && rate <= 6)
                rate = code[rate];
        } else if (!strcmp(argv[i], "-o") && i + 1 < argc)
            wav = argv[++i];
        else if (!strcmp(argv[i], "--marks") && i + 1 < argc)
            marks = argv[++i];
        else if (argv[i][0] != '-' && file == NULL)
            file = argv[i];
        else
            return usage();
    }
    if (file == NULL || rate == 0)
        return usage();

    FILE *f = fopen(file, "rb");
    if (f == NULL) {
        fprintf(stderr, "clarus-resample: cannot read %s\n", file);
        return 1;
    }
    size_t cap = 1 << 16, n = 0;
    int32_t *in = malloc(cap * sizeof *in);
    unsigned char b[4];
    while (in != NULL && fread(b, 1, 4, f) == 4) {
        if (n == cap) {
            cap *= 2;
            int32_t *t = realloc(in, cap * sizeof *in);
            if (t == NULL) { free(in); in = NULL; break; }
            in = t;
        }
        in[n++] = (int32_t)((uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24);
    }
    fclose(f);
    if (in == NULL) {
        fputs("clarus-resample: out of memory\n", stderr);
        return 1;
    }

    clarus_resample *r;
    int rc = clarus_resample_create(&r, (int32_t)rate, false);
    if (rc != 0) {
        fprintf(stderr, "clarus-resample: rate %ld: %s\n", rate, clarus_err_name(rc));
        return 1;
    }
    size_t ocap = clarus_resample_bound(r, n) + clarus_resample_flush_bound(r);
    int16_t *out = malloc(ocap * sizeof *out);
    if (out == NULL) {
        fputs("clarus-resample: out of memory\n", stderr);
        return 1;
    }
    int w = clarus_resample_push(r, in, n, NULL, out, ocap);
    int t = w < 0 ? w : clarus_resample_flush(r, out + w, ocap - (size_t)w);
    if (w < 0 || t < 0) {
        fprintf(stderr, "clarus-resample: %s\n", clarus_err_name(w < 0 ? w : t));
        return 1;
    }
    size_t total = (size_t)w + (size_t)t;

    if (marks) {
        char *copy = strdup(marks), *save = NULL;
        for (char *tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save))
            printf("%s\t%lld\n", tok, (long long)clarus_resample_map(r, strtoll(tok, NULL, 10)));
        free(copy);
    }
    if (wav) {
        FILE *o = fopen(wav, "wb");
        if (o == NULL) {
            fprintf(stderr, "clarus-resample: cannot write %s\n", wav);
            return 1;
        }
        unsigned char h[45] = "RIFF____WAVEfmt \x10\0\0\0\1\0\1\0________\2\0\x10\0data____";  /* 44 and the terminator */
        le32(h + 4, (uint32_t)(36 + total * 2));
        le32(h + 24, (uint32_t)rate);
        le32(h + 28, (uint32_t)rate * 2);
        le16(h + 32, 2);
        le32(h + 40, (uint32_t)(total * 2));
        fwrite(h, 1, 44, o);
        for (size_t i = 0; i < total; i++) {
            unsigned char s[2];
            le16(s, (uint16_t)out[i]);
            fwrite(s, 1, 2, o);
        }
        fclose(o);
    }
    printf("%zu\n", total);
    return 0;
}
