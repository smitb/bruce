#pragma once
/*
 * On-flash formats shared with the laptop tools; keep in sync with
 * tools/clipfmt.py (which documents the layout byte by byte).
 * CRC32 everywhere is the IEEE CRC: zlib.crc32() == esp_rom_crc32_le(0, ...).
 */
#include <assert.h>
#include <stdint.h>

#define CLIP_MAGIC        "BRUC"
#define CLIP_VERSION      1

typedef struct __attribute__((packed)) {
    char     magic[4];
    uint16_t version;
    uint16_t header_size;
    uint16_t fps;
    uint16_t width;
    uint16_t height;
    uint16_t reserved0;
    uint32_t frame_count;
    uint32_t video_offset;
    uint32_t video_len;
    uint32_t audio_offset;
    uint32_t audio_len;      // complete WAV file
    uint32_t video_crc;
    uint32_t audio_crc;
    uint32_t color_offset;   // LED colour track (0 = none): R,G,B per frame
    uint32_t color_len;
    uint32_t color_crc;
    uint8_t  reserved1[4];
    uint32_t header_crc;     // CRC of the 60 bytes before it
} clip_header_t;
static_assert(sizeof(clip_header_t) == 64, "clip header must be 64 bytes");

#define STORE_MAGIC       "BRST"
#define STORE_VERSION     1
#define STORE_SECTOR      4096
#define STORE_NAME_LEN    48

typedef struct __attribute__((packed)) {
    char     name[STORE_NAME_LEN];
    uint32_t offset;         // of the .clip in the partition, 4096-aligned
    uint32_t size;           // of the .clip
    uint8_t  reserved[8];
} store_entry_t;
static_assert(sizeof(store_entry_t) == 64, "store entry must be 64 bytes");

typedef struct __attribute__((packed)) {
    char     magic[4];
    uint16_t version;
    uint16_t count;
    uint32_t entries_crc;    // CRC of count * sizeof(store_entry_t)
    uint32_t reserved;
} store_index_t;
static_assert(sizeof(store_index_t) == 16, "store index must be 16 bytes");

#define STORE_MAX_CLIPS   ((STORE_SECTOR - sizeof(store_index_t)) / sizeof(store_entry_t))
