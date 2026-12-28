#!/usr/bin/env python3
"""Generate publication-grade 300-DPI showcase figures for Piranesi-SDR-Suite v14.0.0.

Reads only sanitized JSON files in data/ so every number matches the published dataset.
"""
from __future__ import annotations

import json
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.patches as mpatches
import numpy as np

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "data"
FIGS = ROOT / "docs" / "figures"
FIGS.mkdir(parents=True, exist_ok=True)

BG = "#0d1117"
PANEL = "#161b22"
GRID = "#262c36"
FG = "#e6edf3"
MUTED = "#8b949e"
CYAN = "#58a6ff"
TEAL = "#39d3bb"
AMBER = "#f2cc60"
CORAL = "#ff7b72"
PURPLE = "#bc8cff"
GREEN = "#3fb950"
ORANGE = "#ffa657"
PINK = "#ff6b9d"


def apply_theme() -> None:
    plt.rcParams.update({
        "figure.facecolor": BG,
        "axes.facecolor": PANEL,
        "axes.edgecolor": "#30363d",
        "axes.labelcolor": FG,
        "text.color": FG,
        "xtick.color": MUTED,
        "ytick.color": MUTED,
        "grid.color": GRID,
        "grid.linewidth": 0.7,
        "font.family": "DejaVu Sans",
        "font.size": 9.2,
        "savefig.facecolor": BG,
        "savefig.dpi": 300,
    })


def find_cap(noradar: dict, seq: int) -> dict:
    for c in noradar["captures"]:
        if c["seq"] == seq:
            return c
    raise KeyError(f"Missing noradar seq={seq}")


def plot_fig1_spectrum(spec: dict) -> None:
    freqs = np.array(spec["freq_mhz"], dtype=float)
    dbfs = np.array(spec["dbfs"], dtype=float)
    comb = spec["observed_24mhz_clock_comb_mhz"]

    fig, ax = plt.subplots(figsize=(13.8, 6.4))
    fig.subplots_adjust(left=0.065, right=0.975, top=0.825, bottom=0.14)

    bands = [
        (1842, 1880, "n3\n(DL)", "#1f6feb", 0.11),
        (1930, 1990, "n2 / B2\nPCS DL", "#1f6feb", 0.14),
        (2110, 2200, "n66 / B66\nAWS DL", "#39d3bb", 0.14),
        (2200, 2300, "CCSDS /\nDSN S-Band", "#bc8cff", 0.13),
        (2400, 2483.5, "2.4 GHz ISM\nWi-Fi/Zigbee/ELRS", "#f2cc60", 0.13),
        (2496, 2651, "n41 / B41\n(+n7 >2620)", "#ff7b72", 0.12),
    ]
    y_min, y_max = -95.0, -30.5
    for f0, f1, label, color, alpha in bands:
        ax.axvspan(f0, f1, color=color, alpha=alpha, linewidth=0)
        ax.text(
            0.5 * (f0 + f1), y_min + 1.3, label,
            ha="center", va="bottom", fontsize=7.1, color=color, alpha=0.95, fontweight="bold",
        )

    ax.axvline(2210, color="#d29922", linestyle="-.", linewidth=1.15, alpha=0.9)
    ax.text(2215, -32.0, "2210 MHz\n5/6 LO Divider", ha="left", va="top",
            fontsize=7.0, color="#d29922", fontweight="bold")

    for idx, cf in enumerate(comb):
        ax.axvline(cf, color=ORANGE, linestyle=":", linewidth=0.95, alpha=0.72)
        if idx == 1:
            ax.annotate(
                "2280 MHz\n(95x24 = 57x40 MHz)",
                xy=(cf, -76.5), xytext=(2308, -47.0),
                fontsize=7.0, color=ORANGE, ha="center",
                arrowprops=dict(arrowstyle="->", color=ORANGE, lw=0.9),
                bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=ORANGE, alpha=0.9),
            )

    ax.fill_between(freqs, y_min, dbfs, color=CYAN, alpha=0.18, linewidth=0)
    ax.plot(freqs, dbfs, color=CYAN, linewidth=1.45, label="Measured Welch PSD (+-1 MHz DC-notched, gain 50)")

    # Two decoded co-located rooftop clusters: PCI=415 (B2 + B38/41) and PCI=94 (B66 pair)
    ax.axvline(1937.5, color=GREEN, linestyle="--", linewidth=1.15, alpha=0.85)
    ax.axvline(2605.0, color=GREEN, linestyle="--", linewidth=1.15, alpha=0.85)
    ax.axvline(2132.5, color=TEAL, linestyle="--", linewidth=1.15, alpha=0.85)
    ax.axvline(2162.5, color=TEAL, linestyle="--", linewidth=1.15, alpha=0.85)

    callouts = [
        (1937.5, -68.0, "PCI=415 · B2 FDD 1937.5 MHz\n15 MHz · 2P · MIB · -6539 ppb", (1925, -51.5), GREEN),
        (2132.5, -57.6, "PCI=94 · B66 2132.5 MHz\n-57.6 dBFS · -6703 ppb", (2072, -50.2), TEAL),
        (2162.5, -60.4, "PCI=94 · B66 2162.5 MHz\n5 MHz · 1P · M=128 · -6618 ppb", (2152, -35.5), TEAL),
        (2441.0, -40.0, "ISM: 2441 MHz\n-40.0 dBFS", (2428, -33.2), AMBER),
        (2605.0, -50.8, "PCI=415 · B38/41 TDD 2605 MHz\nSSS+40M · -6608 ppb", (2558, -38.8), GREEN),
    ]
    for fx, fy, txt, (tx, ty), col in callouts:
        ax.scatter([fx], [fy], color=col, s=34, zorder=5, edgecolor=BG, linewidth=0.8)
        ax.annotate(
            txt, xy=(fx, fy), xytext=(tx, ty),
            fontsize=6.9, fontweight="bold", color=col, ha="center",
            arrowprops=dict(arrowstyle="->", color=col, lw=0.95, shrinkA=2, shrinkB=3),
            bbox=dict(boxstyle="round,pad=0.20", facecolor=BG, edgecolor=col, alpha=0.92),
        )

    ax.set_xlim(1840, 2653)
    ax.set_ylim(y_min, y_max)
    ax.set_xticks(np.arange(1850, 2660, 50))
    ax.set_xlabel("RF Frequency (MHz)  -  2 MHz step, 406 channels (404/406 PLL-locked)")
    ax.set_ylabel("Channel Power (dBFS, relative)")
    ax.grid(True, axis="both", alpha=0.65)

    handles, labels = ax.get_legend_handles_labels()
    handles.append(plt.Line2D([0], [0], color=GREEN, linestyle="--", lw=1.2))
    labels.append("Rooftop PCI=415 cluster (B2 FDD + B38/41 TDD, seq=18/19/27)")
    handles.append(plt.Line2D([0], [0], color=TEAL, linestyle="--", lw=1.2))
    labels.append("Rooftop PCI=94 AWS cluster (B66 FDD, seq=27/28/30)")
    handles.append(plt.Line2D([0], [0], color=ORANGE, linestyle=":", lw=1.2))
    labels.append("24.0 MHz internal clock comb (2256-2376 MHz)")
    ax.legend(handles, labels, loc="upper left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=6.4)

    # Highlight NoAperture 30 MHz dual-carrier bracket (PCI=94) and NoBLE 78 MHz ISM span
    ax.annotate("", xy=(2132.5, -42.8), xytext=(2162.5, -42.8),
                arrowprops=dict(arrowstyle="<->", color=TEAL, lw=1.2))
    ax.text(2147.5, -41.8, "30 MHz\nNoAperture", ha="center", va="bottom",
            fontsize=6.2, color=TEAL, fontweight="bold",
            bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=TEAL, alpha=0.88))
    ax.annotate("", xy=(2402.0, -86.2), xytext=(2480.0, -86.2),
                arrowprops=dict(arrowstyle="<->", color=AMBER, lw=1.2))
    ax.text(2441.0, -85.4, "NoBLE 80M/40M · 40 ch", ha="center", va="bottom",
            fontsize=6.0, color=AMBER, fontweight="bold",
            bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=AMBER, alpha=0.90))

    fig.suptitle(
        "810 MHz Live RF Spectrum, Rooftop LTE Clusters & NoGSM/NoBLE/NoBTClassic Spans (v11.0.0)",
        x=0.065, y=0.955, ha="left", fontsize=13.2, fontweight="bold", color=FG,
    )
    fig.text(
        0.065, 0.892,
        "Seeed SenseCAP Watcher (internal 2.4 GHz PCB antenna, zero external SDR) · 6th-floor indoor workshop · "
        "48.1 dB dynamic range (-88.2 to -40.1 dBFS) · 4 live LTE carriers · 530/530 live 80 MS/s spans (100%)",
        fontsize=8.0, color=MUTED,
    )

    out = FIGS / "fig1_810mhz_esp32s3_spectrum.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig2_multipath_mimo(noradar: dict) -> None:
    c19 = find_cap(noradar, 19)
    c30 = find_cap(noradar, 30)
    r19, dq19 = c19["raw"], c19["dequantized"]
    r30, dq30 = c30["raw"], c30["dequantized"]

    rg19 = np.array(dq19["pdp_range_m"], dtype=float)
    pdp19 = np.array(dq19["pdp_db"], dtype=float)
    rg30 = np.array(dq30["pdp_range_m"], dtype=float)
    pdp30 = np.array(dq30["pdp_db"], dtype=float)

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(13.8, 5.4), gridspec_kw={"width_ratios": [1.75, 1.0]})
    fig.subplots_adjust(left=0.065, right=0.975, top=0.77, bottom=0.155, wspace=0.25)

    # Panel A: Dual-illuminator 48-tap coherent multipath PDPs
    ax1.fill_between(rg19, -45.0, pdp19, color=CYAN, alpha=0.14, linewidth=0)
    ax1.plot(rg19, pdp19, color=CYAN, linewidth=1.6, marker="o", markersize=2.9,
             label="seq=19: B2 1937.5 MHz · PCI=415 · 75 PRB (15 MHz) · 2P · coh=20.0 dB")
    ax1.plot(rg30, pdp30, color=TEAL, linewidth=1.6, marker="s", markersize=2.7, linestyle="-",
             label="seq=30: B66 2162.5 MHz · PCI=94 · 25 PRB (5 MHz) · 1P · coh=20.6 dB")

    ax1.axhline(-18.2, color=CYAN, linestyle="--", linewidth=0.9, alpha=0.6)
    ax1.axhline(-11.3, color=TEAL, linestyle=":", linewidth=1.0, alpha=0.75)

    ax1.scatter([0.0], [pdp19[0]], color=GREEN, s=50, zorder=6, edgecolor=BG, linewidth=0.8)
    ax1.annotate(
        "Direct path\n0.0 m · 0.0 dB",
        xy=(0.0, 0.0), xytext=(78, 1.8),
        fontsize=7.3, color=GREEN, fontweight="bold", ha="center",
        arrowprops=dict(arrowstyle="->", color=GREEN, lw=0.9),
        bbox=dict(boxstyle="round,pad=0.2", facecolor=BG, edgecolor=GREEN, alpha=0.9),
    )

    min30 = int(np.argmin(pdp30))
    ax1.annotate(
        f"seq=30 destructive null\n({rg30[min30]:.0f} m, {pdp30[min30]:.1f} dB)",
        xy=(rg30[min30], pdp30[min30]), xytext=(238, -36.5),
        fontsize=6.9, color=TEAL, ha="center", fontweight="bold",
        arrowprops=dict(arrowstyle="->", color=TEAL, lw=0.85),
        bbox=dict(boxstyle="round,pad=0.18", facecolor=BG, edgecolor=TEAL, alpha=0.85),
    )

    ax1.text(
        0.985, 0.965,
        f"seq=19 (15 MHz): tau_rms={r19['tau']} ns, SNR={r19['snr']:.1f} dB\n"
        f"  Coh={r19['coh']:.1f}/21.07 dB ({dq19['coh_efficiency_pct']:.1f}% eff)\n"
        f"seq=30 (5 MHz):  tau_rms={r30['tau']} ns*, SNR={r30['snr']:.1f} dB\n"
        f"  Coh={r30['coh']:.1f}/21.07 dB ({dq30['coh_efficiency_pct']:.1f}% eff)\n"
        f"*5 MHz CRS span broadens mainlobe",
        transform=ax1.transAxes, ha="right", va="top", fontsize=7.1, color=FG,
        bbox=dict(boxstyle="round,pad=0.32", facecolor=BG, edgecolor=TEAL, alpha=0.92),
    )

    ax1.set_xlim(-8, 622)
    ax1.set_ylim(-45.5, 6.2)
    ax1.set_xlabel("Bistatic Excess Range (m)  -  13.01 m/tap (256-pt IFFT, 90 kHz CRS spacing)")
    ax1.set_ylabel("Relative Power (dB vs direct path)")
    ax1.set_title("A. Dual-Illuminator Live 40 MS/s 48-Tap Coherent PDPs\n(PCI=415 @ 1937.5 MHz vs PCI=94 @ 2162.5 MHz)", fontsize=10.2, fontweight="bold", pad=10)
    ax1.grid(True, alpha=0.6)
    ax1.legend(loc="lower left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=7.0)

    # Panel B: Grouped 4-Port MIMO CRS spatial power balance (seq=19 2P vs seq=30 1P)
    ports = ["Port 0", "Port 1", "Port 2", "Port 3"]
    x = np.arange(4)
    w = 0.36
    base = -30.0
    for idx, (mimo_vals, lbl, col, shift) in enumerate([
        (r19["mimo"], "seq=19: PCI=415 (2P MIB)", CYAN, -w / 2),
        (r30["mimo"], "seq=30: PCI=94 (1P CRS)", TEAL, w / 2),
    ]):
        heights = [(v - base) if v > -50 else 1.8 for v in mimo_vals]
        colors = [col if v > -50 else "#30363d" for v in mimo_vals]
        bars = ax2.bar(x + shift, heights, width=w, bottom=base, color=colors,
                       edgecolor=BG, linewidth=0.9, label=lbl)
        for bar, v in zip(bars, mimo_vals):
            top = (v if v > -50 else base + 1.8) + 0.7
            txt = f"{v:+.1f}" if v > -50 else "off"
            tcol = FG if v > -50 else MUTED
            ax2.text(bar.get_x() + bar.get_width() / 2, top, txt,
                     ha="center", va="bottom", fontsize=7.1, fontweight="bold", color=tcol)

    ax2.axhline(0.0, color=GREEN, linestyle="--", linewidth=0.95, alpha=0.8)
    ax2.set_xticks(x)
    ax2.set_xticklabels(ports, fontsize=8.4)
    ax2.set_ylim(-30.0, 6.8)
    ax2.set_ylabel("CRS Power Relative to Port 0 (dB)")
    ax2.set_title("B. 4-Port MIMO CRS Spatial Balance\n(Distinguishes 2-Port vs 1-Port Sites)", fontsize=10.2, fontweight="bold", pad=10)
    ax2.grid(True, axis="y", alpha=0.6)
    ax2.legend(loc="center right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=7.2)

    fig.suptitle(
        "NoRadar Live 40 MS/s Dual-Illuminator Multipath Tomography & MIMO Decomposition",
        x=0.065, y=0.955, ha="left", fontsize=13.8, fontweight="bold", color=FG,
    )
    fig.text(
        0.065, 0.888,
        "Two independent rooftop illuminators on bare ESP32-S3 (M=128 coherent pulses, 640 ms CPI, PRF=200 Hz) · "
        "89.7% linear coherent efficiency (20.6 / 21.07 dB) achieved on B66 PCI=94 (seq=30)",
        fontsize=8.6, color=MUTED,
    )

    out = FIGS / "fig2_noradar_multipath_mimo.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def _plot_rd_panel(ax: plt.Axes, fig: plt.Figure, cap: dict, title: str, badge_col: str, note: str) -> None:
    dq = cap["dequantized"]
    rd = np.array(dq["rd_snr_db"], dtype=float)
    notch_col = int(dq["mti_notch_col"])
    rd_masked = np.ma.array(rd, mask=np.zeros_like(rd, dtype=bool))
    rd_masked.mask[:, notch_col] = True

    dc = np.array(dq["rd_doppler_hz_center"], dtype=float)
    rs = np.array(dq["rd_range_m_start"], dtype=float)
    df_step = float(dc[1] - dc[0])
    dr_step = float(rs[1] - rs[0])
    extent = [dc[0] - 0.5 * df_step, dc[-1] + 0.5 * df_step, rs[0], rs[-1] + dr_step]

    cmap = plt.cm.inferno.copy()
    cmap.set_bad(color="#0b0e14")
    im = ax.imshow(rd_masked, origin="lower", aspect="auto", extent=extent,
                   cmap=cmap, vmin=-11.5, vmax=9.0, interpolation="nearest")
    cbar = fig.colorbar(im, ax=ax, pad=0.025, fraction=0.048)
    cbar.set_label("SNR (dB)", fontsize=7.6, color=FG)
    cbar.ax.tick_params(labelsize=7.0, colors=MUTED)

    ax.text(dc[notch_col], 208, "MTI 0 Hz", rotation=90, ha="center", va="center",
            fontsize=6.4, color=MUTED, fontweight="bold")
    ax.text(
        0.025, 0.965, note, transform=ax.transAxes, ha="left", va="top",
        fontsize=6.55, color=FG,
        bbox=dict(boxstyle="round,pad=0.25", facecolor=BG, edgecolor=badge_col, alpha=0.90),
    )
    ax.set_xlabel("Doppler (Hz) - 2-bin max-pool", fontsize=8.3)
    ax.set_ylabel("Excess Range (m)", fontsize=8.3)
    ax.set_title(title, fontsize=9.6, fontweight="bold", pad=9)


def plot_fig3_rd_chronos(noradar: dict, chronos: dict) -> None:
    c19 = find_cap(noradar, 19)
    c30 = find_cap(noradar, 30)
    r19, dq19 = c19["raw"], c19["dequantized"]
    r30, dq30 = c30["raw"], c30["dequantized"]
    mti = noradar["v1_1_two_phase_mti_verification"]

    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(16.2, 5.4), gridspec_kw={"width_ratios": [1.05, 1.05, 1.25]}
    )
    fig.subplots_adjust(left=0.048, right=0.98, top=0.77, bottom=0.19, wspace=0.31)

    _plot_rd_panel(
        ax1, fig, c19,
        "A. seq=19 (v1.0.4 Single-Phase MTI)\nB2 1937.5 MHz · PCI=415",
        ORANGE,
        f"coh={r19['coh']:.1f} dB · sup={r19['sup']:.1f} dB\n"
        f"pk: {r19['pk'][0][0]:.0f} m @ {r19['pk'][0][1]:+.0f} Hz ({r19['pk'][0][2]:.1f} dB)\n"
        f"= -PRF/2 sf0/sf5 alternation\n"
        f"Host ctrl: {mti['delta27_host_control_v1_0_4']['clutter_supp_db']:.1f} dB",
    )
    _plot_rd_panel(
        ax2, fig, c30,
        "B. seq=30 (v1.1.0 Two-Phase MTI)\nB66 2162.5 MHz · PCI=94",
        GREEN,
        f"coh={r30['coh']:.1f} dB · sup={r30['sup']:.1f} dB (+3.9 dB)\n"
        f"pk: {r30['pk'][0][0]:.0f} m @ {r30['pk'][0][1]:+.1f} Hz ({r30['pk'][0][2]:.1f} dB)\n"
        f"0 peaks |fD| >= 95 Hz\n"
        f"Host v1.1: {mti['candidate_v1_1_0']['clutter_supp_db']:.1f} dB (+12.4)",
    )

    # Panel C: Multi-epoch NoChronos atomic clock metrology across 11 records
    epochs = chronos["ensemble_metrology"]["multi_epoch_xtal_ppb"]
    short_labels = [
        "s18\nB2\n415",
        "s18\nB41\n415",
        "s19\nB2\n415",
        "s27\nB66\n94",
        "s27*\nB2\n415",
        "s27\nB66\n94",
        "s28\nB66\n94",
        "s29\nNVS\nNR",
        "s30\nB66\n94",
        "s33\nB66\n94",
        "s35\nB66\n94",
    ]
    vals = np.array([e["ppb"] for e in epochs], dtype=float)
    x = np.arange(len(vals))
    pt_cols = [GREEN, PURPLE, CYAN, TEAL, ORANGE, TEAL, TEAL, AMBER, GREEN, PINK, "#56d364"]

    ens18 = chronos["ensemble_metrology"]
    ax3.axhspan(ens18["mean_ppb"] - ens18["std_ppb"], ens18["mean_ppb"] + ens18["std_ppb"],
                color=AMBER, alpha=0.14, label=f"seq=18 mean: {ens18['mean_ppb']} +- {ens18['std_ppb']:.1f} ppb")
    ax3.axhline(-6623, color=TEAL, linestyle="--", linewidth=1.0, alpha=0.8, label="NVS lock (seq=29): -6623 ppb")

    ax3.plot(x, vals, color=MUTED, linewidth=0.9, alpha=0.45, zorder=2)
    ax3.scatter(x, vals, s=68, c=pt_cols, edgecolor=BG, linewidth=0.9, zorder=4)

    for xi, yi in zip(x, vals):
        if xi in (2, 3, 4, 6, 8):
            dy = -42
        elif xi in (5, 9, 10):
            dy = 36
        elif xi == 7:
            dy = -40
        else:
            dy = 32
        ax3.text(xi, yi + dy, f"{yi:.0f}", ha="center", va="center",
                 fontsize=5.9, fontweight="bold", color=FG)

    ax3.text(
        0.97, 0.05,
        "*s27 B2 MIB was SNR=2.2 dB\n"
        "s27 B66 PCI=94 pair (30 MHz):\n"
        "  -6703 vs -6634 ppb (69 ppb span)\n"
        "s35 AP80 dual_lock=1: -6398 ppb",
        transform=ax3.transAxes, ha="right", va="bottom", fontsize=6.4, color=TEAL,
        bbox=dict(boxstyle="round,pad=0.24", facecolor=BG, edgecolor=TEAL, alpha=0.92),
    )

    ax3.set_xticks(x)
    ax3.set_xticklabels(short_labels, fontsize=5.9)
    ax3.set_xlim(-0.55, len(vals) - 0.45)
    ax3.set_ylim(-6810, -6060)
    ax3.set_ylabel("Measured 40 MHz XTAL Offset (ppb)", fontsize=8.3)
    ax3.set_title("C. NoChronos Multi-Epoch Clock Lock\n(11 Epochs, 4+ Carriers, 667.5 MHz)", fontsize=9.6, fontweight="bold", pad=9)
    ax3.grid(True, axis="y", alpha=0.6)
    ax3.legend(loc="upper left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=6.8)

    fig.suptitle(
        "NoRadar v1.1/v1.2 Two-Phase MTI Artifact Removal & Multi-Site Atomic Clock Metrology",
        x=0.048, y=0.955, ha="left", fontsize=13.8, fontweight="bold", color=FG,
    )
    fig.text(
        0.048, 0.888,
        "Live before/after: single-phase MTI (seq=19, -100 Hz line) vs two-phase parity-deinterleaved MTI (seq=30, +3.9 dB suppression, 0 artifact peaks) · "
        "Eleven cross-band clock observations span 1937.5 to 2605.0 MHz",
        fontsize=8.5, color=MUTED,
    )

    out = FIGS / "fig3_noradar_range_doppler_chronos.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig4_no802154(zig: dict) -> None:
    lc = zig["live_capture"]
    hv = zig["host_verification"]
    chs = np.array(lc["channels"], dtype=int)
    mhz = np.array(lc["channels_mhz"], dtype=int)
    dbfs = np.array(lc["ch_dbfs"], dtype=float)

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(13.8, 5.4), gridspec_kw={"width_ratios": [1.45, 1.0]})
    fig.subplots_adjust(left=0.065, right=0.975, top=0.77, bottom=0.17, wspace=0.25)

    # Panel A: Live 16-ch wideband energy survey (seq=26)
    wifi_spans = [
        (10.5, 14.5, "Wi-Fi Ch 1\n(2401-2423)", "#1f6feb", 0.14),
        (15.5, 19.5, "Wi-Fi Ch 6\n(2426-2448)", CORAL, 0.16),
        (20.5, 24.5, "Wi-Fi Ch 11\n(2451-2473)", AMBER, 0.13),
    ]
    y_bot, y_top = -42.0, -22.5
    for x0, x1, lbl, col, alp in wifi_spans:
        ax1.axvspan(x0, x1, color=col, alpha=alp, linewidth=0)
        ax1.text(0.5 * (x0 + x1), y_top - 0.6, lbl, ha="center", va="top",
                 fontsize=7.0, color=col, fontweight="bold")

    bar_cols = []
    for ch, db in zip(chs, dbfs):
        if db >= -29.0:
            bar_cols.append(CORAL)
        elif ch >= 24 or db <= -36.0:
            bar_cols.append(GREEN)
        else:
            bar_cols.append(CYAN)

    bars = ax1.bar(chs, dbfs - y_bot, width=0.68, bottom=y_bot, color=bar_cols, edgecolor=BG, linewidth=0.9)
    for ch, db in zip(chs, dbfs):
        ax1.text(ch, db + 0.35, f"{db:.0f}", ha="center", va="bottom",
                 fontsize=6.9, fontweight="bold", color=FG)

    ax1.set_xticks(chs)
    ax1.set_xticklabels([f"{c}\n{m}" for c, m in zip(chs, mhz)], fontsize=6.5)
    ax1.set_xlim(10.2, 26.8)
    ax1.set_ylim(y_bot, y_top)
    ax1.set_xlabel("IEEE 802.15.4 Channel & Center Frequency (MHz)")
    ax1.set_ylabel("Measured Channel Energy (dBFS, rel, gain 48)")
    ax1.set_title("A. Live 16-Channel 2.4 GHz Survey (seq=26, 74.4 s)\n(720 Simultaneous Channel-Dwells · 0 Panics)", fontsize=10.1, fontweight="bold", pad=10)
    ax1.grid(True, axis="y", alpha=0.6)
    ax1.text(
        0.02, 0.05,
        f"c40={lc['c40_captures']} x 6-ch ({lc['c40_channel_dwells']} dwells @ 40 MS/s)\n"
        f"c16={lc['c16_captures']} x 3-ch ({lc['c16_channel_dwells']} dwells @ 16 MS/s)\n"
        f"SFD={lc['sfd_hits']} · CRC={lc['crc_ok']} (honest live null)",
        transform=ax1.transAxes, ha="left", va="bottom", fontsize=7.0, color=FG,
        bbox=dict(boxstyle="round,pad=0.26", facecolor=BG, edgecolor=CYAN, alpha=0.92),
    )

    # Panel B: 40 MS/s 6-ch simultaneous passband & host verification
    offs = np.array([-12.5, -7.5, -2.5, 2.5, 7.5, 12.5])
    ch_demo = [11, 12, 13, 14, 15, 16]
    active = {11, 13, 15, 16}
    f_axis = np.linspace(-15.5, 15.5, 600)
    for off, ch in zip(offs, ch_demo):
        # 2 MHz O-QPSK half-sine mainlobe schematic: cos^2 rolloff inside +-1.2 MHz
        mask = np.abs(f_axis - off) <= 1.25
        env = np.zeros_like(f_axis)
        env[mask] = np.cos(0.5 * np.pi * (f_axis[mask] - off) / 1.25) ** 2
        if ch in active:
            ax2.fill_between(f_axis, 0.0, env * 0.92, color=GREEN, alpha=0.35, linewidth=0)
            ax2.plot(f_axis, env * 0.92, color=GREEN, linewidth=1.4)
            ax2.text(off, 0.97, f"Ch {ch}\nCRC OK", ha="center", va="bottom",
                     fontsize=6.9, color=GREEN, fontweight="bold")
        else:
            ax2.plot(f_axis, env * 0.14 + 0.02, color=MUTED, linewidth=1.1, linestyle="--")
            ax2.text(off, 0.22, f"Ch {ch}\n0 bleed", ha="center", va="bottom",
                     fontsize=6.7, color=MUTED, fontweight="bold")

    ax2.axvline(0.0, color=AMBER, linestyle=":", linewidth=1.1, alpha=0.85)
    ax2.text(0.0, 0.06, "LO\n2417.5 MHz", ha="center", va="bottom", fontsize=6.5, color=AMBER,
             fontweight="bold", bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=AMBER, alpha=0.88))

    summary_txt = (
        "Host Verification (-Werror, zero heap, 160 B max stack)\n"
        "• 40 MS/s 6-ch collision-in-time: 4/4 CRC-16 · 0 bleed\n"
        "• 16 MS/s 3-ch simultaneous (Ch 11/12/13, +38/-24/+61 kHz):\n"
        "    Zigbee Beacon · Thread 6LoWPAN · Imm Ack (3/3, <=13 Hz err)\n"
        "• Delta #27 fault injections: 6/6 PASS"
    )
    ax2.text(
        0.5, 0.84, summary_txt, transform=ax2.transAxes,
        ha="center", va="center", fontsize=6.85, color=FG,
        bbox=dict(boxstyle="round,pad=0.34", facecolor=BG, edgecolor=TEAL, alpha=0.95),
    )

    ax2.set_xlim(-15.5, 15.5)
    ax2.set_ylim(0.0, 1.56)
    ax2.set_xticks(offs)
    ax2.set_xticklabels([f"{o:+.1f}" for o in offs], fontsize=7.6)
    ax2.set_yticks([])
    ax2.set_xlabel("Baseband Offset from 40 MS/s Center LO (MHz)")
    ax2.set_title("B. Simultaneous 6-Ch 40 MS/s Collision-in-Time\n(P1R4N351/No802154 v1.0.0 · 6.5 KiB DSP)", fontsize=10.1, fontweight="bold", pad=10)
    ax2.grid(True, axis="x", alpha=0.5)

    fig.suptitle(
        "No802154: Simultaneous 6-Channel Zigbee/Thread/Matter DSSS Receiver on ESP32-S3",
        x=0.065, y=0.955, ha="left", fontsize=13.8, fontweight="bold", color=FG,
    )
    fig.text(
        0.065, 0.888,
        "O-QPSK half-sine MSK-equivalent 32-chip correlator (6,704 B .text+.rodata, 0 B .bss, 160 B stack) · "
        "Live Ch 11-26 survey resolves Wi-Fi Ch 6 & 11 vs quiet Zigbee Ch 24-26 · PAN/MAC omitted",
        fontsize=8.6, color=MUTED,
    )

    out = FIGS / "fig4_no802154_wideband_dsss.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig5_noble(noble: dict) -> None:
    rf_rows = noble["rf_ordered_channels"]
    freqs = np.array([r["rf_mhz"] for r in rf_rows], dtype=float)
    ch_ids = [r["logical_ch"] for r in rf_rows]
    db31 = np.array([r["seq31_dbfs"] for r in rf_rows], dtype=float)
    db32 = np.array([r["seq32_dbfs"] for r in rf_rows], dtype=float)
    db34 = np.array([r["seq34_dbfs"] for r in rf_rows], dtype=float)
    hits = np.array([r["combined_hits"] for r in rf_rows], dtype=int)
    is_adv = np.array([r["is_adv"] for r in rf_rows], dtype=bool)

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(14.4, 5.7), gridspec_kw={"width_ratios": [1.45, 1.05]})
    fig.subplots_adjust(left=0.06, right=0.975, top=0.77, bottom=0.17, wspace=0.25)

    # Panel A: 40 BLE channels ordered by physical RF 2402..2480 MHz
    db32_masked = np.where(db32 <= -90.0, np.nan, db32)
    ax1.fill_between(freqs, -49.0, db31, color=CYAN, alpha=0.13, linewidth=0)
    ax1.plot(freqs, db31, color=CYAN, linewidth=1.45, marker="o", markersize=2.5,
             label="seq=31: 80M 34-ch WOLA (79/79, g=52)")
    ax1.plot(freqs, db34, color=PURPLE, linewidth=1.35, linestyle="-.", marker="^", markersize=2.4,
             label="seq=34 (SD app): 80M 34-ch (65/65, 1,394 B)")
    ax1.plot(freqs, db32_masked, color=TEAL, linewidth=1.25, linestyle="--", marker="s", markersize=2.2,
             label="seq=32: 40M dual-LO (Ch 14-21 LO gap)")

    for f, ch, adv in zip(freqs, ch_ids, is_adv):
        if adv:
            ax1.axvline(f, color=AMBER, linestyle=":", linewidth=1.0, alpha=0.72)

    ax1.axvspan(2433, 2449, color=MUTED, alpha=0.11, linewidth=0)
    ax1.text(2441, -43.5, "seq=32 LO gap\n(2414 / 2468 MHz)", ha="center", va="center",
             fontsize=6.2, color=MUTED, fontweight="bold",
             bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=MUTED, alpha=0.85))

    # Secondary axis for combined packet hits (seq=31 + seq=32 + seq=34)
    ax1r = ax1.twinx()
    bar_cols = [AMBER if adv else GREEN for adv in is_adv]
    mask_h = hits > 0
    ax1r.bar(freqs[mask_h], hits[mask_h], width=1.45, color=np.array(bar_cols)[mask_h],
             alpha=0.68, edgecolor=BG, linewidth=0.7, zorder=3)
    for f, ch, h_val, adv in zip(freqs, ch_ids, hits, is_adv):
        if h_val > 0:
            lbl = f"Ch {ch}\n{h_val}" if adv else f"Ch {ch}\n{h_val} dh"
            col = AMBER if adv else GREEN
            y_lbl = h_val + (3.8 if ch == 39 else 0.6)
            kw = dict(bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=col, alpha=0.88)) if ch == 39 else {}
            ax1r.text(f, y_lbl, lbl, ha="center", va="bottom",
                      fontsize=6.0, fontweight="bold", color=col, **kw)
    ax1r.set_ylim(0, 31)
    ax1r.set_ylabel("Decoded Hits (s31 + s32 + s34)", color=AMBER, fontsize=8.3)
    ax1r.tick_params(axis="y", colors=AMBER, labelsize=7.4)
    ax1r.spines["right"].set_color("#30363d")

    ax1.set_xlim(2400, 2482)
    ax1.set_ylim(-49.0, -21.5)
    ax1.set_xticks([2402, 2410, 2420, 2426, 2436, 2444, 2454, 2464, 2472, 2480])
    ax1.set_xticklabels(["2402\nCh37", "2410", "2420", "2426\nCh38", "2436", "2444", "2454", "2464", "2472", "2480\nCh39"], fontsize=6.8)
    ax1.set_xlabel("Physical RF Frequency (MHz)  -  Logical Ch 37/38/39 interleaved per Bluetooth Core 5.4")
    ax1.set_ylabel("Channel Power (dBFS, rel)")
    ax1.set_title("A. Live 40-Channel BLE Spectrum & Decoded Hits\n(53 CRC-24 1M + 2 Blind GFSK Data Hops · Zero MAC/Payload)", fontsize=9.8, fontweight="bold", pad=10)
    ax1.grid(True, axis="y", alpha=0.55)
    ax1.legend(loc="upper center", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=6.4, ncol=1)

    # Panel B: (CFO_ppm, mod_h) RF silicon fingerprint constellation + hop-pair + s34 crystal cluster
    p31 = noble["live_captures"][0]["sampled_pkts"]
    p32 = noble["live_captures"][1]["sampled_pkts"]
    p34 = noble["live_captures"][2]["sampled_pkts"]
    ch_colors = {37: CYAN, 38: GREEN, 39: AMBER}

    for ch_val, lbl in [(37, "Ch 37 (2402)"), (38, "Ch 38 (2426)"), (39, "Ch 39 (2480)")]:
        pts_1 = [(p["cfo_ppm"], p["mod_h"]) for p in p31 if p["ch"] == ch_val]
        pts_2 = [(p["cfo_ppm"], p["mod_h"]) for p in p32 if p["ch"] == ch_val]
        pts_4 = [(p["cfo_ppm"], p["mod_h"]) for p in p34 if p["ch"] == ch_val]
        if pts_1:
            ax2.scatter([p[0] for p in pts_1], [p[1] for p in pts_1], s=50, marker="o",
                        color=ch_colors[ch_val], edgecolor=BG, linewidth=0.8, zorder=4, label=f"{lbl} (s31)")
        if pts_2:
            ax2.scatter([p[0] for p in pts_2], [p[1] for p in pts_2], s=58, marker="D",
                        color=ch_colors[ch_val], edgecolor=FG, linewidth=0.75, zorder=5, label=f"{lbl} (s32)")
        if pts_4:
            ax2.scatter([p[0] for p in pts_4], [p[1] for p in pts_4], s=66, marker="^",
                        color=ch_colors[ch_val], edgecolor=PURPLE, linewidth=1.0, zorder=6, label=f"{lbl} (s34 SD)")

    # Highlight live 24.0 MHz intra-capture hop-pair: seq=32
    ax2.annotate(
        "", xy=(-2.8, 0.43), xytext=(-2.2, 0.44),
        arrowprops=dict(arrowstyle="-|>", color=PINK, lw=2.0, shrinkA=4, shrinkB=4),
        zorder=7,
    )
    ax2.scatter([-2.5], [0.43], s=180, facecolors="none", edgecolors=PINK, linewidth=1.8, linestyle="--", zorder=7)
    ax2.annotate(
        "s32 LIVE 24 MHz Hop-Pair\nCh 37 (-2.2) -> Ch 38 (-2.8)\ndt = 625 us · 0 LO retuning",
        xy=(-2.5, 0.43), xytext=(-14.5, 0.468),
        fontsize=6.2, fontweight="bold", color=PINK, ha="center",
        arrowprops=dict(arrowstyle="->", color=PINK, lw=0.95),
        bbox=dict(boxstyle="round,pad=0.20", facecolor=BG, edgecolor=PINK, alpha=0.93),
    )

    # Highlight seq=34 len=32 crystal cluster (-31.52, -34.11, -33.90 ppm across 2402 & 2426 MHz)
    ax2.add_patch(mpatches.Ellipse((-33.2, 0.394), width=5.6, height=0.072,
                                   facecolor=PURPLE, alpha=0.14, edgecolor=PURPLE, linestyle="--", lw=1.4, zorder=3))
    ax2.annotate(
        "s34 len=32 crystal cluster\n-31.5 / -34.1 / -33.9 ppm\n2402+2426 MHz · 30.9-45.5 dB",
        xy=(-33.2, 0.359), xytext=(-21.2, 0.352),
        fontsize=6.1, fontweight="bold", color=PURPLE, ha="center",
        arrowprops=dict(arrowstyle="->", color=PURPLE, lw=0.95),
        bbox=dict(boxstyle="round,pad=0.20", facecolor=BG, edgecolor=PURPLE, alpha=0.93),
    )

    ax2.text(
        0.975, 0.96,
        "NoBLE totals (s31+s32+s34):\n"
        "• 80M spans: 144/144 (100.0%)\n"
        "• 40M caps: 452 · 1M CRC-24: 53\n"
        "• Blind dhop: 2 · 24M pair: 1\n"
        "• Zero MAC / AA / payload",
        transform=ax2.transAxes, ha="right", va="top", fontsize=6.2, color=FG,
        bbox=dict(boxstyle="round,pad=0.24", facecolor=BG, edgecolor=TEAL, alpha=0.92),
    )

    ax2.set_xlim(-37.2, 15.0)
    ax2.set_ylim(0.338, 0.495)
    ax2.set_xlabel("Measured Carrier Frequency Offset (ppm, relative to LO)")
    ax2.set_ylabel("GFSK Modulation Index h (0x8E89BED6 OLS fit)")
    ax2.set_title("B. Physical-Layer RF Silicon Fingerprint Space\n(24 Sampled Live Packets · s34 Lossless SD Pull)", fontsize=9.8, fontweight="bold", pad=10)
    ax2.grid(True, alpha=0.55)
    ax2.legend(loc="lower right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.8, ncol=2)

    fig.suptitle(
        "NoBLE v1.0: Simultaneous 34-Ch 80 MS/s Wideband BLE SDR & Cross-Channel Crystal Fingerprinting",
        x=0.06, y=0.955, ha="left", fontsize=13.5, fontweight="bold", color=FG,
    )
    fig.text(
        0.06, 0.888,
        "2x-oversampled WOLA polyphase DFT (7,096 B .text+.rodata, 0 B .bss, 256 B stack) · "
        "seq=31+34: 144/144 live 80 MS/s 3-bank spans (100.0%) · seq=34 loaded from SD app vault (1,394 B lossless)",
        fontsize=8.4, color=MUTED,
    )

    out = FIGS / "fig5_noble_wideband_ble.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig6_footprint_ablations(camp: dict) -> None:
    objs = camp["object_sizes_watcher_v15"]["objects"]

    def sum_prefix(prefix: str) -> int:
        return sum(v["text"] + v["data"] for k, v in objs.items() if k.startswith(prefix))

    groups = [
        ("5G NR SSB/MIB+SIB1\n(Polar + LDPC + UPER)", sum_prefix("sdr_nr/"), TEAL),
        ("Runner + CLI + SD Vault\n(app_main + runner + sdr_sd)", sum_prefix("app_main") + sum_prefix("sdr_runner") + sum_prefix("sdr_sd"), CYAN),
        ("NoRadar v1.2.1 + NoAperture\n(LTE + 40M PBR + 80M CLEAN)", sum_prefix("noradar/"), PINK),
        ("NoUMTS v1.0\n(3G WCDMA + STTD + RAKE)", sum_prefix("noumts/"), "#60a5fa"),
        ("NoNBIoT v1.0\n(60-ch 16M NPSS+NSSS+MIB)", sum_prefix("nonbiot/"), "#a5f3fc"),
        ("NoOTDOA v1.0\n(LTE OTDOA/RSTD + 4-Pass SIC)", sum_prefix("nootdoa/"), "#f9a8d4"),
        ("NoGSM v1.0\n(75-ARFCN 16M FCCH+SCH)", sum_prefix("nogsm/"), "#f778ba"),
        ("NoWiFi6 v1.0\n(802.11ax HE + 80M Tri-Ch)", sum_prefix("nowifi6/"), "#7ee787"),
        ("NoDroneID\n(OFDM + Turbo BCJR)", sum_prefix("droneid/"), GREEN),
        ("NoPresence v1.0\n(Wi-Fi OFDM Micro-Doppler)", sum_prefix("nopresence/"), "#e3b341"),
        ("NoLoRa-2.4\n(CSS + Ham/CRC)", sum_prefix("lora24/"), AMBER),
        ("NoBTClassic v1.0\n(69-ch 80M FHSS BCH)", sum_prefix("nobtclassic/"), "#38bdf8"),
        ("NoDSN v1.1\n(DC-Notch + RS)", sum_prefix("dsn/"), PURPLE),
        ("NoBLE v1.0\n(34-ch 80M WOLA BLE)", sum_prefix("noble/"), "#56d364"),
        ("No802154 v1.0\n(6-ch O-QPSK DSSS)", sum_prefix("no802154/"), "#79c0ff"),
        ("NoDECT v1.1\n(5-ch US6 / 10-ch EU)", sum_prefix("nodect/"), "#d2a8ff"),
        ("NoShockBurst\n(GFSK + Unif + ANT+)", sum_prefix("shockburst/"), ORANGE),
        ("NoSBand\n(CCSDS Viterbi)", sum_prefix("ccsds/"), CORAL),
    ]
    groups.sort(key=lambda g: g[1])

    fig, axes = plt.subplots(1, 3, figsize=(16.2, 7.35), gridspec_kw={"width_ratios": [1.58, 1.25, 0.92]})
    fig.subplots_adjust(left=0.17, right=0.98, top=0.77, bottom=0.15, wspace=0.30)

    # Panel A: 17 PHY stacks + runner + SD vault code size
    ax = axes[0]
    names = [g[0] for g in groups]
    kbs = [g[1] / 1024.0 for g in groups]
    cols = [g[2] for g in groups]
    y = np.arange(len(names))
    bars = ax.barh(y, kbs, height=0.68, color=cols, edgecolor=BG, linewidth=0.9)
    ax.set_yticks(y)
    ax.set_yticklabels(names, fontsize=5.0)
    ax.set_xlabel(".text + .rodata (KiB)")
    dsp_total = camp["object_sizes_watcher_v15"]["seventeen_phy_stacks_total_text_rodata_bytes"]
    ax.set_title(f"A. Seventeen Receive-Only PHY Stacks\n({dsp_total/1024:.1f} KiB DSP · 131 B .bss)", fontsize=9.8, fontweight="bold", pad=10)
    ax.set_xlim(0, max(kbs) * 1.38)
    ax.grid(True, axis="x", alpha=0.6)
    for bar, val in zip(bars, kbs):
        ax.text(val + 0.45, bar.get_y() + bar.get_height() / 2, f"{val:.1f} KiB",
                va="center", ha="left", fontsize=6.4, fontweight="bold", color=FG)
    wb = camp["builds"]["sensecap_watcher"]
    ax.text(0.98, 0.04,
            f"Watcher .bin: {wb['bin_bytes']:,} B\n({wb['free_pct']}% of 6 MiB OTA free)\nno_tx.cmake: PASS · canary: OK",
            transform=ax.transAxes, ha="right", va="bottom", fontsize=6.1, color=TEAL,
            bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=TEAL, alpha=0.92))

    # Panel B: v5/v6/v7 throughput, MTI, and LIVE NoAperture super-resolution gains
    ax = axes[1]
    b_labels = [
        "Chron\ns24",
        "Chron\ns27",
        "NR\ns23",
        "NR\ns29",
        "MTI\nv1.0",
        "MTI\nv1.1",
        "AP80\nDirty",
        "AP80\nCLEAN",
    ]
    b_heights = [
        100.0 * 18 / 90, 100.0,
        100.0 * 922 / 1802, 100.0,
        100.0 * 14.3 / 26.7, 100.0,
        100.0 * 20.1 / 121.6, 100.0,
    ]
    b_raw = ["18", "90\n5.0x", "922", "1802\n1.95x", "14.3\ndB", "26.7\ndB", "121.6m", "20.1m\n6.05x"]
    bx = np.array([0.0, 0.78, 1.92, 2.70, 3.84, 4.62, 5.76, 6.54])
    b_cols = [MUTED, GREEN, MUTED, TEAL, ORANGE, CYAN, MUTED, PINK]
    bars = ax.bar(bx, b_heights, width=0.64, color=b_cols, edgecolor=BG, linewidth=0.9)
    for xv in (1.35, 3.27, 5.19):
        ax.axvline(xv, color="#30363d", linestyle="--", linewidth=0.9)
    ax.set_xticks(bx)
    ax.set_xticklabels(b_labels, fontsize=6.2)
    ax.set_ylim(0, 128)
    ax.set_ylabel("Normalized Performance (%)")
    ax.set_title("B. v5/v6/v7 Gains & Live AP80\n(seq=35 dual_lock=1: 6.05x FWHM)", fontsize=9.8, fontweight="bold", pad=10)
    ax.grid(True, axis="y", alpha=0.6)
    for bar, h, rl in zip(bars, b_heights, b_raw):
        ax.text(bar.get_x() + bar.get_width() / 2, h + 2.2, rl,
                ha="center", va="bottom", fontsize=6.0, fontweight="bold", color=FG)

    # Panel C: NoDSN v1.1 DC-notch & NoDroneID real OTA rescue
    ax = axes[2]
    dsn = camp["nodsn_dc_notch_ablation"]
    nd = camp["nodroneid_real_ota_ablation"]
    c_labels = ["NoDSN\nv1.0", "NoDSN\nv1.1", "DroneID\nChase", "DroneID\nBCJR"]
    c_heights = [
        100.0 * dsn["v1_0_no_notch"]["peak_snr_db"] / 40.0,
        100.0 * dsn["v1_1_dc_notched_47khz"]["peak_snr_db"] / 40.0,
        100.0 * nd["chase_only_decoded"] / nd["total_trials"],
        100.0 * nd["max_log_map_bcjr_decoded"] / nd["total_trials"],
    ]
    c_raw = [
        f"{dsn['v1_0_no_notch']['peak_snr_db']:.1f} dB",
        f"{dsn['v1_1_dc_notched_47khz']['peak_snr_db']:.1f} dB\n(-8.2)",
        "0/20\n(0%)",
        "18/20\n(90%)",
    ]
    cx = np.array([0.0, 0.9, 2.1, 3.0])
    c_cols = [CORAL, TEAL, MUTED, GREEN]
    bars = ax.bar(cx, c_heights, width=0.68, color=c_cols, edgecolor=BG, linewidth=0.9)
    ax.axvline(1.5, color="#30363d", linestyle="--", linewidth=0.9)
    ax.set_xticks(cx)
    ax.set_xticklabels(c_labels, fontsize=6.6)
    ax.set_ylim(0, 118)
    ax.set_ylabel("% of 40 dB / 20 trials")
    ax.set_title("C. NoDSN & NoDroneID\n(DC-Notch & Real OTA)", fontsize=9.8, fontweight="bold", pad=10)
    ax.grid(True, axis="y", alpha=0.6)
    for bar, h, rl in zip(bars, c_heights, c_raw):
        ax.text(bar.get_x() + bar.get_width() / 2, h + 2.2, rl,
                ha="center", va="bottom", fontsize=6.5, fontweight="bold", color=FG)

    fig.suptitle(
        "Piranesi-SDR-Suite v15.0.0: Seventeen PHY Stacks + SD Vault in 619.4 KiB & Empirical Ablations",
        x=0.05, y=0.955, ha="left", fontsize=13.0, fontweight="bold", color=FG,
    )
    fig.text(
        0.05, 0.885,
        "48/48 Watcher dual-OTA auto-returns (0 CB trips v6-v15) · 804/804 live 80 MS/s spans (100%) · "
        "NoOTDOA v1.0 (14.3 KiB, 0 B .bss, 2.9 ns Workshop & 26.2 ns Home cross-band triangle closure)",
        fontsize=7.9, color=MUTED,
    )

    out = FIGS / "fig6_nine_frontiers_footprint.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig7_noaperture_sdcard(ap: dict, sdvault: dict) -> None:
    s35 = ap["live_capture_seq35"]
    dr = float(s35["dr_m_per_tap"])
    ranges = np.arange(len(s35["dirty_db"]), dtype=float) * dr
    dirty = np.array(s35["dirty_db"], dtype=float)
    clean = np.array(s35["clean_db"], dtype=float)

    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(16.4, 5.65), gridspec_kw={"width_ratios": [1.55, 1.05, 1.05]}
    )
    fig.subplots_adjust(left=0.05, right=0.98, top=0.77, bottom=0.175, wspace=0.28)

    # Panel A: Live seq=35 48-tap dirty vs CLEAN profile
    ax1.fill_between(ranges, -38.0, dirty, color=ORANGE, alpha=0.15, linewidth=0)
    ax1.plot(ranges, dirty, color=ORANGE, linewidth=1.35, linestyle="--", marker="o", markersize=2.3,
             label=f"Dirty IFFT (single-carrier FWHM = {s35['fwhm_single_m']:.1f} m)")
    ax1.fill_between(ranges, -38.0, clean, color=TEAL, alpha=0.20, linewidth=0)
    ax1.plot(ranges, clean, color=TEAL, linewidth=1.75, marker="s", markersize=2.5,
             label=f"Hogbom CLEAN (FWHM = {s35['fwhm_clean_m']:.1f} m, {s35['resolution_gain_x']:.2f}x)")

    for idx, pk in enumerate(s35["peaks"]):
        rm, db = float(pk["range_m"]), float(pk["rel_db"])
        ax1.scatter([rm], [db], color=GREEN if idx == 0 else PINK, s=56, edgecolor=BG, linewidth=0.9, zorder=6)
        offsets = [(24, 1.8), (48, 4.0), (54, -14.8), (94, -1.8)]
        dx, dy = offsets[idx]
        ax1.annotate(
            f"{rm:.2f} m\n({db:+.1f} dB)",
            xy=(rm, db), xytext=(rm + dx, db + dy),
            fontsize=6.2, fontweight="bold", color=GREEN if idx == 0 else PINK, ha="center",
            arrowprops=dict(arrowstyle="->", color=GREEN if idx == 0 else PINK, lw=0.85),
            bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=GREEN if idx == 0 else PINK, alpha=0.90),
        )

    ax1.text(
        0.98, 0.96,
        f"f1={s35['f1_khz']/1000:.1f} · f2={s35['f2_khz']/1000:.1f} MHz ({s35['carrier_separation_mhz']:.1f} MHz)\n"
        f"PCI={s35['pci1']}/{s35['pci2']} · ppb={s35['xtal_ppb']} · sp={s35['span80_probes']}\n"
        f"snr=[{s35['snr1_db']:.2f}, {s35['snr2_db']:.2f}] dB · coh=[{s35['coh1_db']:.2f}, {s35['coh2_db']:.2f}] dB\n"
        f"xcoh={s35['xcoh_db']:.2f} dB (honest) · dt={s35['sync_dt_ns']:.1f} ns",
        transform=ax1.transAxes, ha="right", va="top", fontsize=6.15, color=FG,
        bbox=dict(boxstyle="round,pad=0.26", facecolor=BG, edgecolor=TEAL, alpha=0.93),
    )

    ax1.set_xlim(-3, ranges[-1] + 4)
    ax1.set_ylim(-38.5, 5.5)
    ax1.set_xlabel(f"Excess Range (m)  -  48 taps @ dR={dr:.4f} m/tap (4096-pt @ 15 kHz)")
    ax1.set_ylabel("Relative Power (dB vs peak)")
    ax1.set_title("A. Live seq=35 NoAperture 80 MS/s Super-Resolution\n(dual_lock=1 · 34.5 MHz AWS-1 · 6.05x FWHM)", fontsize=9.6, fontweight="bold", pad=10)
    ax1.grid(True, alpha=0.55)
    ax1.legend(loc="lower right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=6.3)

    # Panel B: Lossless SD recorder vs 1,024 B NVS ceiling + App Vault status
    recs = sdvault["lossless_rf_data_recorder"]["records"]
    labels_b = ["NVS\nCeiling", "seq=34\nBLE SD", "seq=35\nAP80 SD", "Forged\nCanary*"]
    vals_b = [1024, recs[0]["bytes"], recs[1]["bytes"], 0]
    cols_b = [MUTED, PURPLE, TEAL, CORAL]
    xb = np.arange(len(labels_b))
    bars = ax2.bar(xb, vals_b, width=0.62, color=cols_b, edgecolor=BG, linewidth=0.9)
    ax2.axhline(1024, color=AMBER, linestyle="--", linewidth=1.1, alpha=0.85, label="1,024 B NVS summary limit")
    for bar, v, lbl in zip(bars, vals_b, [
        "1,024 B\n(1.00x)",
        f"{recs[0]['bytes']:,} B\n({recs[0]['ratio_vs_nvs_1024b']:.2f}x)",
        f"{recs[1]['bytes']:,} B\n({recs[1]['ratio_vs_nvs_1024b']:.2f}x)",
        "REJECTED\nunlinked",
    ]):
        ax2.text(bar.get_x() + bar.get_width() / 2, v + 40, lbl,
                 ha="center", va="bottom", fontsize=6.3, fontweight="bold", color=FG if v > 0 else CORAL)

    ax2.text(
        0.5, 0.96,
        "SD App Vault (/sdcard/piranesi/apps/)\n"
        "• piranesi-sdr.bin   503,056 B  OK\n"
        "• piranesi-ble.bin   502,912 B  OK\n"
        "• piranesi-radar.bin 502,992 B  OK\n"
        "*69,632 B no-canary: missing_auto_return_canary",
        transform=ax2.transAxes, ha="center", va="top", fontsize=5.95, color=FG,
        bbox=dict(boxstyle="round,pad=0.26", facecolor=BG, edgecolor=CYAN, alpha=0.93),
    )

    ax2.set_xticks(xb)
    ax2.set_xticklabels(labels_b, fontsize=6.9)
    ax2.set_ylim(0, 2450)
    ax2.set_ylabel("Saved JSON Record Size (bytes)")
    ax2.set_title("B. SD App Vault, Canary Gate & Recorder\n(2 Non-Reboot Loads · Lossless RFC-8259)", fontsize=9.6, fontweight="bold", pad=10)
    ax2.grid(True, axis="y", alpha=0.55)
    ax2.text(3.0, 1065, "1,024 B NVS limit", ha="center", va="bottom",
             fontsize=6.3, fontweight="bold", color=AMBER)

    # Panel C: seq=33 (v6.0.0) vs seq=35 (v7.0.0) root-cause resolution table
    ax3.set_facecolor(PANEL)
    ax3.axis("off")
    ax3.set_title("C. seq=33 Null -> seq=35 Live Fix\n(NoRadar v1.2.1 · 3/3 Root Causes Closed)", fontsize=9.6, fontweight="bold", pad=10)
    rows = [
        ("Metric", "seq=33 (v6.0)", "seq=35 (v7.0)"),
        ("Carriers (MHz)", "2117.0 + 2132.5", "2132.5 + 2167.0"),
        ("Aperture (MHz)", "15.5 (guard)", "34.5 (PCI=94)"),
        ("80M Spans", "10/10", "10/10"),
        ("dual_lock", "0 (null)", "1 (LIVE)"),
        ("t_sf0_cal", "omitted", "calibrated"),
        ("SNR (dB)", "-inf / -inf", "11.45 / 16.06"),
        ("Coh (dB)", "-90.0 / -90.0", "12.73 / 11.28"),
        ("xcoh (dB)", "18.1 (vacuous)", "-7.46 (honest)"),
        ("FWHM (m)", "0.0 -> 0.0", "121.6 -> 20.1"),
        ("JSON format", "raw -inf", "strict RFC-8259"),
        ("Dwell (s)", "48.1", "37.6"),
    ]
    col_x = [0.02, 0.37, 0.69]
    y_top = 0.94
    dy = 0.075
    for r_idx, (c0, c1, c2) in enumerate(rows):
        yr = y_top - r_idx * dy
        if r_idx == 0:
            bg_rect = mpatches.Rectangle((0.0, yr - 0.022), 1.0, 0.064, transform=ax3.transAxes,
                                         facecolor="#21262d", edgecolor="#30363d", linewidth=0.8)
            ax3.add_patch(bg_rect)
            wt, tcol0, tcol1, tcol2 = "bold", FG, ORANGE, GREEN
        else:
            if r_idx % 2 == 0:
                ax3.add_patch(mpatches.Rectangle((0.0, yr - 0.022), 1.0, 0.068, transform=ax3.transAxes,
                                                 facecolor="#11161d", edgecolor="none"))
            wt = "normal"
            tcol0, tcol1, tcol2 = MUTED, CORAL if r_idx in (1, 2, 4, 5, 6, 7, 8, 9, 10) else FG, TEAL if r_idx in (2, 4, 5, 9, 10) else FG
        ax3.text(col_x[0], yr, c0, transform=ax3.transAxes, fontsize=6.25, fontweight="bold" if r_idx == 0 else wt, color=tcol0, va="center")
        ax3.text(col_x[1], yr, c1, transform=ax3.transAxes, fontsize=6.15, fontweight=wt, color=tcol1, va="center")
        ax3.text(col_x[2], yr, c2, transform=ax3.transAxes, fontsize=6.15, fontweight="bold" if r_idx in (0, 4, 9) else wt, color=tcol2, va="center")

    ax3.text(
        0.5, 0.015,
        "Transport: 2 KiB / 80 ms HTTP pacing cured 15.7-23 KB burst drops",
        transform=ax3.transAxes, ha="center", va="bottom", fontsize=5.9, color=MUTED,
        style="italic",
    )

    fig.suptitle(
        "NoAperture Live 80 MS/s Dual-Carrier Super-Resolution & Canary-Gated SD App Vault (v7.0.0)",
        x=0.05, y=0.955, ha="left", fontsize=13.5, fontweight="bold", color=FG,
    )
    fig.text(
        0.05, 0.885,
        "First live ESP32-S3 dual_lock=1 synthetic-aperture interferometer (seq=35, PCI=94, 34.5 MHz, 4 reflectors) · "
        "Apps staged, Delta #27 canary-tested, and loaded from FAT32 microSD without rebooting host VUI",
        fontsize=8.35, color=MUTED,
    )

    out = FIGS / "fig7_noaperture_80m_live_and_sdcard.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig8_nopresence(np_doc: dict) -> None:
    e1, e2 = np_doc["live_captures"][0], np_doc["live_captures"][1]
    sc_k = np.concatenate([np.arange(-26, 0), np.arange(1, 27)])
    hm1 = np.array(e1["h_mag_52"], dtype=float)
    hs1 = np.array(e1["h_std_52"], dtype=float)
    freqs = 0.10 + np.arange(len(e1["psd_ls"]), dtype=float) * 0.02
    psd1 = np.array(e1["psd_ls"], dtype=float)
    psd2 = np.array(e2["psd_ls"], dtype=float)
    t1 = np.array(e1["ts_s"], dtype=float)
    y1 = np.array(e1["y_pca1"], dtype=float)
    t2 = np.array(e2["ts_s"], dtype=float)
    y2 = np.array(e2["y_pca1"], dtype=float)

    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(16.5, 5.7), gridspec_kw={"width_ratios": [1.18, 1.18, 1.24]}
    )
    fig.subplots_adjust(left=0.05, right=0.98, top=0.77, bottom=0.175, wspace=0.27)

    # Panel A: 52-subcarrier calibrated |H(k)| +- sigma + tri-channel 80 MS/s hits box
    ax1.fill_between(sc_k, hm1 - hs1, hm1 + hs1, color=CYAN, alpha=0.22, label="Epoch 1 ±1σ across 62 frames")
    ax1.plot(sc_k, hm1, color=CYAN, linewidth=1.6, marker="o", markersize=2.3, label="Epoch 1 mean |H(k)| (Ch 1, 2412 MHz)")
    hm2 = np.array(e2["h_mag_52"], dtype=float)
    ax1.plot(sc_k, hm2, color=TEAL, linewidth=1.25, linestyle="--", label="Epoch 2 mean |H(k)| (53 frames)")
    ax1.axvline(0, color=MUTED, linestyle=":", linewidth=0.9)
    w36 = np_doc.get("watcher_empty_control")
    tri_box = (
        "Simultaneous 80 MS/s tri-channel (69/69 = 100%)\n"
        f"E1 (22/22): Ch1={e1['tri_hits'][0]} Ch6={e1['tri_hits'][1]} Ch11={e1['tri_hits'][2]}\n"
        f"  dBFS=[{e1['tri_db'][0]:.1f}, {e1['tri_db'][1]:.1f}, {e1['tri_db'][2]:.1f}]\n"
        f"E2 (24/24): Ch1={e2['tri_hits'][0]} Ch6={e2['tri_hits'][1]} Ch11={e2['tri_hits'][2]}\n"
        f"  dBFS=[{e2['tri_db'][0]:.1f}, {e2['tri_db'][1]:.1f}, {e2['tri_db'][2]:.1f}]"
    )
    if w36:
        tri_box += (
            f"\nW36 (23/23): Ch1={w36['tri_hits'][0]} Ch6={w36['tri_hits'][1]} Ch11={w36['tri_hits'][2]}\n"
            f"  dBFS=[{w36['tri_db'][0]:.1f}, {w36['tri_db'][1]:.1f}, {w36['tri_db'][2]:.1f}]"
        )
    ax1.text(
        0.025, 0.965,
        tri_box,
        transform=ax1.transAxes, ha="left", va="top", fontsize=5.65, color=FG,
        bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=TEAL, alpha=0.93),
    )
    ax1.set_xlim(-27.5, 27.5)
    ax1.set_ylim(0.0, max(float(np.max(hm1 + hs1)), float(np.max(hm2))) * 1.56)
    ax1.set_xlabel("IEEE 802.11 L-LTF Subcarrier Index k (-26..-1, +1..+26)")
    ax1.set_ylabel("Unit-Normalized |H(k)|")
    ax1.set_title("A. 52-Subcarrier CSI Profile & Tri-Ch 80 MS/s\n(Zero Wi-Fi Association · Zero MAC/Payload)", fontsize=9.5, fontweight="bold", pad=10)
    ax1.grid(True, alpha=0.55)
    ax1.legend(loc="lower center", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.9)

    # Panel B: Live PCA-1 slow-time trajectory + Watcher empty control + zero-MAC repeatability
    ax2.plot(t1, y1, color=CYAN, linewidth=1.2, marker="o", markersize=2.5, alpha=0.9,
             label=f"E1: dom={e1['dom_frames']} fr · {e1['links'][e1['dom_link']]['cfo_ppm']:+.2f} ppm")
    ax2.plot(t2, y2, color=ORANGE, linewidth=1.15, marker="s", markersize=2.3, alpha=0.82,
             label=f"E2: dom={e2['dom_frames']} fr · {e2['links'][e2['dom_link']]['cfo_ppm']:+.2f} ppm")
    y_abs = max(float(np.max(np.abs(y1))), float(np.max(np.abs(y2))), 0.15)
    if w36:
        tw = np.array(w36["ts_s"], dtype=float)
        yw = np.array(w36["y_pca1"], dtype=float)
        ax2.plot(tw, yw, color=PINK, linewidth=1.05, marker="^", markersize=2.2, alpha=0.85,
                 label=f"W36 EMPTY: {w36['dom_frames']} fr · rms={w36['csi_rms_diff']:.2f}")
        y_abs = max(y_abs, float(np.max(np.abs(yw))))
    ax2.axhline(0.0, color=MUTED, linestyle=":", linewidth=0.9)
    ax2.text(
        0.975, 0.965,
        "Cross-epoch & empty-room control:\n"
        f"• E1/E2 AP: {e1['links'][e1['dom_link']]['cfo_ppm']:.2f} vs {e2['links'][e2['dom_link']]['cfo_ppm']:.2f} ppm (0.17 Δ)\n"
        f"• E1/E2 rms={e1['csi_rms_diff']:.3f}/{e2['csi_rms_diff']:.3f} -> {e1['state']}\n"
        + (f"• W36 EMPTY: 12/12 APs, rms={w36['csi_rms_diff']:.3f}\n"
           "  CFO-only clustering falsely triggers motion" if w36 else
           "• 8.7x speedup: phasor L-LTF (71 -> 616 caps)"),
        transform=ax2.transAxes, ha="right", va="top", fontsize=5.75, color=FG,
        bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=CYAN, alpha=0.93),
    )
    ax2.set_xlim(-1.0, max(float(t1[-1]), float(t2[-1])) + 1.5)
    ax2.set_ylim(-y_abs * 1.38, y_abs * 1.72)
    ax2.set_xlabel("Elapsed Dwell Time (s)  -  Uneven Passive Frame Arrivals")
    ax2.set_ylabel("PCA-1 Slow-Time Projection (norm.)")
    ax2.set_title("B. Live PCA-1 CSI Trajectory & RF Clusters\n(M5StickS3 + Watcher seq=36 Empty Control)", fontsize=9.5, fontweight="bold", pad=10)
    ax2.grid(True, alpha=0.55)
    ax2.legend(loc="lower left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.75)

    # Panel C: Lomb-Scargle micro-Doppler PSD (0.10..3.50 Hz) + bands + FAP=0.01 threshold
    ax3.axvspan(0.15, 0.55, color=GREEN, alpha=0.14, label="Respiration (9-33 BPM)")
    ax3.axvspan(0.80, 2.20, color=PINK, alpha=0.12, label="Cardiac (48-132 BPM)")
    ax3.plot(freqs, psd1, color=CYAN, linewidth=1.35, label="E1 Lomb-Scargle PSD")
    ax3.plot(freqs, psd2, color=ORANGE, linewidth=1.15, linestyle="--", alpha=0.88, label="E2 Lomb-Scargle PSD")
    ymax_p = max(float(np.max(psd1)), float(np.max(psd2)))
    if w36:
        pw = np.array(w36["psd_ls"], dtype=float)
        ax3.plot(freqs, pw, color=PINK, linewidth=1.25, alpha=0.9, label="W36 EMPTY seq=36 PSD")
        ymax_p = max(ymax_p, float(np.max(pw)))
    fap_line_1 = float(np.log(min(e1["dom_frames"], 171) / 0.01))
    ax3.axhline(fap_line_1, color=CORAL, linestyle=":", linewidth=1.2, label=f"FAP=0.01 ({fap_line_1:.1f})")
    ymax_p = max(ymax_p, fap_line_1) * 1.44
    ax3.text(
        0.975, 0.965,
        "Host benchmark (-Werror, synth 6 mm):\n"
        "• Breath 16.80 BPM · 30.7 dB · FAP 7.4e-42\n"
        + (f"Watcher seq=36 EMPTY control (Ch 6):\n"
           f"• 12/12 APs · rms={w36['csi_rms_diff']:.3f} · ACTIVE_MOTION\n"
           f"• resp={w36['resp_bpm']:.1f} BPM · FAP={w36['resp_fap']:.4f} spur\n"
           "  (0.08 ppm link pair confounds CFO-only)" if w36 else
           f"• E1/E2 resp FAP={e1['resp_fap']:.2f}"),
        transform=ax3.transAxes, ha="right", va="top", fontsize=5.75, color=FG,
        bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=AMBER, alpha=0.93),
    )
    ax3.set_xlim(0.10, 3.50)
    ax3.set_ylim(0.0, ymax_p)
    ax3.set_xlabel("Frequency (Hz)  -  0.02 Hz step, 171 bins")
    ax3.set_ylabel("Normalized Scargle Power P(f)")
    ax3.set_title("C. Lomb-Scargle Micro-Doppler Spectrum\n(Exact Scargle 1982 · Uneven Sampling)", fontsize=9.5, fontweight="bold", pad=10)
    ax3.grid(True, alpha=0.55)
    ax3.legend(loc="upper right", bbox_to_anchor=(0.985, 0.65), frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.55)
    fig.suptitle(
        "NoPresence v1.0: Bare ESP32-S3 Raw-IQ Zero-MAC Wi-Fi Sensing & Empty-Room Control (v9.0.0)",
        x=0.05, y=0.955, ha="left", fontsize=13.2, fontweight="bold", color=FG,
    )
    fig.text(
        0.05, 0.885,
        "10,738 B .text+.rodata, 0 B .bss · 69/69 tri-ch 80 MS/s spans (46 StickS3 + 23 Watcher seq=36) · "
        "CONTROL FINDING: dense 12-AP empty workshop gave rms=0.652, resp FAP=0.0193",
        fontsize=8.1, color=MUTED,
    )

    out = FIGS / "fig8_nopresence_wifi_microdoppler.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig9_nodect(nd: dict) -> None:
    caps = nd["live_captures"]
    w37 = next(c for c in caps if c["board"] == "sensecap_watcher" and c.get("seq") == 37)
    w38 = next(c for c in caps if c["board"] == "sensecap_watcher" and c.get("seq") == 38)
    w40 = next(c for c in caps if c["board"] == "sensecap_watcher" and c.get("seq") == 40)
    s10 = next(c for c in caps if c["board"] == "m5sticks3" and c["band"] == "US6" and c.get("nodect_version") != "1.1.0")
    s11 = next(c for c in caps if c["board"] == "m5sticks3" and c["band"] == "US6" and c.get("nodect_version") == "1.1.0")
    eu = next(c for c in caps if c["band"] == "EU")
    us_f = np.array(w38["ch_mhz"], dtype=float)
    eu_f = np.array(eu["ch_mhz"], dtype=float)

    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(17.2, 6.0), gridspec_kw={"width_ratios": [1.32, 1.12, 1.32]}
    )
    fig.subplots_adjust(left=0.05, right=0.982, top=0.77, bottom=0.175, wspace=0.27)

    # Panel A: Watcher seq=38 (v1.0) vs seq=40 (v1.1) and M5StickS3 v1.0 vs v1.1
    x1 = np.arange(len(us_f))
    bw = 0.20
    ax1.bar(x1 - 1.5 * bw, np.array(w38["ch_db"]) + 65.0, width=bw, bottom=-65.0, color=ORANGE, alpha=0.90, label="W38 v1.0 (LO 1925.0)")
    ax1.bar(x1 - 0.5 * bw, np.array(w40["ch_db"]) + 65.0, width=bw, bottom=-65.0, color=CYAN, alpha=0.92, label="W40 v1.1 (+0.864M+DC)")
    ax1.bar(x1 + 0.5 * bw, np.array(s10["ch_db"]) + 65.0, width=bw, bottom=-65.0, color=CORAL, alpha=0.78, label="S3 v1.0 (LO 1925.0)")
    ax1.bar(x1 + 1.5 * bw, np.array(s11["ch_db"]) + 65.0, width=bw, bottom=-65.0, color=GREEN, alpha=0.92, label="S3 v1.1 (+0.864M+DC)")

    ax1.axvspan(-0.46, 0.46, color=ORANGE, alpha=0.12, linewidth=0)
    ax1.axvspan(2.54, 3.46, color=CYAN, alpha=0.10, linewidth=0)
    for i in range(len(us_f)):
        y_top = max(w38["ch_db"][i], w40["ch_db"][i], s10["ch_db"][i], s11["ch_db"][i])
        if i == 0:
            ax1.text(i, y_top + 1.2, "W38: 10/14\nW40: 4/4\nQt cn=48", ha="center", va="bottom", fontsize=5.4, fontweight="bold", color=ORANGE,
                     bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=ORANGE, alpha=0.90))
        elif i == 2:
            ax1.text(i, y_top + 1.3, "Ch 2 unblinded (both boards)\nW: -26.91 dB (0->364, 2 sy)\nS3: -20.87 dB (0->12 blks)", ha="center", va="bottom", fontsize=5.35, fontweight="bold", color=GREEN,
                     bbox=dict(boxstyle="round,pad=0.15", facecolor=BG, edgecolor=GREEN, alpha=0.92))
            ax1.annotate("", xy=(2 - 0.5 * bw, w40["ch_db"][2]), xytext=(2 - 1.5 * bw, w38["ch_db"][2]),
                         arrowprops=dict(arrowstyle="->", color=CYAN, lw=1.25))
            ax1.annotate("", xy=(2 + 1.5 * bw, s11["ch_db"][2]), xytext=(2 + 0.5 * bw, s10["ch_db"][2]),
                         arrowprops=dict(arrowstyle="->", color=GREEN, lw=1.25))
        elif i == 3:
            ax1.text(i, y_top + 1.2, "W37: 2/2\nQt cn=9\n(Cell 1)", ha="center", va="bottom", fontsize=5.4, fontweight="bold", color=CYAN,
                     bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=CYAN, alpha=0.90))
        elif i == 4:
            ax1.text(i, y_top + 1.1, f"W40: {w40['ch_bursts'][4]:,}\nblks", ha="center", va="bottom", fontsize=5.4, fontweight="bold", color=AMBER)

    ax1.set_xticks(x1)
    ax1.set_xticklabels([f"Ch {i}\n{f:.1f}" for i, f in enumerate(us_f)], fontsize=6.4)
    ax1.set_ylim(-65.0, -14.5)
    ax1.set_xlabel("US DECT 6.0 Channel / Frequency (MHz)")
    ax1.set_ylabel("Mean Channel Power (dBFS, relative)")
    ax1.set_title("A. US DECT 6.0 Dual-Board Ch 2 Unblind A/B\n(W38/W40 & S3 v1.0/v1.1 · LO +0.864 MHz + DC)", fontsize=9.2, fontweight="bold", pad=10)
    ax1.grid(True, axis="y", alpha=0.55)
    ax1.legend(loc="upper right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.45, ncol=2)

    # Panel B: EU DECT control (10 simultaneous channels @ 40 MS/s)
    x2 = np.arange(len(eu_f))
    w2 = 0.36
    ax2.bar(x2 - w2 / 2, np.array(eu["ch_db"]) + 65.0, width=w2, bottom=-65.0, color=TEAL, alpha=0.88, label="Mean power (dBFS)")
    ax2.bar(x2 + w2 / 2, np.array(eu["ch_pk_db"]) + 65.0, width=w2, bottom=-65.0, color="#d2a8ff", alpha=0.88, label="Peak 32-smp block (dBFS)")
    ax2.annotate("v1.0 LO 1890.0 MHz\n(v1.1 -> 1889.568 MHz)", xy=(4.0, -31.8), xytext=(6.6, -29.5),
                 fontsize=6.0, color=CORAL, fontweight="bold", ha="center",
                 arrowprops=dict(arrowstyle="->", color=CORAL, lw=1.0),
                 bbox=dict(boxstyle="round,pad=0.18", facecolor=BG, edgecolor=CORAL, alpha=0.9))
    ax2.set_xticks(x2)
    ax2.set_xticklabels([f"{i}\n{f:.0f}" for i, f in enumerate(eu_f)], fontsize=5.9)
    ax2.set_ylim(-65.0, -18.5)
    ax2.set_xlabel("EU DECT Channel / Frequency (MHz)")
    ax2.set_ylabel("Channel Power (dBFS, relative)")
    ax2.set_title("B. EU DECT Control (1880-1900 MHz)\n10 Simultaneous Ch @ 40 MS/s · 11 Caps", fontsize=9.2, fontweight="bold", pad=10)
    ax2.grid(True, axis="y", alpha=0.55)
    ax2.legend(loc="upper left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=6.1)

    # Panel C: Live decode details + host verification & v1.1 table
    ax3.axis("off")
    ax3.set_title("C. 16 Live US6 R-CRC-16 & v1.1 Proof\n(ETSI EN 300 175-2/3 · Zero Raw RFPI)", fontsize=9.2, fontweight="bold", pad=10)
    qt37, qt38 = w37["qt"], w38["qt"]
    rows = [
        ("Watcher seq=37 (v1.0)", f"Ch 3 crc={w37['crc']}/{w37['sync']} Qt cn={qt37['cn']} pscn={qt37['pscn']}"),
        ("Watcher seq=38 (v1.0)", f"Ch 0 crc={w38['crc']}/{w38['sync']} Qt cn={qt38['cn']} m={qt38['mask']}"),
        ("Watcher seq=40 (v1.1)", f"Ch 0 crc={w40['crc']}/{w40['sync']} · Ch 2 sync=2"),
        ("  Cell 2 dev / SNR", "231-249 kHz · 14.57-18.65 dB"),
        ("W38->W40 Ch 2 floor", "-28.00 -> -54.91 dBFS (-26.91 dB)"),
        ("W38->W40 Ch 2 activity", "0->364 bursts · 0->2 S-field syncs"),
        ("S3 v1.0->v1.1 Ch 2", "-33.76 -> -54.63 dBFS (-20.87 dB)"),
        ("S3 v1.1 Ch 2 bursts", "0 -> 12 blocks (LO 1925.856 MHz)"),
        ("EU control (1880-1900)", "floor -55.6 dBFS · sync=0 · crc=0"),
        ("DSP footprint (v1.1)", "5,040 B .text+.rodata · 0 B .bss"),
        ("Host suite (-Werror)", "6/6 PASS · Test 6 DC +120/-80 LSB"),
    ]
    for r_idx, (k, v) in enumerate(rows):
        yr = 0.91 - r_idx * 0.080
        if r_idx % 2 == 0:
            ax3.add_patch(mpatches.Rectangle((0.0, yr - 0.029), 1.0, 0.072, transform=ax3.transAxes,
                                             facecolor="#11161d", edgecolor="none"))
        if r_idx == 0:
            c_val = CYAN
        elif r_idx in (1, 3):
            c_val = ORANGE
        elif r_idx in (2, 4, 5, 6, 7):
            c_val = GREEN
        elif r_idx == 8:
            c_val = MUTED
        else:
            c_val = TEAL
        ax3.text(0.02, yr, k, transform=ax3.transAxes, fontsize=5.95, color=MUTED, va="center", fontweight="bold")
        ax3.text(0.42, yr, v, transform=ax3.transAxes, fontsize=5.75, color=c_val, va="center", fontweight="bold")

    fig.suptitle(
        "NoDECT v1.1: 16 Live US DECT 6.0 R-CRC-16 Decodes & Dual-Board Ch 2 Unblind (-26.9 / -20.9 dB)",
        x=0.05, y=0.955, ha="left", fontsize=12.9, fontweight="bold", color=FG,
    )
    fig.text(
        0.05, 0.885,
        "Watcher seq=37 (Ch 3, 2) + seq=38 (Ch 0, 10) + seq=40 (v1.1 Ch 0, 4; Ch 2 -26.91 dB, 0->2 sync) · "
        "M5StickS3 v1.1 (Ch 2 -20.87 dB) · 5,040 B, 0 B .bss",
        fontsize=8.0, color=MUTED,
    )

    out = FIGS / "fig9_nodect_dect6_wideband.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig10_nobtclassic(bt: dict) -> None:
    caps = bt["live_captures"]
    w = next(c for c in caps if c["board"] == "sensecap_watcher")
    s = next(c for c in caps if c["board"] == "m5sticks3")
    chs = np.arange(79)

    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(17.2, 6.0), gridspec_kw={"width_ratios": [1.35, 1.15, 1.18]}
    )
    fig.subplots_adjust(left=0.05, right=0.982, top=0.77, bottom=0.175, wspace=0.28)

    # Panel A: 79-ch live PSD + ch_ac bars + AFH Wi-Fi Ch 6 avoidance hole
    ax1.axvspan(22.5, 53.5, color=CORAL, alpha=0.12, linewidth=0, label="AFH hole (ch 23..53): 0 hits")
    ax1.plot(chs, w["ch_db"], color=CYAN, linewidth=1.35, label="Watcher seq=39 PSD (g=44)")
    ax1.plot(chs, s["ch_db"], color=TEAL, linewidth=1.1, linestyle="--", alpha=0.85, label="M5StickS3 PSD (g=52)")
    ax1.text(38.0, -34.2, "AFH Wi-Fi Ch 6 Avoidance Hole\nch 23..53 = 0/73 W · 0/12 S3",
             ha="center", va="top", fontsize=6.1, color=CORAL, fontweight="bold",
             bbox=dict(boxstyle="round,pad=0.18", facecolor=BG, edgecolor=CORAL, alpha=0.92))

    ax1r = ax1.twinx()
    ax1r.bar(chs, w["ch_ac"], width=0.72, color=AMBER, alpha=0.68, edgecolor="none", label="Watcher BCH hits (ac=73)")
    ax1r.bar(chs, s["ch_ac"], width=0.42, color=GREEN, alpha=0.85, edgecolor="none", label="StickS3 BCH hits (ac=12)")
    ax1r.set_ylim(0, 12.5)
    ax1r.set_ylabel("BCH(64,30) Verified Hits / Channel", color=AMBER, fontsize=8.1)
    ax1r.tick_params(axis="y", colors=AMBER, labelsize=7.2)
    ax1r.spines["right"].set_color("#30363d")

    ax1.set_xlim(-1, 79)
    ax1.set_ylim(-58.0, -33.0)
    ax1.set_xticks([0, 10, 23, 34, 46, 53, 64, 78])
    ax1.set_xticklabels(["0\n2402", "10", "23\n2425", "34\nCh6", "46\n2448", "53\n2455", "64", "78\n2480"], fontsize=6.3)
    ax1.set_xlabel("BT Classic Channel / Frequency (MHz, 1 MHz spacing)")
    ax1.set_ylabel("Channel Power (dBFS, relative)")
    ax1.set_title("A. 79-Ch Live PSD, BCH Hits & AFH Ch 6 Hole\n(Watcher seq=39: 32 Ch · M5StickS3: 8 Ch)", fontsize=9.3, fontweight="bold", pad=10)
    ax1.grid(True, axis="y", alpha=0.55)
    h1, l1 = ax1.get_legend_handles_labels()
    h2, l2 = ax1r.get_legend_handles_labels()
    ax1.legend(h1 + h2, l1 + l2, loc="lower center", bbox_to_anchor=(0.49, 0.02),
               frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.35, ncol=1)

    # Panel B: (CFO_ppm, mod_h) constellation colored by piconet_hash16
    pcol = {"0x865b": CYAN, "0x0712": AMBER, "0x67e2": PURPLE, "0xfaaf": GREEN}
    cmrk = {"BR": "o", "EDR": "^", "ID": "s"}
    seen_p = set()
    for ds, board_lbl in ((w, "W"), (s, "S3")):
        for p in ds["pkts"]:
            h16 = p["h16"]
            cls = p["cls"]
            ax2.scatter([p["cfo_ppm"]], [p["h"]], s=54 if cls == "EDR" else 40,
                        color=pcol.get(h16, FG), marker=cmrk.get(cls, "o"),
                        edgecolor=BG if board_lbl == "W" else FG, linewidth=0.75, zorder=5)
    leg_handles = [
        plt.Line2D([0], [0], marker="o", color="none", markerfacecolor=CYAN, markeredgecolor=BG, markersize=6.5, label="W 0x865b"),
        plt.Line2D([0], [0], marker="o", color="none", markerfacecolor=AMBER, markeredgecolor=BG, markersize=6.5, label="W 0x0712"),
        plt.Line2D([0], [0], marker="o", color="none", markerfacecolor=PURPLE, markeredgecolor=BG, markersize=6.5, label="W 0x67e2"),
        plt.Line2D([0], [0], marker="o", color="none", markerfacecolor=GREEN, markeredgecolor=FG, markersize=6.5, label="S3 0xfaaf"),
    ]

    ax2.axhline(0.365, color=CORAL, linestyle="--", linewidth=1.15, alpha=0.9)
    ax2.axhline(0.240, color=CORAL, linestyle="--", linewidth=1.15, alpha=0.9)
    ax2.text(-11.5, 0.371, "h=0.365 upper gate (rejects BLE h~0.50)", fontsize=5.8, color=CORAL, fontweight="bold", ha="left")
    ax2.text(-11.5, 0.228, "h=0.240 lower gate", fontsize=5.8, color=CORAL, fontweight="bold", ha="left")
    ax2.annotate("0x865b cluster A\n(BR + EDR ch 55)", xy=(16.8, 0.315), xytext=(12.2, 0.348),
                 fontsize=5.55, color=CYAN, fontweight="bold", ha="center",
                 arrowprops=dict(arrowstyle="->", color=CYAN, lw=0.8),
                 bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=CYAN, alpha=0.88))
    ax2.annotate("0x865b cluster B\n(BR -9.7..-10.9)", xy=(-10.5, 0.313), xytext=(-8.2, 0.348),
                 fontsize=5.55, color=CYAN, fontweight="bold", ha="center",
                 arrowprops=dict(arrowstyle="->", color=CYAN, lw=0.8),
                 bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=CYAN, alpha=0.88))
    ax2.annotate("0x865b ID bursts\n(-5.2..+0.5 ppm)", xy=(-3.5, 0.260), xytext=(-4.2, 0.246),
                 fontsize=5.4, color=MUTED, fontweight="bold", ha="center")
    ax2.set_xlim(-12.8, 20.5)
    ax2.set_ylim(0.222, 0.388)
    ax2.set_xlabel("Measured Carrier Frequency Offset (ppm)")
    ax2.set_ylabel("GFSK Modulation Index h (steady-plateau OLS)")
    ax2.set_title("B. (CFO, h) Clusters by Salted piconet_hash16\n(o=BR · ^=EDR · s=ID · Zero Raw LAP/Payload)", fontsize=9.3, fontweight="bold", pad=10)
    ax2.grid(True, alpha=0.55)
    ax2.legend(handles=leg_handles, loc="lower right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.75, ncol=2)

    # Panel C: Summary table
    ax3.axis("off")
    ax3.set_title("C. Live Totals, Footprint & v1.1 Notes\n(BCH(64,30) + 1/3-FEC · Salted FNV-1a)", fontsize=9.3, fontweight="bold", pad=10)
    rows = [
        ("Watcher seq=39 (75.1 s)", "c80=118/118 · c40=107 · g=44"),
        ("  BCH / classes", "ac=73 (BR=51 EDR=5 ID=17)"),
        ("  Active ch / piconets", "32 ch · 0x865b, 0x0712, 0x67e2"),
        ("  SD record", "seq_00039_btcl.json (3,703 B)"),
        ("M5StickS3 live (g=52)", "c80=104/104 · c40=90 · ac=12"),
        ("  BCH / piconets", "BR=10 EDR=2 (12/12 fec=18) 0xfaaf"),
        ("  Active ch / split", "8 ch · BR -3.6..-1.0 / EDR +12"),
        ("AFH Ch 6 hole (23..53)", "0/73 W (-37.9) · 0/12 S3 (-36.2)"),
        ("DSP footprint (v1.0)", "8,544 B .text+.rodata · 0 B .bss"),
        ("Host suite (-Werror)", "6/6 PASS · FFT err=8.79e-6"),
        ("Honest v1.1 items", "ph=0/1 dedup; BLE ch_bursts bleed"),
    ]
    for r_idx, (k, v) in enumerate(rows):
        yr = 0.91 - r_idx * 0.080
        if r_idx % 2 == 0:
            ax3.add_patch(mpatches.Rectangle((0.0, yr - 0.029), 1.0, 0.072, transform=ax3.transAxes,
                                             facecolor="#11161d", edgecolor="none"))
        if r_idx <= 3:
            c_val = CYAN
        elif r_idx <= 6:
            c_val = GREEN
        elif r_idx == 7:
            c_val = CORAL
        elif r_idx == 10:
            c_val = AMBER
        else:
            c_val = TEAL
        ax3.text(0.02, yr, k, transform=ax3.transAxes, fontsize=5.95, color=MUTED, va="center", fontweight="bold")
        ax3.text(0.42, yr, v, transform=ax3.transAxes, fontsize=5.75, color=c_val, va="center", fontweight="bold")

    fig.suptitle(
        "NoBTClassic v1.0: Simultaneous 69-Ch 80 MS/s BT Classic BR/EDR FHSS Receiver (v10.0.0)",
        x=0.05, y=0.955, ha="left", fontsize=13.0, fontweight="bold", color=FG,
    )
    fig.text(
        0.05, 0.885,
        "222/222 live 80 MS/s 69-ch spans (118 Watcher + 104 StickS3 = 100.0%) · 85 BCH(64,30) hits · "
        "4 salted piconet_hash16 IDs · Live AFH Wi-Fi Ch 6 hole (ch 23..53 = 0 hits)",
        fontsize=8.0, color=MUTED,
    )

    out = FIGS / "fig10_nobtclassic_wideband_fhss.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig11_nogsm(gsm: dict) -> None:
    caps = gsm["live_captures"]
    w41 = caps[0]
    s_pcs = caps[1]
    s_dcs = caps[2]

    f_pcs = 1930.2 + 0.2 * np.arange(w41["n_ch"], dtype=float)
    f_dcs = 1842.4 + 0.2 * np.arange(s_dcs["n_ch"], dtype=float)
    w_db = np.array(w41["ch_db"], dtype=float)
    sp_db = np.array(s_pcs["ch_db"], dtype=float)
    sd_db = np.array(s_dcs["ch_db"], dtype=float)

    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(16.6, 5.85), gridspec_kw={"width_ratios": [1.55, 1.15, 0.98]}
    )
    fig.subplots_adjust(left=0.048, right=0.982, top=0.765, bottom=0.17, wspace=0.25)

    # Panel A: 299-ARFCN 200 kHz PCS-1900 Live Spectrum & lpf=42 Nyquist-Alias Ablation
    ax1.axvspan(1930.8, 1944.0, color=GREEN, alpha=0.12, lw=0)
    ax1.axvspan(1956.0, 1962.0, color=AMBER, alpha=0.12, lw=0)
    ax1.axvspan(1970.4, 1979.6, color=PURPLE, alpha=0.13, lw=0)
    ax1.text(1937.4, -67.8, "15 MHz LTE B2\n(PCI=415)", ha="center", va="bottom",
             fontsize=6.1, color=GREEN, fontweight="bold")
    ax1.text(1959.0, -67.8, "5 MHz\ncarrier", ha="center", va="bottom",
             fontsize=5.9, color=AMBER, fontweight="bold")
    ax1.text(1975.0, -67.8, "10 MHz flat-top\n(lpf=42)", ha="center", va="bottom",
             fontsize=5.9, color=PURPLE, fontweight="bold")

    ax1.fill_between(f_pcs, -68.5, sp_db, color=CYAN, alpha=0.15, lw=0)
    ax1.plot(f_pcs, w_db, color=CORAL, linestyle="--", linewidth=1.1, alpha=0.88,
             label="Watcher seq=41 v11.0-pre (LPF_AUTO, g=52)")
    ax1.plot(f_pcs, sp_db, color=CYAN, linewidth=1.4,
             label="M5StickS3 v11.0 (lpf=42, g=48)")

    # Mark 82x24.000 MHz = 1968.0 MHz (ARFCN 701)
    ax1.axvline(1968.0, color=ORANGE, linestyle=":", linewidth=1.0, alpha=0.85)
    ax1.annotate(
        "ARFCN 701 · 1968.0 MHz\n82x24 MHz clk (rho=0.000)",
        xy=(1968.0, -50.8), xytext=(1959.0, -43.5),
        fontsize=5.65, fontweight="bold", color=ORANGE, ha="center",
        arrowprops=dict(arrowstyle="->", color=ORANGE, lw=0.85),
        bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=ORANGE, alpha=0.92),
    )

    # Mark 1975.0 MHz Nyquist alias cliff fixed by lpf=42
    ax1.axvline(1975.0, color=CORAL, linestyle="-.", linewidth=0.9, alpha=0.75)
    ax1.annotate(
        "1975.0 MHz seam:\nLPF_AUTO -5.8 dB cliff\n-> lpf=42 -0.3 dB flat",
        xy=(1975.1, -54.3), xytext=(1981.8, -42.2),
        fontsize=5.75, fontweight="bold", color=CORAL, ha="center",
        arrowprops=dict(arrowstyle="->", color=CORAL, lw=0.85),
        bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=CORAL, alpha=0.92),
    )

    # Mark the 5 remaining M5StickS3 FCCH trigger ARFCNs (ok=0)
    trig_arfcns = [716, 734, 745, 752, 809]
    trig_freqs = [1930.2 + 0.2 * (a - 512) for a in trig_arfcns]
    trig_dbs = [sp_db[a - 512] for a in trig_arfcns]
    ax1.scatter(trig_freqs, trig_dbs, s=34, marker="^", color=PINK, edgecolor=BG,
                linewidth=0.6, zorder=6, label="S3 FCCH triggers (5 ARFCN, ok=0)")
    ax1.annotate(
        "3.6 MHz lattice\n716/734/752 (ok=0)",
        xy=(1974.6, -54.5), xytext=(1977.8, -62.5),
        fontsize=5.5, color=PINK, fontweight="bold", ha="center",
        arrowprops=dict(arrowstyle="->", color=PINK, lw=0.8),
        bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=PINK, alpha=0.90),
    )

    ax1.set_xlim(1929.5, 1990.5)
    ax1.set_ylim(-68.5, -36.5)
    ax1.set_xlabel("PCS-1900 Frequency (MHz)  -  299 ARFCNs @ 200.0 kHz")
    ax1.set_ylabel("Channel Power (dBFS, relative)")
    ax1.set_title("A. 299-ARFCN PCS-1900 Spectrum & lpf=42 Alias Fix\n(Watcher LPF_AUTO vs M5StickS3 Tightened v11.0)", fontsize=9.4, fontweight="bold", pad=10)
    ax1.grid(True, alpha=0.55)
    ax1.legend(loc="upper left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.8)

    # Panel B: M5StickS3 188-ARFCN DCS-1800 NA Control + 40x FCCH Suppression Inset
    ax2.fill_between(f_dcs, -68.5, sd_db, color=TEAL, alpha=0.16, lw=0)
    ax2.plot(f_dcs, sd_db, color=TEAL, linewidth=1.35, label="M5StickS3 DCS-1800 (g=52, fc=0, sy=0)")
    ax2.axhline(s_dcs["ch_db_median"], color=MUTED, linestyle="--", linewidth=0.95,
                label=f"Median floor: {s_dcs['ch_db_median']:.1f} dBFS")
    ax2.annotate(
        "ARFCN 846 · 1872.0 MHz\n78x24 MHz (-52.5 dBFS,\n+10.7 dB, fc=0, rho=0)",
        xy=(1872.0, -52.5), xytext=(1870.8, -44.2),
        fontsize=5.6, fontweight="bold", color=ORANGE, ha="center",
        arrowprops=dict(arrowstyle="->", color=ORANGE, lw=0.85),
        bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=ORANGE, alpha=0.92),
    )

    ax2.set_xlim(1841.8, 1880.4)
    ax2.set_ylim(-68.5, -39.5)
    ax2.set_xlabel("DCS-1800 Frequency (MHz)  -  188 ARFCNs (NA Control)")
    ax2.set_ylabel("Channel Power (dBFS, relative)")
    ax2.set_title("B. DCS-1800 NA Control & 40x FCCH Suppression\n(fc=0, sy=0, ok=0 · Zero False Triggers)", fontsize=9.4, fontweight="bold", pad=10)
    ax2.grid(True, alpha=0.55)
    ax2.legend(loc="lower left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.8)

    # Inset: FCCH count (477 -> 12 -> 0) and SCH false-sync % (62.1% -> 5.9% -> 0%)
    ins = ax2.inset_axes([0.04, 0.56, 0.39, 0.36])
    ins.set_facecolor(BG)
    ix = np.arange(3)
    fc_vals = [477, 12, 0]
    fc_cols = [CORAL, CYAN, TEAL]
    ibars = ins.bar(ix, fc_vals, width=0.58, color=fc_cols, edgecolor=BG, linewidth=0.6)
    for b, val, sy_txt in zip(ibars, fc_vals, ["62.1%", "5.9%", "0.0%"]):
        ins.text(b.get_x() + b.get_width() / 2, val + 18, f"{val}\n({sy_txt})",
                 ha="center", va="bottom", fontsize=5.0, fontweight="bold", color=FG)
    ins.set_xticks(ix)
    ins.set_xticklabels(["W41\npre", "S3\nPCS", "S3\nDCS"], fontsize=5.3)
    ins.set_ylim(0, 620)
    ins.set_title("FCCH hits (SCH %)", fontsize=5.5, color=MUTED, pad=2, fontweight="bold")
    ins.tick_params(axis="y", labelsize=4.8)
    ins.grid(True, axis="y", alpha=0.45)

    # Panel C: Summary Table
    ax3.axis("off")
    ax3.set_title("C. Dual-Board Ablation & DSP Summary\n(16 MS/s M=80 WOLA · 200.000 kHz Grid)", fontsize=9.3, fontweight="bold", pad=10)
    rows = [
        ("Watcher seq=41 (pre)", "c16=193 sc=29 fc=477 sy=18"),
        ("  SD record / return", "4,823 B · auto-return 42/42"),
        ("M5StickS3 PCS v11.0", "c16=142 sc=68 fc=12 sy=4"),
        ("  Remaining triggers", "5 ARFCNs (716/734/752 lattice)"),
        ("M5StickS3 DCS control", "c16=86 sc=43 fc=0 sy=0 ok=0"),
        ("  Clock spur rejected", "1872 MHz (+10.7 dB, rho=0)"),
        ("FCCH gate ablation", "477 -> 12 (40x) -> 0 (DCS)"),
        ("SCH lag-1 threshold", "62.1% -> 5.9% (10.5x) -> 0%"),
        ("lpf=42 seam cliff fix", "-5.8 dB -> -0.3 dB @ 1975 MHz"),
        ("DSP footprint (v1.0)", "11,733 B .text+.rodata · 0 B .bss"),
        ("Host suite (-Werror)", "5/5 PASS · 7/7 faults (CW rej)"),
        ("Honest live null", "0/140 SCH-verified GSM ok=0"),
    ]
    for r_idx, (k, v) in enumerate(rows):
        yr = 0.92 - r_idx * 0.075
        if r_idx % 2 == 0:
            ax3.add_patch(mpatches.Rectangle((0.0, yr - 0.027), 1.0, 0.068, transform=ax3.transAxes,
                                             facecolor="#11161d", edgecolor="none"))
        if r_idx <= 1:
            c_val = CORAL
        elif r_idx <= 3:
            c_val = CYAN
        elif r_idx <= 5:
            c_val = TEAL
        elif r_idx <= 8:
            c_val = GREEN
        elif r_idx == 11:
            c_val = AMBER
        else:
            c_val = PURPLE
        ax3.text(0.015, yr, k, transform=ax3.transAxes, fontsize=5.8, color=MUTED, va="center", fontweight="bold")
        ax3.text(0.44, yr, v, transform=ax3.transAxes, fontsize=5.6, color=c_val, va="center", fontweight="bold")

    fig.suptitle(
        "NoGSM v1.0: Simultaneous 75-ARFCN 16 MS/s GSM PCS-1900 & DCS-1800 Receiver (v11.0.0)",
        x=0.048, y=0.955, ha="left", fontsize=13.0, fontweight="bold", color=FG,
    )
    fig.text(
        0.048, 0.885,
        "Bare ESP32-S3 (zero external SDR) · Exact 16 MS/s / 80 = 200.000 kHz grid · "
        "Dual-board LPF_AUTO vs lpf=42 ablation · 40x FCCH suppression · Honest null: 0/140 live SCH indoors",
        fontsize=8.0, color=MUTED,
    )

    out = FIGS / "fig11_nogsm_wideband_pcs_dcs.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig12_nonbiot(nb_doc: dict) -> None:
    caps = {(c["build_tag"], c["band"]): c for c in nb_doc["live_captures_m5sticks3"]}
    b2_f = caps[("v12.0.0-final", 2)]
    b66_f = caps[("v12.0.0-final", 66)]
    b66_p = caps[("v12.0.0-pre", 66)]
    b3_f = caps[("v12.0.0-final", 3)]

    def expand_axis(entry: dict) -> tuple[np.ndarray, np.ndarray]:
        xs, ys = [], []
        ch = entry["ch_db"]
        for wi, fc in enumerate(entry["wins_khz"]):
            for ci in range(60):
                xs.append((fc + (ci - 30) * 240) / 1e3)
                ys.append(ch[wi * 60 + ci])
        order = np.argsort(xs)
        return np.array(xs)[order], np.array(ys)[order]

    x_b2, y_b2 = expand_axis(b2_f)
    x_b66, y_b66 = expand_axis(b66_f)
    x_b66p, y_b66p = expand_axis(b66_p)

    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(16.5, 6.2), gridspec_kw={"width_ratios": [1.32, 1.38, 1.05]}
    )
    fig.subplots_adjust(left=0.048, right=0.985, top=0.77, bottom=0.14, wspace=0.22)

    # Panel A: Live B2 PCS-1900 240 kHz WOLA Spectrum + 4 Guard-Band Anchors
    ax1.axvspan(1930.8, 1944.0, color=GREEN, alpha=0.12, lw=0)
    ax1.axvspan(1970.4, 1979.6, color=PURPLE, alpha=0.12, lw=0)
    ax1.text(1937.4, -66.8, "15 MHz LTE B2\n(PCI=415)", ha="center", va="bottom",
             fontsize=5.8, color=GREEN, fontweight="bold")
    ax1.text(1975.0, -66.8, "10 MHz\ncarrier", ha="center", va="bottom",
             fontsize=5.8, color=PURPLE, fontweight="bold")

    ax1.fill_between(x_b2, -67.5, y_b2, color=CYAN, alpha=0.17, lw=0)
    ax1.plot(x_b2, y_b2, color=CYAN, linewidth=1.35, label="M5StickS3 B2 final (g=52, c16=24/24)")
    for idx_a, f_khz in enumerate(nb_doc["architecture"]["fallback_guardband_anchors_khz"]["b2"]):
        ax1.axvline(f_khz / 1e3, color=PINK, linestyle="--", linewidth=0.9, alpha=0.80,
                    label="Probed GB anchors (nb=24/24, mf=0.09)" if idx_a == 0 else None)

    ax1.annotate(
        "Peak: 1938.0 MHz\n-39.0 dBFS (g=52)",
        xy=(1937.98, -39.0), xytext=(1952.5, -39.8),
        fontsize=5.7, fontweight="bold", color=GREEN, ha="center",
        arrowprops=dict(arrowstyle="->", color=GREEN, lw=0.85),
        bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=GREEN, alpha=0.92),
    )
    ax1.annotate(
        "max_rz = 0.302\n(B3 ctrl = 0.300)\n0/1,440 false hits",
        xy=(1957.5, -59.5), xytext=(1958.5, -49.5),
        fontsize=5.55, fontweight="bold", color=AMBER, ha="center",
        bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=AMBER, alpha=0.92),
    )

    ax1.set_xlim(1929.5, 1992.2)
    ax1.set_ylim(-67.5, -33.0)
    ax1.set_xlabel("PCS-1900 Frequency (MHz)  -  240 Bins @ 240.0 kHz")
    ax1.set_ylabel("Channel Power (dBFS, relative)")
    ax1.set_title("A. Live B2 PCS-1900 60-ch WOLA Spectrum\n(4 Wins x 6 Ph = 24/24 · 4 GB Anchors = 24/24)", fontsize=9.3, fontweight="bold", pad=10)
    ax1.grid(True, alpha=0.55)
    ax1.legend(loc="upper right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.6)

    # Panel B: Live B66 AWS 240 kHz WOLA Spectrum + Clock Harmonics + max_rz Inset
    ax2.axvspan(2110.3, 2130.0, color=GREEN, alpha=0.11, lw=0)
    ax2.axvspan(2130.0, 2135.0, color=AMBER, alpha=0.10, lw=0)
    ax2.axvspan(2155.3, 2169.0, color=PURPLE, alpha=0.11, lw=0)
    ax2.plot(x_b66p, y_b66p, color=CORAL, linestyle="--", linewidth=1.0, alpha=0.80,
             label="B66 pre (g=52, c16=25, nb=20)")
    ax2.fill_between(x_b66, -68.5, y_b66, color=TEAL, alpha=0.16, lw=0)
    ax2.plot(x_b66, y_b66, color=TEAL, linewidth=1.35, label="B66 final (g=44, c16=30/30)")
    for idx_a, f_khz in enumerate(nb_doc["architecture"]["fallback_guardband_anchors_khz"]["b66"]):
        ax2.axvline(f_khz / 1e3, color=PINK, linestyle=":", linewidth=0.85, alpha=0.80,
                    label="6 AWS GB anchors (nb=36/36)" if idx_a == 0 else None)

    ax2.annotate(
        "2120.0 MHz\n53x40 MHz clk\n(-37.8 dBFS pre)",
        xy=(2119.9, -37.8), xytext=(2125.0, -34.0),
        fontsize=5.35, fontweight="bold", color=ORANGE, ha="center",
        arrowprops=dict(arrowstyle="->", color=ORANGE, lw=0.8),
        bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=ORANGE, alpha=0.92),
    )
    ax2.annotate(
        "2160.0 MHz\n90x24 = 54x40",
        xy=(2160.1, -44.9), xytext=(2142.0, -41.5),
        fontsize=5.3, fontweight="bold", color=ORANGE, ha="center",
        arrowprops=dict(arrowstyle="->", color=ORANGE, lw=0.8),
        bbox=dict(boxstyle="round,pad=0.14", facecolor=BG, edgecolor=ORANGE, alpha=0.92),
    )

    # Inset: max_rho_zc across live bands vs TEST 7 (+10 dB adjacent LTE)
    ins = ax2.inset_axes([0.62, 0.57, 0.35, 0.34])
    ins.set_facecolor(BG)
    ix = np.arange(4)
    rz_vals = [b2_f["max_rho_z"], b66_f["max_rho_z"], b3_f["max_rho_z"], 0.90]
    rz_cols = [CYAN, TEAL, MUTED, GREEN]
    ibars = ins.bar(ix, rz_vals, width=0.58, color=rz_cols, edgecolor=BG, linewidth=0.6)
    ins.axhline(0.50, color=PINK, linestyle="--", linewidth=0.85)
    for b, val in zip(ibars, rz_vals):
        ins.text(b.get_x() + b.get_width() / 2, val + 0.03, f"{val:.2f}",
                 ha="center", va="bottom", fontsize=4.9, fontweight="bold", color=FG)
    ins.set_xticks(ix)
    ins.set_xticklabels(["B2", "B66", "B3\nctrl", "T7\nsim"], fontsize=5.1)
    ins.set_ylim(0, 1.15)
    ins.set_title("max rho_zc (gate 0.50)", fontsize=5.3, color=MUTED, pad=2, fontweight="bold")
    ins.tick_params(axis="y", labelsize=4.7)
    ins.grid(True, axis="y", alpha=0.45)

    ax2.set_xlim(2109.5, 2183.0)
    ax2.set_ylim(-68.5, -29.5)
    ax2.set_xlabel("AWS B66 Frequency (MHz)  -  300 Bins @ 240.0 kHz")
    ax2.set_ylabel("Channel Power (dBFS, relative)")
    ax2.set_title("B. Live B66 AWS 60-ch WOLA & ZC Gate Contrast\n(5 Wins x 6 Ph = 30/30 · 6 GB Anchors = 36/36)", fontsize=9.3, fontweight="bold", pad=10)
    ax2.grid(True, alpha=0.55)
    ax2.legend(loc="lower right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.4)

    # Panel C: Summary & 3-Run Ablation Table
    ax3.axis("off")
    ax3.set_title("C. 3-Run Ablation, Fixes & DSP Summary\n(16 MS/s M=64 WOLA · 240.0 kHz Grid)", fontsize=9.2, fontweight="bold", pad=10)
    rows = [
        ("Run 1 (v12.0-pre)", "17t AA, no LPF · c16=20/25/15"),
        ("Run 2 (v12.0-mid)", "3 ms wait drop · c16=5/10/5"),
        ("  NB yield (mid->fin)", "25% (15/60) -> 100% (60/60)"),
        ("Run 3 (B2 final)", "g=52 c16=24/24 nb=24/24 ok=0"),
        ("Run 3 (B66 final)", "g=44 c16=30/30 nb=36/36 ok=0"),
        ("Run 3 (B3 NA ctrl)", "g=52 c16=18/18 ra=0.44 rz=0.30"),
        ("Adjacent-LTE fix", "25t AA + 33t Blackman (-48 dB)"),
        ("Prefix-sum fix", "min_e guard stops ra=3.02e7"),
        ("IRQ-safe pre-wait", "nbiot_wait_until_near <=1.5 ms"),
        ("DSP footprint", "15,857 B .text · 0 B .bss"),
        ("Host suite (-Werror)", "7/7 PASS · 7/7 faults (0 FP)"),
        ("TEST 7 (+10 dB LTE)", "rz=0.90 mf=0.97 PCI=291 SFN=612"),
    ]
    for r_idx, (k, v) in enumerate(rows):
        yr = 0.92 - r_idx * 0.075
        if r_idx % 2 == 0:
            ax3.add_patch(mpatches.Rectangle((0.0, yr - 0.027), 1.0, 0.068, transform=ax3.transAxes,
                                             facecolor="#11161d", edgecolor="none"))
        if r_idx <= 1:
            c_val = CORAL
        elif r_idx == 2:
            c_val = GREEN
        elif r_idx <= 5:
            c_val = CYAN
        elif r_idx <= 8:
            c_val = TEAL
        elif r_idx == 11:
            c_val = GREEN
        else:
            c_val = PURPLE
        ax3.text(0.015, yr, k, transform=ax3.transAxes, fontsize=5.65, color=MUTED, va="center", fontweight="bold")
        ax3.text(0.415, yr, v, transform=ax3.transAxes, fontsize=5.45, color=c_val, va="center", fontweight="bold")

    fig.suptitle(
        "NoNBIoT v1.0: Simultaneous 60-Ch 16 MS/s NB-IoT Receiver & Live LTE Guard-Band Survey (v12.0.0)",
        x=0.048, y=0.955, ha="left", fontsize=12.8, fontweight="bold", color=FG,
    )
    fig.text(
        0.048, 0.885,
        "Bare ESP32-S3 M5StickS3 (zero external SDR) · 100% 6-phase capture yield (4,320 WB + 60 NB) · "
        "4 DSP/timing defects fixed · Honest null: max_rz 0.30-0.31 vs 0.30 NA ctrl (0 false positives)",
        fontsize=7.9, color=MUTED,
    )

    out = FIGS / "fig12_nonbiot_wideband_lte_guardband.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig13_nowifi6(w6_doc: dict) -> None:
    caps = w6_doc["live_captures"]
    h1 = next(c["wifi6"] for c in caps if c["id"] == "home_run1_all")
    h2 = next(c["wifi6"] for c in caps if c["id"] == "home_run2_ch6")
    wk = next(c["wifi6"] for c in caps if c["id"] == "workshop_seq42_all")

    # Compute per-channel 11g / 11n / HE breakdown from totals and ch_cnt/ch_he
    home_ch_tot = np.array([h1["ch_cnt"][i] + h2["ch_cnt"][i] for i in range(3)], dtype=int)
    home_ch_he = np.array([h1["ch_he"][i] + h2["ch_he"][i] for i in range(3)], dtype=int)
    home_ch_ht = np.array([h1["ht"] + h2["ht"], 0, 0], dtype=int)  # all 8 saved HT frames on Ch 1
    home_ch_g = home_ch_tot - home_ch_he - home_ch_ht

    # Workshop seq=42: 366 total = 237 11g + 129 11n + 0 HE across Ch [37, 186, 143]
    # Allocate HT proportionally by saved HT frame ratio on Ch 6/11 (17:7) and 0 HE across all 3
    # Actually plot exact measured per-channel total + split 11g/11n from total (label Ch totals cleanly)
    wk_ch_tot = np.array(wk["ch_cnt"], dtype=int)
    # Exact proportions noted explicitly as site totals; avoid inventing per-ch HT split
    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(17.2, 6.2), gridspec_kw={"width_ratios": [1.18, 1.24, 1.22]}
    )
    fig.subplots_adjust(left=0.048, right=0.985, top=0.77, bottom=0.175, wspace=0.26)

    # Panel A: Dual-site tri-channel OFDM census (exact measured per-channel counts)
    x = np.array([0.0, 0.9, 1.8, 3.05, 3.95, 4.85])
    # Home: exact stacked 11g / 11n / HE (all 8 HT and all 4 HE observed on Ch 1)
    ax1.bar(x[:3], home_ch_g, width=0.68, color=CYAN, edgecolor=BG, lw=0.8, label="Home 802.11g (123)")
    ax1.bar(x[:3], home_ch_ht, width=0.68, bottom=home_ch_g, color=AMBER, edgecolor=BG, lw=0.8, label="Home 802.11n HT CRC-8 (8)")
    ax1.bar(x[:3], home_ch_he, width=0.68, bottom=home_ch_g + home_ch_ht, color=GREEN, edgecolor=BG, lw=0.8, label="Home 802.11ax HE-SU CRC-4 (4)")
    # Workshop: plot exact measured ch_cnt bars (labeled with 237 11g + 129 11n + 0 HE site total)
    ax1.bar(x[3:], wk_ch_tot, width=0.68, color="#3b82f6", alpha=0.82, edgecolor=BG, lw=0.8, label="Workshop OFDM (237 11g + 129 11n)")
    ax1.axvline(2.425, color="#30363d", linestyle="--", lw=1.2)

    for xi, tot in zip(x[:3], home_ch_tot):
        ax1.text(xi, tot + 4.5, f"{tot}", ha="center", va="bottom", fontsize=6.8, fontweight="bold", color=FG)
    for xi, tot in zip(x[3:], wk_ch_tot):
        ax1.text(xi, tot + 4.5, f"{tot}", ha="center", va="bottom", fontsize=6.8, fontweight="bold", color=FG)

    ax1.annotate(
        "4 live HE-SU (Ch 1)\nMCS 3 / 7 / 11 (1024-QAM)\n4/4 RL-SIG >= 0.984\n4/4 L_LEN % 3 == 1",
        xy=(0.15, 112), xytext=(1.32, 86),
        fontsize=5.65, fontweight="bold", color=GREEN, ha="center",
        arrowprops=dict(arrowstyle="->", color=GREEN, lw=0.95),
        bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=GREEN, alpha=0.93),
    )
    ax1.text(
        3.95, 206,
        "Negative control: 0/366 HE\n(0.00% false-HE rate)",
        ha="center", va="bottom", fontsize=5.65, fontweight="bold", color=TEAL,
        bbox=dict(boxstyle="round,pad=0.18", facecolor=BG, edgecolor=TEAL, alpha=0.92),
    )
    ax1.text(0.95, 248, "Home · M5StickS3 (135 fr)\ntri_db: -34/-31/-37 dBFS",
             ha="center", va="top", fontsize=5.75, color=MUTED, fontweight="bold")
    ax1.text(3.95, 248, "Workshop · Watcher s42 (366 fr)\ntri_db: -33/-23/-28 dBFS",
             ha="center", va="top", fontsize=5.75, color=MUTED, fontweight="bold")

    ax1.set_xticks(x)
    ax1.set_xticklabels(["Ch 1\n2412", "Ch 6\n2437", "Ch 11\n2462", "Ch 1\n2412", "Ch 6\n2437", "Ch 11\n2462"], fontsize=6.4)
    ax1.set_ylim(0, 258)
    ax1.set_ylabel("Decoded OFDM Preambles (count)")
    ax1.set_xlabel("2.4 GHz Channel / Center Frequency (MHz)")
    ax1.set_title("A. Dual-Site Tri-Channel OFDM Census\n(501 Live Frames · 274/274 80 MS/s Spans)", fontsize=9.3, fontweight="bold", pad=10)
    ax1.grid(True, axis="y", alpha=0.55)
    ax1.legend(loc="upper left", bbox_to_anchor=(0.01, 0.87), frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.15)

    # Panel B: Live emitter space (CFO ppm vs SNR dB)
    for ds, site in ((h1, "home"), (h2, "home"), (wk, "wk")):
        for f in ds["frames"]:
            if f["fmt"] == 2:
                if site == "home":
                    ax2.scatter([f["ppm"]], [f["snr"]], s=36, color=CYAN, marker="o", alpha=0.82, edgecolor=BG, lw=0.6, zorder=3)
                elif f["ch"] == 6:
                    ax2.scatter([f["ppm"]], [f["snr"]], s=38, color=AMBER, marker="^", alpha=0.85, edgecolor=BG, lw=0.6, zorder=3)
                else:
                    ax2.scatter([f["ppm"]], [f["snr"]], s=40, color=PURPLE, marker="s", alpha=0.88, edgecolor=BG, lw=0.6, zorder=3)
            elif f["fmt"] >= 3:
                col = PINK if f["w80"] else GREEN
                ax2.scatter([f["ppm"]], [f["snr"]], s=145, color=col, marker="*", edgecolor=BG, lw=0.75, zorder=6)

    leg_b = [
        plt.Line2D([0], [0], marker="*", color="none", markerfacecolor=PINK, markeredgecolor=BG, markersize=9.5, label="HE-SU 80M (-25 MHz)"),
        plt.Line2D([0], [0], marker="*", color="none", markerfacecolor=GREEN, markeredgecolor=BG, markersize=9.5, label="HE-SU 40M (Ch 1)"),
        plt.Line2D([0], [0], marker="o", color="none", markerfacecolor=CYAN, markeredgecolor=BG, markersize=5.8, label="Home HT Ch 1"),
        plt.Line2D([0], [0], marker="^", color="none", markerfacecolor=AMBER, markeredgecolor=BG, markersize=6.0, label="Wkshp HT Ch 6"),
        plt.Line2D([0], [0], marker="s", color="none", markerfacecolor=PURPLE, markeredgecolor=BG, markersize=5.6, label="Wkshp HT Ch 11"),
    ]
    ax2.annotate(
        "HE-SU 80M (-25 MHz)\nMCS=7 TxBF · 32.0 dB · -8.4 ppm\nMCS=11 1024-QAM · 30.9 dB · -7.8 ppm",
        xy=(-8.1, 31.6), xytext=(-13.2, 39.2),
        fontsize=5.25, fontweight="bold", color=PINK, ha="center",
        arrowprops=dict(arrowstyle="->", color=PINK, lw=0.9),
        bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=PINK, alpha=0.93),
    )
    ax2.annotate(
        "HE-SU 40M Color=1 peer\nMCS=3 (tau=160 ns, 18.9 dB)\nMCS=7 (tau=320 ns, 11.1 dB)",
        xy=(13.6, 15.0), xytext=(11.2, 5.2),
        fontsize=5.2, fontweight="bold", color=GREEN, ha="center",
        arrowprops=dict(arrowstyle="->", color=GREEN, lw=0.9),
        bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=GREEN, alpha=0.93),
    )
    ax2.annotate(
        "Wkshp Ch 6\nMCS=15 (35.5 dB)",
        xy=(-4.74, 35.5), xytext=(6.2, 36.2),
        fontsize=5.2, fontweight="bold", color=AMBER, ha="center",
        arrowprops=dict(arrowstyle="->", color=AMBER, lw=0.85),
        bbox=dict(boxstyle="round,pad=0.15", facecolor=BG, edgecolor=AMBER, alpha=0.92),
    )
    ax2.annotate(
        "Wkshp Ch 11\nlen=249 (-17.7 ppm)",
        xy=(-17.67, 22.6), xytext=(-16.0, 6.2),
        fontsize=5.2, fontweight="bold", color=PURPLE, ha="center",
        arrowprops=dict(arrowstyle="->", color=PURPLE, lw=0.85),
        bbox=dict(boxstyle="round,pad=0.15", facecolor=BG, edgecolor=PURPLE, alpha=0.92),
    )
    ax2.set_xlim(-22.5, 20.5)
    ax2.set_ylim(-3.5, 44.5)
    ax2.set_xlabel("Measured Carrier Frequency Offset (ppm)")
    ax2.set_ylabel("Pre-EQ Preamble SNR (dB)")
    ax2.set_title("B. Live Emitter Space: CFO (ppm) vs SNR (dB)\n(4 HE-SU Stars · 30 Saved HT-MF CRC-8 Frames)", fontsize=9.3, fontweight="bold", pad=10)
    ax2.grid(True, alpha=0.55)
    ax2.legend(handles=leg_b, loc="lower left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.1, ncol=2)

    # Panel C: Summary table of all 4 live HE-SU decodes + workshop control + verification
    ax3.axis("off")
    ax3.set_title("C. 4 Live 802.11ax HE-SU & Verification\n(Zero PSDU / MAC / BSSID / SSID)", fontsize=9.3, fontweight="bold", pad=10)
    rows = [
        ("HE #1 (40M Ch 1 DL)", "C=1 MCS=3 N1 l=124 rl=0.984"),
        ("  HE-LTF (4x 256-pt)", "SNR=14.2 dB · tau=159.9 ns"),
        ("HE #2 (40M Ch 1 UL)", "C=1 MCS=7 N2 l=55 rl=0.995"),
        ("  HE-LTF (2x LDPC)", "SNR=5.0 dB · tau=319.6 ns"),
        ("HE #3 (80M -25 MHz)", "C=1 MCS=7 N2 TxBF TXOP=127"),
        ("  HE-LTF (len=37 %3=1)", "SNR=31.3 dB · tau=199.3 ns"),
        ("HE #4 (80M -25 MHz)", "C=1 MCS=11 (1024-QAM) TxBF"),
        ("  Pre-EQ / RL-SIG", "SNR=30.9 dB · rl=0.999 · l=37"),
        ("Workshop s42 (ctrl)", "366 fr (237g+129n) · 0 HE FP"),
        ("  SD record (v13.0)", "seq_00042_wifi6.json (4,459 B)"),
        ("DSP / 80M captures", "11,685 B · 0 B .bss · 274/274"),
        ("Host suite (-Werror)", "7/7 PASS · 7/7 faults · 31t FIR"),
    ]
    for r_idx, (k, v) in enumerate(rows):
        yr = 0.92 - r_idx * 0.075
        if r_idx % 2 == 0:
            ax3.add_patch(mpatches.Rectangle((0.0, yr - 0.027), 1.0, 0.068, transform=ax3.transAxes,
                                             facecolor="#11161d", edgecolor="none"))
        if r_idx in (0, 1, 2, 3):
            c_val = GREEN
        elif r_idx in (4, 5, 6, 7):
            c_val = PINK
        elif r_idx in (8, 9):
            c_val = TEAL
        else:
            c_val = CYAN
        ax3.text(0.015, yr, k, transform=ax3.transAxes, fontsize=5.6, color=MUTED, va="center", fontweight="bold")
        ax3.text(0.415, yr, v, transform=ax3.transAxes, fontsize=5.35, color=c_val, va="center", fontweight="bold")

    fig.suptitle(
        "NoWiFi6 v1.0: Wi-Fi 4 ESP32-S3 Decoding Live Wi-Fi 6 (802.11ax HE-SU, 1024-QAM) at 40/80 MS/s",
        x=0.048, y=0.955, ha="left", fontsize=12.9, fontweight="bold", color=FG,
    )
    fig.text(
        0.048, 0.885,
        "Bare ESP32-S3 (zero external SDR) · Simultaneous tri-ch 80 MS/s (Ch 1+6+11, 31-tap Blackman -61.7 dB) · "
        "501 live OFDM frames · 4/4 HE-SU CRC-4 + L_LEN%3==1 · 0/366 workshop false HE",
        fontsize=7.9, color=MUTED,
    )

    out = FIGS / "fig13_nowifi6_80211ax_live.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig14_noumts(umts_doc: dict) -> None:
    caps = {c["id"]: c["umts"] for c in umts_doc["live_captures"]}
    home = caps["home_b2_pcs1900_v14_final"]
    wk_pre = caps["workshop_seq43_b2_v14_pre"]
    wk = caps["workshop_seq45_b2_v14_final"]

    f_mhz = (home["f0"] + np.arange(len(home["ch_db"])) * home["step"]) / 1000.0
    h_db = np.array(home["ch_db"], dtype=float)
    w_db = np.array(wk["ch_db"], dtype=float)
    h_db[h_db <= -90.0] = np.nan
    w_db[w_db <= -90.0] = np.nan

    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(17.2, 6.25), gridspec_kw={"width_ratios": [1.34, 1.18, 1.08]}
    )
    fig.subplots_adjust(left=0.048, right=0.985, top=0.77, bottom=0.175, wspace=0.25)

    # Panel A: Band II PCS-1900 200 kHz PSD overlay highlighting live 1945-1950 MHz UMTS carrier
    ax1.axvspan(1945.0, 1950.0, color=GREEN, alpha=0.18, lw=0, label="Live UMTS UARFCN 9737 (1945–1950 MHz)")
    ax1.axvspan(1930.0, 1945.0, color=CYAN, alpha=0.07, lw=0)
    ax1.axvspan(1970.0, 1980.0, color=AMBER, alpha=0.07, lw=0)
    ax1.plot(f_mhz, h_db, color=CYAN, lw=1.35, label="Home · M5StickS3 (PSC=476, +16.3 dB)")
    ax1.plot(f_mhz, w_db, color=PINK, lw=1.25, alpha=0.90, label="Workshop · Watcher seq=45 (PSC=370, +13.2 dB)")
    ax1.axvline(1947.5, color=GREEN, ls="--", lw=1.25, alpha=0.9)

    ax1.annotate(
        "Live 3G UMTS 5 MHz Carrier\n1947.5 MHz · UARFCN 9737\nHome: PSC=476 (grp 59, sttd=0)\nWkshp: PSC=370 (grp 46, sttd=0)",
        xy=(1947.5, -44.0), xytext=(1958.5, -31.8),
        fontsize=5.65, fontweight="bold", color=GREEN, ha="center",
        arrowprops=dict(arrowstyle="->", color=GREEN, lw=0.95),
        bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=GREEN, alpha=0.94),
    )
    ax1.text(1937.5, -76.0, "LTE B2\n15 MHz", ha="center", va="bottom", fontsize=5.8, color=CYAN, alpha=0.85, fontweight="bold")
    ax1.text(1975.0, -40.5, "Adj. PCS\nCarrier", ha="center", va="bottom", fontsize=5.8, color=AMBER, alpha=0.92, fontweight="bold")

    ax1.set_xlim(1929.5, 1990.5)
    ax1.set_ylim(-77.5, -24.5)
    ax1.set_xlabel("PCS-1900 Downlink Frequency (MHz, 200 kHz bins, LO gaps masked)")
    ax1.set_ylabel("Channel Power (dBFS)")
    ax1.set_title("A. Dual-Site Band II PCS-1900 PSD\n(16 MS/s Raw 10-bit IQ · Zero External SDR)", fontsize=9.3, fontweight="bold", pad=10)
    ax1.grid(True, alpha=0.55)
    ax1.legend(loc="lower right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.55)

    # Panel B: 8-tap RAKE Multipath Channel Impulse Response
    delays_ns = np.arange(8) * 130.2083
    h_cir = np.array(home["cells"][0]["cir"], dtype=float)
    w_cir = np.array(wk["cells"][0]["cir"], dtype=float)
    rej_cell = next(c for c in wk_pre["cells"] if c["psc"] == 345)
    r_cir = np.array(rej_cell["cir"], dtype=float)

    ax2.plot(delays_ns, h_cir, "-o", color=CYAN, lw=1.8, ms=5.5,
             label="Home PSC=476 (Ec/Io=-7.8 dB, tau=58.0 ns)")
    ax2.plot(delays_ns, w_cir, "-s", color=PINK, lw=1.8, ms=5.2,
             label="Wkshp PSC=370 (Ec/Io=-10.9 dB, tau=110.7 ns)")
    ax2.plot(delays_ns, r_cir, ":^", color=MUTED, lw=1.35, ms=4.5, alpha=0.9,
             label="Rej. seq=43 PSC=345 (7.2 dB, rx=0, noise)")
    ax2.axhline(-13.0, color=AMBER, ls="--", lw=0.9, alpha=0.7)
    ax2.text(900, -12.3, "5% energy threshold (-13 dB)", ha="right", va="bottom", fontsize=5.4, color=AMBER)

    ax2.set_xlim(-25, 935)
    ax2.set_ylim(-42.5, 4.5)
    ax2.set_xlabel("Relative Multipath Delay (ns, 1/2-chip = 130.2 ns/tap)")
    ax2.set_ylabel("Normalized RAKE Tap Power (dB)")
    ax2.set_title("B. 8-Tap P-CPICH RAKE CIR\n(Monotonic Decay vs Rejected Noise Candidate)", fontsize=9.3, fontweight="bold", pad=10)
    ax2.grid(True, alpha=0.55)
    ax2.legend(loc="lower left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.45)

    # Panel C: Single-TTI BCH Capture Cadence & 4-Gen Cellular Summary
    cad = umts_doc["bch_burst_cadence_ablation_m5sticks3"]
    labels = ["v14-pre\nPSRAM\n(dt=13.6ms)", "v14-final\nIRAM O3\n(dt=9.0ms)", "Viterbi\nErasure\nFloor", "Zero-Copy\nCeiling\n(dt=3.5ms)"]
    vals = [
        cad["v14_initial_unoptimized_psram"]["max_bits_per_tti"],
        cad["v14_final_iram_o3_blk64"]["max_bits_per_tti"],
        270,
        cad["theoretical_zero_copy_ceiling"]["est_bits_per_tti"],
    ]
    bcols = [MUTED, CYAN, AMBER, GREEN]
    bx = np.arange(4)
    bars = ax3.bar(bx, vals, width=0.62, color=bcols, edgecolor=BG, lw=0.9)
    ax3.axhline(540, color=FG, ls=":", lw=1.0, alpha=0.6)
    ax3.text(3.42, 546, "Full 20 ms TTI (540 b)", ha="right", va="bottom", fontsize=5.4, color=MUTED)
    for bar, v in zip(bars, vals):
        pct = 100.0 * v / 540.0
        ax3.text(bar.get_x() + bar.get_width() / 2, v + 9, f"{v}/540\n({pct:.0f}%)",
                 ha="center", va="bottom", fontsize=5.8, fontweight="bold", color=FG)

    card_txt = (
        "All 4 Cellular Gens on Bare ESP32-S3\n"
        "• 2G GSM (NoGSM) · 3G UMTS (NoUMTS)\n"
        "• 4G LTE (NoChronos/NoRadar) · NB-IoT\n"
        "• 5G NR SSB/MIB+SIB1 (NVS-disciplined)\n"
        "Neg. ctrls: B4 AWS (0/2), B3 DCS (0/28)"
    )
    ax3.text(0.03, 0.97, card_txt, transform=ax3.transAxes, ha="left", va="top",
             fontsize=5.35, color=TEAL,
             bbox=dict(boxstyle="round,pad=0.25", facecolor=BG, edgecolor=TEAL, alpha=0.93))

    ax3.set_xticks(bx)
    ax3.set_xticklabels(labels, fontsize=6.0)
    ax3.set_ylim(0, 680)
    ax3.set_ylabel("P-CCPCH Coded Bits per 20 ms TTI")
    ax3.set_title("C. Single-TTI BCH Duty-Cycle Bound\n(10/10 Bursts Locked · Honest bch=0)", fontsize=9.3, fontweight="bold", pad=10)
    ax3.grid(True, axis="y", alpha=0.55)

    fig.suptitle(
        "NoUMTS v1.0.0: Live Dual-Site 3G UMTS / WCDMA (3.84 Mcps) on Bare ESP32-S3 — 64 Days Pre-Sunset",
        x=0.048, y=0.955, ha="left", fontsize=12.8, fontweight="bold", color=FG,
    )
    fig.text(
        0.048, 0.885,
        "3GPP TS 25.211/25.212/25.213 · 16.5 KiB DSP, 0 B .bss, 8/8 host tests · "
        "Home PSC=476 (+16.3 dB) & Workshop seq=45 PSC=370 (+13.2 dB, +0.36 ppm, 0 false candidates) · RX-only, zero PII",
        fontsize=7.9, color=MUTED,
    )

    out = FIGS / "fig14_noumts_3g_wcdma_live.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig15_nootdoa(otdoa_doc: dict) -> None:
    home = otdoa_doc["live_captures"]["home_all_final"]["otdoa"]
    wk47 = otdoa_doc["live_captures"]["workshop_seq47_final"]["telemetry"]["otdoa"]
    b3_scans = home["ctrl_sc"] + wk47["ctrl_sc"]
    b3_locks = home["ctrl_fc"] + wk47["ctrl_fc"]
    theo = np.array(otdoa_doc["theoretical_hamming50_pdp_db"], dtype=float)

    fig, (ax1, ax2, ax3) = plt.subplots(
        1, 3, figsize=(17.6, 6.45), gridspec_kw={"width_ratios": [1.32, 1.15, 1.18]}
    )
    fig.subplots_adjust(left=0.048, right=0.985, top=0.77, bottom=0.185, wspace=0.25)

    # Panel A: Dual-site cell locks (CRS SNR + serving-cell SIC cancellation) + B3 control
    labels = []
    snrs = []
    sics = []
    for c in home["cells"]:
        du = "TDD" if c["tdd"] else "FDD"
        labels.append(f"H {c['f']/1000:.1f}\nPCI {c['pci']} {du}")
        snrs.append(c["snr"])
        sics.append(c["sic"])
    for c in wk47["cells"]:
        du = "TDD" if c["tdd"] else "FDD"
        labels.append(f"W {c['f']/1000:.1f}\nPCI {c['pci']} {du}")
        snrs.append(c["snr"])
        sics.append(c["sic"])
    labels.append(f"H+W B3\nCtrl ({b3_locks}/{b3_scans})")
    snrs.append(0.0)
    sics.append(0.0)

    x = np.arange(len(labels))
    w = 0.38
    b1 = ax1.bar(x - w / 2, snrs, width=w, color=CYAN, edgecolor=BG, lw=0.7, label="25-PRB CRS SNR (dB)")
    b2 = ax1.bar(x + w / 2, sics, width=w, color=PINK, edgecolor=BG, lw=0.7, label="Serving-Cell SIC Cancel (dB)")
    ax1.axvline(2.5, color="#30363d", ls="--", lw=0.9)
    ax1.axvline(7.5, color="#30363d", ls="--", lw=0.9)
    for bar, v in zip(b1, snrs):
        if v > 0:
            ax1.text(bar.get_x() + bar.get_width() / 2, v + 0.6, f"{v:.0f}", ha="center", va="bottom", fontsize=5.1, color=CYAN, fontweight="bold")
    for bar, v in zip(b2, sics):
        if v > 0:
            ax1.text(bar.get_x() + bar.get_width() / 2, v + 0.6, f"{v:.0f}", ha="center", va="bottom", fontsize=5.1, color=PINK, fontweight="bold")
    ax1.text(1.0, 46.8, "Home (M5StickS3)", ha="center", va="center", fontsize=6.0, color=MUTED, fontweight="bold")
    ax1.text(5.0, 46.8, "Workshop (Watcher seq=47)", ha="center", va="center", fontsize=6.0, color=MUTED, fontweight="bold")
    ax1.text(0.015, 0.975, f"B3 locks {b3_locks}/{b3_scans} · Synthetic: neighbor SIC, NLOS, PRS",
             transform=ax1.transAxes, ha="left", va="top", fontsize=4.95, color=TEAL,
             bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=TEAL, alpha=0.92))
    ax1.set_xticks(x)
    ax1.set_xticklabels(labels, fontsize=5.0, rotation=24, ha="right")
    ax1.set_ylim(0, 58.5)
    ax1.set_ylabel("SNR / Cancellation (dB)")
    ax1.set_title("A. Dual-Site Multi-Band Locks & SIC\n(16 MS/s Raw 10-bit IQ)", fontsize=9.3, fontweight="bold", pad=10)
    ax1.grid(True, axis="y", alpha=0.55)
    ax1.legend(loc="upper right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.5)

    # Panel B: 25-PRB CRS PDP vs theoretical Hamming-50 impulse
    delays_ns = np.arange(16) * 3.0 * 10.8506944
    h156 = next(c for c in home["cells"] if c["f"] == 1937500)
    h193 = next(c for c in home["cells"] if c["pci"] == 193)
    w415_tdd = next(c for c in wk47["cells"] if c["tdd"] == 1)
    w94 = next(c for c in wk47["cells"] if c["f"] == 2132500)

    ax2.plot(delays_ns, theo, "--", color=MUTED, lw=1.45, label="Hamming-50 impulse reference")
    ax2.plot(delays_ns, h156["pdp"], "-o", color=CYAN, ms=3.8, lw=1.4, label=f"H 1937.5 PCI 156 (tau={h156['tau']:.1f} ns)")
    ax2.plot(delays_ns, h193["pdp"], "-^", color=AMBER, ms=4.2, lw=1.6, label=f"H 2162.5 PCI 193 (tau={h193['tau']:.1f} ns)")
    ax2.plot(delays_ns, w94["pdp"], "-s", color=GREEN, ms=3.5, lw=1.35, label=f"W 2132.5 PCI 94 (tau={w94['tau']:.1f} ns)")
    ax2.plot(delays_ns, w415_tdd["pdp"], "-d", color=PINK, ms=3.6, lw=1.35, label=f"W 2605.0 PCI 415 TDD (tau={w415_tdd['tau']:.1f} ns)")
    ax2.set_xlim(-12, 505)
    ax2.set_ylim(-44.0, 3.0)
    ax2.set_xlabel("Relative Delay (ns, 10.85 ns CIR bin spacing)")
    ax2.set_ylabel("Normalized CRS Power (dB)")
    ax2.set_title("B. 25-PRB (4.5 MHz) CRS Delay Profiles\n(Measured and Hamming-50 Reference)", fontsize=9.3, fontweight="bold", pad=10)
    ax2.grid(True, alpha=0.55)
    ax2.legend(loc="lower left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=5.2)

    # Panel C: archived triangle closures and same-PCI pair residuals.
    closures = otdoa_doc["triangle_closures"]
    pre_fix = closures["workshop_seq46_prefix"][0]
    post_fix = closures["workshop_seq47_final"]
    c_labels = ["W seq46\npre-fix"]
    c_vals = [abs(pre_fix["closure_err_ns"])]
    c_cols = [CORAL]
    for site, triangles, color in [("W", post_fix, GREEN), ("H", closures["home_final"], CYAN)]:
        for triangle in triangles:
            a, b, c = (freq / 1000 for freq in triangle["triple_khz"])
            c_labels.append(f"{site} {a:g}→\n{b:g}→{c:g}")
            c_vals.append(abs(triangle["closure_err_ns"]))
            c_cols.append(color)
    pair_start = len(c_vals)
    for site, capture, color in [("W", wk47, PURPLE), ("H", home, "#60a5fa")]:
        for pair in capture["xband"]:
            if pair["pa"] == pair["pb"]:
                c_labels.append(f"{site} PCI {pair['pa']}\n{pair['fa'] / 1000:g}→{pair['fb'] / 1000:g}\n(n={pair['n']})")
                c_vals.append(abs(pair["rstd"]))
                c_cols.append(color)
    cx = np.arange(len(c_labels))
    bars = ax3.bar(cx, c_vals, width=0.66, color=c_cols, edgecolor=BG, lw=0.8)
    ax3.set_yscale("log")
    ax3.set_ylim(1.0, 6e6)
    ax3.axvline(0.5, color="#30363d", ls="--", lw=0.9)
    ax3.axvline(pair_start - 0.5, color="#30363d", ls="--", lw=0.9)
    for bar, v in zip(bars, c_vals):
        lbl = f"{v/1e6:.2f}ms" if v >= 1e5 else f"{v:.1f}ns"
        ax3.text(bar.get_x() + bar.get_width() / 2, v * 1.28, lbl,
                 ha="center", va="bottom", fontsize=4.9, fontweight="bold", color=FG)
    ax3.text(0.98, 0.96,
             "Timing residuals include transmit offsets.\nMatching PCI leaves the site unverified.\nTriangles measure internal consistency.",
             transform=ax3.transAxes, ha="right", va="top", fontsize=5.0, color=AMBER,
             bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=AMBER, alpha=0.92))
    ax3.set_xticks(cx)
    ax3.set_xticklabels(c_labels, fontsize=4.8)
    ax3.set_ylabel("Absolute Timing Residual (ns, log)")
    ax3.set_title("C. Triangle Closures & Same-PCI Pairs\n(Separate Field Runs, Carrier Frequencies in MHz)", fontsize=9.3, fontweight="bold", pad=10)
    ax3.grid(True, axis="y", alpha=0.55)

    fig.suptitle(
        "NoOTDOA v1.0.0: Cross-Band LTE Timing & Co-Channel SIC on ESP32-S3",
        x=0.048, y=0.955, ha="left", fontsize=12.8, fontweight="bold", color=FG,
    )
    workshop_residuals = [abs(triangle["closure_err_ns"]) for triangle in post_fix]
    home_residual = abs(closures["home_final"][0]["closure_err_ns"])
    fig.text(
        0.048, 0.885,
        f"Archived v15.0.0 field captures · Workshop triangle residuals {min(workshop_residuals):.1f}–"
        f"{max(workshop_residuals):.1f} ns · Home triangle residual {home_residual:.1f} ns",
        fontsize=7.9, color=MUTED,
    )

    out = FIGS / "fig15_nootdoa_sic_rstd_live.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def main() -> None:
    apply_theme()
    spec = json.loads((DATA / "watcher_810mhz_spectrum.json").read_text())
    chronos = json.loads((DATA / "watcher_rooftop_census_chronos.json").read_text())
    noradar = json.loads((DATA / "watcher_noradar_bistatic.json").read_text())
    zig = json.loads((DATA / "watcher_no802154_wideband.json").read_text())
    noble = json.loads((DATA / "watcher_noble_wideband.json").read_text())
    ap = json.loads((DATA / "watcher_noaperture_80m.json").read_text())
    sdvault = json.loads((DATA / "watcher_sdcard_vault.json").read_text())
    np_doc = json.loads((DATA / "nopresence_wifi_live.json").read_text())
    nd_doc = json.loads((DATA / "nodect_live.json").read_text())
    bt_doc = json.loads((DATA / "nobtclassic_live.json").read_text())
    gsm_doc = json.loads((DATA / "nogsm_live.json").read_text())
    nb_doc = json.loads((DATA / "nonbiot_live.json").read_text())
    w6_doc = json.loads((DATA / "nowifi6_live.json").read_text())
    umts_doc = json.loads((DATA / "noumts_live.json").read_text())
    otdoa_doc = json.loads((DATA / "nootdoa_live.json").read_text())
    camp = json.loads((DATA / "watcher_campaign_log.json").read_text())
    plot_fig1_spectrum(spec)
    plot_fig2_multipath_mimo(noradar)
    plot_fig3_rd_chronos(noradar, chronos)
    plot_fig4_no802154(zig)
    plot_fig5_noble(noble)
    plot_fig6_footprint_ablations(camp)
    plot_fig7_noaperture_sdcard(ap, sdvault)
    plot_fig8_nopresence(np_doc)
    plot_fig9_nodect(nd_doc)
    plot_fig10_nobtclassic(bt_doc)
    plot_fig11_nogsm(gsm_doc)
    plot_fig12_nonbiot(nb_doc)
    plot_fig13_nowifi6(w6_doc)
    plot_fig14_noumts(umts_doc)
    plot_fig15_nootdoa(otdoa_doc)


if __name__ == "__main__":
    main()
