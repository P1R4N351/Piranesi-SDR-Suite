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
