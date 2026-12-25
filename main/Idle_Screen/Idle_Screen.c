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

bool idle_screen_is_christmas(const struct tm *local, bool second_day)
{
    return local->tm_mon == 11 && (local->tm_mday == 25 || (second_day && local->tm_mday == 26));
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

/** Present (box with a ribbon) standing on the snow, left edge x. */
static void present(int x, int w, int h, uint16_t box, uint16_t ribbon)
{
    int top = GROUND_Y - h;
    lcd_fill_rect(x, top, w, h, box);
    lcd_fill_rect(x + w / 2 - 2, top, 4, h, ribbon);
    lcd_fill_rect(x, top + h / 2 - 2, w, 4, ribbon);
    lcd_fill_rect(x + w / 2 - 7, top - 4, 5, 4, ribbon);   // bow
    lcd_fill_rect(x + w / 2 + 2, top - 4, 5, 4, ribbon);
}

/**
 * The tree. @p frame < 0: still. Otherwise (Christmas) the frame of the
 * animation: the lights change colour and the star twinkles.
 */
static void draw_tree(int frame)
{
    const int cx = 68;
    triangle(cx, 24, 40, 26, GREEN);
    triangle(cx, 46, 46, 38, GREEN);
    triangle(cx, 72, 56, 52, GREEN);
    lcd_fill_rect(cx - 8, 128, 17, GROUND_Y - 128, TRUNK);
    // Star: at Christmas it twinkles (small, big with rays, medium)
    int arm = frame < 0 || frame == 2 ? 8 : frame == 1 ? 11 : 6;
    lcd_fill_rect(cx - 2, 18 - arm, 5, 2 * arm + 1, STAR);
    lcd_fill_rect(cx - arm, 16, 2 * arm + 1, 5, STAR);
    if (frame == 1) {
        for (int d = 4; d <= 7; d++) {   // diagonal rays
            lcd_fill_rect(cx - d, 18 - d, 2, 2, STAR);
            lcd_fill_rect(cx + d - 1, 18 - d, 2, 2, STAR);
            lcd_fill_rect(cx - d, 18 + d - 1, 2, 2, STAR);
            lcd_fill_rect(cx + d - 1, 18 + d - 1, 2, 2, STAR);
        }
        lcd_fill_rect(cx - 1, 17, 3, 3, SNOW);
    }
    // Baubles; at Christmas the colours move on one place every frame
    static const uint16_t colors[] = {
        RGB565(255, 60, 60), RGB565(80, 160, 255), RGB565(255, 210, 0), RGB565(230, 120, 255),
    };
    static const struct { int8_t dx; uint8_t y; uint8_t color; } baubles[] = {
        { -10, 50, 0 }, { 12, 60, 1 }, { -20, 82, 2 }, { 8, 92, 0 },
        { 26, 112, 2 }, { -30, 116, 1 }, { -4, 118, 3 },
    };
    const int n_colors = sizeof(colors) / sizeof(colors[0]);
    for (int i = 0; i < sizeof(baubles) / sizeof(baubles[0]); i++) {
        uint16_t c = colors[(baubles[i].color + (frame < 0 ? 0 : frame)) % n_colors];
        lcd_fill_rect(cx + baubles[i].dx - 2, baubles[i].y - 2, 5, 5, c);
    }
    if (frame >= 0) {
        present(18, 22, 16, RGB565(200, 30, 40), STAR);
        present(96, 26, 20, RGB565(40, 90, 200), SNOW);
        present(124, 14, 11, RGB565(140, 60, 180), STAR);
    }
}

/**
 * Snowflakes, scattered differently every day, around the text. @p fall moves
 * them down that many pixels (wrapping at the ground), for the animation.
 */
static void draw_snow(unsigned seed, int fall, const line_t *lines, int n)
{
    uint32_t r = seed * 2654435761u + 1;
    for (int i = 0; i < 70; i++) {
        r = r * 1664525u + 1013904223u;
        int x = (r >> 8) % CANVAS_W;
        int y = ((r >> 20) + fall + (i & 1) * fall / 2) % GROUND_Y;   // near and far flakes
        int size = (r & 3) == 0 ? 3 : 2;
        if (!on_text(lines, n, x, y)) {
            lcd_fill_rect(x, y, size, size, SNOW);
        }
    }
}

esp_err_t idle_screen_show(const struct tm *local, int frame)
{
    static const char *const wday[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *const month[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    // Not lcd_canvas_init(): that blanks the panel first, which would flicker
    // between the frames of the animation
    esp_err_t ret = lcd_canvas_alloc();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "No memory for the idle screen");
        return ret;
    }

    int days = idle_screen_days_until_christmas(local);
    if (frame >= 0) {
        frame %= IDLE_SCREEN_FRAMES;
    }
    line_t lines[4];
    int n = 0;
    if (frame >= 0) {
        static const uint16_t merry[IDLE_SCREEN_FRAMES] = { ACCENT, RGB565(80, 220, 100), STAR };
        lines[n++] = (line_t){ .y = 24, .scale = 3, .color = merry[frame], .s = "Merry" };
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
    draw_snow(local->tm_year * 400 + local->tm_yday, frame < 0 ? 0 : frame * 6, lines, n);
    lcd_fill_rect(0, GROUND_Y, CANVAS_W, CANVAS_H - GROUND_Y, SNOW);
    draw_tree(frame);

    lines[n] = (line_t){ .y = GROUND_Y, .scale = 1, .color = GROUND_TEXT };
    snprintf(lines[n++].s, sizeof(lines[0].s), "%s %d %s %d", wday[local->tm_wday % 7], local->tm_mday,
             month[local->tm_mon % 12], local->tm_year + 1900);
    for (int i = 0; i < n; i++) {
        lcd_text(line_x(&lines[i]), lines[i].y, lines[i].s, lines[i].color, lines[i].scale);
    }

    lcd_canvas_show();
    lcd_canvas_deinit();
    // Wake the panel after the picture is in it, so nothing else shows first
    esp_lcd_panel_disp_sleep(panel_handle, false);
    BK_Light(IDLE_SCREEN_BACKLIGHT);
    if (frame < 0) {
        ESP_LOGI(TAG, "Countdown: %d day(s) until Christmas", days);
    } else if (frame == 0) {   // not every animation frame
        ESP_LOGI(TAG, "Merry Christmas!");
    }
    return ESP_OK;
}

esp_err_t idle_screen_show_text(const char *title, const char lines[3][41])
{
    esp_err_t ret = lcd_canvas_alloc();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "No memory for the network screen");
        return ret;
    }
    lcd_canvas_fill(SKY);
    lcd_text(12, 16, title, STAR, 2);
    for (int i = 0; i < 3; i++) {
        lcd_text(12, 66 + i * 26, lines[i], TEXT, 1);
    }
    lcd_canvas_show();
    lcd_canvas_deinit();
    esp_lcd_panel_disp_sleep(panel_handle, false);
    BK_Light(IDLE_SCREEN_BACKLIGHT);
    return ESP_OK;
}

void idle_screen_hide(void)
{
    BK_Light(0);
    esp_lcd_panel_disp_sleep(panel_handle, true);
}
