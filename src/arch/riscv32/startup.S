/*******************************************************************************
 * RISC-V 32 startup code: the entry of the image (the reset handler)
 *
 * Whoever starts the image (the selector: selector/, or a debugger) jumps to its first instruction (DMBOOT_ROM_ORIGIN - the section
 * .vectors comes first in the linker script). Nothing of the chip is touched here: the chip is set up by main() through
 * dmboot_mcu_init() (src/mcu/<series>).
 *   1. the interrupts off (mstatus.MIE), the stack (the linker script: __stack_end__)
 *   2. the FPU on (mstatus.FS = initial), when the ABI has one: the code of the firmware uses its registers
 *   3. .data from the image, .bss zeroed
 *   4. main(0, NULL)
 * gp is not set: the code is built without the relaxation of the linker (the profile of dmod), nothing is addressed relative to it.
 *******************************************************************************/

#define MSTATUS_MIE             0x00000008
#define MSTATUS_FS_INITIAL      0x00002000
#define MSTATUS_FS_MASK         0x00006000

    .section .vectors, "ax"
    .global Reset_Handler
    .type   Reset_Handler, @function
Reset_Handler:
    csrci   mstatus, MSTATUS_MIE
    la      sp, __stack_end__

#if defined( __riscv_flen )
    li      t0, MSTATUS_FS_MASK
    csrc    mstatus, t0
    li      t0, MSTATUS_FS_INITIAL
    csrs    mstatus, t0
    fscsr   zero
#endif

    /* .data: from its load address in the image */
    la      t0, __data_start__
    la      t1, __data_end__
    la      t2, __data_init_start__
1:  bgeu    t0, t1, 2f
    lw      t3, 0( t2 )
    sw      t3, 0( t0 )
    addi    t0, t0, 4
    addi    t2, t2, 4
    j       1b
2:
    /* .bss */
    la      t0, __bss_start__
    la      t1, __bss_end__
3:  bgeu    t0, t1, 4f
    sw      zero, 0( t0 )
    addi    t0, t0, 4
    j       3b
4:
    fence   rw, rw
    li      a0, 0
    li      a1, 0
    call    main
    /* main() does not return; if it did, the core stops here (wfi with the interrupts off is woken by nothing that is taken) */
5:  wfi
    j       5b
    .size   Reset_Handler, . - Reset_Handler

/*******************************************************************************
 * The trap entry until the scheduler starts (the chip points mtvec here in dmboot_mcu_init(); vPortSetupTimerInterrupt() switches to
 * the port's). The port's entry cannot be used yet: it saves the context into the TCB that runs, and there is none. Every exception
 * here is fatal (fault.c: dmboot_riscv_early_fault() -> the chip reports it and restarts), on a stack of its own (the one of the code
 * that faulted may be what is broken). Aligned for the CLIC mode of mtvec (64 bytes) and for the direct one.
 *******************************************************************************/
    .section .text.dmboot_riscv_early_trap, "ax"
    .align  8
    .global dmboot_riscv_early_trap
    .type   dmboot_riscv_early_trap, @function
dmboot_riscv_early_trap:
    mv      a1, sp
    la      sp, dmboot_early_trap_stack_top
    csrr    a0, mcause
    call    dmboot_riscv_early_fault       /* does not return */
    .size   dmboot_riscv_early_trap, . - dmboot_riscv_early_trap

    .section .bss.dmboot_early_trap_stack, "aw", @nobits
    .align  4
dmboot_early_trap_stack:
    .space  1024
dmboot_early_trap_stack_top:

/*******************************************************************************
 * END OF FILE
 *******************************************************************************/
