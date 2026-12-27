#include "dtl_protocol.h"

#include <stdio.h>
#include <string.h>

size_t dtl_format_reading(char *out, size_t size, uint32_t seq, float value)
{
    int n = snprintf(out, size, "%u,%.3f\n", (unsigned)(seq % DTL_SEQ_MOD), (double)value);
    return (n > 0 && (size_t)n < size) ? (size_t)n : 0;
}

size_t dtl_format_log(char *out, size_t size, const char *format, va_list args)
{
    out[0] = '#';
    out[1] = ' ';
    out[2] = '\0';
    vsnprintf(out + 2, size - 3, format, args); /* keeps one byte spare for the newline */
    size_t len = strlen(out);
    for (size_t i = 0; i < len; i++) {
        if (out[i] == '\n' || out[i] == '\r') {
            out[i] = ' ';
        }
    }
    out[len++] = '\n';
    out[len] = '\0';
    return len;
}

/* Parse a whole number, stopping at UINT32_MAX. False if text is anything but digits. */
static bool parse_uint(const char *text, uint32_t *out)
{
    uint64_t value = 0;
    if (*text == '\0') {
        return false;
    }
    for (; *text; text++) {
        if (*text < '0' || *text > '9') {
            return false;
        }
        value = value * 10 + (uint64_t)(*text - '0');
        if (value > UINT32_MAX) {
            value = UINT32_MAX;
        }
    }
    *out = (uint32_t)value;
    return true;
}

static int handle_line(dtl_protocol_t *p, char *reply)
{
    char *save = NULL;
    const char *name = strtok_r(p->line, " \t\r", &save);
    if (name == NULL) {
        return 0; /* blank lines are ignored */
    }
    const char *arg = strtok_r(NULL, " \t\r", &save);
    const char *extra = strtok_r(NULL, " \t\r", &save);

    if (strcmp(name, "BAUD?") == 0) {
        return snprintf(reply, DTL_LINE_MAX, "OK BAUD %u\n", (unsigned)p->baud);
    }
    if (strcmp(name, "RATE") == 0) {
        uint32_t hz;
        if (arg == NULL || extra != NULL || !parse_uint(arg, &hz)) {
            return snprintf(reply, DTL_LINE_MAX, "ERR usage: RATE <hz>\n");
        }
        if (hz < p->min_rate_hz) {
            hz = p->min_rate_hz;
        }
        if (hz > p->max_rate_hz) {
            hz = p->max_rate_hz;
        }
        p->set_rate(hz);
        return snprintf(reply, DTL_LINE_MAX, "OK RATE %u\n", (unsigned)hz);
    }
    int n = p->command ? p->command(name, extra ? NULL : arg, reply) : 0;
    if (n > 0) {
        return n;
    }
    return snprintf(reply, DTL_LINE_MAX, "ERR unknown command: %.32s\n", name);
}

size_t dtl_receive(dtl_protocol_t *p, char c, char *reply)
{
    if (c != '\n') {
        if (c != '\t' && c != '\r' && (c < ' ' || c > '~')) {
            p->noise = true;
        }
        if (p->len < DTL_LINE_MAX - 1) {
            p->line[p->len++] = c;
        } else {
            p->too_long = true;
        }
        return 0;
    }

    p->line[p->len] = '\0';
    int n = 0;
    if (p->noise) {
        /* Not ASCII, so not a command: line noise, or a host probing at another baud rate.
         * Stay silent, because an ERR here would make the host's baud detection give up. */
    } else if (p->too_long) {
        n = snprintf(reply, DTL_LINE_MAX, "ERR line too long\n");
    } else {
        n = handle_line(p, reply);
    }
    p->len = 0;
    p->too_long = p->noise = false;
    return (size_t)n;
}
