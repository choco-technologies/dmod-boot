/**
 * @file tick.c
 * @brief ESP32-P4: the tick of the RTOS - the SYSTIMER, its counter 0 and its target 0 in the periodic mode
 *
 * The SYSTIMER counts at 16 MHz (the crystal of 40 MHz through a fixed divider of 2.5) whatever the clock of the CPU is: the tick is right
 * before dmclk starts the PLL and after. The port of FreeRTOS calls vPortSetupTimerInterrupt() when the scheduler starts: the trap entry
 * of the port takes over from the early one here, the target 0 is routed to the line DMBOOT_ESP32P4_IRQ_TICK of the CLIC.
 */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "soc/soc.h"
#include "soc/systimer_reg.h"
#include "soc/interrupt_core0_reg.h"
#include "soc/clic_reg.h"
#include "dmboot_esp32p4_irq.h"
#include "esp32p4_private.h"

#define SYSTIMER_HZ             16000000u
#define TICK_PERIOD             ( SYSTIMER_HZ / configTICK_RATE_HZ )

extern void freertos_risc_v_trap_handler( void );       /* portASM.S of the port */

/* (the period is a field of 26 bits) */
_Static_assert( TICK_PERIOD > 0u && TICK_PERIOD < ( 1u << 26 ), "the tick period does not fit the SYSTIMER" );

void vPortSetupTimerInterrupt( void )
{
    dmboot_esp32p4_set_trap_entry( freertos_risc_v_trap_handler );

    /* the clock of the registers, the counter 0 counting (also while a debugger holds a core: it is the time of the system) */
    REG_SET_BIT( SYSTIMER_CONF_REG, SYSTIMER_CLK_EN | SYSTIMER_TIMER_UNIT0_WORK_EN );
    REG_CLR_BIT( SYSTIMER_CONF_REG, SYSTIMER_TIMER_UNIT0_CORE0_STALL_EN | SYSTIMER_TIMER_UNIT0_CORE1_STALL_EN );

    /* the target 0: off while it is set, the period on the counter 0, the periodic mode, loaded, on */
    REG_CLR_BIT( SYSTIMER_CONF_REG, SYSTIMER_TARGET0_WORK_EN );
    REG_WRITE( SYSTIMER_TARGET0_CONF_REG, ( TICK_PERIOD << SYSTIMER_TARGET0_PERIOD_S ) | SYSTIMER_TARGET0_PERIOD_MODE );
    REG_WRITE( SYSTIMER_COMP0_LOAD_REG, 1u );
    REG_SET_BIT( SYSTIMER_CONF_REG, SYSTIMER_TARGET0_WORK_EN );

    REG_WRITE( SYSTIMER_INT_CLR_REG, SYSTIMER_TARGET0_INT_CLR );
    REG_SET_BIT( SYSTIMER_INT_ENA_REG, SYSTIMER_TARGET0_INT_ENA );

    /* the source to the line (the map register takes the id of the CLIC), the line on */
    REG_WRITE( INTERRUPT_CORE0_SYSTIMER_TARGET0_INT_MAP_REG, CLIC_EXT_INTR_NUM_OFFSET + DMBOOT_ESP32P4_IRQ_TICK );
    dmboot_esp32p4_enable_line( DMBOOT_ESP32P4_IRQ_TICK );
}

/** The interrupt of the target 0 (init.c dispatches the line here): a tick of the kernel, a switch when it unblocked a task */
void dmboot_esp32p4_tick_interrupt( void )
{
    REG_WRITE( SYSTIMER_INT_CLR_REG, SYSTIMER_TARGET0_INT_CLR );
    portYIELD_FROM_ISR( xTaskIncrementTick() );
}
