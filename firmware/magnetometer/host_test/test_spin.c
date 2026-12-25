/* Tests the spin logic on a PC against a simulated sensor. From this folder:
 *   cc -Wall -Wextra -Werror -I../main test_spin.c ../main/spin.c -o /tmp/test_spin && /tmp/test_spin */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>

#include "spin.h"

/* Mid-scale + field, plus an offset whose sign flips each time the current turns 90 degrees
 * (address 0 -> 1 -> 2 -> 3 is one full turn). */
static uint32_t sensor(unsigned address, int field, int offset)
{
    return (uint32_t)(2048 + field + (address % 2 ? -offset : offset));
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

    puts("spin tests passed");
    return 0;
}
