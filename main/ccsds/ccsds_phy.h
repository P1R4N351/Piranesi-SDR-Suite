#ifndef CCSDS_PHY_H
#define CCSDS_PHY_H

#include "ccsds_tables.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CCSDS_MAX_SYMS       4096U
#define CCSDS_VIT_MAX_BITS   2048U

/* Zero-heap caller-provided workspace (~24 KB). */
typedef struct {
    int8_t  soft_syms[CCSDS_MAX_SYMS];         /* 4,096 B: BPSK soft LLRs (bit 0 -> +L, bit 1 -> -L) */
    uint8_t dec_bits[CCSDS_VIT_MAX_BITS];      /* 2,048 B: Viterbi / sliced bit output */
    uint8_t tb[CCSDS_VIT_MAX_BITS][8];         /* 16,384 B: 64-state bit-packed survivor paths */
    uint8_t frame_buf[CCSDS_MAX_FRAME_LEN];    /* 255 B */
} ccsds_ws_t;

typedef struct {
    float    if_hz;
    uint32_t sym_rate_hz;     /* e.g. 1000000 (1 Msps), 500000 (500 ksps), 2000000 (2 Msps) */
    uint16_t frame_len_bytes; /* TM Transfer Frame length incl. 2-byte FECF */
    bool     conv_encoded;    /* true = r=1/2 K=7 CCSDS Viterbi (G1=171, G2=133 inv) */
    bool     randomized;      /* true = CCSDS x^8+x^7+x^5+x^3+1 pseudo-randomizer */
} ccsds_cfg_t;

void ccsds_viterbi_decode(const int8_t *soft_pairs, size_t n_bits,
                          bool g2_inverted, ccsds_ws_t *ws);

bool ccsds_rx_decode_16m(const int16_t *iq, size_t n_samps, const ccsds_cfg_t *cfg,
                         ccsds_ws_t *ws, ccsds_frame_t *out);

#ifndef CCSDS_RX_ONLY
size_t ccsds_synth_16m(const uint8_t *tm_frame_no_crc, uint16_t frame_len_with_crc,
                       uint32_t sym_rate_hz, bool conv_encoded, bool randomized,
                       size_t lead_pad, float if_hz, float cfo_hz, float phase_rad,
                       float amp, float noise_sigma, uint32_t rng_seed,
                       int16_t *out_iq, size_t max_samps);
#endif /* CCSDS_RX_ONLY */

#ifdef __cplusplus
}
#endif

#endif /* CCSDS_PHY_H */
