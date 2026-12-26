# Piranesi-SDR-Suite

Receive-only dual-OTA ESP32-S3 SDR suite combining **seven complete modemless RF pipelines** — including **`NoRadar`** (`40 MS/s` passive cellular bistatic Range-Doppler radar + 4-port MIMO multipath tomography) and **`NoChronos`** (multi-tower GPS-disciplined atomic clock metrology) — plus an **`810 MHz` live spectrum analyzer (`1842–2651 MHz`)** in a single **`349.2 KiB`** (`357,552 B`) fail-safe binary with automatic OTA slot return, hard watchdog timer, and interactive USB/UART CLI.

> See **[SHOWCASE.md](SHOWCASE.md)** for full live hardware measurements across **23/23 clean dual-OTA sweeps**, 4 publication-grade 300-DPI figures, the RF front-end linearity ablation, the `PRF/2` alternating-subframe radar finding, and honest nulls.

![810 MHz Live RF Spectrum & Co-Located PCI=415 Macro Pair](docs/figures/fig1_810mhz_esp32s3_spectrum.png)

## Integrated Frontiers (`v4.0.0`, all receive-only)

1. **`NoRadar` (`lora24_elrs` `band=2,7,41,66` / CLI `radar [band]`)** — `40 MS/s` (`18.0 MHz`, `ΔR = 13.01 m/tap`) coherent passive bistatic Range-Doppler radar & 4-port MIMO multipath tomograph (`M=128` pulses, `PRF=200 Hz`, direct-path self-referencing, MTI clutter canceller, 2D CA-CFAR, `CRS` BW/port autodetect). Live `seq=19`: **`20.0 dB` / `21.07 dB`** (`78.1%` linear efficiency), `tau_rms = 43 ns`, MIMO `[0.0, +0.8] dB`.
2. **`NoChronos` (`all` `band=41` / CLI `chronos`)** — Universal FDD+TDD 4G LTE cell/MIB decoder (`1/2/4`-port SFBC/SFBC-FSTD) & multi-tower GPS-disciplined atomic clock reference with linear RF gain locking (`{52, 48, 44, 40}` + `LPF_AUTO`) and `2×8 KiB` internal-SRAM FFT hooks. Live `seq=18`: co-located **`PCI=415`** at `1937.5 MHz` FDD (`-6,539 ppb`) and `2605.0 MHz` TDD (`-6,608 ppb`), ensemble **`-6,574 ± 48.8 ppb`**.
3. **810 MHz Wideband Spectrum Survey (`all` `band=2,7` / CLI `spectrum`)** — 2 MHz step, 15-segment 1024-pt Hann Welch PSD, DC-notched inner `±1 MHz`, fixed gain `50`, `404/406` PLL-locked in `14.3 s`, `48.1 dB` dynamic range.
4. **5G NR SSB/MIB + SIB1 (`nr_scan`)** — LTE-crystal-disciplined (`nr_quick_xtal_lock`), power-ranked GSCN order, linear manual gain + `LPF_AUTO`, exact-kHz LO tuning, 22-burst cycle-locked 20 ms capture, Polar SCL + LDPC BG2 + ASN.1 UPER SIB1 across `n2`, `n7`, `n25`, `n38`, `n41`, `n66` (`<= 2651 MHz`).
5. **2.4 GHz LoRa / ExpressLRS (`lora24_*`)** — 3-bank gapless 16 MS/s CSS demodulator (`46,080` samples/capture).
6. **DJI OcuSync / DroneID (`droneid`)** — 10 MHz OFDM + iterative Max-Log-MAP BCJR LTE Turbo (`7,200/7,200` exact OTA DJI Mini 2 bits; `0/20` Chase → `18/20` rescued).
7. **nRF24 ESB / Logitech Unifying / ANT+ (`shockburst`)** — Wideband 16 MS/s GFSK receiver.
8. **CCSDS 131.0-B-4 S-Band (`sband`)** — BPSK `r=1/2 K=7` Viterbi telemetry receiver (`2200–2290` & `2400–2450 MHz`).
9. **NASA DSN S-Band (`dsn`, `v1.1`)** — DC-removed, `±47 kHz` DC-notched 1024-pt Hann FFT residual-carrier detector (`2290–2300 MHz`) + 9-spacecraft catalog.

## Receive-Only Enforcement

A post-build check (`no_tx.cmake`) runs `nm` against `piranesi-sdr.elf` and fails the build if any `esp_sdr_dac_*` or `esp_sdr_tx_*` symbol is linked (`PASS` on both targets).

## Dual-OTA Safety Contract (`main/sdr_swap_nvs.h`)

- NVS namespace: `sdr_swap` (zero host VUI reflash required across v1.0.0 → v4.0.0).
- On boot, `piranesi-sdr` calls `sdr_os_init()` and `esp_ota_set_boot_partition` targeting the opposite OTA slot **before** reading the job or touching radio hardware.
- `job_magic` (`0x53445231`, `"SDR1"`) is immediately disarmed to `0` so any crash, abort, or watchdog reset returns cleanly to the host firmware.
- `seq` is echoed into `last_json` (`<= 1024 B`); the host trips a circuit breaker on `expected_seq > last_seq`.
- Hard `esp_timer` watchdog (`duration_s + 5 s`) guarantees return even if a capture stalls.

### `mode` / `band` Dispatch (`v4.0.0`, `{0, 2, 7, 41, 66}` allowlist compatible)

| `mode` | `band` | Action |
|---|---|---|
| `selftest` (0) | any allowed | Radio init + IQ variance check |
| `lora24_elrs` (1) | `2`, `7`, `41`, `66` | **`NoRadar`** (`40 MS/s` passive bistatic Range-Doppler radar + MIMO on LTE band) |
| `lora24_elrs` (1) | `0` | 2.4 GHz ELRS sweep |
| `lora24_lora` / `lora24_all` (2–3) | any allowed | 2.4 GHz LoRa / combined LoRa+ELRS sweep |
| `nr_scan` (4) | `0`, `2`, `7`, `41`, `66` | Linear-gain LTE-crystal-disciplined 5G NR SSB/MIB + SIB1 (`band=0` scans `n66/n41/n2/n7`) |
| `all` (5) | `0` | Combined 6-frontier sweep (equal time slices) |
| `all` (5) | `2` | **Spectrum Low** (`1842–2246 MHz`, 2 MHz step, 203 pts) |
| `all` (5) | `7` | **Spectrum High** (`2247–2651 MHz`, 2 MHz step, 203 pts) |
| `all` (5) | `41` | **`NoChronos`** (universal FDD+TDD LTE census & GPS-disciplined clock metrology) |
| `all` (5) | `66` | `NoDSN` v1.1 + `NoDroneID` + `NoShockBurst` + `NoSBand` (equal slices) |
| `usb` (6) | any allowed | Interactive USB/UART CLI (120 s idle auto-return) |
| `fault_abort` (99) | any allowed | Deliberate `abort()` recovery / circuit-breaker test |

USB CLI commands:

```text
help | status | selftest | spectrum <f0> <f1> [step] | chronos | radar [band]
lora24 [elrs|lora|all] | dwell <mhz> <if> <bw> <sf> [s] | nr_scan [band]
droneid | shockburst | sband | dsn | corr <ppb> | stay | return
```

## Build & Prebuilt `v4.0.0` Binaries (ESP-IDF v6.1.1)

```sh
source /path/to/esp-idf-v6.1.1/export.sh

# SenseCAP Watcher (32 MB flash, 6 MiB dual-OTA)
idf.py -B build-watcher -DSDR_BOARD=sensecap-watcher -DIDF_TARGET=esp32s3 build

# M5StickS3 (8 MB flash, 3 MiB dual-OTA)
idf.py -B build-sticks3 -DSDR_BOARD=m5sticks3 -DIDF_TARGET=esp32s3 build
```

| Target | Binary Size | OTA Free | SHA-256 | `no_tx.cmake` |
|---|---:|---:|---|---|
| SenseCAP Watcher | `357,552 B` (`0x574b0`) | `94.3%` | `fdd6584d20ec607b030fd9cbfdbf2461c5676ec2bccdcc7a32c5136cbff52bf9` | `PASS` |
| M5StickS3 | `357,344 B` (`0x573e0`) | `88.6%` | `fe0a529367e9fb88067587523d0d105e274f326d102f50d18e30600c6e50622e` | `PASS` |

## Standalone Repos & Upstream PRs

- [`P1R4N351/NoRadar`](https://github.com/P1R4N351/NoRadar) (`v1.0.4`)
- [`P1R4N351/NoLoRa-2.4`](https://github.com/P1R4N351/NoLoRa-2.4)
- [`P1R4N351/NoDroneID`](https://github.com/P1R4N351/NoDroneID)
- [`P1R4N351/NoShockBurst`](https://github.com/P1R4N351/NoShockBurst)
- [`P1R4N351/NoSBand`](https://github.com/P1R4N351/NoSBand)
- [`P1R4N351/NoDSN`](https://github.com/P1R4N351/NoDSN) (`v1.1`)
- [`jonathanmuller/NoModem#71`](https://github.com/jonathanmuller/NoModem/pull/71) (5G NR SIB1)
- [`BruceDevices/firmware#3268`](https://github.com/BruceDevices/firmware/pull/3268) (Bruce SDR apps)

## Known Operational Notes

- Always verify `last_stage_ok: true` and an exact `last_stage_sha256` match after staging before invoking `self.sdr.run`.
- Never use `ESP_SDR_RX_GAIN_AUTO` or `gain >= 60` + `lpf_code = 0` for cellular OFDM searches: `GAIN_AUTO` parks high without an 802.11 STF preamble (`seq=16: pss=0.24`), and `g=60, lpf=0` saturates/aliases (`seq=17: rms=99.9, pss=0.27`). Linear manual gain `{40..52}` + `ESP_SDR_RX_LPF_AUTO` jumped PSS to `0.99` (`seq=18`).
- `NoDSN` v1.1's `±47 kHz` zero-IF DC notch (`-8.2 dB` indoor SNR drop) unmasks an unshielded `24.0 MHz` harmonic comb (`2280 MHz = 95×24 = 57×40 MHz XTAL`); harmonic blanking is required for S-band carrier hunting.

## License

AGPL-3.0-or-later
