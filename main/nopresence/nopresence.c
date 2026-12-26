/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoPresence v1.0.0 — Raw-IQ 40/80 MS/s blind IEEE 802.11 OFDM passive Wi-Fi
 * human presence, motion & Lomb-Scargle micro-Doppler radar.
 * Strictly receive-only. Zero MAC/BSSID/SSID/payload extraction. Zero malloc.
 * Zero global mutable state. NASA Power-of-Ten compliant (all fns <= 60 lines). */
#include "nopresence.h"

#include <math.h>
#include <string.h>

#define NP_TWO_PI       6.28318530717958647692f
#define NP_STF_D        16
#define NP_STF_W        64
#define NP_STF_THRESH   0.72f
#define NP_STF_PWR_MIN  (64.0f * (float)NP_STF_W)
#define NP_SNR_MIN_DB   6.0f
#define NP_GUARD_MIN    3.0f
#define NP_SMOOTH_MIN   0.45f
#define NP_CFO_PPM_MAX  80.0f
#define NP_CFO_PPM_TOL  3.5f
#define NP_COS_TOL      0.80f
#define NP_MIN_FRAMES   24
#define NP_MIN_DWELL_S  5.0f

/* IEEE 802.11-2020 Section 17.3.3.2 L-LTF BPSK sequence: k=-26..-1, +1..+26 */
static const int8_t k_ltf_neg[26] = {
	 1,  1, -1, -1,  1,  1, -1,  1, -1,  1,  1,  1,  1,
	 1,  1, -1, -1,  1,  1, -1,  1, -1,  1,  1,  1,  1
};
static const int8_t k_ltf_pos[26] = {
	 1, -1, -1,  1,  1, -1,  1, -1,  1, -1, -1, -1, -1,
	-1,  1,  1, -1, -1,  1, -1,  1, -1,  1,  1,  1,  1
};

/* exp(+j * 5*pi*n / 8) exact 16-entry LUT for +-25 MHz shift at 80 MS/s */
static const float k_mix80_re[16] = {
	 1.0000000f, -0.3826834f, -0.7071068f,  0.9238795f,
	-0.0000000f, -0.9238795f,  0.7071068f,  0.3826834f,
	-1.0000000f,  0.3826834f,  0.7071068f, -0.9238795f,
	 0.0000000f,  0.9238795f, -0.7071068f, -0.3826834f
};
static const float k_mix80_im[16] = {
	 0.0000000f,  0.9238795f, -0.7071068f, -0.3826834f,
	 1.0000000f, -0.3826834f, -0.7071068f,  0.9238795f,
	-0.0000000f, -0.9238795f,  0.7071068f,  0.3826834f,
	-1.0000000f,  0.3826834f,  0.7071068f, -0.9238795f
};

/* Exact esp_sdr_rx.h layout: 10-bit signed (-512..511), I in [19:10], Q in [9:0]. */
static inline int16_t unpack_i10(uint32_t w)
{
	return (int16_t)((int32_t)(w << 12) >> 22);
}

static inline int16_t unpack_q10(uint32_t w)
{
	return (int16_t)((int32_t)(w << 22) >> 22);
}

static inline int sc_to_bin(int idx)
{
	return (idx < 26) ? (38 + idx) : (1 + (idx - 26));
}

static inline int sc_to_k(int idx)
{
	return (idx < 26) ? (-26 + idx) : (1 + (idx - 26));
}

static inline int8_t sc_to_ltf(int idx)
{
	return (idx < 26) ? k_ltf_neg[idx] : k_ltf_pos[idx - 26];
}

const char *nopres_state_name(uint8_t state)
{
	switch (state) {
	case NOPRES_STATE_STATIC_EMPTY:        return "STATIC_EMPTY";
	case NOPRES_STATE_STATIONARY_PRESENCE: return "STATIONARY_PRESENCE";
	case NOPRES_STATE_ACTIVE_MOTION:       return "ACTIVE_MOTION";
	default:                               return "NO_SIGNAL";
	}
}

static void fft64(float *buf, int dir)
{
	int j = 0;
	for (int i = 0; i < 64; i++) {
		if (i < j) {
			const float tr = buf[2 * i], ti = buf[2 * i + 1];
			buf[2 * i] = buf[2 * j];
			buf[2 * i + 1] = buf[2 * j + 1];
			buf[2 * j] = tr;
			buf[2 * j + 1] = ti;
		}
		int m = 32;
		while (m >= 1 && j >= m) { j -= m; m >>= 1; }
		j += m;
	}
	for (int len = 2; len <= 64; len <<= 1) {
		const int half = len >> 1;
		const float ang = (float)dir * NP_TWO_PI / (float)len;
		const float wlr = cosf(ang), wli = sinf(ang);
		for (int i = 0; i < 64; i += len) {
			float wr = 1.0f, wi = 0.0f;
			for (int k = 0; k < half; k++) {
				const int a = 2 * (i + k), b = 2 * (i + k + half);
				const float vr = buf[b] * wr - buf[b + 1] * wi;
				const float vi = buf[b] * wi + buf[b + 1] * wr;
				buf[b] = buf[a] - vr;
				buf[b + 1] = buf[a + 1] - vi;
				buf[a] += vr;
				buf[a + 1] += vi;
				const float nwr = wr * wlr - wi * wli;
				wi = wr * wli + wi * wlr;
				wr = nwr;
			}
		}
	}
	if (dir < 0) return;
	for (int i = 0; i < 128; i++) buf[i] *= (1.0f / 64.0f);
}

void nopres_init(nopres_ws_t *ws)
{
	if (!ws) return;
	memset(ws, 0, sizeof(*ws));
	for (int i = 0; i < NOPRES_SUBCARRIERS; i++) {
		const int b = sc_to_bin(i);
		ws->ltf_ref[2 * b] = (float)sc_to_ltf(i);
	}
	fft64(ws->ltf_ref, 1);
	float e = 0.0f;
	for (int i = 0; i < 64; i++) {
		e += ws->ltf_ref[2 * i] * ws->ltf_ref[2 * i] +
		     ws->ltf_ref[2 * i + 1] * ws->ltf_ref[2 * i + 1];
	}
	const float inv = (e > 1e-12f) ? (1.0f / sqrtf(e)) : 1.0f;
	for (int i = 0; i < 128; i++) ws->ltf_ref[i] *= inv;
}

static void stf_sum_window(const float *iq, int n, float *pr, float *pi, float *rw)
{
	float r = 0.0f, im = 0.0f, pw = 0.0f;
	for (int m = 0; m < NP_STF_W; m++) {
		const int a = 2 * (n + m), b = 2 * (n + m + NP_STF_D);
		r += iq[a] * iq[b] + iq[a + 1] * iq[b + 1];
		im += iq[a] * iq[b + 1] - iq[a + 1] * iq[b];
		pw += iq[b] * iq[b] + iq[b + 1] * iq[b + 1];
	}
	*pr = r; *pi = im; *rw = pw;
}

static void stf_slide_one(const float *iq, int n, float *pr, float *pi, float *rw)
{
	const int ao = 2 * n, bo = 2 * (n + NP_STF_D);
	const int an = 2 * (n + NP_STF_W), bn = 2 * (n + NP_STF_W + NP_STF_D);
	*pr += (iq[an] * iq[bn] + iq[an + 1] * iq[bn + 1]) -
	       (iq[ao] * iq[bo] + iq[ao + 1] * iq[bo + 1]);
	*pi += (iq[an] * iq[bn + 1] - iq[an + 1] * iq[bn]) -
	       (iq[ao] * iq[bo + 1] - iq[ao + 1] * iq[bo]);
	*rw += (iq[bn] * iq[bn] + iq[bn + 1] * iq[bn + 1]) -
	       (iq[bo] * iq[bo] + iq[bo + 1] * iq[bo + 1]);
}

static int find_stf_peak(const float *iq, int n20, int start, float *metric_out,
			 float *cfo_coarse_out, float *rms_out)
{
	const int limit = n20 - 280;
	if (start >= limit) return -1;
	float pr = 0.0f, pi = 0.0f, rw = 0.0f;
	for (int n = start; n < limit; n++) {
		if (((n - start) & 511) == 0) stf_sum_window(iq, n, &pr, &pi, &rw);
		else stf_slide_one(iq, n - 1, &pr, &pi, &rw);
		if (rw < NP_STF_PWR_MIN) continue;
		const float met = (pr * pr + pi * pi) / (rw * rw + 1e-6f);
		if (met < NP_STF_THRESH) continue;
		int best_n = n;
		float best_m = met, best_pr = pr, best_pi = pi, best_rw = rw;
		for (int d = 1; d <= 48 && n + d < limit; d++) {
			stf_slide_one(iq, n + d - 1, &pr, &pi, &rw);
			if (rw < NP_STF_PWR_MIN) continue;
			const float tm = (pr * pr + pi * pi) / (rw * rw + 1e-6f);
			if (tm > best_m) {
				best_n = n + d; best_m = tm;
				best_pr = pr; best_pi = pi; best_rw = rw;
			}
		}
		*metric_out = best_m;
		*cfo_coarse_out = atan2f(best_pi, best_pr) * (20.0e6f / (NP_TWO_PI * (float)NP_STF_D));
		*rms_out = sqrtf(best_rw / (float)NP_STF_W);
		return best_n;
	}
	return -1;
}

static int find_ltf_start(const float *iq, int n20, int n_stf, float cfo_coarse,
			  const float *ltf_ref)
{
	const float w = -NP_TWO_PI * cfo_coarse / 20.0e6f;
	const float cw = cosf(w), sw = sinf(w);
	float dcs = cosf(64.0f * w), dsn = sinf(64.0f * w);
	const int d_lo = n_stf + 40;
	const int d_hi_raw = n_stf + 220;
	const int d_hi = (d_hi_raw < n20 - 128) ? d_hi_raw : (n20 - 128);
	int best_d = -1;
	float best_c = -1.0f;
	float bcs = cosf(w * (float)(d_lo - n_stf));
	float bsn = sinf(w * (float)(d_lo - n_stf));
	for (int d = d_lo; d <= d_hi; d++) {
		float c1r = 0.0f, c1i = 0.0f, c2r = 0.0f, c2i = 0.0f;
		float cs1 = bcs, sn1 = bsn;
		float cs2 = bcs * dcs - bsn * dsn;
		float sn2 = bcs * dsn + bsn * dcs;
		for (int m = 0; m < 64; m++) {
			const int a1 = 2 * (d + m), a2 = 2 * (d + 64 + m);
			const float y1r = iq[a1] * cs1 - iq[a1 + 1] * sn1;
			const float y1i = iq[a1] * sn1 + iq[a1 + 1] * cs1;
			const float y2r = iq[a2] * cs2 - iq[a2 + 1] * sn2;
			const float y2i = iq[a2] * sn2 + iq[a2 + 1] * cs2;
			const float rr = ltf_ref[2 * m], ri = ltf_ref[2 * m + 1];
			c1r += y1r * rr + y1i * ri; c1i += y1i * rr - y1r * ri;
			c2r += y2r * rr + y2i * ri; c2i += y2i * rr - y2r * ri;
			const float nc1 = cs1 * cw - sn1 * sw; sn1 = cs1 * sw + sn1 * cw; cs1 = nc1;
			const float nc2 = cs2 * cw - sn2 * sw; sn2 = cs2 * sw + sn2 * cw; cs2 = nc2;
		}
		const float score = sqrtf(c1r * c1r + c1i * c1i) + sqrtf(c2r * c2r + c2i * c2i);
		if (score > best_c) { best_c = score; best_d = d; }
		const float nb = bcs * cw - bsn * sw; bsn = bcs * sw + bsn * cw; bcs = nb;
	}
	return best_d;
}

static float estimate_ltf_fine_cfo(const float *iq, int d1, float wc)
{
	float pr = 0.0f, pi = 0.0f;
	for (int m = 0; m < 64; m++) {
		const float a1 = wc * (float)m, a2 = wc * (float)(m + 64);
		const float c1 = cosf(a1), s1 = sinf(a1), c2 = cosf(a2), s2 = sinf(a2);
		const int i1 = 2 * (d1 + m), i2 = 2 * (d1 + 64 + m);
		const float x1r = iq[i1] * c1 - iq[i1 + 1] * s1;
		const float x1i = iq[i1] * s1 + iq[i1 + 1] * c1;
		const float x2r = iq[i2] * c2 - iq[i2 + 1] * s2;
		const float x2i = iq[i2] * s2 + iq[i2 + 1] * c2;
		pr += x1r * x2r + x1i * x2i;
		pi += x1r * x2i - x1i * x2r;
	}
	return atan2f(pi, pr) * (20.0e6f / (NP_TWO_PI * 64.0f));
}

static bool verify_and_extract_ltf(const float *iq, int d1, float cfo_coarse,
				   nopres_ws_t *ws, nopres_frame_t *out)
{
	const float cfo_fine = estimate_ltf_fine_cfo(iq, d1, -NP_TWO_PI * cfo_coarse / 20.0e6f);
	const float wt = -NP_TWO_PI * (cfo_coarse + cfo_fine) / 20.0e6f;
	float y1[128], y2[128];
	for (int m = 0; m < 64; m++) {
		const float a1 = wt * (float)m, a2 = wt * (float)(m + 64);
		const float c1 = cosf(a1), s1 = sinf(a1), c2 = cosf(a2), s2 = sinf(a2);
		const int i1 = 2 * (d1 + m), i2 = 2 * (d1 + 64 + m);
		y1[2 * m] = iq[i1] * c1 - iq[i1 + 1] * s1;
		y1[2 * m + 1] = iq[i1] * s1 + iq[i1 + 1] * c1;
		y2[2 * m] = iq[i2] * c2 - iq[i2 + 1] * s2;
		y2[2 * m + 1] = iq[i2] * s2 + iq[i2 + 1] * c2;
	}
	memcpy(ws->fft_buf, y1, sizeof(y1)); fft64(ws->fft_buf, -1); memcpy(y1, ws->fft_buf, sizeof(y1));
	memcpy(ws->fft_buf, y2, sizeof(y2)); fft64(ws->fft_buf, -1); memcpy(y2, ws->fft_buf, sizeof(y2));
	float sig_e = 0.0f, noi_e = 0.0f, grd_e = 0.0f;
	for (int i = 0; i < NOPRES_SUBCARRIERS; i++) {
		const int b = sc_to_bin(i);
		const float sgn = (float)sc_to_ltf(i);
		const float hr = 0.5f * (y1[2 * b] + y2[2 * b]) * sgn;
		const float hi = 0.5f * (y1[2 * b + 1] + y2[2 * b + 1]) * sgn;
		const float dr = y1[2 * b] - y2[2 * b], di = y1[2 * b + 1] - y2[2 * b + 1];
		out->h_re[i] = hr; out->h_im[i] = hi;
		sig_e += hr * hr + hi * hi;
		noi_e += 0.5f * (dr * dr + di * di);
	}
	for (int b = 27; b <= 37; b++) {
		const float ar = 0.5f * (y1[2 * b] + y2[2 * b]);
		const float ai = 0.5f * (y1[2 * b + 1] + y2[2 * b + 1]);
		grd_e += ar * ar + ai * ai;
	}
	const float snr_db = 10.0f * log10f((sig_e + 1e-9f) / (noi_e + 1e-9f));
	const float grd_rat = (sig_e / 52.0f) / ((grd_e / 11.0f) + 1e-6f);
	float sm_r = 0.0f, sm_i = 0.0f;
	for (int i = 0; i < 25; i++) {
		sm_r += out->h_re[i + 1] * out->h_re[i] + out->h_im[i + 1] * out->h_im[i];
		sm_i += out->h_im[i + 1] * out->h_re[i] - out->h_re[i + 1] * out->h_im[i];
		sm_r += out->h_re[27 + i] * out->h_re[26 + i] + out->h_im[27 + i] * out->h_im[26 + i];
		sm_i += out->h_im[27 + i] * out->h_re[26 + i] - out->h_re[27 + i] * out->h_im[26 + i];
	}
	const float smooth = sqrtf(sm_r * sm_r + sm_i * sm_i) / (sig_e + 1e-9f);
	if (snr_db < NP_SNR_MIN_DB) { ws->diag_rej_snr++; return false; }
	if (grd_rat < NP_GUARD_MIN) { ws->diag_rej_grd++; return false; }
	if (smooth < NP_SMOOTH_MIN) { ws->diag_rej_sm++; return false; }
	out->cfo_hz = cfo_coarse + cfo_fine;
	out->snr_db = snr_db;
	out->ltf_smooth = smooth;
	return true;
}

static int scan_iq20_buffer(int n20, double t_s, uint32_t center_mhz, nopres_ws_t *ws,
			    nopres_frame_t *out_frames, int max_frames)
{
	int found = 0;
	int pos = 0;
	for (int iter = 0; iter < 64 && pos < n20 - 280; iter++) {
		float met = 0.0f, cfo_c = 0.0f, rms = 0.0f;
		const int n_stf = find_stf_peak(ws->iq20, n20, pos, &met, &cfo_c, &rms);
		if (n_stf < 0) break;
		ws->diag_stf++;
		const int d1 = find_ltf_start(ws->iq20, n20, n_stf, cfo_c, ws->ltf_ref);
		if (d1 < 0 || d1 + 128 > n20) break;
		nopres_frame_t fr;
		memset(&fr, 0, sizeof(fr));
		if (verify_and_extract_ltf(ws->iq20, d1, cfo_c, ws, &fr)) {
			fr.t_s = t_s + (double)d1 / 20.0e6;
			fr.cfo_ppm = (center_mhz > 0u) ? (fr.cfo_hz / ((float)center_mhz)) : 0.0f;
			if (fabsf(fr.cfo_ppm) > NP_CFO_PPM_MAX) { pos = n_stf + 64; continue; }
			fr.stf_metric = met;
			fr.rms_lsb = rms;
			if (out_frames && found < max_frames) out_frames[found] = fr;
			found++;
			pos = d1 + 256;
		} else {
			pos = n_stf + 64;
		}
	}
	return found;
}

int nopres_scan_40m(const uint32_t *words, size_t n_words, double t_s,
		    uint32_t center_mhz, nopres_ws_t *ws,
		    nopres_frame_t *out_frames, int max_frames)
{
	if (!words || !ws || n_words < 640u) return 0;
	size_t n20_sz = n_words / 2u;
	if (n20_sz > (size_t)NOPRES_MAX_IQ20) n20_sz = (size_t)NOPRES_MAX_IQ20;
	const size_t use_w = n20_sz * 2u;
	float si = 0.0f, sq = 0.0f;
	for (size_t i = 0u; i < use_w; i++) {
		si += (float)unpack_i10(words[i]);
		sq += (float)unpack_q10(words[i]);
	}
	const float mi = si / (float)use_w, mq = sq / (float)use_w;
	for (size_t m = 0u; m < n20_sz; m++) {
		const uint32_t w0 = words[2u * m], w1 = words[2u * m + 1u];
		ws->iq20[2u * m] = 0.5f * ((float)unpack_i10(w0) + (float)unpack_i10(w1)) - mi;
		ws->iq20[2u * m + 1u] = 0.5f * ((float)unpack_q10(w0) + (float)unpack_q10(w1)) - mq;
	}
	return scan_iq20_buffer((int)n20_sz, t_s, center_mhz, ws, out_frames, max_frames);
}

static float tri_channel_mix_decim(const uint32_t *words, size_t n20_sz,
				   float mi, float mq, int ch_idx, float *iq20)
{
	const int sign = (ch_idx == 0) ? 1 : (ch_idx == 2) ? -1 : 0;
	float pwr = 0.0f;
	for (size_t m = 0u; m < n20_sz; m++) {
		float sr = 0.0f, si = 0.0f;
		for (size_t r = 0u; r < 4u; r++) {
			const size_t idx = 4u * m + r;
			const float xr = (float)unpack_i10(words[idx]) - mi;
			const float xi = (float)unpack_q10(words[idx]) - mq;
			if (sign == 0) {
				sr += xr; si += xi;
			} else {
				const float mr = k_mix80_re[idx & 15u];
				const float mim = (float)sign * k_mix80_im[idx & 15u];
				sr += xr * mr - xi * mim;
				si += xr * mim + xi * mr;
			}
		}
		const float yr = 0.25f * sr, yi = 0.25f * si;
		iq20[2u * m] = yr;
		iq20[2u * m + 1u] = yi;
		pwr += yr * yr + yi * yi;
	}
	const float mean_p = pwr / (float)n20_sz;
	return 10.0f * log10f((mean_p + 1e-6f) / (512.0f * 512.0f));
}

void nopres_scan_tri80m(const uint32_t *words, size_t n_words,
			nopres_ws_t *ws, float out_db[NOPRES_TRI_CH],
			uint16_t out_hits[NOPRES_TRI_CH])
{
	static const uint32_t ch_mhz[NOPRES_TRI_CH] = { 2412u, 2437u, 2462u };
	if (out_db) { out_db[0] = -96.0f; out_db[1] = -96.0f; out_db[2] = -96.0f; }
	if (out_hits) { out_hits[0] = 0u; out_hits[1] = 0u; out_hits[2] = 0u; }
	if (!words || !ws || n_words < 1600u) return;
	size_t n20_sz = n_words / 4u;
	if (n20_sz > 11520u) n20_sz = 11520u;
	const size_t use_w = n20_sz * 4u;
	float si = 0.0f, sq = 0.0f;
	for (size_t i = 0u; i < use_w; i++) {
		si += (float)unpack_i10(words[i]);
		sq += (float)unpack_q10(words[i]);
	}
	const float mi = si / (float)use_w, mq = sq / (float)use_w;
	for (int c = 0; c < NOPRES_TRI_CH; c++) {
		const float db = tri_channel_mix_decim(words, n20_sz, mi, mq, c, ws->iq20);
		if (out_db) out_db[c] = db;
		const int h = scan_iq20_buffer((int)n20_sz, 0.0, ch_mhz[c], ws, NULL, 0);
		if (out_hits) out_hits[c] = (uint16_t)((h > 0) ? h : 0);
	}
}

static void normalize_remove_slope(const nopres_frame_t *f, float u_re[52], float u_im[52],
				   float mag[52])
{
	float sr = 0.0f, si = 0.0f;
	for (int i = 0; i < 25; i++) {
		sr += f->h_re[i + 1] * f->h_re[i] + f->h_im[i + 1] * f->h_im[i];
		si += f->h_im[i + 1] * f->h_re[i] - f->h_re[i + 1] * f->h_im[i];
		sr += f->h_re[27 + i] * f->h_re[26 + i] + f->h_im[27 + i] * f->h_im[26 + i];
		si += f->h_im[27 + i] * f->h_re[26 + i] - f->h_re[27 + i] * f->h_im[26 + i];
	}
	const float alpha = atan2f(si, sr);
	float e = 0.0f;
	for (int i = 0; i < NOPRES_SUBCARRIERS; i++) {
		const float ang = -alpha * (float)sc_to_k(i);
		const float cs = cosf(ang), sn = sinf(ang);
		u_re[i] = f->h_re[i] * cs - f->h_im[i] * sn;
		u_im[i] = f->h_re[i] * sn + f->h_im[i] * cs;
		mag[i] = sqrtf(f->h_re[i] * f->h_re[i] + f->h_im[i] * f->h_im[i]);
		e += mag[i] * mag[i];
	}
	const float inv = (e > 1e-12f) ? (1.0f / sqrtf(e)) : 1.0f;
	for (int i = 0; i < NOPRES_SUBCARRIERS; i++) {
		u_re[i] *= inv; u_im[i] *= inv; mag[i] *= inv;
	}
}

static int find_or_create_link(nopres_ws_t *ws, const nopres_frame_t *f,
			       const float mag[52])
{
	int best_lk = -1;
	float best_diff = 999.0f;
	for (int l = 0; l < (int)ws->n_links; l++) {
		const nopres_link_t *lk = &ws->links[l];
		if (!lk->active) continue;
		const float dcfo = fabsf(f->cfo_ppm - lk->cfo_ppm);
		if (dcfo > NP_CFO_PPM_TOL) continue;
		float cs = 0.0f;
		for (int i = 0; i < NOPRES_SUBCARRIERS; i++) cs += mag[i] * lk->tmpl_mag[i];
		if (cs >= NP_COS_TOL && dcfo < best_diff) { best_diff = dcfo; best_lk = l; }
	}
	if (best_lk < 0) {
		if (ws->n_links >= NOPRES_MAX_LINKS) return -1;
		best_lk = (int)ws->n_links++;
		nopres_link_t *nl = &ws->links[best_lk];
		memset(nl, 0, sizeof(*nl));
		nl->active = 1u;
		nl->cfo_ppm = f->cfo_ppm;
		memcpy(nl->tmpl_mag, mag, sizeof(nl->tmpl_mag));
		memcpy(nl->ref_re, ws->sc_tmp_re, sizeof(nl->ref_re));
		memcpy(nl->ref_im, ws->sc_tmp_im, sizeof(nl->ref_im));
	}
	return best_lk;
}

static void update_link_ema(nopres_link_t *lk, const nopres_frame_t *f)
{
	float re_n = 0.0f, tm_n = 0.0f;
	for (int i = 0; i < NOPRES_SUBCARRIERS; i++) {
		re_n += lk->ref_re[i] * lk->ref_re[i] + lk->ref_im[i] * lk->ref_im[i];
		tm_n += lk->tmpl_mag[i] * lk->tmpl_mag[i];
	}
	const float ire = (re_n > 1e-12f) ? (1.0f / sqrtf(re_n)) : 1.0f;
	const float itm = (tm_n > 1e-12f) ? (1.0f / sqrtf(tm_n)) : 1.0f;
	for (int i = 0; i < NOPRES_SUBCARRIERS; i++) {
		lk->ref_re[i] *= ire; lk->ref_im[i] *= ire; lk->tmpl_mag[i] *= itm;
	}
	lk->snr_db_avg = (lk->frames == 0u) ? f->snr_db
		: (lk->snr_db_avg + (f->snr_db - lk->snr_db_avg) / (float)(lk->frames + 1u));
	lk->cfo_ppm += (f->cfo_ppm - lk->cfo_ppm) / (float)(lk->frames + 1u);
	lk->frames++;
}

int nopres_ingest_frame(nopres_ws_t *ws, const nopres_frame_t *f)
{
	if (!ws || !f || ws->n_frames >= NOPRES_MAX_FRAMES) return -1;
	float mag[NOPRES_SUBCARRIERS];
	normalize_remove_slope(f, ws->sc_tmp_re, ws->sc_tmp_im, mag);
	const int best_lk = find_or_create_link(ws, f, mag);
	if (best_lk < 0) return -1;
	nopres_link_t *lk = &ws->links[best_lk];
	float pr = 0.0f, pi = 0.0f;
	for (int i = 0; i < NOPRES_SUBCARRIERS; i++) {
		pr += ws->sc_tmp_re[i] * lk->ref_re[i] + ws->sc_tmp_im[i] * lk->ref_im[i];
		pi += ws->sc_tmp_im[i] * lk->ref_re[i] - ws->sc_tmp_re[i] * lk->ref_im[i];
	}
	const float phi0 = atan2f(pi, pr);
	const float cs0 = cosf(-phi0), sn0 = sinf(-phi0);
	const int fi = (int)ws->n_frames++;
	ws->link_id[fi] = (uint8_t)best_lk;
	ws->ts_s[fi] = f->t_s;
	ws->snr_db[fi] = f->snr_db;
	for (int i = 0; i < NOPRES_SUBCARRIERS; i++) {
		const float ar = ws->sc_tmp_re[i] * cs0 - ws->sc_tmp_im[i] * sn0;
		const float ai = ws->sc_tmp_re[i] * sn0 + ws->sc_tmp_im[i] * cs0;
		ws->h_re[fi][i] = ar;
		ws->h_im[fi][i] = ai;
		ws->amp_raw[fi][i] = mag[i];
		lk->ref_re[i] = 0.98f * lk->ref_re[i] + 0.02f * ar;
		lk->ref_im[i] = 0.98f * lk->ref_im[i] + 0.02f * ai;
		lk->tmpl_mag[i] = 0.95f * lk->tmpl_mag[i] + 0.05f * mag[i];
	}
	update_link_ema(lk, f);
	return best_lk;
}

static float pca_power_iter(nopres_ws_t *ws, int n, float total_var, float *y_out)
{
	const float inv_n = 1.0f / (float)n;
	for (int i = 0; i < 104; i++) ws->vec_v[i] = 1.0f / sqrtf(104.0f);
	float lam = 0.0f;
	for (int it = 0; it < 12; it++) {
		memset(ws->vec_w, 0, sizeof(ws->vec_w));
		for (int k = 0; k < n; k++) {
			float dot = 0.0f;
			for (int i = 0; i < 52; i++) {
				dot += ws->res_re[k][i] * ws->vec_v[i] +
				       ws->res_im[k][i] * ws->vec_v[52 + i];
			}
			if (y_out) y_out[k] = dot;
			for (int i = 0; i < 52; i++) {
				ws->vec_w[i] += dot * ws->res_re[k][i];
				ws->vec_w[52 + i] += dot * ws->res_im[k][i];
			}
		}
		float wn = 0.0f;
		for (int i = 0; i < 104; i++) wn += ws->vec_w[i] * ws->vec_w[i];
		lam = sqrtf(wn) * inv_n;
		const float iw = (wn > 1e-18f) ? (1.0f / sqrtf(wn)) : 0.0f;
		for (int i = 0; i < 104; i++) ws->vec_v[i] = ws->vec_w[i] * iw;
	}
	return (total_var > 1e-12f) ? (lam / total_var) : 0.0f;
}

static void compute_stats_and_pca(nopres_ws_t *ws, int n, float *mag_out, float *std_out,
				  float *amp_cv, float *rms_diff, float *corr_drop,
				  float *eig_ratio, float *y_out)
{
	float mean_re[52] = { 0 }, mean_im[52] = { 0 }, m_amp[52] = { 0 };
	for (int k = 0; k < n; k++) {
		const int fi = (int)ws->dom_idx[k];
		for (int i = 0; i < 52; i++) {
			mean_re[i] += ws->h_re[fi][i];
			mean_im[i] += ws->h_im[fi][i];
			m_amp[i] += ws->amp_raw[fi][i];
		}
	}
	const float inv_n = 1.0f / (float)n;
	for (int i = 0; i < 52; i++) {
		mean_re[i] *= inv_n; mean_im[i] *= inv_n; m_amp[i] *= inv_n;
	}
	float cv_sum = 0.0f, total_var = 0.0f;
	for (int i = 0; i < 52; i++) {
		float va = 0.0f;
		for (int k = 0; k < n; k++) {
			const int fi = (int)ws->dom_idx[k];
			ws->res_re[k][i] = ws->h_re[fi][i] - mean_re[i];
			ws->res_im[k][i] = ws->h_im[fi][i] - mean_im[i];
			total_var += ws->res_re[k][i] * ws->res_re[k][i] +
				     ws->res_im[k][i] * ws->res_im[k][i];
			const float da = ws->amp_raw[fi][i] - m_amp[i];
			va += da * da;
		}
		const float sd = sqrtf(va * inv_n);
		if (mag_out) mag_out[i] = m_amp[i];
		if (std_out) std_out[i] = sd;
		cv_sum += sd / (m_amp[i] + 1e-6f);
	}
	*amp_cv = cv_sum / 52.0f;
	float d_sum = 0.0f, c_sum = 0.0f;
	for (int k = 1; k < n; k++) {
		const int f0 = (int)ws->dom_idx[k - 1], f1 = (int)ws->dom_idx[k];
		float ds = 0.0f, cr = 0.0f, ci = 0.0f;
		for (int i = 0; i < 52; i++) {
			const float dr = ws->h_re[f1][i] - ws->h_re[f0][i];
			const float di = ws->h_im[f1][i] - ws->h_im[f0][i];
			ds += dr * dr + di * di;
			cr += ws->h_re[f1][i] * ws->h_re[f0][i] + ws->h_im[f1][i] * ws->h_im[f0][i];
			ci += ws->h_im[f1][i] * ws->h_re[f0][i] - ws->h_re[f1][i] * ws->h_im[f0][i];
		}
		d_sum += sqrtf(ds);
		c_sum += sqrtf(cr * cr + ci * ci);
	}
	*rms_diff = (n > 1) ? (d_sum / (float)(n - 1)) : 0.0f;
	*corr_drop = (n > 1) ? (1.0f - (c_sum / (float)(n - 1))) : 0.0f;
	*eig_ratio = pca_power_iter(ws, n, total_var * inv_n, y_out);
}

static float compute_lomb_scargle(const float *t, const float *y, int n, float *psd,
				  float *sort_buf)
{
	float my = 0.0f;
	for (int k = 0; k < n; k++) my += y[k];
	my /= (float)n;
	float var = 0.0f;
	for (int k = 0; k < n; k++) var += (y[k] - my) * (y[k] - my);
	var /= (float)(n - 1);
	if (var < 1e-12f) {
		memset(psd, 0, (size_t)NOPRES_PSD_BINS * sizeof(float));
		return 0.0f;
	}
	for (int b = 0; b < NOPRES_PSD_BINS; b++) {
		const float w = NP_TWO_PI * (NOPRES_PSD_F0_HZ + (float)b * NOPRES_PSD_DF_HZ);
		float s2 = 0.0f, c2 = 0.0f;
		for (int k = 0; k < n; k++) {
			s2 += sinf(2.0f * w * t[k]);
			c2 += cosf(2.0f * w * t[k]);
		}
		const float tau = atan2f(s2, c2) / (2.0f * w);
		float yc = 0.0f, cc = 0.0f, ys = 0.0f, ss = 0.0f;
		for (int k = 0; k < n; k++) {
			const float a = w * (t[k] - tau);
			const float cs = cosf(a), sn = sinf(a), dy = y[k] - my;
			yc += dy * cs; cc += cs * cs;
			ys += dy * sn; ss += sn * sn;
		}
		const float p = 0.5f * ((yc * yc) / (cc + 1e-9f) + (ys * ys) / (ss + 1e-9f)) / var;
		psd[b] = p;
		sort_buf[b] = p;
	}
	for (int i = 1; i < NOPRES_PSD_BINS; i++) {
		const float key = sort_buf[i];
		int j = i - 1;
		while (j >= 0 && sort_buf[j] > key) { sort_buf[j + 1] = sort_buf[j]; j--; }
		sort_buf[j + 1] = key;
	}
	return sort_buf[NOPRES_PSD_BINS / 2];
}

static void find_band_peak(const float *psd, float med, int m_eff, float f_lo, float f_hi,
			   float *f_out, float *snr_out, float *fap_out)
{
	float pmax = 0.0f, fmax = f_lo;
	for (int b = 0; b < NOPRES_PSD_BINS; b++) {
		const float f = NOPRES_PSD_F0_HZ + (float)b * NOPRES_PSD_DF_HZ;
		if (f < f_lo - 1e-4f || f > f_hi + 1e-4f) continue;
		if (psd[b] > pmax) { pmax = psd[b]; fmax = f; }
	}
	const float floor_v = (med > 1e-4f) ? med : 1e-4f;
	*f_out = fmax;
	*snr_out = (pmax > 0.0f) ? (10.0f * log10f(pmax / floor_v)) : 0.0f;
	if (fap_out) {
		const float fap = (float)m_eff * expf(-pmax);
		*fap_out = (fap < 1.0f) ? fap : 1.0f;
	}
}

bool nopres_finalize(nopres_ws_t *ws, nopres_result_t *res)
{
	if (!ws || !res) return false;
	res->frames_total = ws->n_frames;
	res->diag_stf = ws->diag_stf;
	res->diag_rej_snr = ws->diag_rej_snr;
	res->diag_rej_grd = ws->diag_rej_grd;
	res->diag_rej_sm = ws->diag_rej_sm;
	res->n_links = (uint8_t)ws->n_links;
	memcpy(res->links, ws->links, sizeof(res->links));
	int dom = -1;
	uint16_t dom_n = 0u;
	float dom_snr = -999.0f;
	for (int l = 0; l < (int)ws->n_links; l++) {
		if (!ws->links[l].active) continue;
		if (ws->links[l].frames > dom_n ||
		    (ws->links[l].frames == dom_n && ws->links[l].snr_db_avg > dom_snr)) {
			dom = l; dom_n = ws->links[l].frames; dom_snr = ws->links[l].snr_db_avg;
		}
	}
	if (dom < 0) { res->state = NOPRES_STATE_NO_SIGNAL; res->ok = true; return true; }
	int n = 0;
	for (int fi = 0; fi < (int)ws->n_frames; fi++) {
		if (ws->link_id[fi] == (uint8_t)dom) ws->dom_idx[n++] = (uint16_t)fi;
	}
	res->dom_link = (uint8_t)dom;
	res->dom_frames = (uint16_t)n;
	res->n_series = (uint16_t)n;
	const double t0 = ws->ts_s[ws->dom_idx[0]];
	for (int k = 0; k < n; k++) res->ts_s[k] = (float)(ws->ts_s[ws->dom_idx[k]] - t0);
	res->dwell_s = (n > 1) ? res->ts_s[n - 1] : 0.0f;
	res->eff_rate_hz = (res->dwell_s > 0.1f) ? ((float)(n - 1) / res->dwell_s) : 0.0f;
	if (n < NP_MIN_FRAMES || res->dwell_s < NP_MIN_DWELL_S) {
		res->state = NOPRES_STATE_NO_SIGNAL; res->ok = true; return true;
	}
	compute_stats_and_pca(ws, n, res->h_mag_52, res->h_std_52, &res->amp_cv,
			      &res->csi_rms_diff, &res->corr_drop, &res->eigen_ratio, res->y_pca1);
	res->links[dom].amp_cv = res->amp_cv;
	res->links[dom].csi_rms_diff = res->csi_rms_diff;
	res->links[dom].corr_drop = res->corr_drop;
	res->links[dom].eigen_ratio = res->eigen_ratio;
	const float med = compute_lomb_scargle(res->ts_s, res->y_pca1, n, res->psd_ls, ws->psd_sort);
	const int m_eff = (n < NOPRES_PSD_BINS) ? n : NOPRES_PSD_BINS;
	find_band_peak(res->psd_ls, med, m_eff, 0.15f, 0.55f, &res->resp_hz, &res->resp_snr_db, &res->resp_fap);
	find_band_peak(res->psd_ls, med, m_eff, 0.80f, 2.20f, &res->hr_hz, &res->hr_snr_db, &res->hr_fap);
	find_band_peak(res->psd_ls, med, m_eff, 0.55f, 3.50f, &res->mot_hz, &res->mot_snr_db, NULL);
	res->resp_bpm = res->resp_hz * 60.0f;
	res->hr_bpm = res->hr_hz * 60.0f;
	if (res->csi_rms_diff >= 0.12f && res->eigen_ratio >= 0.22f && res->amp_cv >= 0.08f) {
		res->state = NOPRES_STATE_ACTIVE_MOTION;
	} else if (res->resp_snr_db >= 7.0f && res->resp_fap < 0.01f && res->eigen_ratio >= 0.18f) {
		res->state = NOPRES_STATE_STATIONARY_PRESENCE;
	} else {
		res->state = NOPRES_STATE_STATIC_EMPTY;
	}
	res->ok = true;
	return true;
}
