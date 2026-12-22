#!/usr/bin/env python3
"""
Synchronize Toucan 2 central display screens from `screens.json`.

Reads `screens.json` at the repo root, validates `active_cycle` against
`catalog`, regenerates bitmap C arrays ONLY for GIF/media screens currently
enabled in `active_cycle`, and writes:
  - boards/shields/nice_view_gem/widgets/screen_manifest_gen.h
  - boards/shields/nice_view_gem/assets/custom_animations.{h,c}
  - (on missing output or --rebuild) portrait/brawl/dancing_baby asset files

Disabled screens are excluded at compile time via `#ifdef SCREEN_ENABLE_<ID>`
and CMake checks against `screen_manifest_gen.h`, so they consume 0 B Flash.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_CONFIG_PATH = REPO_ROOT / "screens.json"
NICE_VIEW_DIR = REPO_ROOT / "boards" / "shields" / "nice_view_gem"
ASSETS_DIR = NICE_VIEW_DIR / "assets"
MANIFEST_OUT = NICE_VIEW_DIR / "widgets" / "screen_manifest_gen.h"

VALID_TYPES = frozenset(
    {"status", "gif", "portrait", "brawl", "text_label", "text_canvas", "procedural"}
)
VALID_ID_RE = re.compile(r"^[a-z][a-z0-9_]*$")

# Built-in C label visualizer IDs -> spec macro in widgets/keylog.c
LABEL_SPEC_MACROS: dict[str, str] = {
    "keylog_6x8": "KEYLOG_LABEL_SPEC_6X8",
    "keylog_8x8": "KEYLOG_LABEL_SPEC_8X8",
    "keylog_6x8_sym": "KEYLOG_LABEL_SPEC_6X8_SYM",
    "keylog_6x12_sym": "KEYLOG_LABEL_SPEC_6X12_SYM",
}

# Built-in canvas visualizer IDs that read from the shared 512-event ring buffer.
RING_CANVAS_IDS = frozenset(
    {"badges", "recede", "cad_hero", "cadence", "receipt", "crawl"}
)

# Built-in procedural 1-bit display mode IDs (implemented in widgets/procedural.c).
PROCEDURAL_IDS = frozenset(
    {"seismograph", "odometer_wpm", "falling_sand", "heatmap_36", "cave_formations"}
)

# Standalone generated media assets (id -> builder script + generated outputs).
MEDIA_BUILDERS: dict[str, tuple[Path, tuple[Path, ...]]] = {
    "portrait": (
        REPO_ROOT / "scripts" / "build_portrait_status.py",
        (ASSETS_DIR / "portrait_status.h", ASSETS_DIR / "portrait_status.c"),
    ),
    "brawl": (
        REPO_ROOT / "scripts" / "build_brawl_sprites.py",
        (ASSETS_DIR / "brawl_frames.h", ASSETS_DIR / "brawl_frames.c"),
    ),
    "dancing_baby": (
        REPO_ROOT / "scripts" / "build_dancing_baby.py",
        (ASSETS_DIR / "dancing_baby_frames.h", ASSETS_DIR / "dancing_baby_frames.c"),
    ),
}


def c_escape(text: str) -> str:
    """Escape a string literal safely for C source output."""
    return text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\r", "")


def macro_name(screen_id: str) -> str:
    return screen_id.upper()


def load_and_validate(config_path: Path) -> tuple[list[str], dict[str, dict[str, Any]]]:
    """Load `screens.json` and validate schema, IDs, types, and referenced media."""
    if not config_path.is_file():
        raise ValueError(f"Config file not found: {config_path}")

    raw = json.loads(config_path.read_text(encoding="utf-8"))
    if not isinstance(raw, dict):
        raise ValueError("screens.json must contain a top-level JSON object.")

    active_cycle = raw.get("active_cycle")
    catalog = raw.get("catalog")

    if not isinstance(active_cycle, list) or not active_cycle:
        raise ValueError('"active_cycle" must be a non-empty list of screen IDs.')
    if not isinstance(catalog, dict) or not catalog:
        raise ValueError('"catalog" must be a non-empty object mapping screen IDs to metadata.')

    for cid, meta in catalog.items():
        if not isinstance(cid, str) or not VALID_ID_RE.match(cid):
            raise ValueError(f'Invalid catalog screen ID "{cid}" (use lowercase [a-z0-9_]).')
        if not isinstance(meta, dict):
            raise ValueError(f'Catalog entry "{cid}" must be a JSON object.')
        stype = meta.get("type")
        if stype not in VALID_TYPES:
            raise ValueError(
                f'Catalog entry "{cid}" has invalid type "{stype}" '
                f"(expected one of {sorted(VALID_TYPES)})."
            )
        if not isinstance(meta.get("description"), str):
            raise ValueError(f'Catalog entry "{cid}" must have a string "description".')
        if not isinstance(meta.get("toast_label"), str):
            raise ValueError(f'Catalog entry "{cid}" must have a string "toast_label".')
        if stype in ("gif", "portrait", "brawl"):
            if not isinstance(meta.get("source"), str) or not meta["source"].strip():
                raise ValueError(f'Media catalog entry "{cid}" must specify a "source" path.')
        else:
            if not isinstance(meta.get("module"), str) or not meta["module"].strip():
                raise ValueError(f'Visualizer catalog entry "{cid}" must specify a "module" name.')

    seen: set[str] = set()
    for sid in active_cycle:
        if not isinstance(sid, str):
            raise ValueError(f"Non-string entry in active_cycle: {sid!r}")
        if sid not in catalog:
            raise ValueError(f'Screen ID "{sid}" in active_cycle is missing from catalog.')
        if sid in seen:
            raise ValueError(f'Duplicate screen ID "{sid}" in active_cycle.')
        seen.add(sid)

        meta = catalog[sid]
        stype = meta["type"]
        if stype == "text_label" and sid not in LABEL_SPEC_MACROS:
            raise ValueError(f'Unsupported text_label visualizer ID "{sid}".')
        if stype == "text_canvas" and sid not in RING_CANVAS_IDS and sid != "dancing_baby":
            raise ValueError(f'Unsupported text_canvas visualizer ID "{sid}".')
        if stype == "procedural" and sid not in PROCEDURAL_IDS:
            raise ValueError(f'Unsupported procedural display mode ID "{sid}".')
        if stype == "gif":
            src_path = REPO_ROOT / meta["source"]
            if not src_path.is_file():
                raise ValueError(f'GIF source for "{sid}" does not exist: {meta["source"]}')

    return list(active_cycle), catalog


def render_manifest_header(
    active_cycle: list[str], catalog: dict[str, dict[str, Any]]
) -> str:
    """Build the C header text for `screen_manifest_gen.h`."""
    active_types = {catalog[sid]["type"] for sid in active_cycle}
    gif_ids = [sid for sid in active_cycle if catalog[sid]["type"] == "gif"]
    keylog_ids = [
        sid
        for sid in active_cycle
        if catalog[sid]["type"] in ("text_label", "text_canvas", "brawl")
    ]
    has_status = "status" in active_types
    has_gif = bool(gif_ids)
    has_label = "text_label" in active_types
    has_canvas = ("text_canvas" in active_types) or ("brawl" in active_types)
    has_ring_canvas = any(sid in RING_CANVAS_IDS for sid in active_cycle)
    has_keylog = bool(keylog_ids)
    has_portrait = "portrait" in active_types
    has_procedural = "procedural" in active_types
    has_shared_canvas = has_canvas or has_portrait or has_procedural
    has_keylog_widget = has_keylog or has_portrait or has_procedural

    lines: list[str] = [
        "/* Auto-generated by scripts/sync_screens.py from screens.json — do not edit manually. */",
        "#pragma once",
        "",
        "/* Per-screen compile-time enable flags (active_cycle order) */",
    ]
    for sid in active_cycle:
        lines.append(f"#define SCREEN_ENABLE_{macro_name(sid)} 1")

    lines.extend(
        [
            "",
            "/* Derived capability flags */",
            f"#define SCREEN_GIF_COUNT {len(gif_ids)}",
        ]
    )
    if has_status:
        lines.append("#define SCREEN_HAS_STATUS 1")
    if has_gif:
        lines.append("#define SCREEN_HAS_GIF 1")
    if has_label:
        lines.append("#define SCREEN_HAS_KEYLOG_LABEL 1")
    if has_canvas:
        lines.append("#define SCREEN_HAS_KEYLOG_CANVAS 1")
    if has_ring_canvas:
        lines.append("#define SCREEN_HAS_RING_CANVAS 1")
    if has_keylog:
        lines.append("#define SCREEN_HAS_KEYLOG 1")
    if has_portrait:
        lines.append("#define SCREEN_HAS_PORTRAIT 1")
        portrait_id = next(sid for sid in active_cycle if catalog[sid]["type"] == "portrait")
        lines.append(
            f'#define SCREEN_TOAST_PORTRAIT "{c_escape(catalog[portrait_id]["toast_label"])}"'
        )
    if has_procedural:
        lines.append("#define SCREEN_HAS_PROCEDURAL 1")
    if has_shared_canvas:
        lines.append("#define SCREEN_HAS_SHARED_CANVAS 1")
    if has_keylog_widget:
        lines.append("#define SCREEN_HAS_KEYLOG_WIDGET 1")

    # Keylog style enum items and spec table macro
    if has_keylog:
        lines.extend(["", "/* Ordered keylog/canvas style IDs (used in widgets/keylog.h) */"])
        lines.append("#define SCREEN_KEYLOG_STYLE_ENUM_ITEMS \\")
        for idx, sid in enumerate(keylog_ids):
            suffix = " = 0," if idx == 0 else ","
            end = " \\" if idx + 1 < len(keylog_ids) else ""
            lines.append(f"    KEYLOG_STYLE_{macro_name(sid)}{suffix}{end}")

        lines.extend(["", "/* Ordered keylog/canvas style specs (used in widgets/keylog.c) */"])
        lines.append("#define SCREEN_KEYLOG_STYLE_SPECS_TABLE \\")
        for idx, sid in enumerate(keylog_ids):
            meta = catalog[sid]
            toast = c_escape(meta["toast_label"])
            upper = macro_name(sid)
            if meta["type"] == "text_label":
                spec_macro = LABEL_SPEC_MACROS[sid]
                entry = f'    [KEYLOG_STYLE_{upper}] = {spec_macro}("{toast}"),'
            else:
                entry = f'    [KEYLOG_STYLE_{upper}] = KEYLOG_CANVAS_SPEC("{toast}"),'
            end = " \\" if idx + 1 < len(keylog_ids) else ""
            lines.append(f"{entry}{end}")

    # Screen profile enum items and table macro matching exact active_cycle order
    lines.extend(["", "/* Ordered screen profile IDs matching screens.json active_cycle */"])
    lines.append("#define SCREEN_PROFILE_ENUM_ITEMS \\")
    for idx, sid in enumerate(active_cycle):
        suffix = " = 0," if idx == 0 else ","
        end = " \\" if idx + 1 < len(active_cycle) else ""
        lines.append(f"    SCREEN_PROFILE_{macro_name(sid)}{suffix}{end}")

    lines.extend(["", "/* Ordered screen_profiles[] initializer matching screens.json active_cycle */"])
    lines.append("#define SCREEN_PROFILES_TABLE \\")
    gif_idx = 0
    for idx, sid in enumerate(active_cycle):
        meta = catalog[sid]
        stype = meta["type"]
        upper = macro_name(sid)
        esc_id = c_escape(sid)
        if stype == "status":
            entry = f'    [SCREEN_PROFILE_{upper}] = STATUS_PROFILE_ENTRY("{esc_id}"),'
        elif stype == "gif":
            entry = f'    [SCREEN_PROFILE_{upper}] = GIF_PROFILE_ENTRY("{esc_id}", {gif_idx}U),'
            gif_idx += 1
        elif stype == "portrait":
            entry = f'    [SCREEN_PROFILE_{upper}] = PORTRAIT_PROFILE_ENTRY("{esc_id}"),'
        elif stype == "procedural":
            toast = c_escape(meta["toast_label"])
            entry = (
                f'    [SCREEN_PROFILE_{upper}] = PROCEDURAL_PROFILE_ENTRY("{esc_id}", '
                f'PROC_MODE_{upper}, "{toast}"),'
            )
        else:
            entry = (
                f'    [SCREEN_PROFILE_{upper}] = KEYLOG_PROFILE_ENTRY("{esc_id}", '
                f"KEYLOG_STYLE_{upper}),"
            )
        end = " \\" if idx + 1 < len(active_cycle) else ""
        lines.append(f"{entry}{end}")

    lines.append("")
    return "\n".join(lines)


def sync_media_assets(
    active_cycle: list[str], catalog: dict[str, dict[str, Any]], rebuild: bool
) -> None:
    """Regenerate bitmap C arrays ONLY for media screens active in `active_cycle`."""
    # 1. Always regenerate custom_animations.{h,c} for exact enabled GIF list/order.
    sys.path.insert(0, str(REPO_ROOT / "scripts"))
    import build_animations

    gif_paths = [
        REPO_ROOT / catalog[sid]["source"]
        for sid in active_cycle
        if catalog[sid]["type"] == "gif"
    ]
    rc = build_animations.build_selected_animations(gif_paths)
    if rc != 0:
        raise RuntimeError(f"build_animations failed with exit code {rc}.")

    # 2. Standalone generated assets (portrait, brawl, dancing_baby).
    active_set = set(active_cycle)
    for sid, (script_path, outputs) in MEDIA_BUILDERS.items():
        if sid not in active_set:
            print(f"[skip] {sid}: disabled in active_cycle (excluded from build, 0 B Flash)")
            continue
        missing = [p for p in outputs if not p.is_file()]
        if not rebuild and not missing:
            print(f"[ok]   {sid}: generated asset already present ({outputs[1].relative_to(REPO_ROOT)})")
            continue
        if sid == "dancing_baby":
            src = REPO_ROOT / catalog[sid]["source"]
            if not src.is_file():
                raise RuntimeError(
                    f"Missing source video for dancing_baby: {src.relative_to(REPO_ROOT)}"
                )
        print(f"[gen]  {sid}: running {script_path.relative_to(REPO_ROOT)}")
        subprocess.run([sys.executable, str(script_path)], check=True, cwd=str(REPO_ROOT))


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Sync Toucan 2 screens from screens.json into generated C headers & assets."
    )
    parser.add_argument(
        "--config",
        type=Path,
        default=DEFAULT_CONFIG_PATH,
        help="Path to screens.json (default: repo root screens.json).",
    )
    parser.add_argument(
        "--rebuild",
        action="store_true",
        help="Force regeneration of active portrait/brawl/dancing_baby assets.",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Validate screens.json and confirm screen_manifest_gen.h is up to date without writing.",
    )
    args = parser.parse_args()

    try:
        active_cycle, catalog = load_and_validate(args.config)
        manifest_text = render_manifest_header(active_cycle, catalog)

        if args.check:
            if not MANIFEST_OUT.is_file():
                print(f"Error: {MANIFEST_OUT.relative_to(REPO_ROOT)} is missing.", file=sys.stderr)
                return 1
            existing = MANIFEST_OUT.read_text(encoding="utf-8")
            if existing != manifest_text:
                print(
                    f"Error: {MANIFEST_OUT.relative_to(REPO_ROOT)} is out of sync with "
                    f"{args.config.name}. Run: python3 scripts/sync_screens.py",
                    file=sys.stderr,
                )
                return 1
            print(f"OK: {len(active_cycle)} active screens validated and manifest is in sync.")
            return 0

        sync_media_assets(active_cycle, catalog, rebuild=args.rebuild)
        MANIFEST_OUT.parent.mkdir(parents=True, exist_ok=True)
        MANIFEST_OUT.write_text(manifest_text, encoding="utf-8", newline="\n")
        print(
            f"Generated {MANIFEST_OUT.relative_to(REPO_ROOT)} "
            f"({len(active_cycle)} active screen(s): {', '.join(active_cycle)})."
        )
        return 0
    except (ValueError, RuntimeError, subprocess.CalledProcessError, json.JSONDecodeError) as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
