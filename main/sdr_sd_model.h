/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Pure host-testable SD card hardware latch, filename guard, finite JSON helper,
 * and dual-OTA auto-return canary scanner for Piranesi-SDR-Suite v7.0.0.
 * Zero ESP-IDF / FreeRTOS dependencies. */
#ifndef SDR_SD_MODEL_H_
#define SDR_SD_MODEL_H_

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SDR_TCA9555_ADDR        0x21U
#define SDR_TCA9555_REG_INPUT   0x00U
#define SDR_TCA9555_REG_OUTPUT  0x02U
#define SDR_TCA9555_REG_DIR     0x06U

#define SDR_EXP_BIT_SD_DET      (1U << 4)   /* 0 = card inserted */
#define SDR_EXP_BIT_PWR_SDCARD  (1U << 8)
#define SDR_EXP_BIT_PWR_SYSTEM  (1U << 10)  /* CRITICAL: never clear! */

#define SDR_DUAL_OTA_CANARY     "PIRANESI_DUAL_OTA_AUTO_RETURN_V1"
#define SDR_DUAL_OTA_CANARY_LEN 32U

/* Compute new TCA9555 output & direction registers guaranteeing:
 * 1) BSP_PWR_SYSTEM (bit 10) and BSP_PWR_SDCARD (bit 8) are HIGH in new_out.
 * 2) Bits 10 and 8 are cleared (output=0) in new_dir.
 * 3) All other pin bits remain untouched.
 * Caller MUST write new_out to REG_OUTPUT BEFORE writing new_dir to REG_DIR. */
static inline void sdr_tca9555_latch_plan(uint16_t cur_out, uint16_t cur_dir,
					  uint16_t *new_out, uint16_t *new_dir)
{
	const uint16_t mask = (uint16_t)(SDR_EXP_BIT_PWR_SYSTEM | SDR_EXP_BIT_PWR_SDCARD);
	if (new_out) *new_out = (uint16_t)(cur_out | mask);
	if (new_dir) *new_dir = (uint16_t)(cur_dir & (uint16_t)(~mask));
}

static inline bool sdr_sd_is_ident_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
	       (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

static inline bool sdr_sd_valid_filename(const char *name, size_t min_len, size_t max_len)
{
	if (!name || name[0] == '\0' || name[0] == '.') return false;
	const size_t n = strlen(name);
	if (n < min_len || n > max_len) return false;
	for (size_t i = 0u; i < n; i++) {
		if (!sdr_sd_is_ident_char(name[i])) return false;
		if (i > 0u && name[i] == '.' && name[i - 1u] == '.') return false;
	}
	return true;
}

static inline bool sdr_sd_valid_app_name(const char *name)
{
	if (!sdr_sd_valid_filename(name, 5u, 48u)) return false;
	const size_t n = strlen(name);
	return strcmp(name + (n - 4u), ".bin") == 0;
}

/* Format float strictly as RFC-8259 finite number or JSON literal null. */
static inline int sdr_json_finite_or_null(char *buf, size_t cap, float val, int prec)
{
	if (!buf || cap == 0u) return 0;
	if (!isfinite(val)) {
		return snprintf(buf, cap, "null");
	}
	if (prec < 0) prec = 0;
	if (prec > 4) prec = 4;
	return snprintf(buf, cap, "%.*f", prec, (double)val);
}

static inline float sdr_clamp_finite_db(float val)
{
	if (isnan(val)) return -99.0f;
	if (isinf(val)) return (val > 0.0f) ? 99.0f : -99.0f;
	if (val < -99.0f) return -99.0f;
	if (val > 99.0f) return 99.0f;
	return val;
}

/* Streaming dual-OTA canary detector (works across arbitrary chunk boundaries). */
typedef struct {
	size_t pos;
	bool found;
} sdr_canary_scan_t;

static inline void sdr_canary_init(sdr_canary_scan_t *st)
{
	if (!st) return;
	st->pos = 0u;
	st->found = false;
}

static inline bool sdr_canary_feed(sdr_canary_scan_t *st, const uint8_t *buf, size_t len)
{
	static const char pat[] = SDR_DUAL_OTA_CANARY;
	if (!st || !buf) return false;
	if (st->found) return true;
	for (size_t i = 0u; i < len; i++) {
		const char c = (char)buf[i];
		if (c == pat[st->pos]) {
			st->pos++;
			if (st->pos == SDR_DUAL_OTA_CANARY_LEN) {
				st->found = true;
				return true;
			}
		} else {
			st->pos = (c == pat[0]) ? 1u : 0u;
		}
	}
	return false;
}

#endif /* SDR_SD_MODEL_H_ */
