#!/usr/bin/env python3
"""
package_macos_dist.py
Builds a professional macOS Universal 2 (.pkg + .dmg) installer and uninstaller for TapeDbVst.
"""

import json
import os
import sys
import shutil
import subprocess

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
        return
    with open(source, "r", encoding="utf-8") as handle:
        payload = json.load(handle)
    shutil.copy2(source, os.path.join(dest_dir, "volterra_ir.json"))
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

def run(cmd, cwd=None):
    print(f"--> {cmd}")
    subprocess.check_call(cmd, shell=True, cwd=cwd)

def main():
    repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    src_docs = os.path.expanduser("~/Documents")
    vst3_src = "/tmp/build_universal/TapeDbVst_artefacts/Release/VST3/TapeDbVst.vst3"
    pkg_root = "/tmp/tapedb_macos_root"
    pkg_scripts = "/tmp/tapedb_macos_scripts"
    dmg_staging = "/tmp/tapedb_dmg_staging"
    dist_dir = os.path.join(repo_root, "dist", "macOS_Release")

    if not os.path.exists(vst3_src):
        print(f"Error: VST3 bundle not found at {vst3_src}")
        sys.exit(1)

    os.makedirs(dist_dir, exist_ok=True)

    # 1. Prepare pkg root payload
    if os.path.exists(pkg_root):
        shutil.rmtree(pkg_root)
    if os.path.exists(pkg_scripts):
        shutil.rmtree(pkg_scripts)
    if os.path.exists(dmg_staging):
        shutil.rmtree(dmg_staging)

    vst3_target_dir = os.path.join(pkg_root, "Library", "Audio", "Plug-Ins", "VST3")
    presets_target_dir = os.path.join(pkg_root, "Library", "Application Support", "TapeDb", "Presets")
    os.makedirs(vst3_target_dir, exist_ok=True)
    os.makedirs(presets_target_dir, exist_ok=True)
    os.makedirs(pkg_scripts, exist_ok=True)

    print("[1/6] Copying Universal VST3 bundle...")
    shutil.copytree(vst3_src, os.path.join(vst3_target_dir, "TapeDbVst.vst3"))

    print("[2/6] Packaging clean presets...")
    presets = [d for d in os.listdir(src_docs) if d.endswith(".tapedb")]
    presets.sort()
    for p in presets:
        target_name = DIR_NAME_MAP.get(p, p)
        src_p = os.path.join(src_docs, p)
        dest_p = os.path.join(presets_target_dir, target_name)
        os.makedirs(dest_p, exist_ok=True)

        for fname in ESSENTIAL_FILES:
            fsrc = os.path.join(src_p, fname)
            fdest = os.path.join(dest_p, fname)
            if os.path.exists(fsrc):
                shutil.copy2(fsrc, fdest)
        copy_volterra_assets(src_p, dest_p)

    # 2. Postinstall script
    postinstall_path = os.path.join(pkg_scripts, "postinstall")
    with open(postinstall_path, "w") as f:
        f.write("""#!/bin/bash
# Postinstall script for TapeDbVst

# Fix permissions
chmod -R 755 "/Library/Audio/Plug-Ins/VST3/TapeDbVst.vst3" 2>/dev/null || true
chmod -R 777 "/Library/Application Support/TapeDb" 2>/dev/null || true

# User Documents sync
CURRENT_USER=$(stat -f "%Su" /dev/console)
if [ -n "$CURRENT_USER" ] && [ "$CURRENT_USER" != "root" ]; then
    USER_HOME=$(dscl . -read "/Users/$CURRENT_USER" NFSHomeDirectory | awk '{print $2}')
    if [ -d "$USER_HOME/Documents" ]; then
        USER_PRESETS="$USER_HOME/Documents/TapeDb/Presets"
        mkdir -p "$USER_PRESETS"
        cp -R "/Library/Application Support/TapeDb/Presets/"* "$USER_PRESETS/" 2>/dev/null || true
        chown -R "$CURRENT_USER" "$USER_HOME/Documents/TapeDb" 2>/dev/null || true
    fi
fi

# Reset audio cache
killall -9 AudioComponentRegistrar 2>/dev/null || true
exit 0
""")
    os.chmod(postinstall_path, 0o755)

    # 3. Add uninstaller to Application Support payload as well
    uninstaller_app_support = os.path.join(pkg_root, "Library", "Application Support", "TapeDb", "Uninstall TapeDbVst.command")
    uninstaller_script_content = """#!/bin/bash
# TapeDbVst Uninstaller for macOS

clear
echo "=========================================================="
echo "   TapeDB VST3 Digital Twin - macOS Uninstaller          "
echo "=========================================================="
echo ""
echo "This script will completely remove TapeDbVst and its presets."
read -p "Are you sure you want to proceed? (y/N): " -n 1 -r
echo ""
if [[ ! $REPLY =~ ^[Yy]$ ]]; then
    echo "Uninstallation canceled."
    exit 0
fi

echo ""
echo "Administrator privileges are required to remove plugin files."
sudo -v

echo "[1/4] Removing VST3 bundle..."
sudo rm -rf "/Library/Audio/Plug-Ins/VST3/TapeDbVst.vst3"
rm -rf "$HOME/Library/Audio/Plug-Ins/VST3/TapeDbVst.vst3"

echo "[2/4] Removing User Documents presets..."
rm -rf "$HOME/Documents/TapeDb"

echo "[3/4] Forgetting installer package receipt..."
sudo pkgutil --forget com.tapedb.vst 2>/dev/null || true
killall -9 AudioComponentRegistrar 2>/dev/null || true

echo "[4/4] Removing Application Support data..."
sudo rm -rf "/Library/Application Support/TapeDb"
rm -rf "$HOME/Library/Application Support/TapeDb"

echo ""
echo "=========================================================="
echo "   TapeDbVst has been completely uninstalled.            "
echo "=========================================================="
echo "Press any key to exit..."
read -n 1
"""
    with open(uninstaller_app_support, "w") as f:
        f.write(uninstaller_script_content)
    os.chmod(uninstaller_app_support, 0o755)

    # 4. Build component pkg
    print("[3/6] Building Apple component package...")
    component_pkg = "/tmp/TapeDbVst_component.pkg"
    run(f'pkgbuild --root "{pkg_root}" --scripts "{pkg_scripts}" --identifier com.tapedb.vst --version 1.0.0 --install-location / "{component_pkg}"')

    # 5. Build distribution product pkg (standalone embedded)
    print("[4/6] Building final product package...")
    final_pkg = os.path.join(dist_dir, "TapeDbVst_Setup_macOS.pkg")
    run(f'productbuild --package "{component_pkg}" "{final_pkg}"')

    # 6. Create Uninstaller script for macOS in DMG staging
    print("[5/6] Creating Uninstaller & README in DMG staging...")
    os.makedirs(dmg_staging, exist_ok=True)
    uninstaller_path = os.path.join(dmg_staging, "Uninstall TapeDbVst.command")
    with open(uninstaller_path, "w") as f:
        f.write(uninstaller_script_content)
    os.chmod(uninstaller_path, 0o755)

    # Copy pkg to dmg staging
    shutil.copy2(final_pkg, os.path.join(dmg_staging, "Install TapeDbVst.pkg"))

    # Create README.txt in dmg staging
    readme_path = os.path.join(dmg_staging, "README.txt")
    with open(readme_path, "w") as f:
        f.write("""========================================================================
 TapeDB VST3 Digital Twin Plugin - macOS Universal 2 (Intel + Apple Silicon)
========================================================================

Installation:
1. Double-click `Install TapeDbVst.pkg` and follow the on-screen steps.
2. The installer automatically deploys:
   - Plugin: /Library/Audio/Plug-Ins/VST3/TapeDbVst.vst3 (Universal: arm64 + x86_64)
   - Presets: /Library/Application Support/TapeDb/Presets/
     and ~/Documents/TapeDb/Presets/
3. Open your DAW (Logic Pro, Reaper, Ableton Live, FL Studio, Cubase, Studio One)
   and rescan plugins.

* Note for macOS Gatekeeper (Sequoia / Sonoma / Ventura):
If macOS displays: "TapeDbVst can't be opened because Apple cannot check it for malicious software":
- Simply right-click (or Control-click) `Install TapeDbVst.pkg` and select "Open", then click "Open".
- Or go to System Settings > Privacy & Security, scroll down and click "Open Anyway".

Uninstallation:
1. Double-click `Uninstall TapeDbVst.command` (available in this DMG or later in
   /Library/Application Support/TapeDb/).
2. Enter your macOS password when prompted to cleanly remove the plugin and presets.
========================================================================
""")

    # 7. Build DMG
    print("[6/6] Creating DMG disk image...")
    final_dmg = os.path.join(dist_dir, "TapeDbVst-macOS-v1.0.0.dmg")
    if os.path.exists(final_dmg):
        os.remove(final_dmg)
    run(f'hdiutil create -volname "TapeDbVst-Installer" -srcfolder "{dmg_staging}" -ov -format UDZO "{final_dmg}"')

    print("\nmacOS Packaging Complete!")
    print(f"PKG: {final_pkg}")
    print(f"DMG: {final_dmg}")

if __name__ == "__main__":
    main()
