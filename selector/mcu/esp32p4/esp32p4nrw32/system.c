/**
 * @file system.c
 * @brief ESP32-P4: the watchdogs the ROM leaves armed, the revision of the chip, the first lines of the log, the idle of the selector
 */
#include <stdint.h>
#include "dmsel_platform.h"
#include "dmsel_mcu.h"
#include "soc/soc.h"
#include "soc/lp_wdt_reg.h"
#include "soc/timer_group_reg.h"
#include "soc/efuse_reg.h"
#include "rom/ets_sys.h"

/* The write key of the watchdogs (the same for all of them on this chip: lpwdt_ll.h, mwdt_ll.h of ESP-IDF) */
#define WDT_WKEY                0x50D83AA1u

/** The ROM arms the watchdogs of the LP domain and of the timer group 0 for the time of the boot (the "flash boot protection"); the
 *  ESP-IDF bootloader switches the protection off. The super watchdog is fed by the hardware from now on. */
static void watchdogs_off( void )
{
    REG_WRITE( LP_WDT_WPROTECT_REG, WDT_WKEY );
    REG_CLR_BIT( LP_WDT_CONFIG0_REG, LP_WDT_WDT_EN | LP_WDT_WDT_FLASHBOOT_MOD_EN );
    REG_WRITE( LP_WDT_WPROTECT_REG, 0 );
    REG_WRITE( LP_WDT_SWD_WPROTECT_REG, WDT_WKEY );
    REG_SET_BIT( LP_WDT_SWD_CONFIG_REG, LP_WDT_SWD_AUTO_FEED_EN );
    REG_WRITE( LP_WDT_SWD_WPROTECT_REG, 0 );
    for( int group = 0; group < 2; group++ )
    {
        REG_WRITE( TIMG_WDTWPROTECT_REG( group ), WDT_WKEY );
        REG_CLR_BIT( TIMG_WDTCONFIG0_REG( group ), TIMG_WDT_EN | TIMG_WDT_FLASHBOOT_MOD_EN );
        REG_WRITE( TIMG_WDTWPROTECT_REG( group ), 0 );
    }
}

/** The revision of the chip, major * 100 + minor (the wafer version in the eFuses, as esptool reads it) */
static uint32_t chip_revision( void )
{
    const uint32_t major = ( REG_GET_FIELD( EFUSE_RD_MAC_SYS_2_REG, EFUSE_WAFER_VERSION_MAJOR_HI ) << 2 )
                         | REG_GET_FIELD( EFUSE_RD_MAC_SYS_2_REG, EFUSE_WAFER_VERSION_MAJOR_LO );
    const uint32_t minor = REG_GET_FIELD( EFUSE_RD_MAC_SYS_2_REG, EFUSE_WAFER_VERSION_MINOR );
    return major * 100u + minor;
}

static void console_hex( const char* label, uint32_t value )
{
    char text[48];
    unsigned n = 0, i;

    while( *label != 0 && n < 28 ) text[n++] = *label++;
    text[n++] = '0';
    text[n++] = 'x';
    for( i = 0; i < 8; i++ ) text[n++] = "0123456789abcdef"[(value >> (28 - 4 * i)) & 0xF];
    text[n++] = '\n';
    text[n] = 0;
    dmsel_mcu_console( text );
}

void dmsel_mcu_init( void )
{
    int result;

    watchdogs_off();
    dmsel_mcu_console( "\ndmsel: esp32p4\n" );
    // (the ROM has refused an image of the selector for another revision already: the header says 3.0 .. 3.99)
    console_hex( "dmsel: revision ", chip_revision() );
    result = dmsel_mcu_flash_init();
    console_hex( "dmsel: flash map ", (uint32_t)result );
    // The first word at 0x2000 of the flash: the header of the image of the selector itself (e9 ...), if the mapping works
    console_hex( "dmsel: flash[0x2000] ", *(const volatile uint32_t*)( DMSEL_MCU_FLASH_ADDRESS + 0x2000u ) );
}

void dmsel_mcu_idle( void )
{
    // The selector stays here when nothing can be started: say so, so that a terminal opened later sees it as well
    dmsel_mcu_console( "dmsel: idle, nothing to start\n" );
    ets_delay_us( 2000000u );
}

/** NOT IMPLEMENTED: the layout of the board has to keep DMSEL_WATCHDOG_MS at 0 (the LP watchdog can do it) */
void dmsel_mcu_watchdog_start( void* user, uint32_t timeout_ms )
{
    (void)user;
    (void)timeout_ms;
}
