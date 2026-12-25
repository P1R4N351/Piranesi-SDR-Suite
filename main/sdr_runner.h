/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Unified receive-only LoRa 2.4 GHz + 5G NR SSB/MIB runner for Piranesi-SDR-Suite. */
#ifndef SDR_RUNNER_H_
#define SDR_RUNNER_H_

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	bool ok;
	bool usb;
	uint32_t seq;
	uint8_t mode;
	uint32_t elapsed_ms;
	uint32_t l24_caps;
	uint32_t l24_pkts;
	uint32_t l24_chirps;
	uint32_t nr_pts;
	uint32_t nr_cells;
	char reason[24];
} sdr_run_result_t;

const char *sdr_mode_name(uint8_t mode);
bool sdr_radio_ensure_init(void);
void sdr_run_selftest(sdr_run_result_t *res);
void sdr_run_lora24(uint8_t mode, int64_t deadline_us, sdr_run_result_t *res);
void sdr_run_lora24_dwell(uint32_t mhz, int32_t if_khz, int bw_khz, int sf, int secs,
			  sdr_run_result_t *res);
void sdr_run_nr_scan(uint16_t band, int64_t deadline_us, sdr_run_result_t *res);
void sdr_format_result_json(const sdr_run_result_t *res, char *buf, int buf_len);

#endif /* SDR_RUNNER_H_ */
