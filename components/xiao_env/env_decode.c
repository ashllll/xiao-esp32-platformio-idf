#include "env_decode.h"

uint8_t xiao_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFFU;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80U) ? (uint8_t)((crc << 1) ^ 0x31U) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

bool xiao_sht40_decode(const uint8_t raw[6], float *temp_c, float *rh_pct)
{
    if (xiao_crc8(raw, 2) != raw[2] || xiao_crc8(raw + 3, 2) != raw[5]) {
        return false;
    }
    const uint16_t st = (uint16_t)((raw[0] << 8) | raw[1]);
    const uint16_t srh = (uint16_t)((raw[3] << 8) | raw[4]);
    float rh = -6.0f + 125.0f * (float)srh / 65535.0f;
    if (rh < 0.0f) rh = 0.0f;
    if (rh > 100.0f) rh = 100.0f;
    if (temp_c) *temp_c = -45.0f + 175.0f * (float)st / 65535.0f;
    if (rh_pct) *rh_pct = rh;
    return true;
}

bool xiao_sht40_serial_ok(const uint8_t raw[6])
{
    return xiao_crc8(raw, 2) == raw[2] && xiao_crc8(raw + 3, 2) == raw[5];
}

uint8_t xiao_ens160_validity(uint8_t device_status)
{
    return (uint8_t)((device_status >> 2) & 3U);
}

bool xiao_ens160_error(uint8_t device_status)
{
    return ((device_status >> 6) & 1U) != 0;
}

bool xiao_ens160_data_ready(uint8_t device_status)
{
    return ((device_status >> 1) & 1U) != 0;
}

bool xiao_ens160_running(uint8_t device_status)
{
    return ((device_status >> 7) & 1U) != 0;
}

bool xiao_ens160_part_id_ok(const uint8_t raw[2])
{
    const uint16_t id = (uint16_t)(raw[0] | (raw[1] << 8));
    return id == XIAO_ENS160_PART_ID;
}

uint16_t xiao_ens160_temp_in(float temp_c)
{
    float v = (temp_c + 273.15f) * 64.0f;
    if (v < 0.0f) v = 0.0f;
    if (v > 65535.0f) v = 65535.0f;
    return (uint16_t)v;
}

uint16_t xiao_ens160_rh_in(float rh_pct)
{
    float v = rh_pct * 512.0f;
    if (v < 0.0f) v = 0.0f;
    if (v > 65535.0f) v = 65535.0f;
    return (uint16_t)v;
}

void xiao_ens160_decode_data(const uint8_t raw[5], uint8_t *aqi,
                             uint16_t *tvoc_ppb, uint16_t *eco2_ppm)
{
    if (aqi) *aqi = raw[0] & 0x07U;
    if (tvoc_ppb) *tvoc_ppb = (uint16_t)(raw[1] | (raw[2] << 8));
    if (eco2_ppm) *eco2_ppm = (uint16_t)(raw[3] | (raw[4] << 8));
}

xiao_ens_class_t xiao_ens160_classify(uint8_t device_status)
{
    if (xiao_ens160_error(device_status)) {
        return XIAO_ENS_ERROR;
    }
    switch (xiao_ens160_validity(device_status)) {
    case 1: return XIAO_ENS_WARMUP;
    case 2: return XIAO_ENS_INITIAL;
    case 3: return XIAO_ENS_NO_VALID;
    default: break;
    }
    if (!xiao_ens160_running(device_status)) {
        return XIAO_ENS_STOPPED;
    }
    /* NEW_DATA tells whether the outputs below 0x21 are a new batch; a
     * repeat of the last batch must not be shown as a fresh reading. */
    return xiao_ens160_data_ready(device_status) ? XIAO_ENS_FRESH : XIAO_ENS_STALE;
}

bool xiao_env_offline_after(uint8_t fails)
{
    return fails >= XIAO_ENV_FAIL_LIMIT;
}

void xiao_ens160_opmode_bytes(uint8_t out[2])
{
    out[0] = XIAO_ENS160_REG_OPMODE;
    out[1] = XIAO_ENS160_OPMODE_STANDARD;
}

void xiao_ens160_compensate_bytes(uint8_t out[5], float temp_c, float rh_pct)
{
    const uint16_t t = xiao_ens160_temp_in(temp_c);
    const uint16_t rh = xiao_ens160_rh_in(rh_pct);
    out[0] = XIAO_ENS160_REG_TEMP_IN;
    out[1] = (uint8_t)(t & 0xFFU);
    out[2] = (uint8_t)(t >> 8);
    out[3] = (uint8_t)(rh & 0xFFU);
    out[4] = (uint8_t)(rh >> 8);
}
