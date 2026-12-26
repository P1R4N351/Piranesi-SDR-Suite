# Piranesi-SDR-Suite

Receive-only dual-OTA ESP32-S3 SDR suite combining **eight complete modemless RF pipelines** — including **`NoRadar v1.1`** (`40 MS/s` dual-illuminator passive cellular bistatic Range-Doppler radar with two-phase parity-deinterleaved MTI + 4-port MIMO), **`NoChronos v1.1`** (5-MHz wideband FDD+TDD LTE + NVS atomic clock persistence), **`No802154 v1.0`** (simultaneous 6-channel `40 MS/s` / 3-channel `16 MS/s` Zigbee/Thread/Matter DSSS), and an **`810 MHz` live spectrum analyzer (`1842–2651 MHz`)** — in a single **`358.5 KiB`** (`367,120 B`) fail-safe binary with automatic OTA slot return, hard watchdog timer, and interactive USB/UART CLI.

> See **[SHOWCASE.md](SHOWCASE.md)** for full live hardware measurements across **31 dual-OTA auto-returns** (`30` clean completions, `1` pre-fix `seq=26` CB catch fixed in `v5.0.0`), 5 publication-grade 300-DPI figures, the dual-illuminator `NoRadar` comparison (`PCI=415` & `PCI=94`), the `No802154` live 16-channel survey, and honest nulls.

![810 MHz Live RF Spectrum & Two Decoded Rooftop LTE Clusters (PCI=415 + PCI=94)](docs/figures/fig1_810mhz_esp32s3_spectrum.png)

## Integrated Frontiers (`v5.0.0`, all receive-only)

1. **`NoRadar v1.1` (`lora24_elrs` `band=2,7,41,66` / CLI `radar [band]`)** — `40 MS/s` (`18.0 MHz`, `ΔR = 13.01 m/tap`) coherent passive bistatic Range-Doppler radar & 4-port MIMO multipath tomograph (`M=128` pulses, `PRF=200 Hz`, two-phase parity-deinterleaved MTI clutter canceller, 2D CA-CFAR, `CRS` BW/port autodetect). Two live illuminators: `seq=19` B2 `1937.5 MHz` `PCI=415` (`20.0 dB` coh, `2P`, `sup=0.4 dB` v1.0.4) and `seq=30` B66 `2162.5 MHz` `PCI=94` (**`20.6 dB` / `21.07 dB`**, **`89.7%` linear efficiency**, `1P`, **`sup=4.3 dB`**, **`pk=[65 m, +51.6 Hz, 11.3 dB]`**, `0` `-PRF/2` artifacts).
2. **`NoChronos v1.1` (`all` `band=41` / CLI `chronos`)** — 5-MHz wideband FDD+TDD 4G LTE cell/MIB decoder (`1/2/4`-port SFBC/SFBC-FSTD) & NVS-persisted GPS-disciplined atomic clock reference (`5.0×` faster: `seq=24` `18` → `seq=27` **`90` pts**, `pss=0.95`, `sss=0.80`). Decoded both rooftop **`PCI=415`** (`1937.5 MHz` FDD MIB + `2605.0 MHz` TDD) and **`PCI=94`** (`2132.5 & 2162.5 MHz` B66 FDD, `69 ppb` span across `30 MHz`).
3. **`No802154 v1.0` (`lora24_lora` `band=2` / CLI `zigbee`)** — Simultaneous 6-ch `40 MS/s` (`±12.5 MHz`, `LPF 12`) / 3-ch `16 MS/s` (`±5.0 MHz`) IEEE 802.15.4-2020 O-QPSK half-sine DSSS receiver (`6,704 B`, `0 B` `.bss`, `160 B` stack, PAN/MAC omitted). Live `seq=26`: `720` channel-dwells across `Ch 11..26` in `74.4 s`; host `3/3` (`16M`, `<=13 Hz` CFO err), `4/4` collision-in-time (`40M`, `0` bleed), `6/6` fault injections.
4. **810 MHz Wideband Spectrum Survey (`all` `band=2,7` / CLI `spectrum`)** — 2 MHz step, 15-segment 1024-pt Hann Welch PSD, DC-notched inner `±1 MHz`, fixed gain `50`, `404/406` PLL-locked in `14.3 s`, `48.1 dB` dynamic range.
5. **5G NR SSB/MIB + SIB1 (`nr_scan`)** — NVS-persisted LTE-crystal-disciplined (`seq=29`: `-6,623 ppb`, **`1,802` pts**, `1.95×` faster than `v4.0.0`), power-ranked GSCN order, linear manual gain + `LPF_AUTO`, exact-kHz LO tuning, 22-burst cycle-locked 20 ms capture, Polar SCL + LDPC BG2 + ASN.1 UPER SIB1 across `n2`, `n7`, `n25`, `n38`, `n41`, `n66` (`<= 2651 MHz`).
6. **2.4 GHz LoRa / ExpressLRS (`lora24_elrs band=0`, `lora24_lora band!=2`, `lora24_all`)** — 3-bank gapless 16 MS/s CSS demodulator (`46,080` samples/capture).
7. **DJI OcuSync / DroneID (`droneid`)** — 10 MHz OFDM + iterative Max-Log-MAP BCJR LTE Turbo (`7,200/7,200` exact OTA DJI Mini 2 bits; `0/20` Chase → `18/20` rescued).
8. **nRF24 ESB / Logitech Unifying / ANT+ (`shockburst`)** — Wideband 16 MS/s GFSK receiver.
9. **CCSDS 131.0-B-4 S-Band (`sband`)** — BPSK `r=1/2 K=7` Viterbi telemetry receiver (`2200–2290` & `2400–2450 MHz`).
10. **NASA DSN S-Band (`dsn`, `v1.1`)** — DC-removed, `±47 kHz` DC-notched 1024-pt Hann FFT residual-carrier detector (`2290–2300 MHz`) + 9-spacecraft catalog.

## Receive-Only Enforcement

A post-build check (`no_tx.cmake`) runs `nm` against `piranesi-sdr.elf` and fails the build if any `esp_sdr_dac_*` or `esp_sdr_tx_*` symbol is linked (`PASS` on both targets, `watcher_tx=0, sticks3_tx=0`).

## Dual-OTA Safety Contract (`main/sdr_swap_nvs.h`)

- NVS namespace: `sdr_swap` (zero host VUI reflash required across v1.0.0 → v5.0.0; adds `xtal_ppb` persistence key).
- On boot, `piranesi-sdr` calls `sdr_os_init()` and `esp_ota_set_boot_partition` targeting the opposite OTA slot **before** reading the job or touching radio hardware.
- `job_magic` (`0x53445231`, `"SDR1"`) is immediately disarmed to `0` so any crash, abort, or watchdog reset returns cleanly to the host firmware.
- `seq` is echoed into `last_json` (`<= 1024 B`); the host trips a circuit breaker on `expected_seq > last_seq`. Clear via `{"action":"cancel","reset_cb":true}`.
- Hard `esp_timer` watchdog (`duration_s + 5 s`) guarantees return even if a capture stalls.

### `mode` / `band` Dispatch (`v5.0.0`, `{0, 2, 7, 41, 66}` allowlist compatible)

| `mode` | `band` | Action |
|---|---|---|
| `selftest` (0) | any allowed | Radio init + IQ variance check |
| `lora24_elrs` (1) | `2`, `7`, `41`, `66` | **`NoRadar v1.1`** (`40 MS/s` passive bistatic Range-Doppler radar + MIMO on LTE band) |
| `lora24_elrs` (1) | `0` | 2.4 GHz ELRS sweep |
| `lora24_lora` (2) | `2` | **`No802154 v1.0`** (`40 MS/s` 6-ch + `16 MS/s` 3-ch Zigbee/Thread/Matter DSSS) |
| `lora24_lora` / `lora24_all` (2–3) | other allowed | 2.4 GHz LoRa / combined LoRa+ELRS sweep |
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
help | status | selftest | spectrum <f0> <f1> [step] | chronos | radar [band]
zigbee | lora24 [elrs|lora|all] | dwell <mhz> <if> <bw> <sf> [s] | nr_scan [band]
droneid | shockburst | sband | dsn | corr <ppb> | stay | return
```

## Build & Prebuilt `v5.0.0` Binaries (ESP-IDF v6.1.1)

```sh
source /path/to/esp-idf-v6.1.1/export.sh

# SenseCAP Watcher (32 MB flash, 6 MiB dual-OTA)
idf.py -B build-watcher -DSDR_BOARD=sensecap-watcher -DIDF_TARGET=esp32s3 build

# M5StickS3 (8 MB flash, 3 MiB dual-OTA)
idf.py -B build-sticks3 -DSDR_BOARD=m5sticks3 -DIDF_TARGET=esp32s3 build
```

| Target | Binary Size | OTA Free | SHA-256 | `no_tx.cmake` |
|---|---:|---:|---|---|
| SenseCAP Watcher | `367,120 B` (`0x59a10`) | `94.2%` | `10b800ab32901d90ca11149e4627a607ec366d9946cb26237420c31709e1875e` | `PASS` |
| M5StickS3 | `366,944 B` (`0x59960`) | `88.3%` | `d5b746e86c742991df2d794488595f70bccb37048b1d6aedc4b55aa75997924a` | `PASS` |

## Standalone Repos & Upstream PRs

- [`P1R4N351/No802154`](https://github.com/P1R4N351/No802154) (`v1.0.0`)
- [`P1R4N351/NoRadar`](https://github.com/P1R4N351/NoRadar) (`v1.1.0`)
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

## License

AGPL-3.0-or-later
