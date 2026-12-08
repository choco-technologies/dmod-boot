# ======================================================================
#               Startup library – Xtensa LX7
# ======================================================================
add_library(dmboot_startup STATIC
    startup.S
)

# Assembler files need a C-compatible linker language hint
set_target_properties(dmboot_startup PROPERTIES LINKER_LANGUAGE C)


# ======================================================================
#               Caches (the external RAM of the ESP32-S3), the flash, the output of the log (the UART0)
# ======================================================================
# An object library: its Dmod_SyncCode() replaces the weak default of dmod, which a static library's member would not be linked
# for (the same as the Cortex-M7 caches).
add_library(dmboot_cpu OBJECT
    caches.c
    flash.c
    dmlog_uart.c
    app_cpu.c
    app_cpu_entry.S
)

dmod_set_current_allocator(dmboot_cpu)

# (app_cpu.c: the registers of the chip, from the headers of ESP-IDF; the target is defined after this directory is processed)
target_link_libraries(dmboot_cpu
    PRIVATE
        dmod
        dmosi
        dmboot_idf_headers
)
# (dmosi_freertos_smp.h: the cores a thread may run on)
target_include_directories(dmboot_cpu PRIVATE ${CMAKE_SOURCE_DIR}/lib/dmosi-freertos/config)


# ======================================================================
#               Fault handlers (the part of the Fault API of dmosi that is the architecture's)
# ======================================================================
# They take over the exception table of the port of FreeRTOS and rewrite the frame of the thread that faulted, so they use
# the structures of the port. Its targets (freertos_kernel, dmboot_idf_headers, see configs/arch/xtensa/lx7/freertos.cmake)
# are defined after this directory is processed; they are resolved when the build is generated. An object library, like the
# fault handlers of the Cortex-M: dmboot_xtensa_fault_init() and xt_debugexception() have to be linked in.
add_library(dmboot_fault OBJECT
    fault.c
    fault_asm.S
)

dmod_set_current_allocator(dmboot_fault)

target_link_libraries(dmboot_fault
    PRIVATE
        dmod
        dmosi
        freertos_kernel
        freertos_config
        dmboot_idf_headers
)


# ======================================================================
#               The system reset (the Dmod_Reboot SAL operation of the chip)
# ======================================================================
# Include the override unconditionally: a weak SAL default already satisfies
# the symbol, so a static archive member would otherwise not be extracted
# (the same as the dmboot_power of the Cortex-M).
add_library(dmboot_power OBJECT dmod_reboot.c)
dmod_set_current_allocator(dmboot_power)
target_link_libraries(dmboot_power PRIVATE dmod)
