/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Shared dual-OTA NVS job contract between ota_0 (Watcher VUI / bench host) and ota_1 (piranesi-sdr). */
#ifndef SDR_SWAP_NVS_H_
#define SDR_SWAP_NVS_H_

#include <stdint.h>

#define SDR_SWAP_NS          "sdr_swap"
#define SDR_SWAP_JOB_MAGIC   0x53445231U /* "SDR1" */

#define SDR_KEY_JOB_MAGIC    "job_magic"   /* u32 */
#define SDR_KEY_MODE         "mode"        /* u8  */
#define SDR_KEY_DURATION_S   "duration_s"  /* u16 */
#define SDR_KEY_BAND         "band"        /* u16 */
#define SDR_KEY_SEQ          "seq"         /* u32 */
#define SDR_KEY_LAST_JSON    "last_json"   /* str, <= 1024 B */
#define SDR_KEY_BENCH_STEP   "bench_step"  /* u8, used only by bench_ota0 */
#define SDR_KEY_XTAL_PPB     "xtal_ppb"    /* i32, persisted LTE-disciplined XTAL offset */

#define SDR_MIN_DURATION_S   5U
#define SDR_MAX_DURATION_S   120U
#define SDR_DEF_DURATION_S   20U
#define SDR_USB_IDLE_S       120U
#define SDR_LAST_JSON_MAX    1024U

enum sdr_swap_mode {
	SDR_MODE_SELFTEST    = 0,
	SDR_MODE_LORA24_ELRS = 1,
	SDR_MODE_LORA24_LORA = 2,
	SDR_MODE_LORA24_ALL  = 3,
	SDR_MODE_NR_SCAN     = 4,
	SDR_MODE_ALL         = 5,
	SDR_MODE_USB         = 6,
	SDR_MODE_FAULT_ABORT = 99,
};

#endif /* SDR_SWAP_NVS_H_ */
