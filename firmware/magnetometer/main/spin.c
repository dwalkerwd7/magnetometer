#include "spin.h"

#include <math.h>

/* TMUX1104 truth table (EN high): A1 A0 = 00 -> S1, 01 -> S2, 10 -> S3, 11 -> S4.
 * Visiting them as S1, S2, S4, S3 changes only one address line per step, so the muxes can't
 * briefly land on a wrong input between two line changes. The order doesn't affect the sum. */
static const uint8_t ADDRESSES[SPIN_PHASES] = {0, 1, 3, 2};

unsigned spin_address(const spin_t *s)
{
    return ADDRESSES[s->phase];
}

bool spin_add(spin_t *s, uint32_t vsns, uint32_t aref)
{
    s->vsns_partial += vsns;
    s->aref_partial += aref;
    s->phase = (s->phase + 1) % SPIN_PHASES;
    if (s->phase != 0) {
        return false;
    }
    s->vsns_sum += s->vsns_partial;
    s->aref_sum += s->aref_partial;
    s->spins++;
    s->vsns_partial = 0;
    s->aref_partial = 0;
    return true;
}

bool spin_take(spin_t *s, float *vsns, float *aref)
{
    if (s->spins == 0) {
        return false;
    }
    float samples = (float)(s->spins * SPIN_PHASES);
    *vsns = (float)s->vsns_sum / samples;
    *aref = (float)s->aref_sum / samples;
    s->vsns_sum = 0;
    s->aref_sum = 0;
    s->spins = 0;
    return true;
}

bool aref_ok(float aref_mv)
{
    return fabsf(aref_mv - AREF_MV) <= AREF_TOLERANCE_MV;
}

float field_mv(float vsns_mv, float aref_mv)
{
    if (!aref_ok(aref_mv)) {
        return vsns_mv - AREF_MV;
    }
    return (vsns_mv - aref_mv) * AREF_MV / aref_mv;
}
