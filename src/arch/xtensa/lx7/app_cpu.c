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
#include "soc/interrupt_core0_reg.h"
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
/* What the level 4 interrupt of a core uses (xt_highint4 in app_cpu_entry.S; the layout is its: 6 words per core) */
typedef struct
{
    uint32_t            save[ 2 ];      /* a2 and a3 of the interrupted code */
    volatile uint32_t   park_req;       /* the other core asks this one to park (wait in the interrupt until it is 0) */
    volatile uint32_t   park_ack;       /* this core is parked */
    uint32_t            src_reg;        /* the register that raises the interrupt of this core */
    volatile uint32_t   count;          /* the interrupts taken */
} hi4_core_t;

#define CORE0_PARK_REG  ( SYSTEM_CPU_INTR_FROM_CPU_3_REG )
volatile hi4_core_t dmboot_hi4_cores[ 2 ] =
{
    { { 0U, 0U }, 0U, 0U, SYSTEM_CPU_INTR_FROM_CPU_3_REG, 0U },        /* the first core: parked through the source 3 */
    { { 0U, 0U }, 0U, 0U, APP_CPU_IRQ_RAISE_REG, 0U },                 /* the second one: the source 2 (the one of the tests too) */
};
#define g_dmboot_app_cpu_irq_count  ( dmboot_hi4_cores[ 1 ].count )
static volatile uint32_t s_second_core_online;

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
    s_second_core_online = 1U;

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

    /* the first core can be parked by the second one the same way (the interrupt is level 4: the critical sections do not mask it) */
    REG_WRITE( INTERRUPT_CORE0_CPU_INTR_FROM_CPU_3_MAP_REG, APP_CPU_IRQ_LINE );
    REG_WRITE( CORE0_PARK_REG, 0U );
    {
        uint32_t enable;
        __asm__ volatile( "rsr.intenable %0" : "=r"( enable ) );
        __asm__ volatile( "wsr.intenable %0\n rsync" :: "r"( enable | ( 1U << APP_CPU_IRQ_LINE ) ) );
    }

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

#ifdef DMBOOT_SMP
/*
 * The test of the SMP kernel: threads that run at the same time on both cores. Every one of them increments two counters (one under a
 * mutex of dmosi, one in a critical section of dmod) as a read, a pause and a write, so that a lost update shows; the cores each of them
 * ran on are noted. The last one to finish tells the result.
 */
#include "dmosi.h"
#include "dmosi_freertos_smp.h"

#define SMP_TEST_THREADS    4U
#define SMP_TEST_LOOPS      60000U

static volatile uint32_t s_smp_counter_mutex;
static volatile uint32_t s_smp_counter_critical;
static volatile uint32_t s_smp_cores_seen[ SMP_TEST_THREADS ];
static volatile uint32_t s_smp_finished;
static volatile uint32_t s_smp_flash_bad;
static volatile uint32_t s_smp_flash_done;
static dmosi_mutex_t s_smp_mutex;

static uint32_t smp_core_id( void )
{
    uint32_t prid;
    __asm__ volatile( "rsr.prid %0" : "=r"( prid ) );
    return ( prid >> 13 ) & 1U;
}

static void smp_test_worker( void * arg )
{
    uint32_t index = ( uint32_t )( uintptr_t ) arg;

    for( uint32_t i = 0U; i < SMP_TEST_LOOPS; i++ )
    {
        dmosi_mutex_lock( s_smp_mutex );
        uint32_t v = s_smp_counter_mutex;
        __asm__ volatile( "nop; nop; nop; nop" );
        s_smp_counter_mutex = v + 1U;
        dmosi_mutex_unlock( s_smp_mutex );

        Dmod_EnterCritical();
        v = s_smp_counter_critical;
        __asm__ volatile( "nop; nop; nop; nop" );
        s_smp_counter_critical = v + 1U;
        Dmod_ExitCritical();

        s_smp_cores_seen[ index ] |= 1U << smp_core_id();
        if( ( i % 1000U ) == 0U )
        {
            dmosi_thread_sleep( 1U );        /* the thread leaves the core and comes back, maybe on the other one */
        }
    }

    if( __atomic_add_fetch( &s_smp_finished, 1U, __ATOMIC_SEQ_CST ) == SMP_TEST_THREADS )
    {
        uint32_t seen = 0U;
        for( uint32_t t = 0U; t < SMP_TEST_THREADS; t++ )
        {
            seen |= s_smp_cores_seen[ t ];
        }
        DMOD_LOG_INFO( "SMP test: %u threads x %u loops: mutex counter %u, critical counter %u (expected %u), cores seen mask %u\n",
                       ( unsigned int ) SMP_TEST_THREADS, ( unsigned int ) SMP_TEST_LOOPS, ( unsigned int ) s_smp_counter_mutex,
                       ( unsigned int ) s_smp_counter_critical, ( unsigned int )( SMP_TEST_THREADS * SMP_TEST_LOOPS ), ( unsigned int ) seen );
    }
}

/* The lock of the flash operations (flash.c): taken once the scheduler runs (before it, there is one thread) */
static dmosi_mutex_t s_flash_mutex;
static volatile uint32_t s_flash_lock_taken;

void dmboot_flash_lock( void )
{
    if( !dmosi_is_started() )
    {
        s_flash_lock_taken = 0U;
        return;
    }
    if( s_flash_mutex == NULL )
    {
        s_flash_mutex = dmosi_mutex_create( false );
    }
    dmosi_mutex_lock( s_flash_mutex );
    s_flash_lock_taken = 1U;
}

void dmboot_flash_unlock( void )
{
    if( s_flash_lock_taken != 0U )
    {
        s_flash_lock_taken = 0U;
        dmosi_mutex_unlock( s_flash_mutex );
    }
}

/* Writes the flash (an unused sector at the end of the bank B) while the workers above run on both cores */
extern int dmboot_flash_erase( uint32_t offset, uint32_t size );
extern int dmboot_flash_program( uint32_t offset, const void * data, uint32_t size );
#define SMP_TEST_FLASH_SECTOR   0x6EF000U
#define SMP_TEST_FLASH_ROUNDS   30U

static void smp_flash_worker( void * arg )
{
    static uint8_t pattern[ 256 ];
    uint32_t bad = 0U;
    ( void ) arg;

    for( uint32_t r = 0U; r < SMP_TEST_FLASH_ROUNDS; r++ )
    {
        for( uint32_t i = 0U; i < sizeof( pattern ); i++ )
        {
            pattern[ i ] = ( uint8_t )( i * 7U + r );
        }
        if( dmboot_flash_erase( SMP_TEST_FLASH_SECTOR, 4096U ) != 0 || dmboot_flash_program( SMP_TEST_FLASH_SECTOR, pattern, sizeof( pattern ) ) != 0 )
        {
            bad++;
            continue;
        }
        const uint8_t * flash = ( const uint8_t * ) ( 0x3C000000UL + SMP_TEST_FLASH_SECTOR );
        for( uint32_t i = 0U; i < sizeof( pattern ); i++ )
        {
            if( flash[ i ] != pattern[ i ] )
            {
                bad++;
                break;
            }
        }
        dmosi_thread_sleep( 2U );
    }
    s_smp_flash_bad = bad;
    s_smp_flash_done = 1U;
    DMOD_LOG_INFO( "SMP test: flash write on core %u while the workers run: %u rounds, %u bad\n", ( unsigned int ) smp_core_id(),
                   ( unsigned int ) SMP_TEST_FLASH_ROUNDS, ( unsigned int ) bad );
}

/*
 * Threads that use the FPU: the port must pin each of them to the core where it used the FPU first (a thread that moved would count with
 * the registers of another thread). Each sums i * 0.25 (exact in a float), sleeps now and then, and checks the sum; the cores it was seen
 * on after the first use must be one. dmboot_fpu_test_* are for JTAG too.
 */
#define FPU_TEST_THREADS    4U
#define FPU_TEST_N          4096U
volatile uint32_t dmboot_fpu_test_ok;
volatile uint32_t dmboot_fpu_test_bad;
volatile uint32_t dmboot_fpu_test_last[ 3 ];                         /* the last register that was wrong: expected, read, the thread */
volatile uint32_t dmboot_fpu_test_reg_bad;                           /* a register of the FPU that did not keep its value across a sleep */
volatile uint32_t dmboot_fpu_test_cores_after[ FPU_TEST_THREADS ];   /* the cores the thread was seen on after its first float */
volatile uint32_t dmboot_fpu_test_mask[ FPU_TEST_THREADS ];          /* its affinity mask at the end */
extern volatile uint32_t port_fpu_count[ 2 ];
extern void * volatile port_fpu_log[ 16 ];

/* The registers of the FPU are not saved when a thread gives the core up by itself (they are caller-saved in the ABI); they are when the thread
 * is preempted. So the value waits in f6 while the thread spins (no calls) for longer than a tick: the tick preempts it, another thread (of
 * the same core, or the other core) uses the FPU meanwhile, and the value has to be there when it runs again. No other code of the FPU in
 * this function: the compiler does not touch f6 between the two instructions. */
static __attribute__((noinline)) uint32_t fpu_hold( uint32_t value )
{
    uint32_t back;
    uint32_t start;
    uint32_t now;

    __asm__ volatile( "wfr f6, %0" :: "r"( value ) : "memory" );
    __asm__ volatile( "rsr.ccount %0" : "=r"( start ) );
    do
    {
        __asm__ volatile( "rsr.ccount %0" : "=r"( now ) );
    } while( now - start < 3000000U );                  /* ~12 ms at 240 MHz: more than a tick (10 ms) */
    __asm__ volatile( "rfr %0, f6" : "=r"( back ) :: "memory" );
    return back;
}

static void fpu_test_worker( void * arg )
{
    uint32_t index = ( uint32_t )( uintptr_t ) arg;
    volatile float acc = 0.0f;
    uint32_t cores = 0U;

    for( uint32_t round = 0U; round < 20U; round++ )
    {
        acc = 0.0f;
        for( uint32_t i = 0U; i < FPU_TEST_N; i++ )
        {
            acc = acc + ( float ) i * 0.25f;
            if( ( i % 512U ) == 0U )
            {
                /* A value in a register of the FPU across the sleep: if the thread moved to the other core without its state, the
                 * register there holds the value of another thread (or none) */
                uint32_t expected = 0x40000000U + ( index << 20 ) + ( round << 8 ) + ( i / 512U );
                cores |= 1U << smp_core_id();
                uint32_t back = fpu_hold( expected );
                dmosi_thread_sleep( 1U );        /* (and the thread comes back, maybe on the other core) */
                if( back != expected )
                {
                    dmboot_fpu_test_reg_bad++;
                    dmboot_fpu_test_last[ 0 ] = expected;
                    dmboot_fpu_test_last[ 1 ] = back;
                    dmboot_fpu_test_last[ 2 ] = index;
                }
            }
        }
        if( acc != 0.25f * ( float )( FPU_TEST_N * ( FPU_TEST_N - 1U ) / 2U ) )
        {
            dmboot_fpu_test_bad++;
        }
        else
        {
            dmboot_fpu_test_ok++;
        }
    }
    dmboot_fpu_test_cores_after[ index ] = cores;
    dmboot_fpu_test_mask[ index ] = dmosi_freertos_thread_get_cores( NULL );
    if( index == 0U )
    {
        dmosi_thread_sleep( 500U );
        DMOD_LOG_INFO( "FPU test: ok %u bad %u, register bad %u; first uses: core0 %u core1 %u; cores seen %u/%u/%u/%u, masks %u/%u/%u/%u\n",
                       ( unsigned int ) dmboot_fpu_test_ok, ( unsigned int ) dmboot_fpu_test_bad, ( unsigned int ) dmboot_fpu_test_reg_bad, ( unsigned int ) port_fpu_count[ 0 ],
                       ( unsigned int ) port_fpu_count[ 1 ], ( unsigned int ) dmboot_fpu_test_cores_after[ 0 ],
                       ( unsigned int ) dmboot_fpu_test_cores_after[ 1 ], ( unsigned int ) dmboot_fpu_test_cores_after[ 2 ],
                       ( unsigned int ) dmboot_fpu_test_cores_after[ 3 ], ( unsigned int ) dmboot_fpu_test_mask[ 0 ],
                       ( unsigned int ) dmboot_fpu_test_mask[ 1 ], ( unsigned int ) dmboot_fpu_test_mask[ 2 ], ( unsigned int ) dmboot_fpu_test_mask[ 3 ] );
    }
}

/* A thread created pinned for good to the core of its creator (the flag of the API) */
volatile uint32_t dmboot_pin_test_cores;
volatile uint32_t dmboot_pin_test_mask;
static void pin_test_worker( void * arg )
{
    ( void ) arg;
    for( uint32_t i = 0U; i < 200U; i++ )
    {
        dmboot_pin_test_cores |= 1U << smp_core_id();
        dmosi_thread_sleep( 1U );
    }
    dmboot_pin_test_mask = dmosi_freertos_thread_get_cores( NULL );
}

void dmboot_smp_test_start( void )
{
    s_smp_mutex = dmosi_mutex_create( false );
    for( uint32_t t = 0U; t < SMP_TEST_THREADS; t++ )
    {
        dmosi_thread_create( smp_test_worker, ( void * )( uintptr_t ) t, 1, 4096, "smptest", NULL );
    }
    dmosi_thread_create( smp_flash_worker, NULL, 1, 4096, "smpflash", NULL );
    for( uint32_t t = 0U; t < FPU_TEST_THREADS; t++ )
    {
        dmosi_thread_create( fpu_test_worker, ( void * )( uintptr_t ) t, 1, 4096, "fputest", NULL );
    }
    dmosi_freertos_thread_create_on_cores( pin_test_worker, NULL, 1, 4096, "pintest", NULL, DMOSI_FREERTOS_CORES_CURRENT );
}
#endif /* DMBOOT_SMP */

/*
 * The caches are shared by the cores: while the flash is written (flash.c) nothing may be fetched from the flash or read from the external RAM,
 * so the core that is not doing it waits in the interrupt of level 4 (code and data of the internal RAM). In IRAM: it runs with the caches off.
 */
int IRAM dmboot_cpu_park_other( void )
{
    uint32_t prid;
    __asm__ volatile( "rsr.prid %0" : "=r"( prid ) );
    uint32_t other = 1U - ( ( prid >> 13 ) & 1U );

    if( other == 1U && !s_second_core_online )
    {
        return 0;
    }
    dmboot_hi4_cores[ other ].park_req = 1U;
    __asm__ volatile( "memw" ::: "memory" );
    REG_WRITE( other == 1U ? APP_CPU_IRQ_RAISE_REG : CORE0_PARK_REG, 1U );
    for( uint32_t spins = 0U; spins < 4000000U && dmboot_hi4_cores[ other ].park_ack == 0U; spins++ )
    {
    }
    if( dmboot_hi4_cores[ other ].park_ack == 0U )
    {
        dmboot_hi4_cores[ other ].park_req = 0U;
        return -ETIMEDOUT;
    }
    return 0;
}

void IRAM dmboot_cpu_unpark_other( void )
{
    uint32_t prid;
    __asm__ volatile( "rsr.prid %0" : "=r"( prid ) );
    uint32_t other = 1U - ( ( prid >> 13 ) & 1U );

    dmboot_hi4_cores[ other ].park_req = 0U;
    __asm__ volatile( "memw" ::: "memory" );
    for( uint32_t spins = 0U; spins < 4000000U && dmboot_hi4_cores[ other ].park_ack != 0U; spins++ )
    {
    }
}
