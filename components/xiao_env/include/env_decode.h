#pragma once

/*
 * Pure decode helpers for the expansion-board environment sensors.
 * No platform headers here: the same code is compiled on the target and in
 * the host self-test (tests/native/env_decode_check.c), which is the only
 * automated coverage for the wire formats.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- SHT40 (Sensirion) --------------------------------------------------
 * Addresses depend on the ordering variant (A=0x44, B=0x45, C=0x46).
 * Response word: T_MSB, T_LSB, CRC, RH_MSB, RH_LSB, CRC. The sensor does
 * not clock-stretch: wait the datasheet conversion time before reading.
 */
#define XIAO_SHT40_ADDR_BASE 0x44U   /* variants 0x44..0x45..0x46 are probed */
#define XIAO_SHT40_CMD_MEASURE_HIGH 0xFDU /* max 8.3 ms, 6-byte response */
#define XIAO_SHT40_CMD_READ_SERIAL 0x89U  /* 6-byte response, CRC-checked */
#define XIAO_SHT40_MEASURE_WAIT_US 8500U  /* datasheet worst case 8.3 ms */
#define XIAO_SHT40_SERIAL_WAIT_US 1100U   /* datasheet serial tmeasure ~1.05 ms */

/* Sensirion CRC-8: poly 0x31, init 0xFF, xorout 0x00, over each 16-bit word. */
uint8_t xiao_crc8(const uint8_t *data, size_t len);

/*
 * Decode a high-repetency measurement. Verifies both CRCs, applies
 * T = -45 + 175*ST/65535 and RH = -6 + 125*SRH/65535, and clamps RH to
 * [0, 100] for display. Returns false (and writes nothing) on CRC mismatch.
 */
bool xiao_sht40_decode(const uint8_t raw[6], float *temp_c, float *rh_pct);

/* Verify a serial-number response (two CRC-protected 16-bit words). */
bool xiao_sht40_serial_ok(const uint8_t raw[6]);

/* ---- ENS160 (ScioSense, SEN0515 module) ---------------------------------
 * DEVICE_STATUS (0x20) layout (datasheet Table via DFRobot reference impl):
 *   bit0 GPR data ready | bit1 new measurement data | bits3..2 validity
 *   (0 normal, 1 warm-up, 2 initial start-up, 3 invalid output)
 *   | bit5:4 reserved | bit6 error detected | bit7 an OPMODE is running.
 * PART_ID (0x00) must read 0x0160 little-endian (bytes 0x60 0x01).
 * Outputs are estimates from a MOX model: eCO2 is NOT an NDIR CO2 reading.
 */
#define XIAO_ENS160_ADDR_HIGH 0x53U  /* SDO high (SEN0515 default) */
#define XIAO_ENS160_ADDR_LOW 0x52U
#define XIAO_ENS160_REG_PART_ID 0x00U
#define XIAO_ENS160_REG_OPMODE 0x10U
#define XIAO_ENS160_REG_TEMP_IN 0x13U   /* 4 bytes: TEMP_IN then RH_IN, LE */
#define XIAO_ENS160_REG_DEVICE_STATUS 0x20U
#define XIAO_ENS160_REG_DATA 0x21U      /* 5 bytes: AQI, TVOC LE, eCO2 LE */
#define XIAO_ENS160_PART_ID 0x0160U
#define XIAO_ENS160_OPMODE_STANDARD 0x02U
#define XIAO_ENS160_OPMODE_RESET 0xF0U

/* Validity 0=normal 1=warm-up 2=initial start-up 3=invalid (never label
 * 1/2/3 outputs as calibrated-normal). */
uint8_t xiao_ens160_validity(uint8_t device_status);
bool xiao_ens160_error(uint8_t device_status);
bool xiao_ens160_data_ready(uint8_t device_status);
bool xiao_ens160_running(uint8_t device_status);
bool xiao_ens160_part_id_ok(const uint8_t raw[2]);

/*
 * One-shot classification of DEVICE_STATUS for the poll loop. Warm-up /
 * initial / no-valid are reported from the validity bits even when new raw
 * data arrives (uncalibrated); a running sensor in normal validity that has
 * no NEW_DATA flag yields STALE so the caller never passes an expired
 * reading off as a fresh one. STOPPED = an OPMODE is not running (e.g. the
 * module power-cycled back to Idle) and the standard-mode write must be
 * repeated. Error bit outranks everything else.
 */
typedef enum {
    XIAO_ENS_FRESH = 0, /* running, validity normal, NEW_DATA set: values are new */
    XIAO_ENS_STALE,     /* running, validity normal, no NEW_DATA: outputs repeat */
    XIAO_ENS_WARMUP,
    XIAO_ENS_INITIAL,
    XIAO_ENS_NO_VALID,
    XIAO_ENS_ERROR,
    XIAO_ENS_STOPPED,   /* not in a running mode: needs re-configure */
} xiao_ens_class_t;
xiao_ens_class_t xiao_ens160_classify(uint8_t device_status);

/* Consecutive I/O failures before a device is declared offline. */
#define XIAO_ENV_FAIL_LIMIT 3U
bool xiao_env_offline_after(uint8_t fails);

/*
 * Exact on-wire byte sequences (kept pure so the host test pins them):
 * OPMODE standard write is {reg 0x10, value 0x02} in ONE 2-byte I2C write;
 * the compensation burst writes 4 bytes starting at TEMP_IN 0x13
 * (TEMP_IN LE then RH_IN LE).
 */
void xiao_ens160_opmode_bytes(uint8_t out[2]);
void xiao_ens160_compensate_bytes(uint8_t out[5], float temp_c, float rh_pct);

/* Compensation inputs (datasheet 16.2.5/16.2.6, as the DFRobot reference
 * driver): TEMP_IN = (degC + 273.15) * 64, RH_IN = %RH * 512, both u16. */
uint16_t xiao_ens160_temp_in(float temp_c);
uint16_t xiao_ens160_rh_in(float rh_pct);

/* Split a burst read from 0x21 (AQI, TVOC LSB/MSB, eCO2 LSB/MSB). */
void xiao_ens160_decode_data(const uint8_t raw[5], uint8_t *aqi,
                             uint16_t *tvoc_ppb, uint16_t *eco2_ppm);
