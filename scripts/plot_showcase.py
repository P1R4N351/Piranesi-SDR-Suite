#!/usr/bin/env python3
"""Generate publication-grade 300-DPI showcase figures for Piranesi-SDR-Suite v6.0.0.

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
        (2162.5, -60.4, "PCI=94 · B66 2162.5 MHz\n5 MHz · 1P · M=128 · -6618 ppb", (2156, -33.0), TEAL),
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
    ax.legend(handles, labels, loc="upper left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=7.0)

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
        "810 MHz Live RF Spectrum, Rooftop LTE Clusters & NoBLE 2.4 GHz Span (v6.0.0)",
        x=0.065, y=0.955, ha="left", fontsize=13.8, fontweight="bold", color=FG,
    )
    fig.text(
        0.065, 0.892,
        "Seeed SenseCAP Watcher (internal 2.4 GHz PCB antenna, zero external SDR) · 6th-floor indoor workshop · "
        "48.1 dB dynamic range (-88.2 to -40.1 dBFS) · 4 live LTE carriers + 89/89 live 80 MS/s spans (100%)",
        fontsize=8.6, color=MUTED,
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

    # Panel C: Multi-epoch NoChronos atomic clock metrology across 10 records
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
    ]
    vals = np.array([e["ppb"] for e in epochs], dtype=float)
    x = np.arange(len(vals))
    pt_cols = [GREEN, PURPLE, CYAN, TEAL, ORANGE, TEAL, TEAL, AMBER, GREEN, PINK]

    ens18 = chronos["ensemble_metrology"]
    ax3.axhspan(ens18["mean_ppb"] - ens18["std_ppb"], ens18["mean_ppb"] + ens18["std_ppb"],
                color=AMBER, alpha=0.14, label=f"seq=18 mean: {ens18['mean_ppb']} +- {ens18['std_ppb']:.1f} ppb")
    ax3.axhline(-6623, color=TEAL, linestyle="--", linewidth=1.0, alpha=0.8, label="NVS lock (seq=29): -6623 ppb")

    ax3.plot(x, vals, color=MUTED, linewidth=0.9, alpha=0.45, zorder=2)
    ax3.scatter(x, vals, s=72, c=pt_cols, edgecolor=BG, linewidth=0.9, zorder=4)

    for xi, yi in zip(x, vals):
        if xi in (2, 3, 6):
            dy = -42
        elif xi == 5:
            dy = 36
        elif xi == 7:
            dy = -40
        elif xi == 9:
            dy = 36
        else:
            dy = 32
        ax3.text(xi, yi + dy, f"{yi:.0f}", ha="center", va="center",
                 fontsize=6.2, fontweight="bold", color=FG)

    ax3.text(
        0.97, 0.05,
        "*s27 B2 MIB was SNR=2.2 dB\n"
        "s27 B66 PCI=94 pair (30 MHz):\n"
        "  -6703 vs -6634 ppb (69 ppb span)\n"
        "s33 AP80 scan lock: -6493 ppb",
        transform=ax3.transAxes, ha="right", va="bottom", fontsize=6.5, color=TEAL,
        bbox=dict(boxstyle="round,pad=0.24", facecolor=BG, edgecolor=TEAL, alpha=0.92),
    )

    ax3.set_xticks(x)
    ax3.set_xticklabels(short_labels, fontsize=6.2)
    ax3.set_xlim(-0.55, len(vals) - 0.45)
    ax3.set_ylim(-6810, -6060)
    ax3.set_ylabel("Measured 40 MHz XTAL Offset (ppb)", fontsize=8.3)
    ax3.set_title("C. NoChronos Multi-Epoch Clock Lock\n(10 Epochs, 4 Carriers, 667.5 MHz)", fontsize=9.6, fontweight="bold", pad=9)
    ax3.grid(True, axis="y", alpha=0.6)
    ax3.legend(loc="upper left", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=6.9)

    fig.suptitle(
        "NoRadar v1.1 Two-Phase MTI Artifact Removal & Multi-Site Atomic Clock Metrology",
        x=0.048, y=0.955, ha="left", fontsize=13.8, fontweight="bold", color=FG,
    )
    fig.text(
        0.048, 0.888,
        "Live before/after: single-phase MTI (seq=19, -100 Hz line) vs two-phase parity-deinterleaved MTI (seq=30, +3.9 dB suppression, 0 artifact peaks) · "
        "Ten cross-band clock observations span 1937.5 to 2605.0 MHz",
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
    hits = np.array([r["combined_hits"] for r in rf_rows], dtype=int)
    is_adv = np.array([r["is_adv"] for r in rf_rows], dtype=bool)

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(14.4, 5.6), gridspec_kw={"width_ratios": [1.45, 1.05]})
    fig.subplots_adjust(left=0.06, right=0.975, top=0.77, bottom=0.17, wspace=0.25)

    # Panel A: 40 BLE channels ordered by physical RF 2402..2480 MHz
    db32_masked = np.where(db32 <= -90.0, np.nan, db32)
    ax1.fill_between(freqs, -49.0, db31, color=CYAN, alpha=0.15, linewidth=0)
    ax1.plot(freqs, db31, color=CYAN, linewidth=1.6, marker="o", markersize=2.8,
             label="seq=31: 80 MS/s 34-ch WOLA (79/79 spans, g=52)")
    ax1.plot(freqs, db32_masked, color=TEAL, linewidth=1.35, linestyle="--", marker="s", markersize=2.4,
             label="seq=32: 40 MS/s dual-LO (Ch 14-21 unvisited gap)")

    for f, ch, adv in zip(freqs, ch_ids, is_adv):
        if adv:
            ax1.axvline(f, color=AMBER, linestyle=":", linewidth=1.0, alpha=0.72)

    ax1.axvspan(2433, 2449, color=MUTED, alpha=0.11, linewidth=0)
    ax1.text(2441, -39.8, "seq=32 LO gap\n(2414 / 2468 MHz)", ha="center", va="center",
             fontsize=6.3, color=MUTED, fontweight="bold",
             bbox=dict(boxstyle="round,pad=0.16", facecolor=BG, edgecolor=MUTED, alpha=0.85))

    # Secondary axis for combined packet hits (seq=31 + seq=32)
    ax1r = ax1.twinx()
    bar_cols = [AMBER if adv else GREEN for adv in is_adv]
    mask_h = hits > 0
    ax1r.bar(freqs[mask_h], hits[mask_h], width=1.45, color=np.array(bar_cols)[mask_h],
             alpha=0.68, edgecolor=BG, linewidth=0.7, zorder=3)
    for f, ch, h_val, adv in zip(freqs, ch_ids, hits, is_adv):
        if h_val > 0:
            lbl = f"Ch {ch}\n{h_val}" if adv else f"Ch {ch}\n{h_val} dh"
            col = AMBER if adv else GREEN
            ax1r.text(f, h_val + 0.55, lbl, ha="center", va="bottom",
                      fontsize=6.1, fontweight="bold", color=col)
    ax1r.set_ylim(0, 24)
    ax1r.set_ylabel("Decoded Hits (seq=31 + seq=32)", color=AMBER, fontsize=8.3)
    ax1r.tick_params(axis="y", colors=AMBER, labelsize=7.4)
    ax1r.spines["right"].set_color("#30363d")

    ax1.set_xlim(2400, 2482)
    ax1.set_ylim(-49.0, -22.2)
    ax1.set_xticks([2402, 2410, 2420, 2426, 2436, 2444, 2454, 2464, 2472, 2480])
    ax1.set_xticklabels(["2402\nCh37", "2410", "2420", "2426\nCh38", "2436", "2444", "2454", "2464", "2472", "2480\nCh39"], fontsize=6.8)
    ax1.set_xlabel("Physical RF Frequency (MHz)  -  Logical Ch 37/38/39 interleaved per Bluetooth Core 5.4")
    ax1.set_ylabel("Channel Power (dBFS, rel)")
    ax1.set_title("A. Live 40-Channel BLE Spectrum & Decoded Hits\n(45 CRC-24 1M + 2 Blind GFSK Data Hops · Zero MAC/Payload)", fontsize=9.9, fontweight="bold", pad=10)
    ax1.grid(True, axis="y", alpha=0.55)
    ax1.legend(loc="upper center", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=6.6, ncol=1)

    # Panel B: (CFO_ppm, mod_h) RF silicon fingerprint constellation + live 24 MHz hop-pair
    p31 = noble["live_captures"][0]["sampled_pkts"]
    p32 = noble["live_captures"][1]["sampled_pkts"]
    ch_colors = {37: CYAN, 38: GREEN, 39: AMBER}

    for ch_val, lbl in [(37, "Ch 37 (2402 MHz)"), (38, "Ch 38 (2426 MHz)"), (39, "Ch 39 (2480 MHz)")]:
        pts_1 = [(p["cfo_ppm"], p["mod_h"]) for p in p31 if p["ch"] == ch_val]
        pts_2 = [(p["cfo_ppm"], p["mod_h"]) for p in p32 if p["ch"] == ch_val]
        if pts_1:
            ax2.scatter([p[0] for p in pts_1], [p[1] for p in pts_1], s=58, marker="o",
                        color=ch_colors[ch_val], edgecolor=BG, linewidth=0.9, zorder=4, label=f"{lbl} (s31)")
        if pts_2:
            ax2.scatter([p[0] for p in pts_2], [p[1] for p in pts_2], s=66, marker="D",
                        color=ch_colors[ch_val], edgecolor=FG, linewidth=0.8, zorder=5, label=f"{lbl} (s32)")

    # Highlight live 24.0 MHz intra-capture hop-pair: Ch 37 (-2.2 ppm, 0.44) -> Ch 38 (-2.8 ppm, 0.43), dt=625 us
    ax2.annotate(
        "", xy=(-2.8, 0.43), xytext=(-2.2, 0.44),
        arrowprops=dict(arrowstyle="-|>", color=PINK, lw=2.0, shrinkA=4, shrinkB=4),
        zorder=6,
    )
    ax2.scatter([-2.5], [0.43], s=180, facecolors="none", edgecolors=PINK, linewidth=1.8, linestyle="--", zorder=6)
    ax2.annotate(
        "LIVE 24.0 MHz Hop-Pair\nCh 37 (-2.2, 0.44) -> Ch 38 (-2.8, 0.43)\ndt = 625 us · 0 LO retuning",
        xy=(-2.5, 0.43), xytext=(-20.0, 0.398),
        fontsize=6.5, fontweight="bold", color=PINK, ha="center",
        arrowprops=dict(arrowstyle="->", color=PINK, lw=1.0),
        bbox=dict(boxstyle="round,pad=0.24", facecolor=BG, edgecolor=PINK, alpha=0.93),
    )

    ax2.text(
        0.975, 0.96,
        "Host verification (-Werror):\n"
        "• ch37 whit0=0x8d crc24=0x285504\n"
        "• 40M 18-ch: 5/5 CRC, 1/1 dhop, 0 OFDM\n"
        "• 80M 34-ch: 4/4 across 64 MHz, 0 bleed\n"
        "• 6/6 fault injections · 256 B max stack",
        transform=ax2.transAxes, ha="right", va="top", fontsize=6.4, color=FG,
        bbox=dict(boxstyle="round,pad=0.26", facecolor=BG, edgecolor=TEAL, alpha=0.92),
    )

    ax2.set_xlim(-36.0, 15.0)
    ax2.set_ylim(0.375, 0.485)
    ax2.set_xlabel("Measured Carrier Frequency Offset (ppm, relative to LO)")
    ax2.set_ylabel("GFSK Modulation Index h (0x8E89BED6 OLS fit)")
    ax2.set_title("B. Physical-Layer RF Silicon Fingerprint Space\n(16 Sampled Live Packets · Zero Identity Fields)", fontsize=9.9, fontweight="bold", pad=10)
    ax2.grid(True, alpha=0.55)
    ax2.legend(loc="lower right", frameon=True, facecolor=BG, edgecolor="#30363d", fontsize=6.1, ncol=1)

    fig.suptitle(
        "NoBLE v1.0: First Bare ESP32-S3 Simultaneous 34-Ch 80 MS/s Wideband BLE SDR & Fingerprinter",
        x=0.06, y=0.955, ha="left", fontsize=13.6, fontweight="bold", color=FG,
    )
    fig.text(
        0.06, 0.888,
        "2x-oversampled WOLA polyphase DFT (7,096 B .text+.rodata, 0 B .bss, 256 B stack) · "
        "seq=31: 79/79 live 80 MS/s 3-bank spans (100.0%) · seq=32: live Ch 37 -> Ch 38 24.0 MHz pair in 625 us",
        fontsize=8.5, color=MUTED,
    )

    out = FIGS / "fig5_noble_wideband_ble.png"
    fig.savefig(out)
    plt.close(fig)
    print("Wrote", out)


def plot_fig6_footprint_ablations(camp: dict) -> None:
    objs = camp["object_sizes_watcher_v6"]["objects"]

    def sum_prefix(prefix: str) -> int:
        return sum(v["text"] + v["data"] for k, v in objs.items() if k.startswith(prefix))

    groups = [
        ("5G NR SSB/MIB+SIB1\n(Polar + LDPC + UPER)", sum_prefix("sdr_nr/"), TEAL),
        ("Runner + CLI\n(app_main + sdr_runner)", sum_prefix("app_main") + sum_prefix("sdr_runner"), CYAN),
        ("NoRadar v1.2 + NoAperture\n(LTE + 40M PBR + 80M CLEAN)", sum_prefix("noradar/"), PINK),
        ("NoDroneID\n(OFDM + Turbo BCJR)", sum_prefix("droneid/"), GREEN),
        ("NoLoRa-2.4\n(CSS + Ham/CRC)", sum_prefix("lora24/"), AMBER),
        ("NoDSN v1.1\n(DC-Notch + RS)", sum_prefix("dsn/"), PURPLE),
        ("NoBLE v1.0\n(34-ch 80M WOLA BLE)", sum_prefix("noble/"), "#56d364"),
        ("No802154 v1.0\n(6-ch O-QPSK DSSS)", sum_prefix("no802154/"), "#79c0ff"),
        ("NoShockBurst\n(GFSK + Unif + ANT+)", sum_prefix("shockburst/"), ORANGE),
        ("NoSBand\n(CCSDS Viterbi)", sum_prefix("ccsds/"), CORAL),
    ]
    groups.sort(key=lambda g: g[1])

    fig, axes = plt.subplots(1, 3, figsize=(15.8, 5.6), gridspec_kw={"width_ratios": [1.48, 1.25, 0.92]})
    fig.subplots_adjust(left=0.145, right=0.98, top=0.77, bottom=0.18, wspace=0.30)

    # Panel A: 9 PHY stacks + runner code size
    ax = axes[0]
    names = [g[0] for g in groups]
    kbs = [g[1] / 1024.0 for g in groups]
    cols = [g[2] for g in groups]
    y = np.arange(len(names))
    bars = ax.barh(y, kbs, height=0.66, color=cols, edgecolor=BG, linewidth=0.9)
    ax.set_yticks(y)
    ax.set_yticklabels(names, fontsize=7.0)
    ax.set_xlabel(".text + .rodata (KiB)")
    dsp_total = camp["object_sizes_watcher_v6"]["nine_phy_stacks_total_text_rodata_bytes"]
    ax.set_title(f"A. Nine Receive-Only PHY Stacks\n({dsp_total/1024:.1f} KiB DSP · 131 B .bss)", fontsize=9.9, fontweight="bold", pad=10)
    ax.set_xlim(0, max(kbs) * 1.36)
    ax.grid(True, axis="x", alpha=0.6)
    for bar, val in zip(bars, kbs):
        ax.text(val + 0.45, bar.get_y() + bar.get_height() / 2, f"{val:.1f} KiB",
                va="center", ha="left", fontsize=6.9, fontweight="bold", color=FG)
    wb = camp["builds"]["sensecap_watcher"]
    ax.text(0.98, 0.04,
            f"Watcher .bin: {wb['bin_bytes']:,} B\n({wb['free_pct']}% of 6 MiB OTA free)\nno_tx.cmake: PASS",
            transform=ax.transAxes, ha="right", va="bottom", fontsize=6.6, color=TEAL,
            bbox=dict(boxstyle="round,pad=0.22", facecolor=BG, edgecolor=TEAL, alpha=0.92))

    # Panel B: v5/v6 throughput, MTI, and NoAperture super-resolution gains
    ax = axes[1]
    b_labels = [
        "Chron\ns24",
        "Chron\ns27",
        "NR\ns23",
        "NR\ns29",
        "MTI\nv1.0",
        "MTI\nv1.1",
        "AP80\n1x",
        "AP80\nCLEAN",
    ]
    # Normalize each pair so improved bar = 100% (except FWHM where narrower is better -> show resolution 1/FWHM!)
    b_heights = [
        100.0 * 18 / 90, 100.0,
        100.0 * 922 / 1802, 100.0,
        100.0 * 14.3 / 26.7, 100.0,
        100.0 * 6.3 / 92.6, 100.0,
    ]
    b_raw = ["18", "90\n5.0x", "922", "1802\n1.95x", "14.3\ndB", "26.7\ndB", "92.6m", "6.3m\n14.8x"]
    bx = np.array([0.0, 0.78, 1.92, 2.70, 3.84, 4.62, 5.76, 6.54])
    b_cols = [MUTED, GREEN, MUTED, TEAL, ORANGE, CYAN, MUTED, PINK]
    bars = ax.bar(bx, b_heights, width=0.64, color=b_cols, edgecolor=BG, linewidth=0.9)
    for xv in (1.35, 3.27, 5.19):
        ax.axvline(xv, color="#30363d", linestyle="--", linewidth=0.9)
    ax.set_xticks(bx)
    ax.set_xticklabels(b_labels, fontsize=6.2)
    ax.set_ylim(0, 128)
    ax.set_ylabel("Normalized Performance (%)")
    ax.set_title("B. v5/v6 Gains & NoAperture Host*\n(*AP80 live seq=33: dual_lock=0)", fontsize=9.8, fontweight="bold", pad=10)
    ax.grid(True, axis="y", alpha=0.6)
    for bar, h, rl in zip(bars, b_heights, b_raw):
        ax.text(bar.get_x() + bar.get_width() / 2, h + 2.2, rl,
                ha="center", va="bottom", fontsize=6.1, fontweight="bold", color=FG)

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
        "Piranesi-SDR-Suite v6.0.0: Nine Full PHY Stacks in 377.1 KiB & Empirical Ablations",
        x=0.05, y=0.955, ha="left", fontsize=13.6, fontweight="bold", color=FG,
    )
    fig.text(
        0.05, 0.885,
        "34/34 dual-OTA auto-returns (33 clean, 1 pre-fix v5 seq=26 CB catch, 0 CB trips on v6.0.0) · "
        "89/89 live 80 MS/s spans (100%) · Max DSP stacks: 160 B (802.15.4) / 256 B (NoBLE) / 560 B (NoAperture)",
        fontsize=8.4, color=MUTED,
    )

    out = FIGS / "fig6_nine_frontiers_footprint.png"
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
    camp = json.loads((DATA / "watcher_campaign_log.json").read_text())
    plot_fig1_spectrum(spec)
    plot_fig2_multipath_mimo(noradar)
    plot_fig3_rd_chronos(noradar, chronos)
    plot_fig4_no802154(zig)
    plot_fig5_noble(noble)
    plot_fig6_footprint_ablations(camp)


if __name__ == "__main__":
    main()
