# ======================================================================
#               ESP32-P4 (revision 3.x): two RISC-V HP cores, 400 MHz
# ======================================================================
# Layers: the instruction set is configs/arch/riscv32 (and the profile riscv32/imafc-ilp32f of dmod), what is the chip's - the CLIC,
# the interrupt matrix, the caches, the MMU, the flash, the timers - is here and in src/mcu/esp32p4, selector/mcu/esp32p4. Only the
# revisions 3.x are supported (the memory map, the registers and the ROM of the older ones differ): the selector refuses the others.
set(DMBOOT_MCU_NAME   "esp32p4nrw32" CACHE STRING "Name of the target microcontroller")
set(DMBOOT_MCU_SERIES "esp32p4"      CACHE STRING "Series of the target microcontroller")
set(DMBOOT_ARCH       "riscv32"      CACHE STRING "Architecture of the target microcontroller")
set(DMBOOT_ARCH_FAMILY "imafc-ilp32f" CACHE STRING "Microcontroller family")

# The HP cores (harts 0 and 1): the critical sections of dmod exclude both; the second one is parked until it is started
set(DMBOOT_CPU_CORES 2 CACHE STRING "The harts of the chip")

# ======================================================================
#               RTOS
# ======================================================================
# The tick is the SYSTIMER (16 MHz from the crystal, whatever the clock of the CPU is): the frequency below is what dmclk sets
set(DMOSI_CPU_CLOCK_HZ 400000000 CACHE STRING "CPU clock frequency for dmosi-freertos configuration")
# The core has a CLIC: the port riscv32_clic of dmosi-freertos (the instruction set alone does not say it)
set(FREERTOS_PORT "GCC_RISC_V_CLIC" CACHE STRING "FreeRTOS port")
set(FREERTOS_ARCH_CONFIG_SUBDIR "riscv32_clic" CACHE STRING "Architecture configuration directory of dmosi-freertos")

# ======================================================================
#               Interrupts
# ======================================================================
# The 32 lines of the CLIC that the interrupt matrix routes the peripherals to (the ids 16..47 of the CLIC); a module takes a line of its
# own, as on the ESP32-S3, and the firmware keeps the ones in src/mcu/esp32p4/dmboot_esp32p4_irq.h
set(DMBOOT_IRQ_COUNT 32 CACHE STRING "Number of external IRQ lines supported by the target (the interrupts of the CPU)")
set(DMBOOT_IRQ_MAX_HANDLERS_PER_IRQ 4 CACHE STRING "Maximum number of handlers registered per IRQ line")

# ======================================================================
#               ESP-IDF: the headers of the registers and the symbols of the ROM
# ======================================================================
# (shared with the selector: configs/mcu/esp32p4/idf.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/esp32p4/idf.cmake)

# What the link of the firmware takes besides (the top CMakeLists.txt): the directory of the symbols of the ROM (mcu.ld includes
# esp32p4.rom.ld), the size of the L2 cache (where the RAM starts)
set(DMBOOT_MCU_LINK_OPTIONS
    -L${DMBOOT_ESP32P4_ROM_LD_DIR}
    -Wl,--defsym=DMBOOT_ESP32P4_L2_CACHE_SIZE=${DMBOOT_ESP32P4_L2_CACHE_SIZE})

# What the build of the selector (scripts/targets.cmake: the target selector) is given besides the names of the target
set(DMBOOT_SELECTOR_ARGS -DDMBOOT_IDF_DIR=${DMBOOT_IDF_DIR} -DDMBOOT_ESP32P4_L2_CACHE_SIZE=${DMBOOT_ESP32P4_L2_CACHE_SIZE})

# ======================================================================
#               Writing the flash
# ======================================================================
# The ROM's download mode over the UART (esptool); the second stage (the selector) is at 0x2000 of the flash on this chip
set(DMBOOT_INSTALL_TOOL "esptool" CACHE INTERNAL "How the flash of the chip is written")
set(DMBOOT_ESPTOOL_CHIP "esp32p4" CACHE INTERNAL "The chip for esptool")
set(DMBOOT_SELECTOR_IMAGE_OFFSET 0x2000 CACHE INTERNAL "Where the ROM loads the second stage (the selector) from")

# ======================================================================
#               DMOD Configuration
# ======================================================================
set(DMOD_CPU_NAME ${DMBOOT_MCU_NAME} CACHE STRING "Name of the target cpu, if empty, the target is generic")

# ======================================================================
#               Include architecture configuration
# ======================================================================
# (the instruction set itself has nothing to configure here: configs/arch/riscv32 has only its linker scripts)
include(configs/arch/${DMBOOT_ARCH}/${DMBOOT_ARCH_FAMILY}/cfg.cmake)
