#ifndef SB_TABLES_H
#define SB_TABLES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SB_FS_IN_HZ          16000000U
#define SB_MAX_ADDR_LEN      5U
#define SB_MAX_PAYLOAD_LEN   32U
#define SB_MAX_HITS          16U

typedef enum {
    SB_PROTO_ESB_1M = 0,
    SB_PROTO_ESB_2M = 1,
    SB_PROTO_UNIFYING_2M = 2,
    SB_PROTO_ANTPLUS_1M = 3
} sb_proto_t;

typedef enum {
    SB_UNI_UNKNOWN = 0,
    SB_UNI_MOUSE = 1,
    SB_UNI_KEYSTROKE_ENC = 2,
    SB_UNI_KEEPALIVE = 3,
    SB_UNI_PAIRING = 4
} sb_unifying_kind_t;

typedef struct {
    sb_proto_t         proto;
    uint8_t            addr_len;
    uint8_t            addr[SB_MAX_ADDR_LEN];
    uint8_t            pid;
    uint8_t            no_ack;
    uint8_t            payload_len;
    uint8_t            payload[SB_MAX_PAYLOAD_LEN];
    uint16_t           crc_got;
    uint16_t           crc_calc;
    uint8_t            crc_bits;       /* 16 or 8 */
    bool               unifying_valid; /* Logitech additive checksum OK */
    sb_unifying_kind_t unifying_kind;
    float              if_hz;
    float              cfo_hz;
    float              snr_db;
    int32_t            sample_off;
} sb_pkt_t;

/* Bit-stream CRC-16-CCITT (poly=0x1021, init=0xFFFF, MSB-first) over arbitrary bit count.
 * Matches nRF24L01+ hardware ESB CRC-16 (including the 9-bit PCF boundary!) */
uint16_t sb_crc16_bits(const uint8_t *bits, size_t n_bits);
uint16_t sb_crc16_bytes(const uint8_t *data, size_t len);

/* nRF24L01+ CRC-8 (poly=0x07, init=0xFF, MSB-first) over arbitrary bit count. */
uint8_t sb_crc8_bits(const uint8_t *bits, size_t n_bits);

/* Logitech Unifying HID++ frame classifier + additive checksum check. */
bool sb_classify_unifying(const uint8_t *payload, uint8_t len, sb_unifying_kind_t *kind_out);
const char *sb_unifying_kind_name(sb_unifying_kind_t kind);
const char *sb_proto_name(sb_proto_t proto);

/* Pack MSB-first bits into bytes (out must hold (n_bits + 7) / 8 bytes). */
void sb_pack_msb(const uint8_t *bits, size_t n_bits, uint8_t *out);
void sb_unpack_msb(const uint8_t *bytes, size_t n_bytes, uint8_t *out_bits);

#ifdef __cplusplus
}
#endif

#endif /* SB_TABLES_H */
