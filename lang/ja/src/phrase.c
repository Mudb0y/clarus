/*
 * lang/ja/src/phrase.c -- Japanese accent-phrase grouping and pitch-accent combination.
 *
 * Combines content words with dependent particles, auxiliaries, and suffixes (Kubozono 2015,
 * ch. 8 & 11):
 *   - particles, auxiliaries, and suffixes attach to the preceding word; prefixes attach forward;
 *   - sentence-final address particles, non-fusing `te`-auxiliaries, and dependent light verbs
 *     (aru, iru, suru, kuru, and under JA_CV_BEING also nai, dekiru; Martin 1975) start a
 *     dependent phrase leaning on the preceding phrase;
 *   - adjacent nouns combine into one compound phrase up to COMPOUND morae.
 *
 * Phrase accents start from UniDic's accent nucleus and apply Sagisaka & Sato (1983) concatenation
 * rules (F1..F6, C1..C5), plus verb ta/te and adjective -ku accent shifts (Kubozono 2015, ch. 11).
 */
#include <stdio.h>
#include <string.h>

#include "base/scratch.h"
#include "ja.h"

enum { COMPOUND = 8 };



static bool tag_is(const ja_morph *m, const char *t) { return strcmp(m->tag, t) == 0; }
static bool tag_starts(const ja_morph *m, char c) { return m->tag[0] == c; }

static bool leans(const ja_morph *m)
{
    return (tag_starts(m, 'P') && !tag_is(m, "Pn")) || tag_is(m, "X") || tag_starts(m, 'S') || tag_is(m, "Qx");
}

static bool is_noun(const ja_morph *m) { return tag_is(m, "N") || tag_is(m, "Np") || tag_is(m, "Nn"); }
static bool is_verb(const ja_morph *m) { return tag_is(m, "V") || tag_is(m, "Vx"); }

/* The pronunciation of a word as katakana bytes, or its written form's kana. */
static bool katakana_word(const ja_text *t, const ja_morph *m)
{
    for (uint32_t i = m->b; i < m->e; i++)
        if (!(t->cp[i] >= 0x30A1 && t->cp[i] <= 0x30FC))
            return false;
    return m->e > m->b;
}

static int morae_of(const ja_ids *ids, const ja_dict *d, const ja_text *t, const ja_morph *m, ja_mora *out,
                    size_t cap)
{
    /* katakana words are read directly by written kana rather than dictionary long-vowel forms */
    if (m->pron != NULL && !katakana_word(t, m))
        return ja_reading_morae(ids, m, out, cap);
    bool kana = true;
    for (uint32_t i = m->b; i < m->e; i++)
        if (!ja_is_kana(t->cp[i]))
            kana = false;
    if (kana)
        return ja_kana_morae(ids, t->cp + m->b, m->e - m->b, out, cap);
    /* a word the dictionary lacks: each character by its own commonest reading, kana as kana */
    size_t n = 0;
    for (uint32_t i = m->b; i < m->e; i++) {
        int k;
        if (ja_is_kana(t->cp[i])) {
            k = ja_kana_morae(ids, t->cp + i, 1, out + n, cap - n);
        } else {
            ja_morph one;
            if (!ja_dict_best(d, t->cp + i, 1, &one) || one.pron == NULL)
                continue;                   /* no reading: the character is passed over */
            k = ja_reading_morae(ids, &one, out + n, cap - n);
        }
        if (k < 0)
            return k;
        n += (size_t)k;
    }
    return (int)n;
}

/* Default loanword accent (Kubozono 2015, ch. 8): unaccented for <= 3 morae; otherwise
   antepenultimate mora (retracted if non-moraic-onset: N, Q, or long-vowel tail). */
static int loanword_accent(const ja_mora *m, int k)
{
    if (k <= 3)
        return 0;
    int at = k - 2;                         /* the third mora from the end, from 1 */
    while (at > 1 && m[at - 1].kind != JA_MORA_PLAIN)
        at--;
    return at;
}

/* The pronunciation as ASCII letters, for what a phrase ends in ("wa", "de" ...). */
static void ends_of(const ja_ids *ids, const ja_morph *m, const ja_mora *mo, int n, char *out, size_t cap)
{
    static const struct { uint8_t slot; char letter; } endings[] = {
        {JA_a, 'a'}, {JA_i, 'i'}, {JA_u, 'u'}, {JA_e, 'e'}, {JA_o, 'o'},
        {JA_w, 'w'}, {JA_d, 'd'}, {JA_g, 'g'}, {JA_n, 'n'}, {JA_m, 'm'},
        {JA_k, 'k'}, {JA_r, 'r'}, {JA_t, 't'}, {JA_y, 'y'}
    };
    out[0] = 0;
    if (tag_starts(m, 'P') && !tag_is(m, "Pn")) {
        size_t o = 0;
        for (int i = 0; i < n && o + 3 < cap; i++) {
            for (int k = 0; k < mo[i].nph && o + 2 < cap; k++) {
                int16_t p = mo[i].ph[k];
                char letter = '?';
                for (size_t j = 0; j < sizeof endings / sizeof endings[0]; j++) {
                    if (p == ids->ph[endings[j].slot]) {
                        letter = endings[j].letter;
                        break;
                    }
                }
                out[o++] = letter;
            }
        }
        out[o] = 0;
    } else if (tag_is(m, "D")) {
        strcpy(out, "adv");
    } else if (tag_is(m, "C")) {
        strcpy(out, "conj");
    } else if (!tag_is(m, "N") && !tag_is(m, "Np") && !tag_is(m, "Nn") && !tag_is(m, "Pn")) {
        strcpy(out, "pred");                /* a verb, an adjective, an auxiliary: not a bare noun */
    }
}

/* ---- accent combination ----------------------------------------------------------------------- */

static const char *head_kind(const ja_morph *prev)
{
    if (is_verb(prev)) return "V";
    if (tag_is(prev, "A") || tag_is(prev, "Ax")) return "A";
    if (tag_is(prev, "Q")) return "Q";
    if (tag_is(prev, "X")) return "X";
    if (tag_starts(prev, 'P') && !tag_is(prev, "Pn")) return "P";
    if (tag_is(prev, "D")) return "D";
    return "N";
}

static int parse_int(const uint8_t *s, size_t n, size_t *i)
{
    int sign = 1, v = 0;
    if (*i < n && s[*i] == '-') {
        sign = -1;
        (*i)++;
    }
    while (*i < n && s[*i] >= '0' && s[*i] <= '9')
        v = v * 10 + (s[(*i)++] - '0');
    return sign * v;
}

/* Applies the accent combination type of m to a phrase of L morae with nucleus nuc, m having k
   morae and its own accent type. Returns the new nucleus. */
static int combine(const ja_morph *head, const ja_morph *m, int L, int k, int nuc)
{
    const uint8_t *s = m->acon;
    size_t n = m->nacon;
    if (n == 0)
        return nuc;
    if (s[0] == 'C' && n >= 2) {        /* a compound */
        int own = m->atype > 0 ? m->atype : 0;
        switch (s[1]) {
        case '1': return own > 0 ? L + own : 0;
        case '2': return L + 1;
        case '3': return L;
        case '4': return 0;
        case '5': return nuc;
        default: return nuc;
        }
    }
    if (s[0] == 'P')                    /* a prefix's type: the word keeps its own accent */
        return nuc;
    const char *want = head_kind(head);
    size_t wn = strlen(want);
    for (size_t i = 0; i < n;) {
        size_t j = i;
        while (j < n && s[j] != '%' && s[j] != ',')
            j++;
        if (j >= n || s[j] != '%') {    /* not a rule: skip to the next comma */
            while (i < n && s[i] != ',') i++;
            i++;
            continue;
        }
        bool match = j - i == wn && memcmp(s + i, want, wn) == 0;
        size_t p = j + 1;
        int type = (p + 1 < n && s[p] == 'F') ? s[p + 1] - '0' : 0;
        p += 2;
        int x = 0, y = 0;
        if (p < n && s[p] == '@') {
            p++;
            x = parse_int(s, n, &p);
            if (type == 6 && p < n && s[p] == ',') {
                p++;
                y = parse_int(s, n, &p);
            }
        }
        if (match) {
            int r = nuc;
            switch (type) {
            case 1: r = nuc; break;
            case 2: r = nuc == 0 ? L + x : nuc; if (nuc == 0 && x == 0 && L == 0) r = 0; break;
            case 3: r = nuc != 0 ? L + x : 0; break;
            case 4: r = L + x; break;
            case 5: r = 0; break;
            case 6: r = nuc == 0 ? L + x : L + y; break;
            default: break;
            }
            if (r < 0 || r > L + k)
                r = r < 0 ? 1 : L + k;
            if (r == 0 && (type == 2 || type == 4 || type == 6) && L + x <= 0 && (type != 2 || nuc == 0))
                r = 1;
            return r;
        }
        while (p < n && s[p] != ',')
            p++;
        i = p + 1;
    }
    return nuc;
}

static bool special(const ja_mora *m) { return m->kind != JA_MORA_PLAIN; }

/* The te and ta forms of an accented verb (the header). */
static int ta_form(const ja_phrase *ph, int L)
{
    int at = L - 1;                     /* the second mora before the ending, from 1 */
    while (at > 1 && special(&ph->mora[at - 1]))
        at--;
    return at < 1 ? 1 : at;
}

static bool ta_ending(const ja_text *t, const ja_morph *m)
{
    if (m->e - m->b == 0)
        return false;
    uint32_t c = t->cp[m->b];
    bool tade = c == 0x305F || c == 0x3060 || c == 0x3066 || c == 0x3067;   /* ta da te de */
    return tade && (tag_is(m, "X") || tag_is(m, "Pj"));
}

/* Sentence-final address particles (yo, ne, wa, sa, zo, ze; Martin 1975) form independent
   phrases; other final particles (ka, no, na, ...) attach directly to the preceding phrase. */
static bool interactional(const ja_text *t, const ja_morph *m)
{
    static const uint16_t first[] = { 0x3088, 0x306D, 0x308F, 0x3055, 0x305E, 0x305C };  /* yo ne wa sa zo ze */
    uint32_t c = t->cp[m->b];
    for (size_t i = 0; i < sizeof first / sizeof first[0]; i++)
        if (c == first[i])
            return true;
    return false;
}

/* Topic/binding particles wa and mo after a case particle (niwa, dewa, nimo): an unaccented phrase
   receives accent on the case particle (Kubozono 2015, ch. 11). */
static bool topic_after_case(const ja_text *t, const ja_morph *prev, const ja_morph *w)
{
    uint32_t c = t->cp[w->b];
    return tag_is(prev, "Pc") && tag_is(w, "Pb") && w->e - w->b == 1 && (c == 0x306F || c == 0x3082);
}

/* An auxiliary that conjugates as a verb of the lower one-row class (the passive and causative
   reru, rareru, seru, saseru): the forms of a verb made with it take the verb's rules of the ta
   and te forms (Kubozono 2015, chapter 11). */
static bool verb_like_aux(const ja_morph *m)
{
    return tag_is(m, "X") && ja_feat_is(m, 4, "下一段");
}

/* A word of one character c. */
static bool is_char(const ja_text *t, const ja_morph *m, uint32_t c)
{
    return m->e - m->b == 1 && t->cp[m->b] == c;
}

/* The colloquial topic particle tte (って), which puts the accent on the mora before it. */
static bool quote_tte(const ja_text *t, const ja_morph *m)
{
    return tag_is(m, "Pa") && m->e - m->b == 2 && t->cp[m->b] == 0x3063 && t->cp[m->b + 1] == 0x3066;
}

/* The contracted te-iru (teru, teta, deru, deta: the auxiliary written in two kana, te or de and
   ru or ta). */
static bool teru(const ja_text *t, const ja_morph *m)
{
    if (m->e - m->b != 2)
        return false;
    uint32_t a = t->cp[m->b], b = t->cp[m->b + 1];
    return (a == 0x3066 || a == 0x3067) && (b == 0x308B || b == 0x305F);
}

/* The te form: the conjunctive particle te or de after a verb or an adjective. */
static bool te_form(const ja_text *t, const ja_morph *m)
{
    uint32_t c = t->cp[m->b];
    return m->e - m->b == 1 && (c == 0x3066 || c == 0x3067);
}

/* Conjectural copula forms (deshō, darō) after a verb or adjective start a dependent phrase. */
static bool conjecture(const ja_morph *m)
{
    return ja_feat_is(m, 5, "意志推量形") && (ja_feat_is(m, 4, "助動詞-デス") || ja_feat_is(m, 4, "助動詞-ダ"));
}

/* ---- the existential and the irregular verbs ------------------------------------------------- */

/* Dependent light-verb predicate heads: existential/irregular verbs (aru, iru, suru, kuru) plus
   nai and dekiru when JA_CV_BEING is active (Martin 1975). */
static bool light_verb(const ja_text *t, const ja_morph *m, unsigned off)
{
    uint32_t c = t->cp[m->b];
    if (!(off & JA_CV_BEING) && (tag_is(m, "Ax") || tag_is(m, "A")) && (c == 0x306A || c == 0x7121) &&
        m->e - m->b <= 3 && ja_feat_is(m, 4, "形容詞"))
        return true;                    /* nai, the negative of aru */
    if (!is_verb(m))
        return false;
    if (ja_feat_is(m, 4, "サ行変格") || ja_feat_is(m, 4, "カ行変格"))
        return m->e - m->b <= 2;         /* suru and kuru themselves, not their compounds */
    if (tag_is(m, "Vx") && (c == 0x3044 || c == 0x5C45) && ja_feat_is(m, 4, "上一段"))
        return true;                    /* iru */
    if (tag_is(m, "Vx") && (c == 0x3042 || c == 0x6709 || c == 0x5728) && ja_feat_is(m, 4, "五段"))
        return true;                    /* aru */
    if (off & JA_CV_BEING)
        return false;
    if (tag_is(m, "Vx") && (c == 0x3067 || c == 0x51FA) && ja_feat_is(m, 4, "上一段") && m->e - m->b <= 4)
        return true;                    /* dekiru */
    return false;
}

/* True if the phrase has no audible pitch drop (unaccented, or nucleus in its final syllable). */
static bool no_accent_heard(const ja_phrase *ph)
{
    int last = 0;                           /* the first mora of the last syllable, from 1 */
    for (int i = 0; i < ph->nmora; i++)
        if (ph->mora[i].kind == JA_MORA_PLAIN)
            last = i + 1;
    return ph->nucleus == 0 || ph->nucleus >= last;
}

/* ---- grouping ---------------------------------------------------------------------------------- */

/* Formats boundary tag pair and leading chars (`N|V|...`) for phrase-break diagnostics. */
static void label(char *out, size_t cap, const ja_text *t, const ja_morph *prev, const ja_morph *w)
{
    int n = snprintf(out, cap, "%s|%s|", prev != NULL ? prev->tag : "^", w->tag);
    for (uint32_t i = w->b; i < w->e && n > 0 && (size_t)n + 4 < cap; i++) {
        uint32_t c = t->cp[i];
        if (c < 0x80) out[n++] = (char)c;
        else if (c < 0x800) { out[n++] = (char)(0xC0 | (c >> 6)); out[n++] = (char)(0x80 | (c & 63)); }
        else { out[n++] = (char)(0xE0 | (c >> 12)); out[n++] = (char)(0x80 | ((c >> 6) & 63)); out[n++] = (char)(0x80 | (c & 63)); }
    }
    if (n > 0 && (size_t)n < cap)
        out[n] = 0;
}

static int start_phrase(ja_phrase *out, size_t cap, size_t *np)
{
    if (*np >= cap)
        return CLARUS_E_LIMIT;
    ja_phrase *p = &out[(*np)++];
    memset(p, 0, sizeof *p);
    return 0;
}

/* ja_phrases's large temporaries, on the scratch stack (base/scratch.h). */
struct phrases_tmp {
    ja_mora mo[JA_MAX_MORA];
};

static int phrases_with(const ja_ids *ids, const ja_dict *d, const ja_text *t, const ja_morph *m, size_t n,
                        ja_phrase *out, size_t cap, size_t *np, struct phrases_tmp *tmp)
{
    size_t first = *np;
    const ja_morph *head = NULL, *prev = NULL;
    int case_start = 0;
    for (size_t i = 0; i < n; i++) {
        const ja_morph *w = &m[i];
        if (*np > first && prev && (prev->flags & JA_DIGITS) && (is_char(t, w, '%') || is_char(t, w, 0xFF05))) {
            static const uint8_t percent[] = "パーセント";
            ja_phrase *number = &out[*np - 1];
            int len = number->nmora;
            int extra = ja_kana_bytes(ids, percent, sizeof percent - 1, false, number->mora + len, JA_MAX_MORA - len);
            if (extra < 0)
                return extra;
            number->nmora += extra;
            number->nucleus = len + 3;
            number->text_end = w->e;
            prev = w;
            continue;
        }
        if (tag_starts(w, 'Y') && !(w->flags & (JA_DIGITS | JA_LATIN)) && !ja_is_kana(t->cp[w->b]))
            continue;                       /* a symbol: no sound of its own */
        if (w->flags & JA_DIGITS) {
            size_t used = 0;
            int rc = ja_number(ids, d, t, m + i, n - i, &used, out, cap, np);
            if (rc != 0)
                return rc;
            i += used - 1;
            head = prev = &m[i];            /* what follows leans on the number as on a noun */
            continue;
        }
        if (w->flags & JA_LATIN) {
            int rc = start_phrase(out, cap, np);
            if (rc == 0)
                rc = ja_latin(ids, d, t, w->b, w->e, &out[*np - 1]);
            if (rc != 0)
                return rc;
            out[*np - 1].text_end = w->e;
            head = prev = w;
            continue;
        }
        int k;
        if (w->e - w->b == 2 && t->cp[w->b] == 0x4F55 && t->cp[w->b + 1] == 0x6642 &&
            ((prev && is_char(t, prev, 0x4ECA)) || (w->e < t->n && t->cp[w->e] == 0x3067))) {
            /* 何時 in a clock question is nanji, as opposed to itsu (when). */
            static const uint8_t nanji[] = "ナンジ";
            k = ja_kana_bytes(ids, nanji, sizeof nanji - 1, false, tmp->mo, JA_MAX_MORA);
        } else {
            k = morae_of(ids, d, t, w, tmp->mo, JA_MAX_MORA);
        }
        if (k < 0)
            return k;
        ja_phrase *ph = *np > first ? &out[*np - 1] : NULL;
        bool join = ph != NULL && prev != NULL && head != NULL;
        bool dependent = false, sahen = false, after_te = false;
        if (join) {
            if (tag_is(w, "Pf") && !(d->off & JA_CV_JOIN) && !(d->off & JA_CV_ADDRESS) &&
                (tag_is(prev, "Pf") || no_accent_heard(ph))) {
                join = true;                /* a final particle after another, or after a phrase with
                                               no accent heard, joins it (convention `join`) */
            } else if ((tag_is(w, "Pf") && ((d->off & JA_CV_ADDRESS) || interactional(t, w))) ||
                (tag_is(w, "X") && conjecture(w) && (is_verb(prev) || tag_is(prev, "A")))) {
                join = false;
                dependent = true;
            } else if (leans(w) || tag_is(prev, "Fp")) {
                join = true;
            } else if (is_noun(w) && is_noun(prev) && !leans(prev) && ph->nmora + k <= COMPOUND) {
                join = true;
            } else if (!(d->off & JA_CV_SAHEN) && is_noun(prev) && is_verb(w) && ja_feat_is(w, 4, "サ行変格") &&
                       (no_accent_heard(ph) || (d->off & JA_CV_JOIN))) {
                join = true;                /* a verbal noun with no accent heard and suru: one verb */
                sahen = true;
            } else if ((tag_is(w, "Vx") || tag_is(w, "Ax")) && tag_is(prev, "Pj") && te_form(t, prev)) {
                /* after the te form: one phrase with a te form that has no accent, its own after
                   one that has */
                join = no_accent_heard(ph) && !(d->off & JA_CV_TE);
                dependent = !join;
                after_te = join;
            } else if (is_verb(w) && light_verb(t, w, d->off) && !(d->off & JA_CV_JOIN) &&
                       no_accent_heard(ph)) {
                /* a verb of the class of light_verb after a phrase with no accent heard joins it,
                   with the accent on the verb's first mora, as an auxiliary after the te form does
                   (convention `join`) */
                join = true;
                after_te = true;
            } else {
                join = false;
                if (light_verb(t, w, d->off))
                    dependent = true;
            }
        }
        /* A moraic nasal or geminate belongs to the preceding mora,
           even if the lattice found a separate symbol. */
        if (ph && k > 0 && tmp->mo[0].kind != JA_MORA_PLAIN && ja_is_kana(t->cp[w->b]))
            join = true;
        if (k == 0 && join)
            continue;
        int own = w->atype > 0 ? w->atype : 0;
        if (own > 1 && (tag_is(w, "A") || tag_is(w, "Ax")) && ja_feat_is(w, 5, "連用形") &&
            own <= k)
            own--;                          /* the -ku form of an accented adjective (the header) */
        if (katakana_word(t, w) && ((tag_is(w, "Np") && !(d->off & JA_CV_NAMES)) || (w->flags & JA_UNKNOWN)))
            own = loanword_accent(tmp->mo, k); /* loanword antepenultimate accent rule */
        if (!join) {
            int rc = start_phrase(out, cap, np);
            if (rc != 0)
                return rc;
            ph = &out[*np - 1];
            label(ph->cut, sizeof ph->cut, t, prev, w);
            ph->dependent = dependent;
            ph->nucleus = own;
            head = w;
            if (ph->nucleus > k)
                ph->nucleus = 0;
        } else {
            int L = ph->nmora;
            int nuc = ph->nucleus;
            if (ph->njoin < 16) {
                ph->joins[ph->njoin] = (uint16_t)L;
                label(ph->jtag[ph->njoin], sizeof ph->jtag[0], t, prev, w);
                ph->njoin++;
            }
            /* The polite auxiliary carries the accent even after a flat
               verbal noun + suru or an attached te-iru. */
            if (tag_is(w, "X") && w->e - w->b == 2 && t->cp[w->b] == 0x307E &&
                (t->cp[w->b + 1] == 0x3059 || t->cp[w->b + 1] == 0x3057 || t->cp[w->b + 1] == 0x305B))
                nuc = L + (t->cp[w->b + 1] == 0x305B ? 2 : 1); /* masu, mashi-, mase- */
            else if (w->e - w->b == 4 && t->cp[w->b] == 0x304F && t->cp[w->b + 1] == 0x3060 &&
                     t->cp[w->b + 2] == 0x3055 && t->cp[w->b + 3] == 0x3044)
                nuc = L + 3;                /* kudasai */
            else if (sahen)
                ;                           /* the noun keeps its accent */
            else if (after_te)
                nuc = L + 1;                /* on the first mora of the auxiliary verb */
            else if ((is_verb(prev) || verb_like_aux(prev)) && ta_ending(t, w) && nuc != 0)
                nuc = ta_form(ph, L);
            else if (!(d->off & JA_CV_TTE) && quote_tte(t, w))
                nuc = L;                    /* tte: accent on preceding mora */
            else if (!(d->off & JA_CV_TO) && nuc == 0 && is_char(t, w, 0x3068) &&
                     (tag_is(w, "Pc") || tag_is(w, "Pj")) && (is_verb(prev) || tag_is(prev, "X") ||
                                                              tag_is(prev, "A") || tag_is(prev, "Ax")))
                nuc = L;                    /* to after a predicate: accent on predicate's last mora */
            else if (!(d->off & JA_CV_TERU) && nuc == 0 && tag_is(w, "X") && is_verb(head) && teru(t, w))
                nuc = L + 1;                /* teru/teta: accent on auxiliary's first mora */
            else if (tag_is(prev, "Fp"))
                nuc = w->atype > 0 ? L + w->atype : (nuc != 0 ? nuc : 0);
            else if (nuc == 0 && !(d->off & JA_CV_CASEWA) && topic_after_case(t, prev, w))
                nuc = case_start;           /* ni-wa, de-wa, ni-mo: on the case particle */
            else
                nuc = combine(head, w, L, k, nuc);
            if (w->e >= 3 && t->cp[w->e - 3] == 0x307E && t->cp[w->e - 2] == 0x305B &&
                t->cp[w->e - 1] == 0x3093 && L + k >= 3)
                nuc = L + k - 1;            /* mase + n */
            ph->nucleus = nuc;
        }
        if (tag_is(w, "Pc"))
            case_start = ph->nmora + 1;
        for (int j = 0; j < k && ph->nmora < JA_MAX_MORA; j++)
            ph->mora[ph->nmora++] = tmp->mo[j];
        ends_of(ids, w, tmp->mo, k, ph->ends, sizeof ph->ends);
        if (!join) {
            if (tag_is(w, "D")) strcpy(ph->starts, "adv");
            else if (tag_is(w, "A") && ja_feat_is(w, 5, "連体形")) strcpy(ph->starts, "adj");
            else if (tag_is(w, "R")) strcpy(ph->starts, "adj");
        }
        if (join && tag_is(w, "Pc") && strcmp(ph->ends, "ni") == 0 && (tag_is(head, "Q") || tag_is(head, "A")))
            strcpy(ph->starts, "niadv");
        ph->text_end = w->e;
        prev = w;
    }
    /* the small tsu, now that each phrase is whole; an accent beyond the phrase is none */
    for (size_t p = first; p < *np; p++) {
        /* Character navigation must also speak an isolated ん or っ. */
        if (n == 1 && out[p].nmora == 1 && out[p].mora[0].kind != JA_MORA_PLAIN) {
            uint32_t kana = out[p].mora[0].kind == JA_MORA_N ? 0x30A6 : 0x30C4;
            int k = ja_kana_morae(ids, &kana, 1, out[p].mora, JA_MAX_MORA);
            if (k < 0)
                return k;
            out[p].nmora = k;
        }
        while (out[p].nmora > 0 && out[p].mora[0].kind != JA_MORA_PLAIN) {
            /* a phrase does not begin with a small tsu, a long mark or n */
            memmove(out[p].mora, out[p].mora + 1, (size_t)(out[p].nmora - 1) * sizeof out[p].mora[0]);
            out[p].nmora--;
            if (out[p].nucleus > 0)
                out[p].nucleus--;
        }
        int before = out[p].nmora;
        out[p].nmora = ja_morae_close(ids, out[p].mora, out[p].nmora);
        if (out[p].nmora < before && out[p].nucleus > out[p].nmora)
            out[p].nucleus = out[p].nmora;
        if (out[p].nucleus > out[p].nmora)
            out[p].nucleus = 0;
    }
    return 0;
}

int ja_phrases(const ja_ids *ids, const ja_dict *d, const ja_text *t, const ja_morph *m, size_t n,
               ja_phrase *out, size_t cap, size_t *np)
{
    size_t mark = clarus_scratch_mark();
    struct phrases_tmp *tmp = CLARUS_SCRATCH_NEW(struct phrases_tmp, 1);
    int rc = tmp != NULL ? phrases_with(ids, d, t, m, n, out, cap, np, tmp) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}
