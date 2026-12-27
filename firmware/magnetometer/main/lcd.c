#include "lcd.h"

#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define I2C_HZ 100000 /* the most a PCF8574 can do */
#define TIMEOUT_MS 50

/* How the backpack's eight outputs are wired to the LCD. D4-D7 are the top four bits. */
#define RS 0x01        /* low for commands, high for text */
#define ENABLE 0x04    /* the LCD reads the data as this goes low */
#define BACKLIGHT 0x08

#define BYTES_PER_CHAR 6 /* two halves, each written three times to pulse ENABLE */

static const char *TAG = "lcd";
static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_lcd; /* NULL while there is no working LCD */

/* Add the top four bits of `value` to the buffer, with a pulse on ENABLE. */
static size_t put_half(uint8_t *out, uint8_t value, uint8_t rs)
{
    uint8_t pins = (value & 0xF0) | rs | BACKLIGHT;
    out[0] = pins;
    out[1] = pins | ENABLE;
    out[2] = pins;
    return 3;
}

static size_t put_byte(uint8_t *out, uint8_t value, uint8_t rs)
{
    size_t n = put_half(out, value, rs);
    return n + put_half(out + n, (uint8_t)(value << 4), rs);
}

static esp_err_t send(const uint8_t *data, size_t len)
{
    return i2c_master_transmit(s_lcd, data, len, TIMEOUT_MS);
}

static void wait_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) + 1); /* + 1 because the current tick is already part over */
}

/* The HD44780 start-up sequence. It works whatever state the LCD was left in. */
static esp_err_t start_lcd(void)
{
    static const uint8_t HALVES[] = {0x30, 0x30, 0x30, 0x20}; /* reset, then 4-bit mode */
    static const uint8_t COMMANDS[] = {
        0x28, /* two lines, 5x8 characters */
        0x0C, /* display on, no cursor */
        0x06, /* write left to right */
        0x01, /* clear */
    };
    uint8_t buf[BYTES_PER_CHAR];
    wait_ms(50); /* in case it has only just been powered */
    for (size_t i = 0; i < sizeof(HALVES); i++) {
        ESP_RETURN_ON_ERROR(send(buf, put_half(buf, HALVES[i], 0)), TAG, "start");
        wait_ms(5);
    }
    for (size_t i = 0; i < sizeof(COMMANDS); i++) {
        ESP_RETURN_ON_ERROR(send(buf, put_byte(buf, COMMANDS[i], 0)), TAG, "start");
        wait_ms(2);
    }
    return ESP_OK;
}

static void disconnect(void)
{
    i2c_master_bus_rm_device(s_lcd);
    s_lcd = NULL;
}

/* Look at the 16 addresses a backpack can have: 0x20-0x27 (PCF8574) and 0x38-0x3F (PCF8574A).
 * From the top down, because 0x27 and 0x3F are the usual ones. */
static bool connect(void)
{
    for (int i = 0; i < 16; i++) {
        uint16_t address = (uint16_t)((i < 8 ? 0x27 : 0x3F) - i % 8);
        esp_err_t found = i2c_master_probe(s_bus, address, TIMEOUT_MS);
        if (found == ESP_ERR_NOT_FOUND) {
            continue;
        }
        if (found != ESP_OK) {
            return false; /* the bus itself isn't working, so don't wait for 15 more timeouts */
        }
        i2c_device_config_t device = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = address,
            .scl_speed_hz = I2C_HZ,
        };
        if (i2c_master_bus_add_device(s_bus, &device, &s_lcd) != ESP_OK) {
            s_lcd = NULL;
            return false;
        }
        if (start_lcd() == ESP_OK) {
            return true;
        }
        disconnect();
        return false;
    }
    return false;
}

static esp_err_t write_line(uint8_t position, const char *text)
{
    uint8_t buf[(1 + LCD_COLUMNS) * BYTES_PER_CHAR];
    size_t n = put_byte(buf, 0x80 | position, 0); /* move the cursor */
    for (int i = 0; i < LCD_COLUMNS; i++) {
        n += put_byte(buf + n, *text ? (uint8_t)*text++ : ' ', RS);
    }
    return send(buf, n);
}

esp_err_t lcd_init(gpio_num_t sda, gpio_num_t scl)
{
    /* These print errors on the UART that carries the readings, which could corrupt one. A missing
     * LCD would do so constantly. lcd_show's result says all we need. */
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
    esp_log_level_set("i2c.common", ESP_LOG_NONE);
    esp_log_level_set(TAG, ESP_LOG_NONE);

    i2c_master_bus_config_t bus = {
        .i2c_port = -1, /* any free one */
        .sda_io_num = sda,
        .scl_io_num = scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&bus, &s_bus);
}

bool lcd_show(const char *top, const char *bottom)
{
    if (s_lcd == NULL && !connect()) {
        return false;
    }
    if (write_line(0x00, top) != ESP_OK || write_line(0x40, bottom) != ESP_OK) {
        disconnect();
        return false;
    }
    return true;
}
