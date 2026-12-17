#!/usr/bin/env python3
"""Font generator for Magnolia ESP32 ST7789 text renderer (text.h / text.c)."""

import argparse
import os
import re
import sys
from pathlib import Path
from typing import Iterable, List, Optional, Sequence, Tuple

try:
    from PIL import ImageFont
except ImportError as exc:
    sys.stderr.write(
        "Error: Pillow is required. Install it with: pip install -r requirements.txt\n"
    )
    raise SystemExit(1) from exc


def parse_codepoint_token(token: str) -> int:
    token = token.strip()
    if not token:
        raise ValueError("Empty codepoint token")
    if token.lower().startswith("u+"):
        val = int(token[2:], 16)
    else:
        val = int(token, 0)
    if not (0 <= val <= 0xFFFF):
        raise ValueError(
            f"Codepoint 0x{val:X} out of uint16_t BMP range (0x0000-0xFFFF)"
        )
    return val


def parse_ranges(ranges_str: Optional[str]) -> List[int]:
    if not ranges_str:
        return []
    codepoints: List[int] = []
    for part in ranges_str.split(","):
        item = part.strip()
        if not item:
            continue
        if "-" in item:
            bounds = item.split("-", 1)
            start = parse_codepoint_token(bounds[0])
            end = parse_codepoint_token(bounds[1])
            if start > end:
                raise ValueError(f"Invalid range '{item}': start > end")
            codepoints.extend(range(start, end + 1))
        else:
            codepoints.append(parse_codepoint_token(item))
    return codepoints


def collect_codepoints(
    ranges_str: Optional[str],
    chars: Optional[str],
    chars_file: Optional[str],
) -> List[int]:
    cp_set = set(parse_ranges(ranges_str))
    for source_chars in (
        chars or "",
        Path(chars_file).read_text(encoding="utf-8") if chars_file else "",
    ):
        for ch in source_chars:
            cp = ord(ch)
            if cp > 0xFFFF:
                raise ValueError(
                    f"Character '{ch}' (U+{cp:04X}) is outside BMP (0x0000-0xFFFF)"
                )
            cp_set.add(cp)
    if not cp_set:
        raise ValueError("No codepoints selected for font generation")
    return sorted(cp_set)


def sanitize_symbol_name(raw_name: str) -> str:
    sanitized = re.sub(r"[^0-9A-Za-z_]", "_", raw_name)
    if not sanitized or sanitized[0].isdigit():
        sanitized = "font_" + sanitized
    return sanitized


def default_symbol_name(font_path: Path, size: int, bold: bool, depth: int) -> str:
    parts = [font_path.stem.lower(), str(size)]
    if bold:
        parts.append("bold")
    parts.append(f"{depth}b")
    return sanitize_symbol_name("_".join(parts))


def try_apply_variable_bold(font: ImageFont.FreeTypeFont) -> bool:
    """Attempt to set variable font Weight axis to bold (700). Returns True if applied."""
    try:
        axes = font.get_variation_axes()
    except (OSError, AttributeError, NotImplementedError):
        return False

    if not axes:
        return False

    target_values: List[float] = []
    found_weight = False
    for axis in axes:
        raw_name = axis.get("name", b"")
        name = raw_name.decode("utf-8", errors="ignore") if isinstance(raw_name, bytes) else str(raw_name)
        if name.lower() in ("weight", "wght"):
            axis_min = axis.get("minimum", 400)
            axis_max = axis.get("maximum", 700)
            target_values.append(max(axis_min, min(700, axis_max)))
            found_weight = True
        else:
            target_values.append(axis.get("default", axis.get("minimum", 0)))

    if not found_weight:
        return False

    try:
        font.set_variation_by_axes(target_values)
        return True
    except (OSError, AttributeError, ValueError):
        return False


def pack_bitmap_1b(pixels: bytes, width: int, height: int) -> bytes:
    """Pack 1 byte/px mask into 1-bit MSB-first rows matching draw_1b() in text.c."""
    stride = (width + 7) >> 3
    out = bytearray(stride * height)
    for y in range(height):
        row_src = y * width
        row_dst = y * stride
        for x in range(width):
            if pixels[row_src + x] >= 128:
                out[row_dst + (x >> 3)] |= 0x80 >> (x & 7)
    return bytes(out)


def pack_bitmap_4b(pixels: bytes, width: int, height: int) -> bytes:
    """Pack 8-bit alpha mask into 4-bit nibble pairs matching draw_4b() in text.c."""
    stride = (width + 1) >> 1
    out = bytearray(stride * height)
    for y in range(height):
        row_src = y * width
        row_dst = y * stride
        for x in range(0, width, 2):
            a0 = (pixels[row_src + x] * 15 + 127) // 255
            if x + 1 < width:
                a1 = (pixels[row_src + x + 1] * 15 + 127) // 255
            else:
                a1 = 0
            out[row_dst + (x >> 1)] = ((a0 & 0x0F) << 4) | (a1 & 0x0F)
    return bytes(out)


def format_c_comment_char(cp: int) -> str:
    if cp == 0x5C:
        return "'\\\\'"
    if cp == 0x27:
        return "'\\''"
    if 0x20 <= cp <= 0x7E:
        return f"'{chr(cp)}'"
    return f"U+{cp:04X}"


def generate_font_files(
    font_path: Path,
    size: int,
    bold: bool,
    bold_strength: int,
    depth: int,
    symbol_name: str,
    output_dir: Path,
    codepoints: Sequence[int],
    font_index: int,
    text_header: str,
) -> Tuple[Path, Path]:
    font = ImageFont.truetype(str(font_path), size=size, index=font_index)

    stroke_width = 0
    bold_mode = "none"
    if bold:
        if try_apply_variable_bold(font):
            bold_mode = "variable-weight"
        else:
            stroke_width = bold_strength if bold_strength > 0 else max(1, round(size / 24))
            bold_mode = f"synthetic(stroke_width={stroke_width})"

    ascent, descent = font.getmetrics()
    depth_enum = "ROSE_GLY_BIT_1" if depth == 1 else "ROSE_GLY_BIT_4"
    pil_mode = "1" if depth == 1 else "L"

    bitmap_pool = bytearray()
    glyph_entries: List[dict] = []

    for cp in codepoints:
        ch = chr(cp)
        mask, (off_x, off_y) = font.getmask2(ch, mode=pil_mode, stroke_width=stroke_width)
        w, h = mask.size
        adv_x = max(0, int(round(font.getlength(ch))) + 2 * stroke_width)

        if w <= 0 or h <= 0:
            glyph_entries.append(
                {
                    "cp": cp,
                    "w": 0,
                    "h": 0,
                    "adv_x": adv_x,
                    "adv_y": 0,
                    "margin_x": 0,
                    "margin_y": 0,
                    "data_len": 0,
                    "offset": -1,
                }
            )
            continue

        raw = bytes(mask)
        packed = pack_bitmap_1b(raw, w, h) if depth == 1 else pack_bitmap_4b(raw, w, h)
        if len(packed) > 32767:
            raise ValueError(
                f"Glyph U+{cp:04X} packed size ({len(packed)} bytes) exceeds int16_t data_len limit"
            )

        offset = len(bitmap_pool)
        bitmap_pool.extend(packed)
        glyph_entries.append(
            {
                "cp": cp,
                "w": w,
                "h": h,
                "adv_x": adv_x,
                "adv_y": 0,
                "margin_x": off_x + stroke_width,
                "margin_y": off_y,
                "data_len": len(packed),
                "offset": offset,
            }
        )

    non_empty = [g for g in glyph_entries if g["data_len"] > 0]
    if non_empty:
        min_margin_y = min(g["margin_y"] for g in non_empty)
        if min_margin_y < 0:
            for g in non_empty:
                g["margin_y"] -= min_margin_y
        max_bottom = max(g["margin_y"] + g["h"] for g in non_empty)
    else:
        max_bottom = 0
    line_height = max(1, min(127, max(ascent + descent + 2 * stroke_width, max_bottom)))

    output_dir.mkdir(parents=True, exist_ok=True)
    header_path = output_dir / f"{symbol_name}.h"
    source_path = output_dir / f"{symbol_name}.c"

    guard = f"{symbol_name.upper()}_H"
    header_lines = [
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        "#include <stdint.h>",
        f'#include "{text_header}"',
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        f"extern const rose_font_t {symbol_name};",
        "",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "",
        f"#endif /* {guard} */",
        "",
    ]
    header_path.write_text("\n".join(header_lines), encoding="utf-8")

    c_lines: List[str] = [
        "/*",
        f" * Generated by tools/font/gen_font.py",
        f" * Source font : {font_path.name}",
        f" * Size        : {size}px",
        f" * Bold        : {bold} ({bold_mode})",
        f" * Depth       : {depth}-bit ({depth_enum})",
        f" * Glyphs      : {len(glyph_entries)}",
        " */",
        "",
        f'#include "{symbol_name}.h"',
        "#include <stddef.h>",
        "",
    ]

    bitmap_sym = f"{symbol_name}_bitmap"
    if bitmap_pool:
        c_lines.append(f"static const uint8_t {bitmap_sym}[{len(bitmap_pool)}] = {{")
        for i in range(0, len(bitmap_pool), 16):
            chunk = bitmap_pool[i : i + 16]
            hex_bytes = ", ".join(f"0x{b:02X}" for b in chunk)
            comma = "," if (i + 16) < len(bitmap_pool) else ""
            c_lines.append(f"    {hex_bytes}{comma}")
        c_lines.append("};")
        c_lines.append("")

    c_lines.append(f"const rose_font_t {symbol_name} = {{")
    c_lines.append(f"    .glyph_count = {len(glyph_entries)},")
    c_lines.append(f"    .line_height = {line_height},")
    c_lines.append("    .glyphs = {")

    for idx, g in enumerate(glyph_entries):
        data_ptr = f"&{bitmap_sym}[{g['offset']}]" if g["data_len"] > 0 else "NULL"
        comma = "," if idx + 1 < len(glyph_entries) else ""
        comment = format_c_comment_char(g["cp"])
        c_lines.append(
            "        { "
            f".codepoint = 0x{g['cp']:04X}, "
            f".depth = {depth_enum}, "
            f".size = {{ {g['w']}, {g['h']} }}, "
            f".advance = {{ {g['adv_x']}, {g['adv_y']} }}, "
            f".margin = {{ {g['margin_x']}, {g['margin_y']} }}, "
            f".data_len = {g['data_len']}, "
            f".data = {data_ptr} "
            f"}}{comma} /* {comment} */"
        )

    c_lines.append("    }")
    c_lines.append("};")
    c_lines.append("")

    source_path.write_text("\n".join(c_lines), encoding="utf-8")
    return header_path, source_path


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Generate C font_t source/header files compatible with text.h / text.c"
    )
    parser.add_argument(
        "-f", "--font", required=True, help="Path to TTF/OTF/TTC font file"
    )
    parser.add_argument(
        "-s", "--size", required=True, type=int, help="Font pixel size"
    )
    parser.add_argument(
        "-b",
        "--bold",
        action="store_true",
        help="Render bold glyphs (baked into glyph bitmaps/metrics; no bold field in font_t)",
    )
    parser.add_argument(
        "--bold-strength",
        type=int,
        default=0,
        help="Synthetic bold stroke width in pixels when --bold is used (default: auto)",
    )
    parser.add_argument(
        "-d",
        "--depth",
        required=True,
        type=int,
        choices=[1, 4],
        help="Glyph bit depth: 1 (GLY_BIT_1) or 4 (GLY_BIT_4)",
    )
    parser.add_argument(
        "-n", "--name", default=None, help="Output C symbol/file name (default: auto)"
    )
    parser.add_argument(
        "-o", "--output", default=".", help="Output directory (default: current dir)"
    )
    parser.add_argument(
        "-r",
        "--ranges",
        default="0x20-0x7E",
        help="Comma-separated codepoint ranges/values (default: 0x20-0x7E)",
    )
    parser.add_argument(
        "-c", "--chars", default=None, help="Extra explicit characters to include"
    )
    parser.add_argument(
        "--chars-file",
        default=None,
        help="Path to UTF-8 text file containing characters to include",
    )
    parser.add_argument(
        "--font-index",
        type=int,
        default=0,
        help="Font face index inside TTC font collections (default: 0)",
    )
    parser.add_argument(
        "--text-header",
        default="text.h",
        help='Include path for text.h in generated header (default: "text.h")',
    )
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    font_path = Path(args.font)
    if not font_path.is_file():
        parser.error(f"Font file not found: {font_path}")
    if args.size <= 0:
        parser.error("--size must be a positive integer")
    if args.bold_strength < 0:
        parser.error("--bold-strength must be >= 0")

    try:
        codepoints = collect_codepoints(args.ranges, args.chars, args.chars_file)
    except (ValueError, OSError) as exc:
        parser.error(str(exc))

    symbol_name = (
        sanitize_symbol_name(args.name)
        if args.name
        else default_symbol_name(font_path, args.size, args.bold, args.depth)
    )
    output_dir = Path(args.output)

    header_path, source_path = generate_font_files(
        font_path=font_path,
        size=args.size,
        bold=args.bold,
        bold_strength=args.bold_strength,
        depth=args.depth,
        symbol_name=symbol_name,
        output_dir=output_dir,
        codepoints=codepoints,
        font_index=args.font_index,
        text_header=args.text_header,
    )

    print(f"Generated {header_path} and {source_path} ({len(codepoints)} glyphs)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
