/**
 * @file startup.c
 * @brief RISC-V 32: the entry of the selector (the ROM jumps here after it has loaded the image) - the interrupts off, the stack, the FPU,
 *        the bss (the RAM and the stack: mcu selector.ld, ram.ld)
 *
 * Nothing here uses an interrupt. gp is not set: the selector is built without the relaxation of the linker and without small data.
 */
#include <stdint.h>

extern uint32_t _sbss, _ebss;
int main( void );

__asm__(
    "   .section .entry.text, \"ax\"\n"
    "   .global _start\n"
    "   .type   _start, @function\n"
    "_start:\n"
    "   csrci   mstatus, 0x8\n"                         // MIE off
    "   la      sp, _stack_top\n"
#if defined( __riscv_flen )
    "   li      t0, 0x6000\n"                           // mstatus.FS: initial (the ABI passes floats in the registers of the FPU)
    "   csrc    mstatus, t0\n"
    "   li      t0, 0x2000\n"
    "   csrs    mstatus, t0\n"
#endif
    "   call    dmsel_start\n"
    "1: wfi\n"                                          // (dmsel_start does not return)
    "   j       1b\n"
    "   .size   _start, . - _start\n"
);

__attribute__(( optimize( "no-tree-loop-distribute-patterns" ), noreturn, used ))
void dmsel_start( void )
{
    uint32_t* dst;

    for( dst = &_sbss; dst < &_ebss; ) *dst++ = 0;
    main();
    __builtin_trap();                                   // main() of the selector does not return: a jump, or its idle loop
}
