/*
 * dmboot_esp32p4_call_on_stack( fn, arg, stack_top ): calls fn( arg ) on another stack and returns what it returns.
 *
 * The work on the flash (flash.c) runs with the L2 cache suspended, when the PSRAM - where the stack of the calling thread may be - cannot
 * be reached: the work runs on a stack in the internal RAM. The caller has the interrupts off; ra and sp are kept on the new stack.
 */
    .section .text.dmboot_esp32p4_call_on_stack, "ax"
    .global dmboot_esp32p4_call_on_stack
    .type   dmboot_esp32p4_call_on_stack, @function
    .align  2
dmboot_esp32p4_call_on_stack:
    addi    a2, a2, -16
    sw      ra, 12(a2)
    sw      sp, 8(a2)
    mv      sp, a2
    mv      t0, a0
    mv      a0, a1
    jalr    t0
    lw      ra, 12(sp)
    lw      sp, 8(sp)
    ret
    .size   dmboot_esp32p4_call_on_stack, . - dmboot_esp32p4_call_on_stack
