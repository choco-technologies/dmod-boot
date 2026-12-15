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
#include "soc/hp_sys_clkrst_reg.h"

#define CONSOLE_UART        0
#define CONSOLE_XTAL_HZ     40000000u   /* the clock of the UART: the XTAL, not divided */
#define CONSOLE_BAUD        115200u     /* the rate of the ROM and of the selector */
#define LAST_BYTE_US        100u        /* the byte that leaves the shift register after the FIFO is empty: 87 us at 115200 */
#define DRAIN_SPINS         2000000u    /* the FIFO (128 bytes, 11 ms at 115200) is waited for a bounded time: a few hundred ms at most */

/** The console UART at the rate of the ROM again: whatever a driver has done to it (another rate, a reset in the middle of its start), the
 *  report can be read where the log of the start is read. The source of the clock is the XTAL, the divider 40 MHz / 115200 (12.4 bits). */
static void console_restore( void )
{
    const uint32_t div16 = ( CONSOLE_XTAL_HZ * 16u + CONSOLE_BAUD / 2u ) / CONSOLE_BAUD;

    REG_SET_FIELD( HP_SYS_CLKRST_PERI_CLK_CTRL110_REG, HP_SYS_CLKRST_REG_UART0_CLK_SRC_SEL, 0 );
    REG_SET_BIT( HP_SYS_CLKRST_PERI_CLK_CTRL110_REG, HP_SYS_CLKRST_REG_UART0_CLK_EN );
    REG_SET_FIELD( HP_SYS_CLKRST_PERI_CLK_CTRL111_REG, HP_SYS_CLKRST_REG_UART0_SCLK_DIV_NUM, 0 );
    REG_SET_FIELD( HP_SYS_CLKRST_PERI_CLK_CTRL111_REG, HP_SYS_CLKRST_REG_UART0_SCLK_DIV_NUMERATOR, 0 );
    REG_SET_FIELD( HP_SYS_CLKRST_PERI_CLK_CTRL111_REG, HP_SYS_CLKRST_REG_UART0_SCLK_DIV_DENOMINATOR, 0 );
    REG_WRITE( UART_CLKDIV_SYNC_REG( CONSOLE_UART ), ( ( div16 >> 4 ) << UART_CLKDIV_S ) | ( ( div16 & 0xFu ) << UART_CLKDIV_FRAG_S ) );
    REG_SET_BIT( UART_REG_UPDATE_REG( CONSOLE_UART ), UART_REG_UPDATE );
}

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

    console_drain();                    /* (what a driver had in the FIFO goes at its rate) */
    console_restore();
    ets_printf( "\r\n*** FATAL FAULT (hart %u): mcause 0x%08x mepc 0x%08x mtval 0x%08x sp 0x%08x - restarting\r\n",
                (unsigned)hart, (unsigned)mcause, (unsigned)mepc, (unsigned)mtval, (unsigned)sp );
    DMOD_LOG_ERROR( "fatal fault (hart %u): mcause 0x%08x mepc 0x%08x mtval 0x%08x sp 0x%08x - restarting\n",
                    (unsigned)hart, (unsigned)mcause, (unsigned)mepc, (unsigned)mtval, (unsigned)sp );
    console_drain();
    software_reset();
    __builtin_unreachable();
}
