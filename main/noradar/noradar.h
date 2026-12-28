/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoRadar v1.0.0: Receive-only passive cellular bistatic Range-Doppler radar,
 * 40 MS/s (18 MHz) 4-port MIMO multipath tomograph, universal FDD+TDD 4G LTE
 * cell/MIB decoder, and multi-tower GPS-disciplined clock reference (NoChronos).
 * Strictly zero dynamic allocation inside DSP routines; all scratch caller-supplied. */
#ifndef NORADAR_H_
#define NORADAR_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NORADAR_FS_16M          16000000.0f
#define NORADAR_FS_40M          40000000.0f
#define NORADAR_DEC_16M         16
#define NORADAR_FS_1M           1000000.0f
#define NORADAR_PSS_LEN_1M      67
#define NORADAR_MAX_SHIFTS      11
#define NORADAR_PSS_CANDS       6
#define NORADAR_MAX_PRB         100
#define NORADAR_MAX_CRS         (2 * NORADAR_MAX_PRB)
#define NORADAR_IFFT_N          256
#define NORADAR_PDP_TAPS        48
#define NORADAR_RD_MAX_PULSES   128
#define NORADAR_RD_RANGE_BINS   32
#define NORADAR_RD_CROP_R       16
#define NORADAR_RD_CROP_D       16
#define NORADAR_MAX_PEAKS       5
#define NORADAR_LIGHT_M_S       299792458.0f

/* Exact 40 MS/s slice layout captured with 25 us (1000-sample) lead before slot sym 0 useful start. */
#define NORADAR_LEAD_40M        1000U
#define NORADAR_SYM_U_40M       2667U   /* 2048 * 40 / 30.72 = 2666.67 */
#define NORADAR_S0_LEN          3840U   /* covers sym 0 useful (1000..3667) with +-173 sample margin */
#define NORADAR_S1_LEN          2960U   /* sym 1 useful starts at 3854 (1000+2854), store from 3720..6680 */
#define NORADAR_S1_OFF          3720U
#define NORADAR_S4_LEN          3200U   /* sym 4 useful starts at 12417 (1000+11417), store from 12100..15300 */
#define NORADAR_S4_OFF          12100U
#define NORADAR_MIMO_PULSES     8U

/* Layout codes (matching 3GPP TS 36.211 normal/extended CP FDD/TDD). */
typedef enum {
	NORADAR_FDD_NORMAL = 0,
	NORADAR_FDD_EXT    = 1,
	NORADAR_TDD_NORMAL = 2,
	NORADAR_TDD_EXT    = 3,
} noradar_layout_t;

typedef struct {
	int nid2;          /* 0, 1, 2 */
	int pos;           /* useful-part PSS start at 1 MS/s */
	float metric;      /* normalized |corr|^2 in [0..1] */
	float cfo_hz;      /* cell - LO relative to mix offset */
} noradar_pss_cand_t;

typedef struct {
	noradar_pss_cand_t cand[3][NORADAR_PSS_CANDS];
	int best_nid2;
	float floor;
} noradar_pss_hit_t;

typedef struct {
	float metric;
	float second;
	int nid1;          /* 0..167 */
	int sf;            /* 0 or 5 (TDD: 1 or 6) */
	noradar_layout_t layout;
} noradar_sss_hit_t;

typedef struct {
	bool ok;
	bool mib_ok;
	int pci;           /* 0..503 */
	int nid1;
	int nid2;
	int sf;            /* 0 or 5 */
	noradar_layout_t layout;
	int nprb;          /* 6, 15, 25, 50, 75, 100 */
	int ports;         /* 1, 2, 4 */
	int sfn;           /* 0..1023 */
	int phich_ext;
	int phich_res;
	int pss_raw_pos;   /* useful-part PSS start in 16 MS/s words */
	int pbch_u0_exact; /* CP-refined PBCH slot 1 sym 0 useful start in 16 MS/s words */
	bool half_phase;   /* true if 8-sample phase won */
	float sss_metric;
	float pss_metric;
	float cfo_hz;      /* total cell - LO frequency offset (Hz) */
	float signal_db;
	float snr_db;
} noradar_cell_t;

/* Caller-supplied scratch for LTE search & MIB decode (zero heap, zero huge stack). */
typedef struct {
	float pss_ref_fft[3][2 * 1024];
	float pss_ref_td[3][2 * NORADAR_PSS_LEN_1M];
	float work[2 * 1024];
	float xc[2 * 1024];
	float inv_e[1024];
	float lagmax[1024];
	float x0[2 * 1024];
	float x1[2 * 1024];
	float gold[480];
	float soft[480];
	float llr[120];
	uint64_t tb[3 * 40];
	float sss_h[62][2];
	float sss_y[62][2];
	float sss_zr[62];
	float sss_zi[62];
	float pbch_yr[5][72];
	float pbch_yi[5][72];
	float pbch_h[8][72];
	float pbch_acc[120];
	int pbch_ks[72];
	int pbch_wmap[120];
	int16_t vit_soft[120];
	int32_t vit_pm[2][64];
	float *fast_work;   /* optional internal-SRAM 2048-float FFT scratch (NULL => use work) */
	float *fast_xc;     /* optional internal-SRAM 2048-float FFT scratch (NULL => use xc) */
	float last_best_pss;
	bool refs_ready;
	int g_dir;
} noradar_lte_ws_t;

/* Single 40 MS/s coherent pulse record stored in PSRAM (28.16 KiB/pulse -> 3.52 MiB for 128). */
typedef struct {
	uint32_t s0[NORADAR_S0_LEN];   /* l=0 useful symbol */
	uint32_t s4[NORADAR_S4_LEN];   /* l=4 useful symbol */
	int32_t timing_err_cyc;        /* t0_actual - at_expected (240 MHz cycles) */
} noradar_pulse_t;

typedef struct {
	uint32_t s1[NORADAR_S1_LEN];   /* l=1 useful symbol for MIMO ports 2 & 3 */
} noradar_mimo_aux_t;

typedef struct {
	float range_m;
	float doppler_hz;
	float snr_db;
	uint8_t r_bin;
	uint8_t d_bin;
} noradar_rd_peak_t;

typedef struct {
	bool ok;
	uint16_t pulses;
	uint16_t nprb;
	uint16_t ports;
	float prf_hz;
	float cpi_ms;
	float range_res_m;
	float doppler_res_hz;
	float direct_snr_db;
	float coherence_db;
	float clutter_supp_db;
	float residual_cfo_hz;
	float tau_rms_ns;
	float mimo_db[4];
	float pdp_p0_db[NORADAR_PDP_TAPS];
	float pdp_p1_db[NORADAR_PDP_TAPS];
	uint8_t pdp_hex[NORADAR_PDP_TAPS];
	uint8_t rd_crop[NORADAR_RD_CROP_R * NORADAR_RD_CROP_D];
	float rd_min_db;
	float rd_max_db;
	noradar_rd_peak_t peaks[NORADAR_MAX_PEAKS];
	uint8_t n_peaks;
} noradar_result_t;

/* Scratch workspace for noradar_process_cpi (~130 KiB, caller-supplied in PSRAM or RAM). */
typedef struct {
	float h0[NORADAR_RD_MAX_PULSES][2 * NORADAR_MAX_CRS];
	float h1[NORADAR_RD_MAX_PULSES][2 * NORADAR_MAX_CRS];
	float h_buf[2 * NORADAR_IFFT_N];
	float d_buf[2 * NORADAR_RD_MAX_PULSES];
	float h_ref[2 * NORADAR_MAX_CRS];
	float h_acc_p0[2 * NORADAR_PDP_TAPS];
	float h_acc_p1[2 * NORADAR_PDP_TAPS];
	float inc_p0[NORADAR_PDP_TAPS];
	float inc_p1[NORADAR_PDP_TAPS];
	float tap_p0[NORADAR_RD_MAX_PULSES][2 * NORADAR_RD_RANGE_BINS];
	float rd_pow[NORADAR_RD_RANGE_BINS * NORADAR_RD_MAX_PULSES];
	float gold[2 * (110 + NORADAR_MAX_CRS)];
	float ref_p0[2 * NORADAR_MAX_CRS];
	float ref_p1[2 * NORADAR_MAX_CRS];
	int kpos_p0[NORADAR_MAX_CRS];
	int kpos_p1[NORADAR_MAX_CRS];
	float hann_d[NORADAR_RD_MAX_PULSES];
	float rd_tmp[NORADAR_RD_CROP_R * NORADAR_RD_CROP_D];
} noradar_pbr_ws_t;

/* Common primitives (prefixed noradar_ to avoid collisions). */
void noradar_fft_radix2(float *buf, int n, int dir);
void noradar_gold_init(uint32_t c_init, uint32_t *x1_out, uint32_t *x2_out);
uint8_t noradar_gold_bit(uint32_t *x1, uint32_t *x2);
void noradar_gold_gen_f(uint32_t c_init, float amp, float *out, int n);

/* Universal FDD+TDD LTE cell search & 1/2/4-port MIB decoder. */
void noradar_lte_init(noradar_lte_ws_t *ws);
int noradar_mix_decim(const uint32_t *words, int n, int d, int phase, float mix_hz,
		      float *out, int max_out);
void noradar_pss_search(noradar_lte_ws_t *ws, const float *x, int n, int shifts,
			noradar_pss_hit_t *hit);
void noradar_pss_refine(noradar_lte_ws_t *ws, const float *x, int n,
			noradar_pss_cand_t *c);
float noradar_pss_peak(noradar_lte_ws_t *ws, const float *x, int n,
		       int nid2, float cfo_hz);
void noradar_sss_detect(noradar_lte_ws_t *ws, const float *x, int n,
			const noradar_pss_cand_t *pss, noradar_sss_hit_t *hit);
int noradar_identify_16m(noradar_lte_ws_t *ws, const uint32_t *words, int n,
			 float mix_hz, int shifts, noradar_cell_t *out, int max_out);
/* Decode PBCH/MIB from a 16 MS/s burst where slot 1 sym 0 useful start is at pbch_u0_raw.
 * Returns 1 if CRC16 passed (MIB valid), 0 otherwise. */
int noradar_decode_mib_16m(noradar_lte_ws_t *ws, const uint32_t *words, int n,
			   int pbch_u0_raw, int pci, float cfo_init_hz,
			   noradar_cell_t *cell);

/* Raw sample offset (16 MS/s) from PSS useful start to PBCH slot 1 sym 0 useful start (same or next frame).
 * Returns offset in 240 MHz cycles (always >= 0 and < 10 ms). */
uint64_t noradar_pss_to_pbch_cyc(noradar_layout_t layout, int sf);
/* Raw offset in 240 MHz cycles from PBCH slot 1 sym 0 useful start to subframe 0 slot 0 sym 0 useful start
 * (shifted +10 ms forward so it is always positive). */
#define NORADAR_PBCH_TO_NEXT_SF0_CYC 2280000ULL  /* (10000 - 500) us * 240 */
#define NORADAR_SLOT_TO_SF0_CYC      120000ULL   /* 500 us * 240 */
#define NORADAR_PRI_5MS_CYC          1200000ULL  /* 5000 us * 240 */
#define NORADAR_FRAME_10MS_CYC       2400000ULL  /* 10000 us * 240 */

/* Wideband 40 MS/s Passive Bistatic Range-Doppler Radar & 4-Port MIMO Multipath Tomograph. */
int noradar_refine_cp_40m(const uint32_t *words, int n, int nominal_u0, int radius);
void noradar_autodetect_crs_bw_ports(const uint32_t *s0, int s0_len,
				     const uint32_t *s1, int s1_len,
				     float u0_s0, float u0_s1, int pci,
				     float cfo_hz, noradar_pbr_ws_t *ws,
				     int *nprb_out, int *ports_out);
bool noradar_process_cpi(const noradar_pulse_t *pulses, uint16_t n_pulses,
			 const noradar_mimo_aux_t *mimo_aux, uint16_t n_mimo,
			 int pci, int nprb, int ports, float prf_hz,
			 float cfo_hz, noradar_pbr_ws_t *ws,
			 noradar_result_t *res);

#ifndef NORADAR_RX_ONLY
/* Host testbench helpers (excluded on embedded RX-only builds). */
void noradar_test_pbch_crs_6prb(int lp, int port, int pci,
				float ref_r[12], float ref_i[12], int kpos[12]);
void noradar_synth_lte_pss_sss_mib(uint32_t *words, int n, int sf0_u0_raw, int pci,
				   noradar_layout_t layout, int sf_half, int nprb,
				   int ports, int sfn, float cfo_hz, float amp,
				   float noise_sigma, uint32_t *seed);
void noradar_synth_radar_cpi(noradar_pulse_t *pulses, uint16_t n_pulses,
			     noradar_mimo_aux_t *mimo_aux, uint16_t n_mimo,
			     int pci, int nprb, int ports, float prf_hz,
			     const float *path_m, const float *path_amp, int n_paths,
			     float tgt_range_m, float tgt_doppler_hz, float tgt_amp,
			     float noise_sigma, bool random_lo_phase, uint32_t *seed);
#endif

/* ---- NoRadar v1.2.0 / NoAperture: 80 MS/s Dual-Carrier Interferometer & 1D CLEAN ---- */
#define NORADAR_FS_80M          80000000.0f
#define NORADAR_LEAD_80M        2000U   /* 25 us @ 80 MS/s */
#define NORADAR_SYM_U_80M       5333U   /* 2048 * 80 / 30.72 = 5333.33 */
#define NORADAR_AP_S0_LEN       7680U   /* 96 us @ 80 MS/s (covers 25 us lead + 66.67 us sym 0) */
#define NORADAR_AP_MAX_PULSES   64U
#define NORADAR_AP_IFFT_N       4096    /* 4096 * 15 kHz = 61.44 MHz -> exact LTE grid, dR = 4.8794 m/tap */
#define NORADAR_AP_TAPS         48      /* 0..229.3 m near-field super-resolution window */
#define NORADAR_CLEAN_MAX_ITERS 80

typedef struct {
	uint32_t s0[NORADAR_AP_S0_LEN];
	int32_t timing_err_cyc;
} noradar_ap_pulse_t;

typedef struct {
	float range_m;
	float rel_db;
} noradar_ap_peak_t;

typedef struct {
	bool ok;
	bool dual_lock;
	bool xcoh_valid;
	uint16_t pulses;
	uint16_t nprb1;
	uint16_t nprb2;
	int32_t sep_khz;
	float range_res_m;
	float snr1_db;
	float snr2_db;
	float coh1_db;
	float coh2_db;
	float xcoh_db;
	float sync_dt_ns;
	float cfo1_hz;
	float cfo2_hz;
	float delta_ppb;
	float fwhm_single_m;
	float fwhm_clean_m;
	float dirty_db[NORADAR_AP_TAPS];
	float clean_db[NORADAR_AP_TAPS];
	uint8_t dirty_hex[NORADAR_AP_TAPS];
	uint8_t clean_hex[NORADAR_AP_TAPS];
	uint8_t n_peaks;
	noradar_ap_peak_t peaks[4];
} noradar_ap_result_t;

typedef struct {
	float h1[NORADAR_AP_MAX_PULSES][2 * NORADAR_MAX_CRS];
	float h2[NORADAR_AP_MAX_PULSES][2 * NORADAR_MAX_CRS];
	float h1_avg[2 * NORADAR_MAX_CRS];
	float h1_joint[2 * NORADAR_MAX_CRS];
	float h2_avg[2 * NORADAR_MAX_CRS];
	float gold[2 * (110 + NORADAR_MAX_CRS)];
	float ref[2 * NORADAR_MAX_CRS];
	int kpos[NORADAR_MAX_CRS];
	float grid[2 * NORADAR_AP_IFFT_N];
	float psf[2 * NORADAR_AP_IFFT_N];
	float dirty[2 * NORADAR_AP_TAPS];
	float resid[2 * NORADAR_AP_TAPS];
	float cc[2 * NORADAR_AP_TAPS];
	float single_p[NORADAR_AP_TAPS];
	float clean_p[NORADAR_AP_TAPS];
} noradar_ap_ws_t;

bool noradar_process_dual80_cpi(const noradar_ap_pulse_t *pulses, uint16_t n_pulses,
				int pci1, int nprb1, float if1_hz,
				int pci2, int nprb2, float if2_hz,
				float cfo_init_hz, float prf_hz,
				noradar_ap_ws_t *ws, noradar_ap_result_t *res);

#ifndef NORADAR_RX_ONLY
void noradar_synth_dual80_cpi(noradar_ap_pulse_t *pulses, uint16_t n_pulses,
			      int pci, int nprb1, float if1_hz,
			      int nprb2, float if2_hz, float prf_hz,
			      const float *path_m, const float *path_amp, int n_paths,
			      float sync_dt_ns, float noise_sigma,
			      bool random_lo_phase, uint32_t *seed);
#endif

#ifdef __cplusplus
}
#endif

#endif /* NORADAR_H_ */
