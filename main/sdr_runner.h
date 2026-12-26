/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Unified receive-only SDR runner for Piranesi-SDR-Suite v4.0.0:
 * NoRadar (40 MS/s passive cellular bistatic Range-Doppler radar + 4-port MIMO tomography),
 * NoChronos (multi-tower GPS-disciplined atomic clock metrology + universal FDD/TDD LTE MIB),
 * crystal-disciplined 3-GSCN grouped 5G NR SSB/MIB+SIB1, NoLoRa-2.4, NoDroneID,
 * NoShockBurst, NoSBand (CCSDS), NoDSN (DC-notched v1.1), and 810 MHz spectrum survey. */
#ifndef SDR_RUNNER_H_
#define SDR_RUNNER_H_

#include <stdbool.h>
#include <stdint.h>

#include "noradar.h"

#define SDR_SPEC_MAX_PTS    210U
#define SDR_SPEC_MAX_PEAKS  6U
#define SDR_LTE_MAX_CELLS   10U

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
	char reason[24];
} sdr_run_result_t;

const char *sdr_mode_name(uint8_t mode);
bool sdr_radio_ensure_init(void);
void sdr_run_selftest(sdr_run_result_t *res);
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
void sdr_format_result_json(const sdr_run_result_t *res, char *buf, int buf_len);

#endif /* SDR_RUNNER_H_ */
