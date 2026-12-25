/* Tests the spin logic on a PC against a simulated sensor. From this folder:
 *   cc -Wall -Wextra -Werror -I../main test_spin.c ../main/spin.c -lm -o /tmp/test_spin && /tmp/test_spin */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "spin.h"

/* Mid-scale + field, plus an offset whose sign flips each time the current turns 90 degrees
 * (address 0 -> 1 -> 2 -> 3 is one full turn). */
static uint32_t sensor(unsigned address, int field, int offset)
{
    return (uint32_t)(2048 + field + (address % 2 ? -offset : offset));
}

static bool near(float a, float b)
{
    return fabsf(a - b) < 0.01f;
}

int main(void)
{
    spin_t s = {0};
    float average = -1, aref = -1;
    assert(!spin_take(&s, &average, &aref) && average == -1 && aref == -1); /* nothing measured yet */

    /* Every address is visited once per spin, changing one line at a time. */
    unsigned seen = 0;
    for (int i = 0; i < SPIN_PHASES; i++) {
        unsigned before = spin_address(&s);
        seen |= 1u << before;
        assert(spin_add(&s, 0, 0) == (i == SPIN_PHASES - 1));
        unsigned changed = before ^ spin_address(&s);
        assert(changed == 1 || changed == 2);
    }
    assert(seen == 0xF);
    assert(spin_take(&s, &average, &aref) && average == 0);

    /* An offset ten times the field cancels. */
    for (int i = 0; i < 10 * SPIN_PHASES; i++) {
        spin_add(&s, sensor(spin_address(&s), 30, 300), 3000);
    }
    assert(spin_take(&s, &average, &aref) && average == 2048 + 30 && aref == 3000);
    assert(!spin_take(&s, &average, &aref)); /* taking starts afresh */

    /* A half-finished spin isn't reported early, and isn't lost. */
    spin_add(&s, sensor(spin_address(&s), -30, 300), 3000);
    spin_add(&s, sensor(spin_address(&s), -30, 300), 3000);
    assert(!spin_take(&s, &average, &aref));
    spin_add(&s, sensor(spin_address(&s), -30, 300), 3000);
    assert(spin_add(&s, sensor(spin_address(&s), -30, 300), 3000));
    assert(spin_take(&s, &average, &aref) && average == 2048 - 30);

    /* No field reads 0, and the sign gives the direction. */
    assert(near(field_mv(2500, 2500), 0));
    assert(near(field_mv(2600, 2500), 100));
    assert(near(field_mv(2400, 2500), -100));

    /* An ADC that reads everything 1% high or low gives the same answers. */
    assert(near(field_mv(2600 * 1.01f, 2500 * 1.01f), 100));
    assert(near(field_mv(2400 * 0.99f, 2500 * 0.99f), -100));

    /* With AREF missing, fall back to exactly 2.5 V. */
    assert(aref_ok(2260) && !aref_ok(2240) && !aref_ok(2760) && !aref_ok(0));
    assert(near(field_mv(2600, 0), 100));

    puts("spin tests passed");
    return 0;
}
