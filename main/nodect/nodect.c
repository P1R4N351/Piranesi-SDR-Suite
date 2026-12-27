/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoDECT v1.1.0: Bare ESP32-S3 receive-only DECT 6.0 / EU DECT GFSK/TDMA DSP.
 * Exact 10-bit esp_sdr_rx IQ unpack (I=[19:10], Q=[9:0], -512..+511), zero malloc, 0 B .bss.
 * v1.1.0: capture-wide IQ DC mean removal before down-mixing. */
#include "nodect.h"

#include <math.h>
#include <string.h>

#define ND_PI          3.14159265358979323846f
#define ND_TWO_PI      6.28318530717958647692f
#define ND_GAUSS_K     2.6682231283184983f /* pi * sqrt(2/ln2) * BT, BT=0.5 */
#define ND_INV_512     (1.0f / 512.0f)
#define ND_FREQ_SCALE  (NODECT_FS_4M / ND_TWO_PI)
#define ND_SYNC_MIN    0.58f
#define ND_BURST_DB    4.0f
#define ND_BURST_CNT_DB 4.5f
#define ND_DEDUP_SAMPS 120U
#define ND_MAX_CFO_HZ  250000.0f
#define ND_EPS         1e-12f

static inline float unpack_i10(uint32_t w)
{
	return (float)((int16_t)((int32_t)(w << 12) >> 22)) * ND_INV_512;
}

static inline float unpack_q10(uint32_t w)
{
	return (float)((int16_t)((int32_t)(w << 22) >> 22)) * ND_INV_512;
}

static float gauss_bit_pulse(float dt_bits)
{
	return 0.5f * (erff(ND_GAUSS_K * (dt_bits + 0.5f)) -
		       erff(ND_GAUSS_K * (dt_bits - 0.5f)));
}

static void build_sfield_template(float out[NODECT_SFIELD_SAMPS], float frac_phase)
{
	float sum = 0.0f;
	for (uint32_t n = 0U; n < NODECT_SFIELD_SAMPS; n++) {
		const float t_bits = ((float)n + frac_phase) / NODECT_SPB_4M - 0.5f;
		float acc = 0.0f;
		for (uint32_t b = 0U; b < NODECT_SFIELD_BITS; b++) {
			const float dt = t_bits - (float)b;
			if (dt < -2.0f || dt > 2.0f) continue;
			const float sym = ((NODECT_SYNC_RFP >> (31U - b)) & 1U) ? 1.0f : -1.0f;
			acc += sym * gauss_bit_pulse(dt);
		}
		out[n] = acc;
		sum += acc;
	}
	const float mean = sum / (float)NODECT_SFIELD_SAMPS;
	float e = 0.0f;
	for (uint32_t n = 0U; n < NODECT_SFIELD_SAMPS; n++) {
		out[n] -= mean;
		e += out[n] * out[n];
	}
	const float inv = (e > ND_EPS) ? (1.0f / sqrtf(e)) : 0.0f;
	for (uint32_t n = 0U; n < NODECT_SFIELD_SAMPS; n++) out[n] *= inv;
}

static void build_blackman_lp(float *uniq, uint32_t taps, uint32_t uniq_n,
			      float fc_hz, float fs_hz)
{
	const float mid = 0.5f * (float)(taps - 1U);
	const float denom = (float)(taps - 1U);
	float dc = 0.0f;
	for (uint32_t k = 0U; k < uniq_n; k++) {
		const float x = (float)k - mid;
		const float arg = 2.0f * (fc_hz / fs_hz) * x;
		const float sinc = (fabsf(arg) < 1e-6f) ? 1.0f : sinf(ND_PI * arg) / (ND_PI * arg);
		const float w = 0.42f - 0.5f * cosf(ND_TWO_PI * (float)k / denom) +
				0.08f * cosf(2.0f * ND_TWO_PI * (float)k / denom);
		const float h = sinc * w * (2.0f * fc_hz / fs_hz);
		uniq[k] = h;
		dc += (k == uniq_n - 1U && (taps & 1U)) ? h : (2.0f * h);
	}
	const float inv = (fabsf(dc) > ND_EPS) ? (1.0f / dc) : 1.0f;
	for (uint32_t k = 0U; k < uniq_n; k++) uniq[k] *= inv;
}

void nodect_init(nodect_ws_t *ws)
{
	if (!ws) return;
	for (uint32_t p = 0U; p < NODECT_NUM_PHASES; p++) {
		build_sfield_template(ws->s_tmpl[p], 0.25f * (float)p);
	}
	build_blackman_lp(ws->fir16, NODECT_FIR16_TAPS, NODECT_FIR16_UNIQ,
			  680000.0f, NODECT_FS_16M);
	build_blackman_lp(ws->fir40, NODECT_FIR40_TAPS, NODECT_FIR40_UNIQ,
			  680000.0f, NODECT_FS_40M);
	ws->ready = true;
}

uint16_t nodect_rcrc16(const uint8_t a_hdr_tail[6])
{
	uint16_t crc = 0x0000U;
	for (uint32_t i = 0U; i < 6U; i++) {
		crc ^= (uint16_t)((uint16_t)a_hdr_tail[i] << 8);
		for (uint32_t b = 0U; b < 8U; b++) {
			if (crc & 0x8000U) crc = (uint16_t)((crc << 1) ^ 0x0589U);
			else crc = (uint16_t)(crc << 1);
		}
	}
	return (uint16_t)(crc ^ 0x0001U);
}

uint8_t nodect_xcrc4(const uint8_t bfield[40])
{
	uint8_t crc = 0U;
	for (uint32_t i = 0U; i < 39U; i++) {
		uint8_t byte = bfield[i];
		for (uint32_t b = 0U; b < 8U; b++) {
			const uint8_t fb = (uint8_t)(((crc >> 3) ^ (byte >> 7)) & 1U);
			crc = (uint8_t)((crc << 1) & 0x0FU);
			if (fb) crc ^= 0x03U; /* x^4 + x + 1 */
			byte = (uint8_t)(byte << 1);
		}
	}
	for (uint32_t b = 0U; b < 4U; b++) {
		const uint8_t fb = (uint8_t)(((crc >> 3) ^ ((bfield[39] >> (7U - b)))) & 1U);
		crc = (uint8_t)((crc << 1) & 0x0FU);
		if (fb) crc ^= 0x03U;
	}
	return crc;
}

uint16_t nodect_hash_rfpi(const uint8_t rfpi[5])
{
	uint32_t h = 0x811C9DC5U ^ 0x44454354U; /* salted "DECT" */
	for (uint32_t i = 0U; i < 5U; i++) {
		h ^= (uint32_t)rfpi[i];
		h *= 0x01000193U;
	}
	return (uint16_t)((h ^ (h >> 16)) & 0xFFFFU);
}

void nodect_dissect_afield(const uint8_t a[8], nodect_frame_t *fr)
{
	fr->ta = (uint8_t)((a[0] >> 5) & 7U);
	fr->ba = (uint8_t)((a[0] >> 1) & 7U);
	fr->is_dummy = (fr->ba == 7U);
	fr->q_type = 0U;
	fr->ari_class = 0U;
	fr->sn = 0U;
	fr->cn = 0U;
	fr->pscn = 0U;
	fr->rf_carriers = 0U;
	fr->rfpi_hash16 = 0U;
	if (fr->ta == NODECT_TA_NT) {
		fr->ari_class = (uint8_t)((a[1] >> 4) & 7U);
		fr->rfpi_hash16 = nodect_hash_rfpi(&a[1]);
	} else if (fr->ta == NODECT_TA_QT) {
		fr->q_type = (uint8_t)((a[1] >> 4) & 0x0FU);
		if (fr->q_type == 0U) {
			fr->sn = (uint8_t)(((a[1] & 0x07U) << 1) | ((a[2] >> 7) & 1U));
			fr->rf_carriers = (uint16_t)((((uint16_t)(a[2] & 0x7FU)) << 3) |
						     ((uint16_t)(a[3] >> 5) & 0x07U));
			fr->pscn = (uint8_t)(a[4] & 0x3FU);
			fr->cn = (uint8_t)(a[5] & 0x3FU);
		}
	}
}

static void compute_iq_mean(const uint32_t *words, int n_words, float *mi_out, float *mq_out)
{
	double si = 0.0, sq = 0.0;
	for (int i = 0; i < n_words; i++) {
		const uint32_t w = words[i];
		si += (double)unpack_i10(w);
		sq += (double)unpack_q10(w);
	}
	const double inv = (n_words > 0) ? (1.0 / (double)n_words) : 0.0;
	*mi_out = (float)(si * inv);
	*mq_out = (float)(sq * inv);
}

int nodect_mix_decim_4m(const nodect_ws_t *ws, const uint32_t *words, int n_words,
			int dec, float mix_hz, float *out_4m, int max_out)
{
	if (!ws || !ws->ready || !words || !out_4m || n_words <= 0 || max_out <= 0) return 0;
	const bool is40 = (dec == 10);
	if (!is40 && dec != 4) return 0;
	const uint32_t taps = is40 ? NODECT_FIR40_TAPS : NODECT_FIR16_TAPS;
	const uint32_t uniq = is40 ? NODECT_FIR40_UNIQ : NODECT_FIR16_UNIQ;
	const float *h = is40 ? ws->fir40 : ws->fir16;
	const int half = (int)(taps / 2U);
	const float fs_in = is40 ? NODECT_FS_40M : NODECT_FS_16M;
	const float dph = -ND_TWO_PI * mix_hz / fs_in;
	const float dcr = cosf(dph), dci = sinf(dph);
	float mi_dc = 0.0f, mq_dc = 0.0f;
	compute_iq_mean(words, n_words, &mi_dc, &mq_dc);

	int n_out = 0;
	for (int c = half; c + half < n_words && n_out < max_out; c += dec) {
		const int start = c - half;
		const float ph0 = dph * (float)start;
		float cr = cosf(ph0), ci = sinf(ph0);
		float acc_r = 0.0f, acc_i = 0.0f;
		float mr[NODECT_FIR40_TAPS], mi[NODECT_FIR40_TAPS];
		for (uint32_t k = 0U; k < taps; k++) {
			const uint32_t w = words[start + (int)k];
			const float xr = unpack_i10(w) - mi_dc;
			const float xi = unpack_q10(w) - mq_dc;
			mr[k] = xr * cr - xi * ci;
			mi[k] = xr * ci + xi * cr;
			const float ncr = cr * dcr - ci * dci;
			ci = cr * dci + ci * dcr;
			cr = ncr;
		}
		for (uint32_t k = 0U; k < uniq; k++) {
			const uint32_t j = taps - 1U - k;
			if (k == j) {
				acc_r += h[k] * mr[k];
				acc_i += h[k] * mi[k];
			} else {
				acc_r += h[k] * (mr[k] + mr[j]);
				acc_i += h[k] * (mi[k] + mi[j]);
			}
		}
		out_4m[2 * n_out] = acc_r;
		out_4m[2 * n_out + 1] = acc_i;
		n_out++;
	}
	return n_out;
}

static void sort_floats_bounded(float *a, int n)
{
	for (int i = 1; i < n; i++) {
		const float key = a[i];
		int j = i - 1;
		while (j >= 0 && a[j] > key) {
			a[j + 1] = a[j];
			j--;
		}
		a[j + 1] = key;
	}
}

static void compute_power_and_fm(nodect_ws_t *ws, const float *z4, int n_4m,
				 nodect_scan_out_t *out, int *n_blk_out, float *thr_pwr_out)
{
	double p_tot = 0.0;
	const int n_blk = n_4m / (int)NODECT_BLK_SAMPS;
	float peak_blk = ND_EPS;
	for (int b = 0; b < n_blk && b < (int)NODECT_MAX_BLKS; b++) {
		double bp = 0.0;
		const int base = b * (int)NODECT_BLK_SAMPS;
		for (int i = 0; i < (int)NODECT_BLK_SAMPS; i++) {
			const float re = z4[2 * (base + i)];
			const float im = z4[2 * (base + i) + 1];
			bp += (double)(re * re + im * im);
		}
		const float pavg = (float)(bp / (double)NODECT_BLK_SAMPS);
		ws->blk_pwr[b] = pavg;
		ws->sort_buf[b] = pavg;
		if (pavg > peak_blk) peak_blk = pavg;
		p_tot += bp;
	}
	const int nb = (n_blk < (int)NODECT_MAX_BLKS) ? n_blk : (int)NODECT_MAX_BLKS;
	sort_floats_bounded(ws->sort_buf, nb);
	const int idx10 = (nb > 0) ? (nb / 10) : 0;
	const float noise_p = (nb > 0 && ws->sort_buf[idx10] > ND_EPS) ? ws->sort_buf[idx10] : ND_EPS;
	const float avg_p = (float)(p_tot / (double)(n_4m > 0 ? n_4m : 1));
	out->ch_dbfs = 10.0f * log10f((avg_p > ND_EPS) ? avg_p : ND_EPS);
	out->noise_dbfs = 10.0f * log10f(noise_p);
	out->peak_blk_dbfs = 10.0f * log10f(peak_blk);
	const float cnt_thr = noise_p * powf(10.0f, ND_BURST_CNT_DB / 10.0f);
	for (int b = 0; b < nb; b++) {
		if (ws->blk_pwr[b] >= cnt_thr) out->burst_blocks++;
	}
	*n_blk_out = nb;
	*thr_pwr_out = noise_p * powf(10.0f, ND_BURST_DB / 10.0f);

	ws->inst_f[0] = 0.0f;
	ws->f_psum[0] = 0.0f;
	ws->f_psum[1] = 0.0f;
	for (int n = 1; n < n_4m; n++) {
		const float r0 = z4[2 * (n - 1)], i0 = z4[2 * (n - 1) + 1];
		const float r1 = z4[2 * n], i1 = z4[2 * n + 1];
		const float cr = r1 * r0 + i1 * i0;
		const float ci = i1 * r0 - r1 * i0;
		const float f = atan2f(ci, cr) * ND_FREQ_SCALE;
		ws->inst_f[n] = f;
		ws->f_psum[n + 1] = ws->f_psum[n] + f;
	}
}

static float correlate_sfield(const nodect_ws_t *ws, int pos, int phase, float *cfo_out)
{
	const float mean = (ws->f_psum[pos + (int)NODECT_SFIELD_SAMPS] - ws->f_psum[pos]) /
			   (float)NODECT_SFIELD_SAMPS;
	const float *t = ws->s_tmpl[phase];
	float dot = 0.0f, e = 0.0f;
	for (uint32_t k = 0U; k < NODECT_SFIELD_SAMPS; k++) {
		const float d = ws->inst_f[pos + (int)k] - mean;
		dot += d * t[k];
		e += d * d;
	}
	if (cfo_out) *cfo_out = mean;
	return (e > 1e3f) ? (dot / sqrtf(e)) : 0.0f;
}

static float sample_fm_lin(const float *inst_f, int n_4m, float pos)
{
	if (pos < 0.0f) return inst_f[0];
	const int i0 = (int)pos;
	if (i0 + 1 >= n_4m) return inst_f[n_4m - 1];
	const float frac = pos - (float)i0;
	return inst_f[i0] + frac * (inst_f[i0 + 1] - inst_f[i0]);
}

static bool try_slice_afield(const nodect_ws_t *ws, int n_4m, int sync_pos,
			     int best_ph, float cfo_hz,
			     uint8_t a_out[8], float *dev_khz_out)
{
	static const float offs[3] = { 0.0f, -0.25f, 0.25f };
	const float ph_shift = 0.25f * (float)best_ph;
	const int need = sync_pos + (int)ceilf(96.5f * NODECT_SPB_4M) + 2;
	if (need >= n_4m) return false;
	for (int oi = 0; oi < 3; oi++) {
		memset(a_out, 0, 8U);
		float dev_sum = 0.0f;
		const float base = (float)sync_pos + (32.5f) * NODECT_SPB_4M - ph_shift + offs[oi];
		for (uint32_t b = 0U; b < NODECT_AFIELD_BITS; b++) {
			const float c = base + (float)b * NODECT_SPB_4M;
			const float s = (sample_fm_lin(ws->inst_f, n_4m, c - 0.5f) +
					 2.0f * sample_fm_lin(ws->inst_f, n_4m, c) +
					 sample_fm_lin(ws->inst_f, n_4m, c + 0.5f)) * 0.25f;
			const float v = s - cfo_hz;
			dev_sum += fabsf(v);
			if (v > 0.0f) a_out[b >> 3] |= (uint8_t)(1U << (7U - (b & 7U)));
		}
		const uint16_t rx_crc = (uint16_t)(((uint16_t)a_out[6] << 8) | a_out[7]);
		if (nodect_rcrc16(a_out) == rx_crc) {
			if (dev_khz_out) *dev_khz_out = (dev_sum / (float)NODECT_AFIELD_BITS) * 0.001f;
			return true;
		}
	}
	return false;
}

static void record_sync_candidate(nodect_ws_t *ws, int n_4m, int best_pos, int best_ph,
				  float best_rho, float cfo_hz, uint8_t ch,
				  nodect_scan_out_t *out)
{
	if (fabsf(cfo_hz) > ND_MAX_CFO_HZ) return;
	out->sync_hits++;
	const float pol = (best_rho >= 0.0f) ? 1.0f : -1.0f;
	uint8_t a_bytes[8];
	float dev_khz = 0.0f;
	if (!try_slice_afield(ws, n_4m, best_pos, best_ph, cfo_hz, a_bytes, &dev_khz)) return;
	out->crc_ok++;
	if (pol > 0.0f) out->rfp_crc++;
	else out->pp_crc++;
	const uint8_t ta = (uint8_t)((a_bytes[0] >> 5) & 7U);
	out->ta_counts[ta]++;
	if (out->n_frames >= NODECT_MAX_FRAMES) return;

	nodect_frame_t *fr = &out->frames[out->n_frames++];
	memset(fr, 0, sizeof(*fr));
	fr->rcrc_ok = true;
	fr->is_rfp = (pol > 0.0f);
	fr->ch = ch;
	fr->sync_pos_4m = (uint32_t)best_pos;
	fr->sync_rho = best_rho;
	fr->cfo_hz = cfo_hz;
	fr->dev_khz = dev_khz;
	const int b0 = best_pos / (int)NODECT_BLK_SAMPS;
	const float sig_p = (b0 >= 0 && b0 < (int)NODECT_MAX_BLKS) ? ws->blk_pwr[b0] : ND_EPS;
	fr->snr_db = 10.0f * log10f((sig_p > ND_EPS) ? sig_p : ND_EPS) - out->noise_dbfs;
	nodect_dissect_afield(a_bytes, fr);
}

void nodect_scan_4m(nodect_ws_t *ws, const float *z4, int n_4m,
		    uint8_t ch, nodect_scan_out_t *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!ws || !ws->ready || !z4 || n_4m < (int)(NODECT_SFIELD_SAMPS + 230U)) return;
	if (n_4m > (int)NODECT_MAX_4M_SAMPS) n_4m = (int)NODECT_MAX_4M_SAMPS;

	int n_blk = 0;
	float thr_p = 0.0f;
	compute_power_and_fm(ws, z4, n_4m, out, &n_blk, &thr_p);
	if (out->peak_blk_dbfs - out->noise_dbfs < ND_BURST_DB) return;

	const int limit = n_4m - (int)NODECT_SFIELD_SAMPS - 224;
	int last_sync = -(int)ND_DEDUP_SAMPS;
	for (int pos = 1; pos < limit; pos++) {
		const int bi = pos / (int)NODECT_BLK_SAMPS;
		if (bi >= n_blk || ws->blk_pwr[bi] < thr_p) continue;
		if (pos - last_sync < (int)ND_DEDUP_SAMPS) continue;
		const float r0 = correlate_sfield(ws, pos, 0, NULL);
		if (fabsf(r0) < ND_SYNC_MIN) continue;

		int best_pos = pos, best_ph = 0;
		float best_rho = r0, best_cfo = 0.0f;
		const int p_end = (pos + 2 < limit) ? (pos + 2) : limit - 1;
		for (int rp = (pos > 2 ? pos - 2 : 1); rp <= p_end; rp++) {
			for (uint32_t ph = 0U; ph < NODECT_NUM_PHASES; ph++) {
				float cfo = 0.0f;
				const float rho = correlate_sfield(ws, rp, (int)ph, &cfo);
				if (fabsf(rho) > fabsf(best_rho)) {
					best_rho = rho;
					best_pos = rp;
					best_ph = (int)ph;
					best_cfo = cfo;
				}
			}
		}
		record_sync_candidate(ws, n_4m, best_pos, best_ph, best_rho, best_cfo, ch, out);
		last_sync = best_pos;
		pos = best_pos + (int)ND_DEDUP_SAMPS;
	}
}

void nodect_scan_chan_words(nodect_ws_t *ws, const uint32_t *words, int n_words,
			    int dec, float mix_hz, uint8_t ch,
			    nodect_scan_out_t *out)
{
	if (!ws || !out) return;
	const int n_4m = nodect_mix_decim_4m(ws, words, n_words, dec, mix_hz,
					     ws->z4, (int)NODECT_MAX_4M_SAMPS);
	nodect_scan_4m(ws, ws->z4, n_4m, ch, out);
}
