#!/usr/bin/env python3
"""
TapeDb VST - Export Curated Button Sprites
=========================================
Exports all 17 curated button sprites with subpixel coregistration,
Hermite feathering, and plunger shadow capture into demo_web/assets/.
"""

import os
import json
import cv2
import numpy as np

WORKSPACE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROJECT_FILE = os.path.join(WORKSPACE, "curation_studio/curation_project.json")
PREVIEWS_DIR = os.path.join(WORKSPACE, "curation_studio/cache/previews")
ASSETS_DIR = os.path.join(WORKSPACE, "demo_web/assets")
os.makedirs(ASSETS_DIR, exist_ok=True)

# Main panel bounding box in 1920x1280
PANEL_X1, PANEL_X2 = 540, 1370
PANEL_Y1, PANEL_Y2 = 810, 1100
PANEL_W = PANEL_X2 - PANEL_X1 # 830
PANEL_H = PANEL_Y2 - PANEL_Y1 # 290

# Standard button definitions
BUTTONS_DEFS = {
    "btn_power":     {"x": 574, "y": 842, "w": 62, "h": 60, "name": "СЕТЬ", "group": "power"},
    "btn_speed":     {"x": 660, "y": 835, "w": 70, "h": 90, "name": "Скорость 9/19", "group": "speed"},
    "btn_repeat":    {"x": 1032, "y": 842, "w": 38, "h": 66, "name": "Автоповтор", "group": "transport"},
    "btn_pause":     {"x": 1064, "y": 842, "w": 38, "h": 66, "name": "Пауза", "group": "transport"},
    "btn_direction": {"x": 1134, "y": 842, "w": 37, "h": 66, "name": "Направление", "group": "transport"},
    "btn_rewind":    {"x": 1168, "y": 842, "w": 37, "h": 66, "name": "Перемотка назад", "group": "transport"},
    "btn_ffwd":      {"x": 1202, "y": 842, "w": 37, "h": 66, "name": "Перемотка вперед", "group": "transport"},
    "btn_play":      {"x": 1238, "y": 842, "w": 37, "h": 66, "name": "Воспроизведение", "group": "transport"},
    "btn_stop":      {"x": 1271, "y": 842, "w": 37, "h": 66, "name": "Стоп", "group": "transport"},
    "btn_record":    {"x": 1306, "y": 842, "w": 37, "h": 66, "name": "Запись", "group": "transport"},
    "btn_rec_l":     {"x": 588, "y": 948, "w": 35, "h": 76, "name": "Запись ЛК", "group": "audio"},
    "btn_rec_r":     {"x": 627, "y": 948, "w": 35, "h": 76, "name": "Запись ПК", "group": "audio"},
    "btn_phones_l":  {"x": 1120, "y": 948, "w": 39, "h": 80, "name": "Телефоны ЛК", "group": "audio"},
    "btn_phones_r":  {"x": 1161, "y": 948, "w": 39, "h": 80, "name": "Телефоны ПК", "group": "audio"},
    "btn_tape_l":    {"x": 1204, "y": 948, "w": 38, "h": 80, "name": "Сквозной канал ЛК", "group": "audio"},
    "btn_tape_r":    {"x": 1245, "y": 948, "w": 38, "h": 80, "name": "Сквозной канал ПК", "group": "audio"},
    "btn_nr":        {"x": 1122, "y": 1034, "w": 68, "h": 54, "name": "Шумопонижение (ШП)", "group": "audio"},
}

def make_feathered_rgba(crop_bgr, pad_top=5, pad_bottom=22, pad_left=4, pad_right=4):
    h, w = crop_bgr.shape[:2]
    mask = np.ones((h, w), dtype=np.float32)
    if pad_top > 0:
        y = np.arange(h)[:, None]
        mask *= np.clip(y / float(pad_top), 0.0, 1.0)
    if pad_bottom > 0:
        y = (h - 1 - np.arange(h))[:, None]
        mask *= np.clip(y / float(pad_bottom), 0.0, 1.0)
    if pad_left > 0:
        x = np.arange(w)[None, :]
        mask *= np.clip(x / float(pad_left), 0.0, 1.0)
    if pad_right > 0:
        x = (w - 1 - np.arange(w))[None, :]
        mask *= np.clip(x / float(pad_right), 0.0, 1.0)
    # Hermite S-curve
    mask = mask * mask * (3.0 - 2.0 * mask)
    alpha = (mask * 255.0).astype(np.uint8)
    return np.dstack([crop_bgr, alpha])

def main():
    with open(PROJECT_FILE, "r", encoding="utf-8") as f:
        proj = json.load(f)

    base_frame = proj["base_frame"]
    base_img = cv2.imread(os.path.join(PREVIEWS_DIR, f"{base_frame}.jpg"))
    if base_img is None:
        raise FileNotFoundError(f"Base frame {base_frame} not found")

    # 1. Base clean panel background
    panel_bg = base_img[PANEL_Y1:PANEL_Y2, PANEL_X1:PANEL_X2].copy()
    cv2.imwrite(os.path.join(ASSETS_DIR, "panel_background.jpg"), panel_bg, [cv2.IMWRITE_JPEG_QUALITY, 98])
    print(f"Exported panel_background.jpg ({PANEL_W}x{PANEL_H}) from {base_frame}")

    # Layout registry for demo_web
    layout_manifest = {}

    # Cache loaded candidate frames to avoid redundant disk I/O
    cand_cache = {base_frame: base_img}

    for btn_id, b_def in BUTTONS_DEFS.items():
        cfg = proj["buttons"].get(btn_id, {})
        cand_frame = cfg.get("candidate_frame", base_frame)
        dx = float(cfg.get("dx", 0.0))
        dy = float(cfg.get("dy", 0.0))
        bottom_pad = int(cfg.get("bottom_pad", 22))
        side_pad = int(cfg.get("side_pad", 4))
        base_state_str = cfg.get("base_state", "")
        cand_state_str = cfg.get("candidate_state", "")

        if cand_frame not in cand_cache:
            cand_p = os.path.join(PREVIEWS_DIR, f"{cand_frame}.jpg")
            cand_cache[cand_frame] = cv2.imread(cand_p)

        cand_img = cand_cache[cand_frame]

        bx, by, bw, bh = b_def["x"], b_def["y"], b_def["w"], b_def["h"]
        rel_x = bx - PANEL_X1
        rel_y = by - PANEL_Y1

        # Base Crop
        base_crop = base_img[by:by+bh, bx:bx+bw].copy()

        # Candidate Crop with Subpixel Shift
        cand_crop = cand_img[by:by+bh, bx:bx+bw].copy()
        if abs(dx) > 1e-4 or abs(dy) > 1e-4:
            M = np.float32([[1, 0, dx], [0, 1, dy]])
            cand_crop = cv2.warpAffine(cand_crop, M, (bw, bh), flags=cv2.INTER_LANCZOS4, borderMode=cv2.BORDER_REFLECT)

        # Make Feathered Sprites
        # Top margin is conservative (4-5 px) so it doesn't bleed into upper screws/grooves
        pad_top = 4
        if btn_id in ("btn_power", "btn_speed"):
            pad_top = 3
        
        rgba_base = make_feathered_rgba(base_crop, pad_top=pad_top, pad_bottom=bottom_pad, pad_left=side_pad, pad_right=side_pad)
        rgba_cand = make_feathered_rgba(cand_crop, pad_top=pad_top, pad_bottom=bottom_pad, pad_left=side_pad, pad_right=side_pad)

        # Determine semantic file names
        # Default: base is sprite_a, cand is sprite_b
        # We assign state names for demo_web
        if btn_id == "btn_power":
            file_a = "btn_power_on.png"
            file_b = "btn_power_off.png"
        elif btn_id == "btn_speed":
            file_a = "btn_speed_9.png"
            file_b = "btn_speed_19.png"
        elif btn_id == "btn_repeat":
            file_a = "btn_repeat_off.png"
            file_b = "btn_repeat_on.png"
        elif btn_id == "btn_pause":
            # in 714 pause is lit! in 727 pause is unlit!
            file_a = "btn_pause_lit.png"
            file_b = "btn_pause_unlit.png"
        elif btn_id == "btn_direction":
            file_a = "btn_direction_off.png"
            file_b = "btn_direction_on.png"
        elif btn_id == "btn_rewind":
            file_a = "btn_rewind_off.png"
            file_b = "btn_rewind_on.png"
        elif btn_id == "btn_ffwd":
            file_a = "btn_ffwd_off.png"
            file_b = "btn_ffwd_on.png"
        elif btn_id == "btn_play":
            # in 714 play is unlit, in 716 play is lit
            file_a = "btn_play_unlit.png"
            file_b = "btn_play_lit.png"
        elif btn_id == "btn_stop":
            # in 714 stop is lit, in 739 stop is unlit
            file_a = "btn_stop_lit.png"
            file_b = "btn_stop_unlit.png"
        elif btn_id == "btn_record":
            # in 714 record is unlit, in 716 record is lit
            file_a = "btn_record_unlit.png"
            file_b = "btn_record_lit.png"
        elif btn_id in ("btn_rec_l", "btn_phones_l", "btn_tape_l"):
            # in 714 these are PRESSED! in 715 these are RELEASED!
            file_a = f"{btn_id}_pressed.png"
            file_b = f"{btn_id}_released.png"
        elif btn_id in ("btn_rec_r", "btn_phones_r", "btn_tape_r"):
            # in 714 these are RELEASED! in 716 these are PRESSED!
            file_a = f"{btn_id}_released.png"
            file_b = f"{btn_id}_pressed.png"
        elif btn_id == "btn_nr":
            file_a = "btn_nr_off.png"
            file_b = "btn_nr_on.png"
        else:
            file_a = f"{btn_id}_a.png"
            file_b = f"{btn_id}_b.png"

        cv2.imwrite(os.path.join(ASSETS_DIR, file_a), rgba_base)
        cv2.imwrite(os.path.join(ASSETS_DIR, file_b), rgba_cand)

        layout_manifest[btn_id] = {
            "name": b_def["name"],
            "group": b_def["group"],
            "rel_x": rel_x,
            "rel_y": rel_y,
            "w": bw,
            "h": bh,
            "file_a": file_a,
            "file_b": file_b,
            "base_frame": base_frame,
            "cand_frame": cand_frame,
            "base_state": base_state_str,
            "cand_state": cand_state_str,
            "dx": dx,
            "dy": dy,
            "bottom_pad": bottom_pad,
            "side_pad": side_pad
        }
        print(f"Exported {btn_id:15s} -> {file_a:24s} (base={base_frame}) & {file_b:24s} (cand={cand_frame}, dx={dx}, dy={dy})")

    # Save manifest
    manifest_path = os.path.join(ASSETS_DIR, "curated_buttons_layout.json")
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(layout_manifest, f, indent=2, ensure_ascii=False)
    print(f"Saved layout manifest: {manifest_path}")

if __name__ == "__main__":
    main()
