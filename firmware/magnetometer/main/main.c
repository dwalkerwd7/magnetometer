/* Spinning-current magnetometer.
 *
 * Four TMUX1104 muxes (FORCE+, FORCE-, SENSE+, SENSE-) share the address lines A0 and A1, so each
 * address picks one direction for the current through the sensor. A timer interrupt fires at
 * SWITCH_HZ. Each time it samples VSNS, which has had the whole interval to settle, adds it to the
 * accumulator, and switches the muxes to the next address. Four samples make one field update.
 *
 * AREF, an accurate 2.5 V, is sampled alongside VSNS. The ESP32-S3 has no reference input, so we use
 * it to correct the ADC's scale instead: if AREF reads 1% high, VSNS is taken to be 1% high too.
 *
 * Readings are the average VSNS in millivolts, sent using the embed-dtl protocol. */
#include <math.h>

#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "dtl_device.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"
#include "esp_private/adc_private.h" /* adc_oneshot_read_isr; fine while nothing else uses the ADC */
#include "freertos/FreeRTOS.h"
#include "spin.h"

#define PIN_A0 GPIO_NUM_1
#define PIN_A1 GPIO_NUM_2
#define PIN_SNS_LED GPIO_NUM_41

#define ADC_UNIT ADC_UNIT_1
#define ADC_ATTEN ADC_ATTEN_DB_12  /* measures up to about 3.1 V */
#define VSNS_CHANNEL ADC_CHANNEL_2 /* IO3 */
#define AREF_CHANNEL ADC_CHANNEL_4 /* IO5 */

#define AREF_MV 2500.0f
#define AREF_TOLERANCE_MV 250.0f /* further off than this means a fault, not ADC error */

#define SWITCH_HZ 1000
#define UPDATE_HZ (SWITCH_HZ / SPIN_PHASES)
#define TIMER_HZ 1000000 /* the timer counts microseconds */

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;

/* Shared by the interrupt and the task that sends readings; only touch while holding s_lock. */
static spin_t s_spin;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static void set_muxes(unsigned address)
{
    gpio_set_level(PIN_A0, address & 1);
    gpio_set_level(PIN_A1, (address >> 1) & 1);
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

/* Correct a VSNS measurement using the AREF measured with it. If AREF looks wrong, leaves VSNS
 * uncorrected and says so once. */
static float correct_scale(float vsns_mv, float aref_mv)
{
    static bool s_was_ok = true;
    bool ok = fabsf(aref_mv - AREF_MV) <= AREF_TOLERANCE_MV;
    if (ok != s_was_ok) {
        dtl_log("AREF on IO5 is %.0f mV: %s", (double)aref_mv,
                ok ? "ok again" : "expected 2500, so readings are uncorrected");
        s_was_ok = ok;
    }
    return ok ? vsns_mv * AREF_MV / aref_mv : vsns_mv;
}

/* The embed-dtl reading. Averages every spin since the last one, so slower rates are less noisy. */
static float read_field(void)
{
    static float millivolts;
    float vsns, aref;
    portENTER_CRITICAL(&s_lock);
    bool updated = spin_take(&s_spin, &vsns, &aref);
    portEXIT_CRITICAL(&s_lock);
    if (updated) {
        millivolts = correct_scale(to_millivolts(vsns), to_millivolts(aref));
    }
    return millivolts; /* the previous value if there was no new spin */
}

static void start_outputs(void)
{
    gpio_config_t outputs = {
        .pin_bit_mask = BIT64(PIN_A0) | BIT64(PIN_A1) | BIT64(PIN_SNS_LED),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&outputs));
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
    start_outputs();
    start_adc();
    start_timer();

    /* There is nothing new to report faster than UPDATE_HZ, so that is also the highest rate. */
    dtl_device_config_t dtl = {.sample = read_field, .rate_hz = UPDATE_HZ, .max_rate_hz = UPDATE_HZ};
    ESP_ERROR_CHECK(dtl_device_start(&dtl));
    /* Everything now runs in the interrupt and dtl_device's tasks, so app_main can end. */
}
