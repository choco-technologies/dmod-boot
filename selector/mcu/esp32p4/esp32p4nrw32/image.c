/**
 * @file image.c
 * @brief ESP32-P4: what the selector does before it jumps into a bank - the pages of the bank into the window of the image
 *
 * The firmware is XIP: its code and its read-only data are read from the flash through the caches, so the MMU has to map the bank when
 * its first instruction is fetched. The pages of the bank are mapped to DMSEL_MCU_IMAGE_WINDOW (the entries 512.. of the MMU of the
 * flash), whichever the bank is: one build of the firmware starts from both. The code and the data are seen at the same addresses on
 * this chip, so one mapping serves both. The mapping of the flash the selector uses itself (the entries 0..255) stays.
 */
#include <stdint.h>
#include "dmsel.h"
#include "dmsel_platform.h"
#include "dmsel_mcu.h"
#include "soc/soc.h"
#include "soc/ext_mem_defs.h"
#include "soc/spi_mem_c_reg.h"

#define MMU_PAGE_SIZE           SOC_MMU_PAGE_SIZE
#define IMAGE_FIRST_ENTRY       ( ( DMSEL_MCU_IMAGE_WINDOW - DMSEL_MCU_FLASH_ADDRESS ) / MMU_PAGE_SIZE )

uint32_t dmsel_mcu_prepare_jump( void* user, uint32_t address )
{
    const dmsel_layout_t* l = user;
    uint32_t bank;

    for( bank = 0; bank < l->bank_count; bank++ )
    {
        uint32_t start = l->flash_address + l->banks[bank].offset;

        if( address >= start && address - start < l->banks[bank].capacity )
        {
            uint32_t pages = (l->banks[bank].capacity + MMU_PAGE_SIZE - 1) / MMU_PAGE_SIZE;
            uint32_t first_page = l->banks[bank].offset / MMU_PAGE_SIZE;
            uint32_t page;

            if( (l->banks[bank].offset % MMU_PAGE_SIZE) != 0 || IMAGE_FIRST_ENTRY + pages > SOC_MMU_ENTRY_NUM )
            {
                return 0;
            }
            for( page = 0; page < pages; page++ )
            {
                REG_WRITE( SPI_MEM_C_MMU_ITEM_INDEX_REG, IMAGE_FIRST_ENTRY + page );
                REG_WRITE( SPI_MEM_C_MMU_ITEM_CONTENT_REG, ( first_page + page ) | SOC_MMU_FLASH_VALID | SOC_MMU_ACCESS_FLASH );
            }
            dmsel_mcu_flash_invalidate( DMSEL_MCU_IMAGE_WINDOW, pages * MMU_PAGE_SIZE );
            return DMSEL_MCU_IMAGE_WINDOW + (address - start);
        }
    }
    return 0;
}
