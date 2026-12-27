#include "dtl_device.h"

#include <stdarg.h>
#include <stdio.h>

#include "driver/gptimer.h"
#include "driver/uart.h"
#include "dtl_protocol.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define UART_PORT CONFIG_ESP_CONSOLE_UART_NUM
#define UART_BAUD CONFIG_ESP_CONSOLE_UART_BAUDRATE
#define TIMER_HZ 10000000 /* the timer counts in 0.1 us steps */

/* The link carries baud / 10 bits / 11 bytes per line readings a second. Use at most 95% of it,
 * leaving room for replies. */
#define UART_MAX_RATE_HZ (UART_BAUD / 10 / 11 * 95 / 100)

static const char *TAG = "dtl_device";

static float (*s_sample)(void);
static uint32_t s_max_rate_hz;
static dtl_command_t s_command;
static gptimer_handle_t s_timer;
static TaskHandle_t s_stream_task;

/* Runs in an interrupt each time a reading is due, so it only wakes the streaming task. */
static bool on_timer(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event, void *arg)
{
    BaseType_t woke = pdFALSE;
    vTaskNotifyGiveFromISR(s_stream_task, &woke);
    return woke == pdTRUE;
}

static void stream_task(void *arg)
{
    char line[DTL_LINE_MAX];
    uint32_t seq = 0;
    while (1) {
        /* pdFALSE takes one tick at a time, so if we fall behind we catch up, not skip. */
        ulTaskNotifyTake(pdFALSE, portMAX_DELAY);
        size_t n = dtl_format_reading(line, sizeof(line), seq, s_sample());
        uart_write_bytes(UART_PORT, line, n);
        seq = (seq + 1) % DTL_SEQ_MOD;
    }
}

static void set_rate(uint32_t hz)
{
    gptimer_alarm_config_t alarm = {
        .alarm_count = (TIMER_HZ + hz / 2) / hz,
        .reload_count = 0,
        .flags.auto_reload_on_alarm = true,
    };
    ESP_ERROR_CHECK(gptimer_stop(s_timer));
    ESP_ERROR_CHECK(gptimer_set_raw_count(s_timer, 0));
    ESP_ERROR_CHECK(gptimer_set_alarm_action(s_timer, &alarm));
    ESP_ERROR_CHECK(gptimer_start(s_timer));
}

static void command_task(void *arg)
{
    dtl_protocol_t protocol = {
        .baud = UART_BAUD,
        .min_rate_hz = 1,
        .max_rate_hz = s_max_rate_hz,
        .set_rate = set_rate,
        .command = s_command,
    };
    char c, reply[DTL_LINE_MAX];
    while (1) {
        if (uart_read_bytes(UART_PORT, &c, 1, portMAX_DELAY) == 1) {
            size_t n = dtl_receive(&protocol, c, reply);
            if (n > 0) {
                uart_write_bytes(UART_PORT, reply, n);
            }
        }
    }
}

void dtl_log(const char *format, ...)
{
    char line[DTL_LOG_MAX];
    va_list args;
    va_start(args, format);
    size_t n = dtl_format_log(line, sizeof(line), format, args);
    va_end(args);
    if (uart_is_driver_installed(UART_PORT)) {
        /* The driver finishes one write before starting another, so lines never mix. */
        uart_write_bytes(UART_PORT, line, n);
    } else {
        fputs(line, stdout); /* before dtl_device_start */
    }
}

esp_err_t dtl_device_start(const dtl_device_config_t *config)
{
    ESP_RETURN_ON_FALSE(config && config->sample, ESP_ERR_INVALID_ARG, TAG, "need a sample function");
    s_max_rate_hz = UART_MAX_RATE_HZ;
    if (config->max_rate_hz > 0 && config->max_rate_hz < UART_MAX_RATE_HZ) {
        s_max_rate_hz = config->max_rate_hz;
    }
    ESP_RETURN_ON_FALSE(config->rate_hz >= 1 && config->rate_hz <= s_max_rate_hz, ESP_ERR_INVALID_ARG, TAG,
                        "rate must be 1..%u Hz", (unsigned)s_max_rate_hz);
    s_sample = config->sample;
    s_command = config->command;

    /* The boot console has already set this UART's pins, baud rate and 8N1 format. */
    ESP_RETURN_ON_ERROR(uart_driver_install(UART_PORT, 1024, 4096, 0, NULL, 0), TAG, "UART driver");

    gptimer_config_t timer = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = TIMER_HZ,
    };
    gptimer_event_callbacks_t callbacks = {.on_alarm = on_timer};
    ESP_RETURN_ON_ERROR(gptimer_new_timer(&timer, &s_timer), TAG, "timer");
    ESP_RETURN_ON_ERROR(gptimer_register_event_callbacks(s_timer, &callbacks, NULL), TAG, "timer callback");

    ESP_RETURN_ON_FALSE(xTaskCreate(stream_task, "dtl_stream", 4096, NULL, 10, &s_stream_task) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "stream task");
    ESP_RETURN_ON_ERROR(gptimer_enable(s_timer), TAG, "timer enable");
    ESP_RETURN_ON_ERROR(gptimer_start(s_timer), TAG, "timer start");
    set_rate(config->rate_hz);
    ESP_RETURN_ON_FALSE(xTaskCreate(command_task, "dtl_command", 4096, NULL, 9, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "command task");
    return ESP_OK;
}
