#ifndef DMSEL_MCU_H
#define DMSEL_MCU_H

#include <stdint.h>

/** Where the flash is in the memory of the chip (offset 0 of the layout): dmsel_mcu_flash_init() maps its first 16 MB there (the cache
 *  window of the flash is 0x40000000..0x44000000, the same addresses for the code and for the data; the entry n of the MMU of the flash
 *  is the page n of the window). Above 16 MB the SPI needs the 4-byte addresses: the selector needs nothing there. */
#define DMSEL_MCU_FLASH_ADDRESS 0x40000000u
#define DMSEL_MCU_FLASH_MAPPED  0x01000000u

/** The window of the image of a bank, the same for every bank: the second half of the cache window (the entries 512.. of the MMU),
 *  which the mapping above leaves alone (the table of the selector keeps reading the flash through it while the firmware runs). The
 *  image of the bank (its header first) is seen from the start of the window: a firmware is linked for DMSEL_MCU_IMAGE_WINDOW + offset. */
#define DMSEL_MCU_IMAGE_WINDOW  0x42000000u

/** Sets up the caches, maps the flash into the memory, prepares the ROM's driver for the writes; 0, or negative */
int dmsel_mcu_flash_init( void );

/** Drops what the caches hold of a range of the cache window of the flash (after a write, after a new mapping) */
void dmsel_mcu_flash_invalidate( uint32_t address, uint32_t size );

#endif
