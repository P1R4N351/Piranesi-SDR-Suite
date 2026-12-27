/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoUMTS v1.0.0: Receive-only 3GPP TS 25.211/25.212/25.213 3G UMTS/WCDMA
 * (3.84 Mcps FDD) P-SCH + S-SCH + P-CPICH + STTD + P-CCPCH/BCH receiver.
 * Zero malloc, 0 B .bss, NASA Power-of-Ten compliant (<= 60 lines/fn). */
#include "noumts.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const int8_t k_a16[16] = {
	1, 1, 1, 1, 1, 1, -1, -1, 1, -1, 1, -1, 1, -1, -1, 1
};
static const int8_t k_g_psc[16] = {
	1, 1, 1, -1, -1, 1, -1, -1, 1, 1, 1, -1, 1, -1, 1, 1
};
static const int8_t k_b16[16] = {
	1, 1, 1, 1, 1, 1, -1, -1, -1, 1, -1, 1, -1, 1, 1, -1
};
static const int8_t k_z_out[16] = {
	1, 1, 1, -1, 1, 1, -1, -1, 1, -1, 1, -1, -1, -1, -1, -1
};
/* TS 25.211 Fig 14 orthogonal Antenna-2 CPICH sign pattern (00->+1, 11->-1) */
static float ant2_sign(uint32_t frame_slot, int sym)
{
	const uint32_t idx = (frame_slot % 15u) * 10u + (uint32_t)sym;
	if (idx == 149u) return 1.0f;
	return (((idx >> 1) & 1u) == 0u) ? -1.0f : 1.0f;
}
/* TS 25.212 Table 7: 2nd interleaver column permutation (C2=30, R2=9) */
static const uint8_t k_p2[30] = {
	0, 20, 10, 5, 15, 25, 3, 13, 23, 8, 18, 28, 1, 11, 21,
	6, 16, 26, 4, 14, 24, 19, 9, 29, 12, 2, 7, 22, 27, 17
};
/* Official 3GPP TS 25.213 V18.0.0 Table 4: 64x15 SSC allocation (0-based 0..15) */
static const uint8_t k_ssc_tbl[64][15] = {
	{  0, 0, 1, 7, 8, 9,14, 7, 9,15, 1, 6,14, 6,15 },
	{  0, 0, 4,15, 6, 2,13,15, 2, 9, 4,11,13,11, 9 },
	{  0, 1, 0,14, 4, 4,11,15, 5,10, 1,15,10,14,11 },
	{  0, 1, 2, 0, 7, 5, 4, 1, 4, 7, 3, 3, 5, 2, 6 },
	{  0, 1,15, 5, 5,10,14, 4,11, 0,14,11,15,10, 1 },
	{  0, 2, 3, 6, 3, 0, 4, 4, 2, 5, 1, 7, 6, 5, 7 },
	{  0, 3,10, 2, 3, 9, 8, 1,10, 1, 9,11,11, 8, 2 },
	{  0, 4, 5, 5,13, 8, 9, 1,12, 8, 1, 4,13, 0,12 },
	{  0, 5, 9, 9, 3,10, 6,12,15,10,12, 5, 3, 0,15 },
	{  0, 5,12, 1,13, 1, 5, 4, 4,12, 9, 8, 0,13, 9 },
	{  0, 6, 7, 4, 6, 1, 3, 2, 7, 2, 1, 5, 5, 3, 4 },
	{  0, 6, 9, 8,15, 6, 8,14, 0, 7,15, 7,14, 1, 1 },
	{  0, 7,11, 8, 8, 3,12,15, 4, 0,12, 4,11, 3, 7 },
	{  0, 7,13, 9,13, 0,14,14, 7, 4,10, 3, 9, 4, 3 },
	{  0, 8, 1,14,14,15, 9, 6, 7, 0, 9, 7, 1,15, 8 },
	{  0, 8,14, 5,15, 1,12,13, 9,10, 6, 3, 4,11, 2 },
	{  0, 9, 8,10,14, 6, 5, 3,15, 4, 1,11,12, 2,13 },
	{  0,10,13, 3,12, 1, 8, 9,11,15, 7, 4, 2,14, 5 },
	{  0,11,11,12,13, 6, 1, 7,13, 1, 0,12,10, 7,10 },
	{  0,11,14, 4, 3,13, 2,15, 6, 7, 5, 1, 9,10,12 },
	{  0,14, 3, 2, 6, 5, 9,12,11, 4,13,15, 7, 1,10 },
	{  0,15, 2,11,10, 8,12, 4, 7, 1,13, 6, 3, 9,14 },
	{  1, 1, 4, 9,15,10, 2, 9,10, 7, 4,12, 2,12, 7 },
	{  1, 1,11, 2,14, 4, 7, 2, 4,13,11, 8, 7, 8,13 },
	{  1, 2, 5,15,11,15, 2,12,12, 5, 6, 8, 1,11, 6 },
	{  1, 2, 7, 1, 8,14,13, 2,13, 8, 4, 4,14, 7,11 },
	{  1, 3, 6, 8, 4, 3, 8,10, 1,13, 4,13,10,15,15 },
	{  1, 3,12,11,11, 6,14, 9, 4, 1,14, 4,12, 6, 3 },
	{  1, 4, 8, 8, 2,11, 7,13,14,11,13, 4, 2, 1,14 },
	{  1, 4,10, 6, 1,10, 8, 3,15, 6,15, 8,13,13, 3 },
	{  1, 5, 1,12, 2, 2,11, 8, 6,15, 5, 8,15,12,11 },
	{  1, 5, 8, 6, 6,15,12, 2,11, 1,12,11, 8,15, 5 },
	{  1, 6,11,14, 1,11, 3, 9,12,14,12, 3, 4, 4, 9 },
	{  1, 6,13,15, 4, 8, 1, 8,15,10,10, 4, 6, 3,13 },
	{  1, 7, 4,11, 4, 1,13,13, 7,14, 2, 8,11,14, 8 },
	{  1, 8,12, 3, 1,12, 7,10, 5, 3, 5, 7,14,14,10 },
	{  1, 9, 2, 1,12,15, 7, 9, 7,12,10,10,15, 2, 4 },
	{  1,10,14, 2,10, 5,13, 9,14, 9, 5, 6, 6,13, 2 },
	{  1,15, 3, 4,15,13, 6,10, 3,10,13, 8, 8, 6, 4 },
	{  2, 2, 3, 5,10,11,12, 5,11,13, 3, 4,12, 4,13 },
	{  2, 2, 5, 4,15, 8,14, 4, 8, 9, 5, 3,14, 3, 9 },
	{  2, 3, 4,13, 3, 5,11,12, 4,12, 5,10,10,11,13 },
	{  2, 3, 8,15, 9, 3,15,14, 2, 4, 9, 4,14, 5, 5 },
	{  2, 3,15, 9, 4, 9, 3, 8, 8,15,14, 5, 2, 4,14 },
	{  2, 4,11,10,13, 4,10,12, 2, 5,13, 5,12, 3, 3 },
	{  2, 5, 3, 9, 5, 4, 8,14, 3,14, 4,15,15, 8, 9 },
	{  2, 6, 7, 7,15,10,11, 3,14,10, 3, 6,15, 2,14 },
	{  2, 6,15,10, 3,14, 2,14,10,11,11, 3, 6, 7,15 },
	{  2, 7, 6,14, 3, 7,14,11, 2,15, 3,15,11,10,10 },
	{  2, 7,14, 3,15, 3, 7, 6, 6,14,11,10, 2,15,11 },
	{  2, 9, 9,14,15, 4, 3, 5,15, 3, 2,14, 8, 5, 8 },
	{  2,12,10, 4, 3,11, 3,10, 5, 5, 4, 2,13,12,11 },
	{  2,13, 6, 8,13, 9,12, 7, 6, 7, 9, 3, 3,12, 8 },
	{  4, 4, 7,13,15,12, 5,13,12, 6, 7,14, 5,14, 6 },
	{  4, 5,10, 6, 9, 7, 4, 7, 6,11,11, 9, 5, 8,10 },
	{  4, 5,12, 7,12, 4, 6, 6, 5,15,13,14, 7,15,14 },
	{  4, 6, 8, 9, 6,10, 5,11, 8,11,10, 7, 7, 5, 9 },
	{  4, 8, 5, 7, 9, 8, 7,11, 4,10, 9,10,11, 6, 6 },
	{  4, 9, 9,11, 7,10, 8, 6, 7, 8, 4,11, 5, 6, 5 },
	{  4, 9,11, 5, 4,11, 7, 8, 6, 5, 6, 7,10,10, 8 },
	{  4,12,14,14,13, 7, 5, 6,15, 7, 6,12,13, 4,15 },
	{  8, 9,12, 9,10,14,14, 8,15,11,13,12,15,13,10 },
	{  8,10,11,14,11, 8,12,12,10,13, 9,15,14,13,15 },
	{  8,11, 9,14,12,13, 8,13,14,10,10,12,11,15, 9 }
};

static const float k_cfo_grid[5] = { -16000.0f, -8000.0f, 0.0f, 8000.0f, 16000.0f };

uint32_t noumts_lf_step_x(uint32_t st)
{
	const uint32_t b = ((st >> 7) ^ st) & 1u;
	return (st >> 1) | (b << 17);
}

uint32_t noumts_lf_step_y(uint32_t st)
{
	const uint32_t b = ((st >> 10) ^ (st >> 7) ^ (st >> 5) ^ st) & 1u;
	return (st >> 1) | (b << 17);
}

static void mat_mul_gf2(const uint32_t a[18], const uint32_t b[18], uint32_t out[18])
{
	for (int r = 0; r < 18; r++) {
		uint32_t v = 0u;
		for (int c = 0; c < 18; c++) {
			if ((a[r] >> c) & 1u) v ^= b[c];
		}
		out[r] = v;
	}
}

static uint32_t mat_vec_gf2(const uint32_t m[18], uint32_t v)
{
	uint32_t res = 0u;
	for (int b = 0; b < 18; b++) {
		if ((v >> b) & 1u) res ^= m[b];
	}
	return res;
}

uint32_t noumts_lf_jump(const uint32_t mat[18], uint32_t init_st, uint32_t steps)
{
	uint32_t base[18], acc[18], tmp[18];
	for (int i = 0; i < 18; i++) {
		base[i] = mat[i];
		acc[i] = 1u << i;
	}
	uint32_t n = steps % NOUMTS_GOLD_LEN;
	for (int bit = 0; bit < 18 && n > 0u; bit++) {
		if (n & 1u) {
			mat_mul_gf2(acc, base, tmp);
			memcpy(acc, tmp, sizeof(acc));
		}
		n >>= 1;
		if (n > 0u) {
			mat_mul_gf2(base, base, tmp);
			memcpy(base, tmp, sizeof(base));
		}
	}
	return mat_vec_gf2(acc, init_st);
}

static void build_rrc_taps(float rrc[NOUMTS_RRC_TAPS])
{
	const float alpha = 0.22f;
	const int half = (int)(NOUMTS_RRC_TAPS / 2u);
	float sum = 0.0f;
	for (int k = 0; k < (int)NOUMTS_RRC_TAPS; k++) {
		const float t = (float)(k - half) * 0.5f;
		float h;
		if (fabsf(t) < 1e-6f) {
			h = 1.0f - alpha + (4.0f * alpha / (float)M_PI);
		} else if (fabsf(fabsf(t) - 1.0f / (4.0f * alpha)) < 1e-5f) {
			const float a = (float)M_PI / (4.0f * alpha);
			h = (alpha / sqrtf(2.0f)) *
			    ((1.0f + 2.0f / (float)M_PI) * sinf(a) +
			     (1.0f - 2.0f / (float)M_PI) * cosf(a));
		} else {
			const float pit = (float)M_PI * t;
			const float d = pit * (1.0f - 16.0f * alpha * alpha * t * t);
			h = (sinf(pit * (1.0f - alpha)) +
			     4.0f * alpha * t * cosf(pit * (1.0f + alpha))) / d;
		}
		const float w = 0.54f - 0.46f * cosf(2.0f * (float)M_PI * (float)k / (float)(NOUMTS_RRC_TAPS - 1u));
		rrc[k] = h * w;
		sum += rrc[k];
	}
	const float inv = (fabsf(sum) > 1e-6f) ? (1.0f / sum) : 1.0f;
	for (uint32_t k = 0u; k < NOUMTS_RRC_TAPS; k++) rrc[k] *= inv;
}

void noumts_init(noumts_ws_t *ws)
{
	if (!ws) return;
	memset(ws->slot_valid, 0, sizeof(ws->slot_valid));
	memset(ws->slot_llrs, 0, sizeof(ws->slot_llrs));
	build_rrc_taps(ws->rrc);
	for (int b = 0; b < 18; b++) {
		ws->mat_x[b] = noumts_lf_step_x(1u << b);
		ws->mat_y[b] = noumts_lf_step_y(1u << b);
	}
}

void noumts_gold_init(const noumts_ws_t *ws, uint16_t psc, uint32_t chip_off,
		      noumts_gold_t *g)
{
	const uint32_t n = (uint32_t)(psc & 511u) * 16u;
	const uint32_t c = chip_off % NOUMTS_CHIPS_FRAME;
	g->xi = noumts_lf_jump(ws->mat_x, 1u, (n + c) % NOUMTS_GOLD_LEN);
	g->xq = noumts_lf_jump(ws->mat_x, 1u, (n + c + 131072u) % NOUMTS_GOLD_LEN);
	g->yi = noumts_lf_jump(ws->mat_y, 0x3FFFFu, c);
	g->yq = noumts_lf_jump(ws->mat_y, 0x3FFFFu, (c + 131072u) % NOUMTS_GOLD_LEN);
}

void noumts_gold_chip(noumts_gold_t *g, float *ci_out, float *cq_out)
{
	const uint32_t zi = (g->xi ^ g->yi) & 1u;
	const uint32_t zq = (g->xq ^ g->yq) & 1u;
	*ci_out = zi ? -1.0f : 1.0f;
	*cq_out = zq ? -1.0f : 1.0f;
	g->xi = noumts_lf_step_x(g->xi);
	g->xq = noumts_lf_step_x(g->xq);
	g->yi = noumts_lf_step_y(g->yi);
	g->yq = noumts_lf_step_y(g->yq);
}

void noumts_ssc_fwht(const float blk_r[16], const float blk_i[16],
		     float out_r[16], float out_i[16])
{
	for (int i = 0; i < 16; i++) {
		out_r[i] = blk_r[i];
		out_i[i] = blk_i[i];
	}
	for (int len = 1; len < 16; len <<= 1) {
		for (int i = 0; i < 16; i += (len << 1)) {
			for (int j = 0; j < len; j++) {
				const float ar = out_r[i + j], ai = out_i[i + j];
				const float br = out_r[i + j + len], bi = out_i[i + j + len];
				out_r[i + j] = ar + br;
				out_i[i + j] = ai + bi;
				out_r[i + j + len] = ar - br;
				out_i[i + j + len] = ai - bi;
			}
		}
	}
}

uint16_t noumts_crc16(const uint8_t *bits, uint32_t len)
{
	uint32_t reg = 0u;
	for (uint32_t i = 0u; i < len; i++) {
		const uint32_t fb = ((reg >> 15) ^ (uint32_t)(bits[i] & 1u)) & 1u;
		reg = (reg << 1) & 0xFFFFu;
		if (fb) reg ^= 0x1021u;
	}
	return (uint16_t)(reg & 0xFFFFu);
}

static uint32_t parity9(uint32_t v)
{
	v ^= v >> 8;
	v ^= v >> 4;
	v ^= v >> 2;
	v ^= v >> 1;
	return v & 1u;
}

void noumts_bch_encode(const uint8_t info246[NOUMTS_BCH_BITS],
		       uint8_t slot_bits[NOUMTS_SLOTS_TTI][18])
{
	uint8_t b[270];
	for (uint32_t i = 0u; i < NOUMTS_BCH_BITS; i++) b[i] = info246[i] & 1u;
	const uint16_t crc = noumts_crc16(b, NOUMTS_BCH_BITS);
	/* TS 25.212 §4.2.1.2: reverse-order parity attachment */
	for (uint32_t k = 0u; k < 16u; k++) b[NOUMTS_BCH_BITS + k] = (uint8_t)((crc >> k) & 1u);
	for (uint32_t k = 0u; k < 8u; k++) b[262u + k] = 0u;
	uint8_t coded[2][270];
	uint32_t sr = 0u;
	for (uint32_t i = 0u; i < 270u; i++) {
		sr = ((sr << 1) | b[i]) & 0x1FFu;
		coded[0][i] = (uint8_t)parity9(sr & 0x11Du); /* G0 = 561 oct (D^0 at bit 0) */
		coded[1][i] = (uint8_t)parity9(sr & 0x1AFu); /* G1 = 753 oct (D^0 at bit 0) */
	}
	for (uint32_t f = 0u; f < 2u; f++) {
		for (uint32_t c = 0u; c < 30u; c++) {
			const uint32_t orig_c = k_p2[c];
			for (uint32_t r = 0u; r < 9u; r++) {
				const uint32_t p = c * 9u + r;
				slot_bits[f * 15u + (p / 18u)][p % 18u] = coded[f][r * 30u + orig_c];
			}
		}
	}
}

static void viterbi_k9_step(const float llr0, const float llr1,
			    const float prev[256], float cur[256], uint8_t tb[32])
{
	memset(tb, 0, 32u);
	for (uint32_t s = 0u; s < 256u; s++) {
		const uint32_t p0 = s >> 1;
		const uint32_t p1 = p0 | 128u;
		const uint32_t sr0 = (p0 << 1) | (s & 1u);
		const uint32_t sr1 = (p1 << 1) | (s & 1u);
		const float c00 = parity9(sr0 & 0x11Du) ? -1.0f : 1.0f;
		const float c01 = parity9(sr0 & 0x1AFu) ? -1.0f : 1.0f;
		const float c10 = parity9(sr1 & 0x11Du) ? -1.0f : 1.0f;
		const float c11 = parity9(sr1 & 0x1AFu) ? -1.0f : 1.0f;
		const float m0 = prev[p0] + c00 * llr0 + c01 * llr1;
		const float m1 = prev[p1] + c10 * llr0 + c11 * llr1;
		if (m1 > m0) {
			cur[s] = m1;
			tb[s >> 3] |= (uint8_t)(1u << (s & 7u));
		} else {
			cur[s] = m0;
		}
	}
}

int noumts_bch_decode(noumts_ws_t *ws,
		      const float slot_llrs[NOUMTS_SLOTS_TTI][18],
		      const uint8_t slot_valid[NOUMTS_SLOTS_TTI],
		      uint8_t out_bits[NOUMTS_BCH_BITS], uint16_t *sfn_out)
{
	uint32_t vcnt = 0u, bits_nz = 0u;
	float esum = 0.0f;
	for (uint32_t sl = 0u; sl < NOUMTS_SLOTS_TTI; sl++) {
		if (!slot_valid[sl]) continue;
		vcnt++;
		for (uint32_t b = 0u; b < 18u; b++) {
			const float av = fabsf(slot_llrs[sl][b]);
			esum += av;
			if (av > 1e-6f) bits_nz++;
		}
	}
	if (vcnt < 16u || bits_nz < 260u || esum < 1e-3f) return 0;
	float coded[2][270];
	memset(coded, 0, sizeof(coded));
	for (uint32_t f = 0u; f < 2u; f++) {
		for (uint32_t c = 0u; c < 30u; c++) {
			const uint32_t orig_c = k_p2[c];
			for (uint32_t r = 0u; r < 9u; r++) {
				const uint32_t p = c * 9u + r;
				const uint32_t sl = f * 15u + (p / 18u);
				coded[f][r * 30u + orig_c] = slot_valid[sl] ? slot_llrs[sl][p % 18u] : 0.0f;
			}
		}
	}
	for (uint32_t s = 0u; s < 256u; s++) ws->vit_pm[0][s] = -1e18f;
	ws->vit_pm[0][0] = 0.0f;
	for (uint32_t i = 0u; i < 270u; i++) {
		viterbi_k9_step(coded[0][i], coded[1][i], ws->vit_pm[i & 1u],
				ws->vit_pm[(i + 1u) & 1u], ws->vit_tb[i]);
	}
	uint8_t b[270];
	uint32_t st = 0u;
	for (int i = 269; i >= 0; i--) {
		b[i] = (uint8_t)(st & 1u);
		const uint8_t prev_msb = (uint8_t)((ws->vit_tb[i][st >> 3] >> (st & 7u)) & 1u);
		st = (st >> 1) | ((uint32_t)prev_msb << 7);
	}
	uint16_t rx_crc = 0u;
	for (uint32_t k = 0u; k < 16u; k++) rx_crc |= (uint16_t)((uint16_t)b[NOUMTS_BCH_BITS + k] << k);
	if (noumts_crc16(b, NOUMTS_BCH_BITS) != rx_crc) return 0;
	if (out_bits) memcpy(out_bits, b, NOUMTS_BCH_BITS);
	if (sfn_out) {
		uint16_t sfnp = 0u;
		for (uint32_t k = 0u; k < 11u; k++) sfnp = (uint16_t)((sfnp << 1) | (b[k] & 1u));
		*sfn_out = (uint16_t)(sfnp << 1);
	}
	return 1;
}

int noumts_decode_bch_tti(noumts_ws_t *ws,
			  const float slot_llrs[NOUMTS_SLOTS_TTI][18],
			  const uint8_t slot_valid[NOUMTS_SLOTS_TTI],
			  uint16_t *sfn_out, uint8_t *payload_type_out)
{
	uint8_t bits[NOUMTS_BCH_BITS];
	if (!noumts_bch_decode(ws, slot_llrs, slot_valid, bits, sfn_out)) return 0;
	if (payload_type_out) {
		uint8_t pt = 0u;
		for (uint32_t k = 0u; k < 4u; k++) pt = (uint8_t)((pt << 1) | bits[11u + k]);
		if (pt > 10u) return 0;
		*payload_type_out = pt;
	} else {
		uint8_t pt = 0u;
		for (uint32_t k = 0u; k < 4u; k++) pt = (uint8_t)((pt << 1) | bits[11u + k]);
		if (pt > 10u) return 0;
	}
	return 1;
}

static void apply_rrc_filter(noumts_ws_t *ws, int n_out)
{
	const int half = (int)(NOUMTS_RRC_TAPS / 2u);
	for (int i = 0; i < n_out; i++) {
		float sr = 0.0f, si = 0.0f;
		for (int k = 0; k < (int)NOUMTS_RRC_TAPS; k++) {
			const int j = i + k - half;
			if (j >= 0 && j < n_out) {
				sr += ws->rrc[k] * ws->tmp[j][0];
				si += ws->rrc[k] * ws->tmp[j][1];
			}
		}
		ws->iq768[i][0] = sr;
		ws->iq768[i][1] = si;
	}
}

static int resample_16m_to_768(noumts_ws_t *ws, const uint32_t *words,
			       int n_words, float f_off_hz, float *dbfs_out)
{
	if (n_words < 128) return 0;
	float mi = 0.0f, mq = 0.0f;
	for (int k = 0; k < n_words; k++) {
		const uint32_t w = words[k];
		mi += (float)((int32_t)(w << 12) >> 22);
		mq += (float)((int32_t)(w << 22) >> 22);
	}
	mi /= (float)n_words;
	mq /= (float)n_words;
	const int out_max = (int)(((int64_t)(n_words - 2) * 12LL) / 25LL);
	const int n_out = (out_max < (int)NOUMTS_MAX_IQ768) ? out_max : (int)NOUMTS_MAX_IQ768;
	const float wstep = -2.0f * (float)M_PI * f_off_hz / NOUMTS_FS_16M;
	const float dc = cosf(wstep), ds = sinf(wstep);
	float pwr = 0.0f, pr = 1.0f, pi = 0.0f;
	int cur = 0;
	for (int i = 0; i < n_out; i++) {
		const float pos = (float)i * (25.0f / 12.0f);
		const int idx = (int)pos;
		const float frac = pos - (float)idx;
		while (cur < idx) {
			const float tr = pr * dc - pi * ds;
			pi = pr * ds + pi * dc;
			pr = tr;
			cur++;
		}
		const uint32_t w0 = words[idx], w1 = words[idx + 1];
		const float i0 = (float)((int32_t)(w0 << 12) >> 22) - mi;
		const float q0 = (float)((int32_t)(w0 << 22) >> 22) - mq;
		const float i1 = (float)((int32_t)(w1 << 12) >> 22) - mi;
		const float q1 = (float)((int32_t)(w1 << 22) >> 22) - mq;
		const float pr1 = pr * dc - pi * ds, pi1 = pr * ds + pi * dc;
		const float y0r = i0 * pr - q0 * pi, y0i = i0 * pi + q0 * pr;
		const float y1r = i1 * pr1 - q1 * pi1, y1i = i1 * pi1 + q1 * pr1;
		const float yr = y0r + (y1r - y0r) * frac;
		const float yi = y0i + (y1i - y0i) * frac;
		ws->tmp[i][0] = yr;
		ws->tmp[i][1] = yi;
		pwr += yr * yr + yi * yi;
		if ((i & 511) == 511) {
			const float invn = 1.0f / sqrtf(pr * pr + pi * pi + 1e-12f);
			pr *= invn; pi *= invn;
		}
	}
	if (dbfs_out) {
		const float avg = pwr / (float)((n_out > 0) ? n_out : 1);
		*dbfs_out = 10.0f * log10f(avg / (512.0f * 512.0f) + 1e-12f);
	}
	apply_rrc_filter(ws, n_out);
	return n_out;
}

static void compute_inner_a16(noumts_ws_t *ws, int n_samp)
{
	const int lim = n_samp - 32;
	for (int i = 0; i < n_samp; i++) {
		if (i > lim) {
			ws->u_buf[i][0] = 0.0f;
			ws->u_buf[i][1] = 0.0f;
			continue;
		}
		float sr = 0.0f, si = 0.0f;
		for (int r = 0; r < 16; r++) {
			const float s = (float)k_a16[r];
			sr += s * ws->iq768[i + 2 * r][0];
			si += s * ws->iq768[i + 2 * r][1];
		}
		ws->u_buf[i][0] = sr;
		ws->u_buf[i][1] = si;
	}
}

static void psch_search_cfo(noumts_ws_t *ws, int n_samp, float cfo_hint_hz,
			    int *best_pos, int *best_ci, float *best_snr_db)
{
	const int n_slots = n_samp / (int)NOUMTS_SAMPS_SLOT;
	const int avail = (n_slots > 0) ? n_slots : 1;
	float gbest = -1.0f;
	int bpos = 0, bci = 2;
	float bmed = 1e-6f;
	for (int ci = 0; ci < 5; ci++) {
		const float f = cfo_hint_hz + k_cfo_grid[ci];
		const float step = -2.0f * (float)M_PI * f * (16.0f / NOUMTS_CHIP_RATE);
		float wr[16], wi[16];
		for (int m = 0; m < 16; m++) {
			const float gm = (float)k_g_psc[m];
			wr[m] = gm * cosf(step * (float)m);
			wi[m] = gm * sinf(step * (float)m);
		}
		memset(ws->psch_acc, 0, sizeof(ws->psch_acc));
		for (int p = 0; p < (int)NOUMTS_SAMPS_SLOT; p++) {
			float acc = 0.0f;
			int cnt = 0;
			for (int sl = 0; sl < avail; sl++) {
				const int base = sl * (int)NOUMTS_SAMPS_SLOT + p;
				if (base + 512 > n_samp) break;
				float rr = 0.0f, ri = 0.0f;
				for (int m = 0; m < 16; m++) {
					const float ur = ws->u_buf[base + 32 * m][0];
					const float ui = ws->u_buf[base + 32 * m][1];
					rr += ur * wr[m] - ui * wi[m];
					ri += ur * wi[m] + ui * wr[m];
				}
				acc += rr * rr + ri * ri;
				cnt++;
			}
			ws->psch_acc[p] = (cnt > 0) ? (acc / (float)cnt) : 0.0f;
		}
		float pmax = 0.0f, psum = 0.0f;
		int pm_idx = 0;
		for (int p = 0; p < (int)NOUMTS_SAMPS_SLOT; p++) {
			const float v = ws->psch_acc[p];
			psum += v;
			if (v > pmax) { pmax = v; pm_idx = p; }
		}
		const float pavg = (psum - pmax) / (float)(NOUMTS_SAMPS_SLOT - 1u);
		const float snr = pmax / (pavg + 1e-9f);
		if (snr > gbest) {
			gbest = snr; bpos = pm_idx; bci = ci; bmed = pavg;
		}
	}
	(void)bmed;
	*best_pos = bpos;
	*best_ci = bci;
	*best_snr_db = 10.0f * log10f((gbest > 1e-6f) ? gbest : 1e-6f);
}

static void ssch_slot_metrics(const noumts_ws_t *ws, int base, float cfo_hz,
			      float m_out[16], float *psch_mag)
{
	const float step = -2.0f * (float)M_PI * cfo_hz * (16.0f / NOUMTS_CHIP_RATE);
	float br[16], bi[16], pr = 0.0f, pi = 0.0f;
	for (int m = 0; m < 16; m++) {
		const float ang = step * (float)m;
		const float cs = cosf(ang), sn = sinf(ang);
		const float ur = ws->u_buf[base + 32 * m][0];
		const float ui = ws->u_buf[base + 32 * m][1];
		const float gm = (float)k_g_psc[m];
		pr += gm * (ur * cs - ui * sn);
		pi += gm * (ur * sn + ui * cs);
		float sr = 0.0f, si = 0.0f;
		for (int r = 0; r < 16; r++) {
			const float s = (float)k_b16[r];
			sr += s * ws->iq768[base + 32 * m + 2 * r][0];
			si += s * ws->iq768[base + 32 * m + 2 * r][1];
		}
		const float zm = (float)k_z_out[m];
		br[m] = zm * (sr * cs - si * sn);
		bi[m] = zm * (sr * sn + si * cs);
	}
	float fr[16], fi[16];
	noumts_ssc_fwht(br, bi, fr, fi);
	const float pm = sqrtf(pr * pr + pi * pi) + 1e-9f;
	const float hr = pr / pm, hi = pi / pm;
	for (int k = 0; k < 16; k++) m_out[k] = fr[k] * hr + fi[k] * hi;
	*psch_mag = pm;
}

typedef struct {
	uint8_t grp, slot0;
	float score;
} ssch_hyp_t;

static void ssch_rank_hyps(const noumts_ws_t *ws, int n_samp, int ppos,
			   float cfo_hz, ssch_hyp_t top[4])
{
	float mslot[4][16];
	int ns = 0;
	for (int sl = 0; sl < 4; sl++) {
		const int base = sl * (int)NOUMTS_SAMPS_SLOT + ppos;
		if (base + 512 > n_samp) break;
		float pm = 0.0f;
		ssch_slot_metrics(ws, base, cfo_hz, mslot[ns], &pm);
		ns++;
	}
	for (int i = 0; i < 4; i++) { top[i].grp = 0u; top[i].slot0 = 0u; top[i].score = -1e18f; }
	if (ns < 3) return;
	for (uint8_t g = 0u; g < 64u; g++) {
		for (uint8_t s0 = 0u; s0 < 15u; s0++) {
			float sc = 0.0f;
			for (int sl = 0; sl < ns; sl++) {
				const uint8_t idx = k_ssc_tbl[g][(s0 + sl) % 15u];
				sc += mslot[sl][idx];
			}
			for (int t = 0; t < 4; t++) {
				if (sc > top[t].score) {
					for (int u = 3; u > t; u--) top[u] = top[u - 1];
					top[t].grp = g; top[t].slot0 = s0; top[t].score = sc;
					break;
				}
			}
		}
	}
}

static int cpich_despread_slots(const noumts_ws_t *ws, int n_samp, int ppos,
				uint8_t slot0, uint16_t psc, float cfo_hz,
				float dr[4][10], float di[4][10], uint32_t fslots[4],
				float *chip_e_out)
{
	const float wstep = -2.0f * (float)M_PI * cfo_hz / NOUMTS_CHIP_RATE;
	const float dc = cosf(wstep), ds = sinf(wstep);
	float pr = 1.0f, pi = 0.0f, tot_e = 0.0f;
	int n_sl = 0;
	for (int sl = 0; sl < 4; sl++) {
		const int base = sl * (int)NOUMTS_SAMPS_SLOT + ppos;
		if (base < 0 || base + (int)NOUMTS_SAMPS_SLOT > n_samp) continue;
		const uint32_t fs = (uint32_t)((slot0 + sl) % 15u);
		fslots[n_sl] = fs;
		noumts_gold_t gd;
		noumts_gold_init(ws, psc, fs * NOUMTS_CHIPS_SLOT, &gd);
		for (int sy = 0; sy < 10; sy++) {
			float ar = 0.0f, ai = 0.0f;
			for (int c = 0; c < 256; c++) {
				const int idx = base + 2 * (sy * 256 + c);
				const float xr = ws->iq768[idx][0], xi = ws->iq768[idx][1];
				const float yr = xr * pr - xi * pi, yi = xr * pi + xi * pr;
				tot_e += yr * yr + yi * yi;
				float ci, cq;
				noumts_gold_chip(&gd, &ci, &cq);
				ar += yr * ci + yi * cq;
				ai += yi * ci - yr * cq;
				const float tr = pr * dc - pi * ds;
				pi = pr * ds + pi * dc;
				pr = tr;
			}
			const float nrm = 1.0f / sqrtf(pr * pr + pi * pi + 1e-12f);
			pr *= nrm; pi *= nrm;
			dr[n_sl][sy] = 0.5f * (ar + ai);
			di[n_sl][sy] = 0.5f * (ai - ar);
		}
		n_sl++;
	}
	*chip_e_out = (n_sl > 0) ? (tot_e / (float)(n_sl * 2560)) : 1e-6f;
	return n_sl;
}

static void cpich_eval_psc(const noumts_ws_t *ws, int n_samp, int ppos,
			   uint8_t slot0, uint16_t psc, float cfo_hz,
			   float *snr_db, float *coh_snr_db, float *ecio_db,
			   float *sttd_ratio, float *cfo_fine)
{
	float dr[4][10], di[4][10], avg_chip_e = 1e-6f;
	uint32_t fslots[4] = { 0u, 0u, 0u, 0u };
	const int n_sl = cpich_despread_slots(ws, n_samp, ppos, slot0, psc, cfo_hz,
					      dr, di, fslots, &avg_chip_e);
	if (n_sl <= 0) {
		*snr_db = -99.0f; *coh_snr_db = -99.0f; *ecio_db = -99.0f;
		*sttd_ratio = 0.0f; *cfo_fine = cfo_hz;
		return;
	}
	float ph_re = 0.0f, ph_im = 0.0f, sig_e = 0.0f;
	for (int s = 0; s < n_sl; s++) {
		for (int sy = 0; sy < 10; sy++) {
			sig_e += dr[s][sy] * dr[s][sy] + di[s][sy] * di[s][sy];
			if (sy > 0 && ant2_sign(fslots[s], sy) == ant2_sign(fslots[s], sy - 1)) {
				ph_re += dr[s][sy] * dr[s][sy - 1] + di[s][sy] * di[s][sy - 1];
				ph_im += di[s][sy] * dr[s][sy - 1] - dr[s][sy] * di[s][sy - 1];
			}
		}
	}
	const float df = atan2f(ph_im, ph_re + 1e-9f) * (NOUMTS_CHIP_RATE / (2.0f * (float)M_PI * 256.0f));
	const float wsym = -2.0f * (float)M_PI * df * (256.0f / NOUMTS_CHIP_RATE);
	float h1p = 0.0f, h2p = 0.0f;
	for (int s = 0; s < n_sl; s++) {
		float spr = 0.0f, spi = 0.0f, smr = 0.0f, smi = 0.0f;
		int np = 0, nm = 0;
		for (int sy = 0; sy < 10; sy++) {
			const float ang = wsym * (float)(s * 10 + sy);
			const float cs = cosf(ang), sn = sinf(ang);
			const float yr = dr[s][sy] * cs - di[s][sy] * sn;
			const float yi = dr[s][sy] * sn + di[s][sy] * cs;
			if (ant2_sign(fslots[s], sy) > 0.0f) { spr += yr; spi += yi; np++; }
			else { smr += yr; smi += yi; nm++; }
		}
		if (np > 0 && nm > 0) {
			spr /= (float)np; spi /= (float)np;
			smr /= (float)nm; smi /= (float)nm;
			const float h1r = 0.5f * (spr + smr), h1i = 0.5f * (spi + smi);
			const float h2r = 0.5f * (spr - smr), h2i = 0.5f * (spi - smi);
			h1p += h1r * h1r + h1i * h1i;
			h2p += h2r * h2r + h2i * h2i;
		}
	}
	const float avg_sym_p = sig_e / (float)(n_sl * 10);
	const float nc_snr = avg_sym_p / (256.0f * avg_chip_e + 1e-6f);
	const float coh_snr = ((h1p / (float)n_sl) * 10.0f) / (256.0f * avg_chip_e + 1e-6f);
	const float ecio = avg_sym_p / (256.0f * 256.0f * avg_chip_e + 1e-6f);
	*snr_db = 10.0f * log10f((nc_snr > 1e-6f) ? nc_snr : 1e-6f);
	*coh_snr_db = 10.0f * log10f((coh_snr > 1e-6f) ? coh_snr : 1e-6f);
	*ecio_db = 10.0f * log10f((ecio > 1e-6f) ? ecio : 1e-6f);
	*sttd_ratio = h2p / (h1p + 1e-9f);
	*cfo_fine = cfo_hz + df;
}

static void cpich_cir_delay(const noumts_ws_t *ws, int n_samp, int ppos,
			    uint8_t slot0, uint16_t psc, float cfo_hz,
			    float cir_db[NOUMTS_CIR_TAPS], float *tau_rms_ns)
{
	const float wstep = -2.0f * (float)M_PI * cfo_hz / NOUMTS_CHIP_RATE;
	float pwr[NOUMTS_CIR_TAPS];
	float pmax = 1e-9f;
	for (uint32_t tap = 0u; tap < NOUMTS_CIR_TAPS; tap++) {
		const int base = ppos + (int)tap;
		if (base + 5120 > n_samp) { pwr[tap] = 1e-9f; continue; }
		noumts_gold_t gd;
		noumts_gold_init(ws, psc, (uint32_t)slot0 * NOUMTS_CHIPS_SLOT, &gd);
		float ar = 0.0f, ai = 0.0f;
		float pr = 1.0f, pi = 0.0f;
		const float dc = cosf(wstep), ds = sinf(wstep);
		for (int c = 0; c < 1024; c++) {
			const int idx = base + 2 * c;
			const float xr = ws->iq768[idx][0], xi = ws->iq768[idx][1];
			const float yr = xr * pr - xi * pi, yi = xr * pi + xi * pr;
			float ci, cq;
			noumts_gold_chip(&gd, &ci, &cq);
			ar += yr * ci + yi * cq;
			ai += yi * ci - yr * cq;
			const float tr = pr * dc - pi * ds;
			pi = pr * ds + pi * dc;
			pr = tr;
		}
		pwr[tap] = ar * ar + ai * ai + 1e-9f;
		if (pwr[tap] > pmax) pmax = pwr[tap];
	}
	float wsum = 0.0f, t1 = 0.0f, t2 = 0.0f;
	for (uint32_t tap = 0u; tap < NOUMTS_CIR_TAPS; tap++) {
		const float rel = pwr[tap] / pmax;
		cir_db[tap] = (rel > 1e-4f) ? (10.0f * log10f(rel)) : -40.0f;
		if (rel >= 0.05f) {
			const float ns = (float)tap * 130.2083f;
			wsum += rel; t1 += rel * ns; t2 += rel * ns * ns;
		}
	}
	const float mu = (wsum > 0.0f) ? (t1 / wsum) : 0.0f;
	const float var = (wsum > 0.0f) ? (t2 / wsum - mu * mu) : 0.0f;
	*tau_rms_ns = (var > 0.0f) ? sqrtf(var) : 0.0f;
}

static void extract_slots_iq768(const noumts_ws_t *ws, int n_samp, int ppos,
				uint8_t slot0, uint16_t psc, float cfo_hz,
				uint8_t tti_half,
				float slot_llrs[NOUMTS_SLOTS_TTI][18],
				uint8_t slot_valid[NOUMTS_SLOTS_TTI])
{
	const float wstep = -2.0f * (float)M_PI * cfo_hz / NOUMTS_CHIP_RATE;
	const float dc = cosf(wstep), ds = sinf(wstep);
	const uint32_t tti_base = (uint32_t)(tti_half & 1u) * 15u;
	for (int sl = 0; sl < 4; sl++) {
		const int base = sl * (int)NOUMTS_SAMPS_SLOT + ppos;
		if (base + (int)NOUMTS_SAMPS_SLOT > n_samp) break;
		const uint32_t fs = (uint32_t)((slot0 + sl) % 15u);
		noumts_gold_t gd;
		noumts_gold_init(ws, psc, fs * NOUMTS_CHIPS_SLOT, &gd);
		float pr = 1.0f, pi = 0.0f;
		float hr = 0.0f, hi = 0.0f;
		float sym_r[9], sym_i[9];
		for (int sy = 0; sy < 10; sy++) {
			float ar0 = 0.0f, ai0 = 0.0f, ar1 = 0.0f, ai1 = 0.0f;
			for (int c = 0; c < 256; c++) {
				const int idx = base + 2 * (sy * 256 + c);
				const float xr = ws->iq768[idx][0], xi = ws->iq768[idx][1];
				const float yr = xr * pr - xi * pi, yi = xr * pi + xi * pr;
				float ci, cq;
				noumts_gold_chip(&gd, &ci, &cq);
				const float qr = yr * ci + yi * cq, qi = yi * ci - yr * cq;
				ar0 += qr; ai0 += qi;
				const float s1 = (c < 128) ? 1.0f : -1.0f; /* TS 25.213 C_ch,256,1 */
				ar1 += s1 * qr; ai1 += s1 * qi;
				const float tr = pr * dc - pi * ds;
				pi = pr * ds + pi * dc;
				pr = tr;
			}
			const float nrm = 1.0f / sqrtf(pr * pr + pi * pi + 1e-12f);
			pr *= nrm; pi *= nrm;
			hr += 0.5f * (ar0 + ai0); hi += 0.5f * (ai0 - ar0);
			if (sy >= 1) { sym_r[sy - 1] = ar1; sym_i[sy - 1] = ai1; }
		}
		const float hp = hr * hr + hi * hi + 1e-9f;
		const uint32_t dst = tti_base + fs;
		for (int sy = 0; sy < 9; sy++) {
			slot_llrs[dst][2 * sy] = (sym_r[sy] * hr + sym_i[sy] * hi) / hp;
			slot_llrs[dst][2 * sy + 1] = (sym_i[sy] * hr - sym_r[sy] * hi) / hp;
		}
		slot_valid[dst] = 1u;
	}
}

int noumts_scan_iq768(noumts_ws_t *ws, int n_samp, uint32_t rf_khz,
		      uint16_t uarfcn, float lo_off_hz, float cfo_hint_hz,
		      noumts_scan_out_t *out)
{
	(void)lo_off_hz;
	if (!ws || !out || n_samp < (int)(3u * NOUMTS_SAMPS_SLOT + 512u)) return -1;
	compute_inner_a16(ws, n_samp);
	int ppos = 0, ci = 2;
	float psnr = 0.0f;
	psch_search_cfo(ws, n_samp, cfo_hint_hz, &ppos, &ci, &psnr);
	out->rf_khz = rf_khz;
	out->psch_peak_db = psnr;
	if (psnr < 9.0f) return 0;
	out->psch_hits = 1u;
	const float cfo0 = cfo_hint_hz + k_cfo_grid[ci];
	ssch_hyp_t top[4];
	ssch_rank_hyps(ws, n_samp, ppos, cfo0, top);
	float best_snr = -100.0f, best_coh = -100.0f, best_ecio = -100.0f;
	float best_sttd = 0.0f, best_cfo = cfo0;
	uint16_t best_psc = 0u;
	uint8_t best_grp = 0u, best_s0 = 0u;
	for (int t = 0; t < 4; t++) {
		for (uint16_t k = 0u; k < 8u; k++) {
			const uint16_t psc = (uint16_t)(top[t].grp * 8u + k);
			float snr, coh, ecio, sr, cf;
			cpich_eval_psc(ws, n_samp, ppos, top[t].slot0, psc, cfo0,
				       &snr, &coh, &ecio, &sr, &cf);
			if (snr > best_snr) {
				best_snr = snr; best_coh = coh; best_ecio = ecio;
				best_sttd = sr; best_cfo = cf;
				best_psc = psc; best_grp = top[t].grp; best_s0 = top[t].slot0;
			}
		}
	}
	if (best_snr < 8.5f || best_coh < 12.0f) return 0;
	out->ssch_hits = 1u;
	noumts_cell_t *c = &out->cells[0];
	memset(c, 0, sizeof(*c));
	c->rf_khz = rf_khz;
	c->uarfcn = uarfcn ? uarfcn : noumts_freq_to_uarfcn(rf_khz);
	c->psc = best_psc;
	c->code_group = best_grp;
	c->slot_idx = best_s0;
	c->slot_chip = (uint16_t)(ppos / 2);
	c->sttd = (best_sttd > 0.20f) ? 1u : 0u;
	c->psch_snr_db = psnr;
	c->ssch_score = top[0].score;
	c->cpich_snr_db = best_snr;
	c->ec_io_db = best_ecio;
	c->cfo_hz = best_cfo;
	c->cfo_ppm = (rf_khz > 0u) ? (best_cfo / ((float)rf_khz * 1e-3f)) : 0.0f;
	cpich_cir_delay(ws, n_samp, ppos, best_s0, best_psc, best_cfo, c->cir_db, &c->tau_rms_ns);
	out->n_cells = 1u;
	return 1;
}

int noumts_scan_16m(noumts_ws_t *ws, const uint32_t *words, int n_words,
		    uint32_t rf_khz, uint16_t uarfcn, float f_off_hz,
		    float cfo_hint_hz, noumts_scan_out_t *out)
{
	if (!ws || !words || !out) return -1;
	memset(out, 0, sizeof(*out));
	float dbfs = -96.0f;
	const int n_samp = resample_16m_to_768(ws, words, n_words, f_off_hz, &dbfs);
	out->rf_khz = rf_khz;
	out->ch_dbfs = dbfs;
	if (n_samp < (int)(3u * NOUMTS_SAMPS_SLOT + 512u)) return -1;
	return noumts_scan_iq768(ws, n_samp, rf_khz, uarfcn, 0.0f, cfo_hint_hz, out);
}

static int resample_8m_i8_to_768(noumts_ws_t *ws, const int8_t *iq8,
				  int n_samps, float f_off_hz, float *dbfs_out)
{
	if (n_samps < 128) return 0;
	float mi = 0.0f, mq = 0.0f;
	for (int k = 0; k < n_samps; k++) {
		mi += (float)iq8[2 * k];
		mq += (float)iq8[2 * k + 1];
	}
	mi /= (float)n_samps; mq /= (float)n_samps;
	const int out_max = (int)(((int64_t)(n_samps - 2) * 24LL) / 25LL);
	const int n_out = (out_max < (int)NOUMTS_MAX_IQ768) ? out_max : (int)NOUMTS_MAX_IQ768;
	const float wstep = -2.0f * (float)M_PI * f_off_hz / 8000000.0f;
	const float dc = cosf(wstep), ds = sinf(wstep);
	float pwr = 0.0f, pr = 1.0f, pi = 0.0f;
	int cur = 0;
	for (int i = 0; i < n_out; i++) {
		const float pos = (float)i * (25.0f / 24.0f);
		const int idx = (int)pos;
		const float frac = pos - (float)idx;
		while (cur < idx) {
			const float tr = pr * dc - pi * ds;
			pi = pr * ds + pi * dc; pr = tr; cur++;
		}
		const float i0 = (float)iq8[2 * idx] - mi, q0 = (float)iq8[2 * idx + 1] - mq;
		const float i1 = (float)iq8[2 * (idx + 1)] - mi, q1 = (float)iq8[2 * (idx + 1) + 1] - mq;
		const float pr1 = pr * dc - pi * ds, pi1 = pr * ds + pi * dc;
		const float y0r = i0 * pr - q0 * pi, y0i = i0 * pi + q0 * pr;
		const float y1r = i1 * pr1 - q1 * pi1, y1i = i1 * pi1 + q1 * pr1;
		const float yr = y0r + (y1r - y0r) * frac, yi = y0i + (y1i - y0i) * frac;
		ws->tmp[i][0] = yr; ws->tmp[i][1] = yi;
		pwr += yr * yr + yi * yi;
		if ((i & 511) == 511) {
			const float invn = 1.0f / sqrtf(pr * pr + pi * pi + 1e-12f);
			pr *= invn; pi *= invn;
		}
	}
	if (dbfs_out) {
		const float avg = pwr / (float)((n_out > 0) ? n_out : 1);
		*dbfs_out = 10.0f * log10f(avg / (128.0f * 128.0f) + 1e-12f);
	}
	apply_rrc_filter(ws, n_out);
	return n_out;
}

int noumts_scan_8m_i8(noumts_ws_t *ws, const int8_t *iq8, int n_samps,
		      uint32_t rf_khz, uint16_t uarfcn, float f_off_hz,
		      float cfo_hint_hz, noumts_scan_out_t *out)
{
	if (!ws || !iq8 || !out) return -1;
	memset(out, 0, sizeof(*out));
	float dbfs = -96.0f;
	const int n_samp = resample_8m_i8_to_768(ws, iq8, n_samps, f_off_hz, &dbfs);
	out->rf_khz = rf_khz;
	out->ch_dbfs = dbfs;
	if (n_samp < (int)(3u * NOUMTS_SAMPS_SLOT + 512u)) return -1;
	return noumts_scan_iq768(ws, n_samp, rf_khz, uarfcn, 0.0f, cfo_hint_hz, out);
}

int noumts_track_slot_8m_i8(noumts_ws_t *ws, const int8_t *iq8, int n_samps,
			    float f_off_hz, float cfo_hz, uint16_t psc,
			    uint8_t pred_slot, int pred_ppos,
			    int *best_ppos_out, float *cfo_out, float *snr_out)
{
	if (!ws || !iq8 || !best_ppos_out) return -1;
	const int n_samp = resample_8m_i8_to_768(ws, iq8, n_samps, f_off_hz, NULL);
	if (n_samp < (int)NOUMTS_SAMPS_SLOT) return -1;
	int norm_p = pred_ppos % (int)NOUMTS_SAMPS_SLOT;
	int sl_shift = pred_ppos / (int)NOUMTS_SAMPS_SLOT;
	if (norm_p < 0) { norm_p += (int)NOUMTS_SAMPS_SLOT; sl_shift--; }
	const int sl_base = (norm_p + 5120 <= n_samp) ? 0 : -1;
	/* base = norm_p + sl_base*5120 = pred_ppos + (sl_base - sl_shift)*5120 */
	const int s_rel = (int)pred_slot + sl_base - sl_shift;
	const uint32_t fs = (uint32_t)(((s_rel % 15) + 15) % 15);
	const float wstep = -2.0f * (float)M_PI * cfo_hz / NOUMTS_CHIP_RATE;
	const float dc = cosf(wstep), ds = sinf(wstep);
	float best_e = -1.0f, best_ce = 1e-6f;
	int best_dp = 0;
	for (int dp = -10; dp <= 10; dp++) {
		const int base = norm_p + sl_base * (int)NOUMTS_SAMPS_SLOT + dp;
		if (base < 0 || base + (int)NOUMTS_SAMPS_SLOT > n_samp) continue;
		noumts_gold_t gd;
		noumts_gold_init(ws, psc, fs * NOUMTS_CHIPS_SLOT, &gd);
		float pr = 1.0f, pi = 0.0f, se = 0.0f, te = 0.0f;
		for (int sy = 0; sy < 10; sy++) {
			float ar = 0.0f, ai = 0.0f;
			for (int c = 0; c < 256; c++) {
				const int idx = base + 2 * (sy * 256 + c);
				const float xr = ws->iq768[idx][0], xi = ws->iq768[idx][1];
				const float yr = xr * pr - xi * pi, yi = xr * pi + xi * pr;
				te += yr * yr + yi * yi;
				float ci, cq;
				noumts_gold_chip(&gd, &ci, &cq);
				ar += yr * ci + yi * cq; ai += yi * ci - yr * cq;
				const float tr = pr * dc - pi * ds;
				pi = pr * ds + pi * dc; pr = tr;
			}
			const float nrm = 1.0f / sqrtf(pr * pr + pi * pi + 1e-12f);
			pr *= nrm; pi *= nrm;
			const float dr = 0.5f * (ar + ai), di = 0.5f * (ai - ar);
			se += dr * dr + di * di;
		}
		if (se > best_e) { best_e = se; best_ce = te / 2560.0f; best_dp = dp; }
	}
	*best_ppos_out = pred_ppos + best_dp;
	if (cfo_out) *cfo_out = cfo_hz;
	if (snr_out) {
		const float nc = (best_e / 10.0f) / (256.0f * best_ce + 1e-6f);
		*snr_out = 10.0f * log10f((nc > 1e-6f) ? nc : 1e-6f);
	}
	return n_samp;
}

typedef struct {
	int32_t frame;
	uint8_t fs;
	uint8_t has[10];
	float cpr[10], cpi[10];
	float dtr[9], dti[9];
	float h1r, h1i, h2r, h2i;
	uint8_t h_ok;
} bslot_t;

static void acc_slot_despread(const noumts_ws_t *ws, int n_samp, int base,
			      uint16_t psc, float cfo_hz, bslot_t *bs)
{
	const float wstep = -2.0f * (float)M_PI * cfo_hz / NOUMTS_CHIP_RATE;
	const float dc = cosf(wstep), ds = sinf(wstep);
	float pr = 1.0f, pi = 0.0f;
	noumts_gold_t gd;
	noumts_gold_init(ws, psc, (uint32_t)bs->fs * NOUMTS_CHIPS_SLOT, &gd);
	for (int sy = 0; sy < 10; sy++) {
		const int s0 = base + 2 * sy * 256;
		const int s1 = s0 + 510;
		if (s0 < 0 || s1 >= n_samp) {
			for (int c = 0; c < 256; c++) {
				float ci, cq;
				noumts_gold_chip(&gd, &ci, &cq);
				const float tr = pr * dc - pi * ds;
				pi = pr * ds + pi * dc; pr = tr;
			}
			const float nrm = 1.0f / sqrtf(pr * pr + pi * pi + 1e-12f);
			pr *= nrm; pi *= nrm;
			continue;
		}
		float ar0 = 0.0f, ai0 = 0.0f, ar1 = 0.0f, ai1 = 0.0f;
		for (int c = 0; c < 256; c++) {
			const int idx = s0 + 2 * c;
			const float xr = ws->iq768[idx][0], xi = ws->iq768[idx][1];
			const float yr = xr * pr - xi * pi, yi = xr * pi + xi * pr;
			float ci, cq;
			noumts_gold_chip(&gd, &ci, &cq);
			const float qr = yr * ci + yi * cq, qi = yi * ci - yr * cq;
			ar0 += qr; ai0 += qi;
			const float s = (c < 128) ? 1.0f : -1.0f;
			ar1 += s * qr; ai1 += s * qi;
			const float tr = pr * dc - pi * ds;
			pi = pr * ds + pi * dc; pr = tr;
		}
		const float nrm = 1.0f / sqrtf(pr * pr + pi * pi + 1e-12f);
		pr *= nrm; pi *= nrm;
		bs->has[sy] = 1u;
		bs->cpr[sy] = 0.5f * (ar0 + ai0);
		bs->cpi[sy] = 0.5f * (ai0 - ar0);
		if (sy >= 1) { bs->dtr[sy - 1] = ar1; bs->dti[sy - 1] = ai1; }
	}
}

static void acc_slot_est_h(bslot_t *bs, int n_bs, uint8_t sttd)
{
	int ref_i = -1;
	for (int i = 0; i < n_bs; i++) {
		float spr = 0.0f, spi = 0.0f, smr = 0.0f, smi = 0.0f;
		int np = 0, nm = 0;
		for (int sy = 0; sy < 10; sy++) {
			if (!bs[i].has[sy]) continue;
			if (ant2_sign(bs[i].fs, sy) > 0.0f) { spr += bs[i].cpr[sy]; spi += bs[i].cpi[sy]; np++; }
			else { smr += bs[i].cpr[sy]; smi += bs[i].cpi[sy]; nm++; }
		}
		if (np > 0 && nm > 0) {
			spr /= (float)np; spi /= (float)np;
			smr /= (float)nm; smi /= (float)nm;
			bs[i].h1r = 0.5f * (spr + smr); bs[i].h1i = 0.5f * (spi + smi);
			bs[i].h2r = sttd ? (0.5f * (spr - smr)) : 0.0f;
			bs[i].h2i = sttd ? (0.5f * (spi - smi)) : 0.0f;
			bs[i].h_ok = 1u;
			if (ref_i < 0) ref_i = i;
		}
	}
	for (int i = 0; i < n_bs; i++) {
		if (bs[i].h_ok) continue;
		if (ref_i >= 0) {
			bs[i].h1r = bs[ref_i].h1r; bs[i].h1i = bs[ref_i].h1i;
			bs[i].h2r = bs[ref_i].h2r; bs[i].h2i = bs[ref_i].h2i;
			bs[i].h_ok = 1u;
		} else {
			float sr = 0.0f, si = 0.0f; int cnt = 0;
			for (int sy = 0; sy < 10; sy++) {
				if (bs[i].has[sy]) { sr += bs[i].cpr[sy]; si += bs[i].cpi[sy]; cnt++; }
			}
			if (cnt > 0) {
				bs[i].h1r = sr / (float)cnt; bs[i].h1i = si / (float)cnt;
				bs[i].h2r = 0.0f; bs[i].h2i = 0.0f; bs[i].h_ok = 1u;
			}
		}
	}
}

static void put_pair_llr(const bslot_t *b, float r0r, float r0i, float r1r, float r1i,
			 uint32_t d0, int k0, uint32_t d1, int k1,
			 float llr[NOUMTS_SLOTS_TTI][18], uint8_t bv[NOUMTS_SLOTS_TTI][18])
{
	const float hp = b->h1r * b->h1r + b->h1i * b->h1i + b->h2r * b->h2r + b->h2i * b->h2i + 1e-9f;
	const float s0r = (b->h1r * r0r + b->h1i * r0i + b->h2r * r1r + b->h2i * r1i) / hp;
	const float s0i = (b->h1r * r0i - b->h1i * r0r + b->h2i * r1r - b->h2r * r1i) / hp;
	const float s1r = (b->h1r * r1r + b->h1i * r1i - b->h2r * r0r - b->h2i * r0i) / hp;
	const float s1i = (b->h1r * r1i - b->h1i * r1r - b->h2i * r0r + b->h2r * r0i) / hp;
	llr[d0][2 * k0] += s0r; llr[d0][2 * k0 + 1] += s0i;
	bv[d0][2 * k0] = 1u; bv[d0][2 * k0 + 1] = 1u;
	llr[d1][2 * k1] += s1r; llr[d1][2 * k1 + 1] += s1i;
	bv[d1][2 * k1] = 1u; bv[d1][2 * k1 + 1] = 1u;
}

static void acc_slot_demap(const bslot_t *bs, int n_bs, int i, uint8_t sttd,
			   float cfo_hz, int32_t tti_frame0,
			   float llr[NOUMTS_SLOTS_TTI][18], uint8_t bv[NOUMTS_SLOTS_TTI][18])
{
	const bslot_t *b = &bs[i];
	if (!b->h_ok || b->frame < tti_frame0 || b->frame > tti_frame0 + 1) return;
	const uint32_t dst = (uint32_t)(b->frame - tti_frame0) * 15u + (uint32_t)b->fs;
	if (!sttd) {
		const float hp = b->h1r * b->h1r + b->h1i * b->h1i + 1e-9f;
		for (int k = 0; k < 9; k++) {
			if (!b->has[k + 1]) continue;
			llr[dst][2 * k] += (b->dtr[k] * b->h1r + b->dti[k] * b->h1i) / hp;
			llr[dst][2 * k + 1] += (b->dti[k] * b->h1r - b->dtr[k] * b->h1i) / hp;
			bv[dst][2 * k] = 1u; bv[dst][2 * k + 1] = 1u;
		}
		return;
	}
	const int k_start = (b->fs & 1u) ? 1 : 0;
	for (int k = k_start; k + 1 < 9; k += 2) {
		if (!b->has[k + 1] || !b->has[k + 2]) continue;
		put_pair_llr(b, b->dtr[k], b->dti[k], b->dtr[k + 1], b->dti[k + 1],
			     dst, k, dst, k + 1, llr, bv);
	}
	if ((b->fs & 1u) == 0u && b->fs < 14u && b->has[9] &&
	    i + 1 < n_bs && bs[i + 1].has[1] &&
	    bs[i + 1].frame == b->frame && bs[i + 1].fs == b->fs + 1u) {
		const float ang = -2.0f * (float)M_PI * cfo_hz * ((float)NOUMTS_CHIPS_SLOT / NOUMTS_CHIP_RATE);
		const float cs = cosf(ang), sn = sinf(ang);
		const float r1r = bs[i + 1].dtr[0] * cs - bs[i + 1].dti[0] * sn;
		const float r1i = bs[i + 1].dtr[0] * sn + bs[i + 1].dti[0] * cs;
		put_pair_llr(b, b->dtr[8], b->dti[8], r1r, r1i,
			     dst, 8, dst + 1u, 0, llr, bv);
	} else if (b->fs == 14u && b->has[9]) {
		const float hsr = b->h1r + b->h2r, hsi = b->h1i + b->h2i;
		const float hp = hsr * hsr + hsi * hsi + 1e-9f;
		llr[dst][16] += (b->dtr[8] * hsr + b->dti[8] * hsi) / hp;
		llr[dst][17] += (b->dti[8] * hsr - b->dtr[8] * hsi) / hp;
		bv[dst][16] = 1u; bv[dst][17] = 1u;
	}
}

int noumts_accum_pccpch_iq768(const noumts_ws_t *ws, int n_samp, int ppos,
			      uint8_t slot0, int32_t frame0, uint16_t psc,
			      float cfo_hz, uint8_t sttd, int32_t tti_frame0,
			      float slot_llrs[NOUMTS_SLOTS_TTI][18],
			      uint8_t bit_valid[NOUMTS_SLOTS_TTI][18])
{
	if (!ws || !slot_llrs || !bit_valid || n_samp < 512) return -1;
	bslot_t bs[8];
	int n_bs = 0;
	for (int rel = -10; rel <= 10 && n_bs < 8; rel++) {
		const int base = ppos + rel * (int)NOUMTS_SAMPS_SLOT;
		if (base + (int)NOUMTS_SAMPS_SLOT <= 0 || base >= n_samp) continue;
		const int32_t abs_sl = (int32_t)slot0 + rel;
		const int32_t df = (abs_sl >= 0) ? (abs_sl / 15) : ((abs_sl - 14) / 15);
		bslot_t *cur = &bs[n_bs];
		memset(cur, 0, sizeof(*cur));
		cur->frame = frame0 + df;
		cur->fs = (uint8_t)(abs_sl - df * 15);
		acc_slot_despread(ws, n_samp, base, psc, cfo_hz, cur);
		n_bs++;
	}
	if (n_bs == 0) return 0;
	acc_slot_est_h(bs, n_bs, sttd);
	for (int i = 0; i < n_bs; i++) {
		acc_slot_demap(bs, n_bs, i, sttd, cfo_hz, tti_frame0, slot_llrs, bit_valid);
	}
	return n_bs;
}

int noumts_extract_pccpch_slots(noumts_ws_t *ws, const uint32_t *words, int n_words,
				float f_off_hz, float cfo_hz, uint16_t psc,
				uint8_t slot0, uint16_t slot_chip, uint8_t sttd,
				uint8_t tti_half,
				float slot_llrs[NOUMTS_SLOTS_TTI][18],
				uint8_t slot_valid[NOUMTS_SLOTS_TTI])
{
	(void)sttd;
	if (!ws || !words || !slot_llrs || !slot_valid) return -1;
	const int n_samp = resample_16m_to_768(ws, words, n_words, f_off_hz, NULL);
	if (n_samp < (int)(NOUMTS_SAMPS_SLOT + 512u)) return -1;
	extract_slots_iq768(ws, n_samp, (int)slot_chip * 2, slot0, psc, cfo_hz,
			    tti_half, slot_llrs, slot_valid);
	return 0;
}

uint16_t noumts_freq_to_uarfcn(uint32_t rf_khz)
{
	if (rf_khz >= 2110000u && rf_khz <= 2170000u) return (uint16_t)(rf_khz / 200u);
	if (rf_khz >= 1930000u && rf_khz <= 1990000u) return (uint16_t)(rf_khz / 200u);
	return 0u;
}
