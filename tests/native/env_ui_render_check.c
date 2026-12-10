/*
 * Host layout check for src/app_ui.c's environment screen: renders the real
 * env_render() into LUMEN's 128x64 buffer with ESP-IDF stubs, asserts every
 * text row fits before its neighbour, and can dump PBM frames for review.
 * Built and run by tests/test_env_ui_render.py.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_ui.c"

/* ESP-IDF symbols the UI task references; the checks drive them with a fake clock. */
static int64_t fake_us;
int64_t esp_timer_get_time(void) { return fake_us; }
void vTaskDelay(uint32_t ticks) { (void)ticks; }
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, uint32_t stack,
                       void *arg, UBaseType_t prio, TaskHandle_t *out)
{
    (void)fn; (void)name; (void)stack; (void)arg; (void)prio; (void)out;
    return pdPASS;
}
esp_err_t i2c_master_transmit(i2c_master_dev_handle_t dev, const uint8_t *data,
                              size_t len, int timeout_ms)
{
    (void)dev; (void)data; (void)len; (void)timeout_ms;
    return ESP_OK;
}
esp_err_t i2c_master_probe(i2c_master_bus_handle_t bus, uint16_t addr, int timeout_ms)
{
    (void)bus; (void)addr; (void)timeout_ms;
    return ESP_OK;
}
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus,
                                    const i2c_device_config_t *cfg,
                                    i2c_master_dev_handle_t *out)
{
    (void)bus; (void)cfg; (void)out;
    return ESP_OK;
}
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t dev)
{
    (void)dev;
    return ESP_OK;
}
esp_err_t xiao_env_init(void) { return ESP_OK; }
i2c_master_bus_handle_t xiao_env_bus(void) { return NULL; }
esp_err_t xiao_env_sample(xiao_env_sample_t *out) { (void)out; return ESP_OK; }

static lm_gfx_t gfx;

static int width_of(const uint8_t *font, const char *s)
{
    lm_font(&gfx, font);
    return lm_text_w(&gfx, s);
}

/* Left text at x, right text ending at x=126, at least a 6 px gap. */
static void fits_pair(const char *left, const char *right, const uint8_t *font)
{
    const int lw = width_of(font, left);
    const int rw = width_of(font, right);
    assert(lw > 0 && rw > 0);
    if (2 + lw + 6 > 126 - rw) {
        fprintf(stderr, "'%s' (%d px) collides with '%s' (%d px)\n", left, lw, right, rw);
        assert(0);
    }
}

static void check_rows(void)
{
    /* Largest realistic values, so the check covers the widest case. */
    fits_pair("T -45.0 C", "RH 100.0%", LM_FONT_UI);
    fits_pair("TVOC", "65535 ppb", LM_FONT_UI);
    fits_pair("eCO2", "65535 ppm", LM_FONT_UI);
    lm_font(&gfx, LM_FONT_TINY);
    assert(2 + lm_text_w(&gfx, "SHT waiting") <= LM_W);

    /* Right-hand AQI column: "AQI" label above a 5-segment severity bar,
     * clear of the verdict word. */
    lm_font(&gfx, LM_FONT_TINY);
    const int badge_w = lm_text_w(&gfx, "AQI");
    const int badge_x = 126 - badge_w;
    assert(badge_x > 2);
    assert(14 + lm_font_h(&gfx) <= 23);          /* label clears the bar */

    /* Severity bar: 5 cells 3 px wide with 1 px gaps, 6 px tall at y=23. */
    const int bar_cw = 3, bar_gap = 1, bar_ch = 6;
    const int bar_x0 = 126 - (5 * bar_cw + 4 * bar_gap);   /* 107 */
    assert(bar_x0 > 2);
    assert(23 + bar_ch <= 35);                 /* bar clears the TVOC row */

    /* The verdict must clear the bar (the column's left edge); rows must not touch. */
    lm_font(&gfx, LM_FONT_MID);
    const int verdict_w = lm_text_w(&gfx, "EXCELLENT");
    assert(2 + verdict_w + 5 <= bar_x0);
    assert(13 + lm_font_h(&gfx) <= 35);
    lm_font(&gfx, LM_FONT_UI);
    assert(2 + lm_font_h(&gfx) <= 13);
    assert(35 + lm_font_h(&gfx) <= 45);
    assert(45 + lm_font_h(&gfx) <= 57);
    lm_font(&gfx, LM_FONT_TINY);
    assert(56 + lm_font_h(&gfx) <= LM_H);
}

/* The 40 ms tick loop must keep animating the wake fade, then stop redrawing a
 * still screen; a new sample redraws regardless (sampled || ui_moving). */
static void check_tick_gating(void)
{
    const lm_port_t port = {.millis = port_millis};
    const int32_t defaults[LM_S_USER] = {[LM_S_BRIGHTNESS] = 80, [LM_S_MOTION] = 100};
    fake_us = 0;
    lm_ui_init(&ui, &port, defaults, LM_S_USER);
    lm_ui_start(&ui, &env_page);
    assert(ui_moving(&ui));                 /* wake fade is running */
    int guard = 0;
    while (ui_moving(&ui) && guard++ < 400) {
        fake_us += 40000;
        lm_ui_tick(&ui);
    }
    assert(guard < 400);                   /* fade finishes */
    assert(!ui_moving(&ui));                /* steady: no tick, no render */
}

static void check_headline(const char *word, const char *badge)
{
    const int ww = width_of(LM_FONT_MID, word);
    assert(ww > 0);
    /* AQI words share the row with the right-hand severity bar (and the "AQI"
     * label above it); the bar's left edge is the binding limit. Status words
     * have no right column. */
    const int limit = badge ? (126 - (5 * 3 + 4 * 1)) : 127;
    if (2 + ww + 5 > limit) {
        fprintf(stderr, "headline '%s' (%d px) does not fit (limit %d)\n", word, ww, limit);
        assert(0);
    }
}

/* Mirror ui_task's one-time motion setup. */
static void motion_reset(void)
{
    lm_roll_init(&roll_t, LM_FONT_UI, "T -- C", 0.32f, 0.03f);
    lm_roll_init(&roll_rh, LM_FONT_UI, "RH --%", 0.32f, 0.03f);
    lm_roll_init(&roll_tvoc, LM_FONT_UI, "-- ppb", 0.32f, 0.03f);
    lm_roll_init(&roll_eco2, LM_FONT_UI, "-- ppm", 0.32f, 0.03f);
    lm_spring_init(&verdict_x, LM_MOTION_SNAPPY, 2.f, (float)LM_W);
    verdict_last[0] = 0;
    motion_init = true;
}

static bool motion_settled(void)
{
    return !lm_roll_busy(&roll_t) && !lm_roll_busy(&roll_rh) && !lm_roll_busy(&roll_tvoc) &&
           !lm_roll_busy(&roll_eco2) && lm_spring_rest(&verdict_x);
}

static void settle_motion(void)
{
    int guard = 0;
    while (!motion_settled() && guard++ < 200) env_update(NULL, 0.04f);
    assert(guard < 200);                    /* motion always converges */
}

static void render_sample(const xiao_env_sample_t *s)
{
    lm_gfx_init(&gfx);
    lm_gfx_clear(&gfx);
    sample = *s;
    env_apply_sample();
    settle_motion();
    env_render(NULL, &gfx);
}

static void dump_pbm(const char *dir, const char *name)
{
    if (!dir) {
        return;
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.pbm", dir, name);
    FILE *f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P4\n%d %d\n", LM_W, LM_H);
    for (int y = 0; y < LM_H; ++y) {
        for (int x = 0; x < LM_W; x += 8) {
            uint8_t byte = 0;
            for (int b = 0; b < 8; ++b) {
                if (lm_buf_get(gfx.screen, x + b, y)) {
                    byte |= (uint8_t)(1u << (7 - b));
                }
            }
            fputc(byte, f);
        }
    }
    fclose(f);
}

/* Replacing before any page is on the stack must run enter exactly once. */
static int probe_enters;
static void probe_enter(lm_page_t *p) { (void)p; probe_enters++; }
static const lm_page_ops_t probe_ops = { .enter = probe_enter };
static lm_page_t probe_page = { .ops = &probe_ops };

static void check_replace_on_empty(void)
{
    lm_ui_t fresh;
    const lm_port_t port = { .millis = port_millis };
    const int32_t defaults[LM_S_USER] = { [LM_S_BRIGHTNESS] = 80, [LM_S_MOTION] = 100 };
    probe_enters = 0;
    lm_ui_init(&fresh, &port, defaults, LM_S_USER);
    lm_replace(&fresh, &probe_page, LM_TR_NONE);
    assert(probe_enters == 1);             /* pre-fix: enter ran twice */
    assert(fresh.depth == 1 && lm_top(&fresh) == &probe_page);
}

/* A changed sample must start roll/spring motion; an identical one must not. */
static void check_sample_motion(void)
{
    motion_reset();
    xiao_env_sample_t s = {
        .sht40 = XIAO_ENV_OK, .temp_c = 24.5f, .rh_pct = 41.7f,
        .ens160 = XIAO_ENV_OK, .aqi = 1, .tvoc_ppb = 24, .eco2_ppm = 400,
    };
    sample = s;
    env_apply_sample();
    assert(!motion_settled());              /* first sample: rolls + verdict slide */
    settle_motion();
    assert(motion_settled());
    env_apply_sample();                     /* same values again */
    assert(motion_settled());               /* nothing re-triggered */
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : NULL;

    /* All five AQI-UBA levels are reachable: every word has to fit. */
    const char *aqi_words[] = {NULL, "EXCELLENT", "GOOD", "MODERATE", "POOR", "UNHEALTHY"};
    for (unsigned aqi = 1; aqi <= 5; ++aqi) {
        check_headline(aqi_words[aqi], "AQI");
    }
    const char *big_words[] = {"WAITING", "WARM-UP", "STARTUP", "INVALID", "ERROR", "OFFLINE"};
    for (size_t i = 0; i < sizeof(big_words) / sizeof(big_words[0]); ++i) {
        check_headline(big_words[i], NULL);
    }
    check_rows();
    motion_reset();                         /* rolls need fonts; springs must start at rest */
    check_tick_gating();
    check_replace_on_empty();
    check_sample_motion();

    xiao_env_sample_t s = {
        .sht40 = XIAO_ENV_OK, .temp_c = 24.5f, .rh_pct = 41.7f,
        .ens160 = XIAO_ENV_OK, .aqi = 1, .tvoc_ppb = 24, .eco2_ppm = 400,
    };
    render_sample(&s);
    dump_pbm(dir, "normal");

    s.ens160 = XIAO_ENV_WARMUP;
    render_sample(&s);
    dump_pbm(dir, "warmup");

    s.ens160 = XIAO_ENV_OFFLINE;
    s.sht40 = XIAO_ENV_OFFLINE;
    render_sample(&s);
    dump_pbm(dir, "offline");

    /* Every glyph the headline uses exists in the subset (no .notdef tofu). */
    assert(width_of(LM_FONT_MID, "EXCELLENT") > width_of(LM_FONT_MID, "EXCELLEN"));

    printf("env ui layout OK\n");
    return 0;
}
