/**
 * @file i18n.h
 * @brief Minimal UI translation: English strings are the keys.
 * @ingroup menu
 */

#ifndef I18N_H__
#define I18N_H__

/** @brief Supported UI languages (stored in config.ini, keep the values stable). */
typedef enum {
    LANGUAGE_ENGLISH = 0,
    LANGUAGE_GERMAN = 1,
    LANGUAGE_COUNT,
} menu_language_t;

/** @brief Select the UI language. */
void i18n_set_language(menu_language_t language);

/** @brief Currently selected UI language. */
menu_language_t i18n_get_language(void);

/**
 * @brief Translate an English UI string.
 *
 * Returns the translation for the active language, or the input itself when there is
 * none (or the language is English). Format strings are translated as a whole, so the
 * key must match the literal exactly.
 */
const char *tr(const char *english);

#endif /* I18N_H__ */
