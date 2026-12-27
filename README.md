# Piranesi-SDR-Suite

Receive-only dual-OTA ESP32-S3 SDR suite combining **thirteen complete modemless RF pipelines** plus a **canary-gated FAT32 microSD App Vault (`/sdcard/piranesi/apps/`) and lossless RF science data recorder (`/sdcard/piranesi/sdr/`)** — featuring **`NoGSM v1.0.0`** (bare ESP32-S3 `16 MS/s` `M=80` WOLA 75-ARFCN GSM PCS-1900 & DCS-1800 `FCCH`+`SCH` receiver, `11.5 KiB`, `0 B` `.bss`, `40×` FCCH suppression, `lpf=42` Nyquist-alias seam fix), **`NoBTClassic v1.0.0`** (`8.3 KiB`, `0 B` `.bss`, `222/222` live `80 MS/s` spans, `85` BCH(64,30) hits, live AFH Wi-Fi Ch 6 avoidance hole), **`NoDECT v1.1.0`** (`5.0 KiB`, `0 B` `.bss`, `16` live US DECT 6.0 R-CRC-16 decodes across 2 cells, `+0.864 MHz` guard-gap LO + IQ DC removal unblinding Ch 2 by `-26.91 dB` on Watcher and `-20.87 dB` on M5StickS3), **`NoPresence v1.0.0`**, **`NoAperture` (`NoRadar v1.2.1`)**, **`NoBLE v1.0`**, **`NoChronos v1.1`**, **`No802154 v1.0`**, and an **`810 MHz` live spectrum analyzer (`1842–2651 MHz`)** — in **`542.9 KiB`** (`555,920 B`) with automatic OTA slot return, hard watchdog timer, and interactive USB/UART CLI.

> See **[SHOWCASE.md](SHOWCASE.md)** for full live hardware measurements across **`530/530` cumulative live `80 MS/s` spans (`100.0%`: `305` Watcher + `225` M5StickS3)**, **`42/42` Watcher dual-OTA auto-returns** (`0` CB trips on `v6–v11`), 11 publication-grade 300-DPI figures, live `NoGSM v1.0` (`fig11`), live `NoBTClassic v1.0` (`fig10`), live `NoDECT v1.1` (`fig9`), live `NoPresence` + empty-room control (`fig8`), live `NoAperture` `dual_lock=1` (`seq=35`), live `NoBLE` (`53` CRC-24 1M), SD App Vault & Delta #27 canary rejection proof, and honest nulls.

![NoGSM v1.0 Simultaneous 75-ARFCN 16 MS/s GSM PCS-1900 & DCS-1800 Receiver (v11.0.0)](docs/figures/fig11_nogsm_wideband_pcs_dcs.png)

## Integrated Frontiers (`v11.0.0`, all receive-only)

1. **`NoGSM v1.0.0` (`lora24_elrs` `band=0|18|19` | CLI `gsm [pcs|dcs] [secs]`)** — Mixed-radix `M=80` (`5×16`) 2×-oversampled 4-tap WOLA polyphase DFT (`16.000 MS/s / 80 = 200.000 kHz` exact 3GPP TS 45.002 grid, `-100 kHz` pre-shift + `.500 MHz` guard-gap LOs, `lpf=42` anti-aliasing), median-floor FCCH tone detector (`>= 6.0 dB`, `[45, 90] kHz`, `rho >= 0.88`, burst contrast `>= 0.30`), CFO-invariant lag-1 differential Laurent SCH sync (`rho_sch >= 0.62`), exact complex `3×3` Cramer LS/MMSE EQ + 5-tap CIR, `r=1/2 K=5` Viterbi, and `CRC-10` (`11,733 B`, `0 B` `.bss`, `<= 60` lines/fn; public PHY sync only, zero voice/SMS/IMSI/TMSI). **Live Watcher `seq=41` (`v11.0.0-pre`, `LPF_AUTO`, `4,823 B` SD record) vs tightened `M5StickS3` `v11.0.0` (`lpf=42`): `40×` FCCH suppression (`477 → 12` PCS-1900, `0` DCS-1800), `10.5×` SCH false-sync drop (`62.1% → 5.9%` PCS, `0%` DCS), `-5.8 → -0.3 dB` seam-alias fix at `1975.0 MHz`, honest null `0/140` live SCH indoors.**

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

## Build & Prebuilt `v11.0.0` Binaries (ESP-IDF v6.1.1)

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
| `piranesi-sdr-watcher-v11.0.0.bin` | `555,920 B` (`0x87b90`) | `91.2%` | `fabbeecac493ae33e1bbca72dfacf9eb540f4ec3b1ff01e4bb294686dd9cd104` | `PASS` / `OK` |
| `piranesi-ble-watcher-v11.0.0.bin` | `555,632 B` (`0x87a70`) | `91.2%` | `938b883c4db6114f2aa249568da507d3e8edcfc162e6a821b7cd2f6d3b443b46` | `PASS` / `OK` |
| `piranesi-radar-watcher-v11.0.0.bin` | `555,680 B` (`0x87aa0`) | `91.2%` | `163bcb49621fe3573412130878a772e0c77eb4365ec645f767e80ace71e44bd4` | `PASS` / `OK` |
| `piranesi-sdr-sticks3-v11.0.0.bin` | `441,712 B` (`0x6bd70`) | `86.0%` | `a6372c8cb893d3d6d9f65eccc8a327c4cef78a5083a1962ffd6be62eb6831a52` | `PASS` / `OK` |

## Host Unit Tests

```sh
cc -std=c11 -O2 -Wall -Wextra -Werror -o /tmp/test_sd tests/test_sdr_sd_model.c && /tmp/test_sd
```

## Standalone Repos & Upstream PRs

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
- [`BruceDevices/firmware#3268`](https://github.com/BruceDevices/firmware/pull/3268) (Bruce SDR apps)

## Known Operational Notes

- HTTP binary downloads into the SenseCAP Watcher over wireless links should be paced (`1,024 B [<1 MSS] / 80 ms`, `500 ms` final settle, awaited `wait_closed()`).
- Always verify `last_stage_ok: true` and an exact `last_stage_sha256` match after staging before invoking `self.sdr.run` (a partial aborted write can still update `inactive_version` from the ELF header before returning `last_stage_ok: false`).
- On `M5StickS3`, restoring Bruce overwrites the `0x8000` partition table (`factory @ 0x10000`), so re-flashing `Piranesi-SDR-Suite` after a Bruce restore requires all 4 images (`bootloader.bin @ 0x0`, `partition-table.bin @ 0x8000`, `ota_data_initial.bin @ 0xf000`, app `@ 0x20000`).
- For `NoRadar` on Band 66, use `duration_s >= 120` so the `40 MS/s` 128-pulse CPI completes inside the watchdog budget.
- If the SenseCAP Watcher boots with its VPN tunnel still in `connecting`, internal DRAM may sit below the `8 KiB` OTA-staging worker task threshold (`stage_task_create_failed`); wait for the tunnel to settle before re-staging.

## License

AGPL-3.0-or-later
