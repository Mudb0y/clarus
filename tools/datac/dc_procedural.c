/*
 * Optional handwritten stage C rules. Only the inventory supplies IDs.
 * The measured model is the oracle for accepting a complete replacement.
 */
#include <string.h>

#include "datac_int.h"
#include "model/segment_rule.h"
#include "model/feat.h"

/* In the two Mandarin inventories a simple phoneme names the sound with
   a leading underscore. Affricates supply a closure and a release. */
static const char *mandarin(const char *ph)
{
    if (!ph[0] || ph[1])
        return NULL;
    switch (ph[0]) {
    case 'D': return "dz";
    case 'T': return "ts";
    case 'Z': return "DZ";
    case 'C': return "TS";
    case 'j': return "jX";
    case 'q': return "qx";
    default:  return ph;
    }
}

/* Uppercase and lowercase vowels use the same sound. In this alphabet /Q/ and
   /f/ share a sound. The three two-character affricates spell themselves. */
static const char *japanese(const char *ph)
{
    if (strcmp(ph, "tS") == 0 || strcmp(ph, "ts") == 0 || strcmp(ph, "dZ") == 0)
        return ph;
    if (!ph[0] || ph[1])
        return NULL;
    switch (ph[0]) {
    case 'A': return "a";
    case 'E': return "e";
    case 'I': return "i";
    case 'O': return "o";
    case 'U': return "u";
    case 'Q': return "f";
    case 'h': return "c";
    default:  return ph;
    }
}

static bool spell(const clarus_datac *dc, bool ja, uint8_t *map)
{
    for (int i = 0; i < dc->nphoneme; i++) {
        const char *ph = dc->phoneme[i].sym;
        if (!memchr(ph, 0, sizeof dc->phoneme[i].sym))
            return false;
        const char *sounds = ja ? japanese(ph) : mandarin(ph);

        if (!sounds)
            return false;
        for (int j = 0; sounds[j]; j++) {
            uint8_t name[] = { '_', (uint8_t)sounds[j] };
            int sound = clarus_datac_sound(dc, name + (ja ? 1 : 0), ja ? 1 : 2);

            if (sound < 1 || sound > SEG_SOUND)
                return false;
            map[2 * i + j] = (uint8_t)sound;
        }
        if (ja && strchr("aeo", sounds[0]))
            map[2 * i] |= SEG_ACCEPT_H;
        if (ja && ph[0] == 'h')
            map[2 * i + 1] |= SEG_GIVE_H;
    }
    return true;
}

/* Every current phoneme, with each legal neighbour or the absent-phone
   sentinel. Reject extra inputs before enumerating this finite domain. */
bool dc_procedural_segments(clarus_datac *dc, const clarus_clm *model)
{
    enum { MAX_PHONES = 64 };
    uint8_t map[MAX_PHONES * 2] = { 0 };
    int32_t features[CLARUS_FEAT_MAX] = { 0 };
    int set, index, n = dc->nphoneme;
    bool ja = strcmp(dc->tag, "jajp") == 0;

    if ((!ja && strcmp(dc->tag, "zhcn") && strcmp(dc->tag, "zhtw")) ||
        n < 1 || n > MAX_PHONES || dc->schema_file ||
        clarus_clm_outputs(model) != 1 || clarus_clm_find(model, "seg") != 0 ||
        !spell(dc, ja, map))
        return false;
    for (int i = 0; clarus_clm_uses(model, i, &set, &index, NULL); i++)
        if (set != CLARUS_FS_REALISE ||
            (index != SEG_R_PH && index != SEG_R_PH_PREV && index != SEG_R_PH_NEXT))
            return false;

    for (int ph = 0; ph < n; ph++) {
        features[SEG_R_PH] = ph;
        for (int a = 0; a <= n; a++) {
            features[SEG_R_PH_PREV] = a == n ? CLARUS_FEAT_EDGE : a;
            for (int b = 0; b <= n; b++) {
                int16_t result[7];
                int width = 0;

                features[SEG_R_PH_NEXT] = b == n ? CLARUS_FEAT_EDGE : b;
                int len = clarus_segment_rule(map, (uint32_t)n, features, result);
                const int16_t *rec = clarus_clm_record(model, 0, features, &width, NULL);

                if (!rec || !len || width != len || memcmp(result, rec, (size_t)len * sizeof *rec))
                    return false;
            }
        }
    }
    clarus_datac_emit(dc, SEG_RULE_SECTION, map, (size_t)n * 2u, (uint32_t)n, CLARUS_PK_LAYOUT);
    return true;
}
