/*
 * test_cs46_volume.c - Verify CS46L05 volume formula boundary values
 * (lightning-earpods.md §7 & P4 acceptance criteria).
 */
#include <stdint.h>
#include <stdio.h>

static void cs46_calc_volume(uint32_t vol, uint32_t max_vol, uint8_t *ana, uint8_t *dig)
{
    if (vol == 0u || max_vol == 0u) {
        *ana = 0x40u;
        *dig = 0x19u;
        return;
    }
    uint32_t v = (vol * 75u + max_vol / 2u) / max_vol;
    if (v < 1u) v = 1u;
    if (v > 75u) v = 75u;
    *dig = 0x00u;
    *ana = (v < 26u) ? (uint8_t)(0x41u + v / 2u) : (uint8_t)((v + 0xb4u) & 0x7fu);
}

int main(void)
{
    struct { const char *name; uint32_t vol, maxv; uint8_t exp_ana, exp_dig; } cases[] = {
        { "mute vol=0/96",       0,  96, 0x40, 0x19 },
        { "min nonzero 1/96",    1,  96, 0x41, 0x00 },
        { "boundary v=25/75",   25,  75, 0x4D, 0x00 },
        { "boundary v=26/75",   26,  75, 0x4E, 0x00 },
        { "mid v=50/75",        50,  75, 0x66, 0x00 },
        { "max v=75/75",        75,  75, 0x7F, 0x00 },
        { "max vol=96/96",      96,  96, 0x7F, 0x00 },
    };
    int fail = 0;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        uint8_t a = 0, d = 0;
        cs46_calc_volume(cases[i].vol, cases[i].maxv, &a, &d);
        int ok = (a == cases[i].exp_ana && d == cases[i].exp_dig);
        printf("[%s] %-20s -> ana=0x%02x dig=0x%02x (expect 0x%02x/0x%02x)\n",
               ok ? "PASS" : "FAIL", cases[i].name, a, d, cases[i].exp_ana, cases[i].exp_dig);
        if (!ok) fail++;
    }
    return fail ? 1 : 0;
}
