# Piranesi-SDR-Suite

Receive-only dual-OTA ESP32-S3 SDR suite combining **eleven complete modemless RF pipelines** plus a **canary-gated FAT32 microSD App Vault (`/sdcard/piranesi/apps/`) and lossless RF science data recorder (`/sdcard/piranesi/sdr/`)** — featuring **`NoDECT v1.0.0`** (bare ESP32-S3 raw-IQ `16/40 MS/s` simultaneous 5-ch US DECT 6.0 & 10-ch EU DECT GFSK/TDMA receiver, `4.6 KiB`, `0 B` `.bss`, **live Watcher `seq=37` on-air R-CRC-16 RFP beacon decode**), **`NoPresence v1.0.0`** (raw-IQ `40/80 MS/s` zero-MAC passive Wi-Fi sensing + Watcher `seq=36` empty-room control finding), **`NoAperture` (`NoRadar v1.2.1`)**, **`NoBLE v1.0`**, **`NoChronos v1.1`**, **`No802154 v1.0`**, and an **`810 MHz` live spectrum analyzer (`1842–2651 MHz`)** — in **`515.9 KiB`** (`528,272 B`) with automatic OTA slot return, hard watchdog timer, and interactive USB/UART CLI.

> See **[SHOWCASE.md](SHOWCASE.md)** for full live hardware measurements across **`308/308` cumulative live `80 MS/s` spans (`100.0%`: `187` Watcher + `121` M5StickS3)**, **`38/38` Watcher dual-OTA auto-returns** (`0` CB trips on `v6–v9`), 9 publication-grade 300-DPI figures, live `NoDECT` US DECT 6.0 R-CRC-16 decode (`fig9`), live `NoPresence` + Watcher `seq=36` empty-room control (`fig8`), live `NoAperture` `dual_lock=1` (`seq=35`), live `NoBLE` (`53` CRC-24 1M), SD App Vault & Delta #27 canary rejection proof, and honest nulls.

![NoDECT v1.0 Live US DECT 6.0 R-CRC-16 Decode & 10-Ch EU Control (v9.0.0)](docs/figures/fig9_nodect_dect6_wideband.png)

## Integrated Frontiers (`v9.0.0`, all receive-only)

1. **`NoDECT v1.0.0` (`lora24_lora` `band=0|18|19` | CLI `dect [us|eu] [secs]`)** — Raw-IQ `16/40 MS/s` simultaneous 5-ch US DECT 6.0 (`1920–1930 MHz`) & 10-ch EU DECT (`1880–1900 MHz`) GFSK/TDMA receiver (`4,710 B`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn, salted FNV-1a 16-bit RFPI hashing; raw 40-bit RFPIs never emitted). **Live Watcher `seq=37` (6th-floor workshop, `41.982 s`, `22` caps @ `16 MS/s`): `sync=8` (`Ch 1: 6, Ch 3: 2`), `crc=2`, `rfp=2`, `pp=0` — decoded two `Qt` dummy-bearer RFP beacons on Ch 3 (`1923.264 MHz`, `sn=0, cn=9, pscn=31, mask=64`, `snr=12.83/13.52 dB`, `dev=328.6/323.1 kHz`, `697 B` SD record).** M5StickS3: US6 `0` sync/CRC (`1,997` Ch 4 burst blocks); EU control clean `-55.6 dBFS` floor.

2. **`NoPresence v1.0.0` (`lora24_lora` `band=7` | CLI `presence [0|1|6|11] [secs]`)** — Raw-IQ `40/80 MS/s` blind IEEE 802.11-2020 `L-STF + L-LTF` passive Wi-Fi sensing (`10,738 B`, `0 B` `.bss`, `<= 60` lines/fn; zero Wi-Fi association, zero MAC/BSSID/SSID/payload). **`69/69` cumulative live tri-ch `80M` spans (`46` M5StickS3 + `23` Watcher `seq=36`).** M5StickS3: `8.7×` speedup, `0.17 ppm` dominant AP repeatability (`-8.40` vs `-8.23 ppm`). **Watcher `seq=36` empty-room control finding (`Ch 6`, `925` caps, `170` fr, `12/12` saturated links):** empty workshop triggered `ACTIVE_MOTION` (`rms=0.6524`) and marginal `resp=25.2 BPM / fap=0.0193` spur because zero-MAC `±3 ppm` CFO clustering alone merges distinct transmitters/states in dense rooms (`links 8 & 10` at `-4.90/-4.82 ppm`, `0.08 ppm` apart).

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

## Build & Prebuilt `v9.0.0` Binaries (ESP-IDF v6.1.1)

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
| `piranesi-sdr-watcher-v9.0.0.bin` | `528,272 B` (`0x80f90`) | `91.6%` | `ac836983a96b2d918866f0f11a98b2eaa6f64945eafca637cef8b77e91551142` | `PASS` / `OK` |
| `piranesi-ble-watcher-v9.0.0.bin` | `528,064 B` (`0x80ec0`) | `91.6%` | `97e161c89330872fd750ddf1a43c14fe271d291e1e3f8bf13186586020c209be` | `PASS` / `OK` |
| `piranesi-radar-watcher-v9.0.0.bin` | `528,128 B` (`0x80f00`) | `91.6%` | `f4355754e2de47bb7e4a1c2c42191bb1cf6970c3ac0dea252d4356ed623e623f` | `PASS` / `OK` |
| `piranesi-sdr-sticks3-v9.0.0.bin` | `414,144 B` (`0x651c0`) | `86.8%` | `7fcedd6d14999ccbb0ca6ebba52c7ecc7a8c1f8df29c619e51fdabb2508a8bba` | `PASS` / `OK` |

## Host Unit Tests

```sh
# SD vault host model tests (standalone NoRadar v1.2.1 tests run in P1R4N351/NoRadar)
cc -std=c11 -O2 -Wall -Wextra -Werror -o /tmp/test_sd tests/test_sdr_sd_model.c && /tmp/test_sd
```

## Standalone Repos & Upstream PRs

- [`P1R4N351/NoDECT`](https://github.com/P1R4N351/NoDECT) (`v1.0.0`)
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

- HTTP binary downloads into the SenseCAP Watcher over wireless links should be paced (`1,024 B [<1 MSS] / 80 ms`, `500 ms` final settle, awaited `wait_closed()`) to prevent burst retransmissions from stalling the `10 s` HTTP read timeout.
- After heavy captures + SD pulls, internal DRAM can temporarily dip below `20 KiB` (`13,467 B` observed post-`seq=35`), causing `sd_load_app` (`8 KiB` task stack) to return `sd_load_task_failed`; rebooting the host firmware reclaimed DRAM above `20 KiB` and restored `piranesi-sdr.bin` (`v7.0.0`, `cb_tripped: false`) cleanly from SD.
- Always verify `last_stage_ok: true` and an exact `last_stage_sha256` match after staging before invoking `self.sdr.run`.
- For `NoRadar` on Band 66, use `duration_s >= 120` so the `40 MS/s` 128-pulse CPI completes inside the watchdog budget.

## License

AGPL-3.0-or-later
