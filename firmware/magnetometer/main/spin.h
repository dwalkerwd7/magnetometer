/* Spinning-current bookkeeping: which mux setting is next, and the accumulator.
 *
 * The sensor's voltage offset changes sign as the current direction rotates, but the magnetic
 * signal doesn't. Adding one sample from each of the four directions cancels the offset.
 *
 * Plain C with no ESP-IDF calls, so it can be tested on a PC. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SPIN_PHASES 4

typedef struct {
    unsigned phase;                      /* 0..3: how far through the current spin we are */
    uint32_t vsns_partial, aref_partial; /* sums of the samples so far in this spin */
    uint32_t vsns_sum, aref_sum;         /* sums over all complete spins since the last spin_take */
    uint32_t spins;                      /* how many complete spins are in those sums */
} spin_t;

/* The mux address (A1 is bit 1, A0 is bit 0) for the current phase. */
unsigned spin_address(const spin_t *s);

/* Add the samples measured at the current address and move to the next phase.
 * Returns true if it completed a spin. */
bool spin_add(spin_t *s, uint32_t vsns, uint32_t aref);

/* Get the average samples over the spins completed since the last call, and start afresh.
 * Returns false, leaving the outputs alone, if there are none. */
bool spin_take(spin_t *s, float *vsns, float *aref);

/* AREF is an accurate 2.5 V and the amplifier's zero point: VSNS equals AREF when there is no field. */
#define AREF_MV 2500.0f
#define AREF_TOLERANCE_MV 250.0f /* further off than this means a fault, not ADC error */

bool aref_ok(float aref_mv);

/* The field signal in millivolts: how far VSNS is above (+) or below (-) AREF. Also corrects the
 * ADC's scale, since we know what AREF should have read. If AREF looks wrong, assumes VSNS was
 * measured correctly and that zero is at exactly AREF_MV. */
float field_mv(float vsns_mv, float aref_mv);
