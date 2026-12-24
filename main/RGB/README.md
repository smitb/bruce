# RGB LED

The single WS2812 LED on the board (GPIO8), driven by the `led_strip` component over RMT at 10 MHz. Based on the Waveshare demo.

## API

```c
RGB_Init();                          // once, at boot; LED off
Set_RGB(r, g, b);                    // 0..255 per channel
Set_RGB_From_Data(index, brightness); // colour wheel entry index (0..191, wraps), brightness 0..255
RGB_Off();
```

`RGB_Data` is a 192-step colour wheel (red → green → blue → red) with a channel peak of 64; `Set_RGB_From_Data` scales it by `brightness / 64`, so `brightness` is the peak channel value (`main.c` uses 192).

## Use in the firmware

In normal mode only `playback_task` in `main.c` touches the LED; the Zigbee module asks for blinks by posting events. In upload mode `upload_mode_run()` sets it once.

| State | LED |
|-------|-----|
| Playing | the clip's colour track (colour of the frame on screen, peak 192, smoothed), or the colour wheel (one step every 30 ms) for clips without one |
| Network joined / rejoined | 3x / 2x green blink |
| ON with no clips in flash | 3x red blink |
| Upload mode | dim blue |
| Zigbee Identify (idle) | white blink, 250 ms on / 250 ms off, until it ends |
| BOOT held 3 s / 10 s | blue (release: upload mode) / red (release: Zigbee reset, or forget the Wi-Fi network) |
| Idle | off |
