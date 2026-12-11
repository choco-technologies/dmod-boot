# =====================================================================
#   ESP32-P4: what is taken from ESP-IDF (shared by the firmware, configs/mcu/ESP32P4.cmake, and by the selector,
#   selector/mcu/esp32p4/<mcu>/mcu.cmake) and the size of the L2 cache, which the selector sets and the firmware's RAM follows
# =====================================================================
# The L2 cache of the flash and of the PSRAM takes the bottom of the internal RAM (L2MEM, 0x4FF00000): 128 kB (or 256, 512), set by the
# selector before it starts a bank; the RAM of the firmware (configs/mcu/esp32p4/<mcu>/mcu.ld) starts after it.
set(DMBOOT_ESP32P4_L2_CACHE_SIZE 0x20000 CACHE STRING "ESP32-P4: the size of the L2 cache, at the bottom of L2MEM (0x20000, 0x40000 or 0x80000)")
set_property(CACHE DMBOOT_ESP32P4_L2_CACHE_SIZE PROPERTY STRINGS 0x20000 0x40000 0x80000)

# Only the definitions are taken from ESP-IDF - the registers of the revision 3 (components/soc/esp32p4/register/hw_ver3), the ids of
# the interrupt sources, the addresses of the functions of the ROM (components/esp_rom/esp32p4/ld/esp32p4.rom.ld) - none of its code.
# The version is pinned: the support of the revision 3 is in ESP-IDF 6.1 (the build checks it).
set(DMBOOT_ESP32P4_IDF_VERSION "6.1" CACHE INTERNAL "The version of ESP-IDF whose headers the ESP32-P4 is built with")
set(DMBOOT_IDF_DIR "$ENV{IDF_PATH}" CACHE PATH "ESP-IDF ${DMBOOT_ESP32P4_IDF_VERSION}: the headers of the registers and the symbols of the ROM of the ESP32-P4")
set(_dmboot_idf_version_h "${DMBOOT_IDF_DIR}/components/esp_common/include/esp_idf_version.h")
if(NOT EXISTS "${_dmboot_idf_version_h}" OR NOT EXISTS "${DMBOOT_IDF_DIR}/components/soc/esp32p4/register/hw_ver3/soc/reg_base.h")
    message(FATAL_ERROR "ESP-IDF ${DMBOOT_ESP32P4_IDF_VERSION} not found (DMBOOT_IDF_DIR='${DMBOOT_IDF_DIR}', set IDF_PATH or -DDMBOOT_IDF_DIR=...): "
        "the ESP32-P4 takes the definitions of its registers and of its ROM from it")
endif()
file(STRINGS "${_dmboot_idf_version_h}" _dmboot_idf_major REGEX "#define ESP_IDF_VERSION_MAJOR")
file(STRINGS "${_dmboot_idf_version_h}" _dmboot_idf_minor REGEX "#define ESP_IDF_VERSION_MINOR")
string(REGEX REPLACE ".*MAJOR[ \t]+([0-9]+).*" "\\1" _dmboot_idf_major "${_dmboot_idf_major}")
string(REGEX REPLACE ".*MINOR[ \t]+([0-9]+).*" "\\1" _dmboot_idf_minor "${_dmboot_idf_minor}")
if(NOT "${_dmboot_idf_major}.${_dmboot_idf_minor}" STREQUAL "${DMBOOT_ESP32P4_IDF_VERSION}")
    message(FATAL_ERROR "ESP-IDF in ${DMBOOT_IDF_DIR} is ${_dmboot_idf_major}.${_dmboot_idf_minor}; the ESP32-P4 is built with the headers of "
        "${DMBOOT_ESP32P4_IDF_VERSION}")
endif()
set(DMBOOT_ESP32P4_IDF_INCLUDE_DIRS
    ${DMBOOT_IDF_DIR}/components/soc/esp32p4/include
    ${DMBOOT_IDF_DIR}/components/soc/esp32p4/register/hw_ver3
    ${DMBOOT_IDF_DIR}/components/esp_common/include
    ${DMBOOT_IDF_DIR}/components/esp_rom/esp32p4/include/esp32p4
    CACHE INTERNAL "The headers of ESP-IDF that the ESP32-P4 uses (the registers, the ROM)")
set(DMBOOT_ESP32P4_ROM_LD_DIR "${DMBOOT_IDF_DIR}/components/esp_rom/esp32p4/ld" CACHE INTERNAL "The symbols of the ROM of the ESP32-P4 (revision 3)")

