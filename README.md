# Piranesi-SDR-Suite

Receive-only dual-OTA ESP32-S3 SDR suite combining **nine complete modemless RF pipelines** — including **`NoBLE v1.0`** (first bare ESP32-S3 simultaneous `34-ch 80 MS/s` / `18-ch 40 MS/s` wideband BLE SDR & RF silicon fingerprinter), **`NoRadar v1.2` + `NoAperture`** (`40 MS/s` dual-illuminator passive cellular bistatic Range-Doppler radar with two-phase MTI + `80 MS/s` dual-carrier 1D CLEAN interferometer), **`NoChronos v1.1`** (5-MHz wideband FDD+TDD LTE + NVS atomic clock persistence), **`No802154 v1.0`** (simultaneous 6-channel `40 MS/s` / 3-channel `16 MS/s` Zigbee/Thread/Matter DSSS), and an **`810 MHz` live spectrum analyzer (`1842–2651 MHz`)** — in a single **`377.1 KiB`** (`386,128 B`) fail-safe binary with automatic OTA slot return, hard watchdog timer, and interactive USB/UART CLI.

> See **[SHOWCASE.md](SHOWCASE.md)** for full live hardware measurements across **34 dual-OTA auto-returns** (`33` clean completions, `1` pre-fix `v5 seq=26` CB catch, `0` CB trips on `v6.0.0`), **`89/89` live `80 MS/s` spans (`100.0%`)**, 6 publication-grade 300-DPI figures, live `NoBLE` wideband BLE captures (`45` CRC-24 1M, `2` blind data hops, `625 µs` `24.0 MHz` hop-pair), dual-illuminator `NoRadar` (`PCI=415` & `PCI=94`), `No802154` live 16-channel survey, and honest nulls (including `seq=33` `dual_lock=0`).

![810 MHz Live RF Spectrum, Rooftop LTE Clusters & NoBLE 2.4 GHz Span (v6.0.0)](docs/figures/fig1_810mhz_esp32s3_spectrum.png)

## Integrated Frontiers (`v6.0.0`, all receive-only)

1. **`NoBLE v1.0` (`lora24_lora` `band=41,66` / CLI `ble [41|66]`)** — Simultaneous 34-ch `80 MS/s` / 18-ch `40 MS/s` BLE `1M/2M` + blind GFSK data-hop SDR sniffer & `(CFO_ppm, mod_h)` RF silicon fingerprinter via 2×-oversampled WOLA polyphase DFT (`7,096 B`, `0 B` `.bss`, `256 B` stack; zero MACs, private AAs, or payloads). Live `seq=31+32`: **`79/79` `80 MS/s` spans (`100.0%`)**, `351` `40 MS/s` captures, **`45` CRC-24 BLE 1M**, **`2` blind data hops**, and a **live `24.0 MHz` `Ch 37 -> Ch 38` hop-pair in `625 µs`**.
2. **`NoRadar v1.2` + `NoAperture` (`lora24_elrs` `band=2,7,41,66` / CLI `radar [band]` | `lora24_all` `band=2,7,41,66` / CLI `aperture [band]`)** — `40 MS/s` (`18.0 MHz`, `ΔR = 13.01 m/tap`) coherent passive bistatic Range-Doppler radar & 4-port MIMO tomograph (`M=128` pulses, `PRF=200 Hz`, two-phase MTI, 2D CA-CFAR) plus single-LO `80 MS/s` dual-carrier interferometer with `4096`-pt `15 kHz` (`4.8794 m/tap`) 1D Complex Hogbom CLEAN (`v1.2.0`). Two live `40 MS/s` illuminators (`seq=19` `PCI=415` `20.0 dB` + `seq=30` `PCI=94` **`20.6 dB` / `89.7%`**, `sup=4.3 dB`); host `NoAperture` `14.8×` FWHM (`92.6 -> 6.3 m`, `dt=18.2 vs 18.0 ns`); live `seq=33` `10/10` `80 MS/s` spans, `PCI=94` `-6,493 ppb`, honest `dual_lock=0` (see `SHOWCASE.md` for `v6.0.1` fix list).
3. **`NoChronos v1.1` (`all` `band=41` / CLI `chronos`)** — 5-MHz wideband FDD+TDD 4G LTE cell/MIB decoder (`1/2/4`-port SFBC/SFBC-FSTD) & NVS-persisted GPS-disciplined atomic clock reference (`5.0×` faster: `seq=24` `18` → `seq=27` **`90` pts**, `pss=0.95`, `sss=0.80`). Decoded both rooftop **`PCI=415`** (`1937.5 MHz` FDD MIB + `2605.0 MHz` TDD) and **`PCI=94`** (`2132.5 & 2162.5 MHz` B66 FDD, `69 ppb` span across `30 MHz`; 10 total clock epochs).
4. **`No802154 v1.0` (`lora24_lora` `band=2` / CLI `zigbee` | `802154`)** — Simultaneous 6-ch `40 MS/s` (`±12.5 MHz`, `LPF 12`) / 3-ch `16 MS/s` (`±5.0 MHz`) IEEE 802.15.4-2020 O-QPSK half-sine DSSS receiver (`6,704 B`, `0 B` `.bss`, `160 B` stack, PAN/MAC omitted). Live `seq=26`: `720` channel-dwells across `Ch 11..26` in `74.4 s`; host `3/3` (`16M`, `<=13 Hz` CFO err), `4/4` collision-in-time (`40M`, `0` bleed), `6/6` fault injections.
5. **810 MHz Wideband Spectrum Survey (`all` `band=2,7` / CLI `spectrum`)** — 2 MHz step, 15-segment 1024-pt Hann Welch PSD, DC-notched inner `±1 MHz`, fixed gain `50`, `404/406` PLL-locked in `14.3 s`, `48.1 dB` dynamic range.
6. **5G NR SSB/MIB + SIB1 (`nr_scan`)** — NVS-persisted LTE-crystal-disciplined (`seq=29`: `-6,623 ppb`, **`1,802` pts**, `1.95×` faster than `v4.0.0`), power-ranked GSCN order, linear manual gain + `LPF_AUTO`, exact-kHz LO tuning, 22-burst cycle-locked 20 ms capture, Polar SCL + LDPC BG2 + ASN.1 UPER SIB1 across `n2`, `n7`, `n25`, `n38`, `n41`, `n66` (`<= 2651 MHz`).
7. **2.4 GHz LoRa / ExpressLRS (`lora24_elrs band=0`, `lora24_lora band=0`, `lora24_all band=0`)** — 3-bank gapless 16 MS/s CSS demodulator (`46,080` samples/capture).
8. **DJI OcuSync / DroneID (`droneid`)** — 10 MHz OFDM + iterative Max-Log-MAP BCJR LTE Turbo (`7,200/7,200` exact OTA DJI Mini 2 bits; `0/20` Chase → `18/20` rescued).
9. **nRF24 ESB / Logitech Unifying / ANT+ (`shockburst`)** — Wideband 16 MS/s GFSK receiver.
10. **CCSDS 131.0-B-4 S-Band (`sband`)** — BPSK `r=1/2 K=7` Viterbi telemetry receiver (`2200–2290` & `2400–2450 MHz`).
11. **NASA DSN S-Band (`dsn`, `v1.1`)** — DC-removed, `±47 kHz` DC-notched 1024-pt Hann FFT residual-carrier detector (`2290–2300 MHz`) + 9-spacecraft catalog.

## Receive-Only Enforcement

A post-build check (`no_tx.cmake`) runs `nm` against `piranesi-sdr.elf` and fails the build if any `esp_sdr_dac_*` or `esp_sdr_tx_*` symbol is linked (`PASS` on both targets, `watcher_tx=0, sticks3_tx=0`).

## Dual-OTA Safety Contract (`main/sdr_swap_nvs.h`)

- NVS namespace: `sdr_swap` (zero host VUI reflash required across v1.0.0 → v6.0.0; adds `xtal_ppb` persistence key).
- On boot, `piranesi-sdr` calls `sdr_os_init()` and `esp_ota_set_boot_partition` targeting the opposite OTA slot **before** reading the job or touching radio hardware.
- `job_magic` (`0x53445231`, `"SDR1"`) is immediately disarmed to `0` so any crash, abort, or watchdog reset returns cleanly to the host firmware.
- `seq` is echoed into `last_json` (`<= 1024 B`); the host trips a circuit breaker on `expected_seq > last_seq`. Clear via `{"action":"cancel","reset_cb":true}`.
- Hard `esp_timer` watchdog (`duration_s + 5 s`) guarantees return even if a capture stalls.

### `mode` / `band` Dispatch (`v6.0.0`, `{0, 2, 7, 41, 66}` allowlist compatible)

| `mode` | `band` | Action |
|---|---|---|
| `selftest` (0) | any allowed | Radio init + IQ variance check |
| `lora24_elrs` (1) | `2`, `7`, `41`, `66` | **`NoRadar v1.2`** (`40 MS/s` passive bistatic Range-Doppler radar + MIMO on LTE band) |
| `lora24_elrs` (1) | `0` | 2.4 GHz ELRS sweep |
| `lora24_lora` (2) | `2` | **`No802154 v1.0`** (`40 MS/s` 6-ch + `16 MS/s` 3-ch Zigbee/Thread/Matter DSSS) |
| `lora24_lora` (2) | `41`, `66` | **`NoBLE v1.0`** (`41`: `80 MS/s` 34-ch + `40 MS/s` WOLA BLE; `66`: `40 MS/s` dual-LO hop-pair) |
| `lora24_lora` (2) | `0` | 2.4 GHz LoRa sweep |
| `lora24_all` (3) | `2`, `7`, `41`, `66` | **`NoAperture`** (`80 MS/s` single-LO dual-carrier interferometer + 1D CLEAN) |
| `lora24_all` (3) | `0` | Combined 2.4 GHz LoRa + ELRS sweep |
| `nr_scan` (4) | `0`, `2`, `7`, `41`, `66` | NVS-crystal-disciplined 5G NR SSB/MIB + SIB1 (`band=0` scans `n66/n41/n2/n7`) |
| `all` (5) | `0` | Combined multi-frontier sweep (equal time slices) |
| `all` (5) | `2` | **Spectrum Low** (`1842–2246 MHz`, 2 MHz step, 203 pts) |
| `all` (5) | `7` | **Spectrum High** (`2247–2651 MHz`, 2 MHz step, 203 pts) |
| `all` (5) | `41` | **`NoChronos v1.1`** (5-MHz wideband FDD+TDD LTE census & NVS atomic clock metrology) |
| `all` (5) | `66` | `NoDSN` v1.1 + `NoDroneID` + `NoShockBurst` + `NoSBand` (equal slices) |
| `usb` (6) | any allowed | Interactive USB/UART CLI (120 s idle auto-return) |
| `fault_abort` (99) | any allowed | Deliberate `abort()` recovery / circuit-breaker test |

USB CLI commands:

```text
help | status | selftest | spectrum <f0> <f1> [step] | chronos | radar [band] | aperture [band]
zigbee | 802154 | ble [41|66] | lora24 [elrs|lora|all] | dwell <mhz> <if> <bw> <sf> [s]
nr_scan [band] | droneid | shockburst | sband | dsn | corr <ppb> | stay | return
```

## Build & Prebuilt `v6.0.0` Binaries (ESP-IDF v6.1.1)

```sh
source /path/to/esp-idf-v6.1.1/export.sh

# SenseCAP Watcher (32 MB flash, 6 MiB dual-OTA)
idf.py -B build-watcher -DSDR_BOARD=sensecap-watcher -DIDF_TARGET=esp32s3 build

# M5StickS3 (8 MB flash, 3 MiB dual-OTA)
idf.py -B build-sticks3 -DSDR_BOARD=m5sticks3 -DIDF_TARGET=esp32s3 build
```

| Target | Binary Size | OTA Free | SHA-256 | `no_tx.cmake` |
|---|---:|---:|---|---|
| SenseCAP Watcher | `386,128 B` (`0x5e450`) | `93.9%` | `62af1134f576b3607c7129c6493923539874ac766e786f5e6e1671de9d4a91bb` | `PASS` |
| M5StickS3 | `385,936 B` (`0x5e390`) | `87.7%` | `c9e989cf6b5a54da9694f9388a2099351fcd4285de9b90296df8a3616098d5f1` | `PASS` |

## Standalone Repos & Upstream PRs

- [`P1R4N351/NoBLE`](https://github.com/P1R4N351/NoBLE) (`v1.0.0`)
- [`P1R4N351/NoRadar`](https://github.com/P1R4N351/NoRadar) (`v1.2.0`)
- [`P1R4N351/No802154`](https://github.com/P1R4N351/No802154) (`v1.0.0`)
- [`P1R4N351/NoLoRa-2.4`](https://github.com/P1R4N351/NoLoRa-2.4)
- [`P1R4N351/NoDroneID`](https://github.com/P1R4N351/NoDroneID)
- [`P1R4N351/NoShockBurst`](https://github.com/P1R4N351/NoShockBurst)
- [`P1R4N351/NoSBand`](https://github.com/P1R4N351/NoSBand)
- [`P1R4N351/NoDSN`](https://github.com/P1R4N351/NoDSN) (`v1.1`)
- [`jonathanmuller/NoModem#71`](https://github.com/jonathanmuller/NoModem/pull/71) (5G NR SIB1)
- [`BruceDevices/firmware#3268`](https://github.com/BruceDevices/firmware/pull/3268) (Bruce SDR apps)

## Known Operational Notes

- Always verify `last_stage_ok: true` and an exact `last_stage_sha256` match after staging before invoking `self.sdr.run`.
- `esp_sdr_rx_capture_span_at()` prepends bank-0 seam words plus late bank-switch words, so `span.count` can exceed `ESP_SDR_RX_SPAN_MAX` (`46,080`); always over-allocate destination buffers and clamp `copy_n` before calling `esp_sdr_rx_span_copy()`.
- Never use `ESP_SDR_RX_GAIN_AUTO` or `gain >= 60` + `lpf_code = 0` for cellular OFDM searches. Linear manual gain `{40..52}` + `ESP_SDR_RX_LPF_AUTO` jumped PSS from `0.24–0.27` to `0.95–0.99`.
- For `NoRadar` on Band 66 where `SSS+40M` cells trigger full 18-bucket scans (~85 s), use `duration_s >= 120` so the `40 MS/s` 128-pulse CPI completes inside the watchdog budget (`seq=30` completed in `121.9 s`).
- In `v6.0.0`, `NoAperture` (`seq=33`) verified `10/10` live `80 MS/s` spans and locked `PCI=94` (`-6,493 ppb`), but reported `dual_lock=0` (45 s scan fallback + omitted `t_sf0_cal` trigger-bias calibration + unquoted `-inf` JSON; queued for `v6.0.1`).

## License

AGPL-3.0-or-later
