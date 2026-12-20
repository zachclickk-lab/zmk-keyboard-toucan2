#!/usr/bin/env python3
"""
Batch 1-bit Atkinson-dithered GIF -> LVGL v8 C asset generator for Toucan 2.

Scans `library/gifs/*.gif` in sorted order (or compiles an explicit ordered
list passed via `--gifs`), applies optional per-GIF overrides from
`library/gifs/config.json`, writes 4x nearest-neighbor preview GIFs to
`library/previews/<stem>_preview.gif`, and generates LVGL v8 indexed 1-bit
C arrays + registry (`custom_anims[]`, `CUSTOM_ANIM_COUNT`) in:
  - boards/shields/nice_view_gem/assets/custom_animations.h
  - boards/shields/nice_view_gem/assets/custom_animations.c

When invoked with `--gifs` and no paths, emits a zero-Flash stub header and
source (`CUSTOM_ANIM_COUNT 0`, `CUSTOM_ANIM_HAS_GIFS 0`). When invoked with no
`--gifs` flag and `library/gifs/` contains no `.gif` files, also emits the
zero-Flash stub so disabled GIFs never waste Flash.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

try:
    from PIL import Image, ImageEnhance
except ImportError:
    print("Error: Pillow is required. Install with: python -m pip install Pillow", file=sys.stderr)
    sys.exit(1)

REPO_ROOT = Path(__file__).resolve().parent.parent
ANIM_DIR = REPO_ROOT / "library" / "gifs"
PREVIEW_DIR = REPO_ROOT / "library" / "previews"
CONFIG_PATH = ANIM_DIR / "config.json"
ASSETS_DIR = REPO_ROOT / "boards" / "shields" / "nice_view_gem" / "assets"
OUT_H = ASSETS_DIR / "custom_animations.h"
OUT_C = ASSETS_DIR / "custom_animations.c"

# Default settings tuned for real-world portrait/video GIFs on Toucan 2's
# full-screen 144x168 Sharp Memory-in-Pixel (MIP) display.
DEFAULTS: dict[str, Any] = {
    "width": 144,
    "height": 168,
    "frames": 16,
    "crop_center_x": 0.47,
    "crop_center_y": 0.30,
    "crop_scale": 0.65,
    "contrast": 1.35,
    "brightness": 1.05,
    "invert": False,
}

PREVIEW_UPSCALE = 4
MIN_FRAME_INTERVAL_MS = 140  # ~7 FPS cap to prevent Sharp MIP SPI bus saturation


def sanitize_c_ident(stem: str, index: int) -> str:
    """Convert an arbitrary filename stem into a unique, valid C identifier."""
    cleaned = re.sub(r"[^0-9a-zA-Z_]+", "_", stem).strip("_").lower()
    if not cleaned:
        cleaned = f"gif_{index:02d}"
    return f"anim_{index:02d}_{cleaned}"


def load_overrides() -> dict[str, dict[str, Any]]:
    """Load optional per-GIF overrides from library/gifs/config.json."""
    if not CONFIG_PATH.is_file():
        return {}
    with CONFIG_PATH.open("r", encoding="utf-8") as fh:
        raw = json.load(fh)
    if not isinstance(raw, dict):
        raise ValueError(f"{CONFIG_PATH} must contain a JSON object mapping filenames to settings.")
    return raw


def resolve_gif_settings(gif_path: Path, overrides: dict[str, dict[str, Any]]) -> dict[str, Any]:
    """Merge built-in defaults, optional `_defaults`, and per-GIF overrides."""
    cfg = dict(DEFAULTS)
    global_ovr = overrides.get("_defaults")
    if isinstance(global_ovr, dict):
        cfg.update(global_ovr)

    for key in (gif_path.stem, gif_path.name):
        entry = overrides.get(key)
        if isinstance(entry, dict):
            cfg.update(entry)

    cfg["width"] = max(8, int(cfg["width"]))
    cfg["height"] = max(8, int(cfg["height"]))
    cfg["frames"] = max(1, int(cfg["frames"]))
    cfg["crop_center_x"] = float(cfg["crop_center_x"])
    cfg["crop_center_y"] = float(cfg["crop_center_y"])
    cfg["crop_scale"] = min(1.0, max(0.05, float(cfg["crop_scale"])))
    cfg["contrast"] = max(0.1, float(cfg["contrast"]))
    cfg["brightness"] = max(0.1, float(cfg["brightness"]))
    cfg["invert"] = bool(cfg["invert"])
    return cfg


def extract_composited_frames(gif_path: Path) -> tuple[list[Image.Image], int]:
    """Decode all frames of a GIF onto full RGB canvases, returning (frames, avg_duration_ms)."""
    frames: list[Image.Image] = []
    durations: list[int] = []

    with Image.open(gif_path) as im:
        n_frames = getattr(im, "n_frames", 1)
        canvas = Image.new("RGBA", im.size, (0, 0, 0, 255))

        for idx in range(n_frames):
            im.seek(idx)
            dur = int(im.info.get("duration") or 100)
            durations.append(max(20, dur))
            frame_rgba = im.convert("RGBA")
            composited = Image.alpha_composite(canvas, frame_rgba)
            frames.append(composited.convert("RGB"))

            disposal = getattr(im, "disposal_method", im.info.get("disposal", 0))
            if disposal == 2:
                canvas = Image.new("RGBA", im.size, (0, 0, 0, 255))
            elif disposal != 3:
                canvas = composited

    avg_ms = int(round(sum(durations) / len(durations))) if durations else 125
    return frames, avg_ms


def sample_frames(frames: list[Image.Image], target_count: int) -> list[Image.Image]:
    """Evenly sample up to `target_count` frames without duplicating short GIFs."""
    total = len(frames)
    if total <= target_count:
        return list(frames)
    indices = [int(i * total / target_count) for i in range(target_count)]
    return [frames[idx] for idx in indices]


def crop_and_resize(
    img: Image.Image,
    target_w: int,
    target_h: int,
    center_x: float,
    center_y: float,
    scale: float,
) -> Image.Image:
    """Aspect-ratio-preserving crop centered at (center_x, center_y) with zoom `scale`."""
    src_w, src_h = img.size
    target_aspect = target_w / target_h
    src_aspect = src_w / src_h

    if src_aspect > target_aspect:
        max_h = float(src_h)
        max_w = max_h * target_aspect
    else:
        max_w = float(src_w)
        max_h = max_w / target_aspect

    crop_w = max(1.0, max_w * scale)
    crop_h = max(1.0, max_h * scale)

    cx = center_x * src_w
    cy = center_y * src_h

    left = cx - crop_w / 2.0
    top = cy - crop_h / 2.0

    # Clamp inside source bounds so aspect ratio never distorts.
    left = max(0.0, min(left, src_w - crop_w))
    top = max(0.0, min(top, src_h - crop_h))

    box = (
        int(round(left)),
        int(round(top)),
        max(int(round(left)) + 1, int(round(left + crop_w))),
        max(int(round(top)) + 1, int(round(top + crop_h))),
    )
    cropped = img.crop(box)
    return cropped.resize((target_w, target_h), Image.Resampling.LANCZOS)


def atkinson_dither_1bit(gray_img: Image.Image, invert: bool = False) -> list[list[int]]:
    """
    Apply Bill Atkinson 1-bit dithering.
    Returns a 2D list [y][x] of bits where 0 = black and 1 = white.
    """
    w, h = gray_img.size
    raw = gray_img.tobytes()
    buf = [[float(raw[y * w + x]) for x in range(w)] for y in range(h)]
    bits = [[0] * w for _ in range(h)]

    for y in range(h):
        row = buf[y]
        for x in range(w):
            old_val = row[x]
            new_val = 255.0 if old_val >= 128.0 else 0.0
            row[x] = new_val
            bit = 1 if new_val > 0.0 else 0
            if invert:
                bit ^= 1
            bits[y][x] = bit

            err = (old_val - new_val) / 8.0
            if err == 0.0:
                continue

            if x + 1 < w:
                row[x + 1] += err
            if x + 2 < w:
                row[x + 2] += err
            if y + 1 < h:
                next_row = buf[y + 1]
                if x - 1 >= 0:
                    next_row[x - 1] += err
                next_row[x] += err
                if x + 1 < w:
                    next_row[x + 1] += err
            if y + 2 < h:
                buf[y + 2][x] += err

    return bits


def bits_to_preview_image(bits: list[list[int]], scale: int = PREVIEW_UPSCALE) -> Image.Image:
    """Convert 1-bit [y][x] matrix into a 4x nearest-neighbor upscaled monochrome PIL Image."""
    h = len(bits)
    w = len(bits[0]) if h else 0
    flat = bytes(255 if bits[y][x] else 0 for y in range(h) for x in range(w))
    img = Image.frombytes("L", (w, h), flat)
    return img.resize((w * scale, h * scale), Image.Resampling.NEAREST)


def pack_lvgl_v8_indexed_1bit(bits: list[list[int]]) -> list[int]:
    """
    Pack a [y][x] 0/1 matrix into LVGL v8 `LV_IMG_CF_INDEXED_1BIT` pixel bytes
    (row-padded to whole bytes, MSB-first per byte; 8-byte palette emitted in C).
    """
    h = len(bits)
    w = len(bits[0]) if h else 0
    row_bytes = (w + 7) // 8
    packed: list[int] = []

    for y in range(h):
        row = bits[y]
        for b_idx in range(row_bytes):
            byte_val = 0
            x_base = b_idx * 8
            for bit_pos in range(8):
                x = x_base + bit_pos
                if x < w and row[x]:
                    byte_val |= 1 << (7 - bit_pos)
            packed.append(byte_val)

    return packed


def format_c_byte_rows(data: list[int], width: int) -> str:
    """Format packed pixel bytes neatly by image scanline (or 16 bytes/line)."""
    row_stride = (width + 7) // 8
    step = row_stride if row_stride <= 24 else 16
    lines: list[str] = []
    for i in range(0, len(data), step):
        chunk = ", ".join(f"0x{b:02x}" for b in data[i : i + step])
        lines.append(f"    {chunk},")
    return "\n".join(lines)


def write_c_assets(animations: list[dict[str, Any]]) -> None:
    """Write custom_animations.h and custom_animations.c for LVGL v8."""
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    anim_count = len(animations)
    default_w = animations[0]["width"] if animations else DEFAULTS["width"]
    default_h = animations[0]["height"] if animations else DEFAULTS["height"]
    extern_decl = (
        f"extern const struct custom_anim_entry custom_anims[CUSTOM_ANIM_COUNT];\n"
        if anim_count > 0
        else ""
    )

    header_text = f"""/* Auto-generated by scripts/build_animations.py — do not edit manually. */
#pragma once

#include <lvgl.h>
#include <stdint.h>

struct custom_anim_entry {{
    const void **frames;
    uint8_t frame_count;
    uint16_t width;
    uint16_t height;
}};

#define CUSTOM_ANIM_DEFAULT_WIDTH {default_w}
#define CUSTOM_ANIM_DEFAULT_HEIGHT {default_h}
#define CUSTOM_ANIM_COUNT {anim_count}
#define CUSTOM_ANIM_HAS_GIFS {1 if animations else 0}

{extern_decl}"""
    OUT_H.write_text(header_text, encoding="utf-8", newline="\n")

    c_parts: list[str] = [
        "/* Auto-generated by scripts/build_animations.py — do not edit manually. */",
        '#include "custom_animations.h"',
        "",
    ]

    if not animations:
        c_parts.append("/* No GIF animations enabled in screens.json (0 B Flash). */")
        c_parts.append("")
    else:
        c_parts.insert(1, "#include <zephyr/sys/util.h>")
        c_parts.extend(
            [
                "#if IS_ENABLED(CONFIG_NICE_VIEW_WIDGET_INVERTED)",
                "#define ANIM_PALETTE_IDX0 0xff, 0xff, 0xff, 0xff",
                "#define ANIM_PALETTE_IDX1 0x00, 0x00, 0x00, 0xff",
                "#else",
                "#define ANIM_PALETTE_IDX0 0x00, 0x00, 0x00, 0xff",
                "#define ANIM_PALETTE_IDX1 0xff, 0xff, 0xff, 0xff",
                "#endif",
                "",
            ]
        )

        for anim in animations:
            ident = anim["ident"]
            w = anim["width"]
            h = anim["height"]
            c_parts.append(f"/* Source: {anim['source_name']} ({w}x{h}, {len(anim['packed_frames'])} frames) */")
            frame_syms: list[str] = []

            for f_idx, packed in enumerate(anim["packed_frames"]):
                sym = f"{ident}_f{f_idx:02d}"
                frame_syms.append(f"&{sym}")
                data_size = 8 + len(packed)
                c_parts.extend(
                    [
                        f"static const LV_ATTRIBUTE_MEM_ALIGN LV_ATTRIBUTE_LARGE_CONST uint8_t {sym}_map[] = {{",
                        "    ANIM_PALETTE_IDX0, /* Index 0 (background / black) */",
                        "    ANIM_PALETTE_IDX1, /* Index 1 (foreground / white) */",
                        format_c_byte_rows(packed, w),
                        "};",
                        "",
                        f"static const lv_img_dsc_t {sym} = {{",
                        "    .header.cf = LV_IMG_CF_INDEXED_1BIT,",
                        "    .header.always_zero = 0,",
                        "    .header.reserved = 0,",
                        f"    .header.w = {w},",
                        f"    .header.h = {h},",
                        f"    .data_size = {data_size},",
                        f"    .data = {sym}_map,",
                        "};",
                        "",
                    ]
                )

            c_parts.append(f"static const void *{ident}_frames[] = {{")
            for sym_ref in frame_syms:
                c_parts.append(f"    {sym_ref},")
            c_parts.extend(["};", ""])

        c_parts.append("const struct custom_anim_entry custom_anims[CUSTOM_ANIM_COUNT] = {")
        for anim in animations:
            ident = anim["ident"]
            count = len(anim["packed_frames"])
            c_parts.extend(
                [
                    "    {",
                    f"        .frames = {ident}_frames,",
                    f"        .frame_count = {count},",
                    f"        .width = {anim['width']},",
                    f"        .height = {anim['height']},",
                    "    },",
                ]
            )
        c_parts.extend(["};", ""])

    OUT_C.write_text("\n".join(c_parts), encoding="utf-8", newline="\n")


def build_selected_animations(gif_files: list[Path]) -> int:
    """Compile the given ordered list of GIF paths into custom_animations.{h,c}."""
    ANIM_DIR.mkdir(parents=True, exist_ok=True)
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)

    if not gif_files:
        print("No GIF animations enabled; emitting 0-byte Flash stub.")
        write_c_assets([])
        return 0

    for gif_path in gif_files:
        if not gif_path.is_file():
            print(f"Error: GIF not found: {gif_path}", file=sys.stderr)
            return 1

    overrides = load_overrides()
    compiled_anims: list[dict[str, Any]] = []
    total_flash_bytes = 0

    for idx, gif_path in enumerate(gif_files):
        cfg = resolve_gif_settings(gif_path, overrides)
        raw_frames, src_avg_ms = extract_composited_frames(gif_path)
        sampled = sample_frames(raw_frames, cfg["frames"])

        w = cfg["width"]
        h = cfg["height"]
        packed_frames: list[list[int]] = []
        preview_frames: list[Image.Image] = []

        for frame in sampled:
            fitted = crop_and_resize(
                frame,
                w,
                h,
                cfg["crop_center_x"],
                cfg["crop_center_y"],
                cfg["crop_scale"],
            )
            gray = fitted.convert("L")
            if cfg["brightness"] != 1.0:
                gray = ImageEnhance.Brightness(gray).enhance(cfg["brightness"])
            if cfg["contrast"] != 1.0:
                gray = ImageEnhance.Contrast(gray).enhance(cfg["contrast"])

            bits = atkinson_dither_1bit(gray, invert=cfg["invert"])
            packed = pack_lvgl_v8_indexed_1bit(bits)
            packed_frames.append(packed)
            preview_frames.append(bits_to_preview_image(bits))

        preview_out = PREVIEW_DIR / f"{gif_path.stem}_preview.gif"
        preview_duration = max(
            MIN_FRAME_INTERVAL_MS,
            src_avg_ms if len(raw_frames) <= cfg["frames"] else int(2000 / len(preview_frames)),
        )
        preview_frames[0].save(
            preview_out,
            save_all=True,
            append_images=preview_frames[1:],
            duration=preview_duration,
            loop=0,
        )

        ident = sanitize_c_ident(gif_path.stem, idx)
        anim_bytes = len(packed_frames) * (8 + len(packed_frames[0]))
        total_flash_bytes += anim_bytes
        compiled_anims.append(
            {
                "ident": ident,
                "source_name": gif_path.name,
                "width": w,
                "height": h,
                "packed_frames": packed_frames,
            }
        )
        print(
            f"[{idx + 1}/{len(gif_files)}] {gif_path.name} -> {ident} "
            f"({w}x{h}, {len(packed_frames)} frames, {anim_bytes:,} B flash) | preview: {preview_out.relative_to(REPO_ROOT)}"
        )

    write_c_assets(compiled_anims)
    print(
        f"Generated {OUT_H.relative_to(REPO_ROOT)} & {OUT_C.relative_to(REPO_ROOT)} "
        f"({len(compiled_anims)} animation(s), {total_flash_bytes:,} bytes total)."
    )
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Build 1-bit Atkinson-dithered LVGL v8 GIF C assets for Toucan 2."
    )
    parser.add_argument(
        "--gifs",
        nargs="*",
        default=None,
        help="Explicit ordered list of GIF paths to compile (omit all args for 0-GIF stub).",
    )
    args = parser.parse_args()

    if args.gifs is None:
        ANIM_DIR.mkdir(parents=True, exist_ok=True)
        gif_files = sorted(
            (p for p in ANIM_DIR.iterdir() if p.is_file() and p.suffix.lower() == ".gif"),
            key=lambda p: p.name.lower(),
        )
    else:
        gif_files = [
            (Path(p) if Path(p).is_absolute() else (REPO_ROOT / p))
            for p in args.gifs
        ]

    return build_selected_animations(gif_files)


if __name__ == "__main__":
    raise SystemExit(main())
