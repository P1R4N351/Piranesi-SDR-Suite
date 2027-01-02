# Piranesi-SDR-Suite

## v15.0.1 patch

This patch validates NoOTDOA decoder inputs, respects the scan deadline, and handles failed retunes safely. The release includes the two suite images used in the following on-device checks. [Firmware and SHA-256 checksums](https://github.com/P1R4N351/Piranesi-SDR-Suite/releases/tag/v15.0.1)

| Board | OTDOA run | Automatic return and reconnect |
|---|---|---|
| SenseCAP Watcher | Seq 48 completed in 27.903 s with 164 captures. The full SD record reported `reason=done`. | Returned to the Watcher app and reconnected to its bridge. The circuit breaker stayed clear. |
| M5StickS3 | Seq 1501001 completed in 57.051 s with 344 captures. The return app read the matching NVS result. | Returned to the temporary dual-OTA bench app and renewed its WPA2 connection with a second DHCP exchange. The original factory-only Bruce image was restored and verified byte for byte after the test. |

The captures and footprint figures below describe the v15.0.0 release.

Receive-only dual-OTA ESP32-S3 SDR suite combining **seventeen complete modemless RF pipelines** plus a **canary-gated FAT32 microSD App Vault (`/sdcard/piranesi/apps/`) and lossless RF science data recorder (`/sdcard/piranesi/sdr/`)** — featuring **`NoOTDOA v1.0.0`** (receive-only LTE cross-band timing and co-channel SIC on ESP32-S3), **`NoUMTS v1.0.0`** (the first bare `$5` ESP32-S3 **3GPP TS 25.211/25.212/25.213 3G UMTS / WCDMA `3.84 Mcps` CDMA** receiver — completing all four cellular generations **`2G GSM + 3G UMTS + 4G LTE + NB-IoT + 5G NR`** on one Wi-Fi MCU, **64 days before Canada's March 1, 2027 3G shutdown**, `16.5 KiB`, `0 B` `.bss`, live dual-site `1947.5 MHz` `UARFCN 9737` locks: Home `PSC=476 +16.3 dB`, Workshop `seq=45 PSC=370 +13.2 dB`), **`NoWiFi6 v1.0.0`** (`11.4 KiB`, `0 B` `.bss`, `4/4` live `802.11ax` `HE-SU` incl. `1024-QAM MCS=11`, `0/366` workshop false HE), **`NoNBIoT v1.0.0`** (`15.5 KiB`, `0 B` `.bss`), **`NoGSM v1.0.0`** (`11.5 KiB`, `0 B` `.bss`), **`NoBTClassic v1.0.0`** (`8.3 KiB`, `0 B` `.bss`), **`NoDECT v1.1.0`** (`4.9 KiB`, `0 B` `.bss`), **`NoPresence v1.0.0`**, **`NoAperture` (`NoRadar v1.2.1`)**, **`NoBLE v1.0`**, **`NoChronos v1.1`**, **`No802154 v1.0`**, and an **`810 MHz` live spectrum analyzer (`1842–2651 MHz`)** — in **`619.4 KiB`** (`634,256 B`) with automatic OTA slot return, hard watchdog timer, and interactive USB/UART CLI.

> See **[SHOWCASE.md](SHOWCASE.md)** for full live hardware measurements across **`804/804` cumulative live `80 MS/s` spans (`100.0%`: `454` Watcher + `350` M5StickS3)**, **`48/48` Watcher dual-OTA auto-returns** (`0` CB trips on `v6–v15`), 15 publication-grade 300-DPI figures, live `NoOTDOA v1.0` (`fig15`), live `NoUMTS v1.0` (`fig14`), live `NoWiFi6 v1.0` (`fig13`), live `NoNBIoT v1.0` (`fig12`), live `NoGSM v1.0` (`fig11`), live `NoBTClassic v1.0` (`fig10`), live `NoDECT v1.1` (`fig9`), live `NoPresence` + empty-room control (`fig8`), live `NoAperture` `dual_lock=1` (`seq=35`), live `NoBLE` (`53` CRC-24 1M), SD App Vault & Delta #27 canary rejection proof, and honest nulls.

![Cross-band LTE timing and SIC measured on ESP32-S3](docs/figures/fig15_nootdoa_sic_rstd_live.png)

## Integrated Frontiers (`v15.0.0`, all receive-only)

0. **`NoOTDOA`** — LTE synchronization timing, four-pass co-channel SIC, and experimental PRS correlation. Run `otdoa [b2|b66|b41|b3|all] [s]` over USB/UART, or use OTA mode `all` with band `0` for the combined scan and band `18` for the Band 3 control. The archived v15.0.0 captures logged five LTE carrier locks at Workshop and three at Home. Four Workshop triangle closure residuals ranged from 2.9 to 12.4 ns in magnitude, and the Home residual was 26.2 ns. Each site's Band 3 scan yielded 0 locks in 14 captures. See the [measurement definition and limitations](SHOWCASE.md#nootdoa-v100--cross-band-lte-timing-and-sic-on-esp32-s3) and the [published capture data](data/nootdoa_live.json).

1. **`NoUMTS v1.0.0` (`lora24_all` `band=2|7` | CLI `umts [b2|b4|b3|b1] [s]`)** — Pure-software **3GPP TS 25.211 / 25.212 / 25.213 3G UMTS / WCDMA (`3.84 Mcps` FDD)** receiver ([`P1R4N351/NoUMTS v1.0.0`](https://github.com/P1R4N351/NoUMTS), **`16,885 B`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn; `NOUMTS_RX_ONLY=1`; public PHY sync/pilot/timing only, zero `MCC/MNC/LAC/RAC/CellID/IMSI/TMSI/voice/SMS`**). Official ETSI V18.0.0 `64×15` SSC Table 4, GF(2) Gold LFSR jump, exact Fig 14 Antenna-2 CPICH + STTD-invariant CFO + closed-form `(h1, h2)` separation, exact `0x11Du/0x1AFu` `K=9` Viterbi + reverse-order `CRC-16`, and TS 25.211 §5.3.3.3.1 Alamouti STTD P-CCPCH extractor with cross-slot CFO phase derotation. **Host `-Werror`: `8/8` PASS (`P10_FN_LEN_CHECK bad=0`, incl. `TEST 8` `PSC=476 STTD=1 SFN=1784 pt=3 374/540`). Live dual-site `1947.5 MHz` (`UARFCN 9737`, `sttd=0`): Home (`M5StickS3`) `PSC=476 (grp=59)`, `Ec/Io=-7.8 dB`, `CPICH SNR=+16.3 dB`, `tau=58.0 ns`, `IRAM+O3` `dt=8.96 ms` (`212/540` bits, `3/3` sweeps `lk=10/10`, honest `bch=0`); Workshop (`Watcher seq=45`, `42.0 s`, `2,292 B` SD) `PSC=370 (grp=46)`, `Ec/Io=-10.9 dB`, `CPICH SNR=+13.2 dB`, `CFO=+707 Hz (+0.36 ppm)`, `rx=12`, `tau=110.7 ns`, `0` false candidates. Controls: B4 AWS `0` locks (Home + `seq=44`), B3 DCS `0/28` P-SCH (`max_p=7.7 dB`).**

2. **`NoWiFi6 v1.0.0` (`selftest` `band=7|18|19|1|6|11` | CLI `wifi6 [0|1|6|11] [secs]`)** — Pure-software **Wi-Fi 6 (`802.11ax` `HE`) + `802.11n` (`HT-MF` `CRC-8`) + `802.11a/g` (`L-SIG`)** preamble decoder on a bare Wi-Fi 4 ESP32-S3 (`11,685 B`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn; `NOWIFI6_RX_ONLY=1`; PHY metadata only, zero PSDU/MAC/BSSID/SSID/STA-ID). Simultaneous tri-channel `Ch 1+6+11` from one `80 MS/s` snapshot (`31`-tap Blackman `9.5 MHz` FIR, `-61.7 dB @ 16.25 MHz`), coherent `128`-sample `L-LTF` lock, `RL-SIG >= 0.60` + 52-tone `HE-SIG-A` (`13×4`, `CRC-4`), `256`-subcarrier `HE-LTF` `tau_rms_ns`. **Host `-Werror`: `7/7` PASS (`7/7` fault injections). Live Home (`M5StickS3`, 2 runs): `135` fr (`123` `11g`, `8` `11n`, **`4` `802.11ax` `HE-SU`** — `4/4` `RL-SIG >= 0.984`, `CRC-4`, `L_LENGTH % 3 == 1`; `3/4` `HE-LTF` `tau=159.9–319.6 ns`; **`MCS=11` `1024-QAM 5/6`** decoded `-25 MHz` off-center in `80 MS/s`). Live Workshop (`Watcher seq=42`, `89.0 s`, `4,459 B` SD): `366` fr (`237` `11g`, **`129` `11n` `CRC-8`** across 5 CFO clusters up to `35.5 dB` SNR, **`0/366` false-HE negative control**).**

2. **`NoNBIoT v1.0.0` (`selftest` `band=2|3|41|66` | CLI `nbiot [b2|b66|b3|b7|all] [secs]`)** — `16.000 -> 15.360 MS/s` `M=64` 2×-oversampled 4-tap WOLA polyphase DFT (`60` channels @ `240.0 kHz`, `14.4 MHz` span), 2-stage narrowband decimation (25-tap `360 kHz` Hann AA + 33-tap `105 kHz` Blackman `nb_lpf`, `-47.9 dB @ 240 kHz`), `min_e` float32 prefix-sum cancellation guard, `2,016`-hypothesis NSSS (`ZC N=131`, Hadamard `b_q` masks), `1P/2P` Rel-13/14 NRS + Alamouti SFBC + `r=1/3 K=7` TBCC Viterbi + `CRC-16` (`15,857 B`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn; public broadcast PHY timing/mode only, zero IMSI/TMSI/MAC/MCC/MNC/TAC/CellID). **Host `-Werror`: `7/7` PASS (`TEST 7` `+10 dB` adjacent 5 MHz LTE 15 kHz away -> `rz=0.90, mf=0.97, PCI=291, SFN=612`). Live `M5StickS3` 3-run ablation: `nbiot_wait_until_near()` restored capture yield from `28%/25%` (`3 ms` IRQ-wait drop) to `100.0%` (`72/72` wideband = `4,320` channel-captures, `60/60` narrowband anchors); honest null `max_rz = 0.302` (B2) / `0.310` (B66) / `0.300` (B3 NA ctrl), `nb_mf = 0.091 / 0.120`, `0` false positives.**

3. **`NoGSM v1.0.0` (`lora24_elrs` `band=0|18|19` | CLI `gsm [pcs|dcs] [secs]`)** — Mixed-radix `M=80` (`5×16`) 2×-oversampled 4-tap WOLA polyphase DFT (`16.000 MS/s / 80 = 200.000 kHz` exact 3GPP TS 45.002 grid, `-100 kHz` pre-shift + `.500 MHz` guard-gap LOs, `lpf=42` anti-aliasing), median-floor FCCH tone detector (`>= 6.0 dB`, `[45, 90] kHz`, `rho >= 0.88`, burst contrast `>= 0.30`), CFO-invariant lag-1 differential Laurent SCH sync (`rho_sch >= 0.62`), exact complex `3×3` Cramer LS/MMSE EQ + 5-tap CIR, `r=1/2 K=5` Viterbi, and `CRC-10` (`11,733 B`, `0 B` `.bss`, `<= 60` lines/fn; public PHY sync only, zero voice/SMS/IMSI/TMSI). **Live Watcher `seq=41` (`v11.0.0-pre`, `LPF_AUTO`, `4,823 B` SD record) vs tightened `M5StickS3` `v11.0.0` (`lpf=42`): `40×` FCCH suppression (`477 → 12` PCS-1900, `0` DCS-1800), `10.5×` SCH false-sync drop (`62.1% → 5.9%` PCS, `0%` DCS), `-5.8 → -0.3 dB` seam-alias fix at `1975.0 MHz`, honest null `0/140` live SCH indoors.**

2. **`NoBTClassic v1.0.0` (`lora24_all` `band=0` | CLI `btclassic [s]` / `btcl [s]`)** — Mixed-radix 2×-oversampled 4-tap WOLA polyphase DFT (`M=80` 69-ch @ `80 MS/s`, `M=40` 35-ch @ `40 MS/s`), exact `BCH(64,30)` (`0x585713DA9`) with Barker bit-0/bit-63 disambiguation, `1/3`-FEC header verifier, `BR/EDR/ID` classifier, steady-plateau OLS `h ∈ [0.24, 0.365]` BLE gate, and salted FNV-1a 16-bit `piconet_hash16` (`8,544 B`, `0 B` `.bss`, `<= 60` lines/fn; raw LAP/payload never stored/emitted). **Live `222/222` `80 MS/s` 69-ch spans (`118` Watcher `seq=39` + `104` M5StickS3 = `100.0%`), `ac=73` (`32` ch, `3` piconets `0x865b`/`0x0712`/`0x67e2`, `3,703 B` SD record) + `ac=12` (`8` ch, `0xfaaf`, `12/12 fec=18`), and live AFH Wi-Fi Ch 6 avoidance hole (`ch 23..53 = 0/73` W, `0/12` S3).**

3. **`NoDECT v1.1.0` (`lora24_lora` `band=0|18|19` | CLI `dect [us|eu] [secs]`)** — Raw-IQ `16/40 MS/s` simultaneous 5-ch US DECT 6.0 (`1920–1930 MHz`) & 10-ch EU DECT (`1880–1900 MHz`) GFSK/TDMA receiver (`5,040 B`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn, salted FNV-1a 16-bit RFPI hashing; raw 40-bit RFPIs never emitted). `v1.1.0` moves LO `+0.864 MHz` (`1925.856 MHz` US6 / `1889.568 MHz` EU) and subtracts capture-wide IQ DC mean. **Watcher `seq=37` (Ch 3 Cell 1 `Qt cn=9`, `2/8` CRC) + `seq=38` (Ch 0 Cell 2 `Qt cn=48`, `10/14` CRC, `1,538 B` SD) + `seq=40` (`v1.1.0` A/B, Ch 0 Cell 2 `4/10` CRC, `913 B` SD, Ch 2 dropped `-26.91 dB` `-28.00 → -54.91 dBFS`, `0 → 364` bursts, `0 → 2` syncs) = `16` live R-CRC-16 decodes. M5StickS3 `v1.1.0`: Ch 2 `-20.87 dB` (`-33.76 → -54.63 dBFS`, `0 → 12` bursts); EU control `-55.6 dBFS` clean floor.**

4. **`NoPresence v1.0.0` (`lora24_lora` `band=7` | CLI `presence [0|1|6|11] [secs]`)** — Raw-IQ `40/80 MS/s` blind IEEE 802.11-2020 `L-STF + L-LTF` passive Wi-Fi sensing (`10,738 B`, `0 B` `.bss`, `<= 60` lines/fn; zero Wi-Fi association, zero MAC/BSSID/SSID/payload). **`69/69` cumulative live tri-ch `80M` spans (`46` M5StickS3 + `23` Watcher `seq=36`).** M5StickS3: `8.7×` speedup, `0.17 ppm` dominant AP repeatability (`-8.40` vs `-8.23 ppm`). **Watcher `seq=36` empty-room control finding (`Ch 6`, `925` caps, `170` fr, `12/12` saturated links):** empty workshop triggered `ACTIVE_MOTION` (`rms=0.6524`) and marginal `resp=25.2 BPM / fap=0.0193` spur because zero-MAC `±3 ppm` CFO clustering alone merges distinct transmitters/states in dense rooms.

5. **`NoRadar v1.2.1` + `NoAperture` (`lora24_elrs` / `lora24_all` `band=2,7,41,66` | CLI `radar` / `aperture`)** — `40 MS/s` (`18.0 MHz`, `ΔR = 13.01 m/tap`) coherent passive bistatic Range-Doppler radar & 4-port MIMO tomograph (`M=128`, `PRF=200 Hz`, two-phase MTI, 2D CA-CFAR) plus single-LO `80 MS/s` dual-carrier interferometer with `4096`-pt `15 kHz` (`4.8794 m/tap`) 1D Complex Hogbom CLEAN. **Live `seq=35` (`piranesi-radar.bin` from SD): `dual_lock=1`, `34.5 MHz` (`2132.5 + 2167.0 MHz`, `PCI=94`, `-6,398 ppb`), `10/10` `80 MS/s` spans, `FWHM: 121.6 → 20.1 m` (`6.05×`), 4 reflectors, honest `xcoh=-7.46 dB`, `1,118 B` strict RFC-8259 SD record.**

6. **`NoBLE v1.0` (`lora24_lora` `band=41,66` / CLI `ble [41|66]`)** — Simultaneous 34-ch `80 MS/s` / 18-ch `40 MS/s` BLE `1M/2M` + blind GFSK data-hop SDR sniffer & `(CFO_ppm, mod_h)` RF silicon fingerprinter (`7,096 B`, `0 B` `.bss`, `256 B` stack; zero MACs, private AAs, or payloads). Live `seq=31+32+34`: **`144/144` `80 MS/s` spans (`100.0%`)**, `452` `40 MS/s`, **`53` CRC-24 BLE 1M**, **`2` blind data hops**, **`625 µs` `24.0 MHz` hop-pair**, and `seq=34` (`1,394 B` lossless SD record).

7. **SD App Vault & Lossless RF Recorder (`main/sdr_sd.c`, `Watcher VUI 2.11.27`)** — Canary-gated app staging in `/sdcard/piranesi/apps/` (`piranesi-{sdr,ble,radar}.bin`, Delta #27 rejected `69,632 B` forged `missing_auto_return_canary` image and unlinked it), non-reboot `sd_load_app` switching into `ota_1`, and lossless JSON + `manifest.ndjson` archival in `/sdcard/piranesi/sdr/`.

8. **`NoChronos v1.1` (`all` `band=41` / CLI `chronos`)** — 5-MHz wideband FDD+TDD 4G LTE cell/MIB decoder & NVS-persisted GPS-disciplined atomic clock reference (`11` live epochs across `PCI=415` & `PCI=94`, `seq=27` `90 pts` `5.0×` pre-fix).

9. **`No802154 v1.0` (`lora24_lora` `band=2` / CLI `zigbee` | `802154`)** — Simultaneous 6-ch `40 MS/s` / 3-ch `16 MS/s` IEEE 802.15.4-2020 O-QPSK half-sine DSSS receiver (`6,704 B`, `0 B` `.bss`, `160 B` stack, PAN/MAC omitted). Live `seq=26`: `720` channel-dwells across `Ch 11..26`.

10. **810 MHz Wideband Spectrum Survey (`all` `band=2,7` / CLI `spectrum`)** — 2 MHz step, 15-segment 1024-pt Hann Welch PSD, `404/406` PLL-locked in `14.3 s`, `48.1 dB` dynamic range.

11. **5G NR SSB/MIB + SIB1 (`nr_scan`)** — NVS-persisted LTE-crystal-disciplined (`seq=29`: `-6,623 ppb`, **`1,802` pts**, `1.95×` vs `v4.0.0`) across `n2`, `n7`, `n25`, `n38`, `n41`, `n66`.

12. **2.4 GHz LoRa / ExpressLRS** (`lora24_elrs/lora/all band=0`), **DJI OcuSync / DroneID** (`droneid`), **nRF24 / Unifying / ANT+** (`shockburst`), **CCSDS 131.0-B-4 S-Band** (`sband`), **NASA DSN S-Band** (`dsn`, `v1.1`).

## Receive-Only & Dual-OTA Safety Contract

- `no_tx.cmake` runs `nm` against every built ELF and fails on any `esp_sdr_dac_*` or `esp_sdr_tx_*` symbol (`PASS` on all 4 binaries).
- Auto-return canary marker (`k_dual_ota_canary`) is retained in all 4 binaries (`canary=OK`) and enforced before flashing from `/sdcard/piranesi/apps/`.
- On boot, each app calls `sdr_os_init()` and `esp_ota_set_boot_partition` targeting the opposite OTA slot **before** reading NVS job state (`sdr_swap`) or touching radio hardware.
- `job_magic` (`0x53445231`) is immediately disarmed to `0`; hard `esp_timer` watchdog (`duration_s + 5 s`) guarantees return.
- Full strict RFC-8259 records write to `/sdcard/piranesi/sdr/seq_<NNNNN>_*.json` + `manifest.ndjson`; `<= 1,024 B` summaries echo `seq` in NVS.

## Build & Prebuilt `v15.0.0` Binaries (ESP-IDF v6.1.1)

```sh
source /path/to/esp-idf-v6.1.1/export.sh

# SenseCAP Watcher (32 MB flash, 6 MiB dual-OTA) — suite, BLE-only, or radar-only profile
idf.py -B build-w-suite -DSDR_BOARD=sensecap-watcher -DSDR_APP_PROFILE=suite -DIDF_TARGET=esp32s3 build
idf.py -B build-w-ble   -DSDR_BOARD=sensecap-watcher -DSDR_APP_PROFILE=ble   -DIDF_TARGET=esp32s3 build
idf.py -B build-w-radar -DSDR_BOARD=sensecap-watcher -DSDR_APP_PROFILE=radar -DIDF_TARGET=esp32s3 build

# M5StickS3 (8 MB flash, 3 MiB dual-OTA)
idf.py -B build-s-suite -DSDR_BOARD=m5sticks3 -DSDR_APP_PROFILE=suite -DIDF_TARGET=esp32s3 build
```

| Artifact | Size | OTA Free | SHA-256 | `no_tx` / Canary |
|---|---:|---:|---|---|
| `piranesi-sdr-watcher-v15.0.0.bin` | `634,256 B` (`0x9ad90`) | `89.9%` | `888d3a1ef28a8022902121e69609c6e1e4fb1aa6bedca7d98e2b917f545217c3` | `PASS` / `OK` |
| `piranesi-ble-watcher-v15.0.0.bin` | `633,952 B` (`0x9ac60`) | `89.9%` | `afad5698d4997f99fb4fec3639c2ec3ab0a76551d21230c1a5a4f68d9cd03211` | `PASS` / `OK` |
| `piranesi-radar-watcher-v15.0.0.bin` | `634,000 B` (`0x9ac90`) | `89.9%` | `eab50dc06ed2e610514a8fefdbff1f0d1db91e49f036bdfea078c145eb92f4ec` | `PASS` / `OK` |
| `piranesi-sdr-sticks3-v15.0.0.bin` | `520,192 B` (`0x7f000`) | `83.5%` | `f3d8fc4ff97cd7e0e933b3719a5dcf7910865e194a6d6d3b7a34f1afb0b06a30` | `PASS` / `OK` |

## Host Unit Tests

```sh
cc -std=c11 -O2 -Wall -Wextra -Werror -o /tmp/test_sd tests/test_sdr_sd_model.c && /tmp/test_sd
```

## Standalone Repos & Upstream PRs

- [`P1R4N351/NoEcho`](https://github.com/P1R4N351/NoEcho) (`v1.0.0`) — sub-quantum PRACH Timing-Advance vernier metrology and base-station correlator tomography (`RX-only` default + `SoftSIM`-gated `RX/TX`)
- [`P1R4N351/NoOTDOA`](https://github.com/P1R4N351/NoOTDOA) (`v1.0.0`)
- [`P1R4N351/NoUMTS`](https://github.com/P1R4N351/NoUMTS) (`v1.0.0`)
- [`P1R4N351/NoWiFi6`](https://github.com/P1R4N351/NoWiFi6) (`v1.0.0`)
- [`P1R4N351/NoNBIoT`](https://github.com/P1R4N351/NoNBIoT) (`v1.0.0`)
- [`P1R4N351/NoGSM`](https://github.com/P1R4N351/NoGSM) (`v1.0.0`)
- [`P1R4N351/NoBTClassic`](https://github.com/P1R4N351/NoBTClassic) (`v1.0.0`)
- [`P1R4N351/NoDECT`](https://github.com/P1R4N351/NoDECT) (`v1.1.0`)
- [`P1R4N351/NoPresence`](https://github.com/P1R4N351/NoPresence) (`v1.0.0`)
- [`P1R4N351/NoRadar`](https://github.com/P1R4N351/NoRadar) (`v1.2.1`)
- [`P1R4N351/NoBLE`](https://github.com/P1R4N351/NoBLE) (`v1.0.0`)
- [`P1R4N351/No802154`](https://github.com/P1R4N351/No802154) (`v1.0.0`)
- [`P1R4N351/NoLoRa-2.4`](https://github.com/P1R4N351/NoLoRa-2.4)
- [`P1R4N351/NoDroneID`](https://github.com/P1R4N351/NoDroneID)
- [`P1R4N351/NoShockBurst`](https://github.com/P1R4N351/NoShockBurst)
- [`P1R4N351/NoSBand`](https://github.com/P1R4N351/NoSBand)
- [`P1R4N351/NoDSN`](https://github.com/P1R4N351/NoDSN) (`v1.1`)
- [`jonathanmuller/NoModem#71`](https://github.com/jonathanmuller/NoModem/pull/71) (5G NR SIB1)
- [`jonathanmuller/NoModem#100`](https://github.com/jonathanmuller/NoModem/pull/100) (20 MHz LTE control calibration before RACH)
- [`jonathanmuller/NoModem#104`](https://github.com/jonathanmuller/NoModem/pull/104) (LTE PHY DRAM PIE pack table & PSRAM-backed 2 PRB RACH cache)
- [`jonathanmuller/NoModem#105`](https://github.com/jonathanmuller/NoModem/pull/105) (20 MHz LTE single-slot RAR capture, CSS search, early turbo decode)
- [`jonathanmuller/NoModem#120`](https://github.com/jonathanmuller/NoModem/pull/120) (cell_scan cell-reselection priorities on command, single-file decoder)
- [`jonathanmuller/NoModem#122`](https://github.com/jonathanmuller/NoModem/pull/122) (cell_scan 5G SIB1 SearchSpace0 index 8 and 9)
- [`BruceDevices/firmware#3268`](https://github.com/BruceDevices/firmware/pull/3268) (Bruce SDR apps)

## Known Operational Notes

- HTTP binary downloads into the SenseCAP Watcher over wireless links should be paced (`1,024 B [<1 MSS] / 80 ms`, `500 ms` final settle, awaited `wait_closed()`).
- Always verify `last_stage_ok: true` and an exact `last_stage_sha256` match after staging before invoking `self.sdr.run` (a partial aborted write can still update `inactive_version` from the ELF header before returning `last_stage_ok: false`).
- On `M5StickS3`, restoring Bruce overwrites the `0x8000` partition table (`factory @ 0x10000`), so re-flashing `Piranesi-SDR-Suite` after a Bruce restore requires all 4 images (`bootloader.bin @ 0x0`, `partition-table.bin @ 0x8000`, `ota_data_initial.bin @ 0xf000`, app `@ 0x20000`).
- For `NoRadar` on Band 66, use `duration_s >= 120` so the `40 MS/s` 128-pulse CPI completes inside the watchdog budget.
- If the SenseCAP Watcher boots with its VPN tunnel still in `connecting`, internal DRAM may sit below the `8 KiB` OTA-staging worker task threshold (`stage_task_create_failed`); wait for the tunnel to settle before re-staging.

## License

AGPL-3.0-or-later

---

## Receive-Only (Default) vs Opt-In SoftSIM-Gated `RX/TX` Variant (`v16.0.0`)

- **Default build (`-DSDR_ENABLE_TX=OFF`):** 100% receive-only, enforced post-link by `no_tx.cmake` (`0` `esp_sdr_tx_*` / `esp_sdr_dac_*` symbols).
- **Opt-in `RX/TX` build (`-DSDR_ENABLE_TX=ON`):** Links `components/norange/` and `softsim_gate.{h,c}` (`0 B` static `.data/.bss`, zero compiled-in credentials). All TX operations **fail closed with `-EACCES`** until a valid 130-hex Onomondo/NoModem SoftSIM TLV is loaded into volatile RAM at runtime (e.g., via [`sim2softsim`](https://github.com/P1R4N351/sim2softsim) `uart_load.py`).
- **Capability:** Integrates **`NoRange v1.0.0`** (SoftSIM-gated LTE/NR TA ranging, `MAC CE` tracking, NVS XO persistence, NR ramp gains). See [`docs/TX_FRONTIER_REPORT.md`](docs/TX_FRONTIER_REPORT.md) and [`fig16`](docs/figures/fig16_nomodem_tx_ranging_5gnr_live.png).
- **Measured indoor bench benchmarks (SenseCAP Watcher, ESP32-S3, 8 MB Octal PSRAM, Band 2 / n25 `PCI 156`, `PLMN 302-720`):**
  - 4G LTE B2 (`1937.5 / 1857.5 MHz`): `rar_ta=23–24` (`1,795.6–1,873.7 m`), `0 -> -3646 -> -2460 ppb` (`49–53 °C`), `cal=-4..+9` (`lr=0`), `rar_us=14.30–14.98 ms`, `enc_us=3.07–3.22 ms`, `4/5` `ph=1, ul=1` (`snr=8.7–13.9 dB`). Honest null: `got_ip=false` (`rar_us` alone exceeds `k=1` `13.0 ms` and `k=0` `5.0 ms` budgets).
  - 5G NR n25 (`1975.450 / 1890.320 MHz`): `3/3` SIB1 (`101 B`, CRC `62c6008e`), `3/3` Octal-PSRAM PRACH TX (`gain=12, 15, 17`, `err=0`). Honest null: `rc=-116` (no NR RAR in `ra_win=10`).

```sh
# Host tests (ASan/UBSan + zero .data/.bss)

# Default receive-only firmware (no_tx.cmake enforced)
idf.py -B build-rx -DIDF_TARGET=esp32s3 build

# Opt-in SoftSIM-gated RX/TX firmware
idf.py -B build-tx -DIDF_TARGET=esp32s3 -DSDR_ENABLE_TX=ON build
```
