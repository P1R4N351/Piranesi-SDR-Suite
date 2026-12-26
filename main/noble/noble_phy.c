/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoBLE v1.0.0: Simultaneous 34-ch 80 MS/s / 18-ch 40 MS/s wideband BLE
 * (1M + 2M + blind GFSK data-hop) SDR demodulator & RF silicon fingerprinter.
 * Strict NASA P10: bounded loops, <=60-line functions, zero dynamic allocation. */
#include "noble.h"

#include <math.h>
#include <string.h>

#define NB_PI           3.14159265358979323846f
#define NB_TWO_PI       6.28318530717958647692f
#define NB_HZ_PER_RAD   636619.77236758134f  /* 4.0e6 / (2*pi) */
#define NB_CRC_INIT     0x555555U
#define NB_CRC_POLY     0x00065BU
#define NB_MIN_SNR_ADV  4.8f
#define NB_MIN_SNR_DHOP 10.0f
#define NB_DHOP_ISO_DB  7.0f
#define NB_DHOP_VAR_MAX 0.16f
#define NB_DHOP_MIN_LEN 192U                 /* 48 us @ 4.0 MS/s */

static inline int16_t nb_rx_i(uint32_t w)
{
	return (int16_t)((int32_t)(w << 12) >> 22);
}

static inline int16_t nb_rx_q(uint32_t w)
{
	return (int16_t)((int32_t)(w << 22) >> 22);
}

uint8_t noble_rf_to_logical_ch(uint32_t rf_mhz)
{
	if (rf_mhz < 2402U || rf_mhz > 2480U || (rf_mhz & 1U) != 0U) return 255U;
	const uint32_t k = (rf_mhz - 2402U) >> 1;
	if (k == 0U) return 37U;
	if (k <= 11U) return (uint8_t)(k - 1U);
	if (k == 12U) return 38U;
	if (k <= 38U) return (uint8_t)(k - 2U);
	return 39U;
}

uint32_t noble_logical_ch_to_rf(uint8_t ble_ch)
{
	if (ble_ch == 37U) return 2402U;
	if (ble_ch <= 10U) return 2404U + 2U * (uint32_t)ble_ch;
	if (ble_ch == 38U) return 2426U;
	if (ble_ch <= 36U) return 2428U + 2U * (uint32_t)(ble_ch - 11U);
	if (ble_ch == 39U) return 2480U;
	return 0U;
}

void noble_whit_init(uint8_t p[7], uint8_t ch_idx)
{
	p[0] = 1U;
	p[1] = (uint8_t)((ch_idx >> 5) & 1U);
	p[2] = (uint8_t)((ch_idx >> 4) & 1U);
	p[3] = (uint8_t)((ch_idx >> 3) & 1U);
	p[4] = (uint8_t)((ch_idx >> 2) & 1U);
	p[5] = (uint8_t)((ch_idx >> 1) & 1U);
	p[6] = (uint8_t)(ch_idx & 1U);
}

uint8_t noble_whit_bit(uint8_t p[7])
{
	const uint8_t fb = p[6];
	p[6] = p[5];
	p[5] = p[4];
	p[4] = (uint8_t)(p[3] ^ fb);
	p[3] = p[2];
	p[2] = p[1];
	p[1] = p[0];
	p[0] = fb;
	return fb;
}

void noble_dewhiten_bytes(const uint8_t *in, uint8_t *out, size_t n, uint8_t ch_idx)
{
	if (!in || !out) return;
	uint8_t p[7];
	noble_whit_init(p, ch_idx);
	for (size_t i = 0u; i < n && i < 264u; i++) {
		uint8_t w = 0U;
		for (uint8_t b = 0U; b < 8U; b++) {
			w |= (uint8_t)(noble_whit_bit(p) << b);
		}
		out[i] = (uint8_t)(in[i] ^ w);
	}
}

static inline uint32_t crc24_step(uint32_t crc, uint8_t bit)
{
	const uint32_t fb = ((crc >> 23) ^ (uint32_t)(bit & 1U)) & 1U;
	return ((crc << 1) & 0xFFFFFFU) ^ (fb ? NB_CRC_POLY : 0U);
}

uint32_t noble_crc24_adv(const uint8_t *bytes, size_t n)
{
	uint32_t crc = NB_CRC_INIT;
	if (!bytes) return crc;
	for (size_t i = 0u; i < n && i < 260u; i++) {
		for (uint8_t b = 0U; b < 8U; b++) {
			crc = crc24_step(crc, (uint8_t)((bytes[i] >> b) & 1U));
		}
	}
	return crc;
}

bool noble_valid_data_aa(uint32_t aa)
{
	if (aa == NOBLE_ADV_AA || aa == 0U || aa == 0xFFFFFFFFU) return false;
	uint8_t run = 1U, max_run = 1U, trans = 0U, msb6_trans = 0U;
	for (uint8_t i = 1U; i < 32U; i++) {
		const uint8_t cur = (uint8_t)((aa >> i) & 1U);
		const uint8_t prv = (uint8_t)((aa >> (i - 1U)) & 1U);
		if (cur != prv) {
			trans++;
			if (i >= 27U) msb6_trans++;
			run = 1U;
		} else {
			run++;
			if (run > max_run) max_run = run;
		}
	}
	if (max_run > 6U || trans < 7U || trans > 24U || msb6_trans < 2U) return false;
	return true;
}

static void build_proto_lpf(float *h, uint32_t len, float fc_norm)
{
	const float mid = 0.5f * (float)(len - 1U);
	float sum = 0.0f;
	for (uint32_t i = 0U; i < len; i++) {
		const float x = (float)i - mid;
		const float s = (fabsf(x) < 1e-6f) ? (2.0f * fc_norm)
						   : (sinf(NB_TWO_PI * fc_norm * x) / (NB_PI * x));
		const float a = NB_TWO_PI * (float)i / (float)(len - 1U);
		const float w = 0.35875f - 0.48829f * cosf(a) +
				0.14128f * cosf(2.0f * a) - 0.01168f * cosf(3.0f * a);
		h[i] = s * w;
		sum += h[i];
	}
	const float inv = (fabsf(sum) > 1e-9f) ? (1.0f / sum) : 1.0f;
	for (uint32_t i = 0U; i < len; i++) h[i] *= inv;
}

void noble_init(noble_ws_t *ws)
{
	if (!ws) return;
	memset(ws, 0, sizeof(*ws));
	build_proto_lpf(ws->h40, NOBLE_L_40, 1.25e6f / 40.0e6f);
	build_proto_lpf(ws->h80, NOBLE_L_80, 1.25e6f / 80.0e6f);
	for (uint32_t k = 0U; k < NOBLE_M_40; k++) {
		const float a = -NB_TWO_PI * (float)k / (float)NOBLE_M_40;
		ws->tw20_re[k] = cosf(a);
		ws->tw20_im[k] = sinf(a);
	}
	for (uint32_t k = 0U; k < NOBLE_M_80; k++) {
		const float a = -NB_TWO_PI * (float)k / (float)NOBLE_M_80;
		ws->tw40_re[k] = cosf(a);
		ws->tw40_im[k] = sinf(a);
	}
	ws->ready = true;
}

/* Compute exact DFT bin b of length M=20 (4x5) or M=40 (8x5) via precomputed twiddles. */
static void dft_selected_bins(const noble_ws_t *ws, uint32_t m_len, uint32_t frame_idx,
			      float *bin_re, float *bin_im, float *bin_m2)
{
	const float *tw_re = (m_len == NOBLE_M_80) ? ws->tw40_re : ws->tw20_re;
	const float *tw_im = (m_len == NOBLE_M_80) ? ws->tw40_im : ws->tw20_im;
	const uint32_t odd_f = frame_idx & 1U;
	for (uint32_t b = 0U; b < m_len; b++) {
		float re = 0.0f, im = 0.0f;
		uint32_t idx = 0U;
		for (uint32_t p = 0U; p < m_len; p++) {
			const float wr = tw_re[idx], wi = tw_im[idx];
			const float ar = ws->acc_re[p], ai = ws->acc_im[p];
			re += ar * wr - ai * wi;
			im += ar * wi + ai * wr;
			idx += b;
			if (idx >= m_len) idx -= m_len;
		}
		if (odd_f && (b & 1U)) {
			re = -re;
			im = -im;
		}
		bin_re[b] = re;
		bin_im[b] = im;
		bin_m2[b] = re * re + im * im;
	}
}

static void record_pkt(noble_scan_out_t *out, const noble_ch_state_t *cs,
		       uint8_t phy, uint8_t pdu_type, uint8_t tx_add, uint8_t pdu_len,
		       float t_us, float snr_db, float cfo_hz, float mod_h)
{
	if (phy == 1U) {
		out->crc1m_ok++;
		if (cs->ble_ch < NOBLE_NUM_CH) out->ch_crc1m[cs->ble_ch]++;
	} else {
		out->crc2m_ok++;
		if (cs->ble_ch < NOBLE_NUM_CH) out->ch_crc2m[cs->ble_ch]++;
	}
	if (cs->ble_ch >= 37U) out->adv_pkts++;
	else out->aux_pkts++;
	if (out->n_pkts >= NOBLE_MAX_PKTS) return;
	noble_pkt_t *pk = &out->pkts[out->n_pkts++];
	pk->rf_mhz = cs->rf_mhz;
	pk->ble_ch = cs->ble_ch;
	pk->phy = phy;
	pk->pdu_type = pdu_type;
	pk->tx_add = tx_add;
	pk->pdu_len = pdu_len;
	pk->t_us = t_us;
	pk->snr_db = snr_db;
	pk->cfo_hz = cfo_hz;
	pk->cfo_ppm = (cs->rf_mhz > 0U) ? (cfo_hz * 1e6f / ((float)cs->rf_mhz * 1e6f)) : 0.0f;
	pk->mod_h = mod_h;
}

static void estimate_aa_cfo_h(const noble_ch_state_t *cs, uint8_t phy, uint32_t frame_idx,
			      float lo_res_hz, float *cfo_hz_out, float *mod_h_out,
			      float *snr_db_out)
{
	/* Exact 2x2 linear least-squares fit: f[n] = cfo + dev * s[n], s[n] in {-1, +1}.
	 * Eliminates the +4 bit-imbalance bias in 0x8E89BED6 (18 ones, 14 zeros). */
	const uint32_t sps = (phy == 1U) ? 4U : 2U;
	const uint32_t n_sym = (phy == 1U) ? 40U : 48U;
	const uint32_t pre_bits = (phy == 1U) ? 8U : 16U;
	const uint32_t total = n_sym * sps;
	float best_cfo = 0.0f, best_dev = -1.0f;
	const uint32_t max_off = (phy == 2U) ? 2U : 1U;
	const uint32_t start_n = (phy == 2U) ? pre_bits : 0U;
	for (uint32_t off = 0U; off < max_off; off++) {
		float sum_f = 0.0f, sum_sf = 0.0f, sum_s = 0.0f, cnt = 0.0f;
		for (uint32_t n = start_n; n < n_sym; n++) {
			const uint32_t back = (n_sym - 1U - n) * sps + off;
			if (back >= NOBLE_HIST_LEN) continue;
			const uint8_t bit = (n < pre_bits)
						    ? (uint8_t)(n & 1U)
						    : (uint8_t)((NOBLE_ADV_AA >> (n - pre_bits)) & 1U);
			if (phy == 2U && n > start_n) {
				const uint8_t prev_b = (uint8_t)((NOBLE_ADV_AA >> (n - 1U - pre_bits)) & 1U);
				if (bit != prev_b) continue;
			}
			const uint32_t pos = (uint32_t)((cs->rpos + NOBLE_HIST_LEN - 1U - back) % NOBLE_HIST_LEN);
			const float f = cs->f_ring[pos];
			const float s = bit ? 1.0f : -1.0f;
			sum_f += f;
			sum_sf += s * f;
			sum_s += s;
			cnt += 1.0f;
		}
		const float det = cnt * cnt - sum_s * sum_s;
		const float cfo_r = (cnt * sum_f - sum_s * sum_sf) / det;
		const float dev_r = fabsf((cnt * sum_sf - sum_s * sum_f) / det);
		if (dev_r > best_dev) {
			best_dev = dev_r;
			best_cfo = cfo_r;
		}
	}
	float pwr_sum = 0.0f;
	for (uint32_t k = 0U; k < total && k < NOBLE_HIST_LEN; k++) {
		const uint32_t pos = (uint32_t)((cs->rpos + NOBLE_HIST_LEN - 1U - k) % NOBLE_HIST_LEN);
		pwr_sum += cs->m_ring[pos];
	}
	const float cfo_rad = best_cfo;
	const float dev_rad = best_dev;
	const float sym_rate_khz = (phy == 1U) ? 1000.0f : 2000.0f;
	const float dev_khz = dev_rad * (NB_HZ_PER_RAD * 0.001f);
	const float avg_p = pwr_sum / (float)((total < NOBLE_HIST_LEN) ? total : NOBLE_HIST_LEN);
	const float nf = (cs->noise_ema > 1e-6f) ? cs->noise_ema : 1e-6f;
	(void)frame_idx;
	*cfo_hz_out = cfo_rad * NB_HZ_PER_RAD + lo_res_hz;
	*mod_h_out = (2.0f * dev_khz) / sym_rate_khz;
	*snr_db_out = 10.0f * log10f(avg_p / nf + 1e-9f);
}

static void step_adv_phy1(noble_ch_state_t *cs, float f_avg, float lo_res_hz,
			  uint32_t frame_idx, noble_scan_out_t *out)
{
	if (cs->lockout1 > 0U) {
		cs->lockout1--;
		return;
	}
	const uint8_t ph = (uint8_t)(frame_idx & 3U);
	if (cs->st1 == 0U) {
		const uint8_t bit = (f_avg >= 0.0f) ? 1U : 0U;
		cs->sr1[ph] = (cs->sr1[ph] >> 1) | ((uint32_t)bit << 31);
		if (__builtin_popcount(cs->sr1[ph] ^ NOBLE_ADV_AA) > 1) return;
		float cfo_hz = 0.0f, mod_h = 0.0f, snr_db = 0.0f;
		estimate_aa_cfo_h(cs, 1U, frame_idx, lo_res_hz, &cfo_hz, &mod_h, &snr_db);
		if (snr_db < NB_MIN_SNR_ADV || mod_h < 0.30f || mod_h > 0.72f) return;
		cs->st1 = 1U;
		cs->ph1 = ph;
		cs->bit_idx1 = 0U;
		cs->byte_acc1 = 0U;
		cs->crc_st1 = NB_CRC_INIT;
		noble_whit_init(cs->whit_p1, cs->ble_ch);
		cs->cfo1 = cfo_hz;
		cs->h1 = mod_h;
		cs->snr1 = snr_db;
		cs->aa_t1_us = (float)frame_idx * 0.25f;
		return;
	}
	if (ph != cs->ph1) return;
	const float cfo_rad = (cs->cfo1 - lo_res_hz) / NB_HZ_PER_RAD;
	const uint8_t raw_bit = (f_avg >= cfo_rad) ? 1U : 0U;
	if (cs->st1 <= 2U || cs->rem_bytes1 > 3U) {
		const uint8_t dbit = (uint8_t)(raw_bit ^ noble_whit_bit(cs->whit_p1));
		cs->crc_st1 = crc24_step(cs->crc_st1, dbit);
		cs->byte_acc1 |= (uint8_t)(dbit << cs->bit_idx1);
		if (++cs->bit_idx1 < 8U) return;
		cs->bit_idx1 = 0U;
		if (cs->st1 == 1U) {
			cs->hdr0_1 = cs->byte_acc1;
			cs->st1 = 2U;
		} else if (cs->st1 == 2U) {
			cs->hdr1_1 = cs->byte_acc1;
			if (cs->hdr1_1 < 6U) {
				cs->st1 = 0U;
			} else {
				cs->rem_bytes1 = (uint16_t)(cs->hdr1_1 + 3U);
				cs->st1 = 3U;
			}
		} else {
			cs->rem_bytes1--;
			if (cs->rem_bytes1 == 3U) cs->crc_rx1 = 0U;
		}
		cs->byte_acc1 = 0U;
		return;
	}
	const uint8_t dbit = (uint8_t)(raw_bit ^ noble_whit_bit(cs->whit_p1));
	cs->crc_rx1 = (cs->crc_rx1 << 1) | (uint32_t)dbit;
	if (++cs->bit_idx1 < 8U) return;
	cs->bit_idx1 = 0U;
	cs->rem_bytes1--;
	if (cs->rem_bytes1 == 0U) {
		if ((cs->crc_rx1 & 0xFFFFFFU) == (cs->crc_st1 & 0xFFFFFFU)) {
			record_pkt(out, cs, 1U, (uint8_t)(cs->hdr0_1 & 0x0FU),
				   (uint8_t)((cs->hdr0_1 >> 6) & 1U), cs->hdr1_1,
				   cs->aa_t1_us, cs->snr1, cs->cfo1, cs->h1);
			cs->b_had_adv = true;
			cs->crc_ok_t_end = frame_idx;
		}
		cs->st1 = 0U;
		cs->lockout1 = 8U;
	}
}

static void step_adv_phy2(noble_ch_state_t *cs, float f_avg, float lo_res_hz,
			  uint32_t frame_idx, noble_scan_out_t *out)
{
	if (cs->lockout2 > 0U) {
		cs->lockout2--;
		return;
	}
	const uint8_t ph = (uint8_t)(frame_idx & 1U);
	if (cs->st2 == 0U) {
		const uint8_t bit = (f_avg >= 0.0f) ? 1U : 0U;
		cs->sr2[ph] = (cs->sr2[ph] >> 1) | ((uint32_t)bit << 31);
		if (__builtin_popcount(cs->sr2[ph] ^ NOBLE_ADV_AA) > 1) return;
		float cfo_hz = 0.0f, mod_h = 0.0f, snr_db = 0.0f;
		estimate_aa_cfo_h(cs, 2U, frame_idx, lo_res_hz, &cfo_hz, &mod_h, &snr_db);
		if (snr_db < NB_MIN_SNR_ADV || mod_h < 0.30f || mod_h > 0.72f) return;
		cs->st2 = 1U;
		cs->ph2 = ph;
		cs->bit_idx2 = 0U;
		cs->byte_acc2 = 0U;
		cs->crc_st2 = NB_CRC_INIT;
		noble_whit_init(cs->whit_p2, cs->ble_ch);
		cs->cfo2 = cfo_hz;
		cs->h2 = mod_h;
		cs->snr2 = snr_db;
		cs->aa_t2_us = (float)frame_idx * 0.25f;
		return;
	}
	if (ph != cs->ph2) return;
	const float cfo_rad = (cs->cfo2 - lo_res_hz) / NB_HZ_PER_RAD;
	const uint8_t raw_bit = (f_avg >= cfo_rad) ? 1U : 0U;
	if (cs->st2 <= 2U || cs->rem_bytes2 > 3U) {
		const uint8_t dbit = (uint8_t)(raw_bit ^ noble_whit_bit(cs->whit_p2));
		cs->crc_st2 = crc24_step(cs->crc_st2, dbit);
		cs->byte_acc2 |= (uint8_t)(dbit << cs->bit_idx2);
		if (++cs->bit_idx2 < 8U) return;
		cs->bit_idx2 = 0U;
		if (cs->st2 == 1U) {
			cs->hdr0_2 = cs->byte_acc2;
			cs->st2 = 2U;
		} else if (cs->st2 == 2U) {
			cs->hdr1_2 = cs->byte_acc2;
			if (cs->hdr1_2 < 6U) {
				cs->st2 = 0U;
			} else {
				cs->rem_bytes2 = (uint16_t)(cs->hdr1_2 + 3U);
				cs->st2 = 3U;
			}
		} else {
			cs->rem_bytes2--;
			if (cs->rem_bytes2 == 3U) cs->crc_rx2 = 0U;
		}
		cs->byte_acc2 = 0U;
		return;
	}
	const uint8_t dbit = (uint8_t)(raw_bit ^ noble_whit_bit(cs->whit_p2));
	cs->crc_rx2 = (cs->crc_rx2 << 1) | (uint32_t)dbit;
	if (++cs->bit_idx2 < 8U) return;
	cs->bit_idx2 = 0U;
	cs->rem_bytes2--;
	if (cs->rem_bytes2 == 0U) {
		if ((cs->crc_rx2 & 0xFFFFFFU) == (cs->crc_st2 & 0xFFFFFFU)) {
			record_pkt(out, cs, 2U, (uint8_t)(cs->hdr0_2 & 0x0FU),
				   (uint8_t)((cs->hdr0_2 >> 6) & 1U), cs->hdr1_2,
				   cs->aa_t2_us, cs->snr2, cs->cfo2, cs->h2);
			cs->b_had_adv = true;
			cs->crc_ok_t_end = frame_idx;
		}
		cs->st2 = 0U;
		cs->lockout2 = 4U;
	}
}

static void check_blind_dhop(noble_ch_state_t *cs, uint32_t frame_idx, noble_scan_out_t *out)
{
	if (cs->ble_ch >= 37U || cs->b_had_adv || cs->burst_len < NB_DHOP_MIN_LEN ||
	    cs->b_f_n < 128U) {
		return;
	}
	if (cs->last_dhop_samp > 0U && frame_idx - cs->last_dhop_samp < 400U) return;
	const float mean_p = cs->b_pwr_sum / (float)cs->burst_len;
	const float mean_p2 = cs->b_pwr2_sum / (float)cs->burst_len;
	const float mean_adj = cs->b_adj_sum / (float)cs->burst_len + 1e-9f;
	const float nf = (cs->noise_ema > 1e-6f) ? cs->noise_ema : 1e-6f;
	if (10.0f * log10f(mean_p / nf + 1e-9f) < NB_MIN_SNR_DHOP) return;
	/* Gate 1: narrowband isolation during burst (rejects Wi-Fi OFDM & 802.15.4). */
	if (10.0f * log10f(mean_p / mean_adj + 1e-9f) < NB_DHOP_ISO_DB) return;
	/* Gate 2: constant envelope (rejects high-PAPR OFDM). */
	const float var_n = (mean_p2 / (mean_p * mean_p + 1e-12f)) - 1.0f;
	if (var_n > NB_DHOP_VAR_MAX) return;
	/* Gate 3: 1M preamble alternation over any phase shift 0..15 + GFSK mod_h in [0.35, 0.68]. */
	int best_alt = 0;
	float best_h = 0.0f;
	for (uint32_t off = 0U; off < 16U; off++) {
		float mean_f = 0.0f;
		for (uint32_t i = 0U; i < 32U; i++) mean_f += cs->b_f[off + i];
		mean_f /= 32.0f;
		int alt_ok = 0, prev_s = 0;
		float dev_sum = 0.0f;
		for (uint32_t sym = 0U; sym < 8U; sym++) {
			const float s = 0.5f * (cs->b_f[off + 4U * sym + 1U] + cs->b_f[off + 4U * sym + 2U]) - mean_f;
			const int sg = (s >= 0.0f) ? 1 : -1;
			if (sym > 0U && sg == -prev_s) alt_ok++;
			prev_s = sg;
			dev_sum += fabsf(s);
		}
		if (alt_ok > best_alt) {
			best_alt = alt_ok;
			best_h = 2.0f * ((dev_sum / 8.0f) * NB_HZ_PER_RAD * 0.001f) / 1000.0f;
		}
	}
	if (best_alt < 6 || best_h < 0.35f || best_h > 0.68f) return;
	out->dhop_hits++;
	out->ch_dhop[cs->ble_ch]++;
	cs->last_dhop_samp = frame_idx;
}

static void step_channel(noble_ch_state_t *cs, float re, float im, float m2,
			 float lo_res_hz, uint32_t frame_idx,
			 const float *bin_m2, uint32_t m_len, noble_scan_out_t *out)
{
	cs->pwr_acc += m2;
	cs->cur_m2 = m2;
	if (frame_idx == 0U) {
		cs->prev_re = re;
		cs->prev_im = im;
		cs->noise_ema = (m2 > 1e-3f) ? m2 : 1e-3f;
		return;
	}
	const float cross_re = re * cs->prev_re + im * cs->prev_im;
	const float cross_im = im * cs->prev_re - re * cs->prev_im;
	const float dphi = atan2f(cross_im, cross_re);
	cs->prev_re = re;
	cs->prev_im = im;

	cs->f_ring[cs->rpos] = dphi;
	cs->m_ring[cs->rpos] = m2;
	const uint16_t p1 = (uint16_t)((cs->rpos + NOBLE_HIST_LEN - 1U) % NOBLE_HIST_LEN);
	const uint16_t p2 = (uint16_t)((cs->rpos + NOBLE_HIST_LEN - 2U) % NOBLE_HIST_LEN);
	const uint16_t p3 = (uint16_t)((cs->rpos + NOBLE_HIST_LEN - 3U) % NOBLE_HIST_LEN);
	const float f2 = 0.5f * (dphi + cs->f_ring[p1]);
	const float f1 = 0.25f * (dphi + cs->f_ring[p1] + cs->f_ring[p2] + cs->f_ring[p3]);
	cs->rpos = (uint16_t)((cs->rpos + 1U) % NOBLE_HIST_LEN);

	/* Track noise floor slowly during non-burst samples. */
	if (cs->st1 == 0U && cs->st2 == 0U && m2 < cs->noise_ema * 4.0f) {
		cs->noise_ema = 0.992f * cs->noise_ema + 0.008f * m2;
	}
	step_adv_phy1(cs, f1, lo_res_hz, frame_idx, out);
	step_adv_phy2(cs, f2, lo_res_hz, frame_idx, out);

	/* Burst state for blind data-hop detector on ch < 37. */
	const float thr = ((cs->noise_ema > 1e-4f) ? cs->noise_ema : 1e-4f) * 8.0f;
	const uint32_t bp = (cs->sb_idx + 1U) % m_len;
	const uint32_t bm = (cs->sb_idx + m_len - 1U) % m_len;
	const float adj_p = 0.5f * (bin_m2[bp] + bin_m2[bm]);
	if (m2 >= thr) {
		if (cs->burst_len == 0U) {
			cs->burst_start_samp = (uint16_t)frame_idx;
			cs->b_pwr_sum = 0.0f;
			cs->b_pwr2_sum = 0.0f;
			cs->b_adj_sum = 0.0f;
			cs->b_f_n = 0U;
			cs->b_had_adv = false;
		}
		cs->burst_len++;
		cs->b_pwr_sum += m2;
		cs->b_pwr2_sum += m2 * m2;
		cs->b_adj_sum += adj_p;
		if (cs->b_f_n < 128U) cs->b_f[cs->b_f_n++] = dphi;
	} else if (cs->burst_len > 0U) {
		check_blind_dhop(cs, frame_idx, out);
		cs->burst_len = 0U;
	}
}

static uint32_t setup_channels(noble_ws_t *ws, uint32_t fs_mhz, uint32_t lo_mhz,
			       noble_scan_out_t *out)
{
	const uint32_t m_len = (fs_mhz == 80U) ? NOBLE_M_80 : NOBLE_M_40;
	const int max_sb = (fs_mhz == 80U) ? 17 : 9;
	uint32_t n_act = 0U;
	memset(ws->ch, 0, sizeof(ws->ch));
	for (int sb = -max_sb; sb <= max_sb && n_act < NOBLE_MAX_SLOTS; sb++) {
		const int32_t rf = (int32_t)lo_mhz + 2 * sb;
		if (rf < 2402 || rf > 2480) continue;
		const uint8_t bch = noble_rf_to_logical_ch((uint32_t)rf);
		if (bch >= NOBLE_NUM_CH) continue;
		noble_ch_state_t *cs = &ws->ch[n_act++];
		cs->rf_mhz = (uint16_t)rf;
		cs->ble_ch = bch;
		cs->active = 1U;
		cs->sb_idx = (uint8_t)((sb >= 0) ? sb : (sb + (int)m_len));
		out->ch_seen[bch]++;
	}
	return n_act;
}

uint8_t noble_find_hop_pairs(noble_scan_out_t *out)
{
	if (!out) return 0U;
	out->n_hops = 0U;
	for (uint8_t i = 0U; i < out->n_pkts && out->n_hops < NOBLE_MAX_HOPS; i++) {
		const noble_pkt_t *a = &out->pkts[i];
		for (uint8_t j = (uint8_t)(i + 1U); j < out->n_pkts && out->n_hops < NOBLE_MAX_HOPS; j++) {
			const noble_pkt_t *b = &out->pkts[j];
			if (a->ble_ch == b->ble_ch || a->phy != b->phy) continue;
			if (a->pdu_type != b->pdu_type || a->pdu_len != b->pdu_len) continue;
			const float dt = fabsf(b->t_us - a->t_us);
			if (dt < 120.0f || dt > 1050.0f) continue;
			if (fabsf(b->cfo_ppm - a->cfo_ppm) > 1.8f) continue;
			if (fabsf(b->mod_h - a->mod_h) > 0.04f) continue;
			noble_hop_pair_t *hp = &out->hops[out->n_hops++];
			hp->ch_a = (a->t_us <= b->t_us) ? a->ble_ch : b->ble_ch;
			hp->ch_b = (a->t_us <= b->t_us) ? b->ble_ch : a->ble_ch;
			hp->phy = a->phy;
			hp->pdu_type = a->pdu_type;
			hp->pdu_len = a->pdu_len;
			hp->dt_us = dt;
			hp->cfo_ppm = 0.5f * (a->cfo_ppm + b->cfo_ppm);
			hp->mod_h = 0.5f * (a->mod_h + b->mod_h);
		}
	}
	return out->n_hops;
}

int noble_scan_words(noble_ws_t *ws, const uint32_t *words, int n_words,
		     uint32_t fs_mhz, uint32_t lo_mhz, float lo_res_hz,
		     noble_scan_out_t *out)
{
	if (!ws || !ws->ready || !words || !out) return -1;
	if ((fs_mhz != 40U && fs_mhz != 80U) || (lo_mhz & 1U) != 0U) return -2;
	if (lo_mhz < 2402U || lo_mhz > 2480U) return -3;
	const uint32_t m_len = (fs_mhz == 80U) ? NOBLE_M_80 : NOBLE_M_40;
	const uint32_t d_hop = (fs_mhz == 80U) ? NOBLE_D_80 : NOBLE_D_40;
	const uint32_t l_tap = (fs_mhz == 80U) ? NOBLE_L_80 : NOBLE_L_40;
	const float *proto = (fs_mhz == 80U) ? ws->h80 : ws->h40;
	if (n_words < (int)(l_tap + 256U) || n_words > 65536) return -4;

	float si = 0.0f, sq = 0.0f;
	for (int i = 0; i < n_words; i++) {
		si += (float)nb_rx_i(words[i]);
		sq += (float)nb_rx_q(words[i]);
	}
	const float mi = si / (float)n_words;
	const float mq = sq / (float)n_words;
	const uint32_t n_act = setup_channels(ws, fs_mhz, lo_mhz, out);
	const uint32_t n_frames = (uint32_t)((n_words - (int)l_tap) / (int)d_hop) + 1U;
	for (uint32_t f = 0U; f < n_frames && f < 6500U; f++) {
		const uint32_t base = f * d_hop;
		for (uint32_t p = 0U; p < m_len; p++) {
			float ar = 0.0f, ai = 0.0f;
			for (uint32_t k = 0U; k < 4U; k++) {
				const uint32_t idx = base + k * m_len + p;
				const float wt = proto[k * m_len + p];
				ar += ((float)nb_rx_i(words[idx]) - mi) * wt;
				ai += ((float)nb_rx_q(words[idx]) - mq) * wt;
			}
			ws->acc_re[p] = ar;
			ws->acc_im[p] = ai;
		}
		dft_selected_bins(ws, m_len, f, ws->bin_re, ws->bin_im, ws->bin_m2);
		for (uint32_t c = 0U; c < n_act; c++) {
			noble_ch_state_t *cs = &ws->ch[c];
			const uint8_t bi = cs->sb_idx;
			step_channel(cs, ws->bin_re[bi], ws->bin_im[bi], ws->bin_m2[bi],
				     lo_res_hz, f, ws->bin_m2, m_len, out);
		}
	}
	for (uint32_t c = 0U; c < n_act; c++) {
		noble_ch_state_t *cs = &ws->ch[c];
		check_blind_dhop(cs, n_frames, out);
		const float avg_p = (n_frames > 0U) ? (cs->pwr_acc / (float)n_frames) : 0.0f;
		const float dbfs = 10.0f * log10f(avg_p / 262144.0f + 1e-12f);
		if (cs->ble_ch < NOBLE_NUM_CH) {
			if (out->ch_seen[cs->ble_ch] == 1U) out->ch_dbfs[cs->ble_ch] = dbfs;
			else out->ch_dbfs[cs->ble_ch] = 0.5f * (out->ch_dbfs[cs->ble_ch] + dbfs);
		}
	}
	ws->frames += n_frames;
	(void)noble_find_hop_pairs(out);
	return 0;
}

#ifndef NOBLE_RX_ONLY
static float synth_rand_norm(uint32_t *seed)
{
	*seed = (*seed) * 1664525U + 1013904223U;
	const float u1 = ((float)((*seed >> 8) & 0xFFFFU) + 1.0f) / 65537.0f;
	*seed = (*seed) * 1664525U + 1013904223U;
	const float u2 = ((float)((*seed >> 8) & 0xFFFFU) + 1.0f) / 65537.0f;
	return sqrtf(-2.0f * logf(u1)) * cosf(NB_TWO_PI * u2);
}

int noble_synth_ble_pkt(float *iq_re, float *iq_im, int max_n, uint32_t fs_hz,
			float offset_hz, uint8_t ble_ch, uint8_t phy,
			uint8_t pdu_type, uint8_t tx_add, uint32_t aa,
			const uint8_t *payload, uint8_t pdu_len,
			float mod_h, float amp, int start_samp)
{
	if (!iq_re || !iq_im || (phy != 1U && phy != 2U) || pdu_len < 6U) return -1;
	uint8_t raw[270];
	raw[0] = (uint8_t)((pdu_type & 0x0FU) | ((tx_add & 1U) << 6));
	raw[1] = pdu_len;
	for (uint8_t i = 0U; i < pdu_len; i++) raw[2U + i] = payload ? payload[i] : (uint8_t)(i + 1U);
	const uint32_t crc = noble_crc24_adv(raw, (size_t)(2U + pdu_len));
	uint8_t tx_bytes[274];
	noble_dewhiten_bytes(raw, tx_bytes, (size_t)(2U + pdu_len), ble_ch);
	/* Append 24-bit CRC MSB-first (and whiten with continuing LFSR!). */
	uint8_t wp[7];
	noble_whit_init(wp, ble_ch);
	for (uint32_t i = 0U; i < (uint32_t)(2U + pdu_len) * 8U; i++) (void)noble_whit_bit(wp);
	for (uint8_t b = 0U; b < 3U; b++) {
		uint8_t cb = 0U;
		for (uint8_t k = 0U; k < 8U; k++) {
			const uint8_t cbit = (uint8_t)((crc >> (23U - (b * 8U + k))) & 1U);
			cb |= (uint8_t)((cbit ^ noble_whit_bit(wp)) << k);
		}
		tx_bytes[2U + pdu_len + b] = cb;
	}
	const uint32_t pre_bits = (phy == 1U) ? 8U : 16U;
	const uint32_t n_bits = pre_bits + 32U + (uint32_t)(2U + pdu_len + 3U) * 8U;
	const uint32_t sps = fs_hz / ((phy == 1U) ? 1000000U : 2000000U);
	const float dev_hz = 0.5f * mod_h * ((phy == 1U) ? 1000000.0f : 2000000.0f);
	float phase = 0.0f;
	for (uint32_t bi = 0U; bi < n_bits; bi++) {
		uint8_t bit = 0U;
		if (bi < pre_bits) bit = (uint8_t)(bi & 1U);
		else if (bi < pre_bits + 32U) bit = (uint8_t)((aa >> (bi - pre_bits)) & 1U);
		else {
			const uint32_t pi = bi - pre_bits - 32U;
			bit = (uint8_t)((tx_bytes[pi >> 3] >> (pi & 7U)) & 1U);
		}
		const float freq_hz = offset_hz + (bit ? dev_hz : -dev_hz);
		const float dph = NB_TWO_PI * freq_hz / (float)fs_hz;
		for (uint32_t s = 0U; s < sps; s++) {
			const int idx = start_samp + (int)(bi * sps + s);
			if (idx >= 0 && idx < max_n) {
				iq_re[idx] += amp * cosf(phase);
				iq_im[idx] += amp * sinf(phase);
			}
			phase += dph;
		}
	}
	return (int)(n_bits * sps);
}

void noble_pack_iq_words(const float *iq_re, const float *iq_im, uint32_t *words,
			 int n, float noise_sigma, uint32_t *seed)
{
	for (int i = 0; i < n; i++) {
		int ii = (int)lrintf(iq_re[i] + noise_sigma * synth_rand_norm(seed));
		int qq = (int)lrintf(iq_im[i] + noise_sigma * synth_rand_norm(seed));
		if (ii < -512) ii = -512;
		if (ii > 511) ii = 511;
		if (qq < -512) qq = -512;
		if (qq > 511) qq = 511;
		words[i] = (((uint32_t)ii & 0x3FFU) << 10) | ((uint32_t)qq & 0x3FFU);
	}
}
#endif
