/* The selector (selector/) on the ESP32-P4 (revision 3.x): the ROM loads it from the flash (it is the second stage bootloader, at 0x2000)
   into the RAM, where it runs. The code and the data are at the same addresses on this chip (L2MEM, through the L1 caches); the regions
   below are parts of it (IRAM, DRAM and BOOT are only the names that selector/linker/ram.ld places the sections in).
   The place is near the one of the ESP-IDF bootloader (bootloader.memory.ld.in: 0x4FFAB2C0..0x4FFBAFC0): the top of L2MEM, below the
   stack and the data of the ROM (0x4FFBAFC0..0x4FFC0000), above the RAM of the firmware (configs/mcu/esp32p4/<mcu>/mcu.ld: up to
   0x4FFA0000).
     IRAM 0x4FFA0000 .. 0x4FFA8000   the code (32 kB): the firmware calls it through the table
     DRAM 0x4FFA8000 .. 0x4FFA8900   the table (DMBOOT_SELECTOR_TABLE_ADDRESS of the board), the data and the bss that the calls of the
                                     firmware still use
     BOOT 0x4FFA8900 .. 0x4FFBAFC0   what the selector needs only until it starts the bank: the scratch of the store, its log, the stack */
MEMORY
{
    IRAM (rx)   : ORIGIN = 0x4FFA0000, LENGTH = 0x8000
    DRAM (rw)   : ORIGIN = 0x4FFA8000, LENGTH = 0x900
    BOOT (rw)   : ORIGIN = 0x4FFA8900, LENGTH = 0x126C0
}

/* The functions of the ROM (ESP-IDF: components/esp_rom/esp32p4/ld/esp32p4.rom.ld, the ROM of the revision 3: ECO 5 and newer) */
INCLUDE esp32p4.rom.ld
