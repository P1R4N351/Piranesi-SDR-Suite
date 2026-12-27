/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoNBIoT v1.0.0: Receive-only 60-ch (14.4 MHz) 16 MS/s NB-IoT PHY receiver.
 * Zero dynamic allocation, 0 B .bss, NASA Power-of-Ten (<= 60 lines/function). */
#include "nonbiot.h"

#include <math.h>
#include <string.h>

#define NB_PI      3.14159265358979323846f
#define NB_TWO_PI  6.28318530717958647692f
#define NB_SQRT2   1.41421356237309504880f
#define NB_SQRT1_2 0.70710678118654752440f
#define NB_TSYM_US 71.354167e-6f

static const int8_t g_npss_s[11] = { 1, 1, 1, 1, -1, -1, 1, 1, 1, -1, 1 };
static const int8_t g_npss_p1[10] = { 1, 1, 1, -1, 1, -1, 1, 1, -1, -1 };
static const uint8_t g_bq_mask[4] = { 0x00U, 0x1FU, 0x3FU, 0x7FU };
static const uint8_t g_conv_perm[32] = {
	1, 17, 9, 25, 5, 21, 13, 29, 3, 19, 11, 27, 7, 23, 15, 31,
	0, 16, 8, 24, 4, 20, 12, 28, 2, 18, 10, 26, 6, 22, 14, 30,
};
static const uint16_t g_sf_sym_off[14] = {
	10U, 147U, 284U, 421U, 558U, 695U, 832U,
	970U, 1107U, 1244U, 1381U, 1518U, 1655U, 1792U,
};
static const uint16_t g_ch_sym_off[11] = {
	0U, 34U, 69U, 103U, 137U, 171U, 206U, 240U, 274U, 308U, 343U,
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

static void fft_radix2_lut(float *buf, int n, int dir, const float *tc, const float *ts)
{
	int j = 0;
	for (int i = 1; i < n; i++) {
		int bit = n >> 1;
		for (; (j & bit) != 0; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) {
			float tr = buf[2 * i], ti = buf[2 * i + 1];
			buf[2 * i] = buf[2 * j];
			buf[2 * i + 1] = buf[2 * j + 1];
			buf[2 * j] = tr;
			buf[2 * j + 1] = ti;
		}
	}
	for (int len = 2; len <= n; len <<= 1) {
		const int half = len >> 1;
		const int step = n / len;
		for (int i = 0; i < n; i += len) {
			for (int k = 0; k < half; k++) {
				const float wr = tc[k * step];
				const float wi = (dir < 0) ? -ts[k * step] : ts[k * step];
				const int u = 2 * (i + k);
				const int v = 2 * (i + k + half);
				const float tr = buf[v] * wr - buf[v + 1] * wi;
				const float ti = buf[v] * wi + buf[v + 1] * wr;
				buf[v] = buf[u] - tr;
				buf[v + 1] = buf[u + 1] - ti;
				buf[u] += tr;
				buf[u + 1] += ti;
			}
		}
	}
}

static void init_twiddles(float *c, float *s, int n)
{
	for (int k = 0; k < n / 2; k++) {
		const float a = NB_TWO_PI * (float)k / (float)n;
		c[k] = cosf(a);
		s[k] = sinf(a);
	}
}

static void init_nb_filters(nonbiot_ws_t *ws)
{
	const float fc_a = 360000.0f / NONBIOT_FS_16M;
	float asum = 0.0f;
	for (int n = 0; n < 25; n++) {
		const float x = (float)(n - 12);
		const float sinc = (fabsf(x) < 1e-6f) ? 1.0f : (sinf(NB_TWO_PI * fc_a * x) / (NB_TWO_PI * fc_a * x));
		const float win = 0.5f - 0.5f * cosf(NB_TWO_PI * (float)n / 24.0f);
		ws->aa_fir[n] = sinc * win;
		asum += ws->aa_fir[n];
	}
	for (int n = 0; n < 25; n++) ws->aa_fir[n] /= (asum > 0.0f) ? asum : 1.0f;
	const float fc_b = 105000.0f / NONBIOT_FS_1M92;
	float bsum = 0.0f;
	for (int n = 0; n < 33; n++) {
		const float x = (float)(n - 16);
		const float sinc = (fabsf(x) < 1e-6f) ? 1.0f : (sinf(NB_TWO_PI * fc_b * x) / (NB_TWO_PI * fc_b * x));
		const float ph = NB_TWO_PI * (float)n / 32.0f;
		const float win = 0.42f - 0.5f * cosf(ph) + 0.08f * cosf(2.0f * ph);
		ws->nb_lpf[n] = sinc * win;
		bsum += ws->nb_lpf[n];
	}
	for (int n = 0; n < 33; n++) ws->nb_lpf[n] /= (bsum > 0.0f) ? bsum : 1.0f;
}

static void init_wola_and_aa(nonbiot_ws_t *ws)
{
	const float fc_w = 205000.0f / NONBIOT_FS_15M36;
	float wsum = 0.0f;
	for (uint32_t n = 0U; n < NONBIOT_L_WOLA; n++) {
		const float x = (float)n - 0.5f * (float)(NONBIOT_L_WOLA - 1U);
		const float sinc = (fabsf(x) < 1e-6f) ? 1.0f : (sinf(NB_TWO_PI * fc_w * x) / (NB_TWO_PI * fc_w * x));
		const float ph = NB_TWO_PI * (float)n / (float)(NONBIOT_L_WOLA - 1U);
		const float win = 0.35875f - 0.48829f * cosf(ph) + 0.14128f * cosf(2.0f * ph) - 0.01168f * cosf(3.0f * ph);
		ws->wola_h[n] = sinc * win;
		wsum += fabsf(ws->wola_h[n]);
	}
	const float inv = (wsum > 0.0f) ? (1.0f / wsum) : 1.0f;
	for (uint32_t n = 0U; n < NONBIOT_L_WOLA; n++) ws->wola_h[n] *= inv;
	init_nb_filters(ws);
}

static void init_tbcc_tables(nonbiot_ws_t *ws)
{
	int nw = 0;
	for (int j = 0; j < 3; j++) {
		for (int col = 0; col < 32; col++) {
			const int idx0 = (int)g_conv_perm[col] - 14;
			if (idx0 >= 0 && idx0 < 50 && nw < 150) ws->tbcc_wmap[nw++] = (uint8_t)(3 * idx0 + j);
			const int idx1 = (int)g_conv_perm[col] + 18;
			if (idx1 >= 0 && idx1 < 50 && nw < 150) ws->tbcc_wmap[nw++] = (uint8_t)(3 * idx1 + j);
		}
	}
	for (unsigned i = 0U; i < 32U; i++) {
		const unsigned reg = 2U * i;
		ws->tbcc_branch[i] = (uint8_t)(parity7(reg & 0133U) |
					       (parity7(reg & 0171U) << 1) |
					       (parity7(reg & 0165U) << 2));
	}
}

void nonbiot_npss_template_1m92(float out[NONBIOT_NPSS_LEN][2])
{
	int pos = 0;
	for (int m = 0; m < 11; m++) {
		const int l = 3 + m;
		const int cp = (l == 7) ? 10 : 9;
		const float sgn = (float)g_npss_s[m];
		for (int i = -cp; i < 128; i++) {
			float re = 0.0f, im = 0.0f;
			for (int n = 0; n < 11; n++) {
				const float zca = -NB_PI * 5.0f * (float)(n * (n + 1)) / 11.0f;
				const float zr = sgn * cosf(zca);
				const float zi = sgn * sinf(zca);
				const float tone_a = NB_TWO_PI * ((float)(n - 6) + 0.5f) * (float)i / 128.0f;
				const float cr = cosf(tone_a), si = sinf(tone_a);
				re += zr * cr - zi * si;
				im += zr * si + zi * cr;
			}
			out[pos][0] = re / 128.0f;
			out[pos][1] = im / 128.0f;
			pos++;
		}
	}
}

void nonbiot_init(nonbiot_ws_t *ws)
{
	if (!ws) return;
	memset(ws, 0, sizeof(*ws));
	init_twiddles(ws->fft64_c, ws->fft64_s, 64);
	init_twiddles(ws->fft32_c, ws->fft32_s, 32);
	init_twiddles(ws->fft128_c, ws->fft128_s, 128);
	init_wola_and_aa(ws);
	init_tbcc_tables(ws);
	for (int n = 0; n < 11; n++) {
		const float a = -NB_PI * 5.0f * (float)(n * (n + 1)) / 11.0f;
		ws->zc5_c[n] = cosf(a);
		ws->zc5_s[n] = sinf(a);
	}
	for (int m = 0; m < 262; m++) {
		const float a = NB_PI * (float)m / 131.0f;
		ws->nsss_lut_c[m] = cosf(a);
		ws->nsss_lut_s[m] = sinf(a);
	}
	nonbiot_npss_template_1m92(ws->npss_tpl);
	float e = 0.0f;
	for (uint32_t i = 0U; i < NONBIOT_NPSS_LEN; i++) {
		e += ws->npss_tpl[i][0] * ws->npss_tpl[i][0] + ws->npss_tpl[i][1] * ws->npss_tpl[i][1];
	}
	ws->npss_tpl_e = e;
}

void nonbiot_gold_seq(uint32_t c_init, uint8_t *out, uint32_t len)
{
	uint32_t x1 = 1U;
	uint32_t x2 = c_init & 0x7FFFFFFFU;
	for (uint32_t i = 0U; i < 1600U + len; i++) {
		if (i >= 1600U) out[i - 1600U] = (uint8_t)((x1 ^ x2) & 1U);
		const uint32_t b1 = (x1 ^ (x1 >> 3)) & 1U;
		const uint32_t b2 = (x2 ^ (x2 >> 1) ^ (x2 >> 2) ^ (x2 >> 3)) & 1U;
		x1 = (x1 >> 1) | (b1 << 30);
		x2 = (x2 >> 1) | (b2 << 30);
	}
}

void nonbiot_nsss_bq_gen(uint8_t q, int8_t out[128])
{
	const uint8_t mask = g_bq_mask[q & 3U];
	for (uint32_t m = 0U; m < 128U; m++) {
		out[m] = parity7((unsigned)(m & mask)) ? -1 : 1;
	}
}

void nonbiot_nsss_seq(uint16_t ncell_id, uint8_t nf_div2_mod4, float out_r[132], float out_i[132])
{
	const uint8_t q = (uint8_t)((ncell_id / 126U) & 3U);
	const uint32_t u = (uint32_t)(ncell_id % 126U) + 3U;
	int8_t bq[128];
	nonbiot_nsss_bq_gen(q, bq);
	for (uint32_t n = 0U; n < 132U; n++) {
		const uint32_t np = n % 131U;
		const float zca = -NB_PI * (float)u * (float)(np * (np + 1U)) / 131.0f;
		const float tha = -0.5f * NB_PI * (float)(nf_div2_mod4 & 3U) * (float)n;
		const float ang = zca + tha;
		const float b = (float)bq[n & 127U];
		out_r[n] = b * cosf(ang);
		out_i[n] = b * sinf(ang);
	}
}

void nonbiot_nrs_seq(uint8_t ns, uint8_t l_s, uint16_t ncell_id, float out_r[2], float out_i[2])
{
	const uint32_t c_init = (1024U * (7U * ((uint32_t)ns + 1U) + (uint32_t)l_s + 1U) *
				 (2U * (uint32_t)ncell_id + 1U) + 2U * (uint32_t)ncell_id + 1U);
	uint8_t c[224];
	nonbiot_gold_seq(c_init, c, 222U);
	for (int m = 0; m < 2; m++) {
		out_r[m] = (c[218 + 2 * m] ? -1.0f : 1.0f) * NB_SQRT1_2;
		out_i[m] = (c[219 + 2 * m] ? -1.0f : 1.0f) * NB_SQRT1_2;
	}
}

uint16_t nonbiot_crc16_lte(const uint8_t *bits, uint32_t len)
{
	uint16_t crc = 0U;
	for (uint32_t i = 0U; i < len; i++) {
		const uint16_t fb = (uint16_t)(((crc >> 15) & 1U) ^ (uint16_t)(bits[i] & 1U));
		crc = (uint16_t)(((uint32_t)crc << 1) & 0xFFFFU);
		if (fb) crc ^= 0x1021U;
	}
	return crc;
}

static uint32_t rd_bits(const uint8_t *bits, int pos, int n)
{
	uint32_t v = 0U;
	for (int i = 0; i < n; i++) v = (v << 1) | (uint32_t)(bits[pos + i] & 1U);
	return v;
}

static void wr_bits(uint8_t *bits, int pos, int n, uint32_t val)
{
	for (int i = 0; i < n; i++) bits[pos + i] = (uint8_t)((val >> (n - 1 - i)) & 1U);
}

void nonbiot_pack_mib_nb(const nonbiot_mib_t *mib, uint8_t bits[NONBIOT_MIB_BITS])
{
	memset(bits, 0, NONBIOT_MIB_BITS);
	wr_bits(bits, 0, 4, mib->sfn_msb);
	wr_bits(bits, 4, 2, mib->hyper_sfn_lsb);
	wr_bits(bits, 6, 4, mib->sched_sib1);
	wr_bits(bits, 10, 5, mib->sys_info_tag);
	wr_bits(bits, 15, 1, mib->ab_enabled ? 1U : 0U);
	wr_bits(bits, 16, 2, mib->op_mode);
	wr_bits(bits, 18, 5, mib->op_param);
	wr_bits(bits, 23, 11, mib->spare);
}

void nonbiot_unpack_mib_nb(const uint8_t bits[NONBIOT_MIB_BITS], uint8_t base_blk,
			   uint8_t nf_mod8, nonbiot_mib_t *out)
{
	memset(out, 0, sizeof(*out));
	out->ok = 1U;
	out->base_blk = base_blk & 7U;
	out->sfn_msb = (uint8_t)rd_bits(bits, 0, 4);
	out->hyper_sfn_lsb = (uint8_t)rd_bits(bits, 4, 2);
	out->sched_sib1 = (uint8_t)rd_bits(bits, 6, 4);
	out->sys_info_tag = (uint8_t)rd_bits(bits, 10, 5);
	out->ab_enabled = (uint8_t)rd_bits(bits, 15, 1);
	out->op_mode = (uint8_t)rd_bits(bits, 16, 2);
	out->op_param = (uint8_t)rd_bits(bits, 18, 5);
	out->spare = (uint16_t)rd_bits(bits, 23, 11);
	out->sfn = (uint16_t)(((uint16_t)out->sfn_msb << 6) |
			      ((uint16_t)out->base_blk << 3) |
			      (uint16_t)(nf_mod8 & 7U));
}

void nonbiot_encode_npbch_1600(const nonbiot_ws_t *ws, const nonbiot_mib_t *mib,
			       uint16_t ncell_id, uint8_t ports, uint8_t out[NONBIOT_NPBCH_BITS])
{
	uint8_t u[50];
	nonbiot_pack_mib_nb(mib, u);
	const uint16_t mask = (ports == 2U) ? NONBIOT_CRC_MASK_2P : NONBIOT_CRC_MASK_1P;
	const uint16_t crc = (uint16_t)(nonbiot_crc16_lte(u, 34U) ^ mask);
	wr_bits(u, 34, 16, crc);
	uint8_t d[150];
	unsigned reg = 0U;
	for (int i = 44; i < 50; i++) reg = (reg >> 1) | ((unsigned)(u[i] & 1U) << 5);
	for (int i = 0; i < 50; i++) {
		const unsigned full = reg | ((unsigned)(u[i] & 1U) << 6);
		d[3 * i + 0] = parity7(full & 0133U);
		d[3 * i + 1] = parity7(full & 0171U);
		d[3 * i + 2] = parity7(full & 0165U);
		reg = full >> 1;
	}
	uint8_t w[150];
	for (int i = 0; i < 150; i++) w[i] = d[ws->tbcc_wmap[i]];
	uint8_t g[NONBIOT_NPBCH_BITS];
	nonbiot_gold_seq(ncell_id, g, NONBIOT_NPBCH_BITS);
	for (uint32_t k = 0U; k < NONBIOT_NPBCH_BITS; k++) out[k] = (uint8_t)(w[k % 150U] ^ g[k]);
}

static void wola_dc_mean(const uint32_t *words, int n, float *mi, float *mq)
{
	float si = 0.0f, sq = 0.0f;
	for (int i = 0; i < n; i++) {
		si += rx_i(words[i]);
		sq += rx_q(words[i]);
	}
	*mi = si / (float)n;
	*mq = sq / (float)n;
}

static void wola_run_60ch(nonbiot_ws_t *ws, const uint32_t *words, int n_words,
			  float mi, float mq, int *n_frames_out, float ch_pwr[NONBIOT_NUM_CH])
{
	const int n_15 = (int)((float)(n_words - 2) * (24.0f / 25.0f));
	int n_frames = (n_15 - (int)NONBIOT_L_WOLA) / (int)NONBIOT_D_WOLA + 1;
	if (n_frames > (int)NONBIOT_MAX_CH_SAMP) n_frames = (int)NONBIOT_MAX_CH_SAMP;
	if (n_frames < 0) n_frames = 0;
	for (uint32_t c = 0U; c < NONBIOT_NUM_CH; c++) ch_pwr[c] = 0.0f;
	for (int h = 0; h < n_frames; h++) {
		const int base15 = h * (int)NONBIOT_D_WOLA;
		float acc_r[64] = { 0 }, acc_i[64] = { 0 };
		for (int p = 0; p < (int)NONBIOT_L_WOLA; p++) {
			const float t = (float)(base15 + p) * (25.0f / 24.0f);
			const int idx = (int)t;
			const float fr = t - (float)idx;
			const float ir = (1.0f - fr) * (rx_i(words[idx]) - mi) + fr * (rx_i(words[idx + 1]) - mi);
			const float iq = (1.0f - fr) * (rx_q(words[idx]) - mq) + fr * (rx_q(words[idx + 1]) - mq);
			const int bin = p & 63;
			acc_r[bin] += ir * ws->wola_h[p];
			acc_i[bin] += iq * ws->wola_h[p];
		}
		for (int b = 0; b < 64; b++) { ws->fft_tmp[2 * b] = acc_r[b]; ws->fft_tmp[2 * b + 1] = acc_i[b]; }
		fft_radix2_lut(ws->fft_tmp, 64, -1, ws->fft64_c, ws->fft64_s);
		const float odd_sgn = (h & 1) ? -1.0f : 1.0f;
		for (uint32_t c = 0U; c < NONBIOT_NUM_CH; c++) {
			const int m = ((int)c - 30 + 64) & 63;
			const float sgn = (m & 1) ? odd_sgn : 1.0f;
			const float vr = ws->fft_tmp[2 * m] * sgn;
			const float vi = ws->fft_tmp[2 * m + 1] * sgn;
			const int ir = (int)lrintf(vr * 64.0f);
			const int ii = (int)lrintf(vi * 64.0f);
			ws->ch_iq[c][h][0] = (int16_t)((ir > 32767) ? 32767 : (ir < -32768 ? -32768 : ir));
			ws->ch_iq[c][h][1] = (int16_t)((ii > 32767) ? 32767 : (ii < -32768 ? -32768 : ii));
			ch_pwr[c] += vr * vr + vi * vi;
		}
	}
	*n_frames_out = n_frames;
}

static float ch_npss_autocorr(nonbiot_ws_t *ws, uint32_t c, int nf, int *best_t)
{
	ws->buf_r[0] = 0.0f;
	ws->buf_i[0] = 0.0f;
	ws->se[0] = 0.0f;
	for (int n = 0; n < nf; n++) {
		const float xr = (float)ws->ch_iq[c][n][0];
		const float xi = (float)ws->ch_iq[c][n][1];
		ws->se[n + 1] = ws->se[n] + xr * xr + xi * xi;
		if (n + 34 < nf) {
			const float yr = (float)ws->ch_iq[c][n + 34][0];
			const float yi = (float)ws->ch_iq[c][n + 34][1];
			ws->buf_r[n + 1] = ws->buf_r[n] + xr * yr + xi * yi;
			ws->buf_i[n + 1] = ws->buf_i[n] + xr * yi - xi * yr;
		} else {
			ws->buf_r[n + 1] = ws->buf_r[n];
			ws->buf_i[n + 1] = ws->buf_i[n];
		}
	}
	const int max_t = nf - 376;
	const float min_e = 1e-3f * ws->se[nf] + 1e-4f;
	float best = 0.0f;
	*best_t = 0;
	for (int t = 0; t <= max_t; t += 2) {
		float rr = 0.0f, ri = 0.0f, ee = 0.0f;
		for (int m = 0; m < 10; m++) {
			const int a = t + (int)g_ch_sym_off[m];
			const int b = a + 32;
			const float sgn = (float)g_npss_p1[m];
			rr += sgn * (ws->buf_r[b] - ws->buf_r[a]);
			ri += sgn * (ws->buf_i[b] - ws->buf_i[a]);
			ee += 0.5f * ((ws->se[b] - ws->se[a]) + (ws->se[b + 34] - ws->se[a + 34]));
		}
		if (ee < min_e) continue;
		const float rho = sqrtf(rr * rr + ri * ri) / (ee + 1e-6f);
		if (rho > best) { best = rho; *best_t = t; }
	}
	const int lo = (*best_t > 2) ? (*best_t - 2) : 0;
	const int hi = (*best_t + 2 <= max_t) ? (*best_t + 2) : max_t;
	for (int t = lo; t <= hi; t++) {
		float rr = 0.0f, ri = 0.0f, ee = 0.0f;
		for (int m = 0; m < 10; m++) {
			const int a = t + (int)g_ch_sym_off[m];
			const int b = a + 32;
			const float sgn = (float)g_npss_p1[m];
			rr += sgn * (ws->buf_r[b] - ws->buf_r[a]);
			ri += sgn * (ws->buf_i[b] - ws->buf_i[a]);
			ee += 0.5f * ((ws->se[b] - ws->se[a]) + (ws->se[b + 34] - ws->se[a + 34]));
		}
		if (ee < min_e) continue;
		const float rho = sqrtf(rr * rr + ri * ri) / (ee + 1e-6f);
		if (rho > best) { best = rho; *best_t = t; }
	}
	return best;
}

static void npss_fft11_shift(nonbiot_ws_t *ws, uint32_t c, int t_pk, int nf, int hs)
{
	for (int m = 0; m < 11; m++) {
		const int st = t_pk + (int)g_ch_sym_off[m];
		for (int n = 0; n < 32; n++) {
			const int idx = (st + n < nf) ? (st + n) : (nf - 1);
			float xr = (float)ws->ch_iq[c][idx][0], xi = (float)ws->ch_iq[c][idx][1];
			if (hs) {
				const float a = -NB_PI * (float)n / 32.0f;
				const float ca = cosf(a), sa = sinf(a);
				const float tr = xr * ca - xi * sa;
				xi = xr * sa + xi * ca;
				xr = tr;
			}
			ws->fft_tmp[2 * n] = xr;
			ws->fft_tmp[2 * n + 1] = xi;
		}
		fft_radix2_lut(ws->fft_tmp, 32, -1, ws->fft32_c, ws->fft32_s);
		for (int k = 0; k < 32; k++) {
			ws->syms11[m][k][0] = ws->fft_tmp[2 * k];
			ws->syms11[m][k][1] = ws->fft_tmp[2 * k + 1];
		}
	}
}

static float ch_npss_zc_verify(nonbiot_ws_t *ws, uint32_t c, int t_pk, int nf,
			       float *off_hz_out, float *cfo_out)
{
	float best_rho = 0.0f;
	*off_hz_out = 0.0f;
	*cfo_out = 0.0f;
	for (int hs = 0; hs < 2; hs++) {
		npss_fft11_shift(ws, c, t_pk, nf, hs);
		for (int k0 = 0; k0 < 32; k0++) {
			const int ks = (k0 >= 16) ? (k0 - 32) : k0;
			const float f_grid = ((float)ks + 5.5f + 0.5f * (float)hs) * 15000.0f;
			if (fabsf(f_grid) > 130000.0f) continue;
			const float phi_g = NB_TWO_PI * f_grid * NB_TSYM_US;
			float cr[11], ci[11], esub = 0.0f;
			for (int m = 0; m < 11; m++) {
				float sr = 0.0f, si = 0.0f;
				for (int n = 0; n < 11; n++) {
					const int b = (k0 + n) & 31;
					const float yr = ws->syms11[m][b][0], yi = ws->syms11[m][b][1];
					sr += yr * ws->zc5_c[n] + yi * ws->zc5_s[n];
					si += yi * ws->zc5_c[n] - yr * ws->zc5_s[n];
					esub += yr * yr + yi * yi;
				}
				const float ca = cosf(-(float)m * phi_g), sa = sinf(-(float)m * phi_g);
				cr[m] = sr * ca - si * sa;
				ci[m] = sr * sa + si * ca;
			}
			float zr = 0.0f, zi = 0.0f;
			for (int m = 0; m < 10; m++) {
				const float sgn = (float)g_npss_p1[m];
				zr += sgn * (cr[m] * cr[m + 1] + ci[m] * ci[m + 1]);
				zi += sgn * (cr[m] * ci[m + 1] - ci[m] * cr[m + 1]);
			}
			const float dphi = atan2f(zi, zr);
			float tr = 0.0f, ti = 0.0f;
			for (int m = 0; m < 11; m++) {
				const float ca = cosf(-(float)m * dphi), sa = sinf(-(float)m * dphi);
				const float sgn = (float)g_npss_s[m];
				tr += sgn * (cr[m] * ca - ci[m] * sa);
				ti += sgn * (cr[m] * sa + ci[m] * ca);
			}
			const float cfo_try = dphi / (NB_TWO_PI * NB_TSYM_US);
			if (fabsf(cfo_try) > 5200.0f) continue;
			const float rho = sqrtf(tr * tr + ti * ti) / (sqrtf(121.0f * esub) + 1e-6f);
			if (rho > best_rho) {
				best_rho = rho;
				*cfo_out = cfo_try;
				*off_hz_out = f_grid + cfo_try;
			}
		}
	}
	return best_rho;
}

static float median_f60(const float in[NONBIOT_NUM_CH])
{
	float tmp[NONBIOT_NUM_CH];
	memcpy(tmp, in, sizeof(tmp));
	for (uint32_t i = 0U; i < NONBIOT_NUM_CH - 1U; i++) {
		for (uint32_t j = i + 1U; j < NONBIOT_NUM_CH; j++) {
			if (tmp[j] < tmp[i]) { float t = tmp[i]; tmp[i] = tmp[j]; tmp[j] = t; }
		}
	}
	return tmp[NONBIOT_NUM_CH / 2U];
}

static void collect_best_npss(nonbiot_scan_out_t *out, uint32_t c, int32_t off_hz,
			      float rho_a, float rho_z, float cfo_hz, float t_raw,
			      float scores[NONBIOT_MAX_HITS], float dbfs[NONBIOT_MAX_HITS])
{
	const float snr_db = (rho_z < 0.999f) ? (10.0f * log10f((rho_z * rho_z) / (1.0f - rho_z * rho_z))) : 30.0f;
	const float sc = out->ch_dbfs[c] + 20.0f * log10f(rho_z);
	for (uint8_t i = 0U; i < out->n_hits; i++) {
		const int32_t df = (off_hz > out->hits[i].offset_hz)
			? (off_hz - out->hits[i].offset_hz) : (out->hits[i].offset_hz - off_hz);
		const int dc = ((int)c > (int)out->hits[i].ch) ? ((int)c - (int)out->hits[i].ch) : ((int)out->hits[i].ch - (int)c);
		const float dt = fabsf(t_raw - out->hits[i].t_raw_16m);
		const bool same_sig = (df <= 150000);
		const bool wola_ghost = (dc <= 6 && dt <= 1500.0f && fabsf(out->ch_dbfs[c] - dbfs[i]) >= 12.0f);
		if (same_sig || wola_ghost) {
			if (sc > scores[i]) {
				out->hits[i].ch = (uint8_t)c; out->hits[i].offset_hz = off_hz;
				out->hits[i].rho_auto = rho_a; out->hits[i].rho_zc = rho_z;
				out->hits[i].snr_db = snr_db; out->hits[i].cfo_hz = cfo_hz;
				out->hits[i].t_raw_16m = t_raw;
				scores[i] = sc; dbfs[i] = out->ch_dbfs[c];
			}
			return;
		}
	}
	int slot = (int)out->n_hits;
	if (slot >= (int)NONBIOT_MAX_HITS) {
		slot = 0;
		for (int i = 1; i < (int)NONBIOT_MAX_HITS; i++) if (scores[i] < scores[slot]) slot = i;
		if (sc <= scores[slot]) return;
	} else {
		out->n_hits++;
	}
	nonbiot_npss_hit_t *h = &out->hits[slot];
	h->ch = (uint8_t)c; h->offset_hz = off_hz;
	h->rho_auto = rho_a; h->rho_zc = rho_z;
	h->snr_db = snr_db; h->cfo_hz = cfo_hz; h->t_raw_16m = t_raw;
	scores[slot] = sc; dbfs[slot] = out->ch_dbfs[c];
}

int nonbiot_scan_60ch_16m(nonbiot_ws_t *ws, const uint32_t *words, int n_words,
			  nonbiot_scan_out_t *out)
{
	if (!ws || !words || !out || n_words < 16000) return -1;
	memset(out, 0, sizeof(*out));
	float mi = 0.0f, mq = 0.0f, ch_pwr[NONBIOT_NUM_CH];
	wola_dc_mean(words, n_words, &mi, &mq);
	int nf = 0;
	wola_run_60ch(ws, words, n_words, mi, mq, &nf, ch_pwr);
	if (nf < 400) return -2;
	const float ref_e = 511.0f * 511.0f * (float)nf;
	for (uint32_t c = 0U; c < NONBIOT_NUM_CH; c++) {
		const float p = ch_pwr[c] / ref_e;
		out->ch_dbfs[c] = (p > 1e-12f) ? (10.0f * log10f(p)) : -96.0f;
	}
	out->win_floor_dbfs = median_f60(out->ch_dbfs);
	float scores[NONBIOT_MAX_HITS] = { 0 }, dbfs[NONBIOT_MAX_HITS] = { 0 };
	for (uint32_t c = 0U; c < NONBIOT_NUM_CH; c++) {
		if (out->ch_dbfs[c] < -78.0f) continue;
		int best_t = 0;
		const float rho_a = ch_npss_autocorr(ws, c, nf, &best_t);
		if (rho_a > out->max_rho_a) out->max_rho_a = rho_a;
		if (rho_a < 0.24f) continue;
		float off_hz = 0.0f, cfo_hz = 0.0f;
		const float rho_z = ch_npss_zc_verify(ws, c, best_t, nf, &off_hz, &cfo_hz);
		if (rho_z > out->max_rho_z) out->max_rho_z = rho_z;
		if (rho_z < 0.50f || fabsf(off_hz - cfo_hz) > 130000.0f) continue;
		const int32_t total = (int32_t)lrintf(((float)c - 30.0f) * NONBIOT_CH_SPACING + off_hz);
		const float t_raw = (float)(best_t * (int)NONBIOT_D_WOLA) * (25.0f / 24.0f);
		collect_best_npss(out, c, total, rho_a, rho_z, cfo_hz, t_raw, scores, dbfs);
	}
	return 0;
}

static void apply_nb_lpf_1m92(nonbiot_ws_t *ws, float iq[][2], int n)
{
	if (n > (int)NONBIOT_MAX_NB_SAMP) n = (int)NONBIOT_MAX_NB_SAMP;
	for (int k = 0; k < n; k++) {
		ws->nb_d1r[k] = iq[k][0];
		ws->nb_d1i[k] = iq[k][1];
	}
	for (int k = 0; k < n; k++) {
		float sr = 0.0f, si = 0.0f;
		for (int p = 0; p < 33; p++) {
			const int j = k + p - 16;
			if (j >= 0 && j < n) {
				const float h = ws->nb_lpf[p];
				sr += h * ws->nb_d1r[j];
				si += h * ws->nb_d1i[j];
			}
		}
		iq[k][0] = sr;
		iq[k][1] = si;
	}
}

int nonbiot_decimate_16m_to_1m92(nonbiot_ws_t *ws, const uint32_t *words, int n_words,
				 float mix_hz, float out_iq[][2], int max_out)
{
	if (!ws || !words || !out_iq || n_words < 64 || max_out < 1) return 0;
	float mi = 0.0f, mq = 0.0f;
	wola_dc_mean(words, n_words, &mi, &mq);
	int n_out = (int)((float)(n_words - 28) * (3.0f / 25.0f));
	if (n_out > max_out) n_out = max_out;
	if (n_out > (int)NONBIOT_MAX_NB_SAMP) n_out = (int)NONBIOT_MAX_NB_SAMP;
	const float wstep = -NB_TWO_PI * mix_hz / NONBIOT_FS_16M;
	const float dwr = cosf(wstep), dwi = sinf(wstep);
	for (int k = 0; k < n_out; k++) {
		const float t0 = (float)k * (25.0f / 3.0f) + 12.0f;
		const int base = (int)t0;
		const float fr = t0 - (float)base;
		const float ang0 = wstep * ((float)(base - 12) + fr);
		float cr = cosf(ang0), ci = sinf(ang0);
		float sr = 0.0f, si = 0.0f;
		for (int p = 0; p < 25; p++) {
			const int idx = base + p - 12;
			const float a = (idx >= 0 && idx < n_words) ? (rx_i(words[idx]) - mi) : 0.0f;
			const float b = (idx >= 0 && idx < n_words) ? (rx_q(words[idx]) - mq) : 0.0f;
			const float a1 = (idx + 1 >= 0 && idx + 1 < n_words) ? (rx_i(words[idx + 1]) - mi) : 0.0f;
			const float b1 = (idx + 1 >= 0 && idx + 1 < n_words) ? (rx_q(words[idx + 1]) - mq) : 0.0f;
			const float ir = (1.0f - fr) * a + fr * a1;
			const float iq = (1.0f - fr) * b + fr * b1;
			sr += ws->aa_fir[p] * (ir * cr - iq * ci);
			si += ws->aa_fir[p] * (ir * ci + iq * cr);
			const float ncr = cr * dwr - ci * dwi;
			ci = cr * dwi + ci * dwr;
			cr = ncr;
		}
		out_iq[k][0] = sr;
		out_iq[k][1] = si;
	}
	apply_nb_lpf_1m92(ws, out_iq, n_out);
	return n_out;
}

static float npss_coarse_1m92(nonbiot_ws_t *ws, const float iq[][2], int n,
			      int *best_t, float *cfo_out)
{
	ws->nb_d1r[0] = 0.0f; ws->nb_d1i[0] = 0.0f; ws->nb_se[0] = 0.0f;
	for (int i = 0; i < n; i++) {
		const float xr = iq[i][0], xi = iq[i][1];
		ws->nb_se[i + 1] = ws->nb_se[i] + xr * xr + xi * xi;
		if (i + 137 < n) {
			const float yr = iq[i + 137][0], yi = iq[i + 137][1];
			ws->nb_d1r[i + 1] = ws->nb_d1r[i] + xr * yr + xi * yi;
			ws->nb_d1i[i + 1] = ws->nb_d1i[i] + xr * yi - xi * yr;
		} else {
			ws->nb_d1r[i + 1] = ws->nb_d1r[i];
			ws->nb_d1i[i + 1] = ws->nb_d1i[i];
		}
	}
	const int max_t = n - (int)NONBIOT_NPSS_LEN;
	const float min_e = 1e-3f * ws->nb_se[n] + 1e-4f;
	float best = 0.0f, br = 1.0f, bi = 0.0f;
	*best_t = 0;
	for (int t = 0; t <= max_t; t += 4) {
		float rr = 0.0f, ri = 0.0f, ee = 0.0f;
		for (int m = 0; m < 10; m++) {
			const int a = t + (int)g_sf_sym_off[3 + m] - 412;
			const int b = a + 128;
			const float sgn = (float)g_npss_p1[m];
			rr += sgn * (ws->nb_d1r[b] - ws->nb_d1r[a]);
			ri += sgn * (ws->nb_d1i[b] - ws->nb_d1i[a]);
			ee += 0.5f * ((ws->nb_se[b] - ws->nb_se[a]) + (ws->nb_se[b + 137] - ws->nb_se[a + 137]));
		}
		if (ee < min_e) continue;
		const float rho = sqrtf(rr * rr + ri * ri) / (ee + 1e-6f);
		if (rho > best) { best = rho; *best_t = t; br = rr; bi = ri; }
	}
	*cfo_out = atan2f(bi, br) / (NB_TWO_PI * NB_TSYM_US);
	return best;
}

bool nonbiot_npss_lock_1m92(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			    nonbiot_npss_lock_t *out)
{
	if (!ws || !iq || !out || n_samps < (int)NONBIOT_NPSS_LEN + 8) return false;
	memset(out, 0, sizeof(*out));
	int t_c = 0;
	float cfo_c = 0.0f;
	const float rho_a = npss_coarse_1m92(ws, iq, n_samps, &t_c, &cfo_c);
	out->rho_auto = rho_a;
	if (rho_a < 0.28f) return false;
	const int lo = (t_c > 16) ? (t_c - 16) : 0;
	const int max_t = n_samps - (int)NONBIOT_NPSS_LEN;
	const int hi = (t_c + 16 < max_t) ? (t_c + 16) : max_t;
	float best_mf = 0.0f, best_t = (float)t_c;
	const float wstep = -NB_TWO_PI * cfo_c / NONBIOT_FS_1M92;
	for (int t = lo; t <= hi; t++) {
		float rr = 0.0f, ri = 0.0f, ee = 0.0f;
		float cr = 1.0f, ci = 0.0f;
		const float wr = cosf(wstep), wi = sinf(wstep);
		for (int i = 0; i < (int)NONBIOT_NPSS_LEN; i++) {
			const float xr = iq[t + i][0], xi = iq[t + i][1];
			const float dr = xr * cr - xi * ci;
			const float di = xr * ci + xi * cr;
			rr += dr * ws->npss_tpl[i][0] + di * ws->npss_tpl[i][1];
			ri += di * ws->npss_tpl[i][0] - dr * ws->npss_tpl[i][1];
			ee += xr * xr + xi * xi;
			const float ncr = cr * wr - ci * wi;
			ci = cr * wi + ci * wr;
			cr = ncr;
			if ((i & 255) == 255) { const float inv = 1.0f / sqrtf(cr * cr + ci * ci); cr *= inv; ci *= inv; }
		}
		const float rho = sqrtf(rr * rr + ri * ri) / (sqrtf(ws->npss_tpl_e * ee) + 1e-6f);
		if (rho > best_mf) { best_mf = rho; best_t = (float)t; }
	}
	out->l3_cp_start = (int32_t)best_t;
	out->sf5_start = (int32_t)best_t - 412;
	out->rho_mf = best_mf;
	out->cfo_hz = cfo_c;
	out->snr_db = (best_mf < 0.999f) ? (10.0f * log10f((best_mf * best_mf) / (1.0f - best_mf * best_mf))) : 30.0f;
	out->locked = (best_mf >= 0.45f) ? 1U : 0U;
	return out->locked != 0U;
}

static void extract_ofdm_12(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			    int32_t sf_start, int l, float cfo_hz,
			    float out_r[12], float out_i[12])
{
	const int32_t st = sf_start + (int32_t)g_sf_sym_off[l] - 4;
	const float wh = -NB_PI / 128.0f;
	const float wc = -NB_TWO_PI * cfo_hz / NONBIOT_FS_1M92;
	for (int n = 0; n < 128; n++) {
		const int32_t idx = st + n;
		const float xr = (idx >= 0 && idx < n_samps) ? iq[idx][0] : 0.0f;
		const float xi = (idx >= 0 && idx < n_samps) ? iq[idx][1] : 0.0f;
		const float a = wh * (float)n + wc * (float)idx;
		const float ca = cosf(a), sa = sinf(a);
		ws->fft_tmp[2 * n] = xr * ca - xi * sa;
		ws->fft_tmp[2 * n + 1] = xr * sa + xi * ca;
	}
	fft_radix2_lut(ws->fft_tmp, 128, -1, ws->fft128_c, ws->fft128_s);
	for (int k = 0; k < 12; k++) {
		const int b_s = k - 6;
		const int b = (b_s + 128) & 127;
		const float ph = NB_TWO_PI * (float)b_s * 4.0f / 128.0f;
		const float cp = cosf(ph), sp = sinf(ph);
		const float yr = ws->fft_tmp[2 * b], yi = ws->fft_tmp[2 * b + 1];
		out_r[k] = (yr * cp - yi * sp) / 128.0f;
		out_i[k] = (yr * sp + yi * cp) / 128.0f;
	}
}

bool nonbiot_decode_nsss_1m92(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			      int32_t sf9_start, float cfo_hz, nonbiot_nsss_out_t *out)
{
	if (!ws || !iq || !out || sf9_start < 0 || sf9_start + 1900 > n_samps) return false;
	memset(out, 0, sizeof(*out));
	float yr[132], yi[132], ey = 0.0f;
	for (int m = 0; m < 11; m++) {
		extract_ofdm_12(ws, iq, n_samps, sf9_start, 3 + m, cfo_hz, &yr[12 * m], &yi[12 * m]);
	}
	for (int n = 0; n < 132; n++) ey += yr[n] * yr[n] + yi[n] * yi[n];
	if (ey < 1e-9f) return false;
	float best_mag = 0.0f;
	int best_u = 3, best_q = 0, best_nf = 0;
	for (int u = 3; u <= 128; u++) {
		float pr[132], pi[132];
		for (int n = 0; n < 132; n++) {
			const int np = n % 131;
			const int idx = (u * np * (np + 1)) % 262;
			const float cr = ws->nsss_lut_c[idx], ci = ws->nsss_lut_s[idx];
			pr[n] = yr[n] * cr - yi[n] * ci;
			pi[n] = yr[n] * ci + yi[n] * cr;
		}
		for (int q = 0; q < 4; q++) {
			float sr[4] = { 0 }, si[4] = { 0 };
			const uint8_t mask = g_bq_mask[q];
			for (int n = 0; n < 132; n++) {
				const float b = parity7((unsigned)(n & 127) & mask) ? -1.0f : 1.0f;
				sr[n & 3] += b * pr[n];
				si[n & 3] += b * pi[n];
			}
			for (int nf = 0; nf < 4; nf++) {
				float tr = 0.0f, ti = 0.0f;
				for (int p = 0; p < 4; p++) {
					const int ph = (nf * p) & 3;
					const float ar = (ph == 0) ? 1.0f : (ph == 2 ? -1.0f : 0.0f);
					const float ai = (ph == 1) ? 1.0f : (ph == 3 ? -1.0f : 0.0f);
					tr += sr[p] * ar - si[p] * ai;
					ti += sr[p] * ai + si[p] * ar;
				}
				const float mag = sqrtf(tr * tr + ti * ti);
				if (mag > best_mag) { best_mag = mag; best_u = u; best_q = q; best_nf = nf; }
			}
		}
	}
	const float rho = best_mag / sqrtf(132.0f * ey);
	out->ncell_id = (uint16_t)(126 * best_q + (best_u - 3));
	out->nf_div2_mod4 = (uint8_t)best_nf;
	out->rho_nsss = rho;
	out->snr_db = (rho < 0.999f) ? (10.0f * log10f((rho * rho) / (1.0f - rho * rho))) : 30.0f;
	out->found = (rho >= 0.35f) ? 1U : 0U;
	return out->found != 0U;
}

bool nonbiot_est_nrs_sf0(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			 int32_t sf0_start, uint16_t ncell_id, float cfo_hz,
			 float h0[2], float h1[2], float *snr_db_out)
{
	if (!ws || !iq || !h0 || !h1 || sf0_start < 0 || sf0_start + 1900 > n_samps) return false;
	float s0r = 0.0f, s0i = 0.0f, s1r = 0.0f, s1i = 0.0f, pe = 0.0f;
	const uint8_t vsh = (uint8_t)(ncell_id % 6U);
	for (uint8_t ns = 0U; ns < 2U; ns++) {
		for (uint8_t ls = 5U; ls <= 6U; ls++) {
			float yr[12], yi[12], rr[2], ri[2];
			extract_ofdm_12(ws, iq, n_samps, sf0_start, (int)(7U * ns + ls), cfo_hz, yr, yi);
			nonbiot_nrs_seq(ns, ls, ncell_id, rr, ri);
			for (int m = 0; m < 2; m++) {
				const int k0 = (int)((vsh + (ls == 6U ? 3U : 0U)) % 6U) + 6 * m;
				const int k1 = (int)((vsh + (ls == 5U ? 3U : 0U)) % 6U) + 6 * m;
				s0r += yr[k0] * rr[m] + yi[k0] * ri[m];
				s0i += yi[k0] * rr[m] - yr[k0] * ri[m];
				s1r += yr[k1] * rr[m] + yi[k1] * ri[m];
				s1i += yi[k1] * rr[m] - yr[k1] * ri[m];
				pe += yr[k0] * yr[k0] + yi[k0] * yi[k0];
			}
		}
	}
	h0[0] = s0r * 0.125f; h0[1] = s0i * 0.125f;
	h1[0] = s1r * 0.125f; h1[1] = s1i * 0.125f;
	const float h0p = h0[0] * h0[0] + h0[1] * h0[1];
	if (snr_db_out) {
		const float sig = 8.0f * h0p;
		const float noi = (pe > sig + 1e-12f) ? (pe - sig) : 1e-12f;
		*snr_db_out = 10.0f * log10f((sig + 1e-12f) / noi);
	}
	return h0p > 1e-12f;
}

void nonbiot_npbch_acc_reset(nonbiot_npbch_acc_t *acc, uint16_t ncell_id)
{
	if (!acc) return;
	memset(acc, 0, sizeof(*acc));
	acc->ncell_id = ncell_id;
}

static void extract_npbch_100(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			      int32_t sf0_start, uint16_t ncell_id, float cfo_hz,
			      float out_r[100], float out_i[100])
{
	int p = 0;
	const int nrs_k3 = (int)(ncell_id % 3U);
	for (int l = 3; l < 14; l++) {
		float yr[12], yi[12];
		extract_ofdm_12(ws, iq, n_samps, sf0_start, l, cfo_hz, yr, yi);
		const bool skip_nrs = ((l >= 4 && l <= 8) || (l >= 11 && l <= 13));
		for (int k = 0; k < 12; k++) {
			if (skip_nrs && (k % 3) == nrs_k3) continue;
			if (p < 100) { out_r[p] = yr[k]; out_i[p] = yi[k]; p++; }
		}
	}
}

static void accum_npbch_blk(const float yr[100], const float yi[100], const uint8_t th_bits[200],
			    const float h0[2], const float h1[2], uint8_t sblk,
			    nonbiot_npbch_acc_t *acc)
{
	static const float thr[4] = { 1.0f, -1.0f, 0.0f, 0.0f };
	static const float thi[4] = { 0.0f, 0.0f, 1.0f, -1.0f };
	const float n1 = h0[0] * h0[0] + h0[1] * h0[1] + 1e-9f;
	const float n2 = n1 + h1[0] * h1[0] + h1[1] * h1[1];
	for (int rel = 0; rel < 2; rel++) {
		float dr[100], di[100];
		for (int i = 0; i < 100; i++) {
			if (rel) {
				const int idx = ((int)th_bits[2 * i] << 1) | (int)th_bits[2 * i + 1];
				dr[i] = yr[i] * thr[idx] + yi[i] * thi[idx];
				di[i] = yi[i] * thr[idx] - yr[i] * thi[idx];
			} else { dr[i] = yr[i]; di[i] = yi[i]; }
		}
		for (int i = 0; i < 100; i++) {
			acc->blk_soft[rel][0][sblk][2 * i] += (h0[0] * dr[i] + h0[1] * di[i]) / n1;
			acc->blk_soft[rel][0][sblk][2 * i + 1] += (h0[0] * di[i] - h0[1] * dr[i]) / n1;
		}
		for (int i = 0; i < 100; i += 2) {
			const float s0r = NB_SQRT2 * (h0[0] * dr[i] + h0[1] * di[i] + h1[0] * dr[i + 1] + h1[1] * di[i + 1]) / n2;
			const float s0i = NB_SQRT2 * (h0[0] * di[i] - h0[1] * dr[i] - h1[0] * di[i + 1] + h1[1] * dr[i + 1]) / n2;
			const float s1r = NB_SQRT2 * (h0[0] * dr[i + 1] + h0[1] * di[i + 1] - h1[0] * dr[i] - h1[1] * di[i]) / n2;
			const float s1i = NB_SQRT2 * (h0[0] * di[i + 1] - h0[1] * dr[i + 1] + h1[0] * di[i] - h1[1] * dr[i]) / n2;
			acc->blk_soft[rel][1][sblk][2 * i] += s0r;
			acc->blk_soft[rel][1][sblk][2 * i + 1] += s0i;
			acc->blk_soft[rel][1][sblk][2 * i + 2] += s1r;
			acc->blk_soft[rel][1][sblk][2 * i + 3] += s1i;
		}
		acc->blk_cnt[rel][0][sblk]++;
		acc->blk_cnt[rel][1][sblk]++;
	}
}

bool nonbiot_npbch_accum_sf0(nonbiot_ws_t *ws, const float iq[][2], int n_samps,
			     int32_t sf0_start, uint8_t sub_blk, uint8_t nf_mod8, float cfo_hz,
			     nonbiot_npbch_acc_t *acc)
{
	if (!ws || !iq || !acc || sf0_start < 0 || sf0_start + 1900 > n_samps) return false;
	float h0[2], h1[2], yr[100], yi[100];
	if (!nonbiot_est_nrs_sf0(ws, iq, n_samps, sf0_start, acc->ncell_id, cfo_hz, h0, h1, NULL)) return false;
	extract_npbch_100(ws, iq, n_samps, sf0_start, acc->ncell_id, cfo_hz, yr, yi);
	const uint8_t nf8 = nf_mod8 & 7U;
	const uint32_t c_init = (((uint32_t)acc->ncell_id + 1U) *
				 ((uint32_t)nf8 + 1U) * ((uint32_t)nf8 + 1U) * ((uint32_t)nf8 + 1U) << 9) +
				(uint32_t)acc->ncell_id;
	uint8_t th_bits[200];
	nonbiot_gold_seq(c_init, th_bits, 200U);
	accum_npbch_blk(yr, yi, th_bits, h0, h1, sub_blk & 7U, acc);
	return true;
}

static void tb_viterbi_50(nonbiot_ws_t *ws, const float llr[150], uint8_t out[50])
{
	float peak = 1e-12f;
	for (int i = 0; i < 150; i++) {
		const float m = fabsf(llr[i]);
		if (m > peak) peak = m;
	}
	const float sc = 4096.0f / peak;
	for (int i = 0; i < 150; i++) ws->vit_soft[i] = (int16_t)(llr[i] * sc);
	memset(ws->vit_pm, 0, sizeof(ws->vit_pm));
	int32_t *prev = ws->vit_pm[0], *next = ws->vit_pm[1];
	for (int copy = 0; copy < 3; copy++) {
		for (int i = 0; i < 50; i++) {
			const int16_t *in = &ws->vit_soft[3 * i];
			int32_t met[8];
			for (unsigned b = 0U; b < 8U; b++) {
				met[b] = ((b & 1U) ? -in[0] : in[0]) + ((b & 2U) ? -in[1] : in[1]) + ((b & 4U) ? -in[2] : in[2]);
			}
			uint32_t lo = 0U, hi = 0U;
			for (int st = 31; st >= 0; st--) {
				const int32_t ev = prev[2 * st], od = prev[2 * st + 1], bm = met[ws->tbcc_branch[st]];
				const bool clo = (od - bm) > (ev + bm);
				const bool chi = (od + bm) > (ev - bm);
				next[st] = clo ? (od - bm) : (ev + bm);
				next[st + 32] = chi ? (od + bm) : (ev - bm);
				lo = (lo << 1) | (uint32_t)clo;
				hi = (hi << 1) | (uint32_t)chi;
			}
			ws->vit_tb[copy * 50 + i] = ((uint64_t)hi << 32) | (uint64_t)lo;
			int32_t *tmp = prev; prev = next; next = tmp;
		}
	}
	unsigned state = 0U;
	for (unsigned i = 1U; i < 64U; i++) if (prev[i] > prev[state]) state = i;
	for (int t = 149; t >= 100; t--) state = ((state << 1) & 63U) | (unsigned)((ws->vit_tb[t] >> state) & 1U);
	for (int t = 99; t >= 50; t--) {
		out[t - 50] = (uint8_t)(state >> 5);
		state = ((state << 1) & 63U) | (unsigned)((ws->vit_tb[t] >> state) & 1U);
	}
}

bool nonbiot_npbch_try_decode(nonbiot_ws_t *ws, const nonbiot_npbch_acc_t *acc,
			      nonbiot_mib_t *out)
{
	if (!ws || !acc || !out) return false;
	memset(out, 0, sizeof(*out));
	nonbiot_gold_seq(acc->ncell_id, ws->gold, NONBIOT_NPBCH_BITS);
	static const uint16_t masks[2] = { NONBIOT_CRC_MASK_1P, NONBIOT_CRC_MASK_2P };
	for (int rel = 1; rel >= 0; rel--) {
		for (int pm = 1; pm >= 0; pm--) {
			for (int base = 0; base < 8; base++) {
				float dllr[150] = { 0 };
				int populated = 0;
				for (int sidx = 0; sidx < 8; sidx++) {
					const uint8_t cnt = acc->blk_cnt[rel][pm][sidx];
					if (!cnt) continue;
					populated++;
					const int blk = (base + sidx) & 7;
					const float inv = 1.0f / (float)cnt;
					for (uint32_t j = 0U; j < NONBIOT_NPBCH_BLK; j++) {
						const uint32_t k = (uint32_t)blk * NONBIOT_NPBCH_BLK + j;
						const float g = ws->gold[k] ? -1.0f : 1.0f;
						dllr[ws->tbcc_wmap[k % 150U]] += acc->blk_soft[rel][pm][sidx][j] * inv * g;
					}
				}
				if (populated == 0) continue;
				uint8_t bits[50];
				tb_viterbi_50(ws, dllr, bits);
				const uint16_t calc = (uint16_t)(nonbiot_crc16_lte(bits, 34U) ^ masks[pm]);
				const uint16_t rx = (uint16_t)rd_bits(bits, 34, 16);
				if (calc == rx) {
					nonbiot_unpack_mib_nb(bits, (uint8_t)base, acc->nf_mod8_first, out);
					out->ports = (uint8_t)(pm ? 2U : 1U);
					out->rel14 = (uint8_t)rel;
					return true;
				}
			}
		}
	}
	return false;
}

uint64_t nonbiot_frame_cycles(int32_t xtal_ppb)
{
	const double scale = 1.0 + (double)xtal_ppb * 1e-9;
	return (uint64_t)llround(2400000.0 * scale);
}

const char *nonbiot_opmode_name(uint8_t op_mode)
{
	switch (op_mode & 3U) {
	case 0U: return "inband-same";
	case 1U: return "inband-diff";
	case 2U: return "guardband";
	default: return "standalone";
	}
}
