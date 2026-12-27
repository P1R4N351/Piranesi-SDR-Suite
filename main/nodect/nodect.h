/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoDECT v1.1.0: Simultaneous 5-ch US DECT 6.0 (16 MS/s, 1920-1930 MHz) and
 * 10-ch EU DECT (40 MS/s, 1880-1900 MHz) receive-only GFSK/TDMA receiver for
 * bare ESP32-S3 (zero external SDR, zero malloc, 0 B .bss, privacy-safe RFPI hashing).
 * v1.1.0: +0.864 MHz inter-channel guard-gap LO offsets & IQ DC mean removal. */
#ifndef NODECT_H_
#define NODECT_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NODECT_BAND_US          0U
#define NODECT_BAND_EU          1U
#define NODECT_NUM_CH_US        5U
#define NODECT_NUM_CH_EU        10U
#define NODECT_MAX_CH           10U
#define NODECT_LO_US_KHZ        1925856U /* Ch 2 + 864 kHz guard gap (avoids LO DC) */
#define NODECT_LO_EU_KHZ        1889568U /* Ch 5 + 864 kHz guard gap (avoids LO DC) */

#define NODECT_FS_4M            4000000.0f
#define NODECT_FS_16M           16000000.0f
#define NODECT_FS_40M           40000000.0f
#define NODECT_BITRATE          1152000.0f
#define NODECT_SPB_4M           (125.0f / 36.0f) /* 3.472222... samples/bit */
#define NODECT_SFIELD_BITS      32U
#define NODECT_AFIELD_BITS      64U
#define NODECT_SFIELD_SAMPS     111U
#define NODECT_SYNC_RFP         0xAAAAE98Au
#define NODECT_SYNC_PP          0x55551675u

#define NODECT_MAX_4M_SAMPS     11520U
#define NODECT_BLK_SAMPS        32U
#define NODECT_MAX_BLKS         (NODECT_MAX_4M_SAMPS / NODECT_BLK_SAMPS) /* 360 */
#define NODECT_NUM_PHASES       4U
#define NODECT_FIR16_TAPS       31U
#define NODECT_FIR16_UNIQ       16U
#define NODECT_FIR40_TAPS       47U
#define NODECT_FIR40_UNIQ       24U
#define NODECT_MAX_FRAMES       12U
#define NODECT_MAX_CLUSTERS     8U

/* TA field types (ETSI EN 300 175-3 Table 7.1). */
#define NODECT_TA_CT            0U
#define NODECT_TA_CT_EXT        1U
#define NODECT_TA_NT            2U
#define NODECT_TA_QT            3U
#define NODECT_TA_ESC           4U
#define NODECT_TA_MT            6U
#define NODECT_TA_PT            7U

typedef struct {
	bool rcrc_ok;
	bool is_rfp;
	bool is_dummy;
	uint8_t ch;
	uint8_t ta;
	uint8_t ba;
	uint8_t q_type;
	uint8_t ari_class;      /* 0=A..4=E when ta==NT */
	uint8_t sn;             /* Slot number (0..11) when ta==QT static */
	uint8_t cn;             /* Carrier number when ta==QT static */
	uint8_t pscn;           /* Primary scan carrier when ta==QT static */
	uint16_t rf_carriers;   /* 10-bit carrier mask when ta==QT static */
	uint16_t rfpi_hash16;   /* Salted FNV-1a anonymized RFPI cluster ID */
	uint32_t sync_pos_4m;
	float sync_rho;
	float snr_db;
	float cfo_hz;
	float dev_khz;
} nodect_frame_t;

typedef struct {
	bool ready;
	float s_tmpl[NODECT_NUM_PHASES][NODECT_SFIELD_SAMPS];
	float fir16[NODECT_FIR16_UNIQ];
	float fir40[NODECT_FIR40_UNIQ];
	float z4[2U * NODECT_MAX_4M_SAMPS];
	float inst_f[NODECT_MAX_4M_SAMPS];
	float f_psum[NODECT_MAX_4M_SAMPS + 1U];
	float blk_pwr[NODECT_MAX_BLKS];
	float sort_buf[NODECT_MAX_BLKS];
} nodect_ws_t;

typedef struct {
	uint32_t sync_hits;
	uint32_t crc_ok;
	uint32_t rfp_crc;
	uint32_t pp_crc;
	uint32_t burst_blocks;
	uint32_t ta_counts[8];
	uint32_t n_frames;
	float ch_dbfs;
	float noise_dbfs;
	float peak_blk_dbfs;
	nodect_frame_t frames[NODECT_MAX_FRAMES];
} nodect_scan_out_t;

static inline uint32_t nodect_ch_khz(uint8_t band, uint8_t ch)
{
	if (band == NODECT_BAND_EU) {
		if (ch >= NODECT_NUM_CH_EU) ch = 0U;
		return 1897344U - (uint32_t)ch * 1728U;
	}
	if (ch >= NODECT_NUM_CH_US) ch = 0U;
	return 1928448U - (uint32_t)ch * 1728U;
}

static inline uint32_t nodect_band_nch(uint8_t band)
{
	return (band == NODECT_BAND_EU) ? NODECT_NUM_CH_EU : NODECT_NUM_CH_US;
}

static inline const char *nodect_ta_name(uint8_t ta)
{
	switch (ta & 7U) {
	case NODECT_TA_CT:     return "Ct";
	case NODECT_TA_CT_EXT: return "CtX";
	case NODECT_TA_NT:     return "Nt";
	case NODECT_TA_QT:     return "Qt";
	case NODECT_TA_ESC:    return "Esc";
	case NODECT_TA_MT:     return "Mt";
	case NODECT_TA_PT:     return "Pt";
	default:               return "Rsv";
	}
}

void nodect_init(nodect_ws_t *ws);
uint16_t nodect_rcrc16(const uint8_t a_hdr_tail[6]);
uint8_t nodect_xcrc4(const uint8_t bfield[40]);
uint16_t nodect_hash_rfpi(const uint8_t rfpi[5]);
void nodect_dissect_afield(const uint8_t a[8], nodect_frame_t *fr);

int nodect_mix_decim_4m(const nodect_ws_t *ws, const uint32_t *words, int n_words,
			int dec, float mix_hz, float *out_4m, int max_out);

void nodect_scan_4m(nodect_ws_t *ws, const float *z4, int n_4m,
		    uint8_t ch, nodect_scan_out_t *out);

void nodect_scan_chan_words(nodect_ws_t *ws, const uint32_t *words, int n_words,
			    int dec, float mix_hz, uint8_t ch,
			    nodect_scan_out_t *out);

#ifdef __cplusplus
}
#endif

#endif /* NODECT_H_ */
