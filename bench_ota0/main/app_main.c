/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Minimal ota_0 bench host for proving Piranesi-SDR-Suite dual-OTA timed swaps,
 * post-SDR Wi-Fi recovery, panic/abort auto-return, and USB CLI mode on M5StickS3. */
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "sdr_swap_nvs.h"

static uint16_t run_wifi_scan(void)
{
	(void)esp_netif_init();
	(void)esp_event_loop_create_default();
	(void)esp_netif_create_default_wifi_sta();
	wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
	if (esp_wifi_init(&cfg) != ESP_OK) return 0;
	if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) return 0;
	if (esp_wifi_start() != ESP_OK) return 0;
	wifi_scan_config_t scfg = { .show_hidden = true };
	if (esp_wifi_scan_start(&scfg, true) != ESP_OK) return 0;
	uint16_t count = 0;
	(void)esp_wifi_scan_get_ap_num(&count);
	return count;
}

static void read_nvs_state(uint8_t *step_out, char *json_out, size_t json_sz)
{
	*step_out = 0;
	json_out[0] = '\0';
	nvs_handle_t h;
	if (nvs_open(SDR_SWAP_NS, NVS_READONLY, &h) == ESP_OK) {
		(void)nvs_get_u8(h, SDR_KEY_BENCH_STEP, step_out);
		size_t sz = json_sz;
		if (nvs_get_str(h, SDR_KEY_LAST_JSON, json_out, &sz) != ESP_OK) {
			json_out[0] = '\0';
		}
		nvs_close(h);
	}
}

static uint32_t parse_seq(const char *json)
{
	const char *p = strstr(json, "\"seq\":");
	if (!p) return 0;
	return (uint32_t)strtoul(p + 6, NULL, 10);
}

static void arm_and_swap(uint8_t next_step, uint32_t seq, uint8_t mode, uint16_t band, uint16_t dur_s)
{
	const esp_partition_t *ota1 = esp_partition_find_first(
		ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, NULL);
	if (!ota1) {
		printf("[BENCH_OTA0] ERROR: ota_1 missing\n");
		return;
	}
	nvs_handle_t h;
	if (nvs_open(SDR_SWAP_NS, NVS_READWRITE, &h) == ESP_OK) {
		(void)nvs_set_u8(h, SDR_KEY_BENCH_STEP, next_step);
		(void)nvs_set_u32(h, SDR_KEY_JOB_MAGIC, SDR_SWAP_JOB_MAGIC);
		(void)nvs_set_u8(h, SDR_KEY_MODE, mode);
		(void)nvs_set_u16(h, SDR_KEY_BAND, band);
		(void)nvs_set_u16(h, SDR_KEY_DURATION_S, dur_s);
		(void)nvs_set_u32(h, SDR_KEY_SEQ, seq);
		(void)nvs_commit(h);
		nvs_close(h);
	}
	const esp_err_t rc = esp_ota_set_boot_partition(ota1);
	printf("[BENCH_OTA0] swapping -> ota_1 (seq=%" PRIu32 " mode=%" PRIu8 " dur=%us rc=%d)\n",
	       seq, mode, (unsigned)dur_s, (int)rc);
	(void)fflush(stdout);
	vTaskDelay(pdMS_TO_TICKS(150));
	esp_restart();
}

static void run_cli(uint16_t wifi_aps, const char *last_json)
{
	char line[64];
	size_t pos = 0;
	printf("[BENCH_OTA0] CLI ready (commands: status | usb_test | reset_bench)\n> ");
	(void)fflush(stdout);
	for (uint32_t iter = 0; iter < 1000000u; iter++) {
		const int ch = getchar();
		if (ch == EOF) {
			vTaskDelay(pdMS_TO_TICKS(10));
			continue;
		}
		if (ch == '\r' || ch == '\n') {
			if (pos == 0) continue;
			line[pos] = '\0';
			pos = 0;
			putchar('\n');
			if (strcmp(line, "status") == 0) {
				printf("[BENCH_OTA0] wifi_aps=%u last_json=%s\n", (unsigned)wifi_aps, last_json);
			} else if (strcmp(line, "usb_test") == 0) {
				arm_and_swap(4, 4, SDR_MODE_USB, 0, 30);
			} else if (strcmp(line, "reset_bench") == 0) {
				nvs_handle_t h;
				if (nvs_open(SDR_SWAP_NS, NVS_READWRITE, &h) == ESP_OK) {
					(void)nvs_set_u8(h, SDR_KEY_BENCH_STEP, 0);
					(void)nvs_commit(h);
					nvs_close(h);
				}
				esp_restart();
			} else {
				printf("[BENCH_OTA0] unknown: %s\n", line);
			}
			printf("> ");
			(void)fflush(stdout);
		} else if (pos + 1 < sizeof(line)) {
			line[pos++] = (char)ch;
			putchar(ch);
			(void)fflush(stdout);
		}
	}
}

void app_main(void)
{
	(void)esp_ota_mark_app_valid_cancel_rollback();
	esp_err_t err = nvs_flash_init();
	if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		(void)nvs_flash_erase();
		(void)nvs_flash_init();
	}

	const esp_partition_t *running = esp_ota_get_running_partition();
	uint8_t step = 0;
	char last_json[SDR_LAST_JSON_MAX];
	read_nvs_state(&step, last_json, sizeof(last_json));
	const uint16_t wifi_aps = run_wifi_scan();
	const uint32_t last_seq = parse_seq(last_json);

	printf("\n[BENCH_OTA0] boot slot=%s step=%u reset_reason=%d wifi_aps=%u last_json=%s\n",
	       running ? running->label : "?", (unsigned)step, (int)esp_reset_reason(),
	       (unsigned)wifi_aps, last_json[0] ? last_json : "(none)");
	(void)fflush(stdout);

	if (step == 0) {
		vTaskDelay(pdMS_TO_TICKS(3000));
		arm_and_swap(1, 1, SDR_MODE_LORA24_ALL, 0, 12);
	} else if (step == 1) {
		printf("[BENCH_OTA0] VERIFY step=1 seq=%" PRIu32 " (expect 1) wifi_aps=%u\n",
		       last_seq, (unsigned)wifi_aps);
		vTaskDelay(pdMS_TO_TICKS(3000));
		arm_and_swap(2, 2, SDR_MODE_NR_SCAN, 7, 12);
	} else if (step == 2) {
		printf("[BENCH_OTA0] VERIFY step=2 seq=%" PRIu32 " (expect 2) wifi_aps=%u\n",
		       last_seq, (unsigned)wifi_aps);
		vTaskDelay(pdMS_TO_TICKS(3000));
		arm_and_swap(3, 3, SDR_MODE_FAULT_ABORT, 0, 10);
	} else if (step == 3) {
		printf("[BENCH_OTA0] CIRCUIT_BREAKER_TRIPPED expected_seq=3 got_seq=%" PRIu32 " wifi_aps=%u\n",
		       last_seq, (unsigned)wifi_aps);
		nvs_handle_t h;
		if (nvs_open(SDR_SWAP_NS, NVS_READWRITE, &h) == ESP_OK) {
			(void)nvs_set_u8(h, SDR_KEY_BENCH_STEP, 4);
			(void)nvs_commit(h);
			nvs_close(h);
		}
	}
	run_cli(wifi_aps, last_json);
}
