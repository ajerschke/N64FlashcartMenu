/**
 * @file browser_carousel.c
 * @brief Console-style file browser: a row of large cover tiles plus round shortcut buttons.
 * @ingroup view
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <libdragon.h>

#include "browser_carousel.h"
#include "../fonts.h"
#include "../path.h"
#include "../rom_info.h"
#include "../sound.h"
#include "../ui_components.h"
#include "../ui_components/constants.h"

#define TILE_BASE           (144)
#define TILE_FOCUSED        (172)
#define TILE_PITCH          (162)
#define TILE_H(w)           (((w) * 3) / 4)
#define ROW_X0              (40)
#define ROW_CENTER_Y        (180)
#define TITLE_Y             (86)
#define INFO_Y              (264)

#define SHORTCUT_SIZE       (48)
#define SHORTCUT_GAP        (22)
#define SHORTCUT_CENTER_Y   (334)

#define ART_WINDOW_BEFORE   (4)
#define ART_WINDOW_AFTER    (6)
#define ART_KEEP_BEFORE     (6)
#define ART_KEEP_AFTER      (9)

typedef struct {
    bool header_read;
    bool is_rom;
    bool art_tried;
    char code[4];
    char title[21];
    float fade;
    component_boxart_t *art;
} tile_info_t;

typedef struct {
    const char *label;
    menu_mode_t mode;
    color_t color;
    void (*icon)(int cx, int cy, color_t color);
} shortcut_t;

static tile_info_t *tiles = NULL;
static int tiles_count = 0;
static entry_t *tiles_list = NULL;
static char *tiles_directory = NULL;
static int loading_index = -1;

/* Damped springs drive every motion; they are integrated in real time, so the
 * animation speed does not depend on the frame rate. */
typedef struct {
    float x;
    float v;
} spring_t;

static bool anim_valid = false;
static spring_t spring_first;       // first visible slot (in tiles)
static spring_t spring_selected;    // focused tile (in tiles), drives the zoom
static spring_t spring_ring;        // focus ring pop (pixels of extra padding)
static spring_t spring_title;       // title slide (pixels)
static spring_t spring_bump;        // rubber band at the ends of the row (pixels)
static spring_t spring_shortcut;    // shortcut ring pop (pixels)
static float focus_flash = 0.0f;    // brief brightening of the focus ring
static float frame_dt = 1.0f / 60.0f;
static uint64_t last_frame_ticks = 0;
static int last_selected = -1;
static int last_shortcut = -1;
static int pending_bump = 0;

static uint64_t last_action_ticks = 0;
static uint64_t last_move_ticks = 0;
static uint64_t hold_start_ticks = 0;

static bool focus_shortcuts = false;
static int shortcut_selected = 0;

static void spring_step (spring_t *s, float target, float stiffness, float damping_ratio, float dt) {
    float c = 2.0f * damping_ratio * sqrtf(stiffness);
    while (dt > 0.0f) {
        float h = (dt > (1.0f / 240.0f)) ? (1.0f / 240.0f) : dt;
        float a = stiffness * (target - s->x) - c * s->v;
        s->v += a * h;
        s->x += s->v * h;
        dt -= h;
    }
}

static float seconds_between (uint64_t from, uint64_t to) {
    return (float) (to - from) / (float) TICKS_PER_SECOND;
}


/* ---------- small drawing helpers ---------- */

static void flat_mode_begin (color_t color) {
    rdpq_mode_push();
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
    rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
    rdpq_set_prim_color(color);
}

static void flat_mode_end (void) {
    rdpq_mode_pop();
}

static void tri (float ax, float ay, float bx, float by, float cx, float cy) {
    float a[2] = { ax, ay };
    float b[2] = { bx, by };
    float c[2] = { cx, cy };
    rdpq_triangle(&TRIFMT_FILL, a, b, c);
}

static void icon_clock (int cx, int cy, color_t c) {
    ui_components_rounded_outline_draw(cx - 11, cy - 11, cx + 11, cy + 11, 11, 2, c);
    ui_components_box_draw(cx - 1, cy - 7, cx + 1, cy + 1, c);
    ui_components_box_draw(cx - 1, cy - 1, cx + 6, cy + 1, c);
}

static void icon_star (int cx, int cy, color_t c) {
    flat_mode_begin(c);
    float ox[5], oy[5], ix[5], iy[5];
    for (int k = 0; k < 5; k++) {
        float a = -M_PI / 2.0f + k * (2.0f * M_PI / 5.0f);
        float b = a + M_PI / 5.0f;
        ox[k] = cx + cosf(a) * 12.0f; oy[k] = cy + 1 + sinf(a) * 12.0f;
        ix[k] = cx + cosf(b) * 5.0f;  iy[k] = cy + 1 + sinf(b) * 5.0f;
    }
    for (int k = 0; k < 5; k++) {
        int n = (k + 1) % 5;
        tri(cx, cy + 1, ox[k], oy[k], ix[k], iy[k]);
        tri(cx, cy + 1, ix[k], iy[k], ox[n], oy[n]);
    }
    flat_mode_end();
}

static void icon_pak (int cx, int cy, color_t c) {
    ui_components_rounded_outline_draw(cx - 10, cy - 8, cx + 10, cy + 10, 3, 2, c);
    ui_components_box_draw(cx - 6, cy - 12, cx + 6, cy - 8, c);
    ui_components_box_draw(cx - 5, cy + 1, cx - 1, cy + 3, c);
    ui_components_box_draw(cx + 1, cy + 1, cx + 5, cy + 3, c);
}

static void icon_calendar (int cx, int cy, color_t c) {
    ui_components_rounded_outline_draw(cx - 10, cy - 8, cx + 10, cy + 11, 3, 2, c);
    ui_components_box_draw(cx - 10, cy - 8, cx + 10, cy - 3, c);
    ui_components_box_draw(cx - 6, cy - 12, cx - 4, cy - 6, c);
    ui_components_box_draw(cx + 4, cy - 12, cx + 6, cy - 6, c);
    ui_components_box_draw(cx - 5, cy + 1, cx - 1, cy + 5, c);
}

static void icon_gear (int cx, int cy, color_t c) {
    for (int k = 0; k < 8; k++) {
        float a = k * (M_PI / 4.0f);
        int tx = cx + (int) roundf(cosf(a) * 10.0f);
        int ty = cy + (int) roundf(sinf(a) * 10.0f);
        ui_components_box_draw(tx - 2, ty - 2, tx + 2, ty + 2, c);
    }
    ui_components_rounded_outline_draw(cx - 8, cy - 8, cx + 8, cy + 8, 8, 3, c);
}

static void icon_info (int cx, int cy, color_t c) {
    ui_components_rounded_outline_draw(cx - 11, cy - 11, cx + 11, cy + 11, 11, 2, c);
    ui_components_box_draw(cx - 1, cy - 6, cx + 2, cy - 3, c);
    ui_components_box_draw(cx - 1, cy - 1, cx + 2, cy + 7, c);
}

static const shortcut_t shortcuts[] = {
    { "History",        MENU_MODE_HISTORY,           RGBA32(0x2F, 0x8F, 0xEF, 0xFF), icon_clock },
    { "Favorites",      MENU_MODE_FAVORITE,          RGBA32(0xE8, 0xA4, 0x00, 0xFF), icon_star },
    { "Controller Pak", MENU_MODE_CONTROLLER_PAKFS,  RGBA32(0x8A, 0x5C, 0xF0, 0xFF), icon_pak },
    { "Time (RTC)",     MENU_MODE_RTC,               RGBA32(0x1F, 0xA3, 0x5B, 0xFF), icon_calendar },
    { "Settings",       MENU_MODE_SETTINGS_EDITOR,   RGBA32(0x7A, 0x7F, 0x8C, 0xFF), icon_gear },
    { "Device info",    MENU_MODE_CREDITS,           RGBA32(0xE0, 0x4A, 0x5A, 0xFF), icon_info },
};
#define SHORTCUT_COUNT ((int) (sizeof(shortcuts) / sizeof(shortcuts[0])))


/* ---------- tile cache ---------- */

static void tile_free_art (int i) {
    if (tiles[i].art) {
        ui_components_boxart_free(tiles[i].art);
        tiles[i].art = NULL;
    }
    tiles[i].art_tried = false;
    tiles[i].fade = 0.0f;
    if (loading_index == i) {
        loading_index = -1;
    }
}

static void cache_flush (void) {
    for (int i = 0; i < tiles_count; i++) {
        if (tiles[i].art) {
            ui_components_boxart_free(tiles[i].art);
        }
    }
    free(tiles);
    tiles = NULL;
    tiles_count = 0;
    tiles_list = NULL;
    free(tiles_directory);
    tiles_directory = NULL;
    loading_index = -1;
}

static void cache_sync (menu_t *menu) {
    const char *dir = path_get(menu->browser.directory);
    bool same = tiles_directory && dir && strcmp(tiles_directory, dir) == 0 &&
                tiles_count == menu->browser.entries && tiles_list == menu->browser.list;
    if (same) {
        return;
    }
    cache_flush();
    anim_valid = false;
    if (menu->browser.entries <= 0) {
        return;
    }
    tiles = calloc(menu->browser.entries, sizeof(tile_info_t));
    if (!tiles) {
        return;
    }
    tiles_count = menu->browser.entries;
    tiles_list = menu->browser.list;
    tiles_directory = strdup(dir ? dir : "");
}

static bool read_rom_header (menu_t *menu, entry_t *entry, tile_info_t *t) {
    path_t *path = path_clone_push(menu->browser.directory, entry->name);
    FILE *f = fopen(path_get(path), "rb");
    path_free(path);
    if (!f) {
        return false;
    }
    uint8_t h[0x40];
    size_t n = fread(h, 1, sizeof(h), f);
    fclose(f);
    if (n < sizeof(h)) {
        return false;
    }
    uint32_t magic = ((uint32_t) h[0] << 24) | ((uint32_t) h[1] << 16) | ((uint32_t) h[2] << 8) | h[3];
    if (magic == 0x37804012) {          // byte-swapped (.v64)
        for (size_t i = 0; i < sizeof(h); i += 2) {
            uint8_t tmp = h[i]; h[i] = h[i + 1]; h[i + 1] = tmp;
        }
    } else if (magic == 0x40123780) {   // little-endian (.n64)
        for (size_t i = 0; i < sizeof(h); i += 4) {
            uint8_t a = h[i], b = h[i + 1];
            h[i] = h[i + 3]; h[i + 1] = h[i + 2]; h[i + 2] = b; h[i + 3] = a;
        }
    } else if (magic != 0x80371240) {
        return false;
    }
    memcpy(t->code, &h[0x3B], 4);
    memcpy(t->title, &h[0x20], 20);
    t->title[20] = '\0';
    return true;
}

static void cache_update (menu_t *menu) {
    if (!tiles) {
        return;
    }
    int sel = menu->browser.selected;

    // Finished decoding?
    if (loading_index >= 0) {
        tile_info_t *t = &tiles[loading_index];
        if (!t->art || !t->art->loading) {
            if (t->art && !t->art->image) {
                ui_components_boxart_free(t->art);
                t->art = NULL;
            }
            loading_index = -1;
        }
    }

    // Drop covers that scrolled far away.
    for (int i = 0; i < tiles_count; i++) {
        if (tiles[i].art && (i < sel - ART_KEEP_BEFORE || i > sel + ART_KEEP_AFTER)) {
            tile_free_art(i);
        }
    }

    if (loading_index >= 0) {
        return;
    }

    // Work on the nearest tile that still needs something (one step per frame).
    for (int d = 0; d <= ART_WINDOW_AFTER; d++) {
        int order[2] = { sel + d, sel - d };
        for (int k = 0; k < (d == 0 ? 1 : 2); k++) {
            int i = order[k];
            if (i < 0 || i >= tiles_count || (i < sel - ART_WINDOW_BEFORE)) {
                continue;
            }
            entry_t *entry = &menu->browser.list[i];
            if (entry->type != ENTRY_TYPE_ROM) {
                continue;
            }
            tile_info_t *t = &tiles[i];
            if (!t->header_read) {
                t->header_read = true;
                t->is_rom = read_rom_header(menu, entry, t);
                return;
            }
            if (t->is_rom && !t->art_tried) {
                t->art_tried = true;
                t->art = ui_components_boxart_init(menu->storage_prefix, t->code, t->title, IMAGE_BOXART_FRONT);
                if (t->art) {
                    loading_index = i;
                }
                return;
            }
        }
    }
}


/* ---------- tile drawing ---------- */

static uint32_t name_hash (const char *s) {
    uint32_t h = 5381;
    while (*s) {
        h = (h * 33) ^ (uint8_t) (*s++);
    }
    return h;
}

static color_t tile_color (const char *name, bool directory) {
    static const color_t palette[] = {
        RGBA32(0xE0, 0x45, 0x7B, 0xFF), RGBA32(0xEE, 0x7F, 0x22, 0xFF), RGBA32(0x2F, 0xA3, 0x6B, 0xFF),
        RGBA32(0x2F, 0x7F, 0xE0, 0xFF), RGBA32(0x7A, 0x52, 0xE0, 0xFF), RGBA32(0xD0, 0x98, 0x12, 0xFF),
        RGBA32(0x16, 0x9E, 0xA0, 0xFF), RGBA32(0xC8, 0x4B, 0x48, 0xFF),
    };
    if (directory) {
        return RGBA32(0x5B, 0x6B, 0x86, 0xFF);
    }
    return palette[name_hash(name) % (sizeof(palette) / sizeof(palette[0]))];
}

static color_t darken (color_t c, float k) {
    return RGBA32((uint8_t) (c.r * k), (uint8_t) (c.g * k), (uint8_t) (c.b * k), c.a);
}

void browser_carousel_clean_name (const char *raw, bool keep_extension, char *out, size_t size, char *region, size_t region_size) {
    // "Donkey Kong 64 (Europe) (En,Fr,De,Es) [!].z64" -> "Donkey Kong 64", region "EUR".
    static const struct { const char *tag; const char *code; } regions[] = {
        { "Europe", "EUR" }, { "USA", "USA" }, { "Japan", "JPN" }, { "World", "World" },
        { "Germany", "GER" }, { "France", "FRA" }, { "Spain", "SPA" }, { "Italy", "ITA" },
        { "Australia", "AUS" }, { "Brazil", "BRA" }, { "Korea", "KOR" }, { "China", "CHN" },
        { "Netherlands", "NED" }, { "Sweden", "SWE" }, { "Canada", "CAN" },
    };
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", raw);
    if (!keep_extension) {
        char *dot = strrchr(tmp, '.');
        if (dot && dot != tmp) {
            *dot = '\0';
        }
    }
    if (region && region_size) {
        region[0] = '\0';
    }

    size_t o = 0;
    int depth = 0;
    const char *group_start = NULL;
    for (const char *c = tmp; *c; c++) {
        if (*c == '(' || *c == '[') {
            if (depth == 0) {
                group_start = c + 1;
            }
            depth++;
            continue;
        }
        if ((*c == ')' || *c == ']') && depth > 0) {
            depth--;
            if (depth == 0 && group_start && region && region_size && region[0] == '\0') {
                size_t len = (size_t) (c - group_start);
                for (size_t r = 0; r < sizeof(regions) / sizeof(regions[0]); r++) {
                    size_t tl = strlen(regions[r].tag);
                    // match "Europe", "USA, Europe", ... (first listed region wins)
                    if (len >= tl && strncmp(group_start, regions[r].tag, tl) == 0) {
                        snprintf(region, region_size, "%s", regions[r].code);
                        break;
                    }
                }
            }
            continue;
        }
        if (depth == 0 && o + 1 < size) {
            out[o++] = *c;
        }
    }
    out[o] = '\0';

    // Trim trailing spaces, underscores and dashes left behind by removed tags.
    while (o > 0 && (out[o - 1] == ' ' || out[o - 1] == '_' || out[o - 1] == '-')) {
        out[--o] = '\0';
    }
    if (o == 0) {
        // Name consisted only of tags; fall back to the raw name.
        snprintf(out, size, "%s", tmp);
    }
}

static void display_name (const entry_t *entry, char *out, size_t size) {
    browser_carousel_clean_name(entry->name, entry->type == ENTRY_TYPE_DIR, out, size, NULL, 0);
}

static void mask_corners (int x0, int y0, int x1, int y1, int r, color_t bg) {
    // Paint the background colour outside the rounded corners of an image.
    for (int i = 0; i < r; i++) {
        float d = (float) r - (float) i - 0.5f;
        int dx = r - (int) (sqrtf((float) (r * r) - d * d) + 0.5f);
        if (dx <= 0) {
            continue;
        }
        ui_components_box_draw(x0, y0 + i, x0 + dx, y0 + i + 1, bg);
        ui_components_box_draw(x1 - dx, y0 + i, x1, y0 + i + 1, bg);
        ui_components_box_draw(x0, y1 - 1 - i, x0 + dx, y1 - i, bg);
        ui_components_box_draw(x1 - dx, y1 - 1 - i, x1, y1 - i, bg);
    }
}

static void draw_folder_glyph (int cx, int cy, int s) {
    color_t c = RGBA32(0xFF, 0xFF, 0xFF, 0xE0);
    int w = s, h = (s * 3) / 4;
    ui_components_rounded_box_draw(cx - w / 2, cy - h / 2 - s / 8, cx - w / 2 + w / 2 - 2, cy - h / 2 + 2, 3, c);
    ui_components_rounded_box_draw(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2, 4, c);
}

static void draw_generated_tile (const char *name, int type, int x, int y, int w, int hgt, int r);

static void cover_draw_alpha (const char *name, int type, surface_t *img, int x, int y, int w, int hgt, int r, float alpha) {
    const ui_theme_t *th = ui_theme();

    // Soft shadow under the tile.
    ui_components_rounded_box_draw(x + 1, y + 3, x + w + 1, y + hgt + 4, r, RGBA32(0x00, 0x00, 0x00, 0x28));

    bool has_image = img && img->width > 0 && img->height > 0;
    if (!has_image || alpha < 1.0f) {
        draw_generated_tile(name, type, x, y, w, hgt, r);
    }

    if (has_image && alpha > 0.0f) {
        int iw = img->width;
        int ih = img->height;
        // Cover-fill the tile, cropping the centre of the image.
        int cw = iw, ch = (iw * hgt) / w;
        if (ch > ih) { ch = ih; cw = (ih * w) / hgt; }
        float scale = (float) w / (float) cw;
        rdpq_mode_push();
            rdpq_set_mode_standard();
            rdpq_mode_filter(FILTER_BILINEAR);
            if (alpha < 1.0f) {
                // Fade the cover in over the generated tile.
                rdpq_mode_combiner(RDPQ_COMBINER_TEX_FLAT);
                rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
                rdpq_set_prim_color(RGBA32(0xFF, 0xFF, 0xFF, (uint8_t) (alpha * 255.0f)));
            }
            rdpq_tex_blit(img, x, y, &(rdpq_blitparms_t) {
                .s0 = (iw - cw) / 2,
                .t0 = (ih - ch) / 2,
                .width = cw,
                .height = ch,
                .scale_x = scale,
                .scale_y = scale,
                .filtering = true,
            });
        rdpq_mode_pop();
        mask_corners(x, y, x + w, y + hgt, r, th->background_empty);
    }
}

void browser_carousel_cover_draw (const char *name, int type, surface_t *img, int x, int y, int w, int hgt, int r) {
    cover_draw_alpha(name, type, img, x, y, w, hgt, r, 1.0f);
}

static void draw_generated_tile (const char *name, int type, int x, int y, int w, int hgt, int r) {
    bool dir = (type == ENTRY_TYPE_DIR);
    color_t base = tile_color(name, dir);
    ui_components_rounded_box_draw_gradient(x, y, x + w, y + hgt, r, base, darken(base, 0.62f), y + hgt);

    if (dir) {
        draw_folder_glyph(x + w / 2, y + hgt / 2 - 12, hgt / 3);
    } else if (type == ENTRY_TYPE_ROM) {
        // Cartridge silhouette.
        int cw = hgt / 3, ch = hgt / 4;
        int cx = x + w / 2, cy = y + hgt / 2 - 14;
        ui_components_rounded_box_draw(cx - cw / 2, cy - ch / 2, cx + cw / 2, cy + ch / 2, 4, RGBA32(0xFF, 0xFF, 0xFF, 0x50));
        ui_components_box_draw(cx - cw / 2 + 4, cy - ch / 2 + 4, cx + cw / 2 - 4, cy - ch / 2 + 8, RGBA32(0xFF, 0xFF, 0xFF, 0x60));
    }

    rdpq_text_printn(
        &(rdpq_textparms_t) {
            .style_id = STL_WHITE,
            .width = w - 16,
            .height = hgt - 12,
            .align = ALIGN_LEFT,
            .valign = VALIGN_BOTTOM,
            .wrap = WRAP_WORD,
        },
        FNT_DEFAULT, x + 8, y + 6, name, strlen(name)
    );
}

static color_t ring_color (void) {
    color_t c = ui_theme_focus_color();
    float k = focus_flash * 0.65f;
    return RGBA32(
        (uint8_t) (c.r + (0xFF - c.r) * k),
        (uint8_t) (c.g + (0xFF - c.g) * k),
        (uint8_t) (c.b + (0xFF - c.b) * k),
        0xFF
    );
}

static void draw_tile (menu_t *menu, int i, int x, int y, int size, bool focused) {
    entry_t *entry = &menu->browser.list[i];
    tile_info_t *t = tiles ? &tiles[i] : NULL;
    int hgt = TILE_H(size);
    int r = 12;
    surface_t *img = (t && t->art && !t->art->loading) ? t->art->image : NULL;
    float alpha = 1.0f;
    if (t) {
        if (img) {
            t->fade += frame_dt * 4.0f;
            if (t->fade > 1.0f) t->fade = 1.0f;
            alpha = t->fade;
        } else {
            t->fade = 0.0f;
        }
    }

    char name[128];
    display_name(entry, name, sizeof(name));
    cover_draw_alpha(name, entry->type, img, x, y, size, hgt, r, alpha);

    if (focused) {
        int pad = 6 + (int) roundf(spring_ring.x);
        if (pad < 3) pad = 3;
        ui_components_rounded_outline_draw(x - pad, y - pad, x + size + pad, y + hgt + pad, r + pad, 3, ring_color());
    }
}


/* ---------- public API ---------- */

bool browser_carousel_active (void) {
    ui_theme_id_t id = ui_theme_get_id();
    return id == UI_THEME_CONSOLE_LIGHT || id == UI_THEME_CONSOLE_DARK;
}

void browser_carousel_suspend (void) {
    if (loading_index >= 0 && tiles) {
        tile_free_art(loading_index);
    }
    loading_index = -1;
    if (!is_memory_expanded()) {
        // Give the memory back to the next view on a Jumper Pak console.
        cache_flush();
    }
}

bool browser_carousel_process (menu_t *menu) {
    if (!browser_carousel_active()) {
        return false;
    }

    if (focus_shortcuts) {
        if (menu->actions.go_left && shortcut_selected > 0) {
            shortcut_selected--;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_right && shortcut_selected < SHORTCUT_COUNT - 1) {
            shortcut_selected++;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_up || menu->actions.back) {
            focus_shortcuts = false;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.enter) {
            menu->next_mode = shortcuts[shortcut_selected].mode;
            sound_play_effect(SFX_ENTER);
        }
        menu->actions.go_left = false;
        menu->actions.go_right = false;
        menu->actions.go_up = false;
        menu->actions.go_down = false;
        menu->actions.enter = false;
        menu->actions.back = false;
        return false;
    }

    if (menu->actions.go_down && !menu->actions.go_left && !menu->actions.go_right) {
        focus_shortcuts = true;
        menu->actions.go_down = false;
        sound_play_effect(SFX_CURSOR);
        return true;
    }

    bool left = menu->actions.go_left;
    bool right = menu->actions.go_right;

    if (left || right) {
        // Comfortable hold-to-scroll speed independent of the frame rate:
        // first repeat after 0.35 s, then ~9 tiles/s, ~16 tiles/s after holding for a while.
        uint64_t now = get_ticks();
        bool fresh = seconds_between(last_action_ticks, now) > 0.3f;
        last_action_ticks = now;
        bool allow;
        if (fresh) {
            hold_start_ticks = now;
            allow = true;
        } else {
            float held = seconds_between(hold_start_ticks, now);
            float interval = (held > 1.5f) ? 0.06f : 0.11f;
            allow = (held > 0.35f) && (seconds_between(last_move_ticks, now) >= interval);
        }
        if (allow) {
            last_move_ticks = now;
            int entries = menu->browser.entries;
            int sel = menu->browser.selected;
            if (!menu->settings.wrap_file_list_scrolling && !menu->actions.go_fast) {
                if (left && sel <= 0) pending_bump = -1;
                if (right && sel >= entries - 1) pending_bump = 1;
            }
        } else {
            left = false;
            right = false;
        }
    }

    menu->actions.go_up = left;
    menu->actions.go_down = right;
    menu->actions.go_left = false;
    menu->actions.go_right = false;
    return false;
}

void browser_carousel_draw (menu_t *menu) {
    const ui_theme_t *th = ui_theme();
    cache_sync(menu);
    cache_update(menu);

    uint64_t now = get_ticks();
    frame_dt = last_frame_ticks ? seconds_between(last_frame_ticks, now) : (1.0f / 60.0f);
    if (frame_dt > 0.05f) frame_dt = 0.05f;     // e.g. after returning from another screen
    if (frame_dt < 0.0f) frame_dt = 0.0f;
    last_frame_ticks = now;

    int entries = menu->browser.entries;
    int sel = menu->browser.selected;
    if (sel < 0) sel = 0;

    // Top bar: current folder on the left, clock on the right.
    char *dir = path_get(menu->browser.directory);
    rdpq_text_printn(
        &(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 380, .height = 20, .wrap = WRAP_ELLIPSES },
        FNT_DEFAULT, ROW_X0, 30, dir, strlen(dir)
    );
    if (menu->current_time >= 0) {
        char clock[48];
        struct tm *tm = localtime(&menu->current_time);
        strftime(clock, sizeof(clock), "%a %d %b   %H:%M", tm);
        rdpq_text_printn(
            &(rdpq_textparms_t) { .style_id = STL_DEFAULT, .width = DISPLAY_WIDTH - (ROW_X0 * 2), .height = 20, .align = ALIGN_RIGHT, .wrap = WRAP_NONE },
            FNT_DEFAULT, ROW_X0, 30, clock, strlen(clock)
        );
    }

    if (entries <= 0) {
        rdpq_text_print(
            &(rdpq_textparms_t) { .style_id = STL_GRAY, .width = DISPLAY_WIDTH, .height = 40, .align = ALIGN_CENTER, .valign = VALIGN_CENTER },
            FNT_DEFAULT, 0, ROW_CENTER_Y - 20, "This folder is empty"
        );
    } else {
        // Keep the focused tile in the second slot while scrolling (like a console home screen).
        int visible = 3;
        float first_target = (float) sel - 1.0f;
        float first_max = (float) (entries - visible);
        if (first_target > first_max) first_target = first_max;
        if (first_target < 0.0f) first_target = 0.0f;
        if (!anim_valid || fabsf(spring_first.x - first_target) > 8.0f || fabsf(spring_selected.x - sel) > 8.0f) {
            spring_first = (spring_t) { first_target, 0.0f };
            spring_selected = (spring_t) { (float) sel, 0.0f };
            spring_ring = (spring_t) { 0.0f, 0.0f };
            spring_title = (spring_t) { 0.0f, 0.0f };
            spring_bump = (spring_t) { 0.0f, 0.0f };
            last_selected = sel;
            anim_valid = true;
        }
        if (sel != last_selected) {
            int dir = (sel > last_selected) ? 1 : -1;
            spring_ring.x = 9.0f;
            spring_ring.v = 0.0f;
            spring_title.x = 26.0f * dir;
            spring_title.v = 0.0f;
            focus_flash = 1.0f;
            last_selected = sel;
        }
        if (pending_bump != 0) {
            spring_bump.v += -420.0f * pending_bump;
            pending_bump = 0;
        }
        spring_step(&spring_first, first_target, 210.0f, 0.82f, frame_dt);
        spring_step(&spring_selected, (float) sel, 260.0f, 0.68f, frame_dt);
        spring_step(&spring_ring, 0.0f, 300.0f, 0.42f, frame_dt);
        spring_step(&spring_title, 0.0f, 260.0f, 0.85f, frame_dt);
        spring_step(&spring_bump, 0.0f, 320.0f, 0.5f, frame_dt);
        focus_flash -= frame_dt * 3.0f;
        if (focus_flash < 0.0f) focus_flash = 0.0f;
        float anim_first = spring_first.x;
        float anim_selected = spring_selected.x;
        float bump = spring_bump.x;

        int start = (int) floorf(anim_first) - 1;
        if (start < 0) start = 0;
        int end = start + visible + 3;
        if (end > entries) end = entries;

        int focused_x = ROW_X0;
        int focused_y = ROW_CENTER_Y - TILE_H(TILE_FOCUSED) / 2;
        int focused_size = TILE_FOCUSED;
        for (int i = start; i < end; i++) {
            float slot_x = ROW_X0 + ((float) i - anim_first) * TILE_PITCH + bump;
            float near = 1.0f - fabsf((float) i - anim_selected);
            if (near < 0.0f) near = 0.0f;
            int size = (int) (TILE_BASE + (TILE_FOCUSED - TILE_BASE) * near);
            int x = (int) (slot_x + (TILE_BASE - size) / 2.0f);
            int y = ROW_CENTER_Y - TILE_H(size) / 2 - (int) roundf(4.0f * near);
            if (x > DISPLAY_WIDTH || x + size < 0) {
                continue;
            }
            if (i == sel) {
                focused_x = x;
                focused_y = y;
                focused_size = size;
                continue; // draw last so it sits on top
            }
            draw_tile(menu, i, x, y, size, false);
        }
        if (sel >= 0 && sel < entries) {
            draw_tile(menu, sel, focused_x, focused_y, focused_size, !focus_shortcuts);
        }

        // Title of the focused entry above the row.
        char name[160];
        display_name(&menu->browser.list[sel], name, sizeof(name));
        int title_x = focused_x + (int) roundf(spring_title.x);
        if (title_x < ROW_X0) title_x = ROW_X0;
        if (title_x > DISPLAY_WIDTH - ROW_X0 - 40) title_x = DISPLAY_WIDTH - ROW_X0 - 40;
        rdpq_text_printn(
            &(rdpq_textparms_t) { .style_id = STL_BLUE, .width = DISPLAY_WIDTH - ROW_X0 - title_x, .height = 20, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, title_x, TITLE_Y, name, strlen(name)
        );

        // Info line under the row.
        entry_t *entry = &menu->browser.list[sel];
        char info[96];
        tile_info_t *t = tiles ? &tiles[sel] : NULL;
        if (entry->type == ENTRY_TYPE_DIR) {
            snprintf(info, sizeof(info), "Folder");
        } else if (entry->type == ENTRY_TYPE_ROM && t && t->is_rom) {
            char clean[160], region[16];
            browser_carousel_clean_name(entry->name, false, clean, sizeof(clean), region, sizeof(region));
            char size_text[24];
            if (entry->size >= 1024 * 1024) {
                snprintf(size_text, sizeof(size_text), "%lld MB", (long long) (entry->size / (1024 * 1024)));
            } else {
                snprintf(size_text, sizeof(size_text), "%lld kB", (long long) (entry->size / 1024));
            }
            if (region[0]) {
                snprintf(info, sizeof(info), "N64 game  |  %s  |  %.4s  |  %s", region, t->code, size_text);
            } else {
                snprintf(info, sizeof(info), "N64 game  |  %.4s  |  %s", t->code, size_text);
            }
        } else {
            snprintf(info, sizeof(info), "%lld kB", (long long) (entry->size / 1024));
        }
        rdpq_text_printn(
            &(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 400, .height = 20, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, ROW_X0, INFO_Y, info, strlen(info)
        );
        char position[32];
        snprintf(position, sizeof(position), "%d / %d", sel + 1, entries);
        rdpq_text_printn(
            &(rdpq_textparms_t) { .style_id = STL_GRAY, .width = DISPLAY_WIDTH - (ROW_X0 * 2), .height = 20, .align = ALIGN_RIGHT, .wrap = WRAP_NONE },
            FNT_DEFAULT, ROW_X0, INFO_Y, position, strlen(position)
        );
    }

    // Round shortcut buttons.
    if (shortcut_selected != last_shortcut || !focus_shortcuts) {
        if (focus_shortcuts) {
            spring_shortcut.x = 8.0f;
            spring_shortcut.v = 0.0f;
        }
        last_shortcut = focus_shortcuts ? shortcut_selected : -1;
    }
    spring_step(&spring_shortcut, 0.0f, 300.0f, 0.42f, frame_dt);
    int total = SHORTCUT_COUNT * SHORTCUT_SIZE + (SHORTCUT_COUNT - 1) * SHORTCUT_GAP;
    int bx = (DISPLAY_WIDTH - total) / 2;
    for (int i = 0; i < SHORTCUT_COUNT; i++) {
        int x0 = bx + i * (SHORTCUT_SIZE + SHORTCUT_GAP);
        int y0 = SHORTCUT_CENTER_Y - SHORTCUT_SIZE / 2;
        bool f = focus_shortcuts && (i == shortcut_selected);
        int grow = f ? 3 : 0;
        ui_components_rounded_box_draw(x0 + 1 - grow, y0 + 3 - grow, x0 + SHORTCUT_SIZE + 1 + grow, y0 + SHORTCUT_SIZE + 3 + grow, SHORTCUT_SIZE / 2 + grow, RGBA32(0x00, 0x00, 0x00, 0x24));
        ui_components_rounded_box_draw(x0 - grow, y0 - grow, x0 + SHORTCUT_SIZE + grow, y0 + SHORTCUT_SIZE + grow, SHORTCUT_SIZE / 2 + grow, th->panel_top);
        shortcuts[i].icon(x0 + SHORTCUT_SIZE / 2, y0 + SHORTCUT_SIZE / 2, shortcuts[i].color);
        if (f) {
            int pad = 8 + (int) roundf(spring_shortcut.x);
            ui_components_rounded_outline_draw(x0 - pad, y0 - pad, x0 + SHORTCUT_SIZE + pad, y0 + SHORTCUT_SIZE + pad, SHORTCUT_SIZE / 2 + pad, 3, ui_theme_focus_color());
            rdpq_text_print(
                &(rdpq_textparms_t) { .style_id = STL_DEFAULT, .width = 200, .height = 20, .align = ALIGN_CENTER, .wrap = WRAP_NONE },
                FNT_DEFAULT, x0 + SHORTCUT_SIZE / 2 - 100, y0 + SHORTCUT_SIZE + 12, shortcuts[i].label
            );
        }
    }

    // Footer.
    ui_components_box_draw(ROW_X0, LAYOUT_ACTIONS_SEPARATOR_Y + 1, DISPLAY_WIDTH - ROW_X0, LAYOUT_ACTIONS_SEPARATOR_Y + 2, th->separator);

    const char *action = "A: Open";
    if (!focus_shortcuts && entries > 0) {
        switch (menu->browser.list[sel].type) {
            case ENTRY_TYPE_ROM: action = "A: Start"; break;
            case ENTRY_TYPE_DISK: action = "A: Load"; break;
            case ENTRY_TYPE_DIR: action = "A: Open"; break;
            default: action = "A: Show"; break;
        }
    }
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
        "%s\n^%02XB: Back^00", action,
        (focus_shortcuts || !path_is_root(menu->browser.directory)) ? STL_DEFAULT : STL_GRAY);
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
        focus_shortcuts ? "◀ ▶ Shortcuts\n▲ Games" : "◀ ▶ Browse  C: Fast\n▼ Shortcuts");
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP,
        "Start: Menu\nR: Options");
}
