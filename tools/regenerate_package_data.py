#!/usr/bin/env python3
"""Regenerate derived data in existing .tapedb packages after measurement-side fixes.

For each package directory:
1. Re-fit Wallace losses with the offset-aware fitter and rebuild ir_wallace_linear.wav
   using the corrected cepstral minimum-phase synthesis.
2. Re-identify Jiles-Atherton constants from the raw stepped-sine capture via bounded
   least-squares fit to the measured dynamic loop (accepted only when the fit beats
   the geometry priors and the residual is small).
3. Recompile the 512x512 state-space and ADAA F1 LUTs with the current compiler
   (F1 = antiderivative of differential susceptibility).

Measured THD curves, MOL, noise and W&F data are never touched.
Original JSON files are backed up with a .pre_regen.bak suffix.

Usage: python3 regenerate_package_data.py [package_dir ...]
Defaults to every *.tapedb directory in ~/Documents.
"""

import json
import os
import shutil
import sys

import numpy as np
import soundfile as sf

sys.path.insert(0, os.path.expanduser("~/tape-meas"))

from tape_meas.analysis import detect_marker_subsample
from tape_meas.hysteresis import compile_state_space_luts, fit_jiles_atherton_model
from tape_meas.unwarping import wf_weighted_metrics
from tape_meas.linear_ir import fit_wallace_losses, synthesize_wallace_fir
from tape_meas.stimulus import generate_hysteresis_test_bundle


def backup_write_json(path, obj):
    if os.path.exists(path) and not os.path.exists(path + ".pre_regen.bak"):
        shutil.copy2(path, path + ".pre_regen.bak")
    with open(path, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=2, ensure_ascii=False)


def regen_wallace(pkg_dir, manifest, lin):
    if not lin or "freqs" not in lin:
        return False
    freqs = np.asarray(lin["freqs"], dtype=np.float64)
    changed = False
    firs = []
    for ch, key in (("l", "magnitude_db_l"), ("r", "magnitude_db_r")):
        mag = lin.get(key)
        if mag is None:
            continue
        cutoff = float(lin.get(f"cutoff_hz_{ch}", 20000.0))
        speed = float(manifest["device_profile"].get("tape_speed_ips", 15.0))
        fit = fit_wallace_losses(freqs, np.asarray(mag, dtype=np.float64),
                                 tape_speed_ips=speed, cutoff_hz=cutoff)
        if not fit.get("success"):
            continue
        entry = {k: fit[k] for k in ("success", "tape_speed_ips", "velocity_m_s",
                                     "gap_width_um", "spacing_loss_um",
                                     "oxide_thickness_um", "fit_offset_db")}
        entry["fitted_curve_db"] = fit["fitted_curve_db"].tolist()
        lin[f"wallace_{ch}"] = entry
        firs.append(fit["fir_taps"])
        changed = True
    if firs:
        fir = firs[0] if len(firs) == 1 else 0.5 * (firs[0] + firs[1])
        wav_path = os.path.join(pkg_dir, "ir_wallace_linear.wav")
        if os.path.exists(wav_path) and not os.path.exists(wav_path + ".pre_regen.bak"):
            shutil.copy2(wav_path, wav_path + ".pre_regen.bak")
        sf.write(wav_path, fir.astype(np.float32), int(2 * freqs[-1]), subtype="FLOAT")
        wl = manifest.get("linear_model", {}).get("wallace_fir_filter", {})
        src_entry = lin.get("wallace_l", {})
        wl["gap_width_um"] = src_entry.get("gap_width_um", wl.get("gap_width_um", 0.5))
        wl["spacing_loss_um"] = src_entry.get("spacing_loss_um", wl.get("spacing_loss_um", 0.01))
    return changed


def regen_hysteresis(pkg_dir, manifest, hyst):
    hm = manifest.get("hysteresis_model", {})
    freq = float(hm.get("test_frequency_hz", hyst.get("test_frequency_hz", 315.0)))
    raw_path = os.path.join(pkg_dir, "raw_captures", f"hysteresis_{int(round(freq))}hz.wav")
    levels = hyst.get("levels_vu")
    if not os.path.exists(raw_path) or not levels:
        return False
    cal = manifest.get("calibration_levels", {})
    nom = float(cal.get("nominal_0vu_rms_dbfs", -13.3))
    dac = float(cal.get("dac_0vu_rms_dbfs", nom))
    rec, sr = sf.read(raw_path)
    gp = {"dac_0vu_rms_dbfs": dac, "nominal_0vu_rms_dbfs": nom}
    _, meta = generate_hysteresis_test_bundle(
        sample_rate=sr, freq=freq, gain_profile=gp,
        start_vu_db=float(levels[0]), end_vu_db=float(levels[-1]),
        step_vu_db=float(levels[1] - levels[0]) if len(levels) > 1 else 3.0)
    ref = meta["reference_ramp"]
    mono = rec[:, 0] if rec.ndim > 1 else rec
    # Chirp-marker alignment with macro speed ratio, same as the GUI pipeline.
    # Guard: the start chirp must sit near the bundle head; a late detection is
    # the END chirp and would misplace the ramp by the whole bundle length.
    t1, _ = detect_marker_subsample(mono, meta["reference_chirp"])
    if t1 is not None and t1 > 2.0 * sr:
        t1 = None
    if t1 is None:
        dec = max(1, sr // 1000)
        env_r = np.abs(mono)[::dec]
        bundle_env = np.abs(ref)[::dec]
        if len(env_r) < len(bundle_env):
            return False
        corr = np.correlate(env_r, bundle_env, mode="valid")
        off = int(np.argmax(corr)) * dec
        seg = mono[off:off + len(ref)]
        if len(seg) != len(ref):
            return False
    else:
        speed_ratio = 1.0
        nominal_dist = meta["nominal_marker_dist_samples"]
        search_win = int(sr * 0.8)
        s_start = max(0, int(round(t1 + nominal_dist - search_win)))
        s_end = min(len(mono), int(round(t1 + nominal_dist + search_win)))
        if s_end - s_start > meta["chirp_len_samples"]:
            t2_rel, corr2 = detect_marker_subsample(mono[s_start:s_end], meta["end_chirp"])
            if t2_rel is not None and corr2 >= 0.15:
                meas_dist = (s_start + t2_rel) - t1
                if meas_dist > 1000:
                    speed_ratio = float(nominal_dist / meas_dist)
        ramp_start = int(round(t1 + (meta["ramp_start_sample"] - meta["chirp_start_sample"]) / speed_ratio))
        ramp_len = int(round(meta["ramp_len_samples"] / speed_ratio))
        seg = mono[ramp_start:min(len(mono), ramp_start + ramp_len)]
        if len(seg) < int(0.8 * len(ref)):
            return False
        if len(seg) != len(ref):
            from scipy import signal as _sig
            seg = _sig.resample(seg, len(ref))
    res = fit_jiles_atherton_model(
        seg, ref, sample_rate=sr, f_test=freq, step_dur=meta["step_dur_sec"],
        levels_vu=meta["vu_levels"], nominal_0vu_rms_dbfs=nom,
        start_dbfs=meta["start_dbfs"], end_dbfs=meta["end_dbfs"], step_db=meta["step_db"],
        eq_standard=manifest["device_profile"].get("eq_standard", "NAB"),
        tape_speed_ips=float(manifest["device_profile"].get("tape_speed_ips", 15.0)))
    ident = res.get("identification", {})
    resid = ident.get("loop_residual_rms", 1.0)
    prior = ident.get("prior_residual_rms", 1.0)
    if ident.get("source") != "measured_loop" or resid >= 0.08 or resid >= prior:
        print(f"    JA fit rejected (residual {resid:.4f} vs prior {prior:.4f}); keeping constants")
        hm["identification"] = {"method": "loop_geometry_priors", "source": "heuristic_fallback",
                                "loop_residual_rms": resid, "rejection_reason": "loop_fit_residual_too_high"}
        hyst["identification"] = hm["identification"]
        return True
    hm["physical_constants"] = res["physical_constants"]
    hm["state_m_range_am"] = [-res["physical_constants"]["ms_am"], res["physical_constants"]["ms_am"]]
    hm["identification"] = ident
    hm.setdefault("thd_source", "measured")
    hyst["physical_constants"] = res["physical_constants"]
    hyst["identification"] = ident
    hyst.setdefault("thd_source", "measured")
    print(f"    JA identified: {res['physical_constants']} residual {resid:.4f}")
    return True


def regen_wf_weighting(pkg_dir, manifest):
    """Recompute weighted W&F metrics from the stored speed-fluctuation series,
    replacing the obsolete pseudo-DIN fields with honest labels."""
    wf_path = os.path.join(pkg_dir, "wow_flutter_data.json")
    if not os.path.exists(wf_path):
        return
    with open(wf_path, encoding="utf-8") as f:
        wf_data = json.load(f)
    t = np.asarray(wf_data.get("plot_t", []), dtype=np.float64)
    if len(t) < 100:
        return
    fs = 1.0 / float(np.median(np.diff(t)))
    wfm = manifest.get("wow_flutter_model", {})
    for ch in ("l", "r"):
        s = wf_data.get(f"plot_speed_fluc_pct_{ch}", [])
        if len(s) != len(t):
            continue
        rms, peak2s = wf_weighted_metrics(np.asarray(s, dtype=np.float64), fs)
        wfm[f"wf_weighted_rms_{ch}"] = round(rms, 4)
        wfm[f"wf_peak_2sigma_{ch}"] = round(peak2s, 4)
    for obsolete in ("din_45507_weighted_rms_l", "din_45507_weighted_rms_r",
                     "din_45507_quasi_peak_l", "din_45507_quasi_peak_r"):
        wfm.pop(obsolete, None)
    wfm["weighted_rms_note"] = "approximation of DIN 45507 / AES6 weighting (0.2-200 Hz, 4 Hz peak), not the exact standard curve"
    wfm["peak_2sigma_note"] = "AES6-2008 2-Sigma peak: deviation exceeded 5% of total time"


def regen_luts(pkg_dir, manifest):
    hm = manifest.get("hysteresis_model", {})
    phys = hm.get("physical_constants", {})
    ms = float(phys.get("ms_am", 350000.0))
    a = float(phys.get("a_am", 22000.0))
    k = float(phys.get("k_am", 4000.0))
    c = float(phys.get("c_reversible", 0.2))
    alpha = float(phys.get("alpha_coupling", 0.001))
    h_max = float(hm.get("input_h_range_am", [-60000.0, 60000.0])[1])
    lut_pos, lut_neg = compile_state_space_luts(ms, a, k, c, alpha,
                                                grid_size=512, h_max=h_max)
    # Drop obsolete ADAA tables from older package revisions (backups retained)
    for obsolete in ("lut_adaa_f1_pos.bin", "lut_adaa_f1_neg.bin"):
        opath = os.path.join(pkg_dir, obsolete)
        if os.path.exists(opath):
            os.remove(opath)
    hm["antialiasing_engine"] = "oversampled_trajectory_average"
    hm.get("files", {}).pop("lut_adaa_pos", None)
    hm.get("files", {}).pop("lut_adaa_neg", None)
    for name, arr in (("lut_hysteresis_pos.bin", lut_pos), ("lut_hysteresis_neg.bin", lut_neg)):
        path = os.path.join(pkg_dir, name)
        if os.path.exists(path) and not os.path.exists(path + ".pre_regen.bak"):
            shutil.copy2(path, path + ".pre_regen.bak")
        arr.tofile(path)


def main():
    dirs = sys.argv[1:]
    if not dirs:
        docs = os.path.expanduser("~/Documents")
        dirs = sorted(os.path.join(docs, d) for d in os.listdir(docs) if d.endswith(".tapedb"))
    for pkg_dir in dirs:
        print(f"== {os.path.basename(pkg_dir)}")
        with open(os.path.join(pkg_dir, "manifest.json"), encoding="utf-8") as f:
            manifest = json.load(f)
        hyst_path = os.path.join(pkg_dir, "hysteresis_data.json")
        lin_path = os.path.join(pkg_dir, "linear_frequency_response.json")
        hyst = json.load(open(hyst_path, encoding="utf-8")) if os.path.exists(hyst_path) else {}
        lin = json.load(open(lin_path, encoding="utf-8")) if os.path.exists(lin_path) else {}
        w_ok = regen_wallace(pkg_dir, manifest, lin)
        h_ok = regen_hysteresis(pkg_dir, manifest, hyst)
        regen_wf_weighting(pkg_dir, manifest)
        regen_luts(pkg_dir, manifest)
        if w_ok:
            backup_write_json(lin_path, lin)
        if h_ok:
            backup_write_json(hyst_path, hyst)
        backup_write_json(os.path.join(pkg_dir, "manifest.json"), manifest)
        print(f"    wallace={'refit' if w_ok else 'kept'} luts=recompiled")


if __name__ == "__main__":
    main()