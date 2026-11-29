#!/usr/bin/env python3
"""
TapeDb VST - Automated Fader Shadow Extraction Pipeline
======================================================
Extracts modular, skeuomorphic, physically-accurate cast shadow sprites
for the right faders (F2: Rec R, F4: Line R, F6: Out R) from RAW photo pairs.

Features:
- Linear float32 attenuation ratio in photometric luminance.
- Smoothstep slot regularization (suppresses dark felt guide without masking).
- Bilateral + Gaussian penumbra smoothing (eliminates brushed aluminum grain).
- Natural unclipped left shadow falloff (no artificial left window truncation).
- Parameterized left margin expansion (+10% to +20% configurable).
- Continuous C1 Hermite cubic Soft Knee (strictly zeroes aluminum background veil).
- Automated export to RAW Master, Retina 2x, and Standard 1x RGBA sprites.
- Synchronized left-padding of cap sprite for zero-offset JUCE two-pass rendering.
- Visual verification audit sheet generation.

Usage:
    python3 extract_fader_shadows.py [OPTIONS]

Example:
    python3 extract_fader_shadows.py --panel-fg path/to/726.png --panel-bg path/to/724.png --left-expand-pct 20
"""

import argparse
import os
import sys
import cv2
import numpy as np

# Default file paths
DEFAULT_WORKSPACE = os.environ.get("CIFROTRONIKA_ASSET_WORKSPACE", os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_FG = os.path.join(DEFAULT_WORKSPACE, "scratch/raw_panel_726.png")
DEFAULT_BG = os.path.join(DEFAULT_WORKSPACE, "scratch/raw_panel_724.png")
DEFAULT_CAP = os.path.join(DEFAULT_WORKSPACE, "report_assets/juce_fader_cap_master.png")
DEFAULT_OUT = os.path.join(DEFAULT_WORKSPACE, "report_assets")

# Fader geometrical registry (calibrated on Lumix S5 96 MP RAW)
FADERS_REGISTRY = {
    'f2': {
        'id': 'f2',
        'key': 'F2',
        'title': 'F2: REC R (ЗАПИСЬ ПРАВЫЙ КАНАЛ)',
        'notch_x': 469,
        'notch_y': 804,
        'base_left_margin': 61,
        'base_right_margin': 229,
        'y1': 670,
        'y2': 1050
    },
    'f4': {
        'id': 'f4',
        'key': 'F4',
        'title': 'F4: LINE R (ЛИНИЯ ПРАВЫЙ КАНАЛ)',
        'notch_x': 891,
        'notch_y': 806,
        'base_left_margin': 61,
        'base_right_margin': 229,
        'y1': 670,
        'y2': 1050
    },
    'f6': {
        'id': 'f6',
        'key': 'F6',
        'title': 'F6: OUT R (ВЫХОД ПРАВЫЙ КАНАЛ)',
        'notch_x': 2425,
        'notch_y': 810,
        'base_left_margin': 61,
        'base_right_margin': 229,
        'y1': 670,
        'y2': 1050
    }
}

def smoothstep(e0: float, e1: float, x: np.ndarray) -> np.ndarray:
    """Smooth Hermite cubic interpolation clamped between 0 and 1."""
    t = np.clip((x - e0) / (e1 - e0 + 1e-7), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)

def apply_soft_knee(alpha: np.ndarray, t_floor: float = 0.14, t_knee: float = 0.28) -> np.ndarray:
    """Continuous C1 cubic Hermite soft knee to purge low-level background haze."""
    a = np.clip(alpha, 0.0, 1.0)
    t = np.clip((a - t_floor) / (t_knee - t_floor + 1e-7), 0.0, 1.0)
    g = t * t * (3.0 - 2.0 * t)
    return a * g

def process_fader_shadow(
    fdef: dict,
    panel_fg: np.ndarray,
    panel_bg: np.ndarray,
    left_expand_pct: float = 20.0,
    no_left_cutoff: bool = True,
    t_floor: float = 0.02,
    t_knee: float = 0.10,
    bilateral_d: int = 9,
    bilateral_sigma_c: float = 45.0,
    bilateral_sigma_s: float = 7.0,
    gaussian_sigma: float = 2.2
):
    """
    Extracts shadow plume for a single fader with expanded left margin
    and natural unclipped penumbra.
    """
    nx = fdef['notch_x']
    ny = fdef['notch_y']
    y1, y2 = fdef['y1'], fdef['y2']
    h = y2 - y1 # 380

    # Calculate expanded left margin (+10% to +20%)
    base_l = fdef['base_left_margin'] # 61
    extra_l = int(round(base_l * (left_expand_pct / 100.0)))
    l_margin = base_l + extra_l # e.g. 61 + 12 = 73 px
    r_margin = fdef['base_right_margin'] # 229

    # Coordinate boundaries in full panel
    x1 = nx - l_margin
    x2 = nx + r_margin
    w = x2 - x1 # e.g. 302 px

    # Safeguard bounds
    x1_clamped = max(0, x1)
    x2_clamped = min(panel_fg.shape[1], x2)

    cam_raw = panel_fg[y1:y2, x1_clamped:x2_clamped]
    bg_raw = panel_bg[y1:y2, x1_clamped:x2_clamped]

    # Convert to float32 linear space
    fg_lin = (cam_raw.astype(np.float32) / 255.0) ** 2.2
    bg_lin = (bg_raw.astype(np.float32) / 255.0) ** 2.2

    # Photometric relative luminance (Rec. 709 / sRGB)
    lum_bg = 0.2126 * bg_lin[:, :, 2] + 0.7152 * bg_lin[:, :, 1] + 0.0722 * bg_lin[:, :, 0]
    lum_fg = 0.2126 * fg_lin[:, :, 2] + 0.7152 * fg_lin[:, :, 1] + 0.0722 * fg_lin[:, :, 0]

    # Physical attenuation ratio
    s_raw = np.clip(lum_fg / (lum_bg + 1e-4), 0.0, 1.0)

    # Smoothstep dark slot suppression (prevents internal slit artifacts)
    w_slot = smoothstep(0.005, 0.020, lum_bg)
    s_clean = w_slot * s_raw + (1.0 - w_slot) * 1.0
    atten_raw = np.clip(1.0 - s_clean, 0.0, 1.0)

    # Bilateral smoothing for aluminum brush grain
    s_u8 = (s_clean * 255.0).astype(np.uint8)
    s_bilateral = cv2.bilateralFilter(s_u8, d=bilateral_d, sigmaColor=bilateral_sigma_c, sigmaSpace=bilateral_sigma_s)

    # Gaussian penumbra smoothing
    s_smooth = cv2.GaussianBlur(s_bilateral, (7, 7), gaussian_sigma)
    s_alpha_raw = (255 - s_smooth).astype(np.float32) / 255.0

    # Horizontal Windowing:
    # 1. Left flank: natural physical falloff (NO artificial cutoff if no_left_cutoff is True!)
    x_coords = np.arange(w)[None, :].astype(np.float32)
    if not no_left_cutoff:
        # Legacy left cutoff if explicitly requested
        w_left = smoothstep(8.0, 18.0, x_coords)
    else:
        # Full natural left boundary, zero cutoff
        w_left = 1.0

    # 2. Right flank: gentle roll-off at the very edge to safeguard against screws (x > 260 from notch)
    w_right = 1.0 - smoothstep(w - 30.0, w - 5.0, x_coords)

    s_alpha_windowed = s_alpha_raw * w_left * w_right

    # Soft Knee below 10% opacity (completely purges gray veil)
    s_alpha_perfect = apply_soft_knee(s_alpha_windowed, t_floor=t_floor, t_knee=t_knee)

    # Standalone RGBA shadow sprite (RGB = [0, 0, 0], Alpha = shadow opacity)
    shadow_tight_alpha = np.clip(s_alpha_perfect * 255.0, 0, 255).astype(np.uint8)
    shadow_rgba = np.zeros((h, w, 4), dtype=np.uint8)
    shadow_rgba[:, :, 3] = shadow_tight_alpha

    return {
        'shadow_rgba': shadow_rgba,
        'alpha_map': s_alpha_perfect,
        'atten_raw': atten_raw,
        'cam_crop': cam_raw,
        'bg_crop': bg_raw,
        'width': w,
        'height': h,
        'left_margin': l_margin,
        'extra_left_px': extra_l,
        'notch_rel_x': l_margin
    }

def main():
    parser = argparse.ArgumentParser(description="Extract clean fader shadow sprites from RAW panel photos.")
    parser.add_argument("--panel-fg", type=str, default=DEFAULT_FG, help="Foreground photo with faders at pos 0 (e.g. frame 0726)")
    parser.add_argument("--panel-bg", type=str, default=DEFAULT_BG, help="Background clean plate photo (e.g. frame 0724)")
    parser.add_argument("--master-cap", type=str, default=DEFAULT_CAP, help="Path to master cap sprite for composite test")
    parser.add_argument("--output-dir", type=str, default=DEFAULT_OUT, help="Output directory for generated sprites")
    parser.add_argument("--faders", type=str, default="f2,f4,f6", help="Comma-separated fader IDs to extract (e.g. 'f2,f4,f6')")
    parser.add_argument("--left-expand-pct", type=float, default=20.0, help="Percentage to expand the left margin (e.g. 15.0 or 20.0)")
    parser.add_argument("--no-left-cutoff", action="store_true", default=True, help="Do NOT cut off shadow along the left edge")
    parser.add_argument("--legacy-left-cutoff", action="store_false", dest="no_left_cutoff", help="Apply legacy harsh left cutoff")
    parser.add_argument("--knee-floor", type=float, default=0.14, help="Soft knee floor threshold (default: 0.02)")
    parser.add_argument("--knee-ceiling", type=float, default=0.28, help="Soft knee ceiling threshold (default: 0.10)")
    parser.add_argument("--target-2x-w", type=int, default=146, help="Retina 2x target width in px (default: 146)")
    parser.add_argument("--generate-audit", action="store_true", default=True, help="Generate visual verification sheet")
    parser.add_argument("--update-cap-padding", action="store_true", default=True, help="Update cap sprite with matching left padding")

    args = parser.parse_args()

    os.makedirs(args.output_dir, exist_ok=True)

    print("=================================================================")
    print("TapeDb VST - Fader Shadow Extraction Pipeline")
    print("=================================================================")
    print(f"Foreground panel : {args.panel_fg}")
    print(f"Background panel : {args.panel_bg}")
    print(f"Output directory : {args.output_dir}")
    print(f"Left expansion   : +{args.left_expand_pct:.1f}%")
    print(f"No left cutoff   : {args.no_left_cutoff}")
    print(f"Soft Knee        : [{args.knee_floor:.2f} .. {args.knee_ceiling:.2f}]")
    print("-----------------------------------------------------------------")

    # Load panel images
    if not os.path.exists(args.panel_fg):
        sys.exit(f"Error: Foreground panel not found at {args.panel_fg}")
    if not os.path.exists(args.panel_bg):
        sys.exit(f"Error: Background panel not found at {args.panel_bg}")

    panel_fg = cv2.imread(args.panel_fg)
    panel_bg = cv2.imread(args.panel_bg)
    print(f"Loaded panels: FG={panel_fg.shape}, BG={panel_bg.shape}")

    # Load master cap if available
    master_cap = None
    if os.path.exists(args.master_cap):
        master_cap = cv2.imread(args.master_cap, cv2.IMREAD_UNCHANGED)
        print(f"Loaded Master Cap: shape={master_cap.shape}")

    target_faders = [f.strip().lower() for f in args.faders.split(",") if f.strip().lower() in FADERS_REGISTRY]
    if not target_faders:
        sys.exit("Error: No valid faders specified in --faders.")

    results = {}
    extra_left_px = 0

    for fid in target_faders:
        fdef = FADERS_REGISTRY[fid]
        fkey = fdef['key']
        print(f"\nProcessing [{fkey}] {fdef['title']}...")

        res = process_fader_shadow(
            fdef=fdef,
            panel_fg=panel_fg,
            panel_bg=panel_bg,
            left_expand_pct=args.left_expand_pct,
            no_left_cutoff=args.no_left_cutoff,
            t_floor=args.knee_floor,
            t_knee=args.knee_ceiling
        )
        results[fid] = res
        extra_left_px = res['extra_left_px']

        sh_master = res['shadow_rgba']
        h, w = sh_master.shape[:2]

        # 1. Save RAW Master Sprite
        p_master = os.path.join(args.output_dir, f"juce_fader_shadow_{fkey}_master.png")
        cv2.imwrite(p_master, sh_master)

        # 2. Save Retina 2x Sprite
        t2_w = args.target_2x_w
        t2_h = int(round(h * (t2_w / float(w))))
        sh_2x = cv2.resize(sh_master, (t2_w, t2_h), interpolation=cv2.INTER_LANCZOS4)
        p_2x = os.path.join(args.output_dir, f"juce_fader_shadow_{fid}_2x.png")
        cv2.imwrite(p_2x, sh_2x)

        # 3. Save Standard 1x Sprite
        t1_w = t2_w // 2
        t1_h = t2_h // 2
        sh_1x = cv2.resize(sh_master, (t1_w, t1_h), interpolation=cv2.INTER_AREA)
        p_1x = os.path.join(args.output_dir, f"juce_fader_shadow_{fid}_1x.png")
        cv2.imwrite(p_1x, sh_1x)

        print(f" -> Master : {p_master} ({w}x{h})")
        print(f" -> 2x     : {p_2x} ({t2_w}x{t2_h})")
        print(f" -> 1x     : {p_1x} ({t1_w}x{t1_h})")

    # If requested and master cap exists, pad cap sprite on left to match shadow origin exactly
    if args.update_cap_padding and master_cap is not None:
        # Guarantee pristine unpadded base cap (290 px) even on repeated runs
        base_cap = master_cap[:, -290:] if master_cap.shape[1] >= 290 else master_cap
        cap_h, cap_w = base_cap.shape[:2]
        if extra_left_px > 0:
            print(f"\nSynchronizing Cap sprite with extra left padding (+{extra_left_px} px)...")
            pad_left = np.zeros((cap_h, extra_left_px, 4), dtype=np.uint8)
            cap_synced_master = np.hstack([pad_left, base_cap])
        else:
            cap_synced_master = base_cap.copy()

        cap_master_path = os.path.join(args.output_dir, "juce_fader_cap_master.png")
        cv2.imwrite(cap_master_path, cap_synced_master)

        cap_2x = cv2.resize(cap_synced_master, (t2_w, t2_h), interpolation=cv2.INTER_LANCZOS4)
        cap_1x = cv2.resize(cap_synced_master, (t1_w, t1_h), interpolation=cv2.INTER_AREA)

        cv2.imwrite(os.path.join(args.output_dir, "juce_fader_cap_2x.png"), cap_2x)
        cv2.imwrite(os.path.join(args.output_dir, "juce_fader_cap_1x.png"), cap_1x)
        print(f" -> Synced Cap Master : ({cap_synced_master.shape[1]}x{cap_synced_master.shape[0]})")
        print(f" -> Synced Cap 2x     : ({cap_2x.shape[1]}x{cap_2x.shape[0]})")
        print(f" -> Synced Cap 1x     : ({cap_1x.shape[1]}x{cap_1x.shape[0]})")

    # Generate Audit Sheet
    if args.generate_audit:
        print("\nGenerating multi-panel audit sheet...")
        row_strips = []
        cap_for_comp = cv2.imread(os.path.join(args.output_dir, "juce_fader_cap_master.png"), cv2.IMREAD_UNCHANGED)

        def add_col_header(img, txt, col=(255, 255, 255)):
            hdr = np.zeros((30, img.shape[1], 3), dtype=np.uint8)
            cv2.putText(hdr, txt, (6, 20), cv2.FONT_HERSHEY_SIMPLEX, 0.38, col, 1, cv2.LINE_AA)
            return np.vstack([hdr, img])

        for fid in target_faders:
            res = results[fid]
            fdef = FADERS_REGISTRY[fid]
            cam_crop = res['cam_crop']
            bg_crop = res['bg_crop']
            atten_raw = res['atten_raw']
            alpha_map = res['alpha_map']
            w = res['width']
            h = res['height']

            # Col 1: RAW Photo
            c1 = add_col_header(cam_crop.copy(), "1. ФОТО RAW (0726)")

            # Col 2: Clean background plate
            c2 = add_col_header(bg_crop.copy(), "2. ЧИСТЫЙ ФОН (0724)")

            # Col 3: Attenuation raw ratio
            att_u8 = (np.clip(atten_raw * 255.0, 0, 255)).astype(np.uint8)
            c3 = add_col_header(cv2.applyColorMap(att_u8, cv2.COLORMAP_INFERNO), "3. RAW RATIO (INFERNO)", (0, 140, 255))

            # Col 4: Final shadow map with soft knee (Inferno)
            sh_u8 = (np.clip(alpha_map * 255.0, 0, 255)).astype(np.uint8)
            c4 = add_col_header(cv2.applyColorMap(sh_u8, cv2.COLORMAP_INFERNO), f"4. SHADOW (+{args.left_expand_pct:.0f}% L)", (0, 255, 255))

            # Col 5: Shadow on neutral white (verifying zero veil)
            white_sh = np.repeat((255.0 * (1.0 - alpha_map[:, :, None])).astype(np.uint8), 3, axis=2)
            c5 = add_col_header(white_sh, "5. ТЕНЬ НА БЕЛОМ", (255, 220, 100))

            # Col 6: Multiplicative test on clean panel
            bg_shaded = (bg_crop.astype(np.float32) * (1.0 - alpha_map[:, :, None])).astype(np.uint8)
            c6 = add_col_header(bg_shaded, "6. ТЕНЬ НА МЕТАЛЛЕ", (255, 140, 255))

            # Col 7: Two-pass composite test (Shadow + Cap)
            if cap_for_comp is not None and cap_for_comp.shape[:2] == (h, w):
                cap_a = (cap_for_comp[:, :, 3].astype(np.float32) / 255.0)[:, :, None]
                cap_rgb = cap_for_comp[:, :, :3].astype(np.float32)
                comp = (cap_rgb * cap_a + bg_shaded.astype(np.float32) * (1.0 - cap_a)).astype(np.uint8)
            else:
                comp = bg_shaded
            c7 = add_col_header(comp, "7. СБОРКА ТЕНЬ+КОЛПАЧОК", (100, 255, 100))

            strip = np.hstack([c1, c2, c3, c4, c5, c6, c7])

            row_banner = np.zeros((36, strip.shape[1], 3), dtype=np.uint8)
            cv2.putText(row_banner, f"{fdef['title']} | ПОЛОЖЕНИЕ 0 | КОРРЕКТНЫЙ ЛЕВЫЙ КРАЙ (+{args.left_expand_pct:.0f}%, {w}x{h} px)",
                        (12, 23), cv2.FONT_HERSHEY_SIMPLEX, 0.44, (255, 220, 120), 1, cv2.LINE_AA)
            row_block = np.vstack([row_banner, strip])
            row_strips.append(row_block)

        banner_main = np.zeros((64, row_strips[0].shape[1], 3), dtype=np.uint8)
        cv2.putText(banner_main, "THREE RIGHT FADERS SHADOW SPRITES (REPRODUCIBLE PIPELINE AUDIT)",
                    (16, 28), cv2.FONT_HERSHEY_SIMPLEX, 0.65, (255, 255, 255), 2, cv2.LINE_AA)
        cv2.putText(banner_main, f"Unclipped Left Edge | Left Margin Expanded by +{args.left_expand_pct:.0f}% | Soft Knee 10% | Two-pass Synchronized",
                    (16, 50), cv2.FONT_HERSHEY_SIMPLEX, 0.38, (160, 255, 160), 1, cv2.LINE_AA)

        row_sep = np.zeros((14, row_strips[0].shape[1], 3), dtype=np.uint8)
        final_audit = np.vstack([banner_main, row_strips[0], row_sep, row_strips[1], row_sep, row_strips[2]])

        audit_out = os.path.join(args.output_dir, "three_right_faders_shadow_audit.jpg")
        cv2.imwrite(audit_out, final_audit, [cv2.IMWRITE_JPEG_QUALITY, 94])
        print(f" -> Audit Sheet saved to : {audit_out} (shape {final_audit.shape})")

    # Also save a copy of this script in scratch for conversation tracking
    scratch_script = os.path.join(DEFAULT_WORKSPACE, "scratch/extract_fader_shadows.py")
    with open(__file__, "r") as sf, open(scratch_script, "w") as df:
        df.write(sf.read())
    print(f"Pipeline script mirrored to scratch: {scratch_script}")

    print("\n[SUCCESS] Shadow extraction pipeline completed successfully!")

if __name__ == "__main__":
    main()
