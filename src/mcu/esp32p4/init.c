/**
 * @file init.c
 * @brief ESP32-P4: the CLIC of the core and the dispatch of its lines (dmboot_mcu_init(), the handler of the interrupts of the port)
 *
 * The core runs the CLIC in its non-vectored mode: mtvec has the mode 3 (CLIC) and every interrupt and exception enters at the base of
 * mtvec - until the scheduler starts that is the early trap of the architecture (startup.S: every exception there is fatal), then the
 * trap handler of the port of FreeRTOS (tick.c switches to it). The port gives an interrupt to
 * freertos_risc_v_application_interrupt_handler(), with the id of the CLIC in the code of mcause: the lines the firmware keeps
 * (dmboot_esp32p4_irq.h) go to its handlers, every other one to the modules (Dmod_IrqAll, the same as the IRQs of the ARM ports and
 * the lines of the ESP32-S3).
 */
#include <stdint.h>
#include "dmod.h"
#include "soc/soc.h"
#include "soc/clic_reg.h"
#include "dmboot_esp32p4_irq.h"
#include "esp32p4_private.h"

#define MTVEC_MODE_CLIC         0x3u
#define MINTTHRESH_CSR          0x347                   /* the threshold of the interrupt level (the revision 3: the standard CSR) */
#define MCAUSE_CODE_MASK        0x00000FFFu
#define CLIC_MODE_MACHINE       3u
#define CLIC_LEVEL_HANDLERS     1u                      /* the level of every line: the same for all, the handlers do not nest */
/* The control byte has the level in its upper NLBITS bits, the rest are ones */
#define CLIC_CTL_LEVEL(level)   ( ( ( level ) << ( 8 - NLBITS ) ) | ( ( 1u << ( 8 - NLBITS ) ) - 1u ) )

extern void dmboot_riscv_early_trap( void );            /* src/arch/riscv32/startup.S */

/** Points mtvec at a trap entry, in the CLIC mode (the entry is aligned to 64 bytes at least) */
void dmboot_esp32p4_set_trap_entry( void ( *entry )( void ) )
{
    const uint32_t mtvec = (uint32_t)(uintptr_t)entry | MTVEC_MODE_CLIC;
    __asm__ volatile ( "csrw mtvec, %0" : : "r"( mtvec ) : "memory" );
}

/** The value of the control register of a line that is set up but disabled: the machine mode, level triggered, not vectored */
static uint32_t clic_line_setup( void )
{
    return ( CLIC_MODE_MACHINE << CLIC_INT_ATTR_MODE_S ) | ( CLIC_CTL_LEVEL( CLIC_LEVEL_HANDLERS ) << CLIC_INT_CTL_S );
}

void dmboot_mcu_init( void )
{
    dmboot_esp32p4_set_trap_entry( dmboot_riscv_early_trap );

    for( uint32_t line = 0; line < DMBOOT_ESP32P4_IRQ_LINES; line++ )
    {
        REG_WRITE( CLIC_INT_CTRL_REG( CLIC_EXT_INTR_NUM_OFFSET + line ), clic_line_setup() );
    }
    /* every level is taken (the interrupts are still off: mstatus.MIE, until the first task starts) */
    __asm__ volatile ( "csrw %0, zero" : : "i"( MINTTHRESH_CSR ) : "memory" );
}

/** Enables a line of the CLIC (the firmware's own lines: the tick) */
void dmboot_esp32p4_enable_line( uint32_t line )
{
    REG_SET_BIT( CLIC_INT_CTRL_REG( CLIC_EXT_INTR_NUM_OFFSET + line ), CLIC_INT_IE );
}

/**
 * @brief The handler of the interrupts (the port of FreeRTOS calls it on the stack of the interrupts, with the interrupts off)
 *
 * @param mcause The cause: the id of the CLIC in the bits 11:0
 */
void freertos_risc_v_application_interrupt_handler( uint32_t mcause )
{
    const uint32_t id = mcause & MCAUSE_CODE_MASK;

    if( id < CLIC_EXT_INTR_NUM_OFFSET || id >= CLIC_EXT_INTR_NUM_OFFSET + DMBOOT_ESP32P4_IRQ_LINES )
    {
        return;                                         /* (an internal interrupt of the CLIC: none is enabled) */
    }

    const uint32_t line = id - CLIC_EXT_INTR_NUM_OFFSET;
    if( line == DMBOOT_ESP32P4_IRQ_TICK )
    {
        dmboot_esp32p4_tick_interrupt();
    }
    else
    {
        Dmod_IrqAll( (int)line );
    }
}
