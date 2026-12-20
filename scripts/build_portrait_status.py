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

from pathlib import Path

import numpy as np
from PIL import Image, ImageEnhance, ImageFilter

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

# Measured chest overlay centers on the 144x168 portrait bitmap:
#   - Viewer's-left breast center: (37, 130)
#   - Viewer's-right breast center: (77, 144)
PORTRAIT_LEFT_BATT = (37, 130)
PORTRAIT_RIGHT_BATT = (77, 144)

# Framing parameters:
# Crop horizontally to focus on head/wig + torso so face, mustache, wig, and chest
# are large and clear, filling the lower ~80% of the 144x168 display with ~32px
# of clean white headroom above the wig crown for the Bluetooth halo arc.
HEADROOM_PX = 32
CROP_X0 = 96.0
CROP_X1 = 863.0  # 767px wide -> scale ~ 0.1877
CROP_Y0 = 185.0  # Just above main wig crown

# 5-node Bluetooth sparkle halo arc geometry (cleared of top-left layer stack)
BT_ARC_COUNT = 5
BT_CIRCLE_R = 5
BT_SPARKLE_NODES: list[tuple[int, int]] = [
    (50, 19),
    (66, 12),
    (88, 9),
    (110, 12),
    (126, 19),
]
BT_ARC_CX = 88
BT_ARC_CY = 29
BT_ARC_RX = 46
BT_ARC_RY = 20

PORTRAIT_LAYER_NAMES = ("MAIN", "LOWER", "RAISE", "ADJUST", "MOUSE")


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


# Exact 3x5 (inactive layers) & 5x10 (active layer + battery) fonts matching keylog_canvas.c
FONT_3X5: dict[str, tuple[int, ...]] = {
    "A": (0x2, 0x5, 0x7, 0x5, 0x5),
    "D": (0x6, 0x5, 0x5, 0x5, 0x6),
    "E": (0x7, 0x4, 0x6, 0x4, 0x7),
    "I": (0x7, 0x2, 0x2, 0x2, 0x7),
    "J": (0x1, 0x1, 0x1, 0x5, 0x2),
    "L": (0x4, 0x4, 0x4, 0x4, 0x7),
    "M": (0x5, 0x7, 0x5, 0x5, 0x5),
    "N": (0x5, 0x7, 0x7, 0x5, 0x5),
    "O": (0x7, 0x5, 0x5, 0x5, 0x7),
    "R": (0x6, 0x5, 0x6, 0x5, 0x5),
    "S": (0x3, 0x4, 0x2, 0x1, 0x6),
    "T": (0x7, 0x2, 0x2, 0x2, 0x2),
    "U": (0x5, 0x5, 0x5, 0x5, 0x7),
    "W": (0x5, 0x5, 0x7, 0x7, 0x5),
}

FONT_5X10: dict[str, tuple[int, ...]] = {
    "0": (0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
    "1": (0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E),
    "2": (0x0E, 0x11, 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10, 0x1F),
    "3": (0x0E, 0x11, 0x01, 0x01, 0x06, 0x01, 0x01, 0x01, 0x11, 0x0E),
    "4": (0x02, 0x06, 0x06, 0x0A, 0x12, 0x1F, 0x1F, 0x02, 0x02, 0x02),
    "5": (0x1F, 0x10, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x01, 0x11, 0x0E),
    "6": (0x0E, 0x11, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x11, 0x0E),
    "7": (0x1F, 0x01, 0x01, 0x02, 0x02, 0x04, 0x04, 0x08, 0x08, 0x08),
    "8": (0x0E, 0x11, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x11, 0x11, 0x0E),
    "9": (0x0E, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x02, 0x02, 0x0C),
    "-": (0x00, 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00, 0x00, 0x00),
    "A": (0x0E, 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11, 0x11, 0x11),
    "D": (0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E),
    "E": (0x1F, 0x10, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10, 0x10, 0x1F),
    "I": (0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E),
    "J": (0x07, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C),
    "L": (0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F),
    "M": (0x11, 0x1B, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11, 0x11, 0x11),
    "N": (0x11, 0x19, 0x19, 0x15, 0x15, 0x13, 0x13, 0x11, 0x11, 0x11),
    "O": (0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
    "R": (0x1E, 0x11, 0x11, 0x11, 0x1E, 0x14, 0x14, 0x12, 0x12, 0x11),
    "S": (0x0E, 0x11, 0x11, 0x10, 0x0E, 0x01, 0x01, 0x11, 0x11, 0x0E),
    "T": (0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04),
    "U": (0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
    "W": (0x11, 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x1B, 0x1B, 0x11),
}


def draw_pixel(ink: np.ndarray, x: int, y: int, val: int) -> None:
    if 0 <= x < SCREEN_W and 0 <= y < SCREEN_H:
        ink[y, x] = val


def draw_text_3x5(ink: np.ndarray, x0: int, y0: int, text: str) -> None:
    x = x0
    for ch in text.upper():
        rows = FONT_3X5.get(ch)
        if rows is not None:
            for r_i, bits in enumerate(rows):
                for c_i in range(3):
                    if bits & (0x4 >> c_i):
                        draw_pixel(ink, x + c_i, y0 + r_i, 1)
        x += 4


def draw_text_5x10(ink: np.ndarray, x0: int, y0: int, text: str, halo: bool = False) -> None:
    if halo:
        x = x0
        for ch in text.upper():
            rows = FONT_5X10.get(ch)
            if rows is not None:
                for r_i, bits in enumerate(rows):
                    for c_i in range(5):
                        if bits & (0x10 >> c_i):
                            px, py = x + c_i, y0 + r_i
                            for dy in (-1, 0, 1):
                                for dx in (-1, 0, 1):
                                    draw_pixel(ink, px + dx, py + dy, 0)
            x += 6
    x = x0
    for ch in text.upper():
        rows = FONT_5X10.get(ch)
        if rows is not None:
            for r_i, bits in enumerate(rows):
                for c_i in range(5):
                    if bits & (0x10 >> c_i):
                        draw_pixel(ink, x + c_i, y0 + r_i, 1)
        x += 6


def draw_layers_preview(ink: np.ndarray, active_layer: int) -> None:
    y = 5
    for idx, name in enumerate(PORTRAIT_LAYER_NAMES):
        if idx == active_layer:
            y += 1
            draw_text_5x10(ink, 3, y, name)
            y += 12
        else:
            draw_text_3x5(ink, 4, y, name)
            y += 7


def draw_bt_sparkle_preview(
    ink: np.ndarray, cx: int, cy: int, is_active: bool, is_connected: bool
) -> None:
    """Render one Bluetooth sparkle node matching draw_portrait_bt_sparkle() in keylog_canvas.c."""
    if is_active:
        for dy in range(-9, 10):
            draw_pixel(ink, cx, cy + dy, 1)
        for dx in range(-7, 8):
            draw_pixel(ink, cx + dx, cy, 1)
        flare_pts = (
            (-1, -4), (1, -4), (-1, 4), (1, 4),
            (-4, -4), (4, -4), (-4, 4), (4, 4),
            (-3, -3), (-2, -3), (2, -3), (3, -3),
            (-3, 3), (-2, 3), (2, 3), (3, 3),
            (-3, -2), (3, -2), (-3, 2), (3, 2),
            (-4, -1), (4, -1), (-4, 1), (4, 1),
        )
        for dx, dy in flare_pts:
            draw_pixel(ink, cx + dx, cy + dy, 1)
        if is_connected:
            for dx, dy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
                draw_pixel(ink, cx + dx, cy + dy, 1)
        else:
            draw_pixel(ink, cx, cy, 0)
        for dx, dy in ((-2, -2), (2, -2), (-2, 2), (2, 2)):
            draw_pixel(ink, cx + dx, cy + dy, 0)
    else:
        for dx, dy in ((0, -5), (0, 5), (-5, 0), (5, 0)):
            draw_pixel(ink, cx + dx, cy + dy, 1)
        diamond_pts = (
            (-1, -3), (1, -3), (-2, -2), (2, -2),
            (-3, -1), (3, -1), (-3, 1), (3, 1),
            (-2, 2), (2, 2), (-1, 3), (1, 3),
        )
        for dx, dy in diamond_pts:
            draw_pixel(ink, cx + dx, cy + dy, 1)


def draw_battery_text_preview(ink: np.ndarray, cx: int, cy: int, text: str) -> None:
    """Draw 5x10 digits centered at (cx, cy) with a tight 1px white halo around the digits."""
    text_w = len(text) * 6 - 1
    x0 = cx - text_w // 2
    y0 = cy - 5
    draw_text_5x10(ink, x0, y0, text, halo=True)


def enhance_chest_contours(gray_arr: np.ndarray, fg_mask: np.ndarray) -> np.ndarray:
    """
    Preserve crisp lower/outer chest contours and light stippled shading on the
    white t-shirt before Atkinson dithering so the 144x168 C bitmap and 4x preview
    render identical chest definition without washing out to blank white.
    """
    yy, xx = np.mgrid[0:SCREEN_H, 0:SCREEN_W].astype(np.float32)

    def curve_band(
        cx: float, cy: float, rx: float, ry: float, a0: float, a1: float
    ) -> np.ndarray:
        dx = (xx - cx) / rx
        dy = (yy - cy) / ry
        dist = np.sqrt(dx * dx + dy * dy)
        ang = np.degrees(np.arctan2(dy, dx))
        band = np.exp(-0.5 * ((dist - 1.05) / 0.11) ** 2)
        band *= np.clip((dist - 0.93) / 0.07, 0.0, 1.0)
        ang_fade = np.clip((ang - a0) / 18.0, 0.0, 1.0) * np.clip((a1 - ang) / 18.0, 0.0, 1.0)
        return band * ang_fade

    left_shade = curve_band(37.0, 129.0, 16.5, 16.0, 25.0, 195.0)
    right_shade = curve_band(77.0, 143.0, 19.5, 19.0, -10.0, 165.0)
    cleavage = np.exp(
        -0.5 * (((xx - 56.0) / 7.5) ** 2 + ((yy - 137.0) / 9.0) ** 2)
    ) * 0.24

    total_shade = np.clip(0.46 * left_shade + 0.46 * right_shade + cleavage, 0.0, 0.62)
    total_shade *= fg_mask.astype(np.float32)
    return np.clip(gray_arr - total_shade, 0.0, 1.0)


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

    left_batt_x, left_batt_y = PORTRAIT_LEFT_BATT
    right_batt_x, right_batt_y = PORTRAIT_RIGHT_BATT

    # Verify both battery centers lie cleanly inside the foreground torso
    assert fg_mask[left_batt_y, left_batt_x], "LEFT_BATT outside foreground!"
    assert fg_mask[right_batt_y, right_batt_x], "RIGHT_BATT outside foreground!"

    bt_arc_cx = BT_ARC_CX
    bt_arc_cy = BT_ARC_CY
    bt_arc_rx = BT_ARC_RX
    bt_arc_ry = BT_ARC_RY
    bt_nodes = list(BT_SPARKLE_NODES)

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
    gray_arr = enhance_chest_contours(gray_arr, fg_mask)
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

    # Render 4x upscaled verification preview from the EXACT same 144x168 `ink` buffer
    preview_ink = ink.copy()
    draw_layers_preview(preview_ink, active_layer=2)  # RAISE active
    # Sample BT states: profile 0 active+connected (flared starburst), 1..4 unselected (hollow)
    for i, (nx, ny) in enumerate(bt_nodes):
        draw_bt_sparkle_preview(preview_ink, nx, ny, is_active=(i == 0), is_connected=(i == 0))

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
