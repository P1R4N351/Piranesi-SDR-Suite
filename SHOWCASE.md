# Piranesi-SDR-Suite v4.0.0 — Community Showcase

**Seven complete receive-only physical-layer SDR stacks — including a `40 MS/s` passive cellular bistatic Range-Doppler radar, 4-port MIMO multipath tomograph (`NoRadar`), multi-tower GPS-disciplined atomic clock reference (`NoChronos`), crystal-disciplined 5G NR SSB/MIB+SIB1 decoder, and an `810 MHz` live RF spectrum analyzer — running on a bare ESP32-S3 with zero external radio hardware, in `349.2 KiB` (`357,552 B`).**

![810 MHz Live RF Spectrum & Co-Located PCI=415 Macro Pair](docs/figures/fig1_810mhz_esp32s3_spectrum.png)

---

## Live Hardware Breakthroughs (`v4.0.0`, Zero External SDR)

All captures below ran on a stock Seeed SenseCAP Watcher (internal 2.4 GHz PCB antenna, zero external LNA/SDR/dongle) inside a 6th-floor workshop directly below a rooftop cellular macro site. Every one of the **`23 / 23` dual-OTA sweeps** returned automatically to the host firmware with **`0` circuit-breaker trips** (`expected_seq = 23, last_seq = 23, cb_tripped = false`).

### 1. `NoChronos` — Sub-50-ppb Atomic Clock Metrology Across `667.5 MHz` (`seq=18`)
Decoding universal FDD+TDD 4G LTE cells simultaneously on a bare ESP32-S3 locked onto **two cross-band, cross-duplex co-located rooftop macro carriers (`PCI = 415`)** separated by **`667.5 MHz`**:

| Freq (MHz) | Band / Duplex | Verification | BW / Ports / SFN | SNR (dB) | Measured XTAL Offset |
|---:|---|---|---|---:|---:|
| `1937.5` | B2 PCS Block A (FDD) | **CRC16 MIB-verified** | `75 PRB / 15.0 MHz`, `2 ports`, `SFN=346` | `19.5 dB` | **`-6,539 ppb`** |
| `2605.0` | B38/B41 BRS (TDD) | `SSS+40M` anti-alias verified | — | `9.9 dB` | **`-6,608 ppb`** |

- **Ensemble `NoChronos` offset:** **`-6,574 ± 48.8 ppb`** (`69 ppb` total span across `667.5 MHz`, in-run warm-up drift `+2.37 ppb/s`).
- Subsequent `seq=19` lock on `1937.5 MHz` measured **`-6,670 ppb`** (`-131 ppb` thermal shift over ~9 minutes).

### 2. `NoRadar` — `40 MS/s` Coherent Passive Bistatic Range-Doppler Radar & MIMO Tomograph (`seq=19`)
Locking onto rooftop `1937.5 MHz` (`PCI = 415`, `15 MHz`, `2 ports`) at `40 MS/s` (`18.0 MHz` usable bandwidth, `ΔR = 13.01 m/tap`) captured **`M = 128` coherent pulses** (`640 ms` CPI, `PRF = 200 Hz`, manual gain `44`) with zero external local oscillator:

![NoRadar Live 40 MS/s Multipath Tomography & 4-Port MIMO](docs/figures/fig2_noradar_multipath_mimo.png)

- **Direct-path self-referenced phase coherence:** **`20.0 dB`** vs **`21.07 dB`** (`10·log10(128)`) theoretical ideal — **`1.07 dB` integration loss (`78.1%` linear power efficiency)** on a free-running `-6.67 ppm` ESP32-S3 crystal.
- **Direct-path SNR:** **`18.2 dB`** (relative to measured tail noise floor).
- **48-tap Multipath Power Delay Profile (`0..611.6 m`, `13.01 m/tap`):** **`tau_rms = 43 ns`**.
- **4-Port MIMO CRS Spatial Balance:** **`[0.0, +0.8] dB`** (cross-polarized macro pair balanced within `0.8 dB`; `Ports 2 & 3` absent `< -99 dB`, independently matching the 2-port CRC16 MIB).

![Passive Range-Doppler Map & NoChronos Atomic Clock Metrology](docs/figures/fig3_noradar_range_doppler_chronos.png)

- **Important radar DSP finding (`-100.0 Hz = -PRF/2` alternating-subframe line):** Sampling `sf0` (`ns=0`) and `sf5` (`ns=10`) every `5 ms` (`200 Hz` PRF) introduces a `(-1)^m` even/odd subframe modulation component at `±PRF/2` (`pk = [39 m, -100.0 Hz, 10.8 dB]`), which lowers the global MTI clutter-suppression scalar (`sup = 0.4 dB`) while leaving the interior Doppler bins (`-24.2 .. +24.2 Hz` crop, non-notch range **`-8.12` to `+8.7 dB`**) free of that line. Column `8` (`0 Hz`) is the explicit MTI clutter notch skipped by `compute_mti_rd_cfar()`.

### 3. ESP32-S3 Analog Front-End Linearity & Internal-SRAM FFT Ablation (`seq=16..18`)
![Piranesi-SDR-Suite v4.0.0 Footprint & Ablations](docs/figures/fig4_seven_frontiers_footprint.png)

| `seq` | Configuration | `pts` (90 s) | Best PSS | Best SSS | Cells | Root Cause |
|---:|---|---:|---:|---:|---:|---|
| 15 | Pre-SFBC bring-up baseline | `94` | — | — | `0` | Prior to SFBC/RF-linearity tuning and SRAM FFT hooks |
| 16 | `ESP_SDR_RX_GAIN_AUTO` | `94` | `0.24` | `0.00` | `0` | Wi-Fi AGC parks high without 802.11 STF preamble (`~+30 dB` floor) |
| 17 | Manual `gain=60`, `lpf_code=0`, PSRAM FFT | `70` | `0.27` | `0.00` | `0` | LNA/mixer compression (`rms=99.9` LSB), 5-zone aliasing, PSRAM thrash |
| **18** | **Linear `gain=48`, `LPF_AUTO`, `2×8 KiB` SRAM FFT** | **`262` (`3.74×`)** | **`0.99`** | **`0.86`** | **`2`** | **Linear headroom (`rms=14.1`) + anti-alias LPF + zero-wait-state FFT** |

### 4. Earlier Verified Milestones Carried Forward in `v4.0.0`
- **`810 MHz` Live Spectrum (`1842–2651 MHz`, `seq=9..10`):** `404/406` PLL-locked in `14.3 s`, `48.1 dB` dynamic range (`-88.2` to `-40.1 dBFS`), exposing the **`2210 MHz` `5/6` LO divider** and **`24.0 MHz` internal clock harmonic comb** (`2256..2376 MHz`).
- **`NoDSN` v1.1 DC-Notch Ablation (`seq=6` vs `seq=11`):** Per-segment I/Q mean removal + `±47 kHz` DC notch dropped peak indoor SNR by **`8.2 dB`** (`31.9 dB @ 2245 MHz` → `23.7 dB @ 2278 MHz`), unmasking the board's own **`2280 MHz` (`95×24 = 57×40 MHz` XTAL)** harmonic inside the `±8 MHz` Nyquist window.
- **`NoDroneID` Real OTA Rescue:** **`7,200/7,200`** exact Rate-1/3 LTE Turbo bits on a real DJI Mini 2 capture (`mini2_sm`); under `16 MS/s` AWGN (`σ=225`), Chase-only decoded **`0/20`**, while Max-Log-MAP sliding-window BCJR decoded **`18/20` (90%)** in `208 B` max Xtensa stack.

---

## Honest Science: Live Nulls & Repeatability Log

| `seq` | Ver | Mode / Band | Dwell (s) | Key Metric | Outcome |
|---:|---|---|---:|---|---|
| 2 | 1.0 | `nr_scan` `n66` | 20.3 | `216` pts | Null (1 burst/GSCN baseline) |
| 3 | 2.0 | `nr_scan` `n66` | 60.0 | `PSS=0.196` @ `2120450 kHz` | `PCI=918, SFN=286` — **uncorroborated** on `seq=7, 13, 23` |
| 4 | 2.0 | `nr_scan` `n2` | 60.1 | `730` pts, `PSS=0.107` | Null (`0` cells) |
| 5 | 2.0 | `nr_scan` `n41` | 60.0 | `329` pts, `PSS=0.112` | Null (`0` cells) |
| 7 | 2.0 | `nr_scan` `n66` | 120.1 | `1,495` pts, `PSS=0.120` | Null (did not repeat `PCI=918`) |
| 8 | 2.0 | `nr_scan` `n7` | 45.0 | `539` pts, `PSS=0.129` | Null (`0` cells) |
| 12 | 3.0 | `nr_scan` `n41` | 120.1 | `643` pts, `PSS=0.119` | Null (`0` cells, `0` SIB1) |
| 13 | 3.0 | `nr_scan` `n66` | 120.1 | `1,141` pts, `PSS=0.122` | Null (`0` cells, `0` SIB1) |
| 14 | 3.0 | `nr_scan` `n2` | 120.1 | `1,152` pts, `PSS=0.109` | Null (`0` cells, `0` SIB1) |
| 20 | 4.0 | `NoRadar` B41 TDD | 60.2 | `M=0` | Honest null: marginal `9.9 dB` indoor TDD cell did not re-lock in 60 s at `40 MS/s` |
| 21 | 4.0 | `NoRadar` B2 FDD | 60.0 | `M=0` | Honest null: `60,046 ms` budget expired (`seq=19` took `54,583 ms`) |
| 22 | 4.0 | `NoRadar` B2 FDD | 95.1 | `M=0` | Honest null: B2 did not re-lock indoors during `95 s` repeatability window |
| 23 | 4.0 | `nr_scan` `n66/n41/n2/n7` | 120.1 | `922` pts, `PSS=0.122`, `xtal=0` | Honest null: quick LTE anchor lock found `0` cells; unlocked NR sweep found `0` cells |

Indoor lock availability varied across time despite identical firmware (`seq=18` and `seq=19` locked `PCI=415` cleanly; `seq=20..23` did not), reflecting marginal link headroom on an untuned internal `2.4 GHz` PCB antenna inside a 6th-floor building. Outdoor line-of-sight testing with a resonant external antenna is the clear next step.

---

## Seven-Stack Footprint (`ESP-IDF v6.1.1`, `no_tx.cmake`: PASS)

Combined 7 PHY stacks: **`94,478 B` (`92.26 KiB`) `.text+.rodata`**, **`131 B` `.bss`**.
Total firmware images:
- **SenseCAP Watcher (`6 MiB` OTA slot):** **`357,552 B`** (`0x574b0`, **`94.3%` free**), SHA-256 `fdd6584d20ec607b030fd9cbfdbf2461c5676ec2bccdcc7a32c5136cbff52bf9`
- **M5StickS3 (`3 MiB` OTA slot):** **`357,344 B`** (`0x573e0`, **`88.6%` free**), SHA-256 `fe0a529367e9fb88067587523d0d105e274f326d102f50d18e30600c6e50622e`

| Frontier | Standalone Repo / PR | `.text + .rodata` | Max DSP Stack | Verification |
|---|---|---:|---:|---|
| 5G NR SSB/MIB + SIB1 | [`jonathanmuller/NoModem#71`](https://github.com/jonathanmuller/NoModem/pull/71) | `35.7 KiB` | Bounded, zero heap | 8/8 host SIB1 tests (`-Werror`) |
| `NoRadar` + `NoChronos` | [`P1R4N351/NoRadar`](https://github.com/P1R4N351/NoRadar) (`v1.0.4`) | `21.4 KiB` | `736 B` (`noradar_mix_decim`) | Live `M=128`, `20.0 dB` coh, `PCI=415`; host `21.1 dB`, `6/6` faults |
| DJI OcuSync / DroneID | [`P1R4N351/NoDroneID`](https://github.com/P1R4N351/NoDroneID) | `11.1 KiB` | `208 B` (`bcjr_siso_sliding`) | `7,200/7,200` OTA DJI Mini 2; `0/20` → `18/20` rescue |
| 2.4 GHz LoRa / ELRS | [`P1R4N351/NoLoRa-2.4`](https://github.com/P1R4N351/NoLoRa-2.4) | `8.9 KiB` | Zero heap | 3-bank gapless `46,080`-sample CSS demod |
| NASA DSN S-Band | [`P1R4N351/NoDSN`](https://github.com/P1R4N351/NoDSN) (`v1.1`) | `7.0 KiB` | `608 B` (`dsn_viterbi`) | Dual-basis `RS(255,223)` + DC-notch ablation |
| nRF24 / Unifying / ANT+ | [`P1R4N351/NoShockBurst`](https://github.com/P1R4N351/NoShockBurst) | `4.8 KiB` | Zero heap | 1/2 Mbps GFSK E2E |
| CCSDS S-Band | [`P1R4N351/NoSBand`](https://github.com/P1R4N351/NoSBand) | `3.4 KiB` | `608 B` (`ccsds_viterbi_decode`) | `r=1/2 K=7` Viterbi + ASM |

Upstream Bruce firmware PR: [`BruceDevices/firmware#3268`](https://github.com/BruceDevices/firmware/pull/3268).

---

## Reproducing the Figures & Raw Data

```sh
python3 scripts/plot_showcase.py
```

- [`data/watcher_810mhz_spectrum.json`](data/watcher_810mhz_spectrum.json) — 406-point (`1842–2651 MHz`) measured Welch PSD & `24.0 MHz` harmonic comb.
- [`data/watcher_rooftop_census_chronos.json`](data/watcher_rooftop_census_chronos.json) — `seq=15..18` RF linearity ablation, decoded `PCI=415` FDD+TDD pair, and `NoChronos` atomic clock metrology.
- [`data/watcher_noradar_bistatic.json`](data/watcher_noradar_bistatic.json) — `seq=19` live `40 MS/s` 48-tap PDP, 2-port MIMO, `16×16` Range-Doppler crop (raw hex + dequantized physical arrays), plus honest nulls `seq=20..22`.
- [`data/watcher_campaign_log.json`](data/watcher_campaign_log.json) — all 23 live Watcher sweeps (`seq=1..23`), exact v4.0.0 binary SHA-256s, and ELF object breakdown.
- Prebuilt binaries and `SHA256SUMS.txt` are attached to the [`v4.0.0` GitHub Release](https://github.com/P1R4N351/Piranesi-SDR-Suite/releases/tag/v4.0.0).

## License

AGPL-3.0-or-later. Strictly receive-only (`no_tx.cmake` enforced).
