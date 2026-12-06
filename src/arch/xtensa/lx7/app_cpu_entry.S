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
    rsr.prid a0
    bbci    a0, 13, 1f
    movi    a0, dmboot_hi4_cores+24         /* the area of the second core */
    j       2f
1:  movi    a0, dmboot_hi4_cores            /* the area of the first one */
2:  s32i    a2, a0, 0
    s32i    a3, a0, 4
    l32i    a2, a0, 16                      /* the register of the source of the interrupt (SYSTEM_CPU_INTR_FROM_CPU_n_REG) */
    movi    a3, 0
    s32i    a3, a2, 0
    memw
    l32i    a2, a0, 20                      /* the count of the interrupts */
    addi    a2, a2, 1
    s32i    a2, a0, 20
    l32i    a2, a0, 8                       /* the request to park: stay here (code and data of the internal RAM only: the caches are off) */
    beqz    a2, 4f
    movi    a3, 1
    s32i    a3, a0, 12
    memw
3:  l32i    a2, a0, 8
    bnez    a2, 3b
    movi    a3, 0
    s32i    a3, a0, 12
    memw
4:  l32i    a2, a0, 0
    l32i    a3, a0, 4
    rsr.excsave4 a0                         /* restore a0 */
    rfi     4
    .size   xt_highint4, . - xt_highint4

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
