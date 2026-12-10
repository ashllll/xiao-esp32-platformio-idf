/*
 * Host self-test for env_decode.{h,c}: CRC vectors, conversion values,
 * invalid/CRC-failure paths, status-bit mapping, and compensation inputs.
 * Built and run by tests/test_env_decode.py; asserts are the contract.
 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "env_decode.h"

int main(void)
{
    /* Sensirion CRC-8 worked example: CRC(0xBE 0xEF) = 0x92. */
    const uint8_t crc_word[2] = {0xBE, 0xEF};
    assert(xiao_crc8(crc_word, 2) == 0x92);

    /* SHT40: ST=0x6666 (26214) -> T = -45 + 175*26214/65535 ~= 25.0 degC;
     * SRH=0xCCCC (52428) -> RH = -6 + 125*52428/65535 ~= 94.0 %. */
    uint8_t raw[6] = {0x66, 0x66, 0x00, 0xCC, 0xCC, 0x00};
    raw[2] = xiao_crc8(raw, 2);
    raw[5] = xiao_crc8(raw + 3, 2);
    float t = 0.0f, rh = 0.0f;
    assert(xiao_sht40_decode(raw, &t, &rh));
    assert(fabsf(t - 25.0f) < 0.05f);
    assert(fabsf(rh - 94.0f) < 0.05f);

    /* Corrupted CRC on either word must reject the sample. */
    uint8_t bad[6];
    memcpy(bad, raw, sizeof(bad));
    bad[0] ^= 0x01;
    assert(!xiao_sht40_decode(bad, &t, &rh));
    memcpy(bad, raw, sizeof(bad));
    bad[4] ^= 0x01;
    assert(!xiao_sht40_decode(bad, &t, &rh));

    /* RH clamps to [0, 100]: 0xFFFF -> 119 clamped, 0x0000 -> -6 clamped. */
    uint8_t hi[6] = {0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00};
    hi[2] = xiao_crc8(hi, 2);
    hi[5] = xiao_crc8(hi + 3, 2);
    assert(xiao_sht40_decode(hi, &t, &rh) && fabsf(rh - 100.0f) < 0.001f);
    uint8_t lo[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    lo[2] = xiao_crc8(lo, 2);
    lo[5] = xiao_crc8(lo + 3, 2);
    assert(xiao_sht40_decode(lo, &t, &rh) && fabsf(rh - 0.0f) < 0.001f);

    /* Serial-number response: second-word CRC failure invalidates probe. */
    uint8_t ser[6] = {0x12, 0x34, 0x00, 0x56, 0x78, 0x00};
    ser[2] = xiao_crc8(ser, 2);
    ser[5] = xiao_crc8(ser + 3, 2);
    assert(xiao_sht40_serial_ok(ser));
    ser[5] ^= 0xFF;
    assert(!xiao_sht40_serial_ok(ser));

    /* ENS160 DEVICE_STATUS: validity, ready, error, running bit split. */
    const uint8_t warm = (uint8_t)((1u << 2) | (1u << 1));
    assert(xiao_ens160_validity(warm) == 1);
    assert(xiao_ens160_data_ready(warm));
    assert(!xiao_ens160_error(warm));
    assert(!xiao_ens160_running(warm));
    const uint8_t err = (uint8_t)((3u << 2) | (1u << 6) | (1u << 7));
    assert(xiao_ens160_validity(err) == 3);
    assert(xiao_ens160_error(err));
    assert(xiao_ens160_running(err));
    assert(!xiao_ens160_data_ready(err));

    /* PART_ID 0x0160 little-endian; anything else is a mismatch. */
    const uint8_t pid_ok[2] = {0x60, 0x01};
    const uint8_t pid_bad[2] = {0x61, 0x01};
    assert(xiao_ens160_part_id_ok(pid_ok));
    assert(!xiao_ens160_part_id_ok(pid_bad));

    /* Compensation inputs: 25 degC -> 19081..19082 (0x4A8A in datasheet,
     * float truncation differs by <1 LSB); 50 %RH -> 0x6400 exactly. */
    const uint16_t tin = xiao_ens160_temp_in(25.0f);
    assert(tin == 0x4A89 || tin == 0x4A8A);
    assert(xiao_ens160_rh_in(50.0f) == 0x6400);
    assert(xiao_ens160_temp_in(-400.0f) == 0);   /* clamped */
    assert(xiao_ens160_rh_in(999.0f) == 65535);  /* clamped */

    /* Data burst 0x21..0x25: AQI=3, TVOC=0x0048=72 ppb, eCO2=0x0194=404. */
    const uint8_t data[5] = {0x83, 0x48, 0x00, 0x94, 0x01};
    uint8_t aqi = 0;
    uint16_t tvoc = 0, eco2 = 0;
    xiao_ens160_decode_data(data, &aqi, &tvoc, &eco2);
    assert(aqi == 3 && tvoc == 72 && eco2 == 404);

    /* OPMODE write frame: single transaction {reg 0x10, standard 0x02}. */
    uint8_t op[2];
    xiao_ens160_opmode_bytes(op);
    assert(op[0] == 0x10 && op[1] == 0x02);

    /* Compensation frame: reg-prefixed burst {0x13, T_LO, T_HI, RH_LO, RH_HI}. */
    uint8_t cmp[5];
    xiao_ens160_compensate_bytes(cmp, 25.0f, 50.0f);
    assert(cmp[0] == 0x13);
    assert((uint16_t)(cmp[1] | (cmp[2] << 8)) == xiao_ens160_temp_in(25.0f));
    assert((uint16_t)(cmp[3] | (cmp[4] << 8)) == xiao_ens160_rh_in(50.0f));

    /* classify(): priority error > validity > stopped > stale > fresh. */
    assert(xiao_ens160_classify(0x82) == XIAO_ENS_FRESH);    /* run+new+valid */
    assert(xiao_ens160_classify(0x80) == XIAO_ENS_STALE);    /* run, no NEWDAT */
    assert(xiao_ens160_classify(0x84) == XIAO_ENS_WARMUP);   /* validity 1 */
    assert(xiao_ens160_classify(0x88) == XIAO_ENS_INITIAL);  /* validity 2 */
    assert(xiao_ens160_classify(0x8C) == XIAO_ENS_NO_VALID); /* validity 3 */
    assert(xiao_ens160_classify(0x86) == XIAO_ENS_WARMUP);   /* newdata during warmup */
    assert(xiao_ens160_classify(0x42) == XIAO_ENS_ERROR);    /* error bit set */
    assert(xiao_ens160_classify(0x00) == XIAO_ENS_STOPPED);  /* mode lost */
    assert(xiao_ens160_classify(0x02) == XIAO_ENS_STOPPED);  /* newdata, not running */

    /* Offline threshold: 2 failures recoverable, 3rd detaches for re-probe. */
    assert(!xiao_env_offline_after(2));
    assert(xiao_env_offline_after(XIAO_ENV_FAIL_LIMIT));

    printf("env_decode self-test OK\n");
    return 0;
}
