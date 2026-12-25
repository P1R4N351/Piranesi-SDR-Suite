# Piranesi-SDR-Suite

Receive-only dual-OTA ESP32-S3 SDR application combining 2.4 GHz LoRa/ELRS capture (`lora24`) and 5G NR SSB/MIB scanning (`nr_scan`) with a fail-safe NVS job contract (`sdr_swap`) and interactive USB/UART CLI.

## Receive-Only Enforcement

A post-build check (`no_tx.cmake`) runs `nm` against `piranesi-sdr.elf` and fails the build if any `esp_sdr_dac_*` or `esp_sdr_tx_*` symbol is linked.

## Dual-OTA Safety Contract (`main/sdr_swap_nvs.h`)

- NVS namespace: `sdr_swap`
- On line 1 of boot, `piranesi-sdr` calls `esp_ota_set_boot_partition` targeting the opposite OTA slot (`ota_0` on Watcher/bench host) **before** reading the job or touching radio hardware.
- `job_magic` (`0x53445231`, `"SDR1"`) is immediately disarmed to `0` so any crash, abort, or watchdog reset returns cleanly to the host firmware.
- `seq` is echoed into `last_json` (<= 1024 B) on completion; the host detects `expected_seq > last_seq` and trips the circuit breaker to halt automatic swaps.
- A hard `esp_timer` watchdog (`duration_s + 5 s`) guarantees return even if a capture stalls.
- Interactive USB/UART CLI (`mode=6`, `usb`) supports `help | status | selftest | lora24 [elrs|lora|all] | dwell <mhz> <if_khz> <bw_khz> <sf> [secs] | nr_scan [band] | corr <ppb> | stay | return` with a 120 s idle auto-return timer.

## Build (ESP-IDF v6.1.1)

```sh
source /path/to/esp-idf-v6.1.1/export.sh

# SenseCAP Watcher (32 MB flash, 6 MiB dual-OTA)
idf.py -B build-watcher -DSDR_BOARD=sensecap-watcher -DSDKCONFIG=build-watcher/sdkconfig reconfigure build

# M5StickS3 (8 MB flash, 3 MiB dual-OTA)
idf.py -B build-sticks3 -DSDR_BOARD=m5sticks3 -DSDKCONFIG=build-sticks3/sdkconfig reconfigure build
```

Verified `build-watcher/piranesi-sdr.bin`:
- Size: `270,320` B (`0x41ff0`, 96% free in 6 MiB slot)
- SHA-256: `5cc757e204d8be84ab6025db7d12c0d9ba379cc092daaad6a96c814a1b7af335`
- Kconfig unknown-symbol warnings: `0` (after fixing `CONFIG_ESPTOOLPY_FLASH_MODE_AUTO_DETECT`)
- `no_tx.cmake`: `PASS`

## Verified Hardware Results

### M5StickS3 (8 MB flash, 3 MiB dual-OTA) — 5-Test Bench Proof

| Test | Scenario | Observed Result |
|------|----------|-----------------|
| 1 | Timed `lora24_all` (`seq=1`, `dur=12s`) | PASS — `wifi_aps` 33 → 33, `elapsed_ms=13767`, `l24_caps=1`, `l24_pkts=0`, `reason="done"` |
| 2 | Timed `nr_scan` n7 (`seq=2`, `dur=12s`) | PASS — `wifi_aps=34`, `elapsed_ms=12009`, `nr_pts=120`, `nr_cells=0`, `reason="done"` |
| 3 | Panic/abort recovery (`fault_abort`, `seq=3`) | PASS — `abort()` → `rst:0xc (RTC_SW_CPU_RST)` → clean recovery into `ota_0`, `reset_reason=4`, `wifi_aps=37` |
| 4 | Circuit breaker | PASS — `CIRCUIT_BREAKER_TRIPPED expected_seq=3 got_seq=2 wifi_aps=37`, auto-swap halted |
| 5 | USB CLI (`mode=6`, `seq=4`) | PASS — `status`, `lora24 elrs` (all 10 centers in `90.96s`, `caps=10 pkts=0`), `return` (`elapsed_ms=91815`, `reason="usb_return"`), `ota_0` `wifi_aps=33` |

### SenseCAP Watcher (Watcher VUI `2.11.26`, 6 MiB dual-OTA)

- Watcher VUI `2.11.26` (`4,128,176` B, SHA-256 `8c097ac975fe7d6873957112c5b3f1ccd7fea0acf72fc0b6387c2a3b93ea81b2`) deployed over session stream OTA.
- `self.sdr.stage` (`stage_only: true`) streamed `piranesi-sdr.bin` (`270,320` B) into inactive `ota_0` without changing boot partition or rebooting (`uptime_s` 374 → 393, `last_stage_ok: true`, `last_stage_sha256: 5cc757e204d8be84ab6025db7d12c0d9ba379cc092daaad6a96c814a1b7af335`).
- Live timed swap (`self.sdr.run`, `mode="lora24_all"`, `duration_s=15`, `band=7`):
  - Automatically swapped `ota_1` (`xiaozhi 2.11.26`) → `ota_0` (`piranesi-sdr 1.0.0`), captured, rebooted back into `ota_1`, and reconnected to the Watcher bridge.
  - `expected_seq=1`, `last_seq=1`, `cb_tripped=false`
  - `last_json`: `{"ok":true,"seq":1,"mode":"lora24_all","elapsed_ms":16536,"l24_caps":1,"l24_pkts":0,"l24_chirps":0,"nr_pts":0,"nr_cells":0,"usb":false,"reason":"done"}`

## Known Operational Notes

- In USB CLI mode (`deadline=0`), `lora24 elrs` sweeps all 10 centers × 8 IFs and takes ~91 s on ESP32-S3.
- In Watcher VUI `2.11.26`, `sdr_ready` is derived from `esp_ota_get_partition_description()` on the inactive slot; always check `last_stage_ok` and `last_stage_sha256` after staging before invoking `self.sdr.run` (a partial write can populate the header before failing).

## License

AGPL-3.0-or-later
