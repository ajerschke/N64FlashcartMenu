/**
 * @file cart_load.c
 * @brief Cart loading functions
 * @ingroup menu
 */

#include <string.h>
#include <sys/stat.h>
#include <libdragon.h>
#include "cart_load.h"
#include "sound.h"
#include "../boot/igr_diag.h"
#include "ini_parser.h"
#include "path.h"
#include "utils/fs.h"
#include "utils/utils.h"

#ifndef DDIPL_LOCATION
#define DDIPL_LOCATION          "/menu/64ddipl"
#endif
#ifndef EMU_LOCATION
#define EMU_LOCATION            "/menu/emulators"
#endif
#ifndef EMU_CONFIG
#define EMU_CONFIG              "/menu/emulators.ini"
#endif

/**
 * @brief Check if the 64DD is connected.
 * 
 * @return true if the 64DD is connected, false otherwise.
 */
bool is_64dd_connected (void) {
    bool is_64dd_io_present = ((io_read(0x05000540) & 0x0000FFFF) == 0x0000);
    bool is_64dd_ipl_present = (io_read(0x06001010) == 0x2129FFF8);
    return (is_64dd_io_present || is_64dd_ipl_present);
}

/**
 * @brief Create the saves subdirectory.
 * 
 * @param path Pointer to the path structure.
 * @return true if an error occurred, false otherwise.
 */
static bool create_saves_subdirectory (path_t *path) {
    path_t *save_folder_path = path_clone(path);
    path_pop(save_folder_path);
    path_push(save_folder_path, SAVE_DIRECTORY_NAME);
    bool error = directory_create(path_get(save_folder_path));
    path_free(save_folder_path);
    return error;
}

/**
 * @brief Convert the ROM save type to the flashcart save type.
 * 
 * @param save_type The ROM save type.
 * @return flashcart_save_type_t The flashcart save type.
 */
static flashcart_save_type_t convert_save_type (rom_save_type_t save_type) {
    switch (save_type) {
        case SAVE_TYPE_EEPROM_4KBIT: return FLASHCART_SAVE_TYPE_EEPROM_4KBIT;
        case SAVE_TYPE_EEPROM_16KBIT: return FLASHCART_SAVE_TYPE_EEPROM_16KBIT;
        case SAVE_TYPE_SRAM_256KBIT: return FLASHCART_SAVE_TYPE_SRAM_256KBIT;
        case SAVE_TYPE_SRAM_BANKED: return FLASHCART_SAVE_TYPE_SRAM_BANKED;
        case SAVE_TYPE_SRAM_1MBIT: return FLASHCART_SAVE_TYPE_SRAM_1MBIT;
        case SAVE_TYPE_FLASHRAM_1MBIT: return FLASHCART_SAVE_TYPE_FLASHRAM_1MBIT;
        case SAVE_TYPE_FLASHRAM_PKST2: return FLASHCART_SAVE_TYPE_FLASHRAM_PKST2;
        default: return FLASHCART_SAVE_TYPE_NONE;
    }
}

/**
 * @brief Convert the cart load error code to a human-readable message.
 * 
 * @param err The cart load error code.
 * @return char* The error message.
 */
char *cart_load_convert_error_message (cart_load_err_t err) {
    switch (err) {
        case CART_LOAD_OK: return "Cart load OK";
        case CART_LOAD_ERR_ROM_LOAD_FAIL: return "Error occured during ROM loading";
        case CART_LOAD_ERR_SAVE_LOAD_FAIL: return "Error occured during save loading";
        case CART_LOAD_ERR_BOOT_MODE_FAIL: return "Error occured during boot mode setting";
        case CART_LOAD_ERR_64DD_PRESENT: return "64DD accessory is connected to the N64";
        case CART_LOAD_ERR_64DD_IPL_NOT_FOUND: return "Required 64DD IPL file was not found";
        case CART_LOAD_ERR_64DD_IPL_LOAD_FAIL: return "Error occurred during 64DD IPL loading";
        case CART_LOAD_ERR_64DD_DISK_LOAD_FAIL: return "Error occurred during 64DD disk loading";
        case CART_LOAD_ERR_EMU_NOT_FOUND: return "Required emulator file was not found";
        case CART_LOAD_ERR_EMU_LOAD_FAIL: return "Error occurred during emulator ROM loading";
        case CART_LOAD_ERR_EMU_ROM_LOAD_FAIL: return "Error occurred during emulated ROM loading";
        case CART_LOAD_ERR_CREATE_SAVES_SUBDIR_FAIL: return "Couldn't create saves subdirectory";
        case CART_LOAD_ERR_EXP_PAK_NOT_FOUND: return "Mandatory Expansion Pak accessory was not found";
        case CART_LOAD_ERR_FUNCTION_NOT_SUPPORTED: return "Your flashcart doesn't support required functionality";
        default: return "Unknown error [CART_LOAD]";
    }
}

#define SAVE_BACKUP_DIRECTORY_NAME  "backups"
#define SAVE_BACKUP_COUNT           CART_LOAD_SAVE_BACKUP_COUNT
#define SAVE_BACKUP_MAX_SIZE        (256 * 1024)

static uint8_t *read_whole_file (const char *file, size_t *size) {
    FILE *f = fopen(file, "rb");
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > SAVE_BACKUP_MAX_SIZE) {
        fclose(f);
        return NULL;
    }
    uint8_t *data = malloc(len);
    if (data && fread(data, 1, len, f) != (size_t) len) {
        free(data);
        data = NULL;
    }
    fclose(f);
    *size = (size_t) len;
    return data;
}

static bool write_whole_file (const char *file, const uint8_t *data, size_t size) {
    FILE *f = fopen(file, "wb");
    if (!f) {
        return false;
    }
    bool ok = fwrite(data, 1, size, f) == size;
    fclose(f);
    return ok;
}

static void backup_path (path_t *save_path, int n, char *out, size_t out_size) {
    // <save dir>/backups/<name> (backup n).sav
    path_t *dir = path_clone(save_path);
    char *name = strdup(path_last_get(save_path));
    char *dot = strrchr(name, '.');
    if (dot) {
        *dot = '\0';
    }
    path_pop(dir);
    snprintf(out, out_size, "%s/%s/%s (backup %d).sav", path_get(dir), SAVE_BACKUP_DIRECTORY_NAME, name, n);
    free(name);
    path_free(dir);
}

/**
 * @brief Keep the last few versions of a save file before a game starts.
 *
 * Backups rotate from "(backup 1)" (newest) to "(backup 5)" (oldest). Nothing is written
 * when the save is unchanged since the newest backup. Failures are ignored on purpose:
 * a backup problem must never stop a game from starting.
 */
static void backup_save_file (path_t *save_path) {
    size_t size = 0;
    uint8_t *current = read_whole_file(path_get(save_path), &size);
    if (!current) {
        return;
    }

    char file[512];
    backup_path(save_path, 1, file, sizeof(file));
    size_t newest_size = 0;
    uint8_t *newest = read_whole_file(file, &newest_size);
    bool unchanged = newest && newest_size == size && memcmp(newest, current, size) == 0;
    free(newest);
    if (unchanged) {
        free(current);
        return;
    }

    path_t *dir = path_clone(save_path);
    path_pop(dir);
    path_push(dir, SAVE_BACKUP_DIRECTORY_NAME);
    directory_create(path_get(dir));
    path_free(dir);

    for (int n = SAVE_BACKUP_COUNT - 1; n >= 1; n--) {
        char from[512], to[512];
        backup_path(save_path, n, from, sizeof(from));
        backup_path(save_path, n + 1, to, sizeof(to));
        size_t older_size = 0;
        uint8_t *older = read_whole_file(from, &older_size);
        if (older) {
            write_whole_file(to, older, older_size);
            free(older);
        }
    }
    write_whole_file(file, current, size);
    free(current);
}

static path_t *save_path_for_rom (menu_t *menu) {
    path_t *path = path_clone(menu->load.rom_path);
    path_ext_replace(path, "sav");
    if (menu->settings.use_saves_folder) {
        path_push_subdir(path, SAVE_DIRECTORY_NAME);
    }
    return path;
}

int cart_load_list_save_backups (menu_t *menu, cart_load_save_backup_t backups[CART_LOAD_SAVE_BACKUP_COUNT]) {
    int count = 0;
    path_t *save = save_path_for_rom(menu);
    for (int n = 1; n <= CART_LOAD_SAVE_BACKUP_COUNT; n++) {
        char file[512];
        backup_path(save, n, file, sizeof(file));
        struct stat st;
        backups[n - 1].exists = (stat(file, &st) == 0) && (st.st_size > 0);
        backups[n - 1].modified = backups[n - 1].exists ? st.st_mtime : 0;
        if (backups[n - 1].exists) {
            count++;
        }
    }
    path_free(save);
    return count;
}

bool cart_load_restore_save_backup (menu_t *menu, int n) {
    if (n < 1 || n > CART_LOAD_SAVE_BACKUP_COUNT) {
        return false;
    }
    path_t *save = save_path_for_rom(menu);
    char file[512];
    backup_path(save, n, file, sizeof(file));
    size_t size = 0;
    uint8_t *data = read_whole_file(file, &size);
    if (!data) {
        path_free(save);
        return false;
    }
    // Keep the current save as the newest backup first, so a restore can be undone.
    if (file_exists(path_get(save))) {
        backup_save_file(save);
    } else if (menu->settings.use_saves_folder) {
        create_saves_subdirectory(save);
    }
    bool ok = write_whole_file(path_get(save), data, size);
    free(data);
    path_free(save);
    return ok;
}

/**
 * @brief Load an N64 ROM and its save file.
 * 
 * @param menu Pointer to the menu structure.
 * @param progress Progress callback function.
 * @return cart_load_err_t Error code.
 */
cart_load_err_t cart_load_n64_rom_and_save (menu_t *menu, flashcart_progress_callback_t progress, flashcart_progress_callback_t save_progress) {
    sound_stop_all();
    path_t *path = path_clone(menu->load.rom_path);

    bool byte_swap = (menu->load.rom_info.endianness == ENDIANNESS_BYTE_SWAP);
    flashcart_save_type_t save_type = convert_save_type(rom_info_get_save_type(&menu->load.rom_info));
#if IGR_DIAG
    // Diagnostic build: give Carmageddon 64 SRAM so the hook's progress markers reach the SD card.
    if (menu->load.rom_info.game_code[1] == 'C' && menu->load.rom_info.game_code[2] == 'D' &&
        strncmp(menu->load.rom_info.title, "CARMAGEDDON", 11) == 0) {
        save_type = FLASHCART_SAVE_TYPE_SRAM_256KBIT;
    }
#endif

    menu->flashcart_err = flashcart_load_rom(path_get(path), byte_swap, progress);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_ROM_LOAD_FAIL;
    }

    path_ext_replace(path, "sav");
    if (menu->settings.use_saves_folder) {
        if ((save_type != FLASHCART_SAVE_TYPE_NONE) && create_saves_subdirectory(path)) {
            path_free(path);
            return CART_LOAD_ERR_CREATE_SAVES_SUBDIR_FAIL;
        }
        path_push_subdir(path, SAVE_DIRECTORY_NAME);
    }

    if (save_progress && save_type != FLASHCART_SAVE_TYPE_NONE && !file_exists(path_get(path))) {
        save_progress(1.0f);
    }

    if (menu->settings.save_backups_enabled && save_type != FLASHCART_SAVE_TYPE_NONE && file_exists(path_get(path))) {
        backup_save_file(path);
    }

    menu->flashcart_err = flashcart_load_save(path_get(path), save_type);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_SAVE_LOAD_FAIL;
    }

#ifndef FEATURE_AUTOLOAD_ROM_ENABLED
    if (menu->settings.rom_fast_reboot_enabled) {
        if (!flashcart_has_feature(FLASHCART_FEATURE_ROM_REBOOT_FAST)) {
            return CART_LOAD_ERR_FUNCTION_NOT_SUPPORTED;
        }
        menu->flashcart_err = flashcart_set_next_boot_mode(FLASHCART_REBOOT_MODE_ROM);
        if (menu->flashcart_err != FLASHCART_OK) {
            path_free(path);
            return CART_LOAD_ERR_BOOT_MODE_FAIL;
        }
    }
#endif

    path_free(path);

    return CART_LOAD_OK;
}

/**
 * @brief Load the 64DD IPL and disk.
 * 
 * @param menu Pointer to the menu structure.
 * @param progress Progress callback function.
 * @return cart_load_err_t Error code.
 */
cart_load_err_t cart_load_64dd_ipl_and_disks (menu_t *menu, flashcart_progress_callback_t progress) {
    sound_stop_all();
    if (!flashcart_has_feature(FLASHCART_FEATURE_64DD)) {
        return CART_LOAD_ERR_FUNCTION_NOT_SUPPORTED;
    }

    if (is_64dd_connected()) {
        return CART_LOAD_ERR_64DD_PRESENT;
    }

    if (!is_memory_expanded()) {
        return CART_LOAD_ERR_EXP_PAK_NOT_FOUND;
    }

    path_t *path = path_init(menu->storage_prefix, DDIPL_LOCATION);
    flashcart_disk_parameters_t disk_parameters;

    disk_parameters.development_drive = (menu->load.disk_slots.primary.disk_info.region == DISK_REGION_DEVELOPMENT);
    disk_parameters.disk_type = menu->load.disk_slots.primary.disk_info.disk_type;
    memcpy(disk_parameters.bad_system_area_lbas, menu->load.disk_slots.primary.disk_info.bad_system_area_lbas, sizeof(disk_parameters.bad_system_area_lbas));
    memcpy(disk_parameters.defect_tracks, menu->load.disk_slots.primary.disk_info.defect_tracks, sizeof(disk_parameters.defect_tracks));

    switch (menu->load.disk_slots.primary.disk_info.region) {
        case DISK_REGION_DEVELOPMENT:
            path_push(path, "NDXJ0.n64");
            break;
        case DISK_REGION_JAPANESE:
            path_push(path, "NDDJ2.n64");
            break;
        case DISK_REGION_USA:
            path_push(path, "NDDE0.n64");
            break;
    }

    if (!file_exists(path_get(path))) {
        path_free(path);
        return CART_LOAD_ERR_64DD_IPL_NOT_FOUND;
    }

    menu->flashcart_err = flashcart_load_64dd_ipl(path_get(path), progress);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_64DD_IPL_LOAD_FAIL;
    }

    path_free(path);

    int swap_disk_count = 0;
    char *swap_disk_paths[3];
    for (int i = 0; i < 3; i++) {
        if (menu->load.disk_slots.swap_slot[i].disk_path) {
            swap_disk_paths[swap_disk_count++] = path_get(menu->load.disk_slots.swap_slot[i].disk_path);
        }
    }

    if (swap_disk_count > 0) {
        menu->flashcart_err = flashcart_load_64dd_disks(path_get(menu->load.disk_slots.primary.disk_path), &disk_parameters, swap_disk_paths, swap_disk_count);
    } else {
        menu->flashcart_err = flashcart_load_64dd_disk(path_get(menu->load.disk_slots.primary.disk_path), &disk_parameters);
    }
    if (menu->flashcart_err != FLASHCART_OK) {
        return CART_LOAD_ERR_64DD_DISK_LOAD_FAIL;
    }

    return CART_LOAD_OK;
}

/**
 * @brief Load an emulator and its ROM.
 * 
 * @param menu Pointer to the menu structure.
 * @param emu_type The type of emulator to load.
 * @param progress Progress callback function.
 * @return cart_load_err_t Error code.
 */
cart_load_err_t cart_load_emulator (menu_t *menu, cart_load_emu_type_t emu_type, flashcart_progress_callback_t progress) {
    sound_stop_all();
    path_t *path = path_init(menu->storage_prefix, EMU_LOCATION);

    flashcart_save_type_t save_type = FLASHCART_SAVE_TYPE_NONE;
    uint32_t emulated_rom_offset = 0x200000;
    uint32_t emulated_file_offset = 0;

    const char *emu_section = NULL;
    const char *default_rom_filename = NULL;

    switch (emu_type) {
        case CART_LOAD_EMU_TYPE_NES:
            emu_section = "nes";
            default_rom_filename = "neon64bu.rom";
            // Tested against Neon 64 v1.2, v0.3 and v2
            save_type = FLASHCART_SAVE_TYPE_SRAM_1MBIT;
            break;
        case CART_LOAD_EMU_TYPE_SNES:
            emu_section = "snes";
            default_rom_filename = "sodium64.z64";
            save_type = FLASHCART_SAVE_TYPE_SRAM_256KBIT;
            break;
        case CART_LOAD_EMU_TYPE_GAMEBOY:
            emu_section = "gb";
            default_rom_filename = "gb.v64";
            // TODO: Saves might be less problematic by using the FAKE type.
            save_type = FLASHCART_SAVE_TYPE_FLASHRAM_1MBIT; //FLASHCART_SAVE_TYPE_FLASHRAM_FAKE;
            break;
        case CART_LOAD_EMU_TYPE_GAMEBOY_COLOR:
            emu_section = "gbc";
            default_rom_filename = "gbc.v64";
            // TODO: Saves might be less problematic by using the FAKE type.
            save_type = FLASHCART_SAVE_TYPE_FLASHRAM_1MBIT; //FLASHCART_SAVE_TYPE_FLASHRAM_FAKE;
            break;
        case CART_LOAD_EMU_TYPE_SEGA_GENERIC_8BIT:
            emu_section = "sega8bit";
            default_rom_filename = "smsPlus64.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
        case CART_LOAD_EMU_TYPE_FAIRCHILD_CHANNELF:
            emu_section = "channelf";
            default_rom_filename = "Press-F.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
        case CART_LOAD_EMU_TYPE_SINCLAIR_ZXSPECTRUM:
            emu_section = "zxspectrum";
            default_rom_filename = "zx-spectrum.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
        case CART_LOAD_EMU_TYPE_MICROSOFT_MSX:
            emu_section = "msx";
            default_rom_filename = "msx.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
        case CART_LOAD_EMU_TYPE_DEV:
            emu_section = "dev";
            default_rom_filename = "dev_emu.z64";
            save_type = FLASHCART_SAVE_TYPE_NONE;
            break;
    }

    // Apply per-emulator overrides from sd:/menu/emulators.ini if present
    if (emu_section) {
        path_t *cfg_path = path_init(menu->storage_prefix, EMU_CONFIG);
        ini_t *cfg = ini_load(path_get(cfg_path));
        path_free(cfg_path);
        if (cfg) {
            const char *rom_override = ini_get_string(cfg, emu_section, "rom", default_rom_filename);
            char rom_filename_buf[256];
            strncpy(rom_filename_buf, rom_override, sizeof(rom_filename_buf) - 1);
            rom_filename_buf[sizeof(rom_filename_buf) - 1] = '\0';
            path_push(path, rom_filename_buf);
            int save_type_override = ini_get_int(cfg, emu_section, "save_type", (int) save_type);
            if (save_type_override >= FLASHCART_SAVE_TYPE_NONE && save_type_override < __FLASHCART_SAVE_TYPE_END) {
                save_type = (flashcart_save_type_t) save_type_override;
            }
            const char *rom_offset_str = ini_get_string(cfg, emu_section, "rom_offset", NULL);
            if (rom_offset_str) {
                char *end = NULL;
                unsigned long parsed = strtoul(rom_offset_str, &end, 0);
                if (end != rom_offset_str && *end == '\0') {
                    emulated_rom_offset = (uint32_t) parsed;
                }
            }
            ini_free(cfg);
        } else {
            char default_buf[256];
            strncpy(default_buf, default_rom_filename, sizeof(default_buf) - 1);
            default_buf[sizeof(default_buf) - 1] = '\0';
            path_push(path, default_buf);
        }
    }

    if (!file_exists(path_get(path))) {
        path_free(path);
        return CART_LOAD_ERR_EMU_NOT_FOUND;
    }

    menu->flashcart_err = flashcart_load_rom(path_get(path), false, progress);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_EMU_LOAD_FAIL;
    }

    path_free(path);

    path = path_clone_push(menu->browser.directory, menu->browser.entry->name);

    switch (emu_type) {
        case CART_LOAD_EMU_TYPE_SNES:
            // NOTE: The emulator expects the header to be removed from the ROM being uploaded.
            emulated_file_offset = ((file_get_size(path_get(path)) & 0x3FF) == 0x200) ? 0x200 : 0;
            break;
        default:
            break;
    }

    menu->flashcart_err = flashcart_load_file(path_get(path), emulated_rom_offset, emulated_file_offset);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_EMU_ROM_LOAD_FAIL;
    }

    path_ext_replace(path, "sav");
    if (menu->settings.use_saves_folder) {
        if ((save_type != FLASHCART_SAVE_TYPE_NONE) && create_saves_subdirectory(path)) {
            path_free(path);
            return CART_LOAD_ERR_CREATE_SAVES_SUBDIR_FAIL;
        }
        path_push_subdir(path, SAVE_DIRECTORY_NAME);
    }

    if (menu->settings.save_backups_enabled && save_type != FLASHCART_SAVE_TYPE_NONE && file_exists(path_get(path))) {
        backup_save_file(path);
    }

    menu->flashcart_err = flashcart_load_save(path_get(path), save_type);
    if (menu->flashcart_err != FLASHCART_OK) {
        path_free(path);
        return CART_LOAD_ERR_SAVE_LOAD_FAIL;
    }

    path_free(path);

    return CART_LOAD_OK;
}
