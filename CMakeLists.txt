# =====================================================================
#               DMOD Boot CMakeLists.txt
# =====================================================================
cmake_minimum_required(VERSION 3.10)

# ======================================================================
#               Configuration
# ======================================================================
set(TARGET "STM32F746xG" CACHE STRING "Target microcontroller")
set(BOARD "" CACHE STRING "Board name (optional). If set, TARGET is derived from configs/board/<BOARD>/board.cmake")
set(STARTUP_DMP_FILE "" CACHE FILEPATH "Optional startup.dmp file to embed in ROM")
set(USER_DATA_FILE "" CACHE FILEPATH "Optional user_data file to embed in ROM")
set(DMBOOT_CONFIG_DIR "${CMAKE_BINARY_DIR}/cfg" CACHE PATH "Config directory to mount as /cfg/ using dmffs (defaults to build/cfg)")
option(DMBOOT_STRIP_CONFIG_COMMENTS "Drop the comments and empty lines of the .ini and .rules files from the /cfg image (they are only for people)" ON)
set(DMBOOT_EVIEWS_DIR "${CMAKE_BINARY_DIR}/eviews" CACHE PATH "Directory with views (.dmv) of the flash modules, one subdirectory per module; embedded as a dmffs image and mounted as /eviews/ (defaults to build/eviews)")
set(DMBOOT_LICENSE_DIR "${CMAKE_BINARY_DIR}/lic" CACHE PATH "Flash module licenses on the host, one subdirectory per module")
option(DMBOOT_EMBED_LICENSES "Embed flash module licenses and mount them at /lic/ (uses flash space)" OFF)
set(DMBOOT_MAIN_MODULE "systemd" CACHE STRING "Name of the main module to start after boot")
set(DMBOOT_MAIN_MODULE_CONFIG "" CACHE STRING "Configuration file for the main module (e.g. board/stm32f746g-disco.ini)")
set(DMBOOT_MAIN_MODULE_ARGS "/cfg/services /cfg/rules" CACHE STRING "Space-separated arguments passed to the main module on startup (argv[0] is always the module name)")
# /configs is /cfg now: a build directory configured before keeps the old defaults in its cache - with them, the
# firmware would mount /cfg and start systemd on /configs.
if(DMBOOT_CONFIG_DIR STREQUAL "${CMAKE_BINARY_DIR}/configs")
    set(DMBOOT_CONFIG_DIR "${CMAKE_BINARY_DIR}/cfg" CACHE PATH "Config directory to mount as /cfg/ using dmffs (defaults to build/cfg)" FORCE)
endif()
if(DMBOOT_MAIN_MODULE_ARGS STREQUAL "/configs/services /configs/rules")
    set(DMBOOT_MAIN_MODULE_ARGS "/cfg/services /cfg/rules" CACHE STRING "Space-separated arguments passed to the main module on startup (argv[0] is always the module name)" FORCE)
endif()
set(DMBOOT_EXTRA_FLASH_DMD_FILES "" CACHE STRING "Additional flash.dmd files to include (semicolon-separated list of absolute paths)")
set(DMBOOT_EXTRA_SDCARD_DMD_FILES "" CACHE STRING "Additional sdcard.dmd files to include (semicolon-separated list of absolute paths)")
set(DMBOOT_EXTRA_EXT_DMD_FILES "" CACHE STRING "Additional ext.dmd files to include (semicolon-separated list of absolute paths)")
set(DMBOOT_SCREEN "" CACHE STRING "Default opaque screen variant passed to dmf-get (empty: package default)")
set(DMBOOT_MANIFEST_URL "" CACHE STRING "Manifest path/URL to use with dmf-get -m flag for all module downloads")
set(DMBOOT_SHELL "dmell" CACHE STRING "Shell to use by default")
set(DMBOOT_MODULE_TYPE "dmfc" CACHE STRING "Preferred module file type to download (dmfc or dmf). dmf-get falls back to the other type when a package does not provide the preferred one")
set_property(CACHE DMBOOT_MODULE_TYPE PROPERTY STRINGS dmfc dmf)
if(NOT DMBOOT_MODULE_TYPE MATCHES "^(dmf|dmfc)$")
    message(FATAL_ERROR "DMBOOT_MODULE_TYPE must be either 'dmf' or 'dmfc' (got '${DMBOOT_MODULE_TYPE}')")
endif()
option(DMBOOT_NO_FLASH_MODULES "No modules in the firmware (no download, no main module, no shell): a port that has none built for its architecture yet" OFF)
option(DMBOOT_EMULATION "Enable Renode emulation mode" OFF)
option(DMBOOT_START_APP_CPU "ESP32-S3: start the second core (the APP CPU) at boot" OFF)
option(DMBOOT_SMP "ESP32-S3: FreeRTOS on both cores (docs/esp32s3-smp.md); starts the second core" OFF)
set(DMBOOT_SMP_DEFAULT_AFFINITY "1" CACHE STRING "ESP32-S3 SMP: the cores that a thread runs on unless told otherwise, a mask (1: core 0 only, 3: both)")
option(DMBOOT_SMP_TEST "ESP32-S3 SMP: start threads that count on both cores at boot and log the result (a test)" OFF)
if(DMBOOT_SMP)
    option(DMBOOT_SMP_FPU_NO_PIN "ESP32-S3 SMP: do not pin the threads that use the FPU (a negative control of the test, wrong results are expected)" OFF)
    if(DMBOOT_SMP_FPU_NO_PIN)
        add_compile_definitions(PORT_FPU_NO_PIN=1)
    endif()
    if(DMBOOT_SMP_TEST)
        add_compile_definitions(DMBOOT_SMP_TEST=1)
    endif()
    set(DMBOOT_START_APP_CPU ON CACHE BOOL "" FORCE)
    add_compile_definitions(DMBOOT_SMP=1 DMBOOT_SMP_DEFAULT_AFFINITY=${DMBOOT_SMP_DEFAULT_AFFINITY})
endif()
option(DMBOOT_RENODE_WAIT_FOR_GDB "Keep the Renode machine paused until a GDB client continues it" OFF)

# Convert relative manifest path to absolute so it remains valid when the
# working directory changes during the build (e.g. dmf-get is invoked from a
# different directory than where cmake was originally run).
if(DMBOOT_MANIFEST_URL AND NOT DMBOOT_MANIFEST_URL MATCHES "://")
    get_filename_component(DMBOOT_MANIFEST_URL "${DMBOOT_MANIFEST_URL}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
    message(STATUS "Resolved manifest path to absolute: ${DMBOOT_MANIFEST_URL}")
endif()

# ======================================================================
#               Early DMOD Configuration (before project())
# ======================================================================
set(DMOD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/dmod")
include(configs/dmod-cfg.cmake)
include(configs/dmvfs-cfg.cmake)

# If BOARD is specified, read TARGET from board.cmake
if(BOARD)
    include(configs/board/${BOARD}/board.cmake)
endif()

include(configs/mcu/${TARGET}.cmake)

# The heaps' names - dmheap tags: kinds of memory, separated by commas, that
# drivers find a heap by (dmheap_get_context_by_name("dma")) and modules ask
# for (Dmod_MallocTagged("fast", ...)). After the MCU configuration, which
# says what its memories are.
set(DMBOOT_LOGS_SIZE 8192 CACHE STRING "Bytes of the buffer of dmlog (linker region of the logs, in the internal RAM)")
set(DMBOOT_DMA_HEAP_TAGS "dma" CACHE STRING "Tags of the DMA heap (linker region dma): dma, and e.g. fast where it is fast internal RAM")
set(DMBOOT_MAIN_HEAP_TAGS "main" CACHE STRING "Tags of the main heap (linker region ram)")

# Splash logo - after the board configuration, which picks the asset
set(DMBOOT_SPLASH_LOGO "" CACHE STRING "Splash logo the display driver shows at start: name of an asset in assets/splash/ (e.g. dmodos_logo_128) or a path to a .dmvi file; empty: no logo")
set(DMBOOT_SPLASH_LOGO_PATH "/eviews/splash_logo.dmvir" CACHE STRING "Path of the splash logo (.dmvir) on the target, passed to the display driver in the SPLASH_LOGO environment variable; empty: not set")

# The language of the system: the environment variable LANG (e.g. libinput takes the keymap of the language from it); empty: not set
set(DMBOOT_LANGUAGE "pl_PL.UTF-8" CACHE STRING "Language of the system, set in the LANG environment variable (pl_PL.UTF-8, en_US.UTF-8, ...); empty: not set")

# The device secret: the root of what the system keeps encrypted at rest (dmsecrets). dmod-boot hands
# it to dmdevfs in the mount string ("/cfg/drivers,<secret>"); dmdevfs serves it as the read-only
# node /dev/devkey. It is whatever is given here (1..64 bytes of text), else the content of the
# DMBOOT_DEVICE_SECRET_FILE, which is made with a random secret when it is missing (and keeps the
# secret the same across rebuilds and fresh build directories: a firmware update does not change it).
# Flashing a firmware built with another secret makes the vaults of the old one unreadable - they are
# made again. Empty both: no secret, no /dev/devkey.
set(DMBOOT_DEVICE_SECRET "" CACHE STRING "Device secret (1..64 bytes of text; no control characters). Empty: read from / generated into DMBOOT_DEVICE_SECRET_FILE")
set(DMBOOT_DEVICE_SECRET_FILE "${CMAKE_CURRENT_SOURCE_DIR}/device.secret" CACHE FILEPATH "File holding the device secret (made with a random one when missing); empty (with an empty DMBOOT_DEVICE_SECRET): no device secret")

# Where the vaults of dmsecrets are (the DMSECRETS_PATH environment variable, set at boot): a file on a
# filesystem that is there when the service that needs it runs, e.g. on the SD card (/mnt/<label or node>/
# secrets.vault). Empty: not set - every library then needs a path of its own (DMSECRETS_<DOMAIN>_PATH).
set(DMBOOT_DMSECRETS_PATH "" CACHE STRING "Path of the default dmsecrets vault (DMSECRETS_PATH at boot); empty: not set")

# Include toolchain configuration before project() to set compilers
# Check for a local override first, then fall back to the dmod library
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/configs/arch/${DMBOOT_ARCH}/${DMBOOT_ARCH_FAMILY}/tools-cfg.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/configs/arch/${DMBOOT_ARCH}/${DMBOOT_ARCH_FAMILY}/tools-cfg.cmake")
else()
    include(${DMOD_DIR}/configs/arch/${DMBOOT_ARCH}/${DMBOOT_ARCH_FAMILY}/tools-cfg.cmake)
endif()

# ======================================================================
#               DMOD Boot Project Configuration
# ======================================================================
project(dmboot
    VERSION 1.0
    DESCRIPTION "DMOD Bootloader"
    LANGUAGES C CXX ASM)

# Release is -O2, not CMake's -O3: 23 kB less of the firmware (stm32f746g-disco: 369 kB instead of
# 392 kB) - at -O3 it no longer fits into a bank of the selector (384 kB). The modules are built
# by their own projects and do not change.
string(REPLACE "-O3" "-O2" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
string(REPLACE "-O3" "-O2" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")

# ======================================================================
#               For VS Code
# ======================================================================
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ======================================================================
#               Subdirectories
# ======================================================================
add_subdirectory(lib)
add_subdirectory(inc)
add_subdirectory(src)
add_subdirectory(modules)

# ======================================================================
#               Binary File Embedding
# ======================================================================
include(scripts/embed_binary.cmake)

# List to hold embedded object files
set(EMBEDDED_OBJECTS "")

# Embed startup.dmp if provided
if(STARTUP_DMP_FILE AND EXISTS "${STARTUP_DMP_FILE}")
    embed_binary_file(
        INPUT_FILE "${STARTUP_DMP_FILE}"
        SECTION_NAME ".embedded.startup_dmp"
        SYMBOL_PREFIX "__startup_dmp"
    )
    set(STARTUP_DMP_OBJECT "${CMAKE_BINARY_DIR}/__startup_dmp.o")
    list(APPEND EMBEDDED_OBJECTS "${STARTUP_DMP_OBJECT}")
    message(STATUS "Startup DMP file will be embedded: ${STARTUP_DMP_FILE}")
else()
    message(STATUS "No startup DMP file provided (STARTUP_DMP_FILE not set or file doesn't exist)")
endif()

# Embed user_data if provided
if(USER_DATA_FILE AND EXISTS "${USER_DATA_FILE}")
    embed_binary_file(
        INPUT_FILE "${USER_DATA_FILE}"
        SECTION_NAME ".embedded.user_data"
        SYMBOL_PREFIX "__user_data"
    )
    set(USER_DATA_OBJECT "${CMAKE_BINARY_DIR}/__user_data.o")
    list(APPEND EMBEDDED_OBJECTS "${USER_DATA_OBJECT}")
    message(STATUS "User data file will be embedded: ${USER_DATA_FILE}")
else()
    message(STATUS "No user data file provided (USER_DATA_FILE not set or file doesn't exist)")
endif()

# Splash logo, built into the embedded views filesystem (sets DMBOOT_SPLASH_LOGO_FILE)
include(scripts/splash.cmake)

# Embed configuration, views and license filesystems
include(scripts/romfs.cmake)
if(ROOT_FS_OBJECT)
    list(APPEND EMBEDDED_OBJECTS "${ROOT_FS_OBJECT}")
endif()
if(CONFIG_FS_OBJECT)
    list(APPEND EMBEDDED_OBJECTS "${CONFIG_FS_OBJECT}")
endif()
if(EVIEWS_FS_OBJECT)
    list(APPEND EMBEDDED_OBJECTS "${EVIEWS_FS_OBJECT}")
endif()
if(LICENSE_FS_OBJECT)
    list(APPEND EMBEDDED_OBJECTS "${LICENSE_FS_OBJECT}")
endif()

# Embed modules.dmp if it exists after build
# Note: modules.dmp is created during build, not configuration, so we check for it at build time
set(MODULES_DMP_FILE "${CMAKE_BINARY_DIR}/modules.dmp")
set(MODULES_DMP_OBJECT "${CMAKE_BINARY_DIR}/__modules_dmp.o")

# The object of modules.dmp (an empty section when the build has no modules: scripts/embed_object.cmake)
add_custom_command(
    OUTPUT "${MODULES_DMP_OBJECT}"
    COMMAND ${CMAKE_COMMAND}
        -DINPUT=${MODULES_DMP_FILE}
        -DOUTPUT=${MODULES_DMP_OBJECT}
        -DSECTION=.embedded.modules_dmp
        -DCOMPILER=${CMAKE_C_COMPILER}
        "-DFLAGS=${CMAKE_ASM_FLAGS}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_object.cmake
    DEPENDS "${MODULES_DMP_FILE}" prepare_modules_dmp ${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_object.cmake
    COMMENT "Embedding modules.dmp"
    VERBATIM
)

list(APPEND EMBEDDED_OBJECTS "${MODULES_DMP_OBJECT}")
message(STATUS "modules.dmp will be conditionally embedded if created during build")

# ======================================================================
#               Fetch RTOS
# ======================================================================
# Currently we support only FreeRTOS, but in the future this 
# part should be dependent on the selected RTOS (if more are supported)
set(DMOSI_ARCH        ${DMBOOT_ARCH} CACHE STRING "Architecture for dmosi-freertos configuration")
set(DMOSI_ARCH_FAMILY ${DMBOOT_ARCH_FAMILY} CACHE STRING "Architecture family for dmosi-freertos configuration")

add_subdirectory(lib/dmosi-freertos)
# What the port of the architecture needs besides (the headers of the vendor, the replacements of its functions)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/configs/arch/${DMBOOT_ARCH}/${DMBOOT_ARCH_FAMILY}/freertos.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/configs/arch/${DMBOOT_ARCH}/${DMBOOT_ARCH_FAMILY}/freertos.cmake")
endif()

# ======================================================================
#               dmod-boot application
# ======================================================================
set(MODULE_NAME dmboot)

# ----------------------------------------------------------------------
#               The device secret
# ----------------------------------------------------------------------
set(DMBOOT_DEVICE_SECRET_VALUE "${DMBOOT_DEVICE_SECRET}")
if("${DMBOOT_DEVICE_SECRET_VALUE}" STREQUAL "" AND NOT "${DMBOOT_DEVICE_SECRET_FILE}" STREQUAL "")
    if(NOT EXISTS "${DMBOOT_DEVICE_SECRET_FILE}")
        # 32 random bytes as 64 hex characters (the longest secret dmdevfs takes)
        file(READ /dev/urandom DMBOOT_DEVICE_SECRET_RANDOM LIMIT 32 HEX)
        string(LENGTH "${DMBOOT_DEVICE_SECRET_RANDOM}" DMBOOT_DEVICE_SECRET_RANDOM_LENGTH)
        if(NOT DMBOOT_DEVICE_SECRET_RANDOM_LENGTH EQUAL 64)
            message(FATAL_ERROR "Cannot read random bytes for the device secret: give DMBOOT_DEVICE_SECRET")
        endif()
        file(WRITE "${DMBOOT_DEVICE_SECRET_FILE}" "${DMBOOT_DEVICE_SECRET_RANDOM}\n")
        message(STATUS "Device secret: made a random one in ${DMBOOT_DEVICE_SECRET_FILE} (keep it: a firmware built with another one cannot read the vaults of this one)")
    endif()
    file(READ "${DMBOOT_DEVICE_SECRET_FILE}" DMBOOT_DEVICE_SECRET_VALUE)
    string(STRIP "${DMBOOT_DEVICE_SECRET_VALUE}" DMBOOT_DEVICE_SECRET_VALUE)
    message(STATUS "Device secret: from ${DMBOOT_DEVICE_SECRET_FILE}")
endif()

if(NOT "${DMBOOT_DEVICE_SECRET_VALUE}" STREQUAL "")
    string(LENGTH "${DMBOOT_DEVICE_SECRET_VALUE}" DMBOOT_DEVICE_SECRET_LENGTH)
    if(DMBOOT_DEVICE_SECRET_LENGTH GREATER 64)
        message(FATAL_ERROR "The device secret is ${DMBOOT_DEVICE_SECRET_LENGTH} bytes, dmdevfs takes at most 64")
    endif()
    if("${DMBOOT_DEVICE_SECRET_VALUE}" MATCHES "[^ -~]")
        message(FATAL_ERROR "The device secret may only have printable ASCII characters")
    endif()
    # as the body of a C string literal
    string(REPLACE "\\" "\\\\" DMBOOT_DEVICE_SECRET_C "${DMBOOT_DEVICE_SECRET_VALUE}")
    string(REPLACE "\"" "\\\"" DMBOOT_DEVICE_SECRET_C "${DMBOOT_DEVICE_SECRET_C}")
    set(DMBOOT_DEVICE_SECRET_HEADER "${CMAKE_BINARY_DIR}/device_secret.h")
    file(WRITE "${DMBOOT_DEVICE_SECRET_HEADER}.tmp"
        "/* Made by CMake from DMBOOT_DEVICE_SECRET / DMBOOT_DEVICE_SECRET_FILE - not for the repository. */\n"
        "#define DMBOOT_DEVICE_SECRET_STRING \"${DMBOOT_DEVICE_SECRET_C}\"\n")
    # touched only when it changes: a rebuild does not recompile for nothing
    execute_process(COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DMBOOT_DEVICE_SECRET_HEADER}.tmp" "${DMBOOT_DEVICE_SECRET_HEADER}")
    file(REMOVE "${DMBOOT_DEVICE_SECRET_HEADER}.tmp")
else()
    set(DMBOOT_DEVICE_SECRET_HEADER "")
endif()

add_executable(${MODULE_NAME}.elf
    src/main.c
    ${EMBEDDED_OBJECTS}
)

if(NOT "${DMBOOT_DEVICE_SECRET_HEADER}" STREQUAL "")
    target_compile_definitions(${MODULE_NAME}.elf PRIVATE DMBOOT_HAS_DEVICE_SECRET=1)
    target_include_directories(${MODULE_NAME}.elf PRIVATE ${CMAKE_BINARY_DIR})
endif()

dmod_set_current_allocator(${MODULE_NAME}.elf)

# What the firmware tells about itself in the environment (DMBOOT_BOARD, DMBOOT_BUILD_ID): scripts/ymodem_send.py looks for
# the serial port of the board it is to talk to by them. The id is a hash of the board, the source revision and the build directory
# (the same until one of them changes: no rebuild of main.c at every configure), so it names the build the firmware was flashed from.
if(BOARD)
    set(DMBOOT_BOARD_NAME "${BOARD}")
else()
    set(DMBOOT_BOARD_NAME "${DMBOOT_MCU_NAME}")
endif()
execute_process(COMMAND git describe --always --dirty --abbrev=12
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} OUTPUT_VARIABLE DMBOOT_GIT_REVISION ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
string(SHA1 DMBOOT_BUILD_ID_FULL "${DMBOOT_BOARD_NAME}|${DMBOOT_GIT_REVISION}|${CMAKE_BINARY_DIR}")
string(SUBSTRING "${DMBOOT_BUILD_ID_FULL}" 0 8 DMBOOT_BUILD_ID)
set(DMBOOT_BUILD_ID "${DMBOOT_BUILD_ID}" CACHE INTERNAL "Id of the firmware of this configure (DMBOOT_BUILD_ID in the device's environment)")
set(DMBOOT_BOARD_NAME "${DMBOOT_BOARD_NAME}" CACHE INTERNAL "Board name (DMBOOT_BOARD in the device's environment)")

target_compile_definitions(${MODULE_NAME}.elf
    PRIVATE 
        DMBOOT_MCU_SERIES=${DMBOOT_MCU_SERIES}
        $<$<BOOL:${DMBOOT_FLASH_SIZE}>:DMBOOT_FLASH_SIZE=${DMBOOT_FLASH_SIZE}UL>
        DMBOOT_MCU_SERIES_STRING="${DMBOOT_MCU_SERIES}"
        DMBOOT_MCU_NAME=${DMBOOT_MCU_NAME}
        DMBOOT_MCU_NAME_STRING="${DMBOOT_MCU_NAME}"
        DMBOOT_BOARD_STRING="${DMBOOT_BOARD_NAME}"
        DMBOOT_BUILD_ID_STRING="${DMBOOT_BUILD_ID}"
        DMBOOT_MAX_MOUNT_POINTS=${DMBOOT_MAX_MOUNT_POINTS}
        DMBOOT_MAX_OPEN_FILES=${DMBOOT_MAX_OPEN_FILES}
        DMBOOT_IRQ_COUNT=${DMBOOT_IRQ_COUNT}
        DMBOOT_IRQ_MAX_HANDLERS_PER_IRQ=${DMBOOT_IRQ_MAX_HANDLERS_PER_IRQ}
        DMBOOT_EMULATION_ENABLED=${DMBOOT_EMULATION}
        $<$<BOOL:${DMBOOT_START_APP_CPU}>:DMBOOT_START_APP_CPU=1>
        DMBOOT_SHELL_STRING="${DMBOOT_SHELL}"
        DMBOOT_MAIN_MODULE_ARGS_STRING="${DMBOOT_MAIN_MODULE_ARGS}"
        DMBOOT_SPLASH_LOGO_PATH_STRING="${DMBOOT_SPLASH_LOGO_PATH}"
        DMBOOT_LANGUAGE_STRING="${DMBOOT_LANGUAGE}"
        DMBOOT_DMSECRETS_PATH_STRING="${DMBOOT_DMSECRETS_PATH}"
        DMBOOT_DMA_HEAP_TAGS_STRING="${DMBOOT_DMA_HEAP_TAGS}"
        DMBOOT_MAIN_HEAP_TAGS_STRING="${DMBOOT_MAIN_HEAP_TAGS}"
)

# The image can be linked for a bank of the flash, to be started by the selector (selector/): the ROM is the bank without the
# 512 bytes of the header; the whole flash otherwise
set(DMBOOT_BANK "" CACHE STRING "Bank (A or B) that the image is linked for, started by the selector; empty: the whole flash, no selector")
set(DMBOOT_ROM_ORIGIN 0x08000000)
set(DMBOOT_ROM_LENGTH 0x100000)
if(DMBOOT_BANK)
    if(NOT DEFINED DMBOOT_BANK_${DMBOOT_BANK}_ORIGIN)
        message(FATAL_ERROR "DMBOOT_BANK=${DMBOOT_BANK}: the board does not define the bank (DMBOOT_BANK_${DMBOOT_BANK}_ORIGIN)")
    endif()
    # (a chip whose flash is not in the memory - the ESP32-S3 - links the image for the window that the selector maps it into)
    if(DEFINED DMBOOT_BANK_IMAGE_WINDOW)
        math(EXPR DMBOOT_ROM_ORIGIN "${DMBOOT_BANK_IMAGE_WINDOW} + 512" OUTPUT_FORMAT HEXADECIMAL)
    else()
        math(EXPR DMBOOT_ROM_ORIGIN "${DMBOOT_BANK_${DMBOOT_BANK}_ORIGIN} + 512" OUTPUT_FORMAT HEXADECIMAL)
    endif()
    math(EXPR DMBOOT_ROM_LENGTH "${DMBOOT_BANK_${DMBOOT_BANK}_SIZE} - 512" OUTPUT_FORMAT HEXADECIMAL)
    message(STATUS "Linked for the bank ${DMBOOT_BANK}: vectors at ${DMBOOT_ROM_ORIGIN}, ${DMBOOT_ROM_LENGTH} bytes")

    # Dmod_Firmware*, Dmod_*Persistency over the table of the selector (an object library: the weak defaults of the SAL
    # would otherwise be enough for the linker and the archive member would not be taken)
    string(FIND "ABCD" "${DMBOOT_BANK}" DMBOOT_BANK_INDEX)
    add_library(dmboot_firmware OBJECT src/firmware/dmboot_firmware.c)
    dmod_set_current_allocator(dmboot_firmware)
    if(DMBOOT_BANK_ONE_BUILD)
        # one build for every bank (the window of the image is the same): the selector says which one it has started; its table
        # is in the RAM, at a place the board names
        target_compile_definitions(dmboot_firmware PRIVATE DMBOOT_BANK_INDEX=DMSEL_RUNNING_STARTED DMSEL_TABLE_ADDRESS=${DMBOOT_SELECTOR_TABLE_ADDRESS})
    else()
        target_compile_definitions(dmboot_firmware PRIVATE DMBOOT_BANK_INDEX=${DMBOOT_BANK_INDEX})
    endif()
    target_include_directories(dmboot_firmware PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/selector/include)
    target_link_libraries(dmboot_firmware PRIVATE dmod)
    target_link_libraries(${MODULE_NAME}.elf PRIVATE dmboot_firmware)
endif()

# The sections: the same for the chips whose code and read-only data are in one place; a chip with another memory map has its own
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/configs/mcu/${DMBOOT_MCU_SERIES}/${DMBOOT_MCU_NAME}/sections.ld")
    set(DMBOOT_SECTIONS_LD "${CMAKE_CURRENT_SOURCE_DIR}/configs/mcu/${DMBOOT_MCU_SERIES}/${DMBOOT_MCU_NAME}/sections.ld")
else()
    set(DMBOOT_SECTIONS_LD "${CMAKE_CURRENT_SOURCE_DIR}/linker/common.ld")
endif()

target_link_options(${MODULE_NAME}.elf
    PRIVATE 
        -Wl,--defsym=DMBOOT_ROM_ORIGIN=${DMBOOT_ROM_ORIGIN}
        -Wl,--defsym=DMBOOT_ROM_LENGTH=${DMBOOT_ROM_LENGTH}
        -Wl,--defsym=DMBOOT_LOGS_SIZE=${DMBOOT_LOGS_SIZE}
        -L${DMOD_DIR}/scripts
        -T${CMAKE_CURRENT_SOURCE_DIR}/configs/arch/${DMBOOT_ARCH}/arch.ld
        -T${CMAKE_CURRENT_SOURCE_DIR}/configs/mcu/${DMBOOT_MCU_SERIES}/${DMBOOT_MCU_NAME}/mcu.ld
        -T${DMBOOT_SECTIONS_LD}
        -Wl,-Map=${MODULE_NAME}.map
        ${DMBOOT_MCU_LINK_OPTIONS}          # (what the chip's configs/mcu/<TARGET>.cmake adds, e.g. the symbols of its ROM)
)

target_link_libraries(${MODULE_NAME}.elf
    PRIVATE 
        dmod
        dmlog
        dmheap
        dmlist
        dmvfs
        dmenv
        dmboot_inc
        dmboot_startup
        dmboot_arch
        dmosi_freertos
)

# What the port of the architecture needs besides (see configs/arch/<arch>/<family>/freertos.cmake)
if(TARGET dmboot_port_shim)
    target_link_libraries(${MODULE_NAME}.elf PRIVATE dmboot_port_shim)
endif()

# The libraries of the system that the modules of the board need - the "@builtin" entries of their .dmd files, e.g. the port of dmespwifi
# requires its library of the radio - are linked into the firmware: it is the system of all of them (/, /ext, the SD card). dmf-get
# resolves them from the packages of the modules (dmod_link_builtin DEPENDENCIES)
function(dmboot_link_builtin targetName)
    if(NOT DMBOOT_BOARD_DMD_FILES)
        return()
    endif()
    set(DMOD_CPU_FAMILY "${DMBOOT_MCU_SERIES}")
    set(_BUILTIN_ARGS DEPENDENCIES ${DMBOOT_BOARD_DMD_FILES})
    if(DMBOOT_MANIFEST_URL)
        list(APPEND _BUILTIN_ARGS MANIFEST "${DMBOOT_MANIFEST_URL}")
    endif()
    dmod_link_builtin(${targetName} PRIVATE ${_BUILTIN_ARGS})
endfunction()
dmboot_link_builtin(${MODULE_NAME}.elf)

if(TARGET dmboot_power)
    target_link_libraries(${MODULE_NAME}.elf PRIVATE dmboot_power)
endif()

# The handlers of the fault exceptions of the architecture (they replace the weak defaults of the startup code): every
# architecture has them, see src/arch/<arch>
target_link_libraries(${MODULE_NAME}.elf PRIVATE dmboot_fault)

# Core-specific code that replaces weak defaults (e.g. the Cortex-M7 caches)
if(TARGET dmboot_cpu)
    target_link_libraries(${MODULE_NAME}.elf PRIVATE dmboot_cpu)
endif()

# The chip's code (src/mcu/<series>): an object library, its functions replace weak defaults (the hooks of main.c, of dmod, of the port)
if(TARGET dmboot_mcu)
    target_link_libraries(${MODULE_NAME}.elf PRIVATE dmboot_mcu)
endif()

# ======================================================================
#               Memory Report Generation
# ======================================================================
add_custom_command(
    TARGET ${MODULE_NAME}.elf POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo "Generating memory usage report..."
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/memory_report.py 
            ${CMAKE_BINARY_DIR}/${MODULE_NAME}.map 
            ${CMAKE_BINARY_DIR}
            --lib-dir ${CMAKE_CURRENT_SOURCE_DIR}/lib
    COMMENT "Analyzing memory usage from ${MODULE_NAME}.map"
    VERBATIM
)


# ======================================================================
#               Target Configuration
# ======================================================================
# Include separate targets configuration script
include(scripts/targets.cmake)

# ======================================================================
#               DMLOG Monitor Tool
# ======================================================================

# Custom target to build dmlog_monitor for host architecture
set(DMLOG_HOST_BUILD_DIR ${CMAKE_CURRENT_SOURCE_DIR}/lib/dmlog/build_host)
set(DMLOG_MONITOR_EXECUTABLE ${DMLOG_HOST_BUILD_DIR}/tools/monitor/dmlog_monitor)

add_custom_command(
    OUTPUT ${DMLOG_MONITOR_EXECUTABLE}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DMLOG_HOST_BUILD_DIR}
    COMMAND ${CMAKE_COMMAND} -E chdir ${DMLOG_HOST_BUILD_DIR}
        ${CMAKE_COMMAND} -DDMLOG_BUILD_TOOLS=ON ${CMAKE_CURRENT_SOURCE_DIR}/lib/dmlog
    COMMAND ${CMAKE_COMMAND} --build ${DMLOG_HOST_BUILD_DIR}
    COMMENT "Building dmlog_monitor for host architecture..."
    VERBATIM
)

add_custom_target(build_dmlog_monitor
    DEPENDS ${DMLOG_MONITOR_EXECUTABLE}
)

# Extract ring buffer configuration after building firmware
add_custom_command(
    OUTPUT ${CMAKE_BINARY_DIR}/dmlog_ring_buffer.cmake
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/extract_ring_buffer_addr.py 
            ${CMAKE_BINARY_DIR}/${MODULE_NAME}.map 
            --output ${CMAKE_BINARY_DIR}/dmlog_ring_buffer.cmake
            --format cmake
    DEPENDS ${MODULE_NAME}.elf
    COMMENT "Extracting dmlog ring buffer configuration from map file..."
    VERBATIM
)

add_custom_target(extract_ring_buffer_config
    DEPENDS ${CMAKE_BINARY_DIR}/dmlog_ring_buffer.cmake
)

# Extra arguments of dmlog_monitor (space separated): the ones of the architecture (DMBOOT_MONITOR_ARCH_ARGS, scripts/targets.cmake:
# the ESP32-S3 has to be halted for the read) and the user's own
set(DMBOOT_MONITOR_ARGS "" CACHE STRING "Extra arguments of dmlog_monitor (the monitor target)")

# Custom target for monitoring logs via OpenOCD
add_custom_target(monitor
    COMMAND ${CMAKE_COMMAND} -E echo "Starting dmlog monitor..."
    COMMAND ${CMAKE_COMMAND} -E echo "Ring buffer address will be read from ${CMAKE_BINARY_DIR}/dmlog_ring_buffer.cmake"
    COMMAND ${CMAKE_COMMAND} 
        -DPROJECT_BINARY_DIR=${CMAKE_BINARY_DIR}
        -DPROJECT_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        "-DDMBOOT_MONITOR_ARGS=${DMBOOT_MONITOR_ARCH_ARGS} ${DMBOOT_MONITOR_ARGS}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_monitor.cmake
    DEPENDS build_dmlog_monitor extract_ring_buffer_config
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "Monitoring logs from ${TARGET} via OpenOCD..."
)

# Custom target for monitoring logs via GDB server
add_custom_target(monitor-gdb
    COMMAND ${CMAKE_COMMAND} -E echo "Starting dmlog monitor in GDB mode..."
    COMMAND ${CMAKE_COMMAND} -E echo "Ring buffer address will be read from ${CMAKE_BINARY_DIR}/dmlog_ring_buffer.cmake"
    COMMAND ${CMAKE_COMMAND} 
        -DPROJECT_BINARY_DIR=${CMAKE_BINARY_DIR}
        -DPROJECT_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_monitor_gdb.cmake
    DEPENDS build_dmlog_monitor extract_ring_buffer_config
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "Monitoring logs from ${TARGET} via GDB server..."
)