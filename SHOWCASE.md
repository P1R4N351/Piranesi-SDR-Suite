# Piranesi-SDR-Suite v3.0.0 — Community Showcase

**Six complete receive-only physical-layer SDR stacks + an 810 MHz live RF spectrum analyzer running on a bare ESP32-S3 with zero external radio hardware — packed into 320 KiB.**

![810 MHz Live RF Spectrum from a Bare ESP32-S3](docs/figures/fig1_810mhz_esp32s3_spectrum.png)

---

## Highlights

1. **810 MHz Live Spectrum Survey (`1842–2651 MHz`, 406 channels, 2 MHz step)** on a stock Seeed SenseCAP Watcher (internal 2.4 GHz PCB antenna, zero external LNA/SDR/dongle):
   - **`404 / 406` PLL-locked** at fixed manual RX gain `50` in **`14.3 s` total** (`7.15 s` low half + `7.15 s` high half).
   - **`48.1 dB` observed dynamic range** (`-88.2` to `-40.1 dBFS`) with **zero saturation**.
   - Maps rooftop cellular downlinks directly through 6th-floor glazing:
     - **3GPP `n41` / B41**: `2607 MHz` (`-50.8 dBFS`), `2603 MHz` (`-52.4 dBFS`), `2639 MHz` (`-65.6 dBFS`)
     - **3GPP `n66` / B66**: `2132 MHz` (`-57.6 dBFS`), `2162 MHz` (`-60.4 dBFS`), `2138 MHz` (`-64.4 dBFS`)
     - **3GPP `n2` / B2**: `1940 MHz` (`-68.0 dBFS`)
     - **2.4 GHz ISM**: `2441 MHz` (`-40.0 dBFS`), `2453 MHz` (`-50.2 dBFS`), `2467 MHz` (`-51.8 dBFS`), `2405 MHz` (`-60.1 dBFS`, `14.8 dB` narrowband spike)
   - Reveals the **`2210 MHz` 5/6 LO divider boundary** and an unshielded **`24.0 MHz` internal clock harmonic comb** across the quiet S-band (`2256, 2280, 2304, 2328, 2352, 2376 MHz`).

2. **`NoDSN` v1.1 Zero-IF DC-Notch Ablation (Unmasking the Board's Own `2280 MHz` Clock Harmonic)**:
   - Adding per-segment complex I/Q mean subtraction + a `±47 kHz` DC-bin notch (`DSN_DC_NOTCH_BINS=4`) cut peak indoor false-positive SNR by **`8.2 dB`** (`31.9 dB @ 2245 MHz` → `23.7 dB @ 2278 MHz`, `20/20` → `19/20` hits).
   - Cross-referencing against the 810 MHz spectrogram proved *why* the remaining `19/20` indoor hits persist: **`2280 MHz = 95 × 24 MHz = 57 × 40 MHz XTAL`** sits inside the `±8 MHz` Nyquist window of `16 MS/s` captures across `2272–2288 MHz`. Anyone hunting faint S-band carriers on an ESP32-S3 needs **harmonic-comb blanking** and baseline subtraction — a DC notch alone is necessary, not sufficient.

3. **Real Over-the-Air DJI Mini 2 Rescue (`NoDroneID`)**:
   - **7,200 / 7,200 (100%)** bit-for-bit 3GPP TS 36.212 Rate-1/3 LTE Turbo match against a real OTA DJI Mini 2 capture (`mini2_sm`).
   - Under `16 MS/s` 11-bit IQ + AWGN (`σ=225`): **Chase-only decoded `0/20` frames; Max-Log-MAP sliding-window BCJR Turbo decoded `18/20` (90%)** with **`208 B` max Xtensa stack**.

4. **Six Complete Receive-Only PHY Pipelines in `69.8 KiB` of DSP Code+Tables** (complete firmware `320 KiB`, **95% free** on SenseCAP Watcher's 6 MiB OTA slot, **90% free** on M5StickS3's 3 MiB slot):
   - Compile-time `no_tx.cmake` gate runs `nm` post-link and fails the build if any `esp_sdr_dac_*` or `esp_sdr_tx_*` symbol is linked (`PASS` on both targets).
   - `14 / 14` sequential live dual-OTA sweeps on hardware returned automatically to the host firmware with **zero circuit-breaker trips** (`expected_seq = 14, last_seq = 14, cb_tripped = false`).

![Empirical Verification: Artifact Elimination, Real OTA Turbo Rescue & Honest Nulls](docs/figures/fig2_empirical_verification.png)

---

## Honest Science: Live 5G NR Results & Nulls

The 5G NR pipeline in v3.0.0 upgrades from staggered multi-burst whole-MHz sweeps (v2) to:
- **Fast band energy ranking** (sorts GSCNs descending by 2 MHz bucket power before spending dwell time),
- **Exact-kHz LO tuning** (`esp_sdr_set_freq_khz`, fixing the `esp_sdr_fofs_khz` reset bug on subsequent whole-MHz tunes),
- **22-burst cycle-locked 20 ms SSB capture** (`sdr_os_init()` + `sdr_cycles64()` + `nr_align_slot_cycles()`),
- **Live CORESET#0 → Type0-PDCCH (Polar SCL) → PDSCH (LDPC BG2) → ASN.1 UPER SIB1 decoding**.

| `seq` | Ver | Band | Dwell (s) | Bursts | Best PSS | Freq (kHz) | Result |
|---:|---|---:|---:|---:|---:|---:|---|
| 2 | 1.0 | `n66` | 20.3 | 216 | — | — | Null (1 burst/GSCN baseline) |
| 3 | 2.0 | `n66` | 60.0 | 725 | `0.196` | `2120450` | `PCI=918`, `SFN=286`, `SNR=-5.9 dB`, `CFO=+464,125 Hz` — **uncorroborated** on `seq=7` & `seq=13` |
| 4 | 2.0 | `n2` | 60.1 | 730 | `0.107` | `1959650` | Null (`0` cells, `0` MIB) |
| 5 | 2.0 | `n41` | 60.0 | 329 | `0.112` | `2510550` | Null (`0` cells, `0` MIB) |
| 7 | 2.0 | `n66` | 120.1 | 1,495 | `0.120` | `2114550` | Null (`0` cells, `0` MIB; did not repeat `PCI=918`) |
| 8 | 2.0 | `n7` | 45.0 | 539 | `0.129` | `2642550` | Null (`0` cells, `0` MIB) |
| 12 | 3.0 | `n41` | 120.1 | 643 | `0.119` | `2596950` | Null (`0` cells, `0` MIB, `0` SIB1) |
| 13 | 3.0 | `n66` | 120.1 | 1,141 | `0.122` | `2168650` | Null (`0` cells, `0` MIB, `0` SIB1) |
| 14 | 3.0 | `n2` | 120.1 | 1,152 | `0.109` | `1952650` | Null (`0` cells, `0` MIB, `0` SIB1) |

**Why strong carriers at `2132`, `2162`, and `2607 MHz` yielded `0` confirmed NR SIB1 indoors:**
1. Many screaming North American AWS/PCS/2.5 GHz carriers (`B66`, `B2`, `B41`) are **LTE** (which puts PSS/SSS on the 100 kHz raster rather than the 5G NR GSCN raster) or DSS/narrow-beam FR1 carriers with high building-penetration loss.
2. The Watcher's internal `2.4 GHz` PCB antenna is untuned at `1.9–2.6 GHz` and sits inside an unshielded enclosure (hence the `24.0 MHz` clock comb raising the noise floor across `2.25–2.65 GHz`).
3. `seq=3` (`PCI=918, SFN=286`) is explicitly flagged as **uncorroborated** rather than cherry-picked: either a brief fading peak (`PSS=0.196`) or a rare CRC24C false positive. Outdoor line-of-sight testing with a proper antenna or M5StickS3/external dipole is the logical next experiment.

---

## Architecture & Resource Footprint

![Piranesi-SDR-Suite v3.0.0 Footprint](docs/figures/fig3_six_frontiers_footprint.png)

| Frontier | Standalone Repo | `.text + .rodata` | Max DSP Stack | Verification |
|---|---|---:|---:|---|
| 5G NR SSB/MIB + SIB1 | Upstream PR: [`jonathanmuller/NoModem#71`](https://github.com/jonathanmuller/NoModem/pull/71) | `34.7 KiB` | Bounded, zero heap | 8/8 host SIB1 tests (`-Wall -Wextra -Werror -Wshadow -Wconversion`) |
| DJI OcuSync / DroneID | [`P1R4N351/NoDroneID`](https://github.com/P1R4N351/NoDroneID) | `11.1 KiB` | `208 B` (`bcjr_siso_sliding`) | `7,200/7,200` exact OTA DJI Mini 2 bits; `0/20` → `18/20` rescue |
| 2.4 GHz LoRa / ELRS | [`P1R4N351/NoLoRa-2.4`](https://github.com/P1R4N351/NoLoRa-2.4) | `8.9 KiB` | Zero heap | 3-bank gapless `46,080`-sample CSS demod |
| NASA DSN S-Band | [`P1R4N351/NoDSN`](https://github.com/P1R4N351/NoDSN) (`v1.1`) | `7.0 KiB` | `608 B` (`dsn_viterbi`) | Annex F dual-basis `RS(255,223)` 80B burst + 6/6 faults incl. DC bias |
| nRF24 / Unifying / ANT+ | [`P1R4N351/NoShockBurst`](https://github.com/P1R4N351/NoShockBurst) | `4.8 KiB` | Zero heap | 1/2 Mbps GFSK E2E |
| CCSDS S-Band | [`P1R4N351/NoSBand`](https://github.com/P1R4N351/NoSBand) | `3.4 KiB` | `608 B` (`ccsds_viterbi_decode`) | `r=1/2 K=7` Viterbi + ASM |

Upstream Bruce firmware PR: [`BruceDevices/firmware#3268`](https://github.com/BruceDevices/firmware/pull/3268) (exact-kHz `6/5` divider fix + `nr_align_slot_cycles` + cycle-locked capture).

---

## Reproducing the Figures & Raw Data

All plots in this document are generated directly from the sanitized hardware logs under `data/`:

```sh
python3 scripts/plot_showcase.py
```

- [`data/watcher_810mhz_spectrum.json`](data/watcher_810mhz_spectrum.json) — 406-point (`1842–2651 MHz`) measured Welch PSD array, peaks, and observed `24.0 MHz` harmonic comb lines.
- [`data/watcher_campaign_log.json`](data/watcher_campaign_log.json) — all 14 live Watcher sweeps (`seq=1..14`), `NoDSN` DC-notch ablation, `NoDroneID` OTA ablation, and exact ELF object sizes.
- Prebuilt binaries and `SHA256SUMS.txt` are attached to the [`v3.0.0` GitHub Release](https://github.com/P1R4N351/Piranesi-SDR-Suite/releases/tag/v3.0.0).

## License

AGPL-3.0-or-later. Receive-only (`no_tx.cmake` enforced).
