/**
 * @file theme.c
 * @brief Switchable UI themes (colors and drawing style).
 * @ingroup ui_components
 */

#include <math.h>

#include "theme.h"
#include "../sound.h"
#include "../fonts.h"

#define W(a)    RGBA32(0xFF, 0xFF, 0xFF, (a))
#define K(a)    RGBA32(0x00, 0x00, 0x00, (a))

static const ui_theme_t themes[UI_THEME_COUNT] = {
    [UI_THEME_CLASSIC] = {
        .id = UI_THEME_CLASSIC,
        .modern = false,
        .gradient_background = false,
        .pulsing_focus = false,
        .radius = 0,
        .background_empty = RGBA32(0x00, 0x00, 0x00, 0xFF),
        .background_overlay = RGBA32(0x00, 0x00, 0x00, 0xA0),
        .border = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
        .panel_top = K(0x00),
        .panel_bottom = K(0x00),
        .panel_edge = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
        .panel_shine = K(0x00),
        .separator = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
        .progressbar_bg = RGBA32(0x00, 0x00, 0x00, 0xFF),
        .progressbar_done = RGBA32(0x3B, 0x7C, 0xF5, 0xFF),
        .scrollbar_bg = RGBA32(0x3F, 0x3F, 0x3F, 0xFF),
        .scrollbar_inactive = RGBA32(0x5F, 0x5F, 0x5F, 0xFF),
        .scrollbar_position = RGBA32(0x7F, 0x7F, 0x7F, 0xFF),
        .dialog_bg = RGBA32(0x00, 0x00, 0x00, 0xFF),
        .boxart_loading = RGBA32(0x00, 0x00, 0x00, 0xFF),
        .highlight = RGBA32(0x7F, 0x7F, 0x7F, 0xFF),
        .highlight_edge = RGBA32(0x7F, 0x7F, 0x7F, 0xFF),
        .focus = RGBA32(0x7F, 0x7F, 0x7F, 0xFF),
        .tab_inactive_border = RGBA32(0x5F, 0x5F, 0x5F, 0xFF),
        .tab_active_border = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
        .tab_inactive_bg = RGBA32(0x3F, 0x3F, 0x3F, 0xFF),
        .tab_active_bg = RGBA32(0x6F, 0x6F, 0x6F, 0xFF),
        .text = {
            RGBA32(0xFF, 0xFF, 0xFF, 0xFF), RGBA32(0x70, 0xFF, 0x70, 0xFF), RGBA32(0x70, 0xBC, 0xFF, 0xFF),
            RGBA32(0xFF, 0xFF, 0x70, 0xFF), RGBA32(0xFF, 0x99, 0x00, 0xFF), RGBA32(0xFF, 0x40, 0x40, 0xFF),
            RGBA32(0xA0, 0xA0, 0xA0, 0xFF),
        },
    },
    [UI_THEME_GLASS] = {
        .id = UI_THEME_GLASS,
        .modern = true,
        .gradient_background = true,
        .pulsing_focus = false,
        .radius = 12,
        .background_empty = RGBA32(0x0B, 0x0B, 0x14, 0xFF),
        .background_overlay = RGBA32(0x00, 0x00, 0x00, 0x70),
        .gradient = {
            RGBA32(0x0B, 0x0B, 0x14, 0xFF),
            RGBA32(0xE8, 0x3E, 0x7E, 0xFF),
            RGBA32(0xF0, 0x9A, 0x30, 0xFF),
            RGBA32(0x5B, 0x2C, 0xE0, 0xFF),
        },
        .border = W(0x70),
        .panel_top = W(0x1C),
        .panel_bottom = K(0x38),
        .panel_edge = W(0x60),
        .panel_shine = W(0x90),
        .separator = W(0x40),
        .progressbar_bg = K(0x60),
        .progressbar_done = RGBA32(0xFF, 0xFF, 0xFF, 0xD0),
        .scrollbar_bg = W(0x18),
        .scrollbar_inactive = W(0x18),
        .scrollbar_position = W(0xB0),
        .dialog_bg = RGBA32(0x1C, 0x18, 0x2C, 0xFF),
        .boxart_loading = K(0x60),
        .highlight = W(0x50),
        .highlight_edge = W(0xC0),
        .focus = W(0xC0),
        .tab_inactive_border = W(0x40),
        .tab_active_border = W(0xA0),
        .tab_inactive_bg = W(0x1C),
        .tab_active_bg = W(0x58),
        .text = {
            RGBA32(0xFF, 0xFF, 0xFF, 0xFF), RGBA32(0x8C, 0xFF, 0xB0, 0xFF), RGBA32(0x9C, 0xD8, 0xFF, 0xFF),
            RGBA32(0xFF, 0xE8, 0x8C, 0xFF), RGBA32(0xFF, 0xC0, 0x78, 0xFF), RGBA32(0xFF, 0x80, 0x80, 0xFF),
            RGBA32(0xC8, 0xC4, 0xD8, 0xFF),
        },
    },
    [UI_THEME_CONSOLE_LIGHT] = {
        .id = UI_THEME_CONSOLE_LIGHT,
        .modern = true,
        .gradient_background = false,
        .pulsing_focus = true,
        .animated = true,
        .radius = 10,
        .background_empty = RGBA32(0xEC, 0xEC, 0xEF, 0xFF),
        .background_overlay = RGBA32(0xEC, 0xEC, 0xEF, 0xC8),
        .border = RGBA32(0xD4, 0xD5, 0xDA, 0xFF),
        .panel_top = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
        .panel_bottom = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
        .panel_edge = RGBA32(0xD4, 0xD5, 0xDA, 0xFF),
        .panel_shine = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
        .separator = RGBA32(0xDC, 0xDD, 0xE2, 0xFF),
        .progressbar_bg = RGBA32(0xDC, 0xDD, 0xE2, 0xFF),
        .progressbar_done = RGBA32(0x2F, 0x6B, 0xFF, 0xFF),
        .scrollbar_bg = RGBA32(0xE6, 0xE7, 0xEB, 0xFF),
        .scrollbar_inactive = RGBA32(0xE6, 0xE7, 0xEB, 0xFF),
        .scrollbar_position = RGBA32(0x9A, 0x9D, 0xA8, 0xFF),
        .dialog_bg = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
        .boxart_loading = RGBA32(0xDC, 0xDD, 0xE2, 0xFF),
        .highlight = RGBA32(0xE3, 0xEC, 0xFF, 0xFF),
        .highlight_edge = RGBA32(0x2F, 0x6B, 0xFF, 0xFF),
        .focus = RGBA32(0x2F, 0x6B, 0xFF, 0xFF),
        .tab_inactive_border = RGBA32(0xD4, 0xD5, 0xDA, 0xFF),
        .tab_active_border = RGBA32(0x2F, 0x6B, 0xFF, 0xFF),
        .tab_inactive_bg = RGBA32(0xDF, 0xE0, 0xE5, 0xFF),
        .tab_active_bg = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
        .text = {
            RGBA32(0x1D, 0x1E, 0x22, 0xFF), RGBA32(0x14, 0x80, 0x44, 0xFF), RGBA32(0x1F, 0x5F, 0xC8, 0xFF),
            RGBA32(0x9A, 0x62, 0x00, 0xFF), RGBA32(0xB8, 0x50, 0x00, 0xFF), RGBA32(0xC0, 0x24, 0x24, 0xFF),
            RGBA32(0x74, 0x77, 0x80, 0xFF),
        },
        .text_outline = RGBA32(0xFF, 0xFF, 0xFF, 0xFF),
    },
    [UI_THEME_CONSOLE_DARK] = {
        .id = UI_THEME_CONSOLE_DARK,
        .modern = true,
        .gradient_background = false,
        .pulsing_focus = true,
        .animated = true,
        .radius = 10,
        .background_empty = RGBA32(0x26, 0x27, 0x2C, 0xFF),
        .background_overlay = RGBA32(0x26, 0x27, 0x2C, 0xC0),
        .border = RGBA32(0x44, 0x46, 0x4E, 0xFF),
        .panel_top = RGBA32(0x33, 0x35, 0x3B, 0xFF),
        .panel_bottom = RGBA32(0x33, 0x35, 0x3B, 0xFF),
        .panel_edge = RGBA32(0x44, 0x46, 0x4E, 0xFF),
        .panel_shine = RGBA32(0x3E, 0x40, 0x47, 0xFF),
        .separator = RGBA32(0x44, 0x46, 0x4E, 0xFF),
        .progressbar_bg = RGBA32(0x44, 0x46, 0x4E, 0xFF),
        .progressbar_done = RGBA32(0x4C, 0x9A, 0xFF, 0xFF),
        .scrollbar_bg = RGBA32(0x3C, 0x3E, 0x45, 0xFF),
        .scrollbar_inactive = RGBA32(0x3C, 0x3E, 0x45, 0xFF),
        .scrollbar_position = RGBA32(0x8A, 0x8D, 0x98, 0xFF),
        .dialog_bg = RGBA32(0x33, 0x35, 0x3B, 0xFF),
        .boxart_loading = RGBA32(0x3C, 0x3E, 0x45, 0xFF),
        .highlight = RGBA32(0x45, 0x48, 0x54, 0xFF),
        .highlight_edge = RGBA32(0x4C, 0x9A, 0xFF, 0xFF),
        .focus = RGBA32(0x4C, 0x9A, 0xFF, 0xFF),
        .tab_inactive_border = RGBA32(0x44, 0x46, 0x4E, 0xFF),
        .tab_active_border = RGBA32(0x4C, 0x9A, 0xFF, 0xFF),
        .tab_inactive_bg = RGBA32(0x33, 0x35, 0x3B, 0xFF),
        .tab_active_bg = RGBA32(0x4A, 0x4D, 0x57, 0xFF),
        .text = {
            RGBA32(0xF1, 0xF1, 0xF4, 0xFF), RGBA32(0x7C, 0xE6, 0x9C, 0xFF), RGBA32(0x8C, 0xC4, 0xFF, 0xFF),
            RGBA32(0xFF, 0xD8, 0x6A, 0xFF), RGBA32(0xFF, 0xA8, 0x5A, 0xFF), RGBA32(0xFF, 0x78, 0x78, 0xFF),
            RGBA32(0xA3, 0xA5, 0xAE, 0xFF),
        },
    },
    [UI_THEME_SHOWCASE] = {
        .id = UI_THEME_SHOWCASE,
        .modern = true,
        .gradient_background = false,
        .pulsing_focus = false,
        .animated = true,
        .radius = 10,
        .background_empty = RGBA32(0x0F, 0x10, 0x14, 0xFF),
        .background_overlay = RGBA32(0x0F, 0x10, 0x14, 0xC0),
        .border = RGBA32(0x44, 0x46, 0x4E, 0xFF),
        .panel_top = RGBA32(0x1D, 0x1F, 0x25, 0xFF),
        .panel_bottom = RGBA32(0x17, 0x18, 0x1D, 0xFF),
        .panel_edge = RGBA32(0x2E, 0x30, 0x38, 0xFF),
        .panel_shine = RGBA32(0x3E, 0x40, 0x47, 0xFF),
        .separator = RGBA32(0x2A, 0x2C, 0x33, 0xFF),
        .progressbar_bg = RGBA32(0x44, 0x46, 0x4E, 0xFF),
        .progressbar_done = RGBA32(0x4C, 0x9A, 0xFF, 0xFF),
        .scrollbar_bg = RGBA32(0x3C, 0x3E, 0x45, 0xFF),
        .scrollbar_inactive = RGBA32(0x3C, 0x3E, 0x45, 0xFF),
        .scrollbar_position = RGBA32(0x8A, 0x8D, 0x98, 0xFF),
        .dialog_bg = RGBA32(0x1D, 0x1F, 0x25, 0xFF),
        .boxart_loading = RGBA32(0x3C, 0x3E, 0x45, 0xFF),
        .highlight = RGBA32(0x2C, 0x2F, 0x3A, 0xFF),
        .highlight_edge = RGBA32(0x7A, 0x7E, 0x8C, 0xFF),
        .focus = RGBA32(0xF2, 0xF2, 0xF5, 0xFF),
        .tab_inactive_border = RGBA32(0x44, 0x46, 0x4E, 0xFF),
        .tab_active_border = RGBA32(0x4C, 0x9A, 0xFF, 0xFF),
        .tab_inactive_bg = RGBA32(0x33, 0x35, 0x3B, 0xFF),
        .tab_active_bg = RGBA32(0x4A, 0x4D, 0x57, 0xFF),
        .text = {
            RGBA32(0xF1, 0xF1, 0xF4, 0xFF), RGBA32(0x7C, 0xE6, 0x9C, 0xFF), RGBA32(0x8C, 0xC4, 0xFF, 0xFF),
            RGBA32(0xFF, 0xD8, 0x6A, 0xFF), RGBA32(0xFF, 0xA8, 0x5A, 0xFF), RGBA32(0xFF, 0x78, 0x78, 0xFF),
            RGBA32(0xA3, 0xA5, 0xAE, 0xFF),
        },
    },
};

static const char *theme_names[UI_THEME_COUNT] = {
    [UI_THEME_CLASSIC] = "Classic",
    [UI_THEME_GLASS] = "Liquid Glass",
    [UI_THEME_CONSOLE_LIGHT] = "Console Light",
    [UI_THEME_CONSOLE_DARK] = "Console Dark",
    [UI_THEME_SHOWCASE] = "Showcase",
};

static const ui_theme_t *current = &themes[UI_THEME_CLASSIC];
static uint32_t frame_counter = 0;
static int animation_fps = 60;

static void apply_fps_limit (void) {
    // The console themes animate a lot; give them up to 60 fps if wanted.
    display_set_fps_limit((current->animated && animation_fps == 60) ? 60.0f : 30.0f);
}

void ui_theme_set_animation_fps(int fps) {
    animation_fps = (fps == 30) ? 30 : 60;
    apply_fps_limit();
}

const ui_theme_t *ui_theme(void) {
    return current;
}

ui_theme_id_t ui_theme_get_id(void) {
    return current->id;
}

const char *ui_theme_name(ui_theme_id_t id) {
    if (id < 0 || id >= UI_THEME_COUNT) {
        return theme_names[UI_THEME_CLASSIC];
    }
    return theme_names[id];
}

void ui_theme_set(ui_theme_id_t id) {
    if (id < 0 || id >= UI_THEME_COUNT) {
        id = UI_THEME_CLASSIC;
    }
    current = &themes[id];
    sound_set_sfx_style(current->modern);
    apply_fps_limit();
    fonts_apply_theme(current->text, current->text_outline);
}

void ui_theme_tick(void) {
    frame_counter++;
}

color_t ui_theme_focus_color(void) {
    color_t c = current->focus;
    if (!current->pulsing_focus) {
        return c;
    }
    // Pulse between the focus color and a lighter tint, ~1.3 s period at 60 fps.
    // Time based, so the pulse speed does not depend on the frame rate (1.4 s period).
    const uint64_t period = (uint64_t) (TICKS_PER_SECOND * 1.4);
    float phase = (float) (get_ticks() % period) / (float) period;
    float t = 0.5f - 0.5f * cosf(phase * 2.0f * (float) M_PI);
    float k = t * 0.55f;
    color_t tint = (current->id == UI_THEME_CONSOLE_LIGHT) ? RGBA32(0xFF, 0xFF, 0xFF, 0xFF) : RGBA32(0xC8, 0xE0, 0xFF, 0xFF);
    return RGBA32(
        (uint8_t)(c.r + (tint.r - c.r) * k),
        (uint8_t)(c.g + (tint.g - c.g) * k),
        (uint8_t)(c.b + (tint.b - c.b) * k),
        0xFF
    );
}

float ui_theme_ease(float current_value, float target) {
    float diff = target - current_value;
    if (fabsf(diff) < 0.5f) {
        return target;
    }
    return current_value + diff * 0.35f;
}
