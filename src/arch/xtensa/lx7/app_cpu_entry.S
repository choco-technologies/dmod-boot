/*******************************************************************************
 * Xtensa LX7 (ESP32-S3): the entry of the second core (the APP CPU)
 *
 * The ROM of the chip keeps the APP CPU in reset until the first core has told it where to start (app_cpu.c), then it jumps
 * here: in the state of a reset (WINDOWBASE 0, no stack of ours, the vectors of the ROM, the interrupts masked). The code is in
 * the IRAM (the caches of this core are off until app_cpu.c has switched its buses on, so it may not run from the flash).
 *   1. the registers of the windows, the interrupts off, the stack of the core
 *   2. VECBASE to the vectors of the image (the same table as the first core's: the handlers of the windows are shared)
 *   3. dmboot_app_cpu_main()
 *******************************************************************************/
    .section .iram1, "ax"
    .align  4
    .global dmboot_app_cpu_entry
    .type   dmboot_app_cpu_entry, @function
dmboot_app_cpu_entry:
    movi    a0, 0
    wsr.windowbase a0
    movi    a0, 1
    wsr.windowstart a0
    rsync
    movi    a0, 0
    wsr.intenable a0
    movi    a1, dmboot_app_cpu_stack_end
    movi    a2, _vector_table
    wsr.vecbase a2
    movi    a2, 0x40020                     /* PS: WOE (the windows on) | UM (the user vector mode), INTLEVEL 0 */
    wsr.ps  a2
    rsync
    movi    a0, 0
    movi    a4, dmboot_app_cpu_main
    callx4  a4
1:  j       1b                              /* main returned (it does not: it parks the core by itself) */
    .size   dmboot_app_cpu_entry, . - dmboot_app_cpu_entry

/*------------------------------------------------------------------------------
  The level 4 interrupt of the second core (the weak xt_highint4 of the port does nothing): clear the source, count it. It runs on the
  stack of the interrupted code without the RTOS (no context save: only a2 and a3 are used, kept in a small area; the line is
  enabled on the second core only, so there is one user of the area). a0 is in EXCSAVE_4 (the vector put it there).
------------------------------------------------------------------------------*/
    .section .iram1, "ax"
    .align  4
    .global xt_highint4
    .type   xt_highint4, @function
xt_highint4:
    movi    a0, dmboot_app_cpu_hi4_save
    s32i    a2, a0, 0
    s32i    a3, a0, 4
    movi    a2, 0x600C0030                  /* SYSTEM_CPU_INTR_FROM_CPU_0_REG: the source of the interrupt */
    movi    a3, 0
    s32i    a3, a2, 0
    memw
    movi    a2, g_dmboot_app_cpu_irq_count
    l32i    a3, a2, 0
    addi    a3, a3, 1
    s32i    a3, a2, 0
    l32i    a2, a0, 0
    l32i    a3, a0, 4
    rsr.excsave4 a0                         /* restore a0 */
    rfi     4
    .size   xt_highint4, . - xt_highint4

    .section .bss.dmboot_app_cpu_hi4_save, "aw", @nobits
    .align  4
dmboot_app_cpu_hi4_save:
    .space  8

/* The stack of the core (2 kB, 16-byte aligned): in the RAM, as the rest of the bss */
    .section .bss.dmboot_app_cpu_stack, "aw", @nobits
    .align  16
    .global dmboot_app_cpu_stack
dmboot_app_cpu_stack:
    .space  2048
    .global dmboot_app_cpu_stack_end
dmboot_app_cpu_stack_end:

/*******************************************************************************
 * END OF FILE
 *******************************************************************************/
