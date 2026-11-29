/**
 * @file cheats.h
 * @brief Header file for cheat installation functions.
 * @ingroup boot
 */

#ifndef CHEATS_H__
#define CHEATS_H__

#include <stdbool.h>
#include <stdint.h>
#include "cic.h"

/**
 * @brief Installs cheats based on the CIC type.
 *
 * This function installs the cheats provided in the cheat list based on the
 * specified CIC type.
 *
 * @param cic_type The type of CIC (Copy Protection Chip) used.
 * @param cheat_list A pointer to an array of cheats to be installed.
 * @return true if the cheats were successfully installed, false otherwise.
 */
/** @brief Optional in-game reset (L+R+Z+Start returns to the menu, SummerCart64 only). */
typedef struct {
    bool enabled;       /**< Install the in-game reset check */
    uint32_t tv_type;   /**< TV type passed to the bootloader IPL3 (s4) */
    uint32_t version;   /**< Console version passed to IPL3 (s7) */
    bool reserve_memory; /**< Report 256 KiB less RDRAM to the game so it leaves the engine alone */
    uint32_t memory_size; /**< RDRAM size to store in osMemSize (0 = leave as IPL3 set it) */
} cheats_igr_t;

bool cheats_install(cic_type_t cic_type, uint32_t *cheat_list, const cheats_igr_t *igr);

/** @brief True if the installed engine lives in RDRAM during IPL3 (RDRAM must not be reset or cleared). */
bool cheats_need_rdram_preserved(void);

#endif // CHEATS_H__
