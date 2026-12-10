#include "xiao_env.h"
#include "xiao_env_priv.h"

#include "esp_log.h"
#include "xiao_pins.h"

static const char *TAG = "xiao_env";

static i2c_master_bus_handle_t s_bus;
static xiao_env_dev_t s_sht40;
static xiao_env_dev_t s_ens160;
static bool s_ready;

static void mark_offline(xiao_env_dev_t *d)
{
    d->fails = 0;
    if (d->attached) {
        /* Drop the driver handle; the next cycle re-probes and, for the
         * ENS160, re-arms Standard mode (hot re-plug / power-cycle). */
        i2c_master_bus_rm_device(d->dev);
        d->attached = false;
    }
}

/* I/O failure bookkeeping: never blocks the other sensor. */
static xiao_env_state_t io_fail(xiao_env_dev_t *d)
{
    ++d->fails;
    if (xiao_env_offline_after(d->fails)) {
        mark_offline(d);
        return XIAO_ENV_OFFLINE;
    }
    return XIAO_ENV_STALE;
}

esp_err_t xiao_env_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = XIAO_I2C_SDA,
        .scl_io_num = XIAO_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(err));
        return err;
    }
    /* Independent attach: a missing sensor must not stop the other one. */
    if (xiao_sht40_attach(s_bus, &s_sht40) != ESP_OK) {
        ESP_LOGW(TAG, "SHT40 not detected on bus (will keep probing)");
    }
    if (xiao_ens160_attach(s_bus, &s_ens160) != ESP_OK) {
        ESP_LOGW(TAG, "ENS160 not detected on bus (will keep probing)");
    }
    s_ready = true;
    return ESP_OK;
}

i2c_master_bus_handle_t xiao_env_bus(void)
{
    return s_ready ? s_bus : NULL;
}

static xiao_env_state_t sample_sht40(xiao_env_sample_t *out)
{
    if (!s_sht40.attached && xiao_sht40_attach(s_bus, &s_sht40) != ESP_OK) {
        return XIAO_ENV_OFFLINE;
    }
    esp_err_t err = xiao_sht40_measure(&s_sht40, &out->temp_c, &out->rh_pct);
    if (err != ESP_OK && err != ESP_ERR_INVALID_CRC) {
        return io_fail(&s_sht40);
    }
    s_sht40.fails = 0;
    return err == ESP_OK ? XIAO_ENV_OK : XIAO_ENV_STALE;
}

static xiao_env_state_t sample_ens160(xiao_env_sample_t *out)
{
    if (!s_ens160.attached && xiao_ens160_attach(s_bus, &s_ens160) != ESP_OK) {
        return XIAO_ENV_OFFLINE;
    }
    if (out->sht40 == XIAO_ENV_OK &&
        xiao_ens160_compensate(&s_ens160, out->temp_c, out->rh_pct) != ESP_OK) {
        return io_fail(&s_ens160);
    }

    uint8_t data[5];
    xiao_ens_class_t state;
    if (xiao_ens160_sample(&s_ens160, &state, data) != ESP_OK) {
        return io_fail(&s_ens160);
    }
    s_ens160.fails = 0;
    switch (state) {
    case XIAO_ENS_FRESH:
        xiao_ens160_decode_data(data, &out->aqi, &out->tvoc_ppb, &out->eco2_ppm);
        return XIAO_ENV_OK;
    case XIAO_ENS_STALE:    return XIAO_ENV_STALE;
    case XIAO_ENS_WARMUP:   return XIAO_ENV_WARMUP;
    case XIAO_ENS_INITIAL:  return XIAO_ENV_INITIAL;
    case XIAO_ENS_NO_VALID: return XIAO_ENV_NO_VALID;
    case XIAO_ENS_STOPPED:
        if (xiao_ens160_write_opmode(&s_ens160) == ESP_OK) {
            return XIAO_ENV_WARMUP;
        }
        mark_offline(&s_ens160);
        return XIAO_ENV_OFFLINE;
    default: return XIAO_ENV_ERROR;
    }
}

esp_err_t xiao_env_sample(xiao_env_sample_t *out)
{
    if (!s_ready || out == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    *out = (xiao_env_sample_t){0};
    out->sht40 = sample_sht40(out);
    out->ens160 = sample_ens160(out);
    return ESP_OK;
}
