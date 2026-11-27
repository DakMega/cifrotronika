#!/usr/bin/env python3
"""TapeTwin End-to-End Loopback Verification Suite for TapeDbVst DSP Engine.

Runs all 5 physical .tapedb packages through the compiled C++ tapedb_process_wav
tool, deconvolves the Farina ESS sweep with TapeTwin's analysis modules, and
generates precision overlay plots comparing Profile vs DSP in a shared coordinate system.
"""

import os
import glob
import json
import subprocess
import numpy as np
import soundfile as sf
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

import sys
sys.path.insert(0, "/Users/user/tape-meas")
from tape_meas.linear_ir import deconvolve_farina_ess, fit_head_bump

ARTIFACT_DIR = "/Users/user/.gemini/antigravity/brain/1d7557ff-efd5-4417-be48-8d8930f9811a"
DOCS_DIR = "/Users/user/Documents"
BIN_RUNNER = "/Users/user/tapedb-vst/build/tapedb_process_wav"
STIMULUS_48K = "/Users/user/tape-meas/bundles/tape_stimulus_bundle_48k.wav"
INV_FILTER_48K = "/Users/user/tape-meas/bundles/farina_inverse_filter_48k.wav"
MANIFEST_48K = "/Users/user/tape-meas/bundles/stimulus_manifest_48k.json"

plt.style.use("dark_background")
matplotlib.rcParams.update({
    "font.family": "sans-serif",
    "font.size": 10,
    "axes.grid": True,
    "grid.alpha": 0.25,
    "grid.linestyle": "--",
    "lines.linewidth": 1.75
})


def run_full_suite():
    os.makedirs(ARTIFACT_DIR, exist_ok=True)
    os.makedirs("/tmp/tapedb_loopback", exist_ok=True)

    presets = sorted(glob.glob(os.path.join(DOCS_DIR, "*.tapedb")))
    if not presets:
        raise RuntimeError(f"No .tapedb presets found in {DOCS_DIR}")

    inv_filter, sr_inv = sf.read(INV_FILTER_48K)
    stim_meta = json.load(open(MANIFEST_48K))["main_measurement_bundle"]
    ess_start = stim_meta["ess_start_sample"]
    ess_len = stim_meta["ess_duration_samples"]
    f_start = stim_meta["ess_f_start"]
    f_end = stim_meta["ess_f_end"]

    # Baseline deconvolution of raw stimulus to characterize measurement rig response
    raw_rec, _ = sf.read(STIMULUS_48K)
    raw_deconv = deconvolve_farina_ess(
        raw_rec[ess_start : ess_start + ess_len, 0],
        inv_filter,
        sample_rate=48000,
        f_start=f_start,
        f_end=f_end,
        sweep_dur=15.0
    )
    raw_mag = raw_deconv["magnitude_db"]

    results = []

    for preset_path in presets:
        pkg_name = os.path.basename(preset_path)
        manifest = json.load(open(os.path.join(preset_path, "manifest.json")))
        curves_data = json.load(open(os.path.join(preset_path, "curves_3d_fan.json")))

        cal = manifest.get("calibration_levels", {})
        nom0vu = cal.get("nominal_0vu_rms_dbfs", -13.3)
        target_vu = -6.0
        # Farina ESS sweep has RMS of -9.01 dBFS. Scale input gain so sweep enters engine at target -6.0 VU.
        in_gain = nom0vu + target_vu - (-9.01)

        out_wav = f"/tmp/tapedb_loopback/{pkg_name}.wav"
        print(f"\n=======================================================")
        print(f" Processing: {pkg_name} (Target: {target_vu:.1f} VU, InGain: {in_gain:.2f} dB, Hysteresis: ON)")
        print(f"=======================================================")

        # Run DSP engine through C++ CLI runner (full nonlinear tape chain active)
        cmd = [
            BIN_RUNNER,
            STIMULUS_48K,
            preset_path,
            out_wav,
            f"{in_gain:.2f}", "0.0",
            "--no-wf", "--no-noise"
        ]
        subprocess.run(cmd, check=True)

        rec, sr = sf.read(out_wav)
        ess_audio_l = rec[ess_start : ess_start + ess_len, 0]
        ess_audio_r = rec[ess_start : ess_start + ess_len, 1]

        # TapeTwin Farina Deconvolution for both channels
        deconv_l = deconvolve_farina_ess(
            ess_audio_l,
            inv_filter,
            sample_rate=sr,
            f_start=f_start,
            f_end=f_end,
            sweep_dur=15.0
        )
        deconv_r = deconvolve_farina_ess(
            ess_audio_r,
            inv_filter,
            sample_rate=sr,
            f_start=f_start,
            f_end=f_end,
            sweep_dur=15.0
        )

        dsp_freqs = deconv_l["freqs"]
        i1k = np.argmin(np.abs(dsp_freqs - 1000.0))

        # Net DSP response normalized to 0.00 dB at 1 kHz (eliminates measurement rig artifact)
        dsp_mag_l = (deconv_l["magnitude_db"] - raw_mag) - (deconv_l["magnitude_db"][i1k] - raw_mag[i1k])
        dsp_mag_r = (deconv_r["magnitude_db"] - raw_mag) - (deconv_r["magnitude_db"][i1k] - raw_mag[i1k])
        dsp_mag_s = 0.5 * (dsp_mag_l + dsp_mag_r)

        # Extract Ground Truth Profile curves (prioritize smoothed, true stereo L/R)
        gt_freqs = np.array(curves_data["frequencies"])
        step_gt = next(s for s in curves_data["steps"] if s["level_vu"] == target_vu)
        sm = step_gt.get("smoothed", {})

        gt_mag_l = np.array(sm.get("mag_l_norm", step_gt.get("mag_l_norm", step_gt.get("mag_l", []))))
        gt_mag_r = np.array(sm.get("mag_r_norm", step_gt.get("mag_r_norm", step_gt.get("mag_r", []))))
        gt_mag_s = np.array(sm.get("mag_s_norm", step_gt.get("mag_s_norm", step_gt.get("mag_stereo", []))))

        if len(gt_mag_l) == 0: gt_mag_l = gt_mag_s
        if len(gt_mag_r) == 0: gt_mag_r = gt_mag_s

        # Head bump extraction via TapeTwin parabolic peak detector
        bump_fit = fit_head_bump(dsp_freqs, dsp_mag_s, sample_rate=sr)
        manifest_hb = manifest["linear_model"]["head_bump_biquad"]

        # Calculate frequency response errors across audible spectrum (50 Hz - 20 kHz, pilot notch band excluded)
        mask = (dsp_freqs >= 50.0) & (dsp_freqs <= 20000.0) & ~((dsp_freqs >= 13000.0) & (dsp_freqs <= 14500.0))
        eval_f = dsp_freqs[mask]

        eval_dsp_l = dsp_mag_l[mask]
        eval_dsp_r = dsp_mag_r[mask]
        eval_dsp_s = dsp_mag_s[mask]

        eval_gt_l = np.interp(eval_f, gt_freqs, gt_mag_l)
        eval_gt_r = np.interp(eval_f, gt_freqs, gt_mag_r)
        eval_gt_s = np.interp(eval_f, gt_freqs, gt_mag_s)

        delta_curve_l = eval_dsp_l - eval_gt_l
        delta_curve_r = eval_dsp_r - eval_gt_r
        delta_curve_s = eval_dsp_s - eval_gt_s

        mean_err_l = float(np.mean(np.abs(delta_curve_l)))
        max_err_l = float(np.max(np.abs(delta_curve_l)))
        mean_err_r = float(np.mean(np.abs(delta_curve_r)))
        max_err_r = float(np.max(np.abs(delta_curve_r)))
        mean_err_s = float(np.mean(np.abs(delta_curve_s)))
        max_err_s = float(np.max(np.abs(delta_curve_s)))

        # Specific frequency check points (Stereo, Left, Right)
        checkpoints = {}
        for f in [50, 100, 500, 1000, 5000, 8000, 10000, 12000, 15000, 20000]:
            i_gt = np.argmin(np.abs(gt_freqs - f))
            i_dsp = np.argmin(np.abs(dsp_freqs - f))
            checkpoints[f] = {
                "profile_s_db": float(gt_mag_s[i_gt]),
                "dsp_s_db": float(dsp_mag_s[i_dsp]),
                "delta_s_db": float(dsp_mag_s[i_dsp] - gt_mag_s[i_gt]),
                "profile_l_db": float(gt_mag_l[i_gt]),
                "dsp_l_db": float(dsp_mag_l[i_dsp]),
                "delta_l_db": float(dsp_mag_l[i_dsp] - gt_mag_l[i_gt]),
                "profile_r_db": float(gt_mag_r[i_gt]),
                "dsp_r_db": float(dsp_mag_r[i_dsp]),
                "delta_r_db": float(dsp_mag_r[i_dsp] - gt_mag_r[i_gt]),
            }

        res_item = {
            "name": pkg_name,
            "machine": manifest["device_profile"]["machine_name"],
            "tape": manifest["device_profile"]["tape_formulation"],
            "eval_f": eval_f,
            "eval_gt_l": eval_gt_l,
            "eval_gt_r": eval_gt_r,
            "eval_gt_s": eval_gt_s,
            "eval_dsp_l": eval_dsp_l,
            "eval_dsp_r": eval_dsp_r,
            "eval_dsp_s": eval_dsp_s,
            "delta_curve_l": delta_curve_l,
            "delta_curve_r": delta_curve_r,
            "delta_curve_s": delta_curve_s,
            "mean_err_l": mean_err_l,
            "max_err_l": max_err_l,
            "mean_err_r": mean_err_r,
            "max_err_r": max_err_r,
            "mean_err_s": mean_err_s,
            "max_err_s": max_err_s,
            "mean_err_db": mean_err_s,
            "max_err_db": max_err_s,
            "checkpoints": checkpoints,
            "manifest_hb": manifest_hb,
            "measured_hb": bump_fit,
            "manifest_azimuth": manifest["linear_model"].get("azimuth_delay_us", 0.0),
            "manifest_noise_l": manifest["noise_model"].get("tape_rms_dbfs_l", -60.0),
            "manifest_noise_r": manifest["noise_model"].get("tape_rms_dbfs_r", -60.0),
        }
        results.append(res_item)

        print(f"  -> Stereo Mean Error: {mean_err_s:.2f} dB, Max Error: {max_err_s:.2f} dB")
        print(f"  -> Left Mean: {mean_err_l:.2f} dB, Right Mean: {mean_err_r:.2f} dB")
        print(f"  -> Head Bump Manifest: {manifest_hb['center_frequency_hz']} Hz / {manifest_hb['gain_db']:.2f} dB")
        print(f"  -> Head Bump Measured: {bump_fit.get('f_bump_hz', 0)} Hz / {bump_fit.get('gain_db', 0):.2f} dB")
        for f, cp in checkpoints.items():
            print(f"     f={f:5d} Hz | Profile S: {cp['profile_s_db']:+6.2f} dB | DSP S: {cp['dsp_s_db']:+6.2f} dB | Delta S: {cp['delta_s_db']:+6.2f} dB (L: {cp['delta_l_db']:+5.2f}, R: {cp['delta_r_db']:+5.2f})")

    # --------------------------------------------------------------------------
    # Generate Plots
    # --------------------------------------------------------------------------
    # 1. Unified Grid Figure (dynamically adapts to number of profiles)
    num_profiles = len(results)
    fig, axes = plt.subplots(num_profiles, 1, figsize=(14, 4.2 * num_profiles), sharex=True)
    if num_profiles == 1:
        axes = [axes]
    plt.subplots_adjust(hspace=0.35)

    for idx, (res, ax) in enumerate(zip(results, axes)):
        f = res["eval_f"]
        gt_l = res["eval_gt_l"]
        gt_r = res["eval_gt_r"]
        dsp_l = res["eval_dsp_l"]
        dsp_r = res["eval_dsp_r"]
        delta_s = res["delta_curve_s"]

        # Main curve overlays (Left = Cyan, Right = Magenta)
        ax.plot(f, gt_l, color="#00e5ff", alpha=0.6, lw=1.2, label="Профиль L")
        ax.plot(f, dsp_l, color="#00e5ff", linestyle="--", lw=1.5, label="DSP L")
        ax.plot(f, gt_r, color="#e040fb", alpha=0.6, lw=1.2, label="Профиль R")
        ax.plot(f, dsp_r, color="#e040fb", linestyle="--", lw=1.5, label="DSP R")

        # Stereo overlay (White solid vs Orange dashed)
        ax.plot(f, res["eval_gt_s"], color="#ffffff", lw=2.0, label="Профиль Stereo")
        ax.plot(f, res["eval_dsp_s"], color="#ff9100", linestyle=":", lw=2.0, label="DSP Stereo")

        # Residual delta in secondary axis
        ax_sec = ax.twinx()
        ax_sec.plot(f, delta_s, color="#76ff03", lw=1.0, alpha=0.6, linestyle="-")
        ax_sec.set_ylabel("Δ Stereo [дБ]", color="#76ff03", fontsize=9)
        ax_sec.tick_params(colors="#76ff03", labelsize=8)
        ax_sec.set_ylim(-4.0, 4.0)
        ax_sec.axhline(0.0, color="#76ff03", lw=0.5, alpha=0.3)

        title = f"{res['machine']} • {res['tape']}  |  Δ Stereo сред.: {res['mean_err_s']:.2f} дБ (L: {res['mean_err_l']:.2f}, R: {res['mean_err_r']:.2f})"
        ax.set_title(title, fontsize=12, fontweight="bold", pad=8, color="#ffffff")
        ax.set_ylabel("Амплитуда [дБ]", fontsize=10)
        ax.set_ylim(-42.0, 14.0)
        ax.set_xlim(25.0, 22000.0)
        ax.set_xscale("log")
        ax.legend(loc="lower right", framealpha=0.8, facecolor="#1e1e24", edgecolor="#33333e", fontsize=8, ncol=3)

    axes[-1].set_xlabel("Частота [Гц] (Логарифмическая шкала)", fontsize=11)
    grid_path = os.path.join(ARTIFACT_DIR, "tape_twin_loopback_all_profiles.png")
    fig.savefig(grid_path, dpi=200, bbox_inches="tight")
    plt.close(fig)
    print(f"\n[SAVED] Unified grid plot -> {grid_path}")

    # 2. Individual High-Resolution Detailed Figures
    for res in results:
        fig_ind, (ax_main, ax_res) = plt.subplots(2, 1, figsize=(11, 7), gridspec_kw={"height_ratios": [3, 1]}, sharex=True)
        f = res["eval_f"]
        gt_l = res["eval_gt_l"]
        gt_r = res["eval_gt_r"]
        dsp_l = res["eval_dsp_l"]
        dsp_r = res["eval_dsp_r"]
        delta_l = res["delta_curve_l"]
        delta_r = res["delta_curve_r"]
        delta_s = res["delta_curve_s"]

        ax_main.plot(f, gt_l, color="#00e5ff", alpha=0.5, lw=1.2, label="Профиль L")
        ax_main.plot(f, dsp_l, color="#00e5ff", linestyle="--", lw=1.5, label="DSP L")
        ax_main.plot(f, gt_r, color="#e040fb", alpha=0.5, lw=1.2, label="Профиль R")
        ax_main.plot(f, dsp_r, color="#e040fb", linestyle="--", lw=1.5, label="DSP R")
        ax_main.plot(f, res["eval_gt_s"], color="#ffffff", lw=2.2, label=f"Профиль Stereo ({res['name']})")
        ax_main.plot(f, res["eval_dsp_s"], color="#ff9100", linestyle=":", lw=2.2, label="DSP Stereo TapeDbVst")

        ax_main.set_title(f"Натурное стерео сравнение TapeTwin: {res['machine']} ({res['tape']})", fontsize=13, fontweight="bold")
        ax_main.set_ylabel("АЧХ [дБ] (нормировка на 1 кГц)", fontsize=11)
        ax_main.set_ylim(min(-25.0, float(np.min(res["eval_gt_s"])) - 4.0), max(6.0, float(np.max(res["eval_gt_s"])) + 2.0))
        ax_main.set_xscale("log")
        ax_main.legend(loc="lower right", framealpha=0.85, facecolor="#18181c", edgecolor="#444", ncol=3, fontsize=8)

        # Head bump annotation
        hb_m = res["manifest_hb"]
        hb_meas = res["measured_hb"]
        ax_main.annotate(f"Head Bump:\nСпека: {hb_m['center_frequency_hz']:.1f} Гц / +{hb_m['gain_db']:.2f} дБ\nDSP:  {hb_meas.get('f_bump_hz', 0):.1f} Гц / +{hb_meas.get('gain_db', 0):.2f} дБ",
                         xy=(hb_m['center_frequency_hz'], hb_m['gain_db']),
                         xytext=(hb_m['center_frequency_hz'] * 1.5, hb_m['gain_db'] + 4.0),
                         arrowprops=dict(facecolor="#ff9100", arrowstyle="->", lw=1.5),
                         bbox=dict(boxstyle="round,pad=0.4", fc="#22222a", ec="#ff9100", alpha=0.85),
                         fontsize=9)

        # Residual plot (L, R, Stereo)
        ax_res.plot(f, delta_l, color="#00e5ff", lw=1.0, alpha=0.5, label="Δ L")
        ax_res.plot(f, delta_r, color="#e040fb", lw=1.0, alpha=0.5, label="Δ R")
        ax_res.plot(f, delta_s, color="#76ff03", lw=1.5, label="Δ Stereo")
        ax_res.axhline(0.0, color="#888", linestyle="--", lw=0.8)
        ax_res.fill_between(f, delta_s, 0, color="#76ff03", alpha=0.15)
        ax_res.set_ylabel("Ошибка Δ [дБ]", fontsize=10, color="#76ff03")
        ax_res.set_xlabel("Частота [Гц]", fontsize=11)
        ax_res.set_ylim(-3.5, 3.5)
        ax_res.legend(loc="upper right", framealpha=0.7, facecolor="#18181c", edgecolor="#333", fontsize=8, ncol=3)

        clean_slug = res['name'].replace(".tapedb", "").replace(" ", "_")
        ind_path = os.path.join(ARTIFACT_DIR, f"loopback_overlay_{clean_slug}.png")
        fig_ind.savefig(ind_path, dpi=200, bbox_inches="tight")
        plt.close(fig_ind)

    # 3. Export JSON summary data for report artifact
    summary_export = {
        "tested_at": "2026-11-16",
        "sample_rate": 48000,
        "profiles": []
    }
    for r in results:
        summary_export["profiles"].append({
            "preset": r["name"],
            "machine": r["machine"],
            "tape": r["tape"],
            "mean_error_stereo_db": round(r["mean_err_s"], 2),
            "max_error_stereo_db": round(r["max_err_s"], 2),
            "mean_error_l_db": round(r["mean_err_l"], 2),
            "max_error_l_db": round(r["max_err_l"], 2),
            "mean_error_r_db": round(r["mean_err_r"], 2),
            "max_error_r_db": round(r["max_err_r"], 2),
            "checkpoints": r["checkpoints"],
            "head_bump_manifest": r["manifest_hb"],
            "head_bump_dsp": r["measured_hb"],
            "azimuth_delay_us": r["manifest_azimuth"],
            "noise_floor_dbfs_l": r["manifest_noise_l"],
            "noise_floor_dbfs_r": r["manifest_noise_r"]
        })

    sum_path = os.path.join(ARTIFACT_DIR, "tape_twin_loopback_summary.json")
    with open(sum_path, "w", encoding="utf-8") as f:
        json.dump(summary_export, f, indent=2, ensure_ascii=False)
    print(f"[SAVED] Summary JSON -> {sum_path}")

    print("\n[COMPLETE] All loopback tests and overlay plots successfully generated!")


if __name__ == "__main__":
    run_full_suite()
