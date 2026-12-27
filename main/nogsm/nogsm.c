/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoGSM v1.0.0: Receive-only 75-ARFCN simultaneous 16 MS/s GSM PCS-1900 /
 * DCS-1800 FCCH + SCH receiver. Zero malloc, 0 B .bss, P10 (<=60 L/fn). */
#include "nogsm.h"

#include <math.h>
#include <string.h>

#define NG_PI   3.14159265358979323846f
#define NG_TAU  6.28318530717958647692f

typedef struct {
	float re;
	float im;
} ng_cpx_t;

static float ng_atan2f(float y, float x)
{
	const float ax = fabsf(x);
	const float ay = fabsf(y);
	if (ax < 1e-20f && ay < 1e-20f) return 0.0f;
	const float mn = (ax < ay) ? ax : ay;
	const float mx = (ax > ay) ? ax : ay;
	const float a = mn / mx;
	const float s = a * a;
	float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
	if (ay > ax) r = 1.57079637f - r;
	if (x < 0.0f) r = NG_PI - r;
	return (y < 0.0f) ? -r : r;
}

uint32_t nogsm_arfcn_khz(uint8_t band_dcs, uint16_t arfcn)
{
	if (band_dcs) {
		if (arfcn < 512u || arfcn > 885u) return 0u;
		return 1805200u + 200u * (uint32_t)(arfcn - 512u);
	}
	if (arfcn < 512u || arfcn > 810u) return 0u;
	return 1930200u + 200u * (uint32_t)(arfcn - 512u);
}

uint32_t nogsm_win_lo_khz(uint8_t band_dcs, uint8_t win)
{
	static const uint32_t pcs_lo[NOGSM_PCS_WINS] = {
		1937500u, 1952500u, 1967500u, 1982500u
	};
	static const uint32_t dcs_lo[NOGSM_DCS_WINS] = {
		1849500u, 1864500u, 1872500u
	};
	if (band_dcs) return dcs_lo[(win < NOGSM_DCS_WINS) ? win : 0u];
	return pcs_lo[(win < NOGSM_PCS_WINS) ? win : 0u];
}

uint16_t nogsm_win_arfcn(uint8_t band_dcs, uint8_t win, uint8_t ch_idx)
{
	if (ch_idx >= NOGSM_WIN_CH) return 0u;
	const uint32_t lo = nogsm_win_lo_khz(band_dcs, win);
	const int32_t m = (int32_t)ch_idx - 37;
	const uint32_t f_khz = (uint32_t)((int32_t)lo + (m * 200) + 100);
	const uint32_t base = band_dcs ? 1805200u : 1930200u;
	if (f_khz < base) return 0u;
	const uint32_t a = 512u + (f_khz - base) / 200u;
	if (band_dcs) return (a >= 698u && a <= 885u) ? (uint16_t)a : 0u;
	return (a >= 512u && a <= 810u) ? (uint16_t)a : 0u;
}

uint64_t nogsm_52frame_cycles(int32_t xtal_ppb)
{
	const double scale = 1.0 + (double)xtal_ppb * 1e-9;
	return (uint64_t)(57600000.0 * scale + 0.5);
}

static void init_wola_proto(float h[NOGSM_WOLA_L])
{
	const double fc = 115000.0 / 16000000.0;
	const double mid = 0.5 * (double)(NOGSM_WOLA_L - 1U);
	double sum = 0.0;
	for (uint32_t n = 0u; n < NOGSM_WOLA_L; n++) {
		const double x = (double)n - mid;
		const double sinc = (fabs(x) < 1e-9) ? (2.0 * fc)
				    : (sin(2.0 * 3.14159265358979323846 * fc * x) /
				       (3.14159265358979323846 * x));
		const double t = (2.0 * 3.14159265358979323846 * (double)n) /
				 (double)(NOGSM_WOLA_L - 1U);
		const double win = 0.35875 - 0.48829 * cos(t) +
				   0.14128 * cos(2.0 * t) - 0.01168 * cos(3.0 * t);
		h[n] = (float)(sinc * win);
		sum += (double)h[n];
	}
	const float inv = (float)(1.0 / sum);
	for (uint32_t n = 0u; n < NOGSM_WOLA_L; n++) h[n] *= inv;
}

static void init_lpf31(float h[NOGSM_LPF_TAPS])
{
	const double fc = 140000.0 / 16000000.0;
	const double mid = 0.5 * (double)(NOGSM_LPF_TAPS - 1U);
	double sum = 0.0;
	for (uint32_t n = 0u; n < NOGSM_LPF_TAPS; n++) {
		const double x = (double)n - mid;
		const double sinc = (fabs(x) < 1e-9) ? (2.0 * fc)
				    : (sin(2.0 * 3.14159265358979323846 * fc * x) /
				       (3.14159265358979323846 * x));
		const double t = (2.0 * 3.14159265358979323846 * (double)n) /
				 (double)(NOGSM_LPF_TAPS - 1U);
		const double win = 0.42 - 0.50 * cos(t) + 0.08 * cos(2.0 * t);
		h[n] = (float)(sinc * win);
		sum += (double)h[n];
	}
	const float inv = (float)(1.0 / sum);
	for (uint32_t n = 0u; n < NOGSM_LPF_TAPS; n++) h[n] *= inv;
}

void nogsm_init(nogsm_ws_t *ws)
{
	memset(ws, 0, sizeof(*ws));
	init_wola_proto(ws->h_proto);
	init_lpf31(ws->lpf31);
	for (uint32_t n = 0u; n < 160u; n++) {
		const double ang = -3.14159265358979323846 * (double)n / 80.0;
		ws->shift_re[n] = (float)cos(ang);
		ws->shift_im[n] = (float)sin(ang);
	}
	for (uint32_t k = 0u; k < 80u; k++) {
		const double ang = -2.0 * 3.14159265358979323846 * (double)k / 80.0;
		ws->tw80_re[k] = (float)cos(ang);
		ws->tw80_im[k] = (float)sin(ang);
	}
}

static void fft16_dit(float re[16], float im[16])
{
	static const uint8_t br[16] = {
		0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15
	};
	for (int i = 0; i < 16; i++) {
		const int j = br[i];
		if (j > i) {
			float tr = re[i]; re[i] = re[j]; re[j] = tr;
			float ti = im[i]; im[i] = im[j]; im[j] = ti;
		}
	}
	static const float wr[8] = {
		1.0f, 0.92387953f, 0.70710678f, 0.38268343f,
		0.0f, -0.38268343f, -0.70710678f, -0.92387953f
	};
	static const float wi[8] = {
		0.0f, -0.38268343f, -0.70710678f, -0.92387953f,
		-1.0f, -0.92387953f, -0.70710678f, -0.38268343f
	};
	for (int len = 2; len <= 16; len <<= 1) {
		const int half = len >> 1;
		const int step = 16 / len;
		for (int i = 0; i < 16; i += len) {
			for (int k = 0; k < half; k++) {
				const float cr = wr[k * step], ci = wi[k * step];
				const float vr = re[i + k + half] * cr - im[i + k + half] * ci;
				const float vi = re[i + k + half] * ci + im[i + k + half] * cr;
				re[i + k + half] = re[i + k] - vr;
				im[i + k + half] = im[i + k] - vi;
				re[i + k] += vr;
				im[i + k] += vi;
			}
		}
	}
}

static void fft80_forward(const nogsm_ws_t *ws, float xr[80], float xi[80])
{
	float tr[5][16], ti[5][16];
	for (int p = 0; p < 5; p++) {
		for (int m = 0; m < 16; m++) {
			tr[p][m] = xr[5 * m + p];
			ti[p][m] = xi[5 * m + p];
		}
		fft16_dit(tr[p], ti[p]);
		for (int k2 = 0; k2 < 16; k2++) {
			const int idx = (p * k2) % 80;
			const float wr = ws->tw80_re[idx], wi = ws->tw80_im[idx];
			const float a = tr[p][k2], b = ti[p][k2];
			tr[p][k2] = a * wr - b * wi;
			ti[p][k2] = a * wi + b * wr;
		}
	}
	static const float c1 = 0.30901699f, s1 = -0.95105652f;
	static const float c2 = -0.80901699f, s2 = -0.58778525f;
	for (int k2 = 0; k2 < 16; k2++) {
		const float r0 = tr[0][k2], i0 = ti[0][k2];
		const float a1r = tr[1][k2] + tr[4][k2], a1i = ti[1][k2] + ti[4][k2];
		const float d1r = tr[1][k2] - tr[4][k2], d1i = ti[1][k2] - ti[4][k2];
		const float a2r = tr[2][k2] + tr[3][k2], a2i = ti[2][k2] + ti[3][k2];
		const float d2r = tr[2][k2] - tr[3][k2], d2i = ti[2][k2] - ti[3][k2];
		xr[k2]      = r0 + a1r + a2r;
		xi[k2]      = i0 + a1i + a2i;
		const float p1r = r0 + c1 * a1r + c2 * a2r, p1i = i0 + c1 * a1i + c2 * a2i;
		const float q1r = s1 * d1r + s2 * d2r,      q1i = s1 * d1i + s2 * d2i;
		xr[16 + k2] = p1r - q1i; xi[16 + k2] = p1i + q1r;
		xr[64 + k2] = p1r + q1i; xi[64 + k2] = p1i - q1r;
		const float p2r = r0 + c2 * a1r + c1 * a2r, p2i = i0 + c2 * a1i + c1 * a2i;
		const float q2r = s2 * d1r - s1 * d2r,      q2i = s2 * d1i - s1 * d2i;
		xr[32 + k2] = p2r - q2i; xi[32 + k2] = p2i + q2r;
		xr[48 + k2] = p2r + q2i; xi[48 + k2] = p2i - q2r;
	}
}

static void compute_iq_mean(const uint32_t *words, int n, float *mi, float *mq)
{
	int64_t si = 0, sq = 0;
	for (int i = 0; i < n; i++) {
		si += nogsm_rx_i(words[i]);
		sq += nogsm_rx_q(words[i]);
	}
	const float inv = (n > 0) ? (1.0f / (float)n) : 0.0f;
	*mi = (float)si * inv;
	*mq = (float)sq * inv;
}

static void wola_frame_accum(nogsm_ws_t *ws, const uint32_t *words, int base,
			     float mi, float mq, uint32_t r)
{
	float xr[80] = { 0 }, xi[80] = { 0 };
	for (int t = 0; t < 80; t++) {
		float sr = 0.0f, si = 0.0f;
		for (int tap = 0; tap < 4; tap++) {
			const int pos = base + tap * 80 + t;
			const float hw = ws->h_proto[tap * 80 + t];
			const float ix = (float)nogsm_rx_i(words[pos]) - mi;
			const float qx = (float)nogsm_rx_q(words[pos]) - mq;
			const int li = pos % 160;
			const float cr = ws->shift_re[li], ci = ws->shift_im[li];
			sr += (ix * cr - qx * ci) * hw;
			si += (ix * ci + qx * cr) * hw;
		}
		xr[t] = sr;
		xi[t] = si;
	}
	fft80_forward(ws, xr, xi);
	const uint32_t sb = r / NOGSM_SUBBLK_FR;
	const int odd_r = (int)(r & 1u);
	for (uint32_t c = 0u; c < NOGSM_WIN_CH; c++) {
		const int m = (int)c - 37;
		const int bin = (m + 80) % 80;
		float zr = xr[bin], zi = xi[bin];
		if (odd_r && (bin & 1)) { zr = -zr; zi = -zi; }
		const float pw = zr * zr + zi * zi;
		ws->ch_pwr[c] += pw;
		ws->blk_pwr[sb][c] += pw;
		if (r > 0u) {
			const float pr = zr * ws->prev_re[c] + zi * ws->prev_im[c];
			const float pi = zi * ws->prev_re[c] - zr * ws->prev_im[c];
			ws->blk_re[sb][c] += pr;
			ws->blk_im[sb][c] += pi;
			ws->blk_mag[sb][c] += sqrtf(pr * pr + pi * pi);
		}
		ws->prev_re[c] = zr;
		ws->prev_im[c] = zi;
	}
}

static void fcch_eval_chan(const nogsm_ws_t *ws, uint8_t band_dcs, uint8_t win,
			   uint8_t c, uint32_t n_frames, uint32_t n_sb,
			   float win_floor_pw, nogsm_scan_out_t *out)
{
	const float mean_pw = ws->ch_pwr[c] / (float)(n_frames ? n_frames : 1u);
	out->ch_dbfs[c] = 10.0f * log10f(mean_pw / (512.0f * 512.0f) + 1e-12f);
	const uint16_t arfcn = nogsm_win_arfcn(band_dcs, win, c);
	float rhos[NOGSM_MAX_SUBBLK] = { 0 };
	float best_rho = 0.0f, best_hz = 0.0f, best_snr = -99.0f;
	uint32_t best_sb = 0u, n_win = 0u;
	for (uint32_t s = 0u; s + NOGSM_FCCH_SUBWIN <= n_sb; s++) {
		float sr = 0.0f, si = 0.0f, sm = 0.0f, sp = 0.0f;
		for (uint32_t j = 0u; j < NOGSM_FCCH_SUBWIN; j++) {
			sr += ws->blk_re[s + j][c];
			si += ws->blk_im[s + j][c];
			sm += ws->blk_mag[s + j][c];
			sp += ws->blk_pwr[s + j][c];
		}
		const float rho = sqrtf(sr * sr + si * si) / (sm + 1e-12f);
		rhos[n_win++] = rho;
		const float f_hz = ng_atan2f(si, sr) * (400000.0f / NG_TAU);
		const float blk_pw = sp / (float)(NOGSM_FCCH_SUBWIN * NOGSM_SUBBLK_FR);
		const float snr = 10.0f * log10f(blk_pw / (win_floor_pw + 1e-6f) + 1e-6f);
		if (rho > best_rho && f_hz >= 45000.0f && f_hz <= 90000.0f) {
			best_rho = rho; best_hz = f_hz; best_snr = snr; best_sb = s;
		}
	}
	float min_rho = 1.0f;
	for (uint32_t s = 0u; s < n_win; s++) {
		const uint32_t dist = (s > best_sb) ? (s - best_sb) : (best_sb - s);
		if (dist >= NOGSM_FCCH_SUBWIN && rhos[s] < min_rho) min_rho = rhos[s];
	}
	out->ch_best_rho[c] = best_rho;
	out->ch_best_hz[c] = best_hz;
	const float blk_dbfs = 10.0f * log10f(
		(ws->blk_pwr[best_sb + 4u][c] / (float)NOGSM_SUBBLK_FR) /
		(512.0f * 512.0f) + 1e-12f);
	if (arfcn > 0u && best_rho >= 0.88f && (best_rho - min_rho) >= 0.30f &&
	    best_hz >= 45000.0f && best_hz <= 90000.0f &&
	    best_snr >= 6.0f && blk_dbfs > -74.0f &&
	    out->n_hits < NOGSM_MAX_FCCH_HITS) {
		nogsm_fcch_hit_t *h = &out->hits[out->n_hits++];
		h->arfcn = arfcn;
		h->cfo_hz = best_hz - NOGSM_FCCH_HZ;
		h->fcch_rho = best_rho;
		h->snr_db = best_snr;
		h->t_fcch_samp_16m = (best_sb + NOGSM_FCCH_SUBWIN / 2u) *
				     NOGSM_SUBBLK_FR * NOGSM_WOLA_D + 160u;
	}
}

static float compute_win_floor_pw(const float ch_pwr[NOGSM_WIN_CH], uint32_t n_frames)
{
	float vals[NOGSM_WIN_CH];
	const float inv = 1.0f / (float)(n_frames ? n_frames : 1u);
	for (uint32_t c = 0u; c < NOGSM_WIN_CH; c++) vals[c] = ch_pwr[c] * inv;
	for (uint32_t i = 0u; i < NOGSM_WIN_CH - 1u; i++) {
		for (uint32_t j = i + 1u; j < NOGSM_WIN_CH; j++) {
			if (vals[j] < vals[i]) { float t = vals[i]; vals[i] = vals[j]; vals[j] = t; }
		}
	}
	return vals[NOGSM_WIN_CH / 2u];
}

void nogsm_scan_75ch_16m(nogsm_ws_t *ws, const uint32_t *words, int n_samps,
			 uint8_t band_dcs, uint8_t win, nogsm_scan_out_t *out)
{
	memset(out, 0, sizeof(*out));
	out->lo_khz = nogsm_win_lo_khz(band_dcs, win);
	if (!ws || !words || n_samps < (int)(NOGSM_WOLA_L + 400U)) return;
	if (n_samps > (int)NOGSM_MAX_SAMPS_16M) n_samps = (int)NOGSM_MAX_SAMPS_16M;
	uint32_t n_frames = (uint32_t)(n_samps - (int)NOGSM_WOLA_L) / NOGSM_WOLA_D + 1u;
	const uint32_t max_fr = NOGSM_MAX_SUBBLK * NOGSM_SUBBLK_FR;
	if (n_frames > max_fr) n_frames = max_fr;
	out->n_frames = n_frames;
	const uint32_t n_sb = n_frames / NOGSM_SUBBLK_FR;
	memset(ws->ch_pwr, 0, sizeof(ws->ch_pwr));
	memset(ws->prev_re, 0, sizeof(ws->prev_re));
	memset(ws->prev_im, 0, sizeof(ws->prev_im));
	for (uint32_t s = 0u; s < n_sb; s++) {
		memset(ws->blk_re[s], 0, sizeof(ws->blk_re[s]));
		memset(ws->blk_im[s], 0, sizeof(ws->blk_im[s]));
		memset(ws->blk_mag[s], 0, sizeof(ws->blk_mag[s]));
		memset(ws->blk_pwr[s], 0, sizeof(ws->blk_pwr[s]));
	}
	float mi = 0.0f, mq = 0.0f;
	compute_iq_mean(words, n_samps, &mi, &mq);
	for (uint32_t r = 0u; r < n_frames; r++) {
		wola_frame_accum(ws, words, (int)(r * NOGSM_WOLA_D), mi, mq, r);
	}
	const float floor_pw = compute_win_floor_pw(ws->ch_pwr, n_frames);
	for (uint8_t c = 0u; c < (uint8_t)NOGSM_WIN_CH; c++) {
		fcch_eval_chan(ws, band_dcs, win, c, n_frames, n_sb, floor_pw, out);
	}
}

static int resample_mix_4x(nogsm_ws_t *ws, const uint32_t *words, int n_samps,
			   float mix_hz)
{
	if (n_samps < (int)NOGSM_LPF_TAPS + 64 || n_samps > (int)NOGSM_MAX_SAMPS_16M) return 0;
	float mi = 0.0f, mq = 0.0f;
	compute_iq_mean(words, n_samps, &mi, &mq);
	const double step_rad = -2.0 * 3.14159265358979323846 * (double)mix_hz / 16000000.0;
	const float dcr = (float)cos(step_rad), dci = (float)sin(step_rad);
	const int half = (int)(NOGSM_LPF_TAPS / 2U);
	const double ratio = 192.0 / 13.0;
	int n_out = (int)((double)(n_samps - (int)NOGSM_LPF_TAPS) / ratio);
	if (n_out > (int)NOGSM_MAX_4X_SAMPS) n_out = (int)NOGSM_MAX_4X_SAMPS;
	for (int k = 0; k < n_out; k++) {
		const int c = half + (int)((double)k * ratio + 0.5);
		if (c + half >= n_samps) { n_out = k; break; }
		const double ang0 = step_rad * (double)(c - half);
		float pr = (float)cos(ang0), pi = (float)sin(ang0);
		float sr = 0.0f, si = 0.0f;
		for (int j = 0; j < (int)NOGSM_LPF_TAPS; j++) {
			const float ix = (float)nogsm_rx_i(words[c - half + j]) - mi;
			const float qx = (float)nogsm_rx_q(words[c - half + j]) - mq;
			const float hw = ws->lpf31[j];
			sr += (ix * pr - qx * pi) * hw;
			si += (ix * pi + qx * pr) * hw;
			const float nr = pr * dcr - pi * dci;
			pi = pr * dci + pi * dcr;
			pr = nr;
		}
		ws->res_re[k] = sr;
		ws->res_im[k] = si;
	}
	return n_out;
}

bool nogsm_detect_fcch_4x(nogsm_ws_t *ws, const uint32_t *words, int n_samps,
			  float mix_hz, float *out_cfo_hz, float *out_rho,
			  float *out_snr_db, uint32_t *out_pos_16m)
{
	const int n4 = resample_mix_4x(ws, words, n_samps, mix_hz);
	if (n4 < 500) return false;
	const int win = 420; /* ~388 us at 1.083333 MS/s */
	float tot_pw = 0.0f;
	for (int i = 0; i < n4; i++) {
		tot_pw += ws->res_re[i] * ws->res_re[i] + ws->res_im[i] * ws->res_im[i];
	}
	const float avg_pw = tot_pw / (float)n4 + 1e-6f;
	float rhos[160] = { 0 };
	int n_w = 0, best_w = 0, best_i = 0;
	float best_rho = 0.0f, best_hz = 0.0f, best_snr = -99.0f;
	for (int i = 0; i + win + 1 <= n4 && n_w < 160; i += 20, n_w++) {
		float sr = 0.0f, si = 0.0f, sm = 0.0f, sp = 0.0f;
		for (int j = 0; j < win; j++) {
			const float a0 = ws->res_re[i + j], b0 = ws->res_im[i + j];
			const float a1 = ws->res_re[i + j + 1], b1 = ws->res_im[i + j + 1];
			const float pr = a1 * a0 + b1 * b0, pi = b1 * a0 - a1 * b0;
			sr += pr; si += pi;
			sm += sqrtf(pr * pr + pi * pi);
			sp += a0 * a0 + b0 * b0;
		}
		const float rho = sqrtf(sr * sr + si * si) / (sm + 1e-12f);
		rhos[n_w] = rho;
		const float hz = ng_atan2f(si, sr) * ((4.0f * NOGSM_SYM_RATE_HZ) / NG_TAU);
		const float snr = 10.0f * log10f((sp / (float)win) / (avg_pw * 0.25f) + 1e-6f);
		if (rho > best_rho && hz >= 45000.0f && hz <= 90000.0f) {
			best_rho = rho; best_hz = hz; best_snr = snr; best_i = i; best_w = n_w;
		}
	}
	float min_rho = 1.0f;
	for (int w = 0; w < n_w; w++) {
		const int dist = (w > best_w) ? (w - best_w) : (best_w - w);
		if (dist >= 21 && rhos[w] < min_rho) min_rho = rhos[w];
	}
	if (out_cfo_hz) *out_cfo_hz = best_hz - NOGSM_FCCH_HZ;
	if (out_rho) *out_rho = best_rho;
	if (out_snr_db) *out_snr_db = best_snr;
	if (out_pos_16m) *out_pos_16m = (uint32_t)((double)(best_i + win / 2) * (192.0 / 13.0));
	return (best_rho >= 0.88f && (best_rho - min_rho) >= 0.30f &&
		best_hz >= 45000.0f && best_hz <= 90000.0f && best_snr >= 6.0f);
}

static void sch_sync_ref(float sref[64])
{
	for (int i = 0; i < 64; i++) {
		const uint64_t bit = (NOGSM_SCH_SYNC_WORD >> (63 - i)) & 1ULL;
		sref[i] = bit ? -1.0f : 1.0f;
	}
}

static void laurent_derot(const float *re, const float *im, int n4,
			  int ph, float *dr, float *di, int n_sym)
{
	for (int k = 0; k < n_sym; k++) {
		const int idx = ph + k * 4;
		if (idx >= n4) { dr[k] = 0.0f; di[k] = 0.0f; continue; }
		const float x = re[idx], y = im[idx];
		switch (k & 3) {
		case 0: dr[k] = x;  di[k] = y;  break;
		case 1: dr[k] = y;  di[k] = -x; break;
		case 2: dr[k] = -x; di[k] = -y; break;
		default: dr[k] = -y; di[k] = x; break;
		}
	}
}

static ng_cpx_t ng_cmul(ng_cpx_t x, ng_cpx_t y)
{
	ng_cpx_t z = { x.re * y.re - x.im * y.im, x.re * y.im + x.im * y.re };
	return z;
}

static ng_cpx_t ng_csub(ng_cpx_t x, ng_cpx_t y)
{
	ng_cpx_t z = { x.re - y.re, x.im - y.im };
	return z;
}

static ng_cpx_t ng_cdet3(const ng_cpx_t m[3][3])
{
	const ng_cpx_t d1 = ng_csub(ng_cmul(m[1][1], m[2][2]), ng_cmul(m[1][2], m[2][1]));
	const ng_cpx_t d2 = ng_csub(ng_cmul(m[1][0], m[2][2]), ng_cmul(m[1][2], m[2][0]));
	const ng_cpx_t d3 = ng_csub(ng_cmul(m[1][0], m[2][1]), ng_cmul(m[1][1], m[2][0]));
	const ng_cpx_t t1 = ng_cmul(m[0][0], d1);
	const ng_cpx_t t2 = ng_cmul(m[0][1], d2);
	const ng_cpx_t t3 = ng_cmul(m[0][2], d3);
	ng_cpx_t out = { t1.re - t2.re + t3.re, t1.im - t2.im + t3.im };
	return out;
}

static bool solve_cramer3(ng_cpx_t a[3][3], const ng_cpx_t b[3], ng_cpx_t w[3])
{
	const ng_cpx_t det = ng_cdet3(a);
	const float dm2 = det.re * det.re + det.im * det.im;
	if (dm2 < 1e-18f) return false;
	const float inv = 1.0f / dm2;
	for (int col = 0; col < 3; col++) {
		ng_cpx_t m[3][3];
		memcpy(m, a, sizeof(m));
		for (int r = 0; r < 3; r++) m[r][col] = b[r];
		const ng_cpx_t num = ng_cdet3(m);
		w[col].re = (num.re * det.re + num.im * det.im) * inv;
		w[col].im = (num.im * det.re - num.re * det.im) * inv;
	}
	return true;
}

static void fit_eq3_and_cir(const float *br, const float *bi, int s0,
			    const float sref[64], ng_cpx_t w[3], float cir_db[5])
{
	float hmax = 1e-12f, hpw[5] = { 0 };
	for (int l = -2; l <= 2; l++) {
		float sr = 0.0f, si = 0.0f;
		int cnt = 0;
		for (int i = 2; i < 62; i++) {
			sr += br[s0 + i + l] * sref[i];
			si += bi[s0 + i + l] * sref[i];
			cnt++;
		}
		hpw[l + 2] = (sr * sr + si * si) / (float)(cnt * cnt + 1);
		if (hpw[l + 2] > hmax) hmax = hpw[l + 2];
	}
	for (int l = 0; l < 5; l++) cir_db[l] = 10.0f * log10f(hpw[l] / hmax + 1e-6f);
	ng_cpx_t a[3][3] = { {{0}} }, b[3] = { {0} };
	for (int i = 1; i < 63; i++) {
		for (int r = 0; r < 3; r++) {
			const float xr = br[s0 + i + (r - 1)], xi = bi[s0 + i + (r - 1)];
			b[r].re += xr * sref[i];
			b[r].im -= xi * sref[i];
			for (int c = 0; c < 3; c++) {
				const float yr = br[s0 + i + (c - 1)], yi = bi[s0 + i + (c - 1)];
				a[r][c].re += xr * yr + xi * yi;
				a[r][c].im += xr * yi - xi * yr;
			}
		}
	}
	const float reg = 0.02f * (a[0][0].re + a[1][1].re + a[2][2].re) / 3.0f + 1e-6f;
	for (int r = 0; r < 3; r++) a[r][r].re += reg;
	if (!solve_cramer3(a, b, w)) {
		w[0].re = 0.0f; w[0].im = 0.0f;
		w[1].re = b[1].re / (a[1][1].re + 1e-6f);
		w[1].im = b[1].im / (a[1][1].re + 1e-6f);
		w[2].re = 0.0f; w[2].im = 0.0f;
	}
}

uint16_t nogsm_sch_crc10(const uint8_t d[25])
{
	/* TS 45.003: g(D) = D^10 + D^8 + D^6 + D^5 + D^4 + D^2 + 1 (0x175), rem 0x3ff */
	uint16_t reg = 0u;
	for (int i = 0; i < 25; i++) {
		const uint16_t fb = (uint16_t)(((reg >> 9) ^ (d[i] & 1u)) & 1u);
		reg = (uint16_t)((reg << 1) & 0x3ffu);
		if (fb) reg ^= 0x175u;
	}
	return (uint16_t)(reg ^ 0x3ffu);
}

void nogsm_sch_pack_info(uint8_t ncc, uint8_t bcc, uint16_t t1, uint8_t t2,
			 uint8_t t3p, uint8_t d[25])
{
	memset(d, 0, 25u);
	d[7] = (ncc >> 2) & 1u; d[6] = (ncc >> 1) & 1u; d[5] = ncc & 1u;
	d[4] = (bcc >> 2) & 1u; d[3] = (bcc >> 1) & 1u; d[2] = bcc & 1u;
	d[1] = (uint8_t)((t1 >> 10) & 1u); d[0] = (uint8_t)((t1 >> 9) & 1u);
	d[15] = (uint8_t)((t1 >> 8) & 1u); d[14] = (uint8_t)((t1 >> 7) & 1u);
	d[13] = (uint8_t)((t1 >> 6) & 1u); d[12] = (uint8_t)((t1 >> 5) & 1u);
	d[11] = (uint8_t)((t1 >> 4) & 1u); d[10] = (uint8_t)((t1 >> 3) & 1u);
	d[9]  = (uint8_t)((t1 >> 2) & 1u); d[8]  = (uint8_t)((t1 >> 1) & 1u);
	d[23] = (uint8_t)(t1 & 1u);
	d[22] = (t2 >> 4) & 1u; d[21] = (t2 >> 3) & 1u; d[20] = (t2 >> 2) & 1u;
	d[19] = (t2 >> 1) & 1u; d[18] = t2 & 1u;
	d[17] = (t3p >> 2) & 1u; d[16] = (t3p >> 1) & 1u; d[24] = t3p & 1u;
}

bool nogsm_sch_unpack_info(const uint8_t d[25], uint8_t *ncc, uint8_t *bcc,
			   uint16_t *t1, uint8_t *t2, uint8_t *t3p, uint32_t *fn)
{
	const uint8_t vn = (uint8_t)((d[7] << 2) | (d[6] << 1) | d[5]);
	const uint8_t vb = (uint8_t)((d[4] << 2) | (d[3] << 1) | d[2]);
	const uint16_t v1 = (uint16_t)(
		(d[1] << 10) | (d[0] << 9) | (d[15] << 8) | (d[14] << 7) |
		(d[13] << 6) | (d[12] << 5) | (d[11] << 4) | (d[10] << 3) |
		(d[9] << 2)  | (d[8] << 1)  | d[23]);
	const uint8_t v2 = (uint8_t)(
		(d[22] << 4) | (d[21] << 3) | (d[20] << 2) | (d[19] << 1) | d[18]);
	const uint8_t v3p = (uint8_t)((d[17] << 2) | (d[16] << 1) | d[24]);
	if (v2 > 25u || v3p > 4u) return false;
	const uint32_t t3 = 10u * (uint32_t)v3p + 1u;
	const uint32_t tt = (t3 + 26u - (uint32_t)v2) % 26u;
	if (ncc) *ncc = vn;
	if (bcc) *bcc = vb;
	if (t1) *t1 = v1;
	if (t2) *t2 = v2;
	if (t3p) *t3p = v3p;
	if (fn) *fn = 51u * 26u * (uint32_t)v1 + 51u * tt + t3;
	return true;
}

void nogsm_conv_encode_sch(const uint8_t bits35[35], uint8_t out78[78])
{
	uint8_t st = 0u;
	for (int t = 0; t < 39; t++) {
		const uint8_t u = (t < 35) ? (bits35[t] & 1u) : 0u;
		out78[2 * t]     = (uint8_t)(u ^ ((st >> 2) & 1u) ^ ((st >> 3) & 1u));
		out78[2 * t + 1] = (uint8_t)(u ^ (st & 1u) ^ ((st >> 2) & 1u) ^ ((st >> 3) & 1u));
		st = (uint8_t)(((st << 1) | u) & 0x0fu);
	}
}

void nogsm_viterbi_sch(const float llr78[78], uint8_t out35[35])
{
	float pm[16], npm[16];
	uint8_t surv[39][16];
	for (int s = 0; s < 16; s++) pm[s] = (s == 0) ? 0.0f : -1e9f;
	for (int t = 0; t < 39; t++) {
		for (int s = 0; s < 16; s++) npm[s] = -1e9f;
		const float l0 = llr78[2 * t], l1 = llr78[2 * t + 1];
		const int u_max = (t < 35) ? 1 : 0;
		for (int s = 0; s < 16; s++) {
			if (pm[s] < -1e8f) continue;
			for (int u = 0; u <= u_max; u++) {
				const int g0 = u ^ ((s >> 2) & 1) ^ ((s >> 3) & 1);
				const int g1 = u ^ (s & 1) ^ ((s >> 2) & 1) ^ ((s >> 3) & 1);
				const int ns = ((s << 1) | u) & 0x0f;
				const float m = pm[s] + (g0 ? -l0 : l0) + (g1 ? -l1 : l1);
				if (m > npm[ns]) {
					npm[ns] = m;
					surv[t][ns] = (uint8_t)((s << 1) | u);
				}
			}
		}
		memcpy(pm, npm, sizeof(pm));
	}
	uint8_t st = 0u;
	for (int t = 38; t >= 0; t--) {
		const uint8_t e = surv[t][st];
		if (t < 35) out35[t] = e & 1u;
		st = (uint8_t)(e >> 1);
	}
}

static void find_sch_peak(const float *re, const float *im, int n4,
			  const float sref[64], int *best_ph, int *best_k,
			  float *best_rho, float *best_dphi)
{
	float dr[NOGSM_MAX_4X_SAMPS / 4 + 2], di[NOGSM_MAX_4X_SAMPS / 4 + 2];
	float sdiff[64] = { 0 };
	for (int i = 1; i < 64; i++) sdiff[i] = sref[i] * sref[i - 1];
	const int n_sym = n4 / 4;
	*best_rho = 0.0f; *best_ph = 0; *best_k = 42; *best_dphi = 0.0f;
	for (int ph = 0; ph < 4; ph++) {
		laurent_derot(re, im, n4, ph, dr, di, n_sym);
		for (int k = 42; k + 106 <= n_sym; k++) {
			float cr = 0.0f, ci = 0.0f, mg = 0.0f;
			for (int i = 1; i < 64; i++) {
				const float pr = dr[k + i] * dr[k + i - 1] + di[k + i] * di[k + i - 1];
				const float pi = di[k + i] * dr[k + i - 1] - dr[k + i] * di[k + i - 1];
				cr += pr * sdiff[i];
				ci += pi * sdiff[i];
				mg += sqrtf(pr * pr + pi * pi);
			}
			const float rho = sqrtf(cr * cr + ci * ci) / (mg + 1e-12f);
			if (rho > *best_rho) {
				*best_rho = rho; *best_ph = ph; *best_k = k;
				*best_dphi = ng_atan2f(ci, cr);
			}
		}
	}
}

static void derot_linear(float *dr, float *di, int n_sym, int k0, float dphi)
{
	for (int k = 0; k < n_sym; k++) {
		const float ang = -dphi * (float)(k - k0);
		const float cr = cosf(ang), ci = sinf(ang);
		const float x = dr[k], y = di[k];
		dr[k] = x * cr - y * ci;
		di[k] = x * ci + y * cr;
	}
}

static void extract_sch_llrs(const float *dr, const float *di, int k0,
			     const ng_cpx_t w[3], float llr78[78])
{
	for (int i = 0; i < 78; i++) {
		const int pos = (i < 39) ? (k0 - 39 + i) : (k0 + 64 + (i - 39));
		float y = 0.0f;
		for (int l = 0; l < 3; l++) {
			const float xr = dr[pos + (l - 1)], xi = di[pos + (l - 1)];
			y += xr * w[l].re - xi * w[l].im;
		}
		llr78[i] = y;
	}
}

bool nogsm_decode_sch_16m(nogsm_ws_t *ws, const uint32_t *words, int n_samps,
			  float mix_hz, nogsm_sch_out_t *out)
{
	memset(out, 0, sizeof(*out));
	const int n4 = resample_mix_4x(ws, words, n_samps, mix_hz);
	if (n4 < 160 * 4) return false;
	float sref[64], dr[NOGSM_MAX_4X_SAMPS / 4 + 2], di[NOGSM_MAX_4X_SAMPS / 4 + 2];
	sch_sync_ref(sref);
	int best_ph = 0, best_k = 42;
	float coarse_dphi = 0.0f;
	find_sch_peak(ws->res_re, ws->res_im, n4, sref, &best_ph, &best_k,
		      &out->rho_sch, &coarse_dphi);
	out->sync_pos_4x = (uint32_t)(best_ph + best_k * 4);
	if (out->rho_sch < 0.62f) return false;
	out->sync_found = true;
	const int n_sym = n4 / 4;
	laurent_derot(ws->res_re, ws->res_im, n4, best_ph, dr, di, n_sym);
	derot_linear(dr, di, n_sym, best_k, coarse_dphi);
	float c1r = 0.0f, c1i = 0.0f, c2r = 0.0f, c2i = 0.0f;
	for (int i = 0; i < 32; i++) {
		c1r += dr[best_k + i] * sref[i]; c1i += di[best_k + i] * sref[i];
		c2r += dr[best_k + 32 + i] * sref[32 + i]; c2i += di[best_k + 32 + i] * sref[32 + i];
	}
	const float fine_dphi = ng_atan2f(c2i * c1r - c2r * c1i, c2r * c1r + c2i * c1i) / 32.0f;
	derot_linear(dr, di, n_sym, best_k, fine_dphi);
	out->cfo_hz = (coarse_dphi + fine_dphi) * (NOGSM_SYM_RATE_HZ / NG_TAU);
	ng_cpx_t w[3];
	fit_eq3_and_cir(dr, di, best_k, sref, w, out->cir_db);
	float llr78[78], err_pw = 0.0f;
	extract_sch_llrs(dr, di, best_k, w, llr78);
	for (int i = 1; i < 63; i++) {
		float y = 0.0f;
		for (int l = 0; l < 3; l++) y += dr[best_k + i + (l - 1)] * w[l].re -
						 di[best_k + i + (l - 1)] * w[l].im;
		const float e = y - sref[i];
		err_pw += e * e;
	}
	out->snr_db = 10.0f * log10f(62.0f / (err_pw + 1e-6f));
	uint8_t bits35[35];
	nogsm_viterbi_sch(llr78, bits35);
	uint16_t rx_p = 0u;
	for (int i = 0; i < 10; i++) rx_p = (uint16_t)((rx_p << 1) | (bits35[25 + i] & 1u));
	if (nogsm_sch_crc10(bits35) != rx_p) return false;
	if (!nogsm_sch_unpack_info(bits35, &out->ncc, &out->bcc, &out->t1,
				   &out->t2, &out->t3p, &out->fn)) return false;
	out->bsic = (uint8_t)((out->ncc << 3) | out->bcc);
	out->t3 = (uint8_t)(10u * out->t3p + 1u);
	out->crc_ok = true;
	return true;
}
