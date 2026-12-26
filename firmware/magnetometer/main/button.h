/* Turns a noisy input into one event per press.
 *
 * Contacts bounce: for a few milliseconds a press can look like several. So a change only counts
 * once the input has held its new level for BUTTON_STEADY checks in a row.
 *
 * Plain C with no ESP-IDF calls, so it can be tested on a PC. */
#pragma once

#include <stdbool.h>

#define BUTTON_STEADY 3

typedef struct {
    bool pressed; /* the level we currently believe */
    int differs;  /* how many checks in a row have disagreed with it */
} button_t;

/* Call regularly with the input's level. Returns true once per press, when it goes high. It must go
 * low again before the next press counts. */
bool button_check(button_t *b, bool high);
