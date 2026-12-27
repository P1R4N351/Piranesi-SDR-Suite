/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoBTClassic v1.0.0: Receive-only simultaneous 69-ch 80 MS/s / 35-ch 40 MS/s
 * Bluetooth Classic (BR/EDR) wideband FHSS receiver for bare ESP32-S3.
 * Features exact mixed-radix 5x16 / 5x8 WOLA polyphase DFT, BCH(64,30) blind
 * access-code verification (0 & 1-bit error correction), 54-bit 1/3-FEC header
 * verification, BR/EDR/ID classification, and intra-capture 625 us hop-pairs.
 * Privacy invariant: NEVER stores, logs, or serializes raw LAP, UAP, NAP,
 * raw 64-bit SyncWords, or payload bytes. Salted FNV-1a piconet_hash16 only. */
#ifndef NOBTCLASSIC_H_
#define NOBTCLASSIC_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOBTCL_NUM_CH        79U
#define NOBTCL_MAX_SLOTS     69U
#define NOBTCL_M_40          40U
#define NOBTCL_D_40          20U
#define NOBTCL_L_40          (4U * NOBTCL_M_40)
#define NOBTCL_M_80          80U
#define NOBTCL_D_80          40U
#define NOBTCL_L_80          (4U * NOBTCL_M_80)
#define NOBTCL_CH_FS_HZ      2000000.0f
#define NOBTCL_HIST_LEN      148U /* >= 68 * 2 samples for Pre+Sync OLS fit */
#define NOBTCL_MAX_PKTS      24U
#define NOBTCL_MAX_HOPS      8U
#define NOBTCL_BCH_SYN_N     63U  /* bit 0 and bit 63 share syndrome 0x1 */

#define NOBTCL_LAP_GIAC      0x9E8B33U
#define NOBTCL_LAP_LIAC      0x9E8B00U
#define NOBTCL_SW_GIAC       0x4E7A2CCE331A3AE2ULL
#define NOBTCL_SW_LIAC       0x4E7A2C01EB45C348ULL
#define NOBTCL_BCH_POLY_G    0x585713DA9ULL /* (1+D)*0x37CD0EB67 */
#define NOBTCL_PN_SEQ        0x83848D96BBCC54FCULL

/* Access-code classification (no raw LAP ever stored). */
#define NOBTCL_KIND_PICONET  0U
#define NOBTCL_KIND_GIAC     1U
#define NOBTCL_KIND_LIAC     2U

/* Modulation / packet class. */
#define NOBTCL_CLS_ID        0U   /* Short ID/page/inquiry burst (no header) */
#define NOBTCL_CLS_BR        1U   /* 1 Mbps GFSK header + GFSK payload */
#define NOBTCL_CLS_EDR       2U   /* 1 Mbps GFSK header + pi/4-DQPSK/8DPSK payload */

#define NOBTCL_HASH_GIAC     0x0001U
#define NOBTCL_HASH_LIAC     0x0002U

typedef struct {
	uint8_t ch;              /* 0..78 (2402 + ch MHz) */
	uint8_t kind;            /* NOBTCL_KIND_* */
	uint8_t cls;             /* NOBTCL_CLS_* */
	uint8_t fec_ok;          /* Unanimous 1/3-FEC header triplets (0..18) */
	uint8_t bit_errs;        /* 0 or 1 corrected bit in BCH(64,30) sync */
	uint16_t piconet_hash16; /* Salted FNV-1a(LAP) or 0x0001/0x0002 */
	float t_us;              /* Capture-relative timestamp of sync end */
	float snr_db;
	float cfo_hz;
	float cfo_ppm;
	float mod_h;             /* GFSK modulation index over Pre+Sync */
	float pay_var;           /* Normalized payload envelope variance */
} nobtcl_pkt_t;

typedef struct {
	uint8_t ch_a;
	uint8_t ch_b;
	uint8_t cls;
	uint16_t piconet_hash16;
	float dt_us;
	float cfo_ppm;
} nobtcl_hop_pair_t;

typedef struct {
	float ch_dbfs[NOBTCL_NUM_CH];
	uint16_t ch_seen[NOBTCL_NUM_CH];
	uint16_t ch_ac[NOBTCL_NUM_CH];
	uint16_t ch_bursts[NOBTCL_NUM_CH];
	uint32_t ac_hits;
	uint32_t giac_hits;
	uint32_t liac_hits;
	uint32_t br_hits;
	uint32_t edr_hits;
	uint32_t id_hits;
	uint32_t odd_bursts;
	uint32_t even_bursts;
	uint8_t n_pkts;
	nobtcl_pkt_t pkts[NOBTCL_MAX_PKTS];
	uint8_t n_hops;
	nobtcl_hop_pair_t hops[NOBTCL_MAX_HOPS];
} nobtcl_scan_out_t;

typedef struct {
	float prev_re;
	float prev_im;
	float pwr_acc;
	float noise_ema;
	float f_ring[NOBTCL_HIST_LEN];
	float m_ring[NOBTCL_HIST_LEN];
	uint16_t rpos;
	uint64_t sr64[2];
	uint8_t pre4[2];
	uint8_t st[2];           /* 0=search, 1=trailer, 2=hdr54, 3=edr_gap, 4=edr_pay */
	uint8_t cnt[2];
	uint8_t tri_acc[2];
	uint8_t fec_ok[2];
	uint8_t bit_errs[2];
	uint8_t kind[2];
	uint8_t hdr_done_t[2];
	uint16_t hash16[2];
	float cfo_hz[2];
	float mod_h[2];
	float snr_db[2];
	float t_end_us[2];
	float hdr_p1[2];
	float hdr_p2[2];
	float pay_p1[2];
	float pay_p2[2];
	uint8_t pay_n[2];
	uint8_t lockout[2];
	/* Narrowband 1 MHz burst occupancy tracker */
	uint16_t b_len;
	float b_p1;
	float b_p2;
	float b_adj;
	float b_f[64];
	uint8_t b_fn;
	uint8_t b_had_ac;
	uint32_t last_burst_f;
	uint8_t bt_ch;
	uint8_t sb_idx;
} nobtcl_ch_state_t;

typedef struct {
	float h40[NOBTCL_L_40];
	float h80[NOBTCL_L_80];
	float tw80_re[4U][16U];
	float tw80_im[4U][16U];
	float tw40_re[4U][8U];
	float tw40_im[4U][8U];
	float tw5_re[5U];
	float tw5_im[5U];
	float tw8_re[4U];
	float tw8_im[4U];
	float tw16_re[8U];
	float tw16_im[8U];
	float acc_re[NOBTCL_M_80];
	float acc_im[NOBTCL_M_80];
	float bin_re[NOBTCL_M_80];
	float bin_im[NOBTCL_M_80];
	float bin_m2[NOBTCL_M_80];
	uint64_t bch_syn[NOBTCL_BCH_SYN_N];
	uint8_t bch_bit[NOBTCL_BCH_SYN_N];
	nobtcl_ch_state_t ch[NOBTCL_MAX_SLOTS];
	uint32_t frames;
	bool ready;
} nobtcl_ws_t;

static inline const char *nobtcl_cls_name(uint8_t cls)
{
	if (cls == NOBTCL_CLS_BR) return "BR";
	if (cls == NOBTCL_CLS_EDR) return "EDR";
	return "ID";
}

void nobtcl_init(nobtcl_ws_t *ws);
uint64_t nobtcl_encode_syncword(uint32_t lap);
uint64_t nobtcl_bch_syndrome(uint64_t sw);
bool nobtcl_bch_decode_1err(const nobtcl_ws_t *ws, uint64_t sw,
			    uint64_t *sw_corr, uint8_t *errs_out);
uint16_t nobtcl_hash_lap(uint32_t lap);

/* Public mixed-radix FFT entry for host accuracy verification. */
void nobtcl_wola_fft(const nobtcl_ws_t *ws, uint32_t m_len, uint32_t frame_idx,
		     float *bin_re, float *bin_im, float *bin_m2);

int nobtcl_scan_words(nobtcl_ws_t *ws, const uint32_t *words, int n_words,
		      uint32_t fs_mhz, uint32_t lo_mhz, float lo_res_hz,
		      nobtcl_scan_out_t *out);

uint8_t nobtcl_find_hop_pairs(nobtcl_scan_out_t *out);

#ifndef NOBTCL_RX_ONLY
int nobtcl_synth_pkt(float *iq_re, float *iq_im, int max_n, uint32_t fs_hz,
		     float offset_hz, uint32_t lap, bool with_hdr, bool is_edr,
		     float mod_h, float amp, int flip_sw_bit, int start_samp);
void nobtcl_pack_iq_words(const float *iq_re, const float *iq_im, uint32_t *words,
			  int n, float noise_sigma, uint32_t *seed);
#endif

#ifdef __cplusplus
}
#endif

#endif /* NOBTCLASSIC_H_ */
