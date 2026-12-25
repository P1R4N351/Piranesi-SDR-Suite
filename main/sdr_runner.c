/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Piranesi-SDR-Suite v2.0.0 receive-only runner:
 * NoLoRa-2.4, 5G NR SSB/MIB (multi-burst 20 ms staggered), NoDroneID,
 * NoShockBurst, NoSBand (CCSDS), and NoDSN (S-Band residual carrier). */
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

#include "ccsds_phy.h"
#include "droneid_phy.h"
#include "dsn_phy.h"
#include "lora24_phy.h"
#include "lora24_tables.h"
#include "nr_ssb.h"
#include "sb_phy.h"

#define SR_WIN_SAMPS     16380U
#define SR_L24_CENTERS   10
#define SR_L24_IFS       8
#define SR_NR_PLL_MAX    2651U
#define SR_NR_BURSTS     6
#define SR_NR_STAGGER_US 3000LL
#define SR_NR_PSS_MIN    0.12f
#define SR_DID_CHANS     8
#define SR_SB_CHANS      10

static const uint32_t g_l24_mhz[SR_L24_CENTERS] = {
	2404u, 2412u, 2420u, 2428u, 2436u,
	2444u, 2452u, 2460u, 2468u, 2476u,
};

static const int32_t g_l24_if_khz[SR_L24_IFS] = {
	-3600, -2600, -1600, -600, 400, 1400, 2400, 3400,
};

static const uint32_t g_did_mhz[SR_DID_CHANS] = {
	2406u, 2416u, 2426u, 2436u, 2446u, 2456u, 2466u, 2476u,
};

static const uint32_t g_sb_mhz[SR_SB_CHANS] = {
	2406u, 2414u, 2422u, 2430u, 2438u,
	2446u, 2454u, 2462u, 2470u, 2478u,
};

static float *g_l24_arena;

const char *sdr_mode_name(uint8_t mode)
{
	switch (mode) {
	case SDR_MODE_SELFTEST:    return "selftest";
	case SDR_MODE_LORA24_ELRS: return "lora24_elrs";
	case SDR_MODE_LORA24_LORA: return "lora24_lora";
	case SDR_MODE_LORA24_ALL:  return "lora24_all";
	case SDR_MODE_NR_SCAN:     return "nr_scan";
	case SDR_MODE_ALL:         return "all";
	case SDR_MODE_USB:         return "usb";
	case SDR_MODE_FAULT_ABORT: return "fault_abort";
	default:                   return "unknown";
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

static void *alloc_prefer_internal(size_t bytes)
{
	void *p = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	if (p) return p;
	return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static bool time_expired(int64_t deadline_us)
{
	return (deadline_us > 0 && esp_timer_get_time() >= deadline_us);
}

static size_t capture_iq_16m(int16_t *out_iq, size_t max_samps)
{
	struct esp_sdr_rx_burst burst = {0};
	if (esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, SR_WIN_SAMPS, &burst, 0u, 0u, NULL) != 0 ||
	    !burst.words || burst.count == 0u) {
		return 0u;
	}
	const size_t n = (burst.count < max_samps) ? burst.count : max_samps;
	for (size_t i = 0u; i < n; i++) {
		const uint32_t w = burst.words[i];
		out_iq[2u * i]      = esp_sdr_rx_i(w);
		out_iq[2u * i + 1u] = esp_sdr_rx_q(w);
	}
	return n;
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
	for (unsigned int i = 0u; i < span->segs; i++) {
		view->words[i]  = span->seg[i].words;
		view->counts[i] = span->seg[i].count;
	}
	view->n_segs = span->segs;
	view->total  = span->count;
	view->fs_hz  = (float)LORA24_RAW_HZ;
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
	if (esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, 1024u, &burst, 0u, 0u, NULL) != 0) {
		strncpy(res->reason, "capture_fail", sizeof(res->reason) - 1);
		return;
	}
	double si = 0.0, sq = 0.0, s2 = 0.0;
	for (size_t i = 0u; i < burst.count; i++) {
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
		if (time_expired(deadline_us)) break;
		const uint32_t mhz = g_l24_mhz[c];
		const int trc = esp_sdr_set_freq(mhz);
		if (trc != 0 && trc != -ERANGE) continue;
		struct esp_sdr_rx_span span;
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
					       0u, 0u, NULL, NULL, &span) != 0) {
			vTaskDelay(1);
			continue;
		}
		res->l24_caps++;
		lora24_iq_view_t view;
		if (wrap_span(&span, &view)) {
			for (int k = 0; k < SR_L24_IFS; k++) {
				if (time_expired(deadline_us)) break;
				probe_l24_channel(&view, mode, mhz, g_l24_if_khz[k], res);
				vTaskDelay(1);
			}
		}
	}
	res->ok = (res->l24_caps > 0u) || res->ok;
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
	for (uint32_t i = 0u; i < 10000u && esp_timer_get_time() < end; i++) {
		struct esp_sdr_rx_span span;
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
					       0u, 0u, NULL, NULL, &span) == 0) {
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
	case 2:  *first = 4829; *last = 4975; break;
	case 25: *first = 4829; *last = 4987; break;
	case 38: *first = 6426; *last = 6549; *step = 3; *u_ssb = 2; break;
	case 41: *first = 6252; *last = 6714; *step = 3; *u_ssb = 2; break;
	case 66: *first = 5279; *last = 5494; break;
	case 7:
	default: *first = 6554; *last = 6718; break;
	}
}

static void nr_record_peak(sdr_run_result_t *res, int32_t khz, float metric)
{
	if (res->best_pci < 0 && metric > res->best_pss) {
		res->best_pss = metric;
		res->best_khz = khz;
	}
}

static void nr_record_cell(sdr_run_result_t *res, int32_t khz, float metric,
			   const nr_ssb_cell_t *cell)
{
	const bool better = (res->best_pci < 0) ||
			    (cell->mib && res->nr_mib == 0u) ||
			    (cell->snr_db > res->best_snr);
	if (better) {
		res->best_pss = metric;
		res->best_khz = khz;
		res->best_pci = (int16_t)cell->pci;
		res->best_sfn = (int16_t)(cell->mib ? cell->sfn : -1);
		res->best_snr = cell->snr_db;
		res->best_cfo = cell->cfo_hz;
	}
}

static void nr_probe_gscn(int32_t khz, int u_ssb, float *pss_ref, float *pss_work,
			  float *dec_work, int bursts, int64_t deadline_us,
			  sdr_run_result_t *res)
{
	const uint32_t lo_mhz = (uint32_t)((khz + 500) / 1000);
	if (lo_mhz > SR_NR_PLL_MAX) return;
	const int trc = esp_sdr_set_freq(lo_mhz);
	if (trc != 0 && trc != -ERANGE) return;
	const float off_hz = (float)(khz - (int32_t)lo_mhz * 1000) * 1000.0f;
	for (int b = 0; b < bursts; b++) {
		if (time_expired(deadline_us)) break;
		const int64_t t_cap = esp_timer_get_time();
		struct esp_sdr_rx_burst burst;
		if (esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, SR_WIN_SAMPS,
					  &burst, 0u, 0u, NULL) != 0) {
			vTaskDelay(1);
			continue;
		}
		res->nr_pts++;
		nr_pss_hit_t hit;
		if (nr_ssb_pss_search(burst.words, (int)burst.count, off_hz, u_ssb, 3,
				      pss_ref, pss_work, &hit) == 0) {
			for (int k = 0; k < 3; k++) {
				const float m = hit.best[k].metric;
				nr_record_peak(res, khz, m);
				if (m < SR_NR_PSS_MIN) continue;
				nr_ssb_cell_t cell;
				const int dr = nr_ssb_decode(burst.words, (int)burst.count,
							     hit.best[k].pos_raw, hit.best[k].nid2,
							     hit.best[k].cfo_hz + off_hz, u_ssb,
							     dec_work, &cell);
				if (dr >= 1) {
					res->nr_cells++;
					if (cell.mib) res->nr_mib++;
					nr_record_cell(res, khz, m, &cell);
					printf("[NR] CELL %ld.%03ld MHz pci=%d mib=%d sfn=%d snr=%.1f cfo=%+.0f\n",
					       (long)(khz / 1000), (long)(khz % 1000), cell.pci,
					       cell.mib ? 1 : 0, cell.sfn, cell.snr_db, cell.cfo_hz);
					return;
				}
			}
		}
		/* Stagger next burst across the 20 ms SSB period when budget permits. */
		if (b + 1 < bursts && !time_expired(deadline_us)) {
			const int64_t spent = esp_timer_get_time() - t_cap;
			if (spent < SR_NR_STAGGER_US) {
				vTaskDelay(pdMS_TO_TICKS((uint32_t)((SR_NR_STAGGER_US - spent) / 1000LL) + 1u));
			}
		}
	}
}

void sdr_run_nr_scan(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "nr_init_fail", sizeof(res->reason) - 1);
		return;
	}
	float *pss_ref  = (float *)alloc_prefer_psram((size_t)NR_SSB_PSS_REF_FLOATS * sizeof(float));
	float *pss_work = (float *)alloc_prefer_psram((size_t)NR_SSB_PSS_WORK_FLOATS * sizeof(float));
	float *dec_work = (float *)alloc_prefer_psram((size_t)NR_SSB_DEC_WORK_FLOATS * sizeof(float));
	if (!pss_ref || !pss_work || !dec_work) {
		free(dec_work); free(pss_work); free(pss_ref);
		strncpy(res->reason, "nr_oom", sizeof(res->reason) - 1);
		return;
	}
	nr_ssb_pss_precompute(pss_ref);
	int first = 0, last = 0, step = 1, u_ssb = 1;
	nr_band_range(band, &first, &last, &step, &u_ssb);
	printf("[NR] v2 sweep n%u GSCN %d..%d step %d (%dkHz, %d bursts/GSCN, <=%u MHz)\n",
	       (unsigned)(band ? band : 7u), first, last, step, 15 * u_ssb,
	       SR_NR_BURSTS, (unsigned)SR_NR_PLL_MAX);
	for (int pass = 0; pass < 2 && !time_expired(deadline_us); pass++) {
		const int bursts = (pass == 0) ? 2 : SR_NR_BURSTS;
		for (int g = first; g <= last; g += step) {
			if (time_expired(deadline_us)) break;
			const int32_t khz = gscn_to_khz(g);
			if ((khz + 500) / 1000 > (int32_t)SR_NR_PLL_MAX) break;
			nr_probe_gscn(khz, u_ssb, pss_ref, pss_work, dec_work,
				      bursts, deadline_us, res);
			vTaskDelay(1);
		}
	}
	free(dec_work); free(pss_work); free(pss_ref);
	res->ok = (res->nr_pts > 0u) || res->ok;
	printf("[NR] Done: pts=%" PRIu32 " cells=%" PRIu32 " mib=%u best_pss=%.3f @ %ld kHz pci=%d\n",
	       res->nr_pts, res->nr_cells, (unsigned)res->nr_mib,
	       res->best_pss, (long)res->best_khz, (int)res->best_pci);
}

void sdr_run_droneid(int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "did_init_fail", sizeof(res->reason) - 1);
		return;
	}
	droneid_compact_ws_t *ws = (droneid_compact_ws_t *)alloc_prefer_internal(sizeof(*ws));
	int16_t *iq = (int16_t *)alloc_prefer_internal((size_t)SR_WIN_SAMPS * 2u * sizeof(int16_t));
	if (!ws || !iq) {
		free(iq); free(ws);
		strncpy(res->reason, "did_oom", sizeof(res->reason) - 1);
		return;
	}
	printf("[DRONEID] sweeping 8 DJI 2.4 GHz channels (Turbo BCJR)...\n");
	for (int round = 0; round < 8 && !time_expired(deadline_us); round++) {
		for (int c = 0; c < SR_DID_CHANS && !time_expired(deadline_us); c++) {
			const uint32_t mhz = g_did_mhz[c];
			if (esp_sdr_set_freq(mhz) != 0) continue;
			const size_t n = capture_iq_16m(iq, SR_WIN_SAMPS);
			if (n < 10200u) continue;
			res->did_caps++;
			droneid_rx_result_t dr;
			if (droneid_rx_scan_16m(iq, n, 6u, ws, &dr)) {
				res->did_hits++;
				printf("[DRONEID] HIT %" PRIu32 " MHz snr=%.1f fec=%d model=%s serial=%.16s seq=%u\n",
				       mhz, (double)dr.snr_db, (int)dr.fec_mode,
				       droneid_device_name(dr.frame.device_type), dr.frame.serial,
				       (unsigned)dr.frame.seq);
			}
			vTaskDelay(1);
		}
	}
	free(iq); free(ws);
	res->ok = (res->did_caps > 0u) || res->ok;
	printf("[DRONEID] Done: caps=%" PRIu32 " hits=%" PRIu32 "\n", res->did_caps, res->did_hits);
}

static void sb_scan_mode(int16_t *iq, sb_ws_t *ws, bool rate_2m, bool antplus,
			 int64_t deadline_us, sdr_run_result_t *res)
{
	sb_pkt_t out[SB_MAX_HITS];
	for (int c = 0; c < SR_SB_CHANS && !time_expired(deadline_us); c++) {
		const uint32_t mhz = g_sb_mhz[c];
		if (esp_sdr_set_freq(mhz) != 0) continue;
		const size_t n = capture_iq_16m(iq, SR_WIN_SAMPS);
		if (n < 400u) continue;
		res->sb_caps++;
		const size_t h = sb_rx_scan_16m(iq, n, rate_2m, antplus, ws, out, SB_MAX_HITS);
		for (size_t k = 0u; k < h; k++) {
			res->sb_hits++;
			printf("[SB] HIT %s %.2f MHz len=%u snr=%.1f\n",
			       sb_proto_name(out[k].proto),
			       (double)mhz + (double)out[k].if_hz * 1e-6,
			       (unsigned)out[k].payload_len, (double)out[k].snr_db);
		}
		vTaskDelay(1);
	}
}

void sdr_run_shockburst(int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "sb_init_fail", sizeof(res->reason) - 1);
		return;
	}
	sb_ws_t *ws = (sb_ws_t *)alloc_prefer_internal(sizeof(*ws));
	int16_t *iq = (int16_t *)alloc_prefer_internal((size_t)SR_WIN_SAMPS * 2u * sizeof(int16_t));
	if (!ws || !iq) {
		free(iq); free(ws);
		strncpy(res->reason, "sb_oom", sizeof(res->reason) - 1);
		return;
	}
	printf("[SB] sweeping ESB 1M/2M, Unifying, and ANT+ (2457 MHz)...\n");
	for (int round = 0; round < 4 && !time_expired(deadline_us); round++) {
		sb_scan_mode(iq, ws, false, true, deadline_us, res);
		sb_scan_mode(iq, ws, true, false, deadline_us, res);
		if (!time_expired(deadline_us) && esp_sdr_set_freq(2457u) == 0) {
			const size_t n = capture_iq_16m(iq, SR_WIN_SAMPS);
			if (n >= 400u) {
				res->sb_caps++;
				sb_cfg_t cfg = {
					.if_hz = 0.0f, .addr_len = 4u,
					.rate_2m = false, .antplus = true, .allow_crc8 = false,
				};
				sb_pkt_t out[SB_MAX_HITS];
				const size_t h = sb_rx_decode_16m(iq, n, &cfg, ws, out, SB_MAX_HITS);
				res->sb_hits += (uint32_t)h;
			}
		}
	}
	free(iq); free(ws);
	res->ok = (res->sb_caps > 0u) || res->ok;
	printf("[SB] Done: caps=%" PRIu32 " hits=%" PRIu32 "\n", res->sb_caps, res->sb_hits);
}

static void sband_sweep_range(int16_t *iq, ccsds_ws_t *ws, uint32_t start_mhz,
			      uint32_t end_mhz, uint32_t step_mhz,
			      int64_t deadline_us, sdr_run_result_t *res)
{
	const float if_grid[3] = { 0.0f, -2.0e6f, 2.0e6f };
	for (uint32_t mhz = start_mhz; mhz <= end_mhz && !time_expired(deadline_us); mhz += step_mhz) {
		const int trc = esp_sdr_set_freq(mhz);
		if (trc != 0 && trc != -ERANGE) continue;
		const size_t n = capture_iq_16m(iq, SR_WIN_SAMPS);
		if (n < 1024u) continue;
		res->sband_caps++;
		for (int g = 0; g < 3; g++) {
			ccsds_cfg_t cfg = {
				.if_hz = if_grid[g], .sym_rate_hz = 1000000u,
				.frame_len_bytes = 40u, .conv_encoded = true, .randomized = true,
			};
			ccsds_frame_t f;
			if (ccsds_rx_decode_16m(iq, n, &cfg, ws, &f)) {
				res->sband_hits++;
				printf("[SBAND] HIT %.2f MHz scid=%u vcid=%u snr=%.1f\n",
				       (double)mhz + (double)f.if_hz * 1e-6,
				       (unsigned)f.scid, (unsigned)f.vcid, (double)f.snr_db);
				break;
			}
		}
		vTaskDelay(1);
	}
}

void sdr_run_sband(int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "sband_init_fail", sizeof(res->reason) - 1);
		return;
	}
	ccsds_ws_t *ws = (ccsds_ws_t *)alloc_prefer_internal(sizeof(*ws));
	int16_t *iq = (int16_t *)alloc_prefer_internal((size_t)SR_WIN_SAMPS * 2u * sizeof(int16_t));
	if (!ws || !iq) {
		free(iq); free(ws);
		strncpy(res->reason, "sband_oom", sizeof(res->reason) - 1);
		return;
	}
	printf("[SBAND] sweeping CCSDS S-Band 2200..2290 & AMSAT 2400..2450 MHz...\n");
	sband_sweep_range(iq, ws, 2200u, 2290u, 6u, deadline_us, res);
	sband_sweep_range(iq, ws, 2400u, 2450u, 6u, deadline_us, res);
	free(iq); free(ws);
	res->ok = (res->sband_caps > 0u) || res->ok;
	printf("[SBAND] Done: caps=%" PRIu32 " hits=%" PRIu32 "\n", res->sband_caps, res->sband_hits);
}

static void dsn_probe_mhz(int16_t *iq, dsn_ws_t *ws, uint32_t mhz, const char *label,
			  sdr_run_result_t *res)
{
	const int trc = esp_sdr_set_freq(mhz);
	if (trc != 0 && trc != -ERANGE) return;
	const size_t n = capture_iq_16m(iq, SR_WIN_SAMPS);
	if (n < DSN_FFT_N) return;
	res->dsn_caps++;
	dsn_carrier_hit_t hit;
	const bool det = dsn_carrier_scan_16m(iq, n, 12.0f, ws, &hit);
	if (hit.snr_db > res->dsn_peak_snr || res->dsn_caps == 1u) {
		res->dsn_peak_snr = hit.snr_db;
		res->dsn_peak_mhz = mhz;
	}
	if (det) {
		res->dsn_hits++;
		printf("[DSN] CARRIER %s %" PRIu32 " MHz off=%+.0f Hz snr=%.1f dB\n",
		       label, mhz, (double)hit.offset_hz, (double)hit.snr_db);
	}
}

void sdr_run_dsn(int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "dsn_init_fail", sizeof(res->reason) - 1);
		return;
	}
	dsn_ws_t *ws = (dsn_ws_t *)alloc_prefer_internal(sizeof(*ws));
	int16_t *iq = (int16_t *)alloc_prefer_internal((size_t)SR_WIN_SAMPS * 2u * sizeof(int16_t));
	if (!ws || !iq) {
		free(iq); free(ws);
		strncpy(res->reason, "dsn_oom", sizeof(res->reason) - 1);
		return;
	}
	printf("[DSN] sweeping 2290..2300 MHz + spacecraft catalog...\n");
	for (uint32_t mhz = 2290u; mhz <= 2300u && !time_expired(deadline_us); mhz++) {
		dsn_probe_mhz(iq, ws, mhz, "dsn_sband", res);
		vTaskDelay(1);
	}
	for (size_t i = 0u; i < DSN_CRAFT_COUNT && !time_expired(deadline_us); i++) {
		dsn_probe_mhz(iq, ws, DSN_CRAFT_CATALOG[i].freq_mhz,
			      DSN_CRAFT_CATALOG[i].name, res);
		vTaskDelay(1);
	}
	free(iq); free(ws);
	res->ok = (res->dsn_caps > 0u) || res->ok;
	printf("[DSN] Done: caps=%" PRIu32 " hits=%" PRIu32 " peak=%.1f dB @ %" PRIu32 " MHz\n",
	       res->dsn_caps, res->dsn_hits, (double)res->dsn_peak_snr, res->dsn_peak_mhz);
}

void sdr_format_result_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	(void)snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"2.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"l24_caps\":%" PRIu32 ",\"l24_pkts\":%" PRIu32
		",\"nr_pts\":%" PRIu32 ",\"nr_cells\":%" PRIu32 ",\"nr_mib\":%u"
		",\"best_pss\":%.3f,\"best_khz\":%ld,\"best_pci\":%d,\"best_sfn\":%d"
		",\"best_snr\":%.1f,\"best_cfo\":%.0f"
		",\"did_caps\":%" PRIu32 ",\"did_hits\":%" PRIu32
		",\"sb_caps\":%" PRIu32 ",\"sb_hits\":%" PRIu32
		",\"sband_caps\":%" PRIu32 ",\"sband_hits\":%" PRIu32
		",\"dsn_caps\":%" PRIu32 ",\"dsn_hits\":%" PRIu32
		",\"dsn_pk_mhz\":%" PRIu32 ",\"dsn_pk_snr\":%.1f"
		",\"usb\":%s,\"reason\":\"%s\"}",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		res->l24_caps, res->l24_pkts,
		res->nr_pts, res->nr_cells, (unsigned)res->nr_mib,
		(double)res->best_pss, (long)res->best_khz,
		(int)res->best_pci, (int)res->best_sfn,
		(double)res->best_snr, (double)res->best_cfo,
		res->did_caps, res->did_hits,
		res->sb_caps, res->sb_hits,
		res->sband_caps, res->sband_hits,
		res->dsn_caps, res->dsn_hits,
		res->dsn_peak_mhz, (double)res->dsn_peak_snr,
		res->usb ? "true" : "false", res->reason);
}
