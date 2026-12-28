/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoRadar v1.0.0: Universal FDD+TDD 4G LTE cell search (PSS/SSS), 40 MS/s alias filter,
 * and 1/2/4-port SFBC/SFBC-FSTD PBCH/MIB decoder (3GPP TS 36.211 / 36.212). */
#include "noradar.h"

#include <math.h>
#include <string.h>

#define NR_PI      3.14159265358979323846
#define NR_TWO_PI  6.28318530717958647692f
#define NR_NFFT    1024
#define NR_NBLK    4
#define NR_SQRT1_2 0.70710678118654752440f

static const int g_zc_roots[3] = { 25, 29, 34 };
static const float g_sss_lead[4] = { 71.354f, 83.333f, 214.583f, 250.0f };
static const uint8_t g_conv_perm[32] = {
	1, 17, 9, 25, 5, 21, 13, 29, 3, 19, 11, 27, 7, 23, 15, 31,
	0, 16, 8, 24, 4, 20, 12, 28, 2, 18, 10, 26, 6, 22, 14, 30,
};

static inline float rx_i(uint32_t w) { return (float)((int32_t)(w << 12) >> 22); }
static inline float rx_q(uint32_t w) { return (float)((int32_t)(w << 22) >> 22); }

static uint8_t parity7(unsigned v)
{
	v &= 0x7FU;
	v ^= v >> 4;
	v ^= v >> 2;
	v ^= v >> 1;
	return (uint8_t)(v & 1U);
}

/* Iterative radix-2 complex FFT (interleaved [re, im], dir=-1 forward, +1 unnormalized inverse). */
void noradar_fft_radix2(float *buf, int n, int dir)
{
	if (!buf || n < 2) return;
	int j = 0;
	for (int i = 1; i < n; i++) {
		int bit = n >> 1;
		for (; (j & bit) != 0; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) {
			const float tr = buf[2 * i], ti = buf[2 * i + 1];
			buf[2 * i] = buf[2 * j];
			buf[2 * i + 1] = buf[2 * j + 1];
			buf[2 * j] = tr;
			buf[2 * j + 1] = ti;
		}
	}
	static const float tw_c[13] = {
		1.0f, -1.0f, 0.0f, 0.70710678f, 0.92387953f, 0.98078528f, 0.99518473f,
		0.99879546f, 0.99969882f, 0.99992470f, 0.99998118f, 0.99999529f, 0.99999882f,
	};
	static const float tw_s[13] = {
		0.0f, 0.0f, 1.0f, 0.70710678f, 0.38268343f, 0.19509032f, 0.09801714f,
		0.04906767f, 0.02454123f, 0.01227154f, 0.00613588f, 0.00306796f, 0.00153398f,
	};
	for (int stage = 1; (1 << stage) <= n && stage < 13; stage++) {
		const int len = 1 << stage;
		const float wr_s = tw_c[stage];
		const float wi_s = (dir < 0) ? -tw_s[stage] : tw_s[stage];
		const int half = len >> 1;
		for (int i = 0; i < n; i += len) {
			float wr = 1.0f, wi = 0.0f;
			for (int k = 0; k < half; k++) {
				const int u = 2 * (i + k);
				const int v = 2 * (i + k + half);
				const float tr = buf[v] * wr - buf[v + 1] * wi;
				const float ti = buf[v] * wi + buf[v + 1] * wr;
				buf[v] = buf[u] - tr;
				buf[v + 1] = buf[u + 1] - ti;
				buf[u] += tr;
				buf[u + 1] += ti;
				const float nwr = wr * wr_s - wi * wi_s;
				wi = wr * wi_s + wi * wr_s;
				wr = nwr;
			}
		}
	}
}

void noradar_gold_init(uint32_t c_init, uint32_t *x1_out, uint32_t *x2_out)
{
	uint32_t x1 = 1U;
	uint32_t x2 = c_init & 0x7FFFFFFFU;
	for (int i = 0; i < 1600; i++) {
		const uint32_t b1 = (x1 ^ (x1 >> 3)) & 1U;
		const uint32_t b2 = (x2 ^ (x2 >> 1) ^ (x2 >> 2) ^ (x2 >> 3)) & 1U;
		x1 = (x1 >> 1) | (b1 << 30);
		x2 = (x2 >> 1) | (b2 << 30);
	}
	*x1_out = x1;
	*x2_out = x2;
}

uint8_t noradar_gold_bit(uint32_t *x1, uint32_t *x2)
{
	const uint8_t c = (uint8_t)((*x1 ^ *x2) & 1U);
	const uint32_t b1 = (*x1 ^ (*x1 >> 3)) & 1U;
	const uint32_t b2 = (*x2 ^ (*x2 >> 1) ^ (*x2 >> 2) ^ (*x2 >> 3)) & 1U;
	*x1 = (*x1 >> 1) | (b1 << 30);
	*x2 = (*x2 >> 1) | (b2 << 30);
	return c;
}

void noradar_gold_gen_f(uint32_t c_init, float amp, float *out, int n)
{
	uint32_t x1 = 0U, x2 = 0U;
	noradar_gold_init(c_init, &x1, &x2);
	for (int i = 0; i < n; i++) {
		out[i] = noradar_gold_bit(&x1, &x2) ? -amp : amp;
	}
}

static float tone_hz(int k)
{
	return (float)(k < 31 ? k - 31 : k - 30) * 15000.0f;
}

static void pss_val(int nid2, int k, float *re, float *im)
{
	const int u = g_zc_roots[nid2];
	const int e = (k < 31) ? (k * (k + 1)) : ((k + 1) * (k + 2));
	const float a = -(float)NR_PI * (float)((u * e) % 126) / 63.0f;
	*re = cosf(a);
	*im = sinf(a);
}

static float cic2_resp(float f, int d)
{
	const float x = (float)NR_PI * f / NORADAR_FS_16M;
	const float h = (fabsf(x) < 1e-9f) ? 1.0f : (sinf(x * (float)d) / ((float)d * sinf(x)));
	return h * h;
}

void noradar_lte_init(noradar_lte_ws_t *ws)
{
	if (!ws) return;
	for (int r = 0; r < 3; r++) {
		float energy = 0.0f;
		for (int m = 0; m < NORADAR_PSS_LEN_1M; m++) {
			float re = 0.0f, im = 0.0f;
			for (int k = 0; k < 62; k++) {
				float dr = 0.0f, di = 0.0f;
				pss_val(r, k, &dr, &di);
				const float f = tone_hz(k);
				const float h = cic2_resp(f, NORADAR_DEC_16M);
				const float a = NR_TWO_PI * f * (float)m / NORADAR_FS_1M;
				const float ca = cosf(a), sa = sinf(a);
				re += h * (dr * ca - di * sa);
				im += h * (dr * sa + di * ca);
			}
			ws->pss_ref_td[r][2 * m] = re;
			ws->pss_ref_td[r][2 * m + 1] = im;
			energy += re * re + im * im;
		}
		const float inv_g = (energy > 0.0f) ? (1.0f / sqrtf(energy)) : 1.0f;
		memset(ws->pss_ref_fft[r], 0, sizeof(ws->pss_ref_fft[r]));
		for (int m = 0; m < NORADAR_PSS_LEN_1M; m++) {
			ws->pss_ref_td[r][2 * m] *= inv_g;
			ws->pss_ref_td[r][2 * m + 1] *= inv_g;
			ws->pss_ref_fft[r][2 * m] = ws->pss_ref_td[r][2 * m];
			ws->pss_ref_fft[r][2 * m + 1] = ws->pss_ref_td[r][2 * m + 1];
		}
		noradar_fft_radix2(ws->pss_ref_fft[r], NR_NFFT, -1);
	}
	ws->g_dir = 1;
	ws->refs_ready = true;
}

int noradar_mix_decim(const uint32_t *words, int n, int d, int phase, float mix_hz,
		      float *out, int max_out)
{
	if (!words || !out || d < 1 || d > 40 || phase < 0 || n < 2 * d || max_out <= 0) return 0;
	const int taps = 2 * d - 1;
	float si = 0.0f, sq = 0.0f;
	for (int k = 0; k < n; k++) {
		si += rx_i(words[k]);
		sq += rx_q(words[k]);
	}
	const float mi = si / (float)n;
	const float mq = sq / (float)n;
	const float scale = 1.0f / (float)(d * d);
	const bool do_mix = fabsf(mix_hz) > 1.0f;
	const float w = -NR_TWO_PI * mix_hz / (d == 40 ? NORADAR_FS_40M : NORADAR_FS_16M);
	const float c_step = do_mix ? cosf(w) : 1.0f;
	const float s_step = do_mix ? sinf(w) : 0.0f;
	(void)c_step;
	(void)s_step;
	float pr = 1.0f, pi = 0.0f;
	int count = 0;
	if (!do_mix) {
		for (int base = phase; count < max_out && base + taps <= n; base += d, count++) {
			float ai = 0.0f, aq = 0.0f;
			for (int t = 0; t < taps; t++) {
				const float wt = (float)(t < d ? t + 1 : taps - t);
				ai += wt * (rx_i(words[base + t]) - mi);
				aq += wt * (rx_q(words[base + t]) - mq);
			}
			out[2 * count] = ai * scale;
			out[2 * count + 1] = aq * scale;
		}
		return count;
	}
	/* Precompute combined CIC2 + LO-mixer FIR taps (6x faster, zero inner-loop phase drift). */
	float cr[79], ci[79];
	for (int t = 0; t < taps; t++) {
		const float g = (float)(t < d ? t + 1 : taps - t) * scale;
		const float a = w * (float)(t - d + 1);
		cr[t] = g * cosf(a);
		ci[t] = g * sinf(a);
	}
	const float a0 = w * (float)(phase + d - 1);
	pr = cosf(a0);
	pi = sinf(a0);
	const float sr = cosf(w * (float)d);
	const float si_step = sinf(w * (float)d);
	for (int base = phase; count < max_out && base + taps <= n; base += d, count++) {
		float re = 0.0f, im = 0.0f;
		for (int t = 0; t < taps; t++) {
			const float ii = rx_i(words[base + t]) - mi;
			const float qq = rx_q(words[base + t]) - mq;
			re += ii * cr[t] - qq * ci[t];
			im += ii * ci[t] + qq * cr[t];
		}
		out[2 * count] = re * pr - im * pi;
		out[2 * count + 1] = re * pi + im * pr;
		const float npr = pr * sr - pi * si_step;
		pi = pr * si_step + pi * sr;
		pr = npr;
	}
	return count;
}

void noradar_pss_search(noradar_lte_ws_t *ws, const float *x, int n, int shifts,
			noradar_pss_hit_t *hit)
{
	if (!ws || !x || !hit) return;
	if (!ws->refs_ready) noradar_lte_init(ws);
	memset(hit, 0, sizeof(*hit));
	if (n > NR_NFFT) n = NR_NFFT;
	if (shifts < 0) shifts = 0;
	if (shifts > NORADAR_MAX_SHIFTS) shifts = NORADAR_MAX_SHIFTS;
	const int lags = n - NORADAR_PSS_LEN_1M + 1;
	if (lags <= 0) return;

	float *xc = ws->fast_xc ? ws->fast_xc : ws->xc;
	float *work = ws->fast_work ? ws->fast_work : ws->work;
	memset(xc, 0, (size_t)(2 * NR_NFFT) * sizeof(float));
	memcpy(xc, x, (size_t)(2 * n) * sizeof(float));
	noradar_fft_radix2(xc, NR_NFFT, -1);
	for (int k = 0; k < NR_NFFT; k++) xc[2 * k + 1] = -xc[2 * k + 1];

	float energy = 0.0f, quiet = 1e-9f;
	for (int k = 0; k < 2 * n; k++) quiet += 1e-5f * x[k] * x[k];
	for (int m = 0; m < NORADAR_PSS_LEN_1M - 1; m++) {
		energy += x[2 * m] * x[2 * m] + x[2 * m + 1] * x[2 * m + 1];
	}
	const float inv_n2 = 1.0f / ((float)NR_NFFT * (float)NR_NFFT);
	for (int l = 0; l < lags; l++) {
		const int ai = 2 * (l + NORADAR_PSS_LEN_1M - 1);
		energy += x[ai] * x[ai] + x[ai + 1] * x[ai + 1];
		ws->inv_e[l] = (energy > quiet) ? (inv_n2 / energy) : 0.0f;
		energy -= x[2 * l] * x[2 * l] + x[2 * l + 1] * x[2 * l + 1];
	}

	memset(ws->lagmax, 0, (size_t)lags * sizeof(float));
	float best[3][2 * NORADAR_MAX_SHIFTS + 1];
	int at[3][2 * NORADAR_MAX_SHIFTS + 1];
	memset(best, 0, sizeof(best));
	memset(at, 0, sizeof(at));

	for (int r = 0; r < 3; r++) {
		const float *p = ws->pss_ref_fft[r];
		for (int s = -shifts; s <= shifts; s++) {
			const int shift = s * 5;
			for (int k = 0; k < NR_NFFT; k++) {
				const float *q = p + 2 * ((k - shift) & (NR_NFFT - 1));
				const float xr = xc[2 * k];
				const float xi = xc[2 * k + 1];
				work[2 * k] = xr * q[0] - xi * q[1];
				work[2 * k + 1] = xr * q[1] + xi * q[0];
			}
			noradar_fft_radix2(work, NR_NFFT, -1);
			float b = 0.0f;
			int bl = 0;
			for (int l = 0; l < lags; l++) {
				const float wr = work[2 * l];
				const float wi = work[2 * l + 1];
				const float v = (wr * wr + wi * wi) * ws->inv_e[l];
				if (v > ws->lagmax[l]) ws->lagmax[l] = v;
				if (v > b) {
					b = v;
					bl = l;
				}
			}
			best[r][s + NORADAR_MAX_SHIFTS] = b;
			at[r][s + NORADAR_MAX_SHIFTS] = bl;
		}
	}

	double fsum = 0.0;
	for (int l = 0; l < lags; l++) fsum += (double)ws->lagmax[l];
	hit->floor = (float)(fsum / (double)lags);

	int br = 0, bs = 0;
	for (int r = 0; r < 3; r++) {
		for (int s = 0; s < 2 * NORADAR_MAX_SHIFTS + 1; s++) {
			if (best[r][s] > best[br][bs]) {
				br = r;
				bs = s;
			}
		}
	}
	const float hz_bin = NORADAR_FS_1M / (float)NR_NFFT;
	for (int r = 0; r < 3; r++) {
		for (int s = 0; s < 2 * NORADAR_MAX_SHIFTS + 1; s++) {
			const float v = best[r][s];
			if (v <= 0.0f) continue;
			if ((s > 0 && best[r][s - 1] > v) ||
			    (s < 2 * NORADAR_MAX_SHIFTS && best[r][s + 1] >= v)) {
				continue;
			}
			int i = NORADAR_PSS_CANDS;
			while (i > 0 && hit->cand[r][i - 1].metric < v) i--;
			if (i == NORADAR_PSS_CANDS) continue;
			if (i + 1 < NORADAR_PSS_CANDS) {
				memmove(&hit->cand[r][i + 1], &hit->cand[r][i],
					sizeof(noradar_pss_cand_t) * (size_t)(NORADAR_PSS_CANDS - 1 - i));
			}
			hit->cand[r][i].metric = v;
			hit->cand[r][i].cfo_hz = (float)((s - NORADAR_MAX_SHIFTS) * 5) * hz_bin;
			hit->cand[r][i].nid2 = r;
			hit->cand[r][i].pos = at[r][s];
		}
	}
	hit->best_nid2 = br;
	ws->last_best_pss = best[br][bs];
}

static float block_sums(const noradar_lte_ws_t *ws, const float *x, int nid2,
			float cfo, float s_out[NR_NBLK][2])
{
	float energy = 0.0f;
	for (int b = 0; b < NR_NBLK; b++) {
		float re = 0.0f, im = 0.0f;
		const int m0 = (b * NORADAR_PSS_LEN_1M) / NR_NBLK;
		const int m1 = ((b + 1) * NORADAR_PSS_LEN_1M) / NR_NBLK;
		for (int m = m0; m < m1; m++) {
			const float a = NR_TWO_PI * cfo * (float)m / NORADAR_FS_1M;
			const float c = cosf(a), sn = sinf(a);
			const float rr = ws->pss_ref_td[nid2][2 * m];
			const float ri = ws->pss_ref_td[nid2][2 * m + 1];
			const float pr = rr * c - ri * sn;
			const float pi = rr * sn + ri * c;
			const float xr = x[2 * m], xi = x[2 * m + 1];
			re += xr * pr + xi * pi;
			im += xi * pr - xr * pi;
			energy += xr * xr + xi * xi;
		}
		s_out[b][0] = re;
		s_out[b][1] = im;
	}
	return energy;
}

static float block_metric(const float s[NR_NBLK][2], float energy)
{
	float re = 0.0f, im = 0.0f;
	for (int b = 0; b < NR_NBLK; b++) {
		re += s[b][0];
		im += s[b][1];
	}
	return (energy > 1e-9f) ? ((re * re + im * im) / energy) : 0.0f;
}

void noradar_pss_refine(noradar_lte_ws_t *ws, const float *x, int n,
			noradar_pss_cand_t *c)
{
	if (!ws || !x || !c) return;
	if (!ws->refs_ready) noradar_lte_init(ws);
	const float dt = (float)(NORADAR_PSS_LEN_1M / NR_NBLK) / NORADAR_FS_1M;
	int best = -1;
	float bm = 0.0f;
	float s[NR_NBLK][2];
	for (int l = c->pos - 2; l <= c->pos + 2; l++) {
		if (l < 0 || l + NORADAR_PSS_LEN_1M > n) continue;
		const float m = block_metric(s, block_sums(ws, x + 2 * l, c->nid2, c->cfo_hz, s));
		if (m > bm) {
			bm = m;
			best = l;
		}
	}
	if (best < 0) {
		c->metric = 0.0f;
		return;
	}
	for (int it = 0; it < 2; it++) {
		(void)block_sums(ws, x + 2 * best, c->nid2, c->cfo_hz, s);
		float re = 0.0f, im = 0.0f;
		for (int b = 0; b + 1 < NR_NBLK; b++) {
			re += s[b + 1][0] * s[b][0] + s[b + 1][1] * s[b][1];
			im += s[b + 1][1] * s[b][0] - s[b + 1][0] * s[b][1];
		}
		c->cfo_hz += atan2f(im, re) / (NR_TWO_PI * dt);
		c->metric = block_metric(s, block_sums(ws, x + 2 * best, c->nid2, c->cfo_hz, s));
	}
	c->pos = best;
}

float noradar_pss_peak(noradar_lte_ws_t *ws, const float *x, int n,
		       int nid2, float cfo_hz)
{
	if (!ws || !x || nid2 < 0 || nid2 > 2) return 0.0f;
	if (!ws->refs_ready) noradar_lte_init(ws);
	float s[NR_NBLK][2];
	float best = 0.0f;
	for (int l = 0; l + NORADAR_PSS_LEN_1M <= n; l++) {
		const float m = block_metric(s, block_sums(ws, x + 2 * l, nid2, cfo_hz, s));
		if (m > best) best = m;
	}
	return best;
}

static void sss_mseq(int8_t s[31], int8_t c[31], int8_t z[31])
{
	uint8_t xs[31] = { 0, 0, 0, 0, 1 };
	uint8_t xc[31] = { 0, 0, 0, 0, 1 };
	uint8_t xz[31] = { 0, 0, 0, 0, 1 };
	for (int i = 0; i < 26; i++) {
		xs[i + 5] = (uint8_t)((xs[i + 2] + xs[i]) & 1U);
		xc[i + 5] = (uint8_t)((xc[i + 3] + xc[i]) & 1U);
		xz[i + 5] = (uint8_t)((xz[i + 4] + xz[i + 2] + xz[i + 1] + xz[i]) & 1U);
	}
	for (int i = 0; i < 31; i++) {
		s[i] = (int8_t)(1 - 2 * xs[i]);
		c[i] = (int8_t)(1 - 2 * xc[i]);
		z[i] = (int8_t)(1 - 2 * xz[i]);
	}
}

static bool extract_62_tones(const float *x, int n, float t, float cfo, float y[62][2])
{
	const int i0 = (int)lrintf(t);
	if (i0 < 0 || i0 + NORADAR_PSS_LEN_1M > n) return false;
	for (int k = 0; k < 62; k++) {
		const float f = (tone_hz(k) + cfo) / NORADAR_FS_1M;
		const float step = -NR_TWO_PI * f;
		const float a0 = step * ((float)i0 - t);
		float pr = cosf(a0), pi = sinf(a0);
		const float cw = cosf(step), sw = sinf(step);
		float re = 0.0f, im = 0.0f;
		for (int m = 0; m < NORADAR_PSS_LEN_1M; m++) {
			const float xr = x[2 * (i0 + m)], xi = x[2 * (i0 + m) + 1];
			re += xr * pr - xi * pi;
			im += xr * pi + xi * pr;
			const float npr = pr * cw - pi * sw;
			pi = pr * sw + pi * cw;
			pr = npr;
		}
		y[k][0] = re;
		y[k][1] = im;
	}
	return true;
}

void noradar_sss_detect(noradar_lte_ws_t *ws, const float *x, int n,
			const noradar_pss_cand_t *pss, noradar_sss_hit_t *hit)
{
	if (!ws || !x || !pss || !hit) return;
	memset(hit, 0, sizeof(*hit));
	float (*h)[2] = ws->sss_h;
	float (*y)[2] = ws->sss_y;
	float *zr = ws->sss_zr;
	float *zi = ws->sss_zi;
	if (!extract_62_tones(x, n, (float)pss->pos, pss->cfo_hz, h)) return;
	for (int k = 0; k < 62; k++) {
		float dr = 0.0f, di = 0.0f;
		pss_val(pss->nid2, k, &dr, &di);
		const float hr = h[k][0] * dr + h[k][1] * di;
		const float hi = h[k][1] * dr - h[k][0] * di;
		h[k][0] = hr;
		h[k][1] = hi;
	}
	int8_t s[31], c[31], z[31];
	sss_mseq(s, c, z);
	for (int layout = 0; layout < 4; layout++) {
		if (!extract_62_tones(x, n, (float)pss->pos - g_sss_lead[layout], pss->cfo_hz, y)) {
			continue;
		}
		float energy = 0.0f;
		for (int k = 0; k < 62; k++) {
			zr[k] = y[k][0] * h[k][0] + y[k][1] * h[k][1];
			zi[k] = y[k][1] * h[k][0] - y[k][0] * h[k][1];
			energy += zr[k] * zr[k] + zi[k] * zi[k];
		}
		if (energy <= 1e-9f) continue;
		const float inv_e = 1.0f / (62.0f * energy);
		for (int nid1 = 0; nid1 < 168; nid1++) {
			const int q1 = nid1 / 30;
			const int q = (nid1 + q1 * (q1 + 1) / 2) / 30;
			const int mv = nid1 + q * (q + 1) / 2;
			const int m0 = mv % 31;
			const int m1 = (m0 + mv / 31 + 1) % 31;
			for (int sf = 0; sf < 2; sf++) {
				float re = 0.0f, im = 0.0f;
				for (int k = 0; k < 31; k++) {
					const int s0 = s[(k + m0) % 31];
					const int s1 = s[(k + m1) % 31];
					const int c0 = c[(k + pss->nid2) % 31];
					const int c1 = c[(k + pss->nid2 + 3) % 31];
					const int z0 = z[(k + (m0 & 7)) % 31];
					const int z1 = z[(k + (m1 & 7)) % 31];
					const float d0 = (float)((sf ? s1 : s0) * c0);
					const float d1 = (float)(sf ? (s0 * c1 * z1) : (s1 * c1 * z0));
					re += d0 * zr[2 * k] + d1 * zr[2 * k + 1];
					im += d0 * zi[2 * k] + d1 * zi[2 * k + 1];
				}
				const float v = (re * re + im * im) * inv_e;
				if (v > hit->metric) {
					hit->second = hit->metric;
					hit->metric = v;
					hit->nid1 = nid1;
					hit->sf = 5 * sf;
					hit->layout = (noradar_layout_t)layout;
				} else if (v > hit->second) {
					hit->second = v;
				}
			}
		}
	}
}

int noradar_identify_16m(noradar_lte_ws_t *ws, const uint32_t *words, int n,
			 float mix_hz, int shifts, noradar_cell_t *out, int max_out)
{
	if (!ws || !words || !out || max_out <= 0 || n < 4096) return 0;
	if (!ws->refs_ready) noradar_lte_init(ws);
	const int n0 = noradar_mix_decim(words, n, NORADAR_DEC_16M, 0, mix_hz, ws->x0, 1024);
	if (n0 < 200) return 0;
	noradar_pss_hit_t hit;
	noradar_pss_search(ws, ws->x0, n0, shifts, &hit);

	int n1 = 0;
	int found = 0;
	for (int r = 0; r < 3 && found < max_out; r++) {
		if (hit.cand[r][0].metric < 0.18f) continue;
		if (n1 == 0) {
			n1 = noradar_mix_decim(words, n, NORADAR_DEC_16M, NORADAR_DEC_16M / 2,
					       mix_hz, ws->x1, 1024);
		}
		noradar_pss_cand_t best_p = { 0 };
		noradar_sss_hit_t best_s = { 0 };
		bool best_half = false;
		for (int c = 0; c < NORADAR_PSS_CANDS && hit.cand[r][c].metric > 0.0f; c++) {
			noradar_pss_cand_t a = hit.cand[r][c];
			noradar_pss_cand_t b = hit.cand[r][c];
			noradar_pss_refine(ws, ws->x0, n0, &a);
			noradar_pss_refine(ws, ws->x1, n1, &b);
			const bool half = (b.metric > a.metric);
			noradar_sss_hit_t s;
			noradar_sss_detect(ws, half ? ws->x1 : ws->x0, half ? n1 : n0,
					   half ? &b : &a, &s);
			if (s.metric > best_s.metric) {
				best_p = half ? b : a;
				best_s = s;
				best_half = half;
			}
		}
		if (best_s.metric < 0.18f || best_s.metric < 1.75f * best_s.second) continue;
		if (fabsf(best_p.cfo_hz) > 55000.0f) continue;
		const float *x = best_half ? ws->x1 : ws->x0;
		float e = 0.0f;
		for (int m = 0; m < NORADAR_PSS_LEN_1M; m++) {
			const int idx = 2 * (best_p.pos + m);
			e += x[idx] * x[idx] + x[idx + 1] * x[idx + 1];
		}
		const float pss_p = best_p.metric * e / (float)NORADAR_PSS_LEN_1M;
		const float m_cl = fminf(best_p.metric, 0.999f);
		noradar_cell_t *cell = &out[found++];
		memset(cell, 0, sizeof(*cell));
		cell->ok = true;
		cell->nid2 = r;
		cell->nid1 = best_s.nid1;
		cell->pci = 3 * best_s.nid1 + r;
		cell->sf = best_s.sf;
		cell->layout = best_s.layout;
		cell->pss_metric = best_p.metric;
		cell->sss_metric = best_s.metric;
		cell->half_phase = best_half;
		cell->cfo_hz = mix_hz + best_p.cfo_hz;
		cell->signal_db = 10.0f * log10f(pss_p / 262144.0f + 1e-12f);
		cell->snr_db = 10.0f * log10f(m_cl / (1.0f - m_cl));
		cell->pss_raw_pos = (best_half ? (NORADAR_DEC_16M / 2) : 0) +
				    NORADAR_DEC_16M * best_p.pos + (NORADAR_DEC_16M - 1);
	}
	return found;
}

uint64_t noradar_pss_to_pbch_cyc(noradar_layout_t layout, int sf)
{
	/* Returns cycles @ 240 MHz from PSS useful start to next subframe 0 slot 1 sym 0 useful start. */
	int64_t base = (sf == 5) ? (int64_t)NORADAR_PRI_5MS_CYC : 0LL;
	if (layout == NORADAR_TDD_NORMAL || layout == NORADAR_TDD_EXT) {
		/* TDD: PBCH = PSS - 19744 Ts = PSS - 642.708333 us = -154250 cyc. */
		base -= 154250LL;
	} else {
		/* FDD: PBCH = PSS + 2208 Ts = PSS + 71.875 us = +17250 cyc. */
		base += 17250LL;
	}
	while (base < 0) base += (int64_t)NORADAR_FRAME_10MS_CYC;
	return (uint64_t)base;
}

/* Single-tone exact 1067-sample (16 MS/s, 15 kHz) DFT with CFO phase referenced to u0_ref & DC removed. */
static void dft_pbch_tones(const uint32_t *words, int n, float u0_raw, float u0_ref, float cfo_hz,
			   float mi, float mq, float out_re[72], float out_im[72])
{
	const int i0 = (int)floorf(u0_raw);
	const int len = 1067; /* 16e6 / 15e3 = 1066.6667 */
	if (i0 < 0 || i0 + len > n) {
		memset(out_re, 0, 72U * sizeof(float));
		memset(out_im, 0, 72U * sizeof(float));
		return;
	}
	const float ref_phi = -NR_TWO_PI * cfo_hz * ((float)i0 - u0_ref) / NORADAR_FS_16M;
	const float frac = u0_raw - (float)i0;
	for (int idx = 0; idx < 72; idx++) {
		const int sc = (idx < 36) ? (idx - 36) : (idx - 35);
		const float f = (float)sc * 15000.0f + cfo_hz;
		const float step = -NR_TWO_PI * f / NORADAR_FS_16M;
		const float a0 = -step * frac + ref_phi;
		float pr = cosf(a0), pi = sinf(a0);
		const float cw = cosf(step), sw = sinf(step);
		float re = 0.0f, im = 0.0f;
		for (int m = 0; m < len; m++) {
			const float ii = rx_i(words[i0 + m]) - mi;
			const float qq = rx_q(words[i0 + m]) - mq;
			re += ii * pr - qq * pi;
			im += ii * pi + qq * pr;
			const float npr = pr * cw - pi * sw;
			pi = pr * sw + pi * cw;
			pr = npr;
		}
		out_re[idx] = re;
		out_im[idx] = im;
	}
}

/* Central 6-PRB CRS pilot reference for slot ns=1, symbol lp (0 or 1), port p (0..3). */
static void pbch_crs_6prb(int lp, int port, int pci, float ref_r[12], float ref_i[12], int kpos[12])
{
	const uint32_t c_init = 1024U * (7U * 2U + (uint32_t)lp + 1U) * (2U * (uint32_t)pci + 1U) +
				2U * (uint32_t)pci + 1U;
	uint32_t x1 = 0U, x2 = 0U;
	noradar_gold_init(c_init, &x1, &x2);
	/* TS 36.211 6.10.1 maps the first pilot to m' = 110 - 6.
	 * Each QPSK pilot consumes two Gold bits. */
	const int first_crs_bit = 2 * (110 - 6);
	for (int i = 0; i < first_crs_bit; i++) (void)noradar_gold_bit(&x1, &x2);
	int v = 0;
	if (port == 0) v = (lp == 0) ? 0 : 3;
	else if (port == 1) v = (lp == 0) ? 3 : 0;
	else if (port == 2) v = 3; /* ns=1 => ns mod 2 == 1 */
	else v = 0;                /* port 3, ns=1 => (3+3) mod 6 == 0 */
	const int shift = (v + (pci % 6)) % 6;
	for (int i = 0; i < 12; i++) {
		const float br = noradar_gold_bit(&x1, &x2) ? -NR_SQRT1_2 : NR_SQRT1_2;
		const float bi = noradar_gold_bit(&x1, &x2) ? -NR_SQRT1_2 : NR_SQRT1_2;
		ref_r[i] = br;
		ref_i[i] = bi;
		kpos[i] = 6 * i + shift;
	}
}

static void interp_crs_72(const float hr[12], const float hi[12], const int kpos[12],
			  float out_r[72], float out_i[72])
{
	for (int k = 0; k < 72; k++) {
		if (k <= kpos[0]) {
			out_r[k] = hr[0];
			out_i[k] = hi[0];
		} else if (k >= kpos[11]) {
			out_r[k] = hr[11];
			out_i[k] = hi[11];
		} else {
			int i = 0;
			while (i < 10 && kpos[i + 1] < k) i++;
			const float t = (float)(k - kpos[i]) / (float)(kpos[i + 1] - kpos[i]);
			out_r[k] = hr[i] + t * (hr[i + 1] - hr[i]);
			out_i[k] = hi[i] + t * (hi[i + 1] - hi[i]);
		}
	}
}

static unsigned crc16_lte(const uint8_t *bits, int len)
{
	unsigned crc = 0U;
	for (int i = 0; i < len; i++) {
		const unsigned fb = ((crc >> 15) & 1U) ^ (unsigned)(bits[i] & 1U);
		crc = ((crc << 1) & 0xFFFFU) ^ (fb ? 0x1021U : 0U);
	}
	return crc;
}

static void tb_viterbi_40(noradar_lte_ws_t *ws, const float llr[120], uint8_t out[40])
{
	int16_t *soft = ws->vit_soft;
	uint64_t *tb = ws->tb;
	float peak = 1e-12f;
	for (int i = 0; i < 120; i++) {
		const float m = fabsf(llr[i]);
		if (m > peak) peak = m;
	}
	const float sc = 4096.0f / peak;
	for (int i = 0; i < 120; i++) soft[i] = (int16_t)(llr[i] * sc);

	uint8_t branch[32];
	for (unsigned i = 0U; i < 32U; i++) {
		const unsigned reg = 2U * i;
		branch[i] = (uint8_t)(parity7(reg & 0133U) |
				      (parity7(reg & 0171U) << 1) |
				      (parity7(reg & 0165U) << 2));
	}
	memset(ws->vit_pm, 0, sizeof(ws->vit_pm));
	int32_t *prev = ws->vit_pm[0];
	int32_t *next = ws->vit_pm[1];
	for (int copy = 0; copy < 3; copy++) {
		for (int i = 0; i < 40; i++) {
			const int16_t *in = &soft[3 * i];
			int32_t metric[8];
			for (unsigned b = 0U; b < 8U; b++) {
				metric[b] = ((b & 1U) ? -in[0] : in[0]) +
					    ((b & 2U) ? -in[1] : in[1]) +
					    ((b & 4U) ? -in[2] : in[2]);
			}
			uint32_t lo = 0U, hi = 0U;
			for (int st = 31; st >= 0; st--) {
				const int32_t ev = prev[2 * st];
				const int32_t od = prev[2 * st + 1];
				const int32_t bm = metric[branch[st]];
				const bool clo = (od - bm) > (ev + bm);
				const bool chi = (od + bm) > (ev - bm);
				next[st] = clo ? (od - bm) : (ev + bm);
				next[st + 32] = chi ? (od + bm) : (ev - bm);
				lo = (lo << 1) | (uint32_t)clo;
				hi = (hi << 1) | (uint32_t)chi;
			}
			tb[copy * 40 + i] = ((uint64_t)hi << 32) | (uint64_t)lo;
			int32_t *tmp = prev;
			prev = next;
			next = tmp;
		}
	}
	unsigned state = 0U;
	for (unsigned i = 1U; i < 64U; i++) {
		if (prev[i] > prev[state]) state = i;
	}
	/* Trace middle traversal (copy 1) for tail-biting convergence. */
	for (int t = 119; t >= 80; t--) {
		state = ((state << 1) & 63U) | (unsigned)((tb[t] >> state) & 1U);
	}
	for (int t = 79; t >= 40; t--) {
		out[t - 40] = (uint8_t)(state >> 5);
		state = ((state << 1) & 63U) | (unsigned)((tb[t] >> state) & 1U);
	}
}

static void est_crs_12(const float yr[72], const float yi[72], int lp, int port, int pci,
		       float hr[12], float hi[12], int kp[12])
{
	float rr[12], ri[12];
	pbch_crs_6prb(lp, port, pci, rr, ri, kp);
	for (int i = 0; i < 12; i++) {
		hr[i] = yr[kp[i]] * rr[i] + yi[kp[i]] * ri[i];
		hi[i] = yi[kp[i]] * rr[i] - yr[kp[i]] * ri[i];
	}
}

static bool refine_pbch_cfo_l4(const uint32_t *words, int n, float u0_raw, float sym_step_16m,
			       float mi, float mq, int pci, float *cfo_hz,
			       float yr[5][72], float yi[5][72],
			       float h0r[72], float h0i[72], float h1r[72], float h1i[72],
			       float h0r4[72], float h0i4[72])
{
	const bool has_l4 = (u0_raw + 4.0f * sym_step_16m + 1067.0f <= (float)n);
	const int n_sym = has_l4 ? 5 : 4;
	for (int l = 0; l < n_sym; l++) {
		dft_pbch_tones(words, n, u0_raw + (float)l * sym_step_16m, u0_raw, *cfo_hz,
			       mi, mq, yr[l], yi[l]);
	}
	float hr0[12], hi0[12], hr4[12], hi4[12];
	int kp0[12], kp4[12];
	est_crs_12(yr[0], yi[0], 0, 0, pci, hr0, hi0, kp0);
	bool l4_coh = false;
	if (has_l4) {
		est_crs_12(yr[4], yi[4], 4, 0, pci, hr4, hi4, kp4);
		float cr = 0.0f, ci = 0.0f, e0 = 0.0f, e4 = 0.0f;
		for (int i = 0; i < 12; i++) {
			cr += hr4[i] * hr0[i] + hi4[i] * hi0[i];
			ci += hi4[i] * hr0[i] - hr4[i] * hi0[i];
			e0 += hr0[i] * hr0[i] + hi0[i] * hi0[i];
			e4 += hr4[i] * hr4[i] + hi4[i] * hi4[i];
		}
		const float pnorm = sqrtf(e0 * e4);
		const float mag = sqrtf(cr * cr + ci * ci);
		if (pnorm > 1e-6f && (mag / pnorm) > 0.25f) {
			l4_coh = true;
			const float df_hz = atan2f(ci, cr) / (NR_TWO_PI * 4.0f * (2192.0f / 30720000.0f));
			if (fabsf(df_hz) > 15.0f && fabsf(df_hz) < 1650.0f) {
				*cfo_hz += df_hz;
				for (int l = 0; l < 5; l++) {
					dft_pbch_tones(words, n, u0_raw + (float)l * sym_step_16m, u0_raw,
						       *cfo_hz, mi, mq, yr[l], yi[l]);
				}
				est_crs_12(yr[0], yi[0], 0, 0, pci, hr0, hi0, kp0);
				est_crs_12(yr[4], yi[4], 4, 0, pci, hr4, hi4, kp4);
			}
		}
	}
	interp_crs_72(hr0, hi0, kp0, h0r, h0i);
	if (l4_coh) interp_crs_72(hr4, hi4, kp4, h0r4, h0i4);
	est_crs_12(yr[0], yi[0], 0, 1, pci, hr0, hi0, kp0);
	interp_crs_72(hr0, hi0, kp0, h1r, h1i);
	return l4_coh;
}

static int pbch_try_mode(noradar_lte_ws_t *ws, const uint32_t *words, int n,
			 float u0_raw, float cfo_hz, int pci, bool fstd,
			 noradar_cell_t *cell)
{
	float si = 0.0f, sq = 0.0f;
	for (int k = 0; k < n; k++) {
		si += rx_i(words[k]);
		sq += rx_q(words[k]);
	}
	const float mi = si / (float)n;
	const float mq = sq / (float)n;
	const float sym_step_16m = 2192.0f * (16.0f / 30.72f); /* 1141.6667 */

	float (*yr)[72] = ws->pbch_yr;
	float (*yi)[72] = ws->pbch_yi;
	float *h0r = ws->pbch_h[0], *h0i = ws->pbch_h[1];
	float *h1r = ws->pbch_h[2], *h1i = ws->pbch_h[3];
	float *h2r = ws->pbch_h[4], *h2i = ws->pbch_h[5];
	float *h3r = ws->pbch_h[6], *h3i = ws->pbch_h[7];
	const bool l4_coh = refine_pbch_cfo_l4(words, n, u0_raw, sym_step_16m, mi, mq,
					       pci, &cfo_hz, yr, yi, h0r, h0i, h1r, h1i, h2r, h2i);
	const bool blend_l4 = l4_coh && !fstd;

	if (fstd) {
		float hr[12], hi[12];
		int kp[12];
		est_crs_12(yr[1], yi[1], 1, 2, pci, hr, hi, kp);
		interp_crs_72(hr, hi, kp, h2r, h2i);
		est_crs_12(yr[1], yi[1], 1, 3, pci, hr, hi, kp);
		interp_crs_72(hr, hi, kp, h3r, h3i);
	}

	const int vs3 = (pci % 6) % 3;
	int m = 0;
	int *ks = ws->pbch_ks;
	for (int l = 0; l < 4; l++) {
		const float w4 = blend_l4 ? (0.25f * (float)l) : 0.0f;
		const float w0 = 1.0f - w4;
		int cnt = 0;
		for (int k = 0; k < 72; k++) {
			if ((l == 0 || l == 1) && (k % 3) == vs3) continue;
			ks[cnt++] = k;
		}
		for (int p = 0; p + 1 < cnt && m + 4 <= 480; p += 2) {
			const int ka = ks[p], kb = ks[p + 1];
			const float r0r = yr[l][ka], r0i = yi[l][ka];
			const float r1r = yr[l][kb], r1i = yi[l][kb];
			float ha_r = 0.5f * (h0r[ka] + h0r[kb]);
			float ha_i = 0.5f * (h0i[ka] + h0i[kb]);
			if (blend_l4) {
				ha_r = w0 * ha_r + w4 * 0.5f * (h2r[ka] + h2r[kb]);
				ha_i = w0 * ha_i + w4 * 0.5f * (h2i[ka] + h2i[kb]);
			}
			float hb_r = 0.5f * (h1r[ka] + h1r[kb]);
			float hb_i = 0.5f * (h1i[ka] + h1i[kb]);
			if (fstd && ((p / 2) & 1) == 0) {
				hb_r = 0.5f * (h2r[ka] + h2r[kb]);
				hb_i = 0.5f * (h2i[ka] + h2i[kb]);
			} else if (fstd) {
				ha_r = hb_r;
				ha_i = hb_i;
				hb_r = 0.5f * (h3r[ka] + h3r[kb]);
				hb_i = 0.5f * (h3i[ka] + h3i[kb]);
			}
			const float nn = ha_r * ha_r + ha_i * ha_i + hb_r * hb_r + hb_i * hb_i + 1e-9f;
			ws->soft[m++] = (ha_r * r0r + ha_i * r0i + hb_r * r1r + hb_i * r1i) / nn;
			ws->soft[m++] = (ha_r * r0i - ha_i * r0r - hb_r * r1i + hb_i * r1r) / nn;
			/* 3GPP TS 36.211 Table 6.3.4.3-1 SFBC: d1 = (conj(ha)*r1 - hb*conj(r0)) / nn. */
			ws->soft[m++] = (ha_r * r1r + ha_i * r1i - hb_r * r0r - hb_i * r0i) / nn;
			ws->soft[m++] = (ha_r * r1i - ha_i * r1r + hb_r * r0i - hb_i * r0r) / nn;
		}
	}
	if (m != 480) return 0;

	int *wmap = ws->pbch_wmap;
	int nw = 0;
	for (int j = 0; j < 3; j++) {
		for (int col = 0; col < 32; col++) {
			for (int row = 0; row < 2; row++) {
				const int idx = row * 32 + (int)g_conv_perm[col] - 24;
				if (idx >= 0 && nw < 120) wmap[nw++] = 3 * idx + j;
			}
		}
	}
	uint32_t x1 = 0U, x2 = 0U;
	noradar_gold_init((uint32_t)pci, &x1, &x2);
	static const unsigned masks[3] = { 0x0000U, 0xFFFFU, 0x5555U };
	static const int ports_tab[3] = { 1, 2, 4 };
	static const int bw_tab[6] = { 6, 15, 25, 50, 75, 100 };

	float *acc = ws->pbch_acc;
	for (int seg = 0; seg < 4; seg++) {
		for (int i = 0; i < 480; i++) ws->gold[i] = noradar_gold_bit(&x1, &x2) ? -1.0f : 1.0f;
		memset(acc, 0, sizeof(ws->pbch_acc));
		for (int e = 0; e < 480; e++) acc[e % 120] += ws->soft[e] * ws->gold[e];
		for (int i = 0; i < 120; i++) ws->llr[wmap[i]] = acc[i];
		uint8_t bits[40];
		tb_viterbi_40(ws, ws->llr, bits);
		const unsigned crc = crc16_lte(bits, 24);
		unsigned rx_crc = 0U;
		for (int i = 0; i < 16; i++) rx_crc = (rx_crc << 1) | (unsigned)bits[24 + i];
		for (int q = 0; q < 3; q++) {
			if ((crc ^ masks[q]) != rx_crc) continue;
			if (fstd && ports_tab[q] != 4) continue;
			unsigned v = 0U;
			for (int i = 0; i < 24; i++) v = (v << 1) | (unsigned)bits[i];
			if (v == 0U) continue;
			const int b3 = (int)(v >> 21) & 7;
			if (b3 >= 6) continue;
			cell->nprb = bw_tab[b3];
			cell->phich_ext = (int)(v >> 20) & 1;
			cell->phich_res = (int)(v >> 18) & 3;
			cell->sfn = (int)(((v >> 10) & 0xFFU) << 2) | seg;
			cell->ports = ports_tab[q];
			cell->cfo_hz = cfo_hz;
			cell->mib_ok = true;
			return 1;
		}
	}
	return 0;
}

static float cp4_corr_16m(const uint32_t *words, int u0)
{
	static const int sym_off[4] = { 0, 1142, 2283, 3425 };
	static const int cp_len[4] = { 83, 75, 75, 75 };
	const int lag = 1067;
	float sr = 0.0f, si = 0.0f, ex = 0.0f, ey = 0.0f;
	for (int s = 0; s < 4; s++) {
		const int base = u0 + sym_off[s];
		const int cp = cp_len[s];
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

static int refine_pbch_u0_16m(const uint32_t *words, int n, int nominal_u0, int radius, bool *locked)
{
	int lo = nominal_u0 - radius;
	int hi = nominal_u0 + radius;
	if (lo < 90) lo = 90;
	if (hi > n - 4600) hi = n - 4600;
	if (lo > hi) {
		if (locked) *locked = false;
		return nominal_u0;
	}
	int best = nominal_u0;
	float best_c = 0.0f;
	for (int u = lo; u <= hi; u += 2) {
		const float c = cp4_corr_16m(words, u);
		if (c > best_c) {
			best_c = c;
			best = u;
		}
	}
	for (int u = best - 2; u <= best + 2; u++) {
		if (u < lo || u > hi) continue;
		const float c = cp4_corr_16m(words, u);
		if (c > best_c) {
			best_c = c;
			best = u;
		}
	}
	if (locked) *locked = (best_c > 0.18f);
	return (best_c > 0.18f) ? best : nominal_u0;
}

static int try_pbch_at(noradar_lte_ws_t *ws, const uint32_t *words, int n, int u0_i,
		       float cfo_init_hz, int pci, noradar_cell_t *cell)
{
	if (u0_i < 0 || u0_i + 4600 > n) return 0;
	const float u0 = (float)u0_i;
	if (pbch_try_mode(ws, words, n, u0, cfo_init_hz, pci, false, cell) ||
	    pbch_try_mode(ws, words, n, u0, cfo_init_hz, pci, true, cell)) {
		cell->pbch_u0_exact = u0_i;
		return 1;
	}
	return 0;
}

int noradar_decode_mib_16m(noradar_lte_ws_t *ws, const uint32_t *words, int n,
			   int pbch_u0_raw, int pci, float cfo_init_hz,
			   noradar_cell_t *cell)
{
	if (!ws || !words || !cell || pci < 0 || pci > 503 || n < 6000) return 0;
	bool cp_ok = false;
	const int u0_cp = refine_pbch_u0_16m(words, n, pbch_u0_raw, 420, &cp_ok);
	static const int fine_dt[11] = { 0, 3, -3, 6, -6, 9, -9, 12, -12, 16, -16 };
	for (int i = 0; i < 11; i++) {
		if (try_pbch_at(ws, words, n, u0_cp + fine_dt[i], cfo_init_hz, pci, cell)) {
			return 1;
		}
	}
	if (!cp_ok) {
		for (int dt = -240; dt <= 240; dt += 16) {
			if (try_pbch_at(ws, words, n, pbch_u0_raw + dt, cfo_init_hz, pci, cell)) {
				return 1;
			}
		}
	}
	return 0;
}

#ifndef NORADAR_RX_ONLY
void noradar_test_pbch_crs_6prb(int lp, int port, int pci,
				float ref_r[12], float ref_i[12], int kpos[12])
{
	pbch_crs_6prb(lp, port, pci, ref_r, ref_i, kpos);
}
static uint32_t nr_xorshift32(uint32_t *st)
{
	uint32_t x = *st;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*st = x;
	return x;
}

static float nr_randn(uint32_t *st)
{
	const float u1 = ((float)(nr_xorshift32(st) & 0xFFFFFFU) + 1.0f) / 16777217.0f;
	const float u2 = ((float)(nr_xorshift32(st) & 0xFFFFFFU) + 1.0f) / 16777217.0f;
	return sqrtf(-2.0f * logf(u1)) * cosf(NR_TWO_PI * u2);
}

static uint32_t pack_rx(float i_val, float q_val)
{
	int32_t ii = (int32_t)lrintf(i_val);
	int32_t qq = (int32_t)lrintf(q_val);
	if (ii > 511) ii = 511;
	if (ii < -512) ii = -512;
	if (qq > 511) qq = 511;
	if (qq < -512) qq = -512;
	return ((((uint32_t)ii) & 0x3FFU) << 10) | (((uint32_t)qq) & 0x3FFU);
}

static void add_ofdm_sym(float *re_buf, float *im_buf, int n, float u0_raw,
			 float fs_hz, const float *tones_r, const float *tones_i,
			 const int *sc_idx, int n_tones, float amp)
{
	const int len = (int)lrintf(fs_hz / 15000.0f);
	const int i0 = (int)floorf(u0_raw);
	if (i0 < 0 || i0 + len > n) return;
	const int cp_len = (i0 >= 83) ? 80 : 0;
	const int start = i0 - cp_len;
	const int total = cp_len + len;
	for (int k = 0; k < n_tones; k++) {
		const float f = (float)sc_idx[k] * 15000.0f;
		const float step = NR_TWO_PI * f / fs_hz;
		const float a0 = step * ((float)start - u0_raw);
		float pr = cosf(a0), pi = sinf(a0);
		const float cw = cosf(step), sw = sinf(step);
		const float xr = tones_r[k] * amp;
		const float xi = tones_i[k] * amp;
		for (int m = 0; m < total; m++) {
			re_buf[start + m] += xr * pr - xi * pi;
			im_buf[start + m] += xr * pi + xi * pr;
			const float npr = pr * cw - pi * sw;
			pi = pr * sw + pi * cw;
			pr = npr;
		}
	}
}

static void conv_encode_40(const uint8_t bits[40], uint8_t coded[120])
{
	unsigned reg = 0U;
	/* Tail-biting preload with last 6 bits (TS 36.212 5.1.3.1). */
	for (int i = 34; i < 40; i++) reg = ((reg >> 1) | ((unsigned)bits[i] << 6)) & 0x7FU;
	for (int i = 0; i < 40; i++) {
		reg = ((reg >> 1) | ((unsigned)bits[i] << 6)) & 0x7FU;
		coded[3 * i + 0] = parity7(reg & 0133U);
		coded[3 * i + 1] = parity7(reg & 0171U);
		coded[3 * i + 2] = parity7(reg & 0165U);
	}
}

void noradar_synth_lte_pss_sss_mib(uint32_t *words, int n, int sf0_u0_raw, int pci,
				   noradar_layout_t layout, int sf_half, int nprb,
				   int ports, int sfn, float cfo_hz, float amp,
				   float noise_sigma, uint32_t *seed)
{
	static float s_re[24000], s_im[24000];
	if (n > 24000) n = 24000;
	memset(s_re, 0, (size_t)n * sizeof(float));
	memset(s_im, 0, (size_t)n * sizeof(float));

	const int nid2 = pci % 3;
	const int nid1 = pci / 3;
	const float sym_16m = 2192.0f * (16.0f / 30.72f);
	const float pbch_u0 = (float)sf0_u0_raw + 8000.0f; /* +500 us */
	const float pss_u0 = (layout == NORADAR_TDD_NORMAL)
				     ? (pbch_u0 + 19744.0f * (16.0f / 30.72f))
				     : (pbch_u0 - 2208.0f * (16.0f / 30.72f));
	const float sss_u0 = pss_u0 - g_sss_lead[layout] * 16.0f;

	/* 1. PSS */
	float pss_r[62], pss_i[62];
	int sc62[62];
	for (int k = 0; k < 62; k++) {
		pss_val(nid2, k, &pss_r[k], &pss_i[k]);
		sc62[k] = (k < 31) ? (k - 31) : (k - 30);
	}
	add_ofdm_sym(s_re, s_im, n, pss_u0, NORADAR_FS_16M, pss_r, pss_i, sc62, 62, amp);

	/* 2. SSS */
	int8_t s[31], c[31], z[31];
	sss_mseq(s, c, z);
	const int q1 = nid1 / 30, q = (nid1 + q1 * (q1 + 1) / 2) / 30, mv = nid1 + q * (q + 1) / 2;
	const int m0 = mv % 31, m1 = (m0 + mv / 31 + 1) % 31;
	float sss_r[62], sss_i[62];
	const int sf_b = (sf_half == 5) ? 1 : 0;
	for (int k = 0; k < 31; k++) {
		const int s0 = s[(k + m0) % 31], s1 = s[(k + m1) % 31];
		const int c0 = c[(k + nid2) % 31], c1 = c[(k + nid2 + 3) % 31];
		const int z0 = z[(k + (m0 & 7)) % 31], z1 = z[(k + (m1 & 7)) % 31];
		sss_r[2 * k] = (float)((sf_b ? s1 : s0) * c0);
		sss_r[2 * k + 1] = (float)(sf_b ? (s0 * c1 * z1) : (s1 * c1 * z0));
		sss_i[2 * k] = 0.0f;
		sss_i[2 * k + 1] = 0.0f;
	}
	add_ofdm_sym(s_re, s_im, n, sss_u0, NORADAR_FS_16M, sss_r, sss_i, sc62, 62, amp);

	/* 3. CRS for slot 1 (ports 0,1 on l=0 & l=4; ports 2,3 on l=1) */
	float cr[12], ci[12];
	int kp[12], sc12[12];
	const int p_cnt = (ports == 4) ? 4 : 2;
	for (int p = 0; p < p_cnt; p++) {
		const int lp = (p >= 2) ? 1 : 0;
		pbch_crs_6prb(lp, p, pci, cr, ci, kp);
		for (int i = 0; i < 12; i++) sc12[i] = (kp[i] < 36) ? (kp[i] - 36) : (kp[i] - 35);
		/* Give each port distinct channel gain so SFBC-FSTD is truly tested. */
		const float pg = (p == 0) ? 1.0f : (p == 1) ? 0.7f : (p == 2) ? 0.85f : 0.6f;
		add_ofdm_sym(s_re, s_im, n, pbch_u0 + (float)lp * sym_16m,
			     NORADAR_FS_16M, cr, ci, sc12, 12, amp * pg);
		if (p < 2) {
			pbch_crs_6prb(4, p, pci, cr, ci, kp);
			for (int i = 0; i < 12; i++) sc12[i] = (kp[i] < 36) ? (kp[i] - 36) : (kp[i] - 35);
			add_ofdm_sym(s_re, s_im, n, pbch_u0 + 4.0f * sym_16m,
				     NORADAR_FS_16M, cr, ci, sc12, 12, amp * pg);
		}
	}

	/* 4. PBCH MIB */
	static const int bw_vals[6] = { 6, 15, 25, 50, 75, 100 };
	unsigned b3 = 5U;
	for (unsigned i = 0U; i < 6U; i++) if (bw_vals[i] == nprb) b3 = i;
	const unsigned v = (b3 << 21) | (0U << 20) | (1U << 18) | (((unsigned)sfn >> 2) << 10);
	uint8_t bits[40];
	for (int i = 0; i < 24; i++) bits[i] = (uint8_t)((v >> (23 - i)) & 1U);
	const unsigned mask = (ports == 1) ? 0x0000U : (ports == 2) ? 0xFFFFU : 0x5555U;
	const unsigned crc = crc16_lte(bits, 24) ^ mask;
	for (int i = 0; i < 16; i++) bits[24 + i] = (uint8_t)((crc >> (15 - i)) & 1U);
	uint8_t coded[120];
	conv_encode_40(bits, coded);
	int wmap[120], nw = 0;
	for (int j = 0; j < 3; j++) {
		for (int col = 0; col < 32; col++) {
			for (int row = 0; row < 2; row++) {
				const int idx = row * 32 + (int)g_conv_perm[col] - 24;
				if (idx >= 0) wmap[nw++] = 3 * idx + j;
			}
		}
	}
	uint8_t rm[120];
	for (int i = 0; i < 120; i++) rm[i] = coded[wmap[i]];
	const int seg = sfn & 3;
	uint32_t x1 = 0U, x2 = 0U;
	noradar_gold_init((uint32_t)pci, &x1, &x2);
	for (int i = 0; i < 480 * seg; i++) (void)noradar_gold_bit(&x1, &x2);
	float qpsk[480];
	for (int e = 0; e < 480; e++) {
		const uint8_t scr = noradar_gold_bit(&x1, &x2);
		qpsk[e] = (rm[e % 120] ^ scr) ? -NR_SQRT1_2 : NR_SQRT1_2;
	}
	const int vs3 = (pci % 6) % 3;
	int m = 0;
	for (int l = 0; l < 4; l++) {
		int ks[72], cnt = 0;
		for (int k = 0; k < 72; k++) {
			if ((l == 0 || l == 1) && (k % 3) == vs3) continue;
			ks[cnt++] = k;
		}
		float tr[72], ti[72];
		int sc72[72];
		int nt = 0;
		for (int p = 0; p + 1 < cnt && m + 4 <= 480; p += 2) {
			const int ka = ks[p], kb = ks[p + 1];
			const float s0r = qpsk[m++], s0i = qpsk[m++];
			const float s1r = qpsk[m++], s1i = qpsk[m++];
			const bool pair02 = (ports == 4) && (((p / 2) & 1) == 0);
			const float ga = (ports == 4) ? (pair02 ? 1.0f : 0.7f) : 1.0f;
			const float gb = (ports == 4) ? (pair02 ? 0.85f : 0.6f) : 0.7f;
			/* 3GPP TS 36.211 Table 6.3.4.3-1: port a sends [s0, s1], port b sends [-s1*, s0*]. */
			tr[nt] = ga * s0r - gb * s1r;
			ti[nt] = ga * s0i + gb * s1i;
			sc72[nt++] = (ka < 36) ? (ka - 36) : (ka - 35);
			tr[nt] = ga * s1r + gb * s0r;
			ti[nt] = ga * s1i - gb * s0i;
			sc72[nt++] = (kb < 36) ? (kb - 36) : (kb - 35);
		}
		add_ofdm_sym(s_re, s_im, n, pbch_u0 + (float)l * sym_16m,
			     NORADAR_FS_16M, tr, ti, sc72, nt, amp);
	}

	/* Apply CFO + AWGN and quantize. */
	const float w = NR_TWO_PI * cfo_hz / NORADAR_FS_16M;
	const float cw = cosf(w), sw = sinf(w);
	float pr = 1.0f, pi = 0.0f;
	for (int k = 0; k < n; k++) {
		const float rr = s_re[k] * pr - s_im[k] * pi + noise_sigma * nr_randn(seed);
		const float ii = s_re[k] * pi + s_im[k] * pr + noise_sigma * nr_randn(seed);
		words[k] = pack_rx(rr, ii);
		const float npr = pr * cw - pi * sw;
		pi = pr * sw + pi * cw;
		pr = npr;
	}
}
#endif /* NORADAR_RX_ONLY */
