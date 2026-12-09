/*
 * eci/voice.c -- ECI voices 0..16 (active voice 0, presets 1..8, user voices 9..16).
 *
 * Voices 1..8 are resolved live from the active language pack so language switches update
 * preset getters immediately. Each voice mirrors values in both engine units and real-world
 * units (units/units.h): setting in one mode recomputes or preserves the counterpart cleanly.
 */
#include <string.h>

#include "eci/eci_int.h"

#include "units/units.h"

static const char *const preset_name[8] = {     /* standard preset display names across languages */
    "Adult Male 1", "Adult Female 1", "Child 1", "Adult Male 2",
    "Adult Male 3", "Adult Female 2", "Elderly Female 1", "Elderly Male 1"
};

static bool writable(int voice)
{
    return voice == 0 || (voice >= 9 && voice <= 16);
}

/* Voice `voice` (0..16) as it stands. A preset is made up from the language's pack. */
static void voice_read(const eci_inst *in, int voice, eci_voice *out)
{
    if (voice >= 1 && voice <= 8) {
        const clarus_pk_voice *p = &in->cur.d.presets->reported[voice - 1];

        memset(out, 0, sizeof *out);
        for (int k = 0; k < 8; k++) {
            out->eng[k] = p->v[k];
            out->real[k] = clarus_units_to_real(k, p->v[k]);
        }
        strcpy(out->name, preset_name[voice - 1]);
    } else {
        *out = in->voice[voice];
    }
}

/* A new instance, and a reset one: voice 0 is preset 1 under its name; voices 9 to 16 are presets
   1 to 8 under the name "User-Defined". The caller holds get_lock, or nobody else has the handle. */
void eci_voices_init(eci_inst *in)
{
    voice_read(in, 1, &in->voice[0]);
    for (int v = 9; v <= 16; v++) {
        voice_read(in, v - 8, &in->voice[v]);
        strcpy(in->voice[v].name, "User-Defined");
    }
    in->preset = 1;
}

int eci_do_copy_voice(eci_inst *in, int from, int to)
{
    eci_voice v;

    if (from < 0 || from > 16 || !writable(to))
        return 0;               /* a destination of 1 to 8 or above 16 is refused whatever the source */
    voice_read(in, from, &v);
    clarus_mutex_lock(&in->get_lock);
    in->voice[to] = v;
    clarus_mutex_unlock(&in->get_lock);
    if (to == 0) {
        /* Copying onto voice 0 marks resend for subsequent input (in later-lineage languages only
           when switching to a different preset index). Copying 0 or user voices 9..16 leaves the
           preset tracker unchanged so invalid preset 0 is never requested. */
        bool later = (in->cur.d.inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0;

        if (from >= 1 && from <= 8) {
            if (!later || in->preset != from)
                in->resend = true;
            in->preset = from;
        } else if (!later) {
            in->resend = true;
        }
    }
    return 1;
}

int eci_do_get_voice_param(eci_inst *in, int voice, int parameter)
{
    eci_voice v;
    int r;

    if (voice < 0 || voice > 16 || parameter < 0 || parameter > 7)
        return -1;
    clarus_mutex_lock(&in->get_lock);
    voice_read(in, voice, &v);
    r = in->param[eciRealWorldUnits] != 0 ? v.real[parameter] : v.eng[parameter];
    clarus_mutex_unlock(&in->get_lock);
    return r;
}

int eci_do_set_voice_param(eci_inst *in, int voice, int parameter, int value)
{
    bool real = in->param[eciRealWorldUnits] != 0;
    eci_voice *v;
    int32_t eng, rw;
    int prev;

    if (!writable(voice) || parameter < 0 || parameter > 7)
        return -1;
    if (real) {
        if (!clarus_units_real_ok(parameter, value))
            return -1;
        rw = value;             /* the caller's number, kept as given */
        eng = clarus_units_to_engine(parameter, value);
    } else {
        if (!clarus_units_engine_ok(parameter, value))
            return -1;
        eng = value;
        rw = clarus_units_to_real(parameter, value);
    }
    v = &in->voice[voice];
    clarus_mutex_lock(&in->get_lock);
    prev = real ? v->real[parameter] : v->eng[parameter];
    v->eng[parameter] = eng;
    v->real[parameter] = rw;
    clarus_mutex_unlock(&in->get_lock);
    return prev;
}

int32_t eci_voice_mirror(eci_inst *in, int k, int32_t value, bool real, bool records)
{
    static const int32_t real_max[8] = { 1, 100, 422, 100, 100, 100, 1297, 65535 };
    static const int32_t eng_max[8]  = { 1, 100, 100, 100, 100, 100, 250, 100 };
    int32_t eng, rw;

    /* A number above the range is the top of the range; anything else out of range is ignored.
       (For gender the lexer already refuses everything but 0 and 1.) */
    if (real) {
        if (value > real_max[k])
            value = real_max[k];
        if (!clarus_units_real_ok(k, value))
            return -1;
        rw = value;
        eng = clarus_units_to_engine(k, value);
    } else {
        if (value > eng_max[k])
            value = eng_max[k];
        if (!clarus_units_engine_ok(k, value))
            return -1;
        eng = value;
        rw = clarus_units_to_real(k, value);
    }
    if (records) {              /* keep eng[] and real[] synchronised */
        clarus_mutex_lock(&in->get_lock);
        in->voice[0].eng[k] = eng;
        in->voice[0].real[k] = rw;
        clarus_mutex_unlock(&in->get_lock);
    }
    return eng;
}

int eci_do_get_voice_name(eci_inst *in, int voice, void *name)
{
    eci_voice v;

    if (voice < 0 || voice > 16 || name == NULL)
        return 0;
    clarus_mutex_lock(&in->get_lock);
    voice_read(in, voice, &v);
    clarus_mutex_unlock(&in->get_lock);
    memcpy(name, v.name, strlen(v.name) + 1);
    return 1;
}

/* Always returns 1; ignores non-writable voice indices and safely truncates names to 30 bytes. */
int eci_do_set_voice_name(eci_inst *in, int voice, const void *name)
{
    char cut[ECI_NAME_MAX + 1];
    size_t n = 0;

    if (name == NULL || !writable(voice))
        return 1;
    while (n < ECI_NAME_MAX && ((const char *)name)[n] != 0)
        n++;
    memcpy(cut, name, n);
    memset(cut + n, 0, sizeof cut - n);
    clarus_mutex_lock(&in->get_lock);
    memcpy(in->voice[voice].name, cut, sizeof cut);
    clarus_mutex_unlock(&in->get_lock);
    return 1;
}
