/**
 * @file flash.c
 * @brief Erasing and programming the flash of the ESP32-P4 while the firmware runs from it (the port of dmflash)
 *
 * The code of the firmware is fetched from the flash and the modules, the heap and the stacks are in the PSRAM - both through the L2
 * cache, which cannot be served while the SPI works on the flash. So the work is done with the L2 cache suspended, the interrupts off,
 * and from the internal RAM only: its code (a section of .data: copied to the RAM at the start, executable there), its data (in .bss)
 * and its stack (dmboot_esp32p4_call_on_stack(): the stack of the caller may be in the PSRAM). Everything it calls is in the ROM.
 *
 * The SPI work is the ROM's (esp_rom_spiflash_*, as the selector does: selector/mcu/esp32p4/esp32p4nrw32/flash.c); the driver is told
 * the chip again at the first use. Only the first 16 MB of the flash are reached (the 3-byte addresses of the ROM's driver; the window
 * the selector maps) - the region of /ext is there. After the work, the lines of the L1 and L2 caches that hold the range are dropped.
 *
 * The functions are offered to the modules (dmflash's port) as the API "dmboot": the offset is the one in the chip. The core of dmflash
 * calls them one at a time (its mutex); they are not reentrant. The firmware runs on one core: nothing else runs meanwhile.
 */
#define DMOD_ENABLE_REGISTRATION ON
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "dmod_defs.h"
#include "dmod_types.h"
#include "soc/soc.h"
#include "rom/cache.h"

/* The work, in the internal RAM: the section ends up in .data (linker/common.ld: .data.*) */
#define RAM_CODE                __attribute__((section(".data.dmboot_flash_ram"), noinline, used))

#define FLASH_WINDOW            0x40000000UL    /* the first 16 MB of the flash in the cache window (mapped by the selector) */
#define FLASH_REACHED           0x1000000UL
#define SECTOR_SIZE             0x1000U
#define PAGE_SIZE               0x100U
#define BLOCK_SIZE              0x10000U
#define STACK_SIZE              1024U
#define CACHE_MAP_L1_ALL        ( CACHE_MAP_L1_ICACHE_MASK | CACHE_MAP_L1_DCACHE )

/* The ROM's driver of the flash (esp32p4.rom.ld; the header of ESP-IDF needs the configuration of one of its applications) */
extern int esp_rom_spiflash_unlock( void );
extern int esp_rom_spiflash_config_param( uint32_t device_id, uint32_t chip_size, uint32_t block_size, uint32_t sector_size,
                                          uint32_t page_size, uint32_t status_mask );
extern int esp_rom_spiflash_erase_sector( uint32_t sector_number );
extern int esp_rom_spiflash_write( uint32_t dest_addr, const uint32_t* src, int32_t len );
extern const uint32_t* rom_spiflash_legacy_data;

extern int dmboot_esp32p4_call_on_stack( int ( *fn )( void* ), void* arg, void* stack_top );

typedef struct
{
    uint32_t    sector;                 /* erase: the number of the sector */
    uint32_t    offset;                 /* program: where in the chip */
    uint32_t    size;                   /* program: the bytes of page[] to write; 0: erase */
    uint32_t    page[PAGE_SIZE / 4U];   /* the data of a program: here, in the internal RAM */
} flash_work_t;

static flash_work_t work;
static uint32_t stack[STACK_SIZE / 4U] __attribute__((aligned(16)));
static bool ready;

/* Runs with the L2 cache suspended: nothing here (and nothing it calls) may be in the flash or the PSRAM */
static RAM_CODE int flash_work( void* arg )
{
    flash_work_t* w = arg;
    uint32_t autoload = Cache_Suspend_L2_Cache();
    int result = ( w->size == 0U ) ? esp_rom_spiflash_erase_sector( w->sector )
                                   : esp_rom_spiflash_write( w->offset, w->page, (int32_t)w->size );
    Cache_Resume_L2_Cache( autoload );
    return result;
}

/* The work's code was copied to the RAM by the start (through the L1 data cache): written back and dropped from the instruction cache,
 * and the ROM's driver told the chip (as the selector does) - once */
static int prepare( void )
{
    if( ready )
    {
        return 0;
    }
    extern char __data_start__[], __data_end__[];
    Cache_WriteBack_Addr( CACHE_MAP_L1_DCACHE, (uint32_t)(uintptr_t)__data_start__, (uint32_t)( __data_end__ - __data_start__ ) );
    Cache_Invalidate_Addr( CACHE_MAP_L1_ICACHE_MASK, (uint32_t)(uintptr_t)__data_start__, (uint32_t)( __data_end__ - __data_start__ ) );
    __asm__ volatile ( "fence rw, rw\n\tfence.i" ::: "memory" );
    esp_rom_spiflash_config_param( rom_spiflash_legacy_data[0], FLASH_REACHED, BLOCK_SIZE, SECTOR_SIZE, PAGE_SIZE, 0xFFFF );
    if( esp_rom_spiflash_unlock() != 0 )
    {
        return -EIO;
    }
    ready = true;
    return 0;
}

/* One piece of work with the interrupts off, on the stack in the internal RAM; then the caches drop what they held of the range */
static int run( uint32_t offset, uint32_t size )
{
    uint32_t mstatus;
    __asm__ volatile ( "csrrci %0, mstatus, 8" : "=r"( mstatus ) :: "memory" );
    int result = dmboot_esp32p4_call_on_stack( flash_work, &work, &stack[STACK_SIZE / 4U] );
    __asm__ volatile ( "csrw mstatus, %0" :: "r"( mstatus ) : "memory" );
    Cache_Invalidate_Addr( CACHE_MAP_L1_ALL | CACHE_MAP_L2_CACHE, (uint32_t)( FLASH_WINDOW + offset ), size );
    return result == 0 ? 0 : -EIO;
}

DMOD_BUILTIN_INPUT_API( dmboot, 1.0, int, _flash_erase, ( uint32_t offset, uint32_t size ) );

/** Erases the sectors (4 kB) of [offset, offset + size) of the chip */
DMOD_INPUT_API_DECLARATION( dmboot, 1.0, int, _flash_erase, ( uint32_t offset, uint32_t size ) )
{
    if( ( offset % SECTOR_SIZE ) != 0U || ( size % SECTOR_SIZE ) != 0U || offset > FLASH_REACHED || size > FLASH_REACHED - offset )
    {
        return -EINVAL;
    }
    int result = prepare();
    for( uint32_t sector = offset / SECTOR_SIZE; result == 0 && sector < ( offset + size ) / SECTOR_SIZE; sector++ )
    {
        work.sector = sector;
        work.size = 0U;
        result = run( sector * SECTOR_SIZE, SECTOR_SIZE );
    }
    return result;
}

DMOD_BUILTIN_INPUT_API( dmboot, 1.0, int, _flash_program, ( uint32_t offset, const void* data, uint32_t size ) );

/** Programs the bytes (a multiple of 4, at an address multiple of 4; the part erased before) at the offset in the chip */
DMOD_INPUT_API_DECLARATION( dmboot, 1.0, int, _flash_program, ( uint32_t offset, const void* data, uint32_t size ) )
{
    const uint8_t* src = (const uint8_t*)data;

    if( data == NULL || ( offset & 3U ) != 0U || ( size & 3U ) != 0U || offset > FLASH_REACHED || size > FLASH_REACHED - offset )
    {
        return -EINVAL;
    }
    int result = prepare();
    while( result == 0 && size > 0U )
    {
        uint32_t n = PAGE_SIZE - ( offset & ( PAGE_SIZE - 1U ) );   /* up to the end of the page of the chip */
        if( n > size )
        {
            n = size;
        }
        memcpy( work.page, src, n );        /* the source may be in the PSRAM or the flash: the caches work here */
        work.offset = offset;
        work.size = n;
        result = run( offset, n );
        offset += n;
        src += n;
        size -= n;
    }
    return result;
}
