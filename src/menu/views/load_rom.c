#include "../bookkeeping.h"
#include "../cart_load.h"
#include "../datel_codes.h"
#include "../rom_info.h"
#include "../sound.h"
#include "boot/boot.h"
#include "utils/fs.h"
#include "../ui_components/constants.h"
#include "views.h"
#include "browser_carousel.h"
#include "../i18n.h"
#include "../playtime.h"
#include "../../boot/igr_diag.h"
#include <libcart/cart.h>
#include <string.h>
#include <time.h>

static bool show_extra_info_message = false;
static bool show_advanced_info_message = false;
static bool show_expansion_pak_warning = false;
static int pending_restore = 0;         // backup number waiting for confirmation
static int restore_result = 0;          // 1 = restored, 2 = failed
static char backup_texts[CART_LOAD_SAVE_BACKUP_COUNT][48];
static char backup_dates[CART_LOAD_SAVE_BACKUP_COUNT][32];
static component_boxart_t *boxart;
static component_boxart_t *pending_boxart;
static bool boxart_sd_fallback_attempted = false;
static char *rom_filename = NULL;

static int16_t current_metadata_image_index = 0;
static const file_image_type_t metadata_image_types[] = {
    IMAGE_BOXART_FRONT,
    IMAGE_BOXART_BACK,
    IMAGE_BOXART_LEFT,
    IMAGE_BOXART_RIGHT,
    IMAGE_BOXART_TOP,
    IMAGE_BOXART_BOTTOM,
    IMAGE_GAMEPAK_FRONT,
    IMAGE_GAMEPAK_BACK
};
#define METADATA_IMAGE_CACHE_MAX (6 /* boxart */ + 2 /* cartart */ + ROM_METADATA_MAX_SCREENSHOTS /* screenshots */)
static const uint16_t metadata_image_type_count = sizeof(metadata_image_types) / sizeof(metadata_image_types[0]);
static const char *metadata_image_names[METADATA_IMAGE_CACHE_MAX];
static bool metadata_image_embedded[METADATA_IMAGE_CACHE_MAX];
static bool metadata_image_available[METADATA_IMAGE_CACHE_MAX];
static uint16_t metadata_image_count;
static bool metadata_images_scanned = false;

static char *full_description_cache = NULL;
static bool full_description_cache_loaded = false;

static bool advanced_homebrew_info_computed = false;
static rom_libdragon_version_t advanced_homebrew_libdragon_version;

static void scan_metadata_images(menu_t *menu) {
    if (metadata_images_scanned) {
        return;
    }

    metadata_image_count = 0;
    if (menu->load.rom_info.meta.metadata_zip_path) {
        const char *filenames[METADATA_IMAGE_CACHE_MAX];
        bool supported[METADATA_IMAGE_CACHE_MAX];
        size_t filename_count = 0;

        for (uint16_t i = 0; i < 6 && filename_count < METADATA_IMAGE_CACHE_MAX; i++) {
            if (menu->load.rom_info.meta.boxart[i] && menu->load.rom_info.meta.boxart[i][0]) {
                filenames[filename_count++] = menu->load.rom_info.meta.boxart[i];
            }
        }
        for (uint16_t i = 0; i < 2 && filename_count < METADATA_IMAGE_CACHE_MAX; i++) {
            if (menu->load.rom_info.meta.cartart[i] && menu->load.rom_info.meta.cartart[i][0]) {
                filenames[filename_count++] = menu->load.rom_info.meta.cartart[i];
            }
        }
        for (uint16_t i = 0; i < menu->load.rom_info.meta.screenshot_count
                && filename_count < METADATA_IMAGE_CACHE_MAX; i++) {
            if (menu->load.rom_info.meta.screenshots[i]
                    && menu->load.rom_info.meta.screenshots[i][0]) {
                filenames[filename_count++] = menu->load.rom_info.meta.screenshots[i];
            }
        }

        if (filename_count > 0
                && rom_info_metadata_images_supported(&menu->load.rom_info, filenames,
                                                     filename_count, supported)) {
            for (size_t i = 0; i < filename_count; i++) {
                if (supported[i]) {
                    metadata_image_names[metadata_image_count] = filenames[i];
                    metadata_image_embedded[metadata_image_count] = true;
                    metadata_image_available[metadata_image_count++] = true;
                }
            }
        }

        if (metadata_image_count > 0) {
            metadata_images_scanned = true;
            return;
        }
    }

    path_t *path = rom_info_resolve_metadata_directory(
        menu->storage_prefix, METADATA_BASE_DIRECTORY, menu->load.rom_info.game_code, menu->load.rom_info.title, NULL);

    bool dir_exists = directory_exists(path_get(path));

    if (dir_exists) {
        // Filenames array matches metadata_image_types order for indexed access
        // Note: This mapping is also present in boxart.c but duplicated here
        // for efficient scanning without calling into the component layer
        char *filenames[] = {
            "boxart_front.png",
            "boxart_back.png",
            "boxart_left.png",
            "boxart_right.png",
            "boxart_top.png",
            "boxart_bottom.png",
            "gamepak_front.png",
            "gamepak_back.png"
        };

        for (uint16_t i = 0; i < metadata_image_type_count; i++) {
            path_push(path, filenames[i]);
            metadata_image_names[i] = filenames[i];
            metadata_image_embedded[i] = false;
            metadata_image_available[i] = file_exists(path_get(path));
            path_pop(path);
        }
        metadata_image_count = metadata_image_type_count;
        // Screenshots listed in metadata.ini that live next to the boxart.
        for (uint16_t i = 0; i < menu->load.rom_info.meta.screenshot_count
                && metadata_image_count < METADATA_IMAGE_CACHE_MAX; i++) {
            char *name = menu->load.rom_info.meta.screenshots[i];
            if (!name || !name[0]) {
                continue;
            }
            path_push(path, name);
            metadata_image_names[metadata_image_count] = name;
            metadata_image_embedded[metadata_image_count] = false;
            metadata_image_available[metadata_image_count] = file_exists(path_get(path));
            path_pop(path);
            metadata_image_count++;
        }
    } else {
        // No directory exists, mark all images as unavailable
        metadata_image_count = metadata_image_type_count;
        for (uint16_t i = 0; i < metadata_image_count; i++) {
            metadata_image_available[i] = false;
        }
    }

    debugf("Metadata: Scanned metadata for ROM at %s. \n", path_get(path));

    path_free(path);
    metadata_images_scanned = true;
}

static const char *load_full_description(menu_t *menu) {
    if (full_description_cache_loaded) {
        return full_description_cache;
    }

    full_description_cache_loaded = true;

    if (!menu->load.rom_info.meta.long_description_fn ||
        menu->load.rom_info.meta.long_description_fn[0] == '\0') {
        return NULL;
    }

    debugf("[DESC] loading '%s' (zip='%s')\n",
        menu->load.rom_info.meta.long_description_fn,
        menu->load.rom_info.meta.metadata_zip_path ? menu->load.rom_info.meta.metadata_zip_path : "(none)");

    // Metadata sourced from a ZIP (a .meta file, or a ZIP embedded in the ROM itself)
    // stores the long description as a file entry within that same ZIP archive,
    // just like boxart/screenshot images.
    if (menu->load.rom_info.meta.metadata_zip_path) {
        uint8_t *data = NULL;
        size_t size = 0;

        if (rom_info_extract_metadata_image(&menu->load.rom_info, menu->load.rom_info.meta.long_description_fn,
                                            &data, &size) && data && size > 0) {
            full_description_cache = malloc(size + 1);
            if (full_description_cache) {
                memcpy(full_description_cache, data, size);
                full_description_cache[size] = '\0';
            }
        }
        free(data);
        return full_description_cache;
    }

    // Otherwise, metadata was sourced from a flat metadata.ini, which rom_info.c itself
    // tries to load first from right next to the ROM, only falling back to the shared
    // metadata database if that file doesn't exist. Mirror the same order here, since
    // the long description is a sibling text file wherever that metadata.ini was found.
    path_t *desc_path = path_clone(menu->load.rom_path);
    path_pop(desc_path); // directory containing the ROM
    path_push(desc_path, menu->load.rom_info.meta.long_description_fn);

    if (!file_exists(path_get(desc_path))) {
        path_free(desc_path);

        bool used_region_code = false;
        path_t *desc_dir = rom_info_resolve_metadata_directory(
            menu->storage_prefix, METADATA_BASE_DIRECTORY, menu->load.rom_info.game_code, menu->load.rom_info.title,
            &used_region_code);

        desc_path = path_clone_push(desc_dir, menu->load.rom_info.meta.long_description_fn);

        // The description file is frequently shared across regions and may live in the
        // parent (region-less) directory even when metadata.ini itself is region-specific.
        // Pop the region component from the directory alone (not desc_path, which may
        // have a long_description_fn containing its own subdirectory components, e.g.
        // "text/description.txt") before re-appending the filename.
        if (used_region_code && !file_exists(path_get(desc_path))) {
            path_free(desc_path);
            path_pop(desc_dir); // remove region letter
            desc_path = path_clone_push(desc_dir, menu->load.rom_info.meta.long_description_fn);
        }

        path_free(desc_dir);
    }

    char *desc_file_path = (char *)path_get(desc_path);

    if (file_exists(desc_file_path)) {
        FILE *f = fopen(desc_file_path, "r");
        if (f) {
            fseek(f, 0, SEEK_END);
            long size = ftell(f);
            fseek(f, 0, SEEK_SET);

            if (size > 0 && size <= 64 * 1024) {
                full_description_cache = malloc(size + 1);
                if (full_description_cache) {
                    if (fread(full_description_cache, 1, size, f) == (size_t)size) {
                        full_description_cache[size] = '\0';
                        fclose(f);
                        debugf("[DESC] loaded %ld bytes from '%s'\n", size, desc_file_path);
                        path_free(desc_path);
                        return full_description_cache;
                    }
                    free(full_description_cache);
                    full_description_cache = NULL;
                }
            }
            fclose(f);
        }
    }

    debugf("[DESC] '%s' not found\n", desc_file_path);
    path_free(desc_path);
    return NULL;
}

#define ROM_DESCRIPTION_INLINE_BODY_MAX 110

static const char *format_rom_description(menu_t *menu) {
    static char description_display_buffer[ROM_DESCRIPTION_INLINE_BODY_MAX + 16];

    const char *short_description =
        (menu->load.rom_info.meta.short_description != NULL && strlen(menu->load.rom_info.meta.short_description) > 0)
        ? menu->load.rom_info.meta.short_description
        : "No description available.";

    // Only check for a full/long description when the setting is enabled; its presence
    // just adds an indicator here, the short description is still what's shown inline.
    bool has_full_description = false;
    if (menu->settings.show_full_rom_descriptions) {
        const char *full_desc = load_full_description(menu);
        has_full_description = (full_desc != NULL && full_desc[0] != '\0');
    }

    size_t len = strlen(short_description);
    bool truncated = len > ROM_DESCRIPTION_INLINE_BODY_MAX;
    size_t copy_len = truncated ? ROM_DESCRIPTION_INLINE_BODY_MAX : len;

    if (truncated) {
        // Avoid splitting a multi-byte UTF-8 sequence: back up over any continuation
        // bytes (10xxxxxx) so the cut lands on a complete code-point boundary.
        while (copy_len > 0 && (short_description[copy_len] & 0xC0) == 0x80) {
            copy_len--;
        }
    }

    if (!truncated && !has_full_description) {
        return short_description;
    }

    char body[ROM_DESCRIPTION_INLINE_BODY_MAX + 1];
    memcpy(body, short_description, copy_len);
    body[copy_len] = '\0';

    if (has_full_description) {
        // A full/long description is available; the ellipsis and down arrow hint that
        // pressing Down opens the complete, scrollable text.
        snprintf(description_display_buffer, sizeof(description_display_buffer), "%s... ▼", body);
    } else {
        snprintf(description_display_buffer, sizeof(description_display_buffer), "%s...", body);
    }
    return description_display_buffer;
}

static char *convert_error_message (rom_err_t err) {
    switch (err) {
        case ROM_ERR_LOAD_IO: return "I/O error during loading ROM information and/or options";
        case ROM_ERR_SAVE_IO: return "I/O error during storing ROM options";
        case ROM_ERR_NO_FILE: return "Couldn't open ROM file";
        default: return "Unknown ROM info load error";
    }
}

static const char *format_rom_endianness (rom_endianness_t endianness) {
    switch (endianness) {
        case ENDIANNESS_BIG: return "Big (default)";
        case ENDIANNESS_LITTLE: return "Little (unsupported)";
        case ENDIANNESS_BYTE_SWAP: return "Byte swapped";
        default: return "Unknown";
    }
}

static const char *format_rom_media_type (rom_category_type_t media_type) {
    switch (media_type) {
        case N64_CART: return "Cartridge";
        case N64_DISK: return "Disk";
        case N64_CART_EXPANDABLE: return "Cartridge (Expandable)";
        case N64_DISK_EXPANDABLE: return "Disk (Expandable)";
        case N64_ALECK64: return "Aleck64";
        default: return "Unknown";
    }
}

static const char *format_rom_destination_market (rom_destination_type_t market_type) {
    // TODO: These are all assumptions and should be corrected if required.
    // From http://n64devkit.square7.ch/info/submission/pal/01-01.html
    switch (market_type) {
        case MARKET_JAPANESE_MULTI: return "Japanese & English"; // 1080 Snowboarding JPN
        case MARKET_BRAZILIAN: return "Brazilian (Portuguese)";
        case MARKET_CHINESE: return "Chinese";
        case MARKET_GERMAN: return "German";
        case MARKET_NORTH_AMERICA: return "American English";
        case MARKET_FRENCH: return "French";
        case MARKET_DUTCH: return "Dutch";
        case MARKET_ITALIAN: return "Italian";
        case MARKET_JAPANESE: return "Japanese";
        case MARKET_KOREAN: return "Korean";
        case MARKET_CANADIAN: return "Canadaian (English & French)";
        case MARKET_SPANISH: return "Spanish";
        case MARKET_AUSTRALIAN: return "Australian (English)";
        case MARKET_SCANDINAVIAN: return "Scandinavian";
        case MARKET_GATEWAY64_NTSC: return "LodgeNet/Gateway (NTSC)";
        case MARKET_GATEWAY64_PAL: return "LodgeNet/Gateway (PAL)";
        case MARKET_EUROPEAN_BASIC: return "PAL (includes English)"; // Mostly EU but is used on some Australian ROMs
        case MARKET_OTHER_X: return "Regional (non specific)"; // FIXME: AUS HSV Racing ROM's and Asia Top Gear Rally use this so not only EUR
        case MARKET_OTHER_Y: return "European (non specific)";
        case MARKET_OTHER_Z: return "Regional (unknown)";
        default: return "Unknown";
    }
}

static const char *format_rom_save_type (rom_save_type_t save_type, bool supports_cpak) {
    switch (save_type) {
        case SAVE_TYPE_NONE: return supports_cpak ? "Controller PAK" : "None";
        case SAVE_TYPE_EEPROM_4KBIT: return supports_cpak ?   "EEPROM 4kbit | Controller PAK" : "EEPROM 4kbit";
        case SAVE_TYPE_EEPROM_16KBIT: return supports_cpak ?  "EEPROM 16kbit | Controller PAK" : "EEPROM 16kbit";
        case SAVE_TYPE_SRAM_256KBIT: return supports_cpak ?   "SRAM 256kbit | Controller PAK" : "SRAM 256kbit";
        case SAVE_TYPE_SRAM_BANKED: return supports_cpak ?    "SRAM 768kbit / 3 banks | Controller PAK" : "SRAM 768kbit / 3 banks";
        case SAVE_TYPE_SRAM_1MBIT: return supports_cpak ?     "SRAM 1Mbit | Controller PAK" : "SRAM 1Mbit";
        case SAVE_TYPE_FLASHRAM_1MBIT: return supports_cpak ? "FlashRAM 1Mbit | Controller PAK" : "FlashRAM 1Mbit";
        case SAVE_TYPE_FLASHRAM_PKST2: return supports_cpak ? "FlashRAM (Pokemon Stadium 2) | Controller PAK" : "FlashRAM (Pokemon Stadium 2)";
        default: return "Unknown";
    }
}

static const char *format_rom_tv_type (rom_tv_type_t tv_type, bool region_free) {
    switch (tv_type) {
        case ROM_TV_TYPE_PAL: return region_free ? "PAL (Region-free)" : "PAL";
        case ROM_TV_TYPE_NTSC: return region_free ? "NTSC (Region-free)" : "NTSC";
        case ROM_TV_TYPE_MPAL: return region_free ? "MPAL (Region-free)" : "MPAL";
        default: return region_free ? "Global (Region-free)" : "Unknown";
    }
}

static const char *format_rom_expansion_pak_info (rom_expansion_pak_t expansion_pak_info) {
    switch (expansion_pak_info) {
        case EXPANSION_PAK_REQUIRED: return "Required"; // This ROM requires the Expansion Pak to run.
        case EXPANSION_PAK_RECOMMENDED: return "Recommended"; // This ROM will run without the Expansion Pak, but will have limited functionality or performance.
        case EXPANSION_PAK_UNUSED: return "Not used"; // This ROM does not use the Expansion Pak.
        case EXPANSION_PAK_FAULTY: return "May require ROM patch";
        default: return "Unspecified"; // This ROM will probably run without the Expansion Pak, and will have full functionality.
    }
}

static const char *format_rom_pak_feature_info (bool pak_feature_info) {
    if (pak_feature_info) {
        return "Supported";
    } else {
        return "Not used";
    }
}

static const char *format_cic_type (rom_cic_type_t cic_type) {
    switch (cic_type) {
        case ROM_CIC_TYPE_5101: return "5101";
        case ROM_CIC_TYPE_5167: return "5167";
        case ROM_CIC_TYPE_6101: return "6101";
        case ROM_CIC_TYPE_7102: return "7102";
        case ROM_CIC_TYPE_x102: return "6102 / 7101";
        case ROM_CIC_TYPE_x103: return "6103 / 7103";
        case ROM_CIC_TYPE_x105: return "6105 / 7105";
        case ROM_CIC_TYPE_x106: return "6106 / 7106";
        case ROM_CIC_TYPE_8301: return "8301";
        case ROM_CIC_TYPE_8302: return "8302";
        case ROM_CIC_TYPE_8303: return "8303";
        case ROM_CIC_TYPE_8401: return "8401";
        case ROM_CIC_TYPE_8501: return "8501";
        default: return "Unknown";
    }
}

static const char *format_age_rating (uint32_t age_rating) {
    if (age_rating >= 18) {
        return "Adults Only";
    }
    else if (age_rating >= 17) {
        return "Mature";
    }
    else if (age_rating >= 13) {
        return "Teen";
    }
    else if (age_rating >= 10) {
        return "Everyone 10+";
    }
    else if (age_rating > 0) {
        return "Everyone";
    }
    else if (age_rating == 0) {
        return "None";
    }
    else {
        return "Unknown";
    }
}

static inline const char *format_boolean_type (bool bool_value) {
    return bool_value ? "On" : "Off";
}

// Forward declarations for default selection helpers (defined after context menu structs)
static int get_rom_cic_override_current_selection (menu_t *menu);
static int get_rom_save_override_current_selection (menu_t *menu);
static int get_rom_tv_override_current_selection (menu_t *menu);
static int get_rom_cheat_override_current_selection (menu_t *menu);
#ifdef FEATURE_PATCHER_GUI_ENABLED
static int get_rom_patch_override_current_selection (menu_t *menu);
#endif

static void set_cic_type (menu_t *menu, void *arg) {
    rom_cic_type_t cic_type = (rom_cic_type_t) (arg);
    rom_err_t err = rom_config_override_cic_type(menu->load.rom_path, &menu->load.rom_info, cic_type);
    if (err != ROM_OK) {
        menu_show_error(menu, convert_error_message(err));
    }
    menu->browser.reload = true;
}

static void set_save_type (menu_t *menu, void *arg) {
    rom_save_type_t save_type = (rom_save_type_t) (arg);
    rom_err_t err = rom_config_override_save_type(menu->load.rom_path, &menu->load.rom_info, save_type);
    if (err != ROM_OK) {
        menu_show_error(menu, convert_error_message(err));
    }
    menu->browser.reload = true;
}

static void set_tv_type (menu_t *menu, void *arg) {
    rom_tv_type_t tv_type = (rom_tv_type_t) (arg);
    rom_err_t err = rom_config_override_tv_type(menu->load.rom_path, &menu->load.rom_info, tv_type);
    if (err != ROM_OK) {
        menu_show_error(menu, convert_error_message(err));
    }
    menu->browser.reload = true;
}
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
static void set_autoload_type (menu_t *menu, void *arg) {
    // Save the ROM this screen shows. From the History or Favorites tab, the browser's
    // directory and entry can be another file. The path is rebuilt from the storage
    // prefix first: bookkeeping loads its paths with path_create(), and path_pop() on
    // one of those would cut a ROM in the root folder back to "sd:".
    path_t *rom = path_init(menu->storage_prefix, strip_fs_prefix(path_get(menu->load.rom_path)));
    free(menu->settings.rom_autoload_filename);
    menu->settings.rom_autoload_filename = strdup(path_last_get(rom));
    path_pop(rom);
    free(menu->settings.rom_autoload_path);
    menu->settings.rom_autoload_path = strdup(strip_fs_prefix(path_get(rom)));
    path_free(rom);
    // FIXME: add a confirmation box here! (press start on reboot)
    menu->settings.rom_autoload_enabled = true;
    settings_save(&menu->settings);
    menu->browser.reload = true;
}
#endif

static void set_cheat_option(menu_t *menu, void *arg) {
    debugf("Load Rom: setting cheat option to %d\n", (int)arg);
    if (!is_memory_expanded()) {
        // If the Expansion pak is not installed, we cannot use cheats, and force it to off (just incase).
        rom_config_setting_set_cheats(menu->load.rom_path, &menu->load.rom_info, false);
        menu_show_error(menu, "Datel Cheats require an Expansion Pak");
        menu->browser.reload = true;
    }
    else {
        bool enabled = (bool)arg;
        rom_config_setting_set_cheats(menu->load.rom_path, &menu->load.rom_info, enabled);
        menu->browser.reload = true;
    }
}

static void open_datel_code_editor (menu_t *menu, void *arg) {
    (void)arg;

    if (!is_memory_expanded()) {
        rom_config_setting_set_cheats(menu->load.rom_path, &menu->load.rom_info, false);
        menu_show_error(menu, "Datel Cheats require an Expansion Pak");
        menu->browser.reload = true;
        return;
    }

    menu->next_mode = MENU_MODE_DATEL_CODE_EDITOR;
}

#ifdef FEATURE_PATCHER_GUI_ENABLED
static void set_patcher_option(menu_t *menu, void *arg) {
    bool enabled = (bool)arg;
    rom_config_setting_set_patches(menu->load.rom_path, &menu->load.rom_info, enabled);
    menu->browser.reload = true;
}
#endif

static void set_clear_rdram_option(menu_t *menu, void *arg) {
    bool enabled = (bool)arg;
    rom_config_setting_set_clear_rdram(menu->load.rom_path, &menu->load.rom_info, enabled);
    menu->browser.reload = true;
}

static void add_favorite (menu_t *menu, void *arg) {
    bookkeeping_favorite_add(&menu->bookkeeping, menu->load.rom_path, NULL, BOOKKEEPING_TYPE_ROM);
}

static void iterate_metadata_image(menu_t *menu, int direction) {
    scan_metadata_images(menu);
    if (metadata_image_count == 0) return;
    bool has_available_image = false;
    for (uint16_t i = 0; i < metadata_image_count; i++) {
        if (metadata_image_available[i]) {
            has_available_image = true;
            break;
        }
    }
    if (!has_available_image) return;

    bool low_memory_mode = !is_memory_expanded();

    // In expanded-memory mode the current boxart isn't freed up front before swapping
    // (unlike low-memory mode, where freeing it also aborts its decode via
    // ui_components_boxart_free()). If it's still loading, the single-instance PNG decoder
    // is busy, so any new extraction attempt here would just waste a ZIP extraction and
    // fail with PNG_ERR_BUSY. Skip it and let the current decode finish first. Also skip
    // while a pending_boxart swap is outstanding (even once its decode has finished but
    // before view_load_rom_display() promotes it), otherwise a new swap here would
    // overwrite pending_boxart and leak its component and decoded surface.
    if (!low_memory_mode && (pending_boxart != NULL ||
                             (boxart != NULL && boxart->loading))) {
        return;
    }

    int16_t previous_metadata_image_index = current_metadata_image_index;

    // Transverse to next/previous available image based on direction (1 = next, -1 = previous)
    int16_t start_metadata_image_index = current_metadata_image_index;
    int16_t new_metadata_image_index = (current_metadata_image_index + direction + metadata_image_count) % metadata_image_count;
    bool swapped = false;

    // Find next available image from our cached list
    while (new_metadata_image_index != start_metadata_image_index) {
        if (metadata_image_available[new_metadata_image_index]) {
            if (low_memory_mode && boxart != NULL) {
                // On Jumper Pak, avoid holding old and new boxart textures at once.
                ui_components_boxart_free(boxart);
                boxart = NULL;
            }

            component_boxart_t *new_boxart = NULL;
            if (metadata_image_embedded[new_metadata_image_index]) {
                uint8_t *data = NULL;
                size_t size = 0;
                if (!is_memory_expanded()) {
                    ui_components_background_image_free_only();
                }
                if (rom_info_extract_metadata_image(
                        &menu->load.rom_info,
                        metadata_image_names[new_metadata_image_index],
                        &data, &size)) {
                    new_boxart = !is_memory_expanded()
                        ? ui_components_boxart_init_mem_into(
                            metadata_image_names[new_metadata_image_index], data, size,
                            BOXART_WIDTH_MAX, BOXART_HEIGHT_MAX,
                            ui_components_background_get_decode_buffer())
                        : ui_components_boxart_init_mem(
                            metadata_image_names[new_metadata_image_index], data, size,
                            BOXART_WIDTH_MAX, BOXART_HEIGHT_MAX);
                }
                if (new_boxart == NULL) {
                    ui_components_background_reload();
                }
            } else if (new_metadata_image_index >= metadata_image_type_count) {
                // Screenshot file from the metadata directory: decode it larger than boxart.
                path_t *shot = rom_info_resolve_metadata_directory(
                    menu->storage_prefix, METADATA_BASE_DIRECTORY, menu->load.rom_info.game_code, menu->load.rom_info.title, NULL);
                path_push(shot, (char *) metadata_image_names[new_metadata_image_index]);
                bool big = is_memory_expanded();
                new_boxart = ui_components_boxart_init_path(path_get(shot), big ? 320 : BOXART_WIDTH_MAX, big ? 240 : BOXART_HEIGHT_MAX);
                path_free(shot);
            } else {
                new_boxart = ui_components_boxart_init(
                    menu->storage_prefix,
                    menu->load.rom_info.game_code,
                    menu->load.rom_info.title,
                    metadata_image_types[new_metadata_image_index]
                );
            }

            if (new_boxart != NULL) {
                if (!low_memory_mode) {
                    // Keep the current art visible until the new PNG has decoded.
                    pending_boxart = new_boxart;
                } else {
                    boxart = new_boxart;
                }
                current_metadata_image_index = new_metadata_image_index;
                // The user picked a different image; allow the SD-card fallback in
                // view_load_rom_display() to run again if this new one fails to decode.
                boxart_sd_fallback_attempted = false;
                sound_play_effect(SFX_SETTING);
                swapped = true;
                break;
            }
            // Extraction/decode failed. Rather than getting stuck on this entry, keep
            // searching the remaining candidates for one that actually loads (on Jumper
            // Pak, boxart is already NULL here, since it was freed above).
        }
        new_metadata_image_index = (new_metadata_image_index + direction + metadata_image_count) % metadata_image_count;
    }

    if (!swapped && low_memory_mode && boxart == NULL) {
        // Every other candidate failed to load; best-effort restore of the previous image
        // so the screen doesn't stay blank.
        if (metadata_image_available[previous_metadata_image_index]) {
            if (metadata_image_embedded[previous_metadata_image_index]) {
                uint8_t *data = NULL;
                size_t size = 0;
                if (!is_memory_expanded()) {
                    ui_components_background_image_free_only();
                }
                if (rom_info_extract_metadata_image(
                        &menu->load.rom_info,
                        metadata_image_names[previous_metadata_image_index],
                        &data, &size)) {
                    boxart = !is_memory_expanded()
                        ? ui_components_boxart_init_mem_into(
                            metadata_image_names[previous_metadata_image_index], data, size,
                            BOXART_WIDTH_MAX, BOXART_HEIGHT_MAX,
                            ui_components_background_get_decode_buffer())
                        : ui_components_boxart_init_mem(
                            metadata_image_names[previous_metadata_image_index], data, size,
                            BOXART_WIDTH_MAX, BOXART_HEIGHT_MAX);
                }
                if (boxart == NULL) {
                    ui_components_background_reload();
                }
            } else {
                boxart = ui_components_boxart_init(
                    menu->storage_prefix,
                    menu->load.rom_info.game_code,
                    menu->load.rom_info.title,
                    metadata_image_types[previous_metadata_image_index]
                );
            }
        }
        if (boxart == NULL) {
            menu_show_error(menu, "Could not swap boxart image");
        }
    }
}

static component_context_menu_t set_cic_type_context_menu = {
    .get_default_selection = get_rom_cic_override_current_selection,
    .list = {
    {.text = "Automatic", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_AUTOMATIC) },
    {.text = "CIC-6101", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_6101) },
    {.text = "CIC-7102", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_7102) },
    {.text = "CIC-6102 / CIC-7101", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_x102) },
    {.text = "CIC-6103 / CIC-7103", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_x103) },
    {.text = "CIC-6105 / CIC-7105", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_x105) },
    {.text = "CIC-6106 / CIC-7106", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_x106) },
    {.text = "Aleck64 CIC-5101", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_5101) },
    {.text = "64DD ROM conversion CIC-5167", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_5167) },
    {.text = "NDDJ0 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8301) },
    {.text = "NDDJ1 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8302) },
    {.text = "NDDJ2 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8303) },
    {.text = "NDXJ0 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8401) },
    {.text = "NDDE0 64DD IPL", .action = set_cic_type, .arg = (void *) (ROM_CIC_TYPE_8501) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_save_type_context_menu = {
    .get_default_selection = get_rom_save_override_current_selection,
    .list = {
    { .text = "Automatic", .action = set_save_type, .arg = (void *) (SAVE_TYPE_AUTOMATIC) },
    { .text = "None", .action = set_save_type, .arg = (void *) (SAVE_TYPE_NONE) },
    { .text = "EEPROM 4kbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_EEPROM_4KBIT) },
    { .text = "EEPROM 16kbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_EEPROM_16KBIT) },
    { .text = "SRAM 256kbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_SRAM_256KBIT) },
    { .text = "SRAM 768kbit / 3 banks", .action = set_save_type, .arg = (void *) (SAVE_TYPE_SRAM_BANKED) },
    { .text = "SRAM 1Mbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_SRAM_1MBIT) },
    { .text = "FlashRAM 1Mbit", .action = set_save_type, .arg = (void *) (SAVE_TYPE_FLASHRAM_1MBIT) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_tv_type_context_menu = {
    .get_default_selection = get_rom_tv_override_current_selection,
    .list = {
    { .text = "Automatic", .action = set_tv_type, .arg = (void *) (ROM_TV_TYPE_AUTOMATIC) },
    { .text = "PAL", .action = set_tv_type, .arg = (void *) (ROM_TV_TYPE_PAL) },
    { .text = "NTSC", .action = set_tv_type, .arg = (void *) (ROM_TV_TYPE_NTSC) },
    { .text = "MPAL", .action = set_tv_type, .arg = (void *) (ROM_TV_TYPE_MPAL) },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_cheat_options_menu = {
    .get_default_selection = get_rom_cheat_override_current_selection,
    .list = {
    { .text = "Enabled", .action = set_cheat_option, .arg = (void *) (true)},
    { .text = "Disabled", .action = set_cheat_option, .arg = (void *) (false)},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

#ifdef FEATURE_PATCHER_GUI_ENABLED
static component_context_menu_t set_patcher_options_menu = {
    .get_default_selection = get_rom_patch_override_current_selection,
    .list = {
    { .text = "Enabled", .action = set_patcher_option, .arg = (void *) (true)},
    { .text = "Disabled", .action = set_patcher_option, .arg = (void *) (false)},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};
#endif

static int get_rom_clear_rdram_current_selection (menu_t *menu);
/**
 * Games known not to work with the in-game reset hook. The reset stays off for them.
 */
#if IGR_DIAG
static bool igr_is_carmageddon (rom_info_t *rom_info) {
    return rom_info->game_code[1] == 'C' && rom_info->game_code[2] == 'D' &&
           strncmp(rom_info->title, "CARMAGEDDON", 11) == 0;
}
#endif

static bool igr_known_incompatible (rom_info_t *rom_info) {
    // The engine lives at the top of the Expansion Pak (like the cheat engine and the
    // classic GameShark). Games that use the Expansion Pak overwrite it and hang, so the
    // reset stays off for them and they boot normally with all 8 MB.
    return rom_info->features.expansion_pak == EXPANSION_PAK_REQUIRED ||
           rom_info->features.expansion_pak == EXPANSION_PAK_RECOMMENDED;
}

static int get_rom_igr_current_selection (menu_t *menu);

static void set_igr_option(menu_t *menu, void *arg) {
    bool enabled = (bool) arg;
    rom_config_setting_set_igr_disabled(menu->load.rom_path, &menu->load.rom_info, !enabled);
    menu->browser.reload = true;
}

static component_context_menu_t set_igr_options_menu = {
    .get_default_selection = get_rom_igr_current_selection,
    .list = {
    { .text = "Enabled", .action = set_igr_option, .arg = (void *) (true)},
    { .text = "Disabled", .action = set_igr_option, .arg = (void *) (false)},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static component_context_menu_t set_clear_rdram_options_menu = {
    .get_default_selection = get_rom_clear_rdram_current_selection,
    .list = {
    { .text = "Enabled", .action = set_clear_rdram_option, .arg = (void *) (true)},
    { .text = "Disabled", .action = set_clear_rdram_option, .arg = (void *) (false)},
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static void request_restore (menu_t *menu, void *arg) {
    (void) menu;
    pending_restore = (int) (uintptr_t) arg;
}

static component_context_menu_t save_backups_menu = { .list = {
    { .text = backup_texts[0], .action = request_restore, .arg = (void *) 1 },
    { .text = backup_texts[1], .action = request_restore, .arg = (void *) 2 },
    { .text = backup_texts[2], .action = request_restore, .arg = (void *) 3 },
    { .text = backup_texts[3], .action = request_restore, .arg = (void *) 4 },
    { .text = backup_texts[4], .action = request_restore, .arg = (void *) 5 },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

static void refresh_save_backups_menu (menu_t *menu) {
    // Rebuild the list with the backups that exist, newest first, labelled with their date.
    static const char *no_backups = "No backups yet";
    cart_load_save_backup_t backups[CART_LOAD_SAVE_BACKUP_COUNT];
    cart_load_list_save_backups(menu, backups);
    int row = 0;
    for (int n = 1; n <= CART_LOAD_SAVE_BACKUP_COUNT; n++) {
        if (!backups[n - 1].exists) {
            continue;
        }
        struct tm *tm = localtime(&backups[n - 1].modified);
        strftime(backup_dates[n - 1], sizeof(backup_dates[n - 1]),
            (i18n_get_language() == LANGUAGE_GERMAN) ? "%d.%m.%Y  %H:%M" : "%Y-%m-%d  %H:%M", tm);
        snprintf(backup_texts[row], sizeof(backup_texts[row]), "%d:  %s", n, backup_dates[n - 1]);
        save_backups_menu.list[row].text = backup_texts[row];
        save_backups_menu.list[row].action = request_restore;
        save_backups_menu.list[row].arg = (void *) (uintptr_t) n;
        row++;
    }
    if (row == 0) {
        save_backups_menu.list[0].text = no_backups;
        save_backups_menu.list[0].action = NULL;
        save_backups_menu.list[0].arg = NULL;
        row = 1;
    }
    save_backups_menu.list[row].text = NULL;
}

static component_context_menu_t options_context_menu = { .list = {
    { .text = "Set CIC Type", .submenu = &set_cic_type_context_menu },
    { .text = "Set Save Type", .submenu = &set_save_type_context_menu },
    { .text = "Set TV Type", .submenu = &set_tv_type_context_menu },
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    { .text = "Set ROM to autoload", .action = set_autoload_type },
#endif
    { .text = "Use Cheats", .submenu = &set_cheat_options_menu },
    { .text = "Datel Code Editor", .action = open_datel_code_editor },
#ifdef FEATURE_PATCHER_GUI_ENABLED
    { .text = "Use Patches", .submenu = &set_patcher_options_menu },
#endif
    { .text = "Clear RDRAM on boot", .submenu = &set_clear_rdram_options_menu },
    { .text = "In-game reset", .submenu = &set_igr_options_menu },
    { .text = "Save backups", .submenu = &save_backups_menu },
    { .text = "Add to favorites", .action = add_favorite },
    COMPONENT_CONTEXT_MENU_LIST_END,
}};

// Generic helper: search context menu for item matching a target argument value.
// Returns the index of the first matching item, or 0 if not found (default to first).
static int find_menu_item_index_by_arg (const component_context_menu_t *menu, void *target_arg) {
    for (int i = 0; menu->list[i].text != NULL; i++) {
        if (menu->list[i].arg == target_arg) {
            return i;
        }
    }
    return 0; // Not found; default to first item
}

// Default selection helpers: find the menu item matching the current override value
static int get_rom_cic_override_current_selection (menu_t *menu) {
    if (!menu->load.rom_info.boot_override.cic) {
        return 0;
    }
    return find_menu_item_index_by_arg(
        &set_cic_type_context_menu,
        (void *) (menu->load.rom_info.boot_override.cic_type));
}

static int get_rom_save_override_current_selection (menu_t *menu) {
    if (!menu->load.rom_info.boot_override.save) {
        return 0;
    }
    return find_menu_item_index_by_arg(
        &set_save_type_context_menu,
        (void *) (menu->load.rom_info.boot_override.save_type));
}

static int get_rom_tv_override_current_selection (menu_t *menu) {
    if (!menu->load.rom_info.boot_override.tv) {
        return 0;
    }
    return find_menu_item_index_by_arg(
        &set_tv_type_context_menu,
        (void *) (menu->load.rom_info.boot_override.tv_type));
}

static int get_rom_cheat_override_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_cheat_options_menu,
        (void *) (menu->load.rom_info.settings.cheats_enabled ? true : false));
}

#ifdef FEATURE_PATCHER_GUI_ENABLED
static int get_rom_patch_override_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_patcher_options_menu,
        (void *) (menu->load.rom_info.settings.patches_enabled ? true : false));
}
#endif

static int get_rom_clear_rdram_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_clear_rdram_options_menu,
        (void *) (menu->load.rom_info.settings.clear_rdram_enabled ? true : false));
}

static int get_rom_igr_current_selection (menu_t *menu) {
    return find_menu_item_index_by_arg(
        &set_igr_options_menu,
        (void *) (menu->load.rom_info.settings.igr_disabled ? false : true));
}

static bool rom_requires_missing_expansion_pak (menu_t *menu) {
    return (menu->load.rom_info.features.expansion_pak == EXPANSION_PAK_REQUIRED) && !is_memory_expanded();
}

/**
 * @brief Check whether this ROM uses the Advanced Homebrew ROM Header ID convention
 *        (game code xEDx).
 *
 * This is only a candidate signal, not proof the ROM was built with libdragon: ROM hacks
 * of commercial titles also commonly adopt this game code while still being built on the
 * original, unmodified libUltra ROM, where the standard SDK version/clock rate/check code
 * fields remain valid. Callers must additionally confirm an embedded libdragon version
 * entry (see rom_info_read_libdragon_version()) before treating those fields as invalid.
 */
static bool rom_is_homebrew_id (menu_t *menu) {
    return (menu->load.rom_info.game_code[1] == 'E' && menu->load.rom_info.game_code[2] == 'D');
}

/** @brief Lazily compute the libdragon SDK version info shown for homebrew ROMs. */
static void compute_advanced_homebrew_info (menu_t *menu) {
    if (advanced_homebrew_info_computed) {
        return;
    }
    advanced_homebrew_info_computed = true;

    rom_info_read_libdragon_version(menu->load.rom_path, &advanced_homebrew_libdragon_version);
}

static void process (menu_t *menu) {
    if (restore_result) {
        if (menu->actions.enter || menu->actions.back) {
            restore_result = 0;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (pending_restore) {
        if (menu->actions.enter) {
            restore_result = cart_load_restore_save_backup(menu, pending_restore) ? 1 : 2;
            pending_restore = 0;
            sound_play_effect(SFX_ENTER);
        } else if (menu->actions.back) {
            pending_restore = 0;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (ui_components_context_menu_process(menu, &options_context_menu)) {
        return;
    }

    if (show_expansion_pak_warning) {
        if (menu->actions.enter) {
            show_expansion_pak_warning = false;
            menu->load_pending.rom_file = true;
        } else if (menu->actions.back) {
            show_expansion_pak_warning = false;
            sound_play_effect(SFX_EXIT);
        }
        return;
    }

    if (menu->actions.enter) {
        if (rom_requires_missing_expansion_pak(menu)) {
            show_expansion_pak_warning = true;
            sound_play_effect(SFX_ERROR);
        } else {
            menu->load_pending.rom_file = true;
        }
    } else if (menu->actions.back) {
        sound_play_effect(SFX_EXIT);
        menu->next_mode = MENU_MODE_BROWSER;
    } else if (menu->actions.options) {
        refresh_save_backups_menu(menu);
        ui_components_context_menu_show(&options_context_menu);
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.lz_context) {
        if (show_extra_info_message) {
            show_extra_info_message = false;
        } else {
            show_extra_info_message = true;
        }
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.settings) { // TODO: change to go_right/go_left when those are implemented
        if (show_advanced_info_message) {
            show_advanced_info_message = false;
        } else {
            show_advanced_info_message = true;
        }
        sound_play_effect(SFX_SETTING);
    } else if (menu->actions.go_down) {
        if (full_description_cache && full_description_cache[0] != '\0') {
            // Hand ownership of the cached description off to the text viewer; it will
            // free it when closed. Clear our own references so deinit()/a later reload
            // don't touch the now-transferred buffer.
            menu->text_viewer.content = full_description_cache;
            menu->text_viewer.return_mode = MENU_MODE_LOAD_ROM;
            full_description_cache = NULL;
            menu->next_mode = MENU_MODE_TEXT_VIEWER;
            sound_play_effect(SFX_SETTING);
        }
    } else if (menu->actions.go_right) {
        iterate_metadata_image(menu, 1);
        sound_play_effect(SFX_CURSOR);
    } else if (menu->actions.go_left) {
        iterate_metadata_image(menu, -1);
        sound_play_effect(SFX_CURSOR);
    }
}

static void draw_console_details (menu_t *menu) {
    const ui_theme_t *th = ui_theme();
    char name[128], region[16];
    browser_carousel_clean_name(rom_filename ? rom_filename : "", false, name, sizeof(name), region, sizeof(region));

    char header[48];
    snprintf(header, sizeof(header), region[0] ? tr("N64 game  |  %s") : tr("N64 game"), region);
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 300, .height = 20, .wrap = WRAP_NONE },
        FNT_DEFAULT, 40, 30, header);

    // Large picture on the left: the front cover fills the frame, other pictures
    // (back, spines, cartridge, screenshots) are shown whole.
    surface_t *img = (boxart && !boxart->loading) ? boxart->image : NULL;
    const char *img_name = (metadata_images_scanned && current_metadata_image_index < metadata_image_count)
        ? metadata_image_names[current_metadata_image_index] : NULL;
    bool is_front = (current_metadata_image_index == 0) || (img_name && strstr(img_name, "boxart_front"));
    if (is_front || !img) {
        browser_carousel_cover_draw(name, ENTRY_TYPE_ROM, img, 40, 62, 264, 198, 16);
    } else {
        ui_components_rounded_box_draw(40, 62, 304, 260, 16, RGBA32(0x00, 0x00, 0x00, 0x60));
        float sx = 248.0f / img->width, sy = 182.0f / img->height;
        float sc = (sx < sy) ? sx : sy;
        int w = (int) (img->width * sc), h = (int) (img->height * sc);
        rdpq_mode_push();
            rdpq_set_mode_standard();
            rdpq_mode_filter(FILTER_BILINEAR);
            rdpq_tex_blit(img, 172 - w / 2, 161 - h / 2, &(rdpq_blitparms_t) { .scale_x = sc, .scale_y = sc, .filtering = true });
        rdpq_mode_pop();
    }

    // Which picture is shown, e.g. "Screenshot 2/5".
    if (metadata_images_scanned) {
        int total = 0, pos = 0;
        for (int i = 0; i < metadata_image_count; i++) {
            if (metadata_image_available[i]) {
                total++;
                if (i <= current_metadata_image_index) pos = total;
            }
        }
        if (total > 1) {
            const char *kind = "Cover";
            if (img_name) {
                if (strstr(img_name, "boxart_back")) kind = "Box back";
                else if (strstr(img_name, "boxart_") && !strstr(img_name, "boxart_front")) kind = "Spine";
                else if (strstr(img_name, "gamepak") || strstr(img_name, "cart")) kind = "Cartridge";
                else if (!strstr(img_name, "boxart")) kind = "Screenshot";
            }
            char label[48];
            snprintf(label, sizeof(label), "%s  %d/%d   ◀ ▶", tr(kind), pos, total);
            rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 264, .height = 20, .align = ALIGN_CENTER, .wrap = WRAP_NONE },
                FNT_DEFAULT, 40, 264, label, strlen(label));
        }
    }

    // Title and details on the right.
    int rx = 326;
    int rw = DISPLAY_WIDTH - 40 - rx;
    rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_BLUE, .width = rw, .height = 40, .wrap = WRAP_WORD },
        FNT_DEFAULT, rx, 64, name, strlen(name));

    char players[16];
    int np = menu->load.rom_info.meta.num_players;
    if (np > 1) {
        snprintf(players, sizeof(players), "1-%d", np);
    } else {
        snprintf(players, sizeof(players), "1");
    }
    char played[48];
    int play_seconds, play_count;
    if (playtime_get(path_get(menu->load.rom_path), &play_seconds, &play_count)) {
        char dur[24];
        playtime_format(play_seconds, dur, sizeof(dur));
        snprintf(played, sizeof(played), "%s  (%dx)", dur, play_count);
    } else {
        snprintf(played, sizeof(played), "%s", tr("Never"));
    }
    const char *labels[] = { "Save type", "Region", "Players", "Expansion Pak", "Rumble Pak", "Transfer Pak", "Cheats", "Played" };
    const char *values[] = {
        format_rom_save_type(rom_info_get_save_type(&menu->load.rom_info), menu->load.rom_info.features.controller_pak),
        format_rom_tv_type(rom_info_get_tv_type(&menu->load.rom_info), menu->load.rom_info.features.region_free),
        players,
        format_rom_expansion_pak_info(menu->load.rom_info.features.expansion_pak),
        format_rom_pak_feature_info(menu->load.rom_info.features.rumble_pak),
        format_rom_pak_feature_info(menu->load.rom_info.features.transfer_pak),
        format_boolean_type(menu->load.rom_info.settings.cheats_enabled),
        played,
    };
    int y = 104;
    for (int i = 0; i < 8; i++) {
        rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = 130, .height = 22, .wrap = WRAP_NONE },
            FNT_DEFAULT, rx, y, tr(labels[i]));
        rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_DEFAULT, .width = rw - 130, .height = 22, .wrap = WRAP_ELLIPSES },
            FNT_DEFAULT, rx + 130, y, tr(values[i]));
        y += 21;
    }

    // Description under the cover.
    const char *description = format_rom_description(menu);
    if (description && description[0] && strcmp(description, "No description available.") != 0) {
        rdpq_text_printn(&(rdpq_textparms_t) { .style_id = STL_GRAY, .width = DISPLAY_WIDTH - 80, .height = 44, .wrap = WRAP_WORD },
            FNT_DEFAULT, 40, 288, description, strlen(description));
    }

    // Start button.
    int bx0 = 40, bx1 = 330, by0 = 340, by1 = 384;
    ui_components_rounded_box_draw(bx0 + 1, by0 + 3, bx1 + 1, by1 + 3, 22, RGBA32(0x00, 0x00, 0x00, 0x28));
    ui_components_rounded_box_draw(bx0, by0, bx1, by1, 22, th->progressbar_done);
    ui_components_rounded_outline_draw(bx0 - 6, by0 - 6, bx1 + 6, by1 + 6, 28, 3, ui_theme_focus_color());
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_WHITE, .width = bx1 - bx0, .height = by1 - by0, .align = ALIGN_CENTER, .valign = VALIGN_CENTER, .wrap = WRAP_NONE },
        FNT_DEFAULT, bx0, by0, tr("A   Start game"));

    int sx0 = 350, sx1 = DISPLAY_WIDTH - 40;
    ui_components_rounded_box_draw(sx0 + 1, by0 + 3, sx1 + 1, by1 + 3, 22, RGBA32(0x00, 0x00, 0x00, 0x20));
    ui_components_rounded_box_draw(sx0, by0, sx1, by1, 22, th->panel_top);
    rdpq_text_print(&(rdpq_textparms_t) { .style_id = STL_DEFAULT, .width = sx1 - sx0, .height = by1 - by0, .align = ALIGN_CENTER, .valign = VALIGN_CENTER, .wrap = WRAP_NONE },
        FNT_DEFAULT, sx0, by0, tr("R   Options"));

    ui_components_box_draw(40, LAYOUT_ACTIONS_SEPARATOR_Y + 1, DISPLAY_WIDTH - 40, LAYOUT_ACTIONS_SEPARATOR_Y + 2, th->separator);
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_LEFT, VALIGN_TOP, "A: Start\nB: Back\n");
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_CENTER, VALIGN_TOP, "Start: Adv. Info\n◀ Change image ▶\n");
    ui_components_actions_bar_text_draw(STL_DEFAULT, ALIGN_RIGHT, VALIGN_TOP, "L|Z: Extra Info\nR: Options\n");
}

static void draw (menu_t *menu, surface_t *d) {
    rdpq_attach(d, NULL);

    ui_components_background_draw();
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (menu->load_pending.rom_file && menu->settings.loading_progress_bar_enabled) {
        ui_components_loader_draw(0.0f, NULL);
    } else {
#endif
        if (browser_carousel_active()) {
            draw_console_details(menu);
        } else {
        ui_components_layout_draw();

        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "%s\n"
            "%.20s\n",
            rom_filename,
            menu->load.rom_info.title
        );

        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\t%s\n",
            format_rom_description(menu)
            
        );

        ui_components_main_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "\n\n\n\n\n\n\n\n\n\n\n"
            "Save type:\t\t%s\n"
            "TV region:\t\t%s\n"
            "\n"
            "Expansion PAK:\t%s\n"
            "Rumble PAK:\t\t%s\n"
            "Transfer PAK:\t\t%s\n"
            "\n"
            "Datel Cheats:\t\t%s\n"
            "Patches:\t\t\t%s\n"
            "Clear RDRAM:\t\t%s\n"
            ,
            
            format_rom_save_type(rom_info_get_save_type(&menu->load.rom_info), menu->load.rom_info.features.controller_pak),
            format_rom_tv_type(rom_info_get_tv_type(&menu->load.rom_info), menu->load.rom_info.features.region_free),
            format_rom_expansion_pak_info(menu->load.rom_info.features.expansion_pak),
            format_rom_pak_feature_info(menu->load.rom_info.features.rumble_pak),
            format_rom_pak_feature_info(menu->load.rom_info.features.transfer_pak),
            format_boolean_type(menu->load.rom_info.settings.cheats_enabled),
            format_boolean_type(menu->load.rom_info.settings.patches_enabled),
            format_boolean_type(menu->load.rom_info.settings.clear_rdram_enabled)
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_LEFT, VALIGN_TOP,
            "A: Launch ROM\n"
            "B: Back\n"
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_CENTER, VALIGN_TOP,
            "Start: Adv. Info\n"
            "◀ Change game image ▶\n"
        );

        ui_components_actions_bar_text_draw(
            STL_DEFAULT,
            ALIGN_RIGHT, VALIGN_TOP,
            "L|Z: Extra Info\n"
            "R: Adv. Options\n"
        );

        if (boxart != NULL) {
            ui_components_boxart_draw(boxart);
        }
        }

        if (show_extra_info_message) {
            ui_components_messagebox_draw(
                "EXTRA ROM INFO\n"
                "\n"
                "Title: %.20s\n"
                "Age Rating: %s\n"
                "Players: %u\n"
                "Release Date: %s\n"
                "Author: %s\n"
                "Website: %s\n"
                "License: %s\n"
                "Game code: %c%c%c%c\n"
                "Media type: %s\n"
                "Variant: %s\n"
                "Version: %hhu\n"
                "CIC: %s\n\n\n"
                "Press L|Z to return.\n",
                menu->load.rom_info.title,
                format_age_rating(menu->load.rom_info.meta.age_rating),
                menu->load.rom_info.meta.num_players,
                menu->load.rom_info.meta.release_date,
                menu->load.rom_info.meta.author,
                menu->load.rom_info.meta.website,
                menu->load.rom_info.meta.osi_license,
                menu->load.rom_info.game_code[0], menu->load.rom_info.game_code[1], menu->load.rom_info.game_code[2], menu->load.rom_info.game_code[3],
                format_rom_media_type(menu->load.rom_info.category_code),
                format_rom_destination_market(menu->load.rom_info.destination_code),
                menu->load.rom_info.version,
                format_cic_type(rom_info_get_cic_type(&menu->load.rom_info))
            );
        }

        if (show_advanced_info_message) {
            bool show_libdragon_info = false;
            if (rom_is_homebrew_id(menu)) {
                // Only trust the libdragon-specific display once we've actually found its
                // embedded version info. ROM hacks also commonly adopt the "xEDx" game code
                // convention while still being built on the original, unmodified libUltra
                // ROM, in which case the standard fields below remain valid.
                compute_advanced_homebrew_info(menu);
                show_libdragon_info = advanced_homebrew_libdragon_version.found;
            }

            if (show_libdragon_info) {
                // Fields that are only meaningfully populated by official SDK/devkit
                // tooling (SDK version, clock rate, check code) aren't valid for homebrew
                // ROMs built with libdragon; show its own embedded version info instead,
                // and omit the rest rather than display misleading values.
                char advanced_info_buffer[512];
                int offset = snprintf(advanced_info_buffer, sizeof(advanced_info_buffer),
                    "ADVANCED ROM INFO\n"
                    "\n"
                    "Boot address: 0x%08lX\n"
                    "SDK version: libdragon %s%s (%s, %.7s)\n",
                    menu->load.rom_info.boot_address,
                    advanced_homebrew_libdragon_version.branch,
                    advanced_homebrew_libdragon_version.dirty ? "*" : "",
                    advanced_homebrew_libdragon_version.commit_date,
                    advanced_homebrew_libdragon_version.hash
                );

                snprintf(advanced_info_buffer + offset, sizeof(advanced_info_buffer) - offset,
                    "Endianness: %s\n\n\n"
                    "Press START to return.\n",
                    format_rom_endianness(menu->load.rom_info.endianness)
                );

                ui_components_messagebox_draw("%s", advanced_info_buffer);
            } else {
                ui_components_messagebox_draw(
                    "ADVANCED ROM INFO\n"
                    "\n"
                    "Boot address: 0x%08lX\n"
                    "SDK version: %.1f%c\n"
                    "Clock Rate: %.2fMHz\n"
                    "Check code: 0x%016llX\n"
                    "Endianness: %s\n\n\n"
                    "Press START to return.\n",
                    menu->load.rom_info.boot_address,
                    (menu->load.rom_info.libultra.version / 10.0f), menu->load.rom_info.libultra.revision,
                    menu->load.rom_info.clock_rate,
                    menu->load.rom_info.check_code,
                    format_rom_endianness(menu->load.rom_info.endianness)
                );
            }
        }

        if (show_expansion_pak_warning) {
            ui_components_messagebox_draw(
                "This ROM requires an Expansion Pak\n"
                "which was not detected.\n\n"
                "It may not run correctly without one.\n\n"
                "A: Continue anyway, B: Cancel\n"
            );
        }

        ui_components_context_menu_draw(&options_context_menu);

        if (pending_restore) {
            ui_components_messagebox_draw(
                "Restore the save from %s?\n\n"
                "Your current save is kept as the newest backup.\n\n"
                "A: Yes        B: No",
                backup_dates[pending_restore - 1]
            );
        } else if (restore_result == 1) {
            ui_components_messagebox_draw("Save restored.\n\nA: OK");
        } else if (restore_result == 2) {
            ui_components_messagebox_draw("Restoring the save failed.\n\nA: OK");
        }
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    }
#endif

    rdpq_detach_show();
}

static void draw_progress (float progress) {
    surface_t *d = (progress >= 1.0f) ? display_get() : display_try_get();

    if (d) {
        rdpq_attach(d, NULL);

        ui_components_background_draw();

        ui_components_loader_draw(progress, "Loading ROM...");

        rdpq_detach_show();
    }
}

static void draw_creating_save (float progress) {
    surface_t *d = display_get();

    if (d) {
        rdpq_attach(d, NULL);

        ui_components_background_draw();

        ui_components_loader_draw(progress, "Creating initial save file...");

        rdpq_detach_show();
    }
}

static void load (menu_t *menu) {
    debugf("Load ROM: load function called\n");
    cart_load_err_t err;
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (!menu->settings.loading_progress_bar_enabled) {
        err = cart_load_n64_rom_and_save(menu, NULL, NULL);
    } else  {
        err = cart_load_n64_rom_and_save(menu, draw_progress, draw_creating_save);
    }
#else
    err = cart_load_n64_rom_and_save(menu, draw_progress, draw_creating_save);
#endif

    if (err != CART_LOAD_OK) {
        menu_show_error(menu, cart_load_convert_error_message(err));
        return;
    }

    bookkeeping_history_add(&menu->bookkeeping, menu->load.rom_path, NULL, BOOKKEEPING_TYPE_ROM);

    menu->next_mode = MENU_MODE_BOOT;

    menu->boot_params->device_type = BOOT_DEVICE_TYPE_ROM;
    menu->boot_params->detect_cic_seed = rom_info_get_cic_seed(&menu->load.rom_info, &menu->boot_params->cic_seed);
    switch (rom_info_get_tv_type(&menu->load.rom_info)) {
        case ROM_TV_TYPE_PAL: menu->boot_params->tv_type = BOOT_TV_TYPE_PAL; break;
        case ROM_TV_TYPE_NTSC: menu->boot_params->tv_type = BOOT_TV_TYPE_NTSC; break;
        case ROM_TV_TYPE_MPAL: menu->boot_params->tv_type = BOOT_TV_TYPE_MPAL; break;
        default: menu->boot_params->tv_type = BOOT_TV_TYPE_PASSTHROUGH; break;
    }

    // Handle cheat codes only if Expansion Pak is present and cheats are enabled
    if (is_memory_expanded() && menu->load.rom_info.settings.cheats_enabled) {
        uint32_t tmp_cheats[MAX_CHEAT_CODE_ARRAYLIST_SIZE];
        size_t cheat_item_count = generate_enabled_cheats_array(get_cheat_codes(), tmp_cheats);

        if (cheat_item_count > 2) { // account for at least one valid cheat code (address and value), excluding the last two 0s
            // Allocate memory for the cheats array
            uint32_t *cheats = malloc(cheat_item_count * sizeof(uint32_t));
            if (cheats) {
                memcpy(cheats, tmp_cheats, cheat_item_count * sizeof(uint32_t));
                for (size_t i = 0; i + 1 < cheat_item_count; i += 2) {
                    debugf("Cheat %u: Address: 0x%08lX, Value: 0x%08lX\n", i / 2, cheats[i], cheats[i + 1]);
                }
                debugf("Cheats enabled, %u cheats found\n", cheat_item_count / 2);
                menu->boot_params->cheat_list = cheats;
            } else {
                debugf("Failed to allocate memory for cheat list\n");
                menu->boot_params->cheat_list = NULL;
            }
        } else {
            debugf("Cheats enabled, but no cheats found\n");
            menu->boot_params->cheat_list = NULL;
        }
    } else {
        debugf("Cheats disabled or Expansion Pak not present\n");
        menu->boot_params->cheat_list = NULL;
    }

    menu->boot_params->clear_rdram = menu->load.rom_info.settings.clear_rdram_enabled;

    // In-game reset uses the cheat engine's memory, so it needs the Expansion Pak, and the
    // reset routine talks to the SummerCart64.
    menu->boot_params->igr_enabled = menu->settings.igr_enabled && !menu->load.rom_info.settings.igr_disabled &&
                                     !igr_known_incompatible(&menu->load.rom_info) &&
                                     // the hook's boot code is stored at 63 MiB in the cartridge SDRAM
                                     (file_get_size(path_get(menu->load.rom_path)) <= 0x03F00000) &&
                                     is_memory_expanded() && (cart_type == CART_SC);
    menu->boot_params->igr_reserve_memory = false;
#if IGR_DIAG
    if (igr_is_carmageddon(&menu->load.rom_info) && is_memory_expanded() && (cart_type == CART_SC)) {
        menu->boot_params->igr_enabled = true;
        menu->boot_params->igr_reserve_memory = true;   // experiment: keep the game out of the engine's RAM
    }
#endif
}

/**
 * @brief Reset cached metadata image scan state.
 *
 * `metadata_image_names` entries for embedded images are borrowed pointers into
 * `menu->load.rom_info.meta` (boxart/cartart/screenshots); this must be called before
 * that metadata is freed (rom_info_free_meta) or replaced, otherwise a later
 * scan_metadata_images() no-op or image cycling could use stale/dangling names.
 */
static void reset_metadata_image_cache (void) {
    current_metadata_image_index = 0;
    metadata_images_scanned = false;
    metadata_image_count = 0;
    boxart_sd_fallback_attempted = false;
    advanced_homebrew_info_computed = false;
    memset(&advanced_homebrew_libdragon_version, 0, sizeof(advanced_homebrew_libdragon_version));

    if (full_description_cache) {
        free(full_description_cache);
        full_description_cache = NULL;
    }
    full_description_cache_loaded = false;

    for (uint16_t i = 0; i < METADATA_IMAGE_CACHE_MAX; i++) {
        metadata_image_available[i] = false;
        metadata_image_embedded[i] = false;
        metadata_image_names[i] = NULL;
    }
}

static void deinit (void) {
    ui_components_boxart_free(pending_boxart);
    pending_boxart = NULL;
    ui_components_boxart_free(boxart);
    boxart = NULL;
    ui_components_background_reload();
    reset_metadata_image_cache();
}


void view_load_rom_init (menu_t *menu) {
    // Must run unconditionally before any rom_info_free_meta()/rom_config_load() below:
    // metadata_image_names may hold borrowed pointers into the ROM metadata about to be
    // freed/replaced (e.g. on the Datel code editor return path, which skips deinit()).
    reset_metadata_image_cache();

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (!menu->settings.rom_autoload_enabled) {
#endif
        if (menu->load.rom_path) {
            rom_info_free_meta(&menu->load.rom_info);
            path_free(menu->load.rom_path);
        }

        if(menu->load.load_history_id != -1) {
            menu->load.rom_path = path_clone(menu->bookkeeping.history_items[menu->load.load_history_id].primary_path);
        } else if(menu->load.load_favorite_id != -1) {
            menu->load.rom_path = path_clone(menu->bookkeeping.favorite_items[menu->load.load_favorite_id].primary_path);
        } else {
            menu->load.rom_path = path_clone_push(menu->browser.directory, menu->browser.entry->name);
        }

        rom_filename = path_last_get(menu->load.rom_path);
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    }
#endif 

    if (show_extra_info_message) {
        show_extra_info_message = false;
    }
    if (show_advanced_info_message) {
        show_advanced_info_message = false;
    }
    show_expansion_pak_warning = false;

    debugf("Load ROM: loading ROM info from %s\n", path_get(menu->load.rom_path));
    rom_err_t err = rom_config_load(menu->load.rom_path, &menu->load.rom_info);
    if (err != ROM_OK) {
        rom_info_free_meta(&menu->load.rom_info);
        path_free(menu->load.rom_path);
        menu->load.rom_path = NULL;
        //disable the attempt at loading the favorite / history
        menu->load.load_history_id = -1;
        menu->load.load_favorite_id = -1;
        // FIXME: use bookkeeping_favorite_remove() here instead of just showing an error and leaving the broken favorite / history item in place
        menu_show_error(menu, convert_error_message(err));
        return;
    }

    if (!is_memory_expanded()) {
        menu->load.rom_info.settings.cheats_enabled = false;
    }

    if (menu->load.rom_info.meta.size_limit_exceeded) {
        menu_show_error(menu, "ROM metadata was skipped\nmetadata.ini exceeds size limit");
    }

#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    if (!menu->settings.rom_autoload_enabled) {
#endif
        current_metadata_image_index = 0;
        scan_metadata_images(menu);
        if (metadata_image_count > 0 && metadata_image_available[0] && metadata_image_embedded[0]) {
            uint8_t *data = NULL;
            size_t size = 0;
            if (!is_memory_expanded()) {
                ui_components_background_image_free_only();
            }
            if (rom_info_extract_metadata_image(&menu->load.rom_info, metadata_image_names[0], &data, &size)) {
                boxart = !is_memory_expanded()
                    ? ui_components_boxart_init_mem_into(
                        metadata_image_names[0], data, size,
                        BOXART_WIDTH_MAX, BOXART_HEIGHT_MAX,
                        ui_components_background_get_decode_buffer())
                    : ui_components_boxart_init_mem(
                        metadata_image_names[0], data, size,
                        BOXART_WIDTH_MAX, BOXART_HEIGHT_MAX);
            }
            if (boxart == NULL) {
                // The embedded entry passed the scan-time ZIP existence/size check but could
                // not actually be extracted or decoded; fall back to SD-card artwork instead
                // of leaving the ROM info screen without any boxart.
                ui_components_background_reload();
                boxart_sd_fallback_attempted = true;
                boxart = ui_components_boxart_init(
                    menu->storage_prefix, menu->load.rom_info.game_code,
                    menu->load.rom_info.title, IMAGE_BOXART_FRONT
                );
            }
        } else {
            boxart_sd_fallback_attempted = true;
            boxart = ui_components_boxart_init(
                menu->storage_prefix, menu->load.rom_info.game_code,
                menu->load.rom_info.title, IMAGE_BOXART_FRONT
            );
        }
        ui_components_context_menu_init(&options_context_menu);
#ifdef FEATURE_AUTOLOAD_ROM_ENABLED
    }
#endif

}

void view_load_rom_display (menu_t *menu, surface_t *display) {
    process(menu);

    if (pending_boxart && !pending_boxart->loading) {
        if (pending_boxart->image) {
            ui_components_boxart_free(boxart);
            boxart = pending_boxart;
            pending_boxart = NULL;
        } else {
            ui_components_boxart_free(pending_boxart);
            pending_boxart = NULL;
        }
    }

    if (boxart != NULL && !boxart->loading && boxart->image == NULL) {
        // Decode failed (or produced no image), on either memory configuration; drop the
        // unusable component. ui_components_background_reload() is a no-op if the
        // background was never freed (i.e. on an expanded-memory system).
        ui_components_background_reload();
        ui_components_boxart_free(boxart);
        boxart = NULL;

        // Fall back to SD-card artwork instead of leaving the ROM info screen without any
        // boxart, but only once per selected image: if the fallback itself fails to decode,
        // retrying it here every frame would retry the same unusable file forever.
        if (!boxart_sd_fallback_attempted) {
            boxart_sd_fallback_attempted = true;
            boxart = ui_components_boxart_init(
                menu->storage_prefix, menu->load.rom_info.game_code,
                menu->load.rom_info.title, IMAGE_BOXART_FRONT
            );
        }
    }

    draw(menu, display);

    if (menu->load_pending.rom_file) {
        menu->load_pending.rom_file = false;
        load(menu);
    }

    if (menu->next_mode != MENU_MODE_LOAD_ROM && menu->next_mode != MENU_MODE_DATEL_CODE_EDITOR) {
        // Preserve history/favorite context across a round-trip to the full description
        // view, so view_load_rom_init() reloads the same ROM entry when we return,
        // rather than falling back to whatever is currently selected in the browser.
        if (menu->next_mode != MENU_MODE_TEXT_VIEWER) {
            menu->load.load_history_id = -1;
            menu->load.load_favorite_id = -1;
        }
        deinit();
    }
}
