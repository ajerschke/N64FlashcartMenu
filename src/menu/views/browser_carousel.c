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
#include "../i18n.h"
#include "../bookkeeping.h"
#include "../ini_parser.h"
#include "utils/fs.h"
#include <ctype.h>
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
    bool has_accent;
    color_t accent;
    component_boxart_t *art;
} tile_info_t;

typedef struct {
    const char *label;
    menu_mode_t mode;
    color_t color;
    void (*icon)(int cx, int cy, color_t color);
} shortcut_t;

typedef struct {
    float x;
    float v;
} spring_t;

/* Entries that only differ by their tags ("(Europe)", "(USA)", "(Rev 1)" ...) and sit next to
 * each other in the sorted list form one group and are shown as a single tile. */
static int *group_first = NULL;     // first entry index of each group
static int *group_count = NULL;     // number of entries in each group
static int *entry_group = NULL;     // group index of each entry
static int group_total = 0;

/* tr("Continue") tile: the most recently played game, shown first in the row. */
/* Recently played games, newest first, shown before the library (like a console home
 * screen). "continue_*" refer to the focused one; index 0 is the last played game. */
#define RECENT_MAX  (HISTORY_COUNT)
static int recent_count = 0;
static int recent_sel = 0;
static int recent_hist[RECENT_MAX];              // history slot of each recent game
static entry_t recent_entries[RECENT_MAX];       // name/type for drawing only
static char recent_names[RECENT_MAX][256];
static bool continue_focus = false;
static bool continue_first_open = true;
#define continue_avail  (recent_count > 0)
#define continue_entry  (recent_entries[recent_sel])
#define continue_name   (recent_names[recent_sel])

/* Filters: search text and minimum number of players. They are applied when the groups
 * are built, so the rest of the browser only ever sees the matching games. */
static char filter_query[24] = "";
static int filter_players = 0;          // 0 = off, else minimum players
static int filter_version = 0;          // bumped whenever a filter changes
static int tiles_filter_version = -1;
static signed char *entry_players = NULL;   // players per entry (-1 = unknown), per directory
static int entry_players_count = 0;
static bool players_pending = false;    // compute players on the next frame (after a "please wait" frame)
static int players_wanted = 0;

static bool keyboard_open = false;
static int keyboard_sel = 0;
static char keyboard_text[24] = "";

static bool party_menu_open = false;
static int party_sel = 0;

static bool picker_open = false;    // version picker for a group
static int picker_selected = 0;
static spring_t picker_anim;


static char jump_letter = 0;        // letter shown while jumping with the C buttons
static float jump_time = 0.0f;

static char toast_text[64];
static float toast_time = 0.0f;

static float idle_time = 0.0f;      // seconds without input
static bool saver_active = false;
static float saver_time = 0.0f;

static tile_info_t *tiles = NULL;
static tile_info_t recent_tiles[RECENT_MAX];
#define continue_tile   (recent_tiles[recent_sel])
static int tiles_count = 0;      // one tile per group
static int tiles_entries = 0;    // browser entries the groups were built from
static entry_t *tiles_list = NULL;
static char *tiles_directory = NULL;
static int loading_index = -1;

/* Damped springs drive every motion; they are integrated in real time, so the
 * animation speed does not depend on the frame rate. */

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

static void star_shape (float cx, float cy, float ro, float ri, color_t c) {
    flat_mode_begin(c);
    float ox[5], oy[5], ix[5], iy[5];
    for (int k = 0; k < 5; k++) {
        float a = -M_PI / 2.0f + k * (2.0f * M_PI / 5.0f);
        float b = a + M_PI / 5.0f;
        ox[k] = cx + cosf(a) * ro; oy[k] = cy + sinf(a) * ro;
        ix[k] = cx + cosf(b) * ri; iy[k] = cy + sinf(b) * ri;
    }
    for (int k = 0; k < 5; k++) {
        int n = (k + 1) % 5;
        tri(cx, cy, ox[k], oy[k], ix[k], iy[k]);
        tri(cx, cy, ix[k], iy[k], ox[n], oy[n]);
    }
    flat_mode_end();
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

static void icon_search (int cx, int cy, color_t c) {
    ui_components_rounded_outline_draw(cx - 9, cy - 9, cx + 5, cy + 5, 7, 2, c);
    for (int i = 0; i < 6; i++) {
        ui_components_box_draw(cx + 3 + i, cy + 3 + i, cx + 6 + i, cy + 6 + i, c);
    }
}

static void icon_players (int cx, int cy, color_t c) {
    ui_components_rounded_box_draw(cx - 10, cy - 8, cx - 2, cy, 4, c);
    ui_components_rounded_box_draw(cx - 13, cy + 2, cx + 1, cy + 10, 4, c);
    ui_components_rounded_box_draw(cx + 2, cy - 8, cx + 10, cy, 4, c);
    ui_components_rounded_box_draw(cx - 1, cy + 2, cx + 13, cy + 10, 4, c);
}

static void icon_info (int cx, int cy, color_t c) {
    ui_components_rounded_outline_draw(cx - 11, cy - 11, cx + 11, cy + 11, 11, 2, c);
    ui_components_box_draw(cx - 1, cy - 6, cx + 2, cy - 3, c);
    ui_components_box_draw(cx - 1, cy - 1, cx + 2, cy + 7, c);
}

#define SHORTCUT_SEARCH   ((menu_mode_t) -1)
#define SHORTCUT_PLAYERS  ((menu_mode_t) -2)

static const shortcut_t shortcuts[] = {
    { "Search",         SHORTCUT_SEARCH,             RGBA32(0x16, 0x9E, 0xA0, 0xFF), icon_search },
    { "Players",        SHORTCUT_PLAYERS,            RGBA32(0xEE, 0x7F, 0x22, 0xFF), icon_players },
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
    tiles_entries = 0;
    tiles_list = NULL;
    free(tiles_directory);
    tiles_directory = NULL;
    loading_index = -1;
    free(group_first);
    free(group_count);
    free(entry_group);
    group_first = NULL;
    group_count = NULL;
    entry_group = NULL;
    group_total = 0;
    picker_open = false;
}

static bool same_game (const entry_t *a, const entry_t *b) {
    if (a->type != ENTRY_TYPE_ROM || b->type != ENTRY_TYPE_ROM) {
        return false;
    }
    char na[160], nb[160];
    browser_carousel_clean_name(a->name, false, na, sizeof(na), NULL, 0);
    browser_carousel_clean_name(b->name, false, nb, sizeof(nb), NULL, 0);
    return strcasecmp(na, nb) == 0;
}

static void continue_refresh (menu_t *menu);

static bool groups_build (menu_t *menu) {
    int n = menu->browser.entries;
    group_first = malloc(sizeof(int) * n);
    group_count = malloc(sizeof(int) * n);
    entry_group = malloc(sizeof(int) * n);
    if (!group_first || !group_count || !entry_group) {
        return false;
    }
    group_total = 0;
    for (int i = 0; i < n; i++) {
        if (i > 0 && same_game(&menu->browser.list[group_first[group_total - 1]], &menu->browser.list[i])) {
            group_count[group_total - 1]++;
        } else {
            group_first[group_total] = i;
            group_count[group_total] = 1;
            group_total++;
        }
        entry_group[i] = group_total - 1;
    }

    if (filter_query[0] == '\0' && filter_players == 0) {
        return true;
    }
    // Keep only the groups that match the active filters.
    int kept = 0;
    for (int g = 0; g < group_total; g++) {
        bool match = true;
        entry_t *e = &menu->browser.list[group_first[g]];
        if (filter_query[0]) {
            char name[160];
            browser_carousel_clean_name(e->name, e->type == ENTRY_TYPE_DIR, name, sizeof(name), NULL, 0);
            for (char *c = name; *c; c++) *c = (char) toupper((unsigned char) *c);
            match = strstr(name, filter_query) != NULL;
        }
        if (match && filter_players > 0) {
            int best = -1;
            for (int k = 0; k < group_count[g]; k++) {
                int idx = group_first[g] + k;
                if (entry_players && idx < entry_players_count && entry_players[idx] > best) {
                    best = entry_players[idx];
                }
            }
            match = (e->type == ENTRY_TYPE_ROM) && best >= filter_players;
        }
        for (int k = 0; k < group_count[g]; k++) {
            entry_group[group_first[g] + k] = match ? kept : -1;
        }
        if (match) {
            group_first[kept] = group_first[g];
            group_count[kept] = group_count[g];
            kept++;
        }
    }
    group_total = kept;
    return true;
}

static bool filter_active (void) {
    return filter_query[0] != '\0' || filter_players > 0;
}

static int current_group (menu_t *menu) {
    int sel = menu->browser.selected;
    if (!entry_group || sel < 0 || sel >= menu->browser.entries || entry_group[sel] < 0) {
        return 0;
    }
    return entry_group[sel];
}

static entry_t *group_entry (menu_t *menu, int g) {
    return &menu->browser.list[group_first[g]];
}

static void cache_sync (menu_t *menu) {
    const char *dir = path_get(menu->browser.directory);
    bool same = tiles_directory && dir && strcmp(tiles_directory, dir) == 0 &&
                tiles_entries == menu->browser.entries && tiles_list == menu->browser.list &&
                tiles_filter_version == filter_version;
    if (same) {
        return;
    }
    bool same_dir = tiles_directory && dir && strcmp(tiles_directory, dir) == 0 &&
                    tiles_entries == menu->browser.entries && tiles_list == menu->browser.list;
    if (!same_dir) {
        // Another folder: filters and the players cache belong to the old one.
        filter_query[0] = '\0';
        filter_players = 0;
        free(entry_players);
        entry_players = NULL;
        entry_players_count = 0;
    }
    cache_flush();
    tiles_filter_version = filter_version;
    anim_valid = false;
    if (menu->browser.entries <= 0) {
        return;
    }
    if (!groups_build(menu)) {
        cache_flush();
        return;
    }
    tiles = calloc(group_total > 0 ? group_total : 1, sizeof(tile_info_t));
    if (!tiles) {
        cache_flush();
        return;
    }
    tiles_count = group_total;
    tiles_entries = menu->browser.entries;
    if (group_total > 0 && (menu->browser.selected < 0 || menu->browser.selected >= menu->browser.entries ||
                            entry_group[menu->browser.selected] < 0)) {
        menu->browser.selected = group_first[0];
        menu->browser.entry = &menu->browser.list[group_first[0]];
    }
    continue_refresh(menu);
    if (continue_first_open) {
        // Open the menu with the last played game focused, like a console home screen.
        continue_first_open = false;
        continue_focus = continue_avail;
        recent_sel = 0;
    }
    tiles_list = menu->browser.list;
    tiles_directory = strdup(dir ? dir : "");
}

static bool read_rom_header_file (const char *file, tile_info_t *t) {
    FILE *f = fopen(file, "rb");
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

static bool read_rom_header (menu_t *menu, entry_t *entry, tile_info_t *t) {
    path_t *path = path_clone_push(menu->browser.directory, entry->name);
    bool ok = read_rom_header_file(path_get(path), t);
    path_free(path);
    return ok;
}

static void continue_refresh (menu_t *menu) {
    for (int k = 0; k < RECENT_MAX; k++) {
        if (recent_tiles[k].art) {
            ui_components_boxart_free(recent_tiles[k].art);
        }
    }
    memset(recent_tiles, 0, sizeof(recent_tiles));
    recent_count = 0;
    int wanted = menu->settings.recent_games;
    if (wanted > RECENT_MAX) wanted = RECENT_MAX;
    for (int h = 0; h < HISTORY_COUNT && recent_count < wanted; h++) {
        bookkeeping_item_t *item = &menu->bookkeeping.history_items[h];
        if (item->bookkeeping_type != BOOKKEEPING_TYPE_ROM || !path_has_value(item->primary_path)) {
            continue;
        }
        int k = recent_count;
        const char *full = path_get(item->primary_path);
        const char *slash = strrchr(full, '/');
        snprintf(recent_names[k], sizeof(recent_names[k]), "%s", slash ? slash + 1 : full);
        recent_entries[k] = (entry_t) { .name = recent_names[k], .type = ENTRY_TYPE_ROM };
        recent_tiles[k].header_read = true;
        recent_tiles[k].is_rom = read_rom_header_file(full, &recent_tiles[k]);
        if (!recent_tiles[k].is_rom) {
            continue;   // file moved or deleted
        }
        recent_hist[k] = h;
        recent_count++;
    }
    if (recent_sel >= recent_count) {
        recent_sel = 0;
    }
    if (!continue_avail) {
        continue_focus = false;
    }
}

static color_t cover_accent (surface_t *img) {
    // Average a coarse grid of the cover and push it to a lively but not glaring colour.
    if (!img || img->width < 2 || img->height < 2 || (surface_get_format(img) != FMT_RGBA16)) {
        return RGBA32(0x4C, 0x7C, 0xE0, 0xFF);
    }
    uint32_t r = 0, g = 0, b = 0, n = 0;
    for (int sy = 1; sy < 8; sy++) {
        for (int sx = 1; sx < 8; sx++) {
            int x = (img->width * sx) / 8;
            int y = (img->height * sy) / 8;
            uint16_t px = ((uint16_t *) img->buffer)[y * (img->stride / 2) + x];
            color_t c = color_from_packed16(px);
            r += c.r; g += c.g; b += c.b; n++;
        }
    }
    float fr = r / (float) n, fg = g / (float) n, fb = b / (float) n;
    float mx = fmaxf(fr, fmaxf(fg, fb));
    float mn = fminf(fr, fminf(fg, fb));
    // Increase saturation and normalise brightness.
    float k = 1.6f;
    fr = mn + (fr - mn) * k; fg = mn + (fg - mn) * k; fb = mn + (fb - mn) * k;
    mx = fmaxf(fr, fmaxf(fg, fb));
    float scale = (mx > 1.0f) ? (210.0f / mx) : 1.0f;
    fr = fminf(255.0f, fr * scale); fg = fminf(255.0f, fg * scale); fb = fminf(255.0f, fb * scale);
    return RGBA32((uint8_t) fr, (uint8_t) fg, (uint8_t) fb, 0xFF);
}

static void cache_update (menu_t *menu) {
    if (!tiles) {
        return;
    }
    int sel = current_group(menu);

    // Finished decoding?
    if (loading_index >= 0) {
        tile_info_t *t = &tiles[loading_index];
        if (!t->art || !t->art->loading) {
            if (t->art && !t->art->image) {
                ui_components_boxart_free(t->art);
                t->art = NULL;
            }
            if (t->art && t->art->image && !t->has_accent) {
                t->accent = cover_accent(t->art->image);
                t->has_accent = true;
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

    if (loading_index <= -2) {
        tile_info_t *rt = &recent_tiles[-2 - loading_index];
        if (!rt->art || !rt->art->loading) {
            if (rt->art && !rt->art->image) {
                ui_components_boxart_free(rt->art);
                rt->art = NULL;
            }
            if (rt->art && rt->art->image && !rt->has_accent) {
                rt->accent = cover_accent(rt->art->image);
                rt->has_accent = true;
            }
            loading_index = -1;
        }
    }

    if (loading_index != -1) {
        return;
    }

    if (continue_avail && (continue_focus || sel < 4)) {
        // Recent games first, starting with the focused one.
        for (int n = 0; n < recent_count; n++) {
            int k = (recent_sel + n) % recent_count;
            tile_info_t *rt = &recent_tiles[k];
            if (rt->art_tried) {
                continue;
            }
            rt->art_tried = true;
            rt->art = ui_components_boxart_init(menu->storage_prefix, rt->code, rt->title, IMAGE_BOXART_FRONT);
            if (rt->art) {
                loading_index = -2 - k;
            }
            return;
        }
    }

    // Work on the nearest tile that still needs something (one step per frame).
    for (int d = 0; d <= ART_WINDOW_AFTER; d++) {
        int order[2] = { sel + d, sel - d };
        for (int k = 0; k < (d == 0 ? 1 : 2); k++) {
            int i = order[k];
            if (i < 0 || i >= tiles_count || (i < sel - ART_WINDOW_BEFORE)) {
                continue;
            }
            entry_t *entry = group_entry(menu, i);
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

static const char *path_tail (const char *p) {
    const char *c = strstr(p, ":/");
    return c ? c + 1 : p;
}

static bool entry_is_favorite (menu_t *menu, const entry_t *entry) {
    path_t *path = path_clone_push(menu->browser.directory, (char *) entry->name);
    const char *mine = path_tail(path_get(path));
    bool found = false;
    for (int i = 0; i < FAVORITES_COUNT && !found; i++) {
        bookkeeping_item_t *item = &menu->bookkeeping.favorite_items[i];
        if (item->bookkeeping_type != BOOKKEEPING_TYPE_EMPTY && path_has_value(item->primary_path)) {
            found = strcmp(path_tail(path_get(item->primary_path)), mine) == 0;
        }
    }
    path_free(path);
    return found;
}

static bool group_is_favorite (menu_t *menu, int g) {
    for (int k = 0; k < group_count[g]; k++) {
        if (entry_is_favorite(menu, &menu->browser.list[group_first[g] + k])) {
            return true;
        }
    }
    return false;
}

static void show_toast (const char *text) {
    snprintf(toast_text, sizeof(toast_text), "%s", text);
    toast_time = 1.6f;
}

static void toggle_favorite (menu_t *menu, int g) {
    entry_t *rep = group_entry(menu, g);
    if (rep->type != ENTRY_TYPE_ROM) {
        return;
    }
    bool removed = false;
    for (int k = 0; k < group_count[g]; k++) {
        entry_t *e = &menu->browser.list[group_first[g] + k];
        path_t *path = path_clone_push(menu->browser.directory, e->name);
        const char *mine = path_tail(path_get(path));
        for (int i = FAVORITES_COUNT - 1; i >= 0; i--) {
            bookkeeping_item_t *item = &menu->bookkeeping.favorite_items[i];
            if (item->bookkeeping_type != BOOKKEEPING_TYPE_EMPTY && path_has_value(item->primary_path) &&
                strcmp(path_tail(path_get(item->primary_path)), mine) == 0) {
                bookkeeping_favorite_remove(&menu->bookkeeping, i);
                removed = true;
            }
        }
        path_free(path);
    }
    if (removed) {
        show_toast(tr("Removed from favorites"));
    } else {
        path_t *path = path_clone_push(menu->browser.directory, rep->name);
        bookkeeping_favorite_add(&menu->bookkeeping, path, NULL, BOOKKEEPING_TYPE_ROM);
        path_free(path);
        show_toast(tr("Added to favorites"));
    }
}

static bool glow_active = false;     // showcase ambient glow behind the content
static float glow_r = 0, glow_g = 0, glow_b = 0;

static color_t background_at (int y, color_t bg) {
    // Colour of the screen background at line y (flat, or the showcase glow).
    if (!glow_active || y >= 300 || saver_active) {
        return bg;
    }
    float a = (0x58 / 255.0f) * (1.0f - y / 300.0f);
    return RGBA32(
        (uint8_t) (bg.r + (glow_r - bg.r) * a),
        (uint8_t) (bg.g + (glow_g - bg.g) * a),
        (uint8_t) (bg.b + (glow_b - bg.b) * a),
        0xFF
    );
}

static void mask_corners (int x0, int y0, int x1, int y1, int r, color_t bg) {
    // Paint the background colour outside the rounded corners of an image.
    for (int i = 0; i < r; i++) {
        float d = (float) r - (float) i - 0.5f;
        int dx = r - (int) (sqrtf((float) (r * r) - d * d) + 0.5f);
        if (dx <= 0) {
            continue;
        }
        color_t top = background_at(y0 + i, bg);
        color_t bottom = background_at(y1 - 1 - i, bg);
        ui_components_box_draw(x0, y0 + i, x0 + dx, y0 + i + 1, top);
        ui_components_box_draw(x1 - dx, y0 + i, x1, y0 + i + 1, top);
        ui_components_box_draw(x0, y1 - 1 - i, x0 + dx, y1 - i, bottom);
        ui_components_box_draw(x1 - dx, y1 - 1 - i, x1, y1 - i, bottom);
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
        uint8_t a8 = (uint8_t) (alpha * 255.0f);
        // Cover-fill crop of the image centre.
        int cw = iw, ch = (iw * hgt) / w;
        if (ch > ih) { ch = ih; cw = (ih * w) / hgt; }
        // Box art comes in many shapes (landscape EU/US boxes, portrait JP boxes,
        // scans with borders). Only crop when the shapes nearly match; otherwise
        // show the whole cover on a dimmed, blurred-looking backdrop of itself.
        float img_ar = (float) iw / (float) ih;
        float tile_ar = (float) w / (float) hgt;
        float mismatch = img_ar > tile_ar ? img_ar / tile_ar : tile_ar / img_ar;
        bool fit = mismatch > 1.10f;
        rdpq_mode_push();
            rdpq_set_mode_standard();
            rdpq_mode_filter(FILTER_BILINEAR);
            rdpq_mode_combiner(RDPQ_COMBINER_TEX_FLAT);
            if (alpha < 1.0f) {
                rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
            }
            uint8_t dim = fit ? 0x48 : 0xFF;
            rdpq_set_prim_color(RGBA32(dim, dim, dim, a8));
            rdpq_tex_blit(img, x, y, &(rdpq_blitparms_t) {
                .s0 = (iw - cw) / 2,
                .t0 = (ih - ch) / 2,
                .width = cw,
                .height = ch,
                .scale_x = (float) w / (float) cw,
                .scale_y = (float) hgt / (float) ch,
                .filtering = true,
            });
            if (fit) {
                int fw = w, fh = hgt;
                if (img_ar > tile_ar) { fh = (int) (w / img_ar); } else { fw = (int) (hgt * img_ar); }
                if (fw < 1) fw = 1;
                if (fh < 1) fh = 1;
                rdpq_set_prim_color(RGBA32(0xFF, 0xFF, 0xFF, a8));
                rdpq_tex_blit(img, x + (w - fw) / 2, y + (hgt - fh) / 2, &(rdpq_blitparms_t) {
                    .width = iw,
                    .height = ih,
                    .scale_x = (float) fw / (float) iw,
                    .scale_y = (float) fh / (float) ih,
                    .filtering = true,
                });
            }
        rdpq_mode_pop();
        mask_corners(x, y, x + w, y + hgt, r, saver_active ? RGBA32(0x00, 0x00, 0x00, 0xFF) : th->background_empty);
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
    entry_t *entry = group_entry(menu, i);
    if (group_count[i] > 1) {
        // Stacked cards behind the tile hint that there are several versions.
        int hh = TILE_H(size);
        ui_components_rounded_box_draw(x + 10, y - 8, x + size - 10, y + 4, 10, RGBA32(0x80, 0x84, 0x90, 0x70));
        ui_components_rounded_box_draw(x + 5, y - 4, x + size - 5, y + hh / 2, 11, RGBA32(0x80, 0x84, 0x90, 0xA0));
    }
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

    if (group_is_favorite(menu, i)) {
        int bx = x + size - 18, by = y + 17;
        ui_components_rounded_box_draw(bx - 13, by - 13, bx + 13, by + 13, 13, RGBA32(0x00, 0x00, 0x00, 0x90));
        star_shape(bx, by + 1, 9.5f, 4.0f, RGBA32(0xFF, 0xC8, 0x1E, 0xFF));
    }
    if (group_count[i] > 1) {
        char badge[8];
        snprintf(badge, sizeof(badge), "%d", group_count[i]);
        int bx = x + 8, by = y + 8;
        ui_components_rounded_box_draw(bx, by, bx + 26, by + 22, 11, RGBA32(0x00, 0x00, 0x00, 0x90));
        rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_WHITE, .width = 26, .height = 22, .align = ALIGN_CENTER, .valign = VALIGN_CENTER, .wrap = WRAP_NONE },
            FNT_DEFAULT, bx, by, badge);
    }

    if (focused) {
        int pad = 6 + (int) roundf(spring_ring.x);
        if (pad < 3) pad = 3;
        ui_components_rounded_outline_draw(x - pad, y - pad, x + size + pad, y + hgt + pad, r + pad, 3, ring_color());
    }
}


static void draw_continue_tile (int k, int x, int y, int size, bool focused) {
    int hgt = TILE_H(size);
    int r = 12;
    tile_info_t *rt = &recent_tiles[k];
    surface_t *img = (rt->art && !rt->art->loading) ? rt->art->image : NULL;
    float alpha = 1.0f;
    if (img) {
        rt->fade += frame_dt * 4.0f;
        if (rt->fade > 1.0f) rt->fade = 1.0f;
        alpha = rt->fade;
    }
    char name[160];
    display_name(&recent_entries[k], name, sizeof(name));
    cover_draw_alpha(name, ENTRY_TYPE_ROM, img, x, y, size, hgt, r, alpha);
    if (k > 0) {
        if (focused) {
            int pad = 6 + (int) roundf(spring_ring.x);
            if (pad < 3) pad = 3;
            ui_components_rounded_outline_draw(x - pad, y - pad, x + size + pad, y + hgt + pad, r + pad, 3, ring_color());
        }
        return;     // only the most recent game gets the Continue badge
    }

    // tr("Continue") badge with a play triangle.
    int bx = x + 8, by = y + 8, bw = 96;
    ui_components_rounded_box_draw(bx, by, bx + bw, by + 22, 11, ui_theme()->progressbar_done);
    flat_mode_begin(RGBA32(0xFF, 0xFF, 0xFF, 0xFF));
    tri(bx + 10, by + 6, bx + 10, by + 16, bx + 18, by + 11);
    flat_mode_end();
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_WHITE, .width = bw - 22, .height = 22, .valign = VALIGN_CENTER, .wrap = WRAP_NONE },
        FNT_DEFAULT, bx + 22, by, tr("Continue"));

    if (focused) {
        int pad = 6 + (int) roundf(spring_ring.x);
        if (pad < 3) pad = 3;
        ui_components_rounded_outline_draw(x - pad, y - pad, x + size + pad, y + hgt + pad, r + pad, 3, ring_color());
    }
}


/* ---------- Showcase layout ---------- */

#define SC_LIST_X0      (326)
#define SC_LIST_X1      (604)
#define SC_LIST_Y0      (58)
#define SC_LIST_Y1      (390)
#define SC_ROW_H        (30)
#define SC_COVER_X      (36)
#define SC_COVER_Y      (58)
#define SC_COVER_W      (268)
#define SC_ICON         (28)

static float accent_r = 76.0f, accent_g = 124.0f, accent_b = 224.0f;
static spring_t spring_list;        // first visible row (in rows)
static spring_t spring_cover;       // cover slide (pixels)
static int sc_last_item = -1;

static color_t accent_color (uint8_t a) {
    return RGBA32((uint8_t) accent_r, (uint8_t) accent_g, (uint8_t) accent_b, a);
}

static void draw_filter_chip (int x, int y);
static void draw_overlays (menu_t *menu);

static void draw_showcase (menu_t *menu) {
    const ui_theme_t *th = ui_theme();
    int groups = tiles ? group_total : 0;
    int gsel = current_group(menu);
    if (gsel < 0) gsel = 0;
    if (groups == 0) {
        continue_focus = false;
    }
    int off = (continue_avail && groups > 0 && !filter_active()) ? recent_count : 0;
    int items = groups + off;
    int sel = (continue_focus && off) ? recent_sel : gsel + off;
    bool on_continue = (sel < off);

    // Ambient colour follows the selected cover.
    color_t target = RGBA32(0x4C, 0x7C, 0xE0, 0xFF);
    if (items > 0) {
        tile_info_t *t = on_continue ? &continue_tile : &tiles[gsel];
        if (t->has_accent) {
            target = t->accent;
        } else {
            entry_t *e = on_continue ? &continue_entry : group_entry(menu, gsel);
            target = tile_color(e->name, e->type == ENTRY_TYPE_DIR);
        }
    }
    float k = 1.0f - expf(-frame_dt * 6.0f);
    accent_r += (target.r - accent_r) * k;
    accent_g += (target.g - accent_g) * k;
    accent_b += (target.b - accent_b) * k;
    ui_components_rounded_box_draw_gradient(0, 0, DISPLAY_WIDTH, 300, 0, accent_color(0x58), accent_color(0x00), 300);
    glow_active = true;
    glow_r = accent_r; glow_g = accent_g; glow_b = accent_b;

    // Top bar.
    if (filter_active()) {
        draw_filter_chip(SC_COVER_X, 26);
    } else {
        char *dir = path_get(menu->browser.directory);
        rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 380, .height = 20, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, SC_COVER_X, 26, dir, strlen(dir));
    }
    if (menu->current_time >= 0) {
        char clock[48];
        struct tm *tm = localtime(&menu->current_time);
        strftime(clock, sizeof(clock), "%a %d %b   %H:%M", tm);
        rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_DEFAULT, .width = SC_LIST_X1 - SC_COVER_X, .height = 20, .align = ALIGN_RIGHT, .wrap = WRAP_NONE },
            FNT_DEFAULT, SC_COVER_X, 26, clock, strlen(clock));
    }

    // Animation state.
    if (!anim_valid) {
        spring_list = (spring_t) { 0.0f, 0.0f };
        spring_cover = (spring_t) { 0.0f, 0.0f };
        sc_last_item = sel;
        anim_valid = true;
    }
    if (sel != sc_last_item) {
        spring_cover.x = (sel > sc_last_item) ? 18.0f : -18.0f;
        spring_cover.v = 0.0f;
        spring_ring.x = 6.0f;
        spring_ring.v = 0.0f;
        sc_last_item = sel;
    }
    if (pending_bump != 0) {
        spring_bump.v += -300.0f * pending_bump;
        pending_bump = 0;
    }
    int visible = (SC_LIST_Y1 - SC_LIST_Y0 - 8) / SC_ROW_H;
    float first_target = (float) sel - (visible / 2);
    if (first_target > items - visible) first_target = (float) (items - visible);
    if (first_target < 0.0f) first_target = 0.0f;
    if (fabsf(spring_list.x - first_target) > 12.0f) spring_list.x = first_target;
    spring_step(&spring_list, first_target, 260.0f, 0.9f, frame_dt);
    spring_step(&spring_cover, 0.0f, 240.0f, 0.8f, frame_dt);
    spring_step(&spring_ring, 0.0f, 300.0f, 0.45f, frame_dt);
    spring_step(&spring_bump, 0.0f, 320.0f, 0.5f, frame_dt);

    // List panel.
    ui_components_rounded_box_draw(SC_LIST_X0, SC_LIST_Y0, SC_LIST_X1, SC_LIST_Y1, 16, RGBA32(0x00, 0x00, 0x00, 0x48));
    ui_components_rounded_outline_draw(SC_LIST_X0, SC_LIST_Y0, SC_LIST_X1, SC_LIST_Y1, 16, 1, RGBA32(0xFF, 0xFF, 0xFF, 0x18));

    if (items == 0) {
        rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = SC_LIST_X1 - SC_LIST_X0, .height = 40, .align = ALIGN_CENTER, .valign = VALIGN_CENTER },
            FNT_DEFAULT, SC_LIST_X0, (SC_LIST_Y0 + SC_LIST_Y1) / 2 - 20, filter_active() ? tr("No matches") : tr("This folder is empty"));
    } else {
        int first = (int) floorf(spring_list.x);
        float frac = spring_list.x - first;
        int bump = (int) roundf(spring_bump.x * 0.3f);
        for (int r = 0; r <= visible; r++) {
            int i = first + r;
            if (i < 0 || i >= items) continue;
            int y = SC_LIST_Y0 + 6 + (int) roundf((r - frac) * SC_ROW_H) + bump;
            if (y < SC_LIST_Y0 + 2 || y + SC_ROW_H > SC_LIST_Y1 - 2) continue;
            bool is_cont = (i < off);
            int g = i - off;
            entry_t *e = is_cont ? &recent_entries[i] : group_entry(menu, g);
            if (off && i == off) {
                // Divider between the recently played games and the library.
                ui_components_box_draw(SC_LIST_X0 + 14, y - 1, SC_LIST_X1 - 14, y, RGBA32(0xFF, 0xFF, 0xFF, 0x28));
            }
            if (i == sel && !focus_shortcuts) {
                ui_components_rounded_box_draw(SC_LIST_X0 + 6, y, SC_LIST_X1 - 6, y + SC_ROW_H - 2, 13, accent_color(0xC0));
                ui_components_rounded_outline_draw(SC_LIST_X0 + 6, y, SC_LIST_X1 - 6, y + SC_ROW_H - 2, 13, 1, RGBA32(0xFF, 0xFF, 0xFF, 0x70));
            } else if (i == sel) {
                ui_components_rounded_box_draw(SC_LIST_X0 + 6, y, SC_LIST_X1 - 6, y + SC_ROW_H - 2, 13, RGBA32(0xFF, 0xFF, 0xFF, 0x18));
            }
            // Leading marker: play for Continue, folder bar for folders, colour dot for games.
            int mx = SC_LIST_X0 + 18, my = y + SC_ROW_H / 2 - 1;
            if (is_cont && i == 0) {
                flat_mode_begin(RGBA32(0xFF, 0xFF, 0xFF, 0xFF));
                tri(mx - 4, my - 6, mx - 4, my + 6, mx + 6, my);
                flat_mode_end();
            } else if (is_cont) {
                // Clock-like ring for the other recently played games.
                ui_components_rounded_outline_draw(mx - 6, my - 6, mx + 6, my + 6, 6, 2, RGBA32(0xFF, 0xFF, 0xFF, 0xC0));
                ui_components_box_draw(mx - 1, my - 3, mx + 1, my + 1, RGBA32(0xFF, 0xFF, 0xFF, 0xC0));
            } else if (e->type == ENTRY_TYPE_DIR) {
                ui_components_rounded_box_draw(mx - 7, my - 5, mx + 7, my + 6, 2, RGBA32(0xFF, 0xFF, 0xFF, 0xB0));
            } else {
                color_t dot = (tiles[g].has_accent) ? tiles[g].accent : tile_color(e->name, false);
                ui_components_rounded_box_draw(mx - 5, my - 5, mx + 5, my + 5, 5, dot);
            }
            char name[160], region[16];
            browser_carousel_clean_name(e->name, e->type == ENTRY_TYPE_DIR, name, sizeof(name), region, sizeof(region));
            if (is_cont && i == 0) {
                char tmp[170];
                snprintf(tmp, sizeof(tmp), tr("Continue: %s"), name);
                snprintf(name, sizeof(name), "%s", tmp);
            }
            rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_WHITE, .width = 196, .height = 20, .wrap = WRAP_ELLIPSES },
                FNT_DEFAULT, SC_LIST_X0 + 34, y + 5, name, strlen(name));
            // Trailing info: version count, favourite star or region.
            int rx = SC_LIST_X1 - 18;
            if (!is_cont && group_is_favorite(menu, g)) {
                star_shape(rx - 2, my, 7.0f, 3.0f, RGBA32(0xFF, 0xC8, 0x1E, 0xFF));
                rx -= 20;
            }
            char tail[16] = "";
            if (!is_cont && group_count[g] > 1) {
                snprintf(tail, sizeof(tail), "x%d", group_count[g]);
            } else if (region[0]) {
                snprintf(tail, sizeof(tail), "%s", region);
            }
            if (tail[0]) {
                rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 50, .height = 20, .align = ALIGN_RIGHT, .wrap = WRAP_NONE },
                    FNT_DEFAULT, rx - 50, y + 5, tail, strlen(tail));
            }
        }
        // Scroll indicator.
        if (items > visible) {
            int track = SC_LIST_Y1 - SC_LIST_Y0 - 24;
            int thumb = (track * visible) / items;
            if (thumb < 16) thumb = 16;
            int ty = SC_LIST_Y0 + 12 + (int) ((track - thumb) * (spring_list.x / (float) (items - visible)));
            ui_components_rounded_box_draw(SC_LIST_X1 - 5, ty, SC_LIST_X1 - 2, ty + thumb, 1, RGBA32(0xFF, 0xFF, 0xFF, 0x60));
        }

        // Big cover of the selected item.
        int cx = SC_COVER_X + (int) roundf(spring_cover.x);
        if (on_continue) {
            draw_continue_tile(recent_sel, cx, SC_COVER_Y, SC_COVER_W, false);
        } else {
            draw_tile(menu, gsel, cx, SC_COVER_Y, SC_COVER_W, false);
        }

        // Title and details.
        entry_t *e = on_continue ? &continue_entry : group_entry(menu, gsel);
        tile_info_t *t = on_continue ? &continue_tile : &tiles[gsel];
        char name[160], region[16];
        browser_carousel_clean_name(e->name, e->type == ENTRY_TYPE_DIR, name, sizeof(name), region, sizeof(region));
        int ty = SC_COVER_Y + TILE_H(SC_COVER_W) + 14;
        rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_WHITE, .width = SC_COVER_W, .height = 20, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, SC_COVER_X, ty, name, strlen(name));
        char info[96];
        if (on_continue) {
            if (recent_sel == 0) {
                snprintf(info, sizeof(info), tr("Last played%s%s"), region[0] ? "  |  " : "", region);
            } else {
                snprintf(info, sizeof(info), tr("Played recently (#%d)%s%s"), recent_sel + 1, region[0] ? "  |  " : "", region);
            }
        } else if (group_count[gsel] > 1) {
            snprintf(info, sizeof(info), tr("%d versions"), group_count[gsel]);
        } else if (e->type == ENTRY_TYPE_DIR) {
            snprintf(info, sizeof(info), tr("Folder"));
        } else if (e->type == ENTRY_TYPE_ROM && t->is_rom) {
            char size_text[24];
            if (e->size >= 1024 * 1024) {
                snprintf(size_text, sizeof(size_text), "%lld MB", (long long) (e->size / (1024 * 1024)));
            } else {
                snprintf(size_text, sizeof(size_text), "%lld kB", (long long) (e->size / 1024));
            }
            snprintf(info, sizeof(info), "%s%s%.4s  |  %s", region, region[0] ? "  |  " : "", t->code, size_text);
        } else {
            snprintf(info, sizeof(info), "%lld kB", (long long) (e->size / 1024));
        }
        rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = SC_COVER_W, .height = 20, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, SC_COVER_X, ty + 20, info, strlen(info));
    }

    // Shortcut icons under the cover.
    int iy = SC_LIST_Y1 - SC_ICON;
    for (int i = 0; i < SHORTCUT_COUNT; i++) {
        int x0 = SC_COVER_X + i * (SC_ICON + 6);
        bool f = focus_shortcuts && i == shortcut_selected;
        ui_components_rounded_box_draw(x0, iy, x0 + SC_ICON, iy + SC_ICON, SC_ICON / 2, f ? accent_color(0xE0) : RGBA32(0xFF, 0xFF, 0xFF, 0x14));
        shortcuts[i].icon(x0 + SC_ICON / 2, iy + SC_ICON / 2, f ? RGBA32(0xFF, 0xFF, 0xFF, 0xFF) : shortcuts[i].color);
        if (f) {
            int pad = 4 + (int) roundf(spring_shortcut.x);
            ui_components_rounded_outline_draw(x0 - pad, iy - pad, x0 + SC_ICON + pad, iy + SC_ICON + pad, SC_ICON / 2 + pad, 2, RGBA32(0xFF, 0xFF, 0xFF, 0xD0));
            rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_DEFAULT, .width = SC_COVER_W, .height = 20, .wrap = WRAP_NONE },
                FNT_DEFAULT, SC_COVER_X, iy - 26, tr(shortcuts[i].label));
        }
    }
    if (shortcut_selected != last_shortcut || !focus_shortcuts) {
        if (focus_shortcuts) {
            spring_shortcut.x = 6.0f;
            spring_shortcut.v = 0.0f;
        }
        last_shortcut = focus_shortcuts ? shortcut_selected : -1;
    }
    spring_step(&spring_shortcut, 0.0f, 300.0f, 0.42f, frame_dt);

    // Footer.
    ui_components_box_draw(SC_COVER_X, LAYOUT_ACTIONS_SEPARATOR_Y + 1, SC_LIST_X1, LAYOUT_ACTIONS_SEPARATOR_Y + 2, th->separator);
    const char *action = tr("A: Open");
    if (focus_shortcuts) {
        action = tr("A: Open");
    } else if (on_continue) {
        action = (recent_sel == 0) ? tr("A: Continue") : tr("A: Start");
    } else if (items > 0) {
        entry_t *e = group_entry(menu, gsel);
        action = (e->type == ENTRY_TYPE_ROM) ? ((group_count[gsel] > 1) ? tr("A: Versions") : tr("A: Start")) : tr("A: Open");
    }
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, "%s\nB: Back", action);
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
        focus_shortcuts ? "◀ ▶ Shortcuts\nB: List" : "▲▼ Browse  C: A-Z\n◀ Shortcuts  Z: Favorite");
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP, "Start: Menu\nR: Options");
}

/* ---------- public API ---------- */

bool browser_carousel_active (void) {
    ui_theme_id_t id = ui_theme_get_id();
    return id == UI_THEME_CONSOLE_LIGHT || id == UI_THEME_CONSOLE_DARK || id == UI_THEME_SHOWCASE;
}

static bool showcase_layout (void) {
    return ui_theme_get_id() == UI_THEME_SHOWCASE;
}

void browser_carousel_suspend (void) {
    if (loading_index >= 0 && tiles) {
        tile_free_art(loading_index);
    }
    if (loading_index <= -2 || !is_memory_expanded()) {
        for (int k = 0; k < RECENT_MAX; k++) {
            if (recent_tiles[k].art) {
                ui_components_boxart_free(recent_tiles[k].art);
                recent_tiles[k].art = NULL;
            }
            recent_tiles[k].art_tried = false;
        }
    }
    loading_index = -1;
    if (!is_memory_expanded()) {
        // Give the memory back to the next view on a Jumper Pak console.
        cache_flush();
    }
}

static int picker_group = 0;

static void version_label (const entry_t *entry, char *out, size_t size) {
    // "Donkey Kong 64 (Europe) (En,Fr,De,Es).z64" -> "Europe / En,Fr,De,Es"
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", entry->name);
    char *dot = strrchr(tmp, '.');
    if (dot && dot != tmp) {
        *dot = '\0';
    }
    size_t o = 0;
    int depth = 0;
    out[0] = '\0';
    for (const char *c = tmp; *c; c++) {
        if (*c == '(' || *c == '[') {
            if (depth == 0 && o > 0 && o + 3 < size) {
                out[o++] = ' '; out[o++] = '/'; out[o++] = ' ';
            }
            depth++;
            continue;
        }
        if ((*c == ')' || *c == ']') && depth > 0) {
            depth--;
            continue;
        }
        if (depth > 0 && o + 1 < size) {
            out[o++] = *c;
        }
    }
    out[o] = '\0';
    if (o == 0) {
        snprintf(out, size, "%s", entry->name);
    }
}

static char group_letter (menu_t *menu, int g) {
    char name[160];
    entry_t *e = group_entry(menu, g);
    browser_carousel_clean_name(e->name, e->type == ENTRY_TYPE_DIR, name, sizeof(name), NULL, 0);
    for (const char *c = name; *c; c++) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z')) {
            return (*c >= 'a') ? (*c - 'a' + 'A') : *c;
        }
        if (*c >= '0' && *c <= '9') {
            return '#';
        }
    }
    return '#';
}

static int letter_jump_target (menu_t *menu, int g, bool forward) {
    // Forward: first group with the next initial letter.
    // Backward: first group of the current letter, or of the previous letter if already there.
    char cur = group_letter(menu, g);
    if (forward) {
        for (int i = g + 1; i < group_total; i++) {
            if (group_letter(menu, i) != cur) {
                return i;
            }
        }
        return g;
    }
    int i = g;
    while (i > 0 && group_letter(menu, i - 1) == cur) {
        i--;
    }
    if (i != g) {
        return i;
    }
    if (i == 0) {
        return 0;
    }
    char prev = group_letter(menu, i - 1);
    i--;
    while (i > 0 && group_letter(menu, i - 1) == prev) {
        i--;
    }
    return i;
}

static void select_group (menu_t *menu, int g) {
    menu->browser.selected = group_first[g];
    menu->browser.entry = &menu->browser.list[group_first[g]];
}

static const char keyboard_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
#define KB_COLS     (9)
#define KB_ROWS     (5)         // 4 rows of characters + space / delete / OK
#define KB_SPACE    (36)
#define KB_DELETE   (37)
#define KB_OK       (38)

static int keyboard_key_at (int row, int col) {
    if (row < 4) {
        return row * KB_COLS + col;
    }
    return (col < 5) ? KB_SPACE : (col < 7) ? KB_DELETE : KB_OK;
}

static int players_progress = 0;

static bool compute_players_step (menu_t *menu) {
    // Read the player count of the games in this folder from the metadata pack,
    // a few per frame so large folders show progress instead of freezing.
    if (players_progress == 0) {
        free(entry_players);
        entry_players_count = menu->browser.entries;
        entry_players = malloc(entry_players_count > 0 ? entry_players_count : 1);
        if (!entry_players) {
            entry_players_count = 0;
            return true;
        }
    }
    int end = players_progress + 8;
    if (end > entry_players_count) end = entry_players_count;
    for (int i = players_progress; i < end; i++) {
        entry_t *e = &menu->browser.list[i];
        entry_players[i] = -1;
        if (e->type != ENTRY_TYPE_ROM) {
            continue;
        }
        tile_info_t t = { 0 };
        if (!read_rom_header(menu, e, &t)) {
            continue;
        }
        path_t *path = rom_info_resolve_metadata_directory(menu->storage_prefix, METADATA_BASE_DIRECTORY, t.code, t.title, NULL);
        path_push(path, "metadata.ini");
        int players = 1;
        if (file_exists(path_get(path))) {
            ini_t *ini = ini_try_load(path_get(path));
            if (ini) {
                players = ini_get_int(ini, "meta", "num-players", 1);
                ini_free(ini);
            }
        }
        path_free(path);
        entry_players[i] = (signed char) players;
    }
    players_progress = end;
    char msg[64];
    snprintf(msg, sizeof(msg), tr("Reading player counts... %d%%"),
        entry_players_count > 0 ? (players_progress * 100) / entry_players_count : 100);
    show_toast(msg);
    return players_progress >= entry_players_count;
}

static int count_matches (menu_t *menu, const char *query) {
    // Number of games whose cleaned name contains the query (versions count once).
    int count = 0;
    char last[160] = "";
    for (int i = 0; i < menu->browser.entries; i++) {
        entry_t *e = &menu->browser.list[i];
        char name[160];
        browser_carousel_clean_name(e->name, e->type == ENTRY_TYPE_DIR, name, sizeof(name), NULL, 0);
        for (char *c = name; *c; c++) *c = (char) toupper((unsigned char) *c);
        if (strstr(name, query) && strcmp(name, last) != 0) {
            count++;
            snprintf(last, sizeof(last), "%s", name);
        }
    }
    return count;
}

static void clear_actions (menu_t *menu) {
    menu->actions.go_left = menu->actions.go_right = menu->actions.go_up = menu->actions.go_down = false;
    menu->actions.enter = menu->actions.back = menu->actions.options = menu->actions.settings = false;
    menu->actions.lz_context = false;
}

static bool overlays_process (menu_t *menu) {
    if (players_pending) {
        // The "please wait" toast has been on screen for a frame; do the work now.
        if (compute_players_step(menu)) {
            players_pending = false;
            players_progress = 0;
            toast_time = 0.0f;
            filter_players = players_wanted;
            filter_version++;
        }
        clear_actions(menu);
        return true;
    }

    if (keyboard_open) {
        int row = keyboard_sel / KB_COLS, col = keyboard_sel % KB_COLS;
        if (menu->actions.go_left && col > 0) col--;
        else if (menu->actions.go_right && col < KB_COLS - 1) col++;
        else if (menu->actions.go_up && row > 0) row--;
        else if (menu->actions.go_down && row < KB_ROWS - 1) row++;
        if (menu->actions.go_left || menu->actions.go_right || menu->actions.go_up || menu->actions.go_down) {
            sound_play_effect(SFX_CURSOR);
        }
        keyboard_sel = row * KB_COLS + col;
        int key = keyboard_key_at(row, col);
        size_t len = strlen(keyboard_text);
        bool confirm = menu->actions.settings;
        if (menu->actions.enter) {
            if (key < KB_SPACE || key == KB_SPACE) {
                if (len + 1 < sizeof(keyboard_text)) {
                    keyboard_text[len] = (key == KB_SPACE) ? ' ' : keyboard_chars[key];
                    keyboard_text[len + 1] = '\0';
                }
                sound_play_effect(SFX_SETTING);
            } else if (key == KB_DELETE) {
                if (len > 0) keyboard_text[len - 1] = '\0';
                sound_play_effect(SFX_SETTING);
            } else {
                confirm = true;
            }
        } else if (menu->actions.back) {
            if (len > 0) {
                keyboard_text[len - 1] = '\0';
            } else {
                keyboard_open = false;
            }
            sound_play_effect(SFX_EXIT);
        }
        if (confirm) {
            snprintf(filter_query, sizeof(filter_query), "%s", keyboard_text);
            filter_version++;
            keyboard_open = false;
            focus_shortcuts = false;
            continue_focus = false;
            sound_play_effect(SFX_ENTER);
        }
        clear_actions(menu);
        return true;
    }

    if (party_menu_open) {
        if (menu->actions.go_up && party_sel > 0) { party_sel--; sound_play_effect(SFX_CURSOR); }
        else if (menu->actions.go_down && party_sel < 3) { party_sel++; sound_play_effect(SFX_CURSOR); }
        else if (menu->actions.back) { party_menu_open = false; sound_play_effect(SFX_EXIT); }
        else if (menu->actions.enter) {
            party_menu_open = false;
            focus_shortcuts = false;
            continue_focus = false;
            int wanted = (party_sel == 0) ? 0 : party_sel + 1;
            if (wanted > 0 && !entry_players) {
                players_pending = true;
                players_wanted = wanted;
                players_progress = 0;
            } else {
                filter_players = wanted;
                filter_version++;
            }
            sound_play_effect(SFX_ENTER);
        }
        clear_actions(menu);
        return true;
    }

    if (menu->actions.back && filter_active() && !focus_shortcuts && !picker_open) {
        filter_query[0] = '\0';
        filter_players = 0;
        filter_version++;
        sound_play_effect(SFX_EXIT);
        clear_actions(menu);
        return true;
    }
    return false;
}

bool browser_carousel_process (menu_t *menu) {
    if (!browser_carousel_active()) {
        return false;
    }

    cache_sync(menu);

    bool any_input = menu->actions.go_up || menu->actions.go_down || menu->actions.go_left || menu->actions.go_right ||
                     menu->actions.enter || menu->actions.back || menu->actions.options || menu->actions.settings ||
                     menu->actions.lz_context;
    if (any_input) {
        idle_time = 0.0f;
        if (saver_active) {
            // The first press only wakes the menu up.
            saver_active = false;
            menu->actions.go_up = menu->actions.go_down = menu->actions.go_left = menu->actions.go_right = false;
            menu->actions.enter = menu->actions.back = menu->actions.options = menu->actions.settings = false;
            menu->actions.lz_context = false;
            return true;
        }
    }

    if (overlays_process(menu)) {
        return true;
    }

    if (picker_open) {
        int n = group_count[picker_group];
        bool launch = false;
        if (menu->actions.go_up && picker_selected > 0) {
            picker_selected--;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_down && picker_selected < n - 1) {
            picker_selected++;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.back) {
            picker_open = false;
            sound_play_effect(SFX_EXIT);
        } else if (menu->actions.enter) {
            menu->browser.selected = group_first[picker_group] + picker_selected;
            menu->browser.entry = &menu->browser.list[menu->browser.selected];
            picker_open = false;
            launch = true;
        }
        menu->actions.go_left = false;
        menu->actions.go_right = false;
        menu->actions.go_up = false;
        menu->actions.go_down = false;
        menu->actions.back = false;
        menu->actions.options = false;
        menu->actions.settings = false;
        menu->actions.lz_context = false;
        if (!launch) {
            menu->actions.enter = false;
            return true;
        }
        return false;   // let the browser start the chosen version
    }

    if (focus_shortcuts) {
        if (menu->actions.go_left && shortcut_selected > 0) {
            shortcut_selected--;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_right && shortcut_selected < SHORTCUT_COUNT - 1) {
            shortcut_selected++;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_up || menu->actions.back || (showcase_layout() && menu->actions.go_right)) {
            focus_shortcuts = false;
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.enter) {
            menu_mode_t mode = shortcuts[shortcut_selected].mode;
            if (mode == SHORTCUT_SEARCH) {
                keyboard_open = true;
                keyboard_sel = 0;
                snprintf(keyboard_text, sizeof(keyboard_text), "%s", filter_query);
            } else if (mode == SHORTCUT_PLAYERS) {
                party_menu_open = true;
                party_sel = (filter_players >= 2) ? filter_players - 1 : 0;
            } else {
                menu->next_mode = mode;
            }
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

    if (showcase_layout()) {
        // Vertical list: up/down browse, left goes to the shortcut icons under the cover,
        // all C buttons jump between initial letters.
        bool up = menu->actions.go_up, down = menu->actions.go_down;
        bool left = menu->actions.go_left, right = menu->actions.go_right;
        if (left && !menu->actions.go_fast && !up && !down) {
            focus_shortcuts = true;
            shortcut_selected = SHORTCUT_COUNT - 1;
            menu->actions.go_left = false;
            sound_play_effect(SFX_CURSOR);
            return true;
        }
        if (menu->actions.go_fast) {
            up = up || left;
            down = down || right;
        }
        menu->actions.go_left = up;
        menu->actions.go_right = down;
        menu->actions.go_up = false;
        menu->actions.go_down = false;
    }

    if (menu->actions.go_down && !menu->actions.go_left && !menu->actions.go_right) {
        focus_shortcuts = true;
        menu->actions.go_down = false;
        sound_play_effect(SFX_CURSOR);
        return true;
    }

    if (continue_focus && continue_avail && group_total > 0) {
        if (menu->actions.enter) {
            menu->load.load_history_id = recent_hist[recent_sel];
            menu->load.load_favorite_id = -1;
            menu->next_mode = MENU_MODE_LOAD_ROM;
            sound_play_effect(SFX_ENTER);
        } else if (menu->actions.go_right && group_total > 0) {
            if (recent_sel + 1 < recent_count) {
                recent_sel++;
            } else {
                continue_focus = false;
                select_group(menu, 0);
            }
            sound_play_effect(SFX_CURSOR);
        } else if (menu->actions.go_left) {
            if (recent_sel > 0) {
                recent_sel--;
                sound_play_effect(SFX_CURSOR);
            } else {
                pending_bump = -1;
            }
        }
        menu->actions.go_left = false;
        menu->actions.go_right = false;
        menu->actions.go_up = false;
        menu->actions.go_down = false;
        menu->actions.enter = false;
        menu->actions.lz_context = false;
        return true;
    }
    continue_focus = continue_focus && continue_avail;

    if (group_total > 0 && menu->actions.lz_context) {
        toggle_favorite(menu, current_group(menu));
        sound_play_effect(SFX_SETTING);
        menu->actions.lz_context = false;
        return true;
    }

    if (group_total > 0 && menu->actions.enter && group_count[current_group(menu)] > 1) {
        picker_group = current_group(menu);
        picker_selected = 0;
        picker_open = true;
        picker_anim = (spring_t) { 0.0f, 0.0f };
        menu->actions.enter = false;
        sound_play_effect(SFX_ENTER);
        return true;
    }

    bool left = menu->actions.go_left;
    bool right = menu->actions.go_right;
    menu->actions.go_left = false;
    menu->actions.go_right = false;
    menu->actions.go_up = false;
    menu->actions.go_down = false;

    if ((left || right) && group_total > 0) {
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
            int g = current_group(menu);
            int ng = g + (right ? 1 : -1);
            if (menu->actions.go_fast) {
                // C-left / C-right jump between initial letters.
                ng = letter_jump_target(menu, g, right);
                jump_letter = group_letter(menu, ng);
                jump_time = 0.9f;
                if (ng == g) {
                    pending_bump = right ? 1 : -1;
                }
            } else if (menu->settings.wrap_file_list_scrolling) {
                ng = (ng % group_total + group_total) % group_total;
            } else {
                if (ng < 0) {
                    ng = 0;
                    if (g == 0) {
                        if (continue_avail && !right) {
                            continue_focus = true;
                            recent_sel = recent_count - 1;
                            sound_play_effect(SFX_CURSOR);
                        } else {
                            pending_bump = -1;
                        }
                    }
                }
                if (ng > group_total - 1) {
                    ng = group_total - 1;
                    if (g == group_total - 1) pending_bump = 1;
                }
            }
            if (ng != g) {
                select_group(menu, ng);
                sound_play_effect(SFX_CURSOR);
            }
        }
    }
    return false;
}

static void draw_picker (menu_t *menu) {
    const ui_theme_t *th = ui_theme();
    int g = picker_group;
    int n = group_count[g];
    spring_step(&picker_anim, 1.0f, 260.0f, 0.75f, frame_dt);
    int off = (int) roundf((1.0f - picker_anim.x) * 40.0f);

    ui_components_box_draw(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, RGBA32(0x00, 0x00, 0x00, 0x90));

    int x0 = 70, x1 = DISPLAY_WIDTH - 70;
    int rows = n > 6 ? 6 : n;
    int y0 = 96 + off, y1 = y0 + 150 + rows * 30;
    if (y1 < y0 + 250) y1 = y0 + 250;
    ui_components_rounded_box_draw(x0, y0, x1, y1, 20, th->dialog_bg);
    ui_components_rounded_outline_draw(x0, y0, x1, y1, 20, 1, th->panel_edge);

    char name[160];
    display_name(group_entry(menu, g), name, sizeof(name));
    rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_BLUE, .width = x1 - x0 - 48, .height = 22, .wrap = WRAP_ELLIPSES },
        FNT_DEFAULT, x0 + 24, y0 + 18, name, strlen(name));
    char sub[48];
    snprintf(sub, sizeof(sub), tr("%d versions - choose one to start"), n);
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = x1 - x0 - 48, .height = 22, .wrap = WRAP_NONE },
        FNT_DEFAULT, x0 + 24, y0 + 40, sub);

    // Cover on the left.
    tile_info_t *t = tiles ? &tiles[g] : NULL;
    surface_t *img = (t && t->art && !t->art->loading) ? t->art->image : NULL;
    browser_carousel_cover_draw(name, ENTRY_TYPE_ROM, img, x0 + 24, y0 + 76, 160, 120, 12);

    // Version list on the right.
    int first = picker_selected - rows + 1;
    if (first < 0) first = 0;
    int lx = x0 + 208, lx1 = x1 - 24;
    for (int r = 0; r < rows && first + r < n; r++) {
        int k = first + r;
        int ry = y0 + 76 + r * 30;
        if (k == picker_selected) {
            ui_components_highlight_draw(lx - 8, ry - 3, lx1, ry + 23);
        }
        char label[160];
        version_label(&menu->browser.list[group_first[g] + k], label, sizeof(label));
        rdpq_text_printn(&(rdpq_textparms_t) { .style_id = (k == picker_selected) ? STL_DEFAULT : STL_GRAY, .width = lx1 - lx - 4, .height = 22, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, lx, ry, label, strlen(label));
    }

    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = x1 - x0 - 48, .height = 22, .align = ALIGN_RIGHT, .wrap = WRAP_NONE },
        FNT_DEFAULT, x0 + 24, y1 - 34, tr("A: Start    B: Back    ▲▼: Choose"));
}

static void draw_jump_letter (void) {
    if (jump_time <= 0.0f) {
        return;
    }
    jump_time -= frame_dt;
    const ui_theme_t *th = ui_theme();
    float k = jump_time > 0.2f ? 1.0f : jump_time / 0.2f;
    int s = (int) (56.0f * (0.8f + 0.2f * k));
    int cx = DISPLAY_WIDTH / 2, cy = ROW_CENTER_Y;
    ui_components_rounded_box_draw(cx - s / 2 - 2, cy - s / 2 + 3, cx + s / 2 + 2, cy + s / 2 + 5, 16, RGBA32(0x00, 0x00, 0x00, 0x40));
    ui_components_rounded_box_draw(cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2, 16, th->progressbar_done);
    char text[2] = { jump_letter, 0 };
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_WHITE, .width = s, .height = s, .align = ALIGN_CENTER, .valign = VALIGN_CENTER, .wrap = WRAP_NONE },
        FNT_DEFAULT, cx - s / 2, cy - s / 2, text);
}

static void draw_screensaver (menu_t *menu) {
    saver_time += frame_dt;
    ui_components_box_draw(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, RGBA32(0x00, 0x00, 0x00, 0xFF));

    // A slowly drifting cover, so no pixel stays lit in the same place.
    const char *name_src = NULL;
    surface_t *img = NULL;
    int type = ENTRY_TYPE_ROM;
    if (continue_avail) {
        name_src = continue_name;
        img = (continue_tile.art && !continue_tile.art->loading) ? continue_tile.art->image : NULL;
    } else if (tiles && group_total > 0) {
        int g = current_group(menu);
        entry_t *e = group_entry(menu, g);
        name_src = e->name;
        type = e->type;
        img = (tiles[g].art && !tiles[g].art->loading) ? tiles[g].art->image : NULL;
    }
    int w = 240, h = 180;
    int cx = DISPLAY_WIDTH / 2 + (int) (sinf(saver_time * 0.11f) * 150.0f);
    int cy = DISPLAY_HEIGHT / 2 - 20 + (int) (sinf(saver_time * 0.07f + 1.3f) * 100.0f);
    if (name_src) {
        char name[160];
        browser_carousel_clean_name(name_src, type == ENTRY_TYPE_DIR, name, sizeof(name), NULL, 0);
        cover_draw_alpha(name, type, img, cx - w / 2, cy - h / 2, w, h, 16, 1.0f);
        // Keep it dim.
        ui_components_rounded_box_draw(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2, 16, RGBA32(0x00, 0x00, 0x00, 0x70));
    }
    if (menu->current_time >= 0) {
        char clock[16];
        struct tm *tm = localtime(&menu->current_time);
        strftime(clock, sizeof(clock), "%H:%M", tm);
        rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = w, .height = 22, .align = ALIGN_CENTER, .wrap = WRAP_NONE },
            FNT_DEFAULT, cx - w / 2, cy + h / 2 + 10, clock);
    }
}

static void draw_toast (void) {
    if (toast_time <= 0.0f) {
        return;
    }
    toast_time -= frame_dt;
    const ui_theme_t *th = ui_theme();
    int w = 260, x0 = (DISPLAY_WIDTH - w) / 2, y0 = 58;
    float k = toast_time > 0.25f ? 1.0f : toast_time / 0.25f;
    y0 -= (int) ((1.0f - k) * 20.0f);
    ui_components_rounded_box_draw(x0, y0, x0 + w, y0 + 30, 15, th->dialog_bg);
    ui_components_rounded_outline_draw(x0, y0, x0 + w, y0 + 30, 15, 1, th->panel_edge);
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_DEFAULT, .width = w, .height = 30, .align = ALIGN_CENTER, .valign = VALIGN_CENTER, .wrap = WRAP_NONE },
        FNT_DEFAULT, x0, y0, toast_text);
}

static int utf8_len (const char *str) {
    int n = 0;
    for (; *str; str++) {
        if (((unsigned char) *str & 0xC0) != 0x80) n++;
    }
    return n;
}

static void draw_filter_chip (int x, int y) {
    // Replaces the folder path while a filter is active.
    char text[64] = "";
    if (filter_query[0] && filter_players) {
        snprintf(text, sizeof(text), tr("\"%s\"  |  %d+ players"), filter_query, filter_players);
    } else if (filter_query[0]) {
        snprintf(text, sizeof(text), "\"%s\"", filter_query);
    } else {
        snprintf(text, sizeof(text), tr("%d+ players"), filter_players);
    }
    char full[96];
    snprintf(full, sizeof(full), tr("%s   B: clear"), text);
    int w = 28 + utf8_len(full) * 10;
    if (w > 400) w = 400;
    ui_components_rounded_box_draw(x - 8, y - 3, x - 8 + w, y + 19, 11, ui_theme()->progressbar_done);
    rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_WHITE, .width = w - 12, .height = 20, .wrap = WRAP_ELLIPSES },
        FNT_DEFAULT, x, y, full, strlen(full));
}

static void draw_keyboard (menu_t *menu) {
    const ui_theme_t *th = ui_theme();
    ui_components_box_draw(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, RGBA32(0x00, 0x00, 0x00, 0x90));
    int x0 = 90, x1 = DISPLAY_WIDTH - 90, y0 = 70, y1 = 410;
    ui_components_rounded_box_draw(x0, y0, x1, y1, 20, th->dialog_bg);
    ui_components_rounded_outline_draw(x0, y0, x1, y1, 20, 1, th->panel_edge);
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_BLUE, .width = 200, .height = 20, .wrap = WRAP_NONE },
        FNT_DEFAULT, x0 + 24, y0 + 16, tr("Search"));

    // Query field with a cursor and the live number of matches.
    ui_components_rounded_box_draw(x0 + 24, y0 + 44, x1 - 24, y0 + 76, 10, RGBA32(0x00, 0x00, 0x00, 0x30));
    char field[32];
    snprintf(field, sizeof(field), "%s_", keyboard_text);
    rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_DEFAULT, .width = 260, .height = 20, .wrap = WRAP_NONE },
        FNT_DEFAULT, x0 + 36, y0 + 51, field, strlen(field));
    char count[32];
    snprintf(count, sizeof(count), tr("%d games"), count_matches(menu, keyboard_text));
    rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 140, .height = 20, .align = ALIGN_RIGHT, .wrap = WRAP_NONE },
        FNT_DEFAULT, x1 - 36 - 140, y0 + 51, count, strlen(count));

    // Key grid.
    int kw = 40, kh = 30, gap = 6;
    int gx = (DISPLAY_WIDTH - (KB_COLS * kw + (KB_COLS - 1) * gap)) / 2, gy = y0 + 96;
    int sel_row = keyboard_sel / KB_COLS, sel_col = keyboard_sel % KB_COLS;
    int sel_key = keyboard_key_at(sel_row, sel_col);
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < KB_COLS; c++) {
            int k = r * KB_COLS + c;
            int x = gx + c * (kw + gap), y = gy + r * (kh + gap);
            bool f = (k == sel_key);
            ui_components_rounded_box_draw(x, y, x + kw, y + kh, 8, f ? th->progressbar_done : RGBA32(0xFF, 0xFF, 0xFF, 0x18));
            char ch[2] = { keyboard_chars[k], 0 };
            rdpq_text_print(&(rdpq_textparms_t) { .style_id = f ? STL_WHITE : STL_DEFAULT, .width = kw, .height = kh, .align = ALIGN_CENTER, .valign = VALIGN_CENTER, .wrap = WRAP_NONE },
                FNT_DEFAULT, x, y, ch);
        }
    }
    int y = gy + 4 * (kh + gap);
    struct { int key; int c0; int c1; const char *label; } wide[] = {
        { KB_SPACE, 0, 4, "Space" }, { KB_DELETE, 5, 6, "Delete" }, { KB_OK, 7, 8, "OK" },
    };
    for (int i = 0; i < 3; i++) {
        int x = gx + wide[i].c0 * (kw + gap);
        int x2 = gx + wide[i].c1 * (kw + gap) + kw;
        bool f = (wide[i].key == sel_key);
        ui_components_rounded_box_draw(x, y, x2, y + kh, 8, f ? th->progressbar_done : RGBA32(0xFF, 0xFF, 0xFF, 0x18));
        rdpq_text_print(&(rdpq_textparms_t) { .style_id = f ? STL_WHITE : STL_DEFAULT, .width = x2 - x, .height = kh, .align = ALIGN_CENTER, .valign = VALIGN_CENTER, .wrap = WRAP_NONE },
            FNT_DEFAULT, x, y, tr(wide[i].label));
    }
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = x1 - x0 - 48, .height = 20, .align = ALIGN_CENTER, .wrap = WRAP_NONE },
        FNT_DEFAULT, x0 + 24, y1 - 30, tr("A: Type   B: Delete   Start: Search"));
}

static void draw_party_menu (void) {
    const ui_theme_t *th = ui_theme();
    static const char *labels[4] = { "All games", "2+ players", "3+ players", "4 players" };
    ui_components_box_draw(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, RGBA32(0x00, 0x00, 0x00, 0x80));
    int x0 = 200, x1 = DISPLAY_WIDTH - 200, y0 = 150, y1 = 330;
    ui_components_rounded_box_draw(x0, y0, x1, y1, 18, th->dialog_bg);
    ui_components_rounded_outline_draw(x0, y0, x1, y1, 18, 1, th->panel_edge);
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_BLUE, .width = x1 - x0, .height = 20, .align = ALIGN_CENTER, .wrap = WRAP_NONE },
        FNT_DEFAULT, x0, y0 + 14, tr("Party: show games for"));
    for (int i = 0; i < 4; i++) {
        int y = y0 + 46 + i * 30;
        if (i == party_sel) {
            ui_components_highlight_draw(x0 + 16, y - 3, x1 - 16, y + 23);
        }
        rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_DEFAULT, .width = x1 - x0, .height = 20, .align = ALIGN_CENTER, .wrap = WRAP_NONE },
            FNT_DEFAULT, x0, y, tr(labels[i]));
    }
}

static void draw_overlays (menu_t *menu) {
    if (keyboard_open) {
        draw_keyboard(menu);
    }
    if (party_menu_open) {
        draw_party_menu();
    }
}

void browser_carousel_draw (menu_t *menu) {
    const ui_theme_t *th = ui_theme();
    glow_active = false;
    cache_sync(menu);
    cache_update(menu);

    uint64_t now = get_ticks();
    frame_dt = last_frame_ticks ? seconds_between(last_frame_ticks, now) : (1.0f / 60.0f);
    if (frame_dt > 0.05f) frame_dt = 0.05f;     // e.g. after returning from another screen
    if (frame_dt < 0.0f) frame_dt = 0.0f;
    last_frame_ticks = now;

    idle_time += frame_dt;
    int saver_minutes = menu->settings.screensaver_minutes;
    if (!saver_active && saver_minutes > 0 && idle_time > saver_minutes * 60.0f && !picker_open) {
        saver_active = true;
        saver_time = 0.0f;
    }
    if (saver_active) {
        draw_screensaver(menu);
        return;
    }

    if (showcase_layout()) {
        draw_showcase(menu);
        if (picker_open && tiles) {
            draw_picker(menu);
        }
        draw_overlays(menu);
        draw_jump_letter();
        draw_toast();
        return;
    }

    int groups = tiles ? group_total : 0;
    int gsel = current_group(menu);
    if (gsel < 0) gsel = 0;
    if (groups == 0) {
        continue_focus = false;     // empty folder: just say so
    }
    int off = (continue_avail && groups > 0 && !filter_active()) ? recent_count : 0;
    int entries = groups + off;                     // visual items
    int sel = (continue_focus && off) ? recent_sel : gsel + off;

    // Top bar: current folder on the left, clock on the right.
    if (filter_active()) {
        draw_filter_chip(ROW_X0, 30);
    } else {
        char *dir = path_get(menu->browser.directory);
        rdpq_text_printn(
            &(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 380, .height = 20, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, ROW_X0, 30, dir, strlen(dir)
        );
    }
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
            FNT_DEFAULT, 0, ROW_CENTER_Y - 20, filter_active() ? tr("No matches") : tr("This folder is empty")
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
            float slot_x = ROW_X0 + ((float) i - anim_first) * TILE_PITCH + bump + ((off && i >= off) ? 18.0f : 0.0f);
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
            if (i < off) {
                draw_continue_tile(i, x, y, size, false);
            } else {
                draw_tile(menu, i - off, x, y, size, false);
            }
        }
        if (sel >= 0 && sel < entries) {
            if (sel < off) {
                draw_continue_tile(sel, focused_x, focused_y, focused_size, !focus_shortcuts);
            } else {
                draw_tile(menu, sel - off, focused_x, focused_y, focused_size, !focus_shortcuts);
            }
        }

        // Title of the focused entry above the row.
        char name[160];
        bool on_continue = (sel < off);
        display_name(on_continue ? &continue_entry : group_entry(menu, gsel), name, sizeof(name));
        int title_x = focused_x + (int) roundf(spring_title.x);
        if (title_x < ROW_X0) title_x = ROW_X0;
        if (title_x > DISPLAY_WIDTH - ROW_X0 - 40) title_x = DISPLAY_WIDTH - ROW_X0 - 40;
        rdpq_text_printn(
            &(rdpq_textparms_t) { .style_id = STL_BLUE, .width = DISPLAY_WIDTH - ROW_X0 - title_x, .height = 20, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, title_x, TITLE_Y, name, strlen(name)
        );

        // Info line under the row.
        entry_t *entry = on_continue ? &continue_entry : group_entry(menu, gsel);
        char info[96];
        tile_info_t *t = on_continue ? &continue_tile : (tiles ? &tiles[gsel] : NULL);
        if (on_continue) {
            char clean[160], region[16];
            browser_carousel_clean_name(continue_name, false, clean, sizeof(clean), region, sizeof(region));
            if (recent_sel == 0) {
                snprintf(info, sizeof(info), tr("Last played%s%s  |  %.4s"), region[0] ? "  |  " : "", region, t->code);
            } else {
                snprintf(info, sizeof(info), tr("Played recently (#%d)%s%s  |  %.4s"), recent_sel + 1, region[0] ? "  |  " : "", region, t->code);
            }
        } else if (group_count[gsel] > 1) {
            char regions[48] = "";
            for (int k = 0; k < group_count[gsel] && strlen(regions) < 30; k++) {
                char clean[160], region[16];
                browser_carousel_clean_name(menu->browser.list[group_first[gsel] + k].name, false, clean, sizeof(clean), region, sizeof(region));
                if (region[0] && !strstr(regions, region)) {
                    if (regions[0]) strcat(regions, ", ");
                    strcat(regions, region);
                }
            }
            snprintf(info, sizeof(info), tr("N64 game  |  %d versions%s%s"), group_count[gsel], regions[0] ? "  |  " : "", regions);
        } else if (entry->type == ENTRY_TYPE_DIR) {
            snprintf(info, sizeof(info), tr("Folder"));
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
                snprintf(info, sizeof(info), tr("N64 game  |  %s  |  %.4s  |  %s"), region, t->code, size_text);
            } else {
                snprintf(info, sizeof(info), tr("N64 game  |  %.4s  |  %s"), t->code, size_text);
            }
        } else {
            snprintf(info, sizeof(info), "%lld kB", (long long) (entry->size / 1024));
        }
        rdpq_text_printn(
            &(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 400, .height = 20, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, ROW_X0, INFO_Y, info, strlen(info)
        );
        char position[32];
        if (on_continue) {
            snprintf(position, sizeof(position), tr("A: Play"));
        } else {
            snprintf(position, sizeof(position), "%d / %d", gsel + 1, groups);
        }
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
                FNT_DEFAULT, x0 + SHORTCUT_SIZE / 2 - 100, y0 + SHORTCUT_SIZE + 12, tr(shortcuts[i].label)
            );
        }
    }

    // Footer.
    ui_components_box_draw(ROW_X0, LAYOUT_ACTIONS_SEPARATOR_Y + 1, DISPLAY_WIDTH - ROW_X0, LAYOUT_ACTIONS_SEPARATOR_Y + 2, th->separator);

    const char *action = tr("A: Open");
    if (!focus_shortcuts && continue_focus && continue_avail) {
        action = (recent_sel == 0) ? tr("A: Continue") : tr("A: Start");
    } else if (!focus_shortcuts && groups > 0) {
        switch (group_entry(menu, gsel)->type) {
            case ENTRY_TYPE_ROM: action = (group_count[gsel] > 1) ? tr("A: Versions") : tr("A: Start"); break;
            case ENTRY_TYPE_DISK: action = tr("A: Load"); break;
            case ENTRY_TYPE_DIR: action = tr("A: Open"); break;
            default: action = tr("A: Show"); break;
        }
    }
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP,
        "%s\n^%02XB: Back^00", action,
        (focus_shortcuts || !path_is_root(menu->browser.directory)) ? STL_DEFAULT : STL_GRAY);
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP,
        focus_shortcuts ? "◀ ▶ Shortcuts\n▲ Games" : "◀ ▶ Browse  C◀▶: A-Z\n▼ Shortcuts  Z: Favorite");
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP,
        "Start: Menu\nR: Options");

    if (picker_open && tiles) {
        draw_picker(menu);
    }
    draw_overlays(menu);
    draw_jump_letter();
    draw_toast();
}
