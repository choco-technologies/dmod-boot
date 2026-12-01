/**
 * @brief The output of the log of the ESP32-S3 (dmlog_port_putc()): the UART0 - what is logged goes out of it as it is logged
 *
 * The log of the start is written to a ring of a few kB that nobody reads until the console is up, and the part of it that matters
 * (a driver that did not find its device) is overwritten by then. UART0 is the console of the boards (GPIO43/44) and the ROM has
 * set it up: it is only written to here - the character goes to the FIFO of the transmitter (0x60000000), the status register tells
 * how many bytes it holds. The speed is the one it has - 115200 of the ROM, until the driver of the UART sets its own.
 *
 * It runs with the interrupts off (dmlog does it for every character), so a full FIFO is waited for only for a bounded time and the
 * character is dropped after it.
 */

#include <stdint.h>

#define UART0_FIFO_REG      (*(volatile uint32_t*)0x60000000u)
#define UART0_STATUS_REG    (*(volatile uint32_t*)0x6000001Cu)
#define UART_TXFIFO_CNT(s)  (((s) >> 16) & 0x3FFu)
#define UART_FIFO_SIZE      128u
#define UART_WAIT_SPINS     20000u      /* a byte takes 87 us at 115200 and the CPU does ~20 MHz: this is a few ms */

static void uart_put(char c)
{
    uint32_t spins = 0;
    while (UART_TXFIFO_CNT(UART0_STATUS_REG) >= UART_FIFO_SIZE - 1u && spins < UART_WAIT_SPINS)
    {
        spins++;
    }
    if (spins < UART_WAIT_SPINS)
    {
        UART0_FIFO_REG = (uint32_t)(uint8_t)c;
    }
}

void dmlog_port_putc(char c)
{
    if (c == '\n')
    {
        uart_put('\r');
    }
    uart_put(c);
}
