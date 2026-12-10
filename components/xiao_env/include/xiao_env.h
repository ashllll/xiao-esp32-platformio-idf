#pragma once

/*
 * Environment sensors on the Seeeduino XIAO Expansion Board shared I2C bus
 * (D4/D5): SHT40 temperature/humidity and ENS160 air quality.
 *
 * The component owns the bus handle; the expansion-board OLED attaches to
 * the same handle via xiao_env_bus(). Each device is probed and sampled
 * independently — one failing sensor never blocks the other and never
 * stops the display. No measurement values are ever sent to serial,
 * network, or storage; values are exposed to the application for the
 * on-board screen only.
 */

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "env_decode.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Only OK carries a current measurement. */
typedef enum {
    XIAO_ENV_OFFLINE = 0, /* device not answering on the bus */
    XIAO_ENV_OK,          /* fresh valid output              */
    XIAO_ENV_STALE,       /* no fresh sample or CRC/I/O failure */
    XIAO_ENV_WARMUP,      /* ~3 min typical; values not yet calibrated */
    XIAO_ENV_INITIAL,     /* first hour of life; not yet reliable    */
    XIAO_ENV_NO_VALID,    /* sensor reports no valid output            */
    XIAO_ENV_ERROR,       /* device error bit set                      */
} xiao_env_state_t;

typedef struct {
    xiao_env_state_t sht40;
    float temp_c;   /* valid when sht40 == XIAO_ENV_OK */
    float rh_pct;
    xiao_env_state_t ens160;
    uint8_t aqi;        /* AQI-UBA scale 1..5; only meaningful when ens160 == OK */
    uint16_t tvoc_ppb;
    uint16_t eco2_ppm;  /* model estimate of CO2 equivalence — NOT a measured CO2 concentration */
} xiao_env_sample_t;

/*
 * Create the shared I2C bus and attach both sensors (probe addresses,
 * verify SHT40 serial CRC and ENS160 PART_ID, start ENS160 Standard mode).
 * Returns ESP_OK when the bus itself exists even if no sensor answers;
 * per-device problems surface in every xiao_env_sample() result.
 */
esp_err_t xiao_env_init(void);

/* Shared bus created by xiao_env_init(), NULL before init. */
i2c_master_bus_handle_t xiao_env_bus(void);

/*
 * One 1 Hz poll: SHT40 high-repetency measurement, then ENS160 status and
 * data burst (0x21..0x25 read in one transaction so all outputs come from
 * the same batch). Fresh SHT40 values are fed to ENS160 TEMP_IN/RH_IN
 * compensation whenever the temperature read succeeded.
 * Returns ESP_OK when the sample was produced (device failures are
 * reported through the state fields), ESP_ERR_INVALID_STATE before init.
 */
esp_err_t xiao_env_sample(xiao_env_sample_t *out);

#ifdef __cplusplus
}
#endif
