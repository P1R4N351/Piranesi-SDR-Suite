/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoPresence v1.0.0 — Receive-only bare ESP32-S3 raw-IQ 40/80 MS/s zero-MAC
 * blind IEEE 802.11 OFDM passive Wi-Fi human presence, motion & Lomb-Scargle
 * micro-Doppler radar. Strictly omits MACs, BSSIDs, SSIDs, and payload bytes. */
#ifndef NOPRESENCE_H_
#define NOPRESENCE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NOPRES_SUBCARRIERS  52
#define NOPRES_FFT_N        64
#define NOPRES_MAX_IQ20     23040
#define NOPRES_MAX_FRAMES   512
#define NOPRES_MAX_LINKS    12
#define NOPRES_PSD_BINS     171   /* 0.10..3.50 Hz @ 0.02 Hz step */
#define NOPRES_PSD_F0_HZ    0.10f
#define NOPRES_PSD_DF_HZ    0.02f
#define NOPRES_TRI_CH       3     /* Ch 1=2412, Ch 6=2437, Ch 11=2462 MHz */

typedef enum {
	NOPRES_STATE_NO_SIGNAL = 0,
	NOPRES_STATE_STATIC_EMPTY = 1,
	NOPRES_STATE_STATIONARY_PRESENCE = 2,
	NOPRES_STATE_ACTIVE_MOTION = 3
} nopres_state_t;

typedef struct {
	double t_s;
	float cfo_hz;
	float cfo_ppm;
	float snr_db;
	float stf_metric;
	float ltf_smooth;
	float rms_lsb;
	float h_re[NOPRES_SUBCARRIERS];
	float h_im[NOPRES_SUBCARRIERS];
} nopres_frame_t;

typedef struct {
	uint8_t active;
	float cfo_ppm;
	float snr_db_avg;
	uint16_t frames;
	float csi_rms_diff;
	float amp_cv;
	float eigen_ratio;
	float corr_drop;
	float tmpl_mag[NOPRES_SUBCARRIERS];
	float ref_re[NOPRES_SUBCARRIERS];
	float ref_im[NOPRES_SUBCARRIERS];
} nopres_link_t;

typedef struct {
	bool ok;
	uint8_t state;
	uint8_t ch;
	uint16_t mhz;
	int16_t gain;
	uint16_t tri_ok;
	uint16_t tri_try;
	float tri_db[NOPRES_TRI_CH];
	uint16_t tri_hits[NOPRES_TRI_CH];
	uint32_t caps_40m;
	uint32_t frames_total;
	uint32_t diag_stf;
	uint32_t diag_rej_snr;
	uint32_t diag_rej_grd;
	uint32_t diag_rej_sm;
	uint8_t n_links;
	uint8_t dom_link;
	uint16_t dom_frames;
	float dwell_s;
	float eff_rate_hz;
	float csi_rms_diff;
	float amp_cv;
	float eigen_ratio;
	float corr_drop;
	float resp_hz;
	float resp_bpm;
	float resp_snr_db;
	float resp_fap;
	float hr_hz;
	float hr_bpm;
	float hr_snr_db;
	float hr_fap;
	float mot_hz;
	float mot_snr_db;
	float h_mag_52[NOPRES_SUBCARRIERS];
	float h_std_52[NOPRES_SUBCARRIERS];
	float psd_ls[NOPRES_PSD_BINS];
	uint16_t n_series;
	float ts_s[NOPRES_MAX_FRAMES];
	float y_pca1[NOPRES_MAX_FRAMES];
	nopres_link_t links[NOPRES_MAX_LINKS];
} nopres_result_t;

typedef struct {
	float ltf_ref[NOPRES_FFT_N * 2];
	float fft_buf[NOPRES_FFT_N * 2];
	float iq20[NOPRES_MAX_IQ20 * 2];
	float sc_tmp_re[NOPRES_SUBCARRIERS];
	float sc_tmp_im[NOPRES_SUBCARRIERS];
	nopres_link_t links[NOPRES_MAX_LINKS];
	uint16_t n_links;
	uint16_t n_frames;
	uint32_t diag_stf;
	uint32_t diag_rej_snr;
	uint32_t diag_rej_grd;
	uint32_t diag_rej_sm;
	uint8_t link_id[NOPRES_MAX_FRAMES];
	double ts_s[NOPRES_MAX_FRAMES];
	float snr_db[NOPRES_MAX_FRAMES];
	float h_re[NOPRES_MAX_FRAMES][NOPRES_SUBCARRIERS];
	float h_im[NOPRES_MAX_FRAMES][NOPRES_SUBCARRIERS];
	float amp_raw[NOPRES_MAX_FRAMES][NOPRES_SUBCARRIERS];
	/* Scratch buffers for finalize() — zero malloc, zero large stack frames */
	uint16_t dom_idx[NOPRES_MAX_FRAMES];
	float res_re[NOPRES_MAX_FRAMES][NOPRES_SUBCARRIERS];
	float res_im[NOPRES_MAX_FRAMES][NOPRES_SUBCARRIERS];
	float vec_v[NOPRES_SUBCARRIERS * 2];
	float vec_w[NOPRES_SUBCARRIERS * 2];
	float psd_sort[NOPRES_PSD_BINS];
} nopres_ws_t;

const char *nopres_state_name(uint8_t state);
void nopres_init(nopres_ws_t *ws);
int nopres_scan_40m(const uint32_t *words, size_t n_words, double t_s,
		    uint32_t center_mhz, nopres_ws_t *ws,
		    nopres_frame_t *out_frames, int max_frames);
void nopres_scan_tri80m(const uint32_t *words, size_t n_words,
			nopres_ws_t *ws, float out_db[NOPRES_TRI_CH],
			uint16_t out_hits[NOPRES_TRI_CH]);
int nopres_ingest_frame(nopres_ws_t *ws, const nopres_frame_t *f);
bool nopres_finalize(nopres_ws_t *ws, nopres_result_t *res);

#ifdef __cplusplus
}
#endif

#endif /* NOPRESENCE_H_ */
