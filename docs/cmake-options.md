# CMake Options

This document describes all CMake options available when building dmod-boot.

## Main Build Options

These options are defined in the top-level `CMakeLists.txt` and control the overall build configuration.

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `TARGET` | STRING | `STM32F746xG` | Target microcontroller. Supported values: `STM32F746xG`, `STM32F407G`, `STM32F746ZG`, `ESP32S3`. Ignored when `BOARD` is set. |
| `BOARD` | STRING | *(empty)* | Board name (optional). When set, `TARGET` is derived from `configs/board/<BOARD>/board.cmake`. Examples: `stm32f746g-disco`, `t-deck-pro`. |
| `STARTUP_DMP_FILE` | FILEPATH | *(empty)* | Path to an optional `.dmp` startup package file to embed in ROM. Loaded using `Dmod_AddPackageBuffer` at boot. |
| `USER_DATA_FILE` | FILEPATH | *(empty)* | Path to an optional user data file to embed in ROM. Its address and size are accessible via `USER_DATA_ADDR` and `USER_DATA_SIZE` environment variables. |
| `DMBOOT_LICENSE_DIR` | PATH | `<build>/lic` | Flash module licenses collected on the host in per-module subdirectories. SD card licenses are installed to `<build>/sdcard/lic/<module>/`. |
| `DMBOOT_EMBED_LICENSES` | BOOL | `OFF` | Embed `DMBOOT_LICENSE_DIR` as `.embedded.license_fs` and mount it at `/lic/<module>/`. Requires sufficient flash space; does not affect SD card licenses. |
| `DMF_GET` | FILEPATH | Found in PATH | Host `dmf-get` executable; must support `--package-dir` and `--license-dir`. |
| `DMBOOT_EVIEWS_DIR` | PATH | `<build>/eviews` | Directory where `dmf-get --views-dir` installs views (`.dmv`) of the flash modules, one subdirectory per module. Embedded as a dmffs image (section `.embedded.eviews_fs`) and mounted at `/eviews/` at boot time (`/eviews/<module>/`). Views of the sdcard modules go to `<build>/sdcard/views/<module>/`. |
| `DMBOOT_SPLASH_LOGO` | STRING | *(empty; `dmodos_logo_128` for `stm32f746g-disco`)* | Splash logo the display driver (dmlcdtft) shows as soon as the display is up: the name of an asset in `assets/splash/` (`<name>.dmvi`, see [assets/splash/README.md](../assets/splash/README.md)) or a path to a `.dmvi` file. Picked by the board configuration (`board.cmake`). Unpacked into a `.dmvir` by `scripts/dmvi_to_dmvir.py` and built into the embedded views filesystem at `DMBOOT_SPLASH_LOGO_PATH`. Empty: no logo. |
| `DMBOOT_SPLASH_LOGO_PATH` | STRING | `/eviews/splash_logo.dmvir` | Path of the splash logo on the target. dmod-boot sets the `SPLASH_LOGO` environment variable to it at boot, which dmlcdtft reads. A path under `/eviews/` is where `DMBOOT_SPLASH_LOGO` is built into the firmware; a path under the mount point of the external flash (`stm32f746g-disco`: `/ext/views/splash_logo.dmvir`) is built into `build/ext` and sent by `upload-ext`; any other path (e.g. on the SD card) has to be provided otherwise. Empty: `SPLASH_LOGO` is not set. |
| `DMBOOT_DEVICE_SECRET` | STRING | *(empty)* | The device secret: 1..64 bytes of printable ASCII, the root of what the system keeps encrypted at rest (dmsecrets). dmod-boot gives it to dmdevfs in the mount string (`/cfg/drivers,<secret>`), and dmdevfs serves it as the read-only node `/dev/devkey` (a module reads it to derive its own key; with users, permissions on the node say who may). Empty: taken from `DMBOOT_DEVICE_SECRET_FILE`. The secret is built into the firmware image - a debugger that reads the flash reads it, so production boards need readout protection. |
| `DMBOOT_DEVICE_SECRET_FILE` | FILEPATH | `<repo>/device.secret` (git-ignored) | File holding the device secret; **made with 32 random bytes (64 hex characters) when it is missing**, so the secret survives rebuilds, fresh build directories and firmware updates. Flashing a firmware with another secret makes the vaults of the old one unreadable - they have to be made again. Both options empty: no secret, no `/dev/devkey` (and the mount string is just the path). With a dmdevfs that does not know the `,<secret>` form the mount fails, and dmod-boot mounts `/dev` again without it (a warning, no `/dev/devkey`). |
| `DMBOOT_DMSECRETS_PATH` | STRING | *(empty)* | Path of the default [dmsecrets](https://github.com/choco-technologies/dmsecrets) vault: dmod-boot sets the `DMSECRETS_PATH` environment variable to it at boot. A file on a filesystem that is there when the service using it runs - e.g. on the SD card, `/mnt/<volume label or node name>/secrets.vault`. `stm32f746g-disco` sets `/ext/secrets.vault` (the external flash). Empty: not set; a library then needs a path of its own (`DMSECRETS_<DOMAIN>_PATH`, e.g. `DMSECRETS_WIFI_PATH`). |
| `DMBOOT_CONFIG_DIR` | PATH | `<build>/cfg` | Path to a directory that will be converted to a dmffs filesystem image and mounted at `/cfg/` at boot time - the configuration of the flash modules. The sdcard and ext modules' goes to `<build>/sdcard/cfg` and `<build>/ext/cfg`, uploaded with them and loaded from `<mount point>/cfg` by libsystemd (`services`, `rules`) and, through `devscan`, dmdevfs (`drivers`). |
| `DMBOOT_STRIP_CONFIG_COMMENTS` | BOOL | `ON` | Drops the comment lines (`;`, `#`) and the empty lines of the `.ini` and `.rules` files from the `/cfg` image (`scripts/strip_comments.cmake`; the files in `DMBOOT_CONFIG_DIR` are not touched). Comments after a value stay. Saves about 10 kB of the internal flash with the `stm32f746g-disco` configuration. |
| `DMBOOT_MAIN_MODULE` | STRING | `dmell` | Name of the main module to start after boot. |
| `DMBOOT_MAIN_MODULE_CONFIG` | STRING | *(empty)* | Configuration file for the main module (e.g. `board/stm32f746g-disco.ini`). Passed to `dmf-get` when downloading the main module. |
| `DMBOOT_EXTRA_FLASH_DMD_FILES` | STRING | *(empty)* | Semicolon-separated list of additional `flash.dmd` files to include. Each file adds more flash modules to download at build time. |
| `DMBOOT_EXT_TOOLS` | BOOL | *(board)* | `ON` (set by a board with an external flash): the shell tools and services of `configs/common/tools.dmd` (`ps`, `cat`, `mkdir`, `dmutc`, ...) go to `ext.dmd` - to `/ext/bin` - instead of into the firmware. The firmware keeps what brings `/ext` up (`flash.dmd`: `ls`, `mount`, `umount`, `ymodem`, ... - `format-ext` and `upload-ext` need them). |
| `DMBOOT_EXT_LICENSES_ON_SDCARD` | BOOL | `OFF` | `ON` (set by a board whose `/ext` is small): the licenses of the `ext.dmd` modules are collected in `build/sdcard/lic/<module>/` (sent to the card by `install-all` / `upload-files`) instead of `build/ext/lic` - on littlefs every license is a 4 kB block and every directory two. |
| `DMBOOT_ELECROW_WIFI` | BOOL | `ON` | Elecrow DIS08070H only: the driver of the chip's radio (`dmespwifi`, `configs/board/elecrow-dis08070h/wifi.dmd`, added to `flash.dmd`) is in the firmware. The QEMU job of the CI builds with `OFF`: the emulator has no radio and the driver never gets past its start there. |
| `DMBOOT_EXTRA_EXT_DMD_FILES` | STRING | *(empty)* | Semicolon-separated list of additional `ext.dmd` files: modules downloaded to `build/ext/bin` and sent to the external flash (`/ext/bin`) by `upload-ext` - see [external-flash.md](external-flash.md). |
| `DMBOOT_EXT_DEVICE` | STRING | *(board)* | Block device of the external flash (`/dev/dmspiflashx/flash` for `stm32f746g-disco`); empty: the board has none and `format-ext` / `upload-ext` are not defined. |
| `DMBOOT_EXT_FS`, `DMBOOT_EXT_MKFS`, `DMBOOT_EXT_MOUNT` | STRING | *(board)* | File system (`dmlittlefs`), the command that creates it (`mklittlefs`) and the mount point (`/ext`) of the external flash. |
| `DMBOOT_EXTRA_SDCARD_DMD_FILES` | STRING | *(empty)* | Semicolon-separated list of additional `sdcard.dmd` files to include. Each file adds more sdcard modules to download at build time. |
| `DMBOOT_MANIFEST_URL` | STRING | *(empty)* | Manifest path/URL to use with `dmf-get -m` flag for all module downloads. |
| `DMBOOT_MODULE_TYPE` | STRING | `dmfc` | Preferred module file type passed to `dmf-get --type` (`dmfc` or `dmf`). Only the preferred type is downloaded; a module whose package has no file of that type falls back to the other one. |
| `DMBOOT_EMULATION` | BOOL | `OFF` | Enable Renode emulation mode instead of hardware mode (OpenOCD). |
| `DMBOOT_RENODE_WAIT_FOR_GDB` | BOOL | `OFF` | In emulation mode, keep the Renode machine paused until a GDB client (e.g. `monitor-gdb`) continues it, so no log output is produced before the monitor attaches. |
| `DMBOOT_RENODE_UART_PORT` | STRING | `3456` | In emulation mode, TCP port of the raw Renode terminal attached to the board's console UART (`DMBOOT_RENODE_CONSOLE_UART`, set by the board config, e.g. `sysbus.usart1` for `stm32f746g-disco`). Connect to it (e.g. `nc localhost 3456`) to use the shell on that UART. Empty disables it. |
| `DMBOOT_RENODE_MONITOR_PORT` | STRING | *(empty)* | In emulation mode, TCP port the Renode monitor listens on (`renode --port`), so the emulated peripherals can be driven from outside while the firmware runs - e.g. `sysbus.i2c3.touchscreen MoveTo 100 50` / `Press` / `Release` for the touch panel of `stm32f746g-disco`. Empty: no monitor port (`--hide-monitor`). |
| `DMBOOT_RENODE_TAP` | STRING | *(empty)* | In emulation mode, host TAP interface (e.g. `tap0`) that the board's Ethernet controller (`DMBOOT_RENODE_ETHERNET`, set by the board config, e.g. `sysbus.ethernet` for `stm32f746g-disco`) is connected to through a Renode switch, so the host can reach the board over IP. Needs root and `/dev/net/tun`; empty leaves the Ethernet unconnected. |
| `DMBOOT_RENODE_SDCARD` | FILEPATH | *(empty)* | In emulation mode, SD card image (e.g. one built by `scripts/make_sdcard_image.py`) inserted in the board's card slot (`DMBOOT_RENODE_SDMMC`, set by the board config, e.g. `sysbus.sdmmc` for `stm32f746g-disco`). The board's SD host is replaced with its own model (`configs/renode/STM32F7_SDMMC.cs`, compiled by Renode when it loads the script) and the card detect pin is driven low. Writes to the card are discarded when Renode exits; empty leaves the slot empty. |
| `DMBOOT_RENODE_QSPI_IMAGE` | FILEPATH | *(empty)* | On the emulated STM32F746G-DISCO, a persistent 16 MiB N25Q128A image. A missing file is created filled with `0xFF`; an existing file must have exactly 16777216 bytes. Program/erase operations update the image. Empty gives a fresh erased chip per emulator process; machine reset preserves its contents. See [Renode QUADSPI](renode-qspi.md). |
| `DMBOOT_RENODE_LCD_CAPTURE` | FILEPATH | *(empty)* | In emulation mode, file every frame the board's LCD controller (`DMBOOT_RENODE_LCD`, set by the board config, e.g. `sysbus.ltdc` for `stm32f746g-disco`) renders is written to whenever it changes: a header line `DMLCD <width> <height> <pixel format> <endianness>` followed by the raw pixels (see `configs/renode/lcd_capture.py.in`). Empty: frames are not captured. |
| `DMBOOT_RENODE_AUDIO_CAPTURE` | FILEPATH | *(empty)* | In emulation mode, file the board's audio codec (`stm32f746g-disco`: WM8994 on I2C3, fed by SAI2) writes what it plays to, as raw stereo 16-bit little-endian samples at the codec's rate (48 kHz). Setting it loads `configs/renode/STM32F7_Audio.cs`, which adds the SAI and the codec and replaces DMA2 with a model that has circular mode and half-transfer interrupts (Renode's has neither; the SD host keeps working). Needs the audio modules from `flash.dmd`. Empty: the audio peripherals are not modelled and the codec does not respond. |
| `DMBOOT_MONITOR_ARGS` | STRING | *(empty)* | Extra arguments of `dmlog_monitor` for the `monitor` target (the ESP32-S3 adds `--halt-target esp32s3.cpu0` by itself). |
| `DMBOOT_CONSOLE_PORT` | STRING | *(empty)* | Serial port of the `console` target; empty: `DMBOOT_ESP_PORT` on the ESP32-S3, else `DMBOOT_UPLOAD_PORT` (`auto` finds the board by `DMBOOT_BOARD` / `DMBOOT_BUILD_ID`). |
| `DMBOOT_CONSOLE_BAUD` | STRING | *(empty)* | Baud rate of the `console` target; empty: 115200 on the ESP32-S3 (its USB port ignores it), else `DMBOOT_UPLOAD_BAUD`. |
| `DMBOOT_CONSOLE_TERMINAL` | STRING | *(empty)* | Terminal program of the `console` target (`minicom`, `picocom`, `screen`, `miniterm`); empty: the first one found. |

## VFS Options

These options are defined in `configs/dmvfs-cfg.cmake` and configure the virtual filesystem.

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `DMBOOT_MAX_MOUNT_POINTS` | STRING | `100` | Maximum number of VFS mount points. |
| `DMBOOT_MAX_OPEN_FILES` | STRING | `1000` | Maximum number of simultaneously open files. |

## DMOD Library Options

These options are defined in `configs/dmod-cfg.cmake` and configure the DMOD library.

### Standard Library Integration

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `DMOD_USE_STDLIB` | BOOL | `OFF` | Enable use of the C standard library. |
| `DMOD_USE_GETENV` | BOOL | `OFF` | Enable use of the `getenv` function. |
| `DMOD_USE_STDIO` | BOOL | `OFF` | Enable use of the `stdio` library. |
| `DMOD_USE_ASSERT` | BOOL | `OFF` | Enable use of the `assert` function. |
| `DMOD_USE_PTHREAD` | BOOL | `OFF` | Enable use of the `pthread` library. |
| `DMOD_USE_MMAN` | BOOL | `OFF` | Enable use of memory management functions (`mman.h`). |
| `DMOD_USE_ALIGNED_ALLOC` | BOOL | `OFF` | Enable use of aligned allocation. |
| `DMOD_USE_ALIGNED_MALLOC_MOCK` | BOOL | `OFF` | Enable aligned malloc mock when aligned allocation is not available. |
| `DMOD_USE_REALLOC` | BOOL | `OFF` | Enable use of the `realloc` function. |
| `DMOD_USE_ENVIRON` | BOOL | `OFF` | Enable use of the `environ` variable. |
| `DMOD_USE_TERMIOS` | BOOL | `OFF` | Enable use of the `termios` library. |
| `DMOD_USE_TIME_H` | BOOL | `OFF` | Enable use of the `time.h` library. |
| `DMOD_USE_FASTLZ` | BOOL | `ON` | Enable use of the FastLZ compression library. |
| `DMOD_USE_EXCEPTIONS` | BOOL | `OFF` | Enable use of C++ exceptions. |

### Built-in Implementations

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `DMOD_IMPLEMENT_PRINTF` | BOOL | `ON` | Implement `printf` inside DMOD (avoids linking the full stdio library). |
| `DMOD_IMPLEMENT_SCANF` | BOOL | `OFF` | Implement `scanf` inside DMOD. |
| `DMOD_BUILTIN_COMPRESSION_API` | BOOL | `ON` | Enable the built-in compression API. Can use a lot of flash memory; decompression-only is usually sufficient. |

### Module System Configuration

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `DMOD_MAX_MODULES` | STRING | `100` | Maximum number of modules that can be registered. |
| `DMOD_MAX_REQUIRED_MODULES` | STRING | `15` | Maximum number of required modules per module. |
| `DMOD_MODE` | STRING | `DMOD_SYSTEM` | Operating mode of the DMOD system. |
| `DMOD_EXTERNAL_REGISTRATION` | BOOL | `ON` | Enable external registration of modules (required by `dmvfs` and `dmlist` libraries). |

### System Version

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `DMOD_SYSTEM_VERSION_MAJOR` | STRING | `0` | Major version of your system. |
| `DMOD_SYSTEM_VERSION_MINOR` | STRING | `1` | Minor version of your system. |

### File System Paths

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `DMOD_DMFC_DIR` | STRING | `/flash/dmfc` | Directory for DMFC (compiled module) files on the target filesystem. |
| `DMOD_DMF_DIR` | STRING | `/flash/dmf` | Directory for DMF (module) files on the target filesystem. |
| `DMOD_REPO_DIR` | STRING | `<DMOD_DMF_DIR>` | Path to the default module repository on the target filesystem. |
| `DMOD_REPO_PATHS` | STRING | `/mnt/*/bin:/ext/bin:<DMOD_DMF_DIR>:<DMOD_DMFC_DIR>` | Colon-separated list of all module repository paths on the target filesystem. |

### Sub-library Build Options

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `DMOD_BUILD_TESTS` | BOOL | `OFF` | Enable building of DMOD library tests. |
| `DMOD_BUILD_EXAMPLES` | BOOL | `OFF` | Enable building of DMOD library examples. |
| `DMOD_BUILD_TOOLS` | BOOL | `OFF` | Enable building of DMOD tools (e.g. `todmp`). |
| `DMOD_BUILD_TEMPLATES` | BOOL | `OFF` | Enable building of DMOD module templates. |

## Usage Examples

### Minimal build with default settings

```bash
cmake -S . -B build
cmake --build build
```

### Build for a specific target

```bash
cmake -DTARGET=STM32F407G -S . -B build
cmake --build build
```

### Build using a board preset

```bash
cmake -DBOARD=stm32f746g-disco -S . -B build
cmake --build build
```

### Build for LILYGO T-Deck Pro (ESP32-S3)

```bash
cmake -DBOARD=t-deck-pro -S . -B build
cmake --build build
# Flash via the built-in USB JTAG using Espressif OpenOCD
cmake --build build --target install-firmware
```

### Build for the ESP32-S3 2.8" display board (`esp32s3-lcd28`)

Needs ESP-IDF (`IDF_PATH`: only its headers and `libxt_hal.a` are used; 5.2 and older work, the headers that 5.2 renamed are
forwarded by `lib/dmosi-freertos/config/arch/xtensa_esp32`), the `xtensa-esp-elf` toolchain and `esptool` (`pip install esptool`).
The FreeRTOS port is the one of dmosi-freertos (`lib/dmosi-freertos/portable/xtensa_esp32`): nothing is applied to the kernel.

```bash
cmake -DBOARD=esp32s3-lcd28 -DCMAKE_BUILD_TYPE=MinSizeRel -DDMBOOT_ESP_PORT=/dev/ttyACM0 -S . -B build -G Ninja
cmake --build build
cmake --build build --target selector          # the selector (second stage bootloader), built by install-firmware as well
cmake --build build --target install-firmware  # esptool: the selector at 0x0, the bank A, erases the store, resets the chip
```

The firmware has the modules. `-DDMBOOT_ESP32S3_MODULES=OFF` builds it without them. The Xtensa has no position independent
code, so dmod relocates its modules by a table (`DMOD_USE_RELDYN`, see `lib/dmod/docs/reldyn.md`) and runs them from the alias of the
RAM on the instruction bus; the packages must be built with it (the ones released before have no table and do not run). The ports of
`dmclk` and `dmgpio` for the ESP32-S3 are not in `configs/mcu/esp32s3/*/flash.dmd` until they are released.

### Build for Renode emulation

```bash
cmake -DDMBOOT_EMULATION=ON -S . -B build
cmake --build build
```

### Build with embedded startup package and custom config directory

```bash
cmake -DSTARTUP_DMP_FILE=/path/to/startup.dmp \
      -DDMBOOT_CONFIG_DIR=/path/to/configs \
      -S . -B build
cmake --build build
```

### Adjust module system limits

```bash
cmake -DDMOD_MAX_MODULES=200 \
      -DDMBOOT_MAX_MOUNT_POINTS=50 \
      -DDMBOOT_MAX_OPEN_FILES=200 \
      -S . -B build
cmake --build build
```
