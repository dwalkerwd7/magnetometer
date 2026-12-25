#include "spin.h"

/* TMUX1104 truth table (EN high): A1 A0 = 00 -> S1, 01 -> S2, 10 -> S3, 11 -> S4.
 * Visiting them as S1, S2, S4, S3 changes only one address line per step, so the muxes can't
 * briefly land on a wrong input between two line changes. The order doesn't affect the sum. */
static const uint8_t ADDRESSES[SPIN_PHASES] = {0, 1, 3, 2};

unsigned spin_address(const spin_t *s)
{
    return ADDRESSES[s->phase];
}

bool spin_add(spin_t *s, uint32_t sample)
{
    s->partial += sample;
    s->phase = (s->phase + 1) % SPIN_PHASES;
    if (s->phase != 0) {
        return false;
    }
    s->sum += s->partial;
    s->spins++;
    s->partial = 0;
    return true;
}

bool spin_take(spin_t *s, float *average)
{
    if (s->spins == 0) {
        return false;
    }
    *average = (float)s->sum / (float)(s->spins * SPIN_PHASES);
    s->sum = 0;
    s->spins = 0;
    return true;
}
