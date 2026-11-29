/**
 * @file igr.S
 * @brief In-game reset to menu (SummerCart64).
 * @ingroup boot
 *
 * Position independent routine that is copied into memory together with the cheat engine
 * and entered from the exception hook when L+R+Z+Start is held. It stops the RCP, switches
 * the SummerCart64 back to its bootloader (as a hardware reset does), loads the bootloader
 * IPL3 into DMEM, copies the reboot stub into IMEM and jumps to it.
 *
 * The data words at the end are filled in by cheats_install() before the game starts.
 */

#define MI_MASK             0xA430000C
#define SP_STATUS           0xA4040010
#define SP_DMA_BUSY         0xA4040018
#define DPC_STATUS          0xA410000C
#define VI_BASE             0xA4400000
#define AI_BASE             0xA4500000
#define PI_STATUS           0xA4600010
#define PI_DOM1_LAT         0xA4600014
#define SI_STATUS           0xA4800018
#include "igr_diag.h"

#define SC64_REGS           0xBFFF0000
#define ROM_BASE            0xB0000000
#define DMEM_BASE           0xA4000000
#define IMEM_BASE           0xA4001000

#define SC64_KEY_RESET      0x00000000
#define SC64_KEY_UNLOCK_1   0x5F554E4C
#define SC64_KEY_UNLOCK_2   0x4F434B5F
#define SC64_CMD_CONFIG_SET 0x43
#define SC64_CFG_BOOTLOADER 0
#define SC64_CFG_BOOT_MODE  5
#define SC64_BOOT_MODE_MENU 0

.macro PI_WAIT
    li $t4, PI_STATUS
1001:
    lw $t5, 0($t4)
    andi $t5, $t5, 3
    bnez $t5, 1001b
    nop
.endm

#define IGR_HOLD_COUNT      30          /* button reads with the combo held (~0.5 s) */
#define IGR_WARMUP_CHECKS   300         /* SI interrupts to ignore after the game started */

.set noat
.set noreorder
.section .text.igr, "ax", %progbits

igr_start:
    .global igr_start
igr_tv_type:
    .global igr_tv_type
    .word 0
igr_version:
    .global igr_version
    .word 0
igr_reboot_entry:
    .global igr_reboot_entry
    .word 0
igr_reboot_words:
    .global igr_reboot_words
    .word 0
igr_reboot_offset:
    .global igr_reboot_offset
    .word 0
igr_save_area:
    .global igr_save_area
    .word 0                         # 0x14: where the hook saved ra, t9, t0-t7
igr_continue:
    .global igr_continue
    .word 0                         # 0x18: hook address to return to
igr_counter:
    .word 0                         # 0x1C: consecutive checks with the combo held
igr_pass:
    .word 0                         # 0x20: 0 = scanning at SI_DRAM_ADDR, 1 = 64 bytes before
igr_warmup:
    .word IGR_WARMUP_CHECKS         # 0x24: SI interrupts to skip after the game started
igr_buffer:
    .word 0                         # 0x28: uncached address of the game's PIF buffer
igr_diag_count:
    .word 0                         # 0x2C: diagnostic build: number of hook calls
igr_diag_si:
    .word 0                         # 0x30: diagnostic build: logged SI interrupts


# Read byte number \idx (register) of the game's PIF buffer into \dst. Uses t5-t7.
.macro PIF_BYTE dst, idx
    andi $t5, \idx, 0x3C
    lw $t6, 0x28($t9)
    addu $t6, $t6, $t5
    lw $t5, 0($t6)
    andi $t6, \idx, 3
    sll $t6, $t6, 3
    li $t7, 24
    subu $t6, $t7, $t6
    srlv $t5, $t5, $t6
    andi \dst, $t5, 0xFF
.endm

# Called (not linked) from the exception hook after it saved ra, t9 and t0-t7.
# Walks the joybus command list in PIF RAM like the PIF does, finds the "read buttons"
# command of controller 1 and counts how long L+R+Z+Start are held.
igr_check:
    .global igr_check
    bal igr_check_here
    nop
igr_check_here:
    addiu $t9, $ra, -(igr_check_here - igr_start)

#if IGR_DIAG
.macro DIAG_PI_WAIT
    lui $t7, 0xA460
1002:
    lw $t6, 0x10($t7)
    andi $t6, $t6, 3
    bnez $t6, 1002b
    nop
.endm
    # Progress markers in cartridge SRAM (written back to the SD card by the SC64):
    # 0x14 hook calls, 0x18 last Cause, 0x20 last EPC, 0x40.. Cause/EPC of the first 32
    # calls, every 256 calls: 0x24/0x28 words at 0x80000120/124, 0x2C word at 0x80000180,
    # 0x30 warmup counter, 0x34 hold counter.
    lw $t0, 0x2C($t9)
    addiu $t0, $t0, 1
    sw $t0, 0x2C($t9)
    lui $t1, 0xA800
    sltiu $t3, $t0, 33
    beqz $t3, 1f
    nop
    # first 32 calls: ring of 32-byte records at 0x100: Cause, EPC, Status, MI_INTR,
    # MI_MASK, SP_STATUS, PI_STATUS, SI_STATUS
    addiu $t3, $t0, -1
    sll $t3, $t3, 5
    addu $t3, $t3, $t1
    mfc0 $t2, $13
    DIAG_PI_WAIT
    sw $t2, 0x100($t3)
    mfc0 $t2, $14
    DIAG_PI_WAIT
    sw $t2, 0x104($t3)
    mfc0 $t2, $12
    DIAG_PI_WAIT
    sw $t2, 0x108($t3)
    lui $t4, 0xA430
    lw $t2, 0x08($t4)
    DIAG_PI_WAIT
    sw $t2, 0x10C($t3)
    lw $t2, 0x0C($t4)
    DIAG_PI_WAIT
    sw $t2, 0x110($t3)
    lui $t4, 0xA404
    lw $t2, 0x10($t4)
    DIAG_PI_WAIT
    sw $t2, 0x114($t3)
    lui $t4, 0xA460
    lw $t2, 0x10($t4)
    DIAG_PI_WAIT
    sw $t2, 0x118($t3)
    lui $t4, 0xA480
    lw $t2, 0x18($t4)
    DIAG_PI_WAIT
    sw $t2, 0x11C($t3)
    b 3f
    nop
1:
    andi $t3, $t0, 0x3FF            # afterwards: summary every 1024 calls
    bnez $t3, 2f
    nop
3:
    DIAG_PI_WAIT
    sw $t0, 0x14($t1)
    mfc0 $t2, $13
    DIAG_PI_WAIT
    sw $t2, 0x18($t1)
    mfc0 $t2, $14
    DIAG_PI_WAIT
    sw $t2, 0x20($t1)
    mfc0 $t2, $9                    # COUNT: shows whether time still advances
    DIAG_PI_WAIT
    sw $t2, 0x38($t1)
    lui $t4, 0xA000
    lw $t2, 0x120($t4)
    DIAG_PI_WAIT
    sw $t2, 0x24($t1)
    lw $t2, 0x124($t4)
    DIAG_PI_WAIT
    sw $t2, 0x28($t1)
    lw $t2, 0x180($t4)
    DIAG_PI_WAIT
    sw $t2, 0x2C($t1)
    lw $t2, 0x24($t9)
    DIAG_PI_WAIT
    sw $t2, 0x30($t1)
    lw $t2, 0x1C($t9)
    DIAG_PI_WAIT
    sw $t2, 0x34($t1)
    DIAG_PI_WAIT
2:
#endif

    # Only look at the controllers when a serial transfer just finished (SI interrupt
    # pending). The PIF itself is never touched: the routine reads the copy of PIF RAM
    # the game just transferred into its own RDRAM buffer. This catches the "read
    # buttons" result even in games that send other commands (status, pak) right after
    # it, and cannot disturb the game's own controller communication.
    lui $t0, 0xA430
    lw $t1, 0x08($t0)               # MI_INTR
    andi $t1, $t1, 0x02             # SI
    beqz $t1, igr_check_out
    nop
    lw $t1, 0x24($t9)
    beqz $t1, 5f
    nop
    addiu $t1, $t1, -1
    b igr_check_out
    sw $t1, 0x24($t9)
5:
    lui $t0, 0xA480
    lw $t1, 0x18($t0)               # SI status: skip while a transfer is running
    andi $t1, $t1, 3
    bnez $t1, igr_check_out
    nop
    lw $t1, 0x00($t0)               # SI_DRAM_ADDR: the game's PIF buffer
    li $t3, 0x007FFFFC
    and $t1, $t1, $t3
    lui $t3, 0xA000
    or $t1, $t1, $t3
    sw $t1, 0x28($t9)
    sw $zero, 0x20($t9)             # first pass: buffer start as written by the game
#if IGR_DIAG
    # First 16 checked SI interrupts at SRAM 0x400 + n*0x48: raw SI_DRAM_ADDR, 8 words of
    # the buffer at that address, 8 words 64 bytes before it.
    lw $t2, 0x30($t9)
    sltiu $t3, $t2, 16
    beqz $t3, 7f
    addiu $t3, $t2, 1
    sw $t3, 0x30($t9)
    li $t3, 0x48
    multu $t2, $t3
    mflo $t3
    lui $t4, 0xA800
    addu $t3, $t3, $t4
    lui $t4, 0xA480
    lw $t2, 0x00($t4)
    DIAG_PI_WAIT
    sw $t2, 0x400($t3)
    lw $t4, 0x28($t9)
    li $t0, 8
6:
    lw $t2, 0($t4)
    DIAG_PI_WAIT
    sw $t2, 0x404($t3)
    lw $t2, -64($t4)
    DIAG_PI_WAIT
    sw $t2, 0x424($t3)
    addiu $t4, $t4, 4
    addiu $t3, $t3, 4
    addiu $t0, $t0, -1
    bnez $t0, 6b
    nop
    DIAG_PI_WAIT
7:
#endif
igr_scan_start:
    move $t0, $zero                 # position in PIF RAM
    move $t2, $zero                 # channel
igr_scan:
    sltiu $t1, $t0, 60
    beqz $t1, igr_scan_fail
    nop
    PIF_BYTE $t3, $t0
    li $t1, 0xFE                    # end of commands
    beq $t3, $t1, igr_scan_fail
    li $t1, 0xFD
    beq $t3, $t1, igr_scan_fail
    li $t1, 0xFF                    # padding
    bne $t3, $t1, 1f
    nop
    b igr_scan
    addiu $t0, $t0, 1
1:
    bnez $t3, 2f                    # 0x00: skip this channel
    nop
    addiu $t2, $t2, 1
    b igr_scan
    addiu $t0, $t0, 1
2:
    andi $t1, $t3, 0x3F             # bytes sent
    addiu $t4, $t0, 1
    PIF_BYTE $t3, $t4               # bytes received (+ error flags)
    bnez $t2, 4f
    nop
    # Controller 1: must be a successful "read buttons" (send 1, receive 4, command 0x01).
    andi $t5, $t3, 0xC0
    bnez $t5, igr_scan_fail
    andi $t5, $t3, 0x3F
    li $t6, 4
    bne $t5, $t6, igr_scan_fail
    li $t6, 1
    bne $t1, $t6, igr_scan_fail
    nop
    addiu $t4, $t0, 2
    PIF_BYTE $t3, $t4
    li $t6, 1
    bne $t3, $t6, igr_scan_fail
    nop
    addiu $t4, $t0, 3
    PIF_BYTE $t1, $t4               # A B Z Start dU dD dL dR
    addiu $t4, $t0, 4
    PIF_BYTE $t2, $t4               # RST - L R cU cD cL cR
    b igr_eval
    nop
4:
    andi $t3, $t3, 0x3F             # other channel: skip its block
    addu $t0, $t0, $t1
    addu $t0, $t0, $t3
    addiu $t0, $t0, 2
    b igr_scan
    addiu $t2, $t2, 1

igr_eval:
    andi $t3, $t2, 0x40             # never set by a real controller (0xFF-filled request)
    bnez $t3, igr_scan_fail
    andi $t3, $t1, 0x20             # Z
    beqz $t3, igr_nomatch
    andi $t3, $t2, 0x30             # L + R
    li $t4, 0x30
    bne $t3, $t4, igr_nomatch
    andi $t3, $t1, 0x10             # Start ...
    bnez $t3, igr_match
    andi $t3, $t2, 0x80             # ... or the controller's reset flag (L+R+Start held)
    beqz $t3, igr_nomatch
    nop
    b igr_match
    nop

igr_scan_fail:
    # Real hardware reports the address of the last 8-byte transfer (start + 0x38):
    # try the buffer start computed from that once.
    lw $t1, 0x20($t9)
    bnez $t1, igr_check_out
    li $t1, 1
    sw $t1, 0x20($t9)
    lw $t1, 0x28($t9)
    addiu $t1, $t1, -0x38
    b igr_scan_start
    sw $t1, 0x28($t9)

igr_match:
    lw $t3, 0x1C($t9)
    addiu $t3, $t3, 1
    sw $t3, 0x1C($t9)
    li $t4, IGR_HOLD_COUNT
    bne $t3, $t4, igr_check_out
    nop
    b igr_entry
    nop
igr_nomatch:
    sw $zero, 0x1C($t9)
igr_check_out:
    lw $k1, 0x18($t9)
    lw $k0, 0x14($t9)
    lw $ra, 0x00($k0)
    lw $t9, 0x04($k0)
    lw $t0, 0x08($k0)
    lw $t1, 0x0C($k0)
    lw $t2, 0x10($k0)
    lw $t3, 0x14($k0)
    lw $t4, 0x18($k0)
    lw $t5, 0x1C($k0)
    lw $t6, 0x20($k0)
    lw $t7, 0x24($k0)
    jr $k1
    nop

igr_entry:
    .global igr_entry

    # Leave the exception context with interrupts disabled.
    mtc0 $zero, $18                 # WatchLo: stop the cheat engine hook
    li $t0, 0x34000000              # CU1 | CU0 | FR
    mtc0 $t0, $12
    nop

    # Find out where this routine lives.
    bal igr_here
    nop
igr_here:
    addiu $t9, $ra, -(igr_here - igr_start)

    # Mask every RCP interrupt.
    li $t0, MI_MASK
    li $t1, 0x555
    sw $t1, 0($t0)

    # Let a running controller transfer finish.
    li $t0, SI_STATUS
1:
    lw $t1, 0($t0)
    andi $t1, $t1, 3
    bnez $t1, 1b
    nop

    # Halt the RSP (same flags as boot.c) and wait for its DMA.
    li $t0, SP_STATUS
    li $t1, 0x00AAAAAE
    sw $t1, 0($t0)
    li $t0, SP_DMA_BUSY
2:
    lw $t1, 0($t0)
    bnez $t1, 2b
    nop

    # Give the RDP a moment to drain (bounded wait).
    li $t0, DPC_STATUS
    li $t2, 0x00100000
3:
    lw $t1, 0($t0)
    andi $t1, $t1, 0x0170
    beqz $t1, 4f
    addiu $t2, $t2, -1
    bnez $t2, 3b
    nop
4:

    # Reset the PI and stop audio.
    li $t0, PI_STATUS
    li $t1, 3
    sw $t1, 0($t0)
    li $t0, AI_BASE
    sw $zero, 8($t0)
    sw $zero, 0($t0)
    sw $zero, 4($t0)

    # Wait for the start of a frame (bounded), then turn the VI off like boot.c does.
    li $t0, VI_BASE
    li $t2, 0x00200000
5:
    lw $t1, 0x10($t0)
    srl $t1, $t1, 1
    beqz $t1, 6f
    addiu $t2, $t2, -1
    bnez $t2, 5b
    nop
6:
    sw $zero, 0x00($t0)
    li $t1, 0x3FF
    sw $t1, 0x0C($t0)
    sw $zero, 0x14($t0)
    sw $zero, 0x04($t0)
    sw $zero, 0x08($t0)
    sw $zero, 0x18($t0)
    sw $zero, 0x1C($t0)
    sw $zero, 0x20($t0)
    sw $zero, 0x24($t0)
    sw $zero, 0x28($t0)
    sw $zero, 0x2C($t0)
    sw $zero, 0x30($t0)
    sw $zero, 0x34($t0)

    # SummerCart64: unlock the registers and map the bootloader again.
    li $t0, SC64_REGS
    PI_WAIT
    li $t1, SC64_KEY_RESET
    sw $t1, 0x10($t0)
    PI_WAIT
    li $t1, SC64_KEY_UNLOCK_1
    sw $t1, 0x10($t0)
    PI_WAIT
    li $t1, SC64_KEY_UNLOCK_2
    sw $t1, 0x10($t0)
    PI_WAIT
    li $t1, SC64_CFG_BOOTLOADER
    sw $t1, 0x04($t0)
    PI_WAIT
    li $t1, 1
    sw $t1, 0x08($t0)
    PI_WAIT
    li $t1, SC64_CMD_CONFIG_SET
    sw $t1, 0x00($t0)
    PI_WAIT
    li $t2, 0x00100000
7:
    lw $t1, 0x00($t0)
    bgez $t1, 8f                    # bit 31 = busy
    addiu $t2, $t2, -1
    bnez $t2, 7b
    nop
8:
    # Boot mode: menu (a "fast reboot" setting would otherwise restart the game).
    li $t1, SC64_CFG_BOOT_MODE
    sw $t1, 0x04($t0)
    PI_WAIT
    li $t1, SC64_BOOT_MODE_MENU
    sw $t1, 0x08($t0)
    PI_WAIT
    li $t1, SC64_CMD_CONFIG_SET
    sw $t1, 0x00($t0)
    PI_WAIT
    li $t2, 0x00100000
11:
    lw $t1, 0x00($t0)
    bgez $t1, 12f
    addiu $t2, $t2, -1
    bnez $t2, 11b
    nop
12:

    # PI timings: safe values first, then the ones from the bootloader header.
    li $t0, PI_DOM1_LAT
    li $t1, 0xFF
    sw $t1, 0x00($t0)
    sw $t1, 0x04($t0)
    li $t1, 0x0F
    sw $t1, 0x08($t0)
    li $t1, 0x03
    sw $t1, 0x0C($t0)
    li $t2, ROM_BASE
    lw $t1, 0($t2)
    andi $t3, $t1, 0xFF
    sw $t3, 0x00($t0)
    srl $t3, $t1, 8
    sw $t3, 0x04($t0)
    srl $t3, $t1, 16
    sw $t3, 0x08($t0)
    srl $t3, $t1, 20
    sw $t3, 0x0C($t0)

    # Bootloader IPL3 -> DMEM.
    li $t0, ROM_BASE + 0x40
    li $t1, DMEM_BASE + 0x40
    li $t2, DMEM_BASE + 0x1000
9:
    lw $t3, 0($t0)
    sw $t3, 0($t1)
    addiu $t0, $t0, 4
    addiu $t1, $t1, 4
    bne $t1, $t2, 9b
    nop

    # Reboot stub -> IMEM.
    lw $t2, 0x0C($t9)
    lw $t0, 0x10($t9)
    addu $t0, $t0, $t9
    li $t1, IMEM_BASE
10:
    lw $t3, 0($t0)
    sw $t3, 0($t1)
    addiu $t0, $t0, 4
    addiu $t1, $t1, 4
    addiu $t2, $t2, -1
    bnez $t2, 10b
    nop

    # Same register contract as boot.c: cold boot of the cartridge.
    move $s1, $zero                 # do not clear RDRAM
    move $a0, $zero                 # reset RDRAM normally
    move $s3, $zero                 # boot device: cartridge
    lw $s4, 0x00($t9)
    move $s5, $zero                 # reset type: cold
    li $s6, 0x3F                    # CIC seed of the bootloader IPL3 (6102)
    lw $s7, 0x04($t9)
    lw $t3, 0x08($t9)
    ctc1 $zero, $31
    jr $t3
    nop

igr_end:
    .global igr_end
