/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoBTClassic v1.0.0: Receive-only simultaneous 69-ch 80 MS/s / 35-ch 40 MS/s
 * Bluetooth Classic (BR/EDR) wideband FHSS DSP.
 * Strict NASA P10: <=60 lines/fn, bounded loops, zero malloc, 0 B .bss. */
#include "nobtclassic.h"

#include <math.h>
#include <string.h>

#define BT_PI           3.14159265358979323846f
#define BT_TWO_PI       6.28318530717958647692f
#define BT_HZ_PER_RAD   318309.88618379067f /* 2.0e6 / (2*pi) */
#define BT_MIN_SNR_DB   6.0f
#define BT_H_MIN        0.24f
#define BT_H_MAX        0.365f
#define BT_BURST_MIN_F  80U   /* 40 us @ 2.0 MS/s */
#define BT_BURST_ISO_DB 6.0f
#define BT_EDR_GAP_F    20U   /* 10 us post-header guard */
#define BT_EDR_MEAS_F   48U   /* 24 us payload envelope check */

static inline int16_t bt_rx_i(uint32_t w)
{
	return (int16_t)((int32_t)(w << 12) >> 22);
}

static inline int16_t bt_rx_q(uint32_t w)
{
	return (int16_t)((int32_t)(w << 22) >> 22);
}

/* Minimax rational atan2f approximation (< 0.004 rad max error). */
static inline float bt_fast_atan2f(float y, float x)
{
	const float ay = fabsf(y) + 1e-12f;
	float r, angle;
	if (x >= 0.0f) {
		r = (x - ay) / (x + ay);
		angle = 0.78539816f;
	} else {
		r = (x + ay) / (ay - x);
		angle = 2.35619449f;
	}
	angle += (0.1963f * r * r - 0.9817f) * r;
	return (y < 0.0f) ? -angle : angle;
}

uint64_t nobtcl_bch_syndrome(uint64_t sw)
{
	uint64_t rem = sw ^ NOBTCL_PN_SEQ;
	for (int i = 63; i >= 34; i--) {
		if ((rem >> (unsigned)i) & 1ULL) {
			rem ^= (NOBTCL_BCH_POLY_G << (unsigned)(i - 34));
		}
	}
	return rem & ((1ULL << 34) - 1ULL);
}

uint64_t nobtcl_encode_syncword(uint32_t lap)
{
	const uint64_t lap24 = (uint64_t)(lap & 0xFFFFFFU);
	const uint64_t barker = ((lap24 >> 23) & 1ULL) ? 0x13ULL : 0x2CULL;
	const uint64_t x = (barker << 24) | lap24;
	const uint64_t x_tilde = x ^ (NOBTCL_PN_SEQ >> 34);
	uint64_t rem = x_tilde << 34;
	for (int i = 63; i >= 34; i--) {
		if ((rem >> (unsigned)i) & 1ULL) {
			rem ^= (NOBTCL_BCH_POLY_G << (unsigned)(i - 34));
		}
	}
	return ((x_tilde << 34) | (rem & ((1ULL << 34) - 1ULL))) ^ NOBTCL_PN_SEQ;
}

static bool barker_matches_lap(uint64_t sw)
{
	const uint64_t x = (sw >> 34) & 0x3FFFFFFFULL;
	const uint64_t exp_b = ((x >> 23) & 1ULL) ? 0x13ULL : 0x2CULL;
	return ((x >> 24) & 0x3FULL) == exp_b;
}

bool nobtcl_bch_decode_1err(const nobtcl_ws_t *ws, uint64_t sw,
			    uint64_t *sw_corr, uint8_t *errs_out)
{
	const uint64_t syn = nobtcl_bch_syndrome(sw);
	if (syn == 0ULL) {
		if (!barker_matches_lap(sw)) return false;
		if (sw_corr) *sw_corr = sw;
		if (errs_out) *errs_out = 0U;
		return true;
	}
	if (syn == 1ULL) {
		/* Disambiguate shared bit-0 / bit-63 syndrome using the 6-bit Barker rule. */
		const uint64_t f63 = sw ^ (1ULL << 63);
		const uint64_t f0 = sw ^ 1ULL;
		if (barker_matches_lap(f63)) {
			if (sw_corr) *sw_corr = f63;
			if (errs_out) *errs_out = 1U;
			return true;
		}
		if (barker_matches_lap(f0)) {
			if (sw_corr) *sw_corr = f0;
			if (errs_out) *errs_out = 1U;
			return true;
		}
		return false;
	}
	for (uint32_t i = 0U; i < NOBTCL_BCH_SYN_N; i++) {
		if (ws->bch_syn[i] == syn) {
			const uint64_t cand = sw ^ (1ULL << ws->bch_bit[i]);
			if (!barker_matches_lap(cand)) return false;
			if (sw_corr) *sw_corr = cand;
			if (errs_out) *errs_out = 1U;
			return true;
		}
	}
	return false;
}

uint16_t nobtcl_hash_lap(uint32_t lap)
{
	const uint32_t l24 = lap & 0xFFFFFFU;
	if (l24 == NOBTCL_LAP_GIAC) return NOBTCL_HASH_GIAC;
	if (l24 == NOBTCL_LAP_LIAC) return NOBTCL_HASH_LIAC;
	uint32_t h = 0x811C9DC5U ^ 0x4254434CU; /* salted "BTCL" */
	for (uint32_t i = 0U; i < 3U; i++) {
		h ^= (l24 >> (8U * i)) & 0xFFU;
		h *= 0x01000193U;
	}
	const uint16_t out = (uint16_t)((h ^ (h >> 16)) & 0xFFFFU);
	return (out < 3U) ? (uint16_t)(out + 3U) : out;
}

static void build_proto_lpf(float *h, uint32_t len, float fc_norm)
{
	const float mid = 0.5f * (float)(len - 1U);
	float sum = 0.0f;
	for (uint32_t i = 0U; i < len; i++) {
		const float x = (float)i - mid;
		const float s = (fabsf(x) < 1e-6f) ? (2.0f * fc_norm)
						   : (sinf(BT_TWO_PI * fc_norm * x) / (BT_PI * x));
		const float a = BT_TWO_PI * (float)i / (float)(len - 1U);
		const float w = 0.35875f - 0.48829f * cosf(a) +
				0.14128f * cosf(2.0f * a) - 0.01168f * cosf(3.0f * a);
		h[i] = s * w;
		sum += h[i];
	}
	const float inv = (fabsf(sum) > 1e-9f) ? (1.0f / sum) : 1.0f;
	for (uint32_t i = 0U; i < len; i++) h[i] *= inv;
}

void nobtcl_init(nobtcl_ws_t *ws)
{
	if (!ws) return;
	memset(ws, 0, sizeof(*ws));
	build_proto_lpf(ws->h40, NOBTCL_L_40, 0.65e6f / 40.0e6f);
	build_proto_lpf(ws->h80, NOBTCL_L_80, 0.65e6f / 80.0e6f);
	for (uint32_t q = 1U; q < 5U; q++) {
		for (uint32_t k = 0U; k < 16U; k++) {
			const float a = -BT_TWO_PI * (float)(q * k) / 80.0f;
			ws->tw80_re[q - 1U][k] = cosf(a);
			ws->tw80_im[q - 1U][k] = sinf(a);
		}
		for (uint32_t k = 0U; k < 8U; k++) {
			const float a = -BT_TWO_PI * (float)(q * k) / 40.0f;
			ws->tw40_re[q - 1U][k] = cosf(a);
			ws->tw40_im[q - 1U][k] = sinf(a);
		}
	}
	for (uint32_t k = 0U; k < 5U; k++) {
		const float a = -BT_TWO_PI * (float)k / 5.0f;
		ws->tw5_re[k] = cosf(a);
		ws->tw5_im[k] = sinf(a);
	}
	for (uint32_t k = 0U; k < 4U; k++) {
		const float a = -BT_TWO_PI * (float)k / 8.0f;
		ws->tw8_re[k] = cosf(a);
		ws->tw8_im[k] = sinf(a);
	}
	for (uint32_t k = 0U; k < 8U; k++) {
		const float a = -BT_TWO_PI * (float)k / 16.0f;
		ws->tw16_re[k] = cosf(a);
		ws->tw16_im[k] = sinf(a);
	}
	uint32_t idx = 0U;
	for (uint32_t b = 1U; b < 63U && idx < NOBTCL_BCH_SYN_N; b++) {
		ws->bch_syn[idx] = nobtcl_bch_syndrome((1ULL << b) ^ NOBTCL_PN_SEQ);
		ws->bch_bit[idx] = (uint8_t)b;
		idx++;
	}
	ws->ready = true;
}

static void fft_pow2(float *re, float *im, uint32_t n, const float *tw_re, const float *tw_im)
{
	uint32_t j = 0U;
	for (uint32_t i = 1U; i < n; i++) {
		uint32_t bit = n >> 1;
		while (j & bit) { j ^= bit; bit >>= 1; }
		j ^= bit;
		if (i < j) {
			const float tr = re[i]; re[i] = re[j]; re[j] = tr;
			const float ti = im[i]; im[i] = im[j]; im[j] = ti;
		}
	}
	for (uint32_t len = 2U; len <= n; len <<= 1) {
		const uint32_t half = len >> 1;
		const uint32_t step = n / len;
		for (uint32_t i = 0U; i < n; i += len) {
			for (uint32_t k = 0U; k < half; k++) {
				const float wr = tw_re[k * step], wi = tw_im[k * step];
				const float vr = re[i + k + half] * wr - im[i + k + half] * wi;
				const float vi = re[i + k + half] * wi + im[i + k + half] * wr;
				re[i + k + half] = re[i + k] - vr;
				im[i + k + half] = im[i + k] - vi;
				re[i + k] += vr;
				im[i + k] += vi;
			}
		}
	}
}

void nobtcl_wola_fft(const nobtcl_ws_t *ws, uint32_t m_len, uint32_t frame_idx,
		     float *bin_re, float *bin_im, float *bin_m2)
{
	const uint32_t n2 = (m_len == NOBTCL_M_80) ? 16U : 8U;
	const float *tw2_re = (m_len == NOBTCL_M_80) ? ws->tw16_re : ws->tw8_re;
	const float *tw2_im = (m_len == NOBTCL_M_80) ? ws->tw16_im : ws->tw8_im;
	float yr[5][16], yi[5][16];
	for (uint32_t q = 0U; q < 5U; q++) {
		for (uint32_t r = 0U; r < n2; r++) {
			yr[q][r] = ws->acc_re[5U * r + q];
			yi[q][r] = ws->acc_im[5U * r + q];
		}
		fft_pow2(yr[q], yi[q], n2, tw2_re, tw2_im);
		if (q > 0U) {
			for (uint32_t k = 0U; k < n2; k++) {
				const float wr = (m_len == NOBTCL_M_80) ? ws->tw80_re[q - 1U][k]
									: ws->tw40_re[q - 1U][k];
				const float wi = (m_len == NOBTCL_M_80) ? ws->tw80_im[q - 1U][k]
									: ws->tw40_im[q - 1U][k];
				const float vr = yr[q][k] * wr - yi[q][k] * wi;
				const float vi = yr[q][k] * wi + yi[q][k] * wr;
				yr[q][k] = vr;
				yi[q][k] = vi;
			}
		}
	}
	const uint32_t odd_f = frame_idx & 1U;
	for (uint32_t k2 = 0U; k2 < n2; k2++) {
		for (uint32_t k1 = 0U; k1 < 5U; k1++) {
			float sr = yr[0][k2], si = yi[0][k2];
			for (uint32_t q = 1U; q < 5U; q++) {
				const uint32_t tidx = (q * k1) % 5U;
				const float wr = ws->tw5_re[tidx], wi = ws->tw5_im[tidx];
				sr += yr[q][k2] * wr - yi[q][k2] * wi;
				si += yr[q][k2] * wi + yi[q][k2] * wr;
			}
			const uint32_t b = n2 * k1 + k2;
			if (odd_f && (b & 1U)) { sr = -sr; si = -si; }
			bin_re[b] = sr;
			bin_im[b] = si;
			bin_m2[b] = sr * sr + si * si;
		}
	}
}

static void estimate_ols_cfo_h(const nobtcl_ch_state_t *cs, uint64_t sw_corr,
			       uint8_t pre4, float lo_res_hz,
			       float *cfo_out, float *h_out, float *snr_out)
{
	/* Exact 2x2 OLS (cfo, dev) fit on steady-plateau bits (bit == prev_bit) so the
	 * 4-tap WOLA channel filter does not bias mod_h downward on 1-bit transitions. */
	float best_cfo = 0.0f, best_dev = -1.0f, pwr_sum = 0.0f;
	for (uint32_t off = 0U; off < 2U; off++) {
		float sum_f = 0.0f, sum_sf = 0.0f, sum_s = 0.0f, cnt = 0.0f;
		uint8_t prev_b = (uint8_t)(pre4 & 1U);
		for (uint32_t n = 1U; n < 68U; n++) {
			const uint8_t bit = (n < 4U) ? (uint8_t)((pre4 >> n) & 1U)
						     : (uint8_t)((sw_corr >> (n - 4U)) & 1ULL);
			const uint8_t run_eq = (bit == prev_b) ? 1U : 0U;
			prev_b = bit;
			const uint32_t back = (67U - n) * 2U + off;
			if (back >= NOBTCL_HIST_LEN) continue;
			const uint32_t pos = (uint32_t)((cs->rpos + NOBTCL_HIST_LEN - 1U - back) % NOBTCL_HIST_LEN);
			if (off == 0U) pwr_sum += cs->m_ring[pos];
			if (!run_eq) continue;
			const float s = bit ? 1.0f : -1.0f;
			const float f = cs->f_ring[pos];
			sum_f += f; sum_sf += s * f; sum_s += s; cnt += 1.0f;
		}
		const float det = (cnt > 2.0f) ? (cnt * cnt - sum_s * sum_s) : 0.0f;
		if (det <= 1.0f) continue;
		const float cfo_r = (cnt * sum_f - sum_s * sum_sf) / det;
		const float dev_r = fabsf((cnt * sum_sf - sum_s * sum_f) / det);
		if (dev_r > best_dev) { best_dev = dev_r; best_cfo = cfo_r; }
	}
	const float nf = (cs->noise_ema > 1e-6f) ? cs->noise_ema : 1e-6f;
	*cfo_out = best_cfo * BT_HZ_PER_RAD + lo_res_hz;
	*h_out = (best_dev > 0.0f) ? (2.0f * (best_dev * BT_HZ_PER_RAD * 0.001f) / 1000.0f) : 0.0f;
	*snr_out = 10.0f * log10f((pwr_sum / 67.0f) / nf + 1e-9f);
}

static void emit_btcl_pkt(nobtcl_scan_out_t *out, const nobtcl_ch_state_t *cs,
			  uint8_t ph, uint8_t cls, float pay_var)
{
	out->ac_hits++;
	if (cs->bt_ch < NOBTCL_NUM_CH) out->ch_ac[cs->bt_ch]++;
	if (cs->kind[ph] == NOBTCL_KIND_GIAC) out->giac_hits++;
	else if (cs->kind[ph] == NOBTCL_KIND_LIAC) out->liac_hits++;
	if (cls == NOBTCL_CLS_BR) out->br_hits++;
	else if (cls == NOBTCL_CLS_EDR) out->edr_hits++;
	else out->id_hits++;
	if (out->n_pkts >= NOBTCL_MAX_PKTS) return;
	nobtcl_pkt_t *pk = &out->pkts[out->n_pkts++];
	pk->ch = cs->bt_ch;
	pk->kind = cs->kind[ph];
	pk->cls = cls;
	pk->fec_ok = cs->fec_ok[ph];
	pk->bit_errs = cs->bit_errs[ph];
	pk->piconet_hash16 = cs->hash16[ph];
	pk->t_us = cs->t_end_us[ph];
	pk->snr_db = cs->snr_db[ph];
	pk->cfo_hz = cs->cfo_hz[ph];
	pk->cfo_ppm = cs->cfo_hz[ph] * 1e6f / (float)((2402U + cs->bt_ch) * 1000000U);
	pk->mod_h = cs->mod_h[ph];
	pk->pay_var = pay_var;
}

static void try_match_ac(const nobtcl_ws_t *ws, nobtcl_ch_state_t *cs,
			 uint8_t ph, uint32_t frame_idx, float lo_res_hz, float m2)
{
	if (m2 < cs->noise_ema * 3.0f) return;
	const uint64_t sw = cs->sr64[ph];
	const bool fast_giac = (__builtin_popcountll(sw ^ NOBTCL_SW_GIAC) <= 2);
	const bool fast_liac = (__builtin_popcountll(sw ^ NOBTCL_SW_LIAC) <= 2);
	if (!fast_giac && !fast_liac && !barker_matches_lap(sw)) {
		const uint64_t x = (sw >> 34) & 0x3FFFFFFFULL;
		const uint64_t exp_b = ((x >> 23) & 1ULL) ? 0x13ULL : 0x2CULL;
		if (__builtin_popcountll(((x >> 24) & 0x3FULL) ^ exp_b) > 1) return;
	}
	uint64_t sw_corr = 0ULL;
	uint8_t errs = 0U;
	if (!nobtcl_bch_decode_1err(ws, sw, &sw_corr, &errs)) return;
	const uint8_t exp_pre = (sw_corr & 1ULL) ? 0x5U : 0xAU;
	if (__builtin_popcount((uint32_t)(cs->pre4[ph] ^ exp_pre)) > 1) return;
	float cfo_hz = 0.0f, mod_h = 0.0f, snr_db = 0.0f;
	estimate_ols_cfo_h(cs, sw_corr, cs->pre4[ph], lo_res_hz, &cfo_hz, &mod_h, &snr_db);
	if (snr_db < BT_MIN_SNR_DB || mod_h < BT_H_MIN || mod_h > BT_H_MAX) return;
	uint32_t lap = (uint32_t)((sw_corr >> 34) & 0xFFFFFFU);
	cs->kind[ph] = (lap == NOBTCL_LAP_GIAC) ? NOBTCL_KIND_GIAC
		       : (lap == NOBTCL_LAP_LIAC) ? NOBTCL_KIND_LIAC : NOBTCL_KIND_PICONET;
	cs->hash16[ph] = nobtcl_hash_lap(lap);
	lap = 0U; /* Never retain raw LAP. */
	cs->bit_errs[ph] = errs;
	cs->cfo_hz[ph] = cfo_hz;
	cs->mod_h[ph] = mod_h;
	cs->snr_db[ph] = snr_db;
	cs->t_end_us[ph] = (float)frame_idx * 0.5f;
	cs->st[ph] = 1U;
	cs->cnt[ph] = 0U;
	cs->tri_acc[ph] = 0U;
	cs->fec_ok[ph] = 0U;
	cs->hdr_p1[ph] = 0.0f;
	cs->hdr_p2[ph] = 0.0f;
	cs->pay_p1[ph] = 0.0f;
	cs->pay_p2[ph] = 0.0f;
	cs->pay_n[ph] = 0U;
	cs->hdr_done_t[ph] = (uint8_t)(sw_corr >> 63);
	cs->b_had_ac = 1U;
}

static void step_ac_phase(const nobtcl_ws_t *ws, nobtcl_ch_state_t *cs,
			  uint8_t ph, float f_avg, float m2, float lo_res_hz,
			  uint32_t frame_idx, nobtcl_scan_out_t *out)
{
	if (cs->lockout[ph] > 0U) { cs->lockout[ph]--; return; }
	const uint8_t st = cs->st[ph];
	if (st == 0U) {
		const uint8_t bit = (f_avg >= 0.0f) ? 1U : 0U;
		cs->pre4[ph] = (uint8_t)((cs->pre4[ph] >> 1) | ((uint8_t)(cs->sr64[ph] & 1ULL) << 3));
		cs->sr64[ph] = (cs->sr64[ph] >> 1) | ((uint64_t)bit << 63);
		try_match_ac(ws, cs, ph, frame_idx, lo_res_hz, m2);
		return;
	}
	const float cfo_rad = (cs->cfo_hz[ph] - lo_res_hz) / BT_HZ_PER_RAD;
	const uint8_t bit = (f_avg >= cfo_rad) ? 1U : 0U;
	if (st == 1U) {
		cs->tri_acc[ph] = (uint8_t)((cs->tri_acc[ph] >> 1) | (bit << 3));
		if (++cs->cnt[ph] < 4U) return;
		const uint8_t exp_tr = cs->hdr_done_t[ph] ? 0xAU : 0x5U;
		if (__builtin_popcount((uint32_t)(cs->tri_acc[ph] ^ exp_tr)) > 1) {
			emit_btcl_pkt(out, cs, ph, NOBTCL_CLS_ID, 0.0f);
			cs->st[ph] = 0U;
			cs->lockout[ph] = 16U;
			return;
		}
		cs->st[ph] = 2U; cs->cnt[ph] = 0U; cs->tri_acc[ph] = 0U;
	} else if (st == 2U) {
		cs->hdr_p1[ph] += m2; cs->hdr_p2[ph] += m2 * m2;
		cs->tri_acc[ph] = (uint8_t)(cs->tri_acc[ph] + bit);
		if ((++cs->cnt[ph] % 3U) == 0U) {
			if (cs->tri_acc[ph] == 0U || cs->tri_acc[ph] == 3U) cs->fec_ok[ph]++;
			cs->tri_acc[ph] = 0U;
		}
		if (cs->cnt[ph] < 54U) return;
		if (cs->fec_ok[ph] < 14U) {
			emit_btcl_pkt(out, cs, ph, NOBTCL_CLS_ID, 0.0f);
			cs->st[ph] = 0U; cs->lockout[ph] = 16U; return;
		}
		cs->st[ph] = 3U; cs->cnt[ph] = 0U;
	} else if (st == 3U) {
		if (++cs->cnt[ph] >= (BT_EDR_GAP_F / 2U)) { cs->st[ph] = 4U; cs->cnt[ph] = 0U; }
	} else if (st == 4U) {
		cs->pay_p1[ph] += m2; cs->pay_p2[ph] += m2 * m2; cs->pay_n[ph]++;
		if (cs->pay_n[ph] < (BT_EDR_MEAS_F / 2U)) return;
		const float hp = cs->hdr_p1[ph] / 54.0f;
		const float pp = cs->pay_p1[ph] / (float)cs->pay_n[ph];
		const float hv = (cs->hdr_p2[ph] / 54.0f) / (hp * hp + 1e-12f) - 1.0f;
		const float pv = (cs->pay_p2[ph] / (float)cs->pay_n[ph]) / (pp * pp + 1e-12f) - 1.0f;
		const bool edr = (pp > 0.2f * hp) && (pv >= 0.16f) && (pv > 2.0f * hv);
		emit_btcl_pkt(out, cs, ph, edr ? NOBTCL_CLS_EDR : NOBTCL_CLS_BR, (pv > 0.0f) ? pv : 0.0f);
		cs->st[ph] = 0U;
		cs->lockout[ph] = 24U;
	}
}

static void check_narrow_burst(nobtcl_ch_state_t *cs, uint32_t frame_idx, nobtcl_scan_out_t *out)
{
	if (cs->b_len < BT_BURST_MIN_F || cs->b_fn < 32U) return;
	if (cs->last_burst_f > 0U && frame_idx - cs->last_burst_f < 160U) return;
	const float mp = cs->b_p1 / (float)cs->b_len;
	const float mp2 = cs->b_p2 / (float)cs->b_len;
	const float ma = cs->b_adj / (float)cs->b_len + 1e-9f;
	if (10.0f * log10f(mp / ma + 1e-9f) < BT_BURST_ISO_DB) return;
	const float vn = (mp2 / (mp * mp + 1e-12f)) - 1.0f;
	if (vn > 0.16f) return;
	float mf = 0.0f, ad = 0.0f;
	for (uint8_t i = 0U; i < cs->b_fn; i++) mf += cs->b_f[i];
	mf /= (float)cs->b_fn;
	for (uint8_t i = 0U; i < cs->b_fn; i++) ad += fabsf(cs->b_f[i] - mf);
	const float h = 2.0f * ((ad / (float)cs->b_fn) * BT_HZ_PER_RAD * 0.001f) / 1000.0f;
	if (h < BT_H_MIN || h > BT_H_MAX) return;
	if (cs->bt_ch < NOBTCL_NUM_CH) out->ch_bursts[cs->bt_ch]++;
	if ((cs->bt_ch & 1U) != 0U) out->odd_bursts++;
	else out->even_bursts++;
	cs->last_burst_f = frame_idx;
}

static void step_channel(const nobtcl_ws_t *ws, nobtcl_ch_state_t *cs,
			 float re, float im, float m2, float lo_res_hz,
			 uint32_t frame_idx, const float *bin_m2, uint32_t m_len,
			 nobtcl_scan_out_t *out)
{
	cs->pwr_acc += m2;
	if (frame_idx == 0U) {
		cs->prev_re = re; cs->prev_im = im;
		cs->noise_ema = (m2 > 1e-3f) ? m2 : 1e-3f;
		return;
	}
	const float cr = re * cs->prev_re + im * cs->prev_im;
	const float ci = im * cs->prev_re - re * cs->prev_im;
	const float dphi = bt_fast_atan2f(ci, cr);
	cs->prev_re = re; cs->prev_im = im;
	const uint16_t p1 = (uint16_t)((cs->rpos + NOBTCL_HIST_LEN - 1U) % NOBTCL_HIST_LEN);
	const float f_avg = 0.5f * (dphi + cs->f_ring[p1]);
	cs->f_ring[cs->rpos] = dphi;
	cs->m_ring[cs->rpos] = m2;
	cs->rpos = (uint16_t)((cs->rpos + 1U) % NOBTCL_HIST_LEN);
	if (cs->st[0] == 0U && cs->st[1] == 0U && m2 < cs->noise_ema * 4.0f) {
		cs->noise_ema = 0.992f * cs->noise_ema + 0.008f * m2;
	}
	step_ac_phase(ws, cs, (uint8_t)(frame_idx & 1U), f_avg, m2, lo_res_hz, frame_idx, out);
	const float thr = ((cs->noise_ema > 1e-4f) ? cs->noise_ema : 1e-4f) * 6.0f;
	const float adj = 0.5f * (bin_m2[(cs->sb_idx + 2U) % m_len] +
				  bin_m2[(cs->sb_idx + m_len - 2U) % m_len]);
	if (m2 >= thr) {
		if (cs->b_len == 0U) { cs->b_p1 = 0.0f; cs->b_p2 = 0.0f; cs->b_adj = 0.0f; cs->b_fn = 0U; cs->b_had_ac = 0U; }
		cs->b_len++; cs->b_p1 += m2; cs->b_p2 += m2 * m2; cs->b_adj += adj;
		if (cs->b_fn < 64U) cs->b_f[cs->b_fn++] = dphi;
	} else if (cs->b_len > 0U) {
		check_narrow_burst(cs, frame_idx, out);
		cs->b_len = 0U;
	}
}

static uint32_t setup_channels(nobtcl_ws_t *ws, uint32_t fs_mhz, uint32_t lo_mhz,
			       nobtcl_scan_out_t *out)
{
	const uint32_t m_len = (fs_mhz == 80U) ? NOBTCL_M_80 : NOBTCL_M_40;
	const int max_sb = (fs_mhz == 80U) ? 34 : 17;
	uint32_t n_act = 0U;
	memset(ws->ch, 0, sizeof(ws->ch));
	for (int sb = -max_sb; sb <= max_sb && n_act < NOBTCL_MAX_SLOTS; sb++) {
		const int32_t rf = (int32_t)lo_mhz + sb;
		if (rf < 2402 || rf > 2480) continue;
		const uint8_t ch = (uint8_t)(rf - 2402);
		nobtcl_ch_state_t *cs = &ws->ch[n_act++];
		cs->bt_ch = ch;
		cs->sb_idx = (uint8_t)((sb >= 0) ? sb : (sb + (int)m_len));
		out->ch_seen[ch]++;
	}
	return n_act;
}

static void flush_trailing_states(const nobtcl_ws_t *ws, uint32_t n_act, uint32_t n_frames,
				  nobtcl_scan_out_t *out)
{
	for (uint32_t c = 0U; c < n_act; c++) {
		nobtcl_ch_state_t *cs = (nobtcl_ch_state_t *)&ws->ch[c];
		check_narrow_burst(cs, n_frames, out);
		for (uint8_t ph = 0U; ph < 2U; ph++) {
			if (cs->st[ph] == 1U || cs->st[ph] == 2U) {
				emit_btcl_pkt(out, cs, ph, NOBTCL_CLS_ID, 0.0f);
			} else if (cs->st[ph] == 3U || cs->st[ph] == 4U) {
				emit_btcl_pkt(out, cs, ph, NOBTCL_CLS_BR, 0.0f);
			}
		}
		const float avg_p = (n_frames > 0U) ? (cs->pwr_acc / (float)n_frames) : 0.0f;
		const float dbfs = 10.0f * log10f(avg_p / 262144.0f + 1e-12f);
		if (out->ch_seen[cs->bt_ch] == 1U) out->ch_dbfs[cs->bt_ch] = dbfs;
		else out->ch_dbfs[cs->bt_ch] = 0.5f * (out->ch_dbfs[cs->bt_ch] + dbfs);
	}
}

uint8_t nobtcl_find_hop_pairs(nobtcl_scan_out_t *out)
{
	if (!out) return 0U;
	out->n_hops = 0U;
	for (uint8_t i = 0U; i < out->n_pkts && out->n_hops < NOBTCL_MAX_HOPS; i++) {
		const nobtcl_pkt_t *a = &out->pkts[i];
		if (a->piconet_hash16 == 0U) continue;
		for (uint8_t j = (uint8_t)(i + 1U); j < out->n_pkts && out->n_hops < NOBTCL_MAX_HOPS; j++) {
			const nobtcl_pkt_t *b = &out->pkts[j];
			if (a->ch == b->ch || a->piconet_hash16 != b->piconet_hash16) continue;
			const float dt = fabsf(b->t_us - a->t_us);
			if (dt < 450.0f || dt > 1050.0f) continue;
			if (fabsf(b->cfo_ppm - a->cfo_ppm) > 4.0f) continue;
			nobtcl_hop_pair_t *hp = &out->hops[out->n_hops++];
			hp->ch_a = (a->t_us <= b->t_us) ? a->ch : b->ch;
			hp->ch_b = (a->t_us <= b->t_us) ? b->ch : a->ch;
			hp->cls = a->cls;
			hp->piconet_hash16 = a->piconet_hash16;
			hp->dt_us = dt;
			hp->cfo_ppm = 0.5f * (a->cfo_ppm + b->cfo_ppm);
		}
	}
	return out->n_hops;
}

static void compute_iq_mean(const uint32_t *words, int n_words, float *mi, float *mq)
{
	double si = 0.0, sq = 0.0;
	for (int i = 0; i < n_words; i++) {
		si += (double)bt_rx_i(words[i]);
		sq += (double)bt_rx_q(words[i]);
	}
	const double inv = (n_words > 0) ? (1.0 / (double)n_words) : 0.0;
	*mi = (float)(si * inv);
	*mq = (float)(sq * inv);
}

int nobtcl_scan_words(nobtcl_ws_t *ws, const uint32_t *words, int n_words,
		      uint32_t fs_mhz, uint32_t lo_mhz, float lo_res_hz,
		      nobtcl_scan_out_t *out)
{
	if (!ws || !ws->ready || !words || !out) return -1;
	if (fs_mhz != 40U && fs_mhz != 80U) return -2;
	if (lo_mhz < 2402U || lo_mhz > 2480U) return -3;
	const uint32_t m_len = (fs_mhz == 80U) ? NOBTCL_M_80 : NOBTCL_M_40;
	const uint32_t d_hop = (fs_mhz == 80U) ? NOBTCL_D_80 : NOBTCL_D_40;
	const uint32_t l_tap = (fs_mhz == 80U) ? NOBTCL_L_80 : NOBTCL_L_40;
	const float *proto = (fs_mhz == 80U) ? ws->h80 : ws->h40;
	if (n_words < (int)(l_tap + 256U) || n_words > 65536) return -4;

	float mi = 0.0f, mq = 0.0f;
	compute_iq_mean(words, n_words, &mi, &mq);
	const uint32_t n_act = setup_channels(ws, fs_mhz, lo_mhz, out);
	const uint32_t n_frames = (uint32_t)((n_words - (int)l_tap) / (int)d_hop) + 1U;
	for (uint32_t f = 0U; f < n_frames && f < 6500U; f++) {
		const uint32_t base = f * d_hop;
		for (uint32_t p = 0U; p < m_len; p++) {
			float ar = 0.0f, ai = 0.0f;
			for (uint32_t k = 0U; k < 4U; k++) {
				const uint32_t idx = base + k * m_len + p;
				const float wt = proto[k * m_len + p];
				ar += ((float)bt_rx_i(words[idx]) - mi) * wt;
				ai += ((float)bt_rx_q(words[idx]) - mq) * wt;
			}
			ws->acc_re[p] = ar;
			ws->acc_im[p] = ai;
		}
		nobtcl_wola_fft(ws, m_len, f, ws->bin_re, ws->bin_im, ws->bin_m2);
		for (uint32_t c = 0U; c < n_act; c++) {
			nobtcl_ch_state_t *cs = &ws->ch[c];
			const uint8_t bi = cs->sb_idx;
			step_channel(ws, cs, ws->bin_re[bi], ws->bin_im[bi], ws->bin_m2[bi],
				     lo_res_hz, f, ws->bin_m2, m_len, out);
		}
	}
	flush_trailing_states(ws, n_act, n_frames, out);
	ws->frames += n_frames;
	(void)nobtcl_find_hop_pairs(out);
	return 0;
}

#ifndef NOBTCL_RX_ONLY
static float bt_rand_norm(uint32_t *seed)
{
	*seed = (*seed) * 1664525U + 1013904223U;
	const float u1 = ((float)((*seed >> 8) & 0xFFFFU) + 1.0f) / 65537.0f;
	*seed = (*seed) * 1664525U + 1013904223U;
	const float u2 = ((float)((*seed >> 8) & 0xFFFFU) + 1.0f) / 65537.0f;
	return sqrtf(-2.0f * logf(u1)) * cosf(BT_TWO_PI * u2);
}

int nobtcl_synth_pkt(float *iq_re, float *iq_im, int max_n, uint32_t fs_hz,
		     float offset_hz, uint32_t lap, bool with_hdr, bool is_edr,
		     float mod_h, float amp, int flip_sw_bit, int start_samp)
{
	if (!iq_re || !iq_im || max_n <= 0) return -1;
	uint64_t sw = nobtcl_encode_syncword(lap);
	const uint8_t pre = (sw & 1ULL) ? 0x5U : 0xAU;
	const uint8_t tr = (sw >> 63) ? 0xAU : 0x5U;
	if (flip_sw_bit >= 0 && flip_sw_bit < 64) sw ^= (1ULL << (unsigned)flip_sw_bit);
	uint8_t bits[280];
	uint32_t nb = 0U;
	for (uint32_t i = 0U; i < 4U; i++) bits[nb++] = (uint8_t)((pre >> i) & 1U);
	for (uint32_t i = 0U; i < 64U; i++) bits[nb++] = (uint8_t)((sw >> i) & 1U);
	if (with_hdr) {
		for (uint32_t i = 0U; i < 4U; i++) bits[nb++] = (uint8_t)((tr >> i) & 1U);
		for (uint32_t t = 0U; t < 18U; t++) {
			const uint8_t hb = (uint8_t)((t ^ (t >> 1)) & 1U);
			bits[nb++] = hb; bits[nb++] = hb; bits[nb++] = hb;
		}
		for (uint32_t p = 0U; p < 120U; p++) bits[nb++] = (uint8_t)((p * 7U + 3U) & 1U);
	}
	const uint32_t sps = fs_hz / 1000000U;
	const float dev_hz = 0.5f * mod_h * 1000000.0f;
	float phase = 0.0f;
	for (uint32_t bi = 0U; bi < nb; bi++) {
		const float freq_hz = offset_hz + (bits[bi] ? dev_hz : -dev_hz);
		const float dph = BT_TWO_PI * freq_hz / (float)fs_hz;
		for (uint32_t s = 0U; s < sps; s++) {
			const int idx = start_samp + (int)(bi * sps + s);
			float a_cur = amp;
			if (is_edr && with_hdr && bi >= 131U) {
				const float k = (float)((bi - 131U) * sps + s);
				a_cur = amp * (0.28f + 0.72f * fabsf(sinf(BT_TWO_PI * k / ((float)sps * 6.4f))));
			}
			if (idx >= 0 && idx < max_n) {
				iq_re[idx] += a_cur * cosf(phase);
				iq_im[idx] += a_cur * sinf(phase);
			}
			phase += dph;
		}
	}
	return (int)(nb * sps);
}

void nobtcl_pack_iq_words(const float *iq_re, const float *iq_im, uint32_t *words,
			  int n, float noise_sigma, uint32_t *seed)
{
	for (int i = 0; i < n; i++) {
		int ii = (int)lrintf(iq_re[i] + noise_sigma * bt_rand_norm(seed));
		int qq = (int)lrintf(iq_im[i] + noise_sigma * bt_rand_norm(seed));
		if (ii < -512) ii = -512;
		if (ii > 511) ii = 511;
		if (qq < -512) qq = -512;
		if (qq > 511) qq = 511;
		words[i] = (((uint32_t)ii & 0x3FFU) << 10) | ((uint32_t)qq & 0x3FFU);
	}
}
#endif
