#pragma once
/*
 * Media_Store: the active clips in the 'media' flash partition.
 *
 * Reading: media_store_init() validates the index and every clip (header and
 * CRCs) and memory-maps them; damaged clips are skipped.
 *
 * Writing (upload mode or debug console key A; nothing may be playing):
 *   media_store_begin()                 erases the index -> store reads as empty
 *   media_store_add(name, size, &slot)  reserves and erases space for one clip
 *   media_store_write(slot, ...)        streams the clip's bytes into it
 *   media_store_commit()                writes the index, then re-validates
 * A power loss before commit leaves an empty store, never a half-written one.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "clip_format.h"

typedef struct {
    char name[STORE_NAME_LEN];
    uint16_t fps;
    uint32_t frames;
    float duration_s;
    const uint8_t *video;   // memory-mapped MJPEG
    size_t video_len;
    const uint8_t *audio;   // memory-mapped WAV
    size_t audio_len;
    const uint8_t *raw;     // the whole .clip file
    size_t raw_len;
    const uint8_t *colors;  // memory-mapped LED colour track (R,G,B per frame), or NULL
    uint32_t color_frames;  // entries in it
} media_clip_t;

esp_err_t media_store_init(void);

/** Number of valid clips. */
int media_store_count(void);

/** Clip @p i (0-based), or NULL. Pointers stay valid until the store is written. */
const media_clip_t *media_store_get(int i);

/** Size of the media partition and bytes used by the current clips (incl. index). */
size_t media_store_capacity(void);
size_t media_store_used(void);

/** Space a clip of @p clip_size bytes takes in the store. */
size_t media_store_slot_size(size_t clip_size);

esp_err_t media_store_begin(void);
esp_err_t media_store_add(const char *name, size_t size, int *slot);
esp_err_t media_store_write(int slot, size_t offset_in_clip, const void *data, size_t len);
esp_err_t media_store_commit(void);
