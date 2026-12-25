#include "ccsds_phy.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int8_t clamp_i8(int32_t v) {
    if (v < -127) return -127;
    if (v > 127) return 127;
    return (int8_t)v;
}

void ccsds_viterbi_decode(const int8_t *soft_pairs, size_t n_bits,
                          bool g2_inverted, ccsds_ws_t *ws) {
    if (soft_pairs == NULL || ws == NULL || n_bits == 0U) {
        return;
    }
    if (n_bits > CCSDS_VIT_MAX_BITS) {
        n_bits = CCSDS_VIT_MAX_BITS;
    }
    int32_t pm[64];
    int32_t next_pm[64];
    for (uint8_t s = 0U; s < 64U; s++) {
        pm[s] = (s == 0U) ? 0 : -1000000;
    }

    for (size_t k = 0U; k < n_bits; k++) {
        int32_t s0 = (int32_t)soft_pairs[2U * k];
        int32_t s1 = (int32_t)soft_pairs[2U * k + 1U];
        memset(ws->tb[k], 0, 8U);

        for (uint8_t ns = 0U; ns < 64U; ns++) {
            uint8_t in_bit = (uint8_t)((ns >> 5) & 1U);
            uint8_t prev0 = (uint8_t)((ns << 1) & 0x3EU);
            uint8_t prev1 = (uint8_t)(prev0 | 1U);
            uint8_t reg0 = (uint8_t)(prev0 | (in_bit << 6));
            uint8_t reg1 = (uint8_t)(prev1 | (in_bit << 6));

            uint8_t g1_0 = ccsds_parity7((uint8_t)(reg0 & CCSDS_CONV_G1));
            uint8_t g2_0 = ccsds_parity7((uint8_t)(reg0 & CCSDS_CONV_G2));
            if (g2_inverted) g2_0 ^= 1U;

            uint8_t g1_1 = ccsds_parity7((uint8_t)(reg1 & CCSDS_CONV_G1));
            uint8_t g2_1 = ccsds_parity7((uint8_t)(reg1 & CCSDS_CONV_G2));
            if (g2_inverted) g2_1 ^= 1U;

            int32_t bm0 = (g1_0 ? -s0 : s0) + (g2_0 ? -s1 : s1);
            int32_t bm1 = (g1_1 ? -s0 : s0) + (g2_1 ? -s1 : s1);
            int32_t c0 = pm[prev0] + bm0;
            int32_t c1 = pm[prev1] + bm1;
            if (c0 >= c1) {
                next_pm[ns] = c0;
            } else {
                next_pm[ns] = c1;
                ws->tb[k][ns >> 3] |= (uint8_t)(1U << (ns & 7U));
            }
        }
        int32_t max_m = next_pm[0];
        for (uint8_t s = 1U; s < 64U; s++) {
            if (next_pm[s] > max_m) max_m = next_pm[s];
        }
        for (uint8_t s = 0U; s < 64U; s++) {
            pm[s] = next_pm[s] - max_m;
        }
    }

    uint8_t state = 0U;
    int32_t best = pm[0];
    for (uint8_t s = 1U; s < 64U; s++) {
        if (pm[s] > best) {
            best = pm[s];
            state = s;
        }
    }
    for (int32_t k = (int32_t)n_bits - 1; k >= 0; k--) {
        ws->dec_bits[k] = (uint8_t)((state >> 5) & 1U);
        uint8_t lsb = (uint8_t)((ws->tb[k][state >> 3] >> (state & 7U)) & 1U);
        state = (uint8_t)(((state << 1) & 0x3EU) | lsb);
    }
}

static size_t bpsk_demod_costas(const int16_t *iq, size_t n_samps,
                                float if_hz, uint32_t sym_rate_hz,
                                size_t sym_phase, float *est_cfo_hz,
                                float *est_snr_db, ccsds_ws_t *ws) {
    const float sps_f = (float)CCSDS_FS_IN_HZ / (float)sym_rate_hz;
    if (sps_f < 2.0f || n_samps < (size_t)(sps_f * 40.0f)) {
        return 0U;
    }
    const size_t sps = (size_t)lrintf(sps_f);
    size_t n_syms = (n_samps > sym_phase) ? ((n_samps - sym_phase) / sps) : 0U;
    if (n_syms > CCSDS_MAX_SYMS) {
        n_syms = CCSDS_MAX_SYMS;
    }
    if (n_syms < 64U) {
        return 0U;
    }

    float nco_phase = 0.0f;
    float nco_freq = (float)(-2.0 * M_PI * (double)if_hz / (double)CCSDS_FS_IN_HZ);
    const float alpha = 0.10f;
    const float beta = 0.003f;
    float sig_e = 0.0f;
    float noise_e = 1e-6f;
    float peak_i = 1.0f;

    for (size_t k = 0U; k < n_syms; k++) {
        float acc_r = 0.0f;
        float acc_i = 0.0f;
        size_t base = sym_phase + k * sps;
        for (size_t j = 0U; j < sps; j++) {
            float sr = (float)iq[2U * (base + j)];
            float si = (float)iq[2U * (base + j) + 1U];
            float c = cosf(nco_phase);
            float s = sinf(nco_phase);
            acc_r += sr * c - si * s;
            acc_i += sr * s + si * c;
            nco_phase += nco_freq;
        }
        if (nco_phase > (float)M_PI) nco_phase -= (float)(2.0 * M_PI);
        if (nco_phase < -(float)M_PI) nco_phase += (float)(2.0 * M_PI);

        float inv = 1.0f / (float)sps;
        float yr = acc_r * inv;
        float yi = acc_i * inv;
        float mag = sqrtf(yr * yr + yi * yi) + 1e-6f;
        float err = ((yr >= 0.0f) ? 1.0f : -1.0f) * (yi / mag);
        nco_phase -= alpha * err;
        nco_freq -= (beta * err) / (float)sps;
        if (k > n_syms / 4U) {
            sig_e += yr * yr;
            noise_e += yi * yi;
        }
        if (fabsf(yr) > peak_i) peak_i = fabsf(yr);
        ws->soft_syms[k] = clamp_i8((int32_t)lrintf(yr * (64.0f / (peak_i * 0.5f + 1.0f))));
    }
    if (est_cfo_hz != NULL) {
        float base_f = (float)(-2.0 * M_PI * (double)if_hz / (double)CCSDS_FS_IN_HZ);
        *est_cfo_hz = (base_f - nco_freq) * (float)CCSDS_FS_IN_HZ / (float)(2.0 * M_PI);
    }
    if (est_snr_db != NULL) {
        *est_snr_db = 10.0f * log10f((sig_e + 1.0f) / (noise_e + 1.0f));
    }
    return n_syms;
}

static uint8_t asm_hamming(const uint8_t *bits, bool invert) {
    uint8_t errs = 0U;
    for (uint8_t i = 0U; i < 32U; i++) {
        uint8_t exp = (uint8_t)((CCSDS_ASM_U32 >> (31U - i)) & 1U);
        if (invert) exp ^= 1U;
        if (bits[i] != exp) errs++;
    }
    return errs;
}

static void pack_bits_msb(const uint8_t *bits, size_t n_bytes, uint8_t *out) {
    memset(out, 0, n_bytes);
    for (size_t i = 0U; i < n_bytes * 8U; i++) {
        if (bits[i] != 0U) {
            out[i >> 3] |= (uint8_t)(1U << (7U - (i & 7U)));
        }
    }
}

bool ccsds_rx_decode_16m(const int16_t *iq, size_t n_samps, const ccsds_cfg_t *cfg,
                         ccsds_ws_t *ws, ccsds_frame_t *out) {
    if (iq == NULL || cfg == NULL || ws == NULL || out == NULL ||
        cfg->sym_rate_hz == 0U || cfg->frame_len_bytes < 8U ||
        cfg->frame_len_bytes > CCSDS_MAX_FRAME_LEN) {
        return false;
    }
    const size_t sps = (size_t)lrintf((float)CCSDS_FS_IN_HZ / (float)cfg->sym_rate_hz);
    if (sps < 2U) {
        return false;
    }
    const size_t frame_bits = (size_t)cfg->frame_len_bytes * 8U;
    size_t step = (sps >= 4U) ? (sps / 4U) : 1U;

    for (size_t ph = 0U; ph < sps; ph += step) {
        float cfo_hz = 0.0f;
        float snr_db = 0.0f;
        size_t n_syms = bpsk_demod_costas(iq, n_samps, cfg->if_hz, cfg->sym_rate_hz,
                                          ph, &cfo_hz, &snr_db, ws);
        if (n_syms < 64U) {
            continue;
        }
        if (cfg->conv_encoded) {
            for (uint8_t inv = 0U; inv < 2U; inv++) {
                if (inv == 1U) {
                    for (size_t k = 0U; k < n_syms; k++) {
                        ws->soft_syms[k] = (int8_t)(-ws->soft_syms[k]);
                    }
                }
                for (uint8_t align = 0U; align < 2U; align++) {
                    size_t n_pairs = (n_syms > align) ? ((n_syms - align) / 2U) : 0U;
                    if (n_pairs < (32U + frame_bits)) {
                        continue;
                    }
                    ccsds_viterbi_decode(ws->soft_syms + align, n_pairs, true, ws);
                    for (size_t off = 0U; off + 32U + frame_bits <= n_pairs; off++) {
                        uint8_t e = asm_hamming(ws->dec_bits + off, false);
                        if (e <= 3U) {
                            pack_bits_msb(ws->dec_bits + off + 32U, cfg->frame_len_bytes, ws->frame_buf);
                            if (cfg->randomized) {
                                ccsds_derandomize(ws->frame_buf, cfg->frame_len_bytes);
                            }
                            if (ccsds_parse_tm_frame(ws->frame_buf, cfg->frame_len_bytes, out)) {
                                out->viterbi_used = true;
                                out->inverted_phase = (inv == 1U);
                                out->if_hz = cfg->if_hz;
                                out->cfo_hz = cfo_hz;
                                out->snr_db = snr_db;
                                out->bit_errors_asm = (int32_t)e;
                                return true;
                            }
                        }
                    }
                }
            }
        } else {
            size_t n_b = (n_syms < CCSDS_VIT_MAX_BITS) ? n_syms : CCSDS_VIT_MAX_BITS;
            if (n_b < 32U + frame_bits) {
                continue;
            }
            for (size_t k = 0U; k < n_b; k++) {
                ws->dec_bits[k] = (ws->soft_syms[k] < 0) ? 1U : 0U;
            }
            for (uint8_t inv = 0U; inv < 2U; inv++) {
                for (size_t off = 0U; off + 32U + frame_bits <= n_b; off++) {
                    uint8_t e = asm_hamming(ws->dec_bits + off, inv == 1U);
                    if (e <= 3U) {
                        for (size_t i = 0U; i < frame_bits; i++) {
                            uint8_t b = ws->dec_bits[off + 32U + i] ^ (inv == 1U ? 1U : 0U);
                            if (i % 8U == 0U) ws->frame_buf[i >> 3] = 0U;
                            if (b) ws->frame_buf[i >> 3] |= (uint8_t)(1U << (7U - (i & 7U)));
                        }
                        if (cfg->randomized) {
                            ccsds_derandomize(ws->frame_buf, cfg->frame_len_bytes);
                        }
                        if (ccsds_parse_tm_frame(ws->frame_buf, cfg->frame_len_bytes, out)) {
                            out->viterbi_used = false;
                            out->inverted_phase = (inv == 1U);
                            out->if_hz = cfg->if_hz;
                            out->cfo_hz = cfo_hz;
                            out->snr_db = snr_db;
                            out->bit_errors_asm = (int32_t)e;
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}

#ifndef CCSDS_RX_ONLY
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

size_t ccsds_synth_16m(const uint8_t *tm_frame_no_crc, uint16_t frame_len_with_crc,
                       uint32_t sym_rate_hz, bool conv_encoded, bool randomized,
                       size_t lead_pad, float if_hz, float cfo_hz, float phase_rad,
                       float amp, float noise_sigma, uint32_t rng_seed,
                       int16_t *out_iq, size_t max_samps) {
    uint8_t frame[CCSDS_MAX_FRAME_LEN];
    memcpy(frame, tm_frame_no_crc, (size_t)(frame_len_with_crc - 2U));
    uint16_t crc = ccsds_crc16(frame, (size_t)(frame_len_with_crc - 2U));
    frame[frame_len_with_crc - 2U] = (uint8_t)(crc >> 8);
    frame[frame_len_with_crc - 1U] = (uint8_t)(crc & 0xFFU);
    if (randomized) {
        ccsds_derandomize(frame, frame_len_with_crc);
    }

    uint8_t raw_bits[2200];
    size_t n_raw = 0U;
    if (conv_encoded) {
        for (size_t i = 0U; i < 16U; i++) raw_bits[n_raw++] = 0U;
    }
    for (uint8_t i = 0U; i < 32U; i++) {
        raw_bits[n_raw++] = (uint8_t)((CCSDS_ASM_U32 >> (31U - i)) & 1U);
    }
    for (uint16_t i = 0U; i < frame_len_with_crc; i++) {
        for (uint8_t b = 0U; b < 8U; b++) {
            raw_bits[n_raw++] = (uint8_t)((frame[i] >> (7U - b)) & 1U);
        }
    }
    if (conv_encoded) {
        for (size_t i = 0U; i < 8U; i++) raw_bits[n_raw++] = 0U;
    }

    uint8_t syms[CCSDS_MAX_SYMS];
    size_t n_syms = 0U;
    if (conv_encoded) {
        uint8_t reg = 0U;
        for (size_t i = 0U; i < n_raw; i++) {
            reg = (uint8_t)(((reg >> 1) | (raw_bits[i] << 6)) & 0x7FU);
            syms[n_syms++] = ccsds_parity7((uint8_t)(reg & CCSDS_CONV_G1));
            syms[n_syms++] = (uint8_t)(ccsds_parity7((uint8_t)(reg & CCSDS_CONV_G2)) ^ 1U);
        }
    } else {
        memcpy(syms, raw_bits, n_raw);
        n_syms = n_raw;
    }

    const size_t sps = (size_t)lrintf((float)CCSDS_FS_IN_HZ / (float)sym_rate_hz);
    size_t total = lead_pad + n_syms * sps + 200U;
    if (total > max_samps) total = max_samps;
    const double dphi = 2.0 * M_PI * (double)(if_hz + cfo_hz) / (double)CCSDS_FS_IN_HZ;
    uint32_t rng = (rng_seed == 0U) ? 0x12345678U : rng_seed;

    for (size_t n = 0U; n < total; n++) {
        float sr = 0.0f;
        float si = 0.0f;
        if (n >= lead_pad && (n - lead_pad) < n_syms * sps) {
            size_t bi = (n - lead_pad) / sps;
            float bval = (syms[bi] == 0U) ? 1.0f : -1.0f;
            double phi = dphi * (double)(n - lead_pad) + (double)phase_rad;
            sr = amp * bval * (float)cos(phi);
            si = amp * bval * (float)sin(phi);
        }
        if (noise_sigma > 0.0f) {
            sr += noise_sigma * rand_normal(&rng);
            si += noise_sigma * rand_normal(&rng);
        }
        out_iq[2U * n]      = clamp_i16((int32_t)lrintf(sr), -1023, 1023);
        out_iq[2U * n + 1U] = clamp_i16((int32_t)lrintf(si), -1023, 1023);
    }
    return total;
}
#endif /* CCSDS_RX_ONLY */
