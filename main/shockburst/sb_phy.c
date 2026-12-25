#include "sb_phy.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static size_t demod_fm_16m(const int16_t *iq, size_t n_samps, float if_hz,
                           bool rate_2m, sb_ws_t *ws) {
    /*
     * 16 MS/s -> 8 MS/s (decim=2, 2 Mbps @ 4 sps) or 4 MS/s (decim=4, 1 Mbps @ 4 sps).
     * Mix by -if_hz, boxcar-integrate over decim samples (anti-alias notch at Fs/decim),
     * then compute instantaneous FM discriminator dphi[n] = arg(z[n] * conj(z[n-1])).
     */
    const size_t decim = rate_2m ? 2U : 4U;
    size_t n_dec = n_samps / decim;
    if (n_dec > SB_MAX_DEC_SAMPS) {
        n_dec = SB_MAX_DEC_SAMPS;
    }
    if (n_dec < 40U) {
        return 0U;
    }

    const float dphi = (float)(-2.0 * M_PI * (double)if_hz / (double)SB_FS_IN_HZ);
    const float wr_s = cosf(dphi);
    const float wi_s = sinf(dphi);
    float wr = 1.0f;
    float wi = 0.0f;
    float prev_r = 0.0f;
    float prev_i = 0.0f;

    /* 5-tap binomial channel LPF [1, 4, 6, 4, 1] / 16 prior to FM discriminator:
     * ~1.75 MHz (-3 dB) at 8 MS/s (2 Mbps), ~0.88 MHz (-3 dB) at 4 MS/s (1 Mbps). */
    float sr_win[5] = {0, 0, 0, 0, 0};
    float si_win[5] = {0, 0, 0, 0, 0};
    size_t widx = 0U;

    for (size_t d = 0U; d < n_dec; d++) {
        float acc_r = 0.0f;
        float acc_i = 0.0f;
        size_t base = d * decim;
        for (size_t j = 0U; j < decim; j++) {
            float sr = (float)iq[2U * (base + j)];
            float si = (float)iq[2U * (base + j) + 1U];
            acc_r += sr * wr - si * wi;
            acc_i += sr * wi + si * wr;
            float nwr = wr * wr_s - wi * wi_s;
            wi = wr * wi_s + wi * wr_s;
            wr = nwr;
        }
        /* Periodic unit-circle renorm to prevent float drift on long bursts */
        if ((d & 255U) == 0U) {
            float inv = 1.0f / (sqrtf(wr * wr + wi * wi) + 1e-9f);
            wr *= inv;
            wi *= inv;
        }
        float inv_d = 1.0f / (float)decim;
        sr_win[widx] = acc_r * inv_d;
        si_win[widx] = acc_i * inv_d;
        size_t i0 = (widx + 1U) % 5U;
        size_t i1 = (widx + 2U) % 5U;
        size_t i2 = (widx + 3U) % 5U;
        size_t i3 = (widx + 4U) % 5U;
        size_t i4 = widx;
        float zr = (sr_win[i0] + 4.0f * sr_win[i1] + 6.0f * sr_win[i2] + 4.0f * sr_win[i3] + sr_win[i4]) * (1.0f / 16.0f);
        float zi = (si_win[i0] + 4.0f * si_win[i1] + 6.0f * si_win[i2] + 4.0f * si_win[i3] + si_win[i4]) * (1.0f / 16.0f);
        widx = (widx + 1U) % 5U;

        ws->pwr[d] = zr * zr + zi * zi;
        if (d < 2U) {
            ws->disc[d] = 0.0f;
        } else {
            float re = zr * prev_r + zi * prev_i;
            float im = zi * prev_r - zr * prev_i;
            ws->disc[d] = atan2f(im, re);
        }
        prev_r = zr;
        prev_i = zi;
    }
    return n_dec;
}

static float estimate_gfsk_dc(const float *disc, size_t start, size_t end, size_t step) {
    /*
     * Bimodal GFSK CFO/DC estimator (zero bias on all-zero payloads like ANT+!).
     * Uses two-pass 2-means clustering over [start, end) to locate the -f_dev and +f_dev
     * tone centers, then returns their exact midpoint 0.5 * (mu_lo + mu_hi).
     */
    float mean = 0.0f;
    size_t cnt = 0U;
    for (size_t p = start; p < end; p += step) {
        mean += disc[p];
        cnt++;
    }
    if (cnt < 8U) {
        return 0.0f;
    }
    mean /= (float)cnt;

    float lo = mean - 0.15f;
    float hi = mean + 0.15f;
    for (uint8_t iter = 0U; iter < 4U; iter++) {
        float mid = 0.5f * (lo + hi);
        float s_lo = 0.0f, s_hi = 0.0f;
        size_t c_lo = 0U, c_hi = 0U;
        for (size_t p = start; p < end; p += step) {
            float v = disc[p];
            /* Ignore extreme FM noise clicks beyond ±1.5 rad */
            if (v < -1.5f || v > 1.5f) {
                continue;
            }
            if (v < mid) {
                s_lo += v;
                c_lo++;
            } else {
                s_hi += v;
                c_hi++;
            }
        }
        if (c_lo > 0U) lo = s_lo / (float)c_lo;
        if (c_hi > 0U) hi = s_hi / (float)c_hi;
    }
    return 0.5f * (lo + hi);
}

static bool bits_match_preamble(const uint8_t *bits, uint8_t *first_addr_bit_out) {
    /* Valid nRF24 preamble boundary: at least 6 alternating bits ending in
     * a doubled transition into addr MSB (101010 11 or 010101 00). */
    uint8_t b0 = bits[0];
    for (uint8_t i = 1U; i < 6U; i++) {
        if (bits[i] != (uint8_t)(b0 ^ (i & 1U))) {
            return false;
        }
    }
    uint8_t addr_msb = b0;
    if (first_addr_bit_out != NULL) {
        *first_addr_bit_out = addr_msb;
    }
    return (bits[6] == addr_msb);
}

static bool try_parse_esb(const uint8_t *bits, size_t n_bits, const sb_cfg_t *cfg,
                          float cfo_hz, float snr_db, int32_t samp_off, sb_pkt_t *pkt) {
    const uint8_t addr_len = (cfg->addr_len >= 3U && cfg->addr_len <= 5U) ? cfg->addr_len : 5U;
    const size_t addr_bits = (size_t)addr_len * 8U;
    if (n_bits < (addr_bits + 9U + 16U)) {
        return false;
    }
    uint8_t plen = 0U;
    for (uint8_t i = 0U; i < 6U; i++) {
        plen = (uint8_t)((plen << 1) | bits[addr_bits + i]);
    }
    if (plen > SB_MAX_PAYLOAD_LEN) {
        return false;
    }
    size_t body_bits = addr_bits + 9U + (size_t)plen * 8U;
    if (body_bits + 16U <= n_bits) {
        uint16_t calc = sb_crc16_bits(bits, body_bits);
        uint16_t got = 0U;
        for (uint8_t i = 0U; i < 16U; i++) {
            got = (uint16_t)((got << 1) | bits[body_bits + i]);
        }
        if (calc == got) {
            memset(pkt, 0, sizeof(*pkt));
            pkt->proto = cfg->rate_2m ? SB_PROTO_ESB_2M : SB_PROTO_ESB_1M;
            pkt->addr_len = addr_len;
            sb_pack_msb(bits, addr_bits, pkt->addr);
            pkt->pid = (uint8_t)((bits[addr_bits + 6U] << 1) | bits[addr_bits + 7U]);
            pkt->no_ack = bits[addr_bits + 8U];
            pkt->payload_len = plen;
            if (plen > 0U) {
                sb_pack_msb(bits + addr_bits + 9U, (size_t)plen * 8U, pkt->payload);
            }
            pkt->crc_got = got;
            pkt->crc_calc = calc;
            pkt->crc_bits = 16U;
            pkt->if_hz = cfg->if_hz;
            pkt->cfo_hz = cfo_hz;
            pkt->snr_db = snr_db;
            pkt->sample_off = samp_off;
            if (cfg->rate_2m && sb_classify_unifying(pkt->payload, plen, &pkt->unifying_kind)) {
                pkt->unifying_valid = true;
                pkt->proto = SB_PROTO_UNIFYING_2M;
            }
            return true;
        }
    }
    if (cfg->allow_crc8 && (body_bits + 8U <= n_bits)) {
        uint8_t calc8 = sb_crc8_bits(bits, body_bits);
        uint8_t got8 = 0U;
        for (uint8_t i = 0U; i < 8U; i++) {
            got8 = (uint8_t)((got8 << 1) | bits[body_bits + i]);
        }
        if (calc8 == got8 && plen >= 1U) {
            memset(pkt, 0, sizeof(*pkt));
            pkt->proto = cfg->rate_2m ? SB_PROTO_ESB_2M : SB_PROTO_ESB_1M;
            pkt->addr_len = addr_len;
            sb_pack_msb(bits, addr_bits, pkt->addr);
            pkt->pid = (uint8_t)((bits[addr_bits + 6U] << 1) | bits[addr_bits + 7U]);
            pkt->no_ack = bits[addr_bits + 8U];
            pkt->payload_len = plen;
            sb_pack_msb(bits + addr_bits + 9U, (size_t)plen * 8U, pkt->payload);
            pkt->crc_got = got8;
            pkt->crc_calc = calc8;
            pkt->crc_bits = 8U;
            pkt->if_hz = cfg->if_hz;
            pkt->cfo_hz = cfo_hz;
            pkt->snr_db = snr_db;
            pkt->sample_off = samp_off;
            return true;
        }
    }
    return false;
}

static bool try_parse_antplus(const uint8_t *bits, size_t n_bits, const sb_cfg_t *cfg,
                              float cfo_hz, float snr_db, int32_t samp_off, sb_pkt_t *pkt) {
    /* Verified ANT+ ShockBurst layout (ant_phy_shockburst.c):
     * [0xA6, 0xC5, dev_hi, dev_lo] (4 B addr) + payload (1..16 B) + CRC-16-CCITT (big-endian) */
    const uint8_t addr_len = 4U;
    const size_t min_bits = (size_t)(addr_len + 1U + 2U) * 8U;
    if (n_bits < min_bits) {
        return false;
    }
    uint8_t hdr[4];
    sb_pack_msb(bits, 32U, hdr);
    if (hdr[0] != 0xA6U || hdr[1] != 0xC5U) {
        return false;
    }
    /* Probe common ANT+ payload lengths (11 B standard HRM/sensor, plus 8..16 B) */
    for (uint8_t plen = 1U; plen <= 16U; plen++) {
        size_t body_bits = (size_t)(addr_len + plen) * 8U;
        if (body_bits + 16U > n_bits) {
            break;
        }
        uint16_t calc = sb_crc16_bits(bits, body_bits);
        uint16_t got = 0U;
        for (uint8_t i = 0U; i < 16U; i++) {
            got = (uint16_t)((got << 1) | bits[body_bits + i]);
        }
        if (calc == got) {
            memset(pkt, 0, sizeof(*pkt));
            pkt->proto = SB_PROTO_ANTPLUS_1M;
            pkt->addr_len = addr_len;
            memcpy(pkt->addr, hdr, 4U);
            pkt->payload_len = plen;
            sb_pack_msb(bits + 32U, (size_t)plen * 8U, pkt->payload);
            pkt->crc_got = got;
            pkt->crc_calc = calc;
            pkt->crc_bits = 16U;
            pkt->if_hz = cfg->if_hz;
            pkt->cfo_hz = cfo_hz;
            pkt->snr_db = snr_db;
            pkt->sample_off = samp_off;
            return true;
        }
    }
    return false;
}

static bool already_seen(const sb_pkt_t *out, size_t count, const sb_pkt_t *cand) {
    for (size_t i = 0U; i < count; i++) {
        if (out[i].proto == cand->proto &&
            out[i].addr_len == cand->addr_len &&
            out[i].payload_len == cand->payload_len &&
            memcmp(out[i].addr, cand->addr, cand->addr_len) == 0 &&
            memcmp(out[i].payload, cand->payload, cand->payload_len) == 0 &&
            (cand->sample_off - out[i].sample_off) < 200) {
            return true;
        }
    }
    return false;
}

size_t sb_rx_decode_16m(const int16_t *iq, size_t n_samps, const sb_cfg_t *cfg,
                        sb_ws_t *ws, sb_pkt_t *out, size_t max_out) {
    if (iq == NULL || cfg == NULL || ws == NULL || out == NULL || max_out == 0U || n_samps < 400U) {
        return 0U;
    }
    const size_t n_dec = demod_fm_16m(iq, n_samps, cfg->if_hz, cfg->rate_2m, ws);
    if (n_dec < (80U * SB_SPS)) {
        return 0U;
    }

    /* Compute median-ish noise floor estimate from 16 strided power samples */
    float pwr_max = 0.0f;
    float pwr_min = 1e30f;
    for (size_t i = 0U; i < n_dec; i += 16U) {
        if (ws->pwr[i] > pwr_max) pwr_max = ws->pwr[i];
        if (ws->pwr[i] < pwr_min) pwr_min = ws->pwr[i];
    }
    if (pwr_max < 10.0f) {
        return 0U;
    }
    const float pwr_thr = pwr_max * 0.12f;
    const float dec_fs = (float)SB_FS_IN_HZ / (float)(cfg->rate_2m ? 2U : 4U);

    size_t n_hits = 0U;
    size_t idx = 0U;
    /* Scan active bursts separated by energy above pwr_thr */
    while (idx + (64U * SB_SPS) < n_dec && n_hits < max_out) {
        if (ws->pwr[idx] < pwr_thr) {
            idx += SB_SPS;
            continue;
        }
        size_t b_start = idx;
        while (b_start > 0U && ws->pwr[b_start - 1U] >= (pwr_thr * 0.6f)) {
            b_start--;
        }
        size_t b_end = idx;
        while (b_end < n_dec && ws->pwr[b_end] >= (pwr_thr * 0.6f)) {
            b_end++;
        }
        if (b_end - b_start < (48U * SB_SPS)) {
            idx = b_end + SB_SPS;
            continue;
        }

        /* Estimate burst SNR and try all 4 symbol sampling phases */
        float sig_p = 0.0f;
        for (size_t k = b_start + 8U; k < b_end && k < b_start + 128U; k++) {
            sig_p += ws->pwr[k];
        }
        sig_p /= (float)((b_end - b_start < 120U) ? (b_end - b_start) : 120U);
        float snr_db = 10.0f * log10f((sig_p + 1.0f) / (pwr_min + 1.0f));
        bool found_in_burst = false;

        for (size_t ph = 0U; ph < SB_SPS && !found_in_burst; ph++) {
            size_t avail_bits = (b_end - b_start - ph + (SB_SPS - 1U)) / SB_SPS;
            if (avail_bits > SB_MAX_BITS) {
                avail_bits = SB_MAX_BITS;
            }
            if (b_start + ph + (avail_bits - 1U) * SB_SPS >= n_dec) {
                avail_bits--;
            }
            if (avail_bits < 48U) {
                continue;
            }
            /* Unbiased bimodal 2-means GFSK CFO/DC estimate (works on all-zero ANT+ payloads!) */
            size_t dc_start = b_start + ph + ((avail_bits > 16U) ? (2U * SB_SPS) : 0U);
            size_t dc_end = b_start + ph + ((avail_bits > 16U) ? ((avail_bits - 2U) * SB_SPS) : (avail_bits * SB_SPS));
            if (dc_end > n_dec) {
                dc_end = n_dec;
            }
            float dc_est = estimate_gfsk_dc(ws->disc, dc_start, dc_end, SB_SPS);
            float cfo_hz = dc_est * dec_fs / (float)(2.0 * M_PI);

            /* 3-tap triangular / 4-sample matched filter on instantaneous frequency */
            for (size_t b = 0U; b < avail_bits; b++) {
                size_t p = b_start + ph + b * SB_SPS;
                float val = ws->disc[p];
                if (p > 0U && p + 1U < n_dec) {
                    val = 0.25f * ws->disc[p - 1U] + 0.5f * ws->disc[p] + 0.25f * ws->disc[p + 1U];
                }
                ws->bits[b] = (val > dc_est) ? 1U : 0U;
            }

            for (size_t off = 0U; off + 48U <= avail_bits && off < 48U; off++) {
                if (!bits_match_preamble(ws->bits + off, NULL)) {
                    continue;
                }
                size_t p_off = off + 6U;
                sb_pkt_t pkt;
                int32_t s_off = (int32_t)((b_start + ph + off * SB_SPS) * (cfg->rate_2m ? 2U : 4U));
                bool ok = cfg->antplus
                    ? try_parse_antplus(ws->bits + p_off, avail_bits - p_off, cfg, cfo_hz, snr_db, s_off, &pkt)
                    : try_parse_esb(ws->bits + p_off, avail_bits - p_off, cfg, cfo_hz, snr_db, s_off, &pkt);
                if (ok) {
                    if (!already_seen(out, n_hits, &pkt) && n_hits < max_out) {
                        out[n_hits++] = pkt;
                    }
                    found_in_burst = true;
                    break;
                }
            }
        }
        idx = b_end + SB_SPS;
    }
    return n_hits;
}

size_t sb_rx_scan_16m(const int16_t *iq, size_t n_samps, bool rate_2m,
                      bool include_antplus, sb_ws_t *ws,
                      sb_pkt_t *out, size_t max_out) {
    /* 1 MHz spacing grid covering ±4 MHz inside a 16 MS/s capture,
     * deduplicating wideband 2 Mbps packets visible on adjacent IF bins. */
    const float if_grid[] = {
        0.0f, -1.0e6f, 1.0e6f, -2.0e6f, 2.0e6f, -3.0e6f, 3.0e6f, -4.0e6f, 4.0e6f
    };
    sb_pkt_t tmp[4];
    size_t total = 0U;
    for (size_t i = 0U; i < sizeof(if_grid) / sizeof(if_grid[0]) && total < max_out; i++) {
        sb_cfg_t cfg = {
            .if_hz = if_grid[i],
            .addr_len = 5U,
            .rate_2m = rate_2m,
            .antplus = false,
            .allow_crc8 = false
        };
        size_t n = sb_rx_decode_16m(iq, n_samps, &cfg, ws, tmp, 4U);
        for (size_t k = 0U; k < n && total < max_out; k++) {
            if (!already_seen(out, total, &tmp[k])) {
                out[total++] = tmp[k];
            }
        }
        if (include_antplus && !rate_2m && total < max_out) {
            cfg.addr_len = 4U;
            cfg.antplus = true;
            n = sb_rx_decode_16m(iq, n_samps, &cfg, ws, tmp, 4U);
            for (size_t k = 0U; k < n && total < max_out; k++) {
                if (!already_seen(out, total, &tmp[k])) {
                    out[total++] = tmp[k];
                }
            }
        }
    }
    return total;
}

#ifndef SB_RX_ONLY
/* ---------------- Host-only GFSK (BT=0.5) RF Synthesizer ---------------- */

static int16_t clamp_i16(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) return (int16_t)lo;
    if (v > hi) return (int16_t)hi;
    return (int16_t)v;
}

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

size_t sb_synth_16m(const uint8_t *addr, uint8_t addr_len,
                    uint8_t pid, uint8_t no_ack,
                    const uint8_t *payload, uint8_t payload_len,
                    bool rate_2m, bool antplus,
                    size_t lead_pad, float if_hz, float cfo_hz,
                    float amp, float noise_sigma, uint32_t rng_seed,
                    int16_t *out_iq, size_t max_samps) {
    uint8_t bits[SB_MAX_BITS];
    size_t n_bits = 0U;

    /* Preamble matched to MSB of first address byte */
    uint8_t pre = (addr[0] & 0x80U) ? 0xAAU : 0x55U;
    sb_unpack_msb(&pre, 1U, bits + n_bits);
    n_bits += 8U;

    size_t crc_start = n_bits;
    sb_unpack_msb(addr, addr_len, bits + n_bits);
    n_bits += (size_t)addr_len * 8U;

    if (!antplus) {
        /* 9-bit PCF: length[6], pid[2], no_ack[1] */
        for (int i = 5; i >= 0; i--) {
            bits[n_bits++] = (uint8_t)((payload_len >> i) & 1U);
        }
        bits[n_bits++] = (uint8_t)((pid >> 1) & 1U);
        bits[n_bits++] = (uint8_t)(pid & 1U);
        bits[n_bits++] = (uint8_t)(no_ack & 1U);
    }

    if (payload_len > 0U && payload != NULL) {
        sb_unpack_msb(payload, payload_len, bits + n_bits);
        n_bits += (size_t)payload_len * 8U;
    }

    uint16_t crc = sb_crc16_bits(bits + crc_start, n_bits - crc_start);
    for (int i = 15; i >= 0; i--) {
        bits[n_bits++] = (uint8_t)((crc >> i) & 1U);
    }

    const size_t sps = rate_2m ? 8U : 16U; /* 16 MS/s */
    const float dev_hz = rate_2m ? 320000.0f : 160000.0f;
    size_t burst_samps = n_bits * sps;
    size_t total = lead_pad + burst_samps + 400U;
    if (total > max_samps) {
        total = max_samps;
    }

    /* Simple Gaussian BT=0.5 smoothing kernel (1*sps wide) */
    double phase = 0.0;
    const double dphi_if = 2.0 * M_PI * (double)(if_hz + cfo_hz) / (double)SB_FS_IN_HZ;
    const double dphi_dev = 2.0 * M_PI * (double)dev_hz / (double)SB_FS_IN_HZ;
    uint32_t rng = (rng_seed == 0U) ? 0x12345678U : rng_seed;

    for (size_t n = 0U; n < total; n++) {
        float sr = 0.0f;
        float si = 0.0f;
        if (n >= lead_pad && (n - lead_pad) < burst_samps) {
            size_t t = n - lead_pad;
            /* Gaussian-weighted average over nearby bits (smooth BT~0.5 GFSK) */
            float m_sum = 0.0f;
            float w_sum = 0.0f;
            const float sigma_t = (float)sps * 0.35f;
            int rad = (int)sps;
            for (int d = -rad; d <= rad; d++) {
                int tp = (int)t + d;
                if (tp < 0) tp = 0;
                if ((size_t)tp >= burst_samps) tp = (int)burst_samps - 1;
                size_t bi = (size_t)tp / sps;
                float nrz = (bits[bi] != 0U) ? 1.0f : -1.0f;
                float x = (float)d / sigma_t;
                float w = expf(-0.5f * x * x);
                m_sum += w * nrz;
                w_sum += w;
            }
            float mod = m_sum / w_sum;
            phase += dphi_if + dphi_dev * (double)mod;
            sr = amp * (float)cos(phase);
            si = amp * (float)sin(phase);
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
#endif /* SB_RX_ONLY */
