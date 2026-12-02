# ======================================================================
#               CMake Targets Configuration
# ======================================================================
# This file defines all custom targets for the dmod-boot project
# including install-firmware, connect, debug, monitor, and monitor-gdb

# ======================================================================
#               GDB Init Script Configuration
# ======================================================================
# Generate GDB init script from template with target-specific variables
# Use emulation-specific template in emulation mode, otherwise use hardware template
if(DMBOOT_EMULATION)
    set(GDB_INIT_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/configs/gdb/gdb_init_renode.gdb.in")
else()
    set(GDB_INIT_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/configs/gdb/gdb_init.gdb.in")
endif()

configure_file(
    ${GDB_INIT_TEMPLATE}
    ${CMAKE_BINARY_DIR}/gdb_init.gdb
    @ONLY
)

# Configure Renode script path
# With DMBOOT_RENODE_WAIT_FOR_GDB the machine is not started by the script, the
# first GDB 'continue' starts it - so nothing runs before a debugger attaches
if(DMBOOT_RENODE_WAIT_FOR_GDB)
    set(DMBOOT_RENODE_START "")
else()
    set(DMBOOT_RENODE_START "start")
endif()
# Expose the board's console UART (if it names one) as a raw TCP terminal, so
# the shell running on it can be driven from outside the emulator
set(DMBOOT_RENODE_UART_PORT "3456" CACHE STRING "TCP port of the Renode terminal attached to the console UART")
# The Renode monitor on a telnet port, so the emulated peripherals can be
# driven from outside (e.g. touches on the touch panel in the Renode tests)
set(DMBOOT_RENODE_MONITOR_PORT "" CACHE STRING "TCP port of the Renode monitor in emulation mode; empty: no monitor port")
if(DMBOOT_RENODE_CONSOLE_UART AND DMBOOT_RENODE_UART_PORT)
    set(DMBOOT_RENODE_UART_TERMINAL
        "emulation CreateServerSocketTerminal ${DMBOOT_RENODE_UART_PORT} \"console_uart\" false\nconnector Connect ${DMBOOT_RENODE_CONSOLE_UART} console_uart")
else()
    set(DMBOOT_RENODE_UART_TERMINAL "")
endif()
# Connect the board's Ethernet (if it names one) to a TAP interface on the
# host through a Renode switch, so the host can talk to the board over IP.
# Opening a TAP needs root (CAP_NET_ADMIN) and /dev/net/tun, so it is opt-in.
set(DMBOOT_RENODE_TAP "" CACHE STRING "Host TAP interface the board's Ethernet is connected to in emulation mode (needs root and /dev/net/tun); empty: not connected")
if(DMBOOT_RENODE_ETHERNET AND DMBOOT_RENODE_TAP)
    set(DMBOOT_RENODE_NETWORK
        "emulation CreateSwitch \"switch\"\nconnector Connect ${DMBOOT_RENODE_ETHERNET} switch\nemulation CreateTap \"${DMBOOT_RENODE_TAP}\" \"tap\"\nconnector Connect host.tap switch")
else()
    set(DMBOOT_RENODE_NETWORK "")
endif()
# Play audio through the board's codec (if it names the models): the DMA2
# controller is replaced with one that has circular mode and half-transfer
# interrupts, and the SAI and the WM8994 codec are added (see
# DMBOOT_RENODE_AUDIO_MODEL, a C# model Renode compiles when it loads the
# script). What the codec plays is written to a file as raw stereo 16-bit
# little-endian samples. The SD card setup below connects to DMA2 by name, so
# DMA2 has to be replaced first.
set(DMBOOT_RENODE_AUDIO_CAPTURE "" CACHE FILEPATH "File the board's audio codec writes what it plays to in emulation mode (raw stereo s16le); empty: the audio models are not loaded")
# QUADSPI also needs this DMA model: it implements NDTR and byte transfers,
# which dmqspi_port uses to verify completion. Install it before wiring clients.
set(DMBOOT_RENODE_AUDIO_SETUP "")
if(DMBOOT_RENODE_AUDIO_MODEL AND (DMBOOT_RENODE_AUDIO_CAPTURE OR DMBOOT_RENODE_QSPI_MODEL))
    set(DMBOOT_RENODE_AUDIO_SETUP
        "include @${DMBOOT_RENODE_AUDIO_MODEL}\nsysbus Unregister ${DMBOOT_RENODE_AUDIO_DMA}\nmachine LoadPlatformDescriptionFromString \"${DMBOOT_RENODE_AUDIO_DMA_DESCRIPTION}\"")
    if(DMBOOT_RENODE_AUDIO_CAPTURE)
        string(REPLACE "<capture>" "${DMBOOT_RENODE_AUDIO_CAPTURE}" _AUDIO_CODEC "${DMBOOT_RENODE_AUDIO_CODEC_DESCRIPTION}")
        string(APPEND DMBOOT_RENODE_AUDIO_SETUP
            "\nmachine LoadPlatformDescriptionFromString \"${_AUDIO_CODEC}\"\nmachine LoadPlatformDescriptionFromString \"${DMBOOT_RENODE_AUDIO_SAI_DESCRIPTION}\"")
    endif()
endif()

# The optional image persists program/erase operations across emulator processes.
# An empty option gives a fresh erased chip for each process; reset keeps its data.
set(DMBOOT_RENODE_QSPI_IMAGE "" CACHE FILEPATH "Persistent 16 MiB N25Q128A image; empty: volatile emulator storage")
set(DMBOOT_RENODE_QSPI_SETUP "")
if(DMBOOT_RENODE_QSPI_MODEL)
    set(_QSPI_IMAGE_ARG "")
    if(DMBOOT_RENODE_QSPI_IMAGE)
        set(_QSPI_IMAGE_ARG "imageFile: \\\"${DMBOOT_RENODE_QSPI_IMAGE}\\\";")
    endif()
    set(DMBOOT_RENODE_QSPI_SETUP
        "include @${DMBOOT_RENODE_QSPI_MODEL}\nmachine LoadPlatformDescriptionFromString \"qspi: SPI.STM32F7_QUADSPI @ sysbus 0xA0001000 { ${_QSPI_IMAGE_ARG} IRQ -> nvic@92; DMARequest -> dma2@7 }\"\nmachine LoadPlatformDescriptionFromString \"qspiWindow: SPI.STM32F7_QSPIWindow @ sysbus 0x90000000 { controller: qspi }\"")
endif()
# Insert an SD card image in the board's card slot (if it names one): the
# board's SD host is replaced with its model (DMBOOT_RENODE_SDMMC_MODEL, C#
# Renode compiles when it loads the script), the image attached to it and the
# card detect pin driven low (inserted). Changes to the card are discarded.
set(DMBOOT_RENODE_SDCARD "" CACHE FILEPATH "SD card image inserted in the board's card slot in emulation mode; empty: no card")
if(DMBOOT_RENODE_SDMMC AND DMBOOT_RENODE_SDCARD)
    if(NOT EXISTS "${DMBOOT_RENODE_SDCARD}")
        message(FATAL_ERROR "DMBOOT_RENODE_SDCARD: ${DMBOOT_RENODE_SDCARD} does not exist")
    endif()
    file(SIZE "${DMBOOT_RENODE_SDCARD}" DMBOOT_RENODE_SDCARD_SIZE)
    set(DMBOOT_RENODE_SDCARD_SETUP
        "include @${DMBOOT_RENODE_SDMMC_MODEL}\nsysbus Unregister ${DMBOOT_RENODE_SDMMC}\nmachine LoadPlatformDescriptionFromString \"${DMBOOT_RENODE_SDMMC_DESCRIPTION}\"\nmachine SdCardFromFile @${DMBOOT_RENODE_SDCARD} ${DMBOOT_RENODE_SDMMC} ${DMBOOT_RENODE_SDCARD_SIZE} false \"sdcard\"\n${DMBOOT_RENODE_SDCARD_DETECT_GPIO} OnGPIO ${DMBOOT_RENODE_SDCARD_DETECT_PIN} false")
else()
    set(DMBOOT_RENODE_SDCARD_SETUP "")
endif()
# Write the frames the board's LCD controller (if it names one) renders to a
# file, so they can be checked from outside the emulator - see
# configs/renode/lcd_capture.py.in for the format
set(DMBOOT_RENODE_LCD_CAPTURE "" CACHE FILEPATH "File the frames the board's LCD controller renders are written to in emulation mode, whenever one changes; empty: not captured")
if(DMBOOT_RENODE_LCD AND DMBOOT_RENODE_LCD_CAPTURE)
    configure_file(
        ${CMAKE_SOURCE_DIR}/configs/renode/lcd_capture.py.in
        ${CMAKE_BINARY_DIR}/lcd_capture.py
        @ONLY
    )
    set(DMBOOT_RENODE_LCD_SETUP "include @${CMAKE_BINARY_DIR}/lcd_capture.py")
else()
    set(DMBOOT_RENODE_LCD_SETUP "")
endif()
set(RENODE_SCRIPT_PATH "${CMAKE_BINARY_DIR}/renode.resc")
configure_file(
    ${CMAKE_SOURCE_DIR}/configs/renode/renode.resc.in
    ${RENODE_SCRIPT_PATH}
    @ONLY
)

# ======================================================================
#               Firmware Installation and Connection Targets
# ======================================================================

# Configure install-firmware command based on mode
if(DMBOOT_EMULATION)
    message(STATUS "Emulation mode enabled - targets will use Renode instead of OpenOCD")
    message(STATUS "Renode platform: ${DMBOOT_RENODE_PLATFORM}")
    set(INSTALL_FIRMWARE_COMMAND ${CMAKE_COMMAND} -E copy ${MODULE_NAME}.elf ${CMAKE_BINARY_DIR}/renode_firmware.elf)
    set(INSTALL_FIRMWARE_COMMENT "Copying firmware for Renode: ${TARGET}...")
    set(CONNECT_COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/renode_connect.sh 
        ${CMAKE_BINARY_DIR}/renode_firmware.elf 
        ${TARGET}
        ${DMBOOT_RENODE_PLATFORM}
        ${DMBOOT_MCU_NAME}
        ${RENODE_SCRIPT_PATH}
        "${DMBOOT_RENODE_MONITOR_PORT}")
    set(CONNECT_COMMENT "Starting Renode for ${TARGET}...")
else()
    set(INSTALL_FIRMWARE_COMMAND ${OPENOCD} -f ${OPENOCD_INTERFACE} -f ${OPENOCD_TARGET}
        -c "program ${MODULE_NAME}.elf verify reset exit")
    set(INSTALL_FIRMWARE_COMMENT "Installing firmware on ${TARGET}...")
    set(CONNECT_COMMAND ${OPENOCD} -f ${OPENOCD_INTERFACE} -f ${OPENOCD_TARGET})
    set(CONNECT_COMMENT "Connecting to ${TARGET} with OpenOCD...")
endif()

# Linked for a bank: the image gets the header of the selector, and the board is programmed with the selector as well
if(DMBOOT_BANK AND NOT DMBOOT_EMULATION AND NOT DMBOOT_ARCH STREQUAL "xtensa")
    set(DMBOOT_BANK_IMAGE ${CMAKE_BINARY_DIR}/${MODULE_NAME}_bank_${DMBOOT_BANK}.bin)
    set(DMBOOT_SELECTOR_BUILD_DIR ${CMAKE_BINARY_DIR}/selector)
    set(DMBOOT_SELECTOR_BIN ${DMBOOT_SELECTOR_BUILD_DIR}/dmsel.bin)
    set(DMBOOT_BANK_VERSION "auto" CACHE STRING "Version in the header of the image: a number, or auto - the time of the build (the bigger the newer)")

    add_custom_command(TARGET ${MODULE_NAME}.elf POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -O binary ${MODULE_NAME}.elf ${MODULE_NAME}.code.bin
        COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/selector/tools/dmsel_mkimage.py
                ${MODULE_NAME}.code.bin ${DMBOOT_BANK_IMAGE} --version ${DMBOOT_BANK_VERSION}
                --capacity ${DMBOOT_BANK_${DMBOOT_BANK}_SIZE}
        COMMENT "Image of the bank ${DMBOOT_BANK}: ${DMBOOT_BANK_IMAGE}"
        VERBATIM)

    add_custom_target(selector
        COMMAND ${CMAKE_COMMAND} -S ${CMAKE_CURRENT_SOURCE_DIR}/selector/fw -B ${DMBOOT_SELECTOR_BUILD_DIR} -DDMSEL_BOARD=${BOARD} -DDMSEL_ARCH=${DMBOOT_ARCH} -DDMSEL_ARCH_CORE=${DMBOOT_ARCH_FAMILY} -DDMSEL_MCU_SERIES=${DMBOOT_MCU_SERIES} -DDMSEL_MCU=${DMBOOT_MCU_NAME}
        COMMAND ${CMAKE_COMMAND} --build ${DMBOOT_SELECTOR_BUILD_DIR}
        BYPRODUCTS ${DMBOOT_SELECTOR_BIN}
        COMMENT "Building the selector...")

    # The whole flash: the selector, the store erased (the state is rebuilt from the banks: the newest good image
    # starts), the image of the bank. The file systems of the banks (S2, S3) are not touched.
    set(INSTALL_FIRMWARE_COMMAND ${OPENOCD} -f ${OPENOCD_INTERFACE} -f ${OPENOCD_TARGET}
        -c "init" -c "reset halt"
        -c "flash write_image erase ${DMBOOT_SELECTOR_BIN} ${DMBOOT_SELECTOR_ORIGIN} bin"
        -c "flash erase_sector 0 ${DMBOOT_SELECTOR_STORE_SECTOR} ${DMBOOT_SELECTOR_STORE_SECTOR}"
        -c "flash write_image erase ${DMBOOT_BANK_IMAGE} ${DMBOOT_BANK_${DMBOOT_BANK}_ORIGIN} bin"
        -c "verify_image ${DMBOOT_BANK_IMAGE} ${DMBOOT_BANK_${DMBOOT_BANK}_ORIGIN} bin"
        -c "reset run" -c "shutdown")
    set(INSTALL_FIRMWARE_COMMENT "Installing the selector and the bank ${DMBOOT_BANK} on ${TARGET}...")
    add_custom_target(install-bank
        COMMAND ${OPENOCD} -f ${OPENOCD_INTERFACE} -f ${OPENOCD_TARGET}
            -c "init" -c "reset halt"
            -c "flash write_image erase ${DMBOOT_BANK_IMAGE} ${DMBOOT_BANK_${DMBOOT_BANK}_ORIGIN} bin"
            -c "verify_image ${DMBOOT_BANK_IMAGE} ${DMBOOT_BANK_${DMBOOT_BANK}_ORIGIN} bin"
            -c "reset run" -c "shutdown"
        DEPENDS ${MODULE_NAME}.elf
        COMMENT "Writing the bank ${DMBOOT_BANK} only (the selector and its store stay)...")
endif()

# The ESP32-S3: the flash is written through the ROM's download mode (esptool), not through the debug probe. The selector is the
# second stage bootloader (offset 0), the image of the bank is linked for the window the selector maps it into; the store is erased
# after the write (the state is rebuilt from the banks: the newest good image starts) - and esptool resets the chip after its last
# command, so the erase must be the last one.
if(DMBOOT_BANK AND NOT DMBOOT_EMULATION AND DMBOOT_ARCH STREQUAL "xtensa")
    find_program(DMBOOT_ESPTOOL NAMES esptool esptool.py DOC "esptool (pip install esptool)")
    if(NOT DMBOOT_ESPTOOL)
        message(WARNING "esptool not found: install-firmware and the selector need it (pip install esptool, or -DDMBOOT_ESPTOOL=<path>)")
    else()
        include(${CMAKE_CURRENT_LIST_DIR}/esptool.cmake)
        dmboot_esptool_syntax(${DMBOOT_ESPTOOL} DMBOOT_ESPTOOL)
    endif()
    # What a board says about how it is connected (configs/board/<board>/board.cmake, before this file): DMBOOT_BOARD_ESP_PORT (the
    # serial port: the USB-Serial/JTAG of the chip, /dev/ttyACM0, unless the board has a USB-UART bridge instead),
    # DMBOOT_BOARD_ESPTOOL_BAUD (the baud rate of esptool, empty: its own), DMBOOT_BOARD_CONSOLE_VENDOR (the USB vendor id of that
    # port, 303a is Espressif's) and DMBOOT_BOARD_CONSOLE_BAUD (the baud rate of the console).
    if(NOT DMBOOT_BOARD_ESP_PORT)
        set(DMBOOT_BOARD_ESP_PORT "/dev/ttyACM0")
    endif()
    if(NOT DMBOOT_BOARD_CONSOLE_VENDOR)
        set(DMBOOT_BOARD_CONSOLE_VENDOR "303a")
    endif()
    if(NOT DMBOOT_BOARD_CONSOLE_BAUD)
        set(DMBOOT_BOARD_CONSOLE_BAUD "115200")
    endif()
    set(DMBOOT_ESP_PORT "${DMBOOT_BOARD_ESP_PORT}" CACHE STRING "Serial port of the ESP32-S3 for esptool and the console (the default is the board's)")
    set(DMBOOT_ESPTOOL_BAUD_ARGS "")
    if(DMBOOT_BOARD_ESPTOOL_BAUD)
        set(DMBOOT_ESPTOOL_BAUD_ARGS --baud ${DMBOOT_BOARD_ESPTOOL_BAUD})
    endif()
    set(DMBOOT_BANK_IMAGE ${CMAKE_BINARY_DIR}/${MODULE_NAME}_bank_${DMBOOT_BANK}.bin)
    set(DMBOOT_SELECTOR_BUILD_DIR ${CMAKE_BINARY_DIR}/selector)
    set(DMBOOT_SELECTOR_BIN ${DMBOOT_SELECTOR_BUILD_DIR}/dmsel.bin)
    set(DMBOOT_BANK_VERSION "auto" CACHE STRING "Version in the header of the image: a number, or auto - the time of the build (the bigger the newer)")
    math(EXPR DMBOOT_ESP_BANK_OFFSET "${DMBOOT_BANK_${DMBOOT_BANK}_ORIGIN} - ${DMBOOT_SELECTOR_ORIGIN}" OUTPUT_FORMAT HEXADECIMAL)
    math(EXPR DMBOOT_ESP_STORE_OFFSET "${DMBOOT_SELECTOR_STORE} - ${DMBOOT_SELECTOR_ORIGIN}" OUTPUT_FORMAT HEXADECIMAL)
    set(DMBOOT_ESP_STORE_SLOT 0x10000)  # the 64 kB page the store is in
    set(DMBOOT_ESPTOOL_WRITE ${DMBOOT_ESPTOOL} --port ${DMBOOT_ESP_PORT} ${DMBOOT_ESPTOOL_BAUD_ARGS} --after ${DMBOOT_ESPTOOL_NO_RESET} ${DMBOOT_ESPTOOL_WRITE_FLASH} -fm keep -ff keep -fs keep)

    # The monitor (dmlog_monitor through OpenOCD) reads the ring buffer of the log. The Xtensa can be read through OpenOCD only
    # halted, and OpenOCD's default target is the second, parked core: the monitor halts esp32s3.cpu0 around each access. (The
    # STM32 is read while it runs: no arguments there; DMBOOT_MONITOR_ARGS adds the arguments you want.)
    set(DMBOOT_MONITOR_ARCH_ARGS "--halt-target esp32s3.cpu0")

    add_custom_command(TARGET ${MODULE_NAME}.elf POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -O binary ${MODULE_NAME}.elf ${MODULE_NAME}.code.bin
        COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/selector/tools/dmsel_mkimage.py
                ${MODULE_NAME}.code.bin ${DMBOOT_BANK_IMAGE} --version ${DMBOOT_BANK_VERSION}
                --capacity ${DMBOOT_BANK_${DMBOOT_BANK}_SIZE}
        COMMENT "Image of the bank ${DMBOOT_BANK}: ${DMBOOT_BANK_IMAGE}"
        VERBATIM)

    add_custom_target(selector
        COMMAND ${CMAKE_COMMAND} -S ${CMAKE_CURRENT_SOURCE_DIR}/selector/fw -B ${DMBOOT_SELECTOR_BUILD_DIR} -DDMSEL_BOARD=${BOARD} -DDMSEL_ARCH=${DMBOOT_ARCH} -DDMSEL_ARCH_CORE=${DMBOOT_ARCH_FAMILY} -DDMSEL_MCU_SERIES=${DMBOOT_MCU_SERIES} -DDMSEL_MCU=${DMBOOT_MCU_NAME} -DDMSEL_ESPTOOL=${DMBOOT_ESPTOOL}
        COMMAND ${CMAKE_COMMAND} --build ${DMBOOT_SELECTOR_BUILD_DIR}
        BYPRODUCTS ${DMBOOT_SELECTOR_BIN}
        COMMENT "Building the selector...")

    set(INSTALL_FIRMWARE_COMMAND ${DMBOOT_ESPTOOL_WRITE} 0x0 ${DMBOOT_SELECTOR_BIN} ${DMBOOT_ESP_BANK_OFFSET} ${DMBOOT_BANK_IMAGE}
        COMMAND ${DMBOOT_ESPTOOL} --port ${DMBOOT_ESP_PORT} ${DMBOOT_ESPTOOL_BAUD_ARGS} --after ${DMBOOT_ESPTOOL_HARD_RESET} ${DMBOOT_ESPTOOL_ERASE_REGION} ${DMBOOT_ESP_STORE_OFFSET} ${DMBOOT_ESP_STORE_SLOT})
    set(INSTALL_FIRMWARE_COMMENT "Installing the selector and the bank ${DMBOOT_BANK} on ${TARGET}...")
    add_custom_target(install-bank
        COMMAND ${DMBOOT_ESPTOOL_WRITE} ${DMBOOT_ESP_BANK_OFFSET} ${DMBOOT_BANK_IMAGE}
        COMMAND ${DMBOOT_ESPTOOL} --port ${DMBOOT_ESP_PORT} ${DMBOOT_ESPTOOL_BAUD_ARGS} --after ${DMBOOT_ESPTOOL_HARD_RESET} ${DMBOOT_ESPTOOL_ERASE_REGION} ${DMBOOT_ESP_STORE_OFFSET} ${DMBOOT_ESP_STORE_SLOT}
        DEPENDS ${MODULE_NAME}.elf
        COMMENT "Writing the bank ${DMBOOT_BANK} only (the selector stays)...")
endif()

# Define install-firmware target
add_custom_target(install-firmware
    COMMAND ${INSTALL_FIRMWARE_COMMAND}
    DEPENDS ${MODULE_NAME}.elf
    COMMENT ${INSTALL_FIRMWARE_COMMENT}
)
if(DMBOOT_BANK AND NOT DMBOOT_EMULATION)
    add_dependencies(install-firmware selector)
endif()

# Define connect target
add_custom_target(connect
    COMMAND ${CONNECT_COMMAND}
    DEPENDS install-firmware
    COMMENT ${CONNECT_COMMENT}
)

# ======================================================================
#               Debugging Target (hardware mode only)
# ======================================================================
# Custom target for debugging with GDB (connects to OpenOCD)
add_custom_target(debug
    COMMAND ${ARM_GDB} -x ${CMAKE_BINARY_DIR}/gdb_init.gdb ${MODULE_NAME}.elf
    DEPENDS ${MODULE_NAME}.elf
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "Starting GDB and connecting to OpenOCD..."
)

# ======================================================================
#               Uploading Files (YMODEM over the console)
# ======================================================================
# Files the firmware does not hold - the sdcard modules' views, anything
# for the SD card - sent to the device over its UART console: dmell's
# `ymodem` command receives them (scripts/ymodem_send.py types it).
#   upload-files   the files, to the device running (its console on DMBOOT_UPLOAD_PORT)
#   install-all    the firmware, then SD card and external flash files (waiting for the device to start)
# They go to the SD card the script finds on the device (in /mnt, where
# automount mounts it by its label or node name) - or to an absolute
# DMBOOT_UPLOAD_DEST.
# (the ESP32-S3: its port, which RESETS the board when it is opened - the upload waits for the boot, DMBOOT_UPLOAD_WAIT)
if(DMBOOT_ESP_PORT)
    set(DMBOOT_UPLOAD_PORT_DEFAULT "${DMBOOT_ESP_PORT}")
else()
    set(DMBOOT_UPLOAD_PORT_DEFAULT "auto")
endif()
set(DMBOOT_UPLOAD_PORT "${DMBOOT_UPLOAD_PORT_DEFAULT}" CACHE STRING "Serial port of the device's dmell console the files are sent over (upload-files); auto: the port of the board, found by the DMBOOT_BOARD / DMBOOT_BUILD_ID its firmware tells in the environment")
# (auto: opening the port of an ESP32-S3 resets it - the ports of other boards are not asked for a board that is not one)
set(DMBOOT_UPLOAD_FIND_ARGS --board ${DMBOOT_BOARD_NAME} --build-id ${DMBOOT_BUILD_ID})
if(DMBOOT_ARCH STREQUAL "xtensa")
    list(APPEND DMBOOT_UPLOAD_FIND_ARGS --only-vendor ${DMBOOT_BOARD_CONSOLE_VENDOR})
else()
    list(APPEND DMBOOT_UPLOAD_FIND_ARGS --skip-vendor 303a)
endif()
set(DMBOOT_UPLOAD_BAUD "921600" CACHE STRING "Baud rate of DMBOOT_UPLOAD_PORT")
set(DMBOOT_UPLOAD_DEST "" CACHE STRING "Directory the uploaded files go to (their paths under it): on the SD card (relative; empty: its root), or absolute")
set(DMBOOT_UPLOAD_CARD "auto" CACHE STRING "The card a relative DMBOOT_UPLOAD_DEST is on: its name in /mnt, auto (the one the device has), none (the shell's directory)")
set(DMBOOT_UPLOAD_SOURCES "${CMAKE_BINARY_DIR}/sdcard" CACHE STRING "Files and directories uploaded (semicolon-separated; SRC=NAME puts SRC as NAME); default: build/sdcard")
set(DMBOOT_UPLOAD_BLOCK "1024" CACHE STRING "YMODEM block size, 128 or 1024")
set(DMBOOT_UPLOAD_WAIT "60" CACHE STRING "install-all: seconds the device may take to start before it receives the files")

# ======================================================================
#               Console (a terminal on the serial port of the board)
# ======================================================================
# The shell of the board in a terminal program (minicom, picocom, screen or miniterm: the first one found). The port is a USB
# serial port in both cases:
#   ESP32-S3   the USB connector of the chip (dmusbserial; the USB Serial/JTAG is a CDC-ACM port), DMBOOT_ESP_PORT. Opening it
#              RESETS the board (the reset follows DTR / RTS): the boot runs with the terminal open.
#   others     the console UART behind the ST-Link's virtual COM port, DMBOOT_UPLOAD_PORT / DMBOOT_UPLOAD_BAUD (921600 on the
#              STM32F746G-DISCO). Opening it does not reset the MCU.
# DMBOOT_CONSOLE_PORT and DMBOOT_CONSOLE_BAUD override these.
if(NOT DMBOOT_EMULATION)
    set(DMBOOT_CONSOLE_PORT "" CACHE STRING "Serial port of the console target (empty: DMBOOT_ESP_PORT on the ESP32-S3, else DMBOOT_UPLOAD_PORT)")
    set(DMBOOT_CONSOLE_BAUD "" CACHE STRING "Baud rate of the console target (empty: 115200 on the ESP32-S3, whose USB port ignores it; else DMBOOT_UPLOAD_BAUD)")
    set(DMBOOT_CONSOLE_TERMINAL "" CACHE STRING "Terminal program of the console target: minicom, picocom, screen or miniterm (empty: the first one found)")
    if(DMBOOT_ARCH STREQUAL "xtensa")
        set(DMBOOT_CONSOLE_PORT_DEFAULT "${DMBOOT_ESP_PORT}")
        set(DMBOOT_CONSOLE_BAUD_DEFAULT "${DMBOOT_BOARD_CONSOLE_BAUD}")
    else()
        set(DMBOOT_CONSOLE_PORT_DEFAULT "${DMBOOT_UPLOAD_PORT}")
        set(DMBOOT_CONSOLE_BAUD_DEFAULT "${DMBOOT_UPLOAD_BAUD}")
    endif()
    if(NOT "${DMBOOT_CONSOLE_PORT}" STREQUAL "")
        set(DMBOOT_CONSOLE_PORT_USED "${DMBOOT_CONSOLE_PORT}")
    else()
        set(DMBOOT_CONSOLE_PORT_USED "${DMBOOT_CONSOLE_PORT_DEFAULT}")
    endif()
    if(NOT "${DMBOOT_CONSOLE_BAUD}" STREQUAL "")
        set(DMBOOT_CONSOLE_BAUD_USED "${DMBOOT_CONSOLE_BAUD}")
    else()
        set(DMBOOT_CONSOLE_BAUD_USED "${DMBOOT_CONSOLE_BAUD_DEFAULT}")
    endif()
    add_custom_target(console
        COMMAND ${CMAKE_COMMAND}
            -DDMBOOT_CONSOLE_PORT=${DMBOOT_CONSOLE_PORT_USED}
            -DDMBOOT_CONSOLE_BAUD=${DMBOOT_CONSOLE_BAUD_USED}
            -DDMBOOT_CONSOLE_TERMINAL=${DMBOOT_CONSOLE_TERMINAL}
            "-DDMBOOT_CONSOLE_FIND=${Python3_EXECUTABLE};${CMAKE_CURRENT_SOURCE_DIR}/scripts/ymodem_send.py;--baud;${DMBOOT_CONSOLE_BAUD_USED};${DMBOOT_UPLOAD_FIND_ARGS};--print-port"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_console.cmake
        USES_TERMINAL
        COMMENT "Console of the board on ${DMBOOT_CONSOLE_PORT_USED} at ${DMBOOT_CONSOLE_BAUD_USED} (leave: Ctrl-A then K in screen, Ctrl-A X in minicom, Ctrl-A Ctrl-X in picocom)"
        VERBATIM)
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    set(DMBOOT_UPLOAD_COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/ymodem_send.py
        --port ${DMBOOT_UPLOAD_PORT} --baud ${DMBOOT_UPLOAD_BAUD} ${DMBOOT_UPLOAD_FIND_ARGS} --card ${DMBOOT_UPLOAD_CARD} --block ${DMBOOT_UPLOAD_BLOCK})
    if(NOT "${DMBOOT_UPLOAD_DEST}" STREQUAL "")
        list(APPEND DMBOOT_UPLOAD_COMMAND --dest ${DMBOOT_UPLOAD_DEST})
    endif()
    if("${DMBOOT_UPLOAD_DEST}" MATCHES "^/")
        set(DMBOOT_UPLOAD_WHERE "${DMBOOT_UPLOAD_DEST}")
    else()
        set(DMBOOT_UPLOAD_WHERE "the SD card (${DMBOOT_UPLOAD_CARD})/${DMBOOT_UPLOAD_DEST}")
    endif()
    # (build/sdcard - the sdcard modules - is made by download_sdcard_modules: first)
    add_custom_target(upload-files
        COMMAND ${DMBOOT_UPLOAD_COMMAND} ${DMBOOT_UPLOAD_SOURCES}
        DEPENDS download_sdcard_modules
        USES_TERMINAL
        COMMENT "Uploading files to ${DMBOOT_UPLOAD_WHERE} over ${DMBOOT_UPLOAD_PORT} (YMODEM)..."
    )
    # The SD card driver and its file system are on /ext when the board has one (docs/external-flash.md): there the files
    # of /ext go first, the device restarts to start them, and only then the card is looked for (POST_BUILD steps, in order).
    add_custom_target(install-all
        COMMAND ${CMAKE_COMMAND} -E echo "Firmware installed, uploading the files..."
        DEPENDS install-firmware download_sdcard_modules
        USES_TERMINAL
    )

    # The external flash (DMBOOT_EXT_DEVICE, set by the board): the console runs the commands, YMODEM sends build/ext.
    #   format-ext   create the file system on the device and mount it (ALL DATA IN THE FLASH IS LOST) - once, on a new
    #                chip; it is never part of another target. A mounted /ext is unmounted first.
    #   upload-ext   the modules of ext.dmd (build/ext: bin/, views/) to the mounted file system
    if(DMBOOT_EXT_DEVICE)
        set(DMBOOT_EXT_CONSOLE_COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/ymodem_send.py
            --port ${DMBOOT_UPLOAD_PORT} --baud ${DMBOOT_UPLOAD_BAUD} ${DMBOOT_UPLOAD_FIND_ARGS} --block ${DMBOOT_UPLOAD_BLOCK})
        add_custom_target(format-ext
            COMMAND ${DMBOOT_EXT_CONSOLE_COMMAND} --wait 5
                "--run=-umount ${DMBOOT_EXT_MOUNT}"
                --run "${DMBOOT_EXT_MKFS} ${DMBOOT_EXT_DEVICE}"
                --run "mount -t ${DMBOOT_EXT_FS} -o device=${DMBOOT_EXT_DEVICE} ${DMBOOT_EXT_MOUNT}"
                --ensure-dir ${DMBOOT_EXT_MOUNT}
            USES_TERMINAL
            COMMENT "Creating ${DMBOOT_EXT_FS} on ${DMBOOT_EXT_DEVICE} over ${DMBOOT_UPLOAD_PORT} - ALL DATA IN IT IS LOST..."
        )
        # A chip without a file system (or a mount point that is not there) cannot take the first file: ymodem on the
        # device says so at once and the sender makes the file system with these commands and sends again (what
        # format-ext does; ALL DATA IN THE FLASH IS LOST - it is only done when nothing can be written to it)
        set(DMBOOT_EXT_UPLOAD_COMMAND ${DMBOOT_EXT_CONSOLE_COMMAND}
            --ensure-dir ${DMBOOT_EXT_MOUNT} --dest ${DMBOOT_EXT_MOUNT} --card none
            "--format-run=-umount ${DMBOOT_EXT_MOUNT}"
            "--format-run=${DMBOOT_EXT_MKFS} ${DMBOOT_EXT_DEVICE}"
            "--format-run=mount -t ${DMBOOT_EXT_FS} -o device=${DMBOOT_EXT_DEVICE} ${DMBOOT_EXT_MOUNT}"
            ${CMAKE_BINARY_DIR}/ext)
        add_custom_target(upload-ext
            COMMAND ${DMBOOT_EXT_UPLOAD_COMMAND} --wait 5
            DEPENDS download_ext_modules
            USES_TERMINAL
            COMMENT "Uploading build/ext to ${DMBOOT_EXT_MOUNT} over ${DMBOOT_UPLOAD_PORT} (YMODEM); a chip without a file system gets one first..."
        )
        # Keep both transfers in one target: parallel builds must not share the UART.
        add_dependencies(install-all download_ext_modules)
        # The splash logo is in build/ext too (scripts/splash.cmake), not only after a build of everything
        if(TARGET splash_logo_ext)
            add_dependencies(upload-ext splash_logo_ext)
            add_dependencies(install-all splash_logo_ext)
        endif()
        add_custom_command(TARGET install-all POST_BUILD
            COMMAND ${DMBOOT_EXT_UPLOAD_COMMAND} --require-build --wait ${DMBOOT_UPLOAD_WAIT}
            COMMAND ${DMBOOT_EXT_CONSOLE_COMMAND} --wait 5 "--run=-reboot"
            COMMENT "Uploading build/ext to ${DMBOOT_EXT_MOUNT} over ${DMBOOT_UPLOAD_PORT} (YMODEM), then restarting to start its modules..."
        )
    endif()

    add_custom_command(TARGET install-all POST_BUILD
        COMMAND ${DMBOOT_UPLOAD_COMMAND} --require-build --wait ${DMBOOT_UPLOAD_WAIT} ${DMBOOT_UPLOAD_SOURCES}
        COMMENT "Uploading files to ${DMBOOT_UPLOAD_WHERE} once ${TARGET} has started..."
    )
else()
    message(STATUS "Python 3 not found - the upload-files, install-all, format-ext and upload-ext targets are not available")
endif()
