/*
 * t_parity -- libclarus speaks as the ECI layer did. Every session of tests/corpus that this API
 * can express is played through it, and the first utterance's samples must hash to the `wave`
 * row recorded for the session in tests/selfhash (recorded through the ECI layer, and held to the
 * stage driver by t_twopaths.zig): the same text, parameters, voices, marks, pieces and
 * dictionaries give the same samples through either interface, bit for bit.
 *
 * The sessions' texts are bytes in each language's ECI encoding; they are given to this API as
 * UTF-8, converted from Windows-1252 (Polish is UTF-8 already). The sessions of the languages with
 * a script converter are played from UTF-8 copies of their texts held here, which must read as
 * the native bytes did. A session that uses something this API does not have (real-world units,
 * the ECI SSML filter, ECI defaults) is passed over; it is said which.
 */
#include <dirent.h>

#include "check.h"

/* ---- SHA-256 (FIPS 180-4) ------------------------------------------------------------------------ */

typedef struct { uint32_t h[8]; uint8_t buf[64]; size_t nbuf; uint64_t total; } sha256;

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha_block(sha256 *s, const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h;

    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] +
               (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10));
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));

        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha_init(sha256 *s)
{
    static const uint32_t h0[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };

    memset(s, 0, sizeof *s);
    memcpy(s->h, h0, sizeof h0);
}

static void sha_add(sha256 *s, const uint8_t *p, size_t n)
{
    s->total += n;
    while (n > 0) {
        size_t k = 64 - s->nbuf < n ? 64 - s->nbuf : n;

        memcpy(s->buf + s->nbuf, p, k);
        s->nbuf += k;
        p += k;
        n -= k;
        if (s->nbuf == 64) {
            sha_block(s, s->buf);
            s->nbuf = 0;
        }
    }
}

static void sha_hex(sha256 *s, char out[65])
{
    uint64_t bits = s->total * 8;
    uint8_t pad = 0x80, zero = 0, len[8];

    sha_add(s, &pad, 1);
    while (s->nbuf != 56)
        sha_add(s, &zero, 1);
    for (int i = 0; i < 8; i++)
        len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_add(s, len, 8);
    for (int i = 0; i < 8; i++)
        snprintf(out + 8 * i, 9, "%08x", (unsigned)s->h[i]);
}

/* The samples as the wave file holds them: sixteen bits, little endian. */
static void hash_samples(const int16_t *pcm, size_t n, char out[65])
{
    sha256 s;

    sha_init(&s);
    for (size_t i = 0; i < n; i++) {
        uint8_t b[2] = { (uint8_t)(pcm[i] & 0xFF), (uint8_t)((uint16_t)pcm[i] >> 8) };
        sha_add(&s, b, 2);
    }
    sha_hex(&s, out);
}

/* ---- text ------------------------------------------------------------------------------------------- */

static size_t unescape(char *s)
{
    char *o = s, *i = s;

    while (*i) {
        if (*i != '\\') { *o++ = *i++; continue; }
        i++;
        switch (*i) {
        case '\\': *o++ = '\\'; i++; break;
        case 't': *o++ = '\t'; i++; break;
        case 'n': *o++ = '\n'; i++; break;
        case 'r': *o++ = '\r'; i++; break;
        case 'b': *o++ = '\b'; i++; break;
        case 'x': {
            unsigned v;
            if (i[1] && i[2] && sscanf(i + 1, "%2x", &v) == 1) { *o++ = (char)v; i += 3; break; }
            *o++ = '\\';
            break;
        }
        default: *o++ = '\\'; break;
        }
    }
    *o = '\0';
    return (size_t)(o - s);
}

/* Windows-1252 to UTF-8, into out (room for 3n + 1). */
static void cp1252_utf8(const char *in, char *out)
{
    static const uint16_t hi[32] = {
        0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
        0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD, 0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
        0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178 };
    const unsigned char *s = (const unsigned char *)in;
    size_t o = 0;

    for (; *s != 0; s++) {
        uint32_t c = *s >= 0x80 && *s <= 0x9F ? hi[*s - 0x80] : *s;

        if (c < 0x80) {
            out[o++] = (char)c;
        } else if (c < 0x800) {
            out[o++] = (char)(0xC0 | c >> 6);
            out[o++] = (char)(0x80 | (c & 0x3F));
        } else {
            out[o++] = (char)(0xE0 | c >> 12);
            out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (c & 0x3F));
        }
    }
    out[o] = '\0';
}

/* ---- the sessions ------------------------------------------------------------------------------------- */

/* The texts of the sessions in the languages with a script converter, as UTF-8. */
static const struct { const char *session, *text; } UTF8_TEXTS[] = {
    { "jajp-plain", "こんにちは、今日はいい天気ですね。" },
    { "jajp-eucjp", "こんにちは、今日はいい天気ですね。" },
    { "kokr-plain", "안녕하세요." },
    { "zhcn-plain", "你好，世界。" },
    { "zhtw-plain", "你好，世界。" },
};

static const char *VNAMES[8] = { "gender", "head-size", "pitch-baseline", "pitch-fluctuation", "roughness",
                                 "breathiness", "speed", "volume" };
static const clarus_param VPARAMS[8] = { CLARUS_PARAM_GENDER, CLARUS_PARAM_HEAD_SIZE, CLARUS_PARAM_PITCH,
                                         CLARUS_PARAM_PITCH_RANGE, CLARUS_PARAM_ROUGHNESS,
                                         CLARUS_PARAM_BREATHINESS, CLARUS_PARAM_RATE, CLARUS_PARAM_VOLUME };

static int vparam(const char *name, clarus_param *p)
{
    for (int i = 0; i < 8; i++)
        if (strcmp(name, VNAMES[i]) == 0) {
            *p = VPARAMS[i];
            return 1;
        }
    return 0;
}

static int table_of(const char *v, clarus_dict_table *t)
{
    if (strcmp(v, "main") == 0) *t = CLARUS_DICT_WORDS;
    else if (strcmp(v, "root") == 0) *t = CLARUS_DICT_ROOTS;
    else if (strcmp(v, "abbv") == 0) *t = CLARUS_DICT_ABBREVIATIONS;
    else return 0;
    return 1;
}

typedef enum { PLAYED, PASSED_OVER, BROKEN } outcome;

typedef struct {
    clarus_engine *e;
    clarus_dict   *dict;
    recorder       r;
    unsigned       flags;
    int            utf8;        /* the session's text is UTF-8 already */
    const char    *utf8_text;   /* a converter language: its text, held here */
    char           why[128];
} play;

static outcome pass_over(play *p, const char *what)
{
    snprintf(p->why, sizeof p->why, "%s", what);
    return PASSED_OVER;
}

/* One line of a session; *ended when it ends the first utterance. */
static outcome step(play *p, char *word, char *arg, int *ended)
{
    char *v = arg != NULL ? strchr(arg, ' ') : NULL;
    clarus_param prm;
    clarus_dict_table t;

    if (v != NULL)
        *v++ = '\0';
    if (strcmp(word, "then") == 0) {
        *ended = 1;
        return clarus_engine_finish(p->e) == CLARUS_OK ? PLAYED : BROKEN;
    }
    if (strcmp(word, "text") == 0) {
        char *raw = arg != NULL ? arg : (char *)"", *u;
        clarus_status st;

        if (v != NULL)
            v[-1] = ' ';        /* the text is the whole argument */
        if (p->utf8_text != NULL)
            return clarus_engine_push_text(p->e, p->utf8_text, CLARUS_NUL_TERMINATED, p->flags) == CLARUS_OK
                   ? PLAYED : BROKEN;
        unescape(raw);
        if (p->utf8)
            return clarus_engine_push_text(p->e, raw, CLARUS_NUL_TERMINATED, p->flags) == CLARUS_OK ? PLAYED : BROKEN;
        u = malloc(strlen(raw) * 3 + 1);
        if (u == NULL)
            return BROKEN;
        cp1252_utf8(raw, u);
        st = clarus_engine_push_text(p->e, u, CLARUS_NUL_TERMINATED, p->flags);
        free(u);
        return st == CLARUS_OK ? PLAYED : BROKEN;
    }
    if (strcmp(word, "index") == 0 && arg != NULL)
        return clarus_engine_push_mark(p->e, atoi(arg)) == CLARUS_OK ? PLAYED : BROKEN;
    if ((strcmp(word, "vset") == 0 || strcmp(word, "vparam") == 0) && v != NULL && vparam(arg, &prm))
        return clarus_engine_set_param(p->e, prm, atoi(v)) == CLARUS_OK ? PLAYED : BROKEN;
    if ((strcmp(word, "copy-voice") == 0 || strcmp(word, "voice") == 0) && arg != NULL) {
        const clarus_voice *vo = clarus_language_voice(clarus_engine_language(p->e), (size_t)atoi(arg) - 1);

        return vo != NULL && clarus_engine_set_voice(p->e, vo) == CLARUS_OK ? PLAYED : BROKEN;
    }
    if (strcmp(word, "set") == 0 && v != NULL) {
        if (strcmp(arg, "language-dialect") == 0 || strcmp(arg, "language") == 0) {
            if (strcmp(v, "524544") == 0)
                return PLAYED;  /* Japanese, code set EUC-JP: the text is UTF-8 here */
            if (clarus_language_find(v) == NULL)
                return pass_over(p, "a language this build lacks");
            return clarus_engine_set_language(p->e, v) == CLARUS_OK ? PLAYED : BROKEN;
        }
        if (strcmp(arg, "text-mode") == 0)
            return clarus_engine_set_param(p->e, CLARUS_PARAM_TEXT_MODE, atoi(v)) == CLARUS_OK ? PLAYED : BROKEN;
        if (strcmp(arg, "dictionary") == 0)
            return clarus_engine_set_param(p->e, CLARUS_PARAM_ABBREVIATIONS, atoi(v) == 0) == CLARUS_OK ? PLAYED : BROKEN;
        return pass_over(p, "an ECI parameter");
    }
    if (strcmp(word, "dict-entry") == 0 && v != NULL && table_of(arg, &t)) {
        char *eq = strchr(v, '='), ku[512], vu[1536];

        if (eq == NULL)
            return BROKEN;
        *eq++ = '\0';
        unescape(v);
        unescape(eq);
        cp1252_utf8(v, ku);
        cp1252_utf8(eq, vu);
        if (p->dict == NULL && clarus_dict_new(clarus_engine_language(p->e)->tag, &p->dict) != CLARUS_OK)
            return BROKEN;
        if (clarus_dict_set(p->dict, t, ku, vu) != CLARUS_OK || clarus_engine_use_dict(p->e, p->dict) != CLARUS_OK)
            return BROKEN;
        return PLAYED;
    }
    if (strcmp(word, "dict") == 0 && v != NULL && table_of(arg, &t)) {
        char *line = v, *nl, ku[512], vu[1536];

        unescape(v);
        if (p->dict == NULL && clarus_dict_new(clarus_engine_language(p->e)->tag, &p->dict) != CLARUS_OK)
            return BROKEN;
        for (; *line != '\0'; line = nl + 1) {
            char *tab;

            nl = strchr(line, '\n');
            if (nl == NULL)
                nl = line + strlen(line) - 1;
            else
                *nl = '\0';
            tab = strchr(line, '\t');
            if (tab == NULL)
                continue;
            *tab++ = '\0';
            cp1252_utf8(line, ku);
            cp1252_utf8(tab, vu);
            if (clarus_dict_set(p->dict, t, ku, vu) != CLARUS_OK)
                return BROKEN;
        }
        return clarus_engine_use_dict(p->e, p->dict) == CLARUS_OK ? PLAYED : BROKEN;
    }
    if (strcmp(word, "annotations") == 0) {
        p->flags |= CLARUS_INPUT_ANNOTATIONS;
        return PLAYED;
    }
    if (strcmp(word, "rate") == 0 && arg != NULL)
        return clarus_engine_set_param(p->e, CLARUS_PARAM_SAMPLE_RATE, atoi(arg)) == CLARUS_OK ? PLAYED : BROKEN;
    if (strcmp(word, "clarity") == 0 && arg != NULL)
        return clarus_engine_set_param(p->e, CLARUS_PARAM_CLARITY, atoi(arg)) == CLARUS_OK ? PLAYED : BROKEN;
    if (strcmp(word, "wideband") == 0)
        return clarus_engine_set_param(p->e, CLARUS_PARAM_WIDEBAND, 1) == CLARUS_OK ? PLAYED : BROKEN;
    if (strcmp(word, "buffer") == 0)
        return PLAYED;          /* how ECI delivered samples; nothing here */
    if (strcmp(word, "default") == 0 && arg != NULL && v != NULL) {
        if (strcmp(arg, "dictionary") == 0)
            return clarus_engine_set_param(p->e, CLARUS_PARAM_ABBREVIATIONS, atoi(v) == 0) == CLARUS_OK ? PLAYED : BROKEN;
        if (strcmp(arg, "language-dialect") == 0)
            return PLAYED;      /* the session's own language is made below */
        return pass_over(p, "an ECI default this API does not have");
    }
    {
        char what[96];

        snprintf(what, sizeof what, "\"%s\", which this API does not have", word);
        return pass_over(p, what);
    }
}

/* The recorded hash of the first utterance's samples. */
static int recorded(const char *name, char out[65])
{
    char path[512], line[512];
    FILE *f;
    int ok = 0;

    snprintf(path, sizeof path, "tests/selfhash/%.63s.tsv", name);   /* a name is under 64 bytes */
    if ((f = fopen(path, "r")) == NULL)
        return 0;
    while (fgets(line, sizeof line, f) != NULL)
        if (strncmp(line, "wave\t", 5) == 0 && strlen(line) >= 5 + 64) {
            memcpy(out, line + 5, 64);
            out[64] = '\0';
            ok = 1;
        }
    fclose(f);
    return ok;
}

static outcome play_session(const char *name, play *p)
{
    char path[512], *line = NULL, *lines[256], *lang = NULL;
    size_t cap = 0, n = 0;
    FILE *f;
    outcome o = PLAYED;
    int ended = 0;

    snprintf(path, sizeof path, "tests/corpus/%.63s.cls", name);
    if ((f = fopen(path, "r")) == NULL)
        return BROKEN;
    while (n < 256 && getline(&line, &cap, f) >= 0) {
        size_t len = strlen(line);

        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len == 0 || line[0] == '#')
            continue;
        lines[n++] = strdup(line);
    }
    free(line);
    fclose(f);

    /* the language first: a session's settings are made on its engine */
    for (size_t i = 0; i < n; i++)
        if (strncmp(lines[i], "lang ", 5) == 0)
            lang = lines[i] + 5;
    for (size_t i = 0; i < sizeof UTF8_TEXTS / sizeof UTF8_TEXTS[0]; i++)
        if (strcmp(UTF8_TEXTS[i].session, name) == 0)
            p->utf8_text = UTF8_TEXTS[i].text;
    if (lang != NULL && clarus_language_find(lang) == NULL) {
        o = pass_over(p, "a language this build lacks");
        goto out;
    }
    if (lang != NULL && (strncmp(lang, "ja", 2) == 0 || strncmp(lang, "ko", 2) == 0 || strncmp(lang, "zh", 2) == 0) &&
        p->utf8_text == NULL) {
        o = pass_over(p, "native bytes with no UTF-8 copy here");
        goto out;
    }
    p->utf8 = lang != NULL && strncmp(lang, "pl", 2) == 0;
    p->e = rec_engine(lang, &p->r);
    for (size_t i = 0; i < n && o == PLAYED && !ended; i++) {
        char *sp = strchr(lines[i], ' ');

        if (strncmp(lines[i], "lang ", 5) == 0)
            continue;
        if (sp != NULL)
            *sp++ = '\0';
        o = step(p, lines[i], sp, &ended);
    }
    if (o == PLAYED && !ended)
        o = clarus_engine_finish(p->e) == CLARUS_OK ? PLAYED : BROKEN;
out:
    for (size_t i = 0; i < n; i++)
        free(lines[i]);
    return o;
}

static int by_name(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

int main(int argc, char **argv)
{
    static play p;
    static char names[128][64];
    size_t nn = 0;
    int played = 0, over = 0;
    DIR *dir;
    struct dirent *de;

    (void)argc;
    (void)argv;
    /* the sessions: every .cls file of tests/corpus with a recorded hash, in the order of their names */
    dir = opendir("tests/corpus");
    if (dir == NULL) {
        fputs("t_parity: cannot list tests/corpus\n", stderr);
        return 1;
    }
    while (nn < 128 && (de = readdir(dir)) != NULL) {
        size_t n = strlen(de->d_name);

        if (n > 4 && n - 4 < sizeof names[0] && strcmp(de->d_name + n - 4, ".cls") == 0) {
            memcpy(names[nn], de->d_name, n - 4);
            names[nn][n - 4] = '\0';
            nn++;
        }
    }
    closedir(dir);
    qsort(names, nn, sizeof names[0], by_name);

    for (size_t i = 0; i < nn; i++) {
        char want[65], got[65];
        outcome o;

        if (!recorded(names[i], want))
            continue;
        memset(&p, 0, sizeof p);
        o = play_session(names[i], &p);
        if (o == PASSED_OVER) {
            printf("t_parity: %s: passed over (%s)\n", names[i], p.why);
            over++;
        } else if (o == BROKEN) {
            fprintf(stderr, "t_parity: %s: the API refused a step of it\n", names[i]);
            check_failures++;
        } else {
            hash_samples(p.r.pcm, p.r.samples, got);
            if (strcmp(got, want) != 0) {
                fprintf(stderr, "t_parity: %s: the samples differ from ECI's (%.16s, not %.16s; %zu samples)\n",
                        names[i], got, want, p.r.samples);
                check_failures++;
            }
            played++;
        }
        if (p.dict != NULL)
            clarus_dict_free(p.dict);
        clarus_engine_free(p.e);
        rec_clear(&p.r);
    }
    printf("t_parity: %d sessions as ECI spoke them, %d passed over\n", played, over);
    CHECK(played >= 30);
    return check_end("t_parity");
}
