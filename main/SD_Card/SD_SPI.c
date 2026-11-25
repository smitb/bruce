#include "SD_SPI.h"
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

static const char *TAG = "SD";

static sdmmc_card_t *s_card;

esp_err_t sd_mount(void)
{
    if (s_card) {
        return ESP_OK;
    }
    const esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,   // never wipe the user's card
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };

    // The bus itself is set up by LCD_Init(). Weak internal pull-ups help
    // cards that are picky on the shared lines.
    gpio_set_pull_mode(SD_PIN_MISO, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(SD_PIN_CS, GPIO_PULLUP_ONLY);
    gpio_set_level(SD_PIN_CS, 1);

    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = LCD_HOST;
    slot.gpio_cs = SD_PIN_CS;

    // Card identification always runs at 400 kHz; this is the data clock.
    // Try fast first and fall back for marginal cards or wiring.
    static const int freqs_khz[] = {20000, 10000, 5000, 1000};
    esp_err_t ret = ESP_FAIL;
    for (int i = 0; i < sizeof(freqs_khz) / sizeof(freqs_khz[0]); i++) {
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = LCD_HOST;
        host.max_freq_khz = freqs_khz[i];
        ret = esp_vfs_fat_sdspi_mount(SD_MOUNT_POINT, &host, &slot, &mount_config, &s_card);
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "Mounted %s, %llu MB, %d kHz", s_card->cid.name,
                     sd_capacity() / (1024 * 1024), freqs_khz[i]);
            return ESP_OK;
        }
        s_card = NULL;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    ESP_LOGE(TAG, "No usable SD card (%s): is a FAT32 card inserted?", esp_err_to_name(ret));
    return ret;
}

void sd_unmount(void)
{
    if (s_card) {
        esp_vfs_fat_sdcard_unmount(SD_MOUNT_POINT, s_card);
        s_card = NULL;
    }
}

bool sd_is_mounted(void)
{
    return s_card != NULL;
}

uint64_t sd_capacity(void)
{
    return s_card ? (uint64_t)s_card->csd.capacity * s_card->csd.sector_size : 0;
}

uint64_t sd_free(void)
{
    uint64_t total = 0, free_bytes = 0;
    if (s_card == NULL || esp_vfs_fat_info(SD_MOUNT_POINT, &total, &free_bytes) != ESP_OK) {
        return 0;
    }
    return free_bytes;
}
