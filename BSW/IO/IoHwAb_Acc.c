#include "IoHwAb_Acc.h"
#include "motor.h"

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/sys/printk.h>

#define POT_FILTER_SAMPLES 8U

static const struct gpio_dt_spec alarm_buzzer =
    GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), alarm_buzzer_gpios);

static const struct adc_dt_spec pot_adc =
    ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 0);

static bool g_buzzer_ready = false;
static bool g_adc_ready    = false;
static bool g_buzzer_on    = false;
static bool g_motor_on     = false;

static uint16_t g_filter_buf[POT_FILTER_SAMPLES] = {0};
static uint8_t  g_filter_idx   = 0U;
static bool     g_filter_primed = false;
static uint16_t g_stable_raw   = 0U;
static uint16_t g_last_raw_adc = 0U;
static uint8_t  g_last_speed_kmh = 0U;

int IoHwAb_Init(void)
{
    int ret = 0;

    if (motor_init() != 0) {
        printk("[IoHwAb] Error inicializando motor_init()\n");
        ret = -1;
    } else {
        g_motor_on = false;
        printk("[IoHwAb] Motor listo (motor_in1=PTC1 detenido)\n");
    }

    if (!gpio_is_ready_dt(&alarm_buzzer)) {
        printk("[IoHwAb] Error: puerto GPIO de bocina no listo\n");
        ret = -1;
    } else if (gpio_pin_configure_dt(&alarm_buzzer, GPIO_OUTPUT_INACTIVE) != 0) {
        printk("[IoHwAb] Error configurando GPIO de bocina\n");
        ret = -1;
    } else {
        g_buzzer_ready = true;
        g_buzzer_on = false;
        printk("[IoHwAb] Bocina de alarma lista en PTB3\n");
    }

    if (!adc_is_ready_dt(&pot_adc)) {
        printk("[IoHwAb] Error: dispositivo ADC no listo\n");
        ret = -1;
    } else if (adc_channel_setup_dt(&pot_adc) != 0) {
        printk("[IoHwAb] Error configurando canal ADC del potenciometro\n");
        ret = -1;
    } else {
        g_adc_ready = true;
        printk("[IoHwAb] ADC potenciometro listo (deadzone=%u)\n", IOHWAB_ADC_DEADZONE_RAW);
    }

    return ret;
}

uint8_t IoHwAb_ReadManualSpeedKmh(uint16_t *raw_adc_out)
{
    if (!g_adc_ready) {
        if (raw_adc_out != NULL) {
            *raw_adc_out = g_last_raw_adc;
        }
        return g_last_speed_kmh;
    }

    int16_t sample_buf = 0;
    struct adc_sequence sequence = {
        .buffer      = &sample_buf,
        .buffer_size = sizeof(sample_buf),
    };

    if (adc_sequence_init_dt(&pot_adc, &sequence) != 0) {
        if (raw_adc_out != NULL) {
            *raw_adc_out = g_last_raw_adc;
        }
        return g_last_speed_kmh;
    }

    if (adc_read_dt(&pot_adc, &sequence) == 0) {
        uint16_t clamped = 0U;
        if (sample_buf > 0) {
            clamped = (sample_buf > (int16_t)IOHWAB_ADC_MAX_RAW)
                          ? IOHWAB_ADC_MAX_RAW
                          : (uint16_t)sample_buf;
        }

        if (!g_filter_primed) {
            for (uint8_t i = 0U; i < POT_FILTER_SAMPLES; i++) {
                g_filter_buf[i] = clamped;
            }
            g_filter_primed = true;
        } else {
            g_filter_buf[g_filter_idx] = clamped;
            g_filter_idx = (uint8_t)((g_filter_idx + 1U) % POT_FILTER_SAMPLES);
        }

        uint32_t sum = 0U;
        for (uint8_t i = 0U; i < POT_FILTER_SAMPLES; i++) {
            sum += g_filter_buf[i];
        }
        uint16_t avg_raw = (uint16_t)(sum / POT_FILTER_SAMPLES);
        g_last_raw_adc = avg_raw;

        if (avg_raw <= IOHWAB_ADC_DEADZONE_RAW) {
            g_stable_raw     = 0U;
            g_last_speed_kmh = 0U;
        } else {
            uint16_t diff = (avg_raw > g_stable_raw)
                                ? (uint16_t)(avg_raw - g_stable_raw)
                                : (uint16_t)(g_stable_raw - avg_raw);

            if ((g_stable_raw == 0U) ||
                (diff >= IOHWAB_ADC_HYST_RAW) ||
                (avg_raw >= IOHWAB_ADC_TOP_RAW)) {
                g_stable_raw = avg_raw;

                uint32_t capped = (g_stable_raw > IOHWAB_ADC_TOP_RAW)
                                      ? IOHWAB_ADC_TOP_RAW
                                      : g_stable_raw;
                uint32_t usable_raw = capped - IOHWAB_ADC_DEADZONE_RAW;
                uint32_t usable_max = IOHWAB_ADC_TOP_RAW - IOHWAB_ADC_DEADZONE_RAW;
                uint32_t kmh = (usable_raw * IOHWAB_MANUAL_MAX_KMH) / usable_max;

                g_last_speed_kmh = (kmh > IOHWAB_MANUAL_MAX_KMH)
                                       ? IOHWAB_MANUAL_MAX_KMH
                                       : (uint8_t)kmh;
            }
        }
    }

    if (raw_adc_out != NULL) {
        *raw_adc_out = g_last_raw_adc;
    }
    return g_last_speed_kmh;
}

void IoHwAb_SetAlarmBuzzer(bool enable)
{
    if (!g_buzzer_ready) {
        return;
    }
    if (g_buzzer_on != enable) {
        gpio_pin_set_dt(&alarm_buzzer, enable ? 1 : 0);
        g_buzzer_on = enable;
    }
}

void IoHwAb_SetCruiseMotorEnable(bool enable)
{
    if (g_motor_on == enable) {
        return;
    }

    if (enable) {
        if (motor_avanzar() == 0) {
            g_motor_on = true;
        }
    } else {
        if (motor_detener() == 0) {
            g_motor_on = false;
        }
    }
}

bool IoHwAb_GetAlarmBuzzerState(void)
{
    return g_buzzer_on;
}

bool IoHwAb_GetCruiseMotorState(void)
{
    return g_motor_on;
}