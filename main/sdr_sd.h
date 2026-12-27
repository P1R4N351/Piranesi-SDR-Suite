/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Watcher microSD hardware mount (TCA9555 latch-before-dir + shared SPI2 arbitration),
 * lossless RFC-8259 run recorder (/sdcard/piranesi/sdr/), raw IQ writer, and
 * canary-gated SD app loader (/sdcard/piranesi/apps/) for Piranesi-SDR-Suite v7.0.0. */
#ifndef SDR_SD_H_
#define SDR_SD_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "sdr_runner.h"

#define SDR_SD_MOUNT_POINT "/sdcard"
#define SDR_SD_ROOT_DIR    "/sdcard/piranesi"
#define SDR_SD_DATA_DIR    "/sdcard/piranesi/sdr"
#define SDR_SD_APPS_DIR    "/sdcard/piranesi/apps"
#define SDR_SD_MANIFEST    "/sdcard/piranesi/sdr/manifest.ndjson"

bool sdr_sd_mount(void);
bool sdr_sd_is_mounted(void);
void sdr_sd_unmount(void);

/* Saves full-precision uncropped RFC-8259 JSON to /sdcard/piranesi/sdr/seq_%05u_<tag>.json
 * and appends one summary line to manifest.ndjson. Returns true on atomic commit. */
bool sdr_sd_save_run(const sdr_run_result_t *res, const char *app_name,
		     uint32_t *out_bytes, char *out_file, size_t out_file_cap);

/* Saves raw esp_sdr uint32_t IQ words to /sdcard/piranesi/sdr/iq_<mhz>m_<rate>msps.iq32. */
bool sdr_sd_save_raw_iq(uint32_t mhz, uint32_t rate_msps, const uint32_t *words,
			size_t n_words, char *out_file, size_t out_file_cap);

/* Stages /sdcard/piranesi/apps/<filename> into the inactive OTA slot ONLY after verifying
 * the PIRANESI_DUAL_OTA_AUTO_RETURN_V1 canary and esp_app_desc_t project allowlist. */
bool sdr_sd_stage_app(const char *filename, char *err, size_t err_cap);

void sdr_sd_list_apps(void);
void sdr_dump_pres_json(const sdr_run_result_t *res, const char *app_name, FILE *fp);
void sdr_dump_dect_json(const sdr_run_result_t *res, const char *app_name, FILE *fp);
void sdr_dump_btcl_json(const sdr_run_result_t *res, const char *app_name, FILE *fp);
void sdr_dump_gsm_json(const sdr_run_result_t *res, const char *app_name, FILE *fp);
void sdr_dump_nbiot_json(const sdr_run_result_t *res, const char *app_name, FILE *fp);
void sdr_dump_wifi6_json(const sdr_run_result_t *res, const char *app_name, FILE *fp);
void sdr_dump_umts_json(const sdr_run_result_t *res, const char *app_name, FILE *fp);
void sdr_dump_otdoa_json(const sdr_run_result_t *res, const char *app_name, FILE *fp);

#endif /* SDR_SD_H_ */
