# The names of the commands and of the choices of esptool depend on its version: esptool 5 spells them with hyphens
# (write-flash, erase-region, --after no-reset) and only warns about the underscores, esptool 4 (the one of ESP-IDF 5.2, found
# first when its environment is exported) knows only the underscores. The options of the image are given in their short forms
# (-fm, -ff, -fs), which both versions have.
#
#   dmboot_esptool_syntax(<esptool> <prefix>)
#
# sets <prefix>_WRITE_FLASH, <prefix>_ERASE_REGION, <prefix>_NO_RESET and <prefix>_HARD_RESET for the esptool given.
function(dmboot_esptool_syntax esptool prefix)
    set(major 5)
    execute_process(COMMAND ${esptool} version OUTPUT_VARIABLE out ERROR_QUIET RESULT_VARIABLE result)
    if(result EQUAL 0 AND out MATCHES "(^|\n)v?([0-9]+)\\.[0-9]+")
        set(major ${CMAKE_MATCH_2})
    endif()
    if(major LESS 5)
        set(${prefix}_WRITE_FLASH write_flash PARENT_SCOPE)
        set(${prefix}_ERASE_REGION erase_region PARENT_SCOPE)
        set(${prefix}_NO_RESET no_reset PARENT_SCOPE)
        set(${prefix}_HARD_RESET hard_reset PARENT_SCOPE)
    else()
        set(${prefix}_WRITE_FLASH write-flash PARENT_SCOPE)
        set(${prefix}_ERASE_REGION erase-region PARENT_SCOPE)
        set(${prefix}_NO_RESET no-reset PARENT_SCOPE)
        set(${prefix}_HARD_RESET hard-reset PARENT_SCOPE)
    endif()
    message(STATUS "esptool ${major}.x: ${esptool}")
endfunction()
