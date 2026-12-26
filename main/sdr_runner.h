/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Unified receive-only SDR runner for Piranesi-SDR-Suite v3.0.0:
 * LoRa 2.4 GHz, 5G NR SSB/MIB+SIB1 (exact-kHz, cycle-locked 20 ms), DJI DroneID,
 * nRF24/Unifying/ANT+, CCSDS S-Band, NASA DSN (DC-notched), and 810 MHz spectrum survey. */
#ifndef SDR_RUNNER_H_
#define SDR_RUNNER_H_

#include <stdbool.h>
#include <stdint.h>

#define SDR_SPEC_MAX_PTS   210U
#define SDR_SPEC_MAX_PEAKS 6U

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
void sdr_format_result_json(const sdr_run_result_t *res, char *buf, int buf_len);

#endif /* SDR_RUNNER_H_ */
