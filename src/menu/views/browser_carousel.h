/**
 * @file browser_carousel.h
 * @brief Console-style file browser: a row of large cover tiles plus round shortcut buttons.
 * @ingroup view
 *
 * Used instead of the classic file list when a console theme is active.
 */

#ifndef VIEWS_BROWSER_CAROUSEL_H__
#define VIEWS_BROWSER_CAROUSEL_H__

#include <stdbool.h>
#include <stddef.h>
#include "../menu_state.h"

/** @brief True if the carousel layout should be used (depends on the active theme). */
bool browser_carousel_active(void);

/**
 * @brief Handle input for the carousel.
 *
 * Remaps the D-pad for horizontal browsing and handles the shortcut row.
 * @return true if the input was fully consumed and the regular browser processing must be skipped.
 */
bool browser_carousel_process(menu_t *menu);

/** @brief Draw the carousel (everything except context menus). */
void browser_carousel_draw(menu_t *menu);

/** @brief Draw a rounded cover image (cover-fill) or a generated tile when img is NULL. */
void browser_carousel_cover_draw(const char *name, int type, surface_t *img, int x, int y, int w, int h, int r);

/**
 * @brief Strip extension and "(Region)", "(Lang)", "[!]" style tags from a file name.
 * @param region Optional output for a short region code ("EUR", "USA", ...); may be NULL.
 */
void browser_carousel_clean_name(const char *raw, bool keep_extension, char *out, size_t size, char *region, size_t region_size);

/** @brief Stop background cover loading (call when leaving the browser view). */
void browser_carousel_suspend(void);

#endif /* VIEWS_BROWSER_CAROUSEL_H__ */
