# Piranesi-SDR-Suite

Receive-only dual-OTA ESP32-S3 SDR suite combining six modemless RF pipelines in a single fail-safe binary with an NVS job contract (`sdr_swap`), automatic slot return, hard watchdog timer, and interactive USB/UART CLI.

## Integrated Frontiers (v2.0.0, all receive-only)

1. **5G NR SSB/MIB (`nr_scan`)** — Two-pass staggered multi-burst capture (`2` bursts pass 0, `6` bursts spaced across 3 ms intervals pass 1) covering the 20 ms SSB period across bands `n2`, `n7`, `n25`, `n38`, `n41`, and `n66` (clamped `<= 2651 MHz` to stay inside the ESP32-S3 PLL envelope). Reports `best_pss`, `best_khz`, `best_pci`, `best_sfn`, `best_snr`, `best_cfo`, and CRC24C-verified `nr_mib` count in `last_json`.
2. **2.4 GHz LoRa / ExpressLRS (`lora24_*`)** — 3-bank gapless 16 MS/s CSS demodulator (`46,080` samples/capture) across 10 center frequencies × 8 IF channels.
3. **DJI OcuSync / DroneID (`droneid`)** — 10 MHz OFDM receiver with iterative Max-Log-MAP BCJR LTE Turbo decoding across `2406..2476 MHz`.
4. **nRF24 ESB / Logitech Unifying / ANT+ (`shockburst`)** — Wideband 16 MS/s GFSK receiver (1/2 Mbps ESB, 2 Mbps Unifying, 1 Mbps ANT+ @ `2457 MHz`).
5. **CCSDS 131.0-B-4 S-Band (`sband`)** — BPSK `r=1/2 K=7` Viterbi spacecraft telemetry receiver across `2200–2290 MHz` and `2400–2450 MHz`.
6. **NASA DSN S-Band (`dsn`)** — Residual-carrier 1024-pt Hann FFT detector across `2290–2300 MHz` plus spacecraft catalog frequencies (and standalone `RS(255,223)` dual-basis PCM/PSK/PM DSP).

## Receive-Only Enforcement

A post-build check (`no_tx.cmake`) runs `nm` against `piranesi-sdr.elf` and fails the build if any `esp_sdr_dac_*` or `esp_sdr_tx_*` symbol is linked.

## Dual-OTA Safety Contract (`main/sdr_swap_nvs.h`)

- NVS namespace: `sdr_swap` (100% compatible between v1.0.0 and v2.0.0).
- On line 1 of boot, `piranesi-sdr` calls `esp_ota_set_boot_partition` targeting the opposite OTA slot **before** reading the job or touching radio hardware.
- `job_magic` (`0x53445231`, `"SDR1"`) is immediately disarmed to `0` so any crash, abort, or watchdog reset returns cleanly to the host firmware.
- `seq` is echoed into `last_json` (<= 1024 B) on completion; the host detects `expected_seq > last_seq` and trips the circuit breaker to halt automatic swaps.
- A hard `esp_timer` watchdog (`duration_s + 5 s`) guarantees return even if a capture stalls.

### `mode` / `band` Dispatch

| `mode` | `band` | Action |
|---|---|---|
| `selftest` (0) | — | Radio init + IQ variance check |
| `lora24_elrs` / `lora24_lora` / `lora24_all` (1–3) | — | 2.4 GHz LoRa / ELRS sweep |
| `nr_scan` (4) | `2`, `7`, `25`, `38`, `41`, `66` | Multi-burst 5G NR SSB/MIB sweep (`<= 2651 MHz`) |
| `all` (5) | `0` | Combined 6-frontier sweep (equal time slices) |
| `all` (5) | `1` | `NoDroneID` (DJI 2.4 GHz Turbo BCJR) |
| `all` (5) | `2` | `NoShockBurst` (ESB 1M/2M, Unifying, ANT+) |
| `all` (5) | `3` | `NoSBand` (CCSDS S-Band + AMSAT) |
| `all` (5) | `4` | `NoDSN` (2290–2300 MHz + catalog carrier scan) |
| `usb` (6) | — | Interactive USB/UART CLI (120 s idle auto-return) |
| `fault_abort` (99) | — | Deliberate `abort()` recovery / circuit-breaker test |

USB CLI commands:

```text
help | status | selftest | lora24 [elrs|lora|all] | dwell <mhz> <if> <bw> <sf> [s]
nr_scan [band] | droneid | shockburst | sband | dsn | corr <ppb> | stay | return
```

## Build (ESP-IDF v6.1.1)

```sh
source /path/to/esp-idf-v6.1.1/export.sh

# SenseCAP Watcher (32 MB flash, 6 MiB dual-OTA)
idf.py -B build-watcher -DSDR_BOARD=sensecap-watcher -DIDF_TARGET=esp32s3 build

# M5StickS3 (8 MB flash, 3 MiB dual-OTA)
idf.py -B build-sticks3 -DSDR_BOARD=m5sticks3 -DIDF_TARGET=esp32s3 build
```

Verified `v2.0.0` `build-watcher/piranesi-sdr.bin`:
- Size: `299,936` B (`0x493a0`, 95% free in 6 MiB slot)
- SHA-256: `5dfbe6788cb3cc011a20178a3f43b67bcae25abf888932b2e8bd150c92700e64`
- `no_tx.cmake`: `PASS`

## Verified Hardware Results

### SenseCAP Watcher (Dual-OTA, 6th Floor Indoors Beneath Rooftop Cell Site)

All 8 sequential swaps returned automatically to the host firmware with `last_seq == expected_seq` and `cb_tripped == false`.

| `seq` | Version | Mode / Band | Dwell (ms) | Captures | Observed Result |
|---:|---|---|---:|---|---|
| 1 | `1.0.0` | `lora24_all` | 16,536 | `l24_caps=1` | `l24_pkts=0`, `reason=done` |
| 2 | `1.0.0` | `nr_scan` `n66` | 20,317 | `nr_pts=216` | `nr_cells=0` (single 1 ms burst/GSCN baseline) |
| 3 | `2.0.0` | `nr_scan` `n66` | 60,002 | `nr_pts=725` | `nr_cells=1`, `nr_mib=1`, `2120.450 MHz` (GSCN `5304`), `PCI=918`, `SFN=286`, `PSS=0.196`, `SNR=-5.9 dB`, `CFO=+464,125 Hz` (`+14.1 kHz` / `+6.7 ppm` residual) — **uncorroborated** (see `seq=7`) |
| 4 | `2.0.0` | `nr_scan` `n2` | 60,073 | `nr_pts=730` | Null — `nr_cells=0`, `best_pss=0.107` @ `1959.650 MHz` |
| 5 | `2.0.0` | `nr_scan` `n41` | 60,027 | `nr_pts=329` | Null — `nr_cells=0`, `best_pss=0.112` @ `2510.550 MHz` |
| 6 | `2.0.0` | `all` `band=0` | 120,025 | `l24=1`, `did=49`, `sb=84`, `sband=6`, `dsn=20`, `nr=461` | `l24_pkts=0`, `did_hits=0`, `sb_hits=0`, `sband_hits=0`, `nr_cells=0` (`best_pss=0.106` @ `2186.450 MHz`); `dsn_hits=20/20` (`31.9 dB` @ `2245 MHz`) — **artifact** (see below) |
| 7 | `2.0.0` | `nr_scan` `n66` (repeat) | 120,058 | `nr_pts=1495` | Null — `nr_cells=0`, `best_pss=0.120` @ `2114.550 MHz` (did not repeat `PCI=918`) |
| 8 | `2.0.0` | `nr_scan` `n7` | 45,035 | `nr_pts=539` | Null — `nr_cells=0`, `best_pss=0.129` @ `2642.550 MHz` |

#### Scientific Notes on `seq=3` and `seq=6`

- **`seq=3` (`n66`, `PCI=918`, `SFN=286`) is uncorroborated:** `seq=7` spent 2× the dwell (`1,495` bursts across `n66`) without repeating `PCI=918` at `2120.450 MHz`. It is therefore reported as either a marginal indoor fading catch (`PSS=0.196` was `1.63×` above `seq=7`'s `0.120` peak) or a rare CRC24C false positive (~`10^-3` across ~`17,400` hypotheses).
- **`seq=6` `NoDSN` `20/20` hits are an instrument artifact:** `dsn_carrier_scan_16m` in `main/dsn/dsn_phy.c` scans all FFT bins `k=0..1023` with no zero-IF DC-bin notch and no DC-mean subtraction, so raw ESP32-S3 IQ DC offset / LO leakage trips every frequency above the `12 dB` threshold. These are not spacecraft detections.

### M5StickS3 (8 MB flash, 3 MiB dual-OTA) — 5-Test Bench Proof (`v1.0.0`)

| Test | Scenario | Observed Result |
|---:|---|---|
| 1 | Timed `lora24_all` (`seq=1`, `dur=12s`) | PASS — `wifi_aps` 33 → 33, `elapsed_ms=13767`, `l24_caps=1`, `l24_pkts=0`, `reason="done"` |
| 2 | Timed `nr_scan` `n7` (`seq=2`, `dur=12s`) | PASS — `wifi_aps=34`, `elapsed_ms=12009`, `nr_pts=120`, `nr_cells=0`, `reason="done"` |
| 3 | Panic/abort recovery (`fault_abort`, `seq=3`) | PASS — `abort()` → `rst:0xc (RTC_SW_CPU_RST)` → clean recovery into `ota_0`, `reset_reason=4`, `wifi_aps=37` |
| 4 | Circuit breaker | PASS — `CIRCUIT_BREAKER_TRIPPED expected_seq=3 got_seq=2 wifi_aps=37`, auto-swap halted |
| 5 | USB CLI (`mode=6`, `seq=4`) | PASS — `status`, `lora24 elrs` (`90.96s`, `caps=10 pkts=0`), `return` (`elapsed_ms=91815`, `reason="usb_return"`), `ota_0` `wifi_aps=33` |

## Known Operational Notes

- Always verify `last_stage_ok: true` and an exact `last_stage_sha256` match after staging before invoking `self.sdr.run` (a partial write can populate the inactive partition's app description header before failing).
- Adding a DC-bin notch (`|k| <= 2`) and mean subtraction to `dsn_carrier_scan_16m` is required before using `NoDSN` carrier counts as RF detections.

## License

AGPL-3.0-or-later
