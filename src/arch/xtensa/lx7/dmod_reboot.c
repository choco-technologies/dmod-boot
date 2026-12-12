/**
 * @brief ESP32-S3 system reset for the LX7 (the SW_SYS_RST bit of the RTC).
 *
 * The reset of the panic handler (shim/panic.S), on request: SW_SYS_RST of RTC_CNTL_OPTIONS0_REG resets the whole
 * chip - the boot ROM starts the selector again, and the selector starts the newest good image. The register is
 * read-modify-written, not overwritten: its other bits hold the isolation state of the analog parts, and the reset
 * bit itself is write-only.
 */
#include "dmod.h"
#include <stdint.h>

#define RTC_CNTL_OPTIONS0_REG    0x60008000u     /* the options register of the RTC (DR_REG_RTCCNTL_BASE) */
#define RTC_CNTL_SW_SYS_RST      0x80000000u     /* bit 31: software system reset */

int Dmod_Reboot(void)
{
    volatile uint32_t* const options0 = (volatile uint32_t*)RTC_CNTL_OPTIONS0_REG;
    uint32_t ps;

    __asm__ __volatile__( "rsil %0, 15" : "=a"( ps ) :: "memory" );   /* all interrupts masked */
    __asm__ __volatile__( "memw" ::: "memory" );
    *options0 |= RTC_CNTL_SW_SYS_RST;                                 /* the system resets */
    for(;;)
    {
    }
}