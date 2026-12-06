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
#include "soc/extmem_reg.h"
#include "soc/interrupt_core1_reg.h"
#include "dmod.h"
#include "dmboot_app_cpu.h"

#define IRAM                    __attribute__((section(".iram1"), noinline, used))

/* ROM (esp32s3.rom.ld of ESP-IDF) */
#define ROM_SET_APPCPU_BOOT_ADDR    0x40000720UL    /* void (uint32_t entry) */
#define ROM_DELAY_US                0x40000600UL    /* void (uint32_t us) */
#define ROM_CACHE_SUSPEND_ICACHE    0x4000189cUL    /* uint32_t (void) */
#define ROM_CACHE_RESUME_ICACHE     0x400018a8UL    /* void (uint32_t autoload) */
#define ROM_CACHE_SUSPEND_DCACHE    0x400018b4UL    /* uint32_t (void) */
#define ROM_CACHE_RESUME_DCACHE     0x400018c0UL    /* void (uint32_t autoload) */

#define START_TIMEOUT_US        100000U             /* how long the first core waits for the second one to report */

#define PRID_APP_CPU            0xabab              /* PRID of the second core (the first one reads 0xcdcd) */

/* The interrupt of the second core: the software interrupt "from CPU 0" of the chip (a source of the matrix that a write to a register
   of the system raises), routed to the CPU interrupt 24 of this core: a level 4 one, taken by xt_highint4 (app_cpu_entry.S) without
   the RTOS: the port of FreeRTOS is built for one core, its handlers of the levels 1-3 would use the structures of the first one. */
#define APP_CPU_IRQ_LINE        24U
#define APP_CPU_IRQ_RAISE_REG   SYSTEM_CPU_INTR_FROM_CPU_2_REG   /* ("2": 0 and 1 are the yields of the cores of the SMP kernel) */

/* The part of the flash the self-test sums (the data window that the selector maps) */
#define SELFTEST_FLASH_WORDS    1024U
#define SELFTEST_FLASH_ADDRESS  0x3C100000UL

typedef struct
{
    volatile uint32_t magic;            /* DMBOOT_APP_CPU_MAGIC */
    volatile uint32_t state;            /* dmboot_app_cpu_state_t */
    volatile uint32_t prid;             /* PRID the core read (0xabab: it is the second one) */
    volatile uint32_t vecbase;          /* VECBASE it runs with */
    volatile uint32_t counter;          /* incremented by the core in its loop */
    volatile uint32_t ccount;           /* CCOUNT of the core at the last increment */
    volatile uint32_t stop;             /* the first core asks the second one to stop (to park) */
    volatile uint32_t selftest_done;    /* the second core has run app_cpu_selftest() (code and data in the flash) */
    volatile uint32_t selftest_sum;     /* what it computed there */
    volatile uint32_t job;              /* what the first core asks for: APP_CPU_JOB_* (0: nothing) */
    volatile uint32_t job_count;        /* the argument of the job */
    volatile uint32_t job_done;         /* the second core has finished the job */
} app_cpu_state_t;

#define APP_CPU_JOB_NONE        0U
#define APP_CPU_JOB_LOCKED      1U      /* increment a shared variable inside critical sections */
#define APP_CPU_JOB_UNLOCKED    2U      /* the same without them (shows that the test can fail) */

app_cpu_state_t g_dmboot_app_cpu;

/** Interrupts the second core has taken (incremented by xt_highint4 in app_cpu_entry.S) */
volatile uint32_t g_dmboot_app_cpu_irq_count;

/* The shared variables of the critical section test: both cores increment them (the first core in dmboot_app_cpu_critical_test()) */
static volatile uint32_t s_shared_locked;
static volatile uint32_t s_shared_unlocked;

/* A read-modify-write of a shared variable, the way a non-atomic update is done; with the lock the two cores take turns, without
   it the updates that happen between the read and the write of the other core are lost */
static __attribute__((noinline)) void app_cpu_stress( uint32_t job, uint32_t count )
{
    volatile uint32_t* shared = ( job == APP_CPU_JOB_LOCKED ) ? &s_shared_locked : &s_shared_unlocked;

    for( uint32_t i = 0U; i < count; i++ )
    {
        if( job == APP_CPU_JOB_LOCKED )
        {
            Dmod_EnterCritical();
        }
        uint32_t value = *shared;
        __asm__ volatile( "nop\n nop\n nop\n nop" );
        *shared = value + 1U;
        if( job == APP_CPU_JOB_LOCKED )
        {
            Dmod_ExitCritical();
        }
    }
}

/* What the second core runs from the flash (the code through its instruction cache, the data through the data cache): the sum of
   words of the image and of a string. It is called from the IRAM code. */
static const char s_selftest_text[] = "dmboot: the second core reads the flash";

static __attribute__((noinline)) uint32_t app_cpu_selftest( void )
{
    const volatile uint32_t* words = ( const volatile uint32_t* )SELFTEST_FLASH_ADDRESS;
    uint32_t sum = 0U;

    for( uint32_t i = 0U; i < SELFTEST_FLASH_WORDS; i++ )
    {
        sum = ( sum << 1 ) ^ ( sum >> 31 ) ^ words[i];
    }
    for( uint32_t i = 0U; s_selftest_text[i] != '\0'; i++ )
    {
        sum += ( uint32_t )s_selftest_text[i] * ( i + 1U );
    }
    return sum;
}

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
    g_dmboot_app_cpu.selftest_sum = app_cpu_selftest();
    g_dmboot_app_cpu.selftest_done = 1U;
    g_dmboot_app_cpu.state = DMBOOT_APP_CPU_RUNNING;

    /* the interrupts of this core: only the one of the first core's request (level 4, no RTOS) */
    __asm__ volatile( "wsr.intenable %0\n rsync" :: "r"( 1U << APP_CPU_IRQ_LINE ) );

#ifdef DMBOOT_SMP
    /* The SMP kernel: this core waits (looking at the jobs of the tests meanwhile) until the first core starts the scheduler, and then it
     * runs its own and never returns. */
    {
        extern volatile uint32_t port_smp_scheduler_started;
        extern void vPortStartSchedulerOnSecondaryCore( void );

        while( port_smp_scheduler_started == 0U )
        {
            __asm__ volatile( "nop" );
        }
        vPortStartSchedulerOnSecondaryCore();
    }
#endif

    while( g_dmboot_app_cpu.stop == 0U )
    {
        if( g_dmboot_app_cpu.job != APP_CPU_JOB_NONE )
        {
            uint32_t job = g_dmboot_app_cpu.job;
            app_cpu_stress( job, g_dmboot_app_cpu.job_count );
            g_dmboot_app_cpu.job = APP_CPU_JOB_NONE;
            g_dmboot_app_cpu.job_done = 1U;
        }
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

/* The buses of the core's caches are shut after a reset: open them while the caches are suspended (what ESP-IDF's
   do_multicore_settings() does), so that the core can execute code of the flash and read its data and the external RAM. In the IRAM,
   the interrupts off: nothing may be fetched from the flash meanwhile. */
static IRAM void app_cpu_buses_on( void )
{
    uint32_t ps;
    uint32_t icache;
    uint32_t dcache;

    __asm__ __volatile__( "rsil %0, 15" : "=a"( ps ) :: "memory" );
    dcache = ( ( uint32_t ( * )( void ) )ROM_CACHE_SUSPEND_DCACHE )();
    icache = ( ( uint32_t ( * )( void ) )ROM_CACHE_SUSPEND_ICACHE )();

    REG_CLR_BIT( EXTMEM_ICACHE_CTRL1_REG, EXTMEM_ICACHE_SHUT_CORE0_BUS | EXTMEM_ICACHE_SHUT_CORE1_BUS );
    REG_CLR_BIT( EXTMEM_DCACHE_CTRL1_REG, EXTMEM_DCACHE_SHUT_CORE0_BUS | EXTMEM_DCACHE_SHUT_CORE1_BUS );

    ( ( void ( * )( uint32_t ) )ROM_CACHE_RESUME_ICACHE )( icache );
    ( ( void ( * )( uint32_t ) )ROM_CACHE_RESUME_DCACHE )( dcache );
    __asm__ __volatile__( "wsr.ps %0\n rsync" :: "a"( ps ) : "memory" );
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
    g_dmboot_app_cpu.selftest_done = 0U;
    g_dmboot_app_cpu_irq_count = 0U;

    app_cpu_buses_on();

    /* the source of the interrupt: the matrix of the second core routes it to the line of the level 4 */
    REG_WRITE( INTERRUPT_CORE1_CPU_INTR_FROM_CPU_2_MAP_REG, APP_CPU_IRQ_LINE );
    REG_WRITE( APP_CPU_IRQ_RAISE_REG, 0U );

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

static int app_cpu_run_stress( uint32_t job, uint32_t count, uint32_t* result )
{
    volatile uint32_t* shared = ( job == APP_CPU_JOB_LOCKED ) ? &s_shared_locked : &s_shared_unlocked;

    *shared = 0U;
    g_dmboot_app_cpu.job_done = 0U;
    g_dmboot_app_cpu.job_count = count;
    g_dmboot_app_cpu.job = job;                 /* the second core starts now ... */
    app_cpu_stress( job, count );               /* ... and so does this one */
    for( uint32_t waited = 0U; waited < 2000000U && g_dmboot_app_cpu.job_done == 0U; waited += 10U )
    {
        ( ( void ( * )( uint32_t ) )ROM_DELAY_US )( 10U );
    }
    if( g_dmboot_app_cpu.job_done == 0U )
    {
        return -ETIMEDOUT;
    }
    *result = *shared;
    return 0;
}

int dmboot_app_cpu_critical_test( uint32_t count, uint32_t* lost_locked, uint32_t* lost_unlocked )
{
    uint32_t locked;
    uint32_t unlocked;

    if( g_dmboot_app_cpu.state != DMBOOT_APP_CPU_RUNNING )
    {
        return -ENODEV;
    }
    int result = app_cpu_run_stress( APP_CPU_JOB_LOCKED, count, &locked );
    if( result != 0 )
    {
        return result;
    }
    result = app_cpu_run_stress( APP_CPU_JOB_UNLOCKED, count, &unlocked );
    if( result != 0 )
    {
        return result;
    }
    *lost_locked = 2U * count - locked;
    *lost_unlocked = 2U * count - unlocked;
    return 0;
}

uint32_t dmboot_app_cpu_counter( void )
{
    return g_dmboot_app_cpu.counter;
}

int dmboot_app_cpu_selftest( unsigned int interrupts )
{
    if( g_dmboot_app_cpu.state != DMBOOT_APP_CPU_RUNNING )
    {
        return -ENODEV;
    }

    /* the flash: the second core's result against this core's */
    if( g_dmboot_app_cpu.selftest_done == 0U )
    {
        return -EAGAIN;
    }
    if( g_dmboot_app_cpu.selftest_sum != app_cpu_selftest() )
    {
        return -EIO;
    }

    /* the interrupts: raised here, taken there; each one is waited for (up to 10 ms) */
    for( unsigned int i = 0U; i < interrupts; i++ )
    {
        REG_WRITE( APP_CPU_IRQ_RAISE_REG, 1U );
        for( uint32_t waited = 0U; waited < 10000U && g_dmboot_app_cpu_irq_count != i + 1U; waited += 10U )
        {
            ( ( void ( * )( uint32_t ) )ROM_DELAY_US )( 10U );
        }
        if( g_dmboot_app_cpu_irq_count != i + 1U )
        {
            return -ETIMEDOUT;
        }
    }
    return 0;
}

/*******************************************************************************
 * END OF FILE
 *******************************************************************************/
