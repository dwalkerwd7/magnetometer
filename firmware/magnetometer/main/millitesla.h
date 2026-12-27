/* Converts readings from millivolts to millitesla, using a scale found with a known magnet.
 *
 * Plain C with no ESP-IDF calls, so it can be tested on a PC. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define MT_MAX_FIELD 10000.0f  /* a calibration field beyond this (10 T) is a typing mistake */
#define MT_MIN_SIGNAL_MV 5.0f  /* a smaller change than this is too close to noise to calibrate on */

/* Read a calibration field in mT, such as "50" or "-12.5". False if it isn't a usable number. */
bool mt_parse(const char *text, float *field_mt);

/* Work out the scale from the reading a known field gives, zero already subtracted.
 * Negative if the sensor faces the other way. False if the reading is too small to use. */
bool mt_calibrate(float signal_mv, float field_mt, float *mv_per_mt);

/* Whether a stored scale can be used: a number, and not zero. */
bool mt_scale_ok(float mv_per_mt);

/* Write a reading with its sign, 3 decimal places and unit, such as "+12.345 mT". */
void mt_format(char *out, size_t size, float value, const char *unit);
