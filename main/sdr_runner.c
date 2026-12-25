/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Receive-only runner for NoLoRa-2.4 (3-bank gapless) and 5G NR SSB/MIB (1-bank). */
#include "sdr_runner.h"
#include "sdr_swap_nvs.h"

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_sdr/esp_sdr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lora24_phy.h"
#include "lora24_tables.h"
#include "nr_ssb.h"

#define SR_L24_CENTERS 10
#define SR_L24_IFS 8
#define SR_NR_BURST_N 16380U
#define SR_NR_PSS_MIN 0.12f

static const uint32_t g_l24_mhz[SR_L24_CENTERS] = {
	2404u, 2412u, 2420u, 2428u, 2436u,
	2444u, 2452u, 2460u, 2468u, 2476u,
};

static const int32_t g_l24_if_khz[SR_L24_IFS] = {
	-3600, -2600, -1600, -600, 400, 1400, 2400, 3400,
};

static float *g_l24_arena;

const char *sdr_mode_name(uint8_t mode)
{
	switch (mode) {
	case SDR_MODE_SELFTEST: return "selftest";
	case SDR_MODE_LORA24_ELRS: return "lora24_elrs";
	case SDR_MODE_LORA24_LORA: return "lora24_lora";
	case SDR_MODE_LORA24_ALL: return "lora24_all";
	case SDR_MODE_NR_SCAN: return "nr_scan";
	case SDR_MODE_ALL: return "all";
	case SDR_MODE_USB: return "usb";
	case SDR_MODE_FAULT_ABORT: return "fault_abort";
	default: return "unknown";
	}
}

bool sdr_radio_ensure_init(void)
{
	if (esp_sdr_ready) return true;
	const int rc = esp_sdr_init();
	if (rc != 0) {
		printf("[SDR] esp_sdr_init failed: %d\n", rc);
		return false;
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	return true;
}

static void *alloc_prefer_psram(size_t bytes)
{
	void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (p) return p;
	return heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static bool ensure_l24_arena(void)
{
	if (g_l24_arena) return true;
	g_l24_arena = (float *)alloc_prefer_psram((size_t)LORA24_ARENA_FLOATS * sizeof(float));
	return g_l24_arena != NULL;
}

static bool wrap_span(const struct esp_sdr_rx_span *span, lora24_iq_view_t *view)
{
	if (!span || !view || span->segs == 0u || span->segs > LORA24_MAX_SEGS) return false;
	memset(view, 0, sizeof(*view));
	for (unsigned int i = 0; i < span->segs; i++) {
		view->words[i] = span->seg[i].words;
		view->counts[i] = span->seg[i].count;
	}
	view->n_segs = span->segs;
	view->total = span->count;
	view->fs_hz = (float)LORA24_RAW_HZ;
	return true;
}

static void print_l24_pkt(uint32_t lo_mhz, int32_t if_khz, int bw_hz, const lora24_rx_pkt_t *rx)
{
	printf("[LORA24] PKT f=%.1f MHz bw=%d sf=%d cr=4/%d sw=0x%02x cfo=%+.0f snr=%.1f crc=%s len=%d\n",
	       (float)lo_mhz + (float)if_khz * 0.001f, bw_hz, rx->sf, rx->cr + 4,
	       rx->sync_word, rx->cfo_hz, rx->snr_db, rx->crc_valid ? "OK" : "BAD", rx->payload_len);
}

static void probe_l24_cfg(const lora24_iq_view_t *view, uint32_t lo_mhz, int32_t if_khz,
			  const lora24_cfg_t *cfg, sdr_run_result_t *res)
{
	lora24_rx_pkt_t rx;
	if (lora24_rx_decode(view, cfg, g_l24_arena, LORA24_ARENA_FLOATS, &rx) == 0 && rx.ok) {
		res->l24_pkts++;
		print_l24_pkt(lo_mhz, if_khz, (int)cfg->bw, &rx);
	}
}

static void probe_l24_channel(const lora24_iq_view_t *view, uint8_t mode,
			      uint32_t lo_mhz, int32_t if_khz, sdr_run_result_t *res)
{
	const float if_hz = (float)if_khz * 1000.0f;
	if (mode == SDR_MODE_LORA24_ELRS || mode == SDR_MODE_LORA24_ALL || mode == SDR_MODE_ALL) {
		lora24_cfg_t elrs = {
			.bw = LORA24_BW_812, .sf = 5, .cr = LORA24_CR_4_5,
			.implicit_header = true, .impl_len = 8, .impl_has_crc = false,
			.sync_word = 0x12, .if_hz = if_hz,
		};
		probe_l24_cfg(view, lo_mhz, if_khz, &elrs, res);
		elrs.sf = 6;
		probe_l24_cfg(view, lo_mhz, if_khz, &elrs, res);
	}
	if (mode == SDR_MODE_LORA24_LORA || mode == SDR_MODE_LORA24_ALL || mode == SDR_MODE_ALL) {
		lora24_cfg_t l1625 = {
			.bw = LORA24_BW_1625, .sf = 5, .cr = LORA24_CR_4_5,
			.sync_word = 0x00, .if_hz = if_hz,
		};
		probe_l24_cfg(view, lo_mhz, if_khz, &l1625, res);
		l1625.sf = 6;
		probe_l24_cfg(view, lo_mhz, if_khz, &l1625, res);
	}
}

void sdr_run_selftest(sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "radio_init_fail", sizeof(res->reason) - 1);
		return;
	}
	(void)esp_sdr_set_freq(2412u);
	struct esp_sdr_rx_burst burst;
	if (esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, 1024u, &burst, 0, 0, NULL) != 0) {
		strncpy(res->reason, "capture_fail", sizeof(res->reason) - 1);
		return;
	}
	double si = 0.0, sq = 0.0, s2 = 0.0;
	for (size_t i = 0; i < burst.count; i++) {
		const float ii = (float)esp_sdr_rx_i(burst.words[i]);
		const float qq = (float)esp_sdr_rx_q(burst.words[i]);
		si += ii;
		sq += qq;
		s2 += ii * ii + qq * qq;
	}
	const double n = (double)burst.count;
	const double var = (s2 / n) - ((si / n) * (si / n) + (sq / n) * (sq / n));
	printf("[SELFTEST] samples=%u var=%.2f\n", (unsigned)burst.count, var);
	res->l24_caps = 1u;
	res->ok = (var > 0.01);
	strncpy(res->reason, res->ok ? "done" : "zero_var", sizeof(res->reason) - 1);
}

void sdr_run_lora24(uint8_t mode, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init() || !ensure_l24_arena()) {
		strncpy(res->reason, "l24_init_fail", sizeof(res->reason) - 1);
		return;
	}
	printf("[LORA24] sweep mode=%s (3-bank 46080 samples)\n", sdr_mode_name(mode));
	for (int c = 0; c < SR_L24_CENTERS; c++) {
		if (deadline_us > 0 && esp_timer_get_time() >= deadline_us) break;
		const uint32_t mhz = g_l24_mhz[c];
		const int trc = esp_sdr_set_freq(mhz);
		if (trc != 0 && trc != -ERANGE) continue;
		struct esp_sdr_rx_span span;
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
					       0, 0, NULL, NULL, &span) != 0) {
			vTaskDelay(1);
			continue;
		}
		res->l24_caps++;
		lora24_iq_view_t view;
		if (wrap_span(&span, &view)) {
			for (int k = 0; k < SR_L24_IFS; k++) {
				if (deadline_us > 0 && esp_timer_get_time() >= deadline_us) break;
				probe_l24_channel(&view, mode, mhz, g_l24_if_khz[k], res);
				vTaskDelay(1);
			}
		}
	}
	res->ok = (res->l24_caps > 0u);
	printf("[LORA24] Done: caps=%" PRIu32 " pkts=%" PRIu32 "\n", res->l24_caps, res->l24_pkts);
}

static lora24_bw_t parse_bw(int bw_khz)
{
	if (bw_khz <= 250) return LORA24_BW_203;
	if (bw_khz <= 500) return LORA24_BW_406;
	if (bw_khz <= 1000) return LORA24_BW_812;
	return LORA24_BW_1625;
}

void sdr_run_lora24_dwell(uint32_t mhz, int32_t if_khz, int bw_khz, int sf, int secs,
			  sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init() || !ensure_l24_arena()) return;
	if (esp_sdr_set_freq(mhz) != 0) {
		printf("[DWELL] tune %" PRIu32 " MHz failed\n", mhz);
		return;
	}
	const lora24_cfg_t cfg = {
		.bw = parse_bw(bw_khz), .sf = sf, .cr = LORA24_CR_4_5,
		.sync_word = 0x00, .if_hz = (float)if_khz * 1000.0f,
	};
	const int64_t end = esp_timer_get_time() + (int64_t)secs * 1000000LL;
	for (uint32_t i = 0; i < 10000u && esp_timer_get_time() < end; i++) {
		struct esp_sdr_rx_span span;
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
					       0, 0, NULL, NULL, &span) == 0) {
			res->l24_caps++;
			lora24_iq_view_t view;
			if (wrap_span(&span, &view)) probe_l24_cfg(&view, mhz, if_khz, &cfg, res);
		}
		vTaskDelay(1);
	}
	printf("[DWELL] Done: caps=%" PRIu32 " pkts=%" PRIu32 "\n", res->l24_caps, res->l24_pkts);
}

static int32_t gscn_to_khz(int g)
{
	const int n = (g + 1) / 3;
	return 1200 * n + 50 * (3 + 2 * (g - 3 * n));
}

static void nr_band_range(uint16_t band, int *first, int *last, int *step, int *u_ssb)
{
	*step = 1;
	*u_ssb = 1;
	switch (band) {
	case 2: *first = 4829; *last = 4975; break;
	case 41: *first = 6252; *last = 6714; *step = 3; *u_ssb = 2; break;
	case 66: *first = 5279; *last = 5494; break;
	case 7:
	default: *first = 6554; *last = 6718; break;
	}
}

void sdr_run_nr_scan(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "nr_init_fail", sizeof(res->reason) - 1);
		return;
	}
	float *pss_ref = (float *)alloc_prefer_psram((size_t)NR_SSB_PSS_REF_FLOATS * sizeof(float));
	float *pss_work = (float *)alloc_prefer_psram((size_t)NR_SSB_PSS_WORK_FLOATS * sizeof(float));
	float *dec_work = (float *)alloc_prefer_psram((size_t)NR_SSB_DEC_WORK_FLOATS * sizeof(float));
	if (!pss_ref || !pss_work || !dec_work) {
		free(pss_ref); free(pss_work); free(dec_work);
		strncpy(res->reason, "nr_oom", sizeof(res->reason) - 1);
		return;
	}
	nr_ssb_pss_precompute(pss_ref);
	int first = 0, last = 0, step = 1, u_ssb = 1;
	nr_band_range(band, &first, &last, &step, &u_ssb);
	printf("[NR] sweep n%u GSCN %d..%d step %d (%dkHz)\n",
	       (unsigned)(band ? band : 7), first, last, step, 15 * u_ssb);

	for (int g = first; g <= last; g += step) {
		if (deadline_us > 0 && esp_timer_get_time() >= deadline_us) break;
		const int32_t khz = gscn_to_khz(g);
		const uint32_t lo_mhz = (uint32_t)((khz + 500) / 1000);
		const float off_hz = (float)(khz - (int32_t)lo_mhz * 1000) * 1000.0f;
		const int trc = esp_sdr_set_freq(lo_mhz);
		if (trc != 0 && trc != -ERANGE) continue;
		struct esp_sdr_rx_burst burst;
		if (esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, SR_NR_BURST_N, &burst, 0, 0, NULL) != 0) {
			vTaskDelay(1);
			continue;
		}
		res->nr_pts++;
		nr_pss_hit_t hit;
		if (nr_ssb_pss_search(burst.words, (int)burst.count, off_hz, u_ssb, 3,
				      pss_ref, pss_work, &hit) == 0) {
			for (int k = 0; k < 3; k++) {
				if (hit.best[k].metric < SR_NR_PSS_MIN) continue;
				nr_ssb_cell_t cell;
				const int dr = nr_ssb_decode(burst.words, (int)burst.count,
							     hit.best[k].pos_raw, hit.best[k].nid2,
							     hit.best[k].cfo_hz + off_hz, u_ssb,
							     dec_work, &cell);
				if (dr >= 1) {
					res->nr_cells++;
					printf("[NR] CELL %ld.%03ld MHz pci=%d mib=%d snr=%.1f cfo=%+.0f\n",
					       (long)(khz / 1000), (long)(khz % 1000), cell.pci,
					       cell.mib ? 1 : 0, cell.snr_db, cell.cfo_hz);
				}
			}
		}
		vTaskDelay(1);
	}
	free(dec_work); free(pss_work); free(pss_ref);
	res->ok = (res->nr_pts > 0u);
	printf("[NR] Done: pts=%" PRIu32 " cells=%" PRIu32 "\n", res->nr_pts, res->nr_cells);
}

void sdr_format_result_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	(void)snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"elapsed_ms\":%" PRIu32
		",\"l24_caps\":%" PRIu32 ",\"l24_pkts\":%" PRIu32 ",\"l24_chirps\":%" PRIu32
		",\"nr_pts\":%" PRIu32 ",\"nr_cells\":%" PRIu32 ",\"usb\":%s,\"reason\":\"%s\"}",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode), res->elapsed_ms,
		res->l24_caps, res->l24_pkts, res->l24_chirps,
		res->nr_pts, res->nr_cells, res->usb ? "true" : "false", res->reason);
}
