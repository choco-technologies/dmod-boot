# ======================================================================
#               RISC-V 32: what the instruction set decides
# ======================================================================
# The start (startup.S), the critical sections of dmod (mstatus.MIE and an atomic lock for the harts), the faults of the core (the
# part of the Fault API of dmosi that is the architecture's). What is the chip's - the interrupt controller, the timers, the caches,
# what a fatal fault ends in - is in src/mcu/<series>.

add_library(dmboot_startup STATIC
    startup.S
)
set_target_properties(dmboot_startup PROPERTIES LINKER_LANGUAGE C)

add_library(dmboot_arch STATIC
    dmod_critical.c
)
dmod_set_current_allocator(dmboot_arch)
target_link_libraries(dmboot_arch PRIVATE dmod)
# (the harts that the critical sections exclude each other on: DMBOOT_CPU_CORES of the chip, 1 if it does not say)
if(DMBOOT_CPU_CORES)
    target_compile_definitions(dmboot_arch PRIVATE DMBOOT_CPU_CORES=${DMBOOT_CPU_CORES})
endif()

# The handler of the exceptions replaces the weak default of the port of FreeRTOS (freertos_risc_v_application_exception_handler): an
# object library, so that it is linked. It rewrites the frame of the port, so it uses the port's headers (targets defined later, resolved
# when the build is generated).
add_library(dmboot_fault OBJECT
    fault.c
)
dmod_set_current_allocator(dmboot_fault)
target_link_libraries(dmboot_fault
    PRIVATE
        dmod
        dmosi
        freertos_kernel
        freertos_config
)

# The family (the extensions of the instruction set) has nothing of its own yet; a directory is taken when it has
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${DMBOOT_ARCH_FAMILY}/CMakeLists.txt)
    add_subdirectory(${DMBOOT_ARCH_FAMILY})
endif()
