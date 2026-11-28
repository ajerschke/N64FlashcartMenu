/**
 * @file theme.h
 * @brief Switchable UI themes (colors and drawing style).
 * @ingroup ui_components
 */

#ifndef COMPONENTS_THEME_H__
#define COMPONENTS_THEME_H__

#include <stdbool.h>
#include <libdragon.h>

/** @brief Available UI themes. Values are stored in config.ini, keep them stable. */
typedef enum {
    UI_THEME_CLASSIC = 0,   /**< Original look: black background, white borders */
    UI_THEME_GLASS,         /**< Translucent rounded panels over a soft gradient */
    UI_THEME_CONSOLE_LIGHT, /**< Flat, rounded, light console home screen look */
    UI_THEME_CONSOLE_DARK,  /**< Flat, rounded, dark console home screen look */
    UI_THEME_SHOWCASE,      /**< Big cover + fast game list, ambient colour from the cover */
    UI_THEME_COUNT,
} ui_theme_id_t;

/** @brief Theme description: every color the UI components use. */
typedef struct {
    ui_theme_id_t id;
    /** Rounded panels, thin outlines and animated highlights instead of the classic frame. */
    bool modern;
    /** Draw a procedural gradient when no background image is set. */
    bool gradient_background;
    /** Pulse the selection outline (console themes). */
    bool pulsing_focus;
    /** Animated layouts that benefit from 60 fps. */
    bool animated;
    /** Corner radius for panels (modern themes). */
    int radius;

    color_t background_empty;
    color_t background_overlay;
    color_t gradient[4]; /**< base, blob 1, blob 2, blob 3 */

    color_t border;
    color_t panel_top;
    color_t panel_bottom;
    color_t panel_edge;
    color_t panel_shine;
    color_t separator;

    color_t progressbar_bg;
    color_t progressbar_done;
    color_t scrollbar_bg;
    color_t scrollbar_inactive;
    color_t scrollbar_position;
    color_t dialog_bg;
    color_t boxart_loading;

    color_t highlight;
    color_t highlight_edge;
    color_t focus;

    color_t tab_inactive_border;
    color_t tab_active_border;
    color_t tab_inactive_bg;
    color_t tab_active_bg;

    /** Font style colors, indexed by menu_font_style_t. */
    color_t text[7];
    /** Font outline color (zero keeps the default dark outline). */
    color_t text_outline;
} ui_theme_t;

/** @brief Get the active theme. */
const ui_theme_t *ui_theme(void);

/** @brief Get the active theme id. */
ui_theme_id_t ui_theme_get_id(void);

/** @brief Switch theme (also updates font colors). Invalid ids fall back to classic. */
void ui_theme_set(ui_theme_id_t id);

/** @brief Preferred frame rate for animated themes (30 or 60); applied immediately. */
void ui_theme_set_animation_fps(int fps);

/** @brief Human readable theme name. */
const char *ui_theme_name(ui_theme_id_t id);

/** @brief Advance per-frame animation state; call once per drawn frame. */
void ui_theme_tick(void);

/** @brief Current color of a pulsing focus outline. */
color_t ui_theme_focus_color(void);

/** @brief Smoothly move a value towards a target (per-frame easing). */
float ui_theme_ease(float current, float target);

#endif /* COMPONENTS_THEME_H__ */
