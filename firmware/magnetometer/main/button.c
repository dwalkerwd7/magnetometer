#include "button.h"

bool button_check(button_t *b, bool high)
{
    if (high == b->pressed) {
        b->differs = 0;
        return false;
    }
    if (++b->differs < BUTTON_STEADY) {
        return false;
    }
    b->pressed = high;
    b->differs = 0;
    return high;
}
