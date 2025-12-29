idf_component_register(
                         SRCS "main.c" 
                              "LCD_Driver/Vernon_ST7789T/Vernon_ST7789T.c" 
                              "LCD_Driver/ST7789.c"
                              "SD_Card/SD_SPI.c"
                              "RGB/RGB.c"
                              "MJPEG_Player/MJPEG_Player.c"
                              "Audio_Player/Audio_Player.c"
                              "Media_Cache/Media_Cache.c"
                              "Zigbee/Zigbee.c"
                              # "Sync/AV_Sync.c"  # No longer needed - players sync naturally
                              # "Wireless/Wireless.c"

                         INCLUDE_DIRS 
                              "./LCD_Driver/Vernon_ST7789T" 
                              "./LCD_Driver" 
                              "./SD_Card"
                              "./RGB" 
                              "./MJPEG_Player"
                              "./Audio_Player"
                              "./Media_Cache"
                              "./Zigbee"
                              # "./Sync"  # No longer needed
                              # "./Wireless"
                              "."
                       )

# Embed video file as binary data
# The video will be accessible as _binary_bruce_mjpeg_start and _binary_bruce_mjpeg_end
target_add_binary_data(${COMPONENT_LIB} 
    "${CMAKE_CURRENT_SOURCE_DIR}/../media/bruce.mjpeg" 
    TEXT
)

# Embed audio file as binary data
# The audio will be accessible as _binary_bruce_wav_start and _binary_bruce_wav_end
target_add_binary_data(${COMPONENT_LIB} 
    "${CMAKE_CURRENT_SOURCE_DIR}/../media/bruce.wav" 
    TEXT
)
