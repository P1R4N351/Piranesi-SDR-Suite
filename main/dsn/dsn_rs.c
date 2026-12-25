#include "dsn_rs.h"
#include <string.h>

const uint8_t DSN_TO_DUAL_BASIS[256] = {
    0x00,0x7b,0xaf,0xd4,0x99,0xe2,0x36,0x4d,0xfa,0x81,0x55,0x2e,0x63,0x18,0xcc,0xb7,
    0x86,0xfd,0x29,0x52,0x1f,0x64,0xb0,0xcb,0x7c,0x07,0xd3,0xa8,0xe5,0x9e,0x4a,0x31,
    0xec,0x97,0x43,0x38,0x75,0x0e,0xda,0xa1,0x16,0x6d,0xb9,0xc2,0x8f,0xf4,0x20,0x5b,
    0x6a,0x11,0xc5,0xbe,0xf3,0x88,0x5c,0x27,0x90,0xeb,0x3f,0x44,0x09,0x72,0xa6,0xdd,
    0xef,0x94,0x40,0x3b,0x76,0x0d,0xd9,0xa2,0x15,0x6e,0xba,0xc1,0x8c,0xf7,0x23,0x58,
    0x69,0x12,0xc6,0xbd,0xf0,0x8b,0x5f,0x24,0x93,0xe8,0x3c,0x47,0x0a,0x71,0xa5,0xde,
    0x03,0x78,0xac,0xd7,0x9a,0xe1,0x35,0x4e,0xf9,0x82,0x56,0x2d,0x60,0x1b,0xcf,0xb4,
    0x85,0xfe,0x2a,0x51,0x1c,0x67,0xb3,0xc8,0x7f,0x04,0xd0,0xab,0xe6,0x9d,0x49,0x32,
    0x8d,0xf6,0x22,0x59,0x14,0x6f,0xbb,0xc0,0x77,0x0c,0xd8,0xa3,0xee,0x95,0x41,0x3a,
    0x0b,0x70,0xa4,0xdf,0x92,0xe9,0x3d,0x46,0xf1,0x8a,0x5e,0x25,0x68,0x13,0xc7,0xbc,
    0x61,0x1a,0xce,0xb5,0xf8,0x83,0x57,0x2c,0x9b,0xe0,0x34,0x4f,0x02,0x79,0xad,0xd6,
    0xe7,0x9c,0x48,0x33,0x7e,0x05,0xd1,0xaa,0x1d,0x66,0xb2,0xc9,0x84,0xff,0x2b,0x50,
    0x62,0x19,0xcd,0xb6,0xfb,0x80,0x54,0x2f,0x98,0xe3,0x37,0x4c,0x01,0x7a,0xae,0xd5,
    0xe4,0x9f,0x4b,0x30,0x7d,0x06,0xd2,0xa9,0x1e,0x65,0xb1,0xca,0x87,0xfc,0x28,0x53,
    0x8e,0xf5,0x21,0x5a,0x17,0x6c,0xb8,0xc3,0x74,0x0f,0xdb,0xa0,0xed,0x96,0x42,0x39,
    0x08,0x73,0xa7,0xdc,0x91,0xea,0x3e,0x45,0xf2,0x89,0x5d,0x26,0x6b,0x10,0xc4,0xbf
};

const uint8_t DSN_FROM_DUAL_BASIS[256] = {
    0x00,0xcc,0xac,0x60,0x79,0xb5,0xd5,0x19,0xf0,0x3c,0x5c,0x90,0x89,0x45,0x25,0xe9,
    0xfd,0x31,0x51,0x9d,0x84,0x48,0x28,0xe4,0x0d,0xc1,0xa1,0x6d,0x74,0xb8,0xd8,0x14,
    0x2e,0xe2,0x82,0x4e,0x57,0x9b,0xfb,0x37,0xde,0x12,0x72,0xbe,0xa7,0x6b,0x0b,0xc7,
    0xd3,0x1f,0x7f,0xb3,0xaa,0x66,0x06,0xca,0x23,0xef,0x8f,0x43,0x5a,0x96,0xf6,0x3a,
    0x42,0x8e,0xee,0x22,0x3b,0xf7,0x97,0x5b,0xb2,0x7e,0x1e,0xd2,0xcb,0x07,0x67,0xab,
    0xbf,0x73,0x13,0xdf,0xc6,0x0a,0x6a,0xa6,0x4f,0x83,0xe3,0x2f,0x36,0xfa,0x9a,0x56,
    0x6c,0xa0,0xc0,0x0c,0x15,0xd9,0xb9,0x75,0x9c,0x50,0x30,0xfc,0xe5,0x29,0x49,0x85,
    0x91,0x5d,0x3d,0xf1,0xe8,0x24,0x44,0x88,0x61,0xad,0xcd,0x01,0x18,0xd4,0xb4,0x78,
    0xc5,0x09,0x69,0xa5,0xbc,0x70,0x10,0xdc,0x35,0xf9,0x99,0x55,0x4c,0x80,0xe0,0x2c,
    0x38,0xf4,0x94,0x58,0x41,0x8d,0xed,0x21,0xc8,0x04,0x64,0xa8,0xb1,0x7d,0x1d,0xd1,
    0xeb,0x27,0x47,0x8b,0x92,0x5e,0x3e,0xf2,0x1b,0xd7,0xb7,0x7b,0x62,0xae,0xce,0x02,
    0x16,0xda,0xba,0x76,0x6f,0xa3,0xc3,0x0f,0xe6,0x2a,0x4a,0x86,0x9f,0x53,0x33,0xff,
    0x87,0x4b,0x2b,0xe7,0xfe,0x32,0x52,0x9e,0x77,0xbb,0xdb,0x17,0x0e,0xc2,0xa2,0x6e,
    0x7a,0xb6,0xd6,0x1a,0x03,0xcf,0xaf,0x63,0x8a,0x46,0x26,0xea,0xf3,0x3f,0x5f,0x93,
    0xa9,0x65,0x05,0xc9,0xd0,0x1c,0x7c,0xb0,0x59,0x95,0xf5,0x39,0x20,0xec,0x8c,0x40,
    0x54,0x98,0xf8,0x34,0x2d,0xe1,0x81,0x4d,0xa4,0x68,0x08,0xc4,0xdd,0x11,0x71,0xbd
};

/* Branchless-free compact GF(2^8) helpers over F(x)=0x187 (zero mutable .bss!) */
static uint8_t gf_mul(uint8_t a, uint8_t b) {
    uint8_t p = 0U;
    for (uint8_t i = 0U; i < 8U; i++) {
        if (b & 1U) {
            p ^= a;
        }
        uint8_t hi = (uint8_t)(a & 0x80U);
        a = (uint8_t)(a << 1);
        if (hi != 0U) {
            a ^= (uint8_t)(DSN_RS_POLY & 0xFFU);
        }
        b >>= 1;
    }
    return p;
}

static uint8_t gf_pow(uint8_t a, uint32_t e) {
    uint8_t r = 1U;
    e %= 255U;
    while (e > 0U) {
        if (e & 1U) {
            r = gf_mul(r, a);
        }
        a = gf_mul(a, a);
        e >>= 1;
    }
    return r;
}

static uint8_t gf_inv(uint8_t a) {
    return (a == 0U) ? 0U : gf_pow(a, 254U);
}

static uint8_t gf_alpha_pow(uint32_t p) {
    return gf_pow(2U, p % 255U);
}

static void rs_compute_syndromes(const uint8_t cw[DSN_RS_N], uint8_t s[DSN_RS_NROOTS], bool *all_zero) {
    bool zero = true;
    for (uint32_t i = 0U; i < DSN_RS_NROOTS; i++) {
        uint8_t root = gf_alpha_pow(DSN_RS_PRIM * (DSN_RS_FCR + i));
        uint8_t acc = 0U;
        for (uint32_t k = 0U; k < DSN_RS_N; k++) {
            acc = (uint8_t)(gf_mul(acc, root) ^ cw[k]);
        }
        s[i] = acc;
        if (acc != 0U) {
            zero = false;
        }
    }
    *all_zero = zero;
}

static int rs_berlekamp_massey(const uint8_t s[DSN_RS_NROOTS], uint8_t lambda[DSN_RS_NROOTS + 1U]) {
    uint8_t c[DSN_RS_NROOTS + 1U];
    uint8_t b[DSN_RS_NROOTS + 1U];
    uint8_t t[DSN_RS_NROOTS + 1U];
    memset(c, 0, sizeof(c));
    memset(b, 0, sizeof(b));
    c[0] = 1U;
    b[0] = 1U;

    int L = 0;
    int m = 1;
    uint8_t bb = 1U;

    for (uint32_t n = 0U; n < DSN_RS_NROOTS; n++) {
        uint8_t d = s[n];
        for (int i = 1; i <= L; i++) {
            d ^= gf_mul(c[i], s[n - (uint32_t)i]);
        }
        if (d == 0U) {
            m++;
        } else {
            memcpy(t, c, sizeof(t));
            uint8_t coef = gf_mul(d, gf_inv(bb));
            for (uint32_t i = 0U; i + (uint32_t)m <= DSN_RS_NROOTS; i++) {
                c[i + (uint32_t)m] ^= gf_mul(coef, b[i]);
            }
            if (2 * L <= (int)n) {
                L = (int)n + 1 - L;
                memcpy(b, t, sizeof(b));
                bb = d;
                m = 1;
            } else {
                m++;
            }
        }
    }
    memcpy(lambda, c, sizeof(c));
    return L;
}

int dsn_rs255_223_decode(uint8_t cw[DSN_RS_N], bool dual_basis) {
    if (cw == NULL) {
        return -1;
    }
    if (dual_basis) {
        for (uint32_t i = 0U; i < DSN_RS_N; i++) {
            cw[i] = DSN_FROM_DUAL_BASIS[cw[i]];
        }
    }

    uint8_t s[DSN_RS_NROOTS];
    bool zero = false;
    rs_compute_syndromes(cw, s, &zero);
    if (zero) {
        if (dual_basis) {
            for (uint32_t i = 0U; i < DSN_RS_N; i++) cw[i] = DSN_TO_DUAL_BASIS[cw[i]];
        }
        return 0;
    }

    uint8_t lambda[DSN_RS_NROOTS + 1U];
    int L = rs_berlekamp_massey(s, lambda);
    if (L <= 0 || L > (int)DSN_RS_T) {
        if (dual_basis) {
            for (uint32_t i = 0U; i < DSN_RS_N; i++) cw[i] = DSN_TO_DUAL_BASIS[cw[i]];
        }
        return -1;
    }

    /* Omega(x) = S(x) * Lambda(x) mod x^NROOTS */
    uint8_t omega[DSN_RS_NROOTS];
    memset(omega, 0, sizeof(omega));
    for (uint32_t i = 0U; i < DSN_RS_NROOTS; i++) {
        uint8_t acc = 0U;
        for (int j = 0; j <= L && (uint32_t)j <= i; j++) {
            acc ^= gf_mul(s[i - (uint32_t)j], lambda[j]);
        }
        omega[i] = acc;
    }

    /* Chien search over all 255 byte positions */
    uint8_t err_pos[DSN_RS_T];
    uint8_t err_val[DSN_RS_T];
    int n_found = 0;

    for (uint32_t pos = 0U; pos < DSN_RS_N; pos++) {
        uint32_t deg = DSN_RS_N - 1U - pos;
        uint32_t exp_x = (DSN_RS_PRIM * deg) % 255U;
        uint8_t x = gf_alpha_pow(exp_x);
        uint8_t x_inv = gf_alpha_pow((255U - exp_x) % 255U);

        /* Evaluate Lambda(x_inv) */
        uint8_t l_val = 0U;
        uint8_t xp = 1U;
        for (int j = 0; j <= L; j++) {
            l_val ^= gf_mul(lambda[j], xp);
            xp = gf_mul(xp, x_inv);
        }
        if (l_val != 0U) {
            continue;
        }
        if (n_found >= (int)DSN_RS_T) {
            if (dual_basis) {
                for (uint32_t i = 0U; i < DSN_RS_N; i++) cw[i] = DSN_TO_DUAL_BASIS[cw[i]];
            }
            return -1;
        }

        /* Formal derivative Lambda'(x_inv) in char 2 = odd-index terms */
        uint8_t lp_val = 0U;
        uint8_t x_inv2 = gf_mul(x_inv, x_inv);
        xp = 1U;
        for (int j = 1; j <= L; j += 2) {
            lp_val ^= gf_mul(lambda[j], xp);
            xp = gf_mul(xp, x_inv2);
        }
        if (lp_val == 0U) {
            if (dual_basis) {
                for (uint32_t i = 0U; i < DSN_RS_N; i++) cw[i] = DSN_TO_DUAL_BASIS[cw[i]];
            }
            return -1;
        }

        /* Evaluate Omega(x_inv) */
        uint8_t o_val = 0U;
        xp = 1U;
        for (uint32_t j = 0U; j < DSN_RS_NROOTS; j++) {
            o_val ^= gf_mul(omega[j], xp);
            xp = gf_mul(xp, x_inv);
        }

        /* Forney: e = x^(1 - fcr) * Omega(x^-1) / Lambda'(x^-1) */
        uint32_t fcr_exp = ((255U + 1U - (DSN_RS_FCR % 255U)) % 255U);
        uint8_t scale = gf_pow(x, fcr_exp);
        err_pos[n_found] = (uint8_t)pos;
        err_val[n_found] = gf_mul(scale, gf_mul(o_val, gf_inv(lp_val)));
        n_found++;
    }

    if (n_found != L) {
        if (dual_basis) {
            for (uint32_t i = 0U; i < DSN_RS_N; i++) cw[i] = DSN_TO_DUAL_BASIS[cw[i]];
        }
        return -1;
    }

    for (int k = 0; k < n_found; k++) {
        cw[err_pos[k]] ^= err_val[k];
    }

    /* Post-check syndromes == 0 */
    rs_compute_syndromes(cw, s, &zero);
    if (dual_basis) {
        for (uint32_t i = 0U; i < DSN_RS_N; i++) cw[i] = DSN_TO_DUAL_BASIS[cw[i]];
    }
    return zero ? n_found : -1;
}

int dsn_rs255_223_decode_interleaved(uint8_t *block, uint8_t depth, bool dual_basis) {
    if (block == NULL || depth < 1U || depth > 5U) {
        return -1;
    }
    uint8_t cw[DSN_RS_N];
    int total = 0;
    for (uint8_t d = 0U; d < depth; d++) {
        for (uint32_t i = 0U; i < DSN_RS_N; i++) {
            cw[i] = block[i * depth + d];
        }
        int e = dsn_rs255_223_decode(cw, dual_basis);
        if (e < 0) {
            return -1;
        }
        for (uint32_t i = 0U; i < DSN_RS_N; i++) {
            block[i * depth + d] = cw[i];
        }
        total += e;
    }
    return total;
}

#ifndef DSN_RX_ONLY
void dsn_rs255_223_encode(uint8_t cw[DSN_RS_N], bool dual_basis) {
    if (dual_basis) {
        for (uint32_t i = 0U; i < DSN_RS_K; i++) {
            cw[i] = DSN_FROM_DUAL_BASIS[cw[i]];
        }
    }
    /* Build generator polynomial g(x) = prod_{j=112}^{143} (x - alpha^(11*j)) */
    uint8_t g[DSN_RS_NROOTS + 1U];
    memset(g, 0, sizeof(g));
    g[0] = 1U;
    for (uint32_t j = DSN_RS_FCR; j < DSN_RS_FCR + DSN_RS_NROOTS; j++) {
        uint8_t root = gf_alpha_pow(DSN_RS_PRIM * j);
        for (int k = (int)DSN_RS_NROOTS; k >= 1; k--) {
            g[k] = (uint8_t)(gf_mul(g[k], root) ^ g[k - 1]);
        }
        g[0] = gf_mul(g[0], root);
    }
    /* Systematic LFSR division: remainder goes into cw[223..254] */
    uint8_t par[DSN_RS_NROOTS];
    memset(par, 0, sizeof(par));
    for (uint32_t i = 0U; i < DSN_RS_K; i++) {
        uint8_t fb = (uint8_t)(cw[i] ^ par[DSN_RS_NROOTS - 1U]);
        for (int j = (int)DSN_RS_NROOTS - 1; j >= 1; j--) {
            par[j] = (uint8_t)(par[j - 1] ^ gf_mul(fb, g[j]));
        }
        par[0] = gf_mul(fb, g[0]);
    }
    for (uint32_t i = 0U; i < DSN_RS_NROOTS; i++) {
        cw[DSN_RS_K + i] = par[DSN_RS_NROOTS - 1U - i];
    }
    if (dual_basis) {
        for (uint32_t i = 0U; i < DSN_RS_N; i++) {
            cw[i] = DSN_TO_DUAL_BASIS[cw[i]];
        }
    }
}
#endif /* DSN_RX_ONLY */
