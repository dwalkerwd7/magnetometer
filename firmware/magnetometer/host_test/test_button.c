/* Tests the button logic on a PC. From this folder:
 *   cc -Wall -Wextra -Werror -I../main test_button.c ../main/button.c -o /tmp/test_button && /tmp/test_button */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>

#include "button.h"

/* Feed in levels such as "0110111" and count the presses reported. */
static int presses(button_t *b, const char *levels)
{
    int count = 0;
    for (; *levels; levels++) {
        count += button_check(b, *levels == '1');
    }
    return count;
}

int main(void)
{
    button_t b = {0};
    assert(presses(&b, "0000000000") == 0);
    assert(presses(&b, "0110100") == 0);             /* too short: noise */
    assert(presses(&b, "101101111111111111") == 1);  /* bounces, then held: one press */
    assert(presses(&b, "1111111111") == 0);          /* still held */
    assert(presses(&b, "1001011") == 0);             /* brief dips while held */
    assert(presses(&b, "0100100000") == 0);          /* released, bouncing */
    assert(presses(&b, "111000111") == 2);           /* pressed twice */

    button_t high_at_power_on = {0};
    assert(presses(&high_at_power_on, "111111") == 1);

    puts("button tests passed");
    return 0;
}
