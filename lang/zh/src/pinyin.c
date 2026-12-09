/*
 * lang/zh/src/pinyin.c -- Hanyu Pinyin -> Mandarin phoneme inventory mapping, erhua fusion,
 * and nasal coda place assimilation (iso-7098, duanmu-2007, lin-2007).
 */
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "zh_int.h"

static bool set_ph(zh_syl *sy, const char *s, int tone)
{
    size_t n = strlen(s);
    if (n == 0 || n > sizeof sy->ph)
        return false;
    memcpy(sy->ph, s, n);
    sy->nph = (uint8_t)n;
    sy->tone = (uint8_t)(tone < 0 ? 0 : tone > 4 ? 4 : tone);
    sy->lex_tone = sy->tone;
    sy->stress = sy->tone == 0 ? 0u : 1u;
    return true;
}

typedef struct fin_entry {
    const char *key;
    const char *val;
} fin_entry;

static const char *lookup_fin(const fin_entry *tbl, size_t n, const char *k)
{
    for (size_t i = 0; i < n; i++)
        if (strcmp(tbl[i].key, k) == 0)
            return tbl[i].val;
    return NULL;
}

bool zh_pinyin_to_syl(const char *py_in, size_t py_len, int tone, bool is_typed_py, zh_syl *out)
{
    return zh_pinyin_to_syl_ex(py_in, py_len, tone, tone, is_typed_py, out);
}

static bool pinyin_to_syl_core(const char *py_in, size_t py_len, int tone, int lex_tone, bool is_typed_py, zh_syl *out);

bool zh_pinyin_to_syl_ex(const char *py_in, size_t py_len, int tone, int lex_tone, bool is_typed_py, zh_syl *out)
{
    if (!pinyin_to_syl_core(py_in, py_len, tone, lex_tone, is_typed_py, out))
        return false;
    out->lex_tone = (uint8_t)(lex_tone < 0 ? 0 : lex_tone > 4 ? 4 : lex_tone);
    return true;
}

static bool pinyin_to_syl_core(const char *py_in, size_t py_len, int tone, int lex_tone, bool is_typed_py, zh_syl *out)
{
    char buf[32];
    char ini[4];
    char fin_buf[24];
    char res[12];
    char ini_c = 0;

    if (py_in == NULL || py_len == 0 || py_len >= sizeof buf || out == NULL)
        return false;
    memset(out, 0, sizeof *out);
    for (size_t i = 0; i < py_len; i++) {
        unsigned char c = (unsigned char)py_in[i];
        if (c >= 'A' && c <= 'Z')
            buf[i] = (char)(c - 'A' + 'a');
        else if (c >= 'a' && c <= 'z')
            buf[i] = (char)c;
        else
            return false;
    }
    buf[py_len] = '\0';

    /* Standalone nasals / interjections */
    if (strcmp(buf, "ng") == 0)  return set_ph(out, "GG", tone);
    if (strcmp(buf, "n") == 0)   return set_ph(out, "n", tone);
    if (strcmp(buf, "m") == 0)   return set_ph(out, "m", tone);
    if (strcmp(buf, "hm") == 0)  return set_ph(out, "hm", tone);
    if (strcmp(buf, "hng") == 0) return set_ph(out, "hGG", tone);
    /* Typed Pinyin apical consonant shortcut R / r */
    if (is_typed_py && strcmp(buf, "r") == 0) return false;

    /* Typed Pinyin umlaut & y-prefixed special tokens */
    if (is_typed_py) {
        if (strcmp(buf, "nyu") == 0) return set_ph(out, "nyY", tone);
        if (strcmp(buf, "lyu") == 0) return set_ph(out, "lyY", tone);
        if (strcmp(buf, "nye") == 0) return set_ph(out, "nyE", tone);
        if (strcmp(buf, "lye") == 0) return set_ph(out, "lyE", tone);
        if (strcmp(buf, "nve") == 0) return set_ph(out, "nvV", tone);
        if (strcmp(buf, "lve") == 0) return set_ph(out, "lvV", tone);
        if (strcmp(buf, "jyu") == 0) return set_ph(out, "jyY", tone);
        if (strcmp(buf, "qyu") == 0) return set_ph(out, "qyY", tone);
        if (strcmp(buf, "xyu") == 0) return set_ph(out, "xyY", tone);
        if (strcmp(buf, "nv") == 0 || strcmp(buf, "lv") == 0)
            return false; /* bare nv/lv stay Latin in typed mode */
    }

    /* Extract initial */
    const char *fin = buf;
    ini[0] = '\0';
    if (strncmp(buf, "zh", 2) == 0 || strncmp(buf, "ch", 2) == 0 || strncmp(buf, "sh", 2) == 0) {
        ini[0] = buf[0]; ini[1] = buf[1]; ini[2] = '\0';
        ini_c = buf[0] == 'z' ? 'Z' : buf[0] == 'c' ? 'C' : 'S';
        fin = buf + 2;
    } else if (strchr("bpmfdtnlgkhjqxzcsryw", buf[0]) != NULL) {
        ini[0] = buf[0]; ini[1] = '\0';
        fin = buf + 1;
        switch (buf[0]) {
        case 'z': ini_c = 'D'; break;
        case 'c': ini_c = 'T'; break;
        default:  ini_c = buf[0]; break;
        }
    }

    if (strlen(fin) >= sizeof fin_buf - 4)
        return false;
    strcpy(fin_buf, fin);

    /* Zero-initial y- */
    if (ini[0] == 'y') {
        static const fin_entry y_tbl[] = {
            {"i", "yi"}, {"in", "yIn"}, {"ing", "yIG"},
            {"u", "yY"}, {"ue", "yHE"}, {"uan", "yHAn"}, {"un", "yYn"},
            {"a", "ya"}, {"o", "yo"}, {"e", "yE"}, {"ao", "yW"},
            {"an", "yAn"}, {"ang", "yaG"}, {"ong", "yUG"}
        };
        if (strcmp(fin_buf, "ou") == 0) {
            bool keep_yO = (tone == 3 || tone == 4 || (tone == 0 && (lex_tone == 3 || lex_tone == 4)));
            return set_ph(out, keep_yO ? "yO" : "yu", tone);
        }
        const char *v = lookup_fin(y_tbl, sizeof y_tbl / sizeof y_tbl[0], fin_buf);
        if (v != NULL)
            return set_ph(out, v, tone);
        return false;
    }

    /* Zero-initial w- */
    if (ini[0] == 'w') {
        static const fin_entry w_tbl[] = {
            {"u", "wu"}, {"a", "wa"}, {"o", "wo"}, {"ai", "wB"},
            {"ei", "we"}, {"an", "wAn"}, {"en", "w@n"}, {"ang", "waG"}, {"eng", "w@G"}
        };
        const char *v = lookup_fin(w_tbl, sizeof w_tbl / sizeof w_tbl[0], fin_buf);
        if (v != NULL)
            return set_ph(out, v, tone);
        return false;
    }

    if (fin_buf[0] == '\0')
        return false;

    /* -iu abbreviation (lin-2007: T1/T2/T0 -> yu, T3/T4 -> yO; preserve T3/4 underlying on neutral) */
    if (strcmp(fin_buf, "iu") == 0 || (!is_typed_py && strcmp(fin_buf, "iou") == 0)) {
        if (ini_c == 0)
            return false;
        bool keep_yO = (tone == 3 || tone == 4 || (tone == 0 && (lex_tone == 3 || lex_tone == 4)));
        snprintf(res, sizeof res, "%c%s", ini_c, keep_yO ? "yO" : "yu");
        return set_ph(out, res, tone);
    }

    /* -ui, -un contractions */
    if (strcmp(fin_buf, "ui") == 0)
        strcpy(fin_buf, "uei");
    else if (strcmp(fin_buf, "un") == 0)
        strcpy(fin_buf, (ini[0] == 'j' || ini[0] == 'q' || ini[0] == 'x') ? "vn" : "uen");

    /* u after j/q/x stands for v (iso-7098) */
    if ((ini[0] == 'j' || ini[0] == 'q' || ini[0] == 'x') && fin_buf[0] == 'u')
        fin_buf[0] = 'v';

    /* Palatals j, x drop medial y on ia/ie/iao/ian/iang/iong; q keeps y medial */
    if (ini[0] == 'j' || ini[0] == 'x') {
        static const fin_entry jx_tbl[] = {
            {"i", "i"}, {"ia", "a"}, {"ie", "E"}, {"iao", "W"}, {"ian", "An"},
            {"in", "In"}, {"iang", "aG"}, {"ing", "IG"}, {"iong", "UG"},
            {"v", "Y"}, {"ve", "HE"}, {"van", "HAn"}, {"vn", "Yn"}
        };
        const char *v = lookup_fin(jx_tbl, sizeof jx_tbl / sizeof jx_tbl[0], fin_buf);
        if (v == NULL)
            return false;
        snprintf(res, sizeof res, "%c%s", ini_c, v);
        return set_ph(out, res, tone);
    }
    if (ini[0] == 'q') {
        static const fin_entry q_tbl[] = {
            {"i", "i"}, {"ia", "ya"}, {"ie", "yE"}, {"iao", "yW"}, {"ian", "yAn"},
            {"in", "In"}, {"iang", "yaG"}, {"ing", "IG"}, {"iong", "yUG"},
            {"v", "Y"}, {"ve", "HE"}, {"van", "HAn"}, {"vn", "Yn"}
        };
        const char *v = lookup_fin(q_tbl, sizeof q_tbl / sizeof q_tbl[0], fin_buf);
        if (v == NULL)
            return false;
        snprintf(res, sizeof res, "q%s", v);
        return set_ph(out, res, tone);
    }

    /* n/l + v/ve/ue in Hanzi */
    if ((ini[0] == 'n' || ini[0] == 'l') && strcmp(fin_buf, "v") == 0) {
        snprintf(res, sizeof res, "%cY", ini_c);
        return set_ph(out, res, tone);
    }
    if ((ini[0] == 'n' || ini[0] == 'l') && (strcmp(fin_buf, "ve") == 0 || strcmp(fin_buf, "ue") == 0)) {
        snprintf(res, sizeof res, "%cHE", ini_c);
        return set_ph(out, res, tone);
    }

    /* Apical vowels after sibilants */
    if (strcmp(fin_buf, "i") == 0) {
        if (ini_c == 'Z' || ini_c == 'C' || ini_c == 'S' || ini_c == 'r') {
            snprintf(res, sizeof res, "%cR", ini_c);
            return set_ph(out, res, tone);
        }
        if (ini_c == 'D' || ini_c == 'T' || ini_c == 's') {
            snprintf(res, sizeof res, "%cc", ini_c);
            return set_ph(out, res, tone);
        }
    }

    /* General finals table */
    static const fin_entry gen_tbl[] = {
        {"a", "a"}, {"o", "o"}, {"er", "@r"},
        {"ai", "B"}, {"ei", "e"}, {"ao", "W"}, {"ou", "O"},
        {"an", "An"}, {"en", "@n"}, {"ang", "aG"}, {"eng", "@G"},
        {"i", "i"}, {"ia", "ya"}, {"ie", "yE"}, {"iao", "yW"},
        {"ian", "yAn"}, {"in", "In"}, {"iang", "yaG"}, {"ing", "IG"},
        {"u", "u"}, {"ua", "wa"}, {"uo", "wo"}, {"uai", "wB"}, {"uei", "we"},
        {"uan", "wAn"}, {"uen", "w@n"}, {"uang", "waG"}, {"ueng", "w@G"}, {"ong", "UG"},
        {"v", "Y"}, {"ve", "HE"}, {"van", "HAn"}, {"vn", "Yn"}, {"iong", "yUG"}
    };

    const char *fph = NULL;
    if (strcmp(fin_buf, "e") == 0) {
        /* Neutral -e reduces to schwa @ when tone == 0, full tone keeps V */
        fph = (ini_c != 0 && tone == 0) ? "@" : "V";
    } else {
        fph = lookup_fin(gen_tbl, sizeof gen_tbl / sizeof gen_tbl[0], fin_buf);
    }
    if (fph == NULL)
        return false;

    if (ini_c != 0)
        snprintf(res, sizeof res, "%c%s", ini_c, fph);
    else
        snprintf(res, sizeof res, "%s", fph);
    return set_ph(out, res, tone);
}

void zh_syl_apply_erhua(zh_syl *sy)
{
    /* duanmu-2007 erhua rime fusion on Mandarin phonemes */
    if (sy == NULL || sy->nph == 0)
        return;
    if (sy->ph[sy->nph - 1] == 'r')
        return;

    /* Apical R/c -> @ + r */
    if (sy->ph[sy->nph - 1] == 'R' || sy->ph[sy->nph - 1] == 'c') {
        sy->ph[sy->nph - 1] = '@';
        if (sy->nph < sizeof sy->ph)
            sy->ph[sy->nph++] = 'r';
        return;
    }

    /* -n coda dropped, following vowel adjusted: */
    if (sy->ph[sy->nph - 1] == 'n' && sy->nph >= 2) {
        sy->nph--; /* drop n */
        /* If A followed by nothing else (e.g. yAn -> y a r, An -> a r, wAn -> w a r) */
        if (sy->ph[sy->nph - 1] == 'A')
            sy->ph[sy->nph - 1] = 'a';
        /* In/IG/@n/Yn keep vowel (@, I, Y) + r */
        if (sy->nph < sizeof sy->ph)
            sy->ph[sy->nph++] = 'r';
        return;
    }

    /* ai (B) -> a + r */
    if (sy->ph[sy->nph - 1] == 'B') {
        sy->ph[sy->nph - 1] = 'a';
        if (sy->nph < sizeof sy->ph)
            sy->ph[sy->nph++] = 'r';
        return;
    }

    /* ei (e) -> @ + r (keep yE/HE intact) */
    if (sy->ph[sy->nph - 1] == 'e') {
        sy->ph[sy->nph - 1] = '@';
        if (sy->nph < sizeof sy->ph)
            sy->ph[sy->nph++] = 'r';
        return;
    }

    /* Default: keep vowel / velar nasal G and append r (gVr, kUGr, jir, tOr) */
    if (sy->nph < sizeof sy->ph)
        sy->ph[sy->nph++] = 'r';
}

void zh_apply_coda_assim(zh_syl *prev, const zh_syl *next)
{
    /* duanmu-2007: -n assimilates to m before b/p/m and to G before g/k */
    if (prev == NULL || next == NULL || prev->nph < 2 || next->nph == 0)
        return;
    if (prev->ph[prev->nph - 1] != 'n')
        return;
    char onset = next->ph[0];
    if (onset == 'b' || onset == 'p' || onset == 'm')
        prev->ph[prev->nph - 1] = 'm';
    else if (onset == 'g' || onset == 'k')
        prev->ph[prev->nph - 1] = 'G';
}

bool zh_parse_pinyin_list(const char *s, size_t n, bool is_typed, zh_word *dst, clarus_arena *a)
{
    size_t i = 0;

    (void)a;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\'' || s[i] == '-'))
            i++;
        if (i >= n)
            break;
        size_t start = i;
        while (i < n && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z')))
            i++;
        if (i == start)
            return false;
        size_t len = i - start;
        int tone = 1;
        if (i < n && s[i] >= '0' && s[i] <= '4') {
            tone = s[i] - '0';
            i++;
        } else if (i < n && s[i] == '5') {
            tone = 0;
            i++;
        }
        bool erhua = false;
        char sub[32];
        if (len >= sizeof sub)
            return false;
        memcpy(sub, s + start, len);
        sub[len] = '\0';

        zh_syl sy;
        if (!zh_pinyin_to_syl(sub, len, tone, is_typed, &sy)) {
            /* Try trailing -r erhua in typed mode */
            if (len >= 3 && (sub[len - 1] == 'r' || sub[len - 1] == 'R') &&
                zh_pinyin_to_syl(sub, len - 1, tone, is_typed, &sy)) {
                erhua = true;
            } else {
                return false;
            }
        }
        if (erhua && sy.nph < sizeof sy.ph)
            sy.ph[sy.nph++] = 'r';
        if (dst->nsyl >= dst->cap_syl) {
            uint16_t ncap = dst->cap_syl ? (uint16_t)(dst->cap_syl * 2u) : 8u;
            zh_syl *ns = clarus_arena_alloc(a, (size_t)ncap * sizeof *ns, _Alignof(zh_syl));
            if (ns == NULL)
                return false;
            if (dst->nsyl)
                memcpy(ns, dst->syl, (size_t)dst->nsyl * sizeof *ns);
            dst->syl = ns;
            dst->cap_syl = ncap;
        }
        dst->syl[dst->nsyl++] = sy;
    }
    return dst->nsyl > 0;
}
