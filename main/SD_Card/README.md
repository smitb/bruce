# SD Card

The microSD slot, mounted as a FAT file system at `/sdcard`. It holds the clip library (`Clip_Library`) and is only used in upload mode and by the console keys `L`/`E`/`A` when idle, never during playback.

## API

```c
sd_mount();        // mount /sdcard; never formats the card
sd_unmount();      // no-op if not mounted
sd_is_mounted();
sd_capacity();     // bytes, 0 if not mounted
sd_free();         // bytes, 0 if not mounted
```

## How it works

- **Shared bus**: the card is on SPI2 together with the LCD (CS GPIO4, MISO GPIO5; SCLK and MOSI are the LCD's GPIO7 and GPIO6). `LCD_Init()` initialises the bus including MISO, so it must run first; this module only adds the SD device.
- **Pull-ups**: the internal pull-ups on MISO and CS are enabled and CS is driven high before mounting, which helps cards that are picky on the shared lines.
- **Clock fallback**: the data clock is tried at 20 MHz, then 10, 5 and 1 MHz until the mount succeeds, so marginal cards or wiring still work (identification always runs at 400 kHz). The log line shows the card name, size and the clock that worked.
- **Formatting**: `format_if_mount_failed` is off. A card that isn't FAT32 is reported as "No usable SD card" rather than wiped.
- At most 4 files can be open at once.
