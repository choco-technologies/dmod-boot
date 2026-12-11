/*
 * dmboot on the ESP32-P4 (revision 3.x) as the image of a bank of the selector (selector/): XIP.
 *
 * The code and the data are seen at the same addresses on this chip (no instruction and data buses of their own, as on the ESP32-S3):
 * the selector maps the pages of the bank into the window DMBOOT_BANK_IMAGE_WINDOW of the flash (0x42000000, the second half of the
 * cache window 0x40000000..0x44000000), so the code and the read-only data are linked there, right after the 512 bytes of the header
 * (DMBOOT_ROM_ORIGIN, DMBOOT_ROM_LENGTH come from --defsym), and the sections are the common ones (linker/common.ld).
 *
 * The internal RAM (L2MEM, 0x4FF00000..0x4FFC0000) is seen through the L1 caches of the core:
 *   0x4FF00000  the L2 cache (of the flash and the PSRAM), DMBOOT_ESP32P4_L2_CACHE_SIZE: set by the selector
 *   ...         ram: the log, the data, the stack, the heap
 *   0x4FF98000  32 kB: the heap of the DMA - used ONLY through its uncached alias (+0x40000000, below): what a DMA reads or writes there
 *               needs no maintenance of the caches. Nothing uses the cached addresses of it, so the L1 cache never holds a line of it.
 *   0x4FFA0000  the selector: its code, its table and its data stay in use (the firmware calls it); see configs/mcu/.../selector.ld
 *   0x4FFBAFC0  the stack and the data of the ROM
 */
DMBOOT_ESP32P4_RAM_START    = 0x4FF00000 + DMBOOT_ESP32P4_L2_CACHE_SIZE;
DMBOOT_ESP32P4_DMA_START    = 0x4FF98000;
DMBOOT_ESP32P4_DMA_SIZE     = 0x8000;
DMBOOT_ESP32P4_UNCACHED     = 0x40000000;   /* SOC_NON_CACHEABLE_OFFSET_SRAM */

MEMORY
{
    rom     (rx)  : ORIGIN = DMBOOT_ROM_ORIGIN, LENGTH = DMBOOT_ROM_LENGTH
    ram     (rwx) : ORIGIN = DMBOOT_ESP32P4_RAM_START, LENGTH = DMBOOT_ESP32P4_DMA_START - DMBOOT_ESP32P4_RAM_START
    dma     (rw)  : ORIGIN = DMBOOT_ESP32P4_DMA_START + DMBOOT_ESP32P4_UNCACHED, LENGTH = DMBOOT_ESP32P4_DMA_SIZE
    ext     (rwx) : ORIGIN = 0x48000000, LENGTH = 0          /* the PSRAM: dmpsram adds it as a heap */
}

/* The functions of the ROM (ESP-IDF: components/esp_rom/esp32p4/ld/esp32p4.rom.ld, the ROM of the revision 3: ECO 5 and newer) */
INCLUDE esp32p4.rom.ld
