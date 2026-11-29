/**
 * @file cheats.c
 * @brief Cheat Engine Implementation
 * @ingroup boot
 */

#include <libdragon.h>
#include "boot_io.h"
#include "cheats.h"
#include "igr_diag.h"
#include "vr4300_asm.h"
#include "reboot.h"

/* In-game reset routine (igr.S) and its data words. */
extern uint32_t igr_start[] __attribute__((section(".text")));
extern uint32_t igr_tv_type[] __attribute__((section(".text")));
extern uint32_t igr_version[] __attribute__((section(".text")));
extern uint32_t igr_reboot_entry[] __attribute__((section(".text")));
extern uint32_t igr_reboot_words[] __attribute__((section(".text")));
extern uint32_t igr_reboot_offset[] __attribute__((section(".text")));
extern uint32_t igr_entry[] __attribute__((section(".text")));
extern uint32_t igr_check[] __attribute__((section(".text")));
extern uint32_t igr_save_area[] __attribute__((section(".text")));
extern uint32_t igr_continue[] __attribute__((section(".text")));
extern uint32_t igr_end[] __attribute__((section(".text")));
extern uint32_t reboot __attribute__((section(".text")));


#define HIT_INVALIDATE_I ((4 << 2) | 0)
#define HIT_WRITE_BACK_D ((6 << 2) | 1)

#define D_CACHE_LINE_SIZE (16)

#define CAUSE_IRQ_PRE_NMI (1 << 12)
#define CAUSE_EXC_CODE_MASK (0x7C)
#define CAUSE_EXC_CODE_WATCH (0x5C)

#define WATCHLO_W (1 << 0)

#define RELOCATED_EXCEPTION_HANDLER_ADDRESS (0x80000120)
#define EXCEPTION_HANDLER_ADDRESS (0x80000180)
#define PATCHER_ADDRESS (0x80700000)
#define ENGINE_TEMPORARY_ADDRESS (PATCHER_ADDRESS + 0x10000)
#define DEFAULT_ENGINE_ADDRESS (0x807C5C00)

/*
 * With the in-game reset (SummerCart64 only) the patcher and the engine are stored in the
 * cartridge SDRAM behind the game while IPL3 runs. IPL3 can then initialize RDRAM exactly
 * like on a normal boot; skipping that (the classic cheat engine method) makes e.g.
 * Carmageddon 64 hang on a PAL console. IPL3 clears both RSP memories before it jumps to
 * the game, so they cannot be used. The patched IPL3 jumps to the patcher in cartridge
 * space, which copies the engine into RDRAM and then starts the game.
 */
#define CART_PATCHER_ADDRESS    (0xB3F00000)
#define CART_ENGINE_ADDRESS     (0xB3F01000)
#define CART_AREA_MAX_BYTES     (0x3000)

// physical PI addresses (io_read/io_write take PI bus addresses)
#define SC64_REG_SCR            (0x1FFF0000)
#define SC64_REG_DATA0          (0x1FFF0004)
#define SC64_REG_DATA1          (0x1FFF0008)
#define SC64_REG_KEY            (0x1FFF0010)
#define SC64_CFG_ROM_WRITE      (1)

static void sc64_set_config (uint32_t id, uint32_t value) {
    io_write(SC64_REG_DATA0, id);
    io_write(SC64_REG_DATA1, value);
    io_write(SC64_REG_SCR, 'C');
    while (io_read(SC64_REG_SCR) & (1u << 31));
}

static void sc64_write_cart (uint32_t address, io32_t *start, io32_t *end) {
    io_write(SC64_REG_KEY, 0x00000000);
    io_write(SC64_REG_KEY, 0x5F554E4C);
    io_write(SC64_REG_KEY, 0x4F434B5F);
    sc64_set_config(SC64_CFG_ROM_WRITE, 1);
    for (io32_t *p = start; p < end; p++, address += 4) {
        io_write(address & 0x1FFFFFFF, *p);
    }
    sc64_set_config(SC64_CFG_ROM_WRITE, 0);
    io_write(SC64_REG_KEY, 0xFFFFFFFF);
}

static bool rdram_preserved = false;

bool cheats_need_rdram_preserved (void) {
    return rdram_preserved;
}

/** @brief Cheat structure */
typedef struct {
    uint8_t type; /**< Cheat type */
    uint32_t address; /**< Cheat address */
    uint16_t value; /**< Cheat value */
} cheat_t;

/** @brief Cheat entry structure */
typedef struct {
    cheat_t main; /**< Main cheat */
    cheat_t sub; /**< Sub cheat */
} cheat_entry_t;

/** @brief Special cheat types enumeration */
typedef enum {
    SPECIAL_CLEAR_MEMORY = 0x20, /**< Clear memory between 0x80000200-0x80000300 on boot */
    SPECIAL_SECONDARY_EXCEPTION_HANDLER = 0xCC, /**< Use alternate exception handler */
    SPECIAL_SET_ENTRYPOINT_ADDR = 0xDE, /**< Set boot entrypoint address */
    SPECIAL_DISABLE_EXPANSION_PAK = 0xEE, /**< Disable Expansion Pak */
    SPECIAL_WRITE_BYTE_ON_BOOT = 0xF0, /**< Write byte on boot */
    SPECIAL_WRITE_SHORT_ON_BOOT = 0xF1, /**< Write short on boot */
    SPECIAL_SET_STORE_LOCATION = 0xFF, /**< Set store location */
} cheat_type_special_t;

#define IS_WIDTH_16(t) ((t) & (1 << 0))
#define IS_CONDITION_NOT_EQUAL(t) ((t) & (1 << 1))
#define IS_CONDITION_GS_BUTTON(t) ((t) & (1 << 3))

#define IS_TYPE_REPEATER(t) ((t) == 0x50)
#define IS_TYPE_WRITE(t) ((((t)&0xF0) == 0x80) || (((t)&0xF0) == 0xA0))
#define IS_TYPE_CONDITIONAL(t) (((t) == 0xD0) || ((t) == 0xD1) || ((t) == 0xD2) || ((t) == 0xD3))

#define IS_DOUBLE_ENTRY(t) (IS_TYPE_CONDITIONAL(t) || IS_TYPE_REPEATER(t))

#define X106_XOR_CONSTANT (0x0260BCD5)
#define X106_ENC_START (0x13C)

/**
 * @brief Get the XOR value for a given offset in the CIC x106 encrypted area.
 *
 * Calls to this function ought to always be reduced to constants.
 *
 * @param seed The IPL3 checksum seed (should always be 0x85 for x106; see cic_get_seed()).
 * @param offset The offset in the encrypted area to calculate for.
 * @return the calculated XOR value.
 */
__attribute__((always_inline))
static inline uint32_t cheats_calc_x106_xor(uint8_t seed, uint8_t offset) {
    uint32_t val = X106_XOR_CONSTANT * seed + 1;
    #pragma GCC unroll 256
    for (uint8_t i = 0; i < offset; i++) {
        val *= X106_XOR_CONSTANT;
    }
    return val;
}

/**
 * @brief Patch the IPL3 with the cheat engine.
 * 
 * @param cic_type The CIC type.
 * @param target The target address.
 * @return true if successful, false otherwise.
 */
#define PATCH_CHECK     (0)
#define PATCH_JUMP      (1)
#define PATCH_CART      (2)

static bool cheats_patch_ipl3 (cic_type_t cic_type, io32_t *target, int mode) {
    uint32_t patch_offset = 0;
    uint32_t j_instruction = I_J((uint32_t)(target));

    io32_t *ipl3 = SP_MEM->DMEM;

    switch (cic_type) {
    case CIC_5101: patch_offset = 476; break;
    case CIC_6101:
    case CIC_7102: patch_offset = 466; break;
    case CIC_x102: patch_offset = 475; break;
    case CIC_x103: patch_offset = 472; break;
    case CIC_x105: patch_offset = 499; break;
    case CIC_x106: patch_offset = 488; break;
    default: return true;
    }

    // NOTE: Check for "jr $t1" instruction
    //       Libdragon IPL3 could be brute-force signed with any retail
    //       CIC seed and checksum, and we support only retail libultra IPL3
    uint32_t test_instruction = cpu_io_read(&ipl3[patch_offset]);
    if (cic_type == CIC_x106) {
        // NOTE: CIC x106 IPL3 is partially scrambled
        test_instruction ^= cheats_calc_x106_xor(cic_get_seed(cic_type), patch_offset - X106_ENC_START);
    }

    if (test_instruction != I_JR(REG_T1)) {
        return false;
    }

    if (mode == PATCH_CHECK) {
        return false;
    }

    if (mode == PATCH_CART) {
        // Replace "lui t3, 0xB000; lw t1, 8(t3); jr t1" (load the entry point and start the
        // game) with a jump to the patcher in cartridge space, which reloads t1 itself.
        if (cic_type == CIC_x105 || cic_type == CIC_x106) {
            return true;
        }
        if (cpu_io_read(&ipl3[patch_offset - 2]) != I_LUI(REG_T3, 0xB000) ||
            cpu_io_read(&ipl3[patch_offset - 1]) != I_LW(REG_T1, 8, REG_T3)) {
            return true;
        }
        uint32_t t = (uint32_t) (target);
        cpu_io_write(&ipl3[patch_offset - 2], I_LUI(REG_T3, t >> 16));
        cpu_io_write(&ipl3[patch_offset - 1], I_JR(REG_T3));
        cpu_io_write(&ipl3[patch_offset], I_NOP());
        return false;
    }

    switch (cic_type) {
    case CIC_x105:
        // NOTE: This disables game code checksum verification
        cpu_io_write(&ipl3[486], I_NOP());
        break;

    case CIC_x106:
        // NOTE: CIC x106 IPL3 is partially scrambled
        j_instruction ^= cheats_calc_x106_xor(cic_get_seed(cic_type), patch_offset - X106_ENC_START);
        break;

    default: break;
    }

    cpu_io_write(&ipl3[patch_offset], j_instruction);

    return false;
}

/**
 * @brief Get the next cheat entry from the cheat list.
 * 
 * @param cheat_list Pointer to the cheat list.
 * @param cheat Pointer to the cheat entry structure.
 * @return true if successful, false otherwise.
 */
static bool cheats_get_next (uint32_t **cheat_list, cheat_entry_t *cheat) {
    cheat_t *c = &cheat->main;
    cheat->sub.type = 0;

    for (int i = 0; i < 2; i++) {
        uint32_t raw[2] = {(*cheat_list)[0], (*cheat_list)[1]};

        (*cheat_list) += 2;

        if ((raw[0] == 0) && (raw[1] == 0)) {
            return false;
        }

        c->type = ((raw[0] >> 24) & 0xFF);
        c->address = (raw[0] & 0xA07FFFFF);
        c->value = (raw[1] & 0xFFFF);

        if (!IS_DOUBLE_ENTRY(c->type)) {
            break;
        }

        c = &cheat->sub;
    }

    return true;
}

/**
 * @brief Get the engine address from the cheat list.
 * 
 * @param cheat_list Pointer to the cheat list.
 * @return io32_t* The engine address.
 */
static io32_t *cheats_get_engine_address (uint32_t *cheat_list) {
    cheat_entry_t cheat;
    while (cheats_get_next(&cheat_list, &cheat)) {
        if (cheat.main.type == SPECIAL_SET_STORE_LOCATION) {
            return (io32_t *)(cheat.main.address & 0x807FFFFF);
        }
    }
    return (io32_t *)(DEFAULT_ENGINE_ADDRESS);
}

/**
 * @brief Update the cache for the specified memory range.
 * 
 * @param start The start address.
 * @param end The end address.
 */
static void cheats_update_cache (volatile void *start, volatile void *end) {
    data_cache_hit_writeback(start, (end - start));
    inst_cache_hit_invalidate(start, (end - start));
}

#if IGR_DIAG
// Wait until the PI is idle (uses k1 only).
static io32_t *diag_pi_wait (io32_t *p) {
    *p++ = I_LUI(REG_K1, 0xA460);
    *p++ = I_LW(REG_K1, 0x10, REG_K1);
    *p++ = I_ANDI(REG_K1, REG_K1, 3);
    *p++ = I_BNE(REG_K1, REG_ZERO, -4);
    *p++ = I_NOP();
    return p;
}
#endif

/**
 * @brief Install the cheat engine.
 * 
 * @param cic_type The CIC type.
 * @param cheat_list Pointer to the cheat list.
 * @return true if successful, false otherwise.
 */
bool cheats_install (cic_type_t cic_type, uint32_t *cheat_list, const cheats_igr_t *igr) {
    static uint32_t empty_list[2] = { 0, 0 };
    bool use_igr = (igr && igr->enabled);
    rdram_preserved = false;
    if (!cheat_list) {
        if (!use_igr) {
            return false;
        }
        cheat_list = empty_list;
    }

    io32_t *engine_start = (io32_t *)(ENGINE_TEMPORARY_ADDRESS);
    io32_t *engine_p = engine_start;

    io32_t *patcher_start = (io32_t *)(PATCHER_ADDRESS);
    io32_t *patcher_p = patcher_start;

    if (cheats_patch_ipl3(cic_type, patcher_start, PATCH_CHECK)) {
        return false;
    }
    bool use_cart = use_igr && (cic_type != CIC_x105) && (cic_type != CIC_x106);
    if (use_cart) {
        // the patcher runs from cartridge space: restore the game entry point first
        *patcher_p++ = I_LUI(REG_T3, 0xB000);
        *patcher_p++ = I_LW(REG_T1, 8, REG_T3);
    }

    io32_t *final_engine_address = cheats_get_engine_address(cheat_list);

    // Original watch exception handler code written by Jay Oster 'Parasyte'
    // https://github.com/parasyte/alt64/blob/master/utils.c#L1024-L1054

    uint32_t ori_placeholder_instruction = I_ORI(REG_ZERO, REG_K0, A_OFFSET(RELOCATED_EXCEPTION_HANDLER_ADDRESS));
    uint32_t ori_placeholder_address = (uint32_t)(final_engine_address + 20);

    // Load cause register
    *engine_p++ = I_MFC0(REG_K0, C0_REG_CAUSE);

    // Disable watch exception when reset button is pressed
    *engine_p++ = I_ANDI(REG_K1, REG_K0, CAUSE_IRQ_PRE_NMI);
    *engine_p++ = I_BNEL(REG_K1, REG_ZERO, 1);
    *engine_p++ = I_MTC0(REG_ZERO, C0_REG_WATCH_LO);

    // Check if watch exception occurred, if yes then proceed to relocate the game exception handler
    *engine_p++ = I_ANDI(REG_K0, REG_K0, CAUSE_EXC_CODE_MASK);
    *engine_p++ = I_ORI(REG_K1, REG_ZERO, CAUSE_EXC_CODE_WATCH);
#if IGR_DIAG
    io32_t *diag_bne = engine_p;
    *engine_p++ = I_NOP(); // BNE patched below once the diag block size is known
    io32_t *diag_block = engine_p;
    // SRAM 0x08: EPC of the watch exception, 0x0C: Cause, 0x10: number of watch exceptions,
    // 0x1C: the store instruction
    engine_p = diag_pi_wait(engine_p);
    *engine_p++ = I_LUI(REG_K0, 0xA800);
    *engine_p++ = I_MFC0(REG_K1, C0_REG_EPC);
    *engine_p++ = I_SW(REG_K1, 0x08, REG_K0);
    engine_p = diag_pi_wait(engine_p);
    *engine_p++ = I_MFC0(REG_K1, C0_REG_CAUSE);
    *engine_p++ = I_SW(REG_K1, 0x0C, REG_K0);
    engine_p = diag_pi_wait(engine_p);
    *engine_p++ = I_LW(REG_K1, 0x10, REG_K0);
    *engine_p++ = I_ADDIU(REG_K1, REG_K1, 1);
    *engine_p++ = I_SW(REG_K1, 0x10, REG_K0);
    engine_p = diag_pi_wait(engine_p);
    *engine_p++ = I_MFC0(REG_K1, C0_REG_EPC);
    *engine_p++ = I_LW(REG_K1, 0, REG_K1);
    *engine_p++ = I_SW(REG_K1, 0x1C, REG_K0);
    engine_p = diag_pi_wait(engine_p);
    int diag_words = (int) (engine_p - diag_block);
    *diag_bne = I_BNE(REG_K0, REG_K1, 15 + diag_words);
    // the BNE compared k0/k1 before the block; the block clobbers them, which is fine
    // because the watch path reloads both.
#else
    *engine_p++ = I_BNE(REG_K0, REG_K1, 15); // Skips to after the 'eret' instruction
#endif

    // Extract base register number from the store instruction
    *engine_p++ = I_MFC0(REG_K1, C0_REG_EPC);
    *engine_p++ = I_LW(REG_K1, 0, REG_K1);
    *engine_p++ = I_LUI(REG_K0, 0x03E0);
    *engine_p++ = I_AND(REG_K1, REG_K0, REG_K1);
    *engine_p++ = I_SRL(REG_K1, REG_K1, 5);

    // Update create final instruction and update its target register number
    *engine_p++ = I_LUI(REG_K0, ori_placeholder_instruction >> 16);
    *engine_p++ = I_ORI(REG_K0, REG_K0, ori_placeholder_instruction);
    *engine_p++ = I_OR(REG_K0, REG_K0, REG_K1);

    // Write created instruction into placeholder (its address is known once it is emitted)
    io32_t *placeholder_refs = engine_p;
    *engine_p++ = I_NOP();
    *engine_p++ = I_NOP();

    // Force write and instruction cache invalidation
    *engine_p++ = I_NOP();
    *engine_p++ = I_NOP();

    // Load address base and execute created instruction
    *engine_p++ = I_LUI(REG_K0, A_BASE(RELOCATED_EXCEPTION_HANDLER_ADDRESS));
    ori_placeholder_address = (uint32_t) (final_engine_address + (engine_p - engine_start));
    *engine_p++ = I_NOP();
    placeholder_refs[0] = I_LUI(REG_K1, A_BASE(ori_placeholder_address));
    placeholder_refs[1] = I_SW(REG_K0, A_OFFSET(ori_placeholder_address), REG_K1);
    placeholder_refs[2] = I_CACHE(HIT_WRITE_BACK_D, A_OFFSET(ori_placeholder_address), REG_K1);
    placeholder_refs[3] = I_CACHE(HIT_INVALIDATE_I, A_OFFSET(ori_placeholder_address), REG_K1);

    // Return from the exception
    *engine_p++ = I_ERET();

    // In-game reset hook: save the registers igr_check uses and jump to it; it returns
    // to the instruction after the jump (see igr.S for the controller check itself).
    io32_t *igr_save[11];
    io32_t *igr_jump = NULL;
    io32_t *igr_continue_at = NULL;
    if (use_igr) {
        static const int saved_regs[10] = { REG_RA, REG_T9, REG_T0, REG_T1, REG_T2, REG_T3, REG_T4, REG_T5, REG_T6, REG_T7 };
        igr_save[0] = engine_p;
        *engine_p++ = I_NOP(); // lui k0, save area (patched)
        for (int i = 0; i < 10; i++) {
            igr_save[1 + i] = engine_p;
            *engine_p++ = I_NOP(); // sw reg, i*4(k0) (patched)
        }
        (void) saved_regs;
        igr_jump = engine_p;
        *engine_p++ = I_NOP(); // j igr_check (patched)
        *engine_p++ = I_NOP();
        igr_continue_at = engine_p;
    }

    cheat_entry_t cheat;

    while (cheats_get_next(&cheat_list, &cheat)) {
        cheat_t *c = &cheat.main;

        switch (c->type) {
            case SPECIAL_WRITE_BYTE_ON_BOOT:
            case SPECIAL_WRITE_SHORT_ON_BOOT: {
                *patcher_p++ = I_LUI(REG_K0, A_BASE(c->address));
                *patcher_p++ = I_ORI(REG_K1, REG_ZERO, c->value);
                *patcher_p++ = IS_WIDTH_16(c->type) ? I_SH(REG_K1, A_OFFSET(c->address), REG_K0)
                                                    : I_SB(REG_K1, A_OFFSET(c->address), REG_K0);
                break;
            }
            case SPECIAL_CLEAR_MEMORY: {
                *patcher_p++ = I_LUI(REG_K0, 0xA000);
                *patcher_p++ = I_ORI(REG_K1, REG_K0, (0x300 - 0x200) - 4);
                *patcher_p++ = I_SW(REG_ZERO, 0x0200, REG_K0);
                *patcher_p++ = I_BNE(REG_K0, REG_K1, -2); // could be BNEL
                *patcher_p++ = I_ADDIU(REG_K0, REG_K0, 4);
                break;
            }
            // N/A
            case SPECIAL_SECONDARY_EXCEPTION_HANDLER:
            // not needed with N64FlashcartMenu's boot method
            case SPECIAL_SET_ENTRYPOINT_ADDR:
            // already handled
            case SPECIAL_SET_STORE_LOCATION: {
                // do nothing
                break;
            }
            case SPECIAL_DISABLE_EXPANSION_PAK: {
                *patcher_p++ = I_LUI(REG_K0, 0xA000);
                *patcher_p++ = I_LUI(REG_K1, 0x0040);
                *patcher_p++ = I_SW(REG_K1, 0x318, REG_K0);
                *patcher_p++ = I_SW(REG_K1, 0x3F0, REG_K0);
                break;
            }
            default: {
                if (IS_TYPE_REPEATER(c->type)) {
                    if ((!IS_TYPE_WRITE(cheat.sub.type)) || IS_CONDITION_GS_BUTTON(cheat.sub.type)) {
                        continue;
                    }

                    int count = ((c->address >> 8) & 0xFF);
                    int step = (c->address & 0xFF);
                    int16_t increment = (int16_t)(c->value);

                    c = &cheat.sub;

                    for (int i = 0; i < count; i++) {
                        *engine_p++ = I_LUI(REG_K0, A_BASE(c->address));
                        *engine_p++ = I_ORI(REG_K1, REG_ZERO, c->value);
                        *engine_p++ = IS_WIDTH_16(c->type) ? I_SH(REG_K1, A_OFFSET(c->address), REG_K0)
                                                        : I_SB(REG_K1, A_OFFSET(c->address), REG_K0);

                        c->address += step;
                        c->value += increment;
                    }

                    continue;
                }

                if (IS_TYPE_CONDITIONAL(c->type)) {
                    if ((!IS_TYPE_WRITE(cheat.sub.type)) || IS_CONDITION_GS_BUTTON(cheat.sub.type)) {
                        continue;
                    }

                    *engine_p++ = I_LUI(REG_K0, A_BASE(c->address));
                    *engine_p++ = IS_WIDTH_16(c->type) ? I_LHU(REG_K0, A_OFFSET(c->address), REG_K0)
                                                    : I_LBU(REG_K0, A_OFFSET(c->address), REG_K0);
                    *engine_p++ = I_ORI(REG_K1, REG_ZERO, c->value & (IS_WIDTH_16(c->type) ? 0xFFFF : 0xFF));
                    *engine_p++ = IS_CONDITION_NOT_EQUAL(c->type) ? I_BEQ(REG_K0, REG_K1, 3) : I_BNE(REG_K0, REG_K1, 3);

                    c = &cheat.sub;
                }

                if (IS_TYPE_WRITE(c->type)) {
                    if (IS_CONDITION_GS_BUTTON(c->type)) {
                        continue;
                    }

                    *engine_p++ = I_LUI(REG_K0, A_BASE(c->address));
                    *engine_p++ = I_ORI(REG_K1, REG_ZERO, c->value);
                    *engine_p++ = IS_WIDTH_16(c->type) ? I_SH(REG_K1, A_OFFSET(c->address), REG_K0)
                                                    : I_SB(REG_K1, A_OFFSET(c->address), REG_K0);

                    continue;
                }
            }
        }
    }

    *engine_p++ = I_J(RELOCATED_EXCEPTION_HANDLER_ADDRESS);
    *engine_p++ = I_NOP();

    if (use_igr) {
        // Register save area, then the reset routine, its data and the reboot stub.
        uint32_t final_base = (uint32_t) (final_engine_address);
        uint32_t save_area = final_base + ((uint32_t) (engine_p - engine_start) * 4);
        while (((save_area & 0xFFFF) >= 0x7FD8) && ((save_area & 0xFFFF) < 0x8000)) {
            *engine_p++ = 0;    // keep the save area under one LUI base
            save_area += 4;
        }
        static const int saved_regs[10] = { REG_RA, REG_T9, REG_T0, REG_T1, REG_T2, REG_T3, REG_T4, REG_T5, REG_T6, REG_T7 };
        igr_save[0][0] = I_LUI(REG_K0, A_BASE(save_area));
        for (int i = 0; i < 10; i++) {
            igr_save[1 + i][0] = I_SW(saved_regs[i], A_OFFSET(save_area + i * 4), REG_K0);
            *engine_p++ = 0;
        }
        uint32_t continue_address = final_base + ((uint32_t) (igr_continue_at - engine_start) * 4);

        uint32_t igr_address = final_base + ((uint32_t) (engine_p - engine_start) * 4);
        uint32_t igr_entry_address = igr_address + (uint32_t) (igr_entry - igr_start) * 4;
        uint32_t igr_check_address = igr_address + (uint32_t) (igr_check - igr_start) * 4;
        *igr_jump = I_J(igr_check_address);
        (void) igr_entry_address;

        size_t igr_words = (size_t) (igr_end - igr_start);
        io32_t *igr_p = engine_p;
        for (size_t i = 0; i < igr_words; i++) {
            *engine_p++ = igr_start[i];
        }
        size_t reboot_words = (size_t) (&reboot_size) / sizeof(uint32_t);
        igr_p[igr_tv_type - igr_start] = igr->tv_type;
        igr_p[igr_version - igr_start] = igr->version;
        igr_p[igr_reboot_entry - igr_start] = (uint32_t) (&reboot);
        igr_p[igr_reboot_words - igr_start] = reboot_words;
        igr_p[igr_reboot_offset - igr_start] = igr_words * 4;
        igr_p[igr_save_area - igr_start] = save_area;
        igr_p[igr_continue - igr_start] = continue_address;
        for (size_t i = 0; i < reboot_words; i++) {
            *engine_p++ = (&reboot_start)[i];
        }
    }

    uint32_t j_engine_from_handler = I_J((uint32_t)(final_engine_address));
    (void) j_engine_from_handler;

    // Copy engine to the final location
    uint32_t engine_bytes = (uint32_t) (engine_p - engine_start) * 4;
    if (engine_bytes > CART_AREA_MAX_BYTES) {
        use_cart = false;   // too large: fall back to keeping RDRAM (patcher prologue is harmless)
    }
    uint32_t engine_src = use_cart ? CART_ENGINE_ADDRESS : (uint32_t) (engine_start);
    uint32_t engine_src_end = engine_src + engine_bytes;
    *patcher_p++ = I_LUI(REG_T3, A_BASE(engine_src));
    *patcher_p++ = I_ADDIU(REG_T3, REG_T3, A_OFFSET(engine_src));

    *patcher_p++ = I_LUI(REG_T4, A_BASE(engine_src_end));
    *patcher_p++ = I_ADDIU(REG_T4, REG_T4, A_OFFSET(engine_src_end));

    *patcher_p++ = I_LUI(REG_T5, A_BASE((uint32_t)(final_engine_address)));
    *patcher_p++ = I_ADDIU(REG_T5, REG_T5, A_OFFSET((uint32_t)(final_engine_address)));

    *patcher_p++ = I_ORI(REG_T6, REG_ZERO, 0);

    *patcher_p++ = I_LW(REG_K1, 0, REG_T3);
    *patcher_p++ = I_SW(REG_K1, 0, REG_T5);
    *patcher_p++ = I_ADDIU(REG_T3, REG_T3, 4);
    *patcher_p++ = I_ADDIU(REG_T5, REG_T5, 4);
    *patcher_p++ = I_BNE(REG_T3, REG_T4, -5);
    *patcher_p++ = I_ADDIU(REG_T6, REG_T6, 4);

    // Force write and invalidate instruction cache
    *patcher_p++ = I_LUI(REG_T5, A_BASE((uint32_t)(final_engine_address)));
    *patcher_p++ = I_ADDIU(REG_T5, REG_T5, A_OFFSET((uint32_t)(final_engine_address)));

    *patcher_p++ = I_CACHE(HIT_WRITE_BACK_D, 0, REG_T5);
    *patcher_p++ = I_CACHE(HIT_INVALIDATE_I, 0, REG_T5);
    *patcher_p++ = I_ADDIU(REG_T6, REG_T6, -D_CACHE_LINE_SIZE);
    *patcher_p++ = I_BGTZ(REG_T6, -4);
    *patcher_p++ = I_ADDIU(REG_T5, REG_T5, D_CACHE_LINE_SIZE);

#if !(IGR_DIAG && IGR_DIAG_NO_HOOK)
    // Write jump instruction to the exception handler
    *patcher_p++ = I_LUI(REG_K0, A_BASE(EXCEPTION_HANDLER_ADDRESS));
    *patcher_p++ = I_ADDIU(REG_K0, REG_K0, A_OFFSET(EXCEPTION_HANDLER_ADDRESS));

    *patcher_p++ = I_LUI(REG_K1, j_engine_from_handler >> 16);
    *patcher_p++ = I_ORI(REG_K1, REG_K1, j_engine_from_handler);
    *patcher_p++ = I_SW(REG_K1, 0, REG_K0);
    *patcher_p++ = I_SW(REG_ZERO, 4, REG_K0);

    *patcher_p++ = I_CACHE(HIT_WRITE_BACK_D, 0, REG_K0);
    *patcher_p++ = I_CACHE(HIT_INVALIDATE_I, 0, REG_K0);

    // Set watch exception on address 0x80000180
    *patcher_p++ = I_ORI(REG_K1, REG_ZERO, EXCEPTION_HANDLER_ADDRESS | WATCHLO_W);
    *patcher_p++ = I_MTC0(REG_K1, C0_REG_WATCH_LO);
    *patcher_p++ = I_MTC0(REG_ZERO, C0_REG_WATCH_HI);
#endif

    if (igr && igr->memory_size) {
        // osMemSize (IPL3 only sets it when it initializes RDRAM)
        *patcher_p++ = I_LUI(REG_K0, 0xA000);
        *patcher_p++ = I_LUI(REG_K1, igr->memory_size >> 16);
        *patcher_p++ = I_ORI(REG_K1, REG_K1, igr->memory_size & 0xFFFF);
        *patcher_p++ = I_SW(REG_K1, 0x318, REG_K0);
    }
    if (use_igr && igr->reserve_memory) {
        // osMemSize: keep the game out of the top 256 KiB where the engine lives
        *patcher_p++ = I_LUI(REG_K0, 0xA000);
        *patcher_p++ = I_LW(REG_K1, 0x318, REG_K0);
        *patcher_p++ = I_LUI(REG_T3, 0x0004);
        *patcher_p++ = I_SUBU(REG_K1, REG_K1, REG_T3);
        *patcher_p++ = I_SW(REG_K1, 0x318, REG_K0);
    }
    // (no diagnostic markers here: the patcher may run from cartridge space, where its own
    // PI writes would corrupt the instruction fetches)
    // Jump back to the game code
    *patcher_p++ = I_JR(REG_T1);
    *patcher_p++ = I_NOP();

    cheats_update_cache(engine_start, engine_p);
    cheats_update_cache(patcher_start, patcher_p);

    if (use_cart && ((uint32_t) (patcher_p - patcher_start) * 4) <= (CART_ENGINE_ADDRESS - CART_PATCHER_ADDRESS)) {
        sc64_write_cart(CART_PATCHER_ADDRESS, patcher_start, patcher_p);
        sc64_write_cart(CART_ENGINE_ADDRESS, engine_start, engine_p);
        if (!cheats_patch_ipl3(cic_type, (io32_t *) (CART_PATCHER_ADDRESS), PATCH_CART)) {
            return true;
        }
        // IPL3 did not look as expected: the engine source is cartridge space, so the
        // RDRAM method cannot be used either. Boot without the engine.
        return false;
    }
    if (use_cart) {
        return false;   // patcher too large for the cartridge area
    }
    rdram_preserved = true;
    cheats_patch_ipl3(cic_type, patcher_start, PATCH_JUMP);

    return true;
}
