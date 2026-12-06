#include "Idle_Screen.h"
#include <stdio.h>
#include <string.h>
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "LCD_Text.h"
#include "ST7789.h"

static const char *TAG = "IDLE_SCREEN";

#define SKY     RGB565(8, 16, 48)
#define SNOW    RGB565(235, 240, 255)
#define GREEN   RGB565(20, 140, 50)
#define TRUNK   RGB565(110, 60, 20)
#define STAR    RGB565(255, 210, 0)
#define TEXT    RGB565(255, 255, 255)
#define ACCENT  RGB565(255, 80, 80)
#define GROUND_TEXT RGB565(40, 50, 90)

#define GROUND_Y 156                 // snow on the ground, one text line high
#define RIGHT_X  140                 // text column: RIGHT_X .. CANVAS_W
#define RIGHT_W  (CANVAS_W - RIGHT_X)

int idle_screen_days_until_christmas(const struct tm *local)
{
    // Noon to noon, so the difference is whole days (no time zone or DST here)
    struct tm today = { .tm_year = local->tm_year, .tm_mon = local->tm_mon, .tm_mday = local->tm_mday,
                        .tm_hour = 12 };
    time_t now = mktime(&today);
    for (int year = local->tm_year; ; year++) {
        struct tm xmas = { .tm_year = year, .tm_mon = 11, .tm_mday = 25, .tm_hour = 12 };
        time_t t = mktime(&xmas);
        if (t >= now) {
            return (int)((t - now + 43200) / 86400);
        }
    }
}

/** One line of text, centred in the right-hand column. */
typedef struct {
    int y, scale;
    uint16_t color;
    char s[24];
} line_t;

static int line_x(const line_t *l)
{
    return RIGHT_X + (RIGHT_W - (int)strlen(l->s) * 8 * l->scale) / 2;
}

/** True if a flake at (x, y) would touch a text line (it would look like a hole in a letter). */
static bool on_text(const line_t *lines, int n, int x, int y)
{
    for (int i = 0; i < n; i++) {
        int x0 = line_x(&lines[i]) - 4, y0 = lines[i].y - 4;
        int x1 = x0 + 8 + (int)strlen(lines[i].s) * 8 * lines[i].scale;
        int y1 = y0 + 8 + 16 * lines[i].scale;
        if (x >= x0 && x < x1 && y >= y0 && y < y1) {
            return true;
        }
    }
    return false;
}

/** Filled triangle pointing up: apex at (cx, top), base 2 * half wide at top + h. */
static void triangle(int cx, int top, int h, int half, uint16_t color)
{
    for (int y = 0; y < h; y++) {
        int w = half * (y + 1) / h;
        lcd_fill_rect(cx - w, top + y, 2 * w + 1, 1, color);
    }
}

static void draw_tree(void)
{
    const int cx = 68;
    triangle(cx, 24, 40, 26, GREEN);
    triangle(cx, 46, 46, 38, GREEN);
    triangle(cx, 72, 56, 52, GREEN);
    lcd_fill_rect(cx - 8, 128, 17, GROUND_Y - 128, TRUNK);
    // Star
    lcd_fill_rect(cx - 2, 10, 5, 17, STAR);
    lcd_fill_rect(cx - 8, 16, 17, 5, STAR);
    // Baubles
    static const struct { int8_t dx; uint8_t y; uint16_t color; } baubles[] = {
        { -10, 50, RGB565(255, 60, 60) },  { 12, 60, RGB565(80, 160, 255) },
        { -20, 82, RGB565(255, 210, 0) },  { 8, 92, RGB565(255, 60, 60) },
        { 26, 112, RGB565(255, 210, 0) },  { -30, 116, RGB565(80, 160, 255) },
        { -4, 118, RGB565(230, 120, 255) },
    };
    for (int i = 0; i < sizeof(baubles) / sizeof(baubles[0]); i++) {
        lcd_fill_rect(cx + baubles[i].dx - 2, baubles[i].y - 2, 5, 5, baubles[i].color);
    }
}

/** Snowflakes, scattered differently every day, around the text. */
static void draw_snow(unsigned seed, const line_t *lines, int n)
{
    uint32_t r = seed * 2654435761u + 1;
    for (int i = 0; i < 70; i++) {
        r = r * 1664525u + 1013904223u;
        int x = (r >> 8) % CANVAS_W;
        int y = (r >> 20) % GROUND_Y;
        int size = (r & 3) == 0 ? 3 : 2;
        if (!on_text(lines, n, x, y)) {
            lcd_fill_rect(x, y, size, size, SNOW);
        }
    }
}

esp_err_t idle_screen_show(const struct tm *local)
{
    static const char *const wday[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *const month[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    esp_err_t ret = lcd_canvas_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "No memory for the idle screen");
        return ret;
    }
    BK_Light(IDLE_SCREEN_BACKLIGHT);

    int days = idle_screen_days_until_christmas(local);
    line_t lines[4];
    int n = 0;
    if (days == 0) {
        lines[n++] = (line_t){ .y = 24, .scale = 3, .color = ACCENT, .s = "Merry" };
        lines[n++] = (line_t){ .y = 84, .scale = 2, .color = TEXT, .s = "Christmas!" };
    } else {
        lines[n] = (line_t){ .y = 8, .scale = 5, .color = ACCENT };
        snprintf(lines[n++].s, sizeof(lines[0].s), "%d", days);
        lines[n++] = (line_t){ .y = 92, .scale = 2, .color = TEXT, .s = "days until" };
        if (days == 1) {
            strcpy(lines[n - 1].s, "day until");
        }
        lines[n++] = (line_t){ .y = 122, .scale = 2, .color = TEXT, .s = "Christmas" };
    }

    lcd_canvas_fill(SKY);
    draw_snow(local->tm_year * 400 + local->tm_yday, lines, n);
    lcd_fill_rect(0, GROUND_Y, CANVAS_W, CANVAS_H - GROUND_Y, SNOW);
    draw_tree();

    lines[n] = (line_t){ .y = GROUND_Y, .scale = 1, .color = GROUND_TEXT };
    snprintf(lines[n++].s, sizeof(lines[0].s), "%s %d %s %d", wday[local->tm_wday % 7], local->tm_mday,
             month[local->tm_mon % 12], local->tm_year + 1900);
    for (int i = 0; i < n; i++) {
        lcd_text(line_x(&lines[i]), lines[i].y, lines[i].s, lines[i].color, lines[i].scale);
    }

    lcd_canvas_show();
    lcd_canvas_deinit();
    ESP_LOGI(TAG, "Countdown: %d day(s) until Christmas", days);
    return ESP_OK;
}

void idle_screen_hide(void)
{
    BK_Light(0);
    esp_lcd_panel_disp_sleep(panel_handle, true);
}
