#include "sb_tables.h"
#include <string.h>

uint16_t sb_crc16_bits(const uint8_t *bits, size_t n_bits) {
    uint16_t crc = 0xFFFFU;
    for (size_t i = 0U; i < n_bits; i++) {
        uint8_t fb = (uint8_t)(((crc >> 15) & 1U) ^ (bits[i] & 1U));
        crc = (uint16_t)(crc << 1);
        if (fb != 0U) {
            crc ^= 0x1021U;
        }
    }
    return crc;
}

uint16_t sb_crc16_bytes(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFFU;
    for (size_t i = 0U; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (uint8_t b = 0U; b < 8U; b++) {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

uint8_t sb_crc8_bits(const uint8_t *bits, size_t n_bits) {
    uint8_t crc = 0xFFU;
    for (size_t i = 0U; i < n_bits; i++) {
        uint8_t fb = (uint8_t)(((crc >> 7) & 1U) ^ (bits[i] & 1U));
        crc = (uint8_t)(crc << 1);
        if (fb != 0U) {
            crc ^= 0x07U;
        }
    }
    return crc;
}

bool sb_classify_unifying(const uint8_t *payload, uint8_t len, sb_unifying_kind_t *kind_out) {
    if (payload == NULL || len < 2U || len > SB_MAX_PAYLOAD_LEN) {
        return false;
    }
    uint8_t sum = 0U;
    for (uint8_t i = 0U; i < len; i++) {
        sum = (uint8_t)(sum + payload[i]);
    }
    if (sum != 0U) {
        return false;
    }
    sb_unifying_kind_t kind = SB_UNI_UNKNOWN;
    switch (payload[1]) {
        case 0xC2U:
            if (len == 10U) kind = SB_UNI_MOUSE;
            break;
        case 0xD3U:
            if (len == 22U) kind = SB_UNI_KEYSTROKE_ENC;
            break;
        case 0x40U:
        case 0x4FU:
            if (len == 5U || len == 10U) kind = SB_UNI_KEEPALIVE;
            break;
        case 0x5FU:
        case 0xC1U:
            kind = SB_UNI_PAIRING;
            break;
        default:
            break;
    }
    if (kind_out != NULL) {
        *kind_out = kind;
    }
    return (kind != SB_UNI_UNKNOWN);
}

const char *sb_unifying_kind_name(sb_unifying_kind_t kind) {
    switch (kind) {
        case SB_UNI_MOUSE:         return "mouse";
        case SB_UNI_KEYSTROKE_ENC: return "key_enc";
        case SB_UNI_KEEPALIVE:     return "keepalive";
        case SB_UNI_PAIRING:       return "pairing";
        default:                   return "unknown";
    }
}

const char *sb_proto_name(sb_proto_t proto) {
    switch (proto) {
        case SB_PROTO_ESB_1M:      return "esb_1m";
        case SB_PROTO_ESB_2M:      return "esb_2m";
        case SB_PROTO_UNIFYING_2M: return "unifying_2m";
        case SB_PROTO_ANTPLUS_1M:  return "antplus_1m";
        default:                   return "unknown";
    }
}

void sb_pack_msb(const uint8_t *bits, size_t n_bits, uint8_t *out) {
    size_t n_bytes = (n_bits + 7U) / 8U;
    memset(out, 0, n_bytes);
    for (size_t i = 0U; i < n_bits; i++) {
        if (bits[i] != 0U) {
            out[i >> 3] |= (uint8_t)(1U << (7U - (i & 7U)));
        }
    }
}

void sb_unpack_msb(const uint8_t *bytes, size_t n_bytes, uint8_t *out_bits) {
    for (size_t i = 0U; i < n_bytes; i++) {
        uint8_t v = bytes[i];
        for (uint8_t b = 0U; b < 8U; b++) {
            out_bits[8U * i + b] = (uint8_t)((v >> (7U - b)) & 1U);
        }
    }
}
