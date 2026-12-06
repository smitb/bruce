# Clip Library

The `.clip` files on the SD card (`/sdcard/clips/NAME.clip`). The library holds every clip you have uploaded; *activating* a selection copies it into the `media` flash partition (`Media_Store`), which is what actually plays.

It is used in upload mode (by the web page) and by the debug console keys `L` (list), `E` (export flash to SD) and `A` (activate the whole library) when nothing is playing. It is never used during playback.

## API

```c
clip_library_open();                          // mount the SD card, create /sdcard/clips, drop a stale upload.tmp
clip_library_close();                         // unmount
clip_library_list(out, max);                  // library_clip_t[]: name, size, fps, duration, valid; sorted by name
clip_library_valid_name(name);
clip_library_delete(name);

clip_library_upload_begin(name, size, &up);   // checks the name and free space
clip_library_upload_write(up, data, len);     // any chunk size
clip_library_upload_end(up, commit);          // ESP_ERR_INVALID_CRC if the file is bad

clip_library_flash_needed(names, n);          // bytes of flash the selection needs (incl. index sector)
clip_library_activate(names, n, progress, ctx);
```

Names are 1–40 characters of letters, digits, space, `-`, `_` and `.`, and may not start with `.`. They are given without the `.clip` extension.

## How it works

- **Streaming check**: every byte that comes in (upload) or goes out (activate) is fed through a checker that parses the 64-byte `clip_header_t` and computes the video, audio and colour track CRC32s on the fly, so a whole clip never has to be in RAM.
- **Uploads** are written to `/sdcard/clips/upload.tmp`. A file whose header is invalid is rejected as soon as the first 64 bytes have arrived. Only when all bytes have arrived and all CRCs match is the temporary file renamed to `NAME.clip`, replacing an existing clip of that name. An interrupted upload never damages an existing clip.
- **Activation** refuses a selection that is missing from the library or does not fit in the partition (`ESP_ERR_NO_MEM`), and at most 63 clips fit in the index. It then calls `media_store_begin/add/write/commit`, copying in 8 KB chunks and reporting progress through the callback. A clip that fails its CRC while copying is logged and left out (`Media_Store` skips it). After an SD read error it still commits, so the clips copied so far play.
- **Export** (console `E`, in `main.c`) runs a normal upload with each clip's `raw` bytes from flash, so it gets the same checks.

The SD card shares SPI2 with the LCD; see `SD_Card/README.md`.
