#ifndef SB_PHY_H
#define SB_PHY_H

#include "sb_tables.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SB_MAX_DEC_SAMPS   8192U
#define SB_MAX_BITS        1024U
#define SB_SPS             4U

/* Zero-heap caller-provided workspace (~40 KB). */
typedef struct {
    float   disc[SB_MAX_DEC_SAMPS];  /* 32,768 B: FM discriminator output */
    float   pwr[SB_MAX_DEC_SAMPS];   /* optional energy / reusing? keep compact */
    uint8_t bits[SB_MAX_BITS];       /*  1,024 B: sliced bit stream */
} sb_ws_t;

typedef struct {
    float   if_hz;
    uint8_t addr_len;    /* 3, 4, or 5 for ESB (4 for ANT+: A6 C5 dev_hi dev_lo) */
    bool    rate_2m;     /* true = 2 Mbps (±320 kHz), false = 1 Mbps (±160 kHz) */
    bool    antplus;     /* true = ANT+ ShockBurst (no PCF, sync A6 C5, 11B payload) */
    bool    allow_crc8;  /* true = also check 8-bit CRC for ESB */
} sb_cfg_t;

/*
 * Receive & decode nRF24L01+ ESB / Logitech Unifying / ANT+ frames from
 * interleaved signed int16 IQ at 16.0 MS/s (ESP32-S3 Wi-Fi ADC format).
 * Returns number of CRC-verified packets written into out[0..max_out-1].
 */
size_t sb_rx_decode_16m(const int16_t *iq, size_t n_samps, const sb_cfg_t *cfg,
                        sb_ws_t *ws, sb_pkt_t *out, size_t max_out);

/*
 * Wideband multi-channel sweep across ±4 MHz inside ONE 16 MS/s capture.
 */
size_t sb_rx_scan_16m(const int16_t *iq, size_t n_samps, bool rate_2m,
                      bool include_antplus, sb_ws_t *ws,
                      sb_pkt_t *out, size_t max_out);

#ifndef SB_RX_ONLY
/*
 * Host-only continuous-phase GFSK (BT=0.5) RF burst synthesizer at 16.0 MS/s.
 * Builds preamble + addr + [9-bit PCF if !antplus] + payload + CRC-16,
 * applies Gaussian pulse shaping, CFO, phase, AWGN, and 11-bit quantization.
 */
size_t sb_synth_16m(const uint8_t *addr, uint8_t addr_len,
                    uint8_t pid, uint8_t no_ack,
                    const uint8_t *payload, uint8_t payload_len,
                    bool rate_2m, bool antplus,
                    size_t lead_pad, float if_hz, float cfo_hz,
                    float amp, float noise_sigma, uint32_t rng_seed,
                    int16_t *out_iq, size_t max_samps);
#endif /* SB_RX_ONLY */

#ifdef __cplusplus
}
#endif

#endif /* SB_PHY_H */
