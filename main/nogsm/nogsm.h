/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoGSM v1.0.0: Receive-only 75-ARFCN simultaneous 16 MS/s GSM PCS-1900 /
 * DCS-1800 physical-layer sync receiver (FCCH + SCH) for bare ESP32-S3.
 * Strictly zero TX, zero malloc, 0 B .bss, NASA Power-of-Ten (<=60 L/fn).
 * Privacy invariant: only public BCCH sync (ARFCN, BSIC, FN, CFO, SNR, CIR). */
#ifndef NOGSM_H_
#define NOGSM_H_

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NOGSM_RX_ONLY         1
#define NOGSM_FFT_M           80U
#define NOGSM_WOLA_D          40U
#define NOGSM_WOLA_TAPS       4U
#define NOGSM_WOLA_L          320U   /* NOGSM_FFT_M * NOGSM_WOLA_TAPS */
#define NOGSM_WIN_CH          75U    /* m in [-37, +37] around f_LO + 100 kHz */
#define NOGSM_MAX_SAMPS_16M   46080U /* 2.880 ms @ 16 MS/s */
#define NOGSM_SUBBLK_FR       16U    /* 40 us @ 400 kS/s */
#define NOGSM_MAX_SUBBLK      72U    /* ceil(1145 / 16) */
#define NOGSM_FCCH_SUBWIN     10U    /* 400 us inside 546.5 us FCCH burst */
#define NOGSM_FCCH_HZ         67708.333f
#define NOGSM_SYM_RATE_HZ     270833.333333f
#define NOGSM_LPF_TAPS        31U
#define NOGSM_MAX_4X_SAMPS    3200U
#define NOGSM_MAX_FCCH_HITS   16U
#define NOGSM_PCS_NCH         299U   /* ARFCN 512..810 */
#define NOGSM_DCS_NCH         188U   /* ARFCN 698..885 (>=1842.4 MHz) */
#define NOGSM_PCS_WINS        4U
#define NOGSM_DCS_WINS        3U
#define NOGSM_FRAME_CYCLES    1107692ULL   /* 60/13 ms * 240 MHz */
#define NOGSM_52F_CYCLES      57600000ULL  /* 240.000 ms exact @ 240 MHz */

/* Exact 3GPP TS 45.002 §5.2.5 64-bit SCH extended training sequence (BN42..BN105) */
#define NOGSM_SCH_SYNC_WORD   0xB962040F2D4579AFULL

typedef struct {
	float h_proto[NOGSM_WOLA_L];
	float shift_re[160];
	float shift_im[160];
	float tw80_re[80];
	float tw80_im[80];
	float lpf31[NOGSM_LPF_TAPS];
	float blk_re[NOGSM_MAX_SUBBLK][NOGSM_WIN_CH];
	float blk_im[NOGSM_MAX_SUBBLK][NOGSM_WIN_CH];
	float blk_mag[NOGSM_MAX_SUBBLK][NOGSM_WIN_CH];
	float blk_pwr[NOGSM_MAX_SUBBLK][NOGSM_WIN_CH];
	float prev_re[NOGSM_WIN_CH];
	float prev_im[NOGSM_WIN_CH];
	float ch_pwr[NOGSM_WIN_CH];
	float ch_best_rho[NOGSM_WIN_CH];
	float ch_best_hz[NOGSM_WIN_CH];
	float res_re[NOGSM_MAX_4X_SAMPS];
	float res_im[NOGSM_MAX_4X_SAMPS];
} nogsm_ws_t;

typedef struct {
	uint16_t arfcn;
	float cfo_hz;
	float fcch_rho;
	float snr_db;
	uint32_t t_fcch_samp_16m;
} nogsm_fcch_hit_t;

typedef struct {
	uint32_t lo_khz;
	uint32_t n_frames;
	uint32_t n_hits;
	float ch_dbfs[NOGSM_WIN_CH];
	float ch_best_rho[NOGSM_WIN_CH];
	float ch_best_hz[NOGSM_WIN_CH];
	nogsm_fcch_hit_t hits[NOGSM_MAX_FCCH_HITS];
} nogsm_scan_out_t;

typedef struct {
	bool sync_found;
	bool crc_ok;
	uint8_t ncc;
	uint8_t bcc;
	uint8_t bsic;
	uint16_t t1;
	uint8_t t2;
	uint8_t t3p;
	uint8_t t3;
	uint32_t fn;
	uint32_t sync_pos_4x;
	float rho_sch;
	float cfo_hz;
	float snr_db;
	float cir_db[5];
} nogsm_sch_out_t;

/* ARFCN / window helpers */
uint32_t nogsm_arfcn_khz(uint8_t band_dcs, uint16_t arfcn);
uint16_t nogsm_win_arfcn(uint8_t band_dcs, uint8_t win, uint8_t ch_idx);
uint32_t nogsm_win_lo_khz(uint8_t band_dcs, uint8_t win);
uint64_t nogsm_52frame_cycles(int32_t xtal_ppb);

/* Init workspace LUTs & filters (zero static mutable state). */
void nogsm_init(nogsm_ws_t *ws);

/* Stage 1: Simultaneous 75-ARFCN 16 MS/s wideband FCCH + PSD scanner. */
void nogsm_scan_75ch_16m(nogsm_ws_t *ws, const uint32_t *words, int n_samps,
			 uint8_t band_dcs, uint8_t win, nogsm_scan_out_t *out);

/* Stage 2: Single-channel 16 MS/s -> 4x (1.083333 MS/s) FCCH detector. */
bool nogsm_detect_fcch_4x(nogsm_ws_t *ws, const uint32_t *words, int n_samps,
			  float mix_hz, float *out_cfo_hz, float *out_rho,
			  float *out_snr_db, uint32_t *out_pos_16m);

/* Stage 2: Single-channel 16 MS/s -> 4x SCH demodulator (GMSK + 3-tap EQ + Viterbi + CRC-10). */
bool nogsm_decode_sch_16m(nogsm_ws_t *ws, const uint32_t *words, int n_samps,
			  float mix_hz, nogsm_sch_out_t *out);

/* Exposed codec helpers for deterministic unit tests (TS 45.003 / TS 44.018). */
uint16_t nogsm_sch_crc10(const uint8_t d[25]);
void nogsm_sch_pack_info(uint8_t ncc, uint8_t bcc, uint16_t t1, uint8_t t2,
			 uint8_t t3p, uint8_t d[25]);
bool nogsm_sch_unpack_info(const uint8_t d[25], uint8_t *ncc, uint8_t *bcc,
			   uint16_t *t1, uint8_t *t2, uint8_t *t3p, uint32_t *fn);
void nogsm_conv_encode_sch(const uint8_t bits35[35], uint8_t out78[78]);
void nogsm_viterbi_sch(const float llr78[78], uint8_t out35[35]);

/* Exact 10-bit esp_sdr_rx word unpackers. */
static inline int16_t nogsm_rx_i(uint32_t w)
{
	return (int16_t)((int32_t)(w << 12) >> 22);
}

static inline int16_t nogsm_rx_q(uint32_t w)
{
	return (int16_t)((int32_t)(w << 22) >> 22);
}

#ifdef __cplusplus
}
#endif

#endif /* NOGSM_H_ */
