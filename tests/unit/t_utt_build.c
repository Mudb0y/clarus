/*
 * tests/unit/t_utt_build.c -- the stretch's builders and the control item (utt/utt.h, utt/ctl.h).
 *
 * What is held: an append returns the element's index and leaves it zero-filled (but for
 * chars_src); indices stay good and contents stay put while an array grows; a control item is
 * copied whole, its route and its length with it, and its payload is copied too, so the sender's
 * bytes may change afterwards; an array reached through sixteen-bit indices stops one short of
 * CLARUS_NONE and CLARUS_OF_INSERTED; the arena's cap is reported as a limit and leaves the stretch as
 * it was; a segment's number over the run is the stretch's first_seg and its index, whatever
 * sixteen bits hold.
 */
#include "test.h"

#include "base/arena.h"
#include "utt/ctl.h"
#include "utt/utt.h"

int main(void)
{
    clarus_arena *a = NULL;
    clarus_stretch *s = NULL;

    /* what needs no arena: the kinds of a control item */
    CHECK(clarus_ctl_closes(CLARUS_C_VOICE_PRESET));
    CHECK(clarus_ctl_closes(CLARUS_C_SPEED));
    CHECK(clarus_ctl_closes(CLARUS_C_PITCH));
    CHECK(clarus_ctl_closes(CLARUS_C_FLUCT));
    CHECK(clarus_ctl_closes(CLARUS_C_VOLUME));
    CHECK(clarus_ctl_closes(CLARUS_C_LANGUAGE));
    CHECK(clarus_ctl_closes(CLARUS_C_RATE));
    CHECK(clarus_ctl_closes(CLARUS_C_WIDEBAND));
    CHECK(!clarus_ctl_closes(CLARUS_C_NOP));
    CHECK(!clarus_ctl_closes(CLARUS_C_GENDER));
    CHECK(!clarus_ctl_closes(CLARUS_C_HEAD));
    CHECK(!clarus_ctl_closes(CLARUS_C_ROUGH));
    CHECK(!clarus_ctl_closes(CLARUS_C_BREATH));
    CHECK(!clarus_ctl_closes(CLARUS_C_TEXT_MODE));
    CHECK(!clarus_ctl_closes(CLARUS_C_PAUSE));
    CHECK(!clarus_ctl_closes(CLARUS_C_MARK_INDEX));
    CHECK(!clarus_ctl_closes(CLARUS_C_CHUNK_END));
    for (int k = 0; k < CLARUS_C_KIND_N; k++)
        CHECK_EQ(clarus_ctl_is_mark(k),
                 k == CLARUS_C_MARK_INDEX || k == CLARUS_C_MARK_STRING || k == CLARUS_C_MARK_AUDIO);
    {
        clarus_ctl zero;
        memset(&zero, 0, sizeof zero);
        CHECK_EQ(zero.route, CLARUS_RT_INTERFACE);     /* a zeroed item is an interface item */
        CHECK_EQ(zero.form, CLARUS_F_ABS);
    }

    /* arguments */
    CHECK_EQ(clarus_stretch_new(NULL, &s), CLARUS_E_ARG);
    CHECK(s == NULL);
    CHECK_EQ(clarus_stretch_add_word(NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_stretch_add_seg(NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_stretch_add_ctl(NULL, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_stretch_log_point(NULL, NULL), CLARUS_E_ARG);

    int rc = clarus_arena_create(&a, 1 << 12, 1 << 26);
    SKIP_IF_NOSYS(rc, "base/arena.c");
    CHECK_EQ(rc, CLARUS_E_OK);
    if (rc != CLARUS_E_OK)
        return clarus_test_end();
    CHECK_EQ(clarus_stretch_new(a, NULL), CLARUS_E_ARG);

    /* an empty stretch */
    CHECK_EQ(clarus_stretch_new(a, &s), CLARUS_E_OK);
    CHECK(s != NULL);
    if (s == NULL)
        return clarus_test_end();
    CHECK(s->arena == a);
    CHECK_EQ(s->nphrase + s->nword + s->nsyl + s->nphone + s->nbrk + s->nctl + s->nseg + s->nlog +
             s->nvoice + s->nsetup, 0);
    CHECK_EQ(s->brk_final, CLARUS_NONE);
    CHECK_EQ(s->first_seg, 0);

    /* each builder: the index, a zero-filled element, the one member that does not start at 0 */
    CHECK_EQ(clarus_stretch_add_phrase(s), 0);
    CHECK_EQ(clarus_stretch_add_phrase(s), 1);
    CHECK_EQ(s->nphrase, 2);
    CHECK_EQ(clarus_stretch_add_word(s), 0);
    {
        clarus_word w0;
        memset(&w0, 0, sizeof w0);
        w0.chars_src = CLARUS_NO_CHARS;
        CHECK(memcmp(&s->word[0], &w0, sizeof w0) == 0);
    }
    CHECK_EQ(s->word[0].nbrk_before, 0);
    CHECK_EQ(clarus_stretch_add_syl(s), 0);
    CHECK_EQ(clarus_stretch_add_phone(s), 0);
    CHECK_EQ(clarus_stretch_add_break(s), 0);
    {
        clarus_break b0;
        memset(&b0, 0, sizeof b0);
        b0.chars_src = CLARUS_NO_CHARS;
        CHECK(memcmp(&s->brk[0], &b0, sizeof b0) == 0);
    }
    CHECK_EQ(clarus_stretch_add_seg(s), 0);
    {
        clarus_seg g0;
        memset(&g0, 0, sizeof g0);
        CHECK(memcmp(&s->seg[0], &g0, sizeof g0) == 0);
    }
    CHECK_EQ(clarus_stretch_add_voice(s, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_stretch_add_setup(s, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_stretch_log_point(s, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_stretch_add_ctl(s, NULL), CLARUS_E_ARG);
    {
        clarus_voice_state v;
        memset(&v, 0, sizeof v);
        v.work[CLARUS_VW_SPEED] = 67;
        v.preset = 3;
        CHECK_EQ(clarus_stretch_add_voice(s, &v), 0);
        CHECK_EQ(s->voice[0].work[CLARUS_VW_SPEED], 67);
        CHECK_EQ(s->voice[0].preset, 3);
        clarus_setup su;
        memset(&su, 0, sizeof su);
        su.SR = 11025;
        su.konst[CLARUS_P_B6] = 1500;
        CHECK_EQ(clarus_stretch_add_setup(s, &su), 0);
        CHECK_EQ(s->setup[0].SR, 11025);
        CHECK_EQ(s->setup[0].konst[CLARUS_P_B6], 1500);
    }

    /* a control item carries its route and its length, and its payload is the stretch's own copy */
    {
        char name[8] = "chapter";
        clarus_ctl c;
        memset(&c, 0, sizeof c);
        c.kind = CLARUS_C_MARK_STRING;
        c.ptr = name;
        c.len = 7;
        c.src_len = 13;
        c.route = CLARUS_RT_TEXT;
        CHECK_EQ(clarus_stretch_add_ctl(s, &c), 0);
        memset(name, 'x', sizeof name);         /* the sender keeps its bytes and may reuse them */
        c.src_len = 0;
        const clarus_ctl *k = &s->ctl[0];
        CHECK_EQ(k->kind, CLARUS_C_MARK_STRING);
        CHECK_EQ(k->route, CLARUS_RT_TEXT);
        CHECK_EQ(k->src_len, 13);
        CHECK_EQ(k->len, 7);
        CHECK(k->ptr != NULL && k->ptr != (const void *)name);
        CHECK(k->ptr != NULL && memcmp(k->ptr, "chapter", 7) == 0);

        memset(&c, 0, sizeof c);                /* the same setting by the other route */
        c.kind = CLARUS_C_VOLUME;
        c.value = 92;
        c.src_len = 5;                          /* the volume's five characters at two digits */
        CHECK_EQ(clarus_stretch_add_ctl(s, &c), 1);
        CHECK_EQ(s->ctl[1].route, CLARUS_RT_INTERFACE);
        CHECK_EQ(s->ctl[1].src_len, 5);
        CHECK_EQ(s->ctl[1].value, 92);
        CHECK(s->ctl[1].ptr == NULL);
        CHECK_EQ(s->ctl[0].src_len, 13);        /* and the first is where it was */

        c.len = 3;                              /* a length with no bytes behind it */
        c.ptr = NULL;
        CHECK_EQ(clarus_stretch_add_ctl(s, &c), CLARUS_E_ARG);
        CHECK_EQ(s->nctl, 2);
    }

    /* growth: contents stay put under their indices */
    for (int i = 1; i < 1000; i++) {
        int w = clarus_stretch_add_word(s);
        CHECK_EQ(w, i);
        if (w < 0)
            break;
        s->word[w].accent = (int16_t)(i - 500);
        s->word[w].chars = i * 3;
        clarus_point p;
        memset(&p, 0, sizeof p);
        p.t = i;
        p.v = -i;
        p.track = CLARUS_T_F0;
        p.seg = (uint16_t)(i % 7);
        CHECK_EQ(clarus_stretch_log_point(s, &p), i - 1);
    }
    CHECK_EQ(s->nword, 1000);
    CHECK_EQ(s->nlog, 999);
    for (int i = 1; i < 1000; i++) {
        if ((uint32_t)i >= s->nword)
            break;
        CHECK_EQ(s->word[i].accent, i - 500);
        CHECK_EQ(s->word[i].chars, i * 3);
        CHECK_EQ(s->word[i].chars_src, CLARUS_NO_CHARS);
        CHECK_EQ(s->log[i - 1].t, i);
        CHECK_EQ(s->log[i - 1].v, -i);
    }
    CHECK_EQ(s->ctl[0].src_len, 13);

    /* an array reached through sixteen-bit indices holds CLARUS_NONE - 1 elements and no more, so
       that no index is CLARUS_NONE or CLARUS_OF_INSERTED */
    clarus_arena_reset(a);
    CHECK_EQ(clarus_stretch_new(a, &s), CLARUS_E_OK);
    {
        int last = -1, n = 0;
        for (;;) {
            int i = clarus_stretch_add_phone(s);
            if (i < 0) {
                CHECK_EQ(i, CLARUS_E_LIMIT);
                break;
            }
            if (i != n) {
                CHECK_EQ(i, n);
                break;
            }
            s->phone[i].ph = (uint16_t)(i & 0x7FFF);
            last = i;
            n++;
            if (n > 70000)
                break;
        }
        CHECK_EQ(n, CLARUS_NONE - 1);
        CHECK_EQ(last, CLARUS_NONE - 2);
        CHECK(last != CLARUS_NONE && last != CLARUS_OF_INSERTED);
        CHECK_EQ(s->nphone, CLARUS_NONE - 1);
        CHECK_EQ(clarus_stretch_add_phone(s), CLARUS_E_LIMIT);        /* and again: nothing changed */
        CHECK_EQ(s->nphone, CLARUS_NONE - 1);
        CHECK_EQ(s->phone[0].ph, 0);
        CHECK_EQ(s->phone[40000].ph, 40000 & 0x7FFF);
        CHECK_EQ(s->phone[CLARUS_NONE - 2].ph, (CLARUS_NONE - 2) & 0x7FFF);
    }
    /* the segments too: a stretch has at most that many, which is why a point's `seg` fits */
    clarus_arena_reset(a);
    CHECK_EQ(clarus_stretch_new(a, &s), CLARUS_E_OK);
    {
        int n = 0;
        while (n < 70000 && clarus_stretch_add_seg(s) == n)
            n++;
        CHECK_EQ(n, CLARUS_NONE - 1);
        CHECK_EQ(clarus_stretch_add_seg(s), CLARUS_E_LIMIT);
    }

    /* the arena's cap is a limit, and the stretch is as it was */
    clarus_arena_destroy(a);
    a = NULL;
    CHECK_EQ(clarus_arena_create(&a, 1 << 10, 1 << 14), CLARUS_E_OK);
    CHECK_EQ(clarus_stretch_new(a, &s), CLARUS_E_OK);
    {
        int n = 0, err = 0;
        for (; n < 100000; n++) {
            err = clarus_stretch_add_seg(s);
            if (err < 0)
                break;
            s->seg[err].dur = n;
        }
        CHECK_EQ(err, CLARUS_E_LIMIT);
        CHECK(n > 0 && n < 100000);
        CHECK_EQ(s->nseg, n);
        for (int i = 0; i < n; i++)
            if (s->seg[i].dur != i) {
                CHECK_EQ(s->seg[i].dur, i);
                break;
            }
        /* a payload that does not fit leaves no item behind */
        static const char big[40000] = { 'x' };
        clarus_ctl c;
        memset(&c, 0, sizeof c);
        c.kind = CLARUS_C_PRON;
        c.ptr = big;
        c.len = sizeof big;
        CHECK_EQ(clarus_stretch_add_ctl(s, &c), CLARUS_E_LIMIT);
        CHECK_EQ(s->nctl, 0);
    }

    clarus_arena_destroy(a);
    return clarus_test_end();
}
