#!/usr/bin/env python3
"""Convert an MP4 video into a continuous RGB565 C stream for Magnolia ESP32."""

import argparse
import json
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path
from typing import List, Optional, Sequence, Tuple


def sanitize_symbol_name(raw_name: str) -> str:
    sanitized = re.sub(r"[^0-9A-Za-z_]", "_", raw_name)
    if not sanitized or sanitized[0].isdigit():
        sanitized = "stream_" + sanitized
    return sanitized


def resolve_tool(name_or_path: str) -> str:
    resolved = shutil.which(name_or_path)
    if resolved:
        return resolved
    candidate = Path(name_or_path)
    if candidate.is_file():
        return str(candidate)
    raise FileNotFoundError(f"Required tool not found: {name_or_path}")


def parse_rate(rate_str: str) -> float:
    if not rate_str or rate_str == "0/0":
        return 0.0
    if "/" in rate_str:
        num_s, den_s = rate_str.split("/", 1)
        den = float(den_s)
        return float(num_s) / den if den != 0.0 else 0.0
    return float(rate_str)


def probe_video(ffprobe_bin: str, input_path: Path) -> Tuple[int, int, float]:
    cmd = [
        ffprobe_bin,
        "-v",
        "error",
        "-select_streams",
        "v:0",
        "-show_entries",
        "stream=width,height,r_frame_rate,avg_frame_rate",
        "-of",
        "json",
        str(input_path),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if res.returncode != 0:
        raise RuntimeError(f"ffprobe failed: {res.stderr.strip()}")

    data = json.loads(res.stdout)
    streams = data.get("streams") or []
    if not streams:
        raise ValueError(f"No video stream found in: {input_path}")

    s = streams[0]
    width = int(s["width"])
    height = int(s["height"])
    fps = parse_rate(s.get("avg_frame_rate", "")) or parse_rate(s.get("r_frame_rate", ""))
    return width, height, fps


def resolve_dimensions(
    src_w: int,
    src_h: int,
    req_w: Optional[int],
    req_h: Optional[int],
) -> Tuple[int, int]:
    if req_w is not None and req_w <= 0:
        raise ValueError("--width must be positive")
    if req_h is not None and req_h <= 0:
        raise ValueError("--height must be positive")

    if req_w is None and req_h is None:
        return src_w, src_h
    if req_w is not None and req_h is not None:
        return req_w, req_h
    if req_w is not None:
        scaled_h = max(2, int(round(src_h * req_w / src_w / 2.0)) * 2)
        return req_w, scaled_h
    scaled_w = max(2, int(round(src_w * req_h / src_h / 2.0)) * 2)  # type: ignore[operator]
    return scaled_w, req_h  # type: ignore[return-value]


def decode_rgb565_frames(
    ffmpeg_bin: str,
    input_path: Path,
    width: int,
    height: int,
    src_w: int,
    src_h: int,
    fps: Optional[float],
    max_frames: Optional[int],
    start: Optional[float],
    duration: Optional[float],
    little_endian: bool,
) -> Tuple[List[int], int]:
    cmd: List[str] = [ffmpeg_bin, "-v", "error"]
    if start is not None:
        cmd.extend(["-ss", str(start)])
    cmd.extend(["-i", str(input_path)])
    if duration is not None:
        cmd.extend(["-t", str(duration)])

    filters: List[str] = []
    if fps is not None:
        filters.append(f"fps={fps}")
    if width != src_w or height != src_h:
        filters.append(f"scale={width}:{height}:flags=lanczos")
    if filters:
        cmd.extend(["-vf", ",".join(filters)])

    if max_frames is not None:
        cmd.extend(["-frames:v", str(max_frames)])

    pix_fmt = "rgb565le" if little_endian else "rgb565be"
    cmd.extend(["-f", "rawvideo", "-pix_fmt", pix_fmt, "pipe:1"])

    res = subprocess.run(cmd, capture_output=True, check=False)
    if res.returncode != 0:
        err = res.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"ffmpeg failed: {err}")

    raw = res.stdout
    frame_bytes = width * height * 2
    if frame_bytes <= 0 or len(raw) == 0:
        raise ValueError("Decoded 0 bytes from video")
    if len(raw) % frame_bytes != 0:
        raise ValueError(
            f"Decoded byte count ({len(raw)}) is not a multiple of frame size ({frame_bytes})"
        )

    frame_count = len(raw) // frame_bytes
    words = [w for (w,) in struct.iter_unpack("<H", raw)]
    return words, frame_count


def generate_stream_files(
    input_path: Path,
    symbol_name: str,
    output_dir: Path,
    width: int,
    height: int,
    frame_count: int,
    fps_int: int,
    little_endian: bool,
    base_header: str,
    words: Sequence[int],
) -> Tuple[Path, Path]:
    output_dir.mkdir(parents=True, exist_ok=True)
    header_path = output_dir / f"{symbol_name}.h"
    source_path = output_dir / f"{symbol_name}.c"

    guard = f"{symbol_name.upper()}_H"
    header_lines = [
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        "#include <stdint.h>",
        f'#include "{base_header}"',
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        "#ifndef ROSE_RGB565_STREAM_T_DEFINED",
        "#define ROSE_RGB565_STREAM_T_DEFINED",
        "typedef struct {",
        "    const rose_vec2i_t size;",
        "    const uint16_t frame_count;",
        "    const uint16_t fps;",
        "    const uint16_t *frames; /* Continuous RGB565 stream: frame_count * size.x * size.y */",
        "} rose_rgb565_stream_t;",
        "#endif",
        "",
        f"extern const rose_rgb565_stream_t {symbol_name};",
        "",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "",
        f"#endif /* {guard} */",
        "",
    ]
    header_path.write_text("\n".join(header_lines), encoding="utf-8")

    endian_desc = "Little-Endian RGB565" if little_endian else "Big-Endian RGB565"
    total_pixels = len(words)
    total_bytes = total_pixels * 2

    c_lines: List[str] = [
        "/*",
        " * Generated by tools/test/mp4_to_rgb565.py",
        f" * Source video : {input_path.name}",
        f" * Dimensions   : {width}x{height}",
        f" * Frames       : {frame_count}",
        f" * FPS          : {fps_int}",
        f" * Format       : {endian_desc} ({total_bytes} bytes)",
        " */",
        "",
        f'#include "{symbol_name}.h"',
        "",
    ]

    frames_sym = f"{symbol_name}_frames"
    pixels_per_frame = width * height
    c_lines.append(f"static const uint16_t {frames_sym}[{total_pixels}] = {{")

    for frame_idx in range(frame_count):
        start_idx = frame_idx * pixels_per_frame
        end_idx = start_idx + pixels_per_frame
        c_lines.append(f"    /* frame {frame_idx} */")
        for i in range(start_idx, end_idx, 12):
            chunk_end = min(i + 12, end_idx)
            chunk = words[i:chunk_end]
            hex_words = ", ".join(f"0x{w:04X}" for w in chunk)
            comma = "," if chunk_end < total_pixels else ""
            c_lines.append(f"    {hex_words}{comma}")

    c_lines.extend([
        "};",
        "",
        f"const rose_rgb565_stream_t {symbol_name} = {{",
        f"    .size = {{ {width}, {height} }},",
        f"    .frame_count = {frame_count},",
        f"    .fps = {fps_int},",
        f"    .frames = {frames_sym}",
        "};",
        "",
    ])

    source_path.write_text("\n".join(c_lines), encoding="utf-8")
    return header_path, source_path


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Convert an MP4 video to a continuous RGB565 C stream"
    )
    parser.add_argument("-i", "--input", required=True, help="Input MP4 video path")
    parser.add_argument("-o", "--output", default=".", help="Output directory (default: .)")
    parser.add_argument("-n", "--name", default=None, help="Output C symbol/file name")
    parser.add_argument("-W", "--width", type=int, default=None, help="Target frame width")
    parser.add_argument("-H", "--height", type=int, default=None, help="Target frame height")
    parser.add_argument("--fps", type=float, default=None, help="Target frame rate")
    parser.add_argument("--max-frames", type=int, default=None, help="Max frames to export")
    parser.add_argument("--start", type=float, default=None, help="Start time in seconds")
    parser.add_argument("--duration", type=float, default=None, help="Duration in seconds")
    parser.add_argument(
        "--le",
        action="store_true",
        help="Emit Little-Endian RGB565 (default: Big-Endian RGB565 for display.h)",
    )
    parser.add_argument(
        "--base-header",
        default="base.h",
        help='Include path for base.h in generated header (default: "base.h")',
    )
    parser.add_argument("--ffmpeg", default="ffmpeg", help="Path to ffmpeg binary")
    parser.add_argument("--ffprobe", default="ffprobe", help="Path to ffprobe binary")
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    input_path = Path(args.input)
    if not input_path.is_file():
        parser.error(f"Input video not found: {input_path}")
    if args.fps is not None and args.fps <= 0:
        parser.error("--fps must be positive")
    if args.max_frames is not None and args.max_frames <= 0:
        parser.error("--max-frames must be positive")

    try:
        ffmpeg_bin = resolve_tool(args.ffmpeg)
        ffprobe_bin = resolve_tool(args.ffprobe)
        src_w, src_h, src_fps = probe_video(ffprobe_bin, input_path)
        width, height = resolve_dimensions(src_w, src_h, args.width, args.height)
        words, frame_count = decode_rgb565_frames(
            ffmpeg_bin=ffmpeg_bin,
            input_path=input_path,
            width=width,
            height=height,
            src_w=src_w,
            src_h=src_h,
            fps=args.fps,
            max_frames=args.max_frames,
            start=args.start,
            duration=args.duration,
            little_endian=args.le,
        )
    except (FileNotFoundError, ValueError, RuntimeError) as exc:
        parser.error(str(exc))

    if frame_count > 65535:
        parser.error(f"Frame count {frame_count} exceeds uint16_t range (use --max-frames)")

    effective_fps = args.fps if args.fps is not None else src_fps
    fps_int = max(1, min(65535, int(round(effective_fps)))) if effective_fps > 0 else 0
    symbol_name = sanitize_symbol_name(args.name if args.name else input_path.stem.lower())
    output_dir = Path(args.output)

    header_path, source_path = generate_stream_files(
        input_path=input_path,
        symbol_name=symbol_name,
        output_dir=output_dir,
        width=width,
        height=height,
        frame_count=frame_count,
        fps_int=fps_int,
        little_endian=args.le,
        base_header=args.base_header,
        words=words,
    )

    endian = "RGB565-LE" if args.le else "RGB565-BE"
    print(
        f"Generated {header_path} and {source_path} "
        f"({width}x{height}, {frame_count} frames @ {fps_int} fps, {endian}, {len(words) * 2} bytes)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
