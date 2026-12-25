#include "ccsds_tables.h"
#include <string.h>

void ccsds_pn_generate(uint8_t out[CCSDS_PN_PERIOD]) {
    /* CCSDS 131.0-B-4 Sec 10: h(x) = x^8 + x^7 + x^5 + x^3 + 1, seed = 0xFF.
     * Standard golden prefix: FF 48 0E C0 9A 0D 70 BC. */
    uint8_t lfsr = 0xFFU;
    for (uint16_t byte_i = 0U; byte_i < CCSDS_PN_PERIOD; byte_i++) {
        uint8_t val = 0U;
        for (uint8_t b = 0U; b < 8U; b++) {
            uint8_t bit = (uint8_t)(lfsr & 1U);
            val = (uint8_t)((val << 1) | bit);
            uint8_t fb = (uint8_t)(((lfsr >> 7) ^ (lfsr >> 5) ^ (lfsr >> 3) ^ lfsr) & 1U);
            lfsr = (uint8_t)((lfsr >> 1) | (fb << 7));
        }
        out[byte_i] = val;
    }
}

void ccsds_derandomize(uint8_t *buf, size_t len) {
    uint8_t pn[CCSDS_PN_PERIOD];
    ccsds_pn_generate(pn);
    for (size_t i = 0U; i < len; i++) {
        buf[i] ^= pn[i % CCSDS_PN_PERIOD];
    }
}

uint16_t ccsds_crc16(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFFU;
    for (size_t i = 0U; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (uint8_t b = 0U; b < 8U; b++) {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

bool ccsds_parse_tm_frame(const uint8_t *raw, uint16_t len, ccsds_frame_t *out) {
    if (raw == NULL || out == NULL || len < 8U || len > CCSDS_MAX_FRAME_LEN) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->tf_version = (uint8_t)((raw[0] >> 6) & 0x03U);
    out->scid       = (uint16_t)((((uint16_t)raw[0] & 0x3FU) << 4) | ((raw[1] >> 4) & 0x0FU));
    out->vcid       = (uint8_t)((raw[1] >> 1) & 0x07U);
    out->ocf_flag   = ((raw[1] & 0x01U) != 0U);
    out->mcfc       = raw[2];
    out->vcfc       = raw[3];
    out->frame_len  = len;
    memcpy(out->frame, raw, len);
    out->fecf_got   = (uint16_t)(((uint16_t)raw[len - 2U] << 8) | raw[len - 1U]);
    out->fecf_calc  = ccsds_crc16(raw, (size_t)(len - 2U));
    out->fecf_ok    = (out->fecf_got == out->fecf_calc);
    return out->fecf_ok;
}

uint8_t ccsds_parity7(uint8_t v) {
    v &= 0x7FU;
    v ^= (uint8_t)(v >> 4);
    v ^= (uint8_t)(v >> 2);
    v ^= (uint8_t)(v >> 1);
    return (uint8_t)(v & 1U);
}
