/**
 * @file jump.c
 * @brief RISC-V 32: the jump into an image and the idle of the core
 *
 * The address is already one the code can be fetched from: the mcu has brought the image into the memory of the chip
 * (dmsel_mcu_prepare_jump: the MMU, the caches). The image starts with the interrupts off and sets its own trap entry.
 */
#include <stdint.h>
#include "dmsel_platform.h"

void dmsel_arch_jump( void* user, uint32_t entry_address )
{
    (void)user;
    __asm volatile ( "csrci mstatus, 0x8\n"
                     "fence rw, rw\n"
                     "fence.i\n"
                     "jr %0"
                     : : "r"( entry_address ) : "memory" );
    __builtin_unreachable();
}

void dmsel_arch_idle( void )
{
    __asm volatile ( "wfi" ::: "memory" );
}
