# SoftSIM-Gated 4G LTE & 5G NR TX Benchmarks on Bare ESP32-S3 (`v16.0.0`)

**Summary:** Across a multi-epoch licensed-SoftSIM uplink campaign on an unmodified **Seeed SenseCAP Watcher** (`ESP32-S3`, 32 MB flash, 8 MB Octal PSRAM, fail-closed 2.0 MiB `ota_2` trial slot, external RF hardware: none), we executed live commercial **4G LTE Band 2** (`1937.5 MHz` DL / `1857.5 MHz` UL, 15 MHz, `PCI 156`, `PLMN 302-720`) PRACH/RAR/Msg3 handshakes, **5G NR Band n25** (`1975.450 MHz` DL / `1890.320 MHz` UL, `PCI 156`) SIB1 LDPC decodes and power-ramped PRACH transmissions from Octal PSRAM, and microsecond-level on-chip RAR-to-Msg3 timing profiling. All default builds in every repository remain **100% receive-only** (`no_tx.cmake` enforced); active TX variants are strictly opt-in (`-DSDR_ENABLE_TX=ON`) and fail closed (`-EACCES`) until a valid 130-hex Onomondo/NoModem SoftSIM TLV is injected into volatile RAM at runtime.

![Live SoftSIM-gated 4G LTE and 5G NR TX benchmarks on bare ESP32-S3](figures/fig16_nomodem_tx_ranging_5gnr_live.png)

## 1. Key Measured Findings (Indoor Commercial Bench, Zero External SDR)

| Epoch | Standard / Band | Result | Measured Hardware Figures |
|---|---|---|---|
| `seq=72` | 4G LTE B2 (`1937.5 MHz`, `PCI 156`) | **21/21 `stage=msg3`** | `rar_ta=23–24` (`1,795.6–1,873.7 m`), `pre_xtal_ppb=0 -> post_xtal_ppb=-3646 ppb` (`49 -> 53 °C`). Msg4 timed out (`reason=9`, `got_ip=false`). |
| `seq=73` | 5G NR n25 (`1975.450 MHz`, `PCI 156`) | **3/3 SIB1 LDPC OK** | `101 B` CRC `62c6008e`, `PLMN 302-720`, CFO `+6731 -> -603 Hz` (`ppb=-3651`). Stopped at `entered=-22` before PSRAM PRACH fallback. |
| `seq=74` | 5G NR n25 (`1890.320 MHz` UL) | **3/3 live PRACH TX** | Octal PSRAM PRACH fallback generated & CRC-verified (`prach_idx=18, root=125, zone=12, preambles=16, ra_win=10`). Fired `gain=12, 15, 17` (`step=1, err=0`); no NR RAR within `ra_win=10` (`rc=-116`, `47 -> 49 °C`). |
| `seq=75` | 4G LTE B2 (`1937.5 MHz`, `PCI 156`) | **25+ RARs, timing root-caused** | `SIB2 root=245, zone=12, PRACH cfg=4, rb=28`. Every RAR granted `mcs=2, rb=*+2, hop=0, ta=23–24`. Only `k=2, 3` fired; `cal=9999` caused `lr=-1` on `tx_sf+4` control checks. B7 `2650.0 MHz`: `0/9` found. |
| `seq=76` | 4G LTE B2 (`1937.5 MHz`, `PCI 156`) | **Internal SRAM + `cal` fixed; 4/5 `ph=1, ul=1`** | Moving `lte20_init()` ahead of `lte_ue_start()` kept `49,704 B` of PIE SIMD buffers in internal SRAM (`97,756 -> 48,052 B`; `39,516 B` DRAM + `8.37 MB` PSRAM free). Pre-RACH `cell.cal_known[0]` fixed `cal=9999 -> -4..+9` (`lr=0` on 5/5 `tx_sf+4` checks, `snr=8.7–13.9 dB`). |

## 2. Exact On-Chip Post-RAR Timing Breakdown (`seq=76`)

| Attempt | `k` | `tx_sf` | `rar_us` | `enc_us` | `rem_us` | Slack to `k=2` | `cal` | `ta` / Range | `lr` | `ph` | `dl` | `ul` | SNR (dB) |
|---:|---:|---:|---:|---:|---:|---:|---:|---|---:|---:|---:|---:|---:|
| 1 | 2 | 140 | `14,559` | `3,217` | `6,417` | `3,200` | `3` | `23` / `1,795.6 m` | 0 | **1** | 0 | **1** | `12.5` |
| 3 | 2 | 140 | `14,981` | `3,114` | `5,995` | `2,881` | `-4` | `24` / `1,873.7 m` | 0 | **1** | 0 | **1** | `8.7` |
| 5 | 2 | 140 | `14,933` | `3,117` | `6,043` | `2,926` | `-4` | `24` / `1,873.7 m` | 0 | **1** | 0 | **1** | `10.2` |
| 7 | 2 | 140 | `14,440` | `3,066` | `6,536` | `3,470` | `1` | `24` / `1,873.7 m` | 0 | **1** | 0 | **1** | `12.2` |
| 8 | 2 | 150 | `14,303` | `3,109` | `6,673` | `3,564` | `-4` | `23` / `1,795.6 m` | 0 | 0 | 0 | 0 | `13.9` |

- **Hard Real-Time Finding:** Even with all `l20` PIE SIMD buffers in internal SRAM, `lte20_rx_block(RAR)` alone took **`14.30–14.98 ms`** (mean `14.64 ms`), exceeding both `k=0` (`rar_sf+6`, `5.0 ms` budget) and `k=1` (`rar_sf+14`, `13.0 ms` budget) before `enc_us` (`3.07–3.22 ms`) starts. Note `rar_us + rem_us = 20.976 ms` (`k=2` deadline), leaving `2.88–3.56 ms` of headroom after `enc_us`.
- **3GPP TS 36.321 §5.4.2.1 Precedence:** On `4/5` `k=2` bursts, the commercial eNB returned `ph=1` alongside `ul=1` (adaptive DCI 0 retransmission grant for `temp_crnti`). Treating `ph=1` alone as terminal breaks early and skips the granted retransmission; `rach20_msg3_rounds()` now checks `c4.phich == 1 && !c4.ul_found`.

## 3. Honest Null Results & Limits

- **No commercial LTE IP bearer (`got_ip=false`, `bearers=0`)** indoors on `seq=72/75/76`: hitting `k=0` or `k=1` requires cutting `lte20_rx_block(RAR)` below `9.8 ms` (`k=1`) or `1.8 ms` (`k=0`) via a RAR-only 2-PRB fast path.
- **No commercial 5G NR RAR (`rc=-116`)** within `ra_win=10` at `gain=12/15/17` indoors on `seq=74`.
- **No Band 7 (`2650.0 MHz`) detection (`0/9`)** indoors on `seq=75`, consistent with indoor attenuation relative to Band 2.

## 4. Upstream Contributions (`jonathanmuller/NoModem`)

- [#80](https://github.com/jonathanmuller/NoModem/pull/80) — Rebased `feat/cell-scan-shared-nr-sib1` cleanly onto `main` (`da95168`, `MERGEABLE`), verified `1975.450 MHz` Band n25 (`PCI 156`, `101 B` CRC `62c6008e`, `PLMN 302/720`).
- [#98](https://github.com/jonathanmuller/NoModem/pull/98) — `prach: fall back to PSRAM when the "prach" flash partition is absent`.
- [#99](https://github.com/jonathanmuller/NoModem/pull/99) — `lte_ue: add CONFIG_LTE_NAS_APN and keep EIT=1 when APN is non-empty`.
- [#100](https://github.com/jonathanmuller/NoModem/pull/100) — `lte_ue_20: calibrate control capture offset before RACH`.

## 5. Dual-Variant (`RX-Only` Default + Opt-In `RX/TX`) Repository Rollout

All listed repositories preserve **`no_tx.cmake`-enforced receive-only defaults** (`-DSDR_ENABLE_TX=OFF`) and add an opt-in **SoftSIM-gated `RX/TX` variant** (`-DSDR_ENABLE_TX=ON`, `0 B` static `.data/.bss`, fail-closed `-EACCES` until a valid 130-hex SoftSIM TLV is loaded into volatile RAM via `sim2softsim.uart_load`):

| Repository | Release | Opt-In `RX/TX` Capability |
|---|---|---|
| `P1R4N351/Piranesi-SDR-Suite` | `v16.0.0` | `NoRange v1.0.0` (`TA` + `MAC CE` + NVS XO drift + NR ramp gains) |
| `P1R4N351/NoClock` | `v1.1.0` | `noclock_twoway`: two-way `TA` propagation delay removal + XO persistence |
| `P1R4N351/NoOTDOA` | `v1.1.0` | `nootdoa_ta_fusion`: serving-cell `TA` range anchor + RSTD fusion |
| `P1R4N351/NoSounder` | `v1.1.0` | `nosounder_bidir`: absolute `tau0` delay anchor + FDD UL/DL Doppler ratio |
| `P1R4N351/NoScatter` | `v1.1.0` | `noscatter_ta_baseline`: metric bistatic sum range `L + c*dtau` |
| `P1R4N351/NoTomo` | `v1.1.0` | `notomo_ta_anchor`: live `TA` baseline + `MAC CE` for 2D ellipsoid grid |
| `P1R4N351/NoKelvin` | `v1.1.0` | `nokelvin_tx_step`: PA TX burst `Delta_T -> Delta_ppb` identification (`-911.5 ppb/°C`) |
| `P1R4N351/NoDSS` | `v1.1.0` | `nodss_ul_probe`: 3-step NR PRACH ramp (`12->15->17`) + PSRAM fallback planner |
| `P1R4N351/NoRadar` | `v1.3.0` | `noradar_ta_anchor`: metric bistatic tap anchor for Range-Doppler / `NoAperture` |
| `P1R4N351/sim2softsim` | `v1.1.0` | `sim2softsim/uart_load.py`: stdin/env-only 130-hex TLV feeder + `redact_line()` |

## 6. Standards & References

- 3GPP TS 36.211 (E-UTRA Physical channels and modulation)
- 3GPP TS 36.213 §4.2.3 (Timing Advance, `78.070946 m` one-way / `520.833 ns` RTT per `N_TA` unit)
- 3GPP TS 36.321 §5.1, §5.4.2.1, §6.1.2 (RACH, PDCCH-over-PHICH precedence, Timing Advance Command MAC CE)
- 3GPP TS 24.301 §6.5.1.2 / §6.6.1.3 (EPS Attach `EIT` flag & ESM Information Response APN)
- 3GPP TS 38.211 / TS 38.213 (5G NR SSB, SIB1, PRACH)
- Raw redacted telemetry: [`data/nomodem_tx_lte_live.json`](../data/nomodem_tx_lte_live.json), [`data/nomodem_tx_nr_live.json`](../data/nomodem_tx_nr_live.json).
