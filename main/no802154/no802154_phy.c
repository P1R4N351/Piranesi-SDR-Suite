/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* IEEE 802.15.4-2020 §12.2 2450 MHz O-QPSK half-sine DSSS receiver.
 * Zero heap allocation inside DSP paths; all loops statically bounded (NASA P10). */
#include "no802154.h"

#include <math.h>
#include <string.h>

#define NB_PI      3.14159265358979323846f
#define NB_TWO_PI  6.28318530717958647692f
#define NB_TC_S    0.5e-6f
#define NB_TSYM_S  16.0e-6f
#define NB_SFD_THR 0.34f
#define NB_MAX_PRE 8

static const uint8_t g_s0[32] = {
	1, 1, 0, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 1, 1,
	0, 1, 0, 1, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 1, 0
};

static const float g_hs[4] = {
	0.38268343f, 0.92387953f, 0.92387953f, 0.38268343f
};

static inline float rx_i10(uint32_t w)
{
	return (float)((int32_t)(w << 12) >> 22);
}

static inline float rx_q10(uint32_t w)
{
	return (float)((int32_t)(w << 22) >> 22);
}

static void build_symbol_chips(uint8_t sym, uint8_t chips[32])
{
	const uint8_t base = (uint8_t)(sym & 7U);
	const uint8_t inv_odd = (uint8_t)((sym >> 3) & 1U);
	for (int k = 0; k < 32; k++) {
		uint8_t c = g_s0[(k - 4 * (int)base) & 31];
		if (inv_odd && (k & 1)) c ^= 1U;
		chips[k] = c;
	}
}

void no802154_init(no802154_ws_t *ws)
{
	if (!ws) return;
	memset(ws->ri, 0, sizeof(ws->ri));
	memset(ws->rq, 0, sizeof(ws->rq));
	memset(ws->di, 0, sizeof(ws->di));
	memset(ws->dq, 0, sizeof(ws->dq));
	for (int s = 0; s < 16; s++) {
		uint8_t chips[32];
		float q_del[NO802154_SYM_SAMPS];
		build_symbol_chips((uint8_t)s, chips);
		memset(q_del, 0, sizeof(q_del));
		for (int m = 0; m < 16; m++) {
			const float bi = chips[2 * m] ? 1.0f : -1.0f;
			const float bq = chips[2 * m + 1] ? 1.0f : -1.0f;
			for (int u = 0; u < 4; u++) {
				const int ti = (4 * m + u) & 63;
				const int tq = (4 * m + 2 + u) & 63;
				ws->ri[s][ti] += bi * g_hs[u];
				ws->rq[s][ti] += bq * g_hs[u];
				q_del[tq] += bq * g_hs[u];
			}
		}
		float de = 0.0f;
		for (int t = 0; t < (int)NO802154_SYM_SAMPS; t++) {
			const int p = (t - 2) & 63;
			const float ar = ws->ri[s][t], ai = q_del[t];
			const float br = ws->ri[s][p], bi = q_del[p];
			ws->di[s][t] = ar * br + ai * bi;
			ws->dq[s][t] = ai * br - ar * bi;
			de += ws->di[s][t] * ws->di[s][t] + ws->dq[s][t] * ws->dq[s][t];
		}
		ws->d_energy[s] = de;
	}
	ws->ready = true;
}

uint16_t no802154_crc16(const uint8_t *data, size_t len)
{
	uint16_t crc = 0x0000U;
	if (!data) return crc;
	for (size_t i = 0U; i < len && i < (size_t)NO802154_MAX_MPDU; i++) {
		crc ^= (uint16_t)data[i];
		for (int b = 0; b < 8; b++) {
			if (crc & 1U) crc = (uint16_t)((crc >> 1) ^ 0x8408U);
			else crc = (uint16_t)(crc >> 1);
		}
	}
	return crc;
}

static int build_lpf_taps(int dec, float fs_in, float mix_hz,
			  float cr[NO802154_MAX_TAPS], float ci[NO802154_MAX_TAPS])
{
	const int taps = 2 * dec + 1;
	const int half = dec;
	const float fc = 1.35e6f / fs_in;
	const float w_mix = -NB_TWO_PI * mix_hz / fs_in;
	float gsum = 0.0f;
	for (int t = 0; t < taps; t++) {
		const float x = (float)(t - half);
		const float sinc = (t == half) ? (2.0f * fc)
					       : (sinf(NB_TWO_PI * fc * x) / (NB_PI * x));
		const float win = 0.54f - 0.46f * cosf(NB_TWO_PI * (float)t / (float)(taps - 1));
		const float g = sinc * win;
		gsum += g;
		cr[t] = g * cosf(w_mix * x);
		ci[t] = g * sinf(w_mix * x);
	}
	const float inv = (gsum > 1e-9f) ? (1.0f / gsum) : 1.0f;
	for (int t = 0; t < taps; t++) {
		cr[t] *= inv;
		ci[t] *= inv;
	}
	return taps;
}

int no802154_mix_decim_4m(const uint32_t *words, int n_words, int dec,
			  float mix_hz, float *out_4m, int max_out)
{
	if (!words || !out_4m || max_out <= 0) return 0;
	if (dec != 4 && dec != 10) return 0;
	const int taps = 2 * dec + 1;
	if (taps > (int)NO802154_MAX_TAPS || n_words < taps) return 0;

	double si = 0.0, sq = 0.0;
	for (int k = 0; k < n_words; k++) {
		si += (double)rx_i10(words[k]);
		sq += (double)rx_q10(words[k]);
	}
	const float mi = (float)(si / (double)n_words);
	const float mq = (float)(sq / (double)n_words);

	const float fs_in = (dec == 10) ? NO802154_FS_40M : NO802154_FS_16M;
	float cr[NO802154_MAX_TAPS];
	float ci[NO802154_MAX_TAPS];
	(void)build_lpf_taps(dec, fs_in, mix_hz, cr, ci);

	const float step_a = -NB_TWO_PI * mix_hz * (float)dec / fs_in;
	const float sr = cosf(step_a), sn = sinf(step_a);
	float pr = 1.0f, pi = 0.0f;
	int cnt = 0;
	for (int b = 0; cnt < max_out && b + taps <= n_words; b += dec, cnt++) {
		float re = 0.0f, im = 0.0f;
		for (int t = 0; t < taps; t++) {
			const float ii = rx_i10(words[b + t]) - mi;
			const float qq = rx_q10(words[b + t]) - mq;
			re += ii * cr[t] - qq * ci[t];
			im += ii * ci[t] + qq * cr[t];
		}
		out_4m[2 * cnt] = re * pr - im * pi;
		out_4m[2 * cnt + 1] = re * pi + im * pr;
		const float np = pr * sr - pi * sn;
		pi = pr * sn + pi * sr;
		pr = np;
		if ((cnt & 63) == 63) {
			const float inv = 1.0f / (sqrtf(pr * pr + pi * pi) + 1e-12f);
			pr *= inv;
			pi *= inv;
		}
	}
	return cnt;
}

static void diff_corr_sym(const no802154_ws_t *ws, const float *diff,
			  int pos, int sym, float *re_out, float *im_out, float *e_out)
{
	float re = 0.0f, im = 0.0f, en = 0.0f;
	const float *di = ws->di[sym];
	const float *dq = ws->dq[sym];
	for (int t = 0; t < (int)NO802154_SYM_SAMPS; t++) {
		const float xr = diff[2 * (pos + t)];
		const float xi = diff[2 * (pos + t) + 1];
		re += xr * di[t] + xi * dq[t];
		im += xi * di[t] - xr * dq[t];
		en += xr * xr + xi * xi;
	}
	*re_out = re;
	*im_out = im;
	*e_out = en;
}

static float diff_metric_sfd(const no802154_ws_t *ws, const float *diff, int n_4m,
			     int sfd_pos, int *n_pre_out, float *cfo_coarse_out)
{
	/* SFD = 0xA7 -> LSB nibble 7 first, MSB nibble 10 second. */
	if (sfd_pos < 2 * (int)NO802154_SYM_SAMPS ||
	    sfd_pos + 2 * (int)NO802154_SYM_SAMPS >= n_4m) {
		return 0.0f;
	}
	float r7 = 0.0f, i7 = 0.0f, e7 = 0.0f;
	float r10 = 0.0f, i10 = 0.0f, e10 = 0.0f;
	diff_corr_sym(ws, diff, sfd_pos, 7, &r7, &i7, &e7);
	diff_corr_sym(ws, diff, sfd_pos + 64, 10, &r10, &i10, &e10);
	const float en_sfd = e7 + e10;
	if (en_sfd < 1e-4f) return 0.0f;
	const float sum_r = r7 + r10;
	const float sum_i = i7 + i10;
	const float m_sfd = (sum_r * sum_r + sum_i * sum_i) /
			    (en_sfd * (ws->d_energy[7] + ws->d_energy[10]));
	if (m_sfd < NB_SFD_THR * 0.75f) return 0.0f;

	float pre_r = 0.0f, pre_i = 0.0f, pre_e = 0.0f;
	int n_pre = 0;
	for (int p = 1; p <= NB_MAX_PRE; p++) {
		const int pp = sfd_pos - p * 64;
		if (pp < 2) break;
		float rr = 0.0f, ii = 0.0f, ee = 0.0f;
		diff_corr_sym(ws, diff, pp, 0, &rr, &ii, &ee);
		if (ee < 1e-5f) break;
		const float mp = (rr * rr + ii * ii) / (ee * ws->d_energy[0]);
		if (mp < NB_SFD_THR * 0.65f) break;
		pre_r += rr;
		pre_i += ii;
		pre_e += ee;
		n_pre++;
	}
	if (n_pre < 2) return 0.0f;
	const float tr = pre_r + sum_r;
	const float ti = pre_i + sum_i;
	const float den = (pre_e + en_sfd) *
			  ((float)n_pre * ws->d_energy[0] + ws->d_energy[7] + ws->d_energy[10]);
	const float m_tot = (tr * tr + ti * ti) / (den + 1e-12f);
	if (n_pre_out) *n_pre_out = n_pre;
	if (cfo_coarse_out) *cfo_coarse_out = atan2f(ti, tr) / (NB_TWO_PI * NB_TC_S);
	return m_tot;
}

static void coh_corr_sym(const no802154_ws_t *ws, const float *z, int pos, int sym,
			 float *re_out, float *im_out)
{
	const float *ri = ws->ri[sym];
	const float *rq = ws->rq[sym];
	float re = 0.0f, im = 0.0f;
	for (int t = 0; t < (int)NO802154_SYM_SAMPS; t++) {
		const float ir = z[2 * (pos + t)];
		const float ii = z[2 * (pos + t) + 1];
		const float qr = z[2 * (pos + t + 2)];
		const float qi = z[2 * (pos + t + 2) + 1];
		/* Offset-aligned matched filter: -j * (e^{j*th} * j*Q) = +e^{j*th} * Q. */
		re += ir * ri[t] + qi * rq[t];
		im += ii * ri[t] - qr * rq[t];
	}
	*re_out = re;
	*im_out = im;
}

static void derotate_slice(const float *z4, int start, int len, float cfo_hz, float *out)
{
	const float step = -NB_TWO_PI * cfo_hz / NO802154_FS_4M;
	const float sr = cosf(step), sn = sinf(step);
	float pr = 1.0f, pi = 0.0f;
	for (int k = 0; k < len; k++) {
		const float xr = z4[2 * (start + k)];
		const float xi = z4[2 * (start + k) + 1];
		out[2 * k] = xr * pr - xi * pi;
		out[2 * k + 1] = xr * pi + xi * pr;
		const float np = pr * sr - pi * sn;
		pi = pr * sn + pi * sr;
		pr = np;
		if ((k & 63) == 63) {
			const float inv = 1.0f / (sqrtf(pr * pr + pi * pi) + 1e-12f);
			pr *= inv;
			pi *= inv;
		}
	}
}

static float estimate_fine_cfo(no802154_ws_t *ws, const float *z4, int n_4m,
			       int sfd_pos, int n_pre, float f_coarse)
{
	const int p0 = sfd_pos - n_pre * 64;
	const int span = n_pre * 64 + 4;
	if (p0 < 0 || p0 + span > n_4m) return 0.0f;
	derotate_slice(z4, p0, span, f_coarse, ws->derot);
	float pr = 0.0f, pi = 0.0f, dr = 0.0f, di = 0.0f;
	for (int k = 0; k < n_pre; k++) {
		float cr = 0.0f, ci = 0.0f;
		coh_corr_sym(ws, ws->derot, k * 64, 0, &cr, &ci);
		if (k > 0) {
			dr += cr * pr + ci * pi;
			di += ci * pr - cr * pi;
		}
		pr = cr;
		pi = ci;
	}
	if (dr * dr + di * di < 1e-12f) return 0.0f;
	return atan2f(di, dr) / (NB_TWO_PI * NB_TSYM_S);
}

static int decode_symbol_ml(const no802154_ws_t *ws, const float *derot, int pos,
			    float ph_r, float ph_i, float *cr_best, float *ci_best)
{
	int best = 0;
	float best_proj = -1e30f;
	float br = 0.0f, bi = 0.0f;
	for (int s = 0; s < 16; s++) {
		float cr = 0.0f, ci = 0.0f;
		coh_corr_sym(ws, derot, pos, s, &cr, &ci);
		const float proj = cr * ph_r + ci * ph_i;
		if (proj > best_proj) {
			best_proj = proj;
			best = s;
			br = cr;
			bi = ci;
		}
	}
	if (cr_best) *cr_best = br;
	if (ci_best) *ci_best = bi;
	return best;
}

static bool try_decode_packet(no802154_ws_t *ws, const float *z4, int n_4m,
			      int sfd_pos, int n_pre, float f_coarse,
			      uint8_t channel, no802154_frame_t *fr_out)
{
	const float f_fine = estimate_fine_cfo(ws, z4, n_4m, sfd_pos, n_pre, f_coarse);
	const float cfo_hz = f_coarse + f_fine;
	if (fabsf(cfo_hz) > 300000.0f) return false;
	const int avail = n_4m - sfd_pos;
	if (avail < 14 * 64 + 4) return false;
	const int max_len = (avail < (int)NO802154_MAX_4M_SAMPS) ? avail : (int)NO802154_MAX_4M_SAMPS;
	derotate_slice(z4, sfd_pos, max_len, cfo_hz, ws->derot);

	/* Phase lock from SFD symbols (7, 10). */
	float r7 = 0.0f, i7 = 0.0f, r10 = 0.0f, i10 = 0.0f;
	coh_corr_sym(ws, ws->derot, 0, 7, &r7, &i7);
	coh_corr_sym(ws, ws->derot, 64, 10, &r10, &i10);
	float pr = r7 + r10, pi = i7 + i10;
	const float pmag = sqrtf(pr * pr + pi * pi);
	if (pmag < 1e-6f) return false;
	pr /= pmag;
	pi /= pmag;

	/* PHR: 2 symbols (LSB nibble first). */
	float br = 0.0f, bi = 0.0f;
	const int plo = decode_symbol_ml(ws, ws->derot, 128, pr, pi, &br, &bi);
	const int phi = decode_symbol_ml(ws, ws->derot, 192, pr, pi, &br, &bi);
	const uint8_t phr = (uint8_t)(plo | (phi << 4));
	if ((phr & 0x80U) != 0U || phr < 5U || phr > NO802154_MAX_MPDU) return false;
	if (256 + (int)phr * 128 + 2 > max_len) return false;

	memset(fr_out, 0, sizeof(*fr_out));
	for (uint8_t b = 0U; b < phr; b++) {
		const int base = 256 + (int)b * 128;
		const int lo = decode_symbol_ml(ws, ws->derot, base, pr, pi, &br, &bi);
		const float ml = sqrtf(br * br + bi * bi) + 1e-12f;
		pr = 0.85f * pr + 0.15f * (br / ml);
		pi = 0.85f * pi + 0.15f * (bi / ml);
		const int hi = decode_symbol_ml(ws, ws->derot, base + 64, pr, pi, &br, &bi);
		const float mh = sqrtf(br * br + bi * bi) + 1e-12f;
		pr = 0.85f * pr + 0.15f * (br / mh);
		pi = 0.85f * pi + 0.15f * (bi / mh);
		const float inv = 1.0f / (sqrtf(pr * pr + pi * pi) + 1e-12f);
		pr *= inv;
		pi *= inv;
		fr_out->mpdu[b] = (uint8_t)(lo | (hi << 4));
	}
	const uint16_t rx_fcs = (uint16_t)fr_out->mpdu[phr - 2U] |
				(uint16_t)((uint16_t)fr_out->mpdu[phr - 1U] << 8);
	const uint16_t calc_fcs = no802154_crc16(fr_out->mpdu, (size_t)(phr - 2U));
	if (rx_fcs != calc_fcs) return false;

	fr_out->crc_ok = true;
	fr_out->channel = channel;
	fr_out->phr_len = phr;
	fr_out->cfo_hz = cfo_hz;
	fr_out->sfd_pos_4m = (uint32_t)sfd_pos;
	const float sym_p = (pmag * 0.5f) / 32.0f;
	double tot_e = 0.0;
	for (int k = 0; k < 128; k++) {
		tot_e += (double)(ws->derot[2 * k] * ws->derot[2 * k] +
				  ws->derot[2 * k + 1] * ws->derot[2 * k + 1]);
	}
	const float avg_p = (float)(tot_e / 128.0) + 1e-12f;
	const float sig_p = (sym_p * sym_p) * 0.5f;
	const float noi_p = (avg_p > sig_p * 0.25f) ? (avg_p * 0.2f) : 1e-6f;
	fr_out->snr_db = 10.0f * log10f(sig_p / noi_p + 1e-6f);
	no802154_dissect_mac(fr_out);
	return true;
}

void no802154_dissect_mac(no802154_frame_t *fr)
{
	if (!fr || fr->phr_len < 5U) return;
	const uint16_t fcf = (uint16_t)fr->mpdu[0] | (uint16_t)((uint16_t)fr->mpdu[1] << 8);
	fr->frame_type = (uint8_t)(fcf & 0x07U);
	fr->sec_en = ((fcf >> 3) & 1U) != 0U;
	fr->ack_req = ((fcf >> 5) & 1U) != 0U;
	fr->pan_comp = ((fcf >> 6) & 1U) != 0U;
	fr->seq_num = fr->mpdu[2];
	fr->proto_class = (uint8_t)NO802154_PROTO_RAW_MAC;
	if (fr->frame_type == 2U && fr->phr_len == 5U) {
		fr->proto_class = (uint8_t)NO802154_PROTO_ACK;
		return;
	}
	if (fr->frame_type == 3U) {
		fr->proto_class = (uint8_t)NO802154_PROTO_MAC_CMD;
		return;
	}
	const uint8_t dst_mode = (uint8_t)((fcf >> 10) & 0x03U);
	const uint8_t src_mode = (uint8_t)((fcf >> 14) & 0x03U);
	int off = 3;
	if (dst_mode >= 2U && off + 2 <= (int)fr->phr_len - 2) {
		fr->dst_pan = (uint16_t)fr->mpdu[off] | (uint16_t)((uint16_t)fr->mpdu[off + 1] << 8);
		off += 2 + ((dst_mode == 2U) ? 2 : 8);
	}
	if (src_mode >= 2U) {
		if (!fr->pan_comp && off + 2 <= (int)fr->phr_len - 2) {
			fr->src_pan = (uint16_t)fr->mpdu[off] |
				      (uint16_t)((uint16_t)fr->mpdu[off + 1] << 8);
			off += 2;
		} else {
			fr->src_pan = fr->dst_pan;
		}
		off += (src_mode == 2U) ? 2 : 8;
	}
	if (fr->frame_type == 0U && off + 3 <= (int)fr->phr_len - 2) {
		/* Zigbee beacon payload starts with protocol ID 0x00 after 2-byte superframe spec. */
		if (fr->mpdu[off + 2] == 0x00U) {
			fr->proto_class = (uint8_t)NO802154_PROTO_BEACON_ZB;
		}
		return;
	}
	if (fr->frame_type == 1U && off + 1 <= (int)fr->phr_len - 2) {
		const uint8_t p0 = fr->mpdu[off];
		if ((p0 & 0xC0U) == 0x40U || p0 == 0x41U || (p0 & 0xE0U) == 0x60U) {
			fr->proto_class = (uint8_t)NO802154_PROTO_THREAD_6LOWPAN;
		} else if (!fr->sec_en && (p0 & 0x03U) == 0x00U) {
			fr->proto_class = (uint8_t)NO802154_PROTO_ZIGBEE_NWK;
		} else if (fr->sec_en) {
			/* Heuristic: encrypted Data frames with 6LoWPAN/Zigbee headers are tagged by addr mode. */
			fr->proto_class = (dst_mode == 3U) ? (uint8_t)NO802154_PROTO_THREAD_6LOWPAN
							   : (uint8_t)NO802154_PROTO_ZIGBEE_NWK;
		}
	}
}

void no802154_scan_4m(no802154_ws_t *ws, const float *z4, int n_4m,
		      uint8_t channel, no802154_scan_out_t *out)
{
	if (!ws || !z4 || !out || n_4m < 400 || n_4m > (int)NO802154_MAX_4M_SAMPS) return;
	if (!ws->ready) no802154_init(ws);

	double psum = 0.0;
	for (int k = 0; k < n_4m; k++) {
		psum += (double)(z4[2 * k] * z4[2 * k] + z4[2 * k + 1] * z4[2 * k + 1]);
	}
	const float avg_p = (float)(psum / (double)n_4m);
	out->ch_dbfs = 10.0f * log10f(avg_p / 262144.0f + 1e-12f);

	ws->diff[0] = 0.0f;
	ws->diff[1] = 0.0f;
	ws->diff[2] = 0.0f;
	ws->diff[3] = 0.0f;
	for (int k = 2; k < n_4m; k++) {
		const float ar = z4[2 * k], ai = z4[2 * k + 1];
		const float br = z4[2 * (k - 2)], bi = z4[2 * (k - 2) + 1];
		ws->diff[2 * k] = ar * br + ai * bi;
		ws->diff[2 * k + 1] = ai * br - ar * bi;
	}

	const int limit = n_4m - 4 * (int)NO802154_SYM_SAMPS;
	for (int pos = 2 * (int)NO802154_SYM_SAMPS; pos < limit; pos += 2) {
		int n_pre = 0;
		float f_coarse = 0.0f;
		const float m0 = diff_metric_sfd(ws, ws->diff, n_4m, pos, &n_pre, &f_coarse);
		if (m0 < NB_SFD_THR) continue;

		/* Refine symbol boundary +-1 sample around local peak. */
		int best_p = pos;
		float best_m = m0;
		int best_pre = n_pre;
		float best_cfo = f_coarse;
		for (int dp = -1; dp <= 3; dp++) {
			if (dp == 0) continue;
			int np = 0;
			float fc = 0.0f;
			const float mm = diff_metric_sfd(ws, ws->diff, n_4m, pos + dp, &np, &fc);
			if (mm > best_m) {
				best_m = mm;
				best_p = pos + dp;
				best_pre = np;
				best_cfo = fc;
			}
		}
		out->sfd_hits++;
		no802154_frame_t fr;
		if (try_decode_packet(ws, z4, n_4m, best_p, best_pre, best_cfo, channel, &fr)) {
			out->crc_ok++;
			if (out->n_frames < NO802154_MAX_FRAMES) {
				out->frames[out->n_frames++] = fr;
			}
			pos = best_p + 256 + (int)fr.phr_len * 128;
		} else {
			pos = best_p + 128;
		}
	}
}

void no802154_scan_chan_words(no802154_ws_t *ws, const uint32_t *words, int n_words,
			      int dec, float mix_hz, uint8_t channel,
			      no802154_scan_out_t *out)
{
	if (!ws || !words || !out) return;
	const int n4 = no802154_mix_decim_4m(words, n_words, dec, mix_hz,
					     ws->z4, (int)NO802154_MAX_4M_SAMPS);
	if (n4 >= 400) no802154_scan_4m(ws, ws->z4, n4, channel, out);
}

#ifndef NO802154_RX_ONLY
uint32_t no802154_pack_iq10(float i_v, float q_v)
{
	int32_t ii = (int32_t)lrintf(i_v);
	int32_t qq = (int32_t)lrintf(q_v);
	if (ii > 511) ii = 511;
	if (ii < -512) ii = -512;
	if (qq > 511) qq = 511;
	if (qq < -512) qq = -512;
	return ((((uint32_t)ii) & 0x3FFU) << 10) | (((uint32_t)qq) & 0x3FFU);
}

int no802154_synth_packet(const uint8_t *mpdu_no_fcs, uint8_t payload_len,
			  float fs_hz, float off_hz, float amp, int lead_samps,
			  float *out_iq, int max_samps)
{
	if (!out_iq || payload_len < 3U || payload_len > 125U) return 0;
	if (fs_hz <= 0.0f || max_samps <= lead_samps) return 0;
	uint8_t full[NO802154_MAX_MPDU];
	uint8_t syms[10 + 2 + 2 * NO802154_MAX_MPDU];
	int ns = 0;
	for (int i = 0; i < 8; i++) syms[ns++] = 0U; /* Preamble */
	syms[ns++] = 7U;                               /* SFD 0xA7 LSB nibble */
	syms[ns++] = 10U;                              /* SFD 0xA7 MSB nibble */
	const uint8_t phr = (uint8_t)(payload_len + 2U);
	syms[ns++] = (uint8_t)(phr & 0x0FU);
	syms[ns++] = (uint8_t)((phr >> 4) & 0x0FU);
	if (mpdu_no_fcs) memcpy(full, mpdu_no_fcs, payload_len);
	else memset(full, 0, payload_len);
	const uint16_t fcs = no802154_crc16(full, payload_len);
	full[payload_len] = (uint8_t)(fcs & 0xFFU);
	full[payload_len + 1U] = (uint8_t)((fcs >> 8) & 0xFFU);
	for (uint8_t b = 0U; b < phr; b++) {
		syms[ns++] = (uint8_t)(full[b] & 0x0FU);
		syms[ns++] = (uint8_t)((full[b] >> 4) & 0x0FU);
	}

	const float sps_chip = fs_hz * NB_TC_S;
	const float total_chips = (float)ns * 32.0f + 1.0f;
	const int pkt_samps = (int)ceilf(total_chips * sps_chip);
	const int end_s = (lead_samps + pkt_samps < max_samps) ? (lead_samps + pkt_samps) : max_samps;
	const float step = NB_TWO_PI * off_hz / fs_hz;
	const float sr = cosf(step), sn = sinf(step);
	float pr = 1.0f, pi = 0.0f;
	for (int n = lead_samps; n < end_s; n++) {
		const float chip_f = (float)(n - lead_samps) / sps_chip;
		float iv = 0.0f, qv = 0.0f;
		const int pair_i = (int)floorf(chip_f * 0.5f);
		if (pair_i >= 0 && pair_i < ns * 16) {
			uint8_t c_arr[32];
			build_symbol_chips(syms[pair_i / 16], c_arr);
			const float bi = c_arr[2 * (pair_i % 16)] ? 1.0f : -1.0f;
			const float phase_i = chip_f * 0.5f - (float)pair_i;
			iv = bi * sinf(NB_PI * phase_i);
		}
		const float chip_q = chip_f - 1.0f;
		if (chip_q >= 0.0f) {
			const int pair_q = (int)floorf(chip_q * 0.5f);
			if (pair_q >= 0 && pair_q < ns * 16) {
				uint8_t c_arr[32];
				build_symbol_chips(syms[pair_q / 16], c_arr);
				const float bq = c_arr[2 * (pair_q % 16) + 1] ? 1.0f : -1.0f;
				const float phase_q = chip_q * 0.5f - (float)pair_q;
				qv = bq * sinf(NB_PI * phase_q);
			}
		}
		out_iq[2 * n] += amp * (iv * pr - qv * pi);
		out_iq[2 * n + 1] += amp * (iv * pi + qv * pr);
		const float np = pr * sr - pi * sn;
		pi = pr * sn + pi * sr;
		pr = np;
	}
	return end_s - lead_samps;
}
#endif
