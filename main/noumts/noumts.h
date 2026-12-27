/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoUMTS v1.0.0: Receive-only 3GPP TS 25.211/25.212/25.213 3G UMTS / WCDMA
 * (3.84 Mcps FDD) P-SCH + S-SCH + P-CPICH + STTD + P-CCPCH/BCH receiver
 * for bare ESP32-S3 (16 MS/s raw 10-bit IQ, zero external SDR).
 * Public PHY timing/SFN only: zero MCC/MNC/LAC/CellID/IMSI/TMSI/voice/SMS.
 * Zero malloc, 0 B .bss, NASA Power-of-Ten compliant (<= 60 lines/fn). */
#ifndef NOUMTS_H_
#define NOUMTS_H_

#include <stdbool.h>
#include <stdint.h>

#ifndef NOUMTS_RX_ONLY
#define NOUMTS_RX_ONLY 1
#endif

#define NOUMTS_FS_16M         16000000.0f
#define NOUMTS_FS_CHIP2       7680000.0f
#define NOUMTS_CHIP_RATE      3840000.0f
#define NOUMTS_CHIPS_SLOT     2560U
#define NOUMTS_SAMPS_SLOT     5120U
#define NOUMTS_SLOTS_FRAME    15U
#define NOUMTS_SLOTS_TTI      30U
#define NOUMTS_CHIPS_FRAME    38400U
#define NOUMTS_GOLD_LEN       262143U
#define NOUMTS_MAX_IQ768      22200U
#define NOUMTS_MAX_CELLS_CAP  4U
#define NOUMTS_CIR_TAPS       8U
#define NOUMTS_BCH_BITS       246U
#define NOUMTS_BCH_CODED      540U
#define NOUMTS_RRC_TAPS       21U

typedef struct {
	uint32_t rf_khz;
	uint16_t uarfcn;
	uint16_t psc;
	uint8_t code_group;
	uint8_t slot_idx;
	uint16_t slot_chip;
	uint8_t sttd;
	uint8_t bch_ok;
	uint8_t bch_slots_rx;
	uint16_t sfn;
	float psch_snr_db;
	float ssch_score;
	float ec_io_db;
	float cpich_snr_db;
	float cfo_hz;
	float cfo_ppm;
	float tau_rms_ns;
	float cir_db[NOUMTS_CIR_TAPS];
} noumts_cell_t;

typedef struct {
	uint32_t rf_khz;
	float ch_dbfs;
	float psch_peak_db;
	uint16_t psch_hits;
	uint16_t ssch_hits;
	uint8_t n_cells;
	noumts_cell_t cells[NOUMTS_MAX_CELLS_CAP];
} noumts_scan_out_t;

typedef struct {
	float rrc[NOUMTS_RRC_TAPS];
	uint32_t mat_x[18];
	uint32_t mat_y[18];
	float iq768[NOUMTS_MAX_IQ768][2];
	float u_buf[NOUMTS_MAX_IQ768][2];
	float tmp[NOUMTS_MAX_IQ768][2];
	float psch_acc[NOUMTS_SAMPS_SLOT];
	float psch_tmp[NOUMTS_SAMPS_SLOT];
	float slot_llrs[NOUMTS_SLOTS_TTI][18];
	uint8_t slot_valid[NOUMTS_SLOTS_TTI];
	float vit_pm[2][256];
	uint8_t vit_tb[270][32];
} noumts_ws_t;

typedef struct {
	uint32_t xi, xq, yi, yq;
} noumts_gold_t;

void noumts_init(noumts_ws_t *ws);
uint32_t noumts_lf_step_x(uint32_t st);
uint32_t noumts_lf_step_y(uint32_t st);
uint32_t noumts_lf_jump(const uint32_t mat[18], uint32_t init_st, uint32_t steps);
void noumts_gold_init(const noumts_ws_t *ws, uint16_t psc, uint32_t chip_off,
		      noumts_gold_t *g);
void noumts_gold_chip(noumts_gold_t *g, float *ci_out, float *cq_out);
void noumts_ssc_fwht(const float blk_r[16], const float blk_i[16],
		     float out_r[16], float out_i[16]);
uint16_t noumts_crc16(const uint8_t *bits, uint32_t len);
void noumts_bch_encode(const uint8_t info246[NOUMTS_BCH_BITS],
		       uint8_t slot_bits[NOUMTS_SLOTS_TTI][18]);
int noumts_bch_decode(noumts_ws_t *ws,
		      const float slot_llrs[NOUMTS_SLOTS_TTI][18],
		      const uint8_t slot_valid[NOUMTS_SLOTS_TTI],
		      uint8_t out_bits[NOUMTS_BCH_BITS], uint16_t *sfn_out);
int noumts_scan_iq768(noumts_ws_t *ws, int n_samp, uint32_t rf_khz,
		      uint16_t uarfcn, float lo_off_hz, float cfo_hint_hz,
		      noumts_scan_out_t *out);
int noumts_scan_16m(noumts_ws_t *ws, const uint32_t *words, int n_words,
		    uint32_t rf_khz, uint16_t uarfcn, float f_off_hz,
		    float cfo_hint_hz, noumts_scan_out_t *out);
int noumts_scan_8m_i8(noumts_ws_t *ws, const int8_t *iq8, int n_samps,
		      uint32_t rf_khz, uint16_t uarfcn, float f_off_hz,
		      float cfo_hint_hz, noumts_scan_out_t *out);
int noumts_track_slot_8m_i8(noumts_ws_t *ws, const int8_t *iq8, int n_samps,
			    float f_off_hz, float cfo_hz, uint16_t psc,
			    uint8_t pred_slot, int pred_ppos,
			    int *best_ppos_out, float *cfo_out, float *snr_out);
int noumts_accum_pccpch_iq768(const noumts_ws_t *ws, int n_samp, int ppos,
			      uint8_t slot0, int32_t frame0, uint16_t psc,
			      float cfo_hz, uint8_t sttd, int32_t tti_frame0,
			      float slot_llrs[NOUMTS_SLOTS_TTI][18],
			      uint8_t bit_valid[NOUMTS_SLOTS_TTI][18]);
int noumts_extract_pccpch_slots(noumts_ws_t *ws, const uint32_t *words, int n_words,
				float f_off_hz, float cfo_hz, uint16_t psc,
				uint8_t slot0, uint16_t slot_chip, uint8_t sttd,
				uint8_t tti_half,
				float slot_llrs[NOUMTS_SLOTS_TTI][18],
				uint8_t slot_valid[NOUMTS_SLOTS_TTI]);
int noumts_decode_bch_tti(noumts_ws_t *ws,
			  const float slot_llrs[NOUMTS_SLOTS_TTI][18],
			  const uint8_t slot_valid[NOUMTS_SLOTS_TTI],
			  uint16_t *sfn_out, uint8_t *payload_type_out);
uint16_t noumts_freq_to_uarfcn(uint32_t rf_khz);

#endif /* NOUMTS_H_ */
