# ESP32-P4 (revision 3.x): the flash through the caches and the ROM's driver, the UART0 console, the watchdogs. The registers and the
# symbols of the ROM are those of ESP-IDF (configs/mcu/esp32p4/idf.cmake: the version is checked, the same as for the firmware)
include(${DMBOOT_DIR}/configs/mcu/esp32p4/idf.cmake)
set(DMSEL_MCU_SOURCES ${CMAKE_CURRENT_LIST_DIR}/flash.c ${CMAKE_CURRENT_LIST_DIR}/console.c ${CMAKE_CURRENT_LIST_DIR}/system.c
    ${CMAKE_CURRENT_LIST_DIR}/image.c)
set(DMSEL_MCU_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR} ${DMBOOT_ESP32P4_IDF_INCLUDE_DIRS})
set(DMSEL_MCU_DEFINITIONS DMSEL_L2_CACHE_SIZE=${DMBOOT_ESP32P4_L2_CACHE_SIZE}u)
set(DMSEL_MCU_LINK_OPTIONS -L${DMBOOT_ESP32P4_ROM_LD_DIR})

# The linker scripts: the selector runs from the RAM, so the sections are those of ram.ld, not of common.ld
set(DMSEL_LINKER_SCRIPTS
    ${DMBOOT_DIR}/configs/mcu/${DMSEL_MCU_SERIES}/${DMSEL_MCU}/selector.ld
    ${DMBOOT_DIR}/configs/arch/${DMSEL_ARCH}/selector.ld
    ${CMAKE_CURRENT_LIST_DIR}/../../../linker/ram.ld)

# What the ROM boots is an image of ESP-IDF's format at 0x2000 of the flash: esptool makes it from the ELF. The revisions it is for are
# in its header (3.0 .. 3.99): the ROM refuses to boot it on another one - the older revisions have another memory map and ROM.
# DIO at 40 MHz: the ROM reads the image so, the selector needs no more (the firmware's flash is set up by its drivers).
#   -DDMSEL_ESPTOOL=<path>   esptool (pip install esptool); by default the one in the PATH
if(NOT DMSEL_ESPTOOL)
    find_program(DMSEL_ESPTOOL NAMES esptool esptool.py)
endif()
if(NOT DMSEL_ESPTOOL)
    message(FATAL_ERROR "esptool not found (pip install esptool, or -DDMSEL_ESPTOOL=<path>)")
endif()
set(DMSEL_FLASH_SIZE_MB 16)
if(DMBOOT_FLASH_SIZE)
    math(EXPR DMSEL_FLASH_SIZE_MB "${DMBOOT_FLASH_SIZE} / 0x100000")
endif()
set(DMSEL_IMAGE_COMMAND ${DMSEL_ESPTOOL} --chip esp32p4 elf2image -fm dio -ff 40m -fs ${DMSEL_FLASH_SIZE_MB}MB
    --min-rev-full 300 --max-rev-full 399 -o dmsel.bin dmsel.elf)
