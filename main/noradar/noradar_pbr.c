/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoRadar v1.0.0: 40 MS/s (18 MHz) Coherent Passive Bistatic Range-Doppler Radar
 * & 4-Port MIMO Multipath Tomograph using live 3GPP LTE Cell-Specific Reference Signals.
 * Zero dynamic allocation; caller supplies PSRAM/internal scratch. */
#include "noradar.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NR_PI      3.14159265358979323846
#define NR_TWO_PI  6.28318530717958647692f
#define NR_SQRT1_2 0.70710678118654752440f

static inline float rx_i(uint32_t w) { return (float)((int32_t)(w << 12) >> 22); }
static inline float rx_q(uint32_t w) { return (float)((int32_t)(w << 22) >> 22); }

/* Generate LTE CRS pilot reference for slot ns (0 or 10), symbol lp (0, 1, 4), antenna port p (0..3). */
static void gen_crs_port(int ns, int lp, int port, int pci, int nprb,
			 float *gold_buf, float *ref_out, int *kpos_out)
{
	const int n_crs = 2 * nprb;
	const uint32_t c_init = 1024U * (7U * (uint32_t)(ns + 1) + (uint32_t)lp + 1U) *
					(2U * (uint32_t)pci + 1U) +
				2U * (uint32_t)pci + 1U;
	const int off = 110 - nprb;
	noradar_gold_gen_f(c_init, NR_SQRT1_2, gold_buf, 2 * (off + n_crs));
	int v = 0;
	if (port == 0) v = (lp == 0) ? 0 : 3;
	else if (port == 1) v = (lp == 0) ? 3 : 0;
	else if (port == 2) v = 3 * (ns & 1);
	else v = 3 + 3 * (ns & 1);
	const int shift = (v + (pci % 6)) % 6;
	for (int i = 0; i < n_crs; i++) {
		const int mp = i + off;
		ref_out[2 * i] = gold_buf[2 * mp];
		ref_out[2 * i + 1] = gold_buf[2 * mp + 1];
		kpos_out[i] = 6 * i + shift; /* 0..6*nprb-1 */
	}
}

/* Extract complex frequency-domain CRS channel H[i] = Y(k_i) * conj(r_i) from a 40 MS/s slice
 * using exact 2667-sample DFT with zero sin/cos calls inside the inner sample loop. */
static void extract_crs_slice(const uint32_t *slice, int slice_len, float u0_in_slice,
			      float cfo_hz, int nprb, const float *ref_crs,
			      const int *kpos, float *h_out)
{
	const int n_crs = 2 * nprb;
	const int len = (int)NORADAR_SYM_U_40M; /* 2667 samples = 66.675 us */
	const int i0 = (int)lrintf(u0_in_slice);
	if (i0 < 0 || i0 + len > slice_len) {
		memset(h_out, 0, (size_t)(2 * n_crs) * sizeof(float));
		return;
	}
	float si = 0.0f, sq = 0.0f;
	for (int m = 0; m < len; m++) {
		si += rx_i(slice[i0 + m]);
		sq += rx_q(slice[i0 + m]);
	}
	const float mi = si / (float)len;
	const float mq = sq / (float)len;
	const float frac = u0_in_slice - (float)i0;
	const int half_sc = 3 * nprb;
	const float inv_len = 1.0f / (float)len;

	for (int i = 0; i < n_crs; i++) {
		const int k = kpos[i];
		const int sc = (k < half_sc) ? (k - half_sc) : (k - half_sc + 1);
		const float f = (float)sc * 15000.0f + cfo_hz;
		const float step = -NR_TWO_PI * f / NORADAR_FS_40M;
		const float a0 = -step * frac;
		float pr = cosf(a0), pi = sinf(a0);
		const float cw = cosf(step), sw = sinf(step);
		float yr = 0.0f, yi = 0.0f;
		for (int m = 0; m < len; m++) {
			const float ii = rx_i(slice[i0 + m]) - mi;
			const float qq = rx_q(slice[i0 + m]) - mq;
			yr += ii * pr - qq * pi;
			yi += ii * pi + qq * pr;
			const float npr = pr * cw - pi * sw;
			pi = pr * sw + pi * cw;
			pr = npr;
		}
		yr *= inv_len;
		yi *= inv_len;
		const float rr = ref_crs[2 * i], ri = ref_crs[2 * i + 1];
		h_out[2 * i] = yr * rr + yi * ri;
		h_out[2 * i + 1] = yi * rr - yr * ri;
	}
}

static void build_tukey_ifft(const float *h_crs, int n_crs, float *h_buf, int nfft)
{
	memset(h_buf, 0, (size_t)(2 * nfft) * sizeof(float));
	const int edge = n_crs / 8; /* alpha = 0.25 Tukey taper */
	for (int i = 0; i < n_crs; i++) {
		float w = 1.0f;
		if (edge > 0) {
			if (i < edge) {
				w = 0.5f * (1.0f - cosf((float)NR_PI * (float)i / (float)edge));
			} else if (i >= n_crs - edge) {
				w = 0.5f * (1.0f - cosf((float)NR_PI * (float)(n_crs - 1 - i) / (float)edge));
			}
		}
		/* Place contiguous 90 kHz pilot index symmetrically into IFFT bins. */
		h_buf[2 * i] = h_crs[2 * i] * w;
		h_buf[2 * i + 1] = h_crs[2 * i + 1] * w;
	}
	noradar_fft_radix2(h_buf, nfft, +1);
}

/* Remove pulse-to-pulse fractional sample delay drift relative to pulse 0 via pilot phase slope. */
static void align_delay_and_phase(float *h_m, const float *h_ref, int n_crs)
{
	float sr = 0.0f, si = 0.0f;
	for (int i = 0; i + 1 < n_crs; i++) {
		/* d_m[i] = H_m[i+1] * conj(H_m[i]); compare to d_0[i] */
		const float am_r = h_m[2 * (i + 1)] * h_m[2 * i] + h_m[2 * (i + 1) + 1] * h_m[2 * i + 1];
		const float am_i = h_m[2 * (i + 1) + 1] * h_m[2 * i] - h_m[2 * (i + 1)] * h_m[2 * i + 1];
		const float a0_r = h_ref[2 * (i + 1)] * h_ref[2 * i] + h_ref[2 * (i + 1) + 1] * h_ref[2 * i + 1];
		const float a0_i = h_ref[2 * (i + 1) + 1] * h_ref[2 * i] - h_ref[2 * (i + 1)] * h_ref[2 * i + 1];
		sr += am_r * a0_r + am_i * a0_i;
		si += am_i * a0_r - am_r * a0_i;
	}
	const float dphi = atan2f(si, sr);
	if (fabsf(dphi) < 1e-4f || fabsf(dphi) > 1.5f) return;
	for (int i = 0; i < n_crs; i++) {
		const float a = -dphi * (float)i;
		const float c = cosf(a), s = sinf(a);
		const float xr = h_m[2 * i], xi = h_m[2 * i + 1];
		h_m[2 * i] = xr * c - xi * s;
		h_m[2 * i + 1] = xr * s + xi * c;
	}
}

static float cp_corr_40m(const uint32_t *words, int n, int u0, bool use_s4)
{
	const int lag = (int)NORADAR_SYM_U_40M; /* 2667 */
	float sr = 0.0f, si = 0.0f, ex = 0.0f, ey = 0.0f;
	const int sym_cnt = use_s4 ? 2 : 1;
	for (int s = 0; s < sym_cnt; s++) {
		const int base = (s == 0) ? u0 : (u0 + 11417);
		const int cp = (s == 0) ? 208 : 188;
		if (base < cp || base + lag > n) continue;
		for (int i = 1; i <= cp; i++) {
			const float xr = rx_i(words[base - i]);
			const float xi = rx_q(words[base - i]);
			const float yr = rx_i(words[base + lag - i]);
			const float yi = rx_q(words[base + lag - i]);
			sr += xr * yr + xi * yi;
			si += xi * yr - xr * yi;
			ex += xr * xr + xi * xi;
			ey += yr * yr + yi * yi;
		}
	}
	const float den = ex * ey;
	return (den > 1e-3f) ? ((sr * sr + si * si) / den) : 0.0f;
}

int noradar_refine_cp_40m(const uint32_t *words, int n, int nominal_u0, int radius)
{
	if (!words || n < 3000) return nominal_u0;
	const bool use_s4 = (n >= 15300);
	const int hi_lim = use_s4 ? (n - 11417 - 2700) : (n - 2700);
	int lo = nominal_u0 - radius;
	int hi = nominal_u0 + radius;
	if (lo < 212) lo = 212;
	if (hi > hi_lim) hi = hi_lim;
	if (lo > hi) return nominal_u0;
	int best = nominal_u0;
	float best_c = 0.0f;
	for (int u = lo; u <= hi; u += 2) {
		const float c = cp_corr_40m(words, n, u, use_s4);
		if (c > best_c) {
			best_c = c;
			best = u;
		}
	}
	for (int u = best - 2; u <= best + 2; u++) {
		if (u < lo || u > hi) continue;
		const float c = cp_corr_40m(words, n, u, use_s4);
		if (c > best_c) {
			best_c = c;
			best = u;
		}
	}
	return (best_c > 0.12f) ? best : nominal_u0;
}

static void extract_mimo_4port(const noradar_pulse_t *pulses, const noradar_mimo_aux_t *mimo_aux,
			       uint16_t n_mimo, int pci, int nprb, int ports, float cfo_hz,
			       float u0_s0, noradar_pbr_ws_t *ws, float mimo_db[4])
{
	float psum[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	const int n_crs = 2 * nprb;
	const float sym1_in_s1 = u0_s0 + 2854.167f - (float)NORADAR_S1_OFF;
	for (uint16_t m = 0U; m < n_mimo; m++) {
		const int ns = (m & 1U) ? 10 : 0;
		const float jit = (float)pulses[m].timing_err_cyc * (40.0f / 240.0f);
		for (int p = 0; p < 2; p++) {
			gen_crs_port(ns, 0, p, pci, nprb, ws->gold, ws->ref_p0, ws->kpos_p0);
			extract_crs_slice(pulses[m].s0, (int)NORADAR_S0_LEN,
					  u0_s0 - jit, cfo_hz, nprb,
					  ws->ref_p0, ws->kpos_p0, ws->h_buf);
			float e = 0.0f;
			for (int i = 0; i < n_crs; i++) {
				e += ws->h_buf[2 * i] * ws->h_buf[2 * i] +
				     ws->h_buf[2 * i + 1] * ws->h_buf[2 * i + 1];
			}
			psum[p] += e / (float)(n_crs * n_mimo);
		}
		if (mimo_aux && ports >= 4) {
			for (int p = 2; p < 4; p++) {
				gen_crs_port(ns, 1, p, pci, nprb, ws->gold, ws->ref_p1, ws->kpos_p1);
				extract_crs_slice(mimo_aux[m].s1, (int)NORADAR_S1_LEN,
						  sym1_in_s1 - jit, cfo_hz, nprb,
						  ws->ref_p1, ws->kpos_p1, ws->h_buf);
				float e = 0.0f;
				for (int i = 0; i < n_crs; i++) {
					e += ws->h_buf[2 * i] * ws->h_buf[2 * i] +
					     ws->h_buf[2 * i + 1] * ws->h_buf[2 * i + 1];
				}
				psum[p] += e / (float)(n_crs * n_mimo);
			}
		}
	}
	const float ref = (psum[0] > 1e-12f) ? psum[0] : 1e-12f;
	for (int p = 0; p < 4; p++) {
		if (p >= ports || psum[p] <= 1e-12f) mimo_db[p] = -99.0f;
		else mimo_db[p] = 10.0f * log10f(psum[p] / ref);
	}
}

static float crs_adj_coherence(const float *h, int i0, int i1, float *avg_pwr_out)
{
	if (i1 - i0 < 2) {
		if (avg_pwr_out) *avg_pwr_out = 0.0f;
		return 0.0f;
	}
	float cr = 0.0f, ci = 0.0f, psum = 0.0f;
	for (int i = i0; i < i1; i++) {
		const float p = h[2 * i] * h[2 * i] + h[2 * i + 1] * h[2 * i + 1];
		psum += p;
		if (i + 1 < i1) {
			cr += h[2 * (i + 1)] * h[2 * i] + h[2 * (i + 1) + 1] * h[2 * i + 1];
			ci += h[2 * (i + 1) + 1] * h[2 * i] - h[2 * (i + 1)] * h[2 * i + 1];
		}
	}
	if (avg_pwr_out) *avg_pwr_out = psum / (float)(i1 - i0);
	if (psum < 1e-12f) return 0.0f;
	return sqrtf(cr * cr + ci * ci) / psum;
}

void noradar_autodetect_crs_bw_ports(const uint32_t *s0, int s0_len,
				     const uint32_t *s1, int s1_len,
				     float u0_s0, float u0_s1, int pci,
				     float cfo_hz, noradar_pbr_ws_t *ws,
				     int *nprb_out, int *ports_out)
{
	int best_nprb = 25;
	int best_ports = 1;
	if (!s0 || !ws || pci < 0 || pci > 503 || s0_len < (int)NORADAR_SYM_U_40M) {
		if (nprb_out) *nprb_out = best_nprb;
		if (ports_out) *ports_out = best_ports;
		return;
	}
	/* Probe 100-PRB Port-0 CRS across the full 18 MHz passband, then evaluate ring coherence. */
	gen_crs_port(0, 0, 0, pci, 100, ws->gold, ws->ref_p0, ws->kpos_p0);
	extract_crs_slice(s0, s0_len, u0_s0, cfo_hz, 100, ws->ref_p0, ws->kpos_p0, ws->h_buf);
	float p_in = 0.0f;
	(void)crs_adj_coherence(ws->h_buf, 75, 125, &p_in);
	static const int tiers[3] = { 50, 75, 100 };
	for (int t = 0; t < 3; t++) {
		const int prb = tiers[t];
		const int prev = (t == 0) ? 25 : tiers[t - 1];
		const int i_lo = 100 - prb;
		const int i_prev_lo = 100 - prev;
		const int i_prev_hi = 100 + prev;
		const int i_hi = 100 + prb;
		float p_lo = 0.0f, p_hi = 0.0f;
		const float c_lo = crs_adj_coherence(ws->h_buf, i_lo, i_prev_lo, &p_lo);
		const float c_hi = crs_adj_coherence(ws->h_buf, i_prev_hi, i_hi, &p_hi);
		const float p_ring = 0.5f * (p_lo + p_hi);
		const float c_ring = 0.5f * (c_lo + c_hi);
		const float min_c = (prb == 50) ? 0.20f : 0.22f;
		const bool p_ok = (prb == 50) || (p_in > 1e-12f && p_ring >= 0.10f * p_in);
		if (c_ring > min_c && p_ok) {
			best_nprb = prb;
		} else {
			break;
		}
	}

	const int n_crs = 2 * best_nprb;
	gen_crs_port(0, 0, 0, pci, best_nprb, ws->gold, ws->ref_p0, ws->kpos_p0);
	extract_crs_slice(s0, s0_len, u0_s0, cfo_hz, best_nprb, ws->ref_p0, ws->kpos_p0, ws->h_buf);
	float p0 = 0.0f;
	(void)crs_adj_coherence(ws->h_buf, 0, n_crs, &p0);
	const float p_thr = 0.05f * p0; /* -13 dB relative to Port 0 */

	gen_crs_port(0, 0, 1, pci, best_nprb, ws->gold, ws->ref_p1, ws->kpos_p1);
	extract_crs_slice(s0, s0_len, u0_s0, cfo_hz, best_nprb, ws->ref_p1, ws->kpos_p1, ws->h_buf);
	float p1 = 0.0f;
	const float c1 = crs_adj_coherence(ws->h_buf, 0, n_crs, &p1);
	if (p0 > 1e-12f && p1 > p_thr && c1 > 0.20f) {
		best_ports = 2;
	}
	if (s1 && s1_len >= (int)NORADAR_SYM_U_40M && p0 > 1e-12f) {
		for (int p = 2; p < 4; p++) {
			gen_crs_port(0, 1, p, pci, best_nprb, ws->gold, ws->ref_p1, ws->kpos_p1);
			extract_crs_slice(s1, s1_len, u0_s1, cfo_hz, best_nprb,
					  ws->ref_p1, ws->kpos_p1, ws->h_buf);
			float pp = 0.0f;
			const float cp = crs_adj_coherence(ws->h_buf, 0, n_crs, &pp);
			if (pp > p_thr && cp > 0.20f) {
				best_ports = 4;
				break;
			}
		}
	}
	if (nprb_out) *nprb_out = best_nprb;
	if (ports_out) *ports_out = best_ports;
}

static uint8_t q_u8(float val, float lo, float hi)
{
	const float t = (val - lo) / (hi - lo);
	int q = (int)lrintf(t * 255.0f);
	if (q < 0) q = 0;
	if (q > 255) q = 255;
	return (uint8_t)q;
}

static void compute_mti_rd_cfar(uint16_t M, noradar_pbr_ws_t *ws, noradar_result_t *res)
{
	/* Hann window for slow-time Doppler FFT. */
	for (uint16_t m = 0U; m < M; m++) {
		ws->hann_d[m] = 0.5f - 0.5f * cosf(NR_TWO_PI * (float)m / (float)M);
	}
	float raw_clutter = 0.0f, post_clutter = 0.0f;
	float rd_min = 1e9f, rd_max = -1e9f;

	for (uint16_t d = 0U; d < NORADAR_RD_RANGE_BINS; d++) {
		/* Two-phase parity-deinterleaved MTI: removes DC + linear drift independently
		 * on even (sf0, ns=0) and odd (sf5, ns=10) pulses, annihilating both 0 Hz
		 * stationary clutter and the (-1)^m +-PRF/2 subframe alternation line. */
		for (uint16_t m = 0U; m < M; m++) {
			const float xr = ws->tap_p0[m][2 * d];
			const float xi = ws->tap_p0[m][2 * d + 1];
			raw_clutter += xr * xr + xi * xi;
		}
		for (uint16_t par = 0U; par < 2U; par++) {
			const uint16_t cnt = (uint16_t)((M - par + 1U) / 2U);
			float mr = 0.0f, mi = 0.0f;
			for (uint16_t m = par; m < M; m = (uint16_t)(m + 2U)) {
				mr += ws->tap_p0[m][2 * d];
				mi += ws->tap_p0[m][2 * d + 1];
			}
			mr /= (float)cnt;
			mi /= (float)cnt;
			float sr = 0.0f, si = 0.0f, s2 = 0.0f;
			const float mc = 0.5f * (float)(cnt - 1U);
			uint16_t idx_p = 0U;
			for (uint16_t m = par; m < M; m = (uint16_t)(m + 2U)) {
				const float t = (float)idx_p - mc;
				sr += t * (ws->tap_p0[m][2 * d] - mr);
				si += t * (ws->tap_p0[m][2 * d + 1] - mi);
				s2 += t * t;
				idx_p++;
			}
			const float kr = (s2 > 0.0f) ? (sr / s2) : 0.0f;
			const float ki = (s2 > 0.0f) ? (si / s2) : 0.0f;
			idx_p = 0U;
			for (uint16_t m = par; m < M; m = (uint16_t)(m + 2U)) {
				const float t = (float)idx_p - mc;
				const float cr = (ws->tap_p0[m][2 * d] - mr) - kr * t;
				const float ci = (ws->tap_p0[m][2 * d + 1] - mi) - ki * t;
				post_clutter += cr * cr + ci * ci;
				ws->d_buf[2 * m] = cr * ws->hann_d[m];
				ws->d_buf[2 * m + 1] = ci * ws->hann_d[m];
				idx_p++;
			}
		}
		noradar_fft_radix2(ws->d_buf, (int)M, -1);
		for (uint16_t f = 0U; f < M; f++) {
			/* FFT-shift so index M/2 is 0 Hz Doppler. */
			const uint16_t idx = (uint16_t)((f + M / 2U) & (M - 1U));
			const float re = ws->d_buf[2 * f];
			const float im = ws->d_buf[2 * f + 1];
			const float p = (re * re + im * im) / ((float)M * (float)M);
			ws->rd_pow[d * M + idx] = p;
		}
	}
	res->clutter_supp_db = (post_clutter > 1e-12f)
				       ? (10.0f * log10f((raw_clutter + 1e-12f) / post_clutter))
				       : 60.0f;

	/* Estimate global noise floor from non-zero Doppler cells (|f - M/2| > 2). */
	double nsum = 0.0;
	uint32_t ncnt = 0U;
	const int mid = (int)(M / 2U);
	for (uint16_t d = 0U; d < NORADAR_RD_RANGE_BINS; d++) {
		for (int f = 0; f < (int)M; f++) {
			if (abs(f - mid) <= 2) continue;
			nsum += (double)ws->rd_pow[d * M + (uint16_t)f];
			ncnt++;
		}
	}
	const float noise_p = (ncnt > 0U) ? (float)(nsum / (double)ncnt) : 1e-12f;
	const float noise_db = 10.0f * log10f(noise_p + 1e-15f);

	/* Find top-5 moving peaks outside stationary clutter notch (|f - M/2| <= 2). */
	res->n_peaks = 0U;
	for (int p = 0; p < NORADAR_MAX_PEAKS; p++) {
		float best_p = 0.0f;
		int best_d = -1, best_f = -1;
		for (int d = 0; d < NORADAR_RD_RANGE_BINS; d++) {
			for (int f = 0; f < (int)M; f++) {
				if (abs(f - mid) <= 2) continue;
				/* Enforce separation from already-selected peaks. */
				bool near = false;
				for (uint8_t q = 0U; q < res->n_peaks; q++) {
					if (abs(d - (int)res->peaks[q].r_bin) <= 2 &&
					    abs(f - (int)res->peaks[q].d_bin) <= 2) {
						near = true;
						break;
					}
				}
				if (near) continue;
				const float v = ws->rd_pow[d * M + f];
				if (v > best_p) {
					best_p = v;
					best_d = d;
					best_f = f;
				}
			}
		}
		if (best_d < 0) break;
		const float snr_db = 10.0f * log10f(best_p + 1e-15f) - noise_db;
		if (snr_db < 10.0f) break;
		noradar_rd_peak_t *pk = &res->peaks[res->n_peaks++];
		pk->range_m = (float)best_d * res->range_res_m;
		pk->doppler_hz = (float)(best_f - mid) * res->doppler_res_hz;
		pk->snr_db = snr_db;
		pk->r_bin = (uint8_t)best_d;
		pk->d_bin = (uint8_t)best_f;
	}

	/* Build compact 16x16 RD crop (2-tap max-pool 0..403 m x 2-bin max-pool -25..+25 Hz). */
	float *rd_tmp = ws->rd_tmp;
	const int d_span = (M >= 32U) ? 16 : (int)(M / 2U);
	for (int r = 0; r < NORADAR_RD_CROP_R; r++) {
		for (int c = 0; c < NORADAR_RD_CROP_D; c++) {
			const int d0 = 2 * r;
			const int f0 = mid - d_span + 2 * c;
			float mp = 1e-15f;
			for (int dr = 0; dr < 2; dr++) {
				for (int df = 0; df < 2; df++) {
					const int ff = f0 + df;
					if (ff < 0 || ff >= (int)M) continue;
					if (abs(ff - mid) <= 1) continue; /* keep clutter notch clean in crop */
					const float v = ws->rd_pow[(d0 + dr) * M + ff];
					if (v > mp) mp = v;
				}
			}
			const float db = 10.0f * log10f(mp) - noise_db;
			rd_tmp[r * NORADAR_RD_CROP_D + c] = db;
			if (db < rd_min) rd_min = db;
			if (db > rd_max) rd_max = db;
		}
	}
	res->rd_min_db = rd_min;
	res->rd_max_db = rd_max;
	const float span = (rd_max - rd_min > 1.0f) ? rd_max : (rd_min + 1.0f);
	for (int i = 0; i < NORADAR_RD_CROP_R * NORADAR_RD_CROP_D; i++) {
		res->rd_crop[i] = q_u8(rd_tmp[i], rd_min, span);
	}
}

bool noradar_process_cpi(const noradar_pulse_t *pulses, uint16_t n_pulses,
			 const noradar_mimo_aux_t *mimo_aux, uint16_t n_mimo,
			 int pci, int nprb, int ports, float prf_hz,
			 float cfo_hz, noradar_pbr_ws_t *ws,
			 noradar_result_t *res)
{
	if (!pulses || !ws || !res || pci < 0 || pci > 503 || prf_hz <= 0.0f) return false;
	if (nprb < 6 || nprb > NORADAR_MAX_PRB) return false;
	uint16_t M = 0U;
	if (n_pulses >= 128U) M = 128U;
	else if (n_pulses >= 64U) M = 64U;
	else if (n_pulses >= 32U) M = 32U;
	else return false;

	memset(res, 0, sizeof(*res));
	res->pulses = M;
	res->nprb = (uint16_t)nprb;
	res->ports = (uint16_t)((ports == 4 || ports == 2) ? ports : 1);
	res->prf_hz = prf_hz;
	res->cpi_ms = 1000.0f * (float)M / prf_hz;
	res->range_res_m = NORADAR_LIGHT_M_S / ((float)NORADAR_IFFT_N * 90000.0f);
	res->doppler_res_hz = prf_hz / (float)M;

	const int n_crs = 2 * nprb;
	const float u0_s0 = (float)noradar_refine_cp_40m(pulses[0].s0, (int)NORADAR_S0_LEN,
							 (int)NORADAR_LEAD_40M, 140);
	const float sym4_in_s4 = u0_s0 + 11416.667f - (float)NORADAR_S4_OFF;

	/* Stage 1: Extract wideband CRS channel vectors (l=0 and l=4) for Ports 0 & 1. */
	for (uint16_t m = 0U; m < M; m++) {
		const int ns = (m & 1U) ? 10 : 0;
		const float jit = (float)pulses[m].timing_err_cyc * (40.0f / 240.0f);
		gen_crs_port(ns, 0, 0, pci, nprb, ws->gold, ws->ref_p0, ws->kpos_p0);
		extract_crs_slice(pulses[m].s0, (int)NORADAR_S0_LEN,
				  u0_s0 - jit, cfo_hz, nprb,
				  ws->ref_p0, ws->kpos_p0, ws->h0[m]);
		gen_crs_port(ns, 4, 0, pci, nprb, ws->gold, ws->ref_p0, ws->kpos_p0);
		extract_crs_slice(pulses[m].s4, (int)NORADAR_S4_LEN,
				  sym4_in_s4 - jit, cfo_hz, nprb,
				  ws->ref_p0, ws->kpos_p0, ws->h_buf);
		/* Coherently average l=0 and l=4 (compensated for common inter-symbol phase). */
		float sr = 0.0f, si = 0.0f;
		for (int i = 0; i < n_crs; i++) {
			sr += ws->h_buf[2 * i] * ws->h0[m][2 * i] + ws->h_buf[2 * i + 1] * ws->h0[m][2 * i + 1];
			si += ws->h_buf[2 * i + 1] * ws->h0[m][2 * i] - ws->h_buf[2 * i] * ws->h0[m][2 * i + 1];
		}
		const float pmag = sqrtf(sr * sr + si * si) + 1e-12f;
		const float cr = sr / pmag, ci = -si / pmag;
		for (int i = 0; i < n_crs; i++) {
			const float ar = ws->h_buf[2 * i] * cr - ws->h_buf[2 * i + 1] * ci;
			const float ai = ws->h_buf[2 * i] * ci + ws->h_buf[2 * i + 1] * cr;
			ws->h0[m][2 * i] = 0.5f * (ws->h0[m][2 * i] + ar);
			ws->h0[m][2 * i + 1] = 0.5f * (ws->h0[m][2 * i + 1] + ai);
		}
		if (res->ports >= 2U) {
			gen_crs_port(ns, 0, 1, pci, nprb, ws->gold, ws->ref_p1, ws->kpos_p1);
			extract_crs_slice(pulses[m].s0, (int)NORADAR_S0_LEN,
					  u0_s0 - jit, cfo_hz, nprb,
					  ws->ref_p1, ws->kpos_p1, ws->h1[m]);
		}
	}

	/* Stage 2: Extract 4-port MIMO spatial power distribution on first NORADAR_MIMO_PULSES. */
	extract_mimo_4port(pulses, mimo_aux, (n_mimo < M) ? n_mimo : M,
			   pci, nprb, (int)res->ports, cfo_hz, u0_s0, ws, res->mimo_db);

	/* Stage 3: Pulse 0 direct-path reference d0 + fractional delay & phase cancellation. */
	memcpy(ws->h_ref, ws->h0[0], (size_t)(2 * n_crs) * sizeof(float));
	build_tukey_ifft(ws->h0[0], n_crs, ws->h_buf, NORADAR_IFFT_N);
	int d0 = 0;
	float dp0_max = 0.0f;
	for (int d = 0; d < NORADAR_IFFT_N; d++) {
		const float p = ws->h_buf[2 * d] * ws->h_buf[2 * d] +
				ws->h_buf[2 * d + 1] * ws->h_buf[2 * d + 1];
		if (p > dp0_max) {
			dp0_max = p;
			d0 = d;
		}
	}
	if (dp0_max < 1e-12f) return false;

	memset(ws->h_acc_p0, 0, sizeof(ws->h_acc_p0));
	memset(ws->h_acc_p1, 0, sizeof(ws->h_acc_p1));
	memset(ws->inc_p0, 0, sizeof(ws->inc_p0));
	memset(ws->inc_p1, 0, sizeof(ws->inc_p1));
	float prev_ang = 0.0f, ang_diff_sum = 0.0f;
	for (uint16_t m = 0U; m < M; m++) {
		if (m > 0U) align_delay_and_phase(ws->h0[m], ws->h_ref, n_crs);
		build_tukey_ifft(ws->h0[m], n_crs, ws->h_buf, NORADAR_IFFT_N);
		const float dr = ws->h_buf[2 * d0], di = ws->h_buf[2 * d0 + 1];
		const float mag = sqrtf(dr * dr + di * di) + 1e-12f;
		const float ang = atan2f(di, dr);
		if (m > 0U) {
			float da = ang - prev_ang;
			if (da > (float)NR_PI) da -= NR_TWO_PI;
			if (da < -(float)NR_PI) da += NR_TWO_PI;
			ang_diff_sum += da;
		}
		prev_ang = ang;
		/* Direct-path self-referencing eliminates arbitrary per-pulse LO phase jumps! */
		const float nr = dr / mag, ni = -di / mag;
		for (int t = 0; t < NORADAR_PDP_TAPS; t++) {
			const int bin = (d0 + t) & (NORADAR_IFFT_N - 1);
			const float xr = ws->h_buf[2 * bin], xi = ws->h_buf[2 * bin + 1];
			const float yr = xr * nr - xi * ni;
			const float yi = xr * ni + xi * nr;
			ws->h_acc_p0[2 * t] += yr;
			ws->h_acc_p0[2 * t + 1] += yi;
			ws->inc_p0[t] += yr * yr + yi * yi;
			if (t < NORADAR_RD_RANGE_BINS) {
				ws->tap_p0[m][2 * t] = yr;
				ws->tap_p0[m][2 * t + 1] = yi;
			}
		}
		if (res->ports >= 2U) {
			build_tukey_ifft(ws->h1[m], n_crs, ws->h_buf, NORADAR_IFFT_N);
			for (int t = 0; t < NORADAR_PDP_TAPS; t++) {
				const int bin = (d0 + t) & (NORADAR_IFFT_N - 1);
				const float xr = ws->h_buf[2 * bin], xi = ws->h_buf[2 * bin + 1];
				const float yr = xr * nr - xi * ni;
				const float yi = xr * ni + xi * nr;
				ws->h_acc_p1[2 * t] += yr;
				ws->h_acc_p1[2 * t + 1] += yi;
				ws->inc_p1[t] += yr * yr + yi * yi;
			}
		}
	}
	res->residual_cfo_hz = (ang_diff_sum / (float)(M - 1U)) * prf_hz / NR_TWO_PI;

	/* Stage 4: Coherent PDP, direct-path SNR, coherence gain, and RMS delay spread. */
	float p0_coh[NORADAR_PDP_TAPS], p1_coh[NORADAR_PDP_TAPS];
	float p0_peak = 1e-12f, p1_peak = 1e-12f;
	for (int t = 0; t < NORADAR_PDP_TAPS; t++) {
		const float r0 = ws->h_acc_p0[2 * t] / (float)M;
		const float i0 = ws->h_acc_p0[2 * t + 1] / (float)M;
		p0_coh[t] = r0 * r0 + i0 * i0;
		if (p0_coh[t] > p0_peak) p0_peak = p0_coh[t];
		const float r1 = ws->h_acc_p1[2 * t] / (float)M;
		const float i1 = ws->h_acc_p1[2 * t + 1] / (float)M;
		p1_coh[t] = r1 * r1 + i1 * i1;
		if (p1_coh[t] > p1_peak) p1_peak = p1_coh[t];
	}
	const float inc0_avg = ws->inc_p0[0] / (float)M + 1e-15f;
	res->coherence_db = 10.0f * log10f((p0_coh[0] * (float)M) / inc0_avg + 1e-9f);
	float tail_sum = 0.0f;
	for (int t = NORADAR_PDP_TAPS - 12; t < NORADAR_PDP_TAPS; t++) tail_sum += p0_coh[t];
	const float pdp_noise = tail_sum / 12.0f + 1e-15f;
	res->direct_snr_db = 10.0f * log10f(p0_peak / pdp_noise);

	const float dt_ns = (res->range_res_m / NORADAR_LIGHT_M_S) * 1e9f;
	float wsum = 0.0f, t1 = 0.0f, t2 = 0.0f;
	for (int t = 0; t < NORADAR_PDP_TAPS; t++) {
		const float db0 = 10.0f * log10f(p0_coh[t] / p0_peak + 1e-9f);
		res->pdp_p0_db[t] = db0;
		res->pdp_hex[t] = q_u8(db0, -45.0f, 0.0f);
		res->pdp_p1_db[t] = (res->ports >= 2U)
					    ? (10.0f * log10f(p1_coh[t] / p1_peak + 1e-9f))
					    : -99.0f;
		if (db0 >= -25.0f && p0_coh[t] > 4.0f * pdp_noise) {
			const float tau = (float)t * dt_ns;
			wsum += p0_coh[t];
			t1 += p0_coh[t] * tau;
			t2 += p0_coh[t] * tau * tau;
		}
	}
	if (wsum > 0.0f) {
		const float mean_tau = t1 / wsum;
		const float var_tau = (t2 / wsum) - mean_tau * mean_tau;
		res->tau_rms_ns = (var_tau > 0.0f) ? sqrtf(var_tau) : 0.0f;
	}

	/* Stage 5: MTI clutter canceller + Doppler FFT + 2D CA-CFAR. */
	compute_mti_rd_cfar(M, ws, res);
	res->ok = true;
	return true;
}

#ifndef NORADAR_RX_ONLY
static uint32_t pb_rng(uint32_t *st)
{
	uint32_t x = *st;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*st = x;
	return x;
}

static float pb_randn(uint32_t *st)
{
	const float u1 = ((float)(pb_rng(st) & 0xFFFFFFU) + 1.0f) / 16777217.0f;
	const float u2 = ((float)(pb_rng(st) & 0xFFFFFFU) + 1.0f) / 16777217.0f;
	return sqrtf(-2.0f * logf(u1)) * cosf(NR_TWO_PI * u2);
}

static uint32_t pb_pack(float i_v, float q_v)
{
	int32_t ii = (int32_t)lrintf(i_v);
	int32_t qq = (int32_t)lrintf(q_v);
	if (ii > 511) ii = 511;
	if (ii < -512) ii = -512;
	if (qq > 511) qq = 511;
	if (qq < -512) qq = -512;
	return ((((uint32_t)ii) & 0x3FFU) << 10) | (((uint32_t)qq) & 0x3FFU);
}

void noradar_synth_radar_cpi(noradar_pulse_t *pulses, uint16_t n_pulses,
			     noradar_mimo_aux_t *mimo_aux, uint16_t n_mimo,
			     int pci, int nprb, int ports, float prf_hz,
			     const float *path_m, const float *path_amp, int n_paths,
			     float tgt_range_m, float tgt_doppler_hz, float tgt_amp,
			     float noise_sigma, bool random_lo_phase, uint32_t *seed)
{
	static float s0_r[NORADAR_S0_LEN], s0_i[NORADAR_S0_LEN];
	static float s1_r[NORADAR_S1_LEN], s1_i[NORADAR_S1_LEN];
	static float s4_r[NORADAR_S4_LEN], s4_i[NORADAR_S4_LEN];
	static float gold[2 * (110 + NORADAR_MAX_CRS)];
	static float ref[2 * NORADAR_MAX_CRS];
	static int kp[NORADAR_MAX_CRS];
	static float tx_r[NORADAR_IFFT_N], tx_i[NORADAR_IFFT_N];
	const int n_crs = 2 * nprb;
	const int half_sc = 3 * nprb;
	const int len = (int)NORADAR_SYM_U_40M;

	for (uint16_t m = 0U; m < n_pulses; m++) {
		memset(s0_r, 0, sizeof(s0_r));
		memset(s0_i, 0, sizeof(s0_i));
		memset(s4_r, 0, sizeof(s4_r));
		memset(s4_i, 0, sizeof(s4_i));
		const int ns = (m & 1U) ? 10 : 0;
		const float t_sec = (float)m / prf_hz;
		const float lo_phi = random_lo_phase ? (NR_TWO_PI * (float)(pb_rng(seed) & 0xFFFFU) / 65536.0f) : 0.0f;
		const float lo_cr = cosf(lo_phi), lo_ci = sinf(lo_phi);
		const float tgt_phi = NR_TWO_PI * tgt_doppler_hz * t_sec;
		const float tgt_cr = tgt_amp * cosf(tgt_phi);
		const float tgt_ci = tgt_amp * sinf(tgt_phi);
		const float tau_tgt = tgt_range_m / NORADAR_LIGHT_M_S;

		/* Synthesize l=0 (ports 0,1) and l=4 (port 0) via exact frequency-domain multipath transfer! */
		for (int p = 0; p < ((ports >= 2) ? 2 : 1); p++) {
			gen_crs_port(ns, 0, p, pci, nprb, gold, ref, kp);
			const float pg = (p == 0) ? 1.0f : 0.75f;
			for (int i = 0; i < n_crs; i++) {
				const float sc_f = (float)((kp[i] < half_sc) ? (kp[i] - half_sc) : (kp[i] - half_sc + 1)) * 15000.0f;
				float hr = 0.0f, hi = 0.0f;
				for (int q = 0; q < n_paths; q++) {
					const float ph = -NR_TWO_PI * sc_f * (path_m[q] / NORADAR_LIGHT_M_S);
					hr += path_amp[q] * cosf(ph);
					hi += path_amp[q] * sinf(ph);
				}
				if (tgt_amp > 0.0f && p == 0) {
					const float ph = -NR_TWO_PI * sc_f * tau_tgt;
					const float tr = cosf(ph), ti = sinf(ph);
					hr += tr * tgt_cr - ti * tgt_ci;
					hi += tr * tgt_ci + ti * tgt_cr;
				}
				const float ar = (ref[2 * i] * hr - ref[2 * i + 1] * hi) * pg;
				const float ai = (ref[2 * i] * hi + ref[2 * i + 1] * hr) * pg;
				tx_r[i] = ar * lo_cr - ai * lo_ci;
				tx_i[i] = ar * lo_ci + ai * lo_cr;
			}
			for (int i = 0; i < n_crs; i++) {
				const int sc = (kp[i] < half_sc) ? (kp[i] - half_sc) : (kp[i] - half_sc + 1);
				const float w = NR_TWO_PI * ((float)sc * 15000.0f) / NORADAR_FS_40M;
				const float cw = cosf(w), sw = sinf(w);
				float pr = 1.0f, pi = 0.0f;
				const float xr = tx_r[i], xi = tx_i[i];
				for (int t = 0; t < len; t++) {
					const int idx = (int)NORADAR_LEAD_40M + t;
					s0_r[idx] += xr * pr - xi * pi;
					s0_i[idx] += xr * pi + xi * pr;
					const float npr = pr * cw - pi * sw;
					pi = pr * sw + pi * cw;
					pr = npr;
				}
			}
		}
		/* l=4 (port 0) with arbitrary symbol phase to test inter-symbol alignment. */
		gen_crs_port(ns, 4, 0, pci, nprb, gold, ref, kp);
		const int s4_start = (int)((float)NORADAR_LEAD_40M + 11416.667f - (float)NORADAR_S4_OFF);
		for (int i = 0; i < n_crs; i++) {
			const int sc = (kp[i] < half_sc) ? (kp[i] - half_sc) : (kp[i] - half_sc + 1);
			const float sc_f = (float)sc * 15000.0f;
			float hr = 0.0f, hi = 0.0f;
			for (int q = 0; q < n_paths; q++) {
				const float ph = -NR_TWO_PI * sc_f * (path_m[q] / NORADAR_LIGHT_M_S);
				hr += path_amp[q] * cosf(ph);
				hi += path_amp[q] * sinf(ph);
			}
			if (tgt_amp > 0.0f) {
				const float ph = -NR_TWO_PI * sc_f * tau_tgt;
				const float tr = cosf(ph), ti = sinf(ph);
				hr += tr * tgt_cr - ti * tgt_ci;
				hi += tr * tgt_ci + ti * tgt_cr;
			}
			const float ar = ref[2 * i] * hr - ref[2 * i + 1] * hi;
			const float ai = ref[2 * i] * hi + ref[2 * i + 1] * hr;
			const float xr = ar * lo_cr - ai * lo_ci;
			const float xi = ar * lo_ci + ai * lo_cr;
			const float w = NR_TWO_PI * sc_f / NORADAR_FS_40M;
			const float cw = cosf(w), sw = sinf(w);
			float pr = 1.0f, pi = 0.0f;
			for (int t = 0; t < len; t++) {
				const int idx = s4_start + t;
				s4_r[idx] += xr * pr - xi * pi;
				s4_i[idx] += xr * pi + xi * pr;
				const float npr = pr * cw - pi * sw;
				pi = pr * sw + pi * cw;
				pr = npr;
			}
		}
		for (uint32_t k = 0U; k < NORADAR_S0_LEN; k++) {
			pulses[m].s0[k] = pb_pack(s0_r[k] + noise_sigma * pb_randn(seed),
						  s0_i[k] + noise_sigma * pb_randn(seed));
		}
		for (uint32_t k = 0U; k < NORADAR_S4_LEN; k++) {
			pulses[m].s4[k] = pb_pack(s4_r[k] + noise_sigma * pb_randn(seed),
						  s4_i[k] + noise_sigma * pb_randn(seed));
		}
		pulses[m].timing_err_cyc = 0;

		if (mimo_aux && m < n_mimo && ports >= 4) {
			memset(s1_r, 0, sizeof(s1_r));
			memset(s1_i, 0, sizeof(s1_i));
			const int s1_start = (int)((float)NORADAR_LEAD_40M + 2854.167f - (float)NORADAR_S1_OFF);
			for (int p = 2; p < 4; p++) {
				gen_crs_port(ns, 1, p, pci, nprb, gold, ref, kp);
				const float pg = (p == 2) ? 0.55f : 0.45f;
				for (int i = 0; i < n_crs; i++) {
					const int sc = (kp[i] < half_sc) ? (kp[i] - half_sc) : (kp[i] - half_sc + 1);
					const float xr = ref[2 * i] * pg;
					const float xi = ref[2 * i + 1] * pg;
					const float w = NR_TWO_PI * ((float)sc * 15000.0f) / NORADAR_FS_40M;
					const float cw = cosf(w), sw = sinf(w);
					float pr = 1.0f, pi = 0.0f;
					for (int t = 0; t < len; t++) {
						const int idx = s1_start + t;
						s1_r[idx] += xr * pr - xi * pi;
						s1_i[idx] += xr * pi + xi * pr;
						const float npr = pr * cw - pi * sw;
						pi = pr * sw + pi * cw;
						pr = npr;
					}
				}
			}
			for (uint32_t k = 0U; k < NORADAR_S1_LEN; k++) {
				mimo_aux[m].s1[k] = pb_pack(s1_r[k] + noise_sigma * pb_randn(seed),
							    s1_i[k] + noise_sigma * pb_randn(seed));
			}
		}
	}
}
#endif /* NORADAR_RX_ONLY */

/* ---- NoRadar v1.2.0 / NoAperture: 80 MS/s Dual-Carrier Interferometer & 1D CLEAN ---- */

static void extract_crs_80m(const uint32_t *slice, int slice_len, float u0,
			    float if_hz, float cfo_hz, int nprb,
			    const float *ref_crs, const int *kpos, float *h_out)
{
	const int n_crs = 2 * nprb;
	const int len = (int)NORADAR_SYM_U_80M;
	const int i0 = (int)lrintf(u0);
	if (i0 < 0 || i0 + len > slice_len) {
		memset(h_out, 0, (size_t)(2 * n_crs) * sizeof(float));
		return;
	}
	float si = 0.0f, sq = 0.0f;
	for (int m = 0; m < len; m++) {
		si += rx_i(slice[i0 + m]);
		sq += rx_q(slice[i0 + m]);
	}
	const float mi = si / (float)len, mq = sq / (float)len;
	const float frac = u0 - (float)i0;
	const int half_sc = 3 * nprb;
	const float inv_len = 1.0f / (float)len;
	for (int i = 0; i < n_crs; i++) {
		const int k = kpos[i];
		const int sc = (k < half_sc) ? (k - half_sc) : (k - half_sc + 1);
		const float f = if_hz + (float)sc * 15000.0f + cfo_hz;
		const float step = -NR_TWO_PI * f / NORADAR_FS_80M;
		const float a0 = -step * frac;
		float pr = cosf(a0), pi = sinf(a0);
		const float cw = cosf(step), sw = sinf(step);
		float yr = 0.0f, yi = 0.0f;
		for (int m = 0; m < len; m++) {
			const float ii = rx_i(slice[i0 + m]) - mi;
			const float qq = rx_q(slice[i0 + m]) - mq;
			yr += ii * pr - qq * pi;
			yi += ii * pi + qq * pr;
			const float npr = pr * cw - pi * sw;
			pi = pr * sw + pi * cw;
			pr = npr;
		}
		yr *= inv_len;
		yi *= inv_len;
		const float rr = ref_crs[2 * i], ri = ref_crs[2 * i + 1];
		h_out[2 * i] = yr * rr + yi * ri;
		h_out[2 * i + 1] = yi * rr - yr * ri;
	}
}

static float cp_corr_80m(const uint32_t *words, int n, int u0, float if_hz)
{
	const int lag = (int)NORADAR_SYM_U_80M;
	const int cp = 384;
	if (u0 < cp || u0 + lag > n) return 0.0f;
	(void)if_hz;
	float sr = 0.0f, si = 0.0f, ex = 0.0f, ey = 0.0f;
	for (int i = 1; i <= cp; i += 2) {
		const float xr = rx_i(words[u0 - i]), xi = rx_q(words[u0 - i]);
		const float yr = rx_i(words[u0 + lag - i]), yi = rx_q(words[u0 + lag - i]);
		sr += xr * yr + xi * yi;
		si += xi * yr - xr * yi;
		ex += xr * xr + xi * xi;
		ey += yr * yr + yi * yi;
	}
	const float den = ex * ey;
	return (den > 1e-3f) ? ((sr * sr + si * si) / den) : 0.0f;
}

static int refine_cp_80m(const uint32_t *words, int n, int nom_u0, int radius, float if_hz)
{
	int lo = nom_u0 - radius, hi = nom_u0 + radius;
	if (lo < 390) lo = 390;
	if (hi > n - (int)NORADAR_SYM_U_80M - 4) hi = n - (int)NORADAR_SYM_U_80M - 4;
	if (lo > hi) return nom_u0;
	int best = nom_u0;
	float best_c = 0.0f;
	for (int u = lo; u <= hi; u += 4) {
		const float c = cp_corr_80m(words, n, u, if_hz);
		if (c > best_c) {
			best_c = c;
			best = u;
		}
	}
	for (int u = best - 4; u <= best + 4; u++) {
		if (u < lo || u > hi) continue;
		const float c = cp_corr_80m(words, n, u, if_hz);
		if (c > best_c) {
			best_c = c;
			best = u;
		}
	}
	return (best_c > 0.25f) ? best : nom_u0;
}

static float est_delay_ns_90k(const float *h, int n_crs)
{
	float sr = 0.0f, si = 0.0f;
	for (int i = 0; i + 1 < n_crs; i++) {
		sr += h[2 * (i + 1)] * h[2 * i] + h[2 * (i + 1) + 1] * h[2 * i + 1];
		si += h[2 * (i + 1) + 1] * h[2 * i] - h[2 * (i + 1)] * h[2 * i + 1];
	}
	const float dphi = atan2f(si, sr);
	return -dphi / (NR_TWO_PI * 90000.0f) * 1e9f;
}

static void remove_delay_ramp(float *h, int n_crs, float delay_ns)
{
	const float dphi = -NR_TWO_PI * 90000.0f * (delay_ns * 1e-9f);
	const float mid = 0.5f * (float)(n_crs - 1);
	for (int i = 0; i < n_crs; i++) {
		const float a = -dphi * ((float)i - mid);
		const float c = cosf(a), s = sinf(a);
		const float xr = h[2 * i], xi = h[2 * i + 1];
		h[2 * i] = xr * c - xi * s;
		h[2 * i + 1] = xr * s + xi * c;
	}
}

static float measure_fwhm_m(const float *prof, int n, float dr_m)
{
	const float half = 0.5f * prof[0];
	float r_edge = dr_m * (float)(n - 1);
	for (int i = 1; i < n; i++) {
		if (prof[i] <= half) {
			const float denom = prof[i - 1] - prof[i];
			const float frac = (denom > 1e-9f) ? ((prof[i - 1] - half) / denom) : 0.0f;
			r_edge = ((float)(i - 1) + frac) * dr_m;
			break;
		}
	}
	return 2.0f * r_edge;
}

static void place_subband_15k(float *grid, float *psf_g, const float *h_avg,
			      int nprb, int center_bin, const int *kpos)
{
	const int n_crs = 2 * nprb;
	const int half_sc = 3 * nprb;
	const int mask = NORADAR_AP_IFFT_N - 1;
	const float inv_n = 1.0f / (float)n_crs;
	for (int i = 0; i < n_crs; i++) {
		const int sc = (kpos[i] < half_sc) ? (kpos[i] - half_sc) : (kpos[i] - half_sc + 1);
		const int bin = (center_bin + sc) & mask;
		const float w = 0.54f - 0.46f * cosf(NR_TWO_PI * (float)i / (float)(n_crs - 1));
		if (grid) {
			grid[2 * bin] += h_avg[2 * i] * w * inv_n;
			grid[2 * bin + 1] += h_avg[2 * i + 1] * w * inv_n;
		}
		if (psf_g) {
			psf_g[2 * bin] += w * inv_n;
		}
	}
}

static void run_clean_1d(noradar_ap_ws_t *ws, float b_total_hz, float dr_m,
			 noradar_ap_result_t *res)
{
	/* Normalize PSF so ws->psf[0] = 1+0j and dirty so max |dirty| = 1. */
	const float p0r = ws->psf[0], p0i = ws->psf[1];
	const float p0m = p0r * p0r + p0i * p0i + 1e-18f;
	for (int i = 0; i < NORADAR_AP_IFFT_N; i++) {
		const float r = ws->psf[2 * i], im = ws->psf[2 * i + 1];
		ws->psf[2 * i] = (r * p0r + im * p0i) / p0m;
		ws->psf[2 * i + 1] = (im * p0r - r * p0i) / p0m;
	}
	float dmax = 1e-12f;
	for (int t = 0; t < NORADAR_AP_TAPS; t++) {
		const float m = sqrtf(ws->dirty[2 * t] * ws->dirty[2 * t] +
				      ws->dirty[2 * t + 1] * ws->dirty[2 * t + 1]);
		if (m > dmax) dmax = m;
	}
	for (int t = 0; t < NORADAR_AP_TAPS; t++) {
		ws->dirty[2 * t] /= dmax;
		ws->dirty[2 * t + 1] /= dmax;
		ws->resid[2 * t] = ws->dirty[2 * t];
		ws->resid[2 * t + 1] = ws->dirty[2 * t + 1];
		ws->cc[2 * t] = 0.0f;
		ws->cc[2 * t + 1] = 0.0f;
	}
	const float gain = 0.20f;
	const int mask = NORADAR_AP_IFFT_N - 1;
	for (int it = 0; it < NORADAR_CLEAN_MAX_ITERS; it++) {
		int best_t = 0;
		float best_m = 0.0f;
		for (int t = 0; t < NORADAR_AP_TAPS; t++) {
			const float m = sqrtf(ws->resid[2 * t] * ws->resid[2 * t] +
					      ws->resid[2 * t + 1] * ws->resid[2 * t + 1]);
			if (m > best_m) {
				best_m = m;
				best_t = t;
			}
		}
		if (best_m < 0.04f) break;
		const float cr = gain * ws->resid[2 * best_t];
		const float ci = gain * ws->resid[2 * best_t + 1];
		ws->cc[2 * best_t] += cr;
		ws->cc[2 * best_t + 1] += ci;
		for (int t = 0; t < NORADAR_AP_TAPS; t++) {
			const int pi = (t - best_t) & mask;
			const float wr = ws->psf[2 * pi], wi = ws->psf[2 * pi + 1];
			ws->resid[2 * t] -= cr * wr - ci * wi;
			ws->resid[2 * t + 1] -= cr * wi + ci * wr;
		}
	}
	/* Restore with Gaussian clean beam matched to full dual-carrier aperture B_total. */
	float sigma_r = (0.45f * NORADAR_LIGHT_M_S / b_total_hz) / dr_m;
	if (sigma_r < 0.75f) sigma_r = 0.75f;
	const float inv2s2 = 1.0f / (2.0f * sigma_r * sigma_r + 1e-6f);
	float cpeak = 1e-12f;
	for (int t = 0; t < NORADAR_AP_TAPS; t++) {
		float rr = ws->resid[2 * t], ri = ws->resid[2 * t + 1];
		for (int p = 0; p < NORADAR_AP_TAPS; p++) {
			if (fabsf(ws->cc[2 * p]) + fabsf(ws->cc[2 * p + 1]) < 1e-6f) continue;
			const float d = (float)(t - p);
			const float g = expf(-d * d * inv2s2);
			rr += ws->cc[2 * p] * g;
			ri += ws->cc[2 * p + 1] * g;
		}
		ws->clean_p[t] = rr * rr + ri * ri;
		if (ws->clean_p[t] > cpeak) cpeak = ws->clean_p[t];
	}
	for (int t = 0; t < NORADAR_AP_TAPS; t++) {
		const float dm = ws->dirty[2 * t] * ws->dirty[2 * t] +
				 ws->dirty[2 * t + 1] * ws->dirty[2 * t + 1];
		const float d_db = 10.0f * log10f(dm + 1e-9f);
		const float c_db = 10.0f * log10f(ws->clean_p[t] / cpeak + 1e-9f);
		res->dirty_db[t] = d_db;
		res->clean_db[t] = c_db;
		res->dirty_hex[t] = q_u8(d_db, -45.0f, 0.0f);
		res->clean_hex[t] = q_u8(c_db, -45.0f, 0.0f);
	}
	res->fwhm_clean_m = measure_fwhm_m(ws->clean_p, NORADAR_AP_TAPS, dr_m);
	res->n_peaks = 0U;
	for (int t = 0; t < NORADAR_AP_TAPS && res->n_peaks < 4U; t++) {
		const bool left_ok = (t == 0) || (res->clean_db[t] >= res->clean_db[t - 1]);
		const bool right_ok = (t + 1 == NORADAR_AP_TAPS) || (res->clean_db[t] > res->clean_db[t + 1]);
		if (left_ok && right_ok && res->clean_db[t] >= -20.0f) {
			if (res->n_peaks > 0U &&
			    ((float)t * dr_m - res->peaks[res->n_peaks - 1U].range_m) < 9.0f) {
				if (res->clean_db[t] > res->peaks[res->n_peaks - 1U].rel_db) {
					res->peaks[res->n_peaks - 1U].range_m = (float)t * dr_m;
					res->peaks[res->n_peaks - 1U].rel_db = res->clean_db[t];
				}
				continue;
			}
			res->peaks[res->n_peaks].range_m = (float)t * dr_m;
			res->peaks[res->n_peaks].rel_db = res->clean_db[t];
			res->n_peaks++;
		}
	}
	/* Sort detected peaks by descending rel_db so peak0 is strongest, peak1 next strongest. */
	for (uint8_t i = 0U; i < res->n_peaks; i++) {
		for (uint8_t j = (uint8_t)(i + 1U); j < res->n_peaks; j++) {
			if (res->peaks[j].rel_db > res->peaks[i].rel_db) {
				const noradar_ap_peak_t tmp = res->peaks[i];
				res->peaks[i] = res->peaks[j];
				res->peaks[j] = tmp;
			}
		}
	}
}

static float clamp_finite_db(float v)
{
	if (!isfinite(v)) return -99.0f;
	if (v < -99.0f) return -99.0f;
	if (v > 99.0f) return 99.0f;
	return v;
}

bool noradar_process_dual80_cpi(const noradar_ap_pulse_t *pulses, uint16_t n_pulses,
				int pci1, int nprb1, float if1_hz,
				int pci2, int nprb2, float if2_hz,
				float cfo_init_hz, float prf_hz,
				noradar_ap_ws_t *ws, noradar_ap_result_t *res)
{
	if (!pulses || !ws || !res || prf_hz <= 0.0f || n_pulses < 16U) return false;
	if (pci1 < 0 || pci1 > 503 || pci2 < 0 || pci2 > 503) return false;
	if (nprb1 < 6 || nprb1 > 50 || nprb2 < 6 || nprb2 > 50) return false;
	const uint16_t M = (n_pulses > NORADAR_AP_MAX_PULSES) ? NORADAR_AP_MAX_PULSES : n_pulses;
	const int n1 = 2 * nprb1, n2 = 2 * nprb2;
	memset(res, 0, sizeof(*res));
	res->pulses = M;
	res->nprb1 = (uint16_t)nprb1;
	res->nprb2 = (uint16_t)nprb2;
	res->sep_khz = (int32_t)lrintf((if2_hz - if1_hz) * 0.001f);
	res->range_res_m = NORADAR_LIGHT_M_S / ((float)NORADAR_AP_IFFT_N * 15000.0f);

	const int u0 = refine_cp_80m(pulses[0].s0, (int)NORADAR_AP_S0_LEN,
				     (int)NORADAR_LEAD_80M, 240, if1_hz);
	const int32_t base_err_cyc = pulses[0].timing_err_cyc;
	memset(ws->h1_avg, 0, (size_t)(2 * n1) * sizeof(float));
	memset(ws->h2_avg, 0, (size_t)(2 * n2) * sizeof(float));
	float inc1 = 0.0f, inc2 = 0.0f, prev_p1 = 0.0f, prev_p2 = 0.0f;
	float dp1_sum = 0.0f, dp2_sum = 0.0f, prev_d12 = 0.0f, dd12_sum = 0.0f;
	float dphi12[NORADAR_AP_MAX_PULSES];
	for (uint16_t m = 0U; m < M; m++) {
		const int ns = (m & 1U) ? 10 : 0;
		const float jit = (float)(pulses[m].timing_err_cyc - base_err_cyc) * (80.0f / 240.0f);
		gen_crs_port(ns, 0, 0, pci1, nprb1, ws->gold, ws->ref, ws->kpos);
		extract_crs_80m(pulses[m].s0, (int)NORADAR_AP_S0_LEN, (float)u0 - jit,
				if1_hz, cfo_init_hz, nprb1, ws->ref, ws->kpos, ws->h1[m]);
		gen_crs_port(ns, 0, 0, pci2, nprb2, ws->gold, ws->ref, ws->kpos);
		extract_crs_80m(pulses[m].s0, (int)NORADAR_AP_S0_LEN, (float)u0 - jit,
				if2_hz, cfo_init_hz, nprb2, ws->ref, ws->kpos, ws->h2[m]);
		float s1r = 0.0f, s1i = 0.0f, s2r = 0.0f, s2i = 0.0f;
		for (int i = 0; i < n1; i++) { s1r += ws->h1[m][2 * i]; s1i += ws->h1[m][2 * i + 1]; }
		for (int i = 0; i < n2; i++) { s2r += ws->h2[m][2 * i]; s2i += ws->h2[m][2 * i + 1]; }
		const float m1 = sqrtf(s1r * s1r + s1i * s1i) + 1e-12f;
		const float m2 = sqrtf(s2r * s2r + s2i * s2i) + 1e-12f;
		const float p1 = atan2f(s1i, s1r), p2 = atan2f(s2i, s2r);
		float d12 = p2 - p1;
		if (d12 > (float)NR_PI) d12 -= NR_TWO_PI;
		if (d12 < -(float)NR_PI) d12 += NR_TWO_PI;
		dphi12[m] = d12;
		if (m > 0U) {
			float da1 = p1 - prev_p1, da2 = p2 - prev_p2, dd = d12 - prev_d12;
			if (da1 > (float)NR_PI) da1 -= NR_TWO_PI;
			if (da1 < -(float)NR_PI) da1 += NR_TWO_PI;
			if (da2 > (float)NR_PI) da2 -= NR_TWO_PI;
			if (da2 < -(float)NR_PI) da2 += NR_TWO_PI;
			if (dd > (float)NR_PI) dd -= NR_TWO_PI;
			if (dd < -(float)NR_PI) dd += NR_TWO_PI;
			dp1_sum += da1; dp2_sum += da2; dd12_sum += dd;
		}
		prev_p1 = p1; prev_p2 = p2; prev_d12 = d12;
		const float c1 = s1r / m1, sn1 = -s1i / m1, c2 = s2r / m2, sn2 = -s2i / m2;
		for (int i = 0; i < n1; i++) {
			const float yr = ws->h1[m][2 * i] * c1 - ws->h1[m][2 * i + 1] * sn1;
			const float yi = ws->h1[m][2 * i] * sn1 + ws->h1[m][2 * i + 1] * c1;
			ws->h1_avg[2 * i] += yr; ws->h1_avg[2 * i + 1] += yi;
			inc1 += yr * yr + yi * yi;
		}
		for (int i = 0; i < n2; i++) {
			const float yr = ws->h2[m][2 * i] * c2 - ws->h2[m][2 * i + 1] * sn2;
			const float yi = ws->h2[m][2 * i] * sn2 + ws->h2[m][2 * i + 1] * c2;
			ws->h2_avg[2 * i] += yr; ws->h2_avg[2 * i + 1] += yi;
			inc2 += yr * yr + yi * yi;
		}
	}
	float coh_p1 = 0.0f, coh_p2 = 0.0f;
	for (int i = 0; i < n1; i++) {
		ws->h1_avg[2 * i] /= (float)M; ws->h1_avg[2 * i + 1] /= (float)M;
		coh_p1 += ws->h1_avg[2 * i] * ws->h1_avg[2 * i] + ws->h1_avg[2 * i + 1] * ws->h1_avg[2 * i + 1];
	}
	for (int i = 0; i < n2; i++) {
		ws->h2_avg[2 * i] /= (float)M; ws->h2_avg[2 * i + 1] /= (float)M;
		coh_p2 += ws->h2_avg[2 * i] * ws->h2_avg[2 * i] + ws->h2_avg[2 * i + 1] * ws->h2_avg[2 * i + 1];
	}
	if (inc1 <= 1e-12f || inc2 <= 1e-12f || coh_p1 <= 1e-15f || coh_p2 <= 1e-15f) {
		res->coh1_db = -90.0f;
		res->coh2_db = -90.0f;
		res->xcoh_db = -90.0f;
		res->xcoh_valid = false;
		res->snr1_db = -99.0f;
		res->snr2_db = -99.0f;
		res->sync_dt_ns = 0.0f;
		res->dual_lock = false;
		for (int t = 0; t < NORADAR_AP_TAPS; t++) {
			res->dirty_db[t] = -45.0f;
			res->clean_db[t] = -45.0f;
		}
		res->ok = true;
		return true;
	}
	res->coh1_db = clamp_finite_db(10.0f * log10f((coh_p1 * (float)M) / (inc1 / (float)M + 1e-15f) + 1e-9f));
	res->coh2_db = clamp_finite_db(10.0f * log10f((coh_p2 * (float)M) / (inc2 / (float)M + 1e-15f) + 1e-9f));
	res->cfo1_hz = cfo_init_hz + (dp1_sum / (float)(M - 1U)) * prf_hz / NR_TWO_PI;
	res->cfo2_hz = cfo_init_hz + (dp2_sum / (float)(M - 1U)) * prf_hz / NR_TWO_PI;
	res->delta_ppb = (res->cfo2_hz - res->cfo1_hz) * 1e9f / 2147.5e6f;

	/* Cross-carrier coherence (RX LO phase cancels 1:1 in dphi12!). */
	const float dw = dd12_sum / (float)(M - 1U);
	float xr = 0.0f, xi = 0.0f;
	for (uint16_t m = 0U; m < M; m++) {
		const float a = dphi12[m] - dw * (float)m;
		xr += cosf(a); xi += sinf(a);
	}
	const float xc_mag2 = (xr * xr + xi * xi) / ((float)M * (float)M);
	res->xcoh_db = clamp_finite_db(10.0f * log10f((float)M * xc_mag2 + 1e-9f));
	res->xcoh_valid = (res->coh1_db >= 6.0f && res->coh2_db >= 6.0f);

	const float tau1_ns = est_delay_ns_90k(ws->h1_avg, n1);
	const float tau2_ns = est_delay_ns_90k(ws->h2_avg, n2);
	res->sync_dt_ns = isfinite(tau2_ns - tau1_ns) ? (tau2_ns - tau1_ns) : 0.0f;

	/* Jointly phase-referenced Carrier 1 (using Carrier 2's RX LO phase p2 - dw*m)
	 * preserves exact inter-carrier multipath phase -2*pi*f_abs*tau when xcoh >= 14 dB. */
	memset(ws->h1_joint, 0, (size_t)(2 * n1) * sizeof(float));
	for (uint16_t m = 0U; m < M; m++) {
		float s2r = 0.0f, s2i = 0.0f;
		for (int i = 0; i < n2; i++) { s2r += ws->h2[m][2 * i]; s2i += ws->h2[m][2 * i + 1]; }
		const float p2_m = atan2f(s2i, s2r);
		const float ref_ang = -(p2_m - dw * (float)m);
		const float cr = cosf(ref_ang), ci = sinf(ref_ang);
		for (int i = 0; i < n1; i++) {
			const float hr = ws->h1[m][2 * i], hi = ws->h1[m][2 * i + 1];
			ws->h1_joint[2 * i] += hr * cr - hi * ci;
			ws->h1_joint[2 * i + 1] += hr * ci + hi * cr;
		}
	}
	for (int i = 0; i < n1; i++) {
		ws->h1_joint[2 * i] /= (float)M;
		ws->h1_joint[2 * i + 1] /= (float)M;
	}

	/* Find common direct-path delay d0 on Carrier 2 (DC-centered at bin 0). */
	const int mask = NORADAR_AP_IFFT_N - 1;
	gen_crs_port(0, 0, 0, pci2, nprb2, ws->gold, ws->ref, ws->kpos);
	memset(ws->grid, 0, sizeof(ws->grid));
	place_subband_15k(ws->grid, NULL, ws->h2_avg, nprb2, 0, ws->kpos);
	noradar_fft_radix2(ws->grid, NORADAR_AP_IFFT_N, +1);
	int d0 = 0;
	float dp2_max = 0.0f;
	for (int d = 0; d < NORADAR_AP_IFFT_N; d++) {
		const float p = ws->grid[2 * d] * ws->grid[2 * d] + ws->grid[2 * d + 1] * ws->grid[2 * d + 1];
		if (p > dp2_max) {
			dp2_max = p;
			d0 = d;
		}
	}
	/* Parabolic sub-bin refinement around d0. */
	const float pm = sqrtf(ws->grid[2 * ((d0 - 1) & mask)] * ws->grid[2 * ((d0 - 1) & mask)] +
			       ws->grid[2 * ((d0 - 1) & mask) + 1] * ws->grid[2 * ((d0 - 1) & mask) + 1]);
	const float pc = sqrtf(dp2_max);
	const float pp = sqrtf(ws->grid[2 * ((d0 + 1) & mask)] * ws->grid[2 * ((d0 + 1) & mask)] +
			       ws->grid[2 * ((d0 + 1) & mask) + 1] * ws->grid[2 * ((d0 + 1) & mask) + 1]);
	const float denom_p = pm - 2.0f * pc + pp;
	const float frac_d = (fabsf(denom_p) > 1e-12f) ? (0.5f * (pm - pp) / denom_p) : 0.0f;
	const int sd0 = (d0 <= NORADAR_AP_IFFT_N / 2) ? d0 : (d0 - NORADAR_AP_IFFT_N);
	const float d0_exact = (float)sd0 + ((frac_d > -0.5f && frac_d < 0.5f) ? frac_d : 0.0f);
	float ttail = 0.0f;
	for (int t = 0; t < NORADAR_AP_TAPS; t++) {
		const int bi = (d0 + t) & mask;
		ws->single_p[t] = ws->grid[2 * bi] * ws->grid[2 * bi] + ws->grid[2 * bi + 1] * ws->grid[2 * bi + 1];
		if (t >= NORADAR_AP_TAPS - 8) ttail += ws->single_p[t];
	}
	res->snr2_db = (dp2_max > 1e-15f)
			       ? clamp_finite_db(10.0f * log10f(dp2_max / (ttail / 8.0f + 1e-15f)))
			       : -99.0f;
	res->fwhm_single_m = measure_fwhm_m(ws->single_p, NORADAR_AP_TAPS, res->range_res_m);

	/* Estimate snr1_db on Carrier 1 around its own direct-path peak. */
	gen_crs_port(0, 0, 0, pci1, nprb1, ws->gold, ws->ref, ws->kpos);
	memset(ws->grid, 0, sizeof(ws->grid));
	place_subband_15k(ws->grid, NULL, ws->h1_avg, nprb1, 0, ws->kpos);
	noradar_fft_radix2(ws->grid, NORADAR_AP_IFFT_N, +1);
	int d1 = 0;
	float dp1_max = 0.0f, t1tail = 0.0f;
	for (int d = 0; d < NORADAR_AP_IFFT_N; d++) {
		const float p = ws->grid[2 * d] * ws->grid[2 * d] + ws->grid[2 * d + 1] * ws->grid[2 * d + 1];
		if (p > dp1_max) { dp1_max = p; d1 = d; }
	}
	for (int t = NORADAR_AP_TAPS - 8; t < NORADAR_AP_TAPS; t++) {
		const int bi = (d1 + t) & mask;
		t1tail += ws->grid[2 * bi] * ws->grid[2 * bi] + ws->grid[2 * bi + 1] * ws->grid[2 * bi + 1];
	}
	res->snr1_db = (dp1_max > 1e-15f)
			       ? clamp_finite_db(10.0f * log10f(dp1_max / (t1tail / 8.0f + 1e-15f)))
			       : -99.0f;
	res->dual_lock = (res->xcoh_valid && res->coh1_db >= 8.0f && res->coh2_db >= 8.0f &&
			  res->snr1_db >= 5.5f && res->snr2_db >= 5.5f);

	/* Use joint-phase Carrier 1 when phase-coherent (xcoh >= 14 dB); remove common tau0. */
	const float tau0_s = d0_exact / ((float)NORADAR_AP_IFFT_N * 15000.0f);
	float *use_h1 = (res->xcoh_db >= 14.0f) ? ws->h1_joint : ws->h1_avg;
	const float rms2 = sqrtf(coh_p2 / (float)n2) + 1e-12f;
	const float rms1 = (res->xcoh_db >= 14.0f) ? rms2 : (sqrtf(coh_p1 / (float)n1) + 1e-12f);
	const int hsc1 = 3 * nprb1, hsc2 = 3 * nprb2;
	gen_crs_port(0, 0, 0, pci1, nprb1, ws->gold, ws->ref, ws->kpos);
	for (int i = 0; i < n1; i++) {
		const int sc = (ws->kpos[i] < hsc1) ? (ws->kpos[i] - hsc1) : (ws->kpos[i] - hsc1 + 1);
		const float abs_f = if1_hz + (float)sc * 15000.0f;
		const float ang = NR_TWO_PI * abs_f * tau0_s;
		const float c = cosf(ang), s = sinf(ang);
		const float r = use_h1[2 * i] / rms1, im = use_h1[2 * i + 1] / rms1;
		use_h1[2 * i] = r * c - im * s;
		use_h1[2 * i + 1] = r * s + im * c;
	}
	gen_crs_port(0, 0, 0, pci2, nprb2, ws->gold, ws->ref, ws->kpos);
	for (int i = 0; i < n2; i++) {
		const int sc = (ws->kpos[i] < hsc2) ? (ws->kpos[i] - hsc2) : (ws->kpos[i] - hsc2 + 1);
		const float abs_f = if2_hz + (float)sc * 15000.0f;
		const float ang = NR_TWO_PI * abs_f * tau0_s;
		const float c = cosf(ang), s = sinf(ang);
		const float r = ws->h2_avg[2 * i] / rms2, im = ws->h2_avg[2 * i + 1] / rms2;
		ws->h2_avg[2 * i] = r * c - im * s;
		ws->h2_avg[2 * i + 1] = r * s + im * c;
	}
	(void)remove_delay_ramp;
	const int c1_bin = ((int)lrintf(if1_hz / 15000.0f)) & mask;
	const int c2_bin = ((int)lrintf(if2_hz / 15000.0f)) & mask;
	memset(ws->grid, 0, sizeof(ws->grid));
	memset(ws->psf, 0, sizeof(ws->psf));
	gen_crs_port(0, 0, 0, pci1, nprb1, ws->gold, ws->ref, ws->kpos);
	place_subband_15k(ws->grid, ws->psf, use_h1, nprb1, c1_bin, ws->kpos);
	gen_crs_port(0, 0, 0, pci2, nprb2, ws->gold, ws->ref, ws->kpos);
	place_subband_15k(ws->grid, ws->psf, ws->h2_avg, nprb2, c2_bin, ws->kpos);
	noradar_fft_radix2(ws->grid, NORADAR_AP_IFFT_N, +1);
	noradar_fft_radix2(ws->psf, NORADAR_AP_IFFT_N, +1);
	memcpy(ws->dirty, ws->grid, sizeof(ws->dirty));
	const float b_total = fabsf(if2_hz - if1_hz) + 0.5f * ((float)nprb1 + (float)nprb2) * 180000.0f;
	run_clean_1d(ws, b_total, res->range_res_m, res);
	res->ok = true;
	return true;
}

#ifndef NORADAR_RX_ONLY
void noradar_synth_dual80_cpi(noradar_ap_pulse_t *pulses, uint16_t n_pulses,
			      int pci, int nprb1, float if1_hz,
			      int nprb2, float if2_hz, float prf_hz,
			      const float *path_m, const float *path_amp, int n_paths,
			      float sync_dt_ns, float noise_sigma,
			      bool random_lo_phase, uint32_t *seed)
{
	static float sr[NORADAR_AP_S0_LEN], si[NORADAR_AP_S0_LEN];
	static float gold[2 * (110 + NORADAR_MAX_CRS)];
	static float ref[2 * NORADAR_MAX_CRS];
	static int kp[NORADAR_MAX_CRS];
	const int len = (int)NORADAR_SYM_U_80M;
	(void)prf_hz;
	for (uint16_t m = 0U; m < n_pulses; m++) {
		memset(sr, 0, sizeof(sr));
		memset(si, 0, sizeof(si));
		const int ns = (m & 1U) ? 10 : 0;
		const float lo_phi = random_lo_phase ? (NR_TWO_PI * (float)(pb_rng(seed) & 0xFFFFU) / 65536.0f) : 0.0f;
		const float lr = cosf(lo_phi), li = sinf(lo_phi);
		const int prbs[2] = { nprb1, nprb2 };
		const float ifs[2] = { if1_hz, if2_hz };
		for (int c = 0; c < 2; c++) {
			const int n_crs = 2 * prbs[c];
			const int half_sc = 3 * prbs[c];
			const float extra_tau = (c == 1) ? (sync_dt_ns * 1e-9f) : 0.0f;
			gen_crs_port(ns, 0, 0, pci, prbs[c], gold, ref, kp);
			for (int i = 0; i < n_crs; i++) {
				const int sc = (kp[i] < half_sc) ? (kp[i] - half_sc) : (kp[i] - half_sc + 1);
				const float sc_f = (float)sc * 15000.0f;
				const float abs_f = ifs[c] + sc_f;
				float hr = 0.0f, hi = 0.0f;
				for (int q = 0; q < n_paths; q++) {
					const float ph = -NR_TWO_PI * abs_f * (path_m[q] / NORADAR_LIGHT_M_S);
					hr += path_amp[q] * cosf(ph);
					hi += path_amp[q] * sinf(ph);
				}
				const float tau_ph = -NR_TWO_PI * sc_f * extra_tau;
				const float tr = cosf(tau_ph), ti = sinf(tau_ph);
				const float hr2 = hr * tr - hi * ti, hi2 = hr * ti + hi * tr;
				const float ar = ref[2 * i] * hr2 - ref[2 * i + 1] * hi2;
				const float ai = ref[2 * i] * hi2 + ref[2 * i + 1] * hr2;
				const float xr = ar * lr - ai * li, xi = ar * li + ai * lr;
				const float w = NR_TWO_PI * abs_f / NORADAR_FS_80M;
				const float cw = cosf(w), sw = sinf(w);
				float pr = cosf(-416.0f * w), pi = sinf(-416.0f * w);
				for (int t = -416; t < len; t++) {
					const int idx = (int)NORADAR_LEAD_80M + t;
					sr[idx] += xr * pr - xi * pi;
					si[idx] += xr * pi + xi * pr;
					const float npr = pr * cw - pi * sw;
					pi = pr * sw + pi * cw;
					pr = npr;
				}
			}
		}
		for (uint32_t k = 0U; k < NORADAR_AP_S0_LEN; k++) {
			pulses[m].s0[k] = pb_pack(sr[k] + noise_sigma * pb_randn(seed),
						  si[k] + noise_sigma * pb_randn(seed));
		}
		pulses[m].timing_err_cyc = 0;
	}
}
#endif /* NORADAR_RX_ONLY */
