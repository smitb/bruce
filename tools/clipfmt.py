"""Binary formats shared by the laptop tools and the firmware.

Keep in sync with main/Media_Store/clip_format.h.

.clip file (one scene), all integers little-endian:
    0   char[4] magic "BRUC"
    4   u16     version (1)
    6   u16     header size (64)
    8   u16     fps
    10  u16     width
    12  u16     height
    14  u16     reserved
    16  u32     frame count
    20  u32     video offset   (64)
    24  u32     video length   (MJPEG: concatenated JPEG frames)
    28  u32     audio offset   (4-byte aligned)
    32  u32     audio length   (complete WAV file, 16-bit mono PCM)
    36  u32     video CRC32
    40  u32     audio CRC32
    44  u32     colour offset  (0 = no colour track; 4-byte aligned, after the audio)
    48  u32     colour length  (3 bytes R,G,B per frame: the LED colour for that frame)
    52  u32     colour CRC32
    56  u8[4]   reserved (0)
    60  u32     header CRC32 (of bytes 0..59)

The colour track (optional, "ambilight") was added without a version bump:
bytes 44..59 used to be zero, so old clips have no track, and older firmware
ignores the track (it only checks the video and audio ranges).

Media partition (the active set in flash):
    sector 0 (4096 bytes): index
        0   char[4] magic "BRST"
        4   u16     version (1)
        6   u16     clip count
        8   u32     CRC32 of the entry table (count * 64 bytes)
        12  u32     reserved
        16  entries, 64 bytes each:
                char[48] name (NUL-terminated)
                u32      offset of the .clip in the partition (4096-aligned)
                u32      size of the .clip
                u8[8]    reserved
    then each .clip file verbatim, 4096-aligned.

CRC32 is the standard IEEE CRC (zlib.crc32 / esp_rom_crc32_le(0, ...)).
"""
import struct
import zlib

CLIP_MAGIC = b"BRUC"
CLIP_VERSION = 1
CLIP_HEADER_SIZE = 64
_CLIP_FMT = "<4sHHHHHHIIIIIIIIII4s"   # bytes 0..59
assert struct.calcsize(_CLIP_FMT) == 60

STORE_MAGIC = b"BRST"
STORE_VERSION = 1
SECTOR = 4096
STORE_ENTRY_SIZE = 64
STORE_NAME_LEN = 48
STORE_MAX_CLIPS = (SECTOR - 16) // STORE_ENTRY_SIZE

LCD_WIDTH, LCD_HEIGHT = 172, 320


def align(n, a):
    return (n + a - 1) // a * a


def count_jpeg_frames(mjpeg: bytes) -> int:
    """Count frames by SOI marker (metadata only; the firmware parses properly)."""
    return mjpeg.count(b"\xff\xd8\xff")


def jpeg_size(mjpeg: bytes):
    """Width and height from the first frame's SOF0/SOF1/SOF2 segment."""
    p = 2
    while p + 9 < len(mjpeg):
        if mjpeg[p] != 0xFF:
            break
        marker = mjpeg[p + 1]
        seg_len = struct.unpack(">H", mjpeg[p + 2:p + 4])[0]
        if marker in (0xC0, 0xC1, 0xC2):
            h, w = struct.unpack(">HH", mjpeg[p + 5:p + 9])
            return w, h
        p += 2 + seg_len
    raise ValueError("no SOF segment in first JPEG frame")


def wav_info(wav: bytes):
    """(sample_rate, channels, bits, data_bytes) of a RIFF/WAVE file."""
    if wav[:4] != b"RIFF" or wav[8:12] != b"WAVE":
        raise ValueError("not a WAV file")
    pos, fmt = 12, None
    while pos + 8 <= len(wav):
        cid, clen = wav[pos:pos + 4], struct.unpack("<I", wav[pos + 4:pos + 8])[0]
        body = wav[pos + 8:pos + 8 + clen]
        if cid == b"fmt ":
            tag, ch, rate = struct.unpack("<HHI", body[:8])
            bits = struct.unpack("<H", body[14:16])[0]
            fmt = (tag, rate, ch, bits)
        elif cid == b"data":
            if fmt is None:
                raise ValueError("WAV data before fmt")
            return fmt[1], fmt[2], fmt[3], len(body)
        pos += 8 + clen + (clen & 1)
    raise ValueError("WAV has no data chunk")


def build_clip(mjpeg: bytes, wav: bytes, fps: int, colors: bytes = b"") -> bytes:
    """colors: optional LED colour track, 3 bytes (R, G, B) per frame."""
    width, height = jpeg_size(mjpeg)
    rate, ch, bits, _ = wav_info(wav)
    if (width, height) != (LCD_WIDTH, LCD_HEIGHT):
        raise ValueError(f"video is {width}x{height}, must be {LCD_WIDTH}x{LCD_HEIGHT}")
    if ch != 1 or bits != 16:
        raise ValueError(f"audio is {ch} ch / {bits} bit, must be mono 16-bit")
    if len(colors) % 3:
        raise ValueError("colour track must be 3 bytes per frame")
    video_off = CLIP_HEADER_SIZE
    audio_off = align(video_off + len(mjpeg), 4)
    color_off = align(audio_off + len(wav), 4) if colors else 0
    head = struct.pack(
        _CLIP_FMT, CLIP_MAGIC, CLIP_VERSION, CLIP_HEADER_SIZE, fps, width, height, 0,
        count_jpeg_frames(mjpeg), video_off, len(mjpeg), audio_off, len(wav),
        zlib.crc32(mjpeg), zlib.crc32(wav), color_off, len(colors),
        zlib.crc32(colors) if colors else 0, bytes(4))
    head += struct.pack("<I", zlib.crc32(head))
    out = head + mjpeg + bytes(audio_off - video_off - len(mjpeg)) + wav
    if colors:
        out += bytes(color_off - len(out)) + colors
    return out


def parse_clip(data: bytes) -> dict:
    """Validate a .clip and return its header fields (raises ValueError)."""
    if len(data) < CLIP_HEADER_SIZE or data[:4] != CLIP_MAGIC:
        raise ValueError("not a .clip file")
    f = struct.unpack(_CLIP_FMT, data[:60])
    if struct.unpack("<I", data[60:64])[0] != zlib.crc32(data[:60]):
        raise ValueError("header CRC mismatch")
    keys = ("magic", "version", "header_size", "fps", "width", "height", "_r0",
            "frames", "video_off", "video_len", "audio_off", "audio_len",
            "video_crc", "audio_crc", "color_off", "color_len", "color_crc", "_r1")
    h = dict(zip(keys, f))
    if h["version"] != CLIP_VERSION:
        raise ValueError(f"unsupported .clip version {h['version']}")
    if h["audio_off"] + h["audio_len"] > len(data) or h["video_off"] + h["video_len"] > len(data):
        raise ValueError("truncated .clip")
    if zlib.crc32(data[h["video_off"]:h["video_off"] + h["video_len"]]) != h["video_crc"]:
        raise ValueError("video CRC mismatch")
    if zlib.crc32(data[h["audio_off"]:h["audio_off"] + h["audio_len"]]) != h["audio_crc"]:
        raise ValueError("audio CRC mismatch")
    if h["color_len"]:
        if h["color_off"] + h["color_len"] > len(data) or h["color_len"] % 3:
            raise ValueError("bad colour track")
        if zlib.crc32(data[h["color_off"]:h["color_off"] + h["color_len"]]) != h["color_crc"]:
            raise ValueError("colour track CRC mismatch")
    rate, _, _, data_bytes = wav_info(data[h["audio_off"]:h["audio_off"] + h["audio_len"]])
    h["duration"] = max(h["frames"] / h["fps"], data_bytes / 2 / rate)
    h["audio_rate"] = rate
    return h


def build_store(clips, partition_size: int) -> bytes:
    """clips: list of (name, clip_bytes). Returns the media partition image."""
    if len(clips) > STORE_MAX_CLIPS:
        raise ValueError(f"at most {STORE_MAX_CLIPS} clips")
    entries, body, offset = b"", b"", SECTOR
    for name, data in clips:
        raw = name.encode()
        if len(raw) >= STORE_NAME_LEN:
            raise ValueError(f"name too long: {name}")
        entries += struct.pack("<48sII8s", raw, offset, len(data), bytes(8))
        padded = data + bytes(align(len(data), SECTOR) - len(data))
        body += padded
        offset += len(padded)
    if offset > partition_size:
        raise ValueError(f"clips need {offset} bytes, media partition is {partition_size}")
    index = struct.pack("<4sHHII", STORE_MAGIC, STORE_VERSION, len(clips), zlib.crc32(entries), 0)
    index += entries
    index += b"\xff" * (SECTOR - len(index))
    return index + body


def media_partition_size(partitions_csv: str) -> int:
    for line in open(partitions_csv):
        cols = [c.strip() for c in line.split("#")[0].split(",")]
        if len(cols) >= 5 and cols[0] == "media":
            return int(cols[4], 0)
    raise ValueError("no 'media' partition in " + partitions_csv)
