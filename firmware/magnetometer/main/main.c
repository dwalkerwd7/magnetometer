/* Spinning-current magnetometer.
 *
 * Four TMUX1104 muxes (FORCE+, FORCE-, SENSE+, SENSE-) share the address lines A0 and A1, so each
 * address picks one direction for the current through the sensor. A timer interrupt fires at
 * SWITCH_HZ. Each time it samples VSNS, which has had the whole interval to settle, adds it to the
 * accumulator, and switches the muxes to the next address. Four samples make one field update.
 *
 * MUX_EN is low while the address changes, so ringing on A0 and A1 can't connect a wrong input. The
 * muxes then stay on for the rest of the interval, so the next sample comes almost 1 ms after the
 * last edge on those lines.
 *
 * AREF, an accurate 2.5 V, is sampled alongside VSNS. It is the amplifier's zero point, so we
 * subtract it. The ESP32-S3 has no reference input, so we also use it to correct the ADC's scale:
 * if AREF reads 1% high, VSNS is taken to be 1% high too.
 *
 * Readings are the average of VSNS - AREF in millivolts, sent using the embed-dtl protocol.
 *
 * Taking IO39 high makes the present field the new zero. Taking IO40 high undoes that, as does
 * turning the power off.
 *
 * A 16x2 LCD on IO8 and IO9 shows the field in millitesla. That needs a calibration, once:
 *   1. With no magnet near, zero the readings with IO39.
 *   2. Put the sensor in a known field and send "CAL <mT>", such as "CAL 50".
 * The result is kept when the power is off. Until then, the LCD shows millivolts. */
#include <stdio.h>
#include <string.h>

#include "button.h"
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "dtl_device.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"
#include "esp_rom_sys.h"
#include "esp_private/adc_private.h" /* adc_oneshot_read_isr; fine while nothing else uses the ADC */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd.h"
#include "millitesla.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "spin.h"

#define PIN_A0 GPIO_NUM_1
#define PIN_A1 GPIO_NUM_2
#define PIN_MUX_EN GPIO_NUM_42 /* high turns the muxes on; pulled low on the board */
#define PIN_SNS_LED GPIO_NUM_41
/* Connect these to 3.3 V to use them; never 5 V. */
#define PIN_ZERO GPIO_NUM_39
#define PIN_UNZERO GPIO_NUM_40
/* The LCD's pull-ups must go to 3.3 V, never 5 V. */
#define PIN_LCD_SDA GPIO_NUM_8
#define PIN_LCD_SCL GPIO_NUM_9

#define ADC_UNIT ADC_UNIT_1
#define ADC_ATTEN ADC_ATTEN_DB_12  /* measures up to about 3.1 V */
#define VSNS_CHANNEL ADC_CHANNEL_2 /* IO3 */
#define AREF_CHANNEL ADC_CHANNEL_4 /* IO5 */

#define SWITCH_HZ 1000
#define EDGE_SETTLE_US 1 /* for MUX_EN, and then A0 and A1, to stop ringing */
#define UPDATE_HZ (SWITCH_HZ / SPIN_PHASES)
#define TIMER_HZ 1000000 /* the timer counts microseconds */

#define ZERO_AVERAGE_MS 1000 /* how long to average for when zeroing or calibrating */
#define ZERO_POLL_MS 10      /* how often to check the two pins */

#define LCD_UPDATE_MS 250 /* also how long each reading on the LCD is averaged for */
#define LCD_RETRY_MS 2000 /* how often to look for a missing LCD */

/* Where the calibration is kept in flash. */
#define NVS_NAMESPACE "magnetometer"
#define NVS_SCALE_KEY "mv_per_mt"

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;

/* Shared by the interrupt and the tasks; only touch while holding s_lock. Both get every sample.
 * Zeroing and the LCD have their own accumulators so they don't take spins away from the readings. */
static spin_t s_spin;
static spin_t s_zero_spin; /* also for calibrating */
static spin_t s_lcd_spin;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

/* Subtracted from every reading. Set by app_main, read by the task that sends readings. */
static volatile float s_zero_mv;
static volatile bool s_zeroed;

/* The calibration: how many millivolts one millitesla gives. 0 if not calibrated yet. */
static volatile float s_mv_per_mt;

/* The field given to CAL, for app_main to calibrate with. 0 if there is nothing to do. */
static volatile float s_cal_request_mt;

/* Off, change the address, on again. Called from the interrupt, so it must stay short. */
static void set_muxes(unsigned address)
{
    gpio_set_level(PIN_MUX_EN, 0);
    esp_rom_delay_us(EDGE_SETTLE_US);
    gpio_set_level(PIN_A0, address & 1);
    gpio_set_level(PIN_A1, (address >> 1) & 1);
    esp_rom_delay_us(EDGE_SETTLE_US);
    gpio_set_level(PIN_MUX_EN, 1);
}

/* Runs in an interrupt, SWITCH_HZ times a second. */
static bool on_timer(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event, void *arg)
{
    int vsns, aref;
    if (adc_oneshot_read_isr(s_adc, VSNS_CHANNEL, &vsns) != ESP_OK ||
        adc_oneshot_read_isr(s_adc, AREF_CHANNEL, &aref) != ESP_OK) {
        return false; /* no sample: stay on this address and try again next time */
    }

    portENTER_CRITICAL_ISR(&s_lock);
    bool updated = spin_add(&s_spin, (uint32_t)vsns, (uint32_t)aref);
    spin_add(&s_zero_spin, (uint32_t)vsns, (uint32_t)aref);
    spin_add(&s_lcd_spin, (uint32_t)vsns, (uint32_t)aref);
    unsigned phase = s_spin.phase;
    unsigned address = spin_address(&s_spin);
    portEXIT_CRITICAL_ISR(&s_lock);

    set_muxes(address);

    /* One blink per field update: on for the first half of the next spin, then off. */
    if (updated) {
        gpio_set_level(PIN_SNS_LED, 1);
    } else if (phase == SPIN_PHASES / 2) {
        gpio_set_level(PIN_SNS_LED, 0);
    }
    return false;
}

/* The calibration only handles whole numbers, which would throw away the extra resolution that
 * averaging gives. So calibrate two points either side and draw a straight line between them. */
static float to_millivolts(float raw)
{
    int low = (int)raw / 64 * 64;
    int high = low + 63;
    int low_mv, high_mv;
    ESP_ERROR_CHECK(adc_cali_raw_to_voltage(s_cali, low, &low_mv));
    ESP_ERROR_CHECK(adc_cali_raw_to_voltage(s_cali, high, &high_mv));
    return low_mv + (raw - low) * (high_mv - low_mv) / (high - low);
}

/* Say so once if AREF looks wrong, and again when it recovers. */
static void check_aref(float aref_mv)
{
    static bool s_was_ok = true;
    bool ok = aref_ok(aref_mv);
    if (ok != s_was_ok) {
        dtl_log("AREF on IO5 is %.0f mV: %s", (double)aref_mv,
                ok ? "ok again" : "expected 2500, so assuming exactly that");
        s_was_ok = ok;
    }
}

/* Average the spins collected in `spin` since it was last taken, in millivolts. False if none. */
static bool take_average(spin_t *spin, float *vsns_mv, float *aref_mv)
{
    float vsns, aref;
    portENTER_CRITICAL(&s_lock);
    bool updated = spin_take(spin, &vsns, &aref);
    portEXIT_CRITICAL(&s_lock);
    if (updated) {
        *vsns_mv = to_millivolts(vsns);
        *aref_mv = to_millivolts(aref);
    }
    return updated;
}

/* The embed-dtl reading. Averages every spin since the last one, so slower rates are less noisy. */
static float read_field(void)
{
    static float millivolts;
    float vsns_mv, aref_mv;
    if (take_average(&s_spin, &vsns_mv, &aref_mv)) {
        check_aref(aref_mv);
        millivolts = field_mv(vsns_mv, aref_mv);
    }
    return millivolts - s_zero_mv; /* the previous field if there was no new spin */
}

/* Make the present field the new zero. Takes ZERO_AVERAGE_MS; readings carry on meanwhile, but
 * the pins aren't checked. */
static void zero(void)
{
    float vsns_mv, aref_mv;
    take_average(&s_zero_spin, &vsns_mv, &aref_mv); /* throw away everything before now */
    vTaskDelay(pdMS_TO_TICKS(ZERO_AVERAGE_MS));
    if (take_average(&s_zero_spin, &vsns_mv, &aref_mv)) {
        s_zero_mv = field_mv(vsns_mv, aref_mv);
        s_zeroed = true;
        dtl_log("zeroed: subtracting %.3f mV from now on", (double)s_zero_mv);
    } else {
        dtl_log("not zeroed: no measurements");
    }
}

/* Go back to readings with nothing subtracted. */
static void unzero(void)
{
    s_zero_mv = 0;
    s_zeroed = false;
    dtl_log("zero removed");
}

static void load_calibration(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase()); /* unreadable, so there is nothing to lose */
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    nvs_handle_t nvs;
    float scale;
    size_t size = sizeof(scale);
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return; /* nothing has been saved yet */
    }
    if (nvs_get_blob(nvs, NVS_SCALE_KEY, &scale, &size) == ESP_OK && size == sizeof(scale) &&
        mt_scale_ok(scale)) {
        s_mv_per_mt = scale;
    }
    nvs_close(nvs);
}

static esp_err_t save_calibration(float scale)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(nvs, NVS_SCALE_KEY, &scale, sizeof(scale));
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

/* Work out the scale from the present field, which is known to be field_mt. Takes ZERO_AVERAGE_MS. */
static void calibrate(float field_mt)
{
    float vsns_mv, aref_mv, scale;
    take_average(&s_zero_spin, &vsns_mv, &aref_mv); /* throw away everything before now */
    vTaskDelay(pdMS_TO_TICKS(ZERO_AVERAGE_MS));
    if (!take_average(&s_zero_spin, &vsns_mv, &aref_mv)) {
        dtl_log("not calibrated: no measurements");
        return;
    }
    if (!aref_ok(aref_mv)) {
        dtl_log("not calibrated: AREF on IO5 is %.0f mV", (double)aref_mv);
        return;
    }
    float signal_mv = field_mv(vsns_mv, aref_mv) - s_zero_mv;
    if (!mt_calibrate(signal_mv, field_mt, &scale)) {
        dtl_log("not calibrated: only %.3f mV from zero, need %.0f", (double)signal_mv,
                (double)MT_MIN_SIGNAL_MV);
        return;
    }
    s_mv_per_mt = scale;
    esp_err_t err = save_calibration(scale);
    dtl_log("calibrated: %.5g mV per mT, %s", (double)scale,
            err == ESP_OK ? "saved" : "but NOT saved, so lost at power off");
}

/* Commands beyond the embed-dtl ones. Calibrating takes too long to do here, so app_main does it
 * and logs the result. */
static int on_command(const char *name, const char *arg, char *reply)
{
    if (strcmp(name, "CAL") != 0) {
        return 0;
    }
    float field_mt;
    if (arg == NULL || !mt_parse(arg, &field_mt)) {
        return snprintf(reply, DTL_LINE_MAX, "ERR usage: CAL <mT>, not 0\n");
    }
    if (!s_zeroed) {
        return snprintf(reply, DTL_LINE_MAX, "ERR zero first, with no magnet near\n");
    }
    s_cal_request_mt = field_mt;
    return snprintf(reply, DTL_LINE_MAX, "OK CAL %.3f\n", (double)field_mt);
}

/* Shows the field on the LCD. Lowest priority, so it can't hold up the readings. */
static void lcd_task(void *arg)
{
    char top[LCD_COLUMNS + 1] = "no reading";
    bool was_connected = true;
    while (1) {
        const char *bottom = "";
        float vsns_mv, aref_mv;
        if (take_average(&s_lcd_spin, &vsns_mv, &aref_mv)) {
            float millivolts = field_mv(vsns_mv, aref_mv) - s_zero_mv;
            float scale = s_mv_per_mt;
            if (scale != 0) {
                mt_format(top, sizeof(top), millivolts / scale, "mT");
            } else {
                mt_format(top, sizeof(top), millivolts, "mV");
                bottom = "not calibrated";
            }
            if (!aref_ok(aref_mv)) {
                bottom = "AREF fault";
            }
        } else {
            strcpy(top, "no reading");
        }
        bool connected = lcd_show(top, bottom);
        if (connected != was_connected) {
            dtl_log(connected ? "LCD found" : "no LCD on IO8 and IO9; still looking");
            was_connected = connected;
        }
        vTaskDelay(pdMS_TO_TICKS(connected ? LCD_UPDATE_MS : LCD_RETRY_MS));
    }
}

static void start_pins(void)
{
    gpio_config_t outputs = {
        .pin_bit_mask = BIT64(PIN_A0) | BIT64(PIN_A1) | BIT64(PIN_MUX_EN) | BIT64(PIN_SNS_LED),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&outputs));
    gpio_config_t inputs = {
        .pin_bit_mask = BIT64(PIN_ZERO) | BIT64(PIN_UNZERO),
        .mode = GPIO_MODE_INPUT,
        .pull_down_en = GPIO_PULLDOWN_ENABLE, /* reads low when nothing is connected */
    };
    ESP_ERROR_CHECK(gpio_config(&inputs));
    gpio_set_level(PIN_SNS_LED, 0);
    set_muxes(spin_address(&s_spin));
}

static void start_adc(void)
{
    adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit, &s_adc));
    adc_oneshot_chan_cfg_t channel = {.atten = ADC_ATTEN, .bitwidth = ADC_BITWIDTH_12};
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, VSNS_CHANNEL, &channel));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, AREF_CHANNEL, &channel));

    /* Uses the calibration measured at the factory and stored in the chip. On the S3 it is the same
     * for every channel. */
    adc_cali_curve_fitting_config_t cali = {
        .unit_id = ADC_UNIT,
        .chan = VSNS_CHANNEL,
        .atten = ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_12,
    };
    ESP_ERROR_CHECK(adc_cali_create_scheme_curve_fitting(&cali, &s_cali));
}

static void start_timer(void)
{
    gptimer_handle_t timer;
    gptimer_config_t config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = TIMER_HZ,
    };
    gptimer_event_callbacks_t callbacks = {.on_alarm = on_timer};
    gptimer_alarm_config_t alarm = {
        .alarm_count = TIMER_HZ / SWITCH_HZ,
        .flags.auto_reload_on_alarm = true,
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&config, &timer));
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(timer, &callbacks, NULL));
    ESP_ERROR_CHECK(gptimer_set_alarm_action(timer, &alarm));
    ESP_ERROR_CHECK(gptimer_enable(timer));
    ESP_ERROR_CHECK(gptimer_start(timer));
}

void app_main(void)
{
    load_calibration();
    start_pins();
    start_adc();
    start_timer();

    /* There is nothing new to report faster than UPDATE_HZ, so that is also the highest rate. */
    dtl_device_config_t dtl = {.sample = read_field, .rate_hz = UPDATE_HZ, .max_rate_hz = UPDATE_HZ,
                               .command = on_command};
    ESP_ERROR_CHECK(dtl_device_start(&dtl));

    ESP_ERROR_CHECK(lcd_init(PIN_LCD_SDA, PIN_LCD_SCL));
    ESP_ERROR_CHECK(xTaskCreate(lcd_task, "lcd", 4096, NULL, 1, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    /* Measuring and sending now run in the interrupt and dtl_device's tasks. */
    button_t zero_button = {0}, unzero_button = {0};
    while (1) {
        if (button_check(&zero_button, gpio_get_level(PIN_ZERO))) {
            zero();
        }
        if (button_check(&unzero_button, gpio_get_level(PIN_UNZERO))) {
            unzero();
        }
        float field_mt = s_cal_request_mt;
        if (field_mt != 0) {
            calibrate(field_mt);
            s_cal_request_mt = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(ZERO_POLL_MS));
    }
}
