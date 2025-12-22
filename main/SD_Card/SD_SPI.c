#include "SD_SPI.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <dirent.h>

#define EXAMPLE_MAX_CHAR_SIZE    64
#define MOUNT_POINT "/sdcard"

static const char *SD_TAG = "SD";

uint32_t Flash_Size = 0;
uint32_t SDCard_Size = 0;

esp_err_t s_example_write_file(const char *path, char *data)
{
    ESP_LOGI(SD_TAG, "Opening file %s", path);
    FILE *f = fopen(path, "w");
    if (f == NULL) {
        ESP_LOGE(SD_TAG, "Failed to open file for writing");
        return ESP_FAIL;
    }
    fprintf(f, data);
    fclose(f);
    ESP_LOGI(SD_TAG, "File written");

    return ESP_OK;
}

esp_err_t s_example_read_file(const char *path)
{
    ESP_LOGI(SD_TAG, "Reading file %s", path);
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        ESP_LOGE(SD_TAG, "Failed to open file for reading");
        return ESP_FAIL;
    }
    char line[EXAMPLE_MAX_CHAR_SIZE];
    fgets(line, sizeof(line), f);
    fclose(f);

    // strip newline
    char *pos = strchr(line, '\n');
    if (pos) {
        *pos = '\0';
    }
    ESP_LOGI(SD_TAG, "Read from file: '%s'", line);

    return ESP_OK;
}


void SD_Init(void)
{
    esp_err_t ret;

    // Options for mounting the filesystem.
    // If format_if_mount_failed is set to true, SD card will be partitioned and formatted in case when mounting fails.
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = true,          
        .max_files = 5,
        .allocation_unit_size = 16 * 1024
    };
    sdmmc_card_t *card;
    const char mount_point[] = MOUNT_POINT;
    ESP_LOGI(SD_TAG, "Initializing SD card");

    // Use settings defined above to initialize SD card and mount FAT filesystem.
    ESP_LOGI(SD_TAG, "Using SPI peripheral");

    // Configure pull-up resistors for SD card SPI lines BEFORE initializing SPI
    // SD cards require pull-up resistors on MOSI, MISO, SCLK, and CS lines
    // Note: These must be set before SPI bus initialization
    gpio_set_pull_mode(PIN_NUM_MOSI, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_NUM_MISO, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_NUM_SCLK, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_NUM_CS, GPIO_PULLUP_ONLY);

    // Start with lower frequency for better compatibility
    // SDSPI_HOST_DEFAULT uses SPI2_HOST (same as LCD, but LCD bus init is commented out)
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_NUM_MOSI,
        .miso_io_num = PIN_NUM_MISO,
        .sclk_io_num = PIN_NUM_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };
    
    ret = spi_bus_initialize(host.slot, &bus_cfg, SDSPI_DEFAULT_DMA);
    if (ret != ESP_OK) {
        if (ret == ESP_ERR_INVALID_STATE) {
            // SPI bus already initialized (likely by LCD), that's okay
            ESP_LOGW(SD_TAG, "SPI bus already initialized, continuing...");
        } else {
            ESP_LOGE(SD_TAG, "Failed to initialize SPI bus: %s", esp_err_to_name(ret));
            return;
        }
    } else {
        ESP_LOGI(SD_TAG, "SPI bus initialized successfully");
    }

    // Add a delay to allow SD card to stabilize after power-on
    // SD cards need time to power up and stabilize
    ESP_LOGI(SD_TAG, "Waiting for SD card to stabilize...");
    vTaskDelay(pdMS_TO_TICKS(250));  // Longer delay for power-on

    // This initializes the slot without card detect (CD) and write protect (WP) signals.
    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = PIN_NUM_CS;
    slot_config.host_id = host.slot;
    slot_config.gpio_cd = GPIO_NUM_NC;  // No card detect
    slot_config.gpio_wp = GPIO_NUM_NC;  // No write protect
    // Ensure CS starts high
    gpio_set_level(PIN_NUM_CS, 1);

    // Try mounting at different frequencies, starting with the lowest
    uint32_t frequencies[] = {400, 1000, 5000, 10000};  // 400kHz, 1MHz, 5MHz, 10MHz
    int num_freqs = sizeof(frequencies) / sizeof(frequencies[0]);
    ret = ESP_FAIL;
    
    for (int i = 0; i < num_freqs && ret != ESP_OK; i++) {
        host.max_freq_khz = frequencies[i];
        ESP_LOGI(SD_TAG, "Attempting to mount filesystem at %lu kHz...", frequencies[i]);
        ret = esp_vfs_fat_sdspi_mount(mount_point, &host, &slot_config, &mount_config, &card);
        if (ret != ESP_OK) {
            ESP_LOGW(SD_TAG, "Failed at %lu kHz, will try next frequency", frequencies[i]);
            vTaskDelay(pdMS_TO_TICKS(50));  // Small delay between attempts
        }
    }

    if (ret != ESP_OK) {
        if (ret == ESP_FAIL) {
            ESP_LOGE(SD_TAG, "Failed to mount filesystem. "
                     "If you want the card to be formatted, set format_if_mount_failed to true.");
        } else {
            ESP_LOGE(SD_TAG, "Failed to initialize the card (%s). "
                     "Error code: 0x%x.", esp_err_to_name(ret), ret);
            ESP_LOGE(SD_TAG, "Troubleshooting:");
            ESP_LOGE(SD_TAG, "1. Check wiring: MOSI=%d, MISO=%d, SCLK=%d, CS=%d", 
                     PIN_NUM_MOSI, PIN_NUM_MISO, PIN_NUM_SCLK, PIN_NUM_CS);
            ESP_LOGE(SD_TAG, "2. SD cards often require EXTERNAL 10kΩ pull-up resistors");
            ESP_LOGE(SD_TAG, "3. Software pull-ups may not be sufficient - add hardware resistors");
            ESP_LOGE(SD_TAG, "4. Ensure SD card is properly inserted and powered");
            ESP_LOGE(SD_TAG, "5. Try a different SD card (some cards are incompatible)");
        }
        return;
    }
    
    ESP_LOGI(SD_TAG, "Filesystem mounted successfully");

    // Card has been initialized, print its properties
    sdmmc_card_print_info(stdout, card);
    SDCard_Size = ((uint64_t) card->csd.capacity) * card->csd.sector_size / (1024 * 1024);
    ESP_LOGI(SD_TAG, "SD Card size: %lu MB", SDCard_Size);
}
void Flash_Searching(void)
{
    if(esp_flash_get_physical_size(NULL, &Flash_Size) == ESP_OK)
    {
        Flash_Size = Flash_Size / (uint32_t)(1024 * 1024);
        printf("Flash size: %ld MB\n", Flash_Size);
    }
    else{
        printf("Get flash size failed\n");
    }
}

void SD_ListFiles(const char *path)
{
    if (SDCard_Size == 0) {
        ESP_LOGW(SD_TAG, "SD card not initialized, cannot list files");
        return;
    }
    
    ESP_LOGI(SD_TAG, "Listing files in: %s", path);
    
    DIR *dir = opendir(path);
    if (dir == NULL) {
        ESP_LOGE(SD_TAG, "Failed to open directory: %s", path);
        return;
    }
    
    struct dirent *entry;
    int file_count = 0;
    int dir_count = 0;
    
    while ((entry = readdir(dir)) != NULL) {
        // Skip . and .. entries
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        
        // Allocate enough space for path + filename + separator + null terminator
        // Use a larger buffer to avoid truncation warnings
        char full_path[512];
        size_t path_len = strlen(path);
        size_t name_len = strlen(entry->d_name);
        
        // Check if path would fit
        if (path_len + name_len + 2 > sizeof(full_path)) {
            ESP_LOGW(SD_TAG, "Path too long, skipping: %s/%s", path, entry->d_name);
            continue;
        }
        
        // Build path safely
        strcpy(full_path, path);
        strcat(full_path, "/");
        strcat(full_path, entry->d_name);
        
        struct stat file_stat;
        if (stat(full_path, &file_stat) == 0) {
            if (S_ISDIR(file_stat.st_mode)) {
                ESP_LOGI(SD_TAG, "  [DIR]  %s", entry->d_name);
                dir_count++;
            } else {
                // Format file size
                const char *size_unit = "B";
                double size = file_stat.st_size;
                if (size >= 1024 * 1024) {
                    size = size / (1024 * 1024);
                    size_unit = "MB";
                } else if (size >= 1024) {
                    size = size / 1024;
                    size_unit = "KB";
                }
                
                ESP_LOGI(SD_TAG, "  [FILE] %s (%.2f %s)", entry->d_name, size, size_unit);
                file_count++;
            }
        } else {
            ESP_LOGW(SD_TAG, "  [???]  %s (stat failed)", entry->d_name);
        }
    }
    
    closedir(dir);
    ESP_LOGI(SD_TAG, "Total: %d files, %d directories", file_count, dir_count);
}