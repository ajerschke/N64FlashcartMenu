/**
 * @file common.c
 * @brief Common UI components implementation
 * @ingroup ui_components
 */

#include <stdarg.h>

#include "../ui_components.h"
#include "../fonts.h"
#include "constants.h"
#include "../i18n.h"

/**
 * @brief Draw a box with the specified color.
 * 
 * @param x0 The x-coordinate of the top-left corner.
 * @param y0 The y-coordinate of the top-left corner.
 * @param x1 The x-coordinate of the bottom-right corner.
 * @param y1 The y-coordinate of the bottom-right corner.
 * @param color The color of the box.
 */
#include <math.h>

static inline int clamp_radius (int x0, int y0, int x1, int y1, int r) {
    int w = x1 - x0;
    int h = y1 - y0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    return r < 0 ? 0 : r;
}

static inline int corner_inset (int r, int row) {
    float d = (float) r - (float) row - 0.5f;
    return r - (int) (sqrtf((float) (r * r) - d * d) + 0.5f);
}

static void blend_mode_begin (void) {
    rdpq_mode_push();
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
    rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
    rdpq_mode_dithering(DITHER_SQUARE_SQUARE);
}

static void blend_mode_end (void) {
    rdpq_mode_pop();
}

static void rect_raw (int x0, int y0, int x1, int y1) {
    if (x1 > x0 && y1 > y0) {
        rdpq_fill_rectangle(x0, y0, x1, y1);
    }
}

static inline color_t color_lerp (color_t a, color_t b, float t) {
    return RGBA32(
        (uint8_t) (a.r + (b.r - a.r) * t),
        (uint8_t) (a.g + (b.g - a.g) * t),
        (uint8_t) (a.b + (b.b - a.b) * t),
        (uint8_t) (a.a + (b.a - a.a) * t)
    );
}

void ui_components_rounded_box_draw_gradient (int x0, int y0, int x1, int y1, int r, color_t top, color_t bottom, int split_y) {
    // Vertical gradient from top (at y0) to bottom (at split_y and below), drawn in thin strips.
    r = clamp_radius(x0, y0, x1, y1, r);
    bool flat = color_to_packed32(top) == color_to_packed32(bottom);
    int span = split_y - y0;
    if (span < 1) span = 1;
    blend_mode_begin();
    uint32_t last = color_to_packed32(top);
    rdpq_set_prim_color(top);
    const int strip = 3;
    for (int y = y0; y < y1; ) {
        int h;
        int dx = 0;
        if (y < y0 + r) {
            dx = corner_inset(r, y - y0);
            h = 1;
        } else if (y >= y1 - r) {
            dx = corner_inset(r, y1 - 1 - y);
            h = 1;
        } else if (flat) {
            h = (y1 - r) - y;
        } else {
            h = strip;
            if (y + h > y1 - r) h = (y1 - r) - y;
        }
        if (!flat) {
            float t = (float) (y - y0) / (float) span;
            if (t > 1.0f) t = 1.0f;
            color_t c = color_lerp(top, bottom, t);
            uint32_t packed = color_to_packed32(c);
            if (packed != last) {
                rdpq_set_prim_color(c);
                last = packed;
            }
        }
        rect_raw(x0 + dx, y, x1 - dx, y + h);
        y += h;
    }
    blend_mode_end();
}

void ui_components_rounded_box_draw (int x0, int y0, int x1, int y1, int r, color_t color) {
    ui_components_rounded_box_draw_gradient(x0, y0, x1, y1, r, color, color, y1);
}

void ui_components_rounded_outline_draw (int x0, int y0, int x1, int y1, int r, int t, color_t color) {
    r = clamp_radius(x0, y0, x1, y1, r);
    if (t < 1) t = 1;
    if (r < t) r = t;
    blend_mode_begin();
    rdpq_set_prim_color(color);
    for (int i = 0; i < r; i++) {
        int dx_out = corner_inset(r, i);
        int ys[2] = { y0 + i, y1 - 1 - i };
        for (int k = 0; k < 2; k++) {
            int y = ys[k];
            if (i < t) {
                rect_raw(x0 + dx_out, y, x1 - dx_out, y + 1);
            } else {
                int dx_in = t + corner_inset(r - t, i - t);
                if (dx_in < dx_out + 1) dx_in = dx_out + 1;
                rect_raw(x0 + dx_out, y, x0 + dx_in, y + 1);
                rect_raw(x1 - dx_in, y, x1 - dx_out, y + 1);
            }
        }
    }
    rect_raw(x0, y0 + r, x0 + t, y1 - r);
    rect_raw(x1 - t, y0 + r, x1, y1 - r);
    blend_mode_end();
}

void ui_components_panel_draw (int x0, int y0, int x1, int y1) {
    const ui_theme_t *th = ui_theme();
    int r = th->radius;
    ui_components_rounded_box_draw_gradient(x0, y0, x1, y1, r, th->panel_top, th->panel_bottom, y1);
    ui_components_rounded_outline_draw(x0, y0, x1, y1, r, 1, th->panel_edge);
    if (th->gradient_background) {
        ui_components_box_draw(x0 + r, y0 + 1, x1 - r, y0 + 2, th->panel_shine);
    }
}

void ui_components_highlight_draw (int x0, int y0, int x1, int y1) {
    const ui_theme_t *th = ui_theme();
    if (!th->modern) {
        ui_components_box_draw(x0, y0, x1, y1, th->highlight);
        return;
    }
    int r = (y1 - y0) / 2;
    if (r > 8) r = 8;
    ui_components_rounded_box_draw(x0, y0, x1, y1, r, th->highlight);
    if (th->pulsing_focus) {
        ui_components_rounded_outline_draw(x0 - 2, y0 - 2, x1 + 2, y1 + 2, r + 2, 2, ui_theme_focus_color());
    } else {
        ui_components_rounded_outline_draw(x0, y0, x1, y1, r, 1, th->highlight_edge);
        ui_components_box_draw(x0 + r, y0 + 1, x1 - r, y0 + 2, th->panel_shine);
    }
}

void ui_components_box_draw (int x0, int y0, int x1, int y1, color_t color) {
    if (color.a == 0xFF) {
        rdpq_mode_push();
            rdpq_set_mode_fill(color);
            rdpq_fill_rectangle(x0, y0, x1, y1);
        rdpq_mode_pop();
    } else if (color.a != 0x00) {
        blend_mode_begin();
            rdpq_set_prim_color(color);
            rect_raw(x0, y0, x1, y1);
        blend_mode_end();
    }
}

/**
 * @brief Draw a border with the specified color.
 * 
 * @param x0 The x-coordinate of the top-left corner.
 * @param y0 The y-coordinate of the top-left corner.
 * @param x1 The x-coordinate of the bottom-right corner.
 * @param y1 The y-coordinate of the bottom-right corner.
 * @param color The color of the border.
 */
static void ui_components_border_draw_internal (int x0, int y0, int x1, int y1, color_t color) {
    rdpq_mode_push();
        rdpq_set_mode_fill(color);
        rdpq_fill_rectangle(x0 - BORDER_THICKNESS, y0 - BORDER_THICKNESS, x1 + BORDER_THICKNESS, y0);
        rdpq_fill_rectangle(x0 - BORDER_THICKNESS, y1, x1 + BORDER_THICKNESS, y1 + BORDER_THICKNESS);
        rdpq_fill_rectangle(x0 - BORDER_THICKNESS, y0, x0, y1);
        rdpq_fill_rectangle(x1, y0, x1 + BORDER_THICKNESS, y1);
    rdpq_mode_pop();
}

/**
 * @brief Draw a border with the default border color.
 * 
 * @param x0 The x-coordinate of the top-left corner.
 * @param y0 The y-coordinate of the top-left corner.
 * @param x1 The x-coordinate of the bottom-right corner.
 * @param y1 The y-coordinate of the bottom-right corner.
 */
void ui_components_border_draw (int x0, int y0, int x1, int y1) {
    const ui_theme_t *th = ui_theme();
    if (th->modern) {
        ui_components_rounded_outline_draw(x0 - 1, y0 - 1, x1 + 1, y1 + 1, th->radius / 2 + 1, 1, th->panel_edge);
        return;
    }
    ui_components_border_draw_internal(x0, y0, x1, y1, BORDER_COLOR);
}

/**
 * @brief Draw the layout with tabs.
 */
void ui_components_layout_draw_tabbed (void) {
    if (ui_theme()->modern) {
        ui_components_panel_draw(VISIBLE_AREA_X0, VISIBLE_AREA_Y0 + TAB_HEIGHT + BORDER_THICKNESS, VISIBLE_AREA_X1, VISIBLE_AREA_Y1);
        ui_components_box_draw(VISIBLE_AREA_X0 + 12, LAYOUT_ACTIONS_SEPARATOR_Y + 1, VISIBLE_AREA_X1 - 12, LAYOUT_ACTIONS_SEPARATOR_Y + 2, ui_theme()->separator);
        return;
    }

    ui_components_border_draw(
        VISIBLE_AREA_X0,
        VISIBLE_AREA_Y0 + TAB_HEIGHT + BORDER_THICKNESS,
        VISIBLE_AREA_X1,
        VISIBLE_AREA_Y1
    );

    ui_components_box_draw(
        VISIBLE_AREA_X0,
        LAYOUT_ACTIONS_SEPARATOR_Y,
        VISIBLE_AREA_X1,
        LAYOUT_ACTIONS_SEPARATOR_Y + BORDER_THICKNESS,
        BORDER_COLOR
    );
}

/**
 * @brief Draw the layout.
 */
void ui_components_layout_draw (void) {
    if (ui_theme()->modern) {
        ui_components_panel_draw(VISIBLE_AREA_X0, VISIBLE_AREA_Y0, VISIBLE_AREA_X1, VISIBLE_AREA_Y1);
        ui_components_box_draw(VISIBLE_AREA_X0 + 12, LAYOUT_ACTIONS_SEPARATOR_Y + 1, VISIBLE_AREA_X1 - 12, LAYOUT_ACTIONS_SEPARATOR_Y + 2, ui_theme()->separator);
        return;
    }

    ui_components_border_draw(
        VISIBLE_AREA_X0,
        VISIBLE_AREA_Y0,
        VISIBLE_AREA_X1,
        VISIBLE_AREA_Y1
    );
    ui_components_box_draw(
        VISIBLE_AREA_X0,
        LAYOUT_ACTIONS_SEPARATOR_Y,
        VISIBLE_AREA_X1,
        LAYOUT_ACTIONS_SEPARATOR_Y + BORDER_THICKNESS,
        BORDER_COLOR
    );
}

/**
 * @brief Draw a progress bar.
 * 
 * @param x0 The x-coordinate of the top-left corner.
 * @param y0 The y-coordinate of the top-left corner.
 * @param x1 The x-coordinate of the bottom-right corner.
 * @param y1 The y-coordinate of the bottom-right corner.
 * @param progress The progress value (0.0 to 1.0).
 */
void ui_components_progressbar_draw (int x0, int y0, int x1, int y1, float progress) {
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    float progress_width = progress * (x1 - x0);

    if (ui_theme()->modern) {
        int r = (y1 - y0) / 2;
        if (r > 8) r = 8;
        ui_components_rounded_box_draw(x0, y0, x1, y1, r, PROGRESSBAR_BG_COLOR);
        if (progress_width >= 1.0f) {
            ui_components_rounded_box_draw(x0, y0, x0 + (int) progress_width, y1, r, PROGRESSBAR_DONE_COLOR);
        }
        return;
    }

    ui_components_box_draw(x0, y0, x0 + progress_width, y1, PROGRESSBAR_DONE_COLOR);
    ui_components_box_draw(x0 + progress_width, y0, x1, y1, PROGRESSBAR_BG_COLOR);
}

/**
 * @brief Draw a seek bar.
 * 
 * @param position The position value (0.0 to 1.0).
 */
void ui_components_seekbar_draw (float position) {
    int x0 = SEEKBAR_X;
    int y0 = SEEKBAR_Y;
    int x1 = SEEKBAR_X + SEEKBAR_WIDTH;
    int y1 = SEEKBAR_Y + SEEKBAR_HEIGHT;

    ui_components_border_draw(x0, y0, x1, y1);
    ui_components_progressbar_draw(x0, y0, x1, y1, position);
}

/**
 * @brief Draw a loader.
 * 
 * @param progress The progress value (0.0 to 1.0).
 * @param msg The message to display truncated to 30 characters.
 */
void ui_components_loader_draw (float progress, const char *msg) {
    int x0 = LOADER_X;
    int y0 = LOADER_Y;
    int x1 = LOADER_X + LOADER_WIDTH;
    int y1 = LOADER_Y + LOADER_HEIGHT;

    ui_components_border_draw(x0, y0, x1, y1);
    ui_components_progressbar_draw(x0, y0, x1, y1, progress);

    if (msg != NULL) {
        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_CENTER,
            "\n%.30s",
            msg
        );
    }
}

/**
 * @brief Draw a scrollbar.
 * 
 * @param x The x-coordinate of the top-left corner.
 * @param y The y-coordinate of the top-left corner.
 * @param width The width of the scrollbar.
 * @param height The height of the scrollbar.
 * @param position The current position.
 * @param items The total number of items.
 * @param visible_items The number of visible items.
 */
void ui_components_scrollbar_draw (int x, int y, int width, int height, int position, int items, int visible_items) {
    if (ui_theme()->modern) {
        int tx0 = x + (width / 2) - 2;
        int tx1 = tx0 + 4;
        int ty0 = y + 6;
        int th = height - 12;
        ui_components_rounded_box_draw(tx0, ty0, tx1, ty0 + th, 2, SCROLLBAR_BG_COLOR);
        if (items > 1 && items > visible_items) {
            int scroll_height = (int) ((visible_items / (float) (items)) * th);
            if (scroll_height < 8) scroll_height = 8;
            float scroll_position = ((position / (float) (items - 1)) * (th - scroll_height));
            ui_components_rounded_box_draw(tx0, ty0 + (int) scroll_position, tx1, ty0 + (int) scroll_position + scroll_height, 2, SCROLLBAR_POSITION_COLOR);
        }
        return;
    }

    if (items <= 1 || items <= visible_items) {
        ui_components_box_draw(x, y, x + width, y + height, SCROLLBAR_INACTIVE_COLOR);
    } else {
        int scroll_height = (int) ((visible_items / (float) (items)) * height);
        float scroll_position = ((position / (float) (items - 1)) * (height - scroll_height));

        ui_components_box_draw(x, y, x + width, y + height, SCROLLBAR_BG_COLOR);
        ui_components_box_draw(x, y + scroll_position, x + width, y + scroll_position + scroll_height, SCROLLBAR_POSITION_COLOR);
    }
}

/**
 * @brief Draw a list scrollbar.
 * 
 * @param position The current position.
 * @param items The total number of items.
 * @param visible_items The number of visible items.
 */
void ui_components_list_scrollbar_draw (int position, int items, int visible_items) {
    ui_components_scrollbar_draw(
        LIST_SCROLLBAR_X,
        LIST_SCROLLBAR_Y,
        LIST_SCROLLBAR_WIDTH,
        LIST_SCROLLBAR_HEIGHT,
        position,
        items,
        visible_items
    );
}

/**
 * @brief Draw a dialog box.
 * 
 * @param width The width of the dialog box.
 * @param height The height of the dialog box.
 */
void ui_components_dialog_draw (int width, int height) {
    int x0 = DISPLAY_CENTER_X - (width / 2);
    int y0 = DISPLAY_CENTER_Y - (height / 2);
    int x1 = DISPLAY_CENTER_X + (width / 2);
    int y1 = DISPLAY_CENTER_Y + (height / 2);

    const ui_theme_t *th = ui_theme();
    if (th->modern) {
        int r = th->radius + 4;
        ui_components_rounded_box_draw(x0 - 8, y0 - 8, x1 + 8, y1 + 8, r, DIALOG_BG_COLOR);
        ui_components_rounded_outline_draw(x0 - 8, y0 - 8, x1 + 8, y1 + 8, r, 1, th->panel_edge);
        if (th->gradient_background) {
            ui_components_box_draw(x0 - 8 + r, y0 - 7, x1 + 8 - r, y0 - 6, th->panel_shine);
        }
        return;
    }

    ui_components_border_draw(x0, y0, x1, y1);
    ui_components_box_draw(x0, y0, x1, y1, DIALOG_BG_COLOR);
}

/**
 * @brief Draw a message box with formatted text.
 * 
 * @param fmt The format string.
 * @param ... The format arguments.
 */
void ui_components_messagebox_draw (char *fmt, ...) {
    char buffer[512];
    size_t nbytes = sizeof(buffer);

    va_list va;
    va_start(va, fmt);
    char *formatted = vasnprintf(buffer, &nbytes, tr(fmt), va);
    va_end(va);

    int paragraph_nbytes = nbytes;

    rdpq_paragraph_t *paragraph = rdpq_paragraph_build(&(rdpq_textparms_t) {
        .width = MESSAGEBOX_MAX_WIDTH,
        .height = VISIBLE_AREA_HEIGHT,
        .align = ALIGN_CENTER,
        .valign = VALIGN_CENTER,
        .wrap = WRAP_WORD,
        .line_spacing = TEXT_LINE_SPACING_ADJUST,
    }, FNT_DEFAULT, formatted, &paragraph_nbytes);

    if (formatted != buffer) {
        free(formatted);
    }

    ui_components_dialog_draw(
        paragraph->bbox.x1 - paragraph->bbox.x0 + MESSAGEBOX_MARGIN,
        paragraph->bbox.y1 - paragraph->bbox.y0 + MESSAGEBOX_MARGIN
    );

    rdpq_paragraph_render(paragraph, DISPLAY_CENTER_X - (MESSAGEBOX_MAX_WIDTH / 2), VISIBLE_AREA_Y0);

    rdpq_paragraph_free(paragraph);
}

/**
 * @brief Draw the main text with formatted content.
 * 
 * @param style The font style.
 * @param align The horizontal alignment.
 * @param valign The vertical alignment.
 * @param fmt The format string.
 * @param ... The format arguments.
 */
void ui_components_main_text_draw (menu_font_type_t style, rdpq_align_t align, rdpq_valign_t valign, char *fmt, ...) {
    char buffer[1024];
    size_t nbytes = sizeof(buffer);

    va_list va;
    va_start(va, fmt);
    char *formatted = vasnprintf(buffer, &nbytes, tr(fmt), va);
    va_end(va);

    rdpq_text_printn(
        &(rdpq_textparms_t) {
            .style_id = style,
            .width = VISIBLE_AREA_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2),
            .height = LAYOUT_ACTIONS_SEPARATOR_Y - OVERSCAN_HEIGHT - (TEXT_MARGIN_VERTICAL * 2),
            .align = align,
            .valign = valign,
            .wrap = WRAP_WORD,
            .line_spacing = TEXT_LINE_SPACING_ADJUST,
        },
        FNT_DEFAULT,
        VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
        VISIBLE_AREA_Y0 + TEXT_MARGIN_VERTICAL + TEXT_OFFSET_VERTICAL,
        formatted,
        nbytes
    );

    if (formatted != buffer) {
        free(formatted);
    }
}

/**
 * @brief Draw the actions bar text with formatted content.
 * 
 * @param style The font style.
 * @param align The horizontal alignment.
 * @param valign The vertical alignment.
 * @param fmt The format string.
 * @param ... The format arguments.
 */
void ui_components_actions_bar_text_draw (menu_font_type_t style, rdpq_align_t align, rdpq_valign_t valign, char *fmt, ...) {
    char buffer[256];
    size_t nbytes = sizeof(buffer);

    va_list va;
    va_start(va, fmt);
    char *formatted = vasnprintf(buffer, &nbytes, tr(fmt), va);
    va_end(va);

    rdpq_text_printn(
        &(rdpq_textparms_t) {
            .style_id = style,
            .width = VISIBLE_AREA_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2),
            .height = VISIBLE_AREA_Y1 - LAYOUT_ACTIONS_SEPARATOR_Y - BORDER_THICKNESS - (TEXT_MARGIN_VERTICAL * 2),
            .align = align,
            .valign = valign,
            .wrap = WRAP_ELLIPSES,
            .line_spacing = TEXT_LINE_SPACING_ADJUST,
        },
        FNT_DEFAULT,
        VISIBLE_AREA_X0 + TEXT_MARGIN_HORIZONTAL,
        LAYOUT_ACTIONS_SEPARATOR_Y + BORDER_THICKNESS + TEXT_MARGIN_VERTICAL + TEXT_OFFSET_VERTICAL,
        formatted,
        nbytes
    );

    if (formatted != buffer) {
        free(formatted);
    }
}

/**
 * @brief Draw the tabs.
 * 
 * @param text Array of tab text.
 * @param count Number of tabs.
 * @param selected Index of the selected tab.
 * @param width Width of each tab.
 */
void ui_components_tabs_draw(const char **text, int count, int selected, float width ) {
    if (ui_theme()->modern) {
        static float anim_x = -1000.0f;
        const ui_theme_t *th = ui_theme();
        float x0 = VISIBLE_AREA_X0;
        float total = width * count;
        float target = x0 + width * (selected < 0 ? 0 : selected);
        if (anim_x < x0 - 1.0f || anim_x > x0 + total) {
            anim_x = target;
        }
        anim_x = ui_theme_ease(anim_x, target);

        ui_components_rounded_box_draw((int) x0, OVERSCAN_HEIGHT - 2, (int) (x0 + total), OVERSCAN_HEIGHT + TAB_HEIGHT + 1, 11, th->tab_inactive_bg);
        if (selected >= 0 && selected < count) {
            int px0 = (int) anim_x + 2;
            int px1 = (int) (anim_x + width) - 2;
            ui_components_rounded_box_draw(px0, OVERSCAN_HEIGHT, px1, OVERSCAN_HEIGHT + TAB_HEIGHT - 1, 9, th->tab_active_bg);
            ui_components_rounded_outline_draw(px0, OVERSCAN_HEIGHT, px1, OVERSCAN_HEIGHT + TAB_HEIGHT - 1, 9, 1, th->tab_active_border);
        }

        rdpq_textparms_t parms = {
            .width = width,
            .height = 24,
            .align = ALIGN_CENTER,
            .wrap = WRAP_NONE
        };
        for (int i = 0; i < count; i++) {
            parms.style_id = (i == selected) ? STL_DEFAULT : STL_GRAY;
            rdpq_text_print(&parms, FNT_DEFAULT, x0 + width * i, OVERSCAN_HEIGHT, tr(text[i]));
        }
        return;
    }

    float starting_x = VISIBLE_AREA_X0;

    float x = starting_x;
    float y = OVERSCAN_HEIGHT;    
    float height = TAB_HEIGHT;

    // first draw the tabs that are not selected
    for(int i=0;i< count;i++) {
        if(i != selected) {
            float tab_y = y + BORDER_THICKNESS;
            float tab_height = height - BORDER_THICKNESS;
            ui_components_box_draw(
                x,
                tab_y,
                x + width,
                tab_y + tab_height,
                TAB_INACTIVE_BACKGROUND_COLOR
            );

            ui_components_border_draw_internal(
                x,
                tab_y,
                x + width,
                tab_y + tab_height,
                TAB_INACTIVE_BORDER_COLOR
            );
        }
        x += width;
    }
    
    // draw the selected tab (so it shows up on top of the others)
    if(selected >= 0 && selected < count) {
        x = starting_x + (width * selected);

        ui_components_box_draw(
            x,
            y,
            x + width,
            y + height,
            TAB_ACTIVE_BACKGROUND_COLOR
        );

        ui_components_border_draw_internal(
            x,
            y,
            x + width,
            y + height,
            TAB_ACTIVE_BORDER_COLOR
        );
    }

    // write the text on the tabs
    rdpq_textparms_t tab_textparms = {
        .width = width,
        .height = 24,
        .align = ALIGN_CENTER,
        .wrap = WRAP_NONE
    };
    x = starting_x;
    for(int i=0;i< count;i++) {
        float text_y = y + (i == selected ? 0 : BORDER_THICKNESS / 2.0f);
        rdpq_text_print(
            &tab_textparms,
            FNT_DEFAULT,
            x,
            text_y,
            tr(text[i])
        );
        x += width;
    }
}

void ui_component_value_editor(const char **header_text, const char **value_text, int count, int selected, float width_adjustment ) {
    float field_width = (VISIBLE_AREA_WIDTH - (TEXT_MARGIN_HORIZONTAL * 2)) / width_adjustment;
    float starting_x = DISPLAY_CENTER_X - (field_width * count / 2.0f);

    float x = starting_x;
    float y = DISPLAY_CENTER_Y;    
    float height = TAB_HEIGHT;

    // first draw the values that are not selected
    for(int i=0;i< count;i++) {
        if(i != selected) {
            ui_components_box_draw(
                x,
                y,
                x + field_width,
                y + height + 24,
                TAB_INACTIVE_BACKGROUND_COLOR
            );
        }
        x += field_width;
    }
    
    // draw the selected value (so it shows up on top of the others)
    if(selected >= 0 && selected < count) {
        x = starting_x + (field_width * selected);

        ui_components_box_draw(
            x,
            y,
            x + field_width,
            y + height + 24,
            TAB_ACTIVE_BACKGROUND_COLOR
        );
    }

    // write the text on the value boxes
    rdpq_textparms_t value_textparms = {
        .width = field_width,
        .height = 24,
        .align = ALIGN_CENTER,
        .wrap = WRAP_NONE
    };
    x = starting_x;
    for(int i=0;i< count;i++) {
        rdpq_text_print(
            &value_textparms,
            FNT_DEFAULT,
            x,
            y,
            header_text[i]
        );

        rdpq_text_print(
            &value_textparms,
            FNT_DEFAULT,
            x,
            y + 24,
            value_text[i]
        );
        x += field_width;
    }

    // draw the border around the value boxes
    ui_components_border_draw (starting_x, y, x, y + height + 24);
}
