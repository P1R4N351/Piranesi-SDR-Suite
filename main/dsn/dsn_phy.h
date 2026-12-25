#ifndef DSN_PHY_H
#define DSN_PHY_H

#include "dsn_rs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DSN_FS_IN_HZ       16000000U
#define DSN_FFT_N          1024U
#define DSN_ASM_U32        0x1ACFFC1DU
#define DSN_PN_PERIOD      255U
#define DSN_VIT_MAX_BITS   2100U
#define DSN_MAX_SYMS       4200U

typedef struct {
    const char *name;
    uint32_t    freq_mhz;
    float       freq_offset_khz;
    const char *band;
} dsn_craft_t;

typedef struct {
    bool     detected;
    float    offset_hz;
    float    snr_db;
    float    peak_db;
    float    noise_db;
} dsn_carrier_hit_t;

typedef struct {
    bool     ok;
    bool     rs_ok;
    int      rs_errors;
    uint8_t  rs_depth;
    uint16_t scid;
    uint8_t  vcid;
    uint8_t  mcfc;
    uint8_t  vcfc;
    uint8_t  frame[DSN_RS_N];
    float    cfo_hz;
    float    snr_db;
    int32_t  asm_errs;
} dsn_pm_result_t;

/* Zero-heap caller-provided workspace (~26 KB, union-shared FFT / Viterbi). */
typedef struct {
    union {
        struct {
            float re[DSN_FFT_N];
            float im[DSN_FFT_N];
            float psd[DSN_FFT_N];
        } fft;
        struct {
            int8_t  soft[DSN_MAX_SYMS];
            uint8_t dec[DSN_VIT_MAX_BITS];
            uint8_t tb[DSN_VIT_MAX_BITS][8];
            uint8_t blk[DSN_RS_N];
        } v;
    } u;
} dsn_ws_t;

extern const dsn_craft_t DSN_CRAFT_CATALOG[];
extern const size_t DSN_CRAFT_COUNT;

/* Residual-carrier CW detector using multi-segment Hann-windowed 1024-pt FFT PSD. */
bool dsn_carrier_scan_16m(const int16_t *iq, size_t n_samps, float min_snr_db,
                          dsn_ws_t *ws, dsn_carrier_hit_t *out);

/* Full DSN PCM/PSK/PM + Subcarrier + r=1/2 K=7 Viterbi + ASM + PN + Dual-Basis RS(255,223). */
bool dsn_rx_pm_16m(const int16_t *iq, size_t n_samps, float if_hz,
                   uint32_t subcarrier_hz, uint32_t sym_rate_hz,
                   bool dual_basis, dsn_ws_t *ws, dsn_pm_result_t *out);

#ifndef DSN_RX_ONLY
size_t dsn_synth_cw_16m(float offset_hz, float amp, float noise_sigma,
                        uint32_t rng_seed, int16_t *out_iq, size_t n_samps);

size_t dsn_synth_pm_16m(const uint8_t msg223[DSN_RS_K], bool dual_basis,
                        uint32_t subcarrier_hz, uint32_t sym_rate_hz,
                        float mod_index_rad, size_t lead_pad,
                        float if_hz, float cfo_hz, float phase_rad,
                        float amp, float noise_sigma, uint32_t rng_seed,
                        int inject_byte_err_pos, int inject_byte_err_cnt,
                        int16_t *out_iq, size_t max_samps);
#endif

#ifdef __cplusplus
}
#endif

#endif /* DSN_PHY_H */
