/**
 * @file init.c
 * @brief ESP32-P4: the CLIC of the core and the dispatch of its lines (dmboot_mcu_init(), the handler of the interrupts of the port)
 *
 * The core runs the CLIC in its non-vectored mode: mtvec has the mode 3 (CLIC) and every interrupt and exception enters at the base of
 * mtvec - until the scheduler starts that is the early trap of the architecture (startup.S: every exception there is fatal), then the
 * trap handler of the port of FreeRTOS (tick.c switches to it). The port gives an interrupt to
 * freertos_risc_v_application_interrupt_handler(), with the id of the CLIC in the code of mcause: the lines the firmware keeps
 * (dmboot_esp32p4_irq.h) go to its handlers, every other one to the modules (Dmod_IrqAll, the same as the IRQs of the ARM ports and
 * the lines of the ESP32-S3).
 */
#include <stdint.h>
#include "dmod.h"
#include "soc/soc.h"
#include "soc/clic_reg.h"
#include "rom/ets_sys.h"
#include "dmboot_esp32p4_irq.h"
#include "esp32p4_private.h"

#define MTVEC_MODE_CLIC         0x3u
#define MINTTHRESH_CSR          0x347                   /* the threshold of the interrupt level (the revision 3: the standard CSR) */
#define MCAUSE_CODE_MASK        0x00000FFFu
#define CLIC_MODE_MACHINE       3u
#define CLIC_LEVEL_HANDLERS     1u                      /* the level of every line: the same for all, the handlers do not nest */
/* The control byte has the level in its upper NLBITS bits, the rest are ones */
#define CLIC_CTL_LEVEL(level)   ( ( ( level ) << ( 8 - NLBITS ) ) | ( ( 1u << ( 8 - NLBITS ) ) - 1u ) )

extern void dmboot_riscv_early_trap( void );            /* src/arch/riscv32/startup.S */

/** Points mtvec at a trap entry, in the CLIC mode (the entry is aligned to 64 bytes at least) */
void dmboot_esp32p4_set_trap_entry( void ( *entry )( void ) )
{
    const uint32_t mtvec = (uint32_t)(uintptr_t)entry | MTVEC_MODE_CLIC;
    __asm__ volatile ( "csrw mtvec, %0" : : "r"( mtvec ) : "memory" );
}

/** The value of the control register of a line that is set up but disabled: the machine mode, level triggered, not vectored */
static uint32_t clic_line_setup( void )
{
    return ( CLIC_MODE_MACHINE << CLIC_INT_ATTR_MODE_S ) | ( CLIC_CTL_LEVEL( CLIC_LEVEL_HANDLERS ) << CLIC_INT_CTL_S );
}

/*
 * The ROM leaves the CPU on the crystal (40 MHz), which also clocks the memory at 20 MHz: too slow for the PSRAM and the DMA.
 * The CPU PLL already runs (320 MHz), so the CPU and the memory are moved to its half, 160 MHz, with the APB at 80 MHz.
 * (At 320 MHz of the CPU the chip faults with the core voltage that the ROM leaves.) Here, before anything has started:
 * no interrupt and no driver sees the clock change.
 */
#define LP_CLKRST_HP_CLK_CTRL           0x50111040U     /* [1:0]: the root clock of the HP domain, 1: the CPU PLL */
#define HP_ROOT_CLK_CTRL0               0x500E6004U     /* [12:5] the CPU divider - 1, [4] apply the dividers */
#define HP_ROOT_CLK_CTRL1               0x500E6008U     /* [7:0] the memory divider - 1 */
#define HP_ROOT_CLK_CTRL2               0x500E600CU     /* [23:16] the APB divider - 1 */
#define CPU_MHZ                         160U

static void clocks_init( void )
{
    REG_WRITE( HP_ROOT_CLK_CTRL0, ( REG_READ( HP_ROOT_CLK_CTRL0 ) & ~( 0x00FFFFFFU << 5 ) ) | ( 1U << 5 ) );
    REG_WRITE( HP_ROOT_CLK_CTRL1, REG_READ( HP_ROOT_CLK_CTRL1 ) & ~0xFFU );
    REG_WRITE( HP_ROOT_CLK_CTRL2, ( REG_READ( HP_ROOT_CLK_CTRL2 ) & ~( 0xFFU << 16 ) ) | ( 1U << 16 ) );
    REG_WRITE( LP_CLKRST_HP_CLK_CTRL, ( REG_READ( LP_CLKRST_HP_CLK_CTRL ) & ~3U ) | 1U );
    REG_SET_BIT( HP_ROOT_CLK_CTRL0, 1U << 4 );
    while( REG_GET_BIT( HP_ROOT_CLK_CTRL0, 1U << 4 ) != 0 )
    {
    }
    ets_update_cpu_frequency( CPU_MHZ );                /* (the delays of the ROM count cycles) */
}

/*
 * The L2 cache fetches the lines that follow before they are asked for: a line of the PSRAM takes some 600 ns to come, and the
 * CPU waits for one at a time - without this a sequential read is bound by that latency (+40..70 % measured with it).
 */
#define ROM_CACHE_CONFIG_L2_AUTOLOAD    0x4fc0049cU
#define ROM_CACHE_ENABLE_L2_AUTOLOAD    0x4fc004a0U
#define PSRAM_WINDOW                    0x48000000U
#define PSRAM_WINDOW_SIZE               0x04000000U

static void cache_autoload_init( void )
{
    struct                                              /* (struct l1_dcache_l2_autoload_config of the ROM) */
    {
        uint8_t gid, order, trigger, ena0, ena1, ena2, ena3;
        uint32_t addr0, size0, addr1, size1, addr2, size2, addr3, size3;
    } config = { .trigger = 2 /* on a miss and on a hit */, .ena0 = 1, .addr0 = PSRAM_WINDOW, .size0 = PSRAM_WINDOW_SIZE };

    ( (void (*)( const void* ))ROM_CACHE_CONFIG_L2_AUTOLOAD )( &config );
    ( (void (*)( void ))ROM_CACHE_ENABLE_L2_AUTOLOAD )();
}

void dmboot_mcu_init( void )
{
    dmboot_esp32p4_set_trap_entry( dmboot_riscv_early_trap );
    clocks_init();
    cache_autoload_init();


    for( uint32_t line = 0; line < DMBOOT_ESP32P4_IRQ_LINES; line++ )
    {
        REG_WRITE( CLIC_INT_CTRL_REG( CLIC_EXT_INTR_NUM_OFFSET + line ), clic_line_setup() );
    }
    /* every level is taken (the interrupts are still off: mstatus.MIE, until the first task starts) */
    __asm__ volatile ( "csrw %0, zero" : : "i"( MINTTHRESH_CSR ) : "memory" );
}

/** Enables a line of the CLIC (the firmware's own lines: the tick) */
void dmboot_esp32p4_enable_line( uint32_t line )
{
    REG_SET_BIT( CLIC_INT_CTRL_REG( CLIC_EXT_INTR_NUM_OFFSET + line ), CLIC_INT_IE );
}

/**
 * @brief The handler of the interrupts (the port of FreeRTOS calls it on the stack of the interrupts, with the interrupts off)
 *
 * @param mcause The cause: the id of the CLIC in the bits 11:0
 */
void freertos_risc_v_application_interrupt_handler( uint32_t mcause )
{
    const uint32_t id = mcause & MCAUSE_CODE_MASK;

    if( id < CLIC_EXT_INTR_NUM_OFFSET || id >= CLIC_EXT_INTR_NUM_OFFSET + DMBOOT_ESP32P4_IRQ_LINES )
    {
        return;                                         /* (an internal interrupt of the CLIC: none is enabled) */
    }

    const uint32_t line = id - CLIC_EXT_INTR_NUM_OFFSET;
    if( line == DMBOOT_ESP32P4_IRQ_TICK )
    {
        dmboot_esp32p4_tick_interrupt();
    }
    else
    {
        Dmod_IrqAll( (int)line );
    }
}
