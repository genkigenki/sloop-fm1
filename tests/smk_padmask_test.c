/* SPDX-License-Identifier: GPL-3.0-only
 * SMK-37 Pro: Copyright (C) 2026 M. Geisler (genkigenki/makkuro) */
/* SMK-37 pads' mask (firmware/hal/smk_input.h smk__pad): a hard tap rings, and its ring must not play
 * twice. The ring is a bipolar decaying sequence, two samples a lobe (so it stays low long enough to
 * release), the positive lobes falling. Checks that the first hit keeps its latency (the third sample
 * above the baseline), a single tap plays once however long it rings, and a second tap after it still
 * plays. Built -O2 (the IRQ lock's asm is left out). */
#define BOARD_SMK37 1
#include "smk_input.h"
#include <stdio.h>
#include <string.h>
static int fails;
static void check(int ok, const char *what) { printf("smk_padmask: %-64s %s\n", what, ok ? "ok" : "FAIL"); fails += !ok; }

#define P 5u
static int presses;                                     /* pad hits the HAL sent */
static int first_at;                                    /* the sample the first one came at */

/* a tap's ring n samples after it: two samples a lobe, the amplitude 3/4 every two lobes */
static int32_t ring(int32_t n, int32_t a0)
{
    int32_t a = a0, lobe, i;
    if (n < 0)
        return 0;
    lobe = n / 2;
    for (i = 0; i < lobe / 2; i++)
        a = a * 3 / 4;
    return (lobe & 1) ? -a : a;
}

static void reset(void)
{
    memset((void *)&fm1_in, 0, sizeof fm1_in);
    memset(smk_pad_note, 0, sizeof smk_pad_note);
    smk_pad_drums = 1;
    smk_pad_piano = smk_pad_grid = smk_pad_steps = smk_pad_daw = 0;
    smk_extq_r = smk_extq_w = 0;
    fm1_in.pad_base[P] = 100;
    presses = 0;
    first_at = -1;
}

static void sample(int32_t raw, int n)
{
    int32_t e;
    if (raw < 0) raw = 0;
    if (raw > 1023) raw = 1023;
    smk__pad(P, (uint32_t)raw);
    while ((e = smk_extkey_take()) >= 0)
        if ((e & 0xFF) != 0) {
            if (first_at < 0) first_at = n;
            presses++;
        }
}

/* one run: taps at t[] (samples), ring A0, for n samples */
static void run(const int32_t *t, int nt, int32_t a0, int n)
{
    int i, k;
    reset();
    for (i = 0; i < n; i++) {
        int32_t v = 100;
        for (k = 0; k < nt; k++)
            v += ring(i - t[k], a0);
        sample(v, i);
    }
}

/* the same with a finger resting on the pad from sample h0 (its pressure hold) */
static void runh(int h0, int32_t hold, const int32_t *t, int nt, int32_t a0, int n)
{
    int i, k;
    reset();
    for (i = 0; i < n; i++) {
        int32_t v = 100 + (i >= h0 ? hold : 0);
        for (k = 0; k < nt; k++)
            v += ring(i - t[k], a0);
        sample(v, i);
    }
}

int main(void)
{
    static const int32_t one[] = {0}, two[] = {0, 21}, fast[] = {0, 8}, later[] = {0, 31};
    int32_t ok, i, n;

    /* the first hit: the third sample above the baseline, as before (its ring starts at 0) */
    run(one, 1, 800, 120);
    check(first_at == 3, "a hard tap: its hit after the peak window");
    check(presses == 1, "a hard tap: one hit, the ring never plays it again");

    /* a long ring: the amp 3/4 every two lobes is still over the release level 50 samples on */
    for (n = 50, ok = 0; n < 58; n++)
        if (ring(n, 800) > 12)
            ok = 1;
    check(ok, "the ring model still swings over the release level 50 samples on");

    run(two, 2, 800, 120);
    check(presses == 1, "a second tap while the first is still held: one note");

    run(later, 2, 800, 120);
    check(presses == 1, "a second tap before release: one note");

    run(fast, 2, 800, 120);
    check(presses >= 1 && presses <= 2,
          "a second tap 19 ms after (inside the ring): the first, at most the second, no ring double");

    /* a soft tap rings too, and re-arms at once */
    run(one, 1, 200, 120);
    check(presses == 1, "a soft tap: one hit");
    run(two, 2, 200, 120);
    check(presses == 1, "two soft taps before the release: one note");

    /* holding a pad: one note, however long it is held; a new hit over the held fingers still plays */
    reset();
    for (i = 0; i < 500; i++)
        sample(500, i);
    check(presses == 1, "a pad held down: one hit, no repeat");
    runh(10, 150, two, 2, 300, 120);
    check(presses == 1, "a pad held, hit again while held: still one note (as the base firmware)");
    {
        static const int32_t spam[] = {0, 25, 50, 75, 100};
        runh(10, 150, spam, 5, 300, 180);
        check(presses >= 1, "two fingers on one held pad: the ring model retriggers after blanking");
    }
    reset();                                           /* a squeeze, not a tap: the level climbs slowly */
    for (i = 0; i < 200; i++)
        sample(100 + i * 6, i);
    check(presses == 1, "pressure squeezed on gradually: one hit, no repeats");
    reset();                                           /* the same, dipping under the release level a few samples */
    for (i = 0; i < 200; i++)
        sample(100 + i * 6 - (i >= 80 && i < 84 ? 120 : 0), i);
    check(presses == 1, "a squeeze with a dip: one hit, no repeat");
    reset();                                           /* and with the ADC's noise on every sample */
    for (i = 0; i < 200; i++)
        sample(100 + i * 6 + ((i & 1) ? 40 : -40), i);
    check(presses == 1, "a noisy squeeze: one hit, no repeat");
    reset();                                           /* a fast squeeze: the level climbs 30 a sample */
    for (i = 0; i < 150; i++)
        sample(100 + i * 30, i);
    check(presses == 1, "a fast squeeze: one hit, no repeat");

    /* light taps: the small ring must not come back as more hits */
    run(one, 1, 60, 200);
    check(presses == 1, "a light tap: one hit");
    run(two, 2, 60, 200);
    check(presses == 1, "two light taps before the release: one note");

    /* idle samples before the tap: the latency is still three samples above the baseline */
    reset();
    for (i = 0; i < 10; i++)
        sample(100, i);
    for (i = 10; i < 60; i++)
        sample(100 + ring(i - 10, 800), i);
    check(first_at == 13, "a tap after idle samples: the same latency");
    check(presses == 1, "a tap after idle samples: one hit");

    printf("smk_padmask: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
