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
    unsigned phase;   /* 0..3: how far through the current spin we are */
    uint32_t partial; /* sum of the samples so far in this spin */
    uint32_t sum;     /* sum over all complete spins since the last spin_take */
    uint32_t spins;   /* how many complete spins are in sum */
} spin_t;

/* The mux address (A1 is bit 1, A0 is bit 0) for the current phase. */
unsigned spin_address(const spin_t *s);

/* Add the sample measured at the current address and move to the next phase.
 * Returns true if it completed a spin. */
bool spin_add(spin_t *s, uint32_t sample);

/* Get the average sample over the spins completed since the last call, and start afresh.
 * Returns false, leaving *average alone, if there are none. */
bool spin_take(spin_t *s, float *average);
