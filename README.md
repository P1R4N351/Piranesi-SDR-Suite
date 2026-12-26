# Piranesi-SDR-Suite

Receive-only dual-OTA ESP32-S3 SDR suite combining **nine complete modemless RF pipelines** plus a **canary-gated FAT32 microSD App Vault (`/sdcard/piranesi/apps/`) and lossless RF science data recorder (`/sdcard/piranesi/sdr/`)** — featuring **`NoAperture` (`NoRadar v1.2.1`)** (first bare ESP32-S3 live `dual_lock=1` `80 MS/s` dual-carrier synthetic-aperture interferometer: `34.5 MHz` AWS-1 aperture, `6.05×` CLEAN FWHM sharpening `121.6 → 20.1 m`), **`NoBLE v1.0`** (simultaneous `34-ch 80 MS/s` / `18-ch 40 MS/s` wideband BLE SDR & RF silicon fingerprinter), **`NoChronos v1.1`**, **`No802154 v1.0`**, and an **`810 MHz` live spectrum analyzer (`1842–2651 MHz`)** — in a single **`491.3 KiB`** (`503,056 B`) fail-safe binary with automatic OTA slot return, hard watchdog timer, and interactive USB/UART CLI.

> See **[SHOWCASE.md](SHOWCASE.md)** for full live hardware measurements across **36 dual-OTA auto-returns** (`35` clean completions, `1` pre-fix `v5 seq=26` CB catch, `0` CB trips on `v6/v7`), **`164/164` live `80 MS/s` spans (`100.0%`)**, 7 publication-grade 300-DPI figures, live `NoAperture` `dual_lock=1` (`seq=35`), live `NoBLE` (`53` CRC-24 1M, `2` blind data hops, `625 µs` `24.0 MHz` hop-pair, `seq=34` crystal cluster), SD App Vault & Delta #27 canary rejection proof, and honest nulls.

![NoAperture Live 80 MS/s Dual-Carrier Super-Resolution & Canary-Gated SD App Vault (v7.0.0)](docs/figures/fig7_noaperture_80m_live_and_sdcard.png)

## Integrated Frontiers (`v7.0.0`, all receive-only)

1. **`NoRadar v1.2.1` + `NoAperture` (`lora24_elrs` / `lora24_all` `band=2,7,41,66` | CLI `radar` / `aperture`)** — `40 MS/s` (`18.0 MHz`, `ΔR = 13.01 m/tap`) coherent passive bistatic Range-Doppler radar & 4-port MIMO tomograph (`M=128`, `PRF=200 Hz`, two-phase MTI, 2D CA-CFAR) plus single-LO `80 MS/s` dual-carrier interferometer with `4096`-pt `15 kHz` (`4.8794 m/tap`) 1D Complex Hogbom CLEAN. **Live `seq=35` (`piranesi-radar.bin` from SD): `dual_lock=1`, `34.5 MHz` (`2132.5 + 2167.0 MHz`, `PCI=94`, `-6,398 ppb`), `10/10` `80 MS/s` spans, `FWHM: 121.6 → 20.1 m` (`6.05×`), 4 reflectors, honest `xcoh=-7.46 dB`, `1,118 B` strict RFC-8259 SD record.** Two live `40 MS/s` illuminators (`seq=19` `PCI=415` `20.0 dB` + `seq=30` `PCI=94` `20.6 dB` / `89.7%`).
2. **`NoBLE v1.0` (`lora24_lora` `band=41,66` / CLI `ble [41|66]`)** — Simultaneous 34-ch `80 MS/s` / 18-ch `40 MS/s` BLE `1M/2M` + blind GFSK data-hop SDR sniffer & `(CFO_ppm, mod_h)` RF silicon fingerprinter (`7,096 B`, `0 B` `.bss`, `256 B` stack; zero MACs, private AAs, or payloads). Live `seq=31+32+34`: **`144/144` `80 MS/s` spans (`100.0%`)**, `452` `40 MS/s`, **`53` CRC-24 BLE 1M**, **`2` blind data hops**, **`625 µs` `24.0 MHz` hop-pair**, and `seq=34` (`1,394 B` lossless SD record) `len=32` crystal cluster (`-31.52 / -34.11 / -33.90 ppm` across `2402` & `2426 MHz`).
3. **SD App Vault & Lossless RF Recorder (`main/sdr_sd.c`, `Watcher VUI 2.11.27`)** — Canary-gated app staging in `/sdcard/piranesi/apps/` (`piranesi-{sdr,ble,radar}.bin`, Delta #27 rejected `69,632 B` forged `missing_auto_return_canary` image and unlinked it), non-reboot `sd_load_app` switching into `ota_1`, and lossless JSON + `manifest.ndjson` archival in `/sdcard/piranesi/sdr/` (`> 1,024 B` NVS summary cap).
4. **`NoChronos v1.1` (`all` `band=41` / CLI `chronos`)** — 5-MHz wideband FDD+TDD 4G LTE cell/MIB decoder & NVS-persisted GPS-disciplined atomic clock reference (`11` live epochs across `PCI=415` & `PCI=94`, `seq=27` `90 pts` `5.0×` pre-fix).
5. **`No802154 v1.0` (`lora24_lora` `band=2` / CLI `zigbee` | `802154`)** — Simultaneous 6-ch `40 MS/s` / 3-ch `16 MS/s` IEEE 802.15.4-2020 O-QPSK half-sine DSSS receiver (`6,704 B`, `0 B` `.bss`, `160 B` stack, PAN/MAC omitted). Live `seq=26`: `720` channel-dwells across `Ch 11..26`.
6. **810 MHz Wideband Spectrum Survey (`all` `band=2,7` / CLI `spectrum`)** — 2 MHz step, 15-segment 1024-pt Hann Welch PSD, `404/406` PLL-locked in `14.3 s`, `48.1 dB` dynamic range.
7. **5G NR SSB/MIB + SIB1 (`nr_scan`)** — NVS-persisted LTE-crystal-disciplined (`seq=29`: `-6,623 ppb`, **`1,802` pts**, `1.95×` vs `v4.0.0`) across `n2`, `n7`, `n25`, `n38`, `n41`, `n66`.
8. **2.4 GHz LoRa / ExpressLRS** (`lora24_elrs/lora/all band=0`), **DJI OcuSync / DroneID** (`droneid`), **nRF24 / Unifying / ANT+** (`shockburst`), **CCSDS 131.0-B-4 S-Band** (`sband`), **NASA DSN S-Band** (`dsn`, `v1.1`).

## Receive-Only & Dual-OTA Safety Contract

- `no_tx.cmake` runs `nm` against every built ELF and fails on any `esp_sdr_dac_*` or `esp_sdr_tx_*` symbol (`PASS` on all 4 binaries).
- Auto-return canary marker (`k_dual_ota_canary`) is retained in all 4 binaries (`canary=OK`) and enforced before flashing from `/sdcard/piranesi/apps/`.
- On boot, each app calls `sdr_os_init()` and `esp_ota_set_boot_partition` targeting the opposite OTA slot **before** reading NVS job state (`sdr_swap`) or touching radio hardware.
- `job_magic` (`0x53445231`) is immediately disarmed to `0`; hard `esp_timer` watchdog (`duration_s + 5 s`) guarantees return.
- Full strict RFC-8259 records write to `/sdcard/piranesi/sdr/seq_<NNNNN>_*.json` + `manifest.ndjson`; `<= 1,024 B` summaries echo `seq` in NVS.

## Build & Prebuilt `v7.0.0` Binaries (ESP-IDF v6.1.1)

```sh
source /path/to/esp-idf-v6.1.1/export.sh

# SenseCAP Watcher (32 MB flash, 6 MiB dual-OTA) — default suite, BLE-only, or radar-only app name
idf.py -B build-w-suite -DSDR_BOARD=sensecap-watcher -DIDF_TARGET=esp32s3 build
idf.py -B build-w-ble   -DSDR_BOARD=sensecap-watcher -DIDF_TARGET=esp32s3 -DSDR_APP_NAME=piranesi-ble build
idf.py -B build-w-radar -DSDR_BOARD=sensecap-watcher -DIDF_TARGET=esp32s3 -DSDR_APP_NAME=piranesi-radar build

# M5StickS3 (8 MB flash, 3 MiB dual-OTA)
idf.py -B build-s-suite -DSDR_BOARD=m5sticks3 -DIDF_TARGET=esp32s3 build
```

| Artifact | Size | OTA Free | SHA-256 | `no_tx` / Canary |
|---|---:|---:|---|---|
| `piranesi-sdr-watcher-v7.0.0.bin` | `503,056 B` (`0x7ad10`) | `92.0%` | `bf9f87d3a157dfd2e596dd60f4310446098a6b4c7db27f9b3291cff199fd7877` | `PASS` / `OK` |
| `piranesi-ble-watcher-v7.0.0.bin` | `502,912 B` (`0x7ac80`) | `92.0%` | `2d48771318c72f14d3f9e7c006781f20c55caa41e5a80eda540e4d9c66ac2257` | `PASS` / `OK` |
| `piranesi-radar-watcher-v7.0.0.bin` | `502,992 B` (`0x7acd0`) | `92.0%` | `7fd2b8d414cfa2161a4fc430b78f4e5a30a7038652cef0ca29874dcc947fc231` | `PASS` / `OK` |
| `piranesi-sdr-sticks3-v7.0.0.bin` | `388,752 B` (`0x5ee90`) | `87.6%` | `48b544393b80be5bd441da8bcde9409237def6e48aba084c4c44c41616df4cf0` | `PASS` / `OK` |

## Host Unit Tests

```sh
# SD vault host model tests (standalone NoRadar v1.2.1 tests run in P1R4N351/NoRadar)
cc -std=c11 -O2 -Wall -Wextra -Werror -o /tmp/test_sd tests/test_sdr_sd_model.c && /tmp/test_sd
```

## Standalone Repos & Upstream PRs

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

- HTTP binary downloads into the SenseCAP Watcher over wireless links should be paced (`2,048 B / 80 ms`, `500 ms` final settle) to prevent `15–23 KB` burst retransmissions from stalling the `10 s` HTTP read timeout.
- After heavy captures + SD pulls, internal DRAM can temporarily dip below `20 KiB` (`13,467 B` observed post-`seq=35`), causing `sd_load_app` (`8 KiB` task stack) to return `sd_load_task_failed`; rebooting the host firmware reclaimed DRAM above `20 KiB` and restored `piranesi-sdr.bin` (`v7.0.0`, `cb_tripped: false`) cleanly from SD.
- Always verify `last_stage_ok: true` and an exact `last_stage_sha256` match after staging before invoking `self.sdr.run`.
- For `NoRadar` on Band 66, use `duration_s >= 120` so the `40 MS/s` 128-pulse CPI completes inside the watchdog budget.

## License

AGPL-3.0-or-later
