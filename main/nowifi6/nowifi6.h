/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoWiFi6 v1.0.0: Receive-only IEEE 802.11ax (Wi-Fi 6 HE) + 802.11n (HT-MF) +
 * 802.11a/g (Legacy Non-HT) preamble decoder for bare ESP32-S3 (40/80 MS/s raw IQ).
 * Zero PSDU/MPDU payload, MAC, BSSID, SSID, or STA-ID extraction.
 * Zero malloc, 0 B .bss, NASA Power-of-Ten compliant (<= 60 lines/fn). */
#ifndef NOWIFI6_H_
#define NOWIFI6_H_

#include <stdbool.h>
#include <stdint.h>

#ifndef NOWIFI6_RX_ONLY
#define NOWIFI6_RX_ONLY 1
#endif

#define NOWIFI6_FS_20M         20000000.0f
#define NOWIFI6_FS_40M         40000000.0f
#define NOWIFI6_FS_80M         80000000.0f
#define NOWIFI6_MAX_20M_SAMP   23040U
#define NOWIFI6_MAX_FRAMES_CAP 8U

#define NOWIFI6_FMT_NONE    0U
#define NOWIFI6_FMT_LEGACY  1U
#define NOWIFI6_FMT_HT      2U
#define NOWIFI6_FMT_HE_SU   3U
#define NOWIFI6_FMT_HE_ERSU 4U
#define NOWIFI6_FMT_HE_MU   5U
#define NOWIFI6_FMT_HE_TB   6U

typedef struct {
	uint8_t ch;
	uint8_t is_80m;
	uint8_t fmt;
	uint8_t rate_or_mcs;
	uint8_t bw_code;
	uint8_t gi_ltf;
	uint8_t nsts;
	uint8_t bss_color;
	uint8_t ul_dl;
	uint8_t dcm;
	uint8_t ldpc;
	uint8_t stbc;
	uint8_t txbf;
	uint8_t sgi;
	uint8_t aggr;
	uint8_t spatial_reuse;
	uint8_t txop;
	uint8_t he_ltf_ok;
	uint16_t length;
	float snr_db;
	float cfo_hz;
	float cfo_ppm;
	float he_ltf_snr_db;
	float tau_rms_ns;
	float rho_rlsig;
} nowifi6_frame_t;

typedef struct {
	uint8_t ch;
	uint8_t is_80m;
	uint16_t rf_mhz;
	float ch_dbfs;
	uint16_t stf_hits;
	uint16_t lsig_ok;
	uint16_t legacy_ok;
	uint16_t ht_ok;
	uint16_t he_ok;
	uint8_t n_frames;
	nowifi6_frame_t frames[NOWIFI6_MAX_FRAMES_CAP];
} nowifi6_scan_out_t;

typedef struct {
	float fir40[15];
	float fir80[31];
	float tw64_c[32], tw64_s[32];
	float tw128_c[64], tw128_s[64];
	float tw256_c[128], tw256_s[128];
	float ltf_t[64][2];
	float ltf_e;
	uint8_t vit_br[32];
	/* Scratch buffers (single PSRAM block on ESP32-S3, zero malloc in DSP) */
	float iq20[NOWIFI6_MAX_20M_SAMP][2];
	float pr[NOWIFI6_MAX_20M_SAMP + 4U];
	float pi[NOWIFI6_MAX_20M_SAMP + 4U];
	float se[NOWIFI6_MAX_20M_SAMP + 4U];
	float fft_tmp[512];
	float h52[56][2];
	float sym_raw[6][64][2];
	float sym_eq[6][64][2];
	int32_t vit_pm[2][64];
	uint64_t vit_tb[56];
} nowifi6_ws_t;

void nowifi6_init(nowifi6_ws_t *ws);
uint8_t nowifi6_crc8(const uint8_t *bits, uint32_t len);
void nowifi6_bcc_encode(const uint8_t *in_bits, uint32_t n_bits, uint8_t *out_coded);
void nowifi6_interleave_48(const float in[48], float out[48]);
void nowifi6_deinterleave_48(const float in[48], float out[48]);
void nowifi6_interleave_52(const float in[52], float out[52]);
void nowifi6_deinterleave_52(const float in[52], float out[52]);

int nowifi6_scan_20m(nowifi6_ws_t *ws, const float iq20[][2], int n_samp,
		     uint8_t ch_num, uint16_t rf_mhz, uint8_t is_80m,
		     float lo_off_hz, nowifi6_scan_out_t *out);
int nowifi6_scan_40m(nowifi6_ws_t *ws, const uint32_t *words, int n_words,
		     uint8_t ch_num, uint16_t rf_mhz, float lo_off_hz,
		     nowifi6_scan_out_t *out);
int nowifi6_scan_80m_trich(nowifi6_ws_t *ws, const uint32_t *words, int n_words,
			   float lo_off_hz, nowifi6_scan_out_t out_3ch[3]);

const char *nowifi6_fmt_name(uint8_t fmt);

#endif /* NOWIFI6_H_ */
