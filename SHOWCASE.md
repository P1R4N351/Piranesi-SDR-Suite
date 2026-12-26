# Piranesi-SDR-Suite v6.0.0 — Community Showcase

**Nine complete receive-only physical-layer SDR stacks — including the first bare ESP32-S3 simultaneous 34-channel `80 MS/s` / 18-channel `40 MS/s` wideband BLE SDR & RF silicon fingerprinter (`NoBLE v1.0`), a `40 MS/s` dual-illuminator passive cellular bistatic Range-Doppler radar with two-phase parity-deinterleaved MTI + `80 MS/s` dual-carrier 1D CLEAN interferometer (`NoRadar v1.2` / `NoAperture`), simultaneous 6-channel Zigbee/Thread/Matter DSSS (`No802154 v1.0`), multi-site GPS-disciplined atomic clock reference (`NoChronos v1.1`), NVS-disciplined 5G NR SSB/MIB+SIB1 decoder, and an `810 MHz` live RF spectrum analyzer — running on a bare ESP32-S3 with zero external radio hardware, in `377.1 KiB` (`386,128 B`).**

![810 MHz Live RF Spectrum, Rooftop LTE Clusters & NoBLE 2.4 GHz Span (v6.0.0)](docs/figures/fig1_810mhz_esp32s3_spectrum.png)

---

## Live Hardware Breakthroughs (`v6.0.0`, Zero External SDR)

All captures below ran on a stock Seeed SenseCAP Watcher (internal 2.4 GHz PCB antenna, zero external LNA/SDR/dongle) inside a 6th-floor workshop directly below rooftop cellular sites. Across **`34` dual-OTA sweeps attempted**, **`34 / 34` returned automatically** to the host firmware (**`33` clean completions**, **`1` pre-fix circuit-breaker catch on `v5 seq=26` that returned cleanly and was fixed**, and **`0` CB trips on `v6.0.0`**). Across `seq=31` (`79/79`) and `seq=33` (`10/10`), **`89 / 89` live `80 MS/s` (`320 MB/s`) 3-bank gapless DMA spans succeeded (`100.0%`)**.

### 1. `NoBLE v1.0` — First Bare ESP32-S3 Simultaneous 34-Ch `80 MS/s` / 18-Ch `40 MS/s` Wideband BLE SDR & Fingerprinter
A new receive-only Bluetooth Core 5.4 LE wideband sniffer (`P1R4N351/NoBLE v1.0.0`, `7,096 B` `.text+.rodata`, `0 B` `.bss`, `256 B` max Xtensa stack, `74,508 B` caller-supplied workspace) built around a **2×-oversampled WOLA polyphase DFT filterbank** (`M=40, D=20` @ `80 MS/s` for `34` simultaneous `4.0 MS/s` channels; `M=20, D=10` @ `40 MS/s` for `18` simultaneous channels, `fc=1.25 MHz` Blackman-Harris prototype):

![NoBLE v1.0 Wideband BLE Spectrum & RF Silicon Fingerprint Space](docs/figures/fig5_noble_wideband_ble.png)

- **Physical-layer RF silicon fingerprinting & strict privacy invariant:** Exact `2×2` OLS `(CFO, dev)` fit over the `0x8E89BED6` Preamble+AA waveform cancels its `+4` bit imbalance (`18` ones, `14` zeros); `BLE 2M` uses steady-plateau AA symbols for `mod_h`. **Never stores, logs, or serializes 48-bit MAC addresses (`AdvA`/`InitA`), private connection Access Addresses, or advertising/data payload bytes.**
- **Live `seq=31` (`89.4 s`, `mode=lora24_lora`, `band=41`, `gain=52`):** **`79 / 79` live `80 MS/s` 3-bank gapless spans (`100.0%`)**, `120` `40 MS/s` captures, **`21` CRC-24 BLE 1M packets** (`Ch 37: 3`, `Ch 38: 8`, `Ch 39: 10`), **`2` blind GFSK data-channel hops** (`Ch 6: 1`, `Ch 17: 1`), `m2=0`, 8 sampled `(CFO_ppm, mod_h)` fingerprints spanning `-32.5..+10.3 ppm`, `h=0.39..0.46`.
- **Live `seq=32` (`90.2 s`, `mode=lora24_lora`, `band=66`, `gain=48`):** `231` `40 MS/s` captures, **`24` CRC-24 BLE 1M packets** (`Ch 37: 13`, `Ch 38: 8`, `Ch 39: 3` -> **`45` combined live CRC-24 BLE 1M packets across `seq=31+32`**), `m2=0`, `dh=0`, 8 sampled points, and a **live intra-capture `24.0 MHz` `Ch 37 -> Ch 38` hop-pair in `625 µs`** (`hp=[[37, 38, 625, -2.5, 0.43]]`, matching `Ch 37` `-2.2 ppm / h=0.44` to `Ch 38` `-2.8 ppm / h=0.43`, **zero LO retuning, zero MAC/payload**). *(Note: `Ch 14..21` report `-96 dBFS` in `seq=32` as the intentional unvisited gap between `f_LO=2414` and `2468 MHz`.)*
- **Host verification (`-std=c11 -O2 -Wall -Wextra -Werror -Wconversion -Wno-sign-conversion`):**
  - Algebraic check: `ch37 whit0=0x8d crc24=0x285504`.
  - `test_40m_18ch_hop_ofdm`: **`5/5` CRC-24** (`4× 1M` + `1× 2M`), **`1/1` blind data-hop**, **`0` Wi-Fi OFDM false triggers**, **`1/1` `24 MHz` hop-pair (`dt=440.0 µs`)**.
  - `test_80m_34ch_64mhz`: **`4/4` simultaneous across `64 MHz`**, `0` adjacent bleed.
  - `test_fault_injections`: **`6/6` rejected cleanly**.

### 2. `NoRadar v1.2` — Two Live `40 MS/s` Bistatic Illuminators, Two-Phase MTI & `NoAperture` `80 MS/s` Interferometer
With `v5.0.0`, `NoRadar` upgraded to a **two-phase parity-deinterleaved MTI clutter canceller** (`v1.1.0`) subtracting DC + linear drift independently across even (`m=2k`, `sf0/ns=0`) and odd (`m=2k+1`, `sf5/ns=10`) pulses, locking **two independent rooftop illuminators (`B2 PCS FDD 1937.5 MHz, PCI=415` and `B66 AWS FDD 2162.5 MHz, PCI=94`)**:

![NoRadar Live 40 MS/s Dual-Illuminator Multipath Tomography & MIMO Decomposition](docs/figures/fig2_noradar_multipath_mimo.png)

| Capture | Illuminator | Ver | `M` / PRF | CRS Config | Coherent Gain | Efficiency | `sup` (MTI) | Peak 0 (`R`, `fD`, `SNR`) | `tau_rms` | MIMO (dB) |
|---:|---|---|---:|---|---:|---:|---:|---|---:|---|
| `seq=19` | `1937.5 MHz` B2 `PCI=415` | `v1.0.4` | `128` / `200 Hz` | `75 PRB` (15 MHz), `2P` MIB | `20.0 / 21.07 dB` | `78.1%` | `0.4 dB` | `39 m, -100.0 Hz, 10.8 dB`* | `43 ns` | `[0.0, +0.8, off, off]` |
| **`seq=30`** | **`2162.5 MHz` B66 `PCI=94`** | **`v1.1.0`** | **`128` / `200 Hz`** | **`25 PRB` (5 MHz), `1P` CRS** | **`20.6 / 21.07 dB`** | **`89.7%`** | **`4.3 dB` (+3.9)** | **`65 m, +51.6 Hz, 11.3 dB`** | **`376 ns`†** | **`[0.0, off, off, off]`** |

\* In `seq=19` (`v1.0.4`), the `-100.0 Hz` (`-PRF/2`) peak was the `(-1)^m` `sf0/sf5` alternation artifact. In `seq=30` (`v1.1.0`), that artifact is gone (**`0` peaks `|fD| >= 95 Hz`**, live clutter suppression jumped **`+3.9 dB`**, Delta #27 host test jumped **`14.3 → 26.7 dB`**, **`+12.4 dB`**).
† `tau_rms = 376 ns` on `seq=30` reflects both multipath and the narrower `5 MHz` (`25 PRB`) CRS aperture mainlobe relative to `15 MHz` (`75 PRB`) in `seq=19`.

![NoRadar v1.1 Two-Phase MTI Artifact Removal & Multi-Site Atomic Clock Metrology](docs/figures/fig3_noradar_range_doppler_chronos.png)

**`NoAperture` (`P1R4N351/NoRadar v1.2.0` — `80 MS/s` Dual-Carrier Interferometer & 1D Complex Hogbom CLEAN):**
- Captures two co-located carriers separated by `30.0 MHz` inside one `80 MS/s` window (`0.000 s` skew, jointly phase-referencing Carrier 1 to Carrier 2's RX LO phase `-(p2 - dw*m)` when `xcoh >= 14.0 dB`), mapped onto an exact `4096`-pt `15 kHz` grid (`61.44 MHz`, `4.8794 m/tap`) and deconvolved with Complex Hogbom CLEAN (`80` iters, `gain=0.20`, `16,496 B` `.text+.rodata`, `0 B` `.bss`, `560 B` max Xtensa stack).
- **Host verification (`-Werror`):** pure direct-path sync `xcoh=18.1 dB`, **`dt=18.2 ns`** (`exp 18.0 ns`, `0.2 ns` error); two-path `80M` (`0.0 m`, `24.4 m` `-7.5 dB`): **`dual=1`, `coh=[18.1, 18.1] dB`, `xcoh=18.1 dB`, `fwhm: 92.6 m -> 6.3 m` (`14.8×`)**, `peak0=0.0 m (0.0 dB)`, **`peak1=24.4 m (-11.8 dB)`**, grating residuals `14.6 m (-17.7 dB)` & `34.2 m (-17.8 dB)`, **`6/6` fault injections**.
- **Live `seq=33` (`48.1 s`, `mode=lora24_all`, `band=66`, `cb_tripped=false` — honest `dual_lock=0`):** **`10 / 10` live `80 MS/s` 3-bank span probes succeeded** (`89/89` total = `100.0%`) and locked `PCI=94` at `2132.5 MHz` (`ppb=-6,493`), but `dual_lock=0` due to three exact, source-verified firmware issues queued for `v6.0.1`:
  1. The `45 s` `band=66` scan expired after locking `2132.5 MHz` before reaching `2162.5 MHz`, falling back to empty guard bucket `2117.0 MHz` (`15.5 MHz` away).
  2. `capture_ap80_cpi()` omitted the full-subframe trigger-to-sample bias calibration (`t_sf0_cal`) used by `sdr_run_noradar()`, so `u0 - jit` exited `[0, 7680 - 5333]` and `extract_crs_80m()` zeroed `h1/h2` for all `M=64` pulses — yielding `coh1=coh2=-90.0 dB`, `snr1=snr2=-inf`, and a **vacuous zero-vector `xcoh = 10*log10(64) = 18.1 dB`** (explicitly marked `xcoh_valid: false` in `data/watcher_noaperture_80m.json`).
  3. `format_aperture_json()` emitted unquoted `-inf` via `printf` (non-RFC-8259, wrapped as `last_json_raw` by the bridge); `v6.0.1` will add `isfinite()` JSON guards and a non-zero CRS energy gate.

### 3. `NoChronos v1.1` — Ten Cross-Band Clock Observations (`PCI=415` + `PCI=94`) & NVS-Persisted `nr_scan`
Fixing the `cfo_hz=0` sinc null in `lte_verify_40m` (under `-6.67 ppm` XTAL offset at `2132.5 MHz`, `+14.2 kHz` residual CFO hit `sinc(14.2/15)^2 = 0.003`), correcting the `lo_res_mhz` sign, removing the 2-burst PSS early-exit break, and tightening `shifts` (`6` cold / `1` locked) yielded a **`5.0×` throughput jump** (`seq=24` `18 pts` → `seq=27` **`90 pts`**, `3/4` SSS hits passing `40 MS/s` verification):

| `seq` | Freq (MHz) | Band / Duplex | PCI | Verification | BW / Ports / SFN | SNR (dB) | XTAL Offset |
|---:|---:|---|---:|---|---|---:|---:|
| `18` | `1937.5` | B2 PCS (FDD) | `415` | **CRC16 MIB** | `75 PRB / 15 MHz`, `2P`, `SFN=346` | `19.5 dB` | `-6,539 ppb` |
| `18` | `2605.0` | B38/B41 (TDD) | `415` | `SSS+40M` | — | `9.9 dB` | `-6,608 ppb` |
| `19` | `1937.5` | B2 PCS (FDD) | `415` | `NoRadar M=128` | `75 PRB / 15 MHz`, `2P` | `18.2 dB` | `-6,670 ppb` |
| `27` | `2132.5` | B66 AWS (FDD) | `94` | `SSS+40M` | — | `6.7 dB` | **`-6,703 ppb`** |
| `27` | `1937.5` | B2 PCS (FDD) | `415` | **CRC16 MIB** | `75 PRB / 15 MHz`, `2P`, `SFN=885` | `2.2 dB` | `-6,180 ppb`‡ |
| `27` | `2162.5` | B66 AWS (FDD) | `94` | `SSS+40M` | — | **`12.4 dB`** | **`-6,634 ppb`** |
| `28` | `2162.5` | B66 AWS (FDD) | `94` | `NoRadar` lock | — | — | **`-6,564 ppb`** |
| `29` | NVS | `nr_scan` `n66/n41/n2/n7` | — | Persisted XTAL | **`1,802` pts (`1.95×` vs `v4`)** | — | **`-6,623 ppb`** |
| `30` | `2162.5` | B66 AWS (FDD) | `94` | `NoRadar M=128` | `25 PRB / 5 MHz`, `1P` CRS | `11.3 dB` | **`-6,618 ppb`** |
| `33` | `2132.5` | B66 AWS (FDD) | `94` | `NoAperture` lock | `dual_lock=0` (see above) | — | **`-6,493 ppb`** |

- **`seq=18` `PCI=415` cross-duplex ensemble:** `-6,574 ± 48.8 ppb` (`69 ppb` span across `667.5 MHz`).
- **`seq=27` `PCI=94` B66 pair:** `-6,703` & `-6,634 ppb` (`69 ppb` span across `30 MHz`); full 3-cell ensemble `-6,506 ± 284.1 ppb`, drift `+1.75 ppb/s` (‡ `seq=27` `1937.5 MHz` MIB was at low indoor `2.2 dB` SNR).
- **NVS-persisted crystal lock (`seq=29`):** Eliminated the cold LTE anchor search on `nr_scan`, boosting 120 s 5G NR coverage **`1.95×`** (`922` → **`1,802` pts**).

### 4. `No802154 v1.0` — Simultaneous 6-Ch `40 MS/s` / 3-Ch `16 MS/s` Zigbee, Thread & Matter DSSS
A receive-only IEEE 802.15.4-2020 O-QPSK half-sine DSSS receiver (`6,704 B` `.text+.rodata`, `0 B` `.bss`, `160 B` max Xtensa stack, PAN/MAC addresses strictly omitted) running live on the bare ESP32-S3:

![No802154 Simultaneous 6-Channel Zigbee/Thread/Matter DSSS Receiver on ESP32-S3](docs/figures/fig4_no802154_wideband_dsss.png)

- **Live `seq=26` (`74.4 s`, `gain=48`):** **`720` simultaneous channel-dwells** across `Ch 11..26` (`2405–2480 MHz`): `60 × 6-ch` at `40 MS/s` (`360` dwells) + `120 × 3-ch` at `16 MS/s` (`360` dwells), zero panics, zero false positives (`sfd=0, crc=0` honest null on live frames). Channel energy resolves local Wi-Fi Ch 6 (`2435–2445 MHz`, `-26..-29 dBFS`) and Ch 11 (`2460 MHz`, `-28 dBFS`) against quiet Zigbee `Ch 24–26` (`-35..-37 dBFS`).
- **Host verification (`-Werror`):** `16 MS/s` 3-ch simultaneous (`Ch 11/12/13`, CFO `+38/-24/+61 kHz`): **`3/3` CRC-16**, CFO error `<= 13 Hz`; `40 MS/s` 6-ch collision-in-time: **`4/4` CRC-16**, **`0` bleed**; Delta #27 fault injections: **`6/6` PASS**.

### 5. Engineering Candor: The `v5 seq=26` Pre-Fix Circuit-Breaker Catch
On pre-fix `v5.0.0`, `seq=26` (`No802154`) triggered the dual-OTA circuit breaker (`expected_seq=26, last_seq=25, cb_tripped=true`, panic code `4`, clean auto-return to `ota_1`). Root cause: `esp_sdr_rx_capture_span_at()` prepends `1..255` bank-0 seam words plus bank-switch late words, so `span.count` exceeds `ESP_SDR_RX_SPAN_MAX` (`46,080`); copying `span.count` into a `46,080`-word PSRAM buffer corrupted the TLSF heap footer on `free(buf)`. Fixed by allocating `ESP_SDR_RX_SPAN_MAX + 2048U` words, clamping `copy_n = min(span.count, ESP_SDR_RX_SPAN_MAX)`, and calling `vTaskDelay(1)` per channel. Clearing the CB reset `expected_seq` from `26` to `25`, so fixed `v5.0.0` (`seq=26..30`) and `v6.0.0` (`seq=31..33`) sweeps ran **`8/8` clean with `0` CB trips**.

---

## Nine-Stack Footprint & Empirical Ablations (`ESP-IDF v6.1.1`, `no_tx.cmake`: PASS)

![Piranesi-SDR-Suite v6.0.0 Footprint & Ablations](docs/figures/fig6_nine_frontiers_footprint.png)

Combined 9 PHY stacks: **`116,119 B` (`113.40 KiB`) `.text+.rodata`**, **`131 B` `.bss`**. Runner + CLI: `38,099 B` (`37.21 KiB`).
Total firmware images:
- **SenseCAP Watcher (`6 MiB` OTA slot):** **`386,128 B`** (`0x5e450`, **`93.9%` free**), SHA-256 `62af1134f576b3607c7129c6493923539874ac766e786f5e6e1671de9d4a91bb`
- **M5StickS3 (`3 MiB` OTA slot):** **`385,936 B`** (`0x5e390`, **`87.7%` free**), SHA-256 `c9e989cf6b5a54da9694f9388a2099351fcd4285de9b90296df8a3616098d5f1`

| Frontier | Standalone Repo / PR | `.text + .rodata` | Max DSP Stack | Verification |
|---|---|---:|---:|---|
| 5G NR SSB/MIB + SIB1 | [`jonathanmuller/NoModem#71`](https://github.com/jonathanmuller/NoModem/pull/71) | `35.7 KiB` | Bounded, zero heap | 8/8 host SIB1 tests (`-Werror`); `1,802` live pts (`seq=29`) |
| `NoRadar v1.2` + `NoAperture` | [`P1R4N351/NoRadar`](https://github.com/P1R4N351/NoRadar) (`v1.2.0`) | `29.1 KiB` | `736 B` / `560 B` (`noradar_process_cpi`) | 2 live `M=128` sites (`20.0 / 20.6 dB`); MTI `14.3→26.7 dB`; host AP80 `14.8×` CLEAN; live `seq=33` `10/10` `80M`, `dual_lock=0` |
| DJI OcuSync / DroneID | [`P1R4N351/NoDroneID`](https://github.com/P1R4N351/NoDroneID) | `11.1 KiB` | `208 B` (`bcjr_siso_sliding`) | `7,200/7,200` OTA DJI Mini 2; `0/20` → `18/20` rescue |
| 2.4 GHz LoRa / ELRS | [`P1R4N351/NoLoRa-2.4`](https://github.com/P1R4N351/NoLoRa-2.4) | `8.9 KiB` | Zero heap | 3-bank gapless `46,080`-sample CSS demod |
| NASA DSN S-Band | [`P1R4N351/NoDSN`](https://github.com/P1R4N351/NoDSN) (`v1.1`) | `7.0 KiB` | `608 B` (`dsn_viterbi`) | Dual-basis `RS(255,223)` + `-8.2 dB` DC-notch ablation |
| **BLE `1M/2M` + Blind Data-Hop** | **[`P1R4N351/NoBLE`](https://github.com/P1R4N351/NoBLE) (`v1.0.0`)** | **`6.9 KiB`** | **`256 B`** | **`79/79` live `80M` spans, `45` CRC-24 1M, `2` dhop, `625 µs` `24 MHz` hop-pair** |
| IEEE 802.15.4 (Zigbee/Thread/Matter) | [`P1R4N351/No802154`](https://github.com/P1R4N351/No802154) (`v1.0.0`) | `6.5 KiB` | `160 B` | 3-ch `16M` `3/3`, 6-ch `40M` `4/4`, `720` live dwells (`seq=26`) |
| nRF24 / Unifying / ANT+ | [`P1R4N351/NoShockBurst`](https://github.com/P1R4N351/NoShockBurst) | `4.8 KiB` | Zero heap | 1/2 Mbps GFSK E2E |
| CCSDS S-Band | [`P1R4N351/NoSBand`](https://github.com/P1R4N351/NoSBand) | `3.4 KiB` | `608 B` (`ccsds_viterbi_decode`) | `r=1/2 K=7` Viterbi + ASM |

Upstream Bruce firmware PR: [`BruceDevices/firmware#3268`](https://github.com/BruceDevices/firmware/pull/3268).

---

## Honest Science: Live Nulls & Repeatability Log

| `seq` | Ver | Mode / Band | Dwell (s) | Key Metric | Outcome |
|---:|---|---|---:|---|---|
| 2 | 1.0 | `nr_scan` `n66` | 20.3 | `216` pts | Null (1 burst/GSCN baseline) |
| 3 | 2.0 | `nr_scan` `n66` | 60.0 | `PSS=0.196` @ `2120450 kHz` | `PCI=918, SFN=286` — uncorroborated on `seq=7, 13, 23, 29` |
| 4–5, 7–8 | 2.0 | `nr_scan` `n2/n41/n66/n7` | 45–120 | `329–1,495` pts | Null (`0` cells) |
| 12–14 | 3.0 | `nr_scan` `n41/n66/n2` | 120.1 | `643–1,152` pts | Null (`0` cells, `0` SIB1) |
| 20–22 | 4.0 | `NoRadar` B41/B2 | 60–95 | `M=0` | Honest nulls: marginal indoor lock window |
| 23 | 4.0 | `nr_scan` `n66/n41/n2/n7` | 120.1 | `922` pts, `xtal=0` | Null (cold LTE anchor found `0` cells) |
| 24 | 5.0-pre | `NoChronos` 5 MHz | 95.0 | `pts=18`, `bpci=94`, `vh=0` | Discovered `2132.5 MHz PCI=94`; rejected by `cfo_hz=0` sinc null |
| 25 | 5.0-pre | `NoRadar` B2 | 75.1 | `M=0` | Pre-fix null before early-exit / shift / verify-CFO fixes |
| 26 | 5.0-pre | `No802154` | — | `cb_tripped=true` | Caught PSRAM span-seam overflow; clean auto-return to `ota_1` |
| 26 | 5.0 | `No802154` | 74.4 | `720` dwells, `sfd=0, crc=0` | Honest null on live 802.15.4 frames; mapped Wi-Fi Ch 6/11 vs Ch 24–26 |
| 28 | 5.0 | `NoRadar` B66 | 85.1 | `PCI=94` `-6,564 ppb`, `M=0` | Locked cell, exhausted `85 s` budget before CPI (resolved at `120 s` in `seq=30`) |
| 29 | 5.0 | `nr_scan` `n66/n41/n2/n7` | 120.0 | **`1,802` pts**, `xtal=-6,623` | Honest null (`0` cells indoors; `1.95×` faster than `seq=23`) |
| **33** | **6.0** | **`NoAperture` B66** | **48.1** | **`10/10` `80M`, `PCI=94` `-6,493`, `dual_lock=0`** | **Honest null: `45 s` scan fallback (`2117.0` guard) + omitted `t_sf0_cal` zeroed `h1/h2` (vacuous `xcoh=18.1 dB`, raw `-inf`)** |

---

## Reproducing the Figures & Raw Data

```sh
python3 scripts/plot_showcase.py
```

- [`data/watcher_810mhz_spectrum.json`](data/watcher_810mhz_spectrum.json) — 406-point (`1842–2651 MHz`) measured Welch PSD & `24.0 MHz` harmonic comb.
- [`data/watcher_rooftop_census_chronos.json`](data/watcher_rooftop_census_chronos.json) — `seq=15..18` RF linearity ablation, `seq=24` vs `seq=27` 5-MHz ablation, decoded `PCI=415` & `PCI=94` cells, and 10-point `NoChronos` metrology.
- [`data/watcher_noradar_bistatic.json`](data/watcher_noradar_bistatic.json) — Delta #27 host MTI verification, live `seq=19` (`PCI=415`) & `seq=30` (`PCI=94`) `40 MS/s` 48-tap PDPs, MIMO, and `16×16` Range-Doppler crops.
- [`data/watcher_no802154_wideband.json`](data/watcher_no802154_wideband.json) — `No802154 v1.0.0` host multi-CFO / collision-in-time tests, `seq=26` pre-fix seam-overflow forensics, and live `720`-dwell `Ch 11..26` energy survey.
- [`data/watcher_noble_wideband.json`](data/watcher_noble_wideband.json) — `NoBLE v1.0.0` host WOLA tests, live `seq=31` (`79/79` `80 MS/s` spans, `21` BLE 1M, `2` blind data hops) + `seq=32` (`24` BLE 1M, live `24.0 MHz` `Ch 37 -> Ch 38` hop-pair in `625 µs`), RF-ordered `Ch 0..39` spectrum, zero MAC/AA/payload.
- [`data/watcher_noaperture_80m.json`](data/watcher_noaperture_80m.json) — `NoRadar v1.2.0` (`NoAperture`) host `4096`-pt `15 kHz` 1D CLEAN tests (`14.8×` FWHM) and honest live `seq=33` record (`10/10` `80 MS/s` spans, `dual_lock=0` root cause, `xcoh_valid=false`).
- [`data/watcher_campaign_log.json`](data/watcher_campaign_log.json) — all `34` dual-OTA sweeps, exact `v6.0.0` binary SHA-256s, and ELF object breakdown.
- Prebuilt binaries and `SHA256SUMS.txt` are attached to the [`v6.0.0` GitHub Release](https://github.com/P1R4N351/Piranesi-SDR-Suite/releases/tag/v6.0.0).

## License

AGPL-3.0-or-later. Strictly receive-only (`no_tx.cmake` enforced).
