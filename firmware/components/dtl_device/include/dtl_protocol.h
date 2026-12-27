/* The device side of the embed-dtl line protocol (https://github.com/dwalkerwd7/embed-dtl).
 *
 * Plain C with no ESP-IDF calls, so the same code runs on the board and, for testing, on a PC. */
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DTL_SEQ_MOD 1000  /* reading counters run 0..999, then wrap to 0 */
#define DTL_LINE_MAX 64   /* longest command line accepted, and the size reply buffers need */
#define DTL_LOG_MAX 128   /* longest log line, including "# " and the newline */

/* Handles commands this file doesn't know. `arg` is NULL unless there was exactly one argument.
 * Writes a reply line, "OK ..." or "ERR ..." with its "\n", to `reply` (DTL_LINE_MAX bytes) and
 * returns its length, or returns 0 if it doesn't know the command either. Must return quickly. */
typedef int (*dtl_command_t)(const char *name, const char *arg, char *reply);

typedef struct {
    uint32_t baud;                    /* what BAUD? reports */
    uint32_t min_rate_hz, max_rate_hz; /* RATE requests are clamped to this range */
    void (*set_rate)(uint32_t hz);    /* called to apply a new sample rate */
    dtl_command_t command;            /* the firmware's own commands, or NULL */

    /* Internal: the command line received so far. Leave zeroed. */
    char line[DTL_LINE_MAX];
    size_t len;
    bool too_long, noise;
} dtl_protocol_t;

/* Write "<seq>,<value>\n" to out. Returns its length, or 0 if it doesn't fit. */
size_t dtl_format_reading(char *out, size_t size, uint32_t seq, float value);

/* Write "# <message>\n" to out, which hosts ignore. Line breaks inside the message become spaces
 * and a message that doesn't fit is cut short, so it is always exactly one line.
 * Returns its length. size must be at least 4. */
size_t dtl_format_log(char *out, size_t size, const char *format, va_list args);

/* Handle one byte from the host. When it completes a command, writes the reply line to `reply`
 * (at least DTL_LINE_MAX bytes) and returns its length. Otherwise returns 0. */
size_t dtl_receive(dtl_protocol_t *p, char c, char *reply);
