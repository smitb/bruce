#include "Media_Store.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"

static const char *TAG = "MEDIA_STORE";

#define MEDIA_PARTITION_SUBTYPE 0x40
#define MMAP_ALIGN              (64 * 1024)

static const esp_partition_t *s_part;
static esp_partition_mmap_handle_t s_mmap;
static const uint8_t *s_base;          // mapped start of the partition
static media_clip_t s_clips[STORE_MAX_CLIPS];
static int s_count;
static size_t s_used;

// Write session
static store_entry_t *s_pending;
static int s_pending_count;
static size_t s_next_offset;

static uint32_t crc32(const void *data, size_t len)
{
    return esp_rom_crc32_le(0, data, len);
}

static size_t align_up(size_t n, size_t a)
{
    return (n + a - 1) / a * a;
}

size_t media_store_slot_size(size_t clip_size)
{
    return align_up(clip_size, STORE_SECTOR);
}

/** Validate one mapped .clip; fills @p out on success. */
static bool validate_clip(const store_entry_t *e, const uint8_t *data, media_clip_t *out)
{
    const char *why = NULL;
    clip_header_t h;
    if (e->size < sizeof(h)) {
        why = "too small";
        goto bad;
    }
    memcpy(&h, data, sizeof(h));
    if (memcmp(h.magic, CLIP_MAGIC, 4) != 0 || h.version != CLIP_VERSION ||
        h.header_crc != crc32(&h, offsetof(clip_header_t, header_crc))) {
        why = "bad header";
        goto bad;
    }
    if ((uint64_t)h.video_offset + h.video_len > e->size ||
        (uint64_t)h.audio_offset + h.audio_len > e->size || h.fps == 0) {
        why = "bad lengths";
        goto bad;
    }
    if (crc32(data + h.video_offset, h.video_len) != h.video_crc ||
        crc32(data + h.audio_offset, h.audio_len) != h.audio_crc) {
        why = "CRC mismatch";
        goto bad;
    }
    memset(out, 0, sizeof(*out));
    strlcpy(out->name, e->name, sizeof(out->name));
    out->fps = h.fps;
    out->frames = h.frame_count;
    out->duration_s = (float)h.frame_count / h.fps;
    out->video = data + h.video_offset;
    out->video_len = h.video_len;
    out->audio = data + h.audio_offset;
    out->audio_len = h.audio_len;
    out->raw = data;
    out->raw_len = e->size;
    if (h.color_len) {
        // A bad colour track only costs the LED effect, not the clip
        if ((uint64_t)h.color_offset + h.color_len > e->size || h.color_len % 3 ||
            crc32(data + h.color_offset, h.color_len) != h.color_crc) {
            ESP_LOGW(TAG, "Clip '%.*s': bad colour track, ignored", STORE_NAME_LEN, e->name);
        } else {
            out->colors = data + h.color_offset;
            out->color_frames = h.color_len / 3;
        }
    }
    return true;
bad:
    ESP_LOGW(TAG, "Skipping clip '%.*s': %s", STORE_NAME_LEN, e->name, why);
    return false;
}

static void unmap(void)
{
    if (s_base) {
        esp_partition_munmap(s_mmap);
        s_base = NULL;
    }
    s_count = 0;
    s_used = 0;
}

esp_err_t media_store_init(void)
{
    unmap();
    if (s_part == NULL) {
        s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, MEDIA_PARTITION_SUBTYPE, "media");
        if (s_part == NULL) {
            ESP_LOGE(TAG, "No 'media' partition");
            return ESP_ERR_NOT_FOUND;
        }
    }

    static uint8_t index_buf[STORE_SECTOR];
    if (esp_partition_read(s_part, 0, index_buf, sizeof(index_buf)) != ESP_OK) {
        return ESP_FAIL;
    }
    const store_index_t *idx = (const store_index_t *)index_buf;
    const store_entry_t *entries = (const store_entry_t *)(index_buf + sizeof(store_index_t));
    if (memcmp(idx->magic, STORE_MAGIC, 4) != 0 || idx->version != STORE_VERSION ||
        idx->count > STORE_MAX_CLIPS ||
        idx->entries_crc != crc32(entries, idx->count * sizeof(store_entry_t))) {
        ESP_LOGW(TAG, "No clips in flash (empty or unknown index)");
        return ESP_OK;
    }

    // Map only the part that is in use; the flash MMU window is shared with the app.
    size_t end = STORE_SECTOR;
    for (int i = 0; i < idx->count; i++) {
        size_t e = (size_t)entries[i].offset + entries[i].size;
        if (entries[i].offset % STORE_SECTOR || e > s_part->size) {
            ESP_LOGW(TAG, "Index entry %d out of range; ignoring the index", i);
            return ESP_OK;
        }
        if (e > end) {
            end = e;
        }
    }
    const void *ptr;
    esp_err_t ret = esp_partition_mmap(s_part, 0, align_up(end, MMAP_ALIGN),
                                       ESP_PARTITION_MMAP_DATA, &ptr, &s_mmap);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "mmap of %u bytes failed: %s", (unsigned)end, esp_err_to_name(ret));
        return ret;
    }
    s_base = ptr;

    for (int i = 0; i < idx->count; i++) {
        if (validate_clip(&entries[i], s_base + entries[i].offset, &s_clips[s_count])) {
            ESP_LOGI(TAG, "Clip %d: %s, %.2f s @ %u fps, %u KB", s_count, s_clips[s_count].name,
                     s_clips[s_count].duration_s, s_clips[s_count].fps,
                     (unsigned)(entries[i].size / 1024));
            s_count++;
        }
    }
    s_used = align_up(end, STORE_SECTOR);
    ESP_LOGI(TAG, "%d clip(s), %u of %u KB used", s_count,
             (unsigned)(s_used / 1024), (unsigned)(s_part->size / 1024));
    return ESP_OK;
}

int media_store_count(void)
{
    return s_count;
}

const media_clip_t *media_store_get(int i)
{
    return (i >= 0 && i < s_count) ? &s_clips[i] : NULL;
}

size_t media_store_capacity(void)
{
    return s_part ? s_part->size : 0;
}

size_t media_store_used(void)
{
    return s_used;
}

esp_err_t media_store_begin(void)
{
    if (s_part == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    unmap();
    free(s_pending);
    s_pending = calloc(STORE_MAX_CLIPS, sizeof(store_entry_t));
    if (s_pending == NULL) {
        return ESP_ERR_NO_MEM;
    }
    s_pending_count = 0;
    s_next_offset = STORE_SECTOR;
    // From here until commit the store reads as empty.
    return esp_partition_erase_range(s_part, 0, STORE_SECTOR);
}

esp_err_t media_store_add(const char *name, size_t size, int *slot)
{
    if (s_pending == NULL || s_pending_count >= (int)STORE_MAX_CLIPS) {
        return ESP_ERR_INVALID_STATE;
    }
    size_t slot_size = media_store_slot_size(size);
    if (s_next_offset + slot_size > s_part->size) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t ret = esp_partition_erase_range(s_part, s_next_offset, slot_size);
    if (ret != ESP_OK) {
        return ret;
    }
    store_entry_t *e = &s_pending[s_pending_count];
    strlcpy(e->name, name, sizeof(e->name));
    e->offset = s_next_offset;
    e->size = size;
    s_next_offset += slot_size;
    *slot = s_pending_count++;
    return ESP_OK;
}

esp_err_t media_store_write(int slot, size_t offset_in_clip, const void *data, size_t len)
{
    if (s_pending == NULL || slot < 0 || slot >= s_pending_count ||
        offset_in_clip + len > s_pending[slot].size) {
        return ESP_ERR_INVALID_ARG;
    }
    return esp_partition_write(s_part, s_pending[slot].offset + offset_in_clip, data, len);
}

esp_err_t media_store_commit(void)
{
    if (s_pending == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    static uint8_t index_buf[STORE_SECTOR];
    memset(index_buf, 0xFF, sizeof(index_buf));
    store_index_t *idx = (store_index_t *)index_buf;
    size_t entries_len = s_pending_count * sizeof(store_entry_t);
    memcpy(idx->magic, STORE_MAGIC, 4);
    idx->version = STORE_VERSION;
    idx->count = s_pending_count;
    idx->reserved = 0;
    memcpy(index_buf + sizeof(*idx), s_pending, entries_len);
    idx->entries_crc = crc32(index_buf + sizeof(*idx), entries_len);
    free(s_pending);
    s_pending = NULL;

    // The index sector was erased in begin().
    esp_err_t ret = esp_partition_write(s_part, 0, index_buf, sizeof(index_buf));
    if (ret != ESP_OK) {
        return ret;
    }
    return media_store_init();
}
