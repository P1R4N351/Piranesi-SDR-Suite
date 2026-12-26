/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoBLE v1.0.0: Receive-only simultaneous 34-ch 80 MS/s / 18-ch 40 MS/s wideband
 * Bluetooth Low Energy (1M + 2M + blind GFSK data-hop) SDR sniffer & physical-layer
 * RF silicon fingerprinter via 2x-oversampled WOLA polyphase DFT filterbank.
 * Strictly zero heap allocation inside DSP; all scratch caller-supplied.
 * Privacy invariant: NEVER stores, logs, or serializes 48-bit MAC addresses,
 * private connection Access Addresses, or advertising/data payload bytes. */
#ifndef NOBLE_H_
#define NOBLE_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOBLE_NUM_CH         40U
#define NOBLE_ADV_AA         0x8E89BED6U
#define NOBLE_MAX_BINS_40M   19U   /* |sb| <= 9 (+-18 MHz) */
#define NOBLE_MAX_BINS_80M   35U   /* |sb| <= 17 (+-34 MHz) */
#define NOBLE_MAX_SLOTS      35U
#define NOBLE_M_40           20U
#define NOBLE_D_40           10U
#define NOBLE_L_40           (4U * NOBLE_M_40)
#define NOBLE_M_80           40U
#define NOBLE_D_80           20U
#define NOBLE_L_80           (4U * NOBLE_M_80)
#define NOBLE_CH_FS_HZ       4000000.0f
#define NOBLE_MAX_PKTS       24U
#define NOBLE_MAX_HOPS       8U
#define NOBLE_HIST_LEN       168U  /* >= 40 * 4 samples for Preamble+AA refinement */

/* Sanitized BLE packet record: NO AdvA, NO private AA, NO payload bytes. */
typedef struct {
	uint16_t rf_mhz;
	uint8_t ble_ch;       /* logical channel 0..39 */
	uint8_t phy;          /* 1 = BLE 1M, 2 = BLE 2M */
	uint8_t pdu_type;     /* 4-bit header PDU type */
	uint8_t tx_add;       /* 0 = public, 1 = random */
	uint8_t pdu_len;      /* 6..255 */
	float t_us;           /* capture-relative timestamp of AA end */
	float snr_db;
	float cfo_hz;
	float cfo_ppm;
	float mod_h;          /* measured GFSK modulation index */
} noble_pkt_t;

/* Intra-capture wideband frequency-hop pair correlated by (CFO_ppm, h, len, type). */
typedef struct {
	uint8_t ch_a;
	uint8_t ch_b;
	uint8_t phy;
	uint8_t pdu_type;
	uint8_t pdu_len;
	float dt_us;
	float cfo_ppm;
	float mod_h;
} noble_hop_pair_t;

typedef struct {
	float ch_dbfs[NOBLE_NUM_CH];
	uint16_t ch_seen[NOBLE_NUM_CH];
	uint16_t ch_crc1m[NOBLE_NUM_CH];
	uint16_t ch_crc2m[NOBLE_NUM_CH];
	uint16_t ch_dhop[NOBLE_NUM_CH];
	uint32_t crc1m_ok;
	uint32_t crc2m_ok;
	uint32_t adv_pkts;
	uint32_t aux_pkts;
	uint32_t dhop_hits;
	uint8_t n_pkts;
	noble_pkt_t pkts[NOBLE_MAX_PKTS];
	uint8_t n_hops;
	noble_hop_pair_t hops[NOBLE_MAX_HOPS];
} noble_scan_out_t;

/* Per-channel streaming demodulator state (zero backtracking, zero payload storage). */
typedef struct {
	float prev_re;
	float prev_im;
	float pwr_acc;
	float noise_ema;
	float f_ring[NOBLE_HIST_LEN];
	float m_ring[NOBLE_HIST_LEN];
	uint16_t rpos;
	uint32_t sr1[4];
	uint32_t sr2[2];
	uint8_t st1;          /* 0=search, 1=hdr0, 2=hdr1, 3=body+crc */
	uint8_t st2;
	uint8_t ph1;
	uint8_t ph2;
	uint8_t bit_idx1;
	uint8_t bit_idx2;
	uint8_t byte_acc1;
	uint8_t byte_acc2;
	uint8_t hdr0_1;
	uint8_t hdr1_1;
	uint8_t hdr0_2;
	uint8_t hdr1_2;
	uint16_t rem_bytes1;
	uint16_t rem_bytes2;
	uint32_t crc_st1;
	uint32_t crc_st2;
	uint8_t whit_p1[7];
	uint8_t whit_p2[7];
	uint32_t crc_rx1;
	uint32_t crc_rx2;
	float snr1;
	float snr2;
	float cfo1;
	float cfo2;
	float h1;
	float h2;
	float aa_t1_us;
	float aa_t2_us;
	uint32_t lockout1;
	uint32_t lockout2;
	uint32_t crc_ok_t_end;
	/* Blind GFSK data-hop burst tracker */
	uint16_t burst_len;
	uint16_t burst_start_samp;
	float b_pwr_sum;
	float b_pwr2_sum;
	float b_adj_sum;
	float b_f[128];       /* first 128 samples (32 us) of candidate burst */
	uint8_t b_f_n;
	bool b_had_adv;
	uint32_t last_dhop_samp;
	uint16_t rf_mhz;
	uint8_t ble_ch;
	uint8_t active;
	uint8_t sb_idx;       /* DFT bin index 0..M-1 */
	float cur_m2;
} noble_ch_state_t;

typedef struct {
	float h40[NOBLE_L_40];
	float h80[NOBLE_L_80];
	float tw40_re[NOBLE_M_80];
	float tw40_im[NOBLE_M_80];
	float tw20_re[NOBLE_M_40];
	float tw20_im[NOBLE_M_40];
	float acc_re[NOBLE_M_80];
	float acc_im[NOBLE_M_80];
	float bin_re[NOBLE_M_80];
	float bin_im[NOBLE_M_80];
	float bin_m2[NOBLE_M_80];
	float x_re[NOBLE_L_80];
	float x_im[NOBLE_L_80];
	noble_ch_state_t ch[NOBLE_MAX_SLOTS];
	uint32_t frames;
	bool ready;
} noble_ws_t;

void noble_init(noble_ws_t *ws);
uint8_t noble_rf_to_logical_ch(uint32_t rf_mhz);
uint32_t noble_logical_ch_to_rf(uint8_t ble_ch);
void noble_whit_init(uint8_t p[7], uint8_t ch_idx);
uint8_t noble_whit_bit(uint8_t p[7]);
void noble_dewhiten_bytes(const uint8_t *in, uint8_t *out, size_t n, uint8_t ch_idx);
uint32_t noble_crc24_adv(const uint8_t *bytes, size_t n);
bool noble_valid_data_aa(uint32_t aa);

/* Channelize & demodulate a single 40 MS/s or 80 MS/s capture of raw esp_sdr words.
 * fs_mhz must be 40 or 80; lo_mhz must be an even MHz in [2402..2480].
 * Returns 0 on success, negative on invalid arguments. */
int noble_scan_words(noble_ws_t *ws, const uint32_t *words, int n_words,
		     uint32_t fs_mhz, uint32_t lo_mhz, float lo_res_hz,
		     noble_scan_out_t *out);

uint8_t noble_find_hop_pairs(noble_scan_out_t *out);

#ifndef NOBLE_RX_ONLY
/* Host testbench helpers (excluded on embedded RX-only builds). */
int noble_synth_ble_pkt(float *iq_re, float *iq_im, int max_n, uint32_t fs_hz,
			float offset_hz, uint8_t ble_ch, uint8_t phy,
			uint8_t pdu_type, uint8_t tx_add, uint32_t aa,
			const uint8_t *payload, uint8_t pdu_len,
			float mod_h, float amp, int start_samp);
void noble_pack_iq_words(const float *iq_re, const float *iq_im, uint32_t *words,
			 int n, float noise_sigma, uint32_t *seed);
#endif

#ifdef __cplusplus
}
#endif

#endif /* NOBLE_H_ */
