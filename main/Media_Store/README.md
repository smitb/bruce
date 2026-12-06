# Media Store

The active clips: the `.clip` files in the `media` flash partition that the players play from. Clips are validated once at boot and then memory-mapped, so playback reads straight from flash and never touches a file system.

## API

```c
media_store_init();                         // read the index, validate + mmap every clip
media_store_count();                        // number of valid clips
media_store_get(i);                         // const media_clip_t * (name, fps, frames, duration, video/audio pointers)
media_store_capacity();  media_store_used(); // partition size, bytes in use (incl. index)
media_store_slot_size(clip_size);           // space one clip takes (rounded up to 4 KB)

// Writing (only while nothing plays):
media_store_begin();                        // erase the index -> store reads as empty
media_store_add(name, size, &slot);         // reserve and erase space for one clip
media_store_write(slot, offset, data, len); // stream the clip's bytes in
media_store_commit();                       // write the index, then media_store_init() again
```

`media_clip_t` holds pointers into mapped flash for the MJPEG data (`video`), the complete WAV file (`audio`), the LED colour track (`colors`, 3 bytes R,G,B per frame, `color_frames` entries; NULL if the clip has none) and the whole `.clip` (`raw`, used by the console export `E`). They stay valid until the store is written.

## Partition layout

The partition is `media` (data, subtype `0x40`) in `partitions.csv`, 64 KB-aligned so it can be memory-mapped.

```
offset 0       index sector (4 KB): store_index_t + up to 63 store_entry_t
offset 4096    clip 0   (.clip file, padded to 4 KB)
...            clip 1, clip 2, ...
```

- **Index** (`store_index_t`, 16 bytes): magic `BRST`, version 1, clip count, CRC32 of the entries.
- **Entry** (`store_entry_t`, 64 bytes): name (48 bytes), offset (4 KB-aligned) and size of the `.clip`.
- **Clip** (`clip_header_t`, 64 bytes, then the data): magic `BRUC`, version 1, fps, size, frame count, offset/length/CRC32 of the MJPEG, the WAV and the optional LED colour track, and a CRC32 of the header itself. The colour track uses bytes that were reserved (zero) before, so it needed no version bump: old clips have none, and older firmware ignores it.

`clip_format.h` defines these structures and must match `tools/clipfmt.py`, which documents them byte by byte and is used by `encode_clip.py` and `pack_media.py`. CRC32 is the IEEE CRC everywhere (`zlib.crc32()` on the laptop, `esp_rom_crc32_le(0, ...)` on the device).

## How it works

- **Validation**: `media_store_init()` checks the index magic, version and CRC. A bad or empty index means "no clips" (logged as a warning, not an error). Each clip's header CRC, lengths and the video and audio CRCs are then checked; a clip that fails is skipped and the rest still play. A bad colour track (range or CRC) only drops the track: the clip plays with the colour cycle.
- **Mapping**: only the part of the partition in use is mapped (rounded up to 64 KB), because the flash MMU window is shared with the app.
- **Power-safe writes**: `media_store_begin()` erases the index first and `media_store_commit()` writes it last. A power loss in between leaves an empty store, never a half-written one; the device then falls back to upload mode on the next boot.
- **Writers**: `Clip_Library` (`clip_library_activate()`, from the upload-mode page or console `A`) and, from the laptop, `tools/upload_media --usb` writes an image built by `tools/pack_media.py` directly into the partition.

The partition is unmapped while writing, so call the write functions only when nothing is playing.
