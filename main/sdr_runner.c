/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Piranesi-SDR-Suite v5.0.0 receive-only runner:
 * NoRadar v1.1 (40 MS/s passive cellular bistatic radar + 2-phase MTI + 4-port MIMO),
 * NoChronos v1.1 (5-MHz wideband FDD+TDD LTE + NVS atomic clock persistence),
 * No802154 (simultaneous 6-ch 40 MS/s / 3-ch 16 MS/s IEEE 802.15.4 DSSS),
 * 3-GSCN crystal-disciplined 5G NR SSB/MIB+SIB1, NoLoRa-2.4, NoDroneID,
 * NoShockBurst, NoSBand (CCSDS), NoDSN (DC-notched v1.1), and 810 MHz spectrum survey. */
#include "sdr_runner.h"
#include "sdr_sd_model.h"
#include "sdr_swap_nvs.h"

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "esp_sdr/esp_sdr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#include "ccsds_phy.h"
#include "droneid_phy.h"
#include "dsn_phy.h"
#include "lora24_phy.h"
#include "lora24_tables.h"
#include "no802154.h"
#include "noble.h"
#include "nopresence.h"
#include "noradar.h"
#include "nootdoa.h"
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

#define SR_LTE_CACHE_BURSTS 6
#define SR_LTE_CACHE_BYTES  ((size_t)SR_LTE_CACHE_BURSTS * (size_t)SR_WIN_SAMPS * sizeof(uint32_t))

typedef struct {
	int32_t khz;
	noradar_cell_t cell;
	uint64_t t_sf0_u0;
	int32_t ppb;
} lte_found_t;

typedef struct {
	uint32_t *words;
	uint32_t count;
	uint64_t t0;
} lte_burst_slot_t;

static float *g_l24_arena;
static int32_t g_saved_xtal_ppb;

void sdr_set_saved_xtal_ppb(int32_t ppb)
{
	g_saved_xtal_ppb = ppb;
}

static void sdr_save_xtal_ppb(int32_t ppb)
{
	if (ppb == 0 || labs(ppb) > 30000) return;
	g_saved_xtal_ppb = ppb;
	nvs_handle_t h;
	if (nvs_open(SDR_SWAP_NS, NVS_READWRITE, &h) == ESP_OK) {
		(void)nvs_set_i32(h, SDR_KEY_XTAL_PPB, ppb);
		(void)nvs_commit(h);
		nvs_close(h);
	}
}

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
	if (g_saved_xtal_ppb != 0 && labs(g_saved_xtal_ppb) <= 30000) {
		(void)esp_sdr_set_freq_corr_ppb(g_saved_xtal_ppb);
	}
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
	(void)esp_sdr_rx_set_lpf(12);
	if (esp_sdr_set_freq_khz((uint32_t)khz) != 0 &&
	    esp_sdr_set_freq((uint32_t)((khz + 500) / 1000)) != 0) {
		(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
		return true;
	}
	vTaskDelay(pdMS_TO_TICKS(2));
	const float v_cfo = cfo_hz - (float)esp_sdr_get_lo_residual_hz();
	struct esp_sdr_rx_burst burst = {0};
	uint64_t t0 = 0ULL;
	const uint64_t lead_cyc = 180ULL * 240ULL;
	bool pass = true;
	if (timed_capture_burst(ESP_SDR_RATE_40MSPS, SR_WIN_SAMPS, t_pss - lead_cyc,
				5u, 0, &burst, &t0) == 0) {
		const int m = noradar_mix_decim(burst.words, (int)burst.count, 40, 0, 0.0f, lws->x0, 512);
		if (m >= NORADAR_PSS_LEN_1M + 4) {
			pass = (noradar_pss_peak(lws, lws->x0, m, nid2, v_cfo) >= 0.16f);
		}
	}
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	return pass;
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

static int lte_scan_5mhz_window(noradar_lte_ws_t *lws, uint32_t center_mhz, int shifts,
				uint32_t *cache_buf, lte_found_t *out, int out_n, int out_max,
				uint16_t *pts_acc, int64_t deadline_us,
				sdr_run_result_t *res)
{
	const int trc = esp_sdr_set_freq(center_mhz);
	if (trc != 0 && trc != -ERANGE) return out_n;
	vTaskDelay(pdMS_TO_TICKS(1));
	const float lo_res_mhz = (float)esp_sdr_get_lo_residual_hz();
	const uint64_t t_ref = sdr_cycles64();
	int32_t orig_ppb = esp_sdr_get_freq_corr_ppb();
	int cur_shifts = (orig_ppb != 0) ? ((shifts < 1) ? shifts : 1) : shifts;
	const int prev_out_n = out_n;

	lte_burst_slot_t slots[SR_LTE_CACHE_BURSTS];
	int n_cap = 0;
	for (int b = 0; b < SR_LTE_CACHE_BURSTS && !time_expired(deadline_us); b++) {
		struct esp_sdr_rx_burst burst = { 0 };
		uint64_t t0 = 0ULL;
		if (timed_capture_burst(ESP_SDR_RATE_16MSPS, SR_WIN_SAMPS,
					t_ref + (uint64_t)b * ((17ULL * SR_NR_CYC_MS) / 20ULL),
					5u, 0, &burst, &t0) != 0 ||
		    !burst.words || burst.count < 4096u) {
			continue;
		}
		uint32_t *dst = cache_buf + (size_t)n_cap * (size_t)SR_WIN_SAMPS;
		const uint32_t cnt = (burst.count < SR_WIN_SAMPS) ? (uint32_t)burst.count : SR_WIN_SAMPS;
		memcpy(dst, burst.words, (size_t)cnt * sizeof(uint32_t));
		slots[n_cap].words = dst;
		slots[n_cap].count = cnt;
		slots[n_cap].t0 = t0;
		n_cap++;
		if (pts_acc) (*pts_acc)++;
	}
	if (n_cap == 0) return out_n;

	/* Scan all 50 100-kHz EARFCN offsets (-2400..+2500 kHz) across the cached 5-MHz capture. */
	for (int b = 0; b < n_cap && out_n < out_max && !time_expired(deadline_us); b++) {
		for (int oi = 0; oi < 50 && out_n < out_max && !time_expired(deadline_us); oi++) {
			const int32_t off_k = -2400 + oi * 100;
			noradar_cell_t cands[2];
			const int nf = noradar_identify_16m(lws, slots[b].words, (int)slots[b].count,
							    (float)off_k * 1000.0f,
							    cur_shifts, cands, 2);
			if (res && lws->last_best_pss > res->lte_best_pss) {
				res->lte_best_pss = lws->last_best_pss;
				if (nf == 0 && res->lte_sss_hits == 0u) {
					res->lte_best_khz = (int32_t)center_mhz * 1000 + off_k;
				}
			}
			for (int k = 0; k < nf && out_n < out_max; k++) {
				const float total_off_hz = cands[k].cfo_hz + lo_res_mhz;
				if (fabsf(total_off_hz - (float)off_k * 1000.0f) > 55000.0f) continue;
				const int32_t raster_100k = (int32_t)lroundf(total_off_hz / 100000.0f) * 100;
				const int32_t cell_khz = (int32_t)center_mhz * 1000 + raster_100k;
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
				const uint64_t t_pss = slots[b].t0 + (uint64_t)cands[k].pss_raw_pos * SR_NR_CYC_PER_RAW;
				if (!lte_verify_40m(lws, t_pss, cands[k].nid2, cell_khz, cands[k].cfo_hz)) continue;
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
						sdr_save_xtal_ppb(ppb);
						orig_ppb = ppb;
						cur_shifts = 1;
					}
					printf("[LTE] CELL %ld.%03ld MHz PCI=%d %s %dPRB %dP SFN=%d SNR=%.1f ppb=%ld%s\n",
					       (long)(cell_khz / 1000), (long)(cell_khz % 1000),
					       cands[k].pci,
					       (cands[k].layout == NORADAR_TDD_NORMAL) ? "TDD" : "FDD",
					       cands[k].nprb, cands[k].ports, cands[k].sfn,
					       (double)cands[k].snr_db, (long)ppb,
					       mib_ok ? "" : " (SSS+40M)");
				}
				/* Retune back to 5-MHz center only if probe moved LO and more bursts remain. */
				(void)esp_sdr_set_freq(center_mhz);
			}
			if ((oi & 7) == 7) vTaskDelay(1);
		}
		if (out_n > prev_out_n) break;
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

static int build_lte_5m_centers(uint16_t band, lte_bucket_t *list, int max_n)
{
	static const uint32_t ranges[4][2] = {
		{ 1932u, 1992u }, /* B2/B25: 13 centers (1930..1995) */
		{ 2112u, 2197u }, /* B66/B4: 18 centers (2110..2200) */
		{ 2352u, 2357u }, /* B30:     2 centers (2350..2360) */
		{ 2502u, 2647u }, /* B38/41/7:30 centers (2500..2650) */
	};
	lte_bucket_t sub[4][36];
	float *hann256 = (float *)alloc_prefer_internal(256U * sizeof(float));
	float *fft256 = (float *)alloc_prefer_internal(512U * sizeof(float));
	if (hann256) {
		for (int k = 0; k < 256; k++) {
			hann256[k] = 0.5f - 0.5f * cosf((float)(SR_TWO_PI * (double)k / 256.0));
		}
	}
	int sn[4] = { 0, 0, 0, 0 };
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	(void)set_fixed_spec_gain(SR_SPEC_GAIN_PRI);
	for (int r = 0; r < 4; r++) {
		if (band == 2u && r != 0) continue;
		if (band == 66u && r != 1) continue;
		if ((band == 41u || band == 7u) && r != 3) continue;
		const uint32_t f0 = (band == 7u) ? 2622u : ranges[r][0];
		const uint32_t f1 = (band == 41u) ? 2617u : ranges[r][1];
		for (uint32_t mhz = f0; mhz <= f1 && sn[r] < 36; mhz += 5u) {
			float p = -96.0f;
			for (int d = -2; d <= 2; d += 2) {
				const float pd = (hann256 && fft256)
							 ? measure_dcn_pwr_16m((uint32_t)((int32_t)mhz + d), hann256, fft256)
							 : measure_ac_pwr_16m((uint32_t)((int32_t)mhz + d));
				if (pd > p) p = pd;
			}
			sub[r][sn[r]].mhz = mhz;
			sub[r][sn[r]].pwr = p;
			sn[r]++;
		}
		sort_buckets_desc(sub[r], sn[r]);
		vTaskDelay(1);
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
	/* 3-way round-robin across B66, B38/41/7, B2 (append B30 after top 18). */
	static const int order[3] = { 1, 3, 0 };
	for (int i = 0; i < 6 && n < max_n; i++) {
		for (int k = 0; k < 3 && n < max_n; k++) {
			const int r = order[k];
			if (i < sn[r]) list[n++] = sub[r][i];
		}
	}
	for (int i = 0; i < sn[2] && n < max_n; i++) list[n++] = sub[2][i];
	for (int i = 6; i < 36 && n < max_n; i++) {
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
		72U * sizeof(lte_bucket_t));
	lte_found_t *found = (lte_found_t *)alloc_prefer_psram(
		(size_t)SDR_LTE_MAX_CELLS * sizeof(lte_found_t));
	uint32_t *cache_buf = (uint32_t *)alloc_prefer_psram(SR_LTE_CACHE_BYTES);
	if (!lws || !buckets || !found || !cache_buf) {
		free(cache_buf); free(found); free(buckets); free_lte_ws(lws);
		strncpy(res->reason, "lte_oom", sizeof(res->reason) - 1);
		return;
	}
	res->chronos_active = 1u;
	res->lte_n = 0u;
	res->lte_pts = 0u;
	res->lte_best_pci = -1;

	const int nb = build_lte_5m_centers(0u, buckets, 72);
	int sub_gain[4] = { -1, -1, -1, -1 };
	int cur_sub = -1;
	int nf = 0;
	int64_t t_first_us = 0LL, t_last_us = 0LL;
	int32_t first_ppb = 0, last_ppb = 0;
	printf("[CHRONOS] Exhaustive 5-MHz wideband: %d centers (3,150 EARFCNs, FDD+TDD)...\n", nb);
	for (int i = 0; i < nb && nf < (int)SDR_LTE_MAX_CELLS && !time_expired(deadline_us); i++) {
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
		const int shifts = (nf > 0 || esp_sdr_get_freq_corr_ppb() != 0) ? 1 : 6;
		nf = lte_scan_5mhz_window(lws, buckets[i].mhz, shifts, cache_buf, found, nf,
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
	/* Two-gain fallback: if pass 1 found 0 cells, retry top 12 centers at gain=40. */
	if (nf == 0 && !time_expired(deadline_us)) {
		(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
		(void)esp_sdr_rx_set_gain(40);
		res->lte_gain = 40;
		const int fb_k = (nb < 12) ? nb : 12;
		for (int i = 0; i < fb_k && nf < (int)SDR_LTE_MAX_CELLS && !time_expired(deadline_us); i++) {
			const int prev = nf;
			nf = lte_scan_5mhz_window(lws, buckets[i].mhz, 6, cache_buf, found, nf,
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
	free(cache_buf); free(found); free(buckets); free_lte_ws(lws);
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
	lte_bucket_t *buckets = (lte_bucket_t *)alloc_prefer_psram(36U * sizeof(lte_bucket_t));
	lte_found_t *found = (lte_found_t *)alloc_prefer_psram(6U * sizeof(lte_found_t));
	uint32_t *cache_buf = (uint32_t *)alloc_prefer_psram(SR_LTE_CACHE_BYTES);
	if (!lws || !buckets || !found || !cache_buf) {
		free(cache_buf); free(found); free(buckets); free_lte_ws(lws);
		strncpy(res->reason, "radar_oom_init", sizeof(res->reason) - 1);
		return;
	}
	res->radar_active = 1u;
	res->radar_pci = -1;
	res->lte_best_pci = -1;

	const int nb = build_lte_5m_centers(band, buckets, 36);
	const uint32_t ref_mhz = (nb > 0) ? buckets[0].mhz
					  : ((band == 2u) ? 1937u : (band == 66u) ? 2132u : 2607u);
	res->lte_gain = (int16_t)lock_optimal_rx_gain(ref_mhz, ESP_SDR_RX_LPF_AUTO, &res->lte_rms);
	int nf = 0;
	for (int i = 0; i < nb && nf < 6 && !time_expired(deadline_us); i++) {
		const int shifts = (nf > 0 || esp_sdr_get_freq_corr_ppb() != 0) ? 1 : 6;
		nf = lte_scan_5mhz_window(lws, buckets[i].mhz, shifts, cache_buf,
					  found, nf, 6, &res->lte_pts, deadline_us, res);
		if (nf >= 1 && found[nf - 1].cell.mib_ok && found[nf - 1].cell.nprb >= 75) break;
	}
	if (nf == 0 && !time_expired(deadline_us)) {
		(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
		(void)esp_sdr_rx_set_gain(40);
		res->lte_gain = 40;
		const int fb_k = (nb < 10) ? nb : 10;
		for (int i = 0; i < fb_k && nf < 6 && !time_expired(deadline_us); i++) {
			nf = lte_scan_5mhz_window(lws, buckets[i].mhz, 6, cache_buf,
						  found, nf, 6, &res->lte_pts, deadline_us, res);
			if (nf >= 1 && found[nf - 1].cell.mib_ok) break;
		}
	}
	free(cache_buf); free(buckets); free_lte_ws(lws);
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
	if (esp_sdr_get_freq_corr_ppb() != 0) {
		res->xtal_ppb = esp_sdr_get_freq_corr_ppb();
		printf("[NR] Using NVS-persisted XTAL lock: %ld ppb\n", (long)res->xtal_ppb);
		return true;
	}
	noradar_lte_ws_t *lws = alloc_lte_ws();
	uint32_t *cache_buf = (uint32_t *)alloc_prefer_psram(SR_LTE_CACHE_BYTES);
	lte_found_t found[2];
	if (!lws || !cache_buf) {
		free(cache_buf); free_lte_ws(lws);
		return false;
	}
	static const uint32_t anchors[3] = { 1937u, 2605u, 2137u };
	int nf = 0;
	for (int i = 0; i < 3 && nf == 0; i++) {
		(void)lock_optimal_rx_gain(anchors[i], ESP_SDR_RX_LPF_AUTO, NULL);
		nf = lte_scan_5mhz_window(lws, anchors[i], 6, cache_buf, found, 0, 2, NULL,
					  esp_timer_get_time() + 2500000LL, res);
	}
	free(cache_buf);
	free_lte_ws(lws);
	if (nf > 0) {
		res->xtal_ppb = found[0].ppb;
		sdr_save_xtal_ppb(found[0].ppb);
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

	if (rate == ESP_SDR_RATE_40MSPS) (void)esp_sdr_rx_set_lpf(12);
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
			   int u_ssb, float center_to_gscn_hz, float *dec_work,
			   sdr_run_result_t *res)
{
	nr_ssb_cell_t cell;
	uint64_t t0_cap = t0;
	const float hz_init = cand->cfo_hz + center_to_gscn_hz;
	int dr = nr_ssb_decode(burst->words, (int)burst->count, cand->pos_raw,
			       cand->nid2, hz_init, u_ssb, dec_work, &cell);
	const uint64_t t_pss_est = t0 + (uint64_t)cand->pos_raw * SR_NR_CYC_PER_RAW;
	const int32_t ppb = cfo_to_ppb(esp_sdr_get_freq_corr_ppb(), hz_init, khz);
	if (!cell.mib) {
		(void)esp_sdr_set_freq_khz((uint32_t)khz);
		const float lo_g = -(float)esp_sdr_get_lo_residual_hz();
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
						      cand->nid2, lo_g, u_ssb,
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
	const int32_t max_grp_khz = (u_ssb == 1) ? 250 : 650;
	const int max_grp_n = (u_ssb == 1) ? 3 : 2;
	uint8_t used[SR_NR_MAX_GSCNS];
	memset(used, 0, sizeof(used));

	for (int i = 0; i < n_gscn && !time_expired(deadline_us); i++) {
		if (used[i]) continue;
		int32_t grp_khz[3] = { list[i].khz, 0, 0 };
		int ng = 1;
		used[i] = 1u;
		for (int j = i + 1; j < n_gscn && ng < max_grp_n; j++) {
			if (!used[j] && labs(list[j].khz - grp_khz[0]) <= max_grp_khz) {
				grp_khz[ng++] = list[j].khz;
				used[j] = 1u;
			}
		}
		int32_t sum_k = 0;
		for (int g = 0; g < ng; g++) sum_k += grp_khz[g];
		const int32_t center_khz = sum_k / ng;
		const int trc = esp_sdr_set_freq_khz((uint32_t)center_khz);
		if (trc != 0 && trc != -ERANGE) continue;
		const float lo_off = -(float)esp_sdr_get_lo_residual_hz();
		float rel[3] = { 0.0f, 0.0f, 0.0f };
		for (int g = 0; g < ng; g++) rel[g] = (float)(grp_khz[g] - center_khz) * 1000.0f;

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
			res->nr_pts += (uint32_t)ng;
			nr_pss_hit_t hits[3];
			if (nr_ssb_pss_search_group(burst.words, (int)burst.count, lo_off,
						    rel, ng, u_ssb, shifts,
						    pss_ref, pss_work, hits) != 0) {
				continue;
			}
			bool found_sib1 = false;
			for (int g = 0; g < ng && !found_sib1; g++) {
				for (int k = 0; k < 3; k++) {
					const float m = hits[g].best[k].metric;
					nr_record_peak(res, grp_khz[g], m);
					if (m < SR_NR_PSS_MIN) continue;
					if (nr_decode_cand(&burst, t0, &hits[g].best[k], grp_khz[g],
							   (int)band, u_ssb, lo_off + rel[g],
							   dec_work, res)) {
						found_sib1 = true;
						break;
					}
				}
			}
			if (found_sib1) break;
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
	float *pss_work = (float *)alloc_prefer_internal((size_t)NR_SSB_PSS_WORK_FLOATS * sizeof(float));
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

/* ---- No802154: Simultaneous 6-Ch 40 MS/s / 3-Ch 16 MS/s IEEE 802.15.4 DSSS ---- */

static void zig_record_out(sdr_run_result_t *res, uint8_t ch, const no802154_scan_out_t *out,
			   float db_acc[NO802154_NUM_CH], uint16_t db_cnt[NO802154_NUM_CH])
{
	if (ch < NO802154_CH_FIRST || ch > NO802154_CH_LAST) return;
	const int idx = (int)(ch - NO802154_CH_FIRST);
	db_acc[idx] += out->ch_dbfs;
	db_cnt[idx]++;
	res->zig_sfd += out->sfd_hits;
	res->zig_crc += out->crc_ok;
	res->zig_ch_sfd[idx] = (uint16_t)(res->zig_ch_sfd[idx] + out->sfd_hits);
	res->zig_ch_crc[idx] = (uint16_t)(res->zig_ch_crc[idx] + out->crc_ok);
	for (uint32_t f = 0u; f < out->n_frames && res->zig_pkt_n < SDR_ZIG_MAX_PKTS; f++) {
		const no802154_frame_t *fr = &out->frames[f];
		sdr_zig_pkt_t *dst = &res->zig_pkts[res->zig_pkt_n++];
		dst->ch = fr->channel;
		dst->len = fr->phr_len;
		dst->ft = fr->frame_type;
		dst->proto = fr->proto_class;
		dst->snr_db = fr->snr_db;
		dst->cfo_khz = (int16_t)lrintf(fr->cfo_hz * 0.001f);
	}
}

void sdr_run_no802154(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	(void)band;
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "zig_init_fail", sizeof(res->reason) - 1);
		return;
	}
	no802154_ws_t *ws = (no802154_ws_t *)alloc_prefer_psram(sizeof(*ws));
	uint32_t *buf = (uint32_t *)alloc_prefer_psram(
		(size_t)(ESP_SDR_RX_SPAN_MAX + 2048U) * sizeof(uint32_t));
	if (!ws || !buf) {
		free(buf); free(ws);
		strncpy(res->reason, "zig_oom", sizeof(res->reason) - 1);
		return;
	}
	no802154_init(ws);
	res->zig_active = 1u;
	res->zig_gain = (int16_t)lock_optimal_rx_gain(2405u, ESP_SDR_RX_LPF_AUTO, NULL);
	float db_acc[NO802154_NUM_CH] = { 0 };
	uint16_t db_cnt[NO802154_NUM_CH] = { 0 };

	/* Phase A (first ~40%): 40 MS/s 6-channel simultaneous across Ch 11..26. */
	static const uint32_t c40_khz[3] = { 2417500u, 2447500u, 2467500u };
	static const uint8_t c40_base[3] = { 11u, 17u, 21u };
	static const float off40[6] = { -12.5e6f, -7.5e6f, -2.5e6f, 2.5e6f, 7.5e6f, 12.5e6f };
	const int64_t now = esp_timer_get_time();
	const int64_t pA_end = (deadline_us > now) ? (now + ((deadline_us - now) * 4LL) / 10LL) : 0LL;
	(void)esp_sdr_rx_set_lpf(12);
	for (int r = 0; r < 60 && !time_expired(pA_end); r++) {
		const int ci = r % 3;
		if (esp_sdr_set_freq_khz(c40_khz[ci]) != 0) continue;
		const float lo_off = -(float)esp_sdr_get_lo_residual_hz();
		struct esp_sdr_rx_span span = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_40MSPS, ESP_SDR_RX_SPAN_MAX, 0u, 0u,
					       NULL, NULL, &span) != 0 || span.count < 4096u) {
			continue;
		}
		const uint32_t copy_n = (span.count < ESP_SDR_RX_SPAN_MAX) ? span.count : ESP_SDR_RX_SPAN_MAX;
		esp_sdr_rx_span_copy(&span, 0u, copy_n, buf);
		res->zig_c40++;
		for (int k = 0; k < 6 && !time_expired(pA_end); k++) {
			no802154_scan_out_t out;
			memset(&out, 0, sizeof(out));
			no802154_scan_chan_words(ws, buf, (int)copy_n, 10,
						 off40[k] + lo_off, (uint8_t)(c40_base[ci] + k), &out);
			zig_record_out(res, (uint8_t)(c40_base[ci] + k), &out, db_acc, db_cnt);
			vTaskDelay(1);
		}
	}

	/* Phase B (remaining ~60%): 16 MS/s 3-channel simultaneous with anti-alias LPF. */
	static const uint32_t c16_mhz[6] = { 2410u, 2425u, 2440u, 2455u, 2470u, 2475u };
	static const uint8_t c16_base[6] = { 11u, 14u, 17u, 20u, 23u, 24u };
	static const float off16[3] = { -5.0e6f, 0.0f, 5.0e6f };
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	for (int r = 0; r < 120 && !time_expired(deadline_us); r++) {
		const int ci = r % 6;
		if (esp_sdr_set_freq(c16_mhz[ci]) != 0) continue;
		const float lo_off = -(float)esp_sdr_get_lo_residual_hz();
		struct esp_sdr_rx_span span = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX, 0u, 0u,
					       NULL, NULL, &span) != 0 || span.count < 4096u) {
			continue;
		}
		const uint32_t copy_n = (span.count < ESP_SDR_RX_SPAN_MAX) ? span.count : ESP_SDR_RX_SPAN_MAX;
		esp_sdr_rx_span_copy(&span, 0u, copy_n, buf);
		res->zig_c16++;
		for (int k = 0; k < 3 && !time_expired(deadline_us); k++) {
			no802154_scan_out_t out;
			memset(&out, 0, sizeof(out));
			no802154_scan_chan_words(ws, buf, (int)copy_n, 4,
						 off16[k] + lo_off, (uint8_t)(c16_base[ci] + k), &out);
			zig_record_out(res, (uint8_t)(c16_base[ci] + k), &out, db_acc, db_cnt);
			vTaskDelay(1);
		}
	}
	for (int i = 0; i < NO802154_NUM_CH; i++) {
		res->zig_ch_db[i] = (db_cnt[i] > 0u) ? (int16_t)lrintf(db_acc[i] / (float)db_cnt[i]) : -96;
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(buf); free(ws);
	res->ok = (res->zig_c40 > 0u || res->zig_c16 > 0u) || res->ok;
	printf("[NO802154] Done: c40=%u c16=%u sfd=%" PRIu32 " crc=%" PRIu32 " gain=%d\n",
	       (unsigned)res->zig_c40, (unsigned)res->zig_c16, res->zig_sfd, res->zig_crc,
	       (int)res->zig_gain);
}

/* ---- NoBLE v1.0: Simultaneous 34-Ch 80 MS/s / 18-Ch 40 MS/s Wideband BLE SDR ---- */

static void ble_accumulate_out(sdr_run_result_t *res, const noble_scan_out_t *out,
			       float db_acc[NOBLE_NUM_CH], uint16_t db_cnt[NOBLE_NUM_CH])
{
	res->ble_crc1m += out->crc1m_ok;
	res->ble_crc2m += out->crc2m_ok;
	res->ble_dhop += out->dhop_hits;
	res->ble_adv += out->adv_pkts;
	res->ble_aux += out->aux_pkts;
	for (uint32_t c = 0u; c < NOBLE_NUM_CH; c++) {
		if (out->ch_seen[c] > 0u) {
			db_acc[c] += out->ch_dbfs[c];
			db_cnt[c]++;
		}
		res->ble_ch_hits[c] = (uint16_t)(res->ble_ch_hits[c] +
						 out->ch_crc1m[c] + out->ch_crc2m[c] + out->ch_dhop[c]);
	}
	for (uint8_t i = 0u; i < out->n_pkts && res->ble_pkt_n < SDR_BLE_SD_MAX_PKTS; i++) {
		res->ble_pkts[res->ble_pkt_n++] = out->pkts[i];
	}
	for (uint8_t i = 0u; i < out->n_hops && res->ble_hop_n < SDR_BLE_SD_MAX_HOPS; i++) {
		res->ble_hops[res->ble_hop_n++] = out->hops[i];
	}
}

static uint32_t ble_capture_words(enum esp_sdr_rate rate, uint32_t *buf, bool *used_span_ok)
{
	struct esp_sdr_rx_span span = { 0 };
	if (esp_sdr_rx_capture_span_at(rate, ESP_SDR_RX_SPAN_MAX, 0u, 0u,
				       NULL, NULL, &span) == 0 && span.count >= 4096u) {
		const uint32_t copy_n = (span.count < ESP_SDR_RX_SPAN_MAX) ? span.count : ESP_SDR_RX_SPAN_MAX;
		esp_sdr_rx_span_copy(&span, 0u, copy_n, buf);
		if (used_span_ok) *used_span_ok = true;
		return copy_n;
	}
	if (used_span_ok) *used_span_ok = false;
	struct esp_sdr_rx_burst burst = { 0 };
	if (esp_sdr_rx_capture_at(rate, SR_WIN_SAMPS, &burst, 0u, 0u, NULL) == 0 &&
	    burst.words && burst.count >= 4096u) {
		const uint32_t copy_n = (burst.count < SR_WIN_SAMPS) ? (uint32_t)burst.count : SR_WIN_SAMPS;
		memcpy(buf, burst.words, (size_t)copy_n * sizeof(uint32_t));
		return copy_n;
	}
	return 0u;
}

void sdr_run_noble(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "ble_init_fail", sizeof(res->reason) - 1);
		return;
	}
	noble_ws_t *ws = (noble_ws_t *)alloc_prefer_internal(sizeof(*ws));
	uint32_t *buf = (uint32_t *)alloc_prefer_psram(
		(size_t)(ESP_SDR_RX_SPAN_MAX + 2048U) * sizeof(uint32_t));
	noble_scan_out_t *out = (noble_scan_out_t *)alloc_prefer_psram(sizeof(*out));
	if (!ws || !buf || !out) {
		free(out); free(buf); free(ws);
		strncpy(res->reason, "ble_oom", sizeof(res->reason) - 1);
		return;
	}
	noble_init(ws);
	res->ble_active = 1u;
	res->ble_gain = (int16_t)lock_optimal_rx_gain(2426u, 12, NULL);
	float db_acc[NOBLE_NUM_CH] = { 0 };
	uint16_t db_cnt[NOBLE_NUM_CH] = { 0 };
	const int64_t now = esp_timer_get_time();

	if (band == 41u) {
		/* Phase A (45%): 80 MS/s (lpf=0, 69 MHz passband), 2 steps covering all 40 BLE ch. */
		static const uint32_t c80[2] = { 2422u, 2458u };
		const int64_t pA_end = (deadline_us > now) ? (now + ((deadline_us - now) * 45LL) / 100LL) : 0LL;
		(void)esp_sdr_rx_set_lpf(0);
		for (int r = 0; r < 80 && !time_expired(pA_end); r++) {
			const uint32_t lo = c80[r & 1];
			if (esp_sdr_set_freq(lo) != 0) { vTaskDelay(1); continue; }
			bool span_ok = false;
			const uint32_t n = ble_capture_words(ESP_SDR_RATE_80MSPS, buf, &span_ok);
			if (n == 0u) { vTaskDelay(1); continue; }
			res->ble_c80++;
			if (span_ok) res->ble_span80_ok++;
			memset(out, 0, sizeof(*out));
			(void)noble_scan_words(ws, buf, (int)n, 80U, lo,
					       -(float)esp_sdr_get_lo_residual_hz(), out);
			ble_accumulate_out(res, out, db_acc, db_cnt);
			vTaskDelay(1);
		}
		/* Phase B (55%): 40 MS/s (lpf=12, 39 MHz passband), 3 steps across 2402..2480 MHz. */
		static const uint32_t c40[3] = { 2414u, 2442u, 2468u };
		(void)esp_sdr_rx_set_lpf(12);
		for (int r = 0; r < 120 && !time_expired(deadline_us); r++) {
			const uint32_t lo = c40[r % 3];
			if (esp_sdr_set_freq(lo) != 0) { vTaskDelay(1); continue; }
			const uint32_t n = ble_capture_words(ESP_SDR_RATE_40MSPS, buf, NULL);
			if (n == 0u) { vTaskDelay(1); continue; }
			res->ble_c40++;
			memset(out, 0, sizeof(*out));
			(void)noble_scan_words(ws, buf, (int)n, 40U, lo,
					       -(float)esp_sdr_get_lo_residual_hz(), out);
			ble_accumulate_out(res, out, db_acc, db_cnt);
			vTaskDelay(1);
		}
	} else {
		/* band==66: Hop-Hunter Dwell (75% parked on 2414 MHz watching Ch 37+38; 25% on 2468 MHz). */
		const int64_t pA_end = (deadline_us > now) ? (now + ((deadline_us - now) * 75LL) / 100LL) : 0LL;
		(void)esp_sdr_rx_set_lpf(12);
		for (int r = 0; r < 240 && !time_expired(deadline_us); r++) {
			const uint32_t lo = (!time_expired(pA_end)) ? 2414u : 2468u;
			if (esp_sdr_set_freq(lo) != 0) { vTaskDelay(1); continue; }
			const uint32_t n = ble_capture_words(ESP_SDR_RATE_40MSPS, buf, NULL);
			if (n == 0u) { vTaskDelay(1); continue; }
			res->ble_c40++;
			memset(out, 0, sizeof(*out));
			(void)noble_scan_words(ws, buf, (int)n, 40U, lo,
					       -(float)esp_sdr_get_lo_residual_hz(), out);
			ble_accumulate_out(res, out, db_acc, db_cnt);
			vTaskDelay(1);
		}
	}
	for (uint32_t c = 0u; c < NOBLE_NUM_CH; c++) {
		res->ble_ch_db[c] = (db_cnt[c] > 0u) ? (int8_t)lrintf(db_acc[c] / (float)db_cnt[c]) : -96;
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(out); free(buf); free(ws);
	res->ok = (res->ble_c80 > 0u || res->ble_c40 > 0u) || res->ok;
	printf("[NOBLE] Done: c80=%u(sp=%u) c40=%u 1M=%" PRIu32 " 2M=%" PRIu32 " dhop=%" PRIu32 " hops=%u g=%d\n",
	       (unsigned)res->ble_c80, (unsigned)res->ble_span80_ok, (unsigned)res->ble_c40,
	       res->ble_crc1m, res->ble_crc2m, res->ble_dhop, (unsigned)res->ble_hop_n,
	       (int)res->ble_gain);
}

/* ---- NoRadar v1.2 / NoAperture: 80 MS/s Dual-Carrier Interferometer & 1D CLEAN ---- */

static uint16_t capture_ap80_cpi(noradar_ap_pulse_t *pulses, uint16_t max_p,
				 uint64_t t_sf0_u0, int32_t ppb, int64_t deadline_us)
{
	const uint64_t period_cyc = (uint64_t)((int64_t)(5ULL * SR_NR_CYC_MS) *
					       (1000000000LL + ppb) / 1000000000LL);
	const uint64_t lead_cyc = (uint64_t)NORADAR_LEAD_80M * 3ULL; /* 25 us @ 240 MHz */
	uint64_t next_cyc = t_sf0_u0 - lead_cyc;
	for (int w = 0; w < 1024 && next_cyc < sdr_cycles64() + 2ULL * SR_NR_CYC_MS; w++) {
		next_cyc += period_cyc * 2ULL;
	}
	uint16_t got = 0U;
	for (uint16_t m = 0U; m < max_p && !time_expired(deadline_us); m++) {
		for (int w = 0; w < 64 && next_cyc < sdr_cycles64() + 240000ULL; w++) {
			next_cyc += period_cyc;
		}
		const int64_t lead_us = (int64_t)(next_cyc - sdr_cycles64()) / 240LL - 800LL;
		if (lead_us > 0) sdr_sleep_us((uint32_t)lead_us);
		struct esp_sdr_rx_burst burst = { 0 };
		uint64_t t0 = 0ULL;
		if (esp_sdr_rx_capture_at(ESP_SDR_RATE_80MSPS, SR_WIN_SAMPS, &burst,
					  next_cyc, 15000U, &t0) != 0 ||
		    !burst.words || burst.count < NORADAR_AP_S0_LEN) {
			next_cyc += period_cyc;
			continue;
		}
		memcpy(pulses[got].s0, burst.words, (size_t)NORADAR_AP_S0_LEN * sizeof(uint32_t));
		pulses[got].timing_err_cyc = (int32_t)((int64_t)t0 - (int64_t)next_cyc);
		got++;
		next_cyc += period_cyc;
	}
	return got;
}

void sdr_run_noaperture(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "ap_init_fail", sizeof(res->reason) - 1);
		return;
	}
	noradar_lte_ws_t *lws = alloc_lte_ws();
	lte_bucket_t *buckets = (lte_bucket_t *)alloc_prefer_psram(36U * sizeof(lte_bucket_t));
	lte_found_t *found = (lte_found_t *)alloc_prefer_psram(6U * sizeof(lte_found_t));
	uint32_t *cache_buf = (uint32_t *)alloc_prefer_psram(SR_LTE_CACHE_BYTES);
	if (!lws || !buckets || !found || !cache_buf) {
		free(cache_buf); free(found); free(buckets); free_lte_ws(lws);
		strncpy(res->reason, "ap_oom_init", sizeof(res->reason) - 1);
		return;
	}
	res->ap_active = 1u;
	res->ap_pci1 = -1;
	res->ap_pci2 = -1;
	const int nb = build_lte_5m_centers(band, buckets, 36);
	const int scan_n = (nb < 8) ? nb : 8;
	const uint32_t ref_mhz = (nb > 0) ? buckets[0].mhz : 2147u;
	res->ap_gain = (int16_t)lock_optimal_rx_gain(ref_mhz, ESP_SDR_RX_LPF_AUTO, &res->lte_rms);
	const int64_t scan_end = esp_timer_get_time() + 25000000LL;
	const int64_t scan_dl = (deadline_us > 0 && deadline_us < scan_end) ? deadline_us : scan_end;
	int nf = 0;
	for (int i = 0; i < scan_n && nf < 6 && !time_expired(scan_dl); i++) {
		const int shifts = (nf > 0 || esp_sdr_get_freq_corr_ppb() != 0) ? 1 : 6;
		nf = lte_scan_5mhz_window(lws, buckets[i].mhz, shifts, cache_buf,
					  found, nf, 6, &res->lte_pts, scan_dl, res);
		if (nf >= 2) {
			bool pair_ok = false;
			for (int a = 0; a < nf; a++) {
				for (int b = a + 1; b < nf; b++) {
					const long df = labs(found[b].khz - found[a].khz);
					if (df >= 10000 && df <= 35000) pair_ok = true;
				}
			}
			if (pair_ok) break;
		}
	}
	/* Companion +-30.0 MHz direct probe once a single carrier is locked. */
	if (nf == 1 && !time_expired(deadline_us)) {
		static const int32_t deltas[2] = { 30000, -30000 };
		const int32_t f_lo = (band == 2u) ? 1930000 : (band == 41u) ? 2496000 : (band == 7u) ? 2620000 : 2110000;
		const int32_t f_hi = (band == 2u) ? 1990000 : (band == 41u) ? 2690000 : (band == 7u) ? 2690000 : 2180000;
		const int64_t comp_dl = esp_timer_get_time() + 12000000LL;
		const int64_t cd = (deadline_us > 0 && deadline_us < comp_dl) ? deadline_us : comp_dl;
		(void)esp_sdr_set_freq_corr_ppb(found[0].ppb);
		for (int d = 0; d < 2 && nf < 2 && !time_expired(cd); d++) {
			const int32_t ck = found[0].khz + deltas[d];
			if (ck < f_lo || ck > f_hi) continue;
			nf = lte_scan_5mhz_window(lws, (uint32_t)(ck / 1000), 1, cache_buf,
						  found, nf, 6, &res->lte_pts, cd, res);
		}
	}
	int i1 = 0, i2 = -1;
	if (nf >= 2) {
		for (int a = 0; a < nf && i2 < 0; a++) {
			for (int b = a + 1; b < nf; b++) {
				const long df = labs(found[b].khz - found[a].khz);
				if (df >= 10000 && df <= 35000) {
					i1 = (found[a].khz < found[b].khz) ? a : b;
					i2 = (found[a].khz < found[b].khz) ? b : a;
					break;
				}
			}
		}
	}
	if (nf == 0) {
		free(cache_buf); free(found); free(buckets); free_lte_ws(lws);
		(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
		(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
		res->ok = true;
		strncpy(res->reason, "ap_no_cell", sizeof(res->reason) - 1);
		return;
	}
	int32_t f1_khz = found[i1].khz;
	int32_t f2_khz = (i2 >= 0) ? found[i2].khz : 0;
	int pci1 = found[i1].cell.pci;
	int pci2 = (i2 >= 0) ? found[i2].cell.pci : pci1;
	int prb1 = (found[i1].cell.nprb > 0) ? found[i1].cell.nprb : 25;
	int prb2 = (i2 >= 0 && found[i2].cell.nprb > 0) ? found[i2].cell.nprb : 25;
	const int32_t ppb = found[i1].ppb;
	const uint64_t t_sf0 = found[i1].t_sf0_u0;
	if (i2 < 0) {
		/* Pair locked carrier with strongest distinct bucket 10..35 MHz away (same PCI probe). */
		for (int i = 0; i < nb; i++) {
			const int32_t bk = (int32_t)buckets[i].mhz * 1000;
			const long df = labs(bk - f1_khz);
			if (df >= 10000 && df <= 35000) {
				f2_khz = (bk < f1_khz) ? bk : f1_khz;
				if (bk > f1_khz) { f2_khz = bk; } else { f2_khz = f1_khz; f1_khz = bk; }
				break;
			}
		}
		if (f2_khz == 0) f2_khz = f1_khz + 30000;
	}
	free(cache_buf); free(found); free(buckets); free_lte_ws(lws);
	res->ap_f1_khz = f1_khz;
	res->ap_f2_khz = f2_khz;
	res->ap_pci1 = (int16_t)pci1;
	res->ap_pci2 = (int16_t)pci2;
	res->ap_ppb = ppb;
	res->xtal_ppb = ppb;

	const uint32_t lo_khz = (uint32_t)((f1_khz + f2_khz) / 2);
	(void)esp_sdr_set_freq_corr_ppb(ppb);
	/* Calibrate 40 MS/s trigger-to-sample bias on locked carrier f1 before 80 MS/s CPI. */
	uint64_t t_sf0_cal = t_sf0;
	{
		(void)lock_optimal_rx_gain((uint32_t)(f1_khz / 1000), 12, NULL);
		(void)esp_sdr_set_freq_khz((uint32_t)f1_khz);
		vTaskDelay(pdMS_TO_TICKS(2));
		const uint64_t lead_cyc = (uint64_t)NORADAR_LEAD_40M * 6ULL;
		uint64_t at_cal = t_sf0 - lead_cyc;
		for (int w = 0; w < 512 && at_cal < sdr_cycles64() + 2ULL * SR_NR_CYC_MS; w++) {
			at_cal += NORADAR_FRAME_10MS_CYC;
		}
		const int64_t wait_us = (int64_t)(at_cal - sdr_cycles64()) / 240LL - 800LL;
		if (wait_us > 0) sdr_sleep_us((uint32_t)wait_us);
		struct esp_sdr_rx_burst cal_b = { 0 };
		uint64_t t0_cal = 0ULL;
		if (esp_sdr_rx_capture_at(ESP_SDR_RATE_40MSPS, SR_WIN_SAMPS, &cal_b,
					  at_cal, 15000U, &t0_cal) == 0 && cal_b.count >= 15300U) {
			const int u0_cal = noradar_refine_cp_40m(cal_b.words, (int)cal_b.count,
								 (int)NORADAR_LEAD_40M, 750);
			t_sf0_cal = t_sf0 + (uint64_t)((int64_t)(u0_cal - (int)NORADAR_LEAD_40M) * 6LL +
						       ((int64_t)t0_cal - (int64_t)at_cal));
		}
	}
	res->ap_gain = (int16_t)lock_optimal_rx_gain(lo_khz / 1000u, 6, NULL);
	(void)esp_sdr_set_freq_khz(lo_khz);
	vTaskDelay(pdMS_TO_TICKS(2));
	const float lo_res = (float)esp_sdr_get_lo_residual_hz();

	/* Probe 10x 80 MS/s 3-bank gapless spans to measure live hardware seam reliability. */
	for (int p = 0; p < 10 && !time_expired(deadline_us); p++) {
		struct esp_sdr_rx_span sp = { 0 };
		res->ap_span80_try++;
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_80MSPS, ESP_SDR_RX_SPAN_MAX,
					       0u, 0u, NULL, NULL, &sp) == 0 && sp.count >= 4096u) {
			res->ap_span80_ok++;
		}
		vTaskDelay(1);
	}
	noradar_ap_pulse_t *pulses = (noradar_ap_pulse_t *)alloc_prefer_psram(
		(size_t)NORADAR_AP_MAX_PULSES * sizeof(noradar_ap_pulse_t));
	noradar_ap_ws_t *aws = (noradar_ap_ws_t *)alloc_prefer_psram(sizeof(*aws));
	if (!pulses || !aws) {
		free(aws); free(pulses);
		(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
		(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
		res->ok = true;
		strncpy(res->reason, "ap_oom_cpi", sizeof(res->reason) - 1);
		return;
	}
	const uint16_t got = capture_ap80_cpi(pulses, NORADAR_AP_MAX_PULSES, t_sf0_cal, ppb, deadline_us);
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	if (got >= 16U) {
		const float if1_hz = (float)(f1_khz - (int32_t)lo_khz) * 1000.0f - lo_res;
		const float if2_hz = (float)(f2_khz - (int32_t)lo_khz) * 1000.0f - lo_res;
		res->ok = noradar_process_dual80_cpi(pulses, got, pci1, prb1, if1_hz,
						     pci2, prb2, if2_hz, 0.0f, 200.0f,
						     aws, &res->ap);
		printf("[AP80] Done: M=%u sp=%u/%u dual=%d xcoh=%.1fdB dt=%.1fns fwhm=%.1f->%.1fm pk=%u\n",
		       (unsigned)res->ap.pulses, (unsigned)res->ap_span80_ok, (unsigned)res->ap_span80_try,
		       res->ap.dual_lock ? 1 : 0, (double)res->ap.xcoh_db, (double)res->ap.sync_dt_ns,
		       (double)res->ap.fwhm_single_m, (double)res->ap.fwhm_clean_m,
		       (unsigned)res->ap.n_peaks);
	} else {
		res->ok = true;
		strncpy(res->reason, "ap_short_cpi", sizeof(res->reason) - 1);
	}
	free(aws); free(pulses);
}

/* ---- NoPresence: Raw-IQ 40/80 MS/s Zero-MAC Passive Wi-Fi Sensing ---- */

static void pres_tri80_survey(nopres_ws_t *ws, uint32_t *wbuf, nopres_result_t *p,
			      int64_t deadline_us)
{
	float sum_db[NOPRES_TRI_CH] = { 0.0f, 0.0f, 0.0f };
	uint16_t hits_acc[NOPRES_TRI_CH] = { 0u, 0u, 0u };
	uint16_t ok_n = 0u, try_n = 0u;
	(void)lock_optimal_rx_gain(2437u, 0, NULL);
	(void)esp_sdr_set_freq(2437u);
	vTaskDelay(pdMS_TO_TICKS(2));
	const int64_t t_end = esp_timer_get_time() + 3000000LL;
	for (int s = 0; s < 30 && esp_timer_get_time() < t_end && !time_expired(deadline_us); s++) {
		try_n++;
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_80MSPS, ESP_SDR_RX_SPAN_MAX,
					       0u, 0u, NULL, NULL, &sp) == 0 && sp.count >= 1600u) {
			const uint32_t cn = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
			esp_sdr_rx_span_copy(&sp, 0u, cn, wbuf);
			float dbs[NOPRES_TRI_CH];
			uint16_t h[NOPRES_TRI_CH];
			nopres_scan_tri80m(wbuf, (size_t)cn, ws, dbs, h);
			for (int c = 0; c < NOPRES_TRI_CH; c++) {
				sum_db[c] += dbs[c];
				hits_acc[c] = (uint16_t)(hits_acc[c] + h[c]);
			}
			ok_n++;
		}
		if ((s & 3) == 3) vTaskDelay(1);
	}
	p->tri_ok = ok_n;
	p->tri_try = try_n;
	for (int c = 0; c < NOPRES_TRI_CH; c++) {
		p->tri_db[c] = (ok_n > 0u) ? (sum_db[c] / (float)ok_n) : -96.0f;
		p->tri_hits[c] = hits_acc[c];
	}
}

static void pres_pick_channel(uint16_t req, const nopres_result_t *p, uint8_t *ch_out, uint16_t *mhz_out)
{
	static const uint8_t ch_tab[NOPRES_TRI_CH] = { 1u, 6u, 11u };
	static const uint16_t mhz_tab[NOPRES_TRI_CH] = { 2412u, 2437u, 2462u };
	if (req == 1u) { *ch_out = 1u; *mhz_out = 2412u; return; }
	if (req == 6u) { *ch_out = 6u; *mhz_out = 2437u; return; }
	if (req == 11u) { *ch_out = 11u; *mhz_out = 2462u; return; }
	int best = 1;
	for (int c = 0; c < NOPRES_TRI_CH; c++) {
		if (p->tri_hits[c] > p->tri_hits[best] ||
		    (p->tri_hits[c] == p->tri_hits[best] && p->tri_db[c] > p->tri_db[best])) {
			best = c;
		}
	}
	*ch_out = ch_tab[best];
	*mhz_out = mhz_tab[best];
}

void sdr_run_nopresence(uint16_t band_or_ch, int64_t deadline_us, sdr_run_result_t *res)
{
	res->pres_active = 1u;
	memset(&res->pres, 0, sizeof(res->pres));
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "pres_init_fail", sizeof(res->reason) - 1);
		return;
	}
	nopres_ws_t *ws = (nopres_ws_t *)alloc_prefer_psram(sizeof(*ws));
	uint32_t *wbuf = (uint32_t *)alloc_prefer_psram((size_t)(ESP_SDR_RX_SPAN_MAX + 2048U) * sizeof(uint32_t));
	if (!ws || !wbuf) {
		free(wbuf); free(ws);
		strncpy(res->reason, "pres_oom", sizeof(res->reason) - 1);
		return;
	}
	nopres_init(ws);
	const int64_t stop_us = (deadline_us > 1500000LL) ? (deadline_us - 1500000LL)
							  : (esp_timer_get_time() + 60000000LL);
	pres_tri80_survey(ws, wbuf, &res->pres, stop_us);
	uint8_t ch = 6u;
	uint16_t mhz = 2437u;
	pres_pick_channel(band_or_ch, &res->pres, &ch, &mhz);
	res->pres.ch = ch;
	res->pres.mhz = mhz;
	printf("[NOPRES] tri80=%u/%u hits=[%u,%u,%u] db=[%.1f,%.1f,%.1f] -> Ch %u (%u MHz)\n",
	       (unsigned)res->pres.tri_ok, (unsigned)res->pres.tri_try,
	       (unsigned)res->pres.tri_hits[0], (unsigned)res->pres.tri_hits[1], (unsigned)res->pres.tri_hits[2],
	       (double)res->pres.tri_db[0], (double)res->pres.tri_db[1], (double)res->pres.tri_db[2],
	       (unsigned)ch, (unsigned)mhz);

	/* Lock manual linear gain for the entire dwell so AGC never injects steps */
	res->pres.gain = (int16_t)lock_optimal_rx_gain(mhz, 12, NULL);
	(void)esp_sdr_set_freq(mhz);
	vTaskDelay(pdMS_TO_TICKS(2));
	const int64_t t_dwell0 = esp_timer_get_time();
	int64_t last_ing_us = -1000000LL;
	nopres_frame_t fr[4];
	for (uint32_t s = 0u; s < 40000u && esp_timer_get_time() < stop_us; s++) {
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_40MSPS, ESP_SDR_RX_SPAN_MAX,
					       0u, 0u, NULL, NULL, &sp) == 0 && sp.count >= 640u) {
			const uint32_t cn = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
			esp_sdr_rx_span_copy(&sp, 0u, cn, wbuf);
			const int64_t now_us = esp_timer_get_time();
			const double t_s = (double)(now_us - t_dwell0) * 1.0e-6;
			const int n = nopres_scan_40m(wbuf, (size_t)cn, t_s, mhz, ws, fr, 4);
			if (n > 0 && (now_us - last_ing_us) >= 100000LL) {
				if (nopres_ingest_frame(ws, &fr[0]) >= 0) {
					last_ing_us = now_us;
				}
			}
			res->pres.caps_40m++;
		}
		if ((s & 7u) == 7u) vTaskDelay(1);
		uint16_t max_lk = 0u;
		for (int l = 0; l < (int)ws->n_links; l++) {
			if (ws->links[l].frames > max_lk) max_lk = ws->links[l].frames;
		}
		const double el_s = (double)(esp_timer_get_time() - t_dwell0) * 1.0e-6;
		if (max_lk >= NOPRES_MAX_FRAMES && el_s >= 45.0) break;
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	res->ok = nopres_finalize(ws, &res->pres);
	printf("[NOPRES] Done: state=%s caps=%lu fr=%lu stf=%lu rej=%lu/%lu/%lu links=%u dom=%u dwell=%.1fs rms=%.3f cv=%.3f eig=%.2f resp=%.1fbpm(%.1fdB,fap=%.2e)\n",
	       nopres_state_name(res->pres.state), (unsigned long)res->pres.caps_40m,
	       (unsigned long)res->pres.frames_total, (unsigned long)res->pres.diag_stf,
	       (unsigned long)res->pres.diag_rej_snr, (unsigned long)res->pres.diag_rej_grd,
	       (unsigned long)res->pres.diag_rej_sm, (unsigned)res->pres.n_links,
	       (unsigned)res->pres.dom_frames, (double)res->pres.dwell_s,
	       (double)res->pres.csi_rms_diff, (double)res->pres.amp_cv,
	       (double)res->pres.eigen_ratio, (double)res->pres.resp_bpm,
	       (double)res->pres.resp_snr_db, (double)res->pres.resp_fap);
	free(wbuf);
	free(ws);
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

/* ---- NoDECT: Simultaneous 5-Ch US DECT 6.0 (16 MS/s) / 10-Ch EU DECT (40 MS/s) ---- */

static void dect_record_cluster(nodect_run_result_t *d, const nodect_frame_t *fr)
{
	if (!fr->rcrc_ok || fr->rfpi_hash16 == 0u) return;
	for (uint8_t i = 0u; i < d->n_clusters; i++) {
		nodect_cluster_t *cl = &d->clusters[i];
		if (cl->rfpi_hash16 == fr->rfpi_hash16 && cl->ch == fr->ch) {
			const float n = (float)cl->frames;
			cl->snr_db = (cl->snr_db * n + fr->snr_db) / (n + 1.0f);
			cl->cfo_hz = (cl->cfo_hz * n + fr->cfo_hz) / (n + 1.0f);
			cl->dev_khz = (cl->dev_khz * n + fr->dev_khz) / (n + 1.0f);
			cl->frames++;
			return;
		}
	}
	if (d->n_clusters >= NODECT_MAX_CLUSTERS) return;
	nodect_cluster_t *cl = &d->clusters[d->n_clusters++];
	cl->rfpi_hash16 = fr->rfpi_hash16;
	cl->ari_class = fr->ari_class;
	cl->ch = fr->ch;
	cl->frames = 1u;
	cl->snr_db = fr->snr_db;
	cl->cfo_hz = fr->cfo_hz;
	cl->dev_khz = fr->dev_khz;
}

static void dect_accum_out(nodect_run_result_t *d, uint8_t ch, const nodect_scan_out_t *out,
			   float db_acc[NODECT_MAX_CH], uint16_t db_cnt[NODECT_MAX_CH],
			   uint64_t span_t0, int dec, bool *have_lock, uint8_t *lock_ch,
			   uint64_t *lock_t0)
{
	if (ch >= NODECT_MAX_CH) return;
	if (isfinite(out->ch_dbfs)) {
		db_acc[ch] += out->ch_dbfs;
		db_cnt[ch]++;
	}
	if (db_cnt[ch] == 1u || out->peak_blk_dbfs > d->ch_pk_db[ch]) {
		d->ch_pk_db[ch] = out->peak_blk_dbfs;
	}
	d->ch_bursts[ch] = (uint16_t)(d->ch_bursts[ch] + out->burst_blocks);
	d->ch_sync[ch] = (uint16_t)(d->ch_sync[ch] + out->sync_hits);
	d->ch_crc[ch] = (uint16_t)(d->ch_crc[ch] + out->crc_ok);
	d->sync_hits += out->sync_hits;
	d->crc_ok += out->crc_ok;
	d->rfp_crc += out->rfp_crc;
	d->pp_crc += out->pp_crc;
	for (int t = 0; t < 8; t++) d->ta_counts[t] += out->ta_counts[t];
	for (uint32_t f = 0u; f < out->n_frames; f++) {
		const nodect_frame_t *fr = &out->frames[f];
		if (fr->ta == NODECT_TA_NT) dect_record_cluster(d, fr);
		if (fr->ta == NODECT_TA_QT && fr->q_type == 0u && !d->qt_valid) {
			d->qt_valid = 1u;
			d->qt_sn = fr->sn;
			d->qt_cn = fr->cn;
			d->qt_pscn = fr->pscn;
			d->qt_carriers = fr->rf_carriers;
		}
		if (d->n_frames < SDR_DECT_MAX_FRAMES) d->frames[d->n_frames++] = *fr;
		if (have_lock && !(*have_lock) && fr->is_rfp) {
			*have_lock = true;
			*lock_ch = ch;
			*lock_t0 = span_t0 + (uint64_t)fr->sync_pos_4m * (uint64_t)(dec * 15);
		}
	}
}

static void dect_followup_lock(nodect_ws_t *ws, uint32_t *buf, uint8_t band_eu,
			       uint8_t lock_ch, uint64_t lock_t0, int32_t xtal_ppb,
			       int64_t deadline_us, float db_acc[NODECT_MAX_CH],
			       uint16_t db_cnt[NODECT_MAX_CH], nodect_run_result_t *d)
{
	const uint32_t lo_khz = band_eu ? NODECT_LO_EU_KHZ : NODECT_LO_US_KHZ;
	const enum esp_sdr_rate rate = band_eu ? ESP_SDR_RATE_40MSPS : ESP_SDR_RATE_16MSPS;
	const int dec = band_eu ? 10 : 4;
	const uint64_t period = (uint64_t)llround(2400000.0 * (1.0 + (double)xtal_ppb * 1e-9));
	const int trc = esp_sdr_set_freq_khz(lo_khz);
	if (trc != 0 && trc != -ERANGE) return;
	const float lo_off = -(float)esp_sdr_get_lo_residual_hz();
	const float mix_hz = ((float)nodect_ch_khz(band_eu, lock_ch) - (float)lo_khz) * 1000.0f + lo_off;
	double j_sum = 0.0;
	int j_cnt = 0;
	for (uint64_t m = 1ULL; m <= 16ULL && !time_expired(deadline_us); m++) {
		uint64_t t_exp = lock_t0 + m * period;
		const uint64_t now_c = sdr_cycles64();
		while (t_exp < now_c + 520000ULL) t_exp += period;
		const uint64_t t_at = t_exp - 48000ULL;
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(rate, ESP_SDR_RX_SPAN_MAX, t_at, 3000u,
					       NULL, NULL, &sp) != 0 || sp.count < 8192u) {
			continue;
		}
		const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
		esp_sdr_rx_span_copy(&sp, 0u, n, buf);
		d->lock_caps++;
		nodect_scan_out_t out;
		nodect_scan_chan_words(ws, buf, (int)n, dec, mix_hz, lock_ch, &out);
		dect_accum_out(d, lock_ch, &out, db_acc, db_cnt, sp.t0, dec, NULL, NULL, NULL);
		if (out.n_frames > 0u) {
			const uint64_t t_got = sp.t0 + (uint64_t)out.frames[0].sync_pos_4m * (uint64_t)(dec * 15);
			const double err_us = ((double)((int64_t)t_got - (int64_t)t_exp)) / 240.0;
			j_sum += err_us * err_us;
			j_cnt++;
		}
		vTaskDelay(1);
	}
	if (j_cnt > 0) d->frame_jitter_us = (float)sqrt(j_sum / (double)j_cnt);
}

void sdr_run_nodect(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "dect_init_fail", sizeof(res->reason) - 1);
		return;
	}
	nodect_ws_t *ws = (nodect_ws_t *)alloc_prefer_psram(sizeof(*ws));
	uint32_t *buf = (uint32_t *)alloc_prefer_psram(
		(size_t)(ESP_SDR_RX_SPAN_MAX + 2048U) * sizeof(uint32_t));
	if (!ws || !buf) {
		free(buf); free(ws);
		strncpy(res->reason, "dect_oom", sizeof(res->reason) - 1);
		return;
	}
	nodect_init(ws);
	nodect_run_result_t *d = &res->dect;
	memset(d, 0, sizeof(*d));
	res->dect_active = 1u;
	d->band_eu = (band == 18u) ? 1u : 0u;
	const uint32_t lo_khz = d->band_eu ? NODECT_LO_EU_KHZ : NODECT_LO_US_KHZ;
	const uint32_t nch = nodect_band_nch(d->band_eu);
	const int dec = d->band_eu ? 10 : 4;
	const enum esp_sdr_rate rate = d->band_eu ? ESP_SDR_RATE_40MSPS : ESP_SDR_RATE_16MSPS;
	int gain = lock_optimal_rx_gain(lo_khz / 1000u, ESP_SDR_RX_LPF_AUTO, NULL);
	if (gain < 42) gain = 42;
	if (gain > 62) gain = 62;
	(void)esp_sdr_rx_set_gain(gain);
	d->gain = (int16_t)gain;
	(void)esp_sdr_rx_set_lpf(d->band_eu ? 12 : ESP_SDR_RX_LPF_AUTO);

	float db_acc[NODECT_MAX_CH] = { 0 };
	uint16_t db_cnt[NODECT_MAX_CH] = { 0 };
	bool have_lock = false;
	uint8_t lock_ch = 0u;
	uint64_t lock_t0 = 0ULL;
	const int64_t now = esp_timer_get_time();
	const int64_t pA_end = (deadline_us > now) ? (now + ((deadline_us - now) * 75LL) / 100LL) : 0LL;
	uint64_t t_base = sdr_cycles64() + 720000ULL;

	const int trc_dect = esp_sdr_set_freq_khz(lo_khz);
	if (trc_dect == 0 || trc_dect == -ERANGE) {
		const float lo_off = -(float)esp_sdr_get_lo_residual_hz();
		for (uint32_t k = 0u; k < 240u && !time_expired(pA_end); k++) {
			uint64_t t_at = t_base + (uint64_t)k * 600000ULL; /* 2.5 ms step tiles 10 ms frame */
			const uint64_t nc = sdr_cycles64();
			if (t_at < nc + 480000ULL) t_at = nc + 480000ULL;
			struct esp_sdr_rx_span sp = { 0 };
			if (esp_sdr_rx_capture_span_at(rate, ESP_SDR_RX_SPAN_MAX, t_at, 3000u,
						       NULL, NULL, &sp) != 0 || sp.count < 8192u) {
				continue;
			}
			const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
			esp_sdr_rx_span_copy(&sp, 0u, n, buf);
			if (d->band_eu) d->caps_40m++;
			else d->caps_16m++;
			for (uint32_t c = 0u; c < nch && !time_expired(pA_end); c++) {
				const float off = ((float)nodect_ch_khz(d->band_eu, (uint8_t)c) -
						   (float)lo_khz) * 1000.0f + lo_off;
				nodect_scan_out_t out;
				nodect_scan_chan_words(ws, buf, (int)n, dec, off, (uint8_t)c, &out);
				dect_accum_out(d, (uint8_t)c, &out, db_acc, db_cnt, sp.t0, dec,
					       &have_lock, &lock_ch, &lock_t0);
			}
			vTaskDelay(1);
		}
		if (have_lock && !time_expired(deadline_us)) {
			dect_followup_lock(ws, buf, d->band_eu, lock_ch, lock_t0, res->xtal_ppb,
					   deadline_us, db_acc, db_cnt, d);
		}
	}
	for (uint32_t c = 0u; c < nch; c++) {
		d->ch_db[c] = (db_cnt[c] > 0u) ? (db_acc[c] / (float)db_cnt[c]) : -96.0f;
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(buf); free(ws);
	res->ok = (d->caps_16m > 0u || d->caps_40m > 0u) || res->ok;
	printf("[NODECT] Done: band=%s g=%d c16=%u c40=%u lk=%u sync=%" PRIu32 " crc=%" PRIu32
	       " (rfp=%" PRIu32 " pp=%" PRIu32 ") jit=%.1fus\n",
	       d->band_eu ? "EU" : "US6", (int)d->gain, (unsigned)d->caps_16m,
	       (unsigned)d->caps_40m, (unsigned)d->lock_caps, d->sync_hits, d->crc_ok,
	       d->rfp_crc, d->pp_crc, (double)d->frame_jitter_us);
}

/* ---- NoBTClassic: Simultaneous 69-Ch 80 MS/s / 35-Ch 40 MS/s BR/EDR FHSS ---- */

static void btcl_accum_out(nobtcl_run_result_t *b, const nobtcl_scan_out_t *out,
			   float db_acc[NOBTCL_NUM_CH], uint16_t db_cnt[NOBTCL_NUM_CH])
{
	b->ac_hits += out->ac_hits;
	b->giac_hits += out->giac_hits;
	b->liac_hits += out->liac_hits;
	b->br_hits += out->br_hits;
	b->edr_hits += out->edr_hits;
	b->id_hits += out->id_hits;
	b->odd_bursts += out->odd_bursts;
	b->even_bursts += out->even_bursts;
	for (uint32_t c = 0u; c < NOBTCL_NUM_CH; c++) {
		if (out->ch_seen[c] > 0u && isfinite(out->ch_dbfs[c])) {
			db_acc[c] += out->ch_dbfs[c];
			db_cnt[c]++;
		}
		b->ch_bursts[c] = (uint16_t)(b->ch_bursts[c] + out->ch_bursts[c]);
		b->ch_ac[c] = (uint16_t)(b->ch_ac[c] + out->ch_ac[c]);
	}
	for (uint8_t i = 0u; i < out->n_pkts && b->n_pkts < SDR_BTCL_MAX_PKTS; i++) {
		b->pkts[b->n_pkts++] = out->pkts[i];
	}
	for (uint8_t i = 0u; i < out->n_hops && b->n_hops < SDR_BTCL_MAX_HOPS; i++) {
		b->hops[b->n_hops++] = out->hops[i];
	}
}

void sdr_run_nobtcl(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	(void)band;
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "btcl_init_fail", sizeof(res->reason) - 1);
		return;
	}
	nobtcl_ws_t *ws = (nobtcl_ws_t *)alloc_prefer_psram(sizeof(*ws));
	nobtcl_scan_out_t *out = (nobtcl_scan_out_t *)alloc_prefer_psram(sizeof(*out));
	uint32_t *buf = (uint32_t *)alloc_prefer_psram(
		(size_t)(ESP_SDR_RX_SPAN_MAX + 2048U) * sizeof(uint32_t));
	if (!ws || !out || !buf) {
		free(buf); free(out); free(ws);
		strncpy(res->reason, "btcl_oom", sizeof(res->reason) - 1);
		return;
	}
	nobtcl_init(ws);
	nobtcl_run_result_t *b = &res->btcl;
	memset(b, 0, sizeof(*b));
	res->btcl_active = 1u;
	int gain = lock_optimal_rx_gain(2441u, 0, NULL);
	if (gain < 44) gain = 44;
	if (gain > 54) gain = 54;
	(void)esp_sdr_rx_set_gain(gain);
	b->gain = (int16_t)gain;

	float db_acc[NOBTCL_NUM_CH] = { 0 };
	uint16_t db_cnt[NOBTCL_NUM_CH] = { 0 };
	const int64_t now = esp_timer_get_time();
	const int64_t pA_end = (deadline_us > now) ? (now + ((deadline_us - now) * 55LL) / 100LL) : 0LL;

	/* Phase A: 80 MS/s dual-LO (2436/2446 MHz -> 69 ch/span, 79/79 total) */
	static const uint32_t lo80[2] = { 2436u, 2446u };
	(void)esp_sdr_rx_set_lpf(0);
	for (uint32_t k = 0u; k < 200u && !time_expired(pA_end); k++) {
		const uint32_t lo = lo80[k & 1u];
		if (esp_sdr_set_freq(lo) != 0) continue;
		const float lo_off = -(float)esp_sdr_get_lo_residual_hz();
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_80MSPS, ESP_SDR_RX_SPAN_MAX,
					       0u, 0u, NULL, NULL, &sp) != 0) {
			continue;
		}
		b->caps_80m++;
		if (sp.count >= 4096u) {
			b->span80_ok++;
			const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
			esp_sdr_rx_span_copy(&sp, 0u, n, buf);
			memset(out, 0, sizeof(*out));
			if (nobtcl_scan_words(ws, buf, (int)n, 80u, lo, lo_off, out) == 0) {
				btcl_accum_out(b, out, db_acc, db_cnt);
			}
		}
		vTaskDelay(1);
	}
	/* Phase B: 40 MS/s dual-LO (2420/2460 MHz -> 1,152 us continuous for 625 us hop-pairs) */
	static const uint32_t lo40[2] = { 2420u, 2460u };
	(void)esp_sdr_rx_set_lpf(12);
	for (uint32_t k = 0u; k < 200u && !time_expired(deadline_us); k++) {
		const uint32_t lo = lo40[k & 1u];
		if (esp_sdr_set_freq(lo) != 0) continue;
		const float lo_off = -(float)esp_sdr_get_lo_residual_hz();
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_40MSPS, ESP_SDR_RX_SPAN_MAX,
					       0u, 0u, NULL, NULL, &sp) != 0 || sp.count < 4096u) {
			continue;
		}
		b->caps_40m++;
		const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
		esp_sdr_rx_span_copy(&sp, 0u, n, buf);
		memset(out, 0, sizeof(*out));
		if (nobtcl_scan_words(ws, buf, (int)n, 40u, lo, lo_off, out) == 0) {
			btcl_accum_out(b, out, db_acc, db_cnt);
		}
		vTaskDelay(1);
	}
	for (uint32_t c = 0u; c < NOBTCL_NUM_CH; c++) {
		b->ch_db[c] = (db_cnt[c] > 0u) ? (db_acc[c] / (float)db_cnt[c]) : -96.0f;
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(buf); free(out); free(ws);
	res->ok = (b->span80_ok > 0u || b->caps_40m > 0u) || res->ok;
	printf("[NOBTCL] Done: g=%d c80=%u/%u c40=%u ac=%" PRIu32 " (giac=%" PRIu32
	       " liac=%" PRIu32 " br=%" PRIu32 " edr=%" PRIu32 " id=%" PRIu32
	       ") hops=%u odd=%" PRIu32 " even=%" PRIu32 "\n",
	       (int)b->gain, (unsigned)b->span80_ok, (unsigned)b->caps_80m, (unsigned)b->caps_40m,
	       b->ac_hits, b->giac_hits, b->liac_hits, b->br_hits, b->edr_hits, b->id_hits,
	       (unsigned)b->n_hops, b->odd_bursts, b->even_bursts);
}

/* ---- NoGSM: Simultaneous 75-ARFCN 16 MS/s PCS-1900 / DCS-1800 FCCH+SCH ---- */

typedef struct {
	uint16_t arfcn;
	float cfo_hz;
	float rho;
	float snr_db;
	uint64_t t_fcch_cyc;
} gsm_fcch_cand_t;

static uint16_t gsm_arfcn_base(uint8_t band_dcs)
{
	return band_dcs ? 698u : 512u;
}

static void gsm_record_fcch(nogsm_run_result_t *g, uint16_t arfcn, uint8_t sync_ok,
			    uint8_t crc_ok, uint8_t from_fcch, float cfo_hz,
			    float rho, float snr_db, const nogsm_sch_out_t *sch)
{
	for (uint8_t i = 0u; i < g->n_cells; i++) {
		nogsm_cell_t *c = &g->cells[i];
		if (c->arfcn == arfcn) {
			if (crc_ok && !c->crc_ok) {
				c->crc_ok = 1u; c->sync_found = 1u;
				c->ncc = sch->ncc; c->bcc = sch->bcc; c->bsic = sch->bsic;
				c->fn = sch->fn; c->cfo_hz = sch->cfo_hz;
				c->snr_db = sch->snr_db; c->rho = sch->rho_sch;
				memcpy(c->cir_db, sch->cir_db, sizeof(c->cir_db));
			} else if (sync_ok && !c->crc_ok && rho > c->rho) {
				c->sync_found = 1u; c->rho = rho;
				c->cfo_hz = cfo_hz; c->snr_db = snr_db;
			}
			return;
		}
	}
	if (g->n_cells >= SDR_GSM_MAX_CELLS) return;
	nogsm_cell_t *c = &g->cells[g->n_cells++];
	memset(c, 0, sizeof(*c));
	c->arfcn = arfcn; c->from_fcch = from_fcch;
	c->sync_found = sync_ok; c->crc_ok = crc_ok;
	c->cfo_hz = cfo_hz; c->rho = rho; c->snr_db = snr_db;
	if (crc_ok && sch) {
		c->ncc = sch->ncc; c->bcc = sch->bcc; c->bsic = sch->bsic;
		c->fn = sch->fn; c->cfo_hz = sch->cfo_hz;
		c->snr_db = sch->snr_db; c->rho = sch->rho_sch;
		memcpy(c->cir_db, sch->cir_db, sizeof(c->cir_db));
	}
}

static void gsm_rank_peaks(nogsm_run_result_t *g, const float best_rho[SDR_GSM_MAX_CH],
			   const float best_hz[SDR_GSM_MAX_CH])
{
	const uint16_t base = gsm_arfcn_base(g->band_dcs);
	int16_t prom[SDR_GSM_MAX_CH] = { 0 };
	uint8_t used[SDR_GSM_MAX_CH] = { 0 };
	for (uint16_t i = 0u; i < g->n_ch; i++) {
		int16_t nbr[12];
		int nn = 0;
		for (int d = -6; d <= 6; d++) {
			if (d >= -1 && d <= 1) continue;
			const int j = (int)i + d;
			if (j >= 0 && j < (int)g->n_ch && nn < 12) nbr[nn++] = g->ch_db10[j];
		}
		for (int a = 0; a < nn - 1; a++) {
			for (int b = a + 1; b < nn; b++) {
				if (nbr[b] < nbr[a]) { int16_t t = nbr[a]; nbr[a] = nbr[b]; nbr[b] = t; }
			}
		}
		const int16_t med = (nn > 0) ? nbr[nn / 2] : g->ch_db10[i];
		prom[i] = (int16_t)(g->ch_db10[i] - med);
	}
	g->n_peaks = 0u;
	for (uint8_t k = 0u; k < SDR_GSM_MAX_PEAKS; k++) {
		int best_i = -1;
		int16_t best_sc = -30000;
		for (uint16_t i = 0u; i < g->n_ch; i++) {
			if (used[i] || g->ch_db10[i] <= -900) continue;
			if (prom[i] > best_sc) { best_sc = prom[i]; best_i = (int)i; }
		}
		if (best_i < 0) break;
		for (int d = -2; d <= 2; d++) {
			const int j = best_i + d;
			if (j >= 0 && j < (int)g->n_ch) used[j] = 1u;
		}
		nogsm_peak_t *pk = &g->peaks[g->n_peaks++];
		pk->arfcn = (uint16_t)(base + (uint16_t)best_i);
		pk->db10 = g->ch_db10[best_i];
		pk->prom10 = prom[best_i];
		pk->best_rho = best_rho[best_i];
		pk->best_hz = best_hz[best_i];
	}
}

static void gsm_probe_target(nogsm_ws_t *ws, uint32_t *buf, uint8_t band_dcs,
			     uint16_t arfcn, float cfo_hint, uint64_t fcch_cyc,
			     int32_t xtal_ppb, int64_t deadline_us, nogsm_run_result_t *g)
{
	const uint32_t f_khz = nogsm_arfcn_khz(band_dcs, arfcn);
	if (f_khz == 0u) return;
	const uint32_t lo_khz = f_khz + 400u; /* off-DC by -400 kHz */
	const int trc = esp_sdr_set_freq_khz(lo_khz);
	if (trc != 0 && trc != -ERANGE) return;
	const float lo_off = -(float)esp_sdr_get_lo_residual_hz();
	const float mix_base = ((float)f_khz - (float)lo_khz) * 1000.0f + lo_off;
	const uint64_t p52 = nogsm_52frame_cycles(xtal_ppb);
	const uint32_t tries = (fcch_cyc > 0ULL) ? 6u : 12u;
	for (uint32_t k = 0u; k < tries && !time_expired(deadline_us); k++) {
		struct esp_sdr_rx_span sp = { 0 };
		uint64_t t_at = 0ULL;
		if (fcch_cyc > 0ULL) {
			uint64_t t_exp = fcch_cyc + (uint64_t)(k + 1u) * p52;
			const uint64_t now_c = sdr_cycles64();
			while (t_exp < now_c + 600000ULL) t_exp += p52;
			t_at = t_exp - 345600ULL; /* center inside 2.880 ms span */
			const int64_t wait_ms = (int64_t)((t_at > now_c + 720000ULL) ?
							  ((t_at - now_c - 600000ULL) / 240000ULL) : 0ULL);
			if (wait_ms > 0) vTaskDelay(pdMS_TO_TICKS((uint32_t)wait_ms));
		} else {
			vTaskDelay(pdMS_TO_TICKS(5));
			t_at = 0ULL;
		}
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
					       t_at, 3500u, NULL, NULL, &sp) != 0 || sp.count < 8192u) {
			continue;
		}
		const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
		esp_sdr_rx_span_copy(&sp, 0u, n, buf);
		g->sch_caps++;
		float f_cfo = 0.0f, f_rho = 0.0f, f_snr = -99.0f;
		if (fcch_cyc == 0ULL && nogsm_detect_fcch_4x(ws, buf, (int)n, mix_base,
							     &f_cfo, &f_rho, &f_snr, NULL)) {
			g->fcch_hits++;
			cfo_hint = f_cfo;
			gsm_record_fcch(g, arfcn, 0u, 0u, 1u, f_cfo, f_rho, f_snr, NULL);
		}
		nogsm_sch_out_t sch;
		if (nogsm_decode_sch_16m(ws, buf, (int)n, mix_base + cfo_hint, &sch)) {
			g->sch_sync++; g->sch_ok++;
			gsm_record_fcch(g, arfcn, 1u, 1u, (fcch_cyc > 0ULL) ? 1u : 0u,
					sch.cfo_hz + cfo_hint, sch.rho_sch, sch.snr_db, &sch);
			printf("[NOGSM] SCH OK ARFCN=%u BSIC=%u/%u FN=%" PRIu32 " cfo=%+.0fHz snr=%.1fdB\n",
			       (unsigned)arfcn, (unsigned)sch.ncc, (unsigned)sch.bcc, sch.fn,
			       (double)(sch.cfo_hz + cfo_hint), (double)sch.snr_db);
			break;
		} else if (sch.sync_found) {
			g->sch_sync++;
			gsm_record_fcch(g, arfcn, 1u, 0u, (fcch_cyc > 0ULL) ? 1u : 0u,
					sch.cfo_hz + cfo_hint, sch.rho_sch, sch.snr_db, &sch);
		}
		vTaskDelay(1);
	}
}

void sdr_run_nogsm(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "gsm_init_fail", sizeof(res->reason) - 1);
		return;
	}
	nogsm_ws_t *ws = (nogsm_ws_t *)alloc_prefer_psram(sizeof(*ws));
	nogsm_scan_out_t *so = (nogsm_scan_out_t *)alloc_prefer_psram(sizeof(*so));
	uint32_t *buf = (uint32_t *)alloc_prefer_psram(
		(size_t)(ESP_SDR_RX_SPAN_MAX + 2048U) * sizeof(uint32_t));
	float *db_acc = (float *)alloc_prefer_psram(SDR_GSM_MAX_CH * sizeof(float));
	float *best_rho = (float *)alloc_prefer_psram(SDR_GSM_MAX_CH * sizeof(float));
	float *best_hz = (float *)alloc_prefer_psram(SDR_GSM_MAX_CH * sizeof(float));
	uint16_t *db_cnt = (uint16_t *)alloc_prefer_psram(SDR_GSM_MAX_CH * sizeof(uint16_t));
	if (!ws || !so || !buf || !db_acc || !best_rho || !best_hz || !db_cnt) {
		free(db_cnt); free(best_hz); free(best_rho); free(db_acc);
		free(buf); free(so); free(ws);
		strncpy(res->reason, "gsm_oom", sizeof(res->reason) - 1);
		return;
	}
	memset(db_acc, 0, SDR_GSM_MAX_CH * sizeof(float));
	memset(best_rho, 0, SDR_GSM_MAX_CH * sizeof(float));
	memset(best_hz, 0, SDR_GSM_MAX_CH * sizeof(float));
	memset(db_cnt, 0, SDR_GSM_MAX_CH * sizeof(uint16_t));
	nogsm_init(ws);
	nogsm_run_result_t *g = &res->gsm;
	memset(g, 0, sizeof(*g));
	res->gsm_active = 1u;
	g->band_dcs = (band == 18u) ? 1u : 0u;
	g->n_ch = g->band_dcs ? (uint16_t)NOGSM_DCS_NCH : (uint16_t)NOGSM_PCS_NCH;
	const uint16_t base_a = gsm_arfcn_base(g->band_dcs);
	const uint8_t n_wins = g->band_dcs ? (uint8_t)NOGSM_DCS_WINS : (uint8_t)NOGSM_PCS_WINS;
	int gain = lock_optimal_rx_gain(g->band_dcs ? 1864u : 1967u, 42, NULL);
	if (gain < 44) gain = 44;
	if (gain > 62) gain = 62;
	(void)esp_sdr_rx_set_gain(gain);
	(void)esp_sdr_rx_set_lpf(42);
	g->gain = (int16_t)gain;

	gsm_fcch_cand_t cands[4];
	uint8_t n_cands = 0u;
	const int64_t now = esp_timer_get_time();
	const int64_t pA_end = (deadline_us > now) ? (now + ((deadline_us - now) * 60LL) / 100LL) : 0LL;
	uint64_t t_base = sdr_cycles64() + 720000ULL;
	for (uint32_t k = 0u; k < 240u && !time_expired(pA_end); k++) {
		const uint8_t win = (uint8_t)(k % n_wins);
		const uint32_t lo_khz = nogsm_win_lo_khz(g->band_dcs, win);
		const int trc = esp_sdr_set_freq_khz(lo_khz);
		if (trc != 0 && trc != -ERANGE) continue;
		uint64_t t_at = t_base + (uint64_t)k * 600000ULL;
		const uint64_t nc = sdr_cycles64();
		if (t_at < nc + 480000ULL) t_at = nc + 480000ULL;
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
					       t_at, 3000u, NULL, NULL, &sp) != 0 || sp.count < 8192u) {
			continue;
		}
		const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
		esp_sdr_rx_span_copy(&sp, 0u, n, buf);
		g->caps_16m++;
		nogsm_scan_75ch_16m(ws, buf, (int)n, g->band_dcs, win, so);
		for (uint8_t c = 0u; c < (uint8_t)NOGSM_WIN_CH; c++) {
			const uint16_t a = nogsm_win_arfcn(g->band_dcs, win, c);
			if (a < base_a) continue;
			const uint16_t idx = (uint16_t)(a - base_a);
			if (idx >= g->n_ch) continue;
			if (isfinite(so->ch_dbfs[c])) { db_acc[idx] += so->ch_dbfs[c]; db_cnt[idx]++; }
			if (so->ch_best_rho[c] > best_rho[idx]) {
				best_rho[idx] = so->ch_best_rho[c];
				best_hz[idx] = so->ch_best_hz[c];
			}
		}
		for (uint32_t h = 0u; h < so->n_hits; h++) {
			const nogsm_fcch_hit_t *ht = &so->hits[h];
			const uint16_t idx = (uint16_t)(ht->arfcn - base_a);
			if (idx < g->n_ch && g->ch_fcch[idx] < 255u) g->ch_fcch[idx]++;
			g->fcch_hits++;
			gsm_record_fcch(g, ht->arfcn, 0u, 0u, 1u, ht->cfo_hz, ht->fcch_rho, ht->snr_db, NULL);
			bool have = false;
			for (uint8_t q = 0u; q < n_cands; q++) {
				if (cands[q].arfcn == ht->arfcn) { have = true; break; }
			}
			if (!have) {
				if (n_cands < 4u) {
					cands[n_cands].arfcn = ht->arfcn;
					cands[n_cands].cfo_hz = ht->cfo_hz;
					cands[n_cands].rho = ht->fcch_rho;
					cands[n_cands].snr_db = ht->snr_db;
					cands[n_cands].t_fcch_cyc = sp.t0 + (uint64_t)ht->t_fcch_samp_16m * 15ULL;
					n_cands++;
				} else {
					uint8_t low = 0u;
					for (uint8_t q = 1u; q < 4u; q++) {
						if (cands[q].rho < cands[low].rho) low = q;
					}
					if (ht->fcch_rho > cands[low].rho) {
						cands[low].arfcn = ht->arfcn;
						cands[low].cfo_hz = ht->cfo_hz;
						cands[low].rho = ht->fcch_rho;
						cands[low].snr_db = ht->snr_db;
						cands[low].t_fcch_cyc = sp.t0 + (uint64_t)ht->t_fcch_samp_16m * 15ULL;
					}
				}
			}
		}
		vTaskDelay(1);
	}
	for (uint16_t i = 0u; i < g->n_ch; i++) {
		const float db = (db_cnt[i] > 0u) ? (db_acc[i] / (float)db_cnt[i]) : -96.0f;
		g->ch_db10[i] = (int16_t)lrintf(db * 10.0f);
	}
	gsm_rank_peaks(g, best_rho, best_hz);
	/* Phase B1: 52-frame locked SCH probes on FCCH hits */
	for (uint8_t q = 0u; q < n_cands && !time_expired(deadline_us); q++) {
		gsm_probe_target(ws, buf, g->band_dcs, cands[q].arfcn, cands[q].cfo_hz,
				 cands[q].t_fcch_cyc, res->xtal_ppb, deadline_us, g);
	}
	/* Phase B2: staggered targeted FCCH+SCH probes on top-4 narrowband peaks */
	for (uint8_t p = 0u; p < g->n_peaks && p < 4u && !time_expired(deadline_us); p++) {
		bool probed = false;
		for (uint8_t q = 0u; q < n_cands; q++) {
			if (cands[q].arfcn == g->peaks[p].arfcn) { probed = true; break; }
		}
		if (!probed) {
			gsm_probe_target(ws, buf, g->band_dcs, g->peaks[p].arfcn, 0.0f,
					 0ULL, res->xtal_ppb, deadline_us, g);
		}
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(db_cnt); free(best_hz); free(best_rho); free(db_acc);
	free(buf); free(so); free(ws);
	res->ok = (g->caps_16m > 0u) || res->ok;
	printf("[NOGSM] Done: band=%s g=%d c16=%u sc=%u fcch=%" PRIu32 " sync=%" PRIu32
	       " sch_ok=%" PRIu32 " cells=%u\n",
	       g->band_dcs ? "DCS1800" : "PCS1900", (int)g->gain,
	       (unsigned)g->caps_16m, (unsigned)g->sch_caps,
	       g->fcch_hits, g->sch_sync, g->sch_ok, (unsigned)g->n_cells);
}

/* ---- NoNBIoT: Simultaneous 60-ch (14.4 MHz) 16 MS/s NB-IoT NPSS+NSSS+NPBCH ---- */

static uint8_t nbiot_load_windows(uint16_t band, uint32_t wins[SDR_NBIOT_MAX_WINS])
{
	if (band == 2u) {
		wins[0] = 1937500u; wins[1] = 1957500u; wins[2] = 1975000u; wins[3] = 1984500u;
		return 4u;
	}
	if (band == 66u) {
		wins[0] = 2117500u; wins[1] = 2132500u; wins[2] = 2147500u;
		wins[3] = 2162500u; wins[4] = 2175000u;
		return 5u;
	}
	if (band == 3u) {
		wins[0] = 1850000u; wins[1] = 1864000u; wins[2] = 1874000u;
		return 3u;
	}
	if (band == 7u) {
		wins[0] = 2605000u; wins[1] = 2627500u; wins[2] = 2642500u;
		return 3u;
	}
	wins[0] = 1937500u; wins[1] = 1957500u; wins[2] = 1975000u;
	wins[3] = 2132500u; wins[4] = 2162500u;
	return 5u;
}

static void nbiot_record_cand(nonbiot_run_result_t *nb, uint32_t f_khz,
			      const nonbiot_npss_hit_t *ht)
{
	for (uint8_t i = 0u; i < nb->n_cands; i++) {
		const uint32_t df = (f_khz > nb->cands[i].f_khz)
			? (f_khz - nb->cands[i].f_khz) : (nb->cands[i].f_khz - f_khz);
		if (df <= 150000u) {
			if (ht->rho_zc > nb->cands[i].rho_zc) {
				nb->cands[i].f_khz = f_khz; nb->cands[i].rho_auto = ht->rho_auto;
				nb->cands[i].rho_zc = ht->rho_zc; nb->cands[i].snr_db = ht->snr_db;
				nb->cands[i].cfo_hz = ht->cfo_hz;
			}
			return;
		}
	}
	int slot = (int)nb->n_cands;
	if (slot >= (int)SDR_NBIOT_MAX_CANDS) {
		slot = 0;
		for (int i = 1; i < (int)SDR_NBIOT_MAX_CANDS; i++) {
			if (nb->cands[i].rho_zc < nb->cands[slot].rho_zc) slot = i;
		}
		if (ht->rho_zc <= nb->cands[slot].rho_zc) return;
	} else {
		nb->n_cands++;
	}
	nb->cands[slot].f_khz = f_khz; nb->cands[slot].rho_auto = ht->rho_auto;
	nb->cands[slot].rho_zc = ht->rho_zc; nb->cands[slot].snr_db = ht->snr_db;
	nb->cands[slot].cfo_hz = ht->cfo_hz;
}

static void nbiot_wait_until_near(uint64_t t_at)
{
	for (uint32_t i = 0u; i < 60u; i++) {
		const uint64_t nc = sdr_cycles64();
		if (t_at <= nc + 360000ULL) break; /* <= 1.50 ms left */
		esp_rom_delay_us(250u);
	}
}

static void nbiot_probe_target(nonbiot_ws_t *ws, nonbiot_npbch_acc_t *acc, uint32_t *buf,
			       float (*dec_iq)[2], uint32_t f_khz, int32_t xtal_ppb,
			       int64_t deadline_us, nonbiot_run_result_t *nb)
{
	if (nb->n_cells >= SDR_NBIOT_MAX_CELLS || f_khz < 1843000u) return;
	const uint32_t lo_khz = f_khz - 500u;
	const int trc = esp_sdr_set_freq_khz(lo_khz);
	if (trc != 0 && trc != -ERANGE) return;
	const float lo_off = -(float)esp_sdr_get_lo_residual_hz();
	const float mix_hz = 500000.0f + lo_off;
	const uint64_t p_frame = nonbiot_frame_cycles(xtal_ppb);
	bool locked = false;
	uint64_t t_sf5 = 0ULL;
	float cfo_hz = 0.0f;
	nonbiot_npss_lock_t lk = { 0 };
	uint64_t t_base = sdr_cycles64() + 600000ULL;
	for (uint32_t ph = 0u; ph < 6u && !time_expired(deadline_us); ph++) {
		uint64_t t_at = t_base + (uint64_t)ph * 400000ULL; /* 1.667 ms step, frame-modulo */
		const uint64_t nc = sdr_cycles64();
		if (t_at < nc + 480000ULL) {
			const uint64_t skip = (nc + 480000ULL - t_at + p_frame - 1ULL) / p_frame;
			t_at += skip * p_frame;
		}
		nbiot_wait_until_near(t_at);
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
					       t_at, 3000u, NULL, NULL, &sp) != 0 || sp.count < 16000u) {
			continue;
		}
		const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
		esp_sdr_rx_span_copy(&sp, 0u, n, buf);
		nb->nb_caps++;
		const int nd = nonbiot_decimate_16m_to_1m92(ws, buf, (int)n, mix_hz, dec_iq, 5600);
		const bool lk_ok = nonbiot_npss_lock_1m92(ws, dec_iq, nd, &lk);
		if (lk.rho_auto > nb->nb_max_ra) nb->nb_max_ra = lk.rho_auto;
		if (lk.rho_mf > nb->nb_max_mf) nb->nb_max_mf = lk.rho_mf;
		if (lk_ok) {
			locked = true;
			cfo_hz = lk.cfo_hz;
			t_sf5 = sp.t0 + (uint64_t)llround((double)lk.sf5_start * 125.0);
			nb->npss_hits++;
			break;
		}
		vTaskDelay(1);
	}
	if (!locked) return;
	nonbiot_cell_t *cell = &nb->cells[nb->n_cells++];
	memset(cell, 0, sizeof(*cell));
	cell->f_khz = f_khz; cell->npss_locked = 1u;
	cell->cfo_hz = cfo_hz; cell->snr_db = lk.snr_db;
	uint8_t nf_mod8_0 = 0u;
	bool nsss_ok = false;
	uint64_t first_sf0_cyc = 0ULL;
	for (uint32_t k = 0u; k < 8u && !time_expired(deadline_us); k++) {
		const uint32_t step_f = nsss_ok ? (2u * k) : k;
		const uint64_t t_sf9 = t_sf5 + 960000ULL + (uint64_t)step_f * p_frame;
		const uint64_t nc = sdr_cycles64();
		uint64_t t_target = t_sf9;
		while (t_target < nc + 720000ULL) t_target += (nsss_ok ? (2ULL * p_frame) : p_frame);
		const uint64_t t_at = t_target - 84000ULL; /* 350 us pre-margin */
		const int64_t wms = (int64_t)((t_at > nc + 720000ULL) ? ((t_at - nc - 480000ULL) / 240000ULL) : 0ULL);
		if (wms > 0 && wms < 500) vTaskDelay(pdMS_TO_TICKS((uint32_t)wms));
		nbiot_wait_until_near(t_at);
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
					       t_at, 4000u, NULL, NULL, &sp) != 0 || sp.count < 40000u) {
			continue;
		}
		const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
		esp_sdr_rx_span_copy(&sp, 0u, n, buf);
		nb->nb_caps++;
		const int nd = nonbiot_decimate_16m_to_1m92(ws, buf, (int)n, mix_hz, dec_iq, 5600);
		const int32_t sf9_s = (int32_t)llround(((double)t_target - (double)sp.t0) / 125.0);
		if (!nsss_ok) {
			nonbiot_nsss_out_t ns;
			if (nonbiot_decode_nsss_1m92(ws, dec_iq, nd, sf9_s, cfo_hz, &ns)) {
				nsss_ok = true;
				nb->nsss_hits++;
				cell->nsss_found = 1u; cell->ncell_id = ns.ncell_id;
				cell->rho_nsss = ns.rho_nsss; cell->snr_db = ns.snr_db;
				nf_mod8_0 = (uint8_t)((2u * (uint32_t)ns.nf_div2_mod4 + 1u) & 7u);
				cell->nf_mod8 = nf_mod8_0;
				first_sf0_cyc = t_target + 240000ULL;
				nonbiot_npbch_acc_reset(acc, ns.ncell_id);
				acc->nf_mod8_first = nf_mod8_0;
			}
		}
		if (nsss_ok) {
			const uint64_t df = ((t_target + 240000ULL) - first_sf0_cyc + p_frame / 2ULL) / p_frame;
			const uint32_t nf_abs = (uint32_t)nf_mod8_0 + (uint32_t)df;
			(void)nonbiot_npbch_accum_sf0(ws, dec_iq, nd, sf9_s + 1920,
						      (uint8_t)((nf_abs >> 3) & 7u),
						      (uint8_t)(nf_abs & 7u), cfo_hz, acc);
			nonbiot_mib_t mib;
			if (nonbiot_npbch_try_decode(ws, acc, &mib)) {
				nb->mib_ok++;
				cell->mib_ok = 1u; cell->ports = mib.ports; cell->rel14 = mib.rel14;
				cell->sfn = mib.sfn; cell->hyper_sfn = mib.hyper_sfn_lsb;
				cell->sched_sib1 = mib.sched_sib1; cell->sys_info_tag = mib.sys_info_tag;
				cell->ab_enabled = mib.ab_enabled; cell->op_mode = mib.op_mode;
				cell->op_param = mib.op_param;
				printf("[NONBIOT] MIB OK f=%u PCI=%u SFN=%u p=%u r14=%u op=%s\n",
				       (unsigned)f_khz, (unsigned)cell->ncell_id, (unsigned)cell->sfn,
				       (unsigned)cell->ports, (unsigned)cell->rel14,
				       nonbiot_opmode_name(cell->op_mode));
				break;
			}
		}
		vTaskDelay(1);
	}
}

void sdr_run_nonbiot(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "nbiot_init_fail", sizeof(res->reason) - 1);
		return;
	}
	nonbiot_ws_t *ws = (nonbiot_ws_t *)alloc_prefer_psram(sizeof(*ws));
	nonbiot_npbch_acc_t *acc = (nonbiot_npbch_acc_t *)alloc_prefer_psram(sizeof(*acc));
	nonbiot_scan_out_t *so = (nonbiot_scan_out_t *)alloc_prefer_psram(sizeof(*so));
	uint32_t *buf = (uint32_t *)alloc_prefer_psram(
		(size_t)(ESP_SDR_RX_SPAN_MAX + 2048U) * sizeof(uint32_t));
	float (*dec_iq)[2] = (float (*)[2])alloc_prefer_psram(5600U * 2U * sizeof(float));
	float *db_acc = (float *)alloc_prefer_psram(SDR_NBIOT_MAX_BINS * sizeof(float));
	uint16_t *db_cnt = (uint16_t *)alloc_prefer_psram(SDR_NBIOT_MAX_BINS * sizeof(uint16_t));
	if (!ws || !acc || !so || !buf || !dec_iq || !db_acc || !db_cnt) {
		free(db_cnt); free(db_acc); free(dec_iq); free(buf); free(so); free(acc); free(ws);
		strncpy(res->reason, "nbiot_oom", sizeof(res->reason) - 1);
		return;
	}
	memset(db_acc, 0, SDR_NBIOT_MAX_BINS * sizeof(float));
	memset(db_cnt, 0, SDR_NBIOT_MAX_BINS * sizeof(uint16_t));
	nonbiot_init(ws);
	nonbiot_run_result_t *nb = &res->nbiot;
	memset(nb, 0, sizeof(*nb));
	res->nbiot_active = 1u;
	nb->band_id = band;
	nb->n_wins = nbiot_load_windows(band, nb->win_lo_khz);
	nb->n_bins = (uint16_t)((uint16_t)nb->n_wins * NONBIOT_NUM_CH);
	int gain = lock_optimal_rx_gain(nb->win_lo_khz[0] / 1000u, 42, NULL);
	if (gain < 44) gain = 44;
	if (gain > 62) gain = 62;
	(void)esp_sdr_rx_set_gain(gain);
	(void)esp_sdr_rx_set_lpf(42);
	nb->gain = (int16_t)gain;

	const int64_t now = esp_timer_get_time();
	const int64_t pA_end = (deadline_us > now) ? (now + ((deadline_us - now) * 55LL) / 100LL) : 0LL;
	const uint64_t p_frame = nonbiot_frame_cycles(res->xtal_ppb);
	for (uint8_t w = 0u; w < nb->n_wins && !time_expired(pA_end); w++) {
		const uint32_t lo_khz = nb->win_lo_khz[w];
		const int trc = esp_sdr_set_freq_khz(lo_khz);
		if (trc != 0 && trc != -ERANGE) continue;
		const int32_t lo_res_khz = (int32_t)lrintf(-(float)esp_sdr_get_lo_residual_hz() * 0.001f);
		const uint64_t t_w0 = sdr_cycles64() + 720000ULL;
		for (uint32_t ph = 0u; ph < 6u && !time_expired(pA_end); ph++) {
			uint64_t t_at = t_w0 + (uint64_t)ph * 400000ULL; /* 1.667 ms step, frame-modulo */
			const uint64_t nc = sdr_cycles64();
			if (t_at < nc + 480000ULL) {
				const uint64_t skip = (nc + 480000ULL - t_at + p_frame - 1ULL) / p_frame;
				t_at += skip * p_frame;
			}
			nbiot_wait_until_near(t_at);
			struct esp_sdr_rx_span sp = { 0 };
			if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
						       t_at, 3000u, NULL, NULL, &sp) != 0 || sp.count < 16000u) {
				continue;
			}
			const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
			esp_sdr_rx_span_copy(&sp, 0u, n, buf);
			nb->caps_16m++;
			if (nonbiot_scan_60ch_16m(ws, buf, (int)n, so) == 0) {
				if (so->max_rho_a > nb->max_rho_a) nb->max_rho_a = so->max_rho_a;
				if (so->max_rho_z > nb->max_rho_z) nb->max_rho_z = so->max_rho_z;
				const uint16_t off_b = (uint16_t)((uint16_t)w * NONBIOT_NUM_CH);
				for (uint16_t c = 0u; c < NONBIOT_NUM_CH; c++) {
					if (off_b + c < SDR_NBIOT_MAX_BINS && isfinite(so->ch_dbfs[c])) {
						db_acc[off_b + c] += so->ch_dbfs[c];
						db_cnt[off_b + c]++;
					}
				}
				for (uint8_t h = 0u; h < so->n_hits; h++) {
					nb->npss_hits++;
					const int32_t f_khz = (int32_t)lo_khz + lo_res_khz + (so->hits[h].offset_hz / 1000);
					if (f_khz > 1842000) nbiot_record_cand(nb, (uint32_t)f_khz, &so->hits[h]);
				}
			}
			vTaskDelay(1);
		}
	}
	for (uint16_t i = 0u; i < nb->n_bins && i < SDR_NBIOT_MAX_BINS; i++) {
		const float db = (db_cnt[i] > 0u) ? (db_acc[i] / (float)db_cnt[i]) : -96.0f;
		nb->ch_db10[i] = (int16_t)lrintf(db * 10.0f);
	}
	/* Phase B: narrowband NPSS->NSSS->NRS->NPBCH on Phase-A hits + guard-band fallback */
	uint32_t probes[8];
	uint8_t n_probes = 0u;
	for (uint8_t i = 0u; i < nb->n_cands && n_probes < 4u; i++) {
		probes[n_probes++] = nb->cands[i].f_khz;
	}
	if (nb->n_cands < 2u && (band == 2u || band == 66u || band == 0u)) {
		static const uint32_t b2_gb[4] = { 1930653u, 1944348u, 1970403u, 1979598u };
		static const uint32_t b66_gb[6] = { 2110903u, 2119598u, 2120403u, 2129098u, 2160153u, 2164848u };
		const uint32_t *fb = (band == 66u) ? b66_gb : b2_gb;
		const int n_fb = (band == 66u) ? 6 : 4;
		for (int i = 0; i < n_fb && n_probes < 8u; i++) probes[n_probes++] = fb[i];
	}
	for (uint8_t i = 0u; i < n_probes && !time_expired(deadline_us); i++) {
		nbiot_probe_target(ws, acc, buf, dec_iq, probes[i], res->xtal_ppb, deadline_us, nb);
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(db_cnt); free(db_acc); free(dec_iq); free(buf); free(so); free(acc); free(ws);
	res->ok = (nb->caps_16m > 0u) || res->ok;
	printf("[NONBIOT] Done: b=%u g=%d c16=%u nb=%u npss=%" PRIu32 " nsss=%" PRIu32
	       " mib=%" PRIu32 " ra=%.2f rz=%.2f nra=%.2f nmf=%.2f cands=%u cells=%u\n",
	       (unsigned)nb->band_id, (int)nb->gain, (unsigned)nb->caps_16m, (unsigned)nb->nb_caps,
	       nb->npss_hits, nb->nsss_hits, nb->mib_ok,
	       (double)nb->max_rho_a, (double)nb->max_rho_z,
	       (double)nb->nb_max_ra, (double)nb->nb_max_mf,
	       (unsigned)nb->n_cands, (unsigned)nb->n_cells);
}

/* ---- NoWiFi6: Bare ESP32-S3 40/80 MS/s IEEE 802.11ax (Wi-Fi 6) / 11n / 11g ---- */

static int wifi6_ch_idx(uint8_t ch)
{
	if (ch == 1u) return 0;
	if (ch == 6u) return 1;
	return 2;
}

static uint8_t wifi6_fmt_prio(uint8_t fmt)
{
	if (fmt >= NOWIFI6_FMT_HE_SU) return 3u;
	if (fmt == NOWIFI6_FMT_HT) return 2u;
	return 1u;
}

static void wifi6_record_scan(nowifi6_run_result_t *w, const nowifi6_scan_out_t *so)
{
	const int ci = wifi6_ch_idx(so->ch);
	w->stf_hits += so->stf_hits;
	w->lsig_ok += so->lsig_ok;
	w->legacy_ok += so->legacy_ok;
	w->ht_ok += so->ht_ok;
	w->he_ok += so->he_ok;
	w->ch_cnt[ci] = (uint16_t)(w->ch_cnt[ci] + so->n_frames);
	w->ch_he[ci] = (uint16_t)(w->ch_he[ci] + so->he_ok);
	for (uint8_t i = 0u; i < so->n_frames; i++) {
		const nowifi6_frame_t *f = &so->frames[i];
		if (f->fmt == NOWIFI6_FMT_HE_SU) w->he_su++;
		else if (f->fmt == NOWIFI6_FMT_HE_ERSU) w->he_ersu++;
		else if (f->fmt == NOWIFI6_FMT_HE_MU) w->he_mu++;
		else if (f->fmt == NOWIFI6_FMT_HE_TB) w->he_tb++;
		if (f->he_ltf_ok) w->he_ltf_ok++;
		if (f->fmt >= NOWIFI6_FMT_HE_SU) {
			if (f->bss_color < 64u) w->bss_color_cnt[f->bss_color]++;
			if (f->rate_or_mcs < 12u) w->mcs_hist[f->rate_or_mcs]++;
		}
		if (w->n_frames < SDR_WIFI6_MAX_FRAMES) {
			w->frames[w->n_frames++] = *f;
		} else {
			/* Prioritize HE > HT > Legacy */
			const uint8_t np = wifi6_fmt_prio(f->fmt);
			for (uint8_t j = 0u; j < SDR_WIFI6_MAX_FRAMES; j++) {
				if (wifi6_fmt_prio(w->frames[j].fmt) < np) {
					w->frames[j] = *f;
					break;
				}
			}
		}
	}
}

void sdr_run_nowifi6(uint16_t ch, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "wifi6_init_fail", sizeof(res->reason) - 1);
		return;
	}
	nowifi6_ws_t *ws = (nowifi6_ws_t *)alloc_prefer_psram(sizeof(*ws));
	uint32_t *wbuf = (uint32_t *)alloc_prefer_psram(
		(size_t)(ESP_SDR_RX_SPAN_MAX + 2048U) * sizeof(uint32_t));
	if (!ws || !wbuf) {
		free(wbuf); free(ws);
		strncpy(res->reason, "wifi6_oom", sizeof(res->reason) - 1);
		return;
	}
	nowifi6_init(ws);
	nowifi6_run_result_t *w = &res->wifi6;
	memset(w, 0, sizeof(*w));
	res->wifi6_active = 1u;
	w->req_ch = (uint8_t)((ch == 1u || ch == 6u || ch == 11u) ? ch : 0u);
	int gain = lock_optimal_rx_gain(2437u, 12, NULL);
	if (gain < 44) gain = 44;
	if (gain > 56) gain = 56;
	(void)esp_sdr_rx_set_gain(gain);
	w->gain = (int16_t)gain;

	const int64_t now = esp_timer_get_time();
	const int64_t stop = (deadline_us > now + 1000000LL) ? (deadline_us - 1000000LL) : (now + 30000000LL);
	const int64_t pA_end = now + ((stop - now) * 35LL) / 100LL;
	float tri_acc[3] = { 0.0f, 0.0f, 0.0f };
	uint16_t tri_n = 0u;

	/* Phase A: Simultaneous tri-channel 80 MS/s @ 2437 MHz (Ch 1 + 6 + 11) */
	(void)esp_sdr_rx_set_lpf(0);
	(void)esp_sdr_set_freq(2437u);
	const float lo80 = -(float)esp_sdr_get_lo_residual_hz();
	vTaskDelay(pdMS_TO_TICKS(2));
	for (uint32_t k = 0u; k < 2000u && esp_timer_get_time() < pA_end; k++) {
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_80MSPS, ESP_SDR_RX_SPAN_MAX,
					       0u, 0u, NULL, NULL, &sp) == 0 && sp.count >= 2048u) {
			const uint32_t cn = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
			esp_sdr_rx_span_copy(&sp, 0u, cn, wbuf);
			w->c80++; w->span80_ok++;
			nowifi6_scan_out_t o3[3];
			if (nowifi6_scan_80m_trich(ws, wbuf, (int)cn, lo80, o3) == 0) {
				for (int c = 0; c < 3; c++) {
					if (isfinite(o3[c].ch_dbfs)) tri_acc[c] += o3[c].ch_dbfs;
					wifi6_record_scan(w, &o3[c]);
				}
				tri_n++;
			}
		}
		if ((k & 3u) == 3u) vTaskDelay(1);
	}
	for (int c = 0; c < 3; c++) {
		const float db = (tri_n > 0u) ? (tri_acc[c] / (float)tri_n) : -96.0f;
		w->tri_db10[c] = (int16_t)lrintf(db * 10.0f);
	}

	/* Phase B: 40 MS/s dwell across Ch 1/6/11 (or pinned channel) */
	static const uint8_t ch_tab[3] = { 1u, 6u, 11u };
	static const uint16_t mhz_tab[3] = { 2412u, 2437u, 2462u };
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	for (uint32_t k = 0u; k < 8000u && esp_timer_get_time() < stop; k++) {
		const uint8_t ci = (w->req_ch == 0u) ? (uint8_t)((k / 16u) % 3u)
						     : (uint8_t)wifi6_ch_idx(w->req_ch);
		if ((k & 15u) == 0u) {
			(void)esp_sdr_set_freq(mhz_tab[ci]);
			vTaskDelay(pdMS_TO_TICKS(1));
		}
		const float lo40 = -(float)esp_sdr_get_lo_residual_hz();
		struct esp_sdr_rx_span sp = { 0 };
		if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_40MSPS, ESP_SDR_RX_SPAN_MAX,
					       0u, 0u, NULL, NULL, &sp) == 0 && sp.count >= 1024u) {
			const uint32_t cn = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
			esp_sdr_rx_span_copy(&sp, 0u, cn, wbuf);
			w->c40++;
			nowifi6_scan_out_t out;
			if (nowifi6_scan_40m(ws, wbuf, (int)cn, ch_tab[ci], mhz_tab[ci], lo40, &out) == 0) {
				wifi6_record_scan(w, &out);
			}
		}
		if ((k & 7u) == 7u) vTaskDelay(1);
	}
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(wbuf); free(ws);
	res->ok = (w->c80 > 0u || w->c40 > 0u) || res->ok;
	printf("[NOWIFI6] Done: ch=%u g=%d c80=%u c40=%u stf=%" PRIu32 " lsig=%" PRIu32
	       " 11g=%" PRIu32 " 11n=%" PRIu32 " HE=%" PRIu32 "(su=%" PRIu32 " er=%" PRIu32
	       " mu=%" PRIu32 " tb=%" PRIu32 ") ltf=%" PRIu32 " nf=%u\n",
	       (unsigned)w->req_ch, (int)w->gain, (unsigned)w->c80, (unsigned)w->c40,
	       w->stf_hits, w->lsig_ok, w->legacy_ok, w->ht_ok, w->he_ok,
	       w->he_su, w->he_ersu, w->he_mu, w->he_tb, w->he_ltf_ok, (unsigned)w->n_frames);
}

/* ---- NoUMTS: 16 MS/s 3G UMTS/WCDMA (3.84 Mcps) Cell Search + BCH ---- */

static void umts_fft256(float re[256], float im[256])
{
	for (uint32_t i = 1u, j = 0u; i < 256u; i++) {
		uint32_t bit = 128u;
		for (; j & bit; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) {
			float t = re[i]; re[i] = re[j]; re[j] = t;
			t = im[i]; im[i] = im[j]; im[j] = t;
		}
	}
	for (uint32_t len = 2u; len <= 256u; len <<= 1) {
		const float ang = -2.0f * (float)M_PI / (float)len;
		const float wlr = cosf(ang), wli = sinf(ang);
		for (uint32_t i = 0u; i < 256u; i += len) {
			float wr = 1.0f, wi = 0.0f;
			for (uint32_t j = 0u; j < (len >> 1); j++) {
				const float ur = re[i + j], ui = im[i + j];
				const float vr = re[i + j + (len >> 1)] * wr - im[i + j + (len >> 1)] * wi;
				const float vi = re[i + j + (len >> 1)] * wi + im[i + j + (len >> 1)] * wr;
				re[i + j] = ur + vr; im[i + j] = ui + vi;
				re[i + j + (len >> 1)] = ur - vr; im[i + j + (len >> 1)] = ui - vi;
				const float nr = wr * wlr - wi * wli;
				wi = wr * wli + wi * wlr; wr = nr;
			}
		}
	}
}

static void umts_psd_window(const uint32_t *wbuf, uint32_t n_words, uint32_t center_khz,
			    noumts_run_result_t *u)
{
	if (n_words < 1024u) return;
	float pacc[256];
	memset(pacc, 0, sizeof(pacc));
	float mi = 0.0f, mq = 0.0f;
	for (uint32_t k = 0u; k < 1024u; k++) {
		mi += (float)((int32_t)(wbuf[k] << 12) >> 22);
		mq += (float)((int32_t)(wbuf[k] << 22) >> 22);
	}
	mi *= (1.0f / 1024.0f); mq *= (1.0f / 1024.0f);
	float re[256], im[256];
	for (uint32_t seg = 0u; seg < 4u; seg++) {
		for (uint32_t k = 0u; k < 256u; k++) {
			const uint32_t w = wbuf[seg * 256u + k];
			const float hw = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)k / 255.0f);
			re[k] = hw * ((float)((int32_t)(w << 12) >> 22) - mi);
			im[k] = hw * ((float)((int32_t)(w << 22) >> 22) - mq);
		}
		umts_fft256(re, im);
		for (uint32_t k = 0u; k < 256u; k++) pacc[k] += re[k] * re[k] + im[k] * im[k];
	}
	const float norm = 1.0f / (4.0f * 128.0f * 128.0f * 512.0f * 512.0f);
	for (uint32_t b = 0u; b < u->n_bins && b < SDR_UMTS_MAX_BINS; b++) {
		const int32_t off_khz = (int32_t)(u->f0_khz + b * u->step_khz) - (int32_t)center_khz;
		if (off_khz < -6000 || off_khz > 6000) continue;
		if (off_khz > -500 && off_khz < 500) continue; /* skip LO DC notch */
		const int32_t k_s = (int32_t)lrintf((float)off_khz / 62.5f);
		const uint32_t ki = (uint32_t)((k_s + 256) & 255);
		const float db = 10.0f * log10f(pacc[ki] * norm + 1e-12f);
		const int16_t d10 = (int16_t)lrintf(db * 10.0f);
		if (u->ch_db10[b] == -960 || d10 > u->ch_db10[b]) u->ch_db10[b] = d10;
	}
}

static bool umts_record_cell(noumts_run_result_t *u, const noumts_cell_t *c)
{
	for (uint8_t i = 0u; i < u->n_cells; i++) {
		if (u->cells[i].psc == c->psc &&
		    abs((int)u->cells[i].rf_khz - (int)c->rf_khz) <= 600) {
			if (c->cpich_snr_db > u->cells[i].cpich_snr_db) u->cells[i] = *c;
			return false;
		}
	}
	if (u->n_cells < SDR_UMTS_MAX_CELLS) {
		u->cells[u->n_cells++] = *c;
		return true;
	}
	return false;
}

static int umts_cap_16m(uint32_t center_khz, uint32_t *wbuf, uint32_t want)
{
	if (esp_sdr_set_freq_khz(center_khz) != 0) return -1;
	vTaskDelay(pdMS_TO_TICKS(1));
	struct esp_sdr_rx_span sp = { 0 };
	if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, want, 0u, 0u, NULL, NULL, &sp) != 0 ||
	    sp.count < 16384u) {
		return -2;
	}
	const uint32_t cn = (sp.count < want) ? sp.count : want;
	esp_sdr_rx_span_copy(&sp, 0u, cn, wbuf);
	return (int)cn;
}

static inline int8_t umts_clamp_i8(int v)
{
	if (v > 127) return 127;
	if (v < -127) return -127;
	return (int8_t)v;
}

IRAM_ATTR __attribute__((optimize("O3")))
static int umts_copy_span_2to1_i8(const struct esp_sdr_rx_span *sp, int8_t *dst, int max_pairs)
{
	int out = 0, have_odd = 0, pi = 0, pq = 0;
	uint32_t blk[64];
	int bi = 0;
	for (unsigned int s = 0u; s < sp->segs && out < max_pairs; s++) {
		const uint32_t *w = sp->seg[s].words;
		const uint32_t n = sp->seg[s].count;
		uint32_t j = 0u;
		if (have_odd && j < n && out < max_pairs) {
			const uint32_t word = w[j++];
			const int ai = (pi + (int)((int32_t)(word << 12) >> 22)) >> 1;
			const int aq = (pq + (int)((int32_t)(word << 22) >> 22)) >> 1;
			dst[2 * out] = umts_clamp_i8(ai);
			dst[2 * out + 1] = umts_clamp_i8(aq);
			out++; have_odd = 0;
		}
		int flushed_out = out;
		while (j + 4u <= n && out + 2 <= max_pairs) {
			const uint32_t w0 = w[j], w1 = w[j + 1u], w2 = w[j + 2u], w3 = w[j + 3u];
			j += 4u;
			const int8_t i0 = umts_clamp_i8((((int32_t)(w0 << 12) >> 22) + ((int32_t)(w1 << 12) >> 22)) >> 1);
			const int8_t q0 = umts_clamp_i8((((int32_t)(w0 << 22) >> 22) + ((int32_t)(w1 << 22) >> 22)) >> 1);
			const int8_t i1 = umts_clamp_i8((((int32_t)(w2 << 12) >> 22) + ((int32_t)(w3 << 12) >> 22)) >> 1);
			const int8_t q1 = umts_clamp_i8((((int32_t)(w2 << 22) >> 22) + ((int32_t)(w3 << 22) >> 22)) >> 1);
			blk[bi++] = (uint32_t)(uint8_t)i0 | ((uint32_t)(uint8_t)q0 << 8) |
				    ((uint32_t)(uint8_t)i1 << 16) | ((uint32_t)(uint8_t)q1 << 24);
			out += 2;
			if (bi == 64) {
				memcpy(dst + 2 * flushed_out, blk, 256u);
				bi = 0;
				flushed_out = out;
			}
		}
		if (bi > 0) {
			memcpy(dst + 2 * flushed_out, blk, (size_t)bi * 4u);
			bi = 0;
		}
		for (; j < n && out < max_pairs; j++) {
			const uint32_t word = w[j];
			const int ii = (int)((int32_t)(word << 12) >> 22);
			const int qq = (int)((int32_t)(word << 22) >> 22);
			if (!have_odd) {
				pi = ii; pq = qq; have_odd = 1;
			} else {
				dst[2 * out] = umts_clamp_i8((pi + ii) >> 1);
				dst[2 * out + 1] = umts_clamp_i8((pq + qq) >> 1);
				out++; have_odd = 0;
			}
		}
	}
	return out;
}

static void umts_decode_burst_set(noumts_ws_t *ws, const int8_t *b8,
				  const uint64_t t0[10], const int blen[10],
				  int nb, float lo_res, float avg_dt_ms,
				  float avg_cap_ms, float avg_cpy_ms,
				  noumts_cell_t *c, noumts_run_result_t *u)
{
	int anc = -1, anc_ppos = 0, anc_slot = 0;
	float anc_cfo = c->cfo_hz;
	uint8_t anc_sttd = c->sttd;
	for (int b = 0; b < nb; b++) {
		if (blen[b] < 16384) continue;
		noumts_scan_out_t so;
		const int rc = noumts_scan_8m_i8(ws, b8 + (size_t)b * 46080U, blen[b],
						 c->rf_khz, c->uarfcn, lo_res, c->cfo_hz, &so);
		if (rc == 1 && so.n_cells > 0u && so.cells[0].psc == c->psc) {
			anc = b;
			anc_ppos = (int)so.cells[0].slot_chip * 2;
			anc_slot = (int)so.cells[0].slot_idx;
			anc_cfo = so.cells[0].cfo_hz;
			anc_sttd = so.cells[0].sttd;
			break;
		}
	}
	if (anc < 0) {
		printf("[NOUMTS] BCH sweep: psc=%u no anchor in %d bursts (dt=%.2fms)\n",
		       (unsigned)c->psc, nb, (double)avg_dt_ms);
		return;
	}
	int32_t b_frame[10] = { 0 };
	uint8_t b_slot[10] = { 0 };
	int b_ppos[10] = { 0 };
	uint8_t b_ok[10] = { 0 };
	int32_t min_f = 100000, max_f = -100000;
	const double cpu_mhz = (double)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
	for (int b = 0; b < nb; b++) {
		if (blen[b] < 16384) continue;
		const double dt_us = (double)(int64_t)(t0[b] - t0[anc]) / cpu_mhz;
		const double pred_abs_sl = (double)anc_slot + (dt_us * 3.84) / 2560.0;
		const int pred_sl_i = (int)floor(pred_abs_sl);
		const int32_t f_cur = (pred_sl_i >= 0) ? (pred_sl_i / 15) : ((pred_sl_i - 14) / 15);
		const uint8_t sl_mod = (uint8_t)(pred_sl_i - f_cur * 15);
		const int pred_ppos = anc_ppos - (int)lrint((pred_abs_sl - (double)pred_sl_i) * 5120.0);
		int best_ppos = pred_ppos;
		float snr = -99.0f;
		const int ns = noumts_track_slot_8m_i8(ws, b8 + (size_t)b * 46080U, blen[b],
						       lo_res, anc_cfo, c->psc, sl_mod,
						       pred_ppos, &best_ppos, NULL, &snr);
		if (ns > 512 && snr >= 3.0f) {
			b_frame[b] = f_cur; b_slot[b] = sl_mod; b_ppos[b] = best_ppos; b_ok[b] = 1u;
			if (f_cur < min_f) min_f = f_cur;
			if (f_cur > max_f) max_f = f_cur;
		}
	}
	int max_bits = 0, locked_cnt = 0;
	for (int b = 0; b < nb; b++) locked_cnt += b_ok[b];
	for (int32_t f0 = min_f; f0 < max_f && !c->bch_ok; f0++) {
		for (int st_i = 0; st_i < 2 && !c->bch_ok; st_i++) {
			const uint8_t st_try = (st_i == 0) ? anc_sttd : (uint8_t)(anc_sttd ^ 1u);
			uint8_t bv[NOUMTS_SLOTS_TTI][18];
			memset(ws->slot_llrs, 0, sizeof(ws->slot_llrs));
			memset(ws->slot_valid, 0, sizeof(ws->slot_valid));
			memset(bv, 0, sizeof(bv));
			for (int b = 0; b < nb; b++) {
				if (!b_ok[b] || b_frame[b] < f0 - 1 || b_frame[b] > f0 + 1) continue;
				const int ns = noumts_track_slot_8m_i8(ws, b8 + (size_t)b * 46080U, blen[b],
								       lo_res, anc_cfo, c->psc, b_slot[b],
								       b_ppos[b], &b_ppos[b], NULL, NULL);
				if (ns > 512) {
					(void)noumts_accum_pccpch_iq768(ws, ns, b_ppos[b], b_slot[b],
									b_frame[b], c->psc, anc_cfo,
									st_try, f0, ws->slot_llrs, bv);
				}
			}
			int bits_rx = 0;
			for (uint32_t s = 0u; s < NOUMTS_SLOTS_TTI; s++) {
				int sc = 0;
				for (uint32_t k = 0u; k < 18u; k++) sc += bv[s][k];
				if (sc >= 2) ws->slot_valid[s] = 1u;
				bits_rx += sc;
			}
			if (bits_rx > max_bits) max_bits = bits_rx;
			uint16_t sfn = 0u; uint8_t pt = 0u;
			if (bits_rx >= 270 && noumts_decode_bch_tti(ws, ws->slot_llrs, ws->slot_valid, &sfn, &pt)) {
				c->bch_ok = 1u; c->sfn = sfn; c->sttd = st_try;
				c->bch_slots_rx = (uint8_t)((bits_rx + 9) / 18);
				u->bch_ok++;
				printf("[NOUMTS] BCH CRC16 OK: psc=%u sfn=%u pt=%u sttd=%u bits=%d/540 dt=%.2fms\n",
				       (unsigned)c->psc, (unsigned)sfn, (unsigned)pt, (unsigned)st_try,
				       bits_rx, (double)avg_dt_ms);
			}
		}
	}
	const uint8_t eq_sl = (uint8_t)((max_bits + 9) / 18);
	if (eq_sl > c->bch_slots_rx) c->bch_slots_rx = eq_sl;
	printf("[NOUMTS] BCH sweep: psc=%u anc=%d lk=%d/%d sttd=%u max_bits=%d/540 cap=%.2fms cpy=%.2fms dt=%.2fms bch=%u\n",
	       (unsigned)c->psc, anc, locked_cnt, nb, (unsigned)anc_sttd,
	       max_bits, (double)avg_cap_ms, (double)avg_cpy_ms, (double)avg_dt_ms, (unsigned)c->bch_ok);
}

static void umts_try_bch(noumts_ws_t *ws, uint32_t *wbuf, uint32_t center_khz,
			 float lo_off, noumts_cell_t *c, int64_t stop_us,
			 noumts_run_result_t *u)
{
	(void)wbuf; (void)center_khz; (void)lo_off;
	int8_t *b8 = (int8_t *)alloc_prefer_psram(10U * 23040U * 2U);
	if (!b8) return;
	u->bch_tries++;
	if (esp_sdr_set_freq_khz(c->rf_khz) != 0) { free(b8); return; }
	vTaskDelay(pdMS_TO_TICKS(2));
	const float lo_res = -(float)esp_sdr_get_lo_residual_hz();
	const double cpu_mhz = (double)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
	for (int sw = 0; sw < 3 && !c->bch_ok && esp_timer_get_time() < stop_us; sw++) {
		uint64_t t0[10] = { 0 };
		int blen[10] = { 0 };
		int nb = 0;
		int64_t cap_us = 0, cpy_us = 0;
		for (int b = 0; b < 10; b++) {
			struct esp_sdr_rx_span sp = { 0 };
			const int64_t tc0 = esp_timer_get_time();
			if (esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
						       0u, 0u, NULL, NULL, &sp) != 0 || sp.count < 16384u) {
				continue;
			}
			const int64_t tc1 = esp_timer_get_time();
			t0[nb] = sp.t0;
			blen[nb] = umts_copy_span_2to1_i8(&sp, b8 + (size_t)nb * 46080U, 23040);
			const int64_t tc2 = esp_timer_get_time();
			cap_us += (tc1 - tc0);
			cpy_us += (tc2 - tc1);
			u->caps_16m++;
			nb++;
		}
		if (nb < 3) continue;
		const float avg_dt_ms = (float)((double)(int64_t)(t0[nb - 1] - t0[0]) / (cpu_mhz * 1000.0 * (double)(nb - 1)));
		const float avg_cap_ms = (float)((double)cap_us / (1000.0 * (double)nb));
		const float avg_cpy_ms = (float)((double)cpy_us / (1000.0 * (double)nb));
		umts_decode_burst_set(ws, b8, t0, blen, nb, lo_res, avg_dt_ms, avg_cap_ms, avg_cpy_ms, c, u);
	}
	free(b8);
}

void sdr_run_noumts(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "umts_init_fail", sizeof(res->reason) - 1);
		return;
	}
	noumts_ws_t *ws = (noumts_ws_t *)alloc_prefer_psram(sizeof(*ws));
	uint32_t *wbuf = (uint32_t *)alloc_prefer_psram(
		(size_t)(ESP_SDR_RX_SPAN_MAX + 2048U) * sizeof(uint32_t));
	if (!ws || !wbuf) {
		free(wbuf); free(ws);
		strncpy(res->reason, "umts_oom", sizeof(res->reason) - 1);
		return;
	}
	noumts_init(ws);
	noumts_run_result_t *u = &res->umts;
	memset(u, 0, sizeof(*u));
	res->umts_active = 1u;
	u->band_id = (band == 4u || band == 3u || band == 1u) ? band : 2u;
	u->step_khz = 200u;
	u->f0_khz = (u->band_id == 2u) ? 1930000u : (u->band_id == 3u) ? 1845000u : 2110000u;
	u->n_bins = (u->band_id == 2u) ? 300u : (u->band_id == 3u) ? 175u : (u->band_id == 4u) ? 225u : 300u;
	for (uint16_t i = 0u; i < u->n_bins; i++) u->ch_db10[i] = -960;
	u->max_psch_db = -99.0f;

	const uint32_t mid_mhz = (u->f0_khz + (uint32_t)(u->n_bins / 2u) * u->step_khz) / 1000u;
	int gain = lock_optimal_rx_gain(mid_mhz, 42, NULL);
	if (gain < 44) gain = 44;
	if (gain > 56) gain = 56;
	(void)esp_sdr_rx_set_gain(gain);
	(void)esp_sdr_rx_set_lpf(42);
	u->gain = (int16_t)gain;

	const int64_t now = esp_timer_get_time();
	const int64_t stop = (deadline_us > now + 1000000LL) ? (deadline_us - 1000000LL) : (now + 45000000LL);
	const int64_t pA_end = now + ((stop - now) * 18LL) / 100LL;
	const int64_t pB_end = now + ((stop - now) * 82LL) / 100LL;

	/* Phase A: 16 MS/s wideband 200 kHz PSD sweep (12 MHz steps) */
	const uint32_t span_khz = (uint32_t)u->n_bins * u->step_khz;
	const uint32_t n_wins = (span_khz + 11999u) / 12000u;
	for (uint32_t wi = 0u; wi < n_wins && esp_timer_get_time() < pA_end; wi++) {
		const uint32_t ck = u->f0_khz + 6000u + wi * 12000u;
		const int cn = umts_cap_16m(ck, wbuf, ESP_SDR_RX_SPAN_MAX);
		if (cn > 0) {
			u->caps_16m++;
			umts_psd_window(wbuf, (uint32_t)cn, ck, u);
		}
		vTaskDelay(1);
	}

	/* Phase B: 5 MHz nominal centers + fine 200 kHz UARFCN offsets on PCS-1900/AWS humps */
	static const uint32_t b2_c[] = {
		1932500u, 1937500u, 1942500u, 1947500u, 1952500u, 1957500u,
		1960000u, 1962500u, 1967500u, 1972500u, 1973000u, 1973600u,
		1974000u, 1974400u, 1975000u, 1977500u, 1982500u, 1987500u
	};
	static const uint32_t b2_fine_1960[] = {
		1957400u, 1957600u, 1957800u, 1958000u, 1958200u,
		1958400u, 1958600u, 1958800u, 1959000u, 1959200u
	};
	static const uint32_t b4_c[] = {
		2112500u, 2117500u, 2117600u, 2118000u, 2118400u, 2122500u,
		2125000u, 2125400u, 2127500u, 2132500u, 2137500u, 2142500u,
		2147500u, 2152500u
	};
	static const uint32_t b3_c[] = {
		1847500u, 1852500u, 1857500u, 1862500u, 1867500u, 1872500u, 1877500u
	};
	const uint32_t *ctab = (u->band_id == 2u) ? b2_c : (u->band_id == 3u) ? b3_c : b4_c;
	const uint32_t n_c = (u->band_id == 2u) ? (uint32_t)(sizeof(b2_c) / sizeof(b2_c[0]))
			   : (u->band_id == 3u) ? (uint32_t)(sizeof(b3_c) / sizeof(b3_c[0]))
						: (uint32_t)(sizeof(b4_c) / sizeof(b4_c[0]));

	/* Fine software sweep of 1957.4..1959.2 MHz from one 16 MS/s capture @ 1960.5 MHz */
	if (u->band_id == 2u && esp_timer_get_time() < pB_end) {
		const uint32_t lo_f = 1960500u;
		const int cn_f = umts_cap_16m(lo_f, wbuf, ESP_SDR_RX_SPAN_MAX);
		if (cn_f > 0) {
			u->caps_16m++;
			const float lo_res = -(float)esp_sdr_get_lo_residual_hz();
			for (uint32_t fi = 0u; fi < (uint32_t)(sizeof(b2_fine_1960) / sizeof(b2_fine_1960[0])) &&
					       esp_timer_get_time() < pB_end; fi++) {
				const uint32_t rf_khz = b2_fine_1960[fi];
				const float f_off = (float)((int32_t)rf_khz - (int32_t)lo_f) * 1000.0f + lo_res;
				const float cfo_hint = 0.0f; /* LO corr already applied in sdr_radio_ensure_init */
				noumts_scan_out_t so;
				const int rc = noumts_scan_16m(ws, wbuf, cn_f, rf_khz, 0u, f_off, cfo_hint, &so);
				u->scans++;
				u->psch_hits += so.psch_hits;
				u->ssch_hits += so.ssch_hits;
				if (so.psch_peak_db > u->max_psch_db) u->max_psch_db = so.psch_peak_db;
				if (rc == 1 && so.n_cells > 0u) {
					u->cpich_locks++;
					(void)umts_record_cell(u, &so.cells[0]);
				}
			}
		}
	}

	for (uint32_t pass = 0u; pass < 4u && esp_timer_get_time() < pB_end; pass++) {
		for (uint32_t ci = 0u; ci < n_c && esp_timer_get_time() < pB_end; ci++) {
			const uint32_t rf_khz = ctab[ci];
			/* Offset LO +2.5 MHz into guard gap to avoid DC notch on carrier center! */
			const uint32_t lo_khz = rf_khz + 2500u;
			const int cn = umts_cap_16m(lo_khz, wbuf, ESP_SDR_RX_SPAN_MAX);
			if (cn <= 0) continue;
			u->caps_16m++;
			const float lo_res = -(float)esp_sdr_get_lo_residual_hz();
			const float cfo_hint = 0.0f; /* LO corr already applied in sdr_radio_ensure_init */
			noumts_scan_out_t so;
			const int rc = noumts_scan_16m(ws, wbuf, cn, rf_khz, 0u,
						       -2500000.0f + lo_res, cfo_hint, &so);
			u->scans++;
			u->psch_hits += so.psch_hits;
			u->ssch_hits += so.ssch_hits;
			if (so.psch_peak_db > u->max_psch_db) u->max_psch_db = so.psch_peak_db;
			if (rc == 1 && so.n_cells > 0u) {
				u->cpich_locks++;
				(void)umts_record_cell(u, &so.cells[0]);
			}
			vTaskDelay(1);
		}
	}

	/* Phase C: Staggered 20 ms P-CCPCH/BCH SFN decode on locked cells */
	for (uint8_t i = 0u; i < u->n_cells && esp_timer_get_time() < stop; i++) {
		const uint32_t lo_khz = u->cells[i].rf_khz + 2500u;
		const float lo_res = -(float)esp_sdr_get_lo_residual_hz();
		umts_try_bch(ws, wbuf, lo_khz, lo_res, &u->cells[i], stop, u);
	}

	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(wbuf); free(ws);
	res->ok = (u->caps_16m > 0u) || res->ok;
	printf("[NOUMTS] Done: b=%u g=%d c16=%u sc=%u psch=%" PRIu32 " ssch=%" PRIu32
	       " cpich=%" PRIu32 " bch=%" PRIu32 "/%" PRIu32 " max_p=%.1fdB nc=%u\n",
	       (unsigned)u->band_id, (int)u->gain, (unsigned)u->caps_16m, (unsigned)u->scans,
	       u->psch_hits, u->ssch_hits, u->cpich_locks, u->bch_ok, u->bch_tries,
	       (double)u->max_psch_db, (unsigned)u->n_cells);
}

/* ---- NoOTDOA v1.0.0: 3GPP TS 36.211 §6.10.4 OTDOA/RSTD & 4-pass SIC ---- */

static uint8_t otdoa_band_idx(uint32_t rf_khz)
{
	if (rf_khz >= 2496000u) return 2u; /* B41/B7 */
	if (rf_khz >= 2100000u) return 0u; /* B66 */
	return 1u;                         /* B2 */
}

static int otdoa_cap_one(uint32_t *dst, uint64_t at_cyc, uint32_t wait_us, uint64_t *t0_out)
{
	struct esp_sdr_rx_span sp = { 0 };
	int rc = esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
					    at_cyc, wait_us, NULL, NULL, &sp);
	if (rc != 0 && at_cyc != 0ULL) {
		memset(&sp, 0, sizeof(sp));
		rc = esp_sdr_rx_capture_span_at(ESP_SDR_RATE_16MSPS, ESP_SDR_RX_SPAN_MAX,
						0u, 0u, NULL, NULL, &sp);
	}
	if (rc != 0 || sp.count < 16384u) return 0;
	const uint32_t n = (sp.count < ESP_SDR_RX_SPAN_MAX) ? sp.count : ESP_SDR_RX_SPAN_MAX;
	esp_sdr_rx_span_copy(&sp, 0u, n, dst);
	if (t0_out) *t0_out = sp.t0;
	return (int)n;
}

static int otdoa_cap_pair(uint32_t rf_khz, int gain, uint32_t *b0, uint32_t *b1,
			  uint64_t *t0_a, uint64_t *t0_b, int *n0, int *n1, float *lo_off)
{
	*t0_a = 0ULL; *t0_b = 0ULL;
	*n0 = 0; *n1 = 0;
	if (lo_off) *lo_off = 0.0f;
	const int trc = esp_sdr_set_freq_khz(rf_khz);
	if (trc != 0 && trc != -ERANGE) return 0;
	(void)esp_sdr_rx_set_gain(gain);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	vTaskDelay(pdMS_TO_TICKS(2));
	if (lo_off) *lo_off = -(float)esp_sdr_get_lo_residual_hz();
	*n0 = otdoa_cap_one(b0, 0ULL, 0u, t0_a);
	if (*n0 <= 0) return 0;
	const uint64_t cpu_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
	const uint64_t target = *t0_a + 7500u * cpu_mhz; /* +2.5 ms mod 5.0 ms */
	const uint64_t now = sdr_cycles64();
	const uint64_t lead_us = (target > now) ? (target - now) / cpu_mhz : 0u;
	if (lead_us > 1000u) sdr_sleep_us((uint32_t)(lead_us - 1000u));
	*n1 = otdoa_cap_one(b1, target, 4000u, t0_b);
	return (*n0 > 0 ? 1 : 0) + (*n1 > 0 ? 1 : 0);
}

static void otdoa_maybe_lock_xtal(nootdoa_run_result_t *o, const nootdoa_cell_t *c)
{
	const int32_t cur_ppb = esp_sdr_get_freq_corr_ppb();
	if (c->crs_snr_db < 14.0f || c->sss_ratio < 1.8f) return;
	if (cur_ppb != 0 && fabsf(c->cfo_hz) <= 4000.0f) return;
	const int32_t new_ppb = cfo_to_ppb(cur_ppb, c->cfo_hz, (int32_t)c->rf_khz);
	if (labs(new_ppb) <= 30000 && labs(new_ppb - cur_ppb) > 150) {
		(void)esp_sdr_set_freq_corr_ppb(new_ppb);
		sdr_save_xtal_ppb(new_ppb);
		o->xtal_ppb = new_ppb;
	}
}

static void otdoa_record_cell(nootdoa_run_result_t *o, const nootdoa_cell_t *c)
{
	if (c->pss_rho > o->max_pss_rho) o->max_pss_rho = c->pss_rho;
	if (c->crs_snr_db > o->max_crs_snr_db) o->max_crs_snr_db = c->crs_snr_db;
	for (uint8_t i = 0u; i < o->n_cells; i++) {
		if (o->cells[i].rf_khz == c->rf_khz && o->cells[i].pci == c->pci) {
			if (c->crs_snr_db > o->cells[i].crs_snr_db) o->cells[i] = *c;
			return;
		}
	}
	if (o->n_cells < SDR_OTDOA_MAX_CELLS) {
		o->cells[o->n_cells++] = *c;
		if (c->pass_idx > 0u) o->sic_unmasked++;
		if (c->prs_detected) o->prs_hits++;
	} else {
		uint8_t low = 0u;
		for (uint8_t i = 1u; i < o->n_cells; i++) {
			if (o->cells[i].crs_snr_db < o->cells[low].crs_snr_db) low = i;
		}
		if (c->crs_snr_db > o->cells[low].crs_snr_db) o->cells[low] = *c;
	}
}

static void otdoa_scan_carrier(nootdoa_ws_t *ws, uint32_t *b0, uint32_t *b1,
			       uint32_t rf_khz, int gain, bool is_ctrl, int64_t stop_us,
			       nootdoa_run_result_t *o)
{
	uint64_t t0 = 0ULL, t1 = 0ULL;
	int n0 = 0, n1 = 0;
	float lo_off = 0.0f;
	const int nc = otdoa_cap_pair(rf_khz, gain, b0, b1, &t0, &t1, &n0, &n1, &lo_off);
	o->caps_16m = (uint16_t)(o->caps_16m + (uint16_t)nc);
	const float cfo_hint = (esp_sdr_get_freq_corr_ppb() != 0) ? 12.0f : 0.0f;
	uint32_t *bufs[2] = { b0, b1 };
	const int ns[2] = { n0, n1 };
	for (int s = 0; s < 2 && !time_expired(stop_us); s++) {
		if (ns[s] <= 0) continue;
		nootdoa_scan_out_t so;
		const int nf = nootdoa_scan_16m(ws, bufs[s], ns[s], rf_khz, 0u, lo_off, cfo_hint, &so);
		if (is_ctrl) {
			o->ctrl_scans++;
			if (nf > 0) o->ctrl_false_cells = (uint16_t)(o->ctrl_false_cells + (uint16_t)nf);
			for (uint8_t k = 0u; k < so.n_cells; k++) {
				if (so.cells[k].pss_rho > o->ctrl_max_rho) o->ctrl_max_rho = so.cells[k].pss_rho;
			}
			continue;
		}
		o->scans++;
		for (uint8_t k = 0u; k < so.n_cells; k++) {
			otdoa_record_cell(o, &so.cells[k]);
			otdoa_maybe_lock_xtal(o, &so.cells[k]);
		}
	}
}

static uint8_t otdoa_pick_anchors(const nootdoa_run_result_t *o, const int band_g[3],
				  nootdoa_cell_t out_c[4], int out_g[4])
{
	uint8_t na = 0u;
	/* Pass 1: strongest cell from each distinct band (B66, B2, B41/7). */
	for (uint8_t bi = 0u; bi < 3u && na < 4u; bi++) {
		int best = -1;
		for (uint8_t i = 0u; i < o->n_cells; i++) {
			if (otdoa_band_idx(o->cells[i].rf_khz) != bi) continue;
			if (best < 0 || o->cells[i].crs_snr_db > o->cells[best].crs_snr_db) best = (int)i;
		}
		if (best >= 0) { out_c[na] = o->cells[best]; out_g[na] = band_g[bi]; na++; }
	}
	/* Pass 2: fill up to 4 anchors with strongest remaining distinct rf_khz. */
	for (uint8_t pass = 0u; pass < 4u && na < 4u; pass++) {
		int best = -1;
		for (uint8_t i = 0u; i < o->n_cells; i++) {
			bool dup = false;
			for (uint8_t k = 0u; k < na; k++) {
				if (out_c[k].rf_khz == o->cells[i].rf_khz) { dup = true; break; }
			}
			if (dup) continue;
			if (best < 0 || o->cells[i].crs_snr_db > o->cells[best].crs_snr_db) best = (int)i;
		}
		if (best < 0) break;
		out_c[na] = o->cells[best];
		out_g[na] = band_g[otdoa_band_idx(o->cells[best].rf_khz)];
		na++;
	}
	return na;
}

static bool otdoa_find_pci_leg(nootdoa_ws_t *ws, uint32_t *b0, int n0, uint64_t t0,
			       uint32_t *b1, int n1, uint64_t t1, uint32_t rf_khz,
			       float lo_off, uint16_t pci, int64_t stop_us,
			       uint64_t *t_out, float *sf_toa_out)
{
	const float cfo_hint = (esp_sdr_get_freq_corr_ppb() != 0) ? 12.0f : 0.0f;
	uint32_t *bufs[2] = { b0, b1 };
	const int ns[2] = { n0, n1 };
	const uint64_t ts[2] = { t0, t1 };
	for (int s = 0; s < 2 && !time_expired(stop_us); s++) {
		if (ns[s] <= 0) continue;
		nootdoa_scan_out_t so;
		if (nootdoa_scan_16m(ws, bufs[s], ns[s], rf_khz, 0u, lo_off, cfo_hint, &so) <= 0) continue;
		for (uint8_t k = 0u; k < so.n_cells; k++) {
			if (so.cells[k].pci == pci) {
				*t_out = ts[s];
				*sf_toa_out = nootdoa_sf_toa_ns(&so.cells[k]);
				return true;
			}
		}
	}
	return false;
}

static void otdoa_sort_f(float *a, int n)
{
	for (int i = 1; i < n; i++) {
		const float v = a[i];
		int pos = i;
		for (int j = i - 1; j >= 0 && a[j] > v; j--) {
			a[j + 1] = a[j];
			pos = j;
		}
		a[pos] = v;
	}
}

static void otdoa_summarize_pair(const nootdoa_cell_t *ca, const nootdoa_cell_t *cb,
				 float *rstds, const float *closs, const float *brks,
				 int nt, nootdoa_xband_pair_t *xp)
{
	const float ref_r = rstds[0];
	float rsum = 0.0f, csum = 0.0f, bsum = 0.0f, best_c = closs[0];
	for (int i = 0; i < nt; i++) {
		float dr = rstds[i] - ref_r;
		if (dr > 2500000.0f) dr -= 5000000.0f;
		if (dr < -2500000.0f) dr += 5000000.0f;
		rstds[i] = ref_r + dr;
		rsum += rstds[i]; csum += fabsf(closs[i]); bsum += brks[i];
		if (fabsf(closs[i]) < fabsf(best_c)) best_c = closs[i];
	}
	const float rmean = rsum / (float)nt;
	float rvar = 0.0f;
	for (int i = 0; i < nt; i++) { const float d = rstds[i] - rmean; rvar += d * d; }
	otdoa_sort_f(rstds, nt);
	float rmed = (nt & 1) ? rstds[nt / 2] : 0.5f * (rstds[nt / 2 - 1] + rstds[nt / 2]);
	if (rmed > 2500000.0f) rmed -= 5000000.0f;
	if (rmed < -2500000.0f) rmed += 5000000.0f;
	memset(xp, 0, sizeof(*xp));
	xp->rf_a_khz = ca->rf_khz; xp->rf_b_khz = cb->rf_khz;
	xp->pci_a = ca->pci; xp->pci_b = cb->pci;
	xp->tdd_a = ca->is_tdd; xp->tdd_b = cb->is_tdd;
	xp->n_trials = (uint8_t)nt;
	xp->rstd_ns = rmed;
	xp->rstd_std_ns = (nt > 1) ? sqrtf(rvar / (float)(nt - 1)) : 0.0f;
	xp->range_diff_m = xp->rstd_ns * NOOTDOA_C_M_PER_NS;
	xp->best_closure_ns = best_c;
	xp->mean_closure_ns = csum / (float)nt;
	xp->bracket_ms = bsum / (float)nt;
}

static void otdoa_recount_cells(nootdoa_run_result_t *o)
{
	uint32_t sic = 0u, prs = 0u;
	for (uint8_t i = 0u; i < o->n_cells; i++) {
		if (o->cells[i].pass_idx > 0u) sic++;
		if (o->cells[i].prs_detected) prs++;
	}
	o->sic_unmasked = sic;
	o->prs_hits = prs;
}

static bool otdoa_run_pair(nootdoa_ws_t *ws, uint32_t *sp6[6], const nootdoa_cell_t *ca,
			   int ga, const nootdoa_cell_t *cb, int gb, int64_t stop_us,
			   nootdoa_run_result_t *o, nootdoa_xband_pair_t *xp)
{
	float rstds[6] = { 0 }, closs[6] = { 0 }, brks[6] = { 0 };
	int nt = 0;
	for (int tr = 0; tr < 6 && esp_timer_get_time() < stop_us; tr++) {
		uint64_t ta1[2], tb[2], ta2[2];
		int na1[2] = { 0 }, nb[2] = { 0 }, na2[2] = { 0 };
		float loa1 = 0.0f, lob = 0.0f, loa2 = 0.0f;
		const int c1 = otdoa_cap_pair(ca->rf_khz, ga, sp6[0], sp6[1], &ta1[0], &ta1[1], &na1[0], &na1[1], &loa1);
		o->caps_16m = (uint16_t)(o->caps_16m + (uint16_t)c1);
		if (!c1 || time_expired(stop_us)) continue;
		const int c2 = otdoa_cap_pair(cb->rf_khz, gb, sp6[2], sp6[3], &tb[0], &tb[1], &nb[0], &nb[1], &lob);
		o->caps_16m = (uint16_t)(o->caps_16m + (uint16_t)c2);
		if (!c2 || time_expired(stop_us)) continue;
		const int c3 = otdoa_cap_pair(ca->rf_khz, ga, sp6[4], sp6[5], &ta2[0], &ta2[1], &na2[0], &na2[1], &loa2);
		o->caps_16m = (uint16_t)(o->caps_16m + (uint16_t)c3);
		if (!c3) continue;
		uint64_t t_a1 = 0ULL, t_b = 0ULL, t_a2 = 0ULL;
		float toa_a1 = 0.0f, toa_b = 0.0f, toa_a2 = 0.0f;
		if (!otdoa_find_pci_leg(ws, sp6[0], na1[0], ta1[0], sp6[1], na1[1], ta1[1],
					ca->rf_khz, loa1, ca->pci, stop_us, &t_a1, &toa_a1)) continue;
		if (!otdoa_find_pci_leg(ws, sp6[2], nb[0], tb[0], sp6[3], nb[1], tb[1],
					cb->rf_khz, lob, cb->pci, stop_us, &t_b, &toa_b)) continue;
		if (!otdoa_find_pci_leg(ws, sp6[4], na2[0], ta2[0], sp6[5], na2[1], ta2[1],
					ca->rf_khz, loa2, ca->pci, stop_us, &t_a2, &toa_a2)) continue;
		const nootdoa_xband_res_t xr = nootdoa_xband_rstd(
			t_a1, toa_a1, t_b, toa_b, t_a2, toa_a2,
			(double)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, (float)esp_sdr_get_freq_corr_ppb());
		if (xr.valid) {
			rstds[nt] = xr.xband_rstd_ns;
			closs[nt] = xr.closure_err_ns;
			brks[nt] = xr.bracket_ms;
			nt++;
		}
		vTaskDelay(1);
	}
	if (nt == 0) return false;
	otdoa_summarize_pair(ca, cb, rstds, closs, brks, nt, xp);
	return true;
}

static int otdoa_init_band_gains(uint16_t band_id, int band_g[3], int64_t stop_us)
{
	static const uint32_t mid[3] = { 2145u, 1960u, 2605u };
	for (int i = 0; i < 3 && !time_expired(stop_us); i++) {
		if (band_id == 66u && i != 0) { band_g[i] = 48; continue; }
		if (band_id == 2u && i != 1) { band_g[i] = 48; continue; }
		if (band_id == 41u && i != 2) { band_g[i] = 48; continue; }
		if (band_id == 3u) { band_g[i] = 48; continue; }
		int g = lock_optimal_rx_gain(mid[i], ESP_SDR_RX_LPF_AUTO, NULL);
		if (g < 40) g = 40;
		if (g > 54) g = 54;
		band_g[i] = g;
	}
	return (band_id == 2u) ? band_g[1] : (band_id == 41u) ? band_g[2] : band_g[0];
}

static void otdoa_phase_a(nootdoa_ws_t *ws, uint32_t *b0, uint32_t *b1,
			  uint16_t band_id, const int band_g[3], int64_t pA_end,
			  nootdoa_run_result_t *o)
{
	static const uint32_t b66_c[24] = {
		2132500u, 2162500u, 2167000u, 2117500u, 2125000u, 2145000u, 2155000u, 2112500u,
		2115000u, 2120000u, 2122500u, 2127500u, 2130000u, 2135000u, 2137500u, 2140000u,
		2142500u, 2150000u, 2152500u, 2160000u, 2165000u, 2170000u, 2172500u, 2175000u
	};
	static const uint32_t b2_c[19] = {
		1937500u, 1972500u, 1975000u, 1940000u, 1952500u, 1962500u, 1982500u, 1932500u,
		1935000u, 1942500u, 1945000u, 1950000u, 1955000u, 1957500u, 1965000u, 1967500u,
		1977500u, 1985000u, 1987500u
	};
	static const uint32_t b41_c[14] = {
		2605000u, 2625000u, 2635000u, 2555000u, 2575000u, 2595000u, 2505000u, 2525000u,
		2585000u, 2610000u, 2615000u, 2630000u, 2640000u, 2645000u
	};
	const uint32_t *lists[3] = { b66_c, b2_c, b41_c };
	const int lens[3] = { 24, 19, 14 };
	const int max_len = 24;
	for (int idx = 0; idx < max_len && esp_timer_get_time() < pA_end; idx++) {
		for (int bi = 0; bi < 3 && esp_timer_get_time() < pA_end; bi++) {
			if (band_id == 66u && bi != 0) continue;
			if (band_id == 2u && bi != 1) continue;
			if (band_id == 41u && bi != 2) continue;
			if (idx >= lens[bi]) continue;
			otdoa_scan_carrier(ws, b0, b1, lists[bi][idx], band_g[bi], false, pA_end, o);
			vTaskDelay(1);
		}
	}
}

static void otdoa_phase_b(nootdoa_ws_t *ws, uint32_t *b0, uint32_t *b1,
			  const int band_g[3], int64_t pB_end, nootdoa_run_result_t *o)
{
	if (time_expired(pB_end)) return;
	nootdoa_cell_t anc[4];
	int ag[4] = { 48, 48, 48, 48 };
	const uint8_t na = otdoa_pick_anchors(o, band_g, anc, ag);
	if (na < 2u) return;
	uint32_t *sp6[6] = { b0, b1, NULL, NULL, NULL, NULL };
	const size_t sp_bytes = (size_t)ESP_SDR_RX_SPAN_MAX * sizeof(uint32_t);
	for (int k = 2; k < 6; k++) sp6[k] = (uint32_t *)alloc_prefer_psram(sp_bytes);
	if (sp6[2] && sp6[3] && sp6[4] && sp6[5]) {
		for (uint8_t i = 0u; i < na && o->n_xband < SDR_OTDOA_MAX_XBAND && esp_timer_get_time() < pB_end; i++) {
			for (uint8_t j = (uint8_t)(i + 1u); j < na && o->n_xband < SDR_OTDOA_MAX_XBAND && esp_timer_get_time() < pB_end; j++) {
				nootdoa_xband_pair_t xp;
				if (otdoa_run_pair(ws, sp6, &anc[i], ag[i], &anc[j], ag[j], pB_end, o, &xp)) {
					o->xband[o->n_xband++] = xp;
				}
			}
		}
	}
	for (int k = 2; k < 6; k++) free(sp6[k]);
}

static void otdoa_run_band3_control(nootdoa_ws_t *ws, uint32_t *b0, uint32_t *b1,
				    int64_t stop_us, nootdoa_run_result_t *o)
{
	if ((o->band_id != 0u && o->band_id != 3u) || time_expired(stop_us)) return;
	int cg = lock_optimal_rx_gain(1860u, ESP_SDR_RX_LPF_AUTO, NULL);
	if (cg < 40) cg = 40;
	if (cg > 54) cg = 54;
	if (o->band_id == 3u) o->gain = (int16_t)cg;
	static const uint32_t b3_c[7] = { 1845000u, 1850000u, 1855000u, 1860000u, 1865000u, 1870000u, 1875000u };
	for (int i = 0; i < 7 && !time_expired(stop_us); i++) {
		otdoa_scan_carrier(ws, b0, b1, b3_c[i], cg, true, stop_us, o);
		vTaskDelay(1);
	}
}

void sdr_run_nootdoa(uint16_t band, int64_t deadline_us, sdr_run_result_t *res)
{
	/* Leave time to serialize results and return to the original OTA slot. */
	if (deadline_us <= esp_timer_get_time() + 1000000LL) {
		strncpy(res->reason, "otdoa_deadline", sizeof(res->reason) - 1);
		return;
	}
	const int64_t stop = deadline_us - 1000000LL;
	if (!sdr_radio_ensure_init()) {
		strncpy(res->reason, "otdoa_init_fail", sizeof(res->reason) - 1);
		return;
	}
	const size_t sp_bytes = (size_t)(ESP_SDR_RX_SPAN_MAX + 64U) * sizeof(uint32_t);
	nootdoa_ws_t *ws = (nootdoa_ws_t *)alloc_prefer_psram(sizeof(*ws));
	uint32_t *b0 = (uint32_t *)alloc_prefer_psram(sp_bytes);
	uint32_t *b1 = (uint32_t *)alloc_prefer_psram(sp_bytes);
	if (!ws || !b0 || !b1) {
		free(b1); free(b0); free(ws);
		strncpy(res->reason, "otdoa_oom", sizeof(res->reason) - 1);
		return;
	}
	nootdoa_init(ws);
	nootdoa_run_result_t *o = &res->otdoa;
	memset(o, 0, sizeof(*o));
	res->otdoa_active = 1u;
	o->band_id = (band == 2u || band == 66u || band == 41u || band == 3u) ? band : 0u;
	o->xtal_ppb = esp_sdr_get_freq_corr_ppb();
	o->max_crs_snr_db = -99.0f;

	int band_g[3] = { 48, 48, 48 };
	o->gain = (int16_t)otdoa_init_band_gains(o->band_id, band_g, stop);
	const int64_t now = esp_timer_get_time();
	if (o->band_id != 3u && now < stop) {
		const int64_t pA_end = now + ((stop - now) * 55LL) / 100LL;
		const int64_t pB_end = now + ((stop - now) * 85LL) / 100LL;
		otdoa_phase_a(ws, b0, b1, o->band_id, band_g, pA_end, o);
		otdoa_recount_cells(o);
		otdoa_phase_b(ws, b0, b1, band_g, pB_end, o);
	}
	otdoa_run_band3_control(ws, b0, b1, stop, o);
	(void)esp_sdr_rx_set_gain(ESP_SDR_RX_GAIN_AUTO);
	(void)esp_sdr_rx_set_lpf(ESP_SDR_RX_LPF_AUTO);
	free(b1); free(b0); free(ws);
	res->xtal_ppb = o->xtal_ppb;
	res->ok = (o->caps_16m > 0u) || res->ok;
	printf("[NOOTDOA] Done: b=%u g=%d ppb=%" PRId32 " c16=%u sc=%u nc=%u sic=%" PRIu32
	       " prs=%" PRIu32 " xb=%u ctrl=%u/%u\n",
	       (unsigned)o->band_id, (int)o->gain, o->xtal_ppb, (unsigned)o->caps_16m,
	       (unsigned)o->scans, (unsigned)o->n_cells, o->sic_unmasked, o->prs_hits,
	       (unsigned)o->n_xband, (unsigned)o->ctrl_false_cells, (unsigned)o->ctrl_scans);
}

/* ---- Compact NVS JSON Formatters (< 1024 B) ---- */

static void format_spectrum_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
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
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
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
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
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

static void format_zigbee_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"zigbee\":{\"c40\":%u,\"c16\":%u"
		",\"sfd\":%" PRIu32 ",\"crc\":%" PRIu32 ",\"g\":%d,\"ch_db\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		(unsigned)res->zig_c40, (unsigned)res->zig_c16,
		res->zig_sfd, res->zig_crc, (int)res->zig_gain);
	for (int i = 0; i < NO802154_NUM_CH && off < buf_len - 160; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s%d", i ? "," : "",
				(int)res->zig_ch_db[i]);
	}
	if (off < buf_len - 120) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"ch_sfd\":[");
	for (int i = 0; i < NO802154_NUM_CH && off < buf_len - 100; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s%u", i ? "," : "",
				(unsigned)res->zig_ch_sfd[i]);
	}
	if (off < buf_len - 80) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"ch_crc\":[");
	for (int i = 0; i < NO802154_NUM_CH && off < buf_len - 60; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s%u", i ? "," : "",
				(unsigned)res->zig_ch_crc[i]);
	}
	if (off < buf_len - 40) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"pkts\":[");
	for (uint8_t i = 0u; i < res->zig_pkt_n && off < buf_len - 32; i++) {
		const sdr_zig_pkt_t *p = &res->zig_pkts[i];
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s[%u,%u,%u,%u,%.1f,%d]",
				i ? "," : "", (unsigned)p->ch, (unsigned)p->len,
				(unsigned)p->ft, (unsigned)p->proto,
				(double)p->snr_db, (int)p->cfo_khz);
	}
	if (off < buf_len - 4) (void)snprintf(buf + off, (size_t)(buf_len - off), "]}}");
}

static void format_ble_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"ble\":{\"c80\":%u,\"sp\":%u,\"c40\":%u"
		",\"m1\":%" PRIu32 ",\"m2\":%" PRIu32 ",\"dh\":%" PRIu32
		",\"adv\":%" PRIu32 ",\"aux\":%" PRIu32 ",\"g\":%d,\"db\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		(unsigned)res->ble_c80, (unsigned)res->ble_span80_ok, (unsigned)res->ble_c40,
		res->ble_crc1m, res->ble_crc2m, res->ble_dhop, res->ble_adv, res->ble_aux,
		(int)res->ble_gain);
	for (uint32_t i = 0u; i < NOBLE_NUM_CH && off < buf_len - 220; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s%d", i ? "," : "",
				(int)res->ble_ch_db[i]);
	}
	if (off < buf_len - 180) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"h\":[");
	for (uint32_t i = 0u; i < NOBLE_NUM_CH && off < buf_len - 140; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s%u", i ? "," : "",
				(unsigned)res->ble_ch_hits[i]);
	}
	if (off < buf_len - 100) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"p\":[");
	for (uint8_t i = 0u; i < res->ble_pkt_n && i < 8u && off < buf_len - 64; i++) {
		const noble_pkt_t *p = &res->ble_pkts[i];
		off += snprintf(buf + off, (size_t)(buf_len - off),
				"%s[%u,%u,%u,%.1f,%.2f]",
				i ? "," : "", (unsigned)p->ble_ch, (unsigned)p->phy,
				(unsigned)p->pdu_len, (double)p->cfo_ppm, (double)p->mod_h);
	}
	if (off < buf_len - 40) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"hp\":[");
	for (uint8_t i = 0u; i < res->ble_hop_n && i < 3u && off < buf_len - 28; i++) {
		const noble_hop_pair_t *hp = &res->ble_hops[i];
		off += snprintf(buf + off, (size_t)(buf_len - off),
				"%s[%u,%u,%.0f,%.1f,%.2f]",
				i ? "," : "", (unsigned)hp->ch_a, (unsigned)hp->ch_b,
				(double)hp->dt_us, (double)hp->cfo_ppm, (double)hp->mod_h);
	}
	if (off < buf_len - 4) (void)snprintf(buf + off, (size_t)(buf_len - off), "]}}");
}

static void format_aperture_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const noradar_ap_result_t *a = &res->ap;
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"ap\":{\"f1\":%ld,\"f2\":%ld,\"p1\":%d,\"p2\":%d"
		",\"ppb\":%ld,\"g\":%d,\"sp\":\"%u/%u\",\"M\":%u,\"dual\":%u,\"xv\":%u"
		",\"s1\":%.1f,\"s2\":%.1f,\"c1\":%.1f,\"c2\":%.1f,\"xc\":%.1f"
		",\"dt\":%.1f,\"dppb\":%.1f,\"fs\":%.1f,\"fc\":%.1f,\"pk\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		(long)res->ap_f1_khz, (long)res->ap_f2_khz,
		(int)res->ap_pci1, (int)res->ap_pci2, (long)res->ap_ppb, (int)res->ap_gain,
		(unsigned)res->ap_span80_ok, (unsigned)res->ap_span80_try,
		(unsigned)a->pulses, a->dual_lock ? 1u : 0u, a->xcoh_valid ? 1u : 0u,
		(double)sdr_clamp_finite_db(a->snr1_db), (double)sdr_clamp_finite_db(a->snr2_db),
		(double)sdr_clamp_finite_db(a->coh1_db), (double)sdr_clamp_finite_db(a->coh2_db),
		(double)sdr_clamp_finite_db(a->xcoh_db),
		(double)(isfinite(a->sync_dt_ns) ? a->sync_dt_ns : 0.0f),
		(double)(isfinite(a->delta_ppb) ? a->delta_ppb : 0.0f),
		(double)(isfinite(a->fwhm_single_m) ? a->fwhm_single_m : 0.0f),
		(double)(isfinite(a->fwhm_clean_m) ? a->fwhm_clean_m : 0.0f));
	for (uint8_t i = 0u; i < a->n_peaks && off < buf_len - 230; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s[%.1f,%.1f]",
				i ? "," : "", (double)a->peaks[i].range_m, (double)a->peaks[i].rel_db);
	}
	if (off < buf_len - 210) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"drt\":\"");
	for (int i = 0; i < NORADAR_AP_TAPS && off < buf_len - 110; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%02x", (unsigned)a->dirty_hex[i]);
	}
	if (off < buf_len - 105) off += snprintf(buf + off, (size_t)(buf_len - off), "\",\"cln\":\"");
	for (int i = 0; i < NORADAR_AP_TAPS && off < buf_len - 6; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%02x", (unsigned)a->clean_hex[i]);
	}
	if (off < buf_len - 4) (void)snprintf(buf + off, (size_t)(buf_len - off), "\"}}");
}

int sdr_capture_raw_words(uint32_t mhz, uint32_t rate_msps, uint32_t *dst, size_t max_words)
{
	if (!dst || max_words < 4096u || !sdr_radio_ensure_init()) return -1;
	const enum esp_sdr_rate rate = (rate_msps >= 80u) ? ESP_SDR_RATE_80MSPS
				       : (rate_msps >= 40u) ? ESP_SDR_RATE_40MSPS
							    : ESP_SDR_RATE_16MSPS;
	if (esp_sdr_set_freq(mhz) != 0) return -2;
	(void)esp_sdr_rx_set_gain(48);
	(void)esp_sdr_rx_set_lpf((rate_msps >= 80u) ? 0 : (rate_msps >= 40u) ? 12 : ESP_SDR_RX_LPF_AUTO);
	vTaskDelay(pdMS_TO_TICKS(2));
	struct esp_sdr_rx_span sp = { 0 };
	const size_t want = (max_words < ESP_SDR_RX_SPAN_MAX) ? max_words : ESP_SDR_RX_SPAN_MAX;
	if (esp_sdr_rx_capture_span_at(rate, (uint32_t)want, 0u, 0u, NULL, NULL, &sp) == 0 && sp.count >= 1024u) {
		const uint32_t n = (sp.count < want) ? sp.count : (uint32_t)want;
		esp_sdr_rx_span_copy(&sp, 0u, n, dst);
		return (int)n;
	}
	return -3;
}

static void append_sd_json_suffix(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const size_t len = strlen(buf);
	if (len < 2u || buf[len - 1u] != '}' || buf_len <= (int)len + 8) return;
	char extra[96];
	int elen = 0;
	if (res->sd_saved) {
		elen = snprintf(extra, sizeof(extra), ",\"sd\":1,\"sd_file\":\"%s\",\"sd_b\":%" PRIu32 "}",
				res->sd_file, res->sd_bytes);
	} else {
		elen = snprintf(extra, sizeof(extra), ",\"sd\":0}");
	}
	if (elen > 0 && (len - 1u) + (size_t)elen + 1u <= (size_t)buf_len) {
		memcpy(buf + (len - 1u), extra, (size_t)elen + 1u);
	}
}

static void format_presence_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const nopres_result_t *p = &res->pres;
	(void)snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"pres\":{\"st\":\"%s\",\"ch\":%u,\"g\":%d"
		",\"t80\":\"%u/%u\",\"th\":[%u,%u,%u],\"td\":[%.1f,%.1f,%.1f]"
		",\"c40\":%" PRIu32 ",\"fr\":%" PRIu32 ",\"lk\":%u,\"df\":%u"
		",\"dw\":%.1f,\"rd\":%.3f,\"cv\":%.3f,\"eg\":%.2f,\"cd\":%.3f"
		",\"rb\":%.1f,\"rs\":%.1f,\"rf\":%.2g,\"hb\":%.1f,\"hs\":%.1f,\"ms\":%.1f}}",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms, nopres_state_name(p->state),
		(unsigned)p->ch, (int)p->gain,
		(unsigned)p->tri_ok, (unsigned)p->tri_try,
		(unsigned)p->tri_hits[0], (unsigned)p->tri_hits[1], (unsigned)p->tri_hits[2],
		(double)sdr_clamp_finite_db(p->tri_db[0]),
		(double)sdr_clamp_finite_db(p->tri_db[1]),
		(double)sdr_clamp_finite_db(p->tri_db[2]),
		p->caps_40m, p->frames_total, (unsigned)p->n_links, (unsigned)p->dom_frames,
		(double)(isfinite(p->dwell_s) ? p->dwell_s : 0.0f),
		(double)(isfinite(p->csi_rms_diff) ? p->csi_rms_diff : 0.0f),
		(double)(isfinite(p->amp_cv) ? p->amp_cv : 0.0f),
		(double)(isfinite(p->eigen_ratio) ? p->eigen_ratio : 0.0f),
		(double)(isfinite(p->corr_drop) ? p->corr_drop : 0.0f),
		(double)(isfinite(p->resp_bpm) ? p->resp_bpm : 0.0f),
		(double)sdr_clamp_finite_db(p->resp_snr_db),
		(double)(isfinite(p->resp_fap) ? p->resp_fap : 1.0f),
		(double)(isfinite(p->hr_bpm) ? p->hr_bpm : 0.0f),
		(double)sdr_clamp_finite_db(p->hr_snr_db),
		(double)sdr_clamp_finite_db(p->mot_snr_db));
}

static void format_dect_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const nodect_run_result_t *d = &res->dect;
	const int nch = d->band_eu ? (int)NODECT_NUM_CH_EU : (int)NODECT_NUM_CH_US;
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"dect\":{\"b\":\"%s\",\"g\":%d,\"c16\":%u"
		",\"c40\":%u,\"lkc\":%u,\"sy\":%" PRIu32 ",\"cr\":%" PRIu32
		",\"rfp\":%" PRIu32 ",\"pp\":%" PRIu32 ",\"j\":%.1f,\"db\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		d->band_eu ? "EU" : "US6", (int)d->gain,
		(unsigned)d->caps_16m, (unsigned)d->caps_40m, (unsigned)d->lock_caps,
		d->sync_hits, d->crc_ok, d->rfp_crc, d->pp_crc,
		(double)(isfinite(d->frame_jitter_us) ? d->frame_jitter_us : 0.0f));
	for (int i = 0; i < nch && off < buf_len - 200; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s%.1f", i ? "," : "",
				(double)sdr_clamp_finite_db(d->ch_db[i]));
	}
	if (off < buf_len - 160) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"pk\":[");
	for (int i = 0; i < nch && off < buf_len - 130; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s%.1f", i ? "," : "",
				(double)sdr_clamp_finite_db(d->ch_pk_db[i]));
	}
	if (off < buf_len - 100) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"br\":[");
	for (int i = 0; i < nch && off < buf_len - 70; i++) {
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s%u", i ? "," : "",
				(unsigned)d->ch_bursts[i]);
	}
	if (off < buf_len - 40) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"cl\":%u}}", (unsigned)d->n_clusters);
}

static void format_btcl_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const nobtcl_run_result_t *b = &res->btcl;
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"btcl\":{\"g\":%d,\"c80\":%u,\"sp\":%u,\"c40\":%u"
		",\"ac\":%" PRIu32 ",\"giac\":%" PRIu32 ",\"liac\":%" PRIu32
		",\"br\":%" PRIu32 ",\"edr\":%" PRIu32 ",\"id\":%" PRIu32
		",\"hops\":%u,\"odd\":%" PRIu32 ",\"even\":%" PRIu32 ",\"pk\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms, (int)b->gain,
		(unsigned)b->caps_80m, (unsigned)b->span80_ok, (unsigned)b->caps_40m,
		b->ac_hits, b->giac_hits, b->liac_hits, b->br_hits, b->edr_hits,
		b->id_hits, (unsigned)b->n_hops, b->odd_bursts, b->even_bursts);
	for (uint8_t i = 0u; i < b->n_pkts && i < 6u && off < buf_len - 48; i++) {
		const nobtcl_pkt_t *p = &b->pkts[i];
		off += snprintf(buf + off, (size_t)(buf_len - off),
				"%s[%u,\"%s\",\"0x%04x\",%.1f,%.2f]",
				i ? "," : "", (unsigned)p->ch, nobtcl_cls_name(p->cls),
				(unsigned)p->piconet_hash16, (double)p->cfo_ppm, (double)p->mod_h);
	}
	if (off < buf_len - 8) (void)snprintf(buf + off, (size_t)(buf_len - off), "]}}");
}

static void format_gsm_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const nogsm_run_result_t *g = &res->gsm;
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"gsm\":{\"b\":\"%s\",\"g\":%d,\"c16\":%u,\"sc\":%u"
		",\"fc\":%" PRIu32 ",\"sy\":%" PRIu32 ",\"ok\":%" PRIu32 ",\"pk\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms,
		g->band_dcs ? "DCS" : "PCS", (int)g->gain,
		(unsigned)g->caps_16m, (unsigned)g->sch_caps,
		g->fcch_hits, g->sch_sync, g->sch_ok);
	for (uint8_t i = 0u; i < g->n_peaks && i < 5u && off < buf_len - 180; i++) {
		const nogsm_peak_t *p = &g->peaks[i];
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s[%u,%.1f,%.1f]",
				i ? "," : "", (unsigned)p->arfcn,
				(double)p->db10 * 0.1, (double)p->prom10 * 0.1);
	}
	if (off < buf_len - 140) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"cl\":[");
	for (uint8_t i = 0u; i < g->n_cells && i < 4u && off < buf_len - 48; i++) {
		const nogsm_cell_t *c = &g->cells[i];
		off += snprintf(buf + off, (size_t)(buf_len - off),
				"%s[%u,%u,%" PRIu32 ",%.0f,%.1f]",
				i ? "," : "", (unsigned)c->arfcn, (unsigned)c->bsic,
				c->fn, (double)(isfinite(c->cfo_hz) ? c->cfo_hz : 0.0f),
				(double)sdr_clamp_finite_db(c->snr_db));
	}
	if (off < buf_len - 8) (void)snprintf(buf + off, (size_t)(buf_len - off), "]}}");
}

static void format_nbiot_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const nonbiot_run_result_t *nb = &res->nbiot;
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"nbiot\":{\"b\":%u,\"g\":%d,\"c16\":%u,\"nb\":%u"
		",\"np\":%" PRIu32 ",\"ns\":%" PRIu32 ",\"ok\":%" PRIu32
		",\"ra\":%.2f,\"rz\":%.2f,\"nm\":%.2f,\"cd\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms, (unsigned)nb->band_id, (int)nb->gain,
		(unsigned)nb->caps_16m, (unsigned)nb->nb_caps,
		nb->npss_hits, nb->nsss_hits, nb->mib_ok,
		(double)nb->max_rho_a, (double)nb->max_rho_z, (double)nb->nb_max_mf);
	for (uint8_t i = 0u; i < nb->n_cands && i < 4u && off < buf_len - 180; i++) {
		const nonbiot_cand_t *c = &nb->cands[i];
		off += snprintf(buf + off, (size_t)(buf_len - off), "%s[%" PRIu32 ",%.2f,%.1f]",
				i ? "," : "", c->f_khz, (double)c->rho_zc, (double)c->snr_db);
	}
	if (off < buf_len - 140) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"cl\":[");
	for (uint8_t i = 0u; i < nb->n_cells && i < 4u && off < buf_len - 48; i++) {
		const nonbiot_cell_t *c = &nb->cells[i];
		off += snprintf(buf + off, (size_t)(buf_len - off),
				"%s[%" PRIu32 ",%u,%u,%u,%u]",
				i ? "," : "", c->f_khz, (unsigned)c->ncell_id,
				(unsigned)c->sfn, (unsigned)c->op_mode, (unsigned)c->mib_ok);
	}
	if (off < buf_len - 8) (void)snprintf(buf + off, (size_t)(buf_len - off), "]}}");
}

static void format_wifi6_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const nowifi6_run_result_t *w = &res->wifi6;
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"13.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"w6\":{\"ch\":%u,\"g\":%d,\"c80\":%u,\"c40\":%u"
		",\"stf\":%" PRIu32 ",\"ls\":%" PRIu32 ",\"g11\":%" PRIu32 ",\"n11\":%" PRIu32
		",\"he\":%" PRIu32 ",\"su\":%" PRIu32 ",\"er\":%" PRIu32 ",\"mu\":%" PRIu32
		",\"tb\":%" PRIu32 ",\"ltf\":%" PRIu32 ",\"cc\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms, (unsigned)w->req_ch, (int)w->gain,
		(unsigned)w->c80, (unsigned)w->c40, w->stf_hits, w->lsig_ok,
		w->legacy_ok, w->ht_ok, w->he_ok, w->he_su, w->he_ersu,
		w->he_mu, w->he_tb, w->he_ltf_ok);
	int nc = 0;
	for (uint8_t c = 0u; c < 64u && nc < 8 && off < buf_len - 40; c++) {
		if (w->bss_color_cnt[c] > 0u) {
			off += snprintf(buf + off, (size_t)(buf_len - off),
					"%s[%u,%u]", nc ? "," : "", (unsigned)c, (unsigned)w->bss_color_cnt[c]);
			nc++;
		}
	}
	if (off < buf_len - 8) (void)snprintf(buf + off, (size_t)(buf_len - off), "]}}");
}

static void format_umts_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const noumts_run_result_t *u = &res->umts;
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"14.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"u3\":{\"b\":%u,\"g\":%d,\"c16\":%u,\"sc\":%u"
		",\"ps\":%" PRIu32 ",\"ss\":%" PRIu32 ",\"lk\":%" PRIu32
		",\"bk\":%" PRIu32 ",\"mp\":%.1f,\"cl\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms, (unsigned)u->band_id, (int)u->gain,
		(unsigned)u->caps_16m, (unsigned)u->scans,
		u->psch_hits, u->ssch_hits, u->cpich_locks, u->bch_ok,
		(double)sdr_clamp_finite_db(u->max_psch_db));
	for (uint8_t i = 0u; i < u->n_cells && i < 4u && off < buf_len - 72; i++) {
		const noumts_cell_t *c = &u->cells[i];
		off += snprintf(buf + off, (size_t)(buf_len - off),
				"%s[%" PRIu32 ",%u,%u,%u,%.1f,%.0f,%u]",
				i ? "," : "", c->rf_khz, (unsigned)c->psc,
				(unsigned)c->code_group, (unsigned)c->bch_ok,
				(double)sdr_clamp_finite_db(c->cpich_snr_db),
				(double)(isfinite(c->cfo_hz) ? c->cfo_hz : 0.0f),
				(unsigned)c->sfn);
	}
	if (off < buf_len - 8) (void)snprintf(buf + off, (size_t)(buf_len - off), "]}}");
}

static void format_otdoa_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	const nootdoa_run_result_t *o = &res->otdoa;
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"" SDR_FIRMWARE_VERSION "\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
		",\"elapsed_ms\":%" PRIu32 ",\"ot\":{\"b\":%u,\"g\":%d,\"ppb\":%" PRId32
		",\"c16\":%u,\"sc\":%u,\"sic\":%" PRIu32 ",\"prs\":%" PRIu32
		",\"cf\":%u,\"cs\":%u,\"cl\":[",
		res->ok ? "true" : "false", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->elapsed_ms, (unsigned)o->band_id, (int)o->gain,
		o->xtal_ppb, (unsigned)o->caps_16m, (unsigned)o->scans,
		o->sic_unmasked, o->prs_hits, (unsigned)o->ctrl_false_cells, (unsigned)o->ctrl_scans);
	for (uint8_t i = 0u; i < o->n_cells && i < 6u && off < buf_len - 180; i++) {
		const nootdoa_cell_t *c = &o->cells[i];
		off += snprintf(buf + off, (size_t)(buf_len - off),
				"%s[%" PRIu32 ",%u,%u,%u,%.1f,%.1f,%.1f,%u]",
				i ? "," : "", c->rf_khz, (unsigned)c->pci, (unsigned)c->is_tdd,
				(unsigned)c->pass_idx, (double)sdr_clamp_finite_db(c->crs_snr_db),
				(double)(isfinite(c->sic_cancel_db) ? c->sic_cancel_db : 0.0f),
				(double)(isfinite(c->rstd_ns) ? c->rstd_ns : 0.0f),
				(unsigned)c->prs_detected);
	}
	if (off < buf_len - 120) off += snprintf(buf + off, (size_t)(buf_len - off), "],\"xb\":[");
	for (uint8_t i = 0u; i < o->n_xband && i < 4u && off < buf_len - 56; i++) {
		const nootdoa_xband_pair_t *x = &o->xband[i];
		off += snprintf(buf + off, (size_t)(buf_len - off),
				"%s[%u,%u,%.0f,%.1f,%u]",
				i ? "," : "", (unsigned)x->pci_a, (unsigned)x->pci_b,
				(double)(isfinite(x->rstd_ns) ? x->rstd_ns : 0.0f),
				(double)(isfinite(x->best_closure_ns) ? x->best_closure_ns : 0.0f),
				(unsigned)x->n_trials);
	}
	if (off < buf_len - 8) (void)snprintf(buf + off, (size_t)(buf_len - off), "]}}");
}

void sdr_format_result_json(const sdr_run_result_t *res, char *buf, int buf_len)
{
	if (buf_len <= 0) return;
	if (res->otdoa_active) {
		format_otdoa_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->umts_active) {
		format_umts_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->wifi6_active) {
		format_wifi6_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->nbiot_active) {
		format_nbiot_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->gsm_active) {
		format_gsm_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->btcl_active) {
		format_btcl_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->dect_active) {
		format_dect_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->pres_active) {
		format_presence_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->spec_n > 0u) {
		format_spectrum_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->chronos_active) {
		format_chronos_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->radar_active) {
		format_radar_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->zig_active) {
		format_zigbee_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->ble_active) {
		format_ble_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	if (res->ap_active) {
		format_aperture_json(res, buf, buf_len);
		append_sd_json_suffix(res, buf, buf_len);
		return;
	}
	int off = snprintf(
		buf, (size_t)buf_len,
		"{\"ok\":%s,\"v\":\"12.0.0\",\"seq\":%" PRIu32 ",\"mode\":\"%s\",\"band\":%u"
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
	append_sd_json_suffix(res, buf, buf_len);
}
