#!/usr/bin/env python3
"""
Build 5 keystroke-actuated 144x168 1-bit monochrome fight frames for the BRAWL
profile (Homestar Runner vs. Strong Bad) directly from library/portraits/homestar_strongbad_ref.png.

Outputs:
  - boards/shields/nice_view_gem/assets/brawl_frames.h
  - boards/shields/nice_view_gem/assets/brawl_frames.c
  - library/previews/brawl_preview.gif (4x upscaled animated preview)
"""

from __future__ import annotations

from collections import deque
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

REPO_ROOT = Path(__file__).resolve().parent.parent
REF_PATH = REPO_ROOT / "library" / "portraits" / "homestar_strongbad_ref.png"
PREVIEW_DIR = REPO_ROOT / "library" / "previews"
PREVIEW_GIF_PATH = PREVIEW_DIR / "brawl_preview.gif"
ASSETS_DIR = REPO_ROOT / "boards" / "shields" / "nice_view_gem" / "assets"
OUT_H = ASSETS_DIR / "brawl_frames.h"
OUT_C = ASSETS_DIR / "brawl_frames.c"

SCREEN_W = 144
SCREEN_H = 168
SS = 4  # 4x supersampling canvas (576x672) for sub-pixel clean part articulation
CANVAS_W = SCREEN_W * SS
CANVAS_H = SCREEN_H * SS
PREVIEW_UPSCALE = 4

FRAME_NAMES = [
    "FRAME_IDLE",
    "FRAME_HS_PUNCH_1",
    "FRAME_SB_PUNCH_1",
    "FRAME_HS_PUNCH_2",
    "FRAME_SB_PUNCH_2",
]


def flood_component(allowed: np.ndarray, seeds: list[tuple[int, int]]) -> np.ndarray:
    """8-connected flood fill within `allowed` boolean mask starting from `seeds`."""
    h, w = allowed.shape
    out = np.zeros((h, w), dtype=bool)
    q: deque[tuple[int, int]] = deque()
    for sy, sx in seeds:
        for dy in range(-2, 3):
            for dx in range(-2, 3):
                ny, nx = sy + dy, sx + dx
                if 0 <= ny < h and 0 <= nx < w and allowed[ny, nx] and not out[ny, nx]:
                    out[ny, nx] = True
                    q.append((ny, nx))
    while q:
        cy, cx = q.popleft()
        for dy in (-1, 0, 1):
            ny = cy + dy
            if ny < 0 or ny >= h:
                continue
            for dx in (-1, 0, 1):
                if dy == 0 and dx == 0:
                    continue
                nx = cx + dx
                if 0 <= nx < w and allowed[ny, nx] and not out[ny, nx]:
                    out[ny, nx] = True
                    q.append((ny, nx))
    return out


def extract_rig_parts(ref_im: Image.Image) -> dict[str, Image.Image]:
    """
    Segment Homestar Runner and Strong Bad directly from the reference RGBA PNG
    into articulated high-resolution puppet layers (preserving exact source art).
    """
    arr = np.array(ref_im.convert("RGBA"))
    H, W, _ = arr.shape
    R = arr[:, :, 0].astype(int)
    G = arr[:, :, 1].astype(int)
    B = arr[:, :, 2].astype(int)
    A = arr[:, :, 3].astype(int)

    ys_grid = np.arange(H)[:, None]
    xs_grid = np.arange(W)[None, :]
    # Keep character pixels + anti-aliased thin grey propeller strokes at top; drop ground shadow
    char_mask = (A >= 115) | ((A >= 35) & (ys_grid < 54) & (np.abs(R - B) < 25))

    # 1. Connected-component flood fill for Homestar Runner (left character)
    hs_mask = np.zeros((H, W), dtype=bool)
    hs_seeds = [
        (70, 185),   # white head
        (160, 180),  # red star shirt
        (270, 150),  # left leg
        (270, 190),  # right leg
        (11, 218),   # propeller top blade
        (28, 244),   # propeller right blade
        (18, 208),   # propeller stem
        (22, 160),   # red hat brim
    ]
    q: deque[tuple[int, int]] = deque()
    for sy, sx in hs_seeds:
        for dy in range(-2, 3):
            for dx in range(-2, 3):
                ny, nx = sy + dy, sx + dx
                if 0 <= ny < H and 0 <= nx < W and char_mask[ny, nx] and not hs_mask[ny, nx]:
                    hs_mask[ny, nx] = True
                    q.append((ny, nx))

    while q:
        cy, cx = q.popleft()
        for dy in (-1, 0, 1):
            ny = cy + dy
            if ny < 0 or ny >= H:
                continue
            for dx in (-1, 0, 1):
                if dy == 0 and dx == 0:
                    continue
                nx = cx + dx
                if nx < 0 or nx >= W or hs_mask[ny, nx] or not char_mask[ny, nx]:
                    continue
                if ny >= 232:
                    if nx > 299:
                        continue
                    r, g, b = R[ny, nx], G[ny, nx], B[ny, nx]
                    if (r - b) > 25 and r > 70:
                        continue
                    if max(r, g, b) < 75 and b < r + 15:
                        continue
                    if ny >= 415 and nx >= 290 and (b - r) <= 20:
                        continue
                hs_mask[ny, nx] = True
                q.append((ny, nx))

    sb_mask = (A >= 115) & (~hs_mask)

    # Remove 1px anti-aliased light seam pixels where Homestar overlapped SB's lower glove & boot
    seam_zone = ((ys_grid >= 290) & (ys_grid <= 360) & (xs_grid <= 215)) | (
        (ys_grid >= 385) & (ys_grid <= 435) & (xs_grid <= 298)
    )
    sb_clean_mask = sb_mask & ~(seam_zone & (R > 160) & (G > 120) & (B > 120) & (ys_grid < 423))

    def mask_to_rgba(m: np.ndarray) -> Image.Image:
        out = np.zeros_like(arr)
        out[m] = arr[m]
        # Boost thin propeller stroke alpha so downsampling keeps propeller crisp
        prop_zone = m & (ys_grid < 55)
        out[prop_zone, 3] = 255
        out[m, 3] = np.maximum(out[m, 3], 225)
        return Image.fromarray(out, "RGBA")

    # Split Homestar in original 512x462 space, then horizontally flip all parts together:
    is_hat_color = ((R - B) > 35) | ((B - R) > 22)
    is_propeller = (ys_grid < 55) & (xs_grid >= 198) & (ys_grid < 18 + (xs_grid - 198) * 0.85)
    beanie_raw = hs_mask & (ys_grid < 75) & (is_hat_color | is_propeller)
    is_hs_eye = (
        (R < 65) & (G < 65) & (B < 65)
        & (xs_grid >= 162) & (xs_grid <= 187)
        & (ys_grid >= 33) & (ys_grid <= 58)
    )
    beanie_pil = Image.fromarray((beanie_raw * 255).astype(np.uint8), "L").filter(ImageFilter.MaxFilter(3))
    hs_beanie_mask = hs_mask & (ys_grid < 76) & (np.array(beanie_pil) > 128) & (~is_hs_eye)

    collar_y = 104.5 + 0.125 * (xs_grid - 135)
    hs_torso_seed = hs_mask & (ys_grid >= collar_y) & (ys_grid <= 228) & (
        ((R - B) > 35) | ((xs_grid >= 122) & (xs_grid <= 192) & (ys_grid >= 120) & (ys_grid <= 195))
    )
    torso_pil = Image.fromarray((hs_torso_seed * 255).astype(np.uint8), "L").filter(ImageFilter.MaxFilter(3))
    hs_torso_mask = hs_mask & (ys_grid >= collar_y - 1.0) & (ys_grid <= 228) & (np.array(torso_pil) > 128)

    hs_head_mask = hs_mask & (ys_grid < 118) & (~hs_beanie_mask) & (~hs_torso_mask)
    hs_legs_mask = hs_mask & (ys_grid >= 212) & (~hs_torso_mask)

    hs_beanie_im = mask_to_rgba(hs_beanie_mask)
    hs_torso_im = mask_to_rgba(hs_torso_mask)

    # Extend hs_head crown (under beanie) and neck base (tucked BEHIND hs_torso collar!)
    hs_head_im = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    hdraw = ImageDraw.Draw(hs_head_im)
    hdraw.chord(
        [154, 18, 232, 92],
        start=180,
        end=360,
        fill=(255, 255, 255, 255),
        outline=(110, 110, 110, 255),
        width=3,
    )
    hdraw.polygon(
        [(139, 98), (221, 110), (218, 130), (142, 122)],
        fill=(255, 255, 255, 255),
        outline=(110, 110, 110, 255),
    )
    hs_head_im = Image.alpha_composite(hs_head_im, mask_to_rgba(hs_head_mask))

    # Extend top of white legs upward behind red shirt hem so torso lean has zero waist gap
    hs_legs_im = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ldraw = ImageDraw.Draw(hs_legs_im)
    ldraw.polygon(
        [(156, 204), (171, 204), (168, 230), (151, 230)],
        fill=(255, 255, 255, 255),
        outline=(110, 110, 110, 255),
    )
    ldraw.polygon(
        [(179, 204), (199, 204), (201, 230), (179, 230)],
        fill=(255, 255, 255, 255),
        outline=(110, 110, 110, 255),
    )
    hs_legs_im = Image.alpha_composite(hs_legs_im, mask_to_rgba(hs_legs_mask))

    # Horizontally flip ALL Homestar layers so Homestar faces RIGHT toward Strong Bad
    hs_beanie_im = hs_beanie_im.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    hs_head_im = hs_head_im.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    hs_torso_im = hs_torso_im.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    hs_legs_im = hs_legs_im.transpose(Image.Transpose.FLIP_LEFT_RIGHT)

    # 2. Split Strong Bad via exact connected-component flood fill!
    # Mask stops cleanly above his peach neck at y=235, and has a 100% transparent gap from his raised glove!
    sb_head_mask = flood_component(sb_clean_mask & (ys_grid <= 235), [(40, 310), (110, 275), (185, 318)])
    sb_head_im = mask_to_rgba(sb_head_mask)

    # Raised right-side arm + cuffed oversized boxing glove (flood-filled from glove at (195, 440))
    rear_arm_allowed = sb_clean_mask & (~sb_head_mask) & (
        (xs_grid >= 390)
        | ((xs_grid >= 356) & (ys_grid >= 224) & (ys_grid <= 278) & ((ys_grid - 235) < (xs_grid - 348) * 1.25))
    )
    sb_arm_rear_mask = flood_component(rear_arm_allowed, [(195, 440), (240, 405)])
    sb_arm_rear_im = mask_to_rgba(sb_arm_rear_mask)

    # Isolated cuffed oversized boxing glove (cut cleanly along back of white wrist cuff)
    glove_cuff_cut = (xs_grid + 0.62 * ys_grid) >= 544.5
    sb_cuffed_glove_mask = sb_arm_rear_mask & ((ys_grid <= 228) | glove_cuff_cut)
    sb_cuffed_glove_im = mask_to_rgba(sb_cuffed_glove_mask)

    # Lower-left lead arm + white cuff + boxing glove (with occluded left arc restored)
    is_black_trunks = (R < 45) & (G < 45) & (B < 45) & (xs_grid >= 282) & (ys_grid >= 272)
    sb_arm_lead_mask = flood_component(
        sb_clean_mask & (~sb_head_mask) & (xs_grid <= 289) & (ys_grid >= 250) & (ys_grid <= 370) & (~is_black_trunks),
        [(320, 245), (290, 276)],
    )
    lead_patch = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    lp_draw = ImageDraw.Draw(lead_patch)
    lp_draw.ellipse([199, 294, 234, 357], fill=(186, 1, 1, 255), outline=(95, 0, 0, 255), width=3)
    sb_arm_lead_im = Image.alpha_composite(lead_patch, mask_to_rgba(sb_arm_lead_mask))

    # Bare round torso + black trunks + red boots
    sb_body_mask = sb_clean_mask & (~sb_head_mask) & (~sb_arm_rear_mask) & (~sb_arm_lead_mask)
    body_patch = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    bp_draw = ImageDraw.Draw(body_patch)
    bp_draw.rectangle([324, 218, 345, 242], fill=(252, 217, 209, 255), outline=(185, 145, 140, 255), width=2)
    bp_draw.ellipse([283, 244, 376, 308], fill=(252, 217, 209, 255), outline=(185, 145, 140, 255), width=2)
    bp_draw.polygon(
        [(306, 384), (275, 398), (270, 412), (273, 424), (313, 427)],
        fill=(205, 1, 1, 255),
        outline=(95, 0, 0, 255),
    )
    bp_draw.polygon(
        [(271, 421), (315, 426), (315, 432), (273, 428)],
        fill=(255, 255, 255, 255),
        outline=(120, 120, 120, 255),
    )
    sb_body_im = Image.alpha_composite(body_patch, mask_to_rgba(sb_body_mask))

    return {
        "hs_beanie": hs_beanie_im,
        "hs_head": hs_head_im,
        "hs_torso": hs_torso_im,
        "hs_legs": hs_legs_im,
        "sb_head": sb_head_im,
        "sb_body": sb_body_im,
        "sb_arm_rear": sb_arm_rear_im,
        "sb_arm_lead": sb_arm_lead_im,
        "sb_cuffed_glove": sb_cuffed_glove_im,
    }


def transform_part(
    part: Image.Image,
    pivot_src: tuple[float, float],
    angle_deg: float,
    scale: float,
    dest_pivot: tuple[float, float],
    flip_y: bool = False,
) -> tuple[Image.Image, tuple[int, int]]:
    """
    Scale and rotate an RGBA part around `pivot_src` (in 512x462 source coords)
    and place `pivot_src` at `dest_pivot` (in 576x672 supersampled canvas coords).
    Positive `angle_deg` rotates clockwise on screen.
    """
    bbox = part.getbbox()
    if bbox is None:
        return Image.new("RGBA", (1, 1), (0, 0, 0, 0)), (0, 0)

    cropped = part.crop(bbox)
    cw, ch = cropped.size
    px = pivot_src[0] - bbox[0]
    py = pivot_src[1] - bbox[1]

    if flip_y:
        cropped = cropped.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        py = ch - py

    sw = max(1, int(round(cw * scale)))
    sh = max(1, int(round(ch * scale)))
    scaled = cropped.resize((sw, sh), Image.Resampling.LANCZOS)
    spx = px * scale
    spy = py * scale

    rad = max(sw, sh) + 16
    buf = Image.new("RGBA", (rad * 2, rad * 2), (0, 0, 0, 0))
    buf.paste(scaled, (int(round(rad - spx)), int(round(rad - spy))))

    if abs(angle_deg) > 0.01:
        buf = buf.rotate(-angle_deg, resample=Image.Resampling.BICUBIC, center=(rad, rad))

    rb = buf.getbbox()
    if rb is None:
        return Image.new("RGBA", (1, 1), (0, 0, 0, 0)), (0, 0)

    trimmed = buf.crop(rb)
    ox = int(round(dest_pivot[0] - (rad - rb[0])))
    oy = int(round(dest_pivot[1] - (rad - rb[1])))
    return trimmed, (ox, oy)


def paste_part(
    canvas: Image.Image,
    part: Image.Image,
    pivot_src: tuple[float, float],
    angle_deg: float,
    scale: float,
    dest_pivot: tuple[float, float],
    flip_y: bool = False,
) -> None:
    im, (ox, oy) = transform_part(part, pivot_src, angle_deg, scale, dest_pivot, flip_y=flip_y)
    canvas.alpha_composite(im, (ox, oy))


def draw_peach_arm_bridge(
    canvas: Image.Image,
    shoulder_xy: tuple[float, float],
    wrist_xy: tuple[float, float],
    thickness: int,
    elbow_xy: tuple[float, float] | None = None,
) -> None:
    """Draw Strong Bad's bare cartoon arm (straight or bent elbow) with dark comic outline."""
    layer = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    pts = [shoulder_xy, elbow_xy, wrist_xy] if elbow_xy is not None else [shoulder_xy, wrist_xy]

    # Outer black casing first, then peach interior fill so edges render as crisp 1px black lines
    for i in range(len(pts) - 1):
        p0, p1 = pts[i], pts[i + 1]
        d.line([p0, p1], fill=(20, 15, 15, 255), width=thickness + 10)
    for p in pts:
        r = (thickness + 8) // 2
        d.ellipse([p[0] - r, p[1] - r, p[0] + r, p[1] + r], fill=(20, 15, 15, 255))

    for i in range(len(pts) - 1):
        p0, p1 = pts[i], pts[i + 1]
        d.line([p0, p1], fill=(252, 217, 209, 255), width=thickness)
    for p in pts:
        r = thickness // 2
        d.ellipse([p[0] - r, p[1] - r, p[0] + r, p[1] + r], fill=(252, 217, 209, 255))

    canvas.alpha_composite(layer)


def draw_starburst_highres(
    canvas: Image.Image,
    cx_1x: float,
    cy_1x: float,
    r_in_1x: float,
    r_out_1x: float,
    spikes: int,
    phase: float,
) -> None:
    """
    Draw a bold spiky comic impact starburst at 4x supersampled resolution
    (solid black outer spikes + pure white explosive core flash).
    """
    layer = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    cx, cy = cx_1x * SS, cy_1x * SS
    r_in, r_out = r_in_1x * SS, r_out_1x * SS

    outer_pts = []
    inner_pts = []
    for k in range(spikes * 2):
        ang = phase + k * math.pi / spikes
        if k % 2 == 0:
            rad = r_out if (k % 4 == 0) else r_out * 0.80
        else:
            rad = r_in
        outer_pts.append((cx + math.cos(ang) * rad, cy + math.sin(ang) * rad))
        rad_core = max(2.0 * SS, rad - 2.2 * SS)
        inner_pts.append((cx + math.cos(ang) * rad_core, cy + math.sin(ang) * rad_core))

    d.polygon(outer_pts, fill=(0, 0, 0, 255))
    d.polygon(inner_pts, fill=(255, 255, 255, 255))
    canvas.alpha_composite(layer)


def draw_homestar_floating_fist(
    canvas: Image.Image,
    cx_1x: float,
    cy_1x: float,
    angle_deg: float = 0.0,
    radius_1x: float = 8.4,
) -> None:
    """
    Draw Homestar's armless cartoon floating white fist (chunky white ball-fist
    with bold black comic outline & knuckle curl, detached from his armless shirt).
    """
    radius = radius_1x * SS
    sz = int(radius * 4)
    fist = Image.new("RGBA", (sz, sz), (0, 0, 0, 0))
    d = ImageDraw.Draw(fist)
    mid = sz // 2
    rw = int(radius * 1.14)
    rh = int(radius * 0.94)

    d.ellipse([mid - rw, mid - rh, mid + rw, mid + rh], fill=(255, 255, 255, 255), outline=(0, 0, 0, 255), width=7)
    d.ellipse(
        [mid + int(rw * 0.12), mid - rh + 2, mid + rw + 6, mid],
        fill=(255, 255, 255, 255),
        outline=(0, 0, 0, 255),
        width=6,
    )
    d.ellipse(
        [mid + int(rw * 0.12), mid - 3, mid + rw + 6, mid + rh - 2],
        fill=(255, 255, 255, 255),
        outline=(0, 0, 0, 255),
        width=6,
    )
    d.ellipse([mid - rw + 6, mid - rh + 6, mid + rw - 2, mid + rh - 6], fill=(255, 255, 255, 255))
    d.arc(
        [mid - int(rw * 0.30), mid - int(rh * 0.45), mid + int(rw * 0.58), mid + int(rh * 0.55)],
        start=295,
        end=95,
        fill=(0, 0, 0, 255),
        width=6,
    )
    d.ellipse(
        [mid - int(rw * 0.32), mid + int(rh * 0.24), mid + int(rw * 0.55), mid + rh + 4],
        fill=(255, 255, 255, 255),
        outline=(0, 0, 0, 255),
        width=6,
    )

    if abs(angle_deg) > 0.1:
        fist = fist.rotate(-angle_deg, resample=Image.Resampling.BICUBIC, center=(mid, mid))
    canvas.alpha_composite(fist, (int(round(cx_1x * SS - mid)), int(round(cy_1x * SS - mid))))


def compose_homestar(
    canvas: Image.Image,
    parts: dict[str, Image.Image],
    s_hs: float,
    waist_xy: tuple[float, float],
    legs_deg: float,
    torso_deg: float,
    head_deg: float,
    beanie_deg: float,
    head_extra_xy: tuple[float, float] = (0.0, 0.0),
    beanie_extra_xy: tuple[float, float] = (0.0, 0.0),
) -> None:
    """
    Composite Homestar in proper layer order:
      legs -> head (neck tucked behind collar!) -> armless star shirt -> propeller beanie.
    """
    HS_WAIST = (335.0, 222.0)
    HS_NECK = (331.0, 109.0)
    HS_CROWN = (320.0, 34.0)

    def rot_off(pt: tuple[float, float], piv: tuple[float, float], deg: float) -> tuple[float, float]:
        rad = math.radians(deg)
        dx = (pt[0] - piv[0]) * s_hs
        dy = (pt[1] - piv[1]) * s_hs
        return (dx * math.cos(rad) - dy * math.sin(rad), dx * math.sin(rad) + dy * math.cos(rad))

    paste_part(canvas, parts["hs_legs"], HS_WAIST, legs_deg, s_hs, waist_xy)

    noff = rot_off(HS_NECK, HS_WAIST, torso_deg)
    neck_xy = (waist_xy[0] + noff[0] + head_extra_xy[0], waist_xy[1] + noff[1] + head_extra_xy[1])
    paste_part(canvas, parts["hs_head"], HS_NECK, head_deg, s_hs, neck_xy)

    # Paste torso AFTER head so red shirt collar sits cleanly on top of white neck base
    paste_part(canvas, parts["hs_torso"], HS_WAIST, torso_deg, s_hs, waist_xy)

    coff = rot_off(HS_CROWN, HS_NECK, head_deg)
    crown_xy = (neck_xy[0] + coff[0] + beanie_extra_xy[0], neck_xy[1] + coff[1] + beanie_extra_xy[1])
    paste_part(canvas, parts["hs_beanie"], HS_CROWN, beanie_deg, s_hs, crown_xy)


def compose_highres_frames(parts: dict[str, Image.Image]) -> tuple[list[Image.Image], list[list[dict]]]:
    """
    Compose the 5 fight frames on 4x supersampled (576x672) RGBA canvases, plus
    crisp 1-bit pixel-aligned motion streaks.
    """
    s_hs = 0.292 * SS  # ~130px tall on 144x168
    s_sb = 0.294 * SS  # ~124px tall on 144x168
    ground_y = 158.0 * SS

    def hs_pt(xf: float, yf: float, dx_1x: float = 0.0, dy_1x: float = 0.0) -> tuple[float, float]:
        x = (xf - 214.0) * s_hs + (4.5 + dx_1x) * SS
        y = ground_y - (450.0 - yf) * s_hs + dy_1x * SS
        return (x, y)

    def sb_pt(xr: float, yr: float, dx_1x: float = 0.0, dy_1x: float = 0.0) -> tuple[float, float]:
        x = (xr - 228.0) * s_sb + (67.0 + dx_1x) * SS
        y = ground_y - (432.0 - yr) * s_sb + dy_1x * SS
        return (x, y)

    HS_WAIST = (335.0, 222.0)
    SB_NECK = (334.0, 232.0)
    SB_HIP = (334.0, 315.0)
    SB_LEAD_SH = (292.0, 266.0)
    SB_REAR_SH = (366.0, 256.0)
    SB_GLOVE_WRIST = (407.0, 243.0)

    def rot_off(pt: tuple[float, float], piv: tuple[float, float], deg: float, scale: float) -> tuple[float, float]:
        rad = math.radians(deg)
        dx = (pt[0] - piv[0]) * scale
        dy = (pt[1] - piv[1]) * scale
        return (dx * math.cos(rad) - dy * math.sin(rad), dx * math.sin(rad) + dy * math.cos(rad))

    frames: list[Image.Image] = []
    fx_per_frame: list[list[dict]] = []

    # -------------------------------------------------------------------------
    # 0. FRAME_IDLE: Both facing each other in fighting stance, ready to swing
    # -------------------------------------------------------------------------
    c0 = Image.new("RGBA", (CANVAS_W, CANVAS_H), (0, 0, 0, 0))
    paste_part(c0, parts["sb_arm_lead"], SB_LEAD_SH, 26.0, s_sb, sb_pt(*SB_LEAD_SH, dx_1x=1.0, dy_1x=-2.0))
    paste_part(c0, parts["sb_body"], SB_HIP, 0.0, s_sb, sb_pt(*SB_HIP))
    paste_part(c0, parts["sb_arm_rear"], SB_REAR_SH, -6.0, s_sb, sb_pt(*SB_REAR_SH))
    paste_part(c0, parts["sb_head"], SB_NECK, -2.0, s_sb, sb_pt(*SB_NECK))

    compose_homestar(c0, parts, s_hs, hs_pt(*HS_WAIST), legs_deg=0.0, torso_deg=2.0, head_deg=2.0, beanie_deg=2.0)
    frames.append(c0)
    fx_per_frame.append([])

    # -------------------------------------------------------------------------
    # 1. FRAME_HS_PUNCH_1: Homestar leans forward right, armless torso + floating
    #    fist + horizontal motion streaks + spiky impact starburst at SB's mask
    #    while SB's head snaps back/tilts right!
    # -------------------------------------------------------------------------
    c1 = Image.new("RGBA", (CANVAS_W, CANVAS_H), (0, 0, 0, 0))
    sb_hip1 = sb_pt(*SB_HIP, dx_1x=1.0)
    paste_part(c1, parts["sb_arm_lead"], SB_LEAD_SH, -8.0, s_sb, sb_pt(*SB_LEAD_SH, dx_1x=1.0, dy_1x=1.0))
    paste_part(c1, parts["sb_body"], SB_HIP, 5.0, s_sb, sb_hip1)
    # Rear boxing glove raised visibly at -19 deg while staying cleanly inside x <= 141
    sb_rsh1 = rot_off(SB_REAR_SH, SB_HIP, 5.0, s_sb)
    paste_part(c1, parts["sb_arm_rear"], SB_REAR_SH, -19.0, s_sb, (sb_hip1[0] + sb_rsh1[0], sb_hip1[1] + sb_rsh1[1]))
    sb_neck1 = rot_off(SB_NECK, SB_HIP, 5.0, s_sb)
    paste_part(c1, parts["sb_head"], SB_NECK, 21.0, s_sb, (sb_hip1[0] + sb_neck1[0], sb_hip1[1] + sb_neck1[1]))

    compose_homestar(
        c1,
        parts,
        s_hs,
        hs_pt(*HS_WAIST, dx_1x=4.0),
        legs_deg=3.0,
        torso_deg=16.0,
        head_deg=13.0,
        beanie_deg=11.0,
    )
    draw_starburst_highres(c1, cx_1x=86.5, cy_1x=72.0, r_in_1x=7.0, r_out_1x=17.5, spikes=8, phase=0.18)
    draw_homestar_floating_fist(c1, cx_1x=76.5, cy_1x=72.5, angle_deg=0.0, radius_1x=8.0)

    frames.append(c1)
    fx_per_frame.append([
        {"kind": "streaks", "lines": [(54, 67, 66, 67), (51, 73, 65, 73), (55, 79, 66, 79)]},
    ])

    # -------------------------------------------------------------------------
    # 2. FRAME_SB_PUNCH_1: Strong Bad lunges left, extending oversized boxing glove
    #    straight into Homestar's underbite/face with motion lines & spiky starburst,
    #    while Homestar's head & propeller beanie whip backward/tilt left!
    # -------------------------------------------------------------------------
    c2 = Image.new("RGBA", (CANVAS_W, CANVAS_H), (0, 0, 0, 0))
    compose_homestar(
        c2,
        parts,
        s_hs,
        hs_pt(*HS_WAIST, dx_1x=-1.5),
        legs_deg=-2.0,
        torso_deg=-10.0,
        head_deg=-23.0,
        beanie_deg=-34.0,
        beanie_extra_xy=(-1.5 * SS, -2.5 * SS),
    )

    # Strong Bad springing forward-left with clean silhouette separation between mask and extended glove!
    sb_hip2 = sb_pt(*SB_HIP, dx_1x=2.5, dy_1x=-7.0)
    paste_part(c2, parts["sb_body"], SB_HIP, -10.0, s_sb, sb_hip2)
    sb_rsh2 = rot_off(SB_REAR_SH, SB_HIP, -10.0, s_sb)
    paste_part(c2, parts["sb_arm_rear"], SB_REAR_SH, -18.0, s_sb, (sb_hip2[0] + sb_rsh2[0], sb_hip2[1] + sb_rsh2[1]))
    sb_neck2 = rot_off(SB_NECK, SB_HIP, -10.0, s_sb)
    paste_part(c2, parts["sb_head"], SB_NECK, -8.0, s_sb, (sb_hip2[0] + sb_neck2[0], sb_hip2[1] + sb_neck2[1]))

    # Bold spiky starburst at Homestar's underbite/face FIRST, then SB's extended arm + oversized boxing glove!
    draw_starburst_highres(c2, cx_1x=44.0, cy_1x=52.0, r_in_1x=8.0, r_out_1x=20.5, spikes=8, phase=0.38)

    sb_lsh2 = rot_off(SB_LEAD_SH, SB_HIP, -10.0, s_sb)
    sh2_xy = (sb_hip2[0] + sb_lsh2[0], sb_hip2[1] + sb_lsh2[1] - 2.0 * SS)
    elbow2_xy = (73.0 * SS, 78.0 * SS)
    wrist2_xy = (63.5 * SS, 60.5 * SS)
    draw_peach_arm_bridge(c2, sh2_xy, wrist2_xy, thickness=int(6.0 * SS), elbow_xy=elbow2_xy)
    paste_part(c2, parts["sb_cuffed_glove"], SB_GLOVE_WRIST, 134.0, s_sb * 1.0, wrist2_xy, flip_y=True)

    frames.append(c2)
    fx_per_frame.append([
        {"kind": "streaks", "lines": [(58, 43, 65, 43), (62, 82, 57, 71), (67, 87, 62, 76)]},
    ])

    # -------------------------------------------------------------------------
    # 3. FRAME_HS_PUNCH_2: Alternate-angle high punch variation from Homestar
    #    (different 10-spike starburst & steeper propeller tilt) slamming SB's brow!
    # -------------------------------------------------------------------------
    c3 = Image.new("RGBA", (CANVAS_W, CANVAS_H), (0, 0, 0, 0))
    sb_hip3 = sb_pt(*SB_HIP, dx_1x=1.2, dy_1x=1.0)
    paste_part(c3, parts["sb_arm_lead"], SB_LEAD_SH, -18.0, s_sb, sb_pt(*SB_LEAD_SH, dx_1x=1.2, dy_1x=2.5))
    paste_part(c3, parts["sb_body"], SB_HIP, 7.0, s_sb, sb_hip3)
    sb_rsh3 = rot_off(SB_REAR_SH, SB_HIP, 7.0, s_sb)
    paste_part(c3, parts["sb_arm_rear"], SB_REAR_SH, -22.0, s_sb, (sb_hip3[0] + sb_rsh3[0], sb_hip3[1] + sb_rsh3[1]))
    sb_neck3 = rot_off(SB_NECK, SB_HIP, 7.0, s_sb)
    paste_part(
        c3,
        parts["sb_head"],
        SB_NECK,
        26.0,
        s_sb,
        (sb_hip3[0] + sb_neck3[0], sb_hip3[1] + sb_neck3[1] + 1.5 * SS),
    )

    compose_homestar(
        c3,
        parts,
        s_hs,
        hs_pt(*HS_WAIST, dx_1x=5.0, dy_1x=-2.0),
        legs_deg=5.0,
        torso_deg=20.0,
        head_deg=16.0,
        beanie_deg=28.0,
        beanie_extra_xy=(1.5 * SS, -1.5 * SS),
    )
    draw_starburst_highres(c3, cx_1x=87.5, cy_1x=55.0, r_in_1x=6.5, r_out_1x=18.0, spikes=10, phase=0.05)
    draw_homestar_floating_fist(c3, cx_1x=78.5, cy_1x=57.5, angle_deg=-15.0, radius_1x=8.2)

    frames.append(c3)
    fx_per_frame.append([
        {"kind": "streaks", "lines": [(55, 62, 67, 57), (53, 68, 66, 63), (58, 56, 68, 52)]},
    ])

    # -------------------------------------------------------------------------
    # 4. FRAME_SB_PUNCH_2: Alternate-angle uppercut variation from Strong Bad's
    #    OTHER boxing glove knocking Homestar's head & propeller beanie upward!
    # -------------------------------------------------------------------------
    c4 = Image.new("RGBA", (CANVAS_W, CANVAS_H), (0, 0, 0, 0))
    compose_homestar(
        c4,
        parts,
        s_hs,
        hs_pt(*HS_WAIST, dx_1x=-1.0, dy_1x=-1.0),
        legs_deg=-2.5,
        torso_deg=-10.0,
        head_deg=-26.0,
        beanie_deg=-38.0,
        head_extra_xy=(-0.5 * SS, -4.5 * SS),
        beanie_extra_xy=(-2.0 * SS, -5.5 * SS),
    )

    # Strong Bad driving upward-left in an explosive cross-body uppercut from his OTHER glove!
    sb_hip4 = sb_pt(*SB_HIP, dx_1x=2.0, dy_1x=-6.0)
    paste_part(c4, parts["sb_arm_lead"], SB_LEAD_SH, -28.0, s_sb, sb_pt(*SB_LEAD_SH, dx_1x=4.5, dy_1x=-2.0))
    paste_part(c4, parts["sb_body"], SB_HIP, -12.0, s_sb, sb_hip4)
    sb_neck4 = rot_off(SB_NECK, SB_HIP, -12.0, s_sb)
    paste_part(c4, parts["sb_head"], SB_NECK, -6.0, s_sb, (sb_hip4[0] + sb_neck4[0], sb_hip4[1] + sb_neck4[1]))

    # Big spiky starburst right under Homestar's flat-cut underbite chin FIRST, then SB's uppercut glove!
    draw_starburst_highres(c4, cx_1x=47.0, cy_1x=48.0, r_in_1x=7.5, r_out_1x=19.5, spikes=9, phase=0.25)

    sh4_xy = (85.0 * SS, 102.0 * SS)
    elbow4_xy = (67.0 * SS, 94.0 * SS)
    wrist4_xy = (59.5 * SS, 72.5 * SS)
    draw_peach_arm_bridge(c4, sh4_xy, wrist4_xy, thickness=int(6.2 * SS), elbow_xy=elbow4_xy)
    paste_part(c4, parts["sb_cuffed_glove"], SB_GLOVE_WRIST, -64.0, s_sb * 1.0, wrist4_xy, flip_y=False)

    frames.append(c4)
    fx_per_frame.append([
        {"kind": "streaks", "lines": [(61, 99, 56, 83), (67, 101, 61, 86), (55, 94, 51, 80)]},
    ])

    return frames, fx_per_frame


def render_1bit_sharp_mip(highres_rgba: Image.Image, fx_list: list[dict]) -> list[list[int]]:
    """
    Convert a 4x supersampled (576x672) RGBA frame into a crisp 144x168 1-bit
    monochrome frame (`0` = white background, `1` = black ink).
    """
    arr = np.array(highres_rgba)
    H4, W4, _ = arr.shape
    R = arr[:, :, 0].astype(np.float32)
    G = arr[:, :, 1].astype(np.float32)
    B = arr[:, :, 2].astype(np.float32)
    A = arr[:, :, 3].astype(np.float32)

    opaque4 = A >= 110.0
    lum4 = np.full((H4, W4), 255.0, dtype=np.float32)

    is_dark = opaque4 & (np.maximum(np.maximum(R, G), B) < 62.0)
    is_maroon_line = opaque4 & (~is_dark) & ((R - B) > 35.0) & (R < 138.0) & (G < 45.0)
    is_red = opaque4 & ((R - B) > 55.0) & (R >= 138.0) & (G < 80.0)
    is_blue_cap_sole = opaque4 & ((B - R) > 35.0) & (R < 95.0)
    is_sky_diamond = opaque4 & ((B - R) > 70.0) & (G > 140.0) & (R >= 60.0)
    is_green_eye = opaque4 & ((G - R) > 65.0) & ((G - B) > 65.0)
    is_peach_skin = opaque4 & (R > 215.0) & (G > 170.0) & (B > 160.0) & ((R - B) >= 18.0) & ((R - B) < 65.0)
    is_mid_grey = opaque4 & (np.abs(R - B) < 22.0) & (np.abs(R - G) < 22.0) & (R >= 62.0) & (R < 185.0)
    is_white_or_silver = (
        opaque4
        & (~is_dark)
        & (~is_maroon_line)
        & (~is_red)
        & (~is_blue_cap_sole)
        & (~is_sky_diamond)
        & (~is_green_eye)
        & (~is_peach_skin)
        & (~is_mid_grey)
    )

    lum4[is_white_or_silver] = 255.0
    lum4[is_peach_skin] = 250.0
    lum4[is_green_eye] = 250.0
    lum4[is_sky_diamond] = 235.0  # Keep diamond interior bright so its 1px diamond border reads clearly
    lum4[is_red] = np.where(R[is_red] >= 182.0, 136.0, 108.0)
    lum4[is_blue_cap_sole] = 72.0
    lum4[is_mid_grey] = np.where(R[is_mid_grey] < 125.0, 68.0, 145.0)
    lum4[is_maroon_line] = 0.0
    lum4[is_dark] = 0.0

    def boundary_4x(mask_a: np.ndarray, mask_b: np.ndarray, radius: int = 2) -> np.ndarray:
        dil_a = (
            np.array(
                Image.fromarray((mask_a * 255).astype(np.uint8), "L").filter(ImageFilter.MaxFilter(radius * 2 + 1))
            )
            > 128
        )
        return dil_a & mask_b

    # Crisp 1px borders around Homestar's white star, SB's silver crest, SB's center diamond, and SB's square mouth
    star_crest_edge4 = boundary_4x(is_white_or_silver, is_red, radius=2)
    diamond_edge4 = boundary_4x(is_sky_diamond, is_white_or_silver, radius=2)
    mouth_edge4 = boundary_4x(is_peach_skin, is_red, radius=2)
    thin_ink4 = (
        is_maroon_line
        | star_crest_edge4
        | diamond_edge4
        | mouth_edge4
        | (is_mid_grey & (np.arange(H4)[:, None] < 150))
    )

    alpha_1x = np.array(
        Image.fromarray(A.astype(np.uint8), "L").resize((SCREEN_W, SCREEN_H), Image.Resampling.BOX)
    )
    lum_1x_im = Image.fromarray(np.clip(lum4, 0, 255).astype(np.uint8), "L").resize(
        (SCREEN_W, SCREEN_H), Image.Resampling.BOX
    )
    white_core_1x = (
        np.array(
            Image.fromarray(
                ((is_white_or_silver | is_green_eye | is_sky_diamond) * 255).astype(np.uint8), "L"
            ).resize((SCREEN_W, SCREEN_H), Image.Resampling.BOX)
        )
        >= 170
    )
    black_core_1x = (
        np.array(
            Image.fromarray((is_dark * 255).astype(np.uint8), "L").resize(
                (SCREEN_W, SCREEN_H), Image.Resampling.BOX
            )
        )
        >= 122
    )
    thin_ink_1x = (
        np.array(
            Image.fromarray((thin_ink4 * 255).astype(np.uint8), "L").resize(
                (SCREEN_W, SCREEN_H), Image.Resampling.BOX
            )
        )
        >= 84
    )

    fg_mask = alpha_1x >= 105

    sil_edge = np.zeros((SCREEN_H, SCREEN_W), dtype=bool)
    for y in range(SCREEN_H):
        for x in range(SCREEN_W):
            if not fg_mask[y, x]:
                continue
            if (
                x == 0
                or x == SCREEN_W - 1
                or y == 0
                or y == SCREEN_H - 1
                or not fg_mask[y - 1, x]
                or not fg_mask[y + 1, x]
                or not fg_mask[y, x - 1]
                or not fg_mask[y, x + 1]
            ):
                sil_edge[y, x] = True

    raw = lum_1x_im.tobytes()
    buf = [[float(raw[y * SCREEN_W + x]) for x in range(SCREEN_W)] for y in range(SCREEN_H)]
    bits = [[0] * SCREEN_W for _ in range(SCREEN_H)]

    for y in range(SCREEN_H):
        row = buf[y]
        for x in range(SCREEN_W):
            if not fg_mask[y, x]:
                bits[y][x] = 0
                continue
            old_val = row[x]
            new_val = 255.0 if old_val >= 128.0 else 0.0
            row[x] = new_val
            bits[y][x] = 0 if new_val > 0.0 else 1

            err = (old_val - new_val) / 8.0
            if err == 0.0:
                continue
            if x + 1 < SCREEN_W and fg_mask[y, x + 1]:
                row[x + 1] += err
            if x + 2 < SCREEN_W and fg_mask[y, x + 2]:
                row[x + 2] += err
            if y + 1 < SCREEN_H:
                nr = buf[y + 1]
                if x - 1 >= 0 and fg_mask[y + 1, x - 1]:
                    nr[x - 1] += err
                if fg_mask[y + 1, x]:
                    nr[x] += err
                if x + 1 < SCREEN_W and fg_mask[y + 1, x + 1]:
                    nr[x + 1] += err
            if y + 2 < SCREEN_H and fg_mask[y + 2, x]:
                buf[y + 2][x] += err

    for y in range(SCREEN_H):
        for x in range(SCREEN_W):
            if not fg_mask[y, x]:
                bits[y][x] = 0
            elif sil_edge[y, x] or black_core_1x[y, x]:
                bits[y][x] = 1
            elif thin_ink_1x[y, x]:
                bits[y][x] = 1
            elif white_core_1x[y, x]:
                bits[y][x] = 0

    # Subtle 1px ground shadow/line near bottom (y = 159)
    for x in range(5, SCREEN_W - 5):
        under_foot = any(fg_mask[py, x] for py in range(150, 159))
        if under_foot or (x % 2 == 0):
            if not fg_mask[159, x]:
                bits[159][x] = 1
        if under_foot and (x % 2 == 1) and not fg_mask[160, x]:
            bits[160][x] = 1

    # Stamp crisp 1-bit pixel-aligned motion streaks
    if fx_list:
        fx_img = Image.fromarray(
            np.array([[0 if bits[y][x] else 255 for x in range(SCREEN_W)] for y in range(SCREEN_H)], dtype=np.uint8),
            "L",
        )
        fxd = ImageDraw.Draw(fx_img)
        for fx in fx_list:
            if fx["kind"] == "streaks":
                for x0, y0, x1, y1 in fx["lines"]:
                    fxd.line([(x0, y0 - 1), (x1, y1 - 1)], fill=255, width=1)
                    fxd.line([(x0, y0 + 1), (x1, y1 + 1)], fill=255, width=1)
                    fxd.line([(x0, y0), (x1, y1)], fill=0, width=1)
        final_arr = np.array(fx_img)
        bits = [[1 if final_arr[y, x] < 128 else 0 for x in range(SCREEN_W)] for y in range(SCREEN_H)]

    return bits


def pack_1bit_msb(bits: list[list[int]]) -> list[int]:
    """Pack 144x168 0/1 matrix (0=bg, 1=ink) into 3,024 MSB-first bytes (18 B/row)."""
    stride = (SCREEN_W + 7) // 8
    packed: list[int] = []
    for y in range(SCREEN_H):
        row = bits[y]
        for b_idx in range(stride):
            val = 0
            x0 = b_idx * 8
            for bit in range(8):
                x = x0 + bit
                if x < SCREEN_W and row[x]:
                    val |= 1 << (7 - bit)
            packed.append(val)
    return packed


def bits_to_preview_image(bits: list[list[int]], scale: int = PREVIEW_UPSCALE) -> Image.Image:
    """Convert 1-bit matrix (0=white bg, 1=black ink) to 4x nearest-neighbor monochrome PIL image."""
    flat = bytes(0 if bits[y][x] else 255 for y in range(SCREEN_H) for x in range(SCREEN_W))
    im = Image.frombytes("L", (SCREEN_W, SCREEN_H), flat)
    return im.resize((SCREEN_W * scale, SCREEN_H * scale), Image.Resampling.NEAREST)


def write_c_assets(packed_frames: list[list[int]]) -> None:
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    stride = (SCREEN_W + 7) // 8
    frame_bytes = stride * SCREEN_H
    total_bytes = frame_bytes * len(packed_frames)

    enum_lines = ",\n    ".join(f"{name} = {idx}" for idx, name in enumerate(FRAME_NAMES))
    h_text = f"""/* Auto-generated by scripts/build_brawl_sprites.py — do not edit manually. */
#pragma once

#include <stdint.h>

#define BRAWL_FRAME_W      {SCREEN_W}U
#define BRAWL_FRAME_H      {SCREEN_H}U
#define BRAWL_FRAME_STRIDE {stride}U
#define BRAWL_FRAME_BYTES  {frame_bytes}U

enum brawl_frame_id {{
    {enum_lines},
    BRAWL_FRAME_COUNT
}};

/*
 * 5 full-screen 144x168 1-bit MSB-first monochrome frames ({total_bytes} B Flash total).
 * Bit 0 = background (white in Light Mode, black in Dark Mode).
 * Bit 1 = foreground ink (black in Light Mode, white in Dark Mode).
 */
extern const uint8_t brawl_frames[BRAWL_FRAME_COUNT][BRAWL_FRAME_BYTES];
"""
    OUT_H.write_text(h_text, encoding="utf-8", newline="\n")

    c_lines = [
        "/* Auto-generated by scripts/build_brawl_sprites.py — do not edit manually. */",
        '#include "brawl_frames.h"',
        "",
        f"/* {len(packed_frames)} frames @ {SCREEN_W}x{SCREEN_H} ({frame_bytes} B/frame, {total_bytes} B total Flash) */",
        "const uint8_t brawl_frames[BRAWL_FRAME_COUNT][BRAWL_FRAME_BYTES] = {",
    ]
    for idx, (name, data) in enumerate(zip(FRAME_NAMES, packed_frames)):
        c_lines.append(f"    /* [{idx}] {name} */")
        c_lines.append("    {")
        for i in range(0, len(data), stride):
            chunk = ", ".join(f"0x{b:02x}" for b in data[i : i + stride])
            c_lines.append(f"        {chunk},")
        c_lines.append("    },")
    c_lines.append("};")
    c_lines.append("")
    OUT_C.write_text("\n".join(c_lines), encoding="utf-8", newline="\n")


def main() -> int:
    if not REF_PATH.is_file():
        print(f"Error: reference image not found at {REF_PATH}", file=sys.stderr)
        return 1

    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
    ref_im = Image.open(REF_PATH).convert("RGBA")
    parts = extract_rig_parts(ref_im)
    highres_frames, fx_per_frame = compose_highres_frames(parts)

    packed_frames: list[list[int]] = []
    preview_frames: list[Image.Image] = []

    for hr, fx in zip(highres_frames, fx_per_frame):
        bits = render_1bit_sharp_mip(hr, fx)
        packed_frames.append(pack_1bit_msb(bits))
        preview_frames.append(bits_to_preview_image(bits, PREVIEW_UPSCALE))

    # Cycle Idle -> HS Punch 1 -> SB Punch 1 -> HS Punch 2 -> SB Punch 2
    durations = [650, 320, 320, 320, 320]
    preview_frames[0].save(
        PREVIEW_GIF_PATH,
        save_all=True,
        append_images=preview_frames[1:],
        duration=durations,
        loop=0,
    )

    write_c_assets(packed_frames)
    total_flash = sum(len(p) for p in packed_frames)
    print(
        f"Generated {OUT_H.relative_to(REPO_ROOT)} & {OUT_C.relative_to(REPO_ROOT)} "
        f"({len(packed_frames)} frames @ {SCREEN_W}x{SCREEN_H}, {total_flash:,} B Flash)."
    )
    print(f"Saved 4x preview GIF: {PREVIEW_GIF_PATH.relative_to(REPO_ROOT)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
