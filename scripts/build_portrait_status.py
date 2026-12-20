#!/usr/bin/env python3
"""
Convert library/portraits/portrait_status.png into a 144x168 1-bit Sharp MIP C bitmap
for the custom PORTRAIT status profile, with programmatic overlay coordinates
for split battery readouts (centered on each nipple/chest center) and a 5-node
Bluetooth halo arc above the wig.

Outputs:
  - boards/shields/nice_view_gem/assets/portrait_status.h
  - boards/shields/nice_view_gem/assets/portrait_status.c
  - library/previews/portrait_status_preview.png (4x upscaled verification preview)
"""

from __future__ import annotations

import math
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

REPO_ROOT = Path(__file__).resolve().parent.parent
SRC_PATH = REPO_ROOT / "library" / "portraits" / "portrait_status.png"
PREVIEW_DIR = REPO_ROOT / "library" / "previews"
PREVIEW_PATH = PREVIEW_DIR / "portrait_status_preview.png"
ASSETS_DIR = REPO_ROOT / "boards" / "shields" / "nice_view_gem" / "assets"
OUT_H = ASSETS_DIR / "portrait_status.h"
OUT_C = ASSETS_DIR / "portrait_status.c"

SCREEN_W = 144
SCREEN_H = 168
STRIDE = SCREEN_W // 8  # 18 bytes/row
FRAME_BYTES = STRIDE * SCREEN_H  # 3024 bytes
PREVIEW_SCALE = 4

# Measured landmarks on the 863x1152 source cutout (library/portraits/portrait_status.png):
#   - Main wig crown top: y ~ 192, horizontal center x ~ 550 (stray hairs up to y ~ 175)
#   - Viewer's-left nipple/chest center: (252, 686)
#   - Viewer's-right nipple/chest center: (486, 742)
SRC_LEFT_NIPPLE = (252.0, 686.0)
SRC_RIGHT_NIPPLE = (486.0, 742.0)

# Framing parameters:
# Crop horizontally to focus on head/wig + torso so face, mustache, wig, and chest
# are large and clear, filling the lower ~80% of the 144x168 display with ~32px
# of clean white headroom above the wig crown for the Bluetooth halo arc.
HEADROOM_PX = 32
CROP_X0 = 96.0
CROP_X1 = 863.0  # 767px wide -> scale ~ 0.1877
CROP_Y0 = 185.0  # Just above main wig crown

# 5-node Bluetooth halo arc geometry
BT_ARC_COUNT = 5
BT_CIRCLE_R = 5  # 11px diameter (crisp hollow / double-ring / lit halo node)
BT_ARC_START_DEG = 152.0  # Leftmost node (profile 1 / index 0)
BT_ARC_END_DEG = 28.0     # Rightmost node (profile 5 / index 4)


def atkinson_dither(gray: np.ndarray, mask: np.ndarray) -> np.ndarray:
    """
    Atkinson error-diffusion dithering to 1-bit ink array:
      0 = white background
      1 = black ink
    Pixels outside `mask` (transparent cutout background) are locked to pure white (0)
    so no stray error-diffusion speckles bleed into the headroom.
    """
    h, w = gray.shape
    buf = gray.astype(np.float32).copy()
    ink = np.zeros((h, w), dtype=np.uint8)

    for y in range(h):
        for x in range(w):
            if not mask[y, x]:
                buf[y, x] = 255.0
                ink[y, x] = 0
                continue
            old = buf[y, x]
            new = 255.0 if old >= 128.0 else 0.0
            ink[y, x] = 0 if new > 0.0 else 1
            err = (old - new) / 8.0
            if err == 0.0:
                continue
            if x + 1 < w and mask[y, x + 1]:
                buf[y, x + 1] += err
            if x + 2 < w and mask[y, x + 2]:
                buf[y, x + 2] += err
            if y + 1 < h:
                if x - 1 >= 0 and mask[y + 1, x - 1]:
                    buf[y + 1, x - 1] += err
                if mask[y + 1, x]:
                    buf[y + 1, x] += err
                if x + 1 < w and mask[y + 1, x + 1]:
                    buf[y + 1, x + 1] += err
            if y + 2 < h and mask[y + 2, x]:
                buf[y + 2, x] += err

    return ink


def pack_1bit_msb(ink: np.ndarray) -> bytes:
    """Pack (168, 144) 0/1 array into MSB-first 1-bit bytes (18 bytes/row)."""
    h, w = ink.shape
    assert (w, h) == (SCREEN_W, SCREEN_H)
    out = bytearray(FRAME_BYTES)
    for y in range(h):
        row_base = y * STRIDE
        for x in range(w):
            if ink[y, x]:
                out[row_base + (x >> 3)] |= 0x80 >> (x & 7)
    return bytes(out)


# Compact bold 8x8 bitmap digits (matching lv_font_unscii_8 weight) for preview rendering
FONT_8X8 = {
    "0": [0x3C, 0x66, 0x6E, 0x76, 0x66, 0x66, 0x3C, 0x00],
    "1": [0x18, 0x38, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00],
    "2": [0x3C, 0x66, 0x06, 0x1C, 0x30, 0x60, 0x7E, 0x00],
    "3": [0x3C, 0x66, 0x06, 0x1C, 0x06, 0x66, 0x3C, 0x00],
    "4": [0x0C, 0x1C, 0x3C, 0x6C, 0x7E, 0x0C, 0x0C, 0x00],
    "5": [0x7E, 0x60, 0x7C, 0x06, 0x06, 0x66, 0x3C, 0x00],
    "6": [0x3C, 0x60, 0x7C, 0x66, 0x66, 0x66, 0x3C, 0x00],
    "7": [0x7E, 0x06, 0x0C, 0x18, 0x18, 0x18, 0x18, 0x00],
    "8": [0x3C, 0x66, 0x66, 0x3C, 0x66, 0x66, 0x3C, 0x00],
    "9": [0x3C, 0x66, 0x66, 0x3E, 0x06, 0x0C, 0x38, 0x00],
    "-": [0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00],
}


def draw_pixel(ink: np.ndarray, x: int, y: int, val: int) -> None:
    if 0 <= x < SCREEN_W and 0 <= y < SCREEN_H:
        ink[y, x] = val


def draw_circle_outline(ink: np.ndarray, cx: int, cy: int, r: int, val: int = 1) -> None:
    """Midpoint circle outline matching integer Bresenham circle used in C."""
    x = r
    y = 0
    err = 1 - r
    while x >= y:
        for px, py in (
            (cx + x, cy + y), (cx + y, cy + x),
            (cx - y, cy + x), (cx - x, cy + y),
            (cx - x, cy - y), (cx - y, cy - x),
            (cx + y, cy - x), (cx + x, cy - y),
        ):
            draw_pixel(ink, px, py, val)
        y += 1
        if err < 0:
            err += 2 * y + 1
        else:
            x -= 1
            err += 2 * (y - x) + 1


def draw_circle_filled(ink: np.ndarray, cx: int, cy: int, r: int, val: int = 1) -> None:
    r2 = r * r
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            if dx * dx + dy * dy <= r2:
                draw_pixel(ink, cx + dx, cy + dy, val)


def draw_bt_node(ink: np.ndarray, cx: int, cy: int, state: str) -> None:
    """
    Render one Bluetooth halo circle matching firmware states:
      - 'unselected': crisp 1px hollow outline (r = 5)
      - 'active_disc': 2px bold hollow ring + centered 2x2 dot
      - 'active_conn': solid filled inner circle (r = 3) + 1px white gap + 1px outer ring (r = 5)
    """
    # White halo clearance behind ring
    draw_circle_filled(ink, cx, cy, BT_CIRCLE_R + 1, 0)
    if state == "active_conn":
        draw_circle_outline(ink, cx, cy, BT_CIRCLE_R, 1)
        draw_circle_filled(ink, cx, cy, BT_CIRCLE_R - 2, 1)
    elif state == "active_disc":
        draw_circle_outline(ink, cx, cy, BT_CIRCLE_R, 1)
        draw_circle_outline(ink, cx, cy, BT_CIRCLE_R - 1, 1)
        for dy in (0, -1):
            for dx in (0, -1):
                draw_pixel(ink, cx + dx, cy + dy, 1)
    else:
        draw_circle_outline(ink, cx, cy, BT_CIRCLE_R, 1)


def draw_battery_text_preview(ink: np.ndarray, cx: int, cy: int, text: str) -> None:
    """Draw bold 8x8 digits centered at (cx, cy) with tight 2px white padding halo."""
    n = len(text)
    char_w = 8
    text_w = n * char_w
    text_h = 8
    x0 = cx - text_w // 2
    y0 = cy - text_h // 2

    # 2px solid white padding halo behind the digits (corners clipped by 1px)
    pad_x = 2
    pad_y = 2
    rx0 = x0 - pad_x
    ry0 = y0 - pad_y
    rx1 = x0 + text_w + pad_x - 1
    ry1 = y0 + text_h + pad_y - 1
    for py in range(ry0, ry1 + 1):
        for px in range(rx0, rx1 + 1):
            if (px in (rx0, rx1)) and (py in (ry0, ry1)):
                continue
            draw_pixel(ink, px, py, 0)

    for idx, ch in enumerate(text):
        rows = FONT_8X8.get(ch, FONT_8X8["-"])
        gx = x0 + idx * char_w
        for r_i, bits in enumerate(rows):
            for c_i in range(8):
                if bits & (0x80 >> c_i):
                    draw_pixel(ink, gx + c_i, y0 + r_i, 1)


def main() -> None:
    src = Image.open(SRC_PATH).convert("RGBA")
    src_w, src_h = src.size

    # Compute exact uniform scale from horizontal crop
    crop_w = CROP_X1 - CROP_X0
    scale = SCREEN_W / crop_w
    target_h = SCREEN_H - HEADROOM_PX
    crop_h = target_h / scale
    crop_y1 = CROP_Y0 + crop_h

    # Crop source (handle bounds cleanly if crop_y1 > src_h)
    crop_box = (int(round(CROP_X0)), int(round(CROP_Y0)), int(round(CROP_X1)), int(round(crop_y1)))
    cropped = src.crop(crop_box)
    resized = cropped.resize((SCREEN_W, target_h), Image.Resampling.LANCZOS)

    # Composite onto 144x168 pure white background with HEADROOM_PX at top
    canvas_rgba = Image.new("RGBA", (SCREEN_W, SCREEN_H), (255, 255, 255, 255))
    canvas_rgba.alpha_composite(resized, (0, HEADROOM_PX))

    # Build foreground alpha mask on the 144x168 frame
    alpha_full = Image.new("L", (SCREEN_W, SCREEN_H), 0)
    alpha_full.paste(resized.split()[3], (0, HEADROOM_PX))
    alpha_arr = np.array(alpha_full)
    fg_mask = alpha_arr >= 48

    # Programmatically measure actual wig top & horizontal center on the 144x168 bitmap
    fg_ys, fg_xs = np.where(fg_mask)
    wig_top_y = int(fg_ys.min())
    # Top 24px of foreground is the wig crown; measure its horizontal center
    crown_mask = fg_mask & (np.arange(SCREEN_H)[:, None] < wig_top_y + 24)
    _, crown_xs = np.where(crown_mask)
    wig_cx = int(round(float(crown_xs.mean())))

    # Map source nipple coordinates to exact 144x168 destination pixels
    def map_pt(pt: tuple[float, float]) -> tuple[int, int]:
        dx = int(round((pt[0] - CROP_X0) * scale))
        dy = int(round(HEADROOM_PX + (pt[1] - CROP_Y0) * scale))
        return dx, dy

    left_batt_x, left_batt_y = map_pt(SRC_LEFT_NIPPLE)
    right_batt_x, right_batt_y = map_pt(SRC_RIGHT_NIPPLE)

    # Verify both battery centers lie cleanly inside the foreground torso
    assert fg_mask[left_batt_y, left_batt_x], "LEFT_BATT outside foreground!"
    assert fg_mask[right_batt_y, right_batt_x], "RIGHT_BATT outside foreground!"

    # Compute Bluetooth halo arc centered directly above the wig crown
    # Keep all 5 circles comfortably within x in [8, 135] and y in [6, wig_top_y - 2]
    bt_arc_cx = min(max(wig_cx, 54), SCREEN_W - 54)
    bt_arc_rx = 46
    bt_arc_ry = 20
    bt_arc_cy = wig_top_y - 3  # Apex of ellipse sits at bt_arc_cy - bt_arc_ry (~9..12px from top)

    # Compute the 5 evenly spaced node centers along the arc (152 deg -> 28 deg)
    bt_nodes: list[tuple[int, int]] = []
    for i in range(BT_ARC_COUNT):
        t = i / (BT_ARC_COUNT - 1)
        deg = BT_ARC_START_DEG + t * (BT_ARC_END_DEG - BT_ARC_START_DEG)
        rad = math.radians(deg)
        nx = int(round(bt_arc_cx + bt_arc_rx * math.cos(rad)))
        ny = int(round(bt_arc_cy - bt_arc_ry * math.sin(rad)))
        bt_nodes.append((nx, ny))

    # Convert to luminance and tune tone curve for crisp 1-bit Sharp MIP rendering:
    # - Slight unsharp mask to preserve eyes, mustache, wig curls, and collar folds
    # - Gentle contrast + highlight lift so the white t-shirt stays bright/clean
    #   while skin shading, mustache, eyes, and shirt contours remain crisp
    gray_img = canvas_rgba.convert("L")
    gray_img = gray_img.filter(ImageFilter.UnsharpMask(radius=1.1, percent=150, threshold=2))
    gray_img = ImageEnhance.Contrast(gray_img).enhance(1.24)

    gray_arr = np.array(gray_img, dtype=np.float32) / 255.0
    # Gentle gamma + highlight roll-off: keeps white t-shirt highlights clean while preserving
    # white wig curl shading, mustache, eyes, and shirt contours
    gray_arr = np.power(np.clip(gray_arr, 0.0, 1.0), 0.98)
    gray_arr = np.clip((gray_arr - 0.03) / 0.92, 0.0, 1.0)
    gray_u8 = (gray_arr * 255.0).astype(np.float32)

    # Apply Atkinson dithering
    ink = atkinson_dither(gray_u8, fg_mask)

    # Pack to 1-bit C array
    packed = pack_1bit_msb(ink)

    # Write generated header and C source
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    nodes_init = ", ".join(f"{{{nx}, {ny}}}" for nx, ny in bt_nodes)

    h_content = f"""/* Auto-generated by scripts/build_portrait_status.py — do not edit manually. */
#pragma once

#include <stdint.h>

#define PORTRAIT_W           {SCREEN_W}U
#define PORTRAIT_H           {SCREEN_H}U
#define PORTRAIT_STRIDE      {STRIDE}U
#define PORTRAIT_BYTES       {FRAME_BYTES}U

/* Exact overlay center coordinates measured on the 144x168 portrait bitmap */
#define LEFT_BATT_X          {left_batt_x}
#define LEFT_BATT_Y          {left_batt_y}
#define RIGHT_BATT_X         {right_batt_x}
#define RIGHT_BATT_Y         {right_batt_y}

/* Elliptical Bluetooth halo arc centered directly above the wig crown */
#define BT_ARC_CX            {bt_arc_cx}
#define BT_ARC_CY            {bt_arc_cy}
#define BT_ARC_RX            {bt_arc_rx}
#define BT_ARC_RY            {bt_arc_ry}
#define BT_ARC_COUNT         {BT_ARC_COUNT}U
#define BT_CIRCLE_R          {BT_CIRCLE_R}

struct portrait_bt_node {{
    int16_t x;
    int16_t y;
}};

/* Precomputed 5-node halo centers from BT_ARC_CX/CY/RX/RY (avoids libm in firmware). */
extern const struct portrait_bt_node portrait_bt_nodes[BT_ARC_COUNT];

/*
 * Full-screen 144x168 1-bit MSB-first monochrome portrait bitmap ({FRAME_BYTES} B Flash).
 * Bit 0 = background (white in Light Mode, black in Dark Mode).
 * Bit 1 = foreground ink (black in Light Mode, white in Dark Mode).
 */
extern const uint8_t portrait_status_bitmap[PORTRAIT_BYTES];
"""
    OUT_H.write_text(h_content, encoding="utf-8")

    # Format C byte array cleanly (18 bytes per row = 1 scanline per line)
    c_lines = [
        "/* Auto-generated by scripts/build_portrait_status.py — do not edit manually. */",
        '#include "portrait_status.h"',
        "",
        f"const struct portrait_bt_node portrait_bt_nodes[BT_ARC_COUNT] = {{ {nodes_init} }};",
        "",
        "const uint8_t portrait_status_bitmap[PORTRAIT_BYTES] = {",
    ]
    for row in range(SCREEN_H):
        chunk = packed[row * STRIDE : (row + 1) * STRIDE]
        hex_str = ", ".join(f"0x{b:02X}" for b in chunk)
        c_lines.append(f"    {hex_str},")
    c_lines.append("};")
    c_lines.append("")
    OUT_C.write_text("\n".join(c_lines), encoding="utf-8")

    # Render 4x upscaled verification preview with sample battery ("98", "84") and BT halo
    preview_ink = ink.copy()
    # Sample BT states: profile 0 connected (lit halo), 1..4 unselected (hollow)
    for i, (nx, ny) in enumerate(bt_nodes):
        state = "active_conn" if i == 0 else "unselected"
        draw_bt_node(preview_ink, nx, ny, state)

    draw_battery_text_preview(preview_ink, left_batt_x, left_batt_y, "98")
    draw_battery_text_preview(preview_ink, right_batt_x, right_batt_y, "84")

    # Convert 0=white(255), 1=black(0) to RGB and upscale 4x with nearest-neighbor
    preview_l = np.where(preview_ink == 1, 0, 255).astype(np.uint8)
    preview_img = Image.fromarray(preview_l, mode="L").convert("RGB")
    preview_up = preview_img.resize(
        (SCREEN_W * PREVIEW_SCALE, SCREEN_H * PREVIEW_SCALE), Image.Resampling.NEAREST
    )
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
    preview_up.save(PREVIEW_PATH)

    print(f"Source: {src_w}x{src_h} -> cropped ({CROP_X0:.0f},{CROP_Y0:.0f})-({CROP_X1:.0f},{crop_y1:.0f}), scale={scale:.4f}")
    print(f"Wig top y={wig_top_y}, wig crown cx={wig_cx}, fill={(SCREEN_H - wig_top_y) / SCREEN_H * 100:.1f}%")
    print(f"LEFT_BATT  = ({left_batt_x}, {left_batt_y})")
    print(f"RIGHT_BATT = ({right_batt_x}, {right_batt_y})")
    print(f"BT_ARC     = cx={bt_arc_cx}, cy={bt_arc_cy}, rx={bt_arc_rx}, ry={bt_arc_ry}")
    print(f"BT_NODES   = {bt_nodes}")
    print(f"Wrote {OUT_H.relative_to(REPO_ROOT)}, {OUT_C.relative_to(REPO_ROOT)}, {PREVIEW_PATH.relative_to(REPO_ROOT)}")


if __name__ == "__main__":
    main()
