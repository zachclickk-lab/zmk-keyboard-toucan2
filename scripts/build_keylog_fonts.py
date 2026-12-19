#!/usr/bin/env python3
"""
Repeatable 1-bit fixed-width LVGL v8 bitmap font generator for Toucan 2 keylog walls.

Generates:
  - boards/shields/nice_view_gem/assets/keylog_fonts.h
  - boards/shields/nice_view_gem/assets/keylog_fonts.c

Fonts emitted (ASCII 0x20-0x7E + U+00B7 '·', U+21B5 '↵', U+00AB '«', U+21E5 '⇥'):
  - keylog_font_6x8  (5x7 glyph inside 6x8 cell)
  - keylog_font_6x12 (5x10 condensed Terminus-style glyph inside 6x12 cell)
"""

from __future__ import annotations

from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
ASSETS_DIR = REPO_ROOT / "boards" / "shields" / "nice_view_gem" / "assets"
OUT_H = ASSETS_DIR / "keylog_fonts.h"
OUT_C = ASSETS_DIR / "keylog_fonts.c"

# Extra Unicode codepoints appended immediately after ASCII 0x20..0x7E (indices 95..98).
EXTRA_CODEPOINTS: list[tuple[int, str]] = [
    (0x00B7, "MIDDLE DOT"),
    (0x21B5, "DOWNWARDS ARROW WITH CORNER LEFTWARDS"),
    (0x00AB, "LEFT-POINTING DOUBLE ANGLE QUOTATION MARK"),
    (0x21E5, "RIGHTWARDS ARROW TO BAR"),
]

# ---------------------------------------------------------------------------
# 1. Classic crisp 5x7 bitmap font (row-major strings, 7 rows x 5 cols)
# ---------------------------------------------------------------------------
FONT_5X7: dict[int, list[str]] = {
    0x20: [".....", ".....", ".....", ".....", ".....", ".....", "....."],  # ' '
    0x21: ["..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."],  # '!'
    0x22: [".#.#.", ".#.#.", ".#.#.", ".....", ".....", ".....", "....."],  # '"'
    0x23: [".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."],  # '#'
    0x24: ["..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."],  # '$'
    0x25: ["##..#", "##.#.", "..#..", ".#...", "#..##", "...##", "....."],  # '%'
    0x26: [".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"],  # '&'
    0x27: ["..#..", "..#..", ".#...", ".....", ".....", ".....", "....."],  # '\''
    0x28: ["...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."],  # '('
    0x29: [".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."],  # ')'
    0x2A: [".....", "..#..", "#.#.#", ".###.", "#.#.#", "..#..", "....."],  # '*'
    0x2B: [".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."],  # '+'
    0x2C: [".....", ".....", ".....", ".....", "..##.", "..#..", ".#..."],  # ','
    0x2D: [".....", ".....", ".....", "#####", ".....", ".....", "....."],  # '-'
    0x2E: [".....", ".....", ".....", ".....", ".....", "..##.", "..##."],  # '.'
    0x2F: ["....#", "...#.", "...#.", "..#..", ".#...", ".#...", "#...."],  # '/'
    0x30: [".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."],  # '0'
    0x31: ["..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."],  # '1'
    0x32: [".###.", "#...#", "....#", "..##.", ".#...", "#....", "#####"],  # '2'
    0x33: ["#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."],  # '3'
    0x34: ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."],  # '4'
    0x35: ["#####", "#....", "####.", "....#", "....#", "#...#", ".###."],  # '5'
    0x36: [".###.", "#....", "####.", "#...#", "#...#", "#...#", ".###."],  # '6'
    0x37: ["#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."],  # '7'
    0x38: [".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."],  # '8'
    0x39: [".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."],  # '9'
    0x3A: [".....", "..##.", "..##.", ".....", "..##.", "..##.", "....."],  # ':'
    0x3B: [".....", "..##.", "..##.", ".....", "..##.", "..#..", ".#..."],  # ';'
    0x3C: ["...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."],  # '<'
    0x3D: [".....", ".....", "#####", ".....", "#####", ".....", "....."],  # '='
    0x3E: [".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."],  # '>'
    0x3F: [".###.", "#...#", "....#", "..##.", "..#..", ".....", "..#.."],  # '?'
    0x40: [".###.", "#...#", "#.###", "#.#.#", "#.###", "#....", ".###."],  # '@'
    0x41: [".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],  # 'A'
    0x42: ["####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."],  # 'B'
    0x43: [".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."],  # 'C'
    0x44: ["####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."],  # 'D'
    0x45: ["#####", "#....", "#....", "####.", "#....", "#....", "#####"],  # 'E'
    0x46: ["#####", "#....", "#....", "####.", "#....", "#....", "#...."],  # 'F'
    0x47: [".###.", "#...#", "#....", "#..##", "#...#", "#...#", ".###."],  # 'G'
    0x48: ["#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],  # 'H'
    0x49: [".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."],  # 'I'
    0x4A: ["..###", "...#.", "...#.", "...#.", "#..#.", "#..#.", ".##.."],  # 'J'
    0x4B: ["#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"],  # 'K'
    0x4C: ["#....", "#....", "#....", "#....", "#....", "#....", "#####"],  # 'L'
    0x4D: ["#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"],  # 'M'
    0x4E: ["#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#", "#...#"],  # 'N'
    0x4F: [".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],  # 'O'
    0x50: ["####.", "#...#", "#...#", "####.", "#....", "#....", "#...."],  # 'P'
    0x51: [".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"],  # 'Q'
    0x52: ["####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"],  # 'R'
    0x53: [".###.", "#...#", "#....", ".###.", "....#", "#...#", ".###."],  # 'S'
    0x54: ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],  # 'T'
    0x55: ["#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],  # 'U'
    0x56: ["#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."],  # 'V'
    0x57: ["#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"],  # 'W'
    0x58: ["#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"],  # 'X'
    0x59: ["#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."],  # 'Y'
    0x5A: ["#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"],  # 'Z'
    0x5B: [".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."],  # '['
    0x5C: ["#....", ".#...", ".#...", "..#..", "...#.", "...#.", "....#"],  # '\\'
    0x5D: [".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."],  # ']'
    0x5E: ["..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....."],  # '^'
    0x5F: [".....", ".....", ".....", ".....", ".....", ".....", "#####"],  # '_'
    0x60: [".#...", "..#..", "...#.", ".....", ".....", ".....", "....."],  # '`'
    0x61: [".....", ".....", ".###.", "....#", ".####", "#...#", ".####"],  # 'a'
    0x62: ["#....", "#....", "####.", "#...#", "#...#", "#...#", "####."],  # 'b'
    0x63: [".....", ".....", ".###.", "#....", "#....", "#...#", ".###."],  # 'c'
    0x64: ["....#", "....#", ".####", "#...#", "#...#", "#...#", ".####"],  # 'd'
    0x65: [".....", ".....", ".###.", "#...#", "#####", "#....", ".###."],  # 'e'
    0x66: ["..##.", ".#..#", ".#...", "###..", ".#...", ".#...", ".#..."],  # 'f'
    0x67: [".....", ".####", "#...#", "#...#", ".####", "....#", ".###."],  # 'g'
    0x68: ["#....", "#....", "####.", "#...#", "#...#", "#...#", "#...#"],  # 'h'
    0x69: ["..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###."],  # 'i'
    0x6A: ["...#.", ".....", "..##.", "...#.", "...#.", "#..#.", ".##.."],  # 'j'
    0x6B: ["#....", "#....", "#..#.", "#.#..", "##...", "#.#..", "#..#."],  # 'k'
    0x6C: [".##..", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."],  # 'l'
    0x6D: [".....", ".....", "##.#.", "#.#.#", "#.#.#", "#...#", "#...#"],  # 'm'
    0x6E: [".....", ".....", "####.", "#...#", "#...#", "#...#", "#...#"],  # 'n'
    0x6F: [".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###."],  # 'o'
    0x70: [".....", "####.", "#...#", "#...#", "####.", "#....", "#...."],  # 'p'
    0x71: [".....", ".####", "#...#", "#...#", ".####", "....#", "....#"],  # 'q'
    0x72: [".....", ".....", "#.##.", "##..#", "#....", "#....", "#...."],  # 'r'
    0x73: [".....", ".....", ".####", "#....", ".###.", "....#", "####."],  # 's'
    0x74: [".#...", ".#...", "####.", ".#...", ".#...", ".#..#", "..##."],  # 't'
    0x75: [".....", ".....", "#...#", "#...#", "#...#", "#..##", ".##.#"],  # 'u'
    0x76: [".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.."],  # 'v'
    0x77: [".....", ".....", "#...#", "#...#", "#.#.#", "#.#.#", ".#.#."],  # 'w'
    0x78: [".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#"],  # 'x'
    0x79: [".....", "#...#", "#...#", "#...#", ".####", "....#", ".###."],  # 'y'
    0x7A: [".....", ".....", "#####", "...#.", "..#..", ".#...", "#####"],  # 'z'
    0x7B: ["..##.", ".#...", ".#...", "#....", ".#...", ".#...", "..##."],  # '{'
    0x7C: ["..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],  # '|'
    0x7D: [".##..", "...#.", "...#.", "....#", "...#.", "...#.", ".##.."],  # '}'
    0x7E: [".....", ".#...", "#.#.#", "...#.", ".....", ".....", "....."],  # '~'
    # Custom keylog symbolic glyphs
    0x00B7: [".....", ".....", ".##..", ".##..", ".....", ".....", "....."],  # '·' Space
    0x21B5: ["....#", "....#", ".#..#", "#####", ".#...", "..#..", "....."],  # '↵' Enter
    0x00AB: [".....", ".#..#", "#..#.", ".#..#", ".....", ".....", "....."],  # '«' Backspace
    0x21E5: ["....#", "..#.#", "#####", "..#.#", "....#", ".....", "....."],  # '⇥' Tab
}

# Hand-crafted, vertically centered 5x10 symbolic glyphs for keylog_font_6x12
SYMBOLIC_5X10: dict[int, list[str]] = {
    0x00B7: [  # '·' Space
        ".....",
        ".....",
        ".....",
        ".....",
        ".##..",
        ".##..",
        ".....",
        ".....",
        ".....",
        ".....",
    ],
    0x21B5: [  # '↵' Enter
        ".....",
        "....#",
        "....#",
        "....#",
        "..#.#",
        ".#..#",
        "#####",
        ".#...",
        "..#..",
        ".....",
    ],
    0x00AB: [  # '«' Backspace
        ".....",
        ".....",
        "..#.#",
        ".#.#.",
        "#.#..",
        ".#.#.",
        "..#.#",
        ".....",
        ".....",
        ".....",
    ],
    0x21E5: [  # '⇥' Tab
        ".....",
        ".....",
        ".#..#",
        "..#.#",
        "#####",
        "..#.#",
        ".#..#",
        ".....",
        ".....",
        ".....",
    ],
}


def build_5x10_condensed(glyphs_5x7: dict[int, list[str]]) -> dict[int, list[str]]:
    """
    Generate condensed Terminus-style 5x10 glyphs from 5x7 glyphs by elongating
    vertical stem rows while keeping horizontal bars 1px thin.
    """
    out: dict[int, list[str]] = {}
    for cp, rows in glyphs_5x7.items():
        if cp in SYMBOLIC_5X10:
            out[cp] = SYMBOLIC_5X10[cp]
            continue
        if cp == 0x20:
            out[cp] = ["....."] * 10
            continue
        # Map 7 rows -> 10 rows: duplicate tall vertical interior rows (indices 1, 4, 5)
        # while keeping top/mid/bottom horizontal crossbars crisp 1px lines.
        # Special-case lowercase descenders / short x-height letters cleanly.
        if cp in (0x67, 0x70, 0x71, 0x79):  # g, p, q, y (descenders)
            out[cp] = [
                ".....",
                ".....",
                rows[1],
                rows[2],
                rows[2],
                rows[3],
                rows[4],
                rows[5],
                rows[5],
                rows[6],
            ]
        elif cp in (0x2C, 0x2E, 0x5F):  # ',', '.', '_'
            out[cp] = [".....", ".....", "....."] + rows
        elif cp in (0x22, 0x27, 0x5E, 0x60):  # '"', '\'', '^', '`'
            out[cp] = [rows[0], rows[1], rows[1], rows[2]] + ["....."] * 6
        elif cp == 0x65:  # 'e' keep 1px middle bar
            out[cp] = [
                rows[0],
                rows[1],
                rows[1],
                rows[2],
                rows[3],
                rows[3],
                rows[4],
                rows[5],
                rows[5],
                rows[6],
            ]
        elif cp in (0x2D, 0x3D, 0x2B, 0x2A, 0x7E):
            out[cp] = [".....", rows[0], rows[1], rows[2], rows[3], rows[4], rows[5], rows[6], ".....", "....."]
        else:
            out[cp] = [
                rows[0],
                rows[1],
                rows[1],
                rows[2],
                rows[3],
                rows[4],
                rows[4],
                rows[5],
                rows[5],
                rows[6],
            ]
    return out


def pack_lvgl_v8_1bit_glyph(rows: list[str], box_w: int, box_h: int) -> list[int]:
    """
    Pack a glyph into LVGL v8 `bpp = 1` continuous MSB-first bitstream:
    bit `y * box_w + x` -> byte `bit_idx >> 3`, mask `1 << (7 - (bit_idx & 7))`.
    """
    assert len(rows) == box_h, f"Expected {box_h} rows, got {len(rows)}"
    total_bits = box_w * box_h
    total_bytes = (total_bits + 7) // 8
    out = [0] * total_bytes
    bit_idx = 0
    for r in rows:
        assert len(r) == box_w, f"Expected row width {box_w}, got {len(r)}: {r!r}"
        for ch in r:
            if ch != ".":
                out[bit_idx >> 3] |= 1 << (7 - (bit_idx & 7))
            bit_idx += 1
    return out


def all_codepoints() -> list[int]:
    return list(range(0x20, 0x7F)) + [cp for cp, _ in EXTRA_CODEPOINTS]


def generate_c_files() -> None:
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    font_5x10 = build_5x10_condensed(FONT_5X7)
    cps = all_codepoints()

    fonts = [
        {
            "name": "keylog_font_6x8",
            "glyphs": FONT_5X7,
            "box_w": 5,
            "box_h": 7,
            "adv_w": 6,
            "line_height": 8,
            "base_line": 0,
            "ofs_x": 0,
            "ofs_y": 1,
        },
        {
            "name": "keylog_font_6x12",
            "glyphs": font_5x10,
            "box_w": 5,
            "box_h": 10,
            "adv_w": 6,
            "line_height": 12,
            "base_line": 0,
            "ofs_x": 0,
            "ofs_y": 1,
        },
    ]

    OUT_H.write_text(
        """/* Auto-generated by scripts/build_keylog_fonts.py — do not edit manually. */
#pragma once

#include <lvgl.h>

LV_FONT_DECLARE(keylog_font_6x8);
LV_FONT_DECLARE(keylog_font_6x12);
""",
        encoding="utf-8",
        newline="\n",
    )

    c_lines: list[str] = [
        "/* Auto-generated by scripts/build_keylog_fonts.py — do not edit manually. */",
        "#include <stdbool.h>",
        "#include <stddef.h>",
        "#include <stdint.h>",
        '#include "keylog_fonts.h"',
        "",
        "struct keylog_bitmap_font_dsc {",
        "    const uint8_t *bitmaps;",
        "    uint8_t box_w;",
        "    uint8_t box_h;",
        "    uint8_t adv_w;",
        "    int8_t ofs_x;",
        "    int8_t ofs_y;",
        "    uint8_t bytes_per_glyph;",
        "};",
        "",
        "static int keylog_font_lookup_idx(uint32_t letter) {",
        "    if (letter >= 0x20U && letter <= 0x7EU) {",
        "        return (int)(letter - 0x20U);",
        "    }",
        "    switch (letter) {",
        "    case 0x00B7U: /* MIDDLE DOT '·' */",
        "        return 95;",
        "    case 0x21B5U: /* RETURN '↵' */",
        "        return 96;",
        "    case 0x00ABU: /* BACKSPACE '«' */",
        "        return 97;",
        "    case 0x21E5U: /* TAB '⇥' */",
        "        return 98;",
        "    default:",
        "        return -1;",
        "    }",
        "}",
        "",
        "static bool keylog_font_get_glyph_dsc(const lv_font_t *font, lv_font_glyph_dsc_t *dsc_out,",
        "                                      uint32_t letter, uint32_t letter_next) {",
        "    (void)letter_next;",
        "    int idx = keylog_font_lookup_idx(letter);",
        "    if (idx < 0) {",
        "        return false;",
        "    }",
        "    const struct keylog_bitmap_font_dsc *fdsc =",
        "        (const struct keylog_bitmap_font_dsc *)font->dsc;",
        "    dsc_out->resolved_font = font;",
        "    dsc_out->adv_w = fdsc->adv_w;",
        "    dsc_out->box_w = fdsc->box_w;",
        "    dsc_out->box_h = fdsc->box_h;",
        "    dsc_out->ofs_x = fdsc->ofs_x;",
        "    dsc_out->ofs_y = fdsc->ofs_y;",
        "    dsc_out->bpp = 1;",
        "    dsc_out->is_placeholder = 0;",
        "    return true;",
        "}",
        "",
        "static const uint8_t *keylog_font_get_glyph_bitmap(const lv_font_t *font, uint32_t letter) {",
        "    int idx = keylog_font_lookup_idx(letter);",
        "    if (idx < 0) {",
        "        return NULL;",
        "    }",
        "    const struct keylog_bitmap_font_dsc *fdsc =",
        "        (const struct keylog_bitmap_font_dsc *)font->dsc;",
        "    return &fdsc->bitmaps[(size_t)idx * fdsc->bytes_per_glyph];",
        "}",
        "",
    ]

    total_bytes = 0
    for f in fonts:
        name = f["name"]
        bw, bh = f["box_w"], f["box_h"]
        bpg = (bw * bh + 7) // 8
        total_bytes += len(cps) * bpg

        c_lines.append(
            f"/* {name}: {bw}x{bh} glyph in {f['adv_w']}x{f['line_height']} cell, "
            f"{len(cps)} glyphs x {bpg} B = {len(cps) * bpg} B */"
        )
        c_lines.append(f"static const uint8_t {name}_bitmaps[{len(cps) * bpg}] = {{")
        for cp in cps:
            packed = pack_lvgl_v8_1bit_glyph(f["glyphs"][cp], bw, bh)
            hex_vals = ", ".join(f"0x{b:02x}" for b in packed)
            ch_label = chr(cp) if 0x20 <= cp <= 0x7E and cp != 0x5C else f"U+{cp:04X}"
            c_lines.append(f"    {hex_vals}, /* {ch_label} */")
        c_lines.extend(
            [
                "};",
                "",
                f"static const struct keylog_bitmap_font_dsc {name}_dsc = {{",
                f"    .bitmaps = {name}_bitmaps,",
                f"    .box_w = {bw},",
                f"    .box_h = {bh},",
                f"    .adv_w = {f['adv_w']},",
                f"    .ofs_x = {f['ofs_x']},",
                f"    .ofs_y = {f['ofs_y']},",
                f"    .bytes_per_glyph = {bpg},",
                "};",
                "",
                f"const lv_font_t {name} = {{",
                "    .get_glyph_dsc = keylog_font_get_glyph_dsc,",
                "    .get_glyph_bitmap = keylog_font_get_glyph_bitmap,",
                f"    .line_height = {f['line_height']},",
                f"    .base_line = {f['base_line']},",
                "    .subpx = LV_FONT_SUBPX_NONE,",
                "    .underline_position = 0,",
                "    .underline_thickness = 0,",
                f"    .dsc = &{name}_dsc,",
                "    .fallback = NULL,",
                "};",
                "",
            ]
        )

    OUT_C.write_text("\n".join(c_lines), encoding="utf-8", newline="\n")
    print(
        f"Generated {OUT_H.relative_to(REPO_ROOT)} & {OUT_C.relative_to(REPO_ROOT)} "
        f"({len(fonts)} fonts, {len(cps)} glyphs each, {total_bytes:,} bytes total bitmap flash)."
    )


if __name__ == "__main__":
    generate_c_files()
