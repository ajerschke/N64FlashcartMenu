/**
 * @file igr_diag.h
 * @brief Diagnostic build switch for the in-game reset hook.
 *
 * With IGR_DIAG set to 1 the cheat engine and the reset routine write progress
 * markers into the cartridge SRAM (0xA8000000), which the SummerCart64 writes
 * back to the game's save file on the SD card even if the console hangs.
 */
#ifndef IGR_DIAG_H__
#define IGR_DIAG_H__

#define IGR_DIAG    (0)

/* Diagnostic build only: boot exactly like with the hook (engine copied, RDRAM reset
 * skipped, IPL3 patched) but do not arm the watch exception or replace the vector. */
#define IGR_DIAG_NO_HOOK    (0)

#endif
