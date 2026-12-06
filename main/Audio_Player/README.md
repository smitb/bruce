# Audio Player

Plays a WAV clip from memory-mapped flash through the MAX98357A I2S amplifier, once per call.

## API

```c
audio_player_init();                          // once
audio_player_play(data, size, start_us);      // validates the WAV, returns immediately
audio_player_is_playing();                    // true until the last DMA buffer has played
audio_player_stop();                          // waits up to 2 s
audio_player_set_volume(0..100);              // default 100 (not saved), applies within ~¼ s
audio_player_set_mute(true/false);            // silence without losing the volume; main.c saves it (bruce/mute)
```

## Format

**16-bit PCM, mono, 8–48 kHz.** Other formats are rejected with an error log. (8-bit WAV is unsigned and would need a bit-clock ratio the MAX98357A doesn't support.) `tools/encode_clip.py` writes the audio of a `.clip` in this format (16 kHz by default, `--rate` to change).

## How it works

- The I2S channel is created for each clip at the WAV's sample rate and deleted afterwards, so the amp gets no clocks while idle.
- The DMA buffers (4 × 1000 frames) are preloaded, then the channel is enabled at `start_us` — the same start time the video player uses. Measured start error is a few microseconds.
- Samples are copied from flash in chunks, with the volume applied (squared curve, so 0–100 sounds roughly linear). Muted means volume 0: the clip still plays silently, so its length and the A/V timing don't change.
- After the last write it waits for the queued DMA audio to play out before stopping the clock.

## Wiring

| MAX98357A | ESP32-C6 |
|-----------|----------|
| BCLK | GPIO19 |
| LRC  | GPIO18 |
| DIN  | GPIO20 |
| SD   | 3.3 V or floating to enable. Which channel it then plays depends on the breakout's resistor; the firmware puts the audio in the left slot. |
| VIN / GND | 3.3 V / GND |
