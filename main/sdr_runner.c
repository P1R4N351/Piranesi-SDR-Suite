/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Piranesi-SDR-Suite v4.0.0 receive-only runner:
 * NoRadar (40 MS/s passive cellular bistatic Range-Doppler radar + 4-port MIMO tomography),
 * NoChronos (multi-tower GPS-disciplined atomic clock metrology + universal FDD/TDD LTE MIB),
 * crystal-disciplined 3-GSCN grouped 5G NR SSB/MIB+SIB1, NoLoRa-2.4, NoDroneID,
 * NoShockBurst, NoSBand (CCSDS), NoDSN (DC-notched v1.1), and 810 MHz spectrum survey. */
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
#include "noradar.h"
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
#define SR_LTE_MAX_BUCKETS 300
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

typedef struct {
	uint32_t mhz;
	float pwr;
} lte_bucket_t;

typedef struct {
	int32_t khz;
	noradar_cell_t cell;
	uint64_t t_sf0_u0;
	int32_t ppb;
} lte_found_t;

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

static int set_fixed_spec_gain(int target)
{
	if (esp_sdr_rx_set_gain(target) == 0) return target;
	if (esp_sdr_rx_set_gain(SR_SPEC_GAIN_FB) == 0) return SR_SPEC_GAIN_FB;
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	return ESP_SDR_RX_GAIN_AUTO;
}

static noradar_lte_ws_t *alloc_lte_ws(void)
{
	noradar_lte_ws_t *lws = (noradar_lte_ws_t *)alloc_prefer_psram(sizeof(*lws));
	if (!lws) return NULL;
	memset(lws, 0, sizeof(*lws));
	/* Place the two hottest 1024-pt FFT arrays (16 KiB) in zero-wait-state internal SRAM. */
	lws->fast_work = (float *)heap_caps_malloc(2048U * sizeof(float),
						   MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	lws->fast_xc = (float *)heap_caps_malloc(2048U * sizeof(float),
						 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	noradar_lte_init(lws);
	return lws;
}

static void free_lte_ws(noradar_lte_ws_t *lws)
{
	if (!lws) return;
	free(lws->fast_xc);
	free(lws->fast_work);
	free(lws);
}

static int lock_optimal_rx_gain(uint32_t mhz, int lpf_code, float *rms_out)
{
	static const int gains[4] = { 52, 48, 44, 40 };
	(void)esp_sdr_rx_set_lpf(lpf_code);
	(void)esp_sdr_set_freq(mhz);
	float last_rms = 0.0f;
	for (int i = 0; i < 4; i++) {
		if (esp_sdr_rx_set_gain(gains[i]) != 0) continue;
		struct esp_sdr_rx_burst burst = {0};
		if (esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, 2048u, &burst, 0u, 0u, NULL) != 0 ||
		    !burst.words || burst.count < 256u) {
			continue;
		}
		float si = 0.0f, sq = 0.0f, s2 = 0.0f;
		int max_abs = 0;
		for (size_t k = 0u; k < burst.count; k++) {
			const int ii = (int)esp_sdr_rx_i(burst.words[k]);
			const int qq = (int)esp_sdr_rx_q(burst.words[k]);
			const int ai = (ii < 0) ? -ii : ii;
			const int aq = (qq < 0) ? -qq : qq;
			if (ai > max_abs) max_abs = ai;
			if (aq > max_abs) max_abs = aq;
			si += (float)ii;
			sq += (float)qq;
			s2 += (float)(ii * ii + qq * qq);
		}
		const float cnt = (float)burst.count;
		const float mi = si / cnt, mq = sq / cnt;
		const float var = (s2 / cnt) - (mi * mi + mq * mq);
		const float rms = (var > 0.0f) ? sqrtf(var) : 0.0f;
		last_rms = rms;
		if (max_abs < 180 && rms <= 28.0f) {
			if (rms_out) *rms_out = rms;
			return gains[i];
		}
	}
	(void)esp_sdr_rx_set_gain(36);
	if (rms_out) *rms_out = last_rms;
	return 36;
}

static int sub_of_mhz(uint32_t mhz)
{
	if (mhz < 2050u) return 0;
	if (mhz < 2280u) return 1;
	if (mhz < 2420u) return 2;
	return 3;
}

static float measure_dcn_pwr_16m(uint32_t mhz, const float *hann256, float *fft256)
{
	if (mhz >= 2256u && mhz <= 2376u && (mhz % 24u) == 0u) {
		return -96.0f; /* Blank internal 24.0 MHz crystal clock harmonic comb. */
	}
	const int trc = esp_sdr_set_freq(mhz);
	if (trc != 0 && trc != -ERANGE) return -96.0f;
	struct esp_sdr_rx_burst burst = {0};
	if (esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, 1024u, &burst, 0u, 0u, NULL) != 0 ||
	    !burst.words || burst.count < 1024u) {
		return -96.0f;
	}
	float acc = 0.0f;
	for (int s = 0; s < 4; s++) {
		const size_t base = (size_t)s * 256u;
		float si = 0.0f, sq = 0.0f;
		for (int k = 0; k < 256; k++) {
			si += (float)esp_sdr_rx_i(burst.words[base + (size_t)k]);
			sq += (float)esp_sdr_rx_q(burst.words[base + (size_t)k]);
		}
		const float mi = si / 256.0f, mq = sq / 256.0f;
		for (int k = 0; k < 256; k++) {
			const float ii = (float)esp_sdr_rx_i(burst.words[base + (size_t)k]) - mi;
			const float qq = (float)esp_sdr_rx_q(burst.words[base + (size_t)k]) - mq;
			fft256[2 * k] = ii * hann256[k];
			fft256[2 * k + 1] = qq * hann256[k];
		}
		noradar_fft_radix2(fft256, 256, -1);
		/* Inner +-1 MHz bins (62.5 kHz/bin) excluding DC bin 0 and +/-1. */
		for (int k = 2; k <= 16; k++) {
			acc += fft256[2 * k] * fft256[2 * k] + fft256[2 * k + 1] * fft256[2 * k + 1];
		}
		for (int k = 240; k <= 254; k++) {
			acc += fft256[2 * k] * fft256[2 * k] + fft256[2 * k + 1] * fft256[2 * k + 1];
		}
	}
	const float pwr = (acc / 4.0f) / (256.0f * 256.0f * 0.375f * 262144.0f);
	return 10.0f * log10f(pwr + 1e-12f);
}

static float measure_ac_pwr_16m(uint32_t mhz)
{
	const int trc = esp_sdr_set_freq(mhz);
	if (trc != 0 && trc != -ERANGE) return -120.0f;
	struct esp_sdr_rx_burst burst = {0};
	if (esp_sdr_rx_capture_at(ESP_SDR_RATE_16MSPS, 2048u, &burst, 0u, 0u, NULL) != 0 ||
	    !burst.words || burst.count < 256u) {
		return -120.0f;
	}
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
	return (s2 / cnt) - (mi * mi + mq * mq);
}

static int timed_capture_burst(enum esp_sdr_rate rate, size_t count, uint64_t at_cyc,
			       uint32_t period_ms, int32_t ppb,
			       struct esp_sdr_rx_burst *burst, uint64_t *t0_out)
{
	const uint64_t period = (uint64_t)((int64_t)((uint64_t)period_ms * SR_NR_CYC_MS) *
					   (1000000000LL + ppb) / 1000000000LL);
	if (period == 0ULL) return -EINVAL;
	for (int w = 0; w < 512 && at_cyc < sdr_cycles64() + 2ULL * SR_NR_CYC_MS; w++) {
		at_cyc += period;
	}
	const int64_t lead_us = (int64_t)(at_cyc - sdr_cycles64()) / 240LL - 1000LL;
	if (lead_us > 0) sdr_sleep_us((uint32_t)lead_us);
	return esp_sdr_rx_capture_at(rate, count, burst, at_cyc, 4000U, t0_out);
}

static int32_t cfo_to_ppb(int32_t cur_ppb, float cfo_hz, int32_t khz)
{
	if (khz <= 0) return cur_ppb;
	return cur_ppb - (int32_t)lroundf(cfo_hz * 1e6f / (float)khz);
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
	res->spec_gain   = (int16_t)set_fixed_spec_gain(SR_SPEC_GAIN_PRI);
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
	printf("[SPEC] Done: n=%u locked=%u min=%.1f max=%.1f\n",
	       (unsigned)res->spec_n, (unsigned)res->spec_locked,
	       (double)res->spec_min_db, (double)res->spec_max_db);
}

/* ---- NoChronos: Universal FDD+TDD LTE Cell Search, MIB Decode & Atomic Clock Metrology ---- */

static bool lte_verify_40m(noradar_lte_ws_t *lws, uint64_t t_pss, int nid2,
			   int32_t khz, float cfo_hz)
{
	if (esp_sdr_set_freq_khz((uint32_t)khz) != 0 && esp_sdr_set_freq((uint32_t)((khz + 500) / 1000)) != 0) {
		return true;
	}
	vTaskDelay(pdMS_TO_TICKS(2));
	struct esp_sdr_rx_burst burst = {0};
	uint64_t t0 = 0ULL;
	const uint64_t lead_cyc = 180ULL * 240ULL;
	if (timed_capture_burst(ESP_SDR_RATE_40MSPS, SR_WIN_SAMPS, t_pss - lead_cyc,
				5u, 0, &burst, &t0) != 0) {
		return true;
	}
	const int m = noradar_mix_decim(burst.words, (int)burst.count, 40, 0, 0.0f, lws->x0, 512);
	if (m < NORADAR_PSS_LEN_1M + 4) return true;
	return noradar_pss_peak(lws, lws->x0, m, nid2, cfo_hz) >= 0.20f;
}

static bool lte_probe_mib(noradar_lte_ws_t *lws, int32_t khz, uint64_t t_pss,
			  noradar_cell_t *cell, uint64_t *t_sf0_out, int32_t *ppb_out,
			  sdr_run_result_t *res)
{
	const int32_t cur_ppb = esp_sdr_get_freq_corr_ppb();
	const int32_t ppb = cfo_to_ppb(cur_ppb, cell->cfo_hz, khz);
	(void)esp_sdr_set_freq_corr_ppb(ppb);
	const int trc = esp_sdr_set_freq_khz((uint32_t)khz);
	if (trc != 0 && trc != -ERANGE) {
		(void)esp_sdr_set_freq_corr_ppb(cur_ppb);
		return false;
	}
	vTaskDelay(pdMS_TO_TICKS(2));
	const float lo_res = (float)esp_sdr_get_lo_residual_hz();
	const uint64_t to_pbch = noradar_pss_to_pbch_cyc(cell->layout, cell->sf);
	const uint64_t pbch_cyc = t_pss + to_pbch;
	const uint64_t lead_raw = 4000ULL; /* 250 us before slot 1 sym 0 useful start */
	for (int att = 0; att < 6; att++) {
		struct esp_sdr_rx_burst burst = {0};
		uint64_t t0 = 0ULL;
		if (timed_capture_burst(ESP_SDR_RATE_16MSPS, SR_WIN_SAMPS,
					pbch_cyc - lead_raw * SR_NR_CYC_PER_RAW,
					10u, ppb, &burst, &t0) != 0) {
			continue;
		}
		int64_t exp_pbch = (int64_t)pbch_cyc;
		while (exp_pbch < (int64_t)t0) exp_pbch += (int64_t)NORADAR_FRAME_10MS_CYC;
		int nom_u0 = (int)((exp_pbch - (int64_t)t0 - 2100LL) / (int64_t)SR_NR_CYC_PER_RAW);
		if (nom_u0 < 400 || nom_u0 > 11000) nom_u0 = (int)lead_raw;
		if (res) res->lte_mib_tries++;
		if (noradar_decode_mib_16m(lws, burst.words, (int)burst.count,
					   nom_u0, cell->pci, -lo_res, cell)) {
			if (t_sf0_out) {
				*t_sf0_out = t0 + 2100ULL +
					     (uint64_t)cell->pbch_u0_exact * SR_NR_CYC_PER_RAW +
					     NORADAR_PBCH_TO_NEXT_SF0_CYC;
			}
			if (ppb_out) *ppb_out = ppb;
			return true;
		}
	}
	(void)esp_sdr_set_freq_corr_ppb(cur_ppb);
	return false;
}

static int lte_scan_mhz_window(noradar_lte_ws_t *lws, uint32_t mhz, int shifts,
			       lte_found_t *out, int out_n, int out_max,
			       uint16_t *pts_acc, int64_t deadline_us,
			       sdr_run_result_t *res)
{
	const int trc = esp_sdr_set_freq(mhz);
	if (trc != 0 && trc != -ERANGE) return out_n;
	vTaskDelay(pdMS_TO_TICKS(1));
	float lo_res_mhz = (float)esp_sdr_get_lo_residual_hz();
	const uint64_t t_ref = sdr_cycles64();
	int32_t orig_ppb = esp_sdr_get_freq_corr_ppb();
	int cur_shifts = (orig_ppb != 0 && out_n > 0) ? 2 : shifts;
	const int prev_out_n = out_n;
	float bucket_max_pss = 0.0f;

	for (int b = 0; b < 6 && out_n < out_max && !time_expired(deadline_us); b++) {
		struct esp_sdr_rx_burst burst = {0};
		uint64_t t0 = 0ULL;
		if (timed_capture_burst(ESP_SDR_RATE_16MSPS, SR_WIN_SAMPS,
					t_ref + (uint64_t)b * ((17ULL * SR_NR_CYC_MS) / 20ULL),
					5u, 0, &burst, &t0) != 0) {
			continue;
		}
		if (pts_acc) (*pts_acc)++;
		static const int32_t off_khz[10] = { -400, -300, -200, -100, 0, 100, 200, 300, 400, 500 };
		for (int oi = 0; oi < 10 && out_n < out_max && !time_expired(deadline_us); oi++) {
			noradar_cell_t cands[2];
			const int nf = noradar_identify_16m(lws, burst.words, (int)burst.count,
							    (float)off_khz[oi] * 1000.0f,
							    cur_shifts, cands, 2);
			if (lws->last_best_pss > bucket_max_pss) bucket_max_pss = lws->last_best_pss;
			if (res && lws->last_best_pss > res->lte_best_pss) {
				res->lte_best_pss = lws->last_best_pss;
				if (nf == 0 && res->lte_sss_hits == 0u) {
					res->lte_best_khz = (int32_t)mhz * 1000 + off_khz[oi];
				}
			}
			for (int k = 0; k < nf && out_n < out_max; k++) {
				const float total_off_hz = cands[k].cfo_hz + lo_res_mhz;
				if (fabsf(total_off_hz - (float)off_khz[oi] * 1000.0f) > 55000.0f) {
					continue;
				}
				const int32_t raster_100k = (int32_t)lroundf(total_off_hz / 100000.0f) * 100;
				const int32_t cell_khz = (int32_t)mhz * 1000 + raster_100k;
				cands[k].cfo_hz = total_off_hz - (float)raster_100k * 1000.0f;
				if (res) {
					res->lte_sss_hits++;
					if (cands[k].sss_metric > res->lte_best_sss) {
						res->lte_best_sss = cands[k].sss_metric;
						res->lte_best_pss = cands[k].pss_metric;
						res->lte_best_khz = cell_khz;
						res->lte_best_pci = (int16_t)cands[k].pci;
					}
				}
				bool dup = false;
				for (int j = 0; j < out_n; j++) {
					if (out[j].cell.pci == cands[k].pci &&
					    labs(out[j].khz - cell_khz) <= 500) {
						dup = true;
						break;
					}
				}
				if (dup) continue;
				const uint64_t t_pss = t0 + (uint64_t)cands[k].pss_raw_pos * SR_NR_CYC_PER_RAW;
				if (!lte_verify_40m(lws, t_pss, cands[k].nid2, cell_khz, 0.0f)) {
					continue;
				}
				if (res) res->lte_v40_hits++;
				uint64_t t_sf0 = 0ULL;
				int32_t ppb = orig_ppb;
				const bool mib_ok = lte_probe_mib(lws, cell_khz, t_pss, &cands[k],
								  &t_sf0, &ppb, res);
				const bool retain_sss = (!mib_ok && cands[k].sss_metric >= 0.30f);
				if (mib_ok || retain_sss) {
					if (retain_sss) {
						cands[k].mib_ok = false;
						cands[k].sfn = -1;
						cands[k].nprb = 0;
						cands[k].ports = 0;
						ppb = cfo_to_ppb(orig_ppb, cands[k].cfo_hz, cell_khz);
						t_sf0 = t_pss + noradar_pss_to_pbch_cyc(cands[k].layout, cands[k].sf) +
							NORADAR_PBCH_TO_NEXT_SF0_CYC;
					}
					out[out_n].khz = cell_khz;
					out[out_n].cell = cands[k];
					out[out_n].t_sf0_u0 = t_sf0;
					out[out_n].ppb = ppb;
					out_n++;
					if (mib_ok || (cands[k].sss_metric >= 0.42f && labs(ppb) <= 25000)) {
						(void)esp_sdr_set_freq_corr_ppb(ppb);
						orig_ppb = ppb;
						cur_shifts = 2;
					}
					printf("[LTE] CELL %ld.%03ld MHz PCI=%d %s %dPRB %dP SFN=%d SNR=%.1f ppb=%ld%s\n",
					       (long)(cell_khz / 1000), (long)(cell_khz % 1000),
					       cands[k].pci,
					       (cands[k].layout == NORADAR_TDD_NORMAL) ? "TDD" : "FDD",
					       cands[k].nprb, cands[k].ports, cands[k].sfn,
					       (double)cands[k].snr_db, (long)ppb,
					       mib_ok ? "" : " (SSS+40M)");
				}
			}
		}
		/* Return to original whole-MHz tune if MIB probe moved it. */
		(void)esp_sdr_set_freq(mhz);
		lo_res_mhz = (float)esp_sdr_get_lo_residual_hz();
		vTaskDelay(1);
		if (out_n > prev_out_n) break;
		if (b == 2 && bucket_max_pss < 0.17f) break;
	}
	return out_n;
}

static void sort_buckets_desc(lte_bucket_t *arr, int n)
{
	for (int i = 1; i < n; i++) {
		const lte_bucket_t key = arr[i];
		int j = i - 1;
		while (j >= 0 && arr[j].pwr < key.pwr) {
			arr[j + 1] = arr[j];
			j--;
		}
		arr[j + 1] = key;
	}
}

static int build_lte_buckets(uint16_t band, lte_bucket_t *list, int max_n)
{
	static const uint32_t ranges[4][2] = {
		{ 1930u, 1995u }, /* B2/B25 */
		{ 2110u, 2200u }, /* B66/B4 */
		{ 2350u, 2360u }, /* B30 */
		{ 2500u, 2651u }, /* B38/B41/B7 */
	};
	lte_bucket_t sub[4][160];
	float smooth[160];
	static const float tri_w[9] = { 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 4.0f, 3.0f, 2.0f, 1.0f };
	float *hann256 = (float *)alloc_prefer_internal(256U * sizeof(float));
	float *fft256 = (float *)alloc_prefer_internal(512U * sizeof(float));
	if (hann256) {
		for (int k = 0; k < 256; k++) {
			hann256[k] = 0.5f - 0.5f * cosf((float)(SR_TWO_PI * (double)k / 256.0));
		}
	}
	int sn[4] = { 0, 0, 0, 0 };
	int total_sc = 0;
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	(void)set_fixed_spec_gain(SR_SPEC_GAIN_PRI);
	for (int r = 0; r < 4; r++) {
		if (band == 2u && r != 0) continue;
		if (band == 66u && r != 1) continue;
		if ((band == 41u || band == 7u) && r != 3) continue;
		const uint32_t f0 = (band == 7u) ? 2620u : ranges[r][0];
		const uint32_t f1 = (band == 41u) ? 2620u : ranges[r][1];
		for (uint32_t mhz = f0; mhz <= f1 && sn[r] < 160; mhz += 1u) {
			sub[r][sn[r]].mhz = mhz;
			sub[r][sn[r]].pwr = (hann256 && fft256)
						    ? measure_dcn_pwr_16m(mhz, hann256, fft256)
						    : measure_ac_pwr_16m(mhz);
			sn[r]++;
			total_sc++;
			if ((total_sc & 15) == 0) vTaskDelay(1);
		}
		/* 9-MHz triangular centroid filter so flat-top OFDM carriers rank at center frequency. */
		for (int i = 0; i < sn[r]; i++) {
			float acc = 0.0f;
			for (int k = -4; k <= 4; k++) {
				int idx = i + k;
				if (idx < 0) idx = 0;
				if (idx >= sn[r]) idx = sn[r] - 1;
				acc += tri_w[k + 4] * sub[r][idx].pwr;
			}
			smooth[i] = acc / 25.0f;
		}
		for (int i = 0; i < sn[r]; i++) sub[r][i].pwr = smooth[i];
		sort_buckets_desc(sub[r], sn[r]);
	}
	free(fft256);
	free(hann256);
	int n = 0;
	if (band != 0u) {
		for (int r = 0; r < 4; r++) {
			for (int i = 0; i < sn[r] && n < max_n; i++) list[n++] = sub[r][i];
		}
		return n;
	}
	/* 3-way round-robin across B66, B38/B41/B7, B2 (append B30 after top 45 so clock comb never starves scan). */
	static const int order[3] = { 1, 3, 0 };
	for (int i = 0; i < 15 && n < max_n; i++) {
		for (int k = 0; k < 3 && n < max_n; k++) {
			const int r = order[k];
			if (i < sn[r]) list[n++] = sub[r][i];
		}
	}
	for (int i = 0; i < sn[2] && n < max_n; i++) list[n++] = sub[2][i];
	for (int i = 15; i < 160 && n < max_n; i++) {
		for (int k = 0; k < 3 && n < max_n; k++) {
			const int r = order[k];
			if (i < sn[r]) list[n++] = sub[r][i];
		}
	}
	return n;
}

static void compute_chronos_stats(sdr_run_result_t *res, int32_t first_ppb,
				  int64_t t_first_us, int32_t last_ppb, int64_t t_last_us)
{
	if (res->lte_n == 0u) return;
	double sum = 0.0;
	for (uint8_t i = 0u; i < res->lte_n; i++) sum += (double)res->lte_cells[i].ppb;
	const double mean = sum / (double)res->lte_n;
	double var = 0.0;
	for (uint8_t i = 0u; i < res->lte_n; i++) {
		const double d = (double)res->lte_cells[i].ppb - mean;
		var += d * d;
	}
	res->chronos_mean_ppb = (int32_t)llround(mean);
	res->chronos_std_ppb = (res->lte_n > 1u) ? (float)sqrt(var / (double)(res->lte_n - 1u)) : 0.0f;
	res->xtal_ppb = res->chronos_mean_ppb;
	const double dt_s = (double)(t_last_us - t_first_us) * 1e-6;
	if (dt_s > 2.0) {
		res->chronos_drift_ppb_s = (float)((double)(last_ppb - first_ppb) / dt_s);
	}
}

void sdr_run_lte_chronos(int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "lte_init_fail", sizeof(res->reason) - 1);
		return;
	}
	noradar_lte_ws_t *lws = alloc_lte_ws();
	lte_bucket_t *buckets = (lte_bucket_t *)alloc_prefer_psram(
		(size_t)SR_LTE_MAX_BUCKETS * sizeof(lte_bucket_t));
	lte_found_t *found = (lte_found_t *)alloc_prefer_psram(
		(size_t)SDR_LTE_MAX_CELLS * sizeof(lte_found_t));
	if (!lws || !buckets || !found) {
		free(found); free(buckets); free_lte_ws(lws);
		strncpy(res->reason, "lte_oom", sizeof(res->reason) - 1);
		return;
	}
	res->chronos_active = 1u;
	res->lte_n = 0u;
	res->lte_pts = 0u;
	res->lte_best_pci = -1;

	const int nb = build_lte_buckets(0u, buckets, SR_LTE_MAX_BUCKETS);
	const int top_k = (nb < 60) ? nb : 60;
	int sub_gain[4] = { -1, -1, -1, -1 };
	int cur_sub = -1;
	int nf = 0;
	int64_t t_first_us = 0LL, t_last_us = 0LL;
	int32_t first_ppb = 0, last_ppb = 0;
	printf("[CHRONOS] Interleaved %d LTE buckets, probing top %d (universal FDD+TDD)...\n", nb, top_k);
	for (int i = 0; i < top_k && nf < (int)SDR_LTE_MAX_CELLS && !time_expired(deadline_us); i++) {
		bool in_known = false;
		const int32_t cand_khz = (int32_t)buckets[i].mhz * 1000;
		for (int j = 0; j < nf; j++) {
			if (found[j].cell.nprb >= 25 &&
			    labs(cand_khz - found[j].khz) <= (int32_t)found[j].cell.nprb * 85) {
				in_known = true;
				break;
			}
		}
		if (in_known) continue;
		const int s = sub_of_mhz(buckets[i].mhz);
		if (s != cur_sub) {
			if (sub_gain[s] < 0) {
				float rms = 0.0f;
				sub_gain[s] = lock_optimal_rx_gain(buckets[i].mhz, ESP_SDR_RX_LPF_AUTO, &rms);
				if (rms > res->lte_rms) {
					res->lte_rms = rms;
					res->lte_gain = (int16_t)sub_gain[s];
				}
			} else {
				(void)esp_sdr_rx_set_gain(sub_gain[s]);
			}
			cur_sub = s;
		}
		const int prev = nf;
		const int shifts = (nf > 0) ? 2 : 11;
		nf = lte_scan_mhz_window(lws, buckets[i].mhz, shifts, found, nf,
					 (int)SDR_LTE_MAX_CELLS, &res->lte_pts, deadline_us, res);
		if (prev == 0 && nf > 0) {
			t_first_us = esp_timer_get_time();
			first_ppb = found[0].ppb;
		}
		if (nf > prev) {
			t_last_us = esp_timer_get_time();
			last_ppb = found[nf - 1].ppb;
		}
		vTaskDelay(1);
	}
	/* Two-gain fallback: if linear lock found 0 cells, retry top 25 buckets at NoModem gain=40. */
	if (nf == 0 && !time_expired(deadline_us)) {
		(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
		(void)esp_sdr_rx_set_gain(40);
		res->lte_gain = 40;
		const int fb_k = (nb < 25) ? nb : 25;
		for (int i = 0; i < fb_k && nf < (int)SDR_LTE_MAX_CELLS && !time_expired(deadline_us); i++) {
			const int prev = nf;
			nf = lte_scan_mhz_window(lws, buckets[i].mhz, 11, found, nf,
						 (int)SDR_LTE_MAX_CELLS, &res->lte_pts, deadline_us, res);
			if (prev == 0 && nf > 0) {
				t_first_us = esp_timer_get_time();
				first_ppb = found[0].ppb;
			}
			if (nf > prev) {
				t_last_us = esp_timer_get_time();
				last_ppb = found[nf - 1].ppb;
			}
			vTaskDelay(1);
		}
	}
	for (int i = 0; i < nf; i++) {
		sdr_lte_entry_t *e = &res->lte_cells[i];
		e->khz = found[i].khz;
		e->pci = (int16_t)found[i].cell.pci;
		e->tdd = (found[i].cell.layout == NORADAR_TDD_NORMAL ||
			  found[i].cell.layout == NORADAR_TDD_EXT) ? 1u : 0u;
		e->nprb = (uint8_t)found[i].cell.nprb;
		e->ports = (uint8_t)found[i].cell.ports;
		e->sfn = (int16_t)found[i].cell.sfn;
		e->snr_db = found[i].cell.snr_db;
		e->ppb = found[i].ppb;
	}
	res->lte_n = (uint8_t)nf;
	compute_chronos_stats(res, first_ppb, t_first_us, last_ppb, t_last_us);
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(found); free(buckets); free_lte_ws(lws);
	res->ok = (res->lte_pts > 0u) || res->ok;
	printf("[CHRONOS] Done: cells=%u mean_ppb=%ld std=%.1f drift=%.2f ppb/s\n",
	       (unsigned)res->lte_n, (long)res->chronos_mean_ppb,
	       (double)res->chronos_std_ppb, (double)res->chronos_drift_ppb_s);
}

/* ---- NoRadar: 40 MS/s Passive Cellular Bistatic Range-Doppler Radar & 4-Port MIMO ---- */

static uint16_t capture_radar_cpi(noradar_pulse_t *pulses, uint16_t max_p,
				  noradar_mimo_aux_t *mimo, uint16_t max_mimo,
				  uint64_t t_sf0_u0, int32_t ppb,
				  float *prf_out, int64_t deadline_us)
{
	/* Use 5.0 ms PRI (200 Hz PRF, hits sf0 ns=0 and sf5 ns=10 -> DL on both FDD & TDD). */
	uint32_t period_ms = 5u;
	uint64_t period_cyc = (uint64_t)((int64_t)((uint64_t)period_ms * SR_NR_CYC_MS) *
					 (1000000000LL + ppb) / 1000000000LL);
	const uint64_t lead_cyc = (uint64_t)NORADAR_LEAD_40M * 6ULL; /* 25 us @ 240 MHz */
	uint64_t next_cyc = t_sf0_u0 - lead_cyc;
	for (int w = 0; w < 1024 && next_cyc < sdr_cycles64() + 2ULL * SR_NR_CYC_MS; w++) {
		next_cyc += period_cyc * 2ULL; /* start cleanly on an even frame sf0 (ns=0) */
	}
	uint16_t got = 0U;
	int drops = 0;
	for (uint16_t m = 0U; m < max_p && !time_expired(deadline_us); m++) {
		if (next_cyc < sdr_cycles64() + 120000ULL) {
			/* Fallback to 10 ms PRI if copy latency exceeded 5 ms. */
			if (m == 0U || (drops > 4 && period_ms == 5u)) {
				period_ms = 10u;
				period_cyc = (uint64_t)((int64_t)((uint64_t)period_ms * SR_NR_CYC_MS) *
							(1000000000LL + ppb) / 1000000000LL);
			}
			for (int w = 0; w < 64 && next_cyc < sdr_cycles64() + 240000ULL; w++) {
				next_cyc += period_cyc;
			}
		}
		const int64_t lead_us = (int64_t)(next_cyc - sdr_cycles64()) / 240LL - 800LL;
		if (lead_us > 0) sdr_sleep_us((uint32_t)lead_us);
		struct esp_sdr_rx_burst burst = {0};
		uint64_t t0 = 0ULL;
		if (esp_sdr_rx_capture_at(ESP_SDR_RATE_40MSPS, SR_WIN_SAMPS, &burst,
					  next_cyc, 15000U, &t0) != 0 ||
		    burst.count < NORADAR_S4_OFF + NORADAR_S4_LEN) {
			drops++;
			next_cyc += period_cyc;
			continue;
		}
		memcpy(pulses[got].s0, burst.words, (size_t)NORADAR_S0_LEN * sizeof(uint32_t));
		memcpy(pulses[got].s4, burst.words + NORADAR_S4_OFF,
		       (size_t)NORADAR_S4_LEN * sizeof(uint32_t));
		pulses[got].timing_err_cyc = (int32_t)((int64_t)t0 - (int64_t)next_cyc);
		if (mimo && got < max_mimo) {
			memcpy(mimo[got].s1, burst.words + NORADAR_S1_OFF,
			       (size_t)NORADAR_S1_LEN * sizeof(uint32_t));
		}
		got++;
		next_cyc += period_cyc;
	}
	if (prf_out) *prf_out = 1000.0f / (float)period_ms;
	return got;
}

void sdr_run_noradar(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "radar_init_fail", sizeof(res->reason) - 1);
		return;
	}
	noradar_lte_ws_t *lws = alloc_lte_ws();
	lte_bucket_t *buckets = (lte_bucket_t *)alloc_prefer_psram(160U * sizeof(lte_bucket_t));
	lte_found_t *found = (lte_found_t *)alloc_prefer_psram(6U * sizeof(lte_found_t));
	if (!lws || !buckets || !found) {
		free(found); free(buckets); free_lte_ws(lws);
		strncpy(res->reason, "radar_oom_init", sizeof(res->reason) - 1);
		return;
	}
	res->radar_active = 1u;
	res->radar_pci = -1;
	res->lte_best_pci = -1;

	const int nb = build_lte_buckets(band, buckets, 160);
	const uint32_t ref_mhz = (nb > 0) ? buckets[0].mhz
					  : ((band == 2u) ? 1940u : (band == 66u) ? 2132u : 2605u);
	res->lte_gain = (int16_t)lock_optimal_rx_gain(ref_mhz, ESP_SDR_RX_LPF_AUTO, &res->lte_rms);
	const int top_k = (nb < 24) ? nb : 24;
	int nf = 0;
	for (int i = 0; i < top_k && nf < 6 && !time_expired(deadline_us); i++) {
		nf = lte_scan_mhz_window(lws, buckets[i].mhz, (nf > 0) ? 2 : 11,
					 found, nf, 6, &res->lte_pts, deadline_us, res);
		if (nf >= 1 && found[nf - 1].cell.mib_ok && found[nf - 1].cell.nprb >= 75) break;
	}
	free(buckets); free_lte_ws(lws);
	if (nf == 0) {
		(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
		(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
		free(found);
		res->ok = true;
		strncpy(res->reason, "no_lte_illuminator", sizeof(res->reason) - 1);
		printf("[NORADAR] No MIB-verified LTE illuminator found on band %u\n", (unsigned)band);
		return;
	}
	/* Choose MIB-verified first, then widest bandwidth, then strongest SNR illuminator. */
	int best = 0;
	for (int i = 1; i < nf; i++) {
		const bool better_mib = found[i].cell.mib_ok && !found[best].cell.mib_ok;
		const bool same_mib = found[i].cell.mib_ok == found[best].cell.mib_ok;
		if (better_mib ||
		    (same_mib && (found[i].cell.nprb > found[best].cell.nprb ||
				  (found[i].cell.nprb == found[best].cell.nprb &&
				   found[i].cell.snr_db > found[best].cell.snr_db)))) {
			best = i;
		}
	}
	const lte_found_t ill = found[best];
	free(found);

	res->radar_khz = ill.khz;
	res->radar_pci = (int16_t)ill.cell.pci;
	res->radar_tdd = (ill.cell.layout == NORADAR_TDD_NORMAL ||
			  ill.cell.layout == NORADAR_TDD_EXT) ? 1u : 0u;
	res->radar_ppb = ill.ppb;
	res->xtal_ppb = ill.ppb;

	/* Allocate 128-pulse PSRAM buffer (graceful fallback to 64 or 32). */
	uint16_t target_p = 128U;
	noradar_pulse_t *pulses = (noradar_pulse_t *)heap_caps_malloc(
		(size_t)target_p * sizeof(noradar_pulse_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (!pulses) {
		target_p = 64U;
		pulses = (noradar_pulse_t *)heap_caps_malloc(
			(size_t)target_p * sizeof(noradar_pulse_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	}
	if (!pulses) {
		target_p = 32U;
		pulses = (noradar_pulse_t *)alloc_prefer_psram((size_t)target_p * sizeof(noradar_pulse_t));
	}
	noradar_mimo_aux_t *mimo = (noradar_mimo_aux_t *)alloc_prefer_psram(
		(size_t)NORADAR_MIMO_PULSES * sizeof(noradar_mimo_aux_t));
	noradar_pbr_ws_t *pws = (noradar_pbr_ws_t *)alloc_prefer_psram(sizeof(*pws));
	if (!pulses || !pws) {
		free(pws); free(mimo); free(pulses);
		strncpy(res->reason, "radar_oom_cpi", sizeof(res->reason) - 1);
		return;
	}

	(void)esp_sdr_set_freq_corr_ppb(ill.ppb);
	res->radar_gain = (int16_t)lock_optimal_rx_gain((uint32_t)(ill.khz / 1000), 12, NULL);
	(void)esp_sdr_set_freq_khz((uint32_t)ill.khz);
	vTaskDelay(pdMS_TO_TICKS(2));
	const float lo_res = (float)esp_sdr_get_lo_residual_hz();
	/* Calibrate 40 MS/s trigger-to-sample bias on one full subframe capture. */
	uint64_t t_sf0_cal = ill.t_sf0_u0;
	{
		const uint64_t lead_cyc = (uint64_t)NORADAR_LEAD_40M * 6ULL;
		uint64_t at_cal = ill.t_sf0_u0 - lead_cyc;
		for (int w = 0; w < 512 && at_cal < sdr_cycles64() + 2ULL * SR_NR_CYC_MS; w++) {
			at_cal += NORADAR_FRAME_10MS_CYC;
		}
		const int64_t wait_us = (int64_t)(at_cal - sdr_cycles64()) / 240LL - 800LL;
		if (wait_us > 0) sdr_sleep_us((uint32_t)wait_us);
		struct esp_sdr_rx_burst cal_b = {0};
		uint64_t t0_cal = 0ULL;
		if (esp_sdr_rx_capture_at(ESP_SDR_RATE_40MSPS, SR_WIN_SAMPS, &cal_b,
					  at_cal, 15000U, &t0_cal) == 0 && cal_b.count >= 15300U) {
			const int u0_cal = noradar_refine_cp_40m(cal_b.words, (int)cal_b.count,
								 (int)NORADAR_LEAD_40M, 750);
			t_sf0_cal = ill.t_sf0_u0 + (uint64_t)((int64_t)(u0_cal - (int)NORADAR_LEAD_40M) * 6LL +
							      ((int64_t)t0_cal - (int64_t)at_cal));
		}
	}
	float prf_hz = 200.0f;
	printf("[NORADAR] Illuminator %ld.%03ld MHz PCI=%d %dPRB %dP ppb=%ld -> capturing %u pulses @ 40 MS/s...\n",
	       (long)(ill.khz / 1000), (long)(ill.khz % 1000), ill.cell.pci,
	       ill.cell.nprb, ill.cell.ports, (long)ill.ppb, (unsigned)target_p);
	const uint16_t got = capture_radar_cpi(pulses, target_p, mimo,
					       mimo ? NORADAR_MIMO_PULSES : 0U,
					       t_sf0_cal, ill.ppb, &prf_hz, deadline_us);
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);

	if (got >= 32U) {
		int use_prb = ill.cell.nprb;
		int use_ports = ill.cell.ports;
		if (use_prb == 0) {
			const float u0_s0 = (float)noradar_refine_cp_40m(pulses[0].s0, (int)NORADAR_S0_LEN,
									 (int)NORADAR_LEAD_40M, 140);
			noradar_autodetect_crs_bw_ports(
				pulses[0].s0, (int)NORADAR_S0_LEN,
				mimo ? mimo[0].s1 : NULL, mimo ? (int)NORADAR_S1_LEN : 0,
				u0_s0, u0_s0 + 2854.167f - (float)NORADAR_S1_OFF,
				ill.cell.pci, -lo_res, pws, &use_prb, &use_ports);
			printf("[NORADAR] CRS autodetect -> %dPRB %dP\n", use_prb, use_ports);
		}
		vTaskDelay(1);
		const bool ok = noradar_process_cpi(pulses, got, mimo,
						    mimo ? NORADAR_MIMO_PULSES : 0U,
						    ill.cell.pci, use_prb, use_ports,
						    prf_hz, -lo_res, pws, &res->radar);
		vTaskDelay(1);
		res->ok = ok;
		printf("[NORADAR] Done: M=%u PRF=%.0fHz dR=%.2fm coh=%.1fdB supp=%.1fdB tau=%.1fns peaks=%u\n",
		       (unsigned)res->radar.pulses, (double)res->radar.prf_hz,
		       (double)res->radar.range_res_m, (double)res->radar.coherence_db,
		       (double)res->radar.clutter_supp_db, (double)res->radar.tau_rms_ns,
		       (unsigned)res->radar.n_peaks);
	} else {
		res->ok = true;
		strncpy(res->reason, "radar_short_cpi", sizeof(res->reason) - 1);
	}
	free(pws); free(mimo); free(pulses);
}

/* ---- Crystal-Disciplined 3-GSCN Grouped 5G NR SSB/MIB + SIB1 ---- */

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

static bool nr_quick_xtal_lock(sdr_run_result_t *res)
{
	if (esp_sdr_get_freq_corr_ppb() != 0) return true;
	noradar_lte_ws_t *lws = alloc_lte_ws();
	lte_found_t found[2];
	if (!lws) return false;
	static const uint32_t anchors[3] = { 2132u, 2607u, 1940u };
	int nf = 0;
	for (int i = 0; i < 3 && nf == 0; i++) {
		(void)lock_optimal_rx_gain(anchors[i], ESP_SDR_RX_LPF_AUTO, NULL);
		nf = lte_scan_mhz_window(lws, anchors[i], 11, found, 0, 2, NULL,
					 esp_timer_get_time() + 1800000LL, res);
	}
	free_lte_ws(lws);
	if (nf > 0) {
		res->xtal_ppb = found[0].ppb;
		printf("[NR] Crystal pre-locked to LTE PCI=%d: %ld ppb\n",
		       found[0].cell.pci, (long)found[0].ppb);
		return true;
	}
	return false;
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
	(void)set_fixed_spec_gain(SR_SPEC_GAIN_PRI);
	int32_t cur_bucket = -1;
	float cur_pwr = -120.0f;
	for (int i = 0; i < n; i++) {
		const int32_t bucket = (list[i].khz / 2000) * 2;
		if (bucket != cur_bucket) {
			cur_bucket = bucket;
			cur_pwr = measure_ac_pwr_16m((uint32_t)bucket);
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

static int nr_capture_slot_iq(enum esp_sdr_rate rate, uint64_t at_cyc, uint32_t period_ms,
			      int32_t ppb, struct esp_sdr_rx_burst *burst,
			      struct esp_sdr_rx_span *span, nr_iq_view_t *view, uint64_t *t0_out)
{
	if (rate == ESP_SDR_RATE_16MSPS) {
		if (timed_capture_burst(rate, SR_WIN_SAMPS, at_cyc, period_ms, ppb, burst, t0_out) != 0) {
			return -1;
		}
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
				printf("[NR] SIB1 PLMN=%03d-%0*d TAC=0x%06lx CID=0x%09llx\n",
				       (int)res->sib1_mcc, (int)res->sib1_mnc_d, (int)res->sib1_mnc,
				       (unsigned long)res->sib1_tac, (unsigned long long)res->sib1_cid);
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
	const int32_t ppb = cfo_to_ppb(esp_sdr_get_freq_corr_ppb(), hz_init, khz);
	if (!cell.mib) {
		for (int r = 0; r < 3 && !cell.mib; r++) {
			struct esp_sdr_rx_burst rb;
			uint64_t t0_r = 0ULL;
			if (timed_capture_burst(ESP_SDR_RATE_16MSPS, SR_WIN_SAMPS,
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

static void nr_scan_single_band(uint16_t band, bool xtal_locked, float *pss_ref,
				float *pss_work, float *dec_work, nr_gscn_item_t *list,
				int64_t deadline_us, sdr_run_result_t *res)
{
	int first = 0, last = 0, step = 1, u_ssb = 1;
	nr_band_range(band, &first, &last, &step, &u_ssb);
	const int n_gscn = nr_build_ranked_gscns(first, last, step, list, SR_NR_MAX_GSCNS);
	if (n_gscn > 0) (void)lock_optimal_rx_gain((uint32_t)(list[0].khz / 1000), ESP_SDR_RX_LPF_AUTO, NULL);
	const int shifts = xtal_locked ? 2 : 4;
	const uint64_t step_cyc = (SR_NR_CYC_MS * 94ULL) / 100ULL;

	for (int i = 0; i < n_gscn && !time_expired(deadline_us); i++) {
		const int32_t khz = list[i].khz;
		const int trc = esp_sdr_set_freq_khz((uint32_t)khz);
		if (trc != 0 && trc != -ERANGE) continue;
		const float lo_res = (float)esp_sdr_get_lo_residual_hz();
		const float rel[1] = { 0.0f };
		const uint64_t t_base = sdr_cycles64();
		for (int b = 0; b < SR_NR_BURSTS && !time_expired(deadline_us); b++) {
			struct esp_sdr_rx_burst burst;
			uint64_t t0 = 0ULL;
			if (timed_capture_burst(ESP_SDR_RATE_16MSPS, SR_WIN_SAMPS,
						t_base + (uint64_t)b * step_cyc,
						20u, 0, &burst, &t0) != 0) {
				vTaskDelay(1);
				continue;
			}
			res->nr_pts++;
			nr_pss_hit_t hit;
			if (nr_ssb_pss_search_group(burst.words, (int)burst.count, lo_res,
						    rel, 1, u_ssb, shifts,
						    pss_ref, pss_work, &hit) != 0) {
				continue;
			}
			for (int k = 0; k < 3; k++) {
				const float m = hit.best[k].metric;
				nr_record_peak(res, khz, m);
				if (m < SR_NR_PSS_MIN) continue;
				if (nr_decode_cand(&burst, t0, &hit.best[k], khz, (int)band,
						   u_ssb, lo_res, dec_work, res)) {
					break;
				}
			}
		}
		vTaskDelay(1);
	}
}

void sdr_run_nr_scan(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "nr_init_fail", sizeof(res->reason) - 1);
		return;
	}
	const bool xtal_locked = nr_quick_xtal_lock(res);
	float *pss_ref  = (float *)alloc_prefer_psram((size_t)NR_SSB_PSS_REF_FLOATS * sizeof(float));
	float *pss_work = (float *)alloc_prefer_psram((size_t)NR_SSB_PSS_WORK_FLOATS * sizeof(float));
	float *dec_work = (float *)alloc_prefer_psram((size_t)NR_SSB_DEC_WORK_FLOATS * sizeof(float));
	nr_gscn_item_t *list = (nr_gscn_item_t *)alloc_prefer_psram(
		(size_t)SR_NR_MAX_GSCNS * sizeof(nr_gscn_item_t));
	if (!pss_ref || !pss_work || !dec_work || !list) {
		(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(list); free(dec_work); free(pss_work); free(pss_ref);
		strncpy(res->reason, "nr_oom", sizeof(res->reason) - 1);
		return;
	}
	nr_ssb_pss_precompute(pss_ref);
	if (band == 0u) {
		static const uint16_t all_b[4] = { 66u, 41u, 2u, 7u };
		const int64_t now = esp_timer_get_time();
		const int64_t slice = (deadline_us > now) ? ((deadline_us - now) / 4LL) : 30000000LL;
		for (int i = 0; i < 4 && !time_expired(deadline_us); i++) {
			const int64_t bd = (i == 3) ? deadline_us : (now + (int64_t)(i + 1) * slice);
			nr_scan_single_band(all_b[i], xtal_locked, pss_ref, pss_work, dec_work,
					    list, bd, res);
		}
	} else {
		nr_scan_single_band(band, xtal_locked, pss_ref, pss_work, dec_work,
				    list, deadline_us, res);
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(list); free(dec_work); free(pss_work); free(pss_ref);
	res->ok = (res->nr_pts > 0u) || res->ok;
	printf("[NR] Done: xtal=%ldppb pts=%" PRIu32 " cells=%" PRIu32 " mib=%u sib1=%u best=%.3f @ %ld kHz\n",
	       (long)res->xtal_ppb, res->nr_pts, res->nr_cells,
	       (unsigned)res->nr_mib, (unsigned)res->nr_sib1,
	       (double)res->best_pss, (long)res->best_khz);
}

/* ---- Existing Frontiers 2-6 ---- */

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
				printf("[DRONEID] HIT %" PRIu32 " MHz snr=%.1f model=%s\n",
				       mhz, (double)dr.snr_db,
				       droneid_device_name(dr.frame.device_type));
			}
			vTaskDelay(1);
		}
	}
	free(iq); free(ws);
	res->ok = (res->did_caps > 0u) || res->ok;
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
		res->sb_hits += (uint32_t)sb_rx_scan_16m(iq, n, rate_2m, antplus, ws, out, SB_MAX_HITS);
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
	for (int round = 0; round < 4 && !time_expired(deadline_us); round++) {
		sb_scan_mode(iq, ws, false, true, deadline_us, res);
		sb_scan_mode(iq, ws, true, false, deadline_us, res);
	}
	free(iq); free(ws);
	res->ok = (res->sb_caps > 0u) || res->ok;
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
	sband_sweep_range(iq, ws, 2200u, 2290u, 6u, deadline_us, res);
	sband_sweep_range(iq, ws, 2400u, 2450u, 6u, deadline_us, res);
	free(iq); free(ws);
	res->ok = (res->sband_caps > 0u) || res->ok;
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
}

/* ---- Compact NVS JSON Formatters (< 1024 B) ---- */

static void format_spectrum_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"4.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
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
	if (off < buf_len - 16) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"hex\":\"");
	for (uint16_t i = 0u; i < res->spec_n && off < buf_len - 6; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%02x", (unsigned)res->spec_q[i]);
	}
	if (off < buf_len - 4) (void)snprintf(buf + off, (size_t)(buf_len - off), "\"}}");
}

static void format_chronos_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"4.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"chronos\":{\"pts\":%u,\"n\":%u"
		",\"mean_ppb\":%" PRId32 ",\"std\":%.1f,\"drift\":%.2f"
		",\"pss\":%.2f,\"sss\":%.2f,\"sh\":%u,\"vh\":%u,\"mt\":%u"
		",\"bkhz\":%ld,\"bpci\":%d,\"g\":%d,\"rms\":%.1f,\"cells\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		(unsigned)res->lte_pts, (unsigned)res->lte_n,
		res->chronos_mean_ppb, (double)res->chronos_std_ppb,
		(double)res->chronos_drift_ppb_s,
		(double)res->lte_best_pss, (double)res->lte_best_sss,
		(unsigned)res->lte_sss_hits, (unsigned)res->lte_v40_hits,
		(unsigned)res->lte_mib_tries, (long)res->lte_best_khz,
		(int)res->lte_best_pci, (int)res->lte_gain, (double)res->lte_rms);
	for (uint8_t i = 0u; i < res->lte_n && off < buf_len - 56; i++) {
		const sdr_lte_entry_t *e = &res->lte_cells[i];
		off += snprintf(buf + off, (size_t)(buf_len - off),
				"%s[%ld,%d,%u,%u,%u,%d,%.1f,%ld]",
				i ? "," : "", (long)e->khz, (int)e->pci,
				(unsigned)e->tdd, (unsigned)e->nprb, (unsigned)e->ports,
				(int)e->sfn, (double)e->snr_db, (long)e->ppb);
	}
	if (off < buf_len - 4) (void)snprintf(buf + off, (size_t)(buf_len - off), "]}}");
}

static void format_radar_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const noradar_result_t *r = &res->radar;
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"4.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"radar\":{\"khz\":%ld,\"pci\":%d,\"tdd\":%u"
		",\"prb\":%u,\"p\":%u,\"ppb\":%ld,\"g\":%d,\"M\":%u,\"prf\":%.0f"
		",\"snr\":%.1f,\"coh\":%.1f,\"sup\":%.1f,\"tau\":%.0f"
		",\"mimo\":[%.1f,%.1f,%.1f,%.1f],\"rmin\":%.1f,\"rmax\":%.1f,\"pk\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		(long)res->radar_khz, (int)res->radar_pci, (unsigned)res->radar_tdd,
		(unsigned)r->nprb, (unsigned)r->ports, (long)res->radar_ppb, (int)res->radar_gain,
		(unsigned)r->pulses, (double)r->prf_hz,
		(double)r->direct_snr_db, (double)r->coherence_db,
		(double)r->clutter_supp_db, (double)r->tau_rms_ns,
		(double)r->mimo_db[0], (double)r->mimo_db[1],
		(double)r->mimo_db[2], (double)r->mimo_db[3],
		(double)r->rd_min_db, (double)r->rd_max_db);
	for (uint8_t i = 0u; i < r->n_peaks && i < 2u && off < buf_len - 560; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s[%.0f,%.1f,%.1f]",
				i ? "," : "", (double)r->peaks[i].range_m,
				(double)r->peaks[i].doppler_hz, (double)r->peaks[i].snr_db);
	}
	if (off < buf_len - 530) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"pdp\":\"");
	for (int i = 0; i < NORADAR_PDP_TAPS && off < buf_len - 520; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%02x", (unsigned)r->pdp_hex[i]);
	}
	if (off < buf_len - 520) off += snprintf(buf + off, (size_t)(buf_len - off), "\",\"rd\":\"");
	for (int i = 0; i < NORADAR_RD_CROP_R * NORADAR_RD_CROP_D && off < buf_len - 6; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%02x", (unsigned)r->rd_crop[i]);
	}
	if (off < buf_len - 4) (void)snprintf(buf + off, (size_t)(buf_len - off), "\"}}");
}

void sdr_format_result_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	if (buf_len <= 0) return;
	if (res->spec_n > 0u) {
		format_spectrum_json(res, buf, buf_len);
		return;
	}
	if (res->chronos_active) {
		format_chronos_json(res, buf, buf_len);
		return;
	}
	if (res->radar_active) {
		format_radar_json(res, buf, buf_len);
		return;
	}
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"4.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"xtal_ppb\":%" PRId32
		",\"l24_caps\":%" PRIu32 ",\"l24_pkts\":%" PRIu32
		",\"nr_pts\":%" PRIu32 ",\"nr_cells\":%" PRIu32 ",\"nr_mib\":%u,\"nr_sib1\":%u"
		",\"best_pss\":%.3f,\"best_khz\":%ld,\"best_pci\":%d,\"best_sfn\":%d"
		",\"best_kssb\":%d,\"best_snr\":%.1f,\"best_cfo\":%.0f"
		",\"did_caps\":%" PRIu32 ",\"did_hits\":%" PRIu32
		",\"sb_caps\":%" PRIu32 ",\"sb_hits\":%" PRIu32
		",\"sband_caps\":%" PRIu32 ",\"sband_hits\":%" PRIu32
		",\"dsn_caps\":%" PRIu32 ",\"dsn_hits\":%" PRIu32
		",\"dsn_pk_mhz\":%" PRIu32 ",\"dsn_pk_snr\":%.1f",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms, res->xtal_ppb,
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
