#!/usr/bin/env python3
"""
Build 1-bit Atkinson-dithered Dancing Baby sprite frames (PackBits RLE-compressed)
for Toucan 2's 144x168 Sharp MIP central display (LVGL v8) and generate
library/previews/dancing_baby_preview.png.

Outputs:
  - boards/shields/nice_view_gem/assets/dancing_baby_frames.h
  - boards/shields/nice_view_gem/assets/dancing_baby_frames.c
  - library/previews/dancing_baby_preview.png
"""

from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageEnhance

REPO_ROOT = Path(__file__).resolve().parent.parent
VIDEO_PATH = REPO_ROOT / "library" / "gifs" / "dancing_baby.mp4"
ASSETS_DIR = REPO_ROOT / "boards" / "shields" / "nice_view_gem" / "assets"
OUT_H = ASSETS_DIR / "dancing_baby_frames.h"
OUT_C = ASSETS_DIR / "dancing_baby_frames.c"
PREVIEW_PATH = REPO_ROOT / "library" / "previews" / "dancing_baby_preview.png"

# Full iconic master dance loop (arm waves, overhead claps, bow, kicks, 360 turn, hip twists)
# Verified exact start->end loop seam (MSE = 1.5 between 16.20s and 32.40s)
CYCLE_START_S = 16.20
CYCLE_END_S = 32.40
CYCLE_DUR_S = CYCLE_END_S - CYCLE_START_S  # 16.20s
FRAME_COUNT = 162                          # 10.0 FPS (100 ms/frame), full 16.20s master loop
FRAME_PERIOD_MS = 100

# Enlarged sprite box target (~76-80 x 132-136 px), bottom-right anchored
MAX_SPRITE_W = 80
MAX_SPRITE_H = 134
RIGHT_MARGIN = 2
BOTTOM_MARGIN = 2
INNER_RIGHT_PAD = 2  # >= 2 px right padding inside sprite box so hands never kiss edge

# Screen & font layout (6x8 monospace bitmap font: keylog_font_6x8)
SCREEN_W = 144
SCREEN_H = 168
FONT_W = 6
FONT_H = 8
LINE_PITCH = 9   # 8px glyph + 1px breathing room
TEXT_LEFT_X = 4
TEXT_TOP_Y = 4
GUTTER_PX = 3    # visual gutter between text and baby silhouette

# Pre-dither tuning
BG_CRUSH_THRESHOLD = 18  # upper-body black crush threshold
FOOT_BG_CRUSH_MIN = 8    # lower crush threshold near ankles/feet to prevent dropout
CONTRAST_FACTOR = 1.25
MIDTONE_GAMMA = 0.85     # < 1.0 lifts midtones for crisp 1-bit skin shading
FOOT_RAMP_START = 0.72   # bottom ~28% (calves, ankles, feet)
FOOT_GAMMA_BOTTOM = 0.55 # stronger midtone lift at bottom edge
FOOT_GAIN_BOTTOM = 1.38  # gentle luminance boost at bottom edge

SAMPLE_LYRICS = (
    "Ooga-chaka, ooga-ooga, ooga-chaka, ooga-ooga! "
    "I can't stop this feeling deep inside of me. "
    "Girl, you just don't realize what you do to me. "
    "When you hold me in your arms so tight, "
    "you let me know everything's all right. "
    "I'm hooked on a feeling! "
)


def find_ffmpeg() -> str:
    exe = shutil.which("ffmpeg")
    if exe:
        return exe
    try:
        import imageio_ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError:
        print("Error: ffmpeg not found on PATH and imageio-ffmpeg is not installed.", file=sys.stderr)
        sys.exit(1)


def extract_cycle_frames(video_path: Path, count: int) -> list[Image.Image]:
    ffmpeg = find_ffmpeg()
    fps_expr = f"{count}/{CYCLE_DUR_S:.6f}"
    with tempfile.TemporaryDirectory(prefix="baby_frames_") as tmpdir:
        out_pat = str(Path(tmpdir) / "f_%04d.png")
        subprocess.run(
            [
                ffmpeg, "-y",
                "-ss", f"{CYCLE_START_S:.3f}",
                "-t", f"{CYCLE_DUR_S:.3f}",
                "-i", str(video_path),
                "-vf", f"fps={fps_expr}",
                out_pat,
            ],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        paths = sorted(Path(tmpdir).glob("f_*.png"))[:count]
        if len(paths) < count:
            raise RuntimeError(f"Expected {count} frames, got {len(paths)}")
        return [Image.open(p).convert("RGB") for p in paths]


def compute_shared_bbox(frames: list[Image.Image], thresh: int = 14) -> tuple[int, int, int, int]:
    src_w, src_h = frames[0].size
    min_x, min_y = src_w, src_h
    max_x, max_y = 0, 0

    for im in frames:
        gray = im.convert("L")
        mask = gray.point(lambda p: 255 if p > thresh else 0)
        bbox = mask.getbbox()
        if bbox:
            min_x = min(min_x, bbox[0])
            min_y = min(min_y, bbox[1])
            max_x = max(max_x, bbox[2])
            max_y = max(max_y, bbox[3])

    pad = 6
    min_x = max(0, min_x - pad)
    min_y = max(0, min_y - pad)
    max_x = min(src_w, max_x + pad)
    max_y = min(src_h, max_y + pad)
    return (min_x, min_y, max_x, max_y)


def preprocess_gray(img: Image.Image) -> Image.Image:
    gray = img.convert("L")
    w, h = gray.size
    src = gray.tobytes()
    out = bytearray(w * h)

    for y in range(h):
        frac = y / max(1, h - 1)
        if frac <= FOOT_RAMP_START:
            t = 0.0
        else:
            u = (frac - FOOT_RAMP_START) / (1.0 - FOOT_RAMP_START)
            t = u * u * (3.0 - 2.0 * u)

        crush = BG_CRUSH_THRESHOLD * (1.0 - t) + FOOT_BG_CRUSH_MIN * t
        gamma = MIDTONE_GAMMA * (1.0 - t) + FOOT_GAMMA_BOTTOM * t
        gain = 1.0 * (1.0 - t) + FOOT_GAIN_BOTTOM * t

        row_off = y * w
        for x in range(w):
            v = src[row_off + x]
            if v <= crush:
                out[row_off + x] = 0
                continue
            norm = (v - crush) / (255.0 - crush)
            val = ((norm ** gamma) * 255.0) * gain
            out[row_off + x] = min(255, int(round(val)))

    boosted = Image.frombytes("L", (w, h), bytes(out))
    boosted = ImageEnhance.Contrast(boosted).enhance(CONTRAST_FACTOR)
    b_raw = boosted.tobytes()
    final = bytearray(w * h)
    for i, orig_v in enumerate(out):
        if orig_v == 0:
            final[i] = 0
        else:
            final[i] = 0 if b_raw[i] <= 10 else b_raw[i]
    return Image.frombytes("L", (w, h), bytes(final))


def atkinson_dither(gray: Image.Image) -> list[list[int]]:
    w, h = gray.size
    raw = gray.tobytes()
    buf = [[float(raw[y * w + x]) for x in range(w)] for y in range(h)]
    bits = [[0] * w for _ in range(h)]

    for y in range(h):
        row = buf[y]
        for x in range(w):
            old_val = row[x]
            new_val = 255.0 if old_val >= 128.0 else 0.0
            row[x] = new_val
            bits[y][x] = 1 if new_val > 0.0 else 0

            err = (old_val - new_val) / 8.0
            if err == 0.0:
                continue
            if x + 1 < w:
                row[x + 1] += err
            if x + 2 < w:
                row[x + 2] += err
            if y + 1 < h:
                nr = buf[y + 1]
                if x - 1 >= 0:
                    nr[x - 1] += err
                nr[x] += err
                if x + 1 < w:
                    nr[x + 1] += err
            if y + 2 < h:
                buf[y + 2][x] += err

    return bits


def pack_1bit_msb(bits: list[list[int]]) -> list[int]:
    h = len(bits)
    w = len(bits[0])
    stride = (w + 7) // 8
    out: list[int] = []
    for y in range(h):
        row = bits[y]
        for b in range(stride):
            val = 0
            x0 = b * 8
            for bit in range(8):
                x = x0 + bit
                if x < w and row[x]:
                    val |= 1 << (7 - bit)
            out.append(val)
    return out


def packbits_rle_encode(data: list[int]) -> list[int]:
    """
    Standard byte-level PackBits RLE:
      - Control byte c in [0..127]: copy next (c + 1) literal bytes.
      - Control byte c in [128..255]: repeat next 1 byte (257 - c) times (run 2..129).
    Zero-allocation streaming decode in C directly into keylog_canvas_buf.
    """
    n = len(data)
    out: list[int] = []
    i = 0
    while i < n:
        # Check for run of >= 3 identical bytes (or >= 2 at end)
        run_len = 1
        while i + run_len < n and run_len < 129 and data[i + run_len] == data[i]:
            run_len += 1
        if run_len >= 3:
            out.append(257 - run_len)
            out.append(data[i])
            i += run_len
        else:
            lit_start = i
            lit_len = 0
            while i < n and lit_len < 128:
                # Stop literal if a run of >= 3 starts here
                if i + 2 < n and data[i] == data[i + 1] == data[i + 2]:
                    break
                i += 1
                lit_len += 1
            out.append(lit_len - 1)
            out.extend(data[lit_start : lit_start + lit_len])
    return out


def packbits_rle_decode(encoded: list[int], expected_len: int) -> list[int]:
    out: list[int] = []
    i = 0
    n = len(encoded)
    while i < n:
        ctrl = encoded[i]
        i += 1
        if ctrl < 128:
            count = ctrl + 1
            out.extend(encoded[i : i + count])
            i += count
        else:
            count = 257 - ctrl
            val = encoded[i]
            i += 1
            out.extend([val] * count)
    assert len(out) == expected_len, f"RLE decode len mismatch: {len(out)} vs {expected_len}"
    return out


def compute_stepped_row_table(
    all_bits: list[list[list[int]]], sprite_x: int, sprite_y: int, sprite_w: int, sprite_h: int
) -> list[tuple[int, int]]:
    union_left = [SCREEN_W] * SCREEN_H
    for bits in all_bits:
        for sy in range(sprite_h):
            screen_y = sprite_y + sy
            if not (0 <= screen_y < SCREEN_H):
                continue
            row = bits[sy]
            for sx in range(sprite_w):
                if row[sx]:
                    screen_x = sprite_x + sx
                    if screen_x < union_left[screen_y]:
                        union_left[screen_y] = screen_x
                    break

    rows: list[tuple[int, int]] = []
    y = TEXT_TOP_Y
    while y + FONT_H <= SCREEN_H - 2:
        min_baby_x = SCREEN_W
        for py in range(max(0, y - 1), min(SCREEN_H, y + FONT_H + 1)):
            if union_left[py] < min_baby_x:
                min_baby_x = union_left[py]

        if min_baby_x >= SCREEN_W:
            avail_w = (SCREEN_W - TEXT_LEFT_X) - TEXT_LEFT_X
        else:
            avail_w = (min_baby_x - GUTTER_PX) - TEXT_LEFT_X

        max_chars = max(0, avail_w // FONT_W)
        rows.append((y, max_chars))
        y += LINE_PITCH

    return rows


def wrap_next_row(text: str, start: int, limit_end: int, max_chars: int) -> tuple[int, int, int]:
    n = len(text)

    def ch_at(i: int) -> str:
        c = text[i % n]
        return " " if c in ("\r", "\n") else c

    while start < limit_end and ch_at(start) == " ":
        start += 1

    avail = limit_end - start
    if avail <= 0 or max_chars <= 0:
        return (start, 0, start)
    if avail <= max_chars:
        return (start, avail, start + avail)

    if ch_at(start + max_chars) == " ":
        return (start, max_chars, start + max_chars + 1)

    for k in range(max_chars - 1, 0, -1):
        if ch_at(start + k) == " ":
            return (start, k, start + k + 1)

    for k in range(max_chars - 1, -1, -1):
        if ch_at(start + k) in "-,.!?;:":
            return (start, k + 1, start + k + 1)

    return (start, max_chars, start + max_chars)


def load_keylog_6x8_bitmaps() -> dict[int, list[str]]:
    sys.path.insert(0, str(REPO_ROOT / "scripts"))
    try:
        import build_keylog_fonts as bkf
        return bkf.FONT_5X7
    except Exception:
        return {}


def draw_5x7_text(img: Image.Image, x: int, y: int, text: str, fg_val: int, font_map: dict) -> None:
    px = img.load()
    w, h = img.size
    for idx, ch in enumerate(text):
        cx = x + idx * FONT_W
        rows = font_map.get(ord(ch))
        if rows is None:
            continue
        for ry, row_str in enumerate(rows):
            py = y + ry
            if 0 <= py < h:
                for rx, bit_ch in enumerate(row_str):
                    if bit_ch == "#":
                        px_x = cx + rx
                        if 0 <= px_x < w:
                            px[px_x, py] = fg_val


def render_mockup_dark(
    baby_bits: list[list[int]],
    sprite_x: int,
    sprite_y: int,
    row_table: list[tuple[int, int]],
    font_map: dict,
) -> Image.Image:
    im = Image.new("L", (SCREEN_W, SCREEN_H), 0)
    px = im.load()

    sh = len(baby_bits)
    sw = len(baby_bits[0])
    for sy in range(sh):
        for sx in range(sw):
            if baby_bits[sy][sx]:
                dx, dy = sprite_x + sx, sprite_y + sy
                if 0 <= dx < SCREEN_W and 0 <= dy < SCREEN_H:
                    px[dx, dy] = 255

    pos = 0
    limit_end = len(SAMPLE_LYRICS) * 2
    n = len(SAMPLE_LYRICS)
    for y, max_chars in row_table:
        draw_start, draw_len, next_pos = wrap_next_row(SAMPLE_LYRICS, pos, limit_end, max_chars)
        line = "".join(
            " " if SAMPLE_LYRICS[(draw_start + i) % n] in ("\r", "\n") else SAMPLE_LYRICS[(draw_start + i) % n]
            for i in range(draw_len)
        )
        draw_5x7_text(im, TEXT_LEFT_X, y, line, 255, font_map)
        pos = next_pos

    return im


def build_preview_png(
    all_bits: list[list[list[int]]],
    sprite_x: int,
    sprite_y: int,
    row_table: list[tuple[int, int]],
) -> None:
    """Physical Dark Mode preview: 16 evenly spaced keyframes across the full phrase + 2 composite mockups."""
    font_map = load_keylog_6x8_bitmaps()
    sw = len(all_bits[0][0])
    sh = len(all_bits[0])
    total_frames = len(all_bits)

    # Sample 16 keyframes evenly across the full dance routine
    key_indices = [int(round(i * (total_frames - 1) / 15.0)) for i in range(16)]

    scale = 2
    cols = 8
    rows = 2
    cell_w = sw * scale + 6
    cell_h = sh * scale + 16
    pad = 12

    sheet_w = cols * cell_w + pad * 2
    sheet_h = rows * cell_h + 26

    mock_a = render_mockup_dark(all_bits[key_indices[0]], sprite_x, sprite_y, row_table, font_map)
    mock_b = render_mockup_dark(all_bits[key_indices[5]], sprite_x, sprite_y, row_table, font_map)
    mock_a_2x = mock_a.resize((SCREEN_W * 2, SCREEN_H * 2), Image.Resampling.NEAREST)
    mock_b_2x = mock_b.resize((SCREEN_W * 2, SCREEN_H * 2), Image.Resampling.NEAREST)

    mock_section_h = SCREEN_H * 2 + 46
    total_w = max(sheet_w, SCREEN_W * 4 + pad * 3 + 24)
    total_h = pad + sheet_h + pad + mock_section_h + pad

    canvas = Image.new("RGB", (total_w, total_h), (38, 42, 48))
    draw = ImageDraw.Draw(canvas)

    draw.text(
        (pad, pad),
        (
            f"Dancing Baby Keyframes - PHYSICAL DARK MODE ({sw}x{sh}, {total_frames} frames, "
            f"{CYCLE_START_S:.2f}s->{CYCLE_END_S:.2f}s @ {1000.0/FRAME_PERIOD_MS:.1f} FPS)"
        ),
        fill=(240, 240, 240),
    )
    y0 = pad + 20
    for idx_pos, f_idx in enumerate(key_indices):
        bits = all_bits[f_idx]
        r, c = divmod(idx_pos, cols)
        flat = bytes(255 if bits[y][x] else 0 for y in range(sh) for x in range(sw))
        fim = Image.frombytes("L", (sw, sh), flat).resize((sw * scale, sh * scale), Image.Resampling.NEAREST)
        cx = pad + c * cell_w
        cy = y0 + r * cell_h
        canvas.paste(fim.convert("RGB"), (cx, cy))
        draw.rectangle([cx, cy, cx + sw * scale - 1, cy + sh * scale - 1], outline=(100, 110, 125))
        t_s = CYCLE_START_S + f_idx * (CYCLE_DUR_S / total_frames)
        draw.text((cx + 2, cy + sh * scale + 2), f"F{f_idx:03d} ({t_s:.1f}s)", fill=(220, 220, 220))

    y_mock = pad + sheet_h + pad
    draw.text(
        (pad, y_mock),
        "144x168 Composite Mockups (2x zoom, PHYSICAL DARK MODE: solid black bg, light baby + lyrics)",
        fill=(240, 240, 240),
    )
    ym = y_mock + 22
    x1 = pad
    x2 = pad + SCREEN_W * 2 + 24

    canvas.paste(mock_a_2x.convert("RGB"), (x1, ym))
    draw.rectangle([x1 - 1, ym - 1, x1 + SCREEN_W * 2, ym + SCREEN_H * 2], outline=(160, 170, 185))
    draw.text((x1, ym + SCREEN_H * 2 + 4), f"Frame F{key_indices[0]:03d} (start pose)", fill=(220, 220, 220))

    canvas.paste(mock_b_2x.convert("RGB"), (x2, ym))
    draw.rectangle([x2 - 1, ym - 1, x2 + SCREEN_W * 2, ym + SCREEN_H * 2], outline=(160, 170, 185))
    draw.text((x2, ym + SCREEN_H * 2 + 4), f"Frame F{key_indices[5]:03d} (mid-dance action)", fill=(220, 220, 220))

    PREVIEW_PATH.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(PREVIEW_PATH)


def write_c_assets(
    rle_frames: list[list[int]],
    sw: int,
    sh: int,
    sprite_x: int,
    sprite_y: int,
) -> None:
    stride = (sw + 7) // 8
    raw_frame_bytes = stride * sh
    offsets: list[int] = []
    blob: list[int] = []
    for rf in rle_frames:
        offsets.append(len(blob))
        blob.extend(rf)
    offsets.append(len(blob))  # Sentinel end offset for O(1) frame length

    table_bytes = len(offsets) * 4
    total_flash = len(blob) + table_bytes

    h_text = f"""/* Auto-generated by scripts/build_dancing_baby.py — do not edit manually. */
#pragma once

#include <stdint.h>

#define DANCING_BABY_W           {sw}U
#define DANCING_BABY_H           {sh}U
#define DANCING_BABY_STRIDE      {stride}U
#define DANCING_BABY_X           {sprite_x}
#define DANCING_BABY_Y           {sprite_y}
#define DANCING_BABY_FRAME_COUNT {len(rle_frames)}U
#define DANCING_BABY_FRAME_BYTES {raw_frame_bytes}U
#define DANCING_BABY_RLE_BYTES   {len(blob)}U
#define DANCING_BABY_FRAME_MS    {FRAME_PERIOD_MS}U

/*
 * PackBits RLE-compressed 1-bit MSB-first monochrome frames
 * (bit 1 = foreground ink, bit 0 = transparent/bg).
 * Frame i spans [dancing_baby_rle_offsets[i] .. dancing_baby_rle_offsets[i + 1]).
 */
extern const uint32_t dancing_baby_rle_offsets[DANCING_BABY_FRAME_COUNT + 1U];
extern const uint8_t dancing_baby_rle_data[DANCING_BABY_RLE_BYTES];
"""
    OUT_H.write_text(h_text, encoding="utf-8", newline="\n")

    lines = [
        "/* Auto-generated by scripts/build_dancing_baby.py — do not edit manually. */",
        '#include "dancing_baby_frames.h"',
        "",
        f"/* {len(rle_frames)} frames @ {sw}x{sh} | raw {raw_frame_bytes * len(rle_frames)} B -> RLE {len(blob)} B + {table_bytes} B offsets = {total_flash} B total Flash */",
        "const uint32_t dancing_baby_rle_offsets[DANCING_BABY_FRAME_COUNT + 1U] = {",
    ]
    for i in range(0, len(offsets), 10):
        chunk = ", ".join(f"{o}U" for o in offsets[i : i + 10])
        lines.append(f"    {chunk},")
    lines.extend([
        "};",
        "",
        "const uint8_t dancing_baby_rle_data[DANCING_BABY_RLE_BYTES] = {",
    ])
    for i in range(0, len(blob), 16):
        chunk = ", ".join(f"0x{b:02x}" for b in blob[i : i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append("")
    OUT_C.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def main() -> int:
    if not VIDEO_PATH.is_file():
        print(f"Error: {VIDEO_PATH} not found.", file=sys.stderr)
        return 1

    raw_frames = extract_cycle_frames(VIDEO_PATH, FRAME_COUNT)
    src_w, src_h = raw_frames[0].size

    # Compute per-frame bboxes + shared vertical bounds (zero vertical bob/jitter)
    per_bboxes: list[tuple[int, int, int, int]] = []
    min_y, max_y = src_h, 0
    for im in raw_frames:
        gray = im.convert("L")
        mask = gray.point(lambda p: 255 if p > 14 else 0)
        bb = mask.getbbox() or (0, 0, src_w, src_h)
        per_bboxes.append(bb)
        min_y = min(min_y, bb[1])
        max_y = max(max_y, bb[3])

    min_y = max(0, min_y - 6)
    max_y = min(src_h, max_y + 6)
    bh = max_y - min_y

    # Preserve full 80x134 sprite box; compute crop width in source pixels matching 78:134 aspect
    sw = MAX_SPRITE_W
    sh = MAX_SPRITE_H
    fig_w = sw - INNER_RIGHT_PAD  # 78 px active figure width + 2 px right pad
    crop_w = int(round(bh * (fig_w / sh)))

    # Smooth circularly-filtered horizontal center per frame so the baby stays centered
    # inside the 80x134 box with zero jump across the 16.20s loop seam
    raw_cx = [0.5 * (bb[0] + bb[2]) for bb in per_bboxes]
    n_f = len(raw_cx)
    win = 7  # +/-7 frames circular Gaussian-like box smooth
    smooth_cx: list[float] = []
    for i in range(n_f):
        acc = 0.0
        for k in range(-win, win + 1):
            acc += raw_cx[(i + k) % n_f]
        smooth_cx.append(acc / (2 * win + 1))

    sprite_x = SCREEN_W - RIGHT_MARGIN - sw
    sprite_y = SCREEN_H - BOTTOM_MARGIN - sh

    all_bits: list[list[list[int]]] = []
    rle_frames: list[list[int]] = []
    stride = (sw + 7) // 8
    raw_frame_bytes = stride * sh

    for idx_f, im in enumerate(raw_frames):
        cx = smooth_cx[idx_f]
        bb = per_bboxes[idx_f]
        left = int(round(cx - crop_w / 2.0))
        # Gently clamp so outstretched hands/feet stay inside crop window whenever possible
        if bb[2] - bb[0] <= crop_w - 8:
            if bb[0] - 4 < left:
                left = bb[0] - 4
            if bb[2] + 4 > left + crop_w:
                left = bb[2] + 4 - crop_w
        left = max(0, min(src_w - crop_w, left))
        cropped = im.crop((left, min_y, left + crop_w, max_y))
        resized = cropped.resize((fig_w, sh), Image.Resampling.LANCZOS)
        padded = Image.new("RGB", (sw, sh), (0, 0, 0))
        padded.paste(resized, (0, 0))
        gray = preprocess_gray(padded)
        bits = atkinson_dither(gray)
        all_bits.append(bits)
        packed = pack_1bit_msb(bits)
        enc = packbits_rle_encode(packed)
        assert packbits_rle_decode(enc, raw_frame_bytes) == packed
        rle_frames.append(enc)

    row_table = compute_stepped_row_table(all_bits, sprite_x, sprite_y, sw, sh)
    write_c_assets(rle_frames, sw, sh, sprite_x, sprite_y)
    build_preview_png(all_bits, sprite_x, sprite_y, row_table)

    rle_bytes = sum(len(rf) for rf in rle_frames)
    raw_total = raw_frame_bytes * len(rle_frames)
    table_bytes = (len(rle_frames) + 1) * 4
    total_flash = rle_bytes + table_bytes
    max_lit_x = max(
        sprite_x + sx
        for bits in all_bits
        for sy in range(sh)
        for sx in range(sw)
        if bits[sy][sx]
    )
    print(f"Shared vertical bounds: y={min_y}..{max_y} (bh={bh}), source crop_w={crop_w}")
    print(f"Sprite: {sw}x{sh} (figure {fig_w}x{sh} + {INNER_RIGHT_PAD}px right pad) at ({sprite_x}, {sprite_y}), stride={stride} B/row")
    print(f"Max lit x={max_lit_x} (right edge clearance = {SCREEN_W - 1 - max_lit_x} px)")
    print(f"Frames: {len(rle_frames)} ({CYCLE_START_S:.2f}s -> {CYCLE_END_S:.2f}s, {CYCLE_DUR_S:.2f}s, {FRAME_PERIOD_MS} ms/frame = {1000.0/FRAME_PERIOD_MS:.1f} FPS)")
    print(f"Flash: raw {raw_total:,} B -> PackBits RLE {rle_bytes:,} B + {table_bytes:,} B offsets = {total_flash:,} B total ({100.0*(1.0 - total_flash/raw_total):.1f}% savings)")
    print(f"Stepped row table ({len(row_table)} rows, sum={sum(mc for _, mc in row_table)} chars):")
    for idx, (y, mc) in enumerate(row_table):
        print(f"    {{ 4, {y:3d}, {mc:2d} }},")
    print(f"Preview saved: {PREVIEW_PATH}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
