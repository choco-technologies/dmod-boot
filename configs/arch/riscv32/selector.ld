/* The selector (selector/): RISC-V 32 - the entry is _start (selector/arch/riscv32/startup.c), the stack grows down from the top of
   the region the mcu gives it (_stack_top, selector/linker/ram.ld) */
ENTRY(_start)
OUTPUT_FORMAT("elf32-littleriscv")
