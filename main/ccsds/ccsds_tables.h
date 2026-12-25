#ifndef CCSDS_TABLES_H
#define CCSDS_TABLES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CCSDS_FS_IN_HZ       16000000U
#define CCSDS_ASM_U32        0x1ACFFC1DU
#define CCSDS_ASM_BYTES      4U
#define CCSDS_MAX_FRAME_LEN  255U
#define CCSDS_PN_PERIOD      255U

/* CCSDS 131.0-B-4 r=1/2, K=7 convolutional generator polynomials */
#define CCSDS_CONV_G1        0x79U  /* 171 octal */
#define CCSDS_CONV_G2        0x5BU  /* 133 octal (inverted on wire per Blue Book) */

typedef struct {
    uint8_t  tf_version;      /* 2-bit Transfer Frame Version Number (0 = TM) */
    uint16_t scid;            /* 10-bit Spacecraft ID */
    uint8_t  vcid;            /* 3-bit Virtual Channel ID */
    bool     ocf_flag;        /* Operational Control Field present */
    uint8_t  mcfc;            /* Master Channel Frame Count */
    uint8_t  vcfc;            /* Virtual Channel Frame Count */
    uint16_t frame_len;
    uint8_t  frame[CCSDS_MAX_FRAME_LEN];
    uint16_t fecf_got;
    uint16_t fecf_calc;
    bool     fecf_ok;
    bool     viterbi_used;
    bool     inverted_phase;
    float    if_hz;
    float    cfo_hz;
    float    snr_db;
    int32_t  bit_errors_asm;
} ccsds_frame_t;

/* CCSDS 255-byte periodic pseudo-randomizer: x^8 + x^7 + x^5 + x^3 + 1, init 0xFF */
void ccsds_pn_generate(uint8_t out[CCSDS_PN_PERIOD]);
void ccsds_derandomize(uint8_t *buf, size_t len);

/* CCSDS CRC-16-CCITT (FECF): poly=0x1021, init=0xFFFF, MSB-first */
uint16_t ccsds_crc16(const uint8_t *data, size_t len);

/* Parse primary header (6 bytes) + FECF check (last 2 bytes) of TM Transfer Frame */
bool ccsds_parse_tm_frame(const uint8_t *raw, uint16_t len, ccsds_frame_t *out);

/* Parity of lower 7 bits (for r=1/2 K=7 convolutional code) */
uint8_t ccsds_parity7(uint8_t v);

#ifdef __cplusplus
}
#endif

#endif /* CCSDS_TABLES_H */
