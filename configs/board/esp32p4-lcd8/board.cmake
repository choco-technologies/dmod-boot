# Board configuration for the Waveshare ESP32-P4 8" HMI board (SKU 33673: 800x1280 MIPI-DSI touch display, ESP32-C6 for Wi-Fi 6 / BLE)
# MCU: ESP32-P4 revision 3.x (two RISC-V HP cores at 400 MHz, 32 MB PSRAM in the package), 32 MB quad flash (GigaDevice). The USB-C
# "UART" connector is a USB-UART bridge (WCH CH343, USB 1a86:55d3, /dev/ttyACM* on the host) on UART0; the other connector is the USB
# OTG HS of the chip - the USB-Serial/JTAG of the chip is not on a connector, so there is no JTAG: the board is flashed with esptool over
# the UART (the ROM's download mode) and the log goes out of the UART0.
set(TARGET "ESP32P4" CACHE STRING "Target microcontroller" FORCE)

# How the board is connected (scripts/targets.cmake): the bridge is the console and the port of esptool
set(DMBOOT_BOARD_ESP_PORT        "/dev/ttyACM0")
set(DMBOOT_BOARD_ESPTOOL_BAUD    "460800")
set(DMBOOT_BOARD_CONSOLE_VENDOR  "1a86")
set(DMBOOT_BOARD_CONSOLE_BAUD    "921600")     # (the firmware's, board/esp32p4-lcd8/uart0.ini of dmuart; the ROM and the selector: 115200)

set(DMBOOT_FLASH_SIZE       0x02000000)

# Layout of the flash (selector/). The cache window of the flash starts at 0x40000000 and the selector maps the first 16 MB of the flash
# there (the reads and writes above 16 MB would need the 4-byte addresses of the SPI), so the origins below are addresses in that window:
# the offset in the flash is the address minus the origin of the selector. The MMU pages are 64 kB: everything a bank or the selector maps
# starts at a multiple of 64 kB.
#
#   0x000000  8 kB     reserved by the ROM (the flash encryption)
#   0x002000  56 kB    the selector (the image with its header: the ROM loads the second stage from 0x2000 on this chip)
#   0x010000  64 kB    its store (32 kB of it used: the state of the banks, the persistent items)
#   0x100000  4 MB     slot of the bank A: the image 0x3F0000, then the file system of the bank (/) 64 kB
#   0x500000  4 MB     slot of the bank B, the same
#   0x900000  7 MB     /ext: a littlefs on dmflash (flash.dmd, services/ext.ini), up to the end of the first 16 MB (the 16 MB above
#                      are not used: the ROM's driver of the flash, which the firmware erases and programs with, has 3-byte addresses)
set(DMBOOT_SELECTOR_ORIGIN  0x40000000)
set(DMBOOT_SELECTOR_STORE   0x40010000)
set(DMBOOT_SELECTOR_STORE_SIZE 0x00008000)
set(DMBOOT_BANK_A_ORIGIN    0x40100000)
set(DMBOOT_BANK_A_SIZE      0x003F0000)
set(DMBOOT_BANK_A_FS_ORIGIN 0x404F0000)
set(DMBOOT_BANK_A_FS_SIZE   0x00010000)
set(DMBOOT_BANK_B_ORIGIN    0x40500000)
set(DMBOOT_BANK_B_SIZE      0x003F0000)
set(DMBOOT_BANK_B_FS_ORIGIN 0x408F0000)
set(DMBOOT_BANK_B_FS_SIZE   0x00010000)
set(DMBOOT_EXT_ORIGIN       0x40900000)
set(DMBOOT_EXT_SIZE         0x00700000)

# The external flash (/ext): a littlefs on the block node of dmflash (flash.dmd, services/ext.ini). It holds what is kept across starts:
# the vault of dmsecrets (the saved Wi-Fi networks, the account of Wave), the settings of the applications.
set(DMBOOT_EXT_DEVICE "/dev/dmflashx/ext" CACHE STRING "Block device of the external flash; empty: the board has none (format-ext, upload-ext are not defined)")
set(DMBOOT_EXT_FS "dmlittlefs" CACHE STRING "File system of the external flash")
set(DMBOOT_EXT_MKFS "mklittlefs" CACHE STRING "Command that creates it on the device (format-ext)")
set(DMBOOT_EXT_MOUNT "/ext" CACHE STRING "Where the external flash is mounted")
set(DMBOOT_DMSECRETS_PATH "/ext/secrets.vault" CACHE STRING "Path of the default dmsecrets vault (DMSECRETS_PATH at boot); empty: not set")

# The image of a bank (dmboot): one build for both banks, linked for the window that the selector maps the bank into (the second half
# of the cache window of the flash), started as the bank A by default. The table of the selector is in the RAM, at the start of its data
# (configs/mcu/esp32p4/esp32p4nrw32/selector.ld).
set(DMBOOT_BANK "A" CACHE STRING "Bank (A or B) that the image is linked for, started by the selector; empty: the whole flash, no selector")
set(DMBOOT_BANK_IMAGE_WINDOW 0x42000000)
set(DMBOOT_BANK_ONE_BUILD ON)
set(DMBOOT_SELECTOR_TABLE_ADDRESS 0x4ffa8000u)
