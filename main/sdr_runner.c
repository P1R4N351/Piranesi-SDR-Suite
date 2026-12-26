/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Piranesi-SDR-Suite v3.0.0 receive-only runner:
 * NoLoRa-2.4, 5G NR SSB/MIB+SIB1 (power-ranked, exact-kHz, cycle-locked 20 ms),
 * NoDroneID, NoShockBurst, NoSBand (CCSDS), NoDSN (DC-notched), and 810 MHz spectrum survey. */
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
#include "nr_pdcch_pdsch.h"
#include "nr_ssb.h"
#include "sb_phy.h"
#include "sdr_os.h"

#define SR_WIN_SAMPS      16380U
#define SR_L24_CENTERS    10
#define SR_L24_IFS        8
#define SR_NR_PLL_MAX     2651U
#define SR_NR_BURSTS      22
#define SR_NR_MAX_GSCNS   260
#define SR_NR_PSS_MIN     0.11f
#define SR_NR_SSS_MIN     0.25f
#define SR_NR_CYC_MS      240000ULL
#define SR_NR_CYC_PER_RAW 15ULL
#define SR_DID_CHANS      8
#define SR_SB_CHANS       10
#define SR_SPEC_FFT_N     1024U
#define SR_SPEC_GAIN_PRI  50
#define SR_SPEC_GAIN_FB   40
#define SR_SPEC_PEAK_SEP  6U
#define SR_TWO_PI         6.28318530717958647692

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

typedef struct {
	int32_t khz;
	float pwr;
} nr_gscn_item_t;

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

static int set_fixed_spec_gain(void)
{
	int g = SR_SPEC_GAIN_PRI;
	if (esp_sdr_rx_set_gain(g) != 0) {
		g = SR_SPEC_GAIN_FB;
		if (esp_sdr_rx_set_gain(g) != 0) {
			(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
			return ESP_SDR_RX_GAIN_AUTO;
		}
	}
	return g;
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

static void spec_compute_metrics(const int16_t *iq, size_t n_samps, const float *hann,
				 float *fft_buf, float *psd, float *dbfs_out, float *snr_out)
{
	memset(psd, 0, (size_t)SR_SPEC_FFT_N * sizeof(float));
	size_t segs = n_samps / SR_SPEC_FFT_N;
	if (segs > 15u) segs = 15u;
	if (segs == 0u) {
		*dbfs_out = -96.0f;
		*snr_out = 0.0f;
		return;
	}
	for (size_t s = 0u; s < segs; s++) {
		const size_t base = s * SR_SPEC_FFT_N;
		float si = 0.0f, sq = 0.0f;
		for (uint32_t k = 0u; k < SR_SPEC_FFT_N; k++) {
			si += (float)iq[2u * (base + k)];
			sq += (float)iq[2u * (base + k) + 1u];
		}
		const float mi = si / (float)SR_SPEC_FFT_N;
		const float mq = sq / (float)SR_SPEC_FFT_N;
		for (uint32_t k = 0u; k < SR_SPEC_FFT_N; k++) {
			const float w = hann[k];
			fft_buf[2u * k]      = ((float)iq[2u * (base + k)] - mi) * w;
			fft_buf[2u * k + 1u] = ((float)iq[2u * (base + k) + 1u] - mq) * w;
		}
		nr_fft_radix2(fft_buf, (int)SR_SPEC_FFT_N, -1);
		for (uint32_t k = 0u; k < SR_SPEC_FFT_N; k++) {
			const float re = fft_buf[2u * k];
			const float im = fft_buf[2u * k + 1u];
			psd[k] += re * re + im * im;
		}
	}
	float bin_sum = 0.0f, pk = 0.0f;
	uint32_t cnt = 0u;
	for (uint32_t k = 4u; k <= 64u; k++) {
		const float p = psd[k] / (float)segs;
		bin_sum += p;
		if (p > pk) pk = p;
		cnt++;
	}
	for (uint32_t k = 960u; k <= 1020u; k++) {
		const float p = psd[k] / (float)segs;
		bin_sum += p;
		if (p > pk) pk = p;
		cnt++;
	}
	const float chan_pwr = bin_sum / (1024.0f * 1024.0f * 0.375f * 262144.0f);
	const float mean_other = (cnt > 1u) ? ((bin_sum - pk) / (float)(cnt - 1u)) : 0.0f;
	*dbfs_out = 10.0f * log10f(chan_pwr + 1e-12f);
	*snr_out  = (mean_other > 1e-6f && pk > 1e-6f) ? (10.0f * log10f(pk / mean_other)) : 0.0f;
}

static void spec_record_peak(sdr_run_result_t *res, uint16_t mhz, float dbfs, float snr_db)
{
	/* Replace existing nearby peak if stronger; otherwise keep sorted top-6 with >= 6 MHz separation. */
	for (uint8_t i = 0u; i < res->spec_pk_n; i++) {
		const int diff = (int)mhz - (int)res->spec_pk_mhz[i];
		if (diff > -(int)SR_SPEC_PEAK_SEP && diff < (int)SR_SPEC_PEAK_SEP) {
			if (dbfs <= res->spec_pk_db[i]) return;
			for (uint8_t j = i; j + 1u < res->spec_pk_n; j++) {
				res->spec_pk_mhz[j] = res->spec_pk_mhz[j + 1u];
				res->spec_pk_db[j]  = res->spec_pk_db[j + 1u];
				res->spec_pk_snr[j] = res->spec_pk_snr[j + 1u];
			}
			res->spec_pk_n--;
			break;
		}
	}
	uint8_t ins = res->spec_pk_n;
	if (ins == SDR_SPEC_MAX_PEAKS) {
		if (dbfs <= res->spec_pk_db[ins - 1u]) return;
		ins--;
	} else {
		res->spec_pk_n++;
	}
	while (ins > 0u && dbfs > res->spec_pk_db[ins - 1u]) {
		res->spec_pk_mhz[ins] = res->spec_pk_mhz[ins - 1u];
		res->spec_pk_db[ins]  = res->spec_pk_db[ins - 1u];
		res->spec_pk_snr[ins] = res->spec_pk_snr[ins - 1u];
		ins--;
	}
	res->spec_pk_mhz[ins] = mhz;
	res->spec_pk_db[ins]  = dbfs;
	res->spec_pk_snr[ins] = snr_db;
}

void sdr_run_spectrum(uint32_t f_start_mhz, uint32_t f_end_mhz, uint32_t step_mhz,
		      int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "spec_init_fail", sizeof(res->reason) - 1);
		return;
	}
	if (step_mhz == 0u) step_mhz = 2u;
	int16_t *iq    = (int16_t *)alloc_prefer_internal((size_t)SR_WIN_SAMPS * 2u * sizeof(int16_t));
	float *fft_buf = (float *)alloc_prefer_internal((size_t)SR_SPEC_FFT_N * 2u * sizeof(float));
	float *psd     = (float *)alloc_prefer_internal((size_t)SR_SPEC_FFT_N * sizeof(float));
	float *hann    = (float *)alloc_prefer_internal((size_t)SR_SPEC_FFT_N * sizeof(float));
	if (!iq || !fft_buf || !psd || !hann) {
		free(hann); free(psd); free(fft_buf); free(iq);
		strncpy(res->reason, "spec_oom", sizeof(res->reason) - 1);
		return;
	}
	for (uint32_t k = 0u; k < SR_SPEC_FFT_N; k++) {
		hann[k] = 0.5f - 0.5f * cosf((float)(SR_TWO_PI * (double)k / (double)SR_SPEC_FFT_N));
	}
	res->spec_f0     = (uint16_t)f_start_mhz;
	res->spec_step   = (uint16_t)step_mhz;
	res->spec_n      = 0u;
	res->spec_locked = 0u;
	res->spec_pk_n   = 0u;
	res->spec_gain   = (int16_t)set_fixed_spec_gain();
	res->spec_min_db = 0.0f;
	res->spec_max_db = -120.0f;
	printf("[SPEC] sweeping %" PRIu32 "..%" PRIu32 " MHz step %" PRIu32 " MHz gain=%d\n",
	       f_start_mhz, f_end_mhz, step_mhz, (int)res->spec_gain);
	for (uint32_t mhz = f_start_mhz;
	     mhz <= f_end_mhz && res->spec_n < SDR_SPEC_MAX_PTS && !time_expired(deadline_us);
	     mhz += step_mhz) {
		const int trc = esp_sdr_set_freq(mhz);
		float dbfs = -96.0f, snr_db = 0.0f;
		if (trc == 0 || trc == -ERANGE) {
			if (trc == 0) res->spec_locked++;
			const size_t n = capture_iq_16m(iq, SR_WIN_SAMPS);
			if (n >= SR_SPEC_FFT_N) {
				spec_compute_metrics(iq, n, hann, fft_buf, psd, &dbfs, &snr_db);
			}
		}
		int qi = (int)lrintf((dbfs + 96.0f) * 2.5f);
		if (qi < 0) qi = 0;
		if (qi > 255) qi = 255;
		res->spec_q[res->spec_n++] = (uint8_t)qi;
		if (res->spec_n == 1u || dbfs < res->spec_min_db) res->spec_min_db = dbfs;
		if (res->spec_n == 1u || dbfs > res->spec_max_db) res->spec_max_db = dbfs;
		if (trc == 0 || trc == -ERANGE) {
			spec_record_peak(res, (uint16_t)mhz, dbfs, snr_db);
		}
		if ((res->spec_n & 7u) == 0u) vTaskDelay(1);
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	free(hann); free(psd); free(fft_buf); free(iq);
	res->ok = (res->spec_n > 0u) || res->ok;
	printf("[SPEC] Done: n=%u locked=%u min=%.1f max=%.1f top=%u MHz (%.1f dBFS)\n",
	       (unsigned)res->spec_n, (unsigned)res->spec_locked,
	       (double)res->spec_min_db, (double)res->spec_max_db,
	       res->spec_pk_n ? (unsigned)res->spec_pk_mhz[0] : 0u,
	       res->spec_pk_n ? (double)res->spec_pk_db[0] : -96.0);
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

static int nr_build_ranked_gscns(int first, int last, int step, nr_gscn_item_t *list, int max_n)
{
	int n = 0;
	for (int g = first; g <= last && n < max_n; g += step) {
		const int32_t khz = gscn_to_khz(g);
		if ((khz + 500) / 1000 > (int32_t)SR_NR_PLL_MAX) break;
		list[n].khz = khz;
		list[n].pwr = -120.0f;
		n++;
	}
	if (n == 0) return 0;
	(void)set_fixed_spec_gain();
	int32_t cur_bucket = -1;
	float cur_pwr = -120.0f;
	for (int i = 0; i < n; i++) {
		const int32_t bucket = (list[i].khz / 2000) * 2;
		if (bucket != cur_bucket) {
			cur_bucket = bucket;
			cur_pwr = -120.0f;
			const int trc = esp_sdr_set_freq((uint32_t)bucket);
			struct esp_sdr_rx_burst burst = {0};
			if ((trc == 0 || trc == -ERANGE) &&
			    esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, 2048u, &burst, 0u, 0u, NULL) == 0 &&
			    burst.words && burst.count >= 256u) {
				float si = 0.0f, sq = 0.0f, s2 = 0.0f;
				for (size_t k = 0u; k < burst.count; k++) {
					const float ii = (float)esp_sdr_rx_i(burst.words[k]);
					const float qq = (float)esp_sdr_rx_q(burst.words[k]);
					si += ii;
					sq += qq;
					s2 += ii * ii + qq * qq;
				}
				const float cnt = (float)burst.count;
				const float mi = si / cnt, mq = sq / cnt;
				cur_pwr = (s2 / cnt) - (mi * mi + mq * mq);
			}
		}
		list[i].pwr = cur_pwr;
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	for (int i = 1; i < n; i++) {
		const nr_gscn_item_t key = list[i];
		int j = i - 1;
		while (j >= 0 && list[j].pwr < key.pwr) {
			list[j + 1] = list[j];
			j--;
		}
		list[j + 1] = key;
	}
	return n;
}

static int nr_timed_capture(enum esp_sdr_rate rate, uint64_t at_cyc, uint32_t period_ms,
			    int32_t ppb, struct esp_sdr_rx_burst *burst, uint64_t *t0_out)
{
	const uint64_t period = (uint64_t)((int64_t)((uint64_t)period_ms * SR_NR_CYC_MS) *
					   (1000000000LL + ppb) / 1000000000LL);
	if (period == 0ULL) return -EINVAL;
	for (int w = 0; w < 512 && at_cyc < sdr_cycles64() + 2ULL * SR_NR_CYC_MS; w++) {
		at_cyc += period;
	}
	const int64_t lead_us = (int64_t)(at_cyc - sdr_cycles64()) / 240LL - 1000LL;
	if (lead_us > 0) sdr_sleep_us((uint32_t)lead_us);
	return esp_sdr_rx_capture_at(rate, SR_WIN_SAMPS, burst, at_cyc, 3000U, t0_out);
}

static int nr_capture_slot_iq(enum esp_sdr_rate rate, uint64_t at_cyc, uint32_t period_ms,
			      int32_t ppb, struct esp_sdr_rx_burst *burst,
			      struct esp_sdr_rx_span *span, nr_iq_view_t *view, uint64_t *t0_out)
{
	if (rate == ESP_SDR_RATE_16MSPS) {
		if (nr_timed_capture(rate, at_cyc, period_ms, ppb, burst, t0_out) != 0) return -1;
		memset(view, 0, sizeof(*view));
		view->words[0]  = burst->words;
		view->counts[0] = (uint32_t)burst->count;
		view->n_segs    = 1u;
		view->total     = (uint32_t)burst->count;
		view->fs_hz     = 16e6f;
		return 0;
	}
	const uint64_t period = (uint64_t)((int64_t)((uint64_t)period_ms * SR_NR_CYC_MS) *
					   (1000000000LL + ppb) / 1000000000LL);
	if (period == 0ULL) return -1;
	for (int w = 0; w < 512 && at_cyc < sdr_cycles64() + 2ULL * SR_NR_CYC_MS; w++) {
		at_cyc += period;
	}
	const int64_t lead_us = (int64_t)(at_cyc - sdr_cycles64()) / 240LL - 1000LL;
	if (lead_us > 0) sdr_sleep_us((uint32_t)lead_us);
	if (esp_sdr_rx_capture_span_at(rate, ESP_SDR_RX_SPAN_MAX, at_cyc, 3000U, NULL, NULL, span) != 0) {
		return -1;
	}
	memset(view, 0, sizeof(*view));
	view->n_segs = span->segs;
	view->total  = span->count;
	view->fs_hz  = 40e6f;
	for (unsigned int s = 0u; s < span->segs && s < NR_MAX_SEGMENTS; s++) {
		view->words[s]  = span->seg[s].words;
		view->counts[s] = span->seg[s].count;
	}
	*t0_out = span->t0;
	return 0;
}

static void nr_try_sib1(int32_t ssb_khz, int band, int u_ssb, const nr_ssb_cell_t *cell,
			uint64_t t_pss, int32_t ppb, sdr_run_result_t *res)
{
	nr_coreset0_cfg_t c0;
	nr_ss0_occasion_t occ;
	if (!cell->mib || cell->kssb > 23 || t_pss == 0ULL) return;
	if (nr_coreset0_lookup(15 * u_ssb, cell->scs, cell->coreset0, &c0) != 0) return;
	if (nr_ss0_occasion(cell->ss0, cell->ssb_idx, cell->scs, c0.n_sym, &occ) != 0) return;
	const int l_ssb = nr_ssb_start_sym(band, u_ssb, cell->ssb_idx);
	if (l_ssb < 0 || c0.n_rb > 48) return;

	const int32_t f_c0_khz = nr_coreset0_center_khz(ssb_khz, 15 * u_ssb, cell->scs, cell->kssb, &c0);
	const int32_t bw_khz = (int32_t)c0.n_rb * 12 * cell->scs;
	const enum esp_sdr_rate rate = (bw_khz <= 11000) ? ESP_SDR_RATE_16MSPS : ESP_SDR_RATE_40MSPS;
	const float fs_hz = (rate == ESP_SDR_RATE_40MSPS) ? 40e6f : 16e6f;
	const size_t arena_bytes = (heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0)
					   ? 168000u : NR_SIB1_ARENA_MIN_BYTES;
	void *arena = alloc_prefer_psram(arena_bytes);
	if (!arena) return;

	if (rate == ESP_SDR_RATE_40MSPS) (void)esp_sdr_rx_set_lpf(0);
	const int trc = esp_sdr_set_freq_khz((uint32_t)f_c0_khz);
	if (trc == 0 || trc == -ERANGE) {
		const float lo_res = (float)esp_sdr_get_lo_residual_hz();
		const int sfn_delta = ((int)occ.sfn_mod2 - (cell->sfn & 1) + 2) & 1;
		const int slots_per_frame = (cell->scs == 30) ? 20 : 10;
		struct esp_sdr_rx_burst burst;
		struct esp_sdr_rx_span span;
		nr_iq_view_t view;
		for (int attempt = 0; attempt < 4; attempt++) {
			const int target_slot = occ.slot_n0 + (attempt & 1);
			if (target_slot >= slots_per_frame) continue;
			const int frame_step = sfn_delta + 2 * (attempt >> 1);
			const double dt_us = nr_slot_delta_us(cell->half, l_ssb, u_ssb, frame_step,
							      target_slot, cell->scs);
			uint64_t target_cyc = 0ULL;
			double slot_start_cyc = 0.0;
			nr_align_slot_cycles(t_pss, dt_us, 40.0, ppb, sdr_cycles64(),
					     &target_cyc, &slot_start_cyc);
			uint64_t t0 = 0ULL;
			if (nr_capture_slot_iq(rate, target_cyc, 20u, ppb,
					       &burst, &span, &view, &t0) != 0) {
				continue;
			}
			const double period_cyc = 20.0 * 240000.0 * (1.0 + (double)ppb * 1e-9);
			for (int k = 0; k < 16 && slot_start_cyc < (double)t0; k++) {
				slot_start_cyc += period_cyc;
			}
			nr_slot_params_t sp = {
				.pci = cell->pci,
				.scs_common = cell->scs,
				.slot_idx = target_slot,
				.dmrs_pos = cell->dmrs_pos,
				.first_sym_c0 = (attempt & 1) ? 0 : occ.first_sym,
				.freq_off_hz = cell->cfo_hz - lo_res,
				.slot_start_raw = (float)((slot_start_cyc - (double)t0) * ((double)fs_hz / 240e6)),
				.c0 = c0,
			};
			nr_sib1_result_t sres;
			if (nr_decode_sib1_slot(&view, &sp, arena, arena_bytes, &sres) == 0 && sres.ok) {
				res->nr_sib1++;
				if (sres.sib1.nplmn > 0) {
					res->sib1_mcc   = sres.sib1.plmn[0].mcc;
					res->sib1_mnc   = sres.sib1.plmn[0].mnc;
					res->sib1_mnc_d = sres.sib1.plmn[0].mnc_digits;
				}
				res->sib1_tac = sres.sib1.has_tac ? sres.sib1.tac : 0u;
				res->sib1_cid = sres.sib1.cell_id;
				printf("[NR] SIB1 PLMN=%03d-%0*d TAC=0x%06lx CID=0x%09llx AL=%d TBS=%d it=%d\n",
				       (int)res->sib1_mcc, (int)res->sib1_mnc_d, (int)res->sib1_mnc,
				       (unsigned long)res->sib1_tac, (unsigned long long)res->sib1_cid,
				       sres.dci.al, sres.tbs_bits, sres.ldpc_iters);
				break;
			}
		}
	}
	if (rate == ESP_SDR_RATE_40MSPS) (void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(arena);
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
		res->best_pss  = metric;
		res->best_khz  = khz;
		res->best_pci  = (int16_t)cell->pci;
		res->best_sfn  = (int16_t)(cell->mib ? cell->sfn : -1);
		res->best_kssb = (int16_t)(cell->mib ? cell->kssb : -1);
		res->best_snr  = cell->snr_db;
		res->best_cfo  = cell->cfo_hz;
	}
}

static bool nr_decode_cand(const struct esp_sdr_rx_burst *burst, uint64_t t0,
			   const nr_pss_cand_t *cand, int32_t khz, int band,
			   int u_ssb, float lo_res, float *dec_work,
			   sdr_run_result_t *res)
{
	nr_ssb_cell_t cell;
	uint64_t t0_cap = t0;
	const float hz_init = cand->cfo_hz + lo_res;
	int dr = nr_ssb_decode(burst->words, (int)burst->count, cand->pos_raw,
			       cand->nid2, hz_init, u_ssb, dec_work, &cell);
	const uint64_t t_pss_est = t0 + (uint64_t)cand->pos_raw * SR_NR_CYC_PER_RAW;
	const int32_t ppb = esp_sdr_get_freq_corr_ppb() -
			    (int32_t)lroundf(hz_init * 1e6f / (float)khz);
	if (!cell.mib) {
		for (int r = 0; r < 3 && !cell.mib; r++) {
			struct esp_sdr_rx_burst rb;
			uint64_t t0_r = 0ULL;
			if (nr_timed_capture(ESP_SDR_RATE_16MSPS,
					     t_pss_est - 5600ULL * SR_NR_CYC_PER_RAW,
					     20u, ppb, &rb, &t0_r) != 0) {
				continue;
			}
			nr_ssb_cell_t rc_cell;
			const int dr2 = nr_ssb_decode(rb.words, (int)rb.count, 5600,
						      cand->nid2, hz_init, u_ssb,
						      dec_work, &rc_cell);
			if (rc_cell.mib || (dr2 >= 1 && rc_cell.sss_metric > cell.sss_metric)) {
				cell = rc_cell;
				dr = dr2;
				t0_cap = t0_r;
			}
		}
	}
	if (dr >= 2 || (dr >= 1 && cell.sss_metric >= SR_NR_SSS_MIN)) {
		res->nr_cells++;
		if (cell.mib) res->nr_mib++;
		nr_record_cell(res, khz, cand->metric, &cell);
		printf("[NR] CELL %ld.%03ld MHz pci=%d mib=%d sfn=%d kssb=%d snr=%.1f cfo=%+.0f\n",
		       (long)(khz / 1000), (long)(khz % 1000), cell.pci,
		       cell.mib ? 1 : 0, cell.sfn, cell.kssb, cell.snr_db, cell.cfo_hz);
		if (cell.mib && cell.kssb <= 23) {
			const uint64_t t_pss_ref = t0_cap + (uint64_t)cell.pss_raw_pos * SR_NR_CYC_PER_RAW;
			nr_try_sib1(khz, band, u_ssb, &cell, t_pss_ref, ppb, res);
			return true;
		}
	}
	return false;
}

static void nr_probe_gscn(int32_t khz, int band, int u_ssb, float *pss_ref, float *pss_work,
			  float *dec_work, int64_t deadline_us, sdr_run_result_t *res)
{
	const int trc = esp_sdr_set_freq_khz((uint32_t)khz);
	if (trc != 0 && trc != -ERANGE) return;
	const float lo_res = (float)esp_sdr_get_lo_residual_hz();
	const uint64_t t_base = sdr_cycles64();
	const uint64_t step_cyc = (SR_NR_CYC_MS * 94ULL) / 100ULL;
	for (int b = 0; b < SR_NR_BURSTS && !time_expired(deadline_us); b++) {
		struct esp_sdr_rx_burst burst;
		uint64_t t0 = 0ULL;
		if (nr_timed_capture(ESP_SDR_RATE_16MSPS, t_base + (uint64_t)b * step_cyc,
				     20u, 0, &burst, &t0) != 0) {
			vTaskDelay(1);
			continue;
		}
		res->nr_pts++;
		nr_pss_hit_t hit;
		if (nr_ssb_pss_search(burst.words, (int)burst.count, lo_res, u_ssb, 4,
				      pss_ref, pss_work, &hit) != 0) {
			continue;
		}
		for (int k = 0; k < 3; k++) {
			const float m = hit.best[k].metric;
			nr_record_peak(res, khz, m);
			if (m < SR_NR_PSS_MIN) continue;
			if (nr_decode_cand(&burst, t0, &hit.best[k], khz, band,
					   u_ssb, lo_res, dec_work, res)) {
				return;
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
	nr_gscn_item_t *list = (nr_gscn_item_t *)alloc_prefer_psram(
		(size_t)SR_NR_MAX_GSCNS * sizeof(nr_gscn_item_t));
	if (!pss_ref || !pss_work || !dec_work || !list) {
		free(list); free(dec_work); free(pss_work); free(pss_ref);
		strncpy(res->reason, "nr_oom", sizeof(res->reason) - 1);
		return;
	}
	nr_ssb_pss_precompute(pss_ref);
	int first = 0, last = 0, step = 1, u_ssb = 1;
	nr_band_range(band, &first, &last, &step, &u_ssb);
	const int eff_band = band ? (int)band : 7;
	const int n_gscn = nr_build_ranked_gscns(first, last, step, list, SR_NR_MAX_GSCNS);
	printf("[NR] v3 sweep n%d: %d ranked GSCNs (%dkHz, %d cycle-locked bursts, exact-kHz + SIB1)\n",
	       eff_band, n_gscn, 15 * u_ssb, SR_NR_BURSTS);
	for (int i = 0; i < n_gscn && !time_expired(deadline_us); i++) {
		nr_probe_gscn(list[i].khz, eff_band, u_ssb, pss_ref, pss_work,
			      dec_work, deadline_us, res);
		vTaskDelay(1);
	}
	free(list); free(dec_work); free(pss_work); free(pss_ref);
	res->ok = (res->nr_pts > 0u) || res->ok;
	printf("[NR] Done: pts=%" PRIu32 " cells=%" PRIu32 " mib=%u sib1=%u best_pss=%.3f @ %ld kHz pci=%d\n",
	       res->nr_pts, res->nr_cells, (unsigned)res->nr_mib, (unsigned)res->nr_sib1,
	       (double)res->best_pss, (long)res->best_khz, (int)res->best_pci);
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
	printf("[DSN] sweeping 2290..2300 MHz + spacecraft catalog (DC-notched v1.1)...\n");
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

static void format_spectrum_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"3.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"spec\":{\"f0\":%u,\"step\":%u,\"n\":%u"
		",\"gain\":%d,\"locked\":%u,\"min\":%.1f,\"max\":%.1f,\"peaks\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		(unsigned)res->spec_f0, (unsigned)res->spec_step, (unsigned)res->spec_n,
		(int)res->spec_gain, (unsigned)res->spec_locked,
		(double)res->spec_min_db, (double)res->spec_max_db);
	for (uint8_t i = 0u; i < res->spec_pk_n && off < buf_len - 32; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s[%u,%.1f,%.1f]",
				i ? "," : "", (unsigned)res->spec_pk_mhz[i],
				(double)res->spec_pk_db[i], (double)res->spec_pk_snr[i]);
	}
	if (off < buf_len - 16) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "],\"hex\":\"");
	}
	for (uint16_t i = 0u; i < res->spec_n && off < buf_len - 6; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%02x",
				(unsigned)res->spec_q[i]);
	}
	if (off < buf_len - 4) {
		(void)snprintf(buf + off, (size_t)(buf_len - off), "\"}}");
	}
}

void sdr_format_result_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	if (buf_len <= 0) return;
	if (res->spec_n > 0u) {
		format_spectrum_json(res, buf, buf_len);
		return;
	}
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"3.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"l24_caps\":%" PRIu32 ",\"l24_pkts\":%" PRIu32
		",\"nr_pts\":%" PRIu32 ",\"nr_cells\":%" PRIu32 ",\"nr_mib\":%u,\"nr_sib1\":%u"
		",\"best_pss\":%.3f,\"best_khz\":%ld,\"best_pci\":%d,\"best_sfn\":%d"
		",\"best_kssb\":%d,\"best_snr\":%.1f,\"best_cfo\":%.0f"
		",\"did_caps\":%" PRIu32 ",\"did_hits\":%" PRIu32
		",\"sb_caps\":%" PRIu32 ",\"sb_hits\":%" PRIu32
		",\"sband_caps\":%" PRIu32 ",\"sband_hits\":%" PRIu32
		",\"dsn_caps\":%" PRIu32 ",\"dsn_hits\":%" PRIu32
		",\"dsn_pk_mhz\":%" PRIu32 ",\"dsn_pk_snr\":%.1f",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		res->l24_caps, res->l24_pkts,
		res->nr_pts, res->nr_cells, (unsigned)res->nr_mib, (unsigned)res->nr_sib1,
		(double)res->best_pss, (long)res->best_khz,
		(int)res->best_pci, (int)res->best_sfn, (int)res->best_kssb,
		(double)res->best_snr, (double)res->best_cfo,
		res->did_caps, res->did_hits,
		res->sb_caps, res->sb_hits,
		res->sband_caps, res->sband_hits,
		res->dsn_caps, res->dsn_hits,
		res->dsn_peak_mhz, (double)res->dsn_peak_snr);
	if (res->nr_sib1 > 0u && off < buf_len - 96) {
		off += snprintf(buf + off, (size_t)(buf_len - off),
				",\"sib1\":{\"mcc\":%d,\"mnc\":%d,\"mnc_d\":%u,\"tac\":%" PRIu32 ",\"cid\":\"0x%llx\"}",
				(int)res->sib1_mcc, (int)res->sib1_mnc, (unsigned)res->sib1_mnc_d,
				res->sib1_tac, (unsigned long long)res->sib1_cid);
	}
	if (off < buf_len - 32) {
		(void)snprintf(buf + off, (size_t)(buf_len - off),
			       ",\"usb\":%s,\"reason\":\"%s\"}",
			       res->usb ? "true" : "false", res->reason);
	}
}
