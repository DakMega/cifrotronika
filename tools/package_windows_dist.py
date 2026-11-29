#!/usr/bin/env python3
"""
package_windows_dist.py
Extracts essential TapeDB preset files and prepares the Windows x64 distribution package.
Uses ASCII-safe directory names on disk to prevent filesystem/ZIP codepage corruption on Windows,
while preserving full UTF-8 metadata in manifest.json for GUI display.
"""

import os
import shutil
import json

ESSENTIAL_FILES = [
    "manifest.json",
    "saturation_3d_lut.bin",
    "lut_hysteresis_pos.bin",
    "lut_hysteresis_neg.bin",
    "lut_hysteresis_r_pos.bin",
    "lut_hysteresis_r_neg.bin",
    "hysteresis_data.json",
    "noise_tape_hiss_psd.bin",
    "noise_tape_hiss_psd_l.bin",
    "noise_tape_hiss_psd_r.bin",
    "noise_electronics_psd.bin",
    "noise_electronics_psd_l.bin",
    "noise_electronics_psd_r.bin",
    "noise_profile.json",
    "wow_flutter_psd.bin",
    "wow_flutter_psd_l.bin",
    "wow_flutter_psd_r.bin",
    "wow_flutter_data.json",
    "ir_wallace_linear.wav",
    "ir_wallace_linear_r.wav",
    "linear_frequency_response.json",
    "curves_3d_fan.json"
]

DIR_NAME_MAP = {
    "Электроника-004_Ampex_457.tapedb": "Elektronika-004_Ampex_457.tapedb",
    "Электроника-004_BASF_LP35.tapedb": "Elektronika-004_BASF_LP35.tapedb",
    "Электроника-004_TDK_LX.tapedb": "Elektronika-004_TDK_LX.tapedb",
    "Электроника-004_Свема_Тип_А_4409-6Б.tapedb": "Elektronika-004_Svema_Type_A_4409-6B.tapedb",
    "Fostex_R8_Ampex_457_156789.tapedb": "Fostex_R8_Ampex_457_156789.tapedb",
    "Technics_RS-4_Sony_EF90_Type_I.tapedb": "Technics_RS-4_Sony_EF90_Type_I.tapedb",
    "Technics_RS-4_TDK-FE_Type_I.tapedb": "Technics_RS-4_TDK-FE_Type_I.tapedb"
}

def copy_volterra_assets(src_dir, dest_dir):
    source = os.path.join(src_dir, "volterra_ir.json")
    if not os.path.isfile(source):
        return 0
    with open(source, "r", encoding="utf-8") as handle:
        payload = json.load(handle)
    shutil.copy2(source, os.path.join(dest_dir, "volterra_ir.json"))
    copied = os.path.getsize(source)
    for channel in ("left", "right"):
        for key in ("h2", "h3"):
            name = payload.get("channels", {}).get(channel, {}).get(key, "")
            if not name:
                continue
            if os.path.basename(name) != name or "/" in name or "\\" in name:
                raise ValueError(f"Invalid Volterra kernel path: {name}")
            kernel_source = os.path.join(src_dir, name)
            if not os.path.isfile(kernel_source):
                raise FileNotFoundError(kernel_source)
            shutil.copy2(kernel_source, os.path.join(dest_dir, name))
            copied += os.path.getsize(kernel_source)
    return copied

def main():
    repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    src_docs = os.path.expanduser("~/Documents")
    dist_dir = os.path.join(repo_root, "dist", "TapeDbVst-Windows-x64")
    presets_dest = os.path.join(dist_dir, "Presets")

    if os.path.exists(presets_dest):
        shutil.rmtree(presets_dest)
    os.makedirs(presets_dest, exist_ok=True)

    presets = [d for d in os.listdir(src_docs) if d.endswith(".tapedb")]
    presets.sort()

    print(f"Packaging {len(presets)} presets into {presets_dest}...")

    total_size = 0
    for p in presets:
        target_name = DIR_NAME_MAP.get(p, p)
        src_p = os.path.join(src_docs, p)
        dest_p = os.path.join(presets_dest, target_name)
        os.makedirs(dest_p, exist_ok=True)

        for fname in ESSENTIAL_FILES:
            fsrc = os.path.join(src_p, fname)
            fdest = os.path.join(dest_p, fname)
            if os.path.exists(fsrc):
                shutil.copy2(fsrc, fdest)
                total_size += os.path.getsize(fdest)
            else:
                print(f"WARNING: Missing {fname} in {p}")
        total_size += copy_volterra_assets(src_p, dest_p)

        # Verify manifest.json is valid UTF-8
        manifest_path = os.path.join(dest_p, "manifest.json")
        if os.path.exists(manifest_path):
            with open(manifest_path, "r", encoding="utf-8") as f:
                data = json.load(f)
            machine = data.get("device_profile", {}).get("machine_name", "")
            print(f"  + {target_name}: machine_name='{machine}'")

    print(f"Total preset payload size: {total_size / 1024 / 1024:.2f} MB")

if __name__ == "__main__":
    main()
