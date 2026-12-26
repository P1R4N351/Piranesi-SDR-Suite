/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Host unit tests + Delta #27 fault injections for sdr_sd_model.h. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../main/sdr_sd_model.h"

static void test_tca9555_latch_plan(void)
{
	uint16_t no = 0u, nd = 0u;
	/* Typical power-up state: all inputs (0xFFFF), outputs 0x0000. */
	sdr_tca9555_latch_plan(0x0000u, 0xFFFFu, &no, &nd);
	assert(no == 0x0500u);
	assert(nd == 0xFAFFu);
	assert((no & SDR_EXP_BIT_PWR_SYSTEM) != 0u);
	assert((no & SDR_EXP_BIT_PWR_SDCARD) != 0u);
	assert((nd & SDR_EXP_BIT_PWR_SYSTEM) == 0u);
	assert((nd & SDR_EXP_BIT_PWR_SDCARD) == 0u);

	/* Preserve all unrelated outputs and directions. */
	sdr_tca9555_latch_plan(0x4202u, 0xDF00u, &no, &nd);
	assert(no == 0x4702u);
	assert(nd == 0xDA00u);
	printf("[PASS] test_tca9555_latch_plan\n");
}

static void test_filenames(void)
{
	assert(sdr_sd_valid_app_name("piranesi-sdr.bin"));
	assert(sdr_sd_valid_app_name("piranesi-ble.bin"));
	assert(sdr_sd_valid_app_name("piranesi-radar.bin"));
	assert(!sdr_sd_valid_app_name(""));
	assert(!sdr_sd_valid_app_name(".hidden.bin"));
	assert(!sdr_sd_valid_app_name("../evil.bin"));
	assert(!sdr_sd_valid_app_name("a..b.bin"));
	assert(!sdr_sd_valid_app_name("dir/app.bin"));
	assert(!sdr_sd_valid_app_name("app.elf"));
	assert(!sdr_sd_valid_app_name(".bin"));
	assert(sdr_sd_valid_filename("seq_00034_ble.json", 3u, 64u));
	assert(!sdr_sd_valid_filename("seq/00034.json", 3u, 64u));
	printf("[PASS] test_filenames (12/12)\n");
}

static void test_json_finite(void)
{
	char b[32];
	(void)sdr_json_finite_or_null(b, sizeof(b), -12.34f, 1);
	assert(strcmp(b, "-12.3") == 0);
	(void)sdr_json_finite_or_null(b, sizeof(b), -INFINITY, 1);
	assert(strcmp(b, "null") == 0);
	(void)sdr_json_finite_or_null(b, sizeof(b), INFINITY, 1);
	assert(strcmp(b, "null") == 0);
	(void)sdr_json_finite_or_null(b, sizeof(b), NAN, 2);
	assert(strcmp(b, "null") == 0);
	assert(sdr_clamp_finite_db(-INFINITY) == -99.0f);
	assert(sdr_clamp_finite_db(INFINITY) == 99.0f);
	assert(sdr_clamp_finite_db(NAN) == -99.0f);
	assert(sdr_clamp_finite_db(12.5f) == 12.5f);
	printf("[PASS] test_json_finite\n");
}

static void test_canary_scanner(void)
{
	const char *pat = SDR_DUAL_OTA_CANARY;
	uint8_t buf[128];
	memset(buf, 0xAA, sizeof(buf));
	memcpy(buf + 55, pat, SDR_DUAL_OTA_CANARY_LEN);

	/* Split right across canary boundary. */
	sdr_canary_scan_t st;
	sdr_canary_init(&st);
	assert(!sdr_canary_feed(&st, buf, 70u));
	assert(sdr_canary_feed(&st, buf + 70u, sizeof(buf) - 70u));
	assert(st.found);

	/* Delta #27 fault: 1-byte mutation must fail. */
	buf[55 + 17] ^= 0x01u;
	sdr_canary_init(&st);
	assert(!sdr_canary_feed(&st, buf, sizeof(buf)));
	assert(!st.found);
	printf("[PASS] test_canary_scanner (boundary split + 1-byte fault)\n");
}

int main(void)
{
	test_tca9555_latch_plan();
	test_filenames();
	test_json_finite();
	test_canary_scanner();
	printf("ALL SDR_SD_MODEL TESTS PASSED\n");
	return 0;
}
