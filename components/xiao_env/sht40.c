#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "xiao_env_priv.h"

void xiao_env_wait_us(uint32_t us)
{
    /* A delay of one tick can end early near a tick boundary. */
    const int64_t end = esp_timer_get_time() + (int64_t)us;
    do {
        vTaskDelay(1);
    } while (esp_timer_get_time() < end);
}

/* One 6-byte read from the SHT40 register-less command interface. */
static esp_err_t sht40_read(xiao_env_dev_t *d, uint8_t out[6])
{
    return i2c_master_receive(d->dev, out, 6, XIAO_ENV_PROBE_TIMEOUT_MS);
}

esp_err_t xiao_sht40_attach(i2c_master_bus_handle_t bus, xiao_env_dev_t *d)
{
    d->attached = false;
    i2c_device_config_t cfg = {
        .device_address = 0, /* set per probe attempt (7-bit) */
        .scl_speed_hz = 400000,
    };
    uint8_t raw[6];
    /* Address depends on the ordering variant (A/B/C = 0x44/0x45/0x46);
     * a CRC-clean serial-number response identifies the real part. */
    for (uint8_t addr = XIAO_SHT40_ADDR_BASE; addr <= XIAO_SHT40_ADDR_BASE + 2; ++addr) {
        cfg.device_address = addr;
        if (i2c_master_bus_add_device(bus, &cfg, &d->dev) != ESP_OK) {
            continue;
        }
        bool ok = i2c_master_transmit(d->dev, (const uint8_t[]){XIAO_SHT40_CMD_READ_SERIAL}, 1,
                                      XIAO_ENV_PROBE_TIMEOUT_MS) == ESP_OK;
        if (ok) {
            /* Datasheet tmeasure for 0x89 is ~1.05 ms; no clock stretching. */
            xiao_env_wait_us(XIAO_SHT40_SERIAL_WAIT_US);
            ok = sht40_read(d, raw) == ESP_OK && xiao_sht40_serial_ok(raw);
        }
        if (ok) {
            d->attached = true;
            d->fails = 0;
            return ESP_OK;
        }
        i2c_master_bus_rm_device(d->dev);
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t xiao_sht40_measure(xiao_env_dev_t *d, float *temp_c, float *rh_pct)
{
    if (!d->attached) {
        return ESP_ERR_INVALID_STATE;
    }
    const uint8_t cmd = XIAO_SHT40_CMD_MEASURE_HIGH;
    if (i2c_master_transmit(d->dev, &cmd, 1, XIAO_ENV_PROBE_TIMEOUT_MS) != ESP_OK) {
        return ESP_FAIL;
    }
    /* High-repetency conversion: worst case 8.3 ms, no clock stretching. */
    xiao_env_wait_us(XIAO_SHT40_MEASURE_WAIT_US);
    uint8_t raw[6];
    if (sht40_read(d, raw) != ESP_OK) {
        return ESP_FAIL; /* bus-level failure: counts toward offline */
    }
    if (!xiao_sht40_decode(raw, temp_c, rh_pct)) {
        return ESP_ERR_INVALID_CRC; /* answered, words corrupted: device alive */
    }
    return ESP_OK;
}
