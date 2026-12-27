# Piranesi-SDR-Suite v15.0.0 — Community Showcase

**Seventeen complete receive-only physical-layer SDR stacks plus a canary-gated microSD App Vault and lossless RF data recorder — adding `NoOTDOA v1.0.0` (bare `$5` ESP32-S3 3GPP TS 36.211 §6.10.4 / TS 36.214 cellular `OTDOA`/`RSTD` positioning & 4-pass co-channel `SIC` engine — `14.3 KiB`, `0 B` `.bss`, `8/8` host tests, `4/4` Workshop triangle closures `2.9–12.4 ns` / `0.87–3.72 m`, Home closure `26.2 ns` / `7.85 m`, `0/14` B3 controls at both sites), alongside `NoUMTS v1.0.0`, `NoWiFi6 v1.0.0`, `NoNBIoT v1.0.0`, `NoGSM v1.0.0`, `NoBTClassic v1.0.0`, `NoDECT v1.1.0`, `NoPresence v1.0`, `NoAperture` (`NoRadar v1.2.1`), `NoBLE v1.0`, `No802154 v1.0`, `NoChronos v1.1`, NVS-disciplined 5G NR SSB/MIB+SIB1, and an `810 MHz` live RF spectrum analyzer — running on bare ESP32-S3 silicon with zero external radio hardware, in `619.4 KiB` (`634,256 B`).**

![NoOTDOA v1.0 Bare ESP32-S3 Cross-Band LTE OTDOA/RSTD & 4-Pass Co-Channel SIC (v15.0.0)](docs/figures/fig15_nootdoa_sic_rstd_live.png)

---

## Live Hardware Breakthroughs (`v15.0.0`, Zero External SDR)

Across both bare ESP32-S3 platforms (Seeed SenseCAP Watcher and M5StickS3, zero external LNA/SDR/dongle): **`804 / 804` cumulative live `80 MS/s` (`320 MB/s`) 3-bank gapless DMA spans succeeded (`100.0%`: `454/454` Watcher + `350/350` M5StickS3)**, and **`48 / 48` Watcher dual-OTA sweeps returned automatically** (**`47` clean completions**, **`1` pre-fix `v5 seq=26` CB catch**, **`0` CB trips on `v6–v15`**).

### 0-otdoa. `NoOTDOA v1.0.0` — Cross-Band LTE `OTDOA`/`RSTD` & 4-Pass Co-Channel `SIC` on Bare ESP32-S3
A receive-only 3GPP TS 36.211 §6.10.4 / TS 36.214 cellular `OTDOA`/`RSTD` & 4-pass co-channel `SIC` engine ([`P1R4N351/NoOTDOA v1.0.0`](https://github.com/P1R4N351/NoOTDOA), **`14,631 B` `.text+.rodata`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn, zero unbounded `while` loops**). Uses orthogonal CRS-guided `H_crs_62` subtraction (preserving co-channel neighbors sharing the same `N_ID_2`), a Hamming-50 25-PRB CRS IFFT (`10.85 ns/bin` = `3.25 m/bin`), `TS 36.211 §6.10.4` PRS correlation, and `A -> B -> A` ping-pong `sp.t0` cross-band `RSTD` brackets with drift-only clock closure. Public PHY timing/positioning metrics only; zero `MCC/MNC/TAC/CellID/IMSI/TMSI/RNTI` or geographic coordinates.

- **Workshop (`SenseCAP Watcher`, `seq=47`, `62.9 s`, `2,640 B` SD, `cb_tripped=false`, SHA-256 `9dd3bb37...22a1`):**
  - 5 live carriers locked matching prior ground truth: `2132.5 MHz` (`PCI=94`, FDD, `28.1 dB`, `SIC=39.0 dB`), `1937.5 MHz` (`PCI=415`, FDD, `27.0 dB`, `SIC=24.2 dB`), `2605.0 MHz` (`PCI=415`, TDD, `28.0 dB`, `SIC=42.4 dB`), `2162.5 MHz` (`PCI=94`, FDD, `26.7 dB`, `SIC=29.6 dB`), and newly detected `2120.0 MHz` (`PCI=415`, FDD, `23.0 dB`, `SIC=35.2 dB`).
  - Band 3 DCS-1800 negative control: **`0/14`** false cells (`ctrl_mr=0.0`).
  - Same-sector zero-baseline cross-band `RSTD`: `2132.5 -> 2162.5` (`PCI 94 -> 94`): **`-4.0 ± 7.1 ns`**; `1937.5 -> 2605.0` (`PCI 415 -> 415`, FDD↔TDD across `667.5 MHz`): **`-16.1 ± 1.0 ns`**.
  - **`4/4` `RTD`-invariant triangle closures:** `+2.9 ns` (`0.87 m`), `-5.0 ns` (`-1.50 m`), `-12.4 ns` (`-3.72 m`), `-4.5 ns` (`-1.35 m`).
- **Home (`M5StickS3`, Bruce restored & verified post-test):**
  - 3 live carriers locked: `1937.5 MHz` (`PCI=156`, FDD, `28.6 dB`, `SIC=42.9 dB`), `2120.0 MHz` (`PCI=156`, FDD, `28.2 dB`, `SIC=20.4 dB`), `2162.5 MHz` (`PCI=193`, FDD, `19.7 dB`, `SIC=16.7 dB`, `tau=86.2 ns`).
  - Band 3 negative control: **`0/14`** false cells (`ctrl_mr=0.0`).
  - Same-sector `2120.0 -> 1937.5` (`PCI 156 -> 156`): **`+23.7 ± 1.6 ns`** (`+7.1 m`). Triangle closure (`2120 -> 1937.5 -> 2162.5`): **`26.2 ns`** (`7.85 m`).
- **Scientific disclosures & `ta_interp` fix ablation:**
  - `c · RSTD = (d_B - d_A) + c · RTD_{B,A}`: without 3GPP LPP (`TS 36.355`) E-SMLC timing assistance, inter-eNodeB `RSTD` includes unknown inter-site/inter-operator `RTD` (Home `PCI 156 -> 193` reports `-7,993.1 ns` despite `11.2 dB` weaker `RSRP` and higher `tau_rms`). Only same-sector zero-baseline pairs and `RTD`-invariant triangle closures isolate instrument accuracy.
  - 25-PRB (`4.5 MHz`) Hamming-50 `tau_rms` floor is `~67 ns` (excess spread for `PCI=193` at `86.2 ns` is `~54 ns`).
  - Serving-cell SIC (`16.7–53.0 dB`, `0` ghosts), multi-band locks, `0/14` B3 controls, clock closures, and triangle closures are live-verified. Multi-cell co-channel neighbor unmasking (`sic_unmasked=0`), NLOS leading-edge recovery (`TEST 4`), and `PRS` detection (`prs_detected=0`; `0.15–3.75%` hit probability per `2.88 ms` span) are host-synthetic verified only.
  - Pre-fix `seq=46` interpolated `frac * (n_hf * 5 ms + clos)`, injecting `±1.47–2.50 ms` errors on odd `n_hf` brackets; fixing to `frac * clos` collapsed Workshop closure from `1.36 ms` to **`2.9 ns`**. Final live captures ran the `ta_interp`-fixed `v15.0.0` binary; subsequent P10 loop-bound / split / even-`N` median polish is included in the published `v15.0.0` release assets.

### 0-umts. `NoUMTS v1.0.0` — Live Dual-Site 3G UMTS / WCDMA (`1947.5 MHz`) on Bare ESP32-S3
A receive-only 3GPP TS 25.211 / 25.212 / 25.213 V18.0.0 `3.84 Mcps` FDD WCDMA receiver ([`P1R4N351/NoUMTS v1.0.0`](https://github.com/P1R4N351/NoUMTS), **`16,885 B` `.text+.rodata`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn**) using the official ETSI V18.0.0 `64×15` SSC Table 4 (`960/960` unique at `W=3`), GF(2) Gold LFSR jump, exact TS 25.211 Fig 14 Antenna-2 CPICH orthogonal pattern with STTD-invariant CFO + closed-form `(h1, h2)` separation, exact `0x11Du/0x1AFu` `K=9` Viterbi + reverse-order `CRC-16`, and Alamouti STTD P-CCPCH combining with cross-slot CFO phase derotation. Public PHY sync/pilot/timing only; zero `MCC`, `MNC`, `LAC`, `RAC`, `CellID`, `IMSI`, `TMSI`, voice, or SMS.

- **Home (`M5StickS3`, Bruce restored post-test):**
  - **Band II PCS-1900 (`v14-final`):** `g=52, c16=108, sc=82, psch=17, ssch=3, cpich=3, max_p=16.0 dB` — **Live `1947.5 MHz` (`UARFCN 9737`): `PSC=476 (grp=59)`, `sttd=0`, `psnr=11.8 dB`, `Ec/Io=-7.8 dB`, `CPICH SNR=+16.3 dB`, `CFO=+5,469 Hz (+2.81 ppm)`, `tau_rms=58.0 ns`, CIR `[0.0, -4.3, -19.0, -15.6, -19.6, -25.0, -27.0, -39.7] dB`.**
  - **Single-TTI BCH duty-cycle ablation:** `IRAM_ATTR` + `O3` + `uint32_t blk[64]` staging cut copy latency `2×` (`dt=13.63 -> 8.96 ms`: `cap=3.53 ms, cpy=5.44 ms`, `32.1%` duty cycle), raising single-TTI coverage from `154/540` to **`212/540` bits (`12` slot-equivalents)** across `3/3` sweeps (`lk=10/10` bursts each; honest `bch=0`, below the `270/540` Viterbi erasure bound; zero-copy ceiling `~440/540`).
  - **Negative controls:** Band IV AWS `cpich=0, max_p=13.2 dB`; Band III DCS-1800 `psch=0, ssch=0, cpich=0, max_p=7.7 dB` (`0/28`).
- **Workshop (`SenseCAP Watcher`, `cb_tripped=false`):**
  - **`seq=43` (`v14-pre`, `38.0 s`, `2,514 B` SD):** `1947.5 MHz PSC=370` (`sttd=1`, `10.9 dB`, `rx=6`) + `1` false uncorroborated `1974.0 MHz` `PSC=345` (`7.2 dB`, `rx=0`).
  - **`seq=44` (`v14`, `17.7 s`, `1,618 B` SD, Band IV AWS control):** `c16=60, sc=56, psch=17, ssch=0, cpich=0, max_p=11.1 dB` (clean null).
  - **`seq=45` (`v14-final`, `42.0 s`, `2,292 B` SD, Band II PCS-1900):** **`1947.5 MHz` (`UARFCN 9737`): `PSC=370 (grp=46)`, `sttd=0`, `psnr=10.9 dB`, `Ec/Io=-10.9 dB` (+2.3 dB), `CPICH SNR=+13.2 dB` (+2.3 dB), `CFO=+707 Hz (+0.36 ppm)`, `rx=12` (2×), `tau_rms=110.7 ns`, CIR `[0.0, -3.0, -13.2, -8.9, -19.1, -13.5, -17.0, -16.2] dB`, `0` false candidates across 60 MHz.**
- **Host verification (`-std=c11 -O2 -Wall -Wextra -Werror -Wconversion -Wno-sign-conversion`):** `8/8` PASS (`P10_FN_LEN_CHECK bad=0`), including `TEST 8` (`PSC=476, STTD=1, SFN=1784, pt=3, 374/540 bits, 68% duty`) and `7/7` fault injections rejected.

### 0-wifi6. `NoWiFi6 v1.0.0` — Wi-Fi 4 ESP32-S3 Decoding Live Wi-Fi 6 (`802.11ax` `HE-SU`, `1024-QAM`) & `0/366` Workshop Control
A receive-only IEEE 802.11ax (`HE`) + 802.11n (`HT-MF`) + 802.11a/g (`Non-HT`) physical-layer preamble decoder ([`P1R4N351/NoWiFi6 v1.0.0`](https://github.com/P1R4N351/NoWiFi6), **`11,685 B` `.text+.rodata`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn**) decoding simultaneous tri-channel `Ch 1+6+11` from one `80 MS/s` snapshot (`31`-tap Blackman `9.5 MHz` FIR, `-61.7 dB @ 16.25 MHz`), coherent `128`-sample `L-LTF` timing lock, `L-SIG` (`48` tones, `16×3`), `HT-SIG` QBPSK (`CRC-8` `0x07`), `RL-SIG >= 0.60` + `HE-SIG-A` (`52` tones incl. edge `{-28,-27,+27,+28}`, `13×4`, `CRC-4`), and `256`-subcarrier `HE-LTF` RMS delay spread (`tau_rms_ns`). Extracts only public PHY preamble metadata; zero PSDU/MPDU payload, MAC, BSSID, SSID, or STA-ID.

- **Home (`M5StickS3`, 2 runs, `80 s`, `125/125` `80M` + `838` `40M`, Bruce restored post-test):** `135` live OFDM frames (`123` `11g` + `8` `11n` `CRC-8` + **`4` live `802.11ax` `HE-SU` `CRC-4`**, all on `Ch 1`, `BSS Color=1`):
  - **`4/4` `RL-SIG >= 0.984`, `CRC-4 PASS`, `L_LENGTH % 3 == 1`** (jointly ~1-in-5.3M random chance).
  - `40M` Ch 1 peer (`+13.89 / +13.32 ppm`): `MCS=3` (`4× HE-LTF`, `14.2 dB`, `tau=159.9 ns`) + `MCS=7` (`2× HE-LTF`, `LDPC`, `5.0 dB`, `tau=319.6 ns`).
  - **`80M` `-25 MHz` off-center Ch 1 AP (`-8.37 / -7.83 ppm`):** `MCS=7` (`TxBF`, `TXOP=127`, `32.0 dB`, `HE-LTF=31.3 dB`, `tau=199.3 ns`) + **`MCS=11` (`1024-QAM 5/6`, `TxBF`, `TXOP=127`, `30.9 dB`, `rl=0.999`)**.
- **Workshop (`SenseCAP Watcher seq=42`, `89.039 s`, `mode=selftest, band=7`, `cb_tripped=false`, `seq_00042_wifi6.json` `4,459 B`):** `149/149` `80M` + `914` `40M`, `366` live OFDM frames (`237` `11g` + **`129` `11n` `HT-MF` `CRC-8`** across 5 CFO clusters, `MCS=14/15` 2×2 MIMO up to `35.5 dB` SNR, `tri_db=[-32.9, -23.4, -28.3]`, `ch_cnt=[37, 186, 143]`) and **`0` `HE` (`0/366 = 0.00%` empirical false-HE negative control)**.
- **Host verification (`-std=c11 -O2 -Wall -Wextra -Werror -Wconversion -Wno-sign-conversion`):** `7/7` PASS (`P10_FN_LEN_CHECK bad=0`, `7/7` fault injections rejected, simultaneous `Ch 1=11g + Ch 6=11n + Ch 11=HE-SU MCS=11` from one `80 MS/s` snapshot).

![NoNBIoT v1.0 Simultaneous 60-Ch 16 MS/s NB-IoT Receiver & Live LTE Guard-Band Survey (v12.0.0)](docs/figures/fig12_nonbiot_wideband_lte_guardband.png)

### 0. `NoNBIoT v1.0.0` — Live 60-Ch `16 MS/s` NB-IoT Receiver, 4-Defect Ablation & Guard-Band Survey
A receive-only 3GPP TS 36.211/36.212/36.331 NB-IoT physical-layer receiver ([`P1R4N351/NoNBIoT v1.0.0`](https://github.com/P1R4N351/NoNBIoT), **`15,857 B` `.text+.rodata`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn**) using a `16.000 -> 15.360 MS/s` `M=64` 2×-oversampled 4-tap WOLA polyphase DFT (`60` channels @ `240.0 kHz`, `14.4 MHz` span), 2-stage narrowband decimation (25-tap `360 kHz` Hann AA + 33-tap `105 kHz` Blackman `nb_lpf`, `-47.9 dB @ 240 kHz`), `min_e` float32 prefix-sum cancellation guard, `2,016`-hypothesis NSSS (`ZC N=131`, Hadamard `b_q` masks), and `1P/2P` Rel-13/14 NRS + Alamouti SFBC + `r=1/3 K=7` TBCC Viterbi + `CRC-16`. Only public broadcast PHY timing/mode parameters are extracted (`NCellID`, `SFN`, `hyperSFN-LSB`, `schedulingInfoSIB1`, `systemInfoValueTag`, `ab-Enabled`, `operationModeInfo`); zero `IMSI`/`TMSI`/`MAC`/`MCC`/`MNC`/`TAC`/`CellID`.

- **Four real DSP/timing defects caught and fixed across 3 live `M5StickS3` runs (Bruce backup restored and verified after every run):**
  1. Adjacent-LTE bleed -> upgraded `17`-tap `450 kHz` AA to `25`-tap `360 kHz` AA + `33`-tap `105 kHz` Blackman `nb_lpf` (`-47.9 dB @ 240 kHz`, `-83.5 dB @ 450 kHz`).
  2. Float32 prefix-sum catastrophic cancellation -> `nb_lpf` suppressed tail AWGN below float32 ULP of `nb_se[end] = 1.87e7` (`ra = 3.02e7`); fixed with `min_e = 1e-3f * se[end] + 1e-4f` guard in `npss_coarse_1m92` and `ch_npss_autocorr`.
  3. Non-modulo frame sweep & AWS anchor gap -> 6-phase frame-modulo `1.667 ms` sweep + 6 `B66` fallback anchors (`2110.9–2164.8 MHz`).
  4. IRQ-masked `3 ms` capture rejection -> `esp_sdr_rx_capture_span_at(..., 3000u)` dropped ~72% wideband / ~75% narrowband captures (`c16=5/24, 10/30, 5/18`; `nb=6/24, 9/36`); interrupt-safe `nbiot_wait_until_near()` restored **100.0%** capture yield (`c16=24/24, 30/30, 18/18`; `nb=24/24, 36/36`).
- **Final full-coverage live `M5StickS3` results (`v12.0.0-final`):**
  - **B2 PCS-1900 (`4 wins × 6 ph + 4 anchors × 6 ph`, `g=52`):** `c16=24/24, nb=24/24, max_ra=0.430, max_rz=0.302, nb_ra=0.399, nb_mf=0.091, ch_db=-64.6/-59.3/-39.0, np/ns/ok=0/0/0`.
  - **B66 AWS (`5 wins × 6 ph + 6 anchors × 6 ph`, `g=44`):** `c16=30/30, nb=36/36, max_ra=0.496, max_rz=0.310, nb_ra=0.361, nb_mf=0.120, ch_db=-66.3/-62.1/-48.1, np/ns/ok=0/0/0`.
  - **B3 DCS-1800 NA control (`3 wins × 6 ph`, `g=52`):** `c16=18/18, nb=0, max_ra=0.438, max_rz=0.300, ch_db=-66.4/-64.1/-54.7, np/ns/ok=0/0/0`.
  - **Honest null & clock harmonics:** `max_rz` (`0.302` B2, `0.310` B66, `0.300` B3 ctrl) and `nb_mf` (`0.091 / 0.120`) confirm `0` false positives across **`4,320` wideband channel-captures** and **`60` narrowband anchor captures**, cleanly distinguishing crystal harmonics at `1872.0 MHz` (`78×24`), `2120.0 MHz` (`53×40`), and `2160.0 MHz` (`90×24 = 54×40 MHz`).
- **Host verification (`-std=c11 -O2 -Wall -Wextra -Werror -Wconversion`):** `7/7` PASS (`P10_FN_LEN_CHECK bad=0`), including **`TEST 7`** (`+10 dB` stronger `5 MHz` LTE `15 kHz` past NB-IoT band edge -> `err=1225 Hz, rz=0.90, mf=0.97, cfo=1157 Hz (+7 Hz), PCI=291, SFN=612, op=guardband OK`) and `7/7` fault injections rejected.
- **Watcher staging note:** Initial SenseCAP Watcher OTA staging returned `stage_task_create_failed` under constrained internal DRAM, and the Watcher session was offline during the final run; all four `v12.0.0` binaries passed build, `CANARY_OK`, and `NO_TX_OK`.

![NoGSM v1.0 Simultaneous 75-ARFCN 16 MS/s GSM PCS-1900 & DCS-1800 Receiver (v11.0.0)](docs/figures/fig11_nogsm_wideband_pcs_dcs.png)

### 0a-gsm. `NoGSM v1.0.0` — Live 75-ARFCN `16 MS/s` GSM PCS-1900 & DCS-1800 Receiver & `lpf=42` Alias Fix
A receive-only 3GPP TS 45.002/45.003/45.004/45.005 GSM physical-layer sync receiver ([`P1R4N351/NoGSM v1.0.0`](https://github.com/P1R4N351/NoGSM), **`11,733 B` `.text+.rodata`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn**) exploiting the exact `16.000 MS/s / 80 = 200.000 kHz` ARFCN grid with `-100 kHz` pre-shift + `.500 MHz` guard-gap LOs, `esp_sdr_rx_set_lpf(42)` anti-aliasing, FCCH complex-exponential tone detection (capture-wide median `win_floor_pw` SNR `>= 6.0 dB`, `[45, 90] kHz`, `best_rho >= 0.88`, burst contrast `>= 0.30`), CFO-invariant lag-1 differential Laurent SCH sync (`rho_sch >= 0.62`), exact complex `3×3` Cramer LS/MMSE equalizer + 5-tap CIR, `r=1/2 K=5` Viterbi, and `CRC-10`. Only public PHY sync parameters are extracted; voice, SMS, paging, and `IMSI`/`TMSI` are never decoded or stored:

- **SenseCAP Watcher `seq=41` (`v11.0.0-pre`, `50.754 s`, `LPF_AUTO`, `g=52`, `4,823 B` strict RFC-8259 SD record, `sha256=3959ca29...`):**
  - `c16=193, sc=29, fc=477 (141/299 ARFCNs), sy=18/29 (62.1%), ok=0`, `ch_db = -64.1 / -56.3 / -45.4 dBFS`.
  - Exposed three real-world RF/DSP pitfalls: (a) `mean_pw*0.25` biased flat channels by `+6.02 dB`; (b) `ESP_SDR_RX_LPF_AUTO` (`~10 MHz`) aliased `1958.2 MHz` across `±8 MHz` Nyquist of `win 2` (`1967.5 MHz`) into `1974.2 MHz`, producing a fake `-5.8 dB` seam cliff (`1975.0 → 1975.2 MHz`); (c) `rho_sch >= 0.45` admitted `18/29` false lag-1 syncs (all `18` rejected by `CRC-10`).
- **M5StickS3 tightened `v11.0.0` (`lpf=42`, Bruce restored & verified post-test):**
  - **PCS-1900 (`gsm pcs 50`, `g=48`):** `c16=142, sc=68`, **`fc=12` (`40×` suppression vs `seq=41`'s `477`)**, **`sy=4/68` (`5.9%` vs `62.1%`, `10.5×` drop)**, `ok=0`, `ch_db = -66.5 / -59.0 / -44.9 dBFS`. **`lpf=42` flattened the `1975.0 MHz` seam from `-5.8` to `-0.3 dB`**, revealing a clean `10 MHz` flat-top carrier across `1970.4–1979.6 MHz` (`-7.1 dB` drop at `1980.0 MHz`), `15 MHz` LTE B2 `PCI=415` (`1930.8–1944.0 MHz`), `5 MHz` carrier (`1956–1962 MHz`), and `82×24.000 MHz = 1968.0 MHz` (`ARFCN 701`, `-50.8 dBFS`, `+10.4 dB`, `rho=0.000`). The 5 remaining FCCH-trigger ARFCNs (`ok=0`) include `716 (1971.0, cnt=4), 734 (1974.6, cnt=4), 752 (1978.2, cnt=2)` — an exact `3.600 MHz` (`18`-ARFCN) lattice inside the `1970–1980 MHz` carrier — plus `745` (`cnt=1`) and `809` (`cnt=1`).
  - **DCS-1800 NA negative control (`gsm dcs 30`, `g=52`):** `c16=86, sc=43`, **`fc=0, sy=0, ok=0, cells=0`**, clean `-64.1 dBFS` median floor (`-65.1` min); internal `78×24.000 MHz = 1872.0 MHz` (`ARFCN 846`, `-52.5 dBFS`, `+10.7 dB`, `rho=0.000`) rejected with zero false triggers.
- **Host verification (`-std=c11 -O2 -Wall -Wextra -Werror -Wconversion`):** `5/5` PASS (`P10_FN_LEN_CHECK bad=0`) — `CRC-10` `35/35` flips rej + 4-bit fixed (`BSIC=05/03 FN=1358253`), `75-ch 16M` `3/3` (`+120/-80 LSB` DC removed), synthetic MSK + 3-tap multipath + `+22 kHz` CFO + `12 dB` AWGN + DC (`BSIC=6/2 FN=1030945 cfo=21960 Hz [40 Hz err] rho=0.868`), `52F=240.000 ms`, **`7/7` fault injections** (including continuous `2.880 ms` CW spur at exact `+67.708 kHz`).
- **Operational note:** Re-staging the tightened `v11.0.0` binary (`555,920 B`, `fabbeecac...`) onto Watcher hit `stage_task_create_failed` while Watcher's VPN remained in `connecting` (holding internal DRAM below the `8 KiB` stage-worker stack threshold), so tightened `v11.0.0` live A/B verification ran on `M5StickS3`.

![NoBTClassic v1.0 Simultaneous 69-Ch 80 MS/s BT Classic BR/EDR FHSS Receiver (v10.0.0)](docs/figures/fig10_nobtclassic_wideband_fhss.png)

### 0a. `NoBTClassic v1.0.0` — Live 69-Ch `80 MS/s` BT Classic BR/EDR FHSS & AFH Wi-Fi Ch 6 Hole
A receive-only Bluetooth Core 5.4 BR/EDR wideband FHSS receiver ([`P1R4N351/NoBTClassic v1.0.0`](https://github.com/P1R4N351/NoBTClassic), **`8,544 B` `.text+.rodata`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn**) using a mixed-radix 2×-oversampled 4-tap WOLA polyphase DFT (`M=80` `5×16` FFT for 69 ch @ `80 MS/s`; `M=40` `5×8` FFT for 35 ch @ `40 MS/s`), exact `BCH(64,30)` (`0x585713DA9`) with Barker bit-0/bit-63 disambiguation, 54-bit `1/3`-FEC header verification, `BR`/`EDR`/`ID` classification, steady-plateau OLS `h ∈ [0.24, 0.365]` BLE gate, and salted FNV-1a 16-bit `piconet_hash16` (raw LAP/payload never stored or emitted):

- **SenseCAP Watcher `seq=39` (`75.120 s`, `g=44`, `3,703 B` strict RFC-8259 SD record, `sha256=7974906e...`):**
  - **`c80=118/118`, `c40=107`, `ac=73` (`br=51, edr=5, id=17`)**, `giac=0, liac=0, hops=0, odd=5, even=14`.
  - **`3` distinct salted `piconet_hash16` IDs across `32` active channels:** `0x865b` (`ch 0,10,15,55,61,62,64,66,77,78`, EDR on `ch 55`, two-crystal split `+15.32..+17.92 ppm` vs `-9.73..-10.93 ppm` + `ID` bursts `-5.20..+0.48 ppm`), `0x0712` (`ch 2,69,78`, `fec=18/18`, `+1.58..+8.47 ppm`), `0x67e2` (`ch 70`, `fec=18/18`, `err=1`, `+5.13 ppm`).
  - **Live AFH Wi-Fi Ch 6 avoidance hole:** **`ch 23..53 = 0/73` BCH(64,30) hits** directly across the `-37.9 dBFS` Wi-Fi Ch 6 hump (peak `ch 34`, `2436 MHz`).
- **M5StickS3 live (`g=52`, Bruce restored post-test):**
  - **`c80=104/104`, `c40=90`, `ac=12` (`br=10, edr=2`, `12/12 fec=18/18`)**, `odd=0, even=44, hops=0`. Single piconet `0xfaaf` across `8` channels (`20,58,62,63,64,66,70,72`), BR `-0.99..-3.61 ppm` vs EDR `+11.86/+12.66 ppm`. Same `ch 23..53` hole (`0/12`, peak `-36.2 dBFS` @ `ch 46`).
- **Honest `v1.1` notes:** dual-phase (`ph=0/1`) hits on the same channel within `<= 2 µs` need deduplication; coarse `ch_bursts` admits some BLE advertising bursts (e.g. `ch 24` = BLE Ch 38) that `BCH(64,30)` + `18/18` FEC cleanly rejects; `BR` `pv=0.2..1.0` likely reflects `POLL`/`NULL` end-of-frame ramp-down or elevated `hv`; intra-capture `625 µs` hop-pairs were `0/0` (expected for `1,152 µs` bursts).
- **Host verification (`-std=c11 -O2 -Wall -Wextra -Werror -Wconversion`):** `6/6` PASS — GIAC `0x475c58cc73345e72` (`64/64` 1-bit fixed), FFT `max_err=8.79e-06`, 80M 69-ch `5/5` (BLE `h=0.50` rej), 40M `625 µs` hop-pair, bit-63 fix + `18/18` FEC, `6/6` fault injections.

![NoDECT v1.1 16 Live US DECT 6.0 R-CRC-16 Decodes & Dual-Board Ch 2 Unblind](docs/figures/fig9_nodect_dect6_wideband.png)

### 0b. `NoDECT v1.1.0` — `16` Live US DECT 6.0 R-CRC-16 Decodes & Dual-Board Ch 2 Unblind
A receive-only ETSI EN 300 175-2/3 DECT GFSK/TDMA stack ([`P1R4N351/NoDECT v1.1.0`](https://github.com/P1R4N351/NoDECT), **`5,040 B` `.text+.rodata`, `0 B` `.bss`, zero `malloc`, `<= 60` lines/fn**) performing simultaneous 5-ch US DECT 6.0 (`16 -> 4 MS/s`, 31-tap Blackman FIR) and 10-ch EU DECT (`40 -> 4 MS/s`, 47-tap Blackman FIR) reception with `+0.864 MHz` guard-gap LO offset (`1925.856 MHz` US6 / `1889.568 MHz` EU), capture-wide IQ DC mean removal, 4-phase Gaussian `BT=0.5` S-field matched filtering, `O(1)` prefix-sum local CFO cancellation (`±250 kHz`), R-CRC-16 (`0x0589`, `^ 0x0001`), and salted FNV-1a 16-bit RFPI hashing (raw 40-bit RFPIs never emitted):

- **SenseCAP Watcher `seq=37` (`v1.0.0`, `41.982 s`, `22` caps, `697 B` SD record):** `sync=8` (`Ch 1: 6, Ch 3: 2`), **`crc=2, rfp=2, pp=0`** — **Cell 1 `Qt` on Ch 3 (`1923.264 MHz`)**: `sn=0, cn=9, pscn=31, mask=64`, `rho=0.843/0.855`, `snr=12.83/13.52 dB`, `cfo=-11,619/-9,419 Hz`, `dev=328.6/323.1 kHz`.
- **SenseCAP Watcher `seq=38` (`v1.0.0`, `42.661 s`, `22` caps, `lkc=1`, `1,538 B` SD record, `sha256=e2b600c9...`):** `sync=14` (`Ch 0: 10, Ch 1: 4`), **`crc=10, rfp=10, pp=0`** — **distinct Cell 2 `Qt` on Ch 0 (`1928.448 MHz`)**: `sn=2, cn=48, pscn=39, mask=336`, `rho=0.903–0.958`, `snr=14.88–18.65 dB`, `cfo=-40,208..-27,700 Hz`, `dev=230.5–248.6 kHz`. Ch 2 blinded at `-28.00 dBFS` (`0` bursts).
- **SenseCAP Watcher `seq=40` (`v1.1.0` A/B, `42.235 s`, `17` caps, `913 B` SD record, `sha256=e0034297...`):** **`ch_db[2]: -28.00 -> -54.91 dBFS` (`-26.91 dB` vs `seq=38`; `-26.44 dB` vs `seq=37`), bursts `0 -> 364`, S-field syncs `0 -> 2`**, while repeating Cell 2 `Qt` on Ch 0 (**`crc=4/10, rfp=4, pp=0`**, `rho=0.920–0.947`, `snr=14.57–18.53 dB`, `dev=233.0–242.5 kHz`).
- **M5StickS3 (`v1.0.0` -> `v1.1.0`, `g=52`, Bruce restored post-test):** US6 Ch 2 dropped **`-20.87 dB` (`-33.76 -> -54.63 dBFS`), bursts `0 -> 12`** (`sync=0, crc=0` indoors); EU control (`1880–1900 MHz`, `11` caps @ `40 MS/s`) clean `-55.6 dBFS` floor, `0` sync / `0` R-CRC.
- **Host verification (`-std=c11 -O2 -Wall -Wextra -Werror -Wconversion`):** `6/6` PASS — `64/64` R-CRC-16 flips rejected, `2/2` RFP+PP @ AWGN+CFO (`136282/-134897 Hz`), `5-ch US 16M` `[1,0,1,0,1]`, `10-ch EU 40M` `3/3`, `6/6` fault injections, **Test 6 `dc_spike_guard_gap` (`+120/-80 LSB` DC removed at `1925.856 MHz`, `0` adj false)**

![NoPresence v1.0 Bare ESP32-S3 Raw-IQ Passive Wi-Fi Sensing & Empty-Room Control (v9.0.0)](docs/figures/fig8_nopresence_wifi_microdoppler.png)

### 0c. `NoPresence v1.0.0` — Raw-IQ `40/80 MS/s` Zero-MAC Passive Wi-Fi Sensing & Empty-Room Control Finding
A new receive-only blind IEEE 802.11-2020 `L-STF + L-LTF` OFDM sensing stack ([`P1R4N351/NoPresence v1.0.0`](https://github.com/P1R4N351/NoPresence), **`10,738 B` `.text+.rodata`, `0 B` `.bss`, all functions `<= 60` lines**) running on bare ESP32-S3 with **zero Wi-Fi MAC association, zero vendor CSI API, and zero MAC/BSSID/SSID/payload extraction**:

- **Live `M5StickS3` bring-up discoveries & `8.7×` speedup:**
  1. Initial live probe exposed an `11`-bit `[10:0]/[21:11]` unpack mismatch vs `esp_sdr_rx.h`'s exact `10`-bit signed `[19:10]/[9:0]` layout (`tri_db = -8.5 dBFS`, `0` hits); fixing to `10`-bit immediately recovered real `-32..-45 dBFS` power and live OFDM locks across `Ch 1` and `Ch 11`.
  2. Diagnostic counters (`diag=[1200, 1012, 34, 79]`) pinpointed software `cosf/sinf` inside `find_ltf_start()`'s inner loop stalling `caps_40m` at `71–73`; switching to complex phasor stepping + `NP_STF_THRESH=0.72` + `NP_STF_PWR_MIN=64*64` + `|cfo_ppm|<=80` jumped throughput **`8.7×`** (`71 → 616`, `73 → 636` spans) and `frames_total` from `16/19` to **`135/110`**.
- **Two back-to-back live `60 s` ambient captures (`M5StickS3`, Bruce backup restored & verified post-test):**
  - **Epoch 1:** `tri80 = 22/22` (`Ch 1/6/11` hits `[5, 3, 5]`, `db = [-32.5, -32.6, -32.7]`), `c40 = 616`, `fr = 135`, `links = 6`, `dom = 62` (`52.6 s`, `-8.40 ppm`, `20.79 dB SNR`), `rms_diff = 0.287`, `amp_cv = 0.176`, `eigen_ratio = 0.604`, `resp = 28.8 BPM / 5.76 dB (FAP=1.00)`, `state = ACTIVE_MOTION`.
  - **Epoch 2:** `tri80 = 24/24` (`Ch 1/6/11` hits `[9, 5, 1]`, `db = [-34.4, -34.3, -36.9]`), `c40 = 636`, `fr = 110`, `links = 9`, `dom = 53` (`54.8 s`, `-8.23 ppm`, `21.80 dB SNR`), `rms_diff = 0.203`, `amp_cv = 0.157`, `eigen_ratio = 0.557`, `resp = 25.2 BPM / 6.75 dB (FAP=1.00)`, `state = ACTIVE_MOTION`.
  - **Cross-epoch zero-MAC emitter repeatability:** dominant AP matched at **`-8.40` vs `-8.23 ppm` (`0.17 ppm` delta)**; secondary emitters matched at `+11.76` vs `+12.09/+12.28 ppm` and `-68.16` vs `-68.47 ppm`.
  - **Controlled empty-room confounder finding (Watcher `seq=36`, Ch 6 `2437 MHz`, `63.925 s`, `g=48`, `3,895 B` SD record):** `tri80 = 23/23` (`Ch 1/6/11` hits `[2, 9, 0]`, `db = [-25.02, -21.44, -22.99]`; cumulative **`69/69` `80M` spans**), `c40 = 925`, `fr = 170`, **`n_links = 12` (saturated)**, `dom = 57` (`54.683 s`, `1.02 Hz`, `-9.44 ppm`), **`csi_rms_diff = 0.6524`, `amp_cv = 0.301`, `eigen_ratio = 0.6357`, `state = ACTIVE_MOTION`, `resp = 25.2 BPM / 10.59 dB (FAP = 0.0193)`**. With zero human motion in the empty workshop, zero-MAC `±3 ppm` CFO clustering alone merged distinct transmitters or beam/power states in a dense 12-AP environment (`links 8 & 10` sat at `-4.90` & `-4.82 ppm`, only `0.08 ppm` apart), producing false motion variance and a marginal Lomb-Scargle spur. `NoPresence v1.1` requires tighter joint `(CFO, |H|)` disambiguation, higher SNR/rate gating, or a per-room baseline before claiming empty-vs-occupied discrimination.
- **Host verification (`-std=c11 -O2 -Wall -Wextra -Werror -Wconversion`):** `80/80` static empty (`STATIC_EMPTY`, `clean_err=21.9 Hz`, `fap=1.000`), **`16.80 BPM` breathing human (`exp 16.8`, `30.7 dB`, `FAP=7.43e-42`, `eig=0.91`, `STATIONARY_PRESENCE`)**, dual-AP zero-MAC (`19.20 BPM`), walking motion (`ACTIVE_MOTION`, `rms=0.771`), `tri80m` `3/3`, fault injections `6/6` rejected (`0` false triggers).

![810 MHz Live RF Spectrum, Rooftop LTE Clusters & NoGSM/NoBLE/NoBTClassic Spans (v11.0.0)](docs/figures/fig1_810mhz_esp32s3_spectrum.png)

### 1. `NoAperture` Live `dual_lock=1` (`NoRadar v1.2.1`) & Canary-Gated SD App Vault
Fixing all three root causes uncovered by the honest `v6.0.0` `seq=33` null produced the **first live bare ESP32-S3 `dual_lock=1` dual-carrier synthetic-aperture cellular interferometer capture (`seq=35`)**, loaded directly out of `/sdcard/piranesi/apps/piranesi-radar.bin` without rebooting the host firmware:

![NoAperture Live 80 MS/s Dual-Carrier Super-Resolution & Canary-Gated SD App Vault (v7.0.0)](docs/figures/fig7_noaperture_80m_live_and_sdcard.png)

- **Live `seq=35` (`37.6 s`, `mode=lora24_all`, `band=66`, `cb_tripped=false`, `piranesi-radar.bin`):**
  - Dual carriers: **`f1 = 2132.5 MHz` + `f2 = 2167.0 MHz`** (**`34.5 MHz` synthetic AWS-1 aperture**), both **`PCI = 94`**, `xtal_ppb = -6,398`, `g = 52`, **`10 / 10` live `80 MS/s` spans**, `M = 64` pulses.
  - **`dual_lock = 1`, `xcoh_valid = true`**: `snr = [11.45, 16.06] dB`, `coh = [12.73, 11.28] dB`, `dt_ns = -1978.39 ns`, `dppb = -4.33 ppb`.
  - **Honest cross-carrier phase:** `xcoh = -7.46 dB` (no vacuous zero-vector `18.1 dB` artifact; reflects real-world incoherent cross-carrier phase in indoor multipath).
  - **Super-resolution (`4096`-pt @ `15 kHz`, `dR = 4.8794 m/tap`):** **`fwhm_single = 121.6 m -> fwhm_clean = 20.1 m` (`6.05×` sharpening)**, resolving **4 reflectors**: `4.88 m (0.0 dB)`, `29.28 m (-6.23 dB)`, `39.04 m (-15.97 dB)`, `48.79 m (-16.44 dB)`.
  - Strict RFC-8259 JSON (`0` unquoted `-inf`), full 48-tap float `dirty_db` and `clean_db` written losslessly to `/sdcard/piranesi/sdr/seq_00035_ap80.json` (**`1,118 B`**, `1.09×` the `1,024 B` NVS summary limit).
- **Standalone `P1R4N351/NoRadar v1.2.1` host verification (`-std=c11 -O2 -Wall -Wextra -Werror -Wconversion`):**
  - `+8,400 cyc` trigger offset -> `dual=1, xcoh_valid=1, xcoh=18.1 dB, fwhm=6.3 m`.
  - Zero-IQ fault injection -> `dual=0, xcoh_valid=0, xcoh=-90.0 dB, snr=-99.0 dB`.
  - Two-path `80M` (`0.0 m`, `24.4 m`): `fwhm: 92.6 m -> 6.3 m` (`14.8×`); pure direct-path sync `dt=18.2 ns` (`exp 18.0 ns`).
- **Canary-Gated SD App Vault (`/sdcard/piranesi/apps/`) & Lossless RF Recorder (`/sdcard/piranesi/sdr/`):**
  - Populated with 3 verified `v7.0.0` apps (`piranesi-sdr.bin` `503,056 B`, `piranesi-ble.bin` `502,912 B`, `piranesi-radar.bin` `502,992 B`; `project` verified, `no_tx.cmake` PASS, canary marker OK).
  - **Delta #27 live canary rejection proof:** Forged `bad-nocanary.bin` (`69,632 B`, valid `0xE9` + `0xABCD5432` + `"piranesi-sdr"`, zero auto-return canary, SHA-256 `e40bb6b9...`) was rejected before flashing `ota_1` (`last_stage_ok: false`, `last_stage_err: "missing_auto_return_canary"`) and unlinked (`sd_apps_count` remained `3`).
  - **Non-reboot SD app switching:** `piranesi-ble.bin` loaded (`uptime_s: 2632 -> 2647 s`, `inactive_project: "piranesi-ble"`); `piranesi-radar.bin` loaded (`uptime_s: 385 -> 425 s`, `inactive_project: "piranesi-radar"`).
  - **Lossless SD recorder & `manifest.ndjson` (`171 B`, 2 rows):** `seq=34` `seq_00034_ble.json` (**`1,394 B`**, `1.36×` NVS limit); `seq=35` `seq_00035_ap80.json` (**`1,118 B`**, `1.09×` NVS limit).
  - **Transport pacing root cause & operational candor:** Unpaced `15.7–23.0 KB` TCP bursts (`cwnd=10`) stalled the wireless link (`bytes_retrans=3,720–7,960, cwnd=1, backoff=5, rto=7,200 ms`) past the `10 s` HTTP timeout; pacing binary writes to **`2,048 B / 80 ms` (`~25 KB/s`, `500 ms` final ACK settle)** populated `3/3` apps + canary proof on attempt `1/4` each in `2m01s`. Immediately after `seq=35` + `sd_pull`, `free_internal` DRAM dipped to `13,467 B` (`min 2,708 B`), returning `sd_load_task_failed` on the `8 KiB` restore task stack; a host reboot reclaimed internal DRAM above `20 KiB`, and `piranesi-sdr.bin` (`v7.0.0`, `sha256=bf9f87d3...`) restored cleanly from SD into `ota_1` (`last_stage_ok: true`, `cb_tripped: false`, `sd_apps_count: 3`, `sd_data_count: 3`).

### 2. `NoBLE v1.0` — First Bare ESP32-S3 Simultaneous 34-Ch `80 MS/s` / 18-Ch `40 MS/s` Wideband BLE SDR & Fingerprinter
A receive-only Bluetooth Core 5.4 LE wideband sniffer (`P1R4N351/NoBLE v1.0.0`, `7,096 B` `.text+.rodata`, `0 B` `.bss`, `256 B` max Xtensa stack, `74,508 B` caller-supplied workspace) built around a **2×-oversampled WOLA polyphase DFT filterbank** (`M=40, D=20` @ `80 MS/s` for `34` simultaneous `4.0 MS/s` channels; `M=20, D=10` @ `40 MS/s` for `18` simultaneous channels, `fc=1.25 MHz` Blackman-Harris prototype):

![NoBLE v1.0 Wideband BLE Spectrum & RF Silicon Fingerprint Space](docs/figures/fig5_noble_wideband_ble.png)

- **Physical-layer RF silicon fingerprinting & strict privacy invariant:** Exact `2×2` OLS `(CFO, dev)` fit over the `0x8E89BED6` Preamble+AA waveform cancels its `+4` bit imbalance (`18` ones, `14` zeros); `BLE 2M` uses steady-plateau AA symbols for `mod_h`. **Never stores, logs, or serializes 48-bit MAC addresses (`AdvA`/`InitA`), private connection Access Addresses, or advertising/data payload bytes.**
- **Combined live totals (`seq=31 + seq=32 + seq=34`):** **`144 / 144` `80 MS/s` 3-bank gapless spans (`100.0%`)**, **`452` `40 MS/s` captures**, **`53` CRC-24 BLE 1M packets**, **`2` blind GFSK data-channel hops**, and **`1` live `24.0 MHz` `Ch 37 -> Ch 38` hop-pair in `625 µs`**.
  - **`seq=31` (`89.4 s`, `band=41`, `gain=52`):** `79/79` `80 MS/s` spans, `120` `40 MS/s`, `21` CRC-24 1M (`Ch 37: 3, Ch 38: 8, Ch 39: 10`), `2` blind data hops (`Ch 6, Ch 17`).
  - **`seq=32` (`90.2 s`, `band=66`, `gain=48`):** `231` `40 MS/s`, `24` CRC-24 1M (`Ch 37: 13, Ch 38: 8, Ch 39: 3`), live intra-capture `24.0 MHz` `Ch 37 -> Ch 38` hop-pair (`dt = 625 µs`, `-2.5 ppm`, `h = 0.43`, **zero LO retuning**). *(Ch 14..21 report `-96 dBFS` as the unvisited gap between `f_LO=2414` and `2468 MHz`.)*
  - **`seq=34` (`75.1 s`, `band=41`, `gain=52`, loaded from SD `piranesi-ble.bin`):** **`65/65` `80 MS/s` spans (`100.0%`)**, `101` `40 MS/s`, `8` CRC-24 1M (`Ch 37: 2, Ch 38: 6`), **`1,394 B` lossless SD record** (`seq_00034_ble.json`) containing all 8 full RF silicon fingerprints — revealing a tight **cross-channel `len=32` crystal cluster** (`-31.52 ppm` @ `2402 MHz` `45.5 dB`, `-34.11 ppm` @ `2402 MHz` `30.9 dB`, `-33.90 ppm` @ `2426 MHz` `40.0 dB`).
- **Host verification (`-Werror`):** `ch37 whit0=0x8d crc24=0x285504`; `40M 18-ch`: `5/5` CRC-24 (`4× 1M + 1× 2M`), `1/1` blind data-hop, `0` Wi-Fi OFDM false triggers, `1/1` `24 MHz` hop-pair (`440.0 µs`); `80M 34-ch`: `4/4` across `64 MHz`, `0` adjacent bleed; `6/6` fault injections.

### 3. `NoRadar v1.2.1` — Two Live `40 MS/s` Bistatic Illuminators & Two-Phase MTI
With `v5.0.0`, `NoRadar` upgraded to a **two-phase parity-deinterleaved MTI clutter canceller** (`v1.1.0`) subtracting DC + linear drift independently across even (`m=2k`, `sf0/ns=0`) and odd (`m=2k+1`, `sf5/ns=10`) pulses, locking **two independent rooftop illuminators (`B2 PCS FDD 1937.5 MHz, PCI=415` and `B66 AWS FDD 2162.5 MHz, PCI=94`)**:

![NoRadar Live 40 MS/s Dual-Illuminator Multipath Tomography & MIMO Decomposition](docs/figures/fig2_noradar_multipath_mimo.png)

| Capture | Illuminator | Ver | `M` / PRF | CRS Config | Coherent Gain | Efficiency | `sup` (MTI) | Peak 0 (`R`, `fD`, `SNR`) | `tau_rms` | MIMO (dB) |
|---:|---|---|---:|---|---:|---:|---:|---|---:|---|
| `seq=19` | `1937.5 MHz` B2 `PCI=415` | `v1.0.4` | `128` / `200 Hz` | `75 PRB` (15 MHz), `2P` MIB | `20.0 / 21.07 dB` | `78.1%` | `0.4 dB` | `39 m, -100.0 Hz, 10.8 dB`* | `43 ns` | `[0.0, +0.8, off, off]` |
| **`seq=30`** | **`2162.5 MHz` B66 `PCI=94`** | **`v1.1.0`** | **`128` / `200 Hz`** | **`25 PRB` (5 MHz), `1P` CRS** | **`20.6 / 21.07 dB`** | **`89.7%`** | **`4.3 dB` (+3.9)** | **`65 m, +51.6 Hz, 11.3 dB`** | **`376 ns`†** | **`[0.0, off, off, off]`** |

\* In `seq=19` (`v1.0.4`), the `-100.0 Hz` (`-PRF/2`) peak was the `(-1)^m` `sf0/sf5` alternation artifact. In `seq=30` (`v1.1.0`), that artifact is gone (**`0` peaks `|fD| >= 95 Hz`**, live clutter suppression jumped **`+3.9 dB`**, Delta #27 host test jumped **`14.3 → 26.7 dB`**, **`+12.4 dB`**).
† `tau_rms = 376 ns` on `seq=30` reflects both multipath and the narrower `5 MHz` (`25 PRB`) CRS aperture mainlobe relative to `15 MHz` (`75 PRB`) in `seq=19`.

![NoRadar v1.1/v1.2 Two-Phase MTI Artifact Removal & Multi-Site Atomic Clock Metrology](docs/figures/fig3_noradar_range_doppler_chronos.png)

### 4. `NoChronos v1.1` — Eleven Cross-Band Clock Observations (`PCI=415` + `PCI=94`) & NVS-Persisted `nr_scan`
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
| `33` | `2132.5` | B66 AWS (FDD) | `94` | `NoAperture` lock | `dual_lock=0` (historical null) | — | **`-6,493 ppb`** |
| **`35`** | **`2132.5 + 2167.0`** | **B66 AWS (FDD)** | **`94`** | **`NoAperture` `dual_lock=1`** | **`34.5 MHz`, `10/10` `80M`, `6.05×` FWHM** | **`11.45 / 16.06 dB`** | **`-6,398 ppb`** |

- **`seq=18` `PCI=415` cross-duplex ensemble:** `-6,574 ± 48.8 ppb` (`69 ppb` span across `667.5 MHz`).
- **`seq=27` `PCI=94` B66 pair:** `-6,703` & `-6,634 ppb` (`69 ppb` span across `30 MHz`); full 3-cell ensemble `-6,506 ± 284.1 ppb`, drift `+1.75 ppb/s` (‡ `seq=27` `1937.5 MHz` MIB was at low indoor `2.2 dB` SNR).
- **NVS-persisted crystal lock (`seq=29`):** Eliminated the cold LTE anchor search on `nr_scan`, boosting 120 s 5G NR coverage **`1.95×`** (`922` → **`1,802` pts**).

### 5. `No802154 v1.0` — Simultaneous 6-Ch `40 MS/s` / 3-Ch `16 MS/s` Zigbee, Thread & Matter DSSS
A receive-only IEEE 802.15.4-2020 O-QPSK half-sine DSSS receiver (`6,704 B` `.text+.rodata`, `0 B` `.bss`, `160 B` max Xtensa stack, PAN/MAC addresses strictly omitted) running live on the bare ESP32-S3:

![No802154 Simultaneous 6-Channel Zigbee/Thread/Matter DSSS Receiver on ESP32-S3](docs/figures/fig4_no802154_wideband_dsss.png)

- **Live `seq=26` (`74.4 s`, `gain=48`):** **`720` simultaneous channel-dwells** across `Ch 11..26` (`2405–2480 MHz`): `60 × 6-ch` at `40 MS/s` (`360` dwells) + `120 × 3-ch` at `16 MS/s` (`360` dwells), zero panics, zero false positives (`sfd=0, crc=0` honest null on live frames).
- **Host verification (`-Werror`):** `16 MS/s` 3-ch simultaneous: **`3/3` CRC-16**, CFO error `<= 13 Hz`; `40 MS/s` 6-ch collision-in-time: **`4/4` CRC-16**, **`0` bleed**; Delta #27 fault injections: **`6/6` PASS**.

---

## Fifteen-Stack Footprint & Empirical Ablations (`ESP-IDF v6.1.1`, `no_tx.cmake`: PASS, `canary`: OK)

![Piranesi-SDR-Suite v13.0.0 Footprint & Ablations](docs/figures/fig6_nine_frontiers_footprint.png)

Combined 15 PHY stacks: **`180,284 B` (`176.06 KiB`) `.text+.rodata`**, **`131 B` `.bss`** (`14/15` stacks at `0 B` `.bss`). Runner + CLI + SD Vault (`app_main + sdr_runner + sdr_sd`): **`80,829 B` (`78.93 KiB`)**, `24,711 B` `.bss`.

| Target / Variant | Binary Size | OTA Free | SHA-256 | `no_tx` / Canary |
|---|---:|---:|---|---|
| **SenseCAP Watcher (`piranesi-sdr`)** | **`589,104 B`** (`0x8fd30`) | `90.6%` | `136aecb7b430a24fe8c899fcca253c5663008682eb41ea549f91deb3ffd96401` | `PASS` / `OK` |
| **SenseCAP Watcher (`piranesi-ble`)** | **`588,864 B`** (`0x8fc40`) | `90.6%` | `75dfd812315626fdbaee3eaec15013505fe5bb51c7b2938b686ca41e169a3d8e` | `PASS` / `OK` |
| **SenseCAP Watcher (`piranesi-radar`)** | **`588,912 B`** (`0x8fc70`) | `90.6%` | `28966fbbae3c3b997cb8709f361d8cd78f9b68de6f3f55a1b19c8877e92afca9` | `PASS` / `OK` |
| **M5StickS3 (`piranesi-sdr`)** | **`475,184 B`** (`0x74030`) | `84.9%` | `9d46c67dae8e112fc294a616fcb7fc73d869a7f17f80c356b9f69afbc2061a24` | `PASS` / `OK` |

| Frontier | Standalone Repo / PR | `.text + .rodata` | Max DSP Stack | Verification |
|---|---|---:|---:|---|
| 5G NR SSB/MIB + SIB1 | [`jonathanmuller/NoModem#71`](https://github.com/jonathanmuller/NoModem/pull/71) | `35.7 KiB` | Bounded, zero heap | 9/9 host SIB1 tests (`-Werror`); `1,802` live pts (`seq=29`) |
| **`NoRadar v1.2.1` + `NoAperture`** | **[`P1R4N351/NoRadar`](https://github.com/P1R4N351/NoRadar) (`v1.2.1`)** | **`29.6 KiB`** | **`736 B` / `560 B`** | **2 live `M=128` sites; live `seq=35` `dual_lock=1` `6.05×` FWHM (`121.6 → 20.1 m`)** |
| **`NoNBIoT v1.0.0` (60-ch NB-IoT)** | **[`P1R4N351/NoNBIoT`](https://github.com/P1R4N351/NoNBIoT) (`v1.0.0`)** | **`15.5 KiB`** | **`<= 60` lines/fn, `0 B` `.bss`** | **`7/7` host (`+10 dB` adj LTE); `100%` 6-phase yield (`4,320` WB + `60` NB), `0` FP** |
| **`NoGSM v1.0.0` (PCS-1900/DCS-1800)** | **[`P1R4N351/NoGSM`](https://github.com/P1R4N351/NoGSM) (`v1.0.0`)** | **`11.5 KiB`** | **`<= 60` lines/fn, `0 B` `.bss`** | **`5/5` host (`7/7` faults); `40×` FCCH drop; `lpf=42` seam fix; `0/140` SCH** |
| **`NoWiFi6 v1.0.0` (802.11ax HE)** | **[`P1R4N351/NoWiFi6`](https://github.com/P1R4N351/NoWiFi6) (`v1.0.0`)** | **`11.4 KiB`** | **`<= 60` lines/fn, `0 B` `.bss`** | **`7/7` host (`7/7` faults); `501` live fr (`4` HE-SU incl. `1024-QAM`, `0/366` wkshp FP)** |
| DJI OcuSync / DroneID | [`P1R4N351/NoDroneID`](https://github.com/P1R4N351/NoDroneID) | `11.1 KiB` | `208 B` (`bcjr_siso_sliding`) | `7,200/7,200` OTA DJI Mini 2; `0/20` → `18/20` rescue |
| **`NoPresence v1.0.0` (Wi-Fi OFDM)** | **[`P1R4N351/NoPresence`](https://github.com/P1R4N351/NoPresence) (`v1.0.0`)** | **`10.5 KiB`** | **`<= 60` lines/fn, `0 B` `.bss`** | **Host `16.80 BPM` (`30.7 dB`); `69/69` live tri-ch `80M`; `seq=36` empty-room confounder** |
| 2.4 GHz LoRa / ELRS | [`P1R4N351/NoLoRa-2.4`](https://github.com/P1R4N351/NoLoRa-2.4) | `8.9 KiB` | Zero heap | 3-bank gapless `46,080`-sample CSS demod |
| **`NoBTClassic v1.0.0` (BR/EDR FHSS)** | **[`P1R4N351/NoBTClassic`](https://github.com/P1R4N351/NoBTClassic) (`v1.0.0`)** | **`8.3 KiB`** | **`<= 60` lines/fn, `0 B` `.bss`** | **`222/222` live `80M`, `85` BCH hits, AFH Ch 6 hole (`0` hits)** |
| NASA DSN S-Band | [`P1R4N351/NoDSN`](https://github.com/P1R4N351/NoDSN) (`v1.1`) | `7.0 KiB` | `608 B` (`dsn_viterbi`) | Dual-basis `RS(255,223)` + `-8.2 dB` DC-notch ablation |
| **BLE `1M/2M` + Blind Data-Hop** | **[`P1R4N351/NoBLE`](https://github.com/P1R4N351/NoBLE) (`v1.0.0`)** | **`6.9 KiB`** | **`256 B`** | **`144/144` live `80M`, `53` CRC-24 1M, `2` dhop, `625 µs` `24 MHz` hop-pair** |
| IEEE 802.15.4 (Zigbee/Thread/Matter) | [`P1R4N351/No802154`](https://github.com/P1R4N351/No802154) (`v1.0.0`) | `6.5 KiB` | `160 B` | 3-ch `16M` `3/3`, 6-ch `40M` `4/4`, `720` live dwells (`seq=26`) |
| **`NoDECT v1.1.0` (US6 / EU DECT)** | **[`P1R4N351/NoDECT`](https://github.com/P1R4N351/NoDECT) (`v1.1.0`)** | **`4.9 KiB`** | **`<= 60` lines/fn, `0 B` `.bss`** | **`6/6` host; `16` live US6 R-CRC-16; Ch 2 `-26.91/-20.87 dB` unblind** |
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
| 33 | 6.0 | `NoAperture` B66 | 48.1 | `10/10` `80M`, `dual_lock=0` | Historical null (45 s guard fallback + omitted `t_sf0_cal` + raw `-inf`; **resolved live in `seq=35`**) |
| 36 | 9.0 | `NoPresence` empty control | 63.9 | `23/23` `80M`, `12/12` links, `rms=0.652` | Confounder: empty room flagged `ACTIVE_MOTION` + `resp_fap=0.0193` (CFO-only merge in dense AP room) |
| S3 | 9.0 | `NoDECT` US6 / EU control | 50 / 25 | `21/11` caps, `sync=0, crc=0` | Honest null indoors (US6 Ch 4 burst elevation `1,997` blks; EU clean `-55.6 dBFS` baseline) |
| 41 | 11.0-pre | `NoGSM` PCS-1900 (`LPF_AUTO`) | 50.8 | `fc=477, sy=18/29, ok=0` | Pre-tightening baseline exposed `mean_pw*0.25` bias, `1975.0 MHz` Nyquist alias (`-5.8 dB`), `rho_sch=0.45` |
| S3 | 11.0 | `NoGSM` PCS-1900 / DCS-1800 (`lpf=42`) | 50 / 30 | `fc=12/0, sy=4/0, ok=0` | Honest null indoors (`0/140` total SCH); `40×` FCCH drop, `-0.3 dB` seam fix, DCS clock `1872 MHz` rej |
| S3 | 12.0 | `NoNBIoT` B2 / B66 / B3 ctrl | 55 / 55 / 30 | `72/72` WB, `60/60` NB, `rz=0.30/0.31/0.30` | Honest null indoors (`0` false positives across `4,320` WB + `60` NB); `100%` 6-phase yield via `nbiot_wait_until_near()` |
| 42 | 13.0 | `NoWiFi6` workshop ctrl (`band=7`) | 89.0 | `149/149` `80M`, `366` fr (`237g+129n`), `HE=0` | Negative control (`0/366 = 0.00%` false-HE rate); `129` `11n` MIMO CRC-8 decodes across 5 CFO clusters (`4,459 B` SD) |

---

## Reproducing the Figures & Raw Data

```sh
python3 scripts/plot_showcase.py
```

- [`data/nowifi6_live.json`](data/nowifi6_live.json) — `NoWiFi6 v1.0.0` DSP footprint (`11,685 B / 0 B .bss`), `7/7` host tests (`7/7` faults, `31`-tap Blackman `-61.7 dB`), Home `M5StickS3` Runs 1 & 2 (`4` live `802.11ax` `HE-SU` incl. `1024-QAM MCS=11` at `-25 MHz` off-center in `80 MS/s`), and Workshop `Watcher seq=42` (`366` fr, `129` `11n` CRC-8, `0/366` false-HE negative control); zero PSDU/MAC/BSSID/SSID.
- [`data/nonbiot_live.json`](data/nonbiot_live.json) — `NoNBIoT v1.0.0` DSP footprint (`15,857 B / 0 B .bss`), `7/7` host tests (incl. `TEST 7` `+10 dB` adjacent LTE 15 kHz away), 4-defect ablation, 3-run `M5StickS3` telemetry (`pre`/`mid`/`final`, `100%` yield `72/72` WB + `60/60` NB, honest null `max_rz=0.302/0.310/0.300`, `0` false positives), full `240`/`300`/`180` `ch_db` arrays, and crystal harmonics.
- [`data/nogsm_live.json`](data/nogsm_live.json) — `NoGSM v1.0.0` DSP footprint (`11,733 B / 0 B .bss`), `5/5` host tests (`7/7` fault injections incl. continuous `+67.708 kHz` CW spur), live Watcher `seq=41` (`v11.0.0-pre`, `LPF_AUTO`, `4,823 B` SD record) vs M5StickS3 tightened `v11.0.0` (`lpf=42`, PCS-1900 `fc=12, sy=4/68, ok=0` + DCS-1800 control `fc=0, sy=0, ok=0`), full `299`/`188` `ch_db` arrays, and `200 kHz` PCS-1900 carrier analysis.
- [`data/nobtclassic_live.json`](data/nobtclassic_live.json) — `NoBTClassic v1.0.0` DSP footprint (`8,544 B / 0 B .bss`), `6/6` host tests (`FFT err=8.79e-6`), live Watcher `seq=39` (`118/118` `80M`, `ac=73`, `32` ch, `3` piconets) + M5StickS3 (`104/104` `80M`, `ac=12`, `8` ch, `0xfaaf`), AFH Ch 6 avoidance hole (`ch 23..53 = 0 hits`), and `v1.1` refinement notes.
- [`data/nodect_live.json`](data/nodect_live.json) — `NoDECT v1.1.0` DSP footprint (`5,040 B / 0 B .bss`), `6/6` host verification (`64/64` flips, Test 6 DC `+120/-80 LSB`), live Watcher `seq=37` (Cell 1, `2/8`), `seq=38` (Cell 2, `10/14`), and `seq=40` (`v1.1.0`, `4/10`, Ch 2 `-26.91 dB`, `0->364` bursts, `0->2` syncs) + M5StickS3 `v1.0/v1.1` (`-20.87 dB`).
- [`data/nopresence_wifi_live.json`](data/nopresence_wifi_live.json) — `NoPresence v1.0.0` DSP architecture, bring-up ablations (`11→10`-bit fix, `8.7×` phasor speedup), 6 host tests, 2 live `M5StickS3` `60 s` epochs, and **Watcher `seq=36` empty-room control (`23/23` `80M`, `12/12` links, `rms=0.6524`)**; zero MAC/BSSID/SSID/payload.
- [`data/watcher_sdcard_vault.json`](data/watcher_sdcard_vault.json) — 3-app `/sdcard/piranesi/apps/` inventory, Delta #27 live canary rejection proof, non-reboot `sd_load_app` uptimes, paced `v9/v10/v11` `/watcher/ota/sdr.bin` stages, lossless SD records (`seq=34..41`), sanitized `manifest.ndjson`, and `free_internal` restore constraint.
- [`data/watcher_noaperture_80m.json`](data/watcher_noaperture_80m.json) — `NoRadar v1.2.1` host tests, historical `seq=33` null, and **live `seq=35` `dual_lock=1` 48-tap `dirty_db` / `clean_db` (`6.05×` FWHM, 4 reflectors, honest `xcoh=-7.46 dB`)**.
- [`data/watcher_noble_wideband.json`](data/watcher_noble_wideband.json) — `NoBLE v1.0.0` host tests and live `seq=31` + `seq=32` + **`seq=34` (SD-loaded, `1,394 B`, `len=32` crystal cluster)**; `53` CRC-24 1M, `144/144` `80 MS/s` spans, zero MAC/AA/payload.
- [`data/watcher_810mhz_spectrum.json`](data/watcher_810mhz_spectrum.json) — 406-point (`1842–2651 MHz`) measured Welch PSD & `24.0 MHz` harmonic comb.
- [`data/watcher_rooftop_census_chronos.json`](data/watcher_rooftop_census_chronos.json) — `seq=15..18` RF linearity ablation, `seq=24` vs `seq=27` 5-MHz ablation, and 11-point `NoChronos` metrology.
- [`data/watcher_noradar_bistatic.json`](data/watcher_noradar_bistatic.json) — Delta #27 host MTI verification, live `seq=19` & `seq=30` `40 MS/s` 48-tap PDPs, MIMO, and `16×16` Range-Doppler crops.
- [`data/watcher_no802154_wideband.json`](data/watcher_no802154_wideband.json) — `No802154 v1.0.0` host tests, `seq=26` pre-fix seam-overflow forensics, and live `720`-dwell `Ch 11..26` survey.
- [`data/nootdoa_live.json`](data/nootdoa_live.json) — `NoOTDOA v1.0.0` DSP footprint (`14,631 B / 0 B .bss`), `8/8` host tests, `ta_interp` pre-fix vs final ablation (`seq=46` vs `seq=47`, Home), full dual-site telemetry, triangle closures (`2.9–12.4 ns` Workshop, `26.2 ns` Home), live-vs-synthetic matrix, and physical disclosures.
- [`data/watcher_campaign_log.json`](data/watcher_campaign_log.json) — all `48` dual-OTA auto-returns (`47` clean sweeps + `1` historical CB catch), 4 `v15.0.0` binary SHA-256s, and 17-stack ELF object breakdown (`211,800 B` DSP, `131 B` `.bss`).
- Prebuilt binaries and `SHA256SUMS.txt` are attached to the [`v15.0.0` GitHub Release](https://github.com/P1R4N351/Piranesi-SDR-Suite/releases/tag/v15.0.0).

## License

AGPL-3.0-or-later. Strictly receive-only (`no_tx.cmake` enforced).
