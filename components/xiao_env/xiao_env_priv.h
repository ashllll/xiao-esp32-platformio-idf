#pragma once

/* Internal device handles shared by xiao_env.c and the sensor files. */

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "env_decode.h"
#include "esp_err.h"

#define XIAO_ENV_PROBE_TIMEOUT_MS 200

typedef struct {
    i2c_master_dev_handle_t dev;
    bool attached;
    uint8_t fails;
} xiao_env_dev_t;

esp_err_t xiao_sht40_attach(i2c_master_bus_handle_t bus, xiao_env_dev_t *d);
/* High-repetency measurement; waits the datasheet conversion time.
 * ESP_ERR_INVALID_CRC = device answered with corrupted words (still alive);
 * ESP_FAIL = I/O failure. */
esp_err_t xiao_sht40_measure(xiao_env_dev_t *d, float *temp_c, float *rh_pct);

esp_err_t xiao_ens160_attach(i2c_master_bus_handle_t bus, xiao_env_dev_t *d);
/* Single 2-byte write {reg 0x10, 0x02} starting standard mode. */
esp_err_t xiao_ens160_write_opmode(xiao_env_dev_t *d);
esp_err_t xiao_ens160_compensate(xiao_env_dev_t *d, float temp_c, float rh_pct);
/* Status byte plus one burst read of 0x21..0x25 (same output batch). */
esp_err_t xiao_ens160_sample(xiao_env_dev_t *d, xiao_ens_class_t *state, uint8_t data[5]);

/* Reliable minimum wait independent of the FreeRTOS tick rate (the default
 * 100 Hz tick makes one vTaskDelay(1) overshoot, never undershoot). */
void xiao_env_wait_us(uint32_t us);
