#!/usr/bin/env python3
"""Build the media partition image from .clip files (USB fallback for the
web upload): the same index and clip layout the firmware writes when a set
is activated.

    tools/pack_media.py clips/*.clip -o build/media.bin
    tools/upload_media --usb build/media.bin
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import clipfmt  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("clips", nargs="+", help=".clip files, in play order")
ap.add_argument("-o", "--output", default=os.path.join(ROOT, "build", "media.bin"))
ap.add_argument("--partitions", default=os.path.join(ROOT, "partitions.csv"))
args = ap.parse_args()

part_size = clipfmt.media_partition_size(args.partitions)
clips, used = [], clipfmt.SECTOR
for path in args.clips:
    data = open(path, "rb").read()
    try:
        h = clipfmt.parse_clip(data)
    except ValueError as e:
        sys.exit(f"{path}: {e}")
    name = os.path.splitext(os.path.basename(path))[0]
    clips.append((name, data))
    used += clipfmt.align(len(data), clipfmt.SECTOR)
    print(f"  {name:30s} {h['duration']:6.2f} s  {len(data) / 1024:7.0f} KB")

print(f"  {'total':30s} {sum(clipfmt.parse_clip(d)['duration'] for _, d in clips):6.2f} s  "
      f"{used / 1024:7.0f} KB of {part_size / 1024:.0f} KB ({100 * used / part_size:.1f} %)")
try:
    image = clipfmt.build_store(clips, part_size)
except ValueError as e:
    sys.exit(f"error: {e}")
os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
with open(args.output, "wb") as f:
    f.write(image)
print(f"wrote {args.output} ({len(image)} bytes)")
