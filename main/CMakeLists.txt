# How the ornament is controlled (menuconfig "Ode to Bruce", see Control/Control.h)
if(CONFIG_BRUCE_CONTROL_WIFI)
    set(control_src "Wifi_Control/Wifi_Control.c")
    set(control_dir "./Wifi_Control")
    set(control_page "Wifi_Control/control.html")
else()
    set(control_src "Zigbee/Zigbee.c")
    set(control_dir "./Zigbee")
    set(control_page "")
endif()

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
                              "Http_Util/Http_Util.c"
                              ${control_src}
                              "Idle_Screen/Idle_Screen.c"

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
                              "./Http_Util"
                              "./Control"
                              ${control_dir}
                              "./Idle_Screen"
                              "."

                         EMBED_TXTFILES "Upload_Mode/index.html" ${control_page}
                       )
