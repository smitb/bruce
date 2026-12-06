#!/usr/bin/env python3
"""Make a .clip (one scene for the ornament) from a video file, or from an
existing .mjpeg + .wav pair.

    tools/encode_clip.py movie.mkv -s 01:02:03.5 -t 6 -o clips/yippee.clip
    tools/encode_clip.py --mjpeg bruce.mjpeg --wav bruce.wav --fps 12 -o clips/bruce.clip

Video: 172x320 (rotated 90 degrees for the panel), MJPEG at --fps and
--quality (2 = best/largest ... 31 = worst/smallest). Audio: 16-bit mono WAV
at --rate. LED colour track ("ambilight"): the average colour of each frame,
with the saturation raised by --color-boost, so the ornament's LED follows the
video (--no-color leaves it out; the LED then cycles colours as before).
Needs ffmpeg on the PATH unless --mjpeg, --wav and --no-color are all given.
"""
import argparse
import colorsys
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import clipfmt  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("input", nargs="?", help="source video (anything ffmpeg reads)")
ap.add_argument("-o", "--output", required=True, help="output .clip file")
ap.add_argument("-s", "--start", help="start time, e.g. 75 or 01:15.5")
ap.add_argument("-t", "--duration", help="duration in seconds")
ap.add_argument("--fps", type=int, default=15, help="frame rate (default 15)")
ap.add_argument("-q", "--quality", type=int, default=12,
                help="MJPEG quality, 2 (best) .. 31 (smallest); default 12")
ap.add_argument("--rate", type=int, default=16000, help="audio sample rate (default 16000)")
ap.add_argument("--no-rotate", action="store_true", help="source is already portrait (no 90 degree rotation)")
ap.add_argument("--mjpeg", help="use this ready-made .mjpeg instead of encoding")
ap.add_argument("--wav", help="use this ready-made .wav instead of encoding")
ap.add_argument("--no-color", action="store_true", help="no LED colour track")
ap.add_argument("--color-boost", type=float, default=1.6,
                help="saturation multiplier for the LED colours (default 1.6)")
args = ap.parse_args()

if not args.input and not (args.mjpeg and args.wav):
    ap.error("give a source video, or --mjpeg and --wav")


def led_colors(mjpeg_path: str, frames: int) -> bytes:
    """Average colour of each frame of the MJPEG, saturation boosted, 3 bytes per frame."""
    raw = subprocess.run(
        ["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "mjpeg", "-i", mjpeg_path,
         "-vf", "scale=1:1:flags=area", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
        check=True, capture_output=True).stdout
    out = bytearray()
    for i in range(0, len(raw) - 2, 3):
        h, s, v = colorsys.rgb_to_hsv(*(c / 255 for c in raw[i:i + 3]))
        r, g, b = colorsys.hsv_to_rgb(h, min(1.0, s * args.color_boost), v)
        out += bytes(round(c * 255) for c in (r, g, b))
    # One entry per frame, whatever ffmpeg made of the stream
    out = out[:frames * 3]
    return bytes(out) + (out[-3:] if out else bytes(3)) * (frames - len(out) // 3)


def ffmpeg(*a):
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y"]
    if args.start:
        cmd += ["-ss", args.start]
    if args.duration:
        cmd += ["-t", args.duration]
    subprocess.run(cmd + ["-i", args.input, *a], check=True)


with tempfile.TemporaryDirectory() as tmp:
    mjpeg_path, wav_path = args.mjpeg, args.wav
    if not mjpeg_path:
        mjpeg_path = os.path.join(tmp, "v.mjpeg")
        rotate = "" if args.no_rotate else "transpose=1,"
        ffmpeg("-an", "-vf",
               f"{rotate}scale=172:320:force_original_aspect_ratio=increase,crop=172:320,fps={args.fps}",
               "-pix_fmt", "yuvj420p", "-c:v", "mjpeg", "-q:v", str(args.quality),
               "-f", "mjpeg", mjpeg_path)
    if not wav_path:
        wav_path = os.path.join(tmp, "a.wav")
        ffmpeg("-vn", "-ac", "1", "-ar", str(args.rate), "-c:a", "pcm_s16le",
               "-map_metadata", "-1", "-fflags", "+bitexact", wav_path)
    mjpeg = open(mjpeg_path, "rb").read()
    wav = open(wav_path, "rb").read()
    colors = b"" if args.no_color else led_colors(mjpeg_path, clipfmt.count_jpeg_frames(mjpeg))

clip = clipfmt.build_clip(mjpeg, wav, args.fps, colors)
h = clipfmt.parse_clip(clip)
os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
with open(args.output, "wb") as f:
    f.write(clip)

budget = clipfmt.media_partition_size(os.path.join(ROOT, "partitions.csv")) - clipfmt.SECTOR
size = clipfmt.align(len(clip), clipfmt.SECTOR)
print(f"{args.output}: {h['frames']} frames @ {h['fps']} fps, {h['duration']:.2f} s, "
      f"{len(clip) / 1024:.0f} KB ({h['video_len'] / max(h['frames'], 1) / 1024:.1f} KB/frame, "
      f"audio {h['audio_rate']} Hz{', LED colour track' if colors else ''}) "
      f"= {100 * size / budget:.1f} % of the flash budget")
