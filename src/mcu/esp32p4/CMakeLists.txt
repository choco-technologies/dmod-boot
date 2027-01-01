# ======================================================================
#               ESP32-P4: the chip
# ======================================================================
# The CLIC and the interrupt matrix (the dispatch of the lines to the modules), the tick of the RTOS (the SYSTIMER), the caches (the
# code of the modules), the output of the log (the UART0), what a fatal fault ends in, the erase and program of the flash (dmflash). The registers and the ROM are those of ESP-IDF
# (configs/mcu/ESP32P4.cmake: DMBOOT_ESP32P4_IDF_INCLUDE_DIRS), the code is ours.

add_library(dmboot_esp32p4_soc INTERFACE)
target_include_directories(dmboot_esp32p4_soc INTERFACE ${DMBOOT_ESP32P4_IDF_INCLUDE_DIRS})
# (the headers of the vendor are not written for -Wextra)
target_compile_options(dmboot_esp32p4_soc INTERFACE -Wno-unused-parameter)

# An object library: its functions replace weak defaults (dmboot_mcu_init of main.c, Dmod_SyncCode of dmod, vPortSetupTimerInterrupt
# and the handler of the interrupts of the port), which a member of a static library would not be linked for
add_library(dmboot_mcu OBJECT
    init.c
    tick.c
    caches.c
    dmlog_uart.c
    fatal.c
    flash.c
    flash_stack.S
)
dmod_set_current_allocator(dmboot_mcu)
target_include_directories(dmboot_mcu PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dmboot_mcu
    PRIVATE
        dmod
        dmlog
        dmboot_esp32p4_soc
        freertos_kernel
        freertos_config
)
