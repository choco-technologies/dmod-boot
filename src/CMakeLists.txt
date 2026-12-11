add_subdirectory(arch)

# The chip (what the instruction set does not decide: the interrupt controller, the caches, the timers): src/mcu/<series>, for the series
# that have something there. Its object library dmboot_mcu is linked into the firmware.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/mcu/${DMBOOT_MCU_SERIES}/CMakeLists.txt)
    add_subdirectory(mcu/${DMBOOT_MCU_SERIES})
endif()
