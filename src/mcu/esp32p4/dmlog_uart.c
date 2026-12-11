/**
 * @file dmlog_uart.c
 * @brief ESP32-P4: the output of the log (dmlog_port_putc()) - the UART0, what is logged goes out of it as it is logged
 *
 * The log of the start is written to a ring that nobody reads until the console is up (and this board has no debug probe to read it
 * from the RAM). The UART0 is the console of the boards (the USB-UART bridge) and the ROM has set it up: it is only written to here -
 * the character goes to the FIFO of the transmitter, the status register says how many bytes it holds. The speed is the ROM's (115200),
 * until the driver of the UART sets its own.
 *
 * It runs with the interrupts off (dmlog does it for every character), so a full FIFO is waited for only for a bounded time and the
 * character is dropped after it.
 */
#include <stdint.h>
#include "soc/soc.h"
#include "soc/uart_reg.h"

#define UART_CONSOLE            0
#define UART_FIFO_SIZE          128u
#define UART_WAIT_SPINS         200000u     /* a byte takes 87 us at 115200; the CPU does 40..400 MHz: a few ms at least */

static void uart_put( char c )
{
    uint32_t spins = 0;
    while( REG_GET_FIELD( UART_STATUS_REG( UART_CONSOLE ), UART_TXFIFO_CNT ) >= UART_FIFO_SIZE - 1u && spins < UART_WAIT_SPINS )
    {
        spins++;
    }
    if( spins < UART_WAIT_SPINS )
    {
        REG_WRITE( UART_FIFO_REG( UART_CONSOLE ), (uint32_t)(uint8_t)c );
    }
}

void dmlog_port_putc( char c )
{
    if( c == '\n' )
    {
        uart_put( '\r' );
    }
    uart_put( c );
}
