/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Unified receive-only SDR runner for Piranesi-SDR-Suite v5.0.0:
 * NoRadar v1.1 (40 MS/s passive cellular bistatic radar + 2-phase MTI + 4-port MIMO),
 * NoChronos (exhaustive 5-MHz FDD+TDD LTE census + NVS atomic clock persistence),
 * No802154 (simultaneous 6-ch 40 MS/s / 3-ch 16 MS/s IEEE 802.15.4 DSSS),
 * 3-GSCN crystal-disciplined 5G NR SSB/MIB+SIB1, NoLoRa-2.4, NoDroneID,
 * NoShockBurst, NoSBand (CCSDS), NoDSN (DC-notched v1.1), and 810 MHz spectrum survey. */
#ifndef SDR_RUNNER_H_
#define SDR_RUNNER_H_

#include <stdbool.h>
#include <stdint.h>

#include "no802154.h"
#include "noble.h"
#include "nobtclassic.h"
#include "nodect.h"
#include "nogsm.h"
#include "nonbiot.h"
#include "nopresence.h"
#include "noradar.h"
#include "nootdoa.h"
#include "noumts.h"
#include "nowifi6.h"

#define SDR_SPEC_MAX_PTS    210U
#define SDR_SPEC_MAX_PEAKS  6U
#define SDR_LTE_MAX_CELLS   10U
#define SDR_ZIG_MAX_PKTS    8U
#define SDR_BLE_SD_MAX_PKTS 64U
#define SDR_BLE_SD_MAX_HOPS 16U
#define SDR_DECT_MAX_FRAMES 24U
#define SDR_BTCL_MAX_PKTS   24U
#define SDR_BTCL_MAX_HOPS   8U
#define SDR_GSM_MAX_CH      300U
#define SDR_GSM_MAX_PEAKS   12U
#define SDR_GSM_MAX_CELLS   12U
#define SDR_NBIOT_MAX_WINS  6U
#define SDR_NBIOT_MAX_BINS  300U
#define SDR_NBIOT_MAX_CANDS  8U
#define SDR_NBIOT_MAX_CELLS  6U
#define SDR_WIFI6_MAX_FRAMES 24U
#define SDR_UMTS_MAX_BINS    300U
#define SDR_UMTS_MAX_CELLS   8U
#define SDR_OTDOA_MAX_CELLS  16U
#define SDR_OTDOA_MAX_XBAND  6U

typedef struct {
	uint32_t rf_a_khz;
	uint32_t rf_b_khz;
	uint16_t pci_a;
	uint16_t pci_b;
	uint8_t tdd_a;
	uint8_t tdd_b;
	uint8_t n_trials;
	float rstd_ns;
	float rstd_std_ns;
	float range_diff_m;
	float best_closure_ns;
	float mean_closure_ns;
	float bracket_ms;
} nootdoa_xband_pair_t;

typedef struct {
	uint16_t band_id;
	int16_t gain;
	int32_t xtal_ppb;
	uint16_t caps_16m;
	uint16_t scans;
	uint16_t ctrl_scans;
	uint16_t ctrl_false_cells;
	uint32_t sic_unmasked;
	uint32_t prs_hits;
	float max_pss_rho;
	float max_crs_snr_db;
	float ctrl_max_rho;
	uint8_t n_cells;
	uint8_t n_xband;
	nootdoa_cell_t cells[SDR_OTDOA_MAX_CELLS];
	nootdoa_xband_pair_t xband[SDR_OTDOA_MAX_XBAND];
} nootdoa_run_result_t;

typedef struct {
	uint16_t band_id;
	int16_t gain;
	uint16_t caps_16m;
	uint16_t scans;
	uint32_t psch_hits;
	uint32_t ssch_hits;
	uint32_t cpich_locks;
	uint32_t bch_tries;
	uint32_t bch_ok;
	float max_psch_db;
	uint32_t f0_khz;
	uint16_t step_khz;
	uint16_t n_bins;
	int16_t ch_db10[SDR_UMTS_MAX_BINS];
	uint8_t n_cells;
	noumts_cell_t cells[SDR_UMTS_MAX_CELLS];
} noumts_run_result_t;

typedef struct {
	int16_t gain;
	uint8_t req_ch;
	uint16_t c80;
	uint16_t c40;
	uint16_t span80_ok;
	uint32_t stf_hits;
	uint32_t lsig_ok;
	uint32_t legacy_ok;
	uint32_t ht_ok;
	uint32_t he_ok;
	uint32_t he_su;
	uint32_t he_ersu;
	uint32_t he_mu;
	uint32_t he_tb;
	uint32_t he_ltf_ok;
	int16_t tri_db10[3];
	uint16_t ch_cnt[3];
	uint16_t ch_he[3];
	uint16_t mcs_hist[12];
	uint16_t bss_color_cnt[64];
	uint8_t n_frames;
	nowifi6_frame_t frames[SDR_WIFI6_MAX_FRAMES];
} nowifi6_run_result_t;

typedef struct {
	uint32_t f_khz;
	float rho_auto;
	float rho_zc;
	float snr_db;
	float cfo_hz;
} nonbiot_cand_t;

typedef struct {
	uint32_t f_khz;
	uint8_t npss_locked;
	uint8_t nsss_found;
	uint8_t mib_ok;
	uint8_t ports;
	uint8_t rel14;
	uint8_t nf_mod8;
	uint16_t ncell_id;
	uint16_t sfn;
	uint8_t hyper_sfn;
	uint8_t sched_sib1;
	uint8_t sys_info_tag;
	uint8_t ab_enabled;
	uint8_t op_mode;
	uint8_t op_param;
	float rho_nsss;
	float snr_db;
	float cfo_hz;
} nonbiot_cell_t;

typedef struct {
	uint16_t band_id;
	int16_t gain;
	uint8_t n_wins;
	uint16_t n_bins;
	uint16_t caps_16m;
	uint16_t nb_caps;
	uint32_t npss_hits;
	uint32_t nsss_hits;
	uint32_t mib_ok;
	float max_rho_a;
	float max_rho_z;
	float nb_max_ra;
	float nb_max_mf;
	uint32_t win_lo_khz[SDR_NBIOT_MAX_WINS];
	int16_t ch_db10[SDR_NBIOT_MAX_BINS];
	uint8_t n_cands;
	nonbiot_cand_t cands[SDR_NBIOT_MAX_CANDS];
	uint8_t n_cells;
	nonbiot_cell_t cells[SDR_NBIOT_MAX_CELLS];
} nonbiot_run_result_t;

typedef struct {
	uint16_t arfcn;
	int16_t db10;
	int16_t prom10;
	float best_rho;
	float best_hz;
} nogsm_peak_t;

typedef struct {
	uint16_t arfcn;
	uint8_t bsic;
	uint8_t ncc;
	uint8_t bcc;
	uint8_t crc_ok;
	uint8_t sync_found;
	uint8_t from_fcch;
	uint32_t fn;
	float cfo_hz;
	float snr_db;
	float rho;
	float cir_db[5];
} nogsm_cell_t;

typedef struct {
	uint8_t band_dcs;
	int16_t gain;
	uint16_t n_ch;
	uint16_t caps_16m;
	uint16_t sch_caps;
	uint32_t fcch_hits;
	uint32_t sch_sync;
	uint32_t sch_ok;
	int16_t ch_db10[SDR_GSM_MAX_CH];
	uint8_t ch_fcch[SDR_GSM_MAX_CH];
	uint8_t n_peaks;
	nogsm_peak_t peaks[SDR_GSM_MAX_PEAKS];
	uint8_t n_cells;
	nogsm_cell_t cells[SDR_GSM_MAX_CELLS];
} nogsm_run_result_t;

typedef struct {
	int16_t gain;
	uint16_t caps_80m;
	uint16_t caps_40m;
	uint16_t span80_ok;
	uint32_t ac_hits;
	uint32_t giac_hits;
	uint32_t liac_hits;
	uint32_t br_hits;
	uint32_t edr_hits;
	uint32_t id_hits;
	uint32_t odd_bursts;
	uint32_t even_bursts;
	float ch_db[NOBTCL_NUM_CH];
	uint16_t ch_bursts[NOBTCL_NUM_CH];
	uint16_t ch_ac[NOBTCL_NUM_CH];
	uint8_t n_pkts;
	nobtcl_pkt_t pkts[SDR_BTCL_MAX_PKTS];
	uint8_t n_hops;
	nobtcl_hop_pair_t hops[SDR_BTCL_MAX_HOPS];
} nobtcl_run_result_t;

typedef struct {
	uint16_t rfpi_hash16;
	uint8_t ari_class;
	uint8_t ch;
	uint16_t frames;
	float snr_db;
	float cfo_hz;
	float dev_khz;
} nodect_cluster_t;

typedef struct {
	uint8_t band_eu;
	int16_t gain;
	uint16_t caps_16m;
	uint16_t caps_40m;
	uint16_t lock_caps;
	uint32_t sync_hits;
	uint32_t crc_ok;
	uint32_t rfp_crc;
	uint32_t pp_crc;
	float ch_db[NODECT_MAX_CH];
	float ch_pk_db[NODECT_MAX_CH];
	uint16_t ch_bursts[NODECT_MAX_CH];
	uint16_t ch_sync[NODECT_MAX_CH];
	uint16_t ch_crc[NODECT_MAX_CH];
	uint32_t ta_counts[8];
	float frame_jitter_us;
	uint8_t qt_valid;
	uint8_t qt_sn;
	uint8_t qt_cn;
	uint8_t qt_pscn;
	uint16_t qt_carriers;
	uint8_t n_clusters;
	nodect_cluster_t clusters[NODECT_MAX_CLUSTERS];
	uint8_t n_frames;
	nodect_frame_t frames[SDR_DECT_MAX_FRAMES];
} nodect_run_result_t;

typedef struct {
	uint8_t ch;
	uint8_t len;
	uint8_t ft;
	uint8_t proto;
	float snr_db;
	int16_t cfo_khz;
} sdr_zig_pkt_t;

typedef struct {
	int32_t khz;
	int16_t pci;
	uint8_t tdd;
	uint8_t nprb;
	uint8_t ports;
	int16_t sfn;
	float snr_db;
	int32_t ppb;
} sdr_lte_entry_t;

typedef struct {
	bool ok;
	bool usb;
	uint32_t seq;
	uint8_t mode;
	uint16_t band;
	uint32_t elapsed_ms;
	uint32_t l24_caps;
	uint32_t l24_pkts;
	uint32_t l24_chirps;
	uint32_t nr_pts;
	uint32_t nr_cells;
	uint16_t nr_mib;
	uint16_t nr_sib1;
	int16_t best_pci;
	int16_t best_sfn;
	int16_t best_kssb;
	int32_t best_khz;
	float best_pss;
	float best_snr;
	float best_cfo;
	int16_t sib1_mcc;
	int16_t sib1_mnc;
	uint8_t sib1_mnc_d;
	uint32_t sib1_tac;
	uint64_t sib1_cid;
	int32_t xtal_ppb;
	uint32_t did_caps;
	uint32_t did_hits;
	uint32_t sb_caps;
	uint32_t sb_hits;
	uint32_t sband_caps;
	uint32_t sband_hits;
	uint32_t dsn_caps;
	uint32_t dsn_hits;
	uint32_t dsn_peak_mhz;
	float dsn_peak_snr;
	/* Spectrum survey */
	uint16_t spec_f0;
	uint16_t spec_step;
	uint16_t spec_n;
	uint16_t spec_locked;
	int16_t spec_gain;
	float spec_min_db;
	float spec_max_db;
	uint16_t spec_pk_mhz[SDR_SPEC_MAX_PEAKS];
	float spec_pk_db[SDR_SPEC_MAX_PEAKS];
	float spec_pk_snr[SDR_SPEC_MAX_PEAKS];
	uint8_t spec_pk_n;
	uint8_t spec_q[SDR_SPEC_MAX_PTS];
	/* NoChronos LTE census & GPS-disciplined clock metrology */
	uint8_t chronos_active;
	uint8_t lte_n;
	uint16_t lte_pts;
	int32_t chronos_mean_ppb;
	float chronos_std_ppb;
	float chronos_drift_ppb_s;
	float lte_best_pss;
	float lte_best_sss;
	int32_t lte_best_khz;
	int16_t lte_best_pci;
	uint16_t lte_sss_hits;
	uint16_t lte_v40_hits;
	uint16_t lte_mib_tries;
	int16_t lte_gain;
	float lte_rms;
	sdr_lte_entry_t lte_cells[SDR_LTE_MAX_CELLS];
	/* NoRadar 40 MS/s passive bistatic Range-Doppler radar & MIMO tomography */
	uint8_t radar_active;
	int32_t radar_khz;
	int16_t radar_pci;
	uint8_t radar_tdd;
	int32_t radar_ppb;
	int16_t radar_gain;
	noradar_result_t radar;
	/* No802154 simultaneous 6-ch 40 MS/s / 3-ch 16 MS/s IEEE 802.15.4 DSSS */
	uint8_t zig_active;
	uint16_t zig_c40;
	uint16_t zig_c16;
	uint32_t zig_sfd;
	uint32_t zig_crc;
	int16_t zig_gain;
	int16_t zig_ch_db[NO802154_NUM_CH];
	uint16_t zig_ch_sfd[NO802154_NUM_CH];
	uint16_t zig_ch_crc[NO802154_NUM_CH];
	uint8_t zig_pkt_n;
	sdr_zig_pkt_t zig_pkts[SDR_ZIG_MAX_PKTS];
	/* NoBLE simultaneous 34-ch 80 MS/s / 18-ch 40 MS/s wideband BLE SDR */
	uint8_t ble_active;
	uint16_t ble_c80;
	uint16_t ble_c40;
	uint16_t ble_span80_ok;
	uint32_t ble_crc1m;
	uint32_t ble_crc2m;
	uint32_t ble_dhop;
	uint32_t ble_adv;
	uint32_t ble_aux;
	int16_t ble_gain;
	int8_t ble_ch_db[NOBLE_NUM_CH];
	uint16_t ble_ch_hits[NOBLE_NUM_CH];
	uint8_t ble_pkt_n;
	noble_pkt_t ble_pkts[SDR_BLE_SD_MAX_PKTS];
	uint8_t ble_hop_n;
	noble_hop_pair_t ble_hops[SDR_BLE_SD_MAX_HOPS];
	/* NoAperture 80 MS/s dual-carrier interferometer & 1D CLEAN super-resolution */
	uint8_t ap_active;
	uint16_t ap_span80_ok;
	uint16_t ap_span80_try;
	int32_t ap_f1_khz;
	int32_t ap_f2_khz;
	int16_t ap_pci1;
	int16_t ap_pci2;
	int32_t ap_ppb;
	int16_t ap_gain;
	noradar_ap_result_t ap;
	/* NoPresence raw-IQ 40/80 MS/s passive Wi-Fi presence & micro-Doppler */
	uint8_t pres_active;
	nopres_result_t pres;
	/* NoDECT simultaneous 5-ch US DECT 6.0 / 10-ch EU DECT GFSK/TDMA */
	uint8_t dect_active;
	nodect_run_result_t dect;
	/* NoBTClassic simultaneous 69-ch 80 MS/s / 35-ch 40 MS/s BR/EDR FHSS */
	uint8_t btcl_active;
	nobtcl_run_result_t btcl;
	/* NoGSM simultaneous 75-ARFCN 16 MS/s PCS-1900 / DCS-1800 FCCH + SCH */
	uint8_t gsm_active;
	nogsm_run_result_t gsm;
	/* NoNBIoT simultaneous 60-ch 16 MS/s NB-IoT NPSS + NSSS + NRS + NPBCH */
	uint8_t nbiot_active;
	nonbiot_run_result_t nbiot;
	/* NoWiFi6 simultaneous tri-ch 80 MS/s / 40 MS/s 802.11ax/n/g decoder */
	uint8_t wifi6_active;
	nowifi6_run_result_t wifi6;
	/* NoUMTS 16 MS/s 3G WCDMA/UMTS (3.84 Mcps) cell search + BCH receiver */
	uint8_t umts_active;
	noumts_run_result_t umts;
	/* NoOTDOA 16 MS/s LTE OTDOA/RSTD positioning & 4-pass co-channel SIC */
	uint8_t otdoa_active;
	nootdoa_run_result_t otdoa;
	/* microSD lossless persistence metadata */
	uint8_t sd_saved;
	uint32_t sd_bytes;
	char sd_file[48];
	char reason[24];
} sdr_run_result_t;

const char *sdr_mode_name(uint8_t mode);
bool sdr_radio_ensure_init(void);
void sdr_set_saved_xtal_ppb(int32_t ppb);
void sdr_run_selftest(sdr_run_result_t *res);
void sdr_run_no802154(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_noble(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_nopresence(uint16_t band_or_ch, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_nodect(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_nobtcl(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_nogsm(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_nonbiot(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_nowifi6(uint16_t ch, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_noumts(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_nootdoa(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_noaperture(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_lora24(uint8_t mode, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_lora24_dwell(uint32_t mhz, int32_t if_khz, int bw_khz, int sf, int secs,
			  sdr_run_result_t *res);
void sdr_run_nr_scan(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_droneid(int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_shockburst(int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_sband(int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_dsn(int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_spectrum(uint32_t f_start_mhz, uint32_t f_end_mhz, uint32_t step_mhz,
		      int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_lte_chronos(int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_noradar(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
int sdr_capture_raw_words(uint32_t mhz, uint32_t rate_msps, uint32_t *dst, size_t max_words);
void sdr_format_result_json(const sdr_run_result_t *res, char *buf, int buf_len);

#endif /* SDR_RUNNER_H_ */
