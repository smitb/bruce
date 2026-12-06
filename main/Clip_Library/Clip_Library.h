#pragma once
/*
 * Clip_Library: .clip files on the SD card (/sdcard/clips/NAME.clip).
 * Used in upload mode (and by the debug console keys L/E/A when idle): clips are uploaded into the library, and a chosen set is
 * copied ("activated") into the media flash partition for playback.
 * Every byte that comes in (upload) or goes out (activate) is checked
 * against the clip's header and CRCs while streaming.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "clip_format.h"

#define CLIP_LIBRARY_DIR      "/sdcard/clips"
#define CLIP_NAME_MAX         40

typedef struct {
    char name[CLIP_NAME_MAX + 1];  // without ".clip"
    uint32_t size;                 // file size in bytes
    uint16_t fps;
    float duration_s;
    bool valid;                    // header readable and consistent
    bool color;                    // has an LED colour track
} library_clip_t;

/** Mount the SD card and make sure the library folder exists. */
esp_err_t clip_library_open(void);
void clip_library_close(void);

/** Fill @p out with up to @p max clips (sorted by name); returns the count. */
int clip_library_list(library_clip_t *out, int max);

/** Names: 1-40 chars of letters, digits, space, '-', '_', '.'; not starting with '.'. */
bool clip_library_valid_name(const char *name);

esp_err_t clip_library_delete(const char *name);

/* Upload: data goes to a temporary file and only replaces NAME.clip once the
 * whole file has arrived with matching CRCs. */
typedef struct clip_upload clip_upload_t;
esp_err_t clip_library_upload_begin(const char *name, size_t size, clip_upload_t **up);
esp_err_t clip_library_upload_write(clip_upload_t *up, const void *data, size_t len);
/** @p commit false discards the upload. Returns ESP_ERR_INVALID_CRC if the data is bad. */
esp_err_t clip_library_upload_end(clip_upload_t *up, bool commit);

/** Bytes of flash a set of clips would need (including the index sector). */
size_t clip_library_flash_needed(const char *const *names, int n);

typedef void (*clip_progress_cb_t)(size_t done, size_t total, void *ctx);

/**
 * Replace the clips in flash with @p names (in that order). Refuses a set that
 * does not fit. A clip that fails its CRC while copying is left out.
 */
esp_err_t clip_library_activate(const char *const *names, int n,
                                clip_progress_cb_t progress, void *ctx);
