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
