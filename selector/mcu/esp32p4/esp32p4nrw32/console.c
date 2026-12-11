/**
 * @file console.c
 * @brief The log of the selector on the UART0 of the ESP32-P4 (the USB-UART bridge of the board: /dev/ttyACM* on the host)
 *
 * There is no debug probe that reads the ring buffer of dmlog from the RAM here, so the text also goes out of the chip as it is logged.
 * The ROM has set the UART0 up (115200): the character goes to the FIFO of the transmitter; a full FIFO is waited for a bounded time.
 */
#include <stdint.h>
#include "dmsel_platform.h"
#include "soc/soc.h"
#include "soc/uart_reg.h"

#define CONSOLE_UART            0
#define UART_FIFO_SIZE          128u
#define WAIT_SPINS              200000u     // a byte takes 87 us at 115200: a few ms at the clock the ROM leaves

static void put_byte( char c )
{
    uint32_t spins = 0;

    while( REG_GET_FIELD( UART_STATUS_REG( CONSOLE_UART ), UART_TXFIFO_CNT ) >= UART_FIFO_SIZE - 1u && spins < WAIT_SPINS )
    {
        spins++;
    }
    if( spins < WAIT_SPINS )
    {
        REG_WRITE( UART_FIFO_REG( CONSOLE_UART ), (uint32_t)(uint8_t)c );
    }
}

void dmsel_mcu_console( const char* text )
{
    for( ; *text != 0; text++ )
    {
        if( *text == '\n' )
        {
            put_byte( '\r' );
        }
        put_byte( *text );
    }
}
