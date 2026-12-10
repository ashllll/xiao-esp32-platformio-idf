#include "app_ui.h"

#if defined(XIAO_ESP32S3)

#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lm_fonts.h"
#include "lm_ui.h"
#include "lm_widgets.h"
#include "xiao_env.h"

#define OLED_TIMEOUT_MS 100

static i2c_master_dev_handle_t oled;
static bool panel_ready;
static lm_ui_t ui;
static xiao_env_sample_t sample;

/* The panel uses page addressing. A0/C0 match the expansion base's flipMode(1). */
static const uint8_t oled_init[] = {
    0x00, 0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0x8D, 0x14,
    0xA0, 0xC0, 0xDA, 0x12, 0x81, 0x7F, 0xD9, 0xF1, 0xDB, 0x40,
    0x20, 0x02, 0xA4, 0xA6, 0xAF,
};

static void port_flush(void *ctx, const uint8_t *fb, uint8_t pages)
{
    (void)ctx;
    uint8_t data[1 + LM_W] = {0x40};
    for (unsigned p = 0; p < LM_PAGES; ++p) {
        if (!(pages & (1U << p))) {
            continue;
        }
        const uint8_t address[] = {0x00, (uint8_t)(0xB0 | p), 0x00, 0x10};
        memcpy(data + 1, fb + p * LM_W, LM_W);
        if (i2c_master_transmit(oled, address, sizeof(address), OLED_TIMEOUT_MS) != ESP_OK ||
            i2c_master_transmit(oled, data, sizeof(data), OLED_TIMEOUT_MS) != ESP_OK) {
            panel_ready = false;
            return;
        }
    }
}

static uint32_t port_millis(void *ctx)
{
    (void)ctx;
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static const char *env_word(xiao_env_state_t state)
{
    switch (state) {
    case XIAO_ENV_OK:       return "OK";
    case XIAO_ENV_STALE:    return "waiting";
    case XIAO_ENV_WARMUP:   return "warm-up";
    case XIAO_ENV_INITIAL:  return "startup";
    case XIAO_ENV_NO_VALID: return "invalid";
    case XIAO_ENV_ERROR:    return "error";
    default:                return "offline";
    }
}

/* Headline words for the large line: logisoso16 has no lowercase glyphs. */
static const char *env_word_big(xiao_env_state_t state)
{
    switch (state) {
    case XIAO_ENV_STALE:    return "WAITING";
    case XIAO_ENV_WARMUP:   return "WARM-UP";
    case XIAO_ENV_INITIAL:  return "STARTUP";
    case XIAO_ENV_NO_VALID: return "INVALID";
    case XIAO_ENV_ERROR:    return "ERROR";
    default:                return "OFFLINE";
    }
}

/* ENS160 AQI-UBA 1..5: 1 is the best air, 5 the worst. */
static const char *aqi_word(uint8_t aqi)
{
    switch (aqi) {
    case 1:  return "EXCELLENT";
    case 2:  return "GOOD";
    case 3:  return "MODERATE";
    case 4:  return "POOR";
    case 5:  return "UNHEALTHY";
    default: return "UNKNOWN";
    }
}

/* Sample-driven motion: changed characters roll like lm_menu's values; the
 * verdict word slides in when it changes. ui_moving() counts both as activity. */
static lm_roll_t roll_t, roll_rh, roll_tvoc, roll_eco2;
static lm_spring_t verdict_x;
static char verdict_last[16];
static bool motion_init;

static void env_apply_sample(void)
{
    char text[32];
    const bool sht_valid = sample.sht40 == XIAO_ENV_OK;
    const bool gas_valid = sample.ens160 == XIAO_ENV_OK;

    if (sht_valid) {
        snprintf(text, sizeof(text), "T %.1f C", (double)sample.temp_c);
        lm_roll_set(&roll_t, text, 1);
        snprintf(text, sizeof(text), "RH %.1f%%", (double)sample.rh_pct);
        lm_roll_set(&roll_rh, text, 1);
    } else {
        lm_roll_reset(&roll_t, "T -- C");
        lm_roll_reset(&roll_rh, "RH --%");
    }
    if (gas_valid) {
        snprintf(text, sizeof(text), "%u ppb", (unsigned)sample.tvoc_ppb);
        lm_roll_set(&roll_tvoc, text, 1);
        snprintf(text, sizeof(text), "%u ppm", (unsigned)sample.eco2_ppm);
        lm_roll_set(&roll_eco2, text, 1);
    } else {
        lm_roll_reset(&roll_tvoc, "-- ppb");
        lm_roll_reset(&roll_eco2, "-- ppm");
    }

    const char *word = gas_valid ? aqi_word(sample.aqi) : env_word_big(sample.ens160);
    if (strcmp(word, verdict_last) != 0) {
        strcpy(verdict_last, word);
        if (motion_init) lm_spring_poke(&verdict_x, (float)LM_W + 6.f);  /* slide in from the right */
    }
}

static void env_update(lm_page_t *page, float dt)
{
    (void)page;
    lm_roll_update(&roll_t, dt);
    lm_roll_update(&roll_rh, dt);
    lm_roll_update(&roll_tvoc, dt);
    lm_roll_update(&roll_eco2, dt);
    lm_spring_update(&verdict_x, dt);
}

/*
 * Fixed single screen: temperature/humidity, then the air verdict as the one
 * large line (AQI-UBA 1..5 says nothing to a first-time reader), then the two
 * gas readings. Sensor words stay off the footer while both sensors are OK;
 * a warm-up or offline sensor replaces the verdict instead of contradicting it.
 */
static void env_render(lm_page_t *page, lm_gfx_t *g)
{
    (void)page;
    char text[32];
    const bool sht_valid = sample.sht40 == XIAO_ENV_OK;
    const bool gas_valid = sample.ens160 == XIAO_ENV_OK;

    lm_roll_draw(&roll_t, g, 2, 2);
    lm_roll_draw(&roll_rh, g, 126 - (float)lm_roll_width(&roll_rh, g), 2);

    lm_font(g, LM_FONT_MID);
    lm_text(g, verdict_x.value, 13, gas_valid ? aqi_word(sample.aqi) : env_word_big(sample.ens160));
    if (gas_valid) {
        /* Severity bar replaces the cramped n/5 number: fill `aqi` of 5 cells. */
        lm_font(g, LM_FONT_TINY);
        lm_text_right(g, 126, 14, "AQI");
        const float cw = 3.f, gap = 1.f, ch = 6.f;
        const float x0 = 126.f - (5.f * cw + 4.f * gap);   /* 107 */
        for (int i = 0; i < 5; ++i) {
            const float cx = x0 + (float)i * (cw + gap);
            if (i < (int)sample.aqi) lm_box(g, cx, 23, cw, ch);
            else lm_frame(g, cx, 23, cw, ch);
        }
    }

    lm_font(g, LM_FONT_UI);
    lm_text(g, 2, 35, "TVOC");
    lm_roll_draw(&roll_tvoc, g, 126 - (float)lm_roll_width(&roll_tvoc, g), 35);
    lm_text(g, 2, 45, "eCO2");
    lm_roll_draw(&roll_eco2, g, 126 - (float)lm_roll_width(&roll_eco2, g), 45);

    if (!sht_valid) {
        lm_font(g, LM_FONT_TINY);
        snprintf(text, sizeof(text), "SHT %s", env_word(sample.sht40));
        lm_text(g, 2, 56, text);
    }
}

static const lm_page_ops_t page_ops = {.update = env_update, .render = env_render};
static lm_page_t env_page = {.ops = &page_ops};

/*
 * lm_ui_idle() needs 30 unchanged frames (1.2 s at 25 fps) - longer than the
 * 1 Hz sample cadence - so it never opens a gap here: tick only while a
 * transition or the wake fade animates, plus once per sample.
 */
static bool ui_moving(const lm_ui_t *ui)
{
    return ui->tr.active || ui->power == LM_PWR_TURNING_ON ||
           ui->power == LM_PWR_TURNING_OFF ||
           lm_roll_busy(&roll_t) || lm_roll_busy(&roll_rh) ||
           lm_roll_busy(&roll_tvoc) || lm_roll_busy(&roll_eco2) ||
           !lm_spring_rest(&verdict_x);
}

static void ui_task(void *arg)
{
    (void)arg;
    const lm_port_t port = {.millis = port_millis, .flush = port_flush};
    const int32_t settings[LM_S_USER] = {[LM_S_BRIGHTNESS] = 80, [LM_S_MOTION] = 100};
    lm_ui_init(&ui, &port, settings, LM_S_USER);
    lm_roll_init(&roll_t, LM_FONT_UI, "T -- C", 0.32f, 0.03f);
    lm_roll_init(&roll_rh, LM_FONT_UI, "RH --%", 0.32f, 0.03f);
    lm_roll_init(&roll_tvoc, LM_FONT_UI, "-- ppb", 0.32f, 0.03f);
    lm_roll_init(&roll_eco2, LM_FONT_UI, "-- ppm", 0.32f, 0.03f);
    lm_spring_init(&verdict_x, LM_MOTION_SNAPPY, 2.f, (float)LM_W);
    lm_ui_start(&ui, &env_page);
    motion_init = true;

    int64_t next_sample_us = 0;
    for (;;) {
        int64_t now = esp_timer_get_time();
        bool sampled = false;
        if (now >= next_sample_us) {
            next_sample_us = now + 1000000;
            xiao_env_sample(&sample);
            env_apply_sample();
            if (!panel_ready) {
                panel_ready = i2c_master_transmit(oled, oled_init, sizeof(oled_init),
                                                  OLED_TIMEOUT_MS) == ESP_OK;
                /* A failed page transfer leaves LUMEN's page hashes ahead of the panel. */
                ui.force_full = true;
            }
            sampled = true;
        }
        /* ponytail: dt is clamped, so ui.ms lags while idle; add a real-time
         * base if a clock page or key input ever lands here. */
        if (panel_ready && (sampled || ui_moving(&ui))) {
            lm_ui_tick(&ui);
        }
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}

esp_err_t xiao_app_start(void)
{
    esp_err_t err = xiao_env_init();
    if (err != ESP_OK) {
        return err;
    }
    i2c_master_bus_handle_t bus = xiao_env_bus();
    i2c_device_config_t cfg = {.device_address = 0x3C, .scl_speed_hz = 400000};
    if (i2c_master_probe(bus, 0x3C, OLED_TIMEOUT_MS) != ESP_OK &&
        i2c_master_probe(bus, 0x3D, OLED_TIMEOUT_MS) == ESP_OK) {
        cfg.device_address = 0x3D;
    }
    err = i2c_master_bus_add_device(bus, &cfg, &oled);
    if (err != ESP_OK) {
        return err;
    }
    if (xTaskCreate(ui_task, "xiao_ui", 4096, NULL, 5, NULL) != pdPASS) {
        i2c_master_bus_rm_device(oled);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

#endif
