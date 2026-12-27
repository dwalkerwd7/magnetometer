/* Runs the firmware's protocol code (dtl_protocol.c) on a PC, on a fake serial port.
 * Prints the port's path, then streams a simulated LED (1 s on, 1 s off) until killed. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "dtl_protocol.h"

static int s_master;
static uint32_t s_rate_hz = 100;
static double s_next; /* when the next reading is due */

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void send_all(int fd, const char *data, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, data, len);
        if (n > 0) {
            data += n;
            len -= (size_t)n;
        } else {
            struct pollfd p = {.fd = fd, .events = POLLOUT};
            poll(&p, 1, 100);
        }
    }
}

static void fake_log(const char *format, ...)
{
    char line[DTL_LOG_MAX];
    va_list args;
    va_start(args, format);
    size_t n = dtl_format_log(line, sizeof(line), format, args);
    va_end(args);
    send_all(s_master, line, n);
}

/* Logs awkward messages: one with a line break before something like a reading, one too long. */
static void set_rate(uint32_t hz)
{
    s_rate_hz = hz;
    fake_log("rate %u\n7,9.000\r\n", (unsigned)hz);
    fake_log("%0500d", 0);
    s_next = now() + 1.0 / hz;
}

/* A firmware's own command: "ECHO <word>". */
static int echo(const char *name, const char *arg, char *reply)
{
    if (strcmp(name, "ECHO") != 0) {
        return 0;
    }
    return snprintf(reply, DTL_LINE_MAX, arg ? "OK ECHO %.32s\n" : "ERR usage: ECHO <word>\n", arg);
}

int main(void)
{
    int master, slave;
    struct termios raw;
    if (openpty(&master, &slave, NULL, NULL, NULL) != 0) {
        perror("openpty");
        return 1;
    }
    s_master = master;
    tcgetattr(slave, &raw);
    cfmakeraw(&raw);
    tcsetattr(slave, TCSANOW, &raw);
    fcntl(master, F_SETFL, O_NONBLOCK);
    puts(ttyname(slave));
    fflush(stdout);

    dtl_protocol_t protocol = {
        .baud = 921600, .min_rate_hz = 1, .max_rate_hz = 7959, .set_rate = set_rate,
        .command = echo};
    char in[256], out[DTL_LINE_MAX];
    uint32_t seq = 0;
    double start = now();
    s_next = start;
    while (1) {
        double wait = s_next - now();
        struct timespec timeout = {0, 0};
        if (wait > 0) {
            timeout.tv_sec = (time_t)wait;
            timeout.tv_nsec = (long)((wait - (double)timeout.tv_sec) * 1e9);
        }
        struct pollfd p = {.fd = master, .events = POLLIN};
        if (ppoll(&p, 1, &timeout, NULL) > 0) {
            ssize_t got = read(master, in, sizeof(in));
            for (ssize_t i = 0; i < got; i++) {
                send_all(master, out, dtl_receive(&protocol, in[i], out));
            }
        }
        if (now() >= s_next) {
            float led = (long)(now() - start) % 2 == 0 ? 1.0f : 0.0f;
            size_t n = dtl_format_reading(out, sizeof(out), seq, led);
            /* Like a UART, don't wait for a host that isn't listening: lose the reading. */
            if (write(master, out, n) < 0) { /* lost; the counter still advances */ }
            seq = (seq + 1) % DTL_SEQ_MOD;
            s_next += 1.0 / s_rate_hz;
        }
    }
}
