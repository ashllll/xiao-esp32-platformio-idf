#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "xiao_env_priv.h"

esp_err_t xiao_ens160_write_opmode(xiao_env_dev_t *d)
{
    /* OPMODE must be written as {reg, value} in one transaction. */
    uint8_t buf[2];
    xiao_ens160_opmode_bytes(buf);
    return i2c_master_transmit(d->dev, buf, sizeof(buf), XIAO_ENV_PROBE_TIMEOUT_MS);
}

esp_err_t xiao_ens160_attach(i2c_master_bus_handle_t bus, xiao_env_dev_t *d)
{
    d->attached = false;
    i2c_device_config_t cfg = {
        .device_address = 0, /* set per probe attempt (7-bit) */
        .scl_speed_hz = 400000,
    };
    uint8_t id[2];
    /* SEN0515 straps SDO high (0x53); keep 0x52 as fallback probe. */
    const uint8_t addrs[] = {XIAO_ENS160_ADDR_HIGH, XIAO_ENS160_ADDR_LOW};
    for (size_t i = 0; i < sizeof(addrs) / sizeof(addrs[0]); ++i) {
        cfg.device_address = addrs[i];
        if (i2c_master_bus_add_device(bus, &cfg, &d->dev) != ESP_OK) {
            continue;
        }
        const bool id_ok =
            i2c_master_transmit_receive(d->dev, (const uint8_t[]){XIAO_ENS160_REG_PART_ID}, 1,
                                        id, 2, XIAO_ENV_PROBE_TIMEOUT_MS) == ESP_OK &&
            xiao_ens160_part_id_ok(id);
        /* Power-on default is Idle: gas outputs stay frozen until Standard
         * mode starts (typ. 3 min warm-up afterwards). A mode-write failure
         * releases the handle before trying the fallback address. */
        const bool mode_ok = id_ok && xiao_ens160_write_opmode(d) == ESP_OK;
        if (mode_ok) {
            vTaskDelay(pdMS_TO_TICKS(20)); /* mode switch time, per reference driver */
            d->attached = true;
            d->fails = 0;
            return ESP_OK;
        }
        i2c_master_bus_rm_device(d->dev);
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t xiao_ens160_compensate(xiao_env_dev_t *d, float temp_c, float rh_pct)
{
    if (!d->attached) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t buf[5];
    xiao_ens160_compensate_bytes(buf, temp_c, rh_pct);
    /* TEMP_IN 0x13 and RH_IN 0x15 are adjacent: one 4-byte write (LE). */
    return i2c_master_transmit(d->dev, buf, sizeof(buf), XIAO_ENV_PROBE_TIMEOUT_MS);
}

esp_err_t xiao_ens160_sample(xiao_env_dev_t *d, xiao_ens_class_t *state, uint8_t data[5])
{
    uint8_t status;
    const uint8_t status_reg = XIAO_ENS160_REG_DEVICE_STATUS;
    esp_err_t err = i2c_master_transmit_receive(d->dev, &status_reg, 1, &status, 1,
                                               XIAO_ENV_PROBE_TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    *state = xiao_ens160_classify(status);
    if (*state != XIAO_ENS_FRESH) {
        return ESP_OK;
    }
    /* Reading DATA clears NEWDAT. Consume only a fresh batch in one burst. */
    const uint8_t data_reg = XIAO_ENS160_REG_DATA;
    return i2c_master_transmit_receive(d->dev, &data_reg, 1, data, 5,
                                       XIAO_ENV_PROBE_TIMEOUT_MS);
}
