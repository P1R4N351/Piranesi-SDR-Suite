#include "dsn_phy.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DSN_CONV_G1 0x79U
#define DSN_CONV_G2 0x5BU
#define DSN_DC_NOTCH_BINS 4U

const dsn_craft_t DSN_CRAFT_CATALOG[] = {
    { "DSCOVR",       2215U,    0.0f, "S-Band EESS" },
    { "SOHO",         2245U,    0.0f, "S-Band DSN"  },
    { "LRO",          2271U,  200.0f, "S-Band Lunar"},
    { "ACE",          2278U,  350.0f, "S-Band DSN"  },
    { "Wind",         2284U,  500.0f, "S-Band DSN"  },
    { "STEREO-A",     2292U, -150.0f, "S-Band DSN"  },
    { "Voyager-1",    2295U,    0.0f, "S-Band DSN"  },
    { "Mars-Odyssey", 2295U,  440.0f, "S-Band DSN"  },
    { "Voyager-2",    2296U,  480.0f, "S-Band DSN"  },
};
const size_t DSN_CRAFT_COUNT = sizeof(DSN_CRAFT_CATALOG) / sizeof(DSN_CRAFT_CATALOG[0]);

static int8_t clamp_i8(int32_t v) {
    if (v < -127) return -127;
    if (v > 127) return 127;
    return (int8_t)v;
}

static uint8_t parity7(uint8_t v) {
    v &= 0x7FU;
    v ^= (uint8_t)(v >> 4);
    v ^= (uint8_t)(v >> 2);
    v ^= (uint8_t)(v >> 1);
    return (uint8_t)(v & 1U);
}

static void fft_1024(float *re, float *im) {
    const uint32_t n = DSN_FFT_N;
    uint32_t j = 0U;
    for (uint32_t i = 1U; i < n; i++) {
        uint32_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = re[i], ti = im[i];
            re[i] = re[j]; im[i] = im[j];
            re[j] = tr; im[j] = ti;
        }
    }
    for (uint32_t len = 2U; len <= n; len <<= 1) {
        float ang = (float)(-2.0 * M_PI) / (float)len;
        float wr_s = cosf(ang), wi_s = sinf(ang);
        uint32_t half = len >> 1;
        for (uint32_t i = 0U; i < n; i += len) {
            float wr = 1.0f, wi = 0.0f;
            for (uint32_t k = 0U; k < half; k++) {
                uint32_t u = i + k, v = u + half;
                float tr = re[v] * wr - im[v] * wi;
                float ti = re[v] * wi + im[v] * wr;
                re[v] = re[u] - tr; im[v] = im[u] - ti;
                re[u] += tr; im[u] += ti;
                float nwr = wr * wr_s - wi * wi_s;
                wi = wr * wi_s + wi * wr_s;
                wr = nwr;
            }
        }
    }
}

bool dsn_carrier_scan_16m(const int16_t *iq, size_t n_samps, float min_snr_db,
                          dsn_ws_t *ws, dsn_carrier_hit_t *out) {
    if (iq == NULL || ws == NULL || out == NULL || n_samps < DSN_FFT_N) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    memset(ws->u.fft.psd, 0, sizeof(ws->u.fft.psd));

    size_t segs = n_samps / DSN_FFT_N;
    if (segs > 16U) segs = 16U;
    for (size_t s = 0U; s < segs; s++) {
        size_t base = s * DSN_FFT_N;
        float si_sum = 0.0f;
        float sq_sum = 0.0f;
        for (uint32_t k = 0U; k < DSN_FFT_N; k++) {
            si_sum += (float)iq[2U * (base + k)];
            sq_sum += (float)iq[2U * (base + k) + 1U];
        }
        float mi = si_sum / (float)DSN_FFT_N;
        float mq = sq_sum / (float)DSN_FFT_N;
        for (uint32_t k = 0U; k < DSN_FFT_N; k++) {
            float w = 0.5f - 0.5f * cosf((float)(2.0 * M_PI * (double)k / (double)DSN_FFT_N));
            ws->u.fft.re[k] = ((float)iq[2U * (base + k)] - mi) * w;
            ws->u.fft.im[k] = ((float)iq[2U * (base + k) + 1U] - mq) * w;
        }
        fft_1024(ws->u.fft.re, ws->u.fft.im);
        for (uint32_t k = 0U; k < DSN_FFT_N; k++) {
            ws->u.fft.psd[k] += ws->u.fft.re[k] * ws->u.fft.re[k] +
                                ws->u.fft.im[k] * ws->u.fft.im[k];
        }
    }

    float sum = 0.0f;
    float peak = 0.0f;
    uint32_t peak_k = DSN_DC_NOTCH_BINS;
    uint32_t valid_bins = 0U;
    for (uint32_t k = 0U; k < DSN_FFT_N; k++) {
        float p = ws->u.fft.psd[k] / (float)segs;
        ws->u.fft.psd[k] = p;
        if (k < DSN_DC_NOTCH_BINS || k > (DSN_FFT_N - DSN_DC_NOTCH_BINS)) {
            continue;
        }
        valid_bins++;
        sum += p;
        if (p > peak) {
            peak = p;
            peak_k = k;
        }
    }
    float mean = (valid_bins > 1U) ? ((sum - peak) / (float)(valid_bins - 1U)) : 0.0f;
    if (mean < 1e-6f || peak < 1e-6f) {
        return false;
    }
    float snr_db = 10.0f * log10f(peak / mean);
    float frac = 0.0f;
    if (peak_k != DSN_DC_NOTCH_BINS && peak_k != (DSN_FFT_N - DSN_DC_NOTCH_BINS)) {
        float yL = ws->u.fft.psd[(peak_k + DSN_FFT_N - 1U) & (DSN_FFT_N - 1U)];
        float yR = ws->u.fft.psd[(peak_k + 1U) & (DSN_FFT_N - 1U)];
        float den = yL - 2.0f * peak + yR;
        frac = (fabsf(den) > 1e-6f) ? (0.5f * (yL - yR) / den) : 0.0f;
        if (frac < -0.5f) frac = -0.5f;
        if (frac > 0.5f) frac = 0.5f;
    }
    int32_t signed_k = (peak_k > DSN_FFT_N / 2U)
        ? ((int32_t)peak_k - (int32_t)DSN_FFT_N)
        : (int32_t)peak_k;

    out->offset_hz = ((float)signed_k + frac) * ((float)DSN_FS_IN_HZ / (float)DSN_FFT_N);
    out->snr_db = snr_db;
    out->peak_db = 10.0f * log10f(peak);
    out->noise_db = 10.0f * log10f(mean);
    out->detected = (snr_db >= min_snr_db);
    return out->detected;
}

static void dsn_derandomize(uint8_t *buf, size_t len) {
    uint8_t lfsr = 0xFFU;
    for (size_t i = 0U; i < len; i++) {
        uint8_t val = 0U;
        for (uint8_t b = 0U; b < 8U; b++) {
            val = (uint8_t)((val << 1) | (lfsr & 1U));
            uint8_t fb = (uint8_t)(((lfsr >> 7) ^ (lfsr >> 5) ^ (lfsr >> 3) ^ lfsr) & 1U);
            lfsr = (uint8_t)((lfsr >> 1) | (fb << 7));
        }
        buf[i] ^= val;
    }
}

static void dsn_viterbi(const int8_t *soft_pairs, size_t n_bits, dsn_ws_t *ws) {
    if (n_bits > DSN_VIT_MAX_BITS) n_bits = DSN_VIT_MAX_BITS;
    int32_t pm[64], next_pm[64];
    for (uint8_t s = 0U; s < 64U; s++) pm[s] = (s == 0U) ? 0 : -1000000;

    for (size_t k = 0U; k < n_bits; k++) {
        int32_t s0 = (int32_t)soft_pairs[2U * k];
        int32_t s1 = (int32_t)soft_pairs[2U * k + 1U];
        memset(ws->u.v.tb[k], 0, 8U);
        for (uint8_t ns = 0U; ns < 64U; ns++) {
            uint8_t in_b = (uint8_t)((ns >> 5) & 1U);
            uint8_t p0 = (uint8_t)((ns << 1) & 0x3EU);
            uint8_t p1 = (uint8_t)(p0 | 1U);
            uint8_t r0 = (uint8_t)(p0 | (in_b << 6));
            uint8_t r1 = (uint8_t)(p1 | (in_b << 6));
            uint8_t g1_0 = parity7((uint8_t)(r0 & DSN_CONV_G1));
            uint8_t g2_0 = (uint8_t)(parity7((uint8_t)(r0 & DSN_CONV_G2)) ^ 1U);
            uint8_t g1_1 = parity7((uint8_t)(r1 & DSN_CONV_G1));
            uint8_t g2_1 = (uint8_t)(parity7((uint8_t)(r1 & DSN_CONV_G2)) ^ 1U);
            int32_t c0 = pm[p0] + (g1_0 ? -s0 : s0) + (g2_0 ? -s1 : s1);
            int32_t c1 = pm[p1] + (g1_1 ? -s0 : s0) + (g2_1 ? -s1 : s1);
            if (c0 >= c1) {
                next_pm[ns] = c0;
            } else {
                next_pm[ns] = c1;
                ws->u.v.tb[k][ns >> 3] |= (uint8_t)(1U << (ns & 7U));
            }
        }
        int32_t mx = next_pm[0];
        for (uint8_t s = 1U; s < 64U; s++) if (next_pm[s] > mx) mx = next_pm[s];
        for (uint8_t s = 0U; s < 64U; s++) pm[s] = next_pm[s] - mx;
    }

    uint8_t st = 0U;
    int32_t best = pm[0];
    for (uint8_t s = 1U; s < 64U; s++) {
        if (pm[s] > best) { best = pm[s]; st = s; }
    }
    for (int32_t k = (int32_t)n_bits - 1; k >= 0; k--) {
        ws->u.v.dec[k] = (uint8_t)((st >> 5) & 1U);
        uint8_t lsb = (uint8_t)((ws->u.v.tb[k][st >> 3] >> (st & 7U)) & 1U);
        st = (uint8_t)(((st << 1) & 0x3EU) | lsb);
    }
}

static uint8_t asm_errs(const uint8_t *bits) {
    uint8_t e = 0U;
    for (uint8_t i = 0U; i < 32U; i++) {
        uint8_t exp = (uint8_t)((DSN_ASM_U32 >> (31U - i)) & 1U);
        if (bits[i] != exp) e++;
    }
    return e;
}

static size_t pm_demod_subcarrier(const int16_t *iq, size_t n_samps,
                                  float if_hz, uint32_t sc_hz, uint32_t sym_hz,
                                  size_t sym_phase, float *out_cfo_hz,
                                  float *out_snr_db, dsn_ws_t *ws) {
    /*
     * Stage 1: Residual-carrier 2nd-order PLL locks onto carrier exp(+j*phi_c),
     *          extracts phase-modulated quadrature baseband y_q = Im(z * exp(-j*phi_c)).
     * Stage 2: Multiply y_q by square-wave subcarrier sgn(sin(2*pi*sc_hz*t)) and
     *          integrate-and-dump over each symbol period.
     */
    const size_t sps = (size_t)lrintf((float)DSN_FS_IN_HZ / (float)sym_hz);
    if (sps < 2U || n_samps < sym_phase + sps * 64U) {
        return 0U;
    }
    size_t n_syms = (n_samps - sym_phase) / sps;
    if (n_syms > DSN_MAX_SYMS) n_syms = DSN_MAX_SYMS;

    float phi_c = 0.0f;
    float w_c = (float)(2.0 * M_PI * (double)if_hz / (double)DSN_FS_IN_HZ);
    const float w_base = w_c;
    const float alpha = 0.015f;
    const float beta = 0.00015f;
    const float w_sc = (float)(2.0 * M_PI * (double)sc_hz / (double)DSN_FS_IN_HZ);
    float sig_e = 0.0f, noise_e = 1e-6f;
    float peak = 1.0f;

    /* Run PLL continuously across capture, demuxing subcarrier starting at sym_phase */
    for (size_t n = 0U; n < sym_phase && n < n_samps; n++) {
        float sr = (float)iq[2U * n];
        float si = (float)iq[2U * n + 1U];
        float c = cosf(phi_c), s = sinf(phi_c);
        float yr = sr * c + si * s;
        float yi = si * c - sr * s;
        float mag = sqrtf(yr * yr + yi * yi) + 1e-6f;
        float err = yi / mag;
        phi_c += w_c + alpha * err;
        w_c += beta * err;
        if (phi_c > (float)M_PI) phi_c -= (float)(2.0 * M_PI);
        if (phi_c < -(float)M_PI) phi_c += (float)(2.0 * M_PI);
    }

    for (size_t k = 0U; k < n_syms; k++) {
        float acc = 0.0f;
        float acc_c = 0.0f;
        size_t base = sym_phase + k * sps;
        for (size_t j = 0U; j < sps; j++) {
            size_t n = base + j;
            float sr = (float)iq[2U * n];
            float si = (float)iq[2U * n + 1U];
            float c = cosf(phi_c), s = sinf(phi_c);
            float yr = sr * c + si * s;
            float yi = si * c - sr * s;
            float mag = sqrtf(yr * yr + yi * yi) + 1e-6f;
            /* Residual carrier PLL error (pure tone component averages yi -> 0) */
            float err = yi / mag;
            phi_c += w_c + alpha * err;
            w_c += beta * err;
            if (phi_c > (float)M_PI) phi_c -= (float)(2.0 * M_PI);
            if (phi_c < -(float)M_PI) phi_c += (float)(2.0 * M_PI);

            float sq = (sinf(w_sc * (float)(n - sym_phase)) >= 0.0f) ? 1.0f : -1.0f;
            acc += yi * sq;
            acc_c += yr;
        }
        float sym = acc / (float)sps;
        if (k > n_syms / 4U) {
            sig_e += sym * sym;
            noise_e += (acc_c / (float)sps) * (acc_c / (float)sps) * 0.01f;
        }
        if (fabsf(sym) > peak) peak = fabsf(sym);
        /* Bit 0 -> +L, bit 1 -> -L */
        ws->u.v.soft[k] = clamp_i8((int32_t)lrintf(sym * (64.0f / (peak * 0.5f + 1.0f))));
    }
    if (out_cfo_hz != NULL) {
        *out_cfo_hz = (w_c - w_base) * (float)DSN_FS_IN_HZ / (float)(2.0 * M_PI);
    }
    if (out_snr_db != NULL) {
        *out_snr_db = 10.0f * log10f((sig_e + 1.0f) / (noise_e + 1.0f));
    }
    return n_syms;
}

bool dsn_rx_pm_16m(const int16_t *iq, size_t n_samps, float if_hz,
                   uint32_t subcarrier_hz, uint32_t sym_rate_hz,
                   bool dual_basis, dsn_ws_t *ws, dsn_pm_result_t *out) {
    if (iq == NULL || ws == NULL || out == NULL || subcarrier_hz == 0U || sym_rate_hz == 0U) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    const size_t sps = (size_t)lrintf((float)DSN_FS_IN_HZ / (float)sym_rate_hz);
    const size_t step = (sps >= 4U) ? (sps / 4U) : 1U;
    const size_t frame_bits = (size_t)DSN_RS_N * 8U;

    for (size_t ph = 0U; ph < sps; ph += step) {
        float cfo_hz = 0.0f, snr_db = 0.0f;
        size_t n_syms = pm_demod_subcarrier(iq, n_samps, if_hz, subcarrier_hz,
                                            sym_rate_hz, ph, &cfo_hz, &snr_db, ws);
        if (n_syms < 2U * (32U + frame_bits)) {
            continue;
        }
        /* Try both 180-deg subcarrier polarities and both G1/G2 alignments */
        for (uint8_t inv = 0U; inv < 2U; inv++) {
            if (inv == 1U) {
                for (size_t k = 0U; k < n_syms; k++) ws->u.v.soft[k] = (int8_t)(-ws->u.v.soft[k]);
            }
            for (uint8_t align = 0U; align < 2U; align++) {
                size_t n_pairs = (n_syms - align) / 2U;
                if (n_pairs > DSN_VIT_MAX_BITS) n_pairs = DSN_VIT_MAX_BITS;
                if (n_pairs < (32U + frame_bits)) continue;
                dsn_viterbi(ws->u.v.soft + align, n_pairs, ws);
                for (size_t off = 0U; off + 32U + frame_bits <= n_pairs; off++) {
                    uint8_t e = asm_errs(ws->u.v.dec + off);
                    if (e > 4U) continue;
                    memset(ws->u.v.blk, 0, DSN_RS_N);
                    for (size_t i = 0U; i < frame_bits; i++) {
                        if (ws->u.v.dec[off + 32U + i]) {
                            ws->u.v.blk[i >> 3] |= (uint8_t)(1U << (7U - (i & 7U)));
                        }
                    }
                    dsn_derandomize(ws->u.v.blk, DSN_RS_N);
                    int rse = dsn_rs255_223_decode(ws->u.v.blk, dual_basis);
                    if (rse >= 0) {
                        out->ok = true;
                        out->rs_ok = true;
                        out->rs_errors = rse;
                        out->rs_depth = 1U;
                        out->scid = (uint16_t)((((uint16_t)ws->u.v.blk[0] & 0x3FU) << 4) |
                                               ((ws->u.v.blk[1] >> 4) & 0x0FU));
                        out->vcid = (uint8_t)((ws->u.v.blk[1] >> 1) & 0x07U);
                        out->mcfc = ws->u.v.blk[2];
                        out->vcfc = ws->u.v.blk[3];
                        memcpy(out->frame, ws->u.v.blk, DSN_RS_N);
                        out->cfo_hz = cfo_hz;
                        out->snr_db = snr_db;
                        out->asm_errs = (int32_t)e;
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

#ifndef DSN_RX_ONLY
static uint32_t xorshift32(uint32_t *st) {
    uint32_t x = *st;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *st = x;
    return x;
}

static float rand_normal(uint32_t *st) {
    float u1 = ((float)(xorshift32(st) & 0xFFFFFFU) + 1.0f) / 16777217.0f;
    float u2 = ((float)(xorshift32(st) & 0xFFFFFFU) + 1.0f) / 16777217.0f;
    return sqrtf(-2.0f * logf(u1)) * cosf((float)(2.0 * M_PI) * u2);
}

static int16_t clamp_i16(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) return (int16_t)lo;
    if (v > hi) return (int16_t)hi;
    return (int16_t)v;
}

size_t dsn_synth_cw_16m(float offset_hz, float amp, float noise_sigma,
                        uint32_t rng_seed, int16_t *out_iq, size_t n_samps) {
    uint32_t rng = (rng_seed == 0U) ? 0x12345678U : rng_seed;
    const double dphi = 2.0 * M_PI * (double)offset_hz / (double)DSN_FS_IN_HZ;
    for (size_t n = 0U; n < n_samps; n++) {
        float sr = amp * (float)cos(dphi * (double)n);
        float si = amp * (float)sin(dphi * (double)n);
        if (noise_sigma > 0.0f) {
            sr += noise_sigma * rand_normal(&rng);
            si += noise_sigma * rand_normal(&rng);
        }
        out_iq[2U * n]      = clamp_i16((int32_t)lrintf(sr), -1023, 1023);
        out_iq[2U * n + 1U] = clamp_i16((int32_t)lrintf(si), -1023, 1023);
    }
    return n_samps;
}

size_t dsn_synth_pm_16m(const uint8_t msg223[DSN_RS_K], bool dual_basis,
                        uint32_t subcarrier_hz, uint32_t sym_rate_hz,
                        float mod_index_rad, size_t lead_pad,
                        float if_hz, float cfo_hz, float phase_rad,
                        float amp, float noise_sigma, uint32_t rng_seed,
                        int inject_byte_err_pos, int inject_byte_err_cnt,
                        int16_t *out_iq, size_t max_samps) {
    uint8_t cw[DSN_RS_N];
    memset(cw, 0, sizeof(cw));
    memcpy(cw, msg223, DSN_RS_K);
    dsn_rs255_223_encode(cw, dual_basis);
    for (int e = 0; e < inject_byte_err_cnt; e++) {
        int pos = (inject_byte_err_pos + e) % (int)DSN_RS_N;
        cw[pos] ^= (uint8_t)(0x5AU ^ (uint8_t)e);
    }
    dsn_derandomize(cw, DSN_RS_N);

    uint8_t raw[2100];
    size_t nr = 0U;
    for (size_t i = 0U; i < 8U; i++) raw[nr++] = 0U;
    for (uint8_t i = 0U; i < 32U; i++) raw[nr++] = (uint8_t)((DSN_ASM_U32 >> (31U - i)) & 1U);
    for (uint32_t i = 0U; i < DSN_RS_N; i++) {
        for (uint8_t b = 0U; b < 8U; b++) raw[nr++] = (uint8_t)((cw[i] >> (7U - b)) & 1U);
    }
    for (size_t i = 0U; i < 8U; i++) raw[nr++] = 0U;

    uint8_t syms[DSN_MAX_SYMS];
    size_t ns = 0U;
    uint8_t reg = 0U;
    for (size_t i = 0U; i < nr && ns + 2U <= DSN_MAX_SYMS; i++) {
        reg = (uint8_t)(((reg >> 1) | (raw[i] << 6)) & 0x7FU);
        syms[ns++] = parity7((uint8_t)(reg & DSN_CONV_G1));
        syms[ns++] = (uint8_t)(parity7((uint8_t)(reg & DSN_CONV_G2)) ^ 1U);
    }

    const size_t sps = (size_t)lrintf((float)DSN_FS_IN_HZ / (float)sym_rate_hz);
    size_t total = lead_pad + ns * sps + 100U;
    if (total > max_samps) total = max_samps;
    const double wc = 2.0 * M_PI * (double)(if_hz + cfo_hz) / (double)DSN_FS_IN_HZ;
    const double wsc = 2.0 * M_PI * (double)subcarrier_hz / (double)DSN_FS_IN_HZ;
    uint32_t rng = (rng_seed == 0U) ? 0x12345678U : rng_seed;

    for (size_t n = 0U; n < total; n++) {
        float mod = 0.0f;
        if (n >= lead_pad && (n - lead_pad) < ns * sps) {
            size_t bi = (n - lead_pad) / sps;
            float d = (syms[bi] == 0U) ? 1.0f : -1.0f;
            float sq = (sin(wsc * (double)(n - lead_pad)) >= 0.0) ? 1.0f : -1.0f;
            mod = mod_index_rad * d * sq;
        }
        double phi = wc * (double)n + (double)phase_rad + (double)mod;
        float sr = amp * (float)cos(phi);
        float si = amp * (float)sin(phi);
        if (noise_sigma > 0.0f) {
            sr += noise_sigma * rand_normal(&rng);
            si += noise_sigma * rand_normal(&rng);
        }
        out_iq[2U * n]      = clamp_i16((int32_t)lrintf(sr), -1023, 1023);
        out_iq[2U * n + 1U] = clamp_i16((int32_t)lrintf(si), -1023, 1023);
    }
    return total;
}
#endif /* DSN_RX_ONLY */
