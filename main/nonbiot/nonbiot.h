/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoNBIoT v1.0.0: Receive-only 60-channel (14.4 MHz) 16 MS/s NB-IoT physical-layer
 * receiver (NPSS + NSSS + NRS + NPBCH/MIB-NB, 3GPP TS 36.211 / 36.212 / 36.331)
 * for bare ESP32-S3 (esp_sdr_rx 10-bit raw IQ). Zero malloc, 0 B .bss, P10 <= 60L/fn. */
#ifndef NONBIOT_H_
#define NONBIOT_H_

#include <stdbool.h>
#include <stdint.h>

#ifndef NONBIOT_RX_ONLY
#define NONBIOT_RX_ONLY 1
#endif

#define NONBIOT_FS_16M      16000000.0f
#define NONBIOT_FS_15M36    15360000.0f
#define NONBIOT_FS_1M92     1920000.0f
#define NONBIOT_FS_480K     480000.0f
#define NONBIOT_M_WOLA      64U
#define NONBIOT_D_WOLA      32U
#define NONBIOT_L_WOLA      256U
#define NONBIOT_NUM_CH      60U
#define NONBIOT_CH_SPACING  240000.0f
#define NONBIOT_MAX_CH_SAMP 1384U
#define NONBIOT_MAX_NB_SAMP 5600U
#define NONBIOT_SF_SAMP     1920U
#define NONBIOT_NPSS_LEN    1508U
#define NONBIOT_MAX_HITS    8U
#define NONBIOT_NPBCH_BITS  1600U
#define NONBIOT_NPBCH_BLK   200U
#define NONBIOT_TBCC_K      50U
#define NONBIOT_MIB_BITS    34U
#define NONBIOT_CRC_MASK_1P 0x0000U
#define NONBIOT_CRC_MASK_2P 0xFFFFU

typedef struct {
	uint8_t ch;
	int32_t offset_hz;
	float rho_auto;
	float rho_zc;
	float snr_db;
	float cfo_hz;
	float t_raw_16m;
} nonbiot_npss_hit_t;

typedef struct {
	float ch_dbfs[NONBIOT_NUM_CH];
	float win_floor_dbfs;
	float max_rho_a;
	float max_rho_z;
	uint8_t n_hits;
	nonbiot_npss_hit_t hits[NONBIOT_MAX_HITS];
} nonbiot_scan_out_t;

typedef struct {
	uint8_t locked;
	int32_t sf5_start;
	int32_t l3_cp_start;
	float rho_auto;
	float rho_mf;
	float snr_db;
	float cfo_hz;
} nonbiot_npss_lock_t;

typedef struct {
	uint8_t found;
	uint16_t ncell_id;
	uint8_t nf_div2_mod4;
	float rho_nsss;
	float snr_db;
} nonbiot_nsss_out_t;

typedef struct {
	uint8_t ok;
	uint8_t ports;
	uint8_t rel14;
	uint8_t base_blk;
	uint16_t sfn;
	uint8_t sfn_msb;
	uint8_t hyper_sfn_lsb;
	uint8_t sched_sib1;
	uint8_t sys_info_tag;
	uint8_t ab_enabled;
	uint8_t op_mode;
	uint8_t op_param;
	uint16_t spare;
} nonbiot_mib_t;

typedef struct {
	/* Precomputed WOLA prototype and trig tables */
	float wola_h[NONBIOT_L_WOLA];
	float fft64_c[32], fft64_s[32];
	float fft32_c[16], fft32_s[16];
	float fft128_c[64], fft128_s[64];
	float zc5_c[11], zc5_s[11];
	float nsss_lut_c[262], nsss_lut_s[262];
	float npss_tpl[NONBIOT_NPSS_LEN][2];
	float npss_tpl_e;
	float aa_fir[25];
	float nb_lpf[33];
	uint8_t tbcc_wmap[150];
	uint8_t tbcc_branch[32];
	/* Scratch buffers (zero malloc in DSP) */
	int16_t ch_iq[NONBIOT_NUM_CH][NONBIOT_MAX_CH_SAMP][2];
	float buf_r[NONBIOT_MAX_CH_SAMP + 4U];
	float buf_i[NONBIOT_MAX_CH_SAMP + 4U];
	float se[NONBIOT_MAX_CH_SAMP + 4U];
	float nb_d1r[NONBIOT_MAX_NB_SAMP + 4U];
	float nb_d1i[NONBIOT_MAX_NB_SAMP + 4U];
	float nb_se[NONBIOT_MAX_NB_SAMP + 4U];
	uint8_t gold[NONBIOT_NPBCH_BITS];
	int16_t vit_soft[150];
	int32_t vit_pm[2][64];
	uint64_t vit_tb[150];
	float fft_tmp[256];
	float syms11[11][32][2];
} nonbiot_ws_t;

typedef struct {
	uint16_t ncell_id;
	uint8_t nf_mod8_first;
	uint8_t has_ref;
	float blk_soft[2][2][8][NONBIOT_NPBCH_BLK];
	uint8_t blk_cnt[2][2][8];
} nonbiot_npbch_acc_t;

void nonbiot_init(nonbiot_ws_t *ws);
void nonbiot_gold_seq(uint32_t c_init, uint8_t *out, uint32_t len);
void nonbiot_nsss_bq_gen(uint8_t q, int8_t out[128]);
void nonbiot_nsss_seq(uint16_t ncell_id, uint8_t nf_div2_mod4, float out_r[132], float out_i[132]);
void nonbiot_nrs_seq(uint8_t ns, uint8_t l_s, uint16_t ncell_id, float out_r[2], float out_i[2]);
void nonbiot_npss_template_1m92(float out[NONBIOT_NPSS_LEN][2]);
void nonbiot_pack_mib_nb(const nonbiot_mib_t *mib, uint8_t bits[NONBIOT_MIB_BITS]);
void nonbiot_unpack_mib_nb(const uint8_t bits[NONBIOT_MIB_BITS], uint8_t base_blk,
			   uint8_t nf_mod8, nonbiot_mib_t *out);
void nonbiot_encode_npbch_1600(const nonbiot_ws_t *ws, const nonbiot_mib_t *mib,
			       uint16_t ncell_id, uint8_t ports, uint8_t out[NONBIOT_NPBCH_BITS]);
uint16_t nonbiot_crc16_lte(const uint8_t *bits, uint32_t len);

int nonbiot_scan_60ch_16m(nonbiot_ws_t *ws, const uint32_t *words, int n_words,
			  nonbiot_scan_out_t *out);
int nonbiot_decimate_16m_to_1m92(nonbiot_ws_t *ws, const uint32_t *words, int n_words,
				 float mix_hz, float out_iq[][2], int max_out);
bool nonbiot_npss_lock_1m92(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			    nonbiot_npss_lock_t *out);
bool nonbiot_decode_nsss_1m92(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			      int32_t sf9_start, float cfo_hz, nonbiot_nsss_out_t *out);
bool nonbiot_est_nrs_sf0(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			 int32_t sf0_start, uint16_t ncell_id, float cfo_hz,
			 float h0[2], float h1[2], float *snr_db_out);

void nonbiot_npbch_acc_reset(nonbiot_npbch_acc_t *acc, uint16_t ncell_id);
bool nonbiot_npbch_accum_sf0(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			     int32_t sf0_start, uint8_t sub_blk, uint8_t nf_mod8, float cfo_hz,
			     nonbiot_npbch_acc_t *acc);
bool nonbiot_npbch_try_decode(nonbiot_ws_t *ws, const nonbiot_npbch_acc_t *acc,
			      nonbiot_mib_t *out);

uint64_t nonbiot_frame_cycles(int32_t xtal_ppb);
const char *nonbiot_opmode_name(uint8_t op_mode);

#endif /* NONBIOT_H_ */
