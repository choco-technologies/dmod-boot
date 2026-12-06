/**
 * @file app_cpu.c
 * @brief Starting the second core (the APP CPU) of the ESP32-S3
 *
 * The chip has two LX7 cores; dmboot runs on the first one (the PRO CPU). The second one is held in reset by the ROM until it is
 * told where to start: the sequence is that of ESP-IDF (esp_system/port/cpu_start.c, start_other_core()): clear the stall of the
 * core, enable its clock, pulse its reset, tell the ROM the address of the entry. The entry (app_cpu_entry.S) and the code of
 * the core are in the IRAM: the buses of its caches are shut until they are switched on.
 *
 * The state of the core is in one structure (g_dmboot_app_cpu) that both cores see: the RAM is not cached. For now the core
 * only counts, which proves that it runs (JTAG or dmboot_app_cpu_counter() shows it).
 */
#include <errno.h>
#include <stdint.h>
#include "soc/soc.h"
#include "soc/system_reg.h"
#include "soc/rtc_cntl_reg.h"
#include "dmboot_app_cpu.h"

#define IRAM                    __attribute__((section(".iram1"), noinline, used))

/* ROM (esp32s3.rom.ld of ESP-IDF) */
#define ROM_SET_APPCPU_BOOT_ADDR    0x40000720UL    /* void (uint32_t entry) */
#define ROM_DELAY_US                0x40000600UL    /* void (uint32_t us) */

#define START_TIMEOUT_US        100000U             /* how long the first core waits for the second one to report */

#define PRID_APP_CPU            0xabab              /* PRID of the second core (the first one reads 0xcdcd) */

typedef struct
{
    volatile uint32_t magic;            /* DMBOOT_APP_CPU_MAGIC */
    volatile uint32_t state;            /* dmboot_app_cpu_state_t */
    volatile uint32_t prid;             /* PRID the core read (0xabab: it is the second one) */
    volatile uint32_t vecbase;          /* VECBASE it runs with */
    volatile uint32_t counter;          /* incremented by the core in its loop */
    volatile uint32_t ccount;           /* CCOUNT of the core at the last increment */
    volatile uint32_t stop;             /* the first core asks the second one to stop (to park) */
} app_cpu_state_t;

app_cpu_state_t g_dmboot_app_cpu;

extern void dmboot_app_cpu_entry( void );

IRAM void dmboot_app_cpu_main( void )
{
    uint32_t prid;
    uint32_t vecbase;
    uint32_t ccount;

    __asm__ volatile( "rsr.prid %0" : "=r"( prid ) );
    __asm__ volatile( "rsr.vecbase %0" : "=r"( vecbase ) );
    g_dmboot_app_cpu.prid = prid;
    g_dmboot_app_cpu.vecbase = vecbase;
    g_dmboot_app_cpu.state = DMBOOT_APP_CPU_RUNNING;

    while( g_dmboot_app_cpu.stop == 0U )
    {
        __asm__ volatile( "rsr.ccount %0" : "=r"( ccount ) );
        g_dmboot_app_cpu.ccount = ccount;
        g_dmboot_app_cpu.counter = g_dmboot_app_cpu.counter + 1U;
    }

    g_dmboot_app_cpu.state = DMBOOT_APP_CPU_STOPPED;
    while( g_dmboot_app_cpu.state == DMBOOT_APP_CPU_STOPPED )
    {
        __asm__ volatile( "waiti 15" );     /* parked: it wakes up only to look at the state again */
    }
}

int dmboot_app_cpu_start( void )
{
    if( g_dmboot_app_cpu.state != DMBOOT_APP_CPU_OFF )
    {
        return -EBUSY;
    }

    g_dmboot_app_cpu.magic = DMBOOT_APP_CPU_MAGIC;
    g_dmboot_app_cpu.state = DMBOOT_APP_CPU_STARTING;
    g_dmboot_app_cpu.stop = 0U;
    g_dmboot_app_cpu.counter = 0U;

    /* the stall that JTAG or a reset left, then the clock and the reset of the core (not when OpenOCD has done it already: that
       would clear its breakpoints) */
    CLEAR_PERI_REG_MASK( RTC_CNTL_OPTIONS0_REG, RTC_CNTL_SW_STALL_APPCPU_C0_M );
    CLEAR_PERI_REG_MASK( RTC_CNTL_SW_CPU_STALL_REG, RTC_CNTL_SW_STALL_APPCPU_C1_M );
    if( !REG_GET_BIT( SYSTEM_CORE_1_CONTROL_0_REG, SYSTEM_CONTROL_CORE_1_CLKGATE_EN ) )
    {
        REG_SET_BIT( SYSTEM_CORE_1_CONTROL_0_REG, SYSTEM_CONTROL_CORE_1_CLKGATE_EN );
        REG_CLR_BIT( SYSTEM_CORE_1_CONTROL_0_REG, SYSTEM_CONTROL_CORE_1_RUNSTALL );
        REG_SET_BIT( SYSTEM_CORE_1_CONTROL_0_REG, SYSTEM_CONTROL_CORE_1_RESETING );
        REG_CLR_BIT( SYSTEM_CORE_1_CONTROL_0_REG, SYSTEM_CONTROL_CORE_1_RESETING );
    }

    ( ( void ( * )( uint32_t ) )ROM_SET_APPCPU_BOOT_ADDR )( ( uint32_t )dmboot_app_cpu_entry );

    for( uint32_t waited = 0U; waited < START_TIMEOUT_US && g_dmboot_app_cpu.state != DMBOOT_APP_CPU_RUNNING; waited += 100U )
    {
        ( ( void ( * )( uint32_t ) )ROM_DELAY_US )( 100U );
    }

    if( g_dmboot_app_cpu.state != DMBOOT_APP_CPU_RUNNING )
    {
        return -ETIMEDOUT;
    }
    return ( g_dmboot_app_cpu.prid == PRID_APP_CPU ) ? 0 : -ENODEV;
}

uint32_t dmboot_app_cpu_counter( void )
{
    return g_dmboot_app_cpu.counter;
}

/*******************************************************************************
 * END OF FILE
 *******************************************************************************/
