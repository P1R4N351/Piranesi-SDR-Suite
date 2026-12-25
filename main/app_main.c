/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Piranesi-SDR-Suite entry point: fail-safe dual-OTA auto-return, NVS job dispatch,
 * hard watchdog timer, autonomous RX collection, and interactive USB/UART CLI. */
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_sdr/esp_sdr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "sdr_runner.h"
#include "sdr_swap_nvs.h"

#define CMD_MAX 96

static sdr_run_result_t g_res;
static bool g_stay_mode;
static esp_timer_handle_t g_wd_timer;
static const esp_partition_t *g_return_part;

static void write_result_nvs(const sdr_run_result_t *res)
{
	char json[SDR_LAST_JSON_MAX];
	sdr_format_result_json(res, json, (int)sizeof(json));
	nvs_handle_t h;
	if (nvs_open(SDR_SWAP_NS, NVS_READWRITE, &h) == ESP_OK) {
		(void)nvs_set_str(h, SDR_KEY_LAST_JSON, json);
		(void)nvs_commit(h);
		nvs_close(h);
	}
	printf("[SDR] result=%s\n", json);
	(void)fflush(stdout);
}

static void hard_timer_cb(void *arg)
{
	(void)arg;
	printf("[SDR] HARD TIMER EXPIRED -> returning\n");
	if (g_res.reason[0] == '\0') {
		strncpy(g_res.reason, "hard_timer", sizeof(g_res.reason) - 1);
	}
	write_result_nvs(&g_res);
	if (g_return_part) {
		(void)esp_ota_set_boot_partition(g_return_part);
	}
	esp_restart();
}

static void arm_hard_timer(uint32_t secs)
{
	if (!g_wd_timer) {
		const esp_timer_create_args_t args = {
			.callback = hard_timer_cb,
			.name = "sdr_wd",
		};
		if (esp_timer_create(&args, &g_wd_timer) != ESP_OK) return;
	}
	(void)esp_timer_stop(g_wd_timer);
	(void)esp_timer_start_once(g_wd_timer, (uint64_t)secs * 1000000ULL);
}

static void init_nvs_and_arm_return(const esp_partition_t **running_out)
{
	esp_err_t err = nvs_flash_init();
	if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		(void)nvs_flash_erase();
		(void)nvs_flash_init();
	}
	const esp_partition_t *running = esp_ota_get_running_partition();
	g_return_part = esp_ota_get_next_update_partition(running);
	if (g_return_part) {
		const esp_err_t rc = esp_ota_set_boot_partition(g_return_part);
		printf("[SDR] armed auto-return -> %s (rc=%d)\n", g_return_part->label, (int)rc);
	}
	if (running_out) *running_out = running;
}

static void load_and_disarm_job(uint8_t *mode_out, uint16_t *dur_out, uint16_t *band_out,
				uint32_t *seq_out)
{
	uint32_t magic = 0, seq = 0;
	uint8_t mode = SDR_MODE_USB;
	uint16_t dur = SDR_DEF_DURATION_S, band = 7u;
	nvs_handle_t h;
	if (nvs_open(SDR_SWAP_NS, NVS_READWRITE, &h) == ESP_OK) {
		(void)nvs_get_u32(h, SDR_KEY_JOB_MAGIC, &magic);
		if (magic == SDR_SWAP_JOB_MAGIC) {
			(void)nvs_get_u8(h, SDR_KEY_MODE, &mode);
			(void)nvs_get_u16(h, SDR_KEY_DURATION_S, &dur);
			(void)nvs_get_u16(h, SDR_KEY_BAND, &band);
			(void)nvs_get_u32(h, SDR_KEY_SEQ, &seq);
			(void)nvs_set_u32(h, SDR_KEY_JOB_MAGIC, 0u);
			(void)nvs_commit(h);
		}
		nvs_close(h);
	}
	if (dur < SDR_MIN_DURATION_S) dur = SDR_MIN_DURATION_S;
	if (dur > SDR_MAX_DURATION_S) dur = SDR_MAX_DURATION_S;
	*mode_out = mode;
	*dur_out = dur;
	*band_out = band;
	*seq_out = seq;
}

static bool poll_usb_trigger(int wait_ms)
{
	const int64_t end = esp_timer_get_time() + (int64_t)wait_ms * 1000LL;
	for (int i = 0; i < 400 && esp_timer_get_time() < end; i++) {
		const int ch = getchar();
		if (ch != EOF) return true;
		vTaskDelay(pdMS_TO_TICKS(10));
	}
	return false;
}

static void read_line_with_idle(char *buf, size_t max_len)
{
	size_t pos = 0;
	int64_t last_rx = esp_timer_get_time();
	while (pos + 1u < max_len) {
		const int ch = getchar();
		if (ch == EOF) {
			if (!g_stay_mode && (esp_timer_get_time() - last_rx) > (int64_t)SDR_USB_IDLE_S * 1000000LL) {
				printf("\n[SDR] USB idle timeout -> returning\n");
				strncpy(g_res.reason, "usb_idle", sizeof(g_res.reason) - 1);
				write_result_nvs(&g_res);
				vTaskDelay(pdMS_TO_TICKS(100));
				esp_restart();
			}
			vTaskDelay(pdMS_TO_TICKS(10));
			continue;
		}
		last_rx = esp_timer_get_time();
		if (ch == '\r' || ch == '\n') {
			if (pos > 0u) {
				putchar('\n');
				break;
			}
			continue;
		}
		if (ch == 0x08 || ch == 0x7f) {
			if (pos > 0u) pos--;
			continue;
		}
		buf[pos++] = (char)ch;
		putchar(ch);
		(void)fflush(stdout);
	}
	buf[pos] = '\0';
}

static bool dispatch_cli(char *line)
{
	char *arg = strchr(line, ' ');
	if (arg) {
		*arg++ = '\0';
		while (*arg == ' ') arg++;
	}
	if (line[0] == '\0' || strcmp(line, "help") == 0) {
		printf("Commands: help | status | selftest | lora24 [elrs|lora|all] | dwell <mhz> <if_khz> <bw_khz> <sf> [secs] | nr_scan [band] | corr <ppb> | stay | return\n");
	} else if (strcmp(line, "status") == 0) {
		printf("[STATUS] ready=%d freq=%" PRIu32 " MHz corr=%" PRId32 " ppb stay=%d l24_caps=%" PRIu32 " l24_pkts=%" PRIu32 " nr_pts=%" PRIu32 " nr_cells=%" PRIu32 "\n",
		       esp_sdr_ready ? 1 : 0, esp_sdr_get_freq(), esp_sdr_get_freq_corr_ppb(),
		       g_stay_mode ? 1 : 0, g_res.l24_caps, g_res.l24_pkts, g_res.nr_pts, g_res.nr_cells);
	} else if (strcmp(line, "selftest") == 0) {
		sdr_run_selftest(&g_res);
	} else if (strcmp(line, "lora24") == 0) {
		uint8_t m = SDR_MODE_LORA24_ALL;
		if (arg && strcmp(arg, "elrs") == 0) m = SDR_MODE_LORA24_ELRS;
		else if (arg && strcmp(arg, "lora") == 0) m = SDR_MODE_LORA24_LORA;
		sdr_run_lora24(m, 0, &g_res);
	} else if (strcmp(line, "dwell") == 0 && arg) {
		uint32_t mhz = 0; int32_t ifk = 0; int bw = 812, sf = 5, secs = 5;
		if (sscanf(arg, "%" PRIu32 " %" PRId32 " %d %d %d", &mhz, &ifk, &bw, &sf, &secs) >= 4) {
			if (secs < 1) secs = 1;
			if (secs > 120) secs = 120;
			sdr_run_lora24_dwell(mhz, ifk, bw, sf, secs, &g_res);
		} else {
			printf("usage: dwell <mhz> <if_khz> <bw_khz> <sf> [secs]\n");
		}
	} else if (strcmp(line, "nr_scan") == 0) {
		const uint16_t b = (arg && arg[0]) ? (uint16_t)atoi(arg) : 7u;
		sdr_run_nr_scan(b, 0, &g_res);
	} else if (strcmp(line, "corr") == 0 && arg) {
		printf("[CORR] rc=%d ppb=%" PRId32 "\n",
		       esp_sdr_set_freq_corr_ppb((int32_t)strtol(arg, NULL, 10)),
		       esp_sdr_get_freq_corr_ppb());
	} else if (strcmp(line, "stay") == 0) {
		g_stay_mode = true;
		printf("[SDR] stay mode ON (idle auto-return disabled)\n");
	} else if (strcmp(line, "return") == 0) {
		strncpy(g_res.reason, "usb_return", sizeof(g_res.reason) - 1);
		return false;
	} else {
		printf("[ERR] unknown command: %s\n", line);
	}
	return true;
}

static void run_usb_cli(int64_t t_start)
{
	g_res.usb = true;
	g_res.ok = true;
	printf("[SDR] Entering USB CLI (idle auto-return in %us; type 'stay' to keep, 'return' to reboot back)\n",
	       (unsigned)SDR_USB_IDLE_S);
	char line[CMD_MAX];
	for (uint32_t i = 0; i < 100000u; i++) {
		printf("> ");
		(void)fflush(stdout);
		read_line_with_idle(line, sizeof(line));
		if (!dispatch_cli(line)) break;
	}
	g_res.elapsed_ms = (uint32_t)((esp_timer_get_time() - t_start) / 1000);
	write_result_nvs(&g_res);
	vTaskDelay(pdMS_TO_TICKS(100));
	esp_restart();
}

static void run_autonomous(uint8_t mode, uint16_t dur_s, uint16_t band, int64_t t_start)
{
	if (mode == SDR_MODE_FAULT_ABORT) {
		printf("[SDR] fault_abort requested -> calling abort()\n");
		(void)fflush(stdout);
		vTaskDelay(pdMS_TO_TICKS(100));
		abort();
	}
	arm_hard_timer((uint32_t)dur_s + 5u);
	const int64_t deadline = t_start + (int64_t)dur_s * 1000000LL;
	if (mode == SDR_MODE_SELFTEST) {
		sdr_run_selftest(&g_res);
	} else if (mode == SDR_MODE_LORA24_ELRS || mode == SDR_MODE_LORA24_LORA || mode == SDR_MODE_LORA24_ALL) {
		sdr_run_lora24(mode, deadline, &g_res);
	} else if (mode == SDR_MODE_NR_SCAN) {
		sdr_run_nr_scan(band, deadline, &g_res);
	} else if (mode == SDR_MODE_ALL) {
		const int64_t mid = t_start + (int64_t)(dur_s / 2u) * 1000000LL;
		sdr_run_lora24(SDR_MODE_LORA24_ALL, mid, &g_res);
		sdr_run_nr_scan(band, deadline, &g_res);
	}
	if (g_res.reason[0] == '\0') {
		strncpy(g_res.reason, "done", sizeof(g_res.reason) - 1);
	}
	g_res.elapsed_ms = (uint32_t)((esp_timer_get_time() - t_start) / 1000);
	write_result_nvs(&g_res);
	vTaskDelay(pdMS_TO_TICKS(100));
	esp_restart();
}

void app_main(void)
{
	const int64_t t_start = esp_timer_get_time();
	const esp_partition_t *running = NULL;
	init_nvs_and_arm_return(&running);

	uint8_t mode = SDR_MODE_USB;
	uint16_t dur_s = SDR_DEF_DURATION_S, band = 7u;
	uint32_t seq = 0u;
	load_and_disarm_job(&mode, &dur_s, &band, &seq);

	memset(&g_res, 0, sizeof(g_res));
	g_res.seq = seq;
	g_res.mode = mode;

	printf("\n[SDR] piranesi-sdr v1.0.0 | slot=%s return=%s | mode=%s(%" PRIu8 ") seq=%" PRIu32 " dur=%us\n",
	       running ? running->label : "?", g_return_part ? g_return_part->label : "?",
	       sdr_mode_name(mode), mode, seq, (unsigned)dur_s);
	printf("[SDR] press ENTER or 'u' in 2s for USB CLI\n");
	(void)fflush(stdout);

	if (mode == SDR_MODE_USB || (mode != SDR_MODE_FAULT_ABORT && poll_usb_trigger(2000))) {
		run_usb_cli(t_start);
		return;
	}
	run_autonomous(mode, dur_s, band, t_start);
}
