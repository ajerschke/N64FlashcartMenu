#include "utils/fs.h"
#include "../../flashcart/flashcart.h"
#include "views.h"
#include <stdlib.h>
#include <string.h>


#include <math.h>
#include "../playtime.h"
#include "../sound.h"
#include "../png_decoder.h"
#include "../fonts.h"
#include "../ui_components/theme.h"
#include "../ui_components/constants.h"
#include "../ui_components.h"

/*
 * Startup animation: a four coloured cube spins in, settles in a three
 * quarter view and the menu name fades in below it. A custom logo at
 * menu/startup_logo.png replaces the cube and spins around its vertical axis.
 * Any button skips it.
 */

#define INTRO_LENGTH        (2.9f)
#define INTRO_LOGO_FILE     "/menu/startup_logo.png"

static bool intro_running = false;
static uint64_t intro_start = 0;
static surface_t *intro_logo = NULL;
static bool intro_logo_pending = false;
static float intro_wait = 0.0f;
static bool intro_chime = false;

static void intro_logo_loaded (png_err_t err, surface_t *image, void *data) {
    (void) data;
    intro_logo_pending = false;
    if (err == PNG_OK) {
        intro_logo = image;
    }
}

static float clamp01 (float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static float ease_out_cubic (float t) {
    t = clamp01(t);
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

static float ease_out_back (float t) {
    t = clamp01(t);
    const float c1 = 1.70158f, c3 = c1 + 1.0f;
    float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

static void intro_tri (float ax, float ay, float bx, float by, float cx, float cy) {
    float a[2] = { ax, ay }, b[2] = { bx, by }, c[2] = { cx, cy };
    rdpq_triangle(&TRIFMT_FILL, a, b, c);
}

static void intro_flat_begin (void) {
    rdpq_mode_push();
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
    rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
}

static void intro_box (float x0, float y0, float x1, float y1, color_t c) {
    rdpq_set_prim_color(c);
    intro_tri(x0, y0, x1, y0, x1, y1);
    intro_tri(x0, y0, x1, y1, x0, y1);
}

static void draw_cubelet (float cx, float cy, float size, const float m[3][3], const float c[3], float h, float alpha) {
    static const float v[8][3] = {
        { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 },
        { -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 },
    };
    static const int faces[6][4] = {
        { 0, 1, 2, 3 }, { 5, 4, 7, 6 }, { 4, 0, 3, 7 }, { 1, 5, 6, 2 }, { 4, 5, 1, 0 }, { 3, 2, 6, 7 },
    };
    // front, back, left, right, top, bottom
    static const uint8_t colors[6][3] = {
        { 0xF4, 0xB4, 0x00 }, { 0x1E, 0xA0, 0x4E }, { 0xE0, 0x2F, 0x3A },
        { 0x1E, 0xA0, 0x4E }, { 0x26, 0x6E, 0xF0 }, { 0xE0, 0x2F, 0x3A },
    };
    static const float normals[6][3] = {
        { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 },
    };
    float px[8], py[8];
    for (int i = 0; i < 8; i++) {
        float x = c[0] + v[i][0] * h, y = c[1] + v[i][1] * h, z = c[2] + v[i][2] * h;
        float rx = m[0][0] * x + m[0][1] * y + m[0][2] * z;
        float ry = m[1][0] * x + m[1][1] * y + m[1][2] * z;
        float rz = m[2][0] * x + m[2][1] * y + m[2][2] * z;
        float persp = 7.0f / (7.0f + rz);
        px[i] = cx + rx * size * persp;
        py[i] = cy + ry * size * persp;
    }
    // Light from the upper left, towards the viewer.
    const float lx = -0.40f, ly = -0.70f, lz = -0.59f;
    uint8_t a = (uint8_t) (alpha * 255.0f);
    for (int f = 0; f < 6; f++) {
        const int *q = faces[f];
        float ux = px[q[1]] - px[q[0]], uy = py[q[1]] - py[q[0]];
        float wx = px[q[2]] - px[q[0]], wy = py[q[2]] - py[q[0]];
        if (ux * wy - uy * wx <= 0.0f) {
            continue;   // facing away
        }
        const float *n = normals[f];
        float nx = m[0][0] * n[0] + m[0][1] * n[1] + m[0][2] * n[2];
        float ny = m[1][0] * n[0] + m[1][1] * n[1] + m[1][2] * n[2];
        float nz = m[2][0] * n[0] + m[2][1] * n[1] + m[2][2] * n[2];
        float d = nx * lx + ny * ly + nz * lz;
        float shade = 0.62f + 0.38f * (d > 0.0f ? d : 0.0f);
        rdpq_set_prim_color(RGBA32((uint8_t) (colors[f][0] * shade), (uint8_t) (colors[f][1] * shade), (uint8_t) (colors[f][2] * shade), a));
        intro_tri(px[q[0]], py[q[0]], px[q[1]], py[q[1]], px[q[2]], py[q[2]]);
        intro_tri(px[q[0]], py[q[0]], px[q[2]], py[q[2]], px[q[3]], py[q[3]]);
    }
}

static void draw_cube (float cx, float cy, float size, float ay, float ax, float spread, float alpha) {
    // 2x2x2 cubelets that fly together while the whole cube spins.
    float sy = sinf(ay), cyy = cosf(ay), sx = sinf(ax), cxx = cosf(ax);
    // Rotation: first around Y, then around X.
    const float m[3][3] = {
        { cyy, 0.0f, sy },
        { sx * sy, cxx, -sx * cyy },
        { -cxx * sy, sx, cxx * cyy },
    };
    float centers[8][3];
    float depth[8];
    int order[8];
    float off = 0.5f + spread;
    for (int k = 0; k < 8; k++) {
        centers[k][0] = (k & 1) ? off : -off;
        centers[k][1] = (k & 2) ? off : -off;
        centers[k][2] = (k & 4) ? off : -off;
        depth[k] = m[2][0] * centers[k][0] + m[2][1] * centers[k][1] + m[2][2] * centers[k][2];
        order[k] = k;
    }
    // Painter's order: far cubelets first.
    for (int a = 0; a < 8; a++) {
        for (int b = a + 1; b < 8; b++) {
            if (depth[order[b]] > depth[order[a]]) {
                int t = order[a]; order[a] = order[b]; order[b] = t;
            }
        }
    }
    for (int k = 0; k < 8; k++) {
        draw_cubelet(cx, cy, size, m, centers[order[k]], 0.485f, alpha);
    }
}

static void draw_logo (float cx, float cy, float size, float ay, float alpha) {
    int iw = intro_logo->width, ih = intro_logo->height;
    float fit = (2.6f * size) / (float) (iw > ih ? iw : ih);
    float c = cosf(ay);
    float sxs = fit * fabsf(c);
    if (sxs < 0.01f) {
        return;
    }
    float shade = 0.55f + 0.45f * fabsf(c);
    rdpq_mode_push();
        rdpq_set_mode_standard();
        rdpq_mode_filter(FILTER_BILINEAR);
        rdpq_mode_combiner(RDPQ_COMBINER_TEX_FLAT);
        rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
        rdpq_mode_alphacompare(1);
        rdpq_set_prim_color(RGBA32((uint8_t) (255 * shade), (uint8_t) (255 * shade), (uint8_t) (255 * shade), (uint8_t) (alpha * 255.0f)));
        rdpq_tex_blit(intro_logo, cx - iw * sxs / 2.0f, cy - ih * fit / 2.0f, &(rdpq_blitparms_t) {
            .scale_x = sxs,
            .scale_y = fit,
            .filtering = true,
        });
    rdpq_mode_pop();
}

static void draw_intro (menu_t *menu, surface_t *d, float t) {
    rdpq_attach(d, NULL);
    const ui_theme_t *th = ui_theme();
    color_t end_bg = th->background_empty;

    intro_flat_begin();
    // Deep blue backdrop with a soft light behind the logo.
    intro_box(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, RGBA32(0x0C, 0x0F, 0x1C, 0xFF));
    float glow = ease_out_cubic((t - 0.2f) / 1.2f);
    rdpq_mode_pop();
    for (int k = 0; k < 6; k++) {
        int r = 60 + k * 30;
        ui_components_rounded_box_draw(DISPLAY_WIDTH / 2 - r, 196 - r, DISPLAY_WIDTH / 2 + r, 196 + r, r, RGBA32(0x3A, 0x5C, 0xC8, (uint8_t) (glow * (20 - k * 3))));
    }

    float pop = ease_out_back(t / 0.9f);
    float spin = 1.0f - ease_out_cubic(t / 1.7f);
    float ay = 0.45f + spin * 5.0f * (float) M_PI + t * 0.18f;
    float ax = 0.52f + spin * 1.2f;
    float size = 46.0f * pop;
    float spread = 1.6f * (1.0f - ease_out_cubic((t - 0.1f) / 1.3f));
    float logo_alpha = clamp01(t / 0.25f);
    if (size > 1.0f) {
        if (intro_logo) {
            draw_logo(DISPLAY_WIDTH / 2, 196, size * 1.6f, ay - 0.45f - t * 0.18f, logo_alpha);
        } else {
            intro_flat_begin();
            draw_cube(DISPLAY_WIDTH / 2, 196, size, ay, ax, spread, logo_alpha);
            rdpq_mode_pop();
        }
    }

    // Title and subtitle slide up and fade in.
    float tt = ease_out_cubic((t - 1.15f) / 0.6f);
    if (tt > 0.0f) {
        int ty = 318 + (int) ((1.0f - tt) * 18.0f);
        rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_WHITE, .width = DISPLAY_WIDTH, .height = 24, .align = ALIGN_CENTER, .wrap = WRAP_NONE },
            FNT_DEFAULT, 0, ty, "N64 FLASHCART MENU");
        rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = DISPLAY_WIDTH, .height = 24, .align = ALIGN_CENTER, .wrap = WRAP_NONE },
            FNT_DEFAULT, 0, ty + 26, "SummerCart64");
        if (tt < 1.0f) {
            intro_flat_begin();
            intro_box(0, ty - 2, DISPLAY_WIDTH, ty + 52, RGBA32(0x0C, 0x0F, 0x1C, (uint8_t) ((1.0f - tt) * 255.0f)));
            rdpq_mode_pop();
        }
    }

    // Fade in from black, and out into the menu's background.
    float fade_in = 1.0f - clamp01(t / 0.3f);
    float fade_out = clamp01((t - (INTRO_LENGTH - 0.5f)) / 0.5f);
    intro_flat_begin();
    if (fade_in > 0.0f) {
        intro_box(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, RGBA32(0, 0, 0, (uint8_t) (fade_in * 255.0f)));
    }
    if (fade_out > 0.0f) {
        intro_box(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, RGBA32(end_bg.r, end_bg.g, end_bg.b, (uint8_t) (fade_out * 255.0f)));
    }
    rdpq_mode_pop();
    rdpq_detach_show();
}

static void intro_finish (menu_t *menu) {
    intro_running = false;
    if (intro_logo_pending) {
        png_decoder_abort();
        intro_logo_pending = false;
    }
    if (intro_logo) {
        surface_free(intro_logo);
        free(intro_logo);
        intro_logo = NULL;
    }
    menu->next_mode = MENU_MODE_BROWSER;
}

static void intro_begin (menu_t *menu) {
    intro_running = true;
    intro_start = 0;
    intro_wait = 0.0f;
    intro_chime = false;
    path_t *path = path_init(menu->storage_prefix, INTRO_LOGO_FILE);
    if (file_exists(path_get(path))) {
        if (png_decoder_start(path_get(path), 256, 256, intro_logo_loaded, NULL) == PNG_OK) {
            intro_logo_pending = true;
        }
    }
    path_free(path);
    menu->next_mode = MENU_MODE_STARTUP;
}

static void draw (menu_t *menu, surface_t *d) {
    if (!intro_running) {
        rdpq_attach_clear(d, NULL);
        rdpq_detach_show();
        return;
    }
    if (intro_logo_pending && intro_wait < 0.6f) {
        // Give a custom logo a moment to decode before the timeline starts.
        intro_wait += 1.0f / 30.0f;
        rdpq_attach_clear(d, NULL);
        rdpq_detach_show();
        return;
    }
    uint64_t now = get_ticks();
    if (intro_start == 0) {
        intro_start = now;
    }
    float t = (float) (now - intro_start) / (float) TICKS_PER_SECOND;
    bool skip = t > 0.3f && (menu->actions.enter || menu->actions.back || menu->actions.settings || menu->actions.options);
    if (skip) {
        mixer_ch_stop(SOUND_SFX_CHANNEL);
    }
    if (t >= INTRO_LENGTH || skip) {
        rdpq_attach_clear(d, NULL);
        rdpq_detach_show();
        intro_finish(menu);
        return;
    }
    if (!intro_chime && t > 0.15f) {
        intro_chime = true;
        sound_play_effect(SFX_STARTUP);
    }
    draw_intro(menu, d, t);
}


void view_startup_init (menu_t *menu) {
    if (flashcart_has_voltage_temperature()) {
        uint16_t voltage_mv;
        int16_t temperature_deci_c;

        if (flashcart_get_voltage_temperature(&voltage_mv, &temperature_deci_c) == FLASHCART_OK && voltage_mv < 3000) {
            menu_show_error(menu, "ERROR: Low voltage detected\n\n"
                                  "The flashcart reports a voltage less than 3.0V.\n"
                                  "\n"
                                  "COMMON CAUSES:\n"
                                  "- Faulty power supply\n"
                                  "- Clone Flashcart modifications."
                                  );
            return;
        }
    }

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    // FIXME: rather than use a controller button, would it be better to use the cart button?
    JOYPAD_PORT_FOREACH (port) {
        joypad_poll();
        joypad_buttons_t b_held = joypad_get_buttons_held(port);

        if (menu->settings.rom_autoload_enabled && b_held.start) {
            menu->settings.rom_autoload_enabled = false;
            // set_autoload_type() frees these, so they stay heap strings.
            free(menu->settings.rom_autoload_path);
            menu->settings.rom_autoload_path = strdup("");
            free(menu->settings.rom_autoload_filename);
            menu->settings.rom_autoload_filename = strdup("");
            settings_save(&menu->settings);
        }
    }
    if (menu->settings.rom_autoload_enabled) {
        menu->browser.directory = path_init(menu->storage_prefix, menu->settings.rom_autoload_path);
        menu->load.rom_path = path_clone_push(menu->browser.directory, menu->settings.rom_autoload_filename);
        menu->load_pending.rom_file = true;
        menu->next_mode = MENU_MODE_LOAD_ROM;

        return;
    }
#endif
    
    if (menu->settings.first_run) {
        menu->settings.first_run = false;
        settings_save(&menu->settings);
        menu->next_mode = MENU_MODE_CREDITS;
    }
    else {
        menu->next_mode = MENU_MODE_BROWSER;
        int mode = menu->settings.startup_animation;
        if (mode == 2 || (mode == 1 && !playtime_returned_from_game())) {
            intro_begin(menu);
        }
    }
}

void view_startup_display (menu_t *menu, surface_t *display) {
    draw(menu, display);
}
