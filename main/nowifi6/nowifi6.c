/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoWiFi6 v1.0.0: Receive-only IEEE 802.11ax (HE) + 802.11n (HT-MF) +
 * 802.11a/g (Legacy Non-HT) preamble decoder.
 * Zero PSDU/MPDU payload, MAC, BSSID, SSID, or STA-ID. Zero malloc, 0 B .bss. */
#include "nowifi6.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define W6_TWO_PI       6.28318530717958647692f
#define W6_STF_THRESH   0.70f
#define W6_STF_PWR_MIN  (64.0f * 64.0f)
#define W6_QB_THRESH    1.35f
#define W6_RLSIG_THRESH 0.60f

/* IEEE 802.11-2020 Section 17.3.3.2 L-LTF sequence: k=-26..-1, +1..+26 */
static const int8_t k_ltf_neg[26] = {
	 1,  1, -1, -1,  1,  1, -1,  1, -1,  1,  1,  1,  1,
	 1,  1, -1, -1,  1,  1, -1,  1, -1,  1,  1,  1,  1
};
static const int8_t k_ltf_pos[26] = {
	 1, -1, -1,  1,  1, -1,  1, -1,  1, -1, -1, -1, -1,
	-1,  1,  1, -1, -1,  1, -1,  1, -1,  1,  1,  1,  1
};
static const int8_t k_pilot_k[4] = { -21, -7, 7, 21 };
static const int8_t k_pilot_s[4] = { 1, 1, 1, -1 };
static const int8_t k_pilot_p[6] = { 1, 1, 1, 1, -1, -1 };
static const int8_t k_he_edge_k[4] = { -28, -27, 27, 28 };
static const int8_t k_he_edge_s[4] = { -1, -1, -1, 1 };

/* exp(+j * 5*pi*n / 8) exact 16-entry LUT for +-25 MHz shift at 80 MS/s */
static const float k_mix80_re[16] = {
	 1.0000000f, -0.3826834f, -0.7071068f,  0.9238795f,
	 0.0000000f, -0.9238795f,  0.7071068f,  0.3826834f,
	-1.0000000f,  0.3826834f,  0.7071068f, -0.9238795f,
	 0.0000000f,  0.9238795f, -0.7071068f, -0.3826834f
};
static const float k_mix80_im[16] = {
	 0.0000000f,  0.9238795f, -0.7071068f, -0.3826834f,
	 1.0000000f, -0.3826834f, -0.7071068f,  0.9238795f,
	 0.0000000f, -0.9238795f,  0.7071068f,  0.3826834f,
	-1.0000000f,  0.3826834f,  0.7071068f, -0.9238795f
};

static inline float rx_i10(uint32_t w) { return (float)((int32_t)(w << 12) >> 22); }
static inline float rx_q10(uint32_t w) { return (float)((int32_t)(w << 22) >> 22); }

static uint8_t parity7(unsigned v)
{
	v &= 0x7FU;
	v ^= v >> 4;
	v ^= v >> 2;
	v ^= v >> 1;
	return (uint8_t)(v & 1U);
}

static uint32_t rd_lsb(const uint8_t *bits, int pos, int n)
{
	uint32_t v = 0U;
	for (int i = 0; i < n; i++) v |= ((uint32_t)(bits[pos + i] & 1U) << i);
	return v;
}

static void fft_r2(float *buf, int n, int dir, const float *tc, const float *ts)
{
	int j = 0;
	for (int i = 1; i < n; i++) {
		int bit = n >> 1;
		for (; (j & bit) != 0; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) {
			float tr = buf[2 * i], ti = buf[2 * i + 1];
			buf[2 * i] = buf[2 * j]; buf[2 * i + 1] = buf[2 * j + 1];
			buf[2 * j] = tr; buf[2 * j + 1] = ti;
		}
	}
	for (int len = 2; len <= n; len <<= 1) {
		const int half = len >> 1, step = n / len;
		for (int i = 0; i < n; i += len) {
			for (int k = 0; k < half; k++) {
				const float wr = tc[k * step];
				const float wi = (dir < 0) ? -ts[k * step] : ts[k * step];
				const int u = 2 * (i + k), v = 2 * (i + k + half);
				const float tr = buf[v] * wr - buf[v + 1] * wi;
				const float ti = buf[v] * wi + buf[v + 1] * wr;
				buf[v] = buf[u] - tr; buf[v + 1] = buf[u + 1] - ti;
				buf[u] += tr; buf[u + 1] += ti;
			}
		}
	}
}

static void init_tw(float *c, float *s, int n)
{
	for (int k = 0; k < n / 2; k++) {
		const float a = W6_TWO_PI * (float)k / (float)n;
		c[k] = cosf(a); s[k] = sinf(a);
	}
}

static void init_hann_fir(float *h, int ntaps, float fc_norm)
{
	float sum = 0.0f;
	const float mid = 0.5f * (float)(ntaps - 1);
	for (int n = 0; n < ntaps; n++) {
		const float x = (float)n - mid;
		const float s = (fabsf(x) < 1e-6f) ? 1.0f : (sinf(W6_TWO_PI * fc_norm * x) / (W6_TWO_PI * fc_norm * x));
		const float w = 0.5f - 0.5f * cosf(W6_TWO_PI * (float)n / (float)(ntaps - 1));
		h[n] = s * w; sum += h[n];
	}
	const float inv = (sum > 0.0f) ? (1.0f / sum) : 1.0f;
	for (int n = 0; n < ntaps; n++) h[n] *= inv;
}

static void init_blackman_fir(float *h, int ntaps, float fc_norm)
{
	float sum = 0.0f;
	const float mid = 0.5f * (float)(ntaps - 1);
	for (int n = 0; n < ntaps; n++) {
		const float x = (float)n - mid;
		const float s = (fabsf(x) < 1e-6f) ? 1.0f : (sinf(W6_TWO_PI * fc_norm * x) / (W6_TWO_PI * fc_norm * x));
		const float ph = W6_TWO_PI * (float)n / (float)(ntaps - 1);
		const float w = 0.42f - 0.5f * cosf(ph) + 0.08f * cosf(2.0f * ph);
		h[n] = s * w; sum += h[n];
	}
	const float inv = (sum > 0.0f) ? (1.0f / sum) : 1.0f;
	for (int n = 0; n < ntaps; n++) h[n] *= inv;
}

void nowifi6_init(nowifi6_ws_t *ws)
{
	if (!ws) return;
	memset(ws, 0, sizeof(*ws));
	init_tw(ws->tw64_c, ws->tw64_s, 64);
	init_tw(ws->tw128_c, ws->tw128_s, 128);
	init_tw(ws->tw256_c, ws->tw256_s, 256);
	init_hann_fir(ws->fir40, 15, 9500000.0f / NOWIFI6_FS_40M);
	init_blackman_fir(ws->fir80, 31, 9500000.0f / NOWIFI6_FS_80M);
	memset(ws->fft_tmp, 0, 128 * sizeof(float));
	for (int i = 0; i < 26; i++) {
		ws->fft_tmp[2 * (38 + i)] = (float)k_ltf_neg[i];
		ws->fft_tmp[2 * (1 + i)] = (float)k_ltf_pos[i];
	}
	fft_r2(ws->fft_tmp, 64, 1, ws->tw64_c, ws->tw64_s);
	ws->ltf_e = 0.0f;
	for (int n = 0; n < 64; n++) {
		ws->ltf_t[n][0] = ws->fft_tmp[2 * n] / 64.0f;
		ws->ltf_t[n][1] = ws->fft_tmp[2 * n + 1] / 64.0f;
		ws->ltf_e += ws->ltf_t[n][0] * ws->ltf_t[n][0] + ws->ltf_t[n][1] * ws->ltf_t[n][1];
	}
	for (unsigned i = 0U; i < 32U; i++) {
		const unsigned reg = 2U * i;
		ws->vit_br[i] = (uint8_t)(parity7(reg & 0133U) | (parity7(reg & 0171U) << 1));
	}
}

uint8_t nowifi6_crc8(const uint8_t *bits, uint32_t len)
{
	uint8_t reg = 0xFFU;
	for (uint32_t i = 0U; i < len; i++) {
		const uint8_t fb = (uint8_t)(((reg >> 7) ^ (bits[i] & 1U)) & 1U);
		reg = (uint8_t)((reg << 1) & 0xFFU);
		if (fb) reg ^= 0x07U;
	}
	return (uint8_t)((~reg) & 0xFFU);
}

void nowifi6_bcc_encode(const uint8_t *in_bits, uint32_t n_bits, uint8_t *out_coded)
{
	unsigned reg = 0U;
	for (uint32_t i = 0U; i < n_bits; i++) {
		const unsigned full = ((unsigned)(in_bits[i] & 1U) << 6) | reg;
		out_coded[2U * i] = parity7(full & 0133U);
		out_coded[2U * i + 1U] = parity7(full & 0171U);
		reg = full >> 1;
	}
}

void nowifi6_interleave_48(const float in[48], float out[48])
{
	for (int k = 0; k < 48; k++) out[3 * (k % 16) + (k / 16)] = in[k];
}

void nowifi6_deinterleave_48(const float in[48], float out[48])
{
	for (int k = 0; k < 48; k++) out[k] = in[3 * (k % 16) + (k / 16)];
}

void nowifi6_interleave_52(const float in[52], float out[52])
{
	for (int k = 0; k < 52; k++) out[4 * (k % 13) + (k / 13)] = in[k];
}

void nowifi6_deinterleave_52(const float in[52], float out[52])
{
	for (int k = 0; k < 52; k++) out[k] = in[4 * (k % 13) + (k / 13)];
}

static void viterbi_zt(nowifi6_ws_t *ws, const float *llr, int n_bits, uint8_t *out)
{
	float peak = 1e-12f;
	for (int i = 0; i < 2 * n_bits; i++) if (fabsf(llr[i]) > peak) peak = fabsf(llr[i]);
	const float sc = 4096.0f / peak;
	for (int i = 0; i < 64; i++) ws->vit_pm[0][i] = (i == 0) ? 0 : -100000000;
	int32_t *prev = ws->vit_pm[0], *next = ws->vit_pm[1];
	for (int i = 0; i < n_bits; i++) {
		const int32_t a = (int32_t)lrintf(llr[2 * i] * sc);
		const int32_t b = (int32_t)lrintf(llr[2 * i + 1] * sc);
		const int32_t met[4] = { -a - b, a - b, -a + b, a + b };
		uint32_t lo = 0U, hi = 0U;
		for (int st = 31; st >= 0; st--) {
			const int32_t ev = prev[2 * st], od = prev[2 * st + 1];
			const int32_t bm = met[ws->vit_br[st]];
			const bool clo = (od - bm) > (ev + bm);
			const bool chi = (od + bm) > (ev - bm);
			next[st] = clo ? (od - bm) : (ev + bm);
			next[st + 32] = chi ? (od + bm) : (ev - bm);
			lo = (lo << 1) | (uint32_t)clo;
			hi = (hi << 1) | (uint32_t)chi;
		}
		ws->vit_tb[i] = ((uint64_t)hi << 32) | (uint64_t)lo;
		int32_t *tmp = prev; prev = next; next = tmp;
	}
	unsigned state = 0U;
	for (int t = n_bits - 1; t >= 0; t--) {
		out[t] = (uint8_t)(state >> 5);
		state = ((state << 1) & 63U) | (unsigned)((ws->vit_tb[t] >> state) & 1U);
	}
}

static bool rate_bits_to_mbps(uint8_t r4, uint8_t *mbps_out)
{
	switch (r4 & 0x0FU) {
	case 0x0BU: *mbps_out = 6U;  return true; /* 1101 LSB-first */
	case 0x0FU: *mbps_out = 9U;  return true; /* 1111 */
	case 0x0AU: *mbps_out = 12U; return true; /* 0101 */
	case 0x0EU: *mbps_out = 18U; return true; /* 0111 */
	case 0x09U: *mbps_out = 24U; return true; /* 1001 */
	case 0x0DU: *mbps_out = 36U; return true; /* 1011 */
	case 0x08U: *mbps_out = 48U; return true; /* 0001 */
	case 0x0CU: *mbps_out = 54U; return true; /* 0011 */
	default: return false;
	}
}

static void build_stf_prefix(nowifi6_ws_t *ws, const float iq[][2], int n)
{
	ws->pr[0] = 0.0f; ws->pi[0] = 0.0f; ws->se[0] = 0.0f;
	for (int i = 0; i < n; i++) {
		const float xr = iq[i][0], xi = iq[i][1];
		ws->se[i + 1] = ws->se[i] + xr * xr + xi * xi;
		if (i + 16 < n) {
			const float yr = iq[i + 16][0], yi = iq[i + 16][1];
			ws->pr[i + 1] = ws->pr[i] + xr * yr + xi * yi;
			ws->pi[i + 1] = ws->pi[i] + xr * yi - xi * yr;
		} else {
			ws->pr[i + 1] = ws->pr[i]; ws->pi[i + 1] = ws->pi[i];
		}
	}
}

static int find_stf_next(const nowifi6_ws_t *ws, int start, int n, float *cfo_out)
{
	const float min_e = 1e-3f * ws->se[n] + W6_STF_PWR_MIN;
	const int lim = n - 480;
	for (int t = start; t < lim; t += 4) {
		const float e = 0.5f * ((ws->se[t + 64] - ws->se[t]) + (ws->se[t + 80] - ws->se[t + 16]));
		if (e < min_e) continue;
		const float rr = ws->pr[t + 64] - ws->pr[t], ri = ws->pi[t + 64] - ws->pi[t];
		const float rho = sqrtf(rr * rr + ri * ri) / (e + 1e-6f);
		if (rho >= W6_STF_THRESH) {
			int best_t = t;
			float best_r = rho, br = rr, bi = ri;
			for (int k = t + 4; k <= t + 80 && k < lim; k += 4) {
				const float ek = 0.5f * ((ws->se[k + 64] - ws->se[k]) + (ws->se[k + 80] - ws->se[k + 16]));
				if (ek < min_e) continue;
				const float kr = ws->pr[k + 64] - ws->pr[k], ki = ws->pi[k + 64] - ws->pi[k];
				const float krh = sqrtf(kr * kr + ki * ki) / (ek + 1e-6f);
				if (krh > best_r) { best_r = krh; best_t = k; br = kr; bi = ki; }
			}
			*cfo_out = atan2f(bi, br) * (NOWIFI6_FS_20M / (W6_TWO_PI * 16.0f));
			return best_t;
		}
	}
	return -1;
}

static int lock_ltf_and_ch(nowifi6_ws_t *ws, const float iq[][2], int n,
			   int stf_t, float cfo_c, int *ltf_start_out,
			   float *cfo_out, float *snr_db_out)
{
	const int s0 = (stf_t + 32 > 0) ? (stf_t + 32) : 0;
	const int s1 = (stf_t + 240 < n - 160) ? (stf_t + 240) : (n - 160);
	const float wc = -W6_TWO_PI * cfo_c / NOWIFI6_FS_20M;
	const float dwr = cosf(wc), dwi = sinf(wc);
	float best = 0.0f; int best_t = -1;
	for (int t = s0; t <= s1; t++) {
		float rr = 0.0f, ri = 0.0f, ee = 0.0f, cr = 1.0f, ci = 0.0f;
		for (int k = 0; k < 128; k++) {
			const float xr = iq[t + k][0], xi = iq[t + k][1];
			const float dr = xr * cr - xi * ci, di = xr * ci + xi * cr;
			const float tr = ws->ltf_t[k & 63][0], ti = ws->ltf_t[k & 63][1];
			rr += dr * tr + di * ti; ri += di * tr - dr * ti;
			ee += xr * xr + xi * xi;
			const float ncr = cr * dwr - ci * dwi; ci = cr * dwi + ci * dwr; cr = ncr;
		}
		const float rho = sqrtf(rr * rr + ri * ri) / (sqrtf(2.0f * ws->ltf_e * ee) + 1e-6f);
		if (rho > best) { best = rho; best_t = t; }
	}
	if (best_t < 0 || best < 0.30f || best_t + 160 > n) return -1;
	float fr = 0.0f, fi = 0.0f;
	for (int k = 0; k < 64; k++) {
		const float a0 = iq[best_t + k][0], a1 = iq[best_t + k][1];
		const float b0 = iq[best_t + 64 + k][0], b1 = iq[best_t + 64 + k][1];
		fr += a0 * b0 + a1 * b1; fi += a0 * b1 - a1 * b0;
	}
	const float cfo_f = atan2f(fi, fr) * (NOWIFI6_FS_20M / (W6_TWO_PI * 64.0f));
	const float wf = -W6_TWO_PI * cfo_f / NOWIFI6_FS_20M;
	memset(ws->h52, 0, sizeof(ws->h52));
	float sig_e = 0.0f, noi_e = 0.0f;
	for (int half = 0; half < 2; half++) {
		for (int k = 0; k < 64; k++) {
			const int idx = best_t + 64 * half + k;
			const float a = wf * (float)(64 * half + k);
			const float ca = cosf(a), sa = sinf(a);
			const float xr = iq[idx][0], xi = iq[idx][1];
			ws->fft_tmp[2 * k] = xr * ca - xi * sa;
			ws->fft_tmp[2 * k + 1] = xr * sa + xi * ca;
		}
		fft_r2(ws->fft_tmp, 64, -1, ws->tw64_c, ws->tw64_s);
		for (int k = 0; k < 64; k++) {
			const int ks = (k >= 32) ? (k - 64) : k;
			const float vr = ws->fft_tmp[2 * k], vi = ws->fft_tmp[2 * k + 1];
			if (ks >= -26 && ks <= 26 && ks != 0) {
				const float sgn = (ks < 0) ? (float)k_ltf_neg[ks + 26] : (float)k_ltf_pos[ks - 1];
				ws->h52[ks + 28][0] += 0.5f * sgn * vr;
				ws->h52[ks + 28][1] += 0.5f * sgn * vi;
				sig_e += vr * vr + vi * vi;
			} else {
				noi_e += vr * vr + vi * vi;
			}
		}
	}
	const float snr = (sig_e / 104.0f) / (noi_e / 24.0f + 1e-9f);
	*ltf_start_out = best_t; *cfo_out = cfo_f;
	*snr_db_out = (snr > 1e-4f) ? (10.0f * log10f(snr)) : -40.0f;
	return best_t + 128;
}

static void extract_sym64(nowifi6_ws_t *ws, const float iq[][2], int ltf_s,
			  int ltf_end, int sym_idx, float cfo_hz)
{
	const int st = ltf_end + sym_idx * 80 + 12; /* 4-sample CP backoff */
	const float wc = -W6_TWO_PI * cfo_hz / NOWIFI6_FS_20M;
	for (int k = 0; k < 64; k++) {
		const int idx = st + k;
		const float a = wc * (float)(idx - ltf_s);
		const float ca = cosf(a), sa = sinf(a);
		const float xr = iq[idx][0], xi = iq[idx][1];
		ws->fft_tmp[2 * k] = xr * ca - xi * sa;
		ws->fft_tmp[2 * k + 1] = xr * sa + xi * ca;
	}
	fft_r2(ws->fft_tmp, 64, -1, ws->tw64_c, ws->tw64_s);
	for (int k = 0; k < 64; k++) {
		const int ks = (k >= 32) ? (k - 64) : k;
		const float ph = W6_TWO_PI * (float)ks * 4.0f / 64.0f;
		const float cp = cosf(ph), sp = sinf(ph);
		const float yr = ws->fft_tmp[2 * k], yi = ws->fft_tmp[2 * k + 1];
		ws->sym_raw[sym_idx][k][0] = yr * cp - yi * sp;
		ws->sym_raw[sym_idx][k][1] = yr * sp + yi * cp;
	}
}

static void equalize_and_cpe(nowifi6_ws_t *ws, int sym_idx, int max_tone)
{
	float pr = 0.0f, pi = 0.0f;
	for (int p = 0; p < 4; p++) {
		const int k = k_pilot_k[p];
		const int b = (k < 0) ? (64 + k) : k;
		const float hr = ws->h52[k + 28][0], hi = ws->h52[k + 28][1];
		const float den = hr * hr + hi * hi + 1e-6f;
		const float yr = ws->sym_raw[sym_idx][b][0], yi = ws->sym_raw[sym_idx][b][1];
		const float er = (yr * hr + yi * hi) / den;
		const float ei = (yi * hr - yr * hi) / den;
		const float sgn = (float)(k_pilot_s[p] * k_pilot_p[sym_idx]);
		pr += sgn * er; pi += sgn * ei;
	}
	const float pm = sqrtf(pr * pr + pi * pi);
	const float cr = (pm > 1e-6f) ? (pr / pm) : 1.0f;
	const float ci = (pm > 1e-6f) ? (-pi / pm) : 0.0f;
	for (int ks = -max_tone; ks <= max_tone; ks++) {
		if (ks == 0) continue;
		const int b = (ks < 0) ? (64 + ks) : ks;
		const float hr = ws->h52[ks + 28][0], hi = ws->h52[ks + 28][1];
		const float den = hr * hr + hi * hi + 1e-6f;
		const float yr = ws->sym_raw[sym_idx][b][0], yi = ws->sym_raw[sym_idx][b][1];
		const float er = (yr * hr + yi * hi) / den;
		const float ei = (yi * hr - yr * hi) / den;
		ws->sym_eq[sym_idx][b][0] = er * cr - ei * ci;
		ws->sym_eq[sym_idx][b][1] = er * ci + ei * cr;
	}
}

static bool is_pilot(int k) { return k == -21 || k == -7 || k == 7 || k == 21; }

static void get_data_soft(const nowifi6_ws_t *ws, int sym_idx, int max_tone,
			  bool qbpsk, float *out)
{
	int p = 0;
	for (int ks = -max_tone; ks <= max_tone; ks++) {
		if (ks == 0 || is_pilot(ks)) continue;
		const int b = (ks < 0) ? (64 + ks) : ks;
		out[p++] = qbpsk ? ws->sym_eq[sym_idx][b][1] : ws->sym_eq[sym_idx][b][0];
	}
}

static float qb_ratio(const nowifi6_ws_t *ws, int sym_idx)
{
	float sr = 0.0f, si = 0.0f;
	for (int ks = -26; ks <= 26; ks++) {
		if (ks == 0 || is_pilot(ks)) continue;
		const int b = (ks < 0) ? (64 + ks) : ks;
		sr += fabsf(ws->sym_eq[sym_idx][b][0]);
		si += fabsf(ws->sym_eq[sym_idx][b][1]);
	}
	return si / (sr + 1e-6f);
}

static float sym_corr_re(const nowifi6_ws_t *ws, int s0, int s1, bool qb0, bool qb1)
{
	float d0[48], d1[48], dot = 0.0f, e0 = 0.0f, e1 = 0.0f;
	get_data_soft(ws, s0, 26, qb0, d0);
	get_data_soft(ws, s1, 26, qb1, d1);
	for (int i = 0; i < 48; i++) { dot += d0[i] * d1[i]; e0 += d0[i] * d0[i]; e1 += d1[i] * d1[i]; }
	return dot / (sqrtf(e0 * e1) + 1e-9f);
}

static bool decode_lsig(nowifi6_ws_t *ws, uint8_t *rate_mbps, uint16_t *len_out)
{
	float raw[48], llr[48];
	uint8_t bits[24];
	get_data_soft(ws, 0, 26, false, raw);
	nowifi6_deinterleave_48(raw, llr);
	viterbi_zt(ws, llr, 24, bits);
	uint8_t tail = 0U, par = 0U;
	for (int i = 18; i < 24; i++) tail |= bits[i];
	for (int i = 0; i < 18; i++) par ^= bits[i];
	if (tail != 0U || bits[4] != 0U || par != 0U) return false;
	const uint8_t r4 = (uint8_t)rd_lsb(bits, 0, 4);
	if (!rate_bits_to_mbps(r4, rate_mbps)) return false;
	const uint16_t len = (uint16_t)rd_lsb(bits, 5, 12);
	if (len == 0U) return false;
	*len_out = len;
	return true;
}

static bool decode_ht_sig(nowifi6_ws_t *ws, nowifi6_frame_t *fr)
{
	float r1[48], r2[48], llr[96];
	uint8_t bits[48];
	get_data_soft(ws, 1, 26, true, r1);
	get_data_soft(ws, 2, 26, true, r2);
	nowifi6_deinterleave_48(r1, &llr[0]);
	nowifi6_deinterleave_48(r2, &llr[48]);
	viterbi_zt(ws, llr, 48, bits);
	uint8_t tail = 0U, rx_crc = 0U;
	for (int i = 42; i < 48; i++) tail |= bits[i];
	for (int i = 0; i < 8; i++) rx_crc = (uint8_t)((rx_crc << 1) | bits[34 + i]);
	if (tail != 0U || nowifi6_crc8(bits, 34U) != rx_crc) return false;
	fr->fmt = NOWIFI6_FMT_HT;
	fr->rate_or_mcs = (uint8_t)rd_lsb(bits, 0, 7);
	fr->bw_code = bits[7];
	fr->length = (uint16_t)rd_lsb(bits, 8, 16);
	fr->aggr = bits[27];
	fr->stbc = (uint8_t)rd_lsb(bits, 28, 2);
	fr->ldpc = bits[30];
	fr->sgi = bits[31];
	return true;
}

static void extend_he_edge_h(nowifi6_ws_t *ws)
{
	for (int e = 0; e < 4; e++) {
		const int ks = k_he_edge_k[e];
		const int b = (ks < 0) ? (64 + ks) : ks;
		const float sgn = (float)k_he_edge_s[e];
		const float hr = 0.5f * sgn * (ws->sym_raw[0][b][0] + ws->sym_raw[1][b][0]);
		const float hi = 0.5f * sgn * (ws->sym_raw[0][b][1] + ws->sym_raw[1][b][1]);
		if (hr * hr + hi * hi > 1e-4f) {
			ws->h52[ks + 28][0] = hr; ws->h52[ks + 28][1] = hi;
		} else {
			const int near_k = (ks < 0) ? -26 : 26;
			ws->h52[ks + 28][0] = ws->h52[near_k + 28][0];
			ws->h52[ks + 28][1] = ws->h52[near_k + 28][1];
		}
	}
}

static void unpack_he_fields(const uint8_t bits[52], bool er_rep, bool is_mu, nowifi6_frame_t *fr)
{
	if (er_rep) {
		fr->fmt = NOWIFI6_FMT_HE_ERSU;
	} else if (is_mu) {
		fr->fmt = NOWIFI6_FMT_HE_MU;
		fr->ul_dl = bits[0];
		fr->bss_color = (uint8_t)rd_lsb(bits, 8, 6);
		fr->bw_code = (uint8_t)rd_lsb(bits, 15, 3);
		fr->gi_ltf = (uint8_t)rd_lsb(bits, 23, 2);
		fr->txop = (uint8_t)rd_lsb(bits, 26, 7);
		return;
	} else if (bits[0] == 0U) {
		fr->fmt = NOWIFI6_FMT_HE_TB;
		fr->bss_color = (uint8_t)rd_lsb(bits, 1, 6);
		fr->spatial_reuse = (uint8_t)rd_lsb(bits, 7, 4);
		fr->bw_code = (uint8_t)rd_lsb(bits, 15, 2);
		fr->txop = (uint8_t)rd_lsb(bits, 26, 7);
		return;
	} else {
		fr->fmt = NOWIFI6_FMT_HE_SU;
	}
	fr->ul_dl = bits[2];
	fr->rate_or_mcs = (uint8_t)rd_lsb(bits, 3, 4);
	fr->dcm = bits[7];
	fr->bss_color = (uint8_t)rd_lsb(bits, 8, 6);
	fr->spatial_reuse = (uint8_t)rd_lsb(bits, 15, 4);
	fr->bw_code = (uint8_t)rd_lsb(bits, 19, 2);
	fr->gi_ltf = (uint8_t)rd_lsb(bits, 21, 2);
	fr->nsts = (uint8_t)(rd_lsb(bits, 23, 3) + 1U);
	fr->txop = (uint8_t)rd_lsb(bits, 26, 7);
	fr->ldpc = bits[33];
	fr->stbc = bits[35];
	fr->txbf = bits[36];
}

static bool decode_he_sig_a(nowifi6_ws_t *ws, int n_avail_syms, nowifi6_frame_t *fr)
{
	if (n_avail_syms < 4) return false;
	extend_he_edge_h(ws);
	const int lim = (n_avail_syms >= 6) ? 6 : 4;
	for (int s = 2; s < lim; s++) equalize_and_cpe(ws, s, 28);
	const bool qb2 = qb_ratio(ws, 2) > W6_QB_THRESH;
	const bool qb3 = qb_ratio(ws, 3) > W6_QB_THRESH;
	const bool er_rep = (lim == 6) && (qb2 == qb3) && (sym_corr_re(ws, 2, 3, qb2, qb3) >= 0.70f);
	float d1[52], d2[52], llr[104];
	if (er_rep) {
		float t1[52], t2[52];
		const bool qb4 = qb_ratio(ws, 4) > W6_QB_THRESH;
		const bool qb5 = qb_ratio(ws, 5) > W6_QB_THRESH;
		get_data_soft(ws, 2, 28, qb2, d1); get_data_soft(ws, 3, 28, qb3, t1);
		get_data_soft(ws, 4, 28, qb4, d2); get_data_soft(ws, 5, 28, qb5, t2);
		for (int i = 0; i < 52; i++) { d1[i] = 0.5f * (d1[i] + t1[i]); d2[i] = 0.5f * (d2[i] + t2[i]); }
	} else {
		get_data_soft(ws, 2, 28, qb2, d1);
		get_data_soft(ws, 3, 28, qb3, d2);
	}
	nowifi6_deinterleave_52(d1, &llr[0]);
	nowifi6_deinterleave_52(d2, &llr[52]);
	uint8_t bits[52];
	viterbi_zt(ws, llr, 52, bits);
	uint8_t tail = 0U, rx_crc = 0U;
	for (int i = 46; i < 52; i++) tail |= bits[i];
	for (int i = 0; i < 4; i++) rx_crc = (uint8_t)((rx_crc << 1) | bits[42 + i]);
	if (tail != 0U || ((nowifi6_crc8(bits, 42U) >> 4) & 0x0FU) != rx_crc) return false;
	unpack_he_fields(bits, er_rep, !er_rep && (qb2 || qb3), fr);
	return true;
}

static void analyze_he_ltf(nowifi6_ws_t *ws, const float iq[][2], int n,
			   int ltf_s, int ltf_end, nowifi6_frame_t *fr)
{
	if (fr->fmt != NOWIFI6_FMT_HE_SU && fr->fmt != NOWIFI6_FMT_HE_ERSU) return;
	const bool er = (fr->fmt == NOWIFI6_FMT_HE_ERSU);
	const int stf_len = er ? 160 : 80;
	const int gi = (fr->gi_ltf == 3U) ? 64 : (fr->gi_ltf == 2U ? 32 : 16);
	const int nfft = (fr->gi_ltf == 3U) ? 256 : ((fr->gi_ltf == 0U) ? 64 : 128);
	const int st = ltf_end + (er ? 6 : 4) * 80 + stf_len + gi;
	if (st + nfft > n) return;
	const float wc = -W6_TWO_PI * fr->cfo_hz / NOWIFI6_FS_20M;
	for (int k = 0; k < nfft; k++) {
		const float a = wc * (float)(st + k - ltf_s);
		const float ca = cosf(a), sa = sinf(a);
		const float xr = iq[st + k][0], xi = iq[st + k][1];
		ws->fft_tmp[2 * k] = xr * ca - xi * sa;
		ws->fft_tmp[2 * k + 1] = xr * sa + xi * ca;
	}
	const float *tc = (nfft == 256) ? ws->tw256_c : ((nfft == 128) ? ws->tw128_c : ws->tw64_c);
	const float *ts = (nfft == 256) ? ws->tw256_s : ((nfft == 128) ? ws->tw128_s : ws->tw64_s);
	fft_r2(ws->fft_tmp, nfft, -1, tc, ts);
	const int act_hi = (nfft == 256) ? 122 : ((nfft == 128) ? 61 : 28);
	const int dc_gap = (nfft == 256) ? 2 : 1;
	float sig_e = 0.0f, noi_e = 0.0f;
	int ns = 0, nn = 0;
	for (int k = 0; k < nfft; k++) {
		const int ks = (k >= nfft / 2) ? (k - nfft) : k;
		const float pw = ws->fft_tmp[2 * k] * ws->fft_tmp[2 * k] + ws->fft_tmp[2 * k + 1] * ws->fft_tmp[2 * k + 1];
		if (abs(ks) >= dc_gap && abs(ks) <= act_hi) { sig_e += pw; ns++; }
		else { noi_e += pw; nn++; }
		/* Power spectrum for autocorrelation-based PDP delay spread */
		ws->fft_tmp[2 * k] = (abs(ks) >= dc_gap && abs(ks) <= act_hi) ? pw : 0.0f;
		ws->fft_tmp[2 * k + 1] = 0.0f;
	}
	if (ns == 0 || nn == 0) return;
	const float snr = (sig_e / (float)ns) / (noi_e / (float)nn + 1e-9f);
	fr->he_ltf_snr_db = (snr > 1e-4f) ? (10.0f * log10f(snr)) : -40.0f;
	fft_r2(ws->fft_tmp, nfft, 1, tc, ts);
	float pk = 0.0f;
	const int max_lag = (nfft / 4 < 32) ? (nfft / 4) : 32;
	for (int l = 0; l < max_lag; l++) {
		const float m = sqrtf(ws->fft_tmp[2 * l] * ws->fft_tmp[2 * l] + ws->fft_tmp[2 * l + 1] * ws->fft_tmp[2 * l + 1]);
		if (m > pk) pk = m;
	}
	float sw = 0.0f, st1 = 0.0f, st2 = 0.0f;
	for (int l = 0; l < max_lag; l++) {
		const float m = sqrtf(ws->fft_tmp[2 * l] * ws->fft_tmp[2 * l] + ws->fft_tmp[2 * l + 1] * ws->fft_tmp[2 * l + 1]);
		if (m < 0.03f * pk) continue;
		const float tau = (float)l * 50.0f;
		sw += m; st1 += m * tau; st2 += m * tau * tau;
	}
	if (sw > 1e-9f) {
		const float mu = st1 / sw;
		const float v = st2 / sw - mu * mu;
		fr->tau_rms_ns = (v > 0.0f) ? sqrtf(v) : 0.0f;
	}
	fr->he_ltf_ok = 1U;
}

static bool decode_one_frame(nowifi6_ws_t *ws, const float iq[][2], int n,
			     int ltf_s, int ltf_end, float cfo_hz, float snr_db,
			     uint8_t ch_num, uint16_t rf_mhz, uint8_t is_80m,
			     float lo_off_hz, nowifi6_frame_t *fr,
			     nowifi6_scan_out_t *out)
{
	const int max_syms = (n - ltf_end) / 80;
	if (max_syms < 1) return false;
	const int lim = (max_syms < 6) ? max_syms : 6;
	for (int s = 0; s < lim; s++) {
		extract_sym64(ws, iq, ltf_s, ltf_end, s, cfo_hz);
		equalize_and_cpe(ws, s, 26);
	}
	uint8_t rate = 0U; uint16_t len = 0U;
	if (!decode_lsig(ws, &rate, &len)) return false;
	out->lsig_ok++;
	memset(fr, 0, sizeof(*fr));
	fr->ch = ch_num; fr->is_80m = is_80m;
	fr->snr_db = snr_db; fr->cfo_hz = cfo_hz + lo_off_hz;
	fr->cfo_ppm = (rf_mhz > 0U) ? (fr->cfo_hz / (float)rf_mhz) : 0.0f;
	fr->length = len; fr->rate_or_mcs = rate;
	if (lim >= 3 && qb_ratio(ws, 1) > W6_QB_THRESH && qb_ratio(ws, 2) > W6_QB_THRESH) {
		if (decode_ht_sig(ws, fr)) { out->ht_ok++; return true; }
	}
	if (lim >= 4 && rate == 6U) {
		const float rho = sym_corr_re(ws, 0, 1, false, false);
		fr->rho_rlsig = rho;
		if (rho >= W6_RLSIG_THRESH && decode_he_sig_a(ws, lim, fr)) {
			analyze_he_ltf(ws, iq, n, ltf_s, ltf_end, fr);
			out->he_ok++;
			return true;
		}
	}
	fr->fmt = NOWIFI6_FMT_LEGACY;
	out->legacy_ok++;
	return true;
}

int nowifi6_scan_20m(nowifi6_ws_t *ws, const float iq20[][2], int n_samp,
		     uint8_t ch_num, uint16_t rf_mhz, uint8_t is_80m,
		     float lo_off_hz, nowifi6_scan_out_t *out)
{
	if (!ws || !iq20 || !out || n_samp < 480) return -1;
	memset(out, 0, sizeof(*out));
	out->ch = ch_num; out->is_80m = is_80m; out->rf_mhz = rf_mhz;
	float psum = 0.0f;
	for (int i = 0; i < n_samp; i++) psum += iq20[i][0] * iq20[i][0] + iq20[i][1] * iq20[i][1];
	const float p_norm = (psum / (float)n_samp) / (511.0f * 511.0f);
	out->ch_dbfs = (p_norm > 1e-12f) ? (10.0f * log10f(p_norm)) : -96.0f;
	build_stf_prefix(ws, iq20, n_samp);
	int pos = 0;
	for (uint32_t iter = 0U; iter < 24U && out->n_frames < NOWIFI6_MAX_FRAMES_CAP; iter++) {
		float cfo_c = 0.0f;
		const int stf_t = find_stf_next(ws, pos, n_samp, &cfo_c);
		if (stf_t < 0) break;
		out->stf_hits++;
		int ltf_s = 0; float cfo = 0.0f, snr_db = 0.0f;
		const int ltf_end = lock_ltf_and_ch(ws, iq20, n_samp, stf_t, cfo_c, &ltf_s, &cfo, &snr_db);
		if (ltf_end > 0) {
			nowifi6_frame_t *fr = &out->frames[out->n_frames];
			if (decode_one_frame(ws, iq20, n_samp, ltf_s, ltf_end, cfo, snr_db,
					     ch_num, rf_mhz, is_80m, lo_off_hz, fr, out)) {
				out->n_frames++;
			}
			pos = ltf_end + 640;
		} else {
			pos = stf_t + 320;
		}
	}
	return 0;
}

static void iq_dc_mean(const uint32_t *words, int n, float *mi, float *mq)
{
	float si = 0.0f, sq = 0.0f;
	for (int i = 0; i < n; i++) { si += rx_i10(words[i]); sq += rx_q10(words[i]); }
	*mi = si / (float)n; *mq = sq / (float)n;
}

int nowifi6_scan_40m(nowifi6_ws_t *ws, const uint32_t *words, int n_words,
		     uint8_t ch_num, uint16_t rf_mhz, float lo_off_hz,
		     nowifi6_scan_out_t *out)
{
	if (!ws || !words || !out || n_words < 1024) return -1;
	float mi = 0.0f, mq = 0.0f;
	iq_dc_mean(words, n_words, &mi, &mq);
	int n_out = (n_words - 16) / 2;
	if (n_out > (int)NOWIFI6_MAX_20M_SAMP) n_out = (int)NOWIFI6_MAX_20M_SAMP;
	for (int k = 0; k < n_out; k++) {
		const int base = 2 * k;
		float sr = 0.0f, si = 0.0f;
		for (int p = 0; p < 15; p++) {
			const float h = ws->fir40[p];
			sr += h * (rx_i10(words[base + p]) - mi);
			si += h * (rx_q10(words[base + p]) - mq);
		}
		ws->iq20[k][0] = sr; ws->iq20[k][1] = si;
	}
	return nowifi6_scan_20m(ws, ws->iq20, n_out, ch_num, rf_mhz, 0U, lo_off_hz, out);
}

int nowifi6_scan_80m_trich(nowifi6_ws_t *ws, const uint32_t *words, int n_words,
			   float lo_off_hz, nowifi6_scan_out_t out_3ch[3])
{
	static const uint8_t chs[3] = { 1U, 6U, 11U };
	static const uint16_t mhz[3] = { 2412U, 2437U, 2462U };
	static const int dir[3] = { 1, 0, -1 }; /* +25M shifts Ch1(-25M) to DC; -25M shifts Ch11(+25M) to DC */
	if (!ws || !words || !out_3ch || n_words < 2048) return -1;
	float mi = 0.0f, mq = 0.0f;
	iq_dc_mean(words, n_words, &mi, &mq);
	int n_out = (n_words - 32) / 4;
	if (n_out > (int)NOWIFI6_MAX_20M_SAMP) n_out = (int)NOWIFI6_MAX_20M_SAMP;
	for (int c = 0; c < 3; c++) {
		for (int k = 0; k < n_out; k++) {
			const int base = 4 * k;
			float sr = 0.0f, si = 0.0f;
			for (int p = 0; p < 31; p++) {
				const int idx = base + p;
				float xr = rx_i10(words[idx]) - mi, xi = rx_q10(words[idx]) - mq;
				if (dir[c] != 0) {
					const int m = idx & 15;
					const float mr = k_mix80_re[m], mi_lut = (dir[c] > 0) ? k_mix80_im[m] : -k_mix80_im[m];
					const float tr = xr * mr - xi * mi_lut;
					xi = xr * mi_lut + xi * mr; xr = tr;
				}
				sr += ws->fir80[p] * xr; si += ws->fir80[p] * xi;
			}
			ws->iq20[k][0] = sr; ws->iq20[k][1] = si;
		}
		(void)nowifi6_scan_20m(ws, ws->iq20, n_out, chs[c], mhz[c], 1U, lo_off_hz, &out_3ch[c]);
	}
	return 0;
}

const char *nowifi6_fmt_name(uint8_t fmt)
{
	switch (fmt) {
	case NOWIFI6_FMT_LEGACY:  return "11g";
	case NOWIFI6_FMT_HT:      return "11n";
	case NOWIFI6_FMT_HE_SU:   return "HE-SU";
	case NOWIFI6_FMT_HE_ERSU: return "HE-ER";
	case NOWIFI6_FMT_HE_MU:   return "HE-MU";
	case NOWIFI6_FMT_HE_TB:   return "HE-TB";
	default:                  return "none";
	}
}
