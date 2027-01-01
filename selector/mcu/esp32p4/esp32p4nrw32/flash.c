/**
 * @file flash.c
 * @brief The selector's port for the ESP32-P4: the caches, the flash as memory (its MMU) and the ROM's SPI flash driver
 *
 * The selector is loaded into the RAM by the ROM, the flash is not in the memory of the chip yet. The sequence is the one of the
 * bootloader of ESP-IDF (cache_hal_init, mmu_hal_init): the L2 cache of the external memories is enabled, set to its size (at the bottom
 * of L2MEM: DMSEL_L2_CACHE_SIZE, which the RAM of the firmware follows) and emptied; every entry of the MMU of the flash is cleared and
 * the first 16 MB of the flash are mapped into the cache window (0x40000000). Erasing and programming is the ROM's driver
 * (esp_rom_spiflash_*); the L2 cache is suspended while the SPI works, and what the caches hold of the range is dropped afterwards.
 *
 * The L1 caches of the core hold the internal RAM too - the selector's own data and stack - so they are only ever invalidated by
 * address, over the windows of the external memories (an invalidation of the whole L1 data cache would drop the selector's writes).
 *
 * Only the store of the layout (user) is ever erased or programmed from here (a guard): a mistake of the core cannot touch the selector
 * or the banks.
 */
#include <stdint.h>
#include <string.h>
#include "dmsel.h"
#include "dmsel_platform.h"
#include "dmsel_mcu.h"
#include "soc/soc.h"
#include "soc/ext_mem_defs.h"
#include "soc/spi_mem_c_reg.h"
#include "rom/cache.h"

#define MMU_ENTRIES             SOC_MMU_ENTRY_NUM       // 1024 pages of 64 kB: the window 0x40000000..0x44000000
#define MMU_PAGE_SIZE           SOC_MMU_PAGE_SIZE
#define SECTOR_SIZE             0x1000u
#define PAGE_SIZE               0x100u
#define CACHE_MAP_L1_ALL        ( CACHE_MAP_L1_ICACHE_MASK | CACHE_MAP_L1_DCACHE )

#if DMSEL_L2_CACHE_SIZE == 0x20000
#define L2_CACHE_SIZE           CACHE_SIZE_128K
#elif DMSEL_L2_CACHE_SIZE == 0x40000
#define L2_CACHE_SIZE           CACHE_SIZE_256K
#elif DMSEL_L2_CACHE_SIZE == 0x80000
#define L2_CACHE_SIZE           CACHE_SIZE_512K
#else
#error "DMSEL_L2_CACHE_SIZE must be 0x20000, 0x40000 or 0x80000 (configs/mcu/esp32p4/idf.cmake)"
#endif

/* The ROM's driver of the flash (components/esp_rom/esp32p4/include/esp32p4/rom/spi_flash.h of ESP-IDF: the header needs the
 * configuration of an application of ESP-IDF, so the four functions are declared here; their addresses are in esp32p4.rom.ld).
 * rom_spiflash_legacy_data points to the ROM's data of the flash chip, whose first word is the id of the device. */
extern int esp_rom_spiflash_unlock( void );
extern int esp_rom_spiflash_config_param( uint32_t device_id, uint32_t chip_size, uint32_t block_size, uint32_t sector_size,
                                          uint32_t page_size, uint32_t status_mask );
extern int esp_rom_spiflash_erase_sector( uint32_t sector_number );
extern int esp_rom_spiflash_write( uint32_t dest_addr, const uint32_t* src, int32_t len );
extern const uint32_t* rom_spiflash_legacy_data;

void dmsel_mcu_flash_invalidate( uint32_t address, uint32_t size )
{
    Cache_Invalidate_Addr( CACHE_MAP_L1_ALL | CACHE_MAP_L2_CACHE, address, size );
}

/** Writes an entry of the MMU of the flash: the page of the window -> the page of the flash */
static void mmu_write( uint32_t entry, uint32_t value )
{
    REG_WRITE( SPI_MEM_C_MMU_ITEM_INDEX_REG, entry );
    REG_WRITE( SPI_MEM_C_MMU_ITEM_CONTENT_REG, value );
}

int dmsel_mcu_flash_init( void )
{
    uint32_t entry;

    Cache_Enable_L2_Cache( 0 );
    Cache_Invalidate_Addr( CACHE_MAP_L1_ALL, SOC_DRAM_FLASH_ADDRESS_LOW, SOC_DRAM_FLASH_ADDRESS_HIGH - SOC_DRAM_FLASH_ADDRESS_LOW );
    Cache_Invalidate_Addr( CACHE_MAP_L1_ALL, SOC_DRAM_PSRAM_ADDRESS_LOW, SOC_DRAM_PSRAM_ADDRESS_HIGH - SOC_DRAM_PSRAM_ADDRESS_LOW );
    Cache_Set_L2_Cache_Mode( L2_CACHE_SIZE, CACHE_8WAYS_ASSOC, CACHE_LINE_SIZE_128B );
    Cache_Invalidate_All( CACHE_MAP_L2_CACHE );

    for( entry = 0; entry < MMU_ENTRIES; entry++ )
    {
        mmu_write( entry, SOC_MMU_FLASH_INVALID );
    }
    for( entry = 0; entry < DMSEL_MCU_FLASH_MAPPED / MMU_PAGE_SIZE; entry++ )
    {
        mmu_write( entry, entry | SOC_MMU_FLASH_VALID | SOC_MMU_ACCESS_FLASH );
    }
    dmsel_mcu_flash_invalidate( DMSEL_MCU_FLASH_ADDRESS, DMSEL_MCU_FLASH_MAPPED );

    // The ROM's driver is told the size of the part it writes (the store: in the first 16 MB, the 3-byte addresses of the SPI)
    esp_rom_spiflash_config_param( rom_spiflash_legacy_data[0], DMSEL_MCU_FLASH_MAPPED, MMU_PAGE_SIZE, SECTOR_SIZE, PAGE_SIZE, 0xFFFF );
    return esp_rom_spiflash_unlock() == 0 ? 0 : -1;
}

static int allowed( void* user, uint32_t offset, uint32_t size )
{
    const dmsel_layout_t* l = user;

    return offset >= l->store_offset && offset + size <= l->store_offset + l->store_size && offset + size >= offset;
}

int dmsel_mcu_erase( void* user, uint32_t offset, uint32_t size )
{
    uint32_t sector, autoload;
    int result = 0;

    if( (offset % SECTOR_SIZE) != 0 || (size % SECTOR_SIZE) != 0 || !allowed( user, offset, size ) )
    {
        return -1;
    }
    autoload = Cache_Suspend_L2_Cache();
    for( sector = offset / SECTOR_SIZE; sector < (offset + size) / SECTOR_SIZE && result == 0; sector++ )
    {
        result = esp_rom_spiflash_erase_sector( sector ) == 0 ? 0 : -1;
    }
    Cache_Resume_L2_Cache( autoload );
    dmsel_mcu_flash_invalidate( DMSEL_MCU_FLASH_ADDRESS + offset, size );
    return result;
}

int dmsel_mcu_program( void* user, uint32_t offset, const void* data, uint32_t size )
{
    const uint8_t* d = data;
    uint32_t chunk[PAGE_SIZE / 4], i, n, autoload;
    int result = 0;

    if( (offset & 3u) != 0 || (size & 3u) != 0 || !allowed( user, offset, size ) )
    {
        return -1;
    }
    autoload = Cache_Suspend_L2_Cache();
    for( i = 0; i < size && result == 0; i += n )
    {
        n = size - i < PAGE_SIZE ? size - i : PAGE_SIZE;
        memcpy( chunk, d + i, n );                  // the ROM wants the source aligned to a word
        result = esp_rom_spiflash_write( offset + i, chunk, (int32_t)n ) == 0 ? 0 : -1;
    }
    Cache_Resume_L2_Cache( autoload );
    dmsel_mcu_flash_invalidate( DMSEL_MCU_FLASH_ADDRESS + offset, size );
    return result;
}
