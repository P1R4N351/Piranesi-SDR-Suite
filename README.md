# Piranesi-SDR-Suite

Receive-only dual-OTA ESP32-S3 SDR suite combining **six complete modemless RF pipelines** plus an **810 MHz live spectrum analyzer (`1842–2651 MHz`)** in a single `320 KiB` fail-safe binary with an NVS job contract (`sdr_swap`), automatic slot return, hard watchdog timer, and interactive USB/UART CLI.

> See **[SHOWCASE.md](SHOWCASE.md)** for full live hardware measurements, 300-DPI spectrum & verification figures, honest nulls, and the `24.0 MHz` internal clock harmonic discovery.

![810 MHz Live RF Spectrum from a Bare ESP32-S3](docs/figures/fig1_810mhz_esp32s3_spectrum.png)

## Integrated Frontiers (`v3.0.0`, all receive-only)

1. **810 MHz Calibrated Wideband Spectrum Survey (`spectrum` / `all` `band=2,7`)** — 2 MHz step, 15-segment 1024-pt Hann Welch PSD, per-segment DC mean removal, DC-notched inner `±1 MHz` (`122` bins), fixed manual RX gain `50` (fallback `40`), top-6 peaks (`≥ 6 MHz` separation), quantized `0.4 dB` hex packed into `last_json` (`< 1024 B`).
2. **5G NR SSB/MIB + SIB1 (`nr_scan`)** — Power-ranked GSCN order, exact-kHz LO tuning (`esp_sdr_set_freq_khz`), 22-burst cycle-locked 20 ms PSS capture (`sdr_os_init()` + `sdr_cycles64()`), PBCH/MIB Polar SC + CRC24C, and live CORESET#0 → Type0-PDCCH (Polar) → PDSCH (LDPC BG2) → ASN.1 UPER SIB1 decoding across `n2`, `n7`, `n25`, `n38`, `n41`, and `n66` (`<= 2651 MHz`).
3. **2.4 GHz LoRa / ExpressLRS (`lora24_*`)** — 3-bank gapless 16 MS/s CSS demodulator (`46,080` samples/capture) across 10 center frequencies × 8 IF channels.
4. **DJI OcuSync / DroneID (`droneid`)** — 10 MHz OFDM receiver with iterative Max-Log-MAP BCJR LTE Turbo decoding (`7,200/7,200` exact OTA DJI Mini 2 bits; `0/20` Chase → `18/20` rescued).
5. **nRF24 ESB / Logitech Unifying / ANT+ (`shockburst`)** — Wideband 16 MS/s GFSK receiver (1/2 Mbps ESB, 2 Mbps Unifying, 1 Mbps ANT+ @ `2457 MHz`).
6. **CCSDS 131.0-B-4 S-Band (`sband`)** — BPSK `r=1/2 K=7` Viterbi spacecraft telemetry receiver across `2200–2290 MHz` and `2400–2450 MHz`.
7. **NASA DSN S-Band (`dsn`, `v1.1`)** — Per-segment DC-removed, `±47 kHz` DC-notched 1024-pt Hann FFT residual-carrier detector across `2290–2300 MHz` plus 9-spacecraft catalog (with standalone `RS(255,223)` dual-basis PCM/PSK/PM DSP).

## Receive-Only Enforcement

A post-build check (`no_tx.cmake`) runs `nm` against `piranesi-sdr.elf` and fails the build if any `esp_sdr_dac_*` or `esp_sdr_tx_*` symbol is linked.

## Dual-OTA Safety Contract (`main/sdr_swap_nvs.h`)

- NVS namespace: `sdr_swap` (zero host VUI reflash required across v1.0.0 → v3.0.0).
- On boot, `piranesi-sdr` calls `sdr_os_init()` and `esp_ota_set_boot_partition` targeting the opposite OTA slot **before** reading the job or touching radio hardware.
- `job_magic` (`0x53445231`, `"SDR1"`) is immediately disarmed to `0` so any crash, abort, or watchdog reset returns cleanly to the host firmware.
- `seq` is echoed into `last_json` (`<= 1024 B`); the host detects `expected_seq > last_seq` and trips the circuit breaker.
- Hard `esp_timer` watchdog (`duration_s + 5 s`) guarantees return even if a capture stalls.

### `mode` / `band` Dispatch (`v3.0.0`, compatible with `{0, 2, 7, 41, 66}` allowlist)

| `mode` | `band` | Action |
|---|---|---|
| `selftest` (0) | any allowed | Radio init + IQ variance check |
| `lora24_elrs` / `lora24_lora` / `lora24_all` (1–3) | any allowed | 2.4 GHz LoRa / ELRS sweep |
| `nr_scan` (4) | `2`, `7`, `41`, `66` | Power-ranked exact-kHz cycle-locked 20 ms 5G NR SSB/MIB + SIB1 (`<= 2651 MHz`) |
| `all` (5) | `0` | Combined 6-frontier sweep (equal time slices) |
| `all` (5) | `2` | **Spectrum Low** (`1842–2246 MHz`, 2 MHz step, 203 pts) |
| `all` (5) | `7` | **Spectrum High** (`2247–2651 MHz`, 2 MHz step, 203 pts) |
| `all` (5) | `41` | **`NoDSN` v1.1** (DC-notched `2290–2300 MHz` + 9-spacecraft catalog) |
| `all` (5) | `66` | `NoDroneID` + `NoShockBurst` + `NoSBand` (equal slices) |
| `usb` (6) | any allowed | Interactive USB/UART CLI (120 s idle auto-return) |
| `fault_abort` (99) | any allowed | Deliberate `abort()` recovery / circuit-breaker test |

USB CLI commands:

```text
help | status | selftest | spectrum <f0> <f1> [step] | lora24 [elrs|lora|all]
dwell <mhz> <if> <bw> <sf> [s] | nr_scan [band] | droneid | shockburst | sband | dsn
corr <ppb> | stay | return
```

## Build & Prebuilt `v3.0.0` Binaries (ESP-IDF v6.1.1)

```sh
source /path/to/esp-idf-v6.1.1/export.sh

# SenseCAP Watcher (32 MB flash, 6 MiB dual-OTA)
idf.py -B build-watcher -DSDR_BOARD=sensecap-watcher -DIDF_TARGET=esp32s3 build

# M5StickS3 (8 MB flash, 3 MiB dual-OTA)
idf.py -B build-sticks3 -DSDR_BOARD=m5sticks3 -DIDF_TARGET=esp32s3 build
```

| Target | Binary Size | OTA Free | SHA-256 | `no_tx.cmake` |
|---|---:|---:|---|---|
| SenseCAP Watcher | `327,872 B` (`0x500c0`) | `95%` | `0648ca0fac9b59ff227bc914fff3a9fa08886310f6397776165dc080116ae189` | `PASS` |
| M5StickS3 | `327,664 B` (`0x4fff0`) | `90%` | `8f5f24912d4617c12f0b0185bcabad4bcfa606e5d87d573e5cee3ed0f890c879` | `PASS` |

## Standalone Repos & Upstream PRs

- [`P1R4N351/NoLoRa-2.4`](https://github.com/P1R4N351/NoLoRa-2.4)
- [`P1R4N351/NoDroneID`](https://github.com/P1R4N351/NoDroneID)
- [`P1R4N351/NoShockBurst`](https://github.com/P1R4N351/NoShockBurst)
- [`P1R4N351/NoSBand`](https://github.com/P1R4N351/NoSBand)
- [`P1R4N351/NoDSN`](https://github.com/P1R4N351/NoDSN)
- [`jonathanmuller/NoModem#71`](https://github.com/jonathanmuller/NoModem/pull/71) (5G NR SIB1)
- [`BruceDevices/firmware#3268`](https://github.com/BruceDevices/firmware/pull/3268) (Bruce SDR apps)

## Known Operational Notes

- Always verify `last_stage_ok: true` and an exact `last_stage_sha256` match after staging before invoking `self.sdr.run`.
- Even with `NoDSN` v1.1's `±47 kHz` zero-IF DC notch (`-8.2 dB` indoor SNR drop), unshielded ESP32-S3 boards emit an internal `24.0 MHz` harmonic comb (`2280 MHz = 95×24 = 57×40 MHz XTAL`); harmonic blanking and baseline subtraction are required for S-band carrier hunting.

## License

AGPL-3.0-or-later
