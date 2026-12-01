idf_component_register(
                         SRCS "main.c"
                              "LCD_Driver/Vernon_ST7789T/Vernon_ST7789T.c"
                              "LCD_Driver/ST7789.c"
                              "SD_Card/SD_SPI.c"
                              "RGB/RGB.c"
                              "MJPEG_Player/MJPEG_Player.c"
                              "Audio_Player/Audio_Player.c"
                              "Media_Store/Media_Store.c"
                              "Clip_Library/Clip_Library.c"
                              "Upload_Mode/Upload_Mode.c"
                              "LCD_Driver/LCD_Text.c"
                              "Zigbee/Zigbee.c"

                         INCLUDE_DIRS
                              "./LCD_Driver/Vernon_ST7789T"
                              "./LCD_Driver"
                              "./SD_Card"
                              "./RGB"
                              "./MJPEG_Player"
                              "./Audio_Player"
                              "./Media_Store"
                              "./Clip_Library"
                              "./Upload_Mode"
                              "./Zigbee"
                              "."

                         EMBED_TXTFILES "Upload_Mode/index.html"
                       )
