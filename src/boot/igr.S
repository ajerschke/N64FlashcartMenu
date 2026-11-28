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
