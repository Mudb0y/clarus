/* Compile the ordered English prefix and suffix rules. No spelling or
   pronunciation in the library needs a pointer or a runtime parser. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "text/affix.h"

static const char *path;
static unsigned line;
static char pool[UINT16_MAX];
static size_t used;
/* Each rule stores at least one spelling byte and a sound terminator. */
static en_affix rules[UINT16_MAX / 2];
static size_t count, clitics, endings;

static _Noreturn void fail(const char *why)
{
    fprintf(stderr, "%s:%u: %s\n", path, line, why);
    exit(EXIT_FAILURE);
}

static uint8_t choice(const char *value, const char *const *names, const char *why)
{
    for (unsigned i = 0; names[i]; i++)
        if (!strcmp(value, names[i]))
            return (uint8_t)i;
    fail(why);
}

static void check_sound(const char *sound)
{
    size_t n = strlen(sound);
    if (!n || n > 64 || strspn(sound, "pbtdkgF?fvTDszSZhCJmnGlrywiIeEAa@coUuHxXRYWONML012.") != n ||
        strchr("012.", sound[n - 1]))
        fail("expected marked phones, ending in a phone");
}

static void append(const char *s, size_t n)
{
    if (n > sizeof pool - used)
        fail("affix data exceeds 16-bit offsets");
    memcpy(pool + used, s, n);
    used += n;
}

static void rule(char **v, int prefix)
{
    static const char *const stress[] = { "keep", "demote", "pre", "heavy", NULL };
    static const char *const modes[] = { "plain", "combine", "counter", NULL };
    static const char *const boundaries[] = { "join", "split", NULL };
    static const char *const actions[] = {
        "", "+plural", "+possessive", "+past", "+trailing", "+would", "+have", "+am", "+will", NULL
    };
    const char *spelling = v[0], *us = v[prefix ? 3 : 4], *gb = v[prefix ? 4 : 5];
    size_t n = strlen(spelling);
    en_affix a = { 0 };

    if (n > 63 || strspn(spelling, "abcdefghijklmnopqrstuvwxyz'") != n)
        fail("expected at most 63 lowercase letters or apostrophes");
    for (size_t i = prefix ? endings : 0; i < count; i++)
        if (rules[i].length == n && !memcmp(pool + rules[i].offset, spelling, n))
            fail("duplicate affix spelling");
    if (v[1][0] < '1' || v[1][0] > '9' || v[1][1])
        fail("expected a minimum stem length from 1 to 9");
    a.min_stem = (uint8_t)(v[1][0] - '0');
    if (n + a.min_stem > 64)
        fail("affix and stem exceed the word length limit");
    a.mode = choice(v[2], prefix ? modes : stress, "unknown stress operation");
    if (!prefix)
        a.part = choice(v[3], boundaries, "expected join or split");
    if (us[0] == '+') {
        a.kind = choice(us, actions, "unknown inflection");
        if (prefix || a.mode != EN_END_KEEP || a.part || strcmp(gb, "="))
            fail("inflections require keep, join and no GB override");
        us = "";
    } else {
        check_sound(us);
    }

    a.offset = (uint16_t)used;
    a.length = (uint8_t)n;
    append(spelling, n);
    append(us, strlen(us) + 1);
    if (strcmp(gb, "=")) {
        check_sound(gb);
        a.gb = (uint8_t)(used - a.offset);
        append(gb, strlen(gb) + 1);
    }
    rules[count++] = a;
}

static void read_rules(FILE *f)
{
    static const char *const sections[] = { "[clitics]", "[suffixes]", "[prefixes]" };
    unsigned section = 0;
    size_t start = 0;
    for (line = 1; ; line++) {
        char buf[512], *v[6];
        size_t n = 0;
        int c;
        while ((c = fgetc(f)) != EOF && c != '\n') {
            if (!c || n == sizeof buf - 1)
                fail("invalid or overlong line");
            buf[n++] = (char)c;
        }
        if (!n && c == EOF)
            break;
        buf[n] = 0;
        buf[strcspn(buf, "#")] = 0;
        n = 0;
        for (char *s = strtok(buf, " \t\r"); s; s = strtok(NULL, " \t\r")) {
            if (n == 6)
                fail("extra field");
            v[n++] = s;
        }
        if (!n)
            continue;
        if (*v[0] == '[') {
            if (n != 1 || section == 3 || strcmp(v[0], sections[section]))
                fail("expected [clitics], [suffixes], [prefixes] in order");
            if (section && start == count)
                fail("empty affix section");
            if (section == 1) clitics = count;
            if (section == 2) endings = count;
            section++;
            start = count;
        } else {
            if (!section || n != (section == 3 ? 5u : 6u))
                fail("expected six fields per ending or five per prefix under a heading");
            rule(v, section == 3);
        }
    }
    if (section != 3 || count == start)
        fail("missing or empty affix section");
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: gen_affixes FILE\n");
        return EXIT_FAILURE;
    }
    path = argv[1];
    FILE *f = fopen(path, "rb");
    if (!f)
        fail("cannot open affix source");
    read_rules(f);
    if (ferror(f) || fclose(f))
        fail("cannot read affix source");

    puts("/* Generated by gen_affixes. */\n#include \"text/affix.h\"\n");
    printf("const uint16_t en_clitic_count = %zu, en_ending_count = %zu, en_prefix_count = %zu;\n",
           clitics, endings, count - endings);
    puts("const en_affix en_endings[] = {");
    for (size_t i = 0; i < count; i++) {
        const en_affix *a = &rules[i];
        if (i == endings)
            puts("};\nconst en_affix en_prefixes[] = {");
        printf("    { %d, %d, %d, %d, %d, %d, %d },\n",
               a->offset, a->length, a->gb, a->min_stem, a->mode, a->kind, a->part);
    }
    puts("};\nconst char en_affix_data[] = {");
    for (size_t i = 0; i < used; i++)
        printf("%s%d,", i % 16 == 0 ? "\n    " : " ", (int)pool[i]);
    puts("\n};");
    return fflush(stdout) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
