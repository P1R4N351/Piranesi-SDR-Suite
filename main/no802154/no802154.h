/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* No802154 v1.0.0: Simultaneous 6-channel (40 MS/s) / 3-channel (16 MS/s) receive-only
 * IEEE 802.15.4-2020 (Zigbee / Thread / Matter) O-QPSK half-sine DSSS receiver on bare ESP32-S3.
 * Zero dynamic heap allocation inside DSP routines; all workspace caller-supplied. */
#ifndef NO802154_H_
#define NO802154_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NO802154_NUM_CH          16
#define NO802154_CH_FIRST        11
#define NO802154_CH_LAST         26
#define NO802154_CH_BASE_MHZ     2405U
#define NO802154_CH_STEP_MHZ     5U

#define NO802154_FS_4M           4000000.0f
#define NO802154_FS_16M          16000000.0f
#define NO802154_FS_40M          40000000.0f
#define NO802154_SYM_SAMPS       64U   /* 16 us * 4 MS/s = 32 chips * 2 samps/chip */
#define NO802154_CHIP_SAMPS      2U    /* Tc = 0.5 us */
#define NO802154_MAX_4M_SAMPS    11520U /* 46080 / 4 @ 16 MS/s (2.88 ms) */
#define NO802154_MAX_MPDU        127U
#define NO802154_MAX_FRAMES      12U
#define NO802154_MAX_TAPS        24U   /* 2*10+1 = 21 max for dec=10 */

typedef enum {
	NO802154_PROTO_RAW_MAC        = 0,
	NO802154_PROTO_ACK            = 1,
	NO802154_PROTO_BEACON_ZB      = 2,
	NO802154_PROTO_ZIGBEE_NWK     = 3,
	NO802154_PROTO_THREAD_6LOWPAN = 4,
	NO802154_PROTO_MAC_CMD        = 5,
} no802154_proto_t;

typedef struct {
	bool crc_ok;
	uint8_t channel;       /* 11..26 */
	uint8_t phr_len;       /* 5..127 bytes (includes 2-byte FCS) */
	uint8_t frame_type;    /* 0=Beacon, 1=Data, 2=Ack, 3=MAC Cmd */
	uint8_t proto_class;   /* no802154_proto_t */
	bool sec_en;
	bool ack_req;
	bool pan_comp;
	uint8_t seq_num;
	uint16_t dst_pan;
	uint16_t src_pan;
	float snr_db;
	float cfo_hz;
	uint32_t sfd_pos_4m;
	uint8_t mpdu[NO802154_MAX_MPDU];
} no802154_frame_t;

typedef struct {
	bool ready;
	float ri[16][NO802154_SYM_SAMPS];  /* I even-chip half-sine template (unshifted) */
	float rq[16][NO802154_SYM_SAMPS];  /* Q odd-chip half-sine template (unshifted) */
	float di[16][NO802154_SYM_SAMPS];  /* Differential Tc-lag template re (cyc) */
	float dq[16][NO802154_SYM_SAMPS];  /* Differential Tc-lag template im (cyc) */
	float d_energy[16];
	float z4[2U * NO802154_MAX_4M_SAMPS];
	float diff[2U * NO802154_MAX_4M_SAMPS];
	float derot[2U * (NO802154_MAX_4M_SAMPS + 4U)];
} no802154_ws_t;

typedef struct {
	uint32_t sfd_hits;
	uint32_t crc_ok;
	uint32_t n_frames;
	float ch_dbfs;
	no802154_frame_t frames[NO802154_MAX_FRAMES];
} no802154_scan_out_t;

static inline uint32_t no802154_ch_mhz(uint8_t ch)
{
	if (ch < NO802154_CH_FIRST || ch > NO802154_CH_LAST) return NO802154_CH_BASE_MHZ;
	return NO802154_CH_BASE_MHZ + (uint32_t)(ch - NO802154_CH_FIRST) * NO802154_CH_STEP_MHZ;
}

void no802154_init(no802154_ws_t *ws);
uint16_t no802154_crc16(const uint8_t *data, size_t len);
void no802154_dissect_mac(no802154_frame_t *fr);

/* Downconvert packed 10-bit I/Q words (I in [19:10], Q in [9:0]) to 4.000 MS/s.
 * dec=4 for 16 MS/s, dec=10 for 40 MS/s. Returns complex samples written to out_4m. */
int no802154_mix_decim_4m(const uint32_t *words, int n_words, int dec,
			  float mix_hz, float *out_4m, int max_out);

/* Scan one 4 MS/s complex baseband channel (e.g. from no802154_mix_decim_4m). */
void no802154_scan_4m(no802154_ws_t *ws, const float *z4, int n_4m,
		      uint8_t channel, no802154_scan_out_t *out);

/* Convenience: downconvert and scan one channel from a raw 16 or 40 MS/s buffer. */
void no802154_scan_chan_words(no802154_ws_t *ws, const uint32_t *words, int n_words,
			      int dec, float mix_hz, uint8_t channel,
			      no802154_scan_out_t *out);

#ifndef NO802154_RX_ONLY
/* Host-only IEEE 802.15.4-2020 O-QPSK half-sine waveform synthesizer for verification. */
int no802154_synth_packet(const uint8_t *mpdu_no_fcs, uint8_t payload_len,
			  float fs_hz, float off_hz, float amp, int lead_samps,
			  float *out_iq, int max_samps);
uint32_t no802154_pack_iq10(float i_v, float q_v);
#endif

#ifdef __cplusplus
}
#endif

#endif /* NO802154_H_ */
