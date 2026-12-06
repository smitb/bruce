#include "Clip_Library.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "Media_Store.h"
#include "SD_SPI.h"

static const char *TAG = "CLIP_LIBRARY";

#define UPLOAD_TMP  CLIP_LIBRARY_DIR "/upload.tmp"
#define COPY_CHUNK  (8 * 1024)

/* ---------- streaming clip check ---------- */

typedef struct {
    clip_header_t h;
    size_t pos;
    uint32_t video_crc;
    uint32_t audio_crc;
    uint32_t color_crc;
    bool header_ok;
} clip_check_t;

static bool header_valid(const clip_header_t *h)
{
    return memcmp(h->magic, CLIP_MAGIC, 4) == 0 && h->version == CLIP_VERSION &&
           h->fps > 0 && h->video_len > 0 && h->audio_len > 0 &&
           h->header_crc == esp_rom_crc32_le(0, (const uint8_t *)h, offsetof(clip_header_t, header_crc));
}

static uint32_t crc_range(uint32_t crc, size_t lo, size_t hi, size_t chunk_start,
                          const uint8_t *d, size_t len)
{
    size_t s = chunk_start > lo ? chunk_start : lo;
    size_t e = chunk_start + len < hi ? chunk_start + len : hi;
    return s < e ? esp_rom_crc32_le(crc, d + (s - chunk_start), e - s) : crc;
}

static void check_feed(clip_check_t *c, const uint8_t *d, size_t len)
{
    if (c->pos < sizeof(c->h)) {
        size_t n = sizeof(c->h) - c->pos;
        if (n > len) {
            n = len;
        }
        memcpy((uint8_t *)&c->h + c->pos, d, n);
        c->pos += n;
        d += n;
        len -= n;
        if (c->pos == sizeof(c->h)) {
            c->header_ok = header_valid(&c->h);
        }
    }
    if (len && c->header_ok) {
        c->video_crc = crc_range(c->video_crc, c->h.video_offset, c->h.video_offset + c->h.video_len,
                                 c->pos, d, len);
        c->audio_crc = crc_range(c->audio_crc, c->h.audio_offset, c->h.audio_offset + c->h.audio_len,
                                 c->pos, d, len);
        c->color_crc = crc_range(c->color_crc, c->h.color_offset, c->h.color_offset + c->h.color_len,
                                 c->pos, d, len);
    }
    c->pos += len;
}

static bool check_done(const clip_check_t *c)
{
    return c->header_ok &&
           (uint64_t)c->h.video_offset + c->h.video_len <= c->pos &&
           (uint64_t)c->h.audio_offset + c->h.audio_len <= c->pos &&
           (uint64_t)c->h.color_offset + c->h.color_len <= c->pos &&
           c->video_crc == c->h.video_crc && c->audio_crc == c->h.audio_crc &&
           (c->h.color_len == 0 || c->color_crc == c->h.color_crc);
}

/* ---------- library ---------- */

static void clip_path(char *buf, size_t len, const char *name)
{
    snprintf(buf, len, CLIP_LIBRARY_DIR "/%s.clip", name);
}

bool clip_library_valid_name(const char *name)
{
    size_t n = strlen(name);
    if (n == 0 || n > CLIP_NAME_MAX || name[0] == '.') {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char ch = name[i];
        if (!isalnum((unsigned char)ch) && ch != ' ' && ch != '-' && ch != '_' && ch != '.') {
            return false;
        }
    }
    return true;
}

esp_err_t clip_library_open(void)
{
    esp_err_t ret = sd_mount();
    if (ret != ESP_OK) {
        return ret;
    }
    struct stat st;
    if (stat(CLIP_LIBRARY_DIR, &st) != 0 && mkdir(CLIP_LIBRARY_DIR, 0775) != 0) {
        ESP_LOGE(TAG, "Cannot create %s", CLIP_LIBRARY_DIR);
        return ESP_FAIL;
    }
    unlink(UPLOAD_TMP);   // left over from an interrupted upload
    return ESP_OK;
}

void clip_library_close(void)
{
    sd_unmount();
}

static int cmp_clip(const void *a, const void *b)
{
    return strcasecmp(((const library_clip_t *)a)->name, ((const library_clip_t *)b)->name);
}

int clip_library_list(library_clip_t *out, int max)
{
    DIR *dir = opendir(CLIP_LIBRARY_DIR);
    if (dir == NULL) {
        return 0;
    }
    int n = 0;
    struct dirent *de;
    while (n < max && (de = readdir(dir)) != NULL) {
        size_t len = strlen(de->d_name);
        if (len <= 5 || strcasecmp(de->d_name + len - 5, ".clip") != 0 || len - 5 > CLIP_NAME_MAX) {
            continue;
        }
        library_clip_t *c = &out[n];
        memset(c, 0, sizeof(*c));
        memcpy(c->name, de->d_name, len - 5);
        char path[96];
        clip_path(path, sizeof(path), c->name);
        FILE *f = fopen(path, "rb");
        if (f == NULL) {
            continue;
        }
        clip_header_t h;
        struct stat st;
        if (fread(&h, 1, sizeof(h), f) == sizeof(h) && header_valid(&h) && stat(path, &st) == 0) {
            c->size = st.st_size;
            c->fps = h.fps;
            c->duration_s = (float)h.frame_count / h.fps;
            c->valid = (uint64_t)h.audio_offset + h.audio_len <= (uint64_t)st.st_size;
            c->color = h.color_len > 0;
        }
        fclose(f);
        n++;
    }
    closedir(dir);
    qsort(out, n, sizeof(out[0]), cmp_clip);
    return n;
}

esp_err_t clip_library_delete(const char *name)
{
    if (!clip_library_valid_name(name)) {
        return ESP_ERR_INVALID_ARG;
    }
    char path[96];
    clip_path(path, sizeof(path), name);
    return unlink(path) == 0 ? ESP_OK : ESP_ERR_NOT_FOUND;
}

/* ---------- upload ---------- */

struct clip_upload {
    FILE *f;
    char name[CLIP_NAME_MAX + 1];
    size_t size;
    clip_check_t check;
};

esp_err_t clip_library_upload_begin(const char *name, size_t size, clip_upload_t **out)
{
    if (!clip_library_valid_name(name) || size < sizeof(clip_header_t)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (size + 64 * 1024 > sd_free()) {
        return ESP_ERR_NO_MEM;
    }
    clip_upload_t *up = calloc(1, sizeof(*up));
    if (up == NULL) {
        return ESP_ERR_NO_MEM;
    }
    up->f = fopen(UPLOAD_TMP, "wb");
    if (up->f == NULL) {
        free(up);
        return ESP_FAIL;
    }
    setvbuf(up->f, NULL, _IOFBF, 4096);
    strlcpy(up->name, name, sizeof(up->name));
    up->size = size;
    *out = up;
    return ESP_OK;
}

esp_err_t clip_library_upload_write(clip_upload_t *up, const void *data, size_t len)
{
    if (up->check.pos + len > up->size) {
        return ESP_ERR_INVALID_SIZE;
    }
    check_feed(&up->check, data, len);
    if (up->check.pos >= sizeof(clip_header_t) && !up->check.header_ok) {
        return ESP_ERR_INVALID_CRC;   // not a .clip; stop early
    }
    return fwrite(data, 1, len, up->f) == len ? ESP_OK : ESP_FAIL;
}

esp_err_t clip_library_upload_end(clip_upload_t *up, bool commit)
{
    esp_err_t ret = ESP_OK;
    if (fclose(up->f) != 0) {
        ret = ESP_FAIL;
    } else if (commit && (up->check.pos != up->size || !check_done(&up->check))) {
        ret = ESP_ERR_INVALID_CRC;
    }
    if (commit && ret == ESP_OK) {
        char path[96];
        clip_path(path, sizeof(path), up->name);
        unlink(path);
        if (rename(UPLOAD_TMP, path) != 0) {
            ret = ESP_FAIL;
        } else {
            ESP_LOGI(TAG, "Stored %s (%u bytes)", path, (unsigned)up->size);
        }
    }
    if (!commit || ret != ESP_OK) {
        unlink(UPLOAD_TMP);
    }
    free(up);
    return ret;
}

/* ---------- activate ---------- */

static long file_size(const char *name)
{
    char path[96];
    struct stat st;
    clip_path(path, sizeof(path), name);
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

size_t clip_library_flash_needed(const char *const *names, int n)
{
    size_t total = STORE_SECTOR;
    for (int i = 0; i < n; i++) {
        long sz = file_size(names[i]);
        if (sz > 0) {
            total += media_store_slot_size(sz);
        }
    }
    return total;
}

esp_err_t clip_library_activate(const char *const *names, int n,
                                clip_progress_cb_t progress, void *ctx)
{
    if (n > (int)STORE_MAX_CLIPS) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t total = 0;
    for (int i = 0; i < n; i++) {
        long sz = clip_library_valid_name(names[i]) ? file_size(names[i]) : -1;
        if (sz <= 0) {
            ESP_LOGE(TAG, "Not in library: %s", names[i]);
            return ESP_ERR_NOT_FOUND;
        }
        total += sz;
    }
    if (clip_library_flash_needed(names, n) > media_store_capacity()) {
        return ESP_ERR_NO_MEM;
    }

    uint8_t *buf = malloc(COPY_CHUNK);
    if (buf == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t ret = media_store_begin();
    size_t done = 0;
    for (int i = 0; i < n && ret == ESP_OK; i++) {
        char path[96];
        clip_path(path, sizeof(path), names[i]);
        FILE *f = fopen(path, "rb");
        long sz = file_size(names[i]);
        int slot;
        if (f == NULL || (ret = media_store_add(names[i], sz, &slot)) != ESP_OK) {
            if (f) {
                fclose(f);
            }
            ret = ret == ESP_OK ? ESP_FAIL : ret;
            break;
        }
        clip_check_t check = {0};
        size_t off = 0, r;
        while ((r = fread(buf, 1, COPY_CHUNK, f)) > 0 && ret == ESP_OK) {
            check_feed(&check, buf, r);
            ret = media_store_write(slot, off, buf, r);
            off += r;
            done += r;
            if (progress) {
                progress(done, total, ctx);
            }
        }
        fclose(f);
        if (ret == ESP_OK && !check_done(&check)) {
            // Media_Store re-checks every clip and will skip this one.
            ESP_LOGW(TAG, "%s failed its CRC while copying; left out", names[i]);
        }
    }
    free(buf);
    // Commit even after a failure, so the clips copied so far play.
    esp_err_t cret = media_store_commit();
    return ret != ESP_OK ? ret : cret;
}
