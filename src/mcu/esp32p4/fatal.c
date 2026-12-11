/**
 * @file fatal.c
 * @brief ESP32-P4: a fault that cannot be contained to a process (src/arch/riscv32/fault.c) - the report and the restart
 *
 * Nothing of the system can be trusted any more, so the report goes straight out of the console UART through the ROM (ets_printf, its
 * own driver of the UART0) and into the log, and the whole chip is reset by the ROM (software_reset: the digital system, both cores).
 */
#include <stdint.h>
#include "dmod.h"
#include "rom/ets_sys.h"
#include "rom/rtc.h"
#include "soc/soc.h"
#include "soc/uart_reg.h"

#define CONSOLE_UART        0
#define LAST_BYTE_US        100u        /* the byte that leaves the shift register after the FIFO is empty: 87 us at 115200 */
#define DRAIN_SPINS         2000000u    /* the FIFO (128 bytes, 11 ms at 115200) is waited for a bounded time: a few hundred ms at most */

/** The report leaves the chip before the reset: the transmit FIFO of the console is waited for until it is empty */
static void console_drain( void )
{
    uint32_t spins = 0;
    while( REG_GET_FIELD( UART_STATUS_REG( CONSOLE_UART ), UART_TXFIFO_CNT ) != 0u && spins < DRAIN_SPINS )
    {
        spins++;
    }
    ets_delay_us( LAST_BYTE_US );
}

void dmboot_mcu_fatal_fault( uint32_t mcause, uint32_t mepc, uint32_t mtval, uint32_t sp )
{
    uint32_t hart;
    __asm__ volatile ( "csrr %0, mhartid" : "=r"( hart ) );

    ets_printf( "\r\n*** FATAL FAULT (hart %u): mcause 0x%08x mepc 0x%08x mtval 0x%08x sp 0x%08x - restarting\r\n",
                (unsigned)hart, (unsigned)mcause, (unsigned)mepc, (unsigned)mtval, (unsigned)sp );
    DMOD_LOG_ERROR( "fatal fault (hart %u): mcause 0x%08x mepc 0x%08x mtval 0x%08x sp 0x%08x - restarting\n",
                    (unsigned)hart, (unsigned)mcause, (unsigned)mepc, (unsigned)mtval, (unsigned)sp );
    console_drain();
    software_reset();
    __builtin_unreachable();
}
