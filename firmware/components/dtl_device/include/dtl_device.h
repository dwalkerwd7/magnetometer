/* Makes an ESP32 a embed-dtl device: streams readings and answers commands on the console UART. */
#pragma once

#include <stdint.h>
#include "dtl_protocol.h"
#include "esp_err.h"

typedef struct {
    float (*sample)(void); /* returns the current reading; called from a task, once per reading */
    uint32_t rate_hz;      /* starting sample rate */
    uint32_t max_rate_hz;  /* highest rate RATE may set; 0 for as fast as the UART can carry */
    dtl_command_t command; /* optional: handles extra commands; called from a task */
} dtl_device_config_t;

/* Start streaming in the background. Call once.
 * Afterwards use dtl_log, not ESP_LOGx or printf: their output can land in the middle of a reading
 * and corrupt it. */
esp_err_t dtl_device_start(const dtl_device_config_t *config);

/* Like printf, but safe while readings are streaming: sends "# <message>" as one whole line.
 * No "\n" needed. Messages over about 120 characters are cut short. Not for use in interrupts. */
void dtl_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
