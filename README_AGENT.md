# ESP32 SD Card SDMMC Example - AI Agent Documentation

## Project Overview

This is an ESP-IDF project that demonstrates SD card interfacing using the SDMMC peripheral on Espressif chips (ESP32, ESP32-S3, ESP32-P4). The project showcases:
- SD card initialization and mounting with FAT filesystem
- File operations (create, read, write, rename, delete)
- SD card information retrieval and logging
- Optional SD card formatting functionality
- Hardware pin configuration and debugging

**Project Name:** `incercare_sd` (ESP-IDF CMake project)
**Type:** Embedded Systems / IoT Firmware Example
**Target Platforms:** ESP32, ESP32-S3, ESP32-P4
**Main Framework:** ESP-IDF (Espressif IoT Development Framework)

---

## Project Structure

```
incercare_sd/
├── CMakeLists.txt                 # Root CMake configuration (minimal, delegates to IDF)
├── main/
│   ├── CMakeLists.txt            # Main component config, requires FATFS + sd_card
│   ├── Kconfig.projbuild         # Configuration menu items for ESP-IDF menuconfig
│   └── sd_card_example_main.c    # Entry point (app_main), implements all SD operations
├── components/
│   └── sd_card/
│       ├── CMakeLists.txt        # Custom component config
│       ├── sd_test_io.h          # Pin testing utility header
│       └── sd_test_io.c          # Pin testing utility implementation
├── build/                         # Build output directory (generated)
│   ├── config/
│   │   ├── sdkconfig.cmake       # Generated CMake configuration
│   │   ├── sdkconfig.h           # Generated C/C++ header with defines
│   │   └── sdkconfig.json        # JSON configuration
│   ├── esp-idf/                  # IDF component builds
│   ├── bootloader/               # Bootloader artifacts
│   └── cmake_install.cmake       # Install script
├── sdkconfig                     # Active configuration (local modifications)
├── sdkconfig.defaults            # Default configuration template
├── README.md                     # Original hardware/pin documentation
├── pytest_sdmmc_card_example.py  # Integration test with pytest-embedded
└── sdkconfig.ci                  # CI-specific configuration

```

---

## Core Components Explained

### 1. Main Application (`main/sd_card_example_main.c`)

#### Key Functions:

**`s_example_write_file(const char *path, char *data)`**
- Opens file in write mode (`"w"`)
- Writes data using `fprintf()`
- Closes file and logs status
- Returns `ESP_OK` on success, `ESP_FAIL` on failure

**`s_example_read_file(const char *path)`**
- Opens file in read mode (`"r"`)
- Reads single line using `fgets()`
- Strips newline character
- Logs and returns data

**`app_main(void)`** (Entry point)
- **Initialization Phase:**
  - Creates `esp_vfs_fat_sdmmc_mount_config_t` with:
    - `format_if_mount_failed`: Boolean (from `CONFIG_EXAMPLE_FORMAT_IF_MOUNT_FAILED`)
    - `max_files`: 5 (max open files simultaneously)
    - `allocation_unit_size`: 16 KB (FATFS cluster size)
  - Initializes SDMMC host with `SDMMC_HOST_DEFAULT()` (20 MHz frequency)
  - Configures slot with `SDMMC_SLOT_CONFIG_DEFAULT()`
  - **Power Management:** If `CONFIG_EXAMPLE_SD_PWR_CTRL_LDO_INTERNAL_IO` enabled, initializes on-chip LDO power supply

- **Bus Configuration:**
  - **4-line mode (default):** Uses CLK, CMD, D0, D1, D2, D3 (higher speed)
  - **1-line mode:** Uses CLK, CMD, D0 only (slower, more reliable with poor hardware)
  - Bus width determined by `CONFIG_EXAMPLE_SDMMC_BUS_WIDTH_4` / `CONFIG_EXAMPLE_SDMMC_BUS_WIDTH_1`

- **GPIO Configuration (if `CONFIG_SOC_SDMMC_USE_GPIO_MATRIX`):**
  - Chips like ESP32-S3 and ESP32-P4 allow arbitrary GPIO assignment
  - ESP32 has fixed pin positions via IO MUX
  - Config options: `CONFIG_EXAMPLE_PIN_CLK`, `CONFIG_EXAMPLE_PIN_CMD`, `CONFIG_EXAMPLE_PIN_D0-D3`

- **Filesystem Mount:**
  - Calls `esp_vfs_fat_sdmmc_mount("/sdcard", &host, &slot_config, &mount_config, &card)`
  - Returns device handle in `&card`
  - On failure: logs error; if `DEBUG_PIN_CONNECTIONS` enabled, diagnoses pin issues

- **Operations:**
  1. **Create & Write:** Creates `/sdcard/hello.txt` with message "Hello {CARD_NAME}!"
  2. **Rename:** Renames to `/sdcard/foo.txt` (checks if destination exists first, deletes if needed)
  3. **Read:** Opens and reads back content, logs it
  4. **Format (optional):** If `CONFIG_EXAMPLE_FORMAT_SD_CARD` enabled:
     - Calls `esp_vfs_fat_sdcard_format(mount_point, card)`
     - Verifies file is deleted after format
  5. **Additional Write:** Creates `/sdcard/nihao.txt` with "Nihao {CARD_NAME}!"
  6. **Unmount:** Calls `esp_vfs_fat_sdmmc_unmount_raw(mount_point)` at end

#### Mount Point
- Fixed location: `/sdcard` (virtual path managed by VFS layer)
- Works with POSIX functions: `fopen()`, `fprintf()`, `fgets()`, `rename()`, `unlink()`, `stat()`

---

### 2. Configuration System (`main/Kconfig.projbuild`)

All options accessed via `idf.py menuconfig` under "**SD/MMC Example Configuration**":

| Option | Type | Effect |
|--------|------|--------|
| `EXAMPLE_FORMAT_IF_MOUNT_FAILED` | Boolean | Auto-format card if mount fails |
| `EXAMPLE_FORMAT_SD_CARD` | Boolean | Enable formatting test in example flow |
| `EXAMPLE_SDMMC_BUS_WIDTH_4` / `EXAMPLE_SDMMC_BUS_WIDTH_1` | Choice | 4-line (default) or 1-line mode |
| `EXAMPLE_PIN_CMD` | Integer (GPIO#) | CMD line GPIO; defaults: 15 (ESP32), 35 (ESP32-S3), 44 (ESP32-P4) |
| `EXAMPLE_PIN_CLK` | Integer (GPIO#) | Clock line GPIO; defaults: 14 (ESP32), 36 (ESP32-S3), 43 (ESP32-P4) |
| `EXAMPLE_PIN_D0` | Integer (GPIO#) | Data line 0; defaults: 2 (ESP32), 37 (ESP32-S3), 39 (ESP32-P4) |
| `EXAMPLE_PIN_D1` to `EXAMPLE_PIN_D3` | Integer (GPIO#) | Data lines 1-3 (4-line mode only) |
| `EXAMPLE_DEBUG_PIN_CONNECTIONS` | Boolean | Enable pin diagnostics on startup |
| `EXAMPLE_ENABLE_ADC_FEATURE` | Boolean | Measure pin voltage/recovery time (ESP32 only) |
| `EXAMPLE_ADC_UNIT`, `EXAMPLE_ADC_PIN_*` | Integer | ADC configuration for voltage measurement |

**Note:** All GPIO options are conditional on `CONFIG_SOC_SDMMC_USE_GPIO_MATRIX` (ESP32 has fixed pins).

---

### 3. Pin Testing Utility (`components/sd_card/`)

**Header:** `sd_test_io.h`
- Defines `pin_configuration_t` struct with:
  - `names[]`: Pin function names (CLK, CMD, D0, D1, D2, D3)
  - `pins[]`: GPIO pin numbers
  - `adc_channels[]`: ADC channel mappings (if `CONFIG_EXAMPLE_ENABLE_ADC_FEATURE`)

**Implementation:** `sd_test_io.c`
- `check_sd_card_pins()`: Diagnostic function called when `CONFIG_EXAMPLE_DEBUG_PIN_CONNECTIONS` enabled
  - **PIN RECOVERY TIME TEST:**
    - Sets each GPIO as open-drain output
    - Pulls low, releases, measures cycles until high (tests pullup strength)
    - Tests with and without weak internal pullups
    - Reports timing data
  - **ADC VOLTAGE MEASUREMENT** (if enabled):
    - Initializes ADC with curve-fitting or line-fitting calibration
    - Measures voltage on each pin at rest
    - Reports voltage levels (diagnostic for power issues)
  - **Usage:** Helps diagnose signal integrity, weak pullups, or connection issues

---

## Hardware Pin Assignments

### ESP32 (Fixed via IO MUX)
| GPIO | Signal | Notes |
|------|--------|-------|
| GPIO14 (MTMS) | CLK | 10k pullup required |
| GPIO15 (MTDO) | CMD | 10k pullup required |
| GPIO2 | D0 | ⚠️ Bootstrap pin - don't pull low on boot |
| GPIO4 | D1 | Not used in 1-line mode |
| GPIO12 (MTDI) | D2 | ⚠️ Not used in 1-line mode |
| GPIO13 (MTCK) | D3 | Must have 10k pullup even if not connected |

### ESP32-S3 (Configurable via GPIO Matrix)
Default pins (can be changed in menuconfig):
| GPIO | Signal |
|------|--------|
| GPIO36 | CLK |
| GPIO35 | CMD |
| GPIO37 | D0 |
| GPIO38 | D1 |
| GPIO33 | D2 |
| GPIO34 | D3 |

### ESP32-P4 (Configurable via GPIO Matrix)
Default pins (high-speed UHS-I capable):
| GPIO | Signal |
|------|--------|
| GPIO43 | CLK |
| GPIO44 | CMD |
| GPIO39 | D0 |
| GPIO40 | D1 |
| GPIO41 | D2 |
| GPIO42 | D3 |

**All pins require 10k external pullup resistors.** Internal pullups are insufficient (enabled as fallback via `SDMMC_SLOT_FLAG_INTERNAL_PULLUP`).

---

## Build and Deploy

### Prerequisites
- **ESP-IDF Installed:** Minimum v4.4 (recommended v5.0+)
- **Python 3.7+** with pip
- **Toolchain:** xtensa-esp32-elf (ESP32) or riscv32-esp-elf (ESP32-C variant)

### Build Commands

**Using ESP-IDF Tools (Windows/VS Code):**
```bash
# Clean previous build
idf.py fullclean

# Configure for target (if not set)
idf.py set-target esp32    # Options: esp32, esp32s3, esp32p4

# Configure options via menuconfig
idf.py menuconfig          # Modify GPIO, format options, bus width, etc.

# Build firmware
idf.py build

# Flash to device (requires USB connection + COM port)
idf.py flash

# Monitor serial output
idf.py monitor

# Combined: build, flash, monitor
idf.py build flash monitor
```

### Binary Output
- **Firmware:** `build/incercare_sd.elf`
- **Binary:** Generated automatically in `build/`
- **Partition tables:** `build/partition_table/`

### Configuration Files
- **Active config:** `sdkconfig` (created on first menuconfig)
- **Defaults:** `sdkconfig.defaults` (template, regenerated on target change)
- **CI config:** `sdkconfig.ci` (for GitHub Actions/CI environments)

---

## Testing

### Manual Testing
1. **Insert SD card** into device slot
2. **Flash firmware:** `idf.py flash`
3. **Open serial monitor:** `idf.py monitor` (default 115200 baud)
4. **Observe output:**
   - "Initializing SD card"
   - "Using SDMMC peripheral"
   - Card info (Name, Type, Speed, Size)
   - File operations log
   - "Card unmounted" at end

### Automated Testing (pytest)
**File:** `pytest_sdmmc_card_example.py`

Uses **pytest-embedded** framework:
```bash
# Run test (requires device connected)
pytest pytest_sdmmc_card_example.py -v

# With specific marker
pytest -m esp32 pytest_sdmmc_card_example.py

# Capture mode
pytest pytest_sdmmc_card_example.py -s
```

**Test Coverage:**
- Expects "Initializing SD card" message (20 sec timeout)
- Verifies SDMMC peripheral message
- Waits for filesystem mount (60 sec timeout - allows formatting)
- Parses card info (Name, Type, Speed, Size)
- Checks file creation, write, rename, read operations
- Optionally verifies formatting (180 sec timeout)
- Confirms unmount completion

---

## Key Data Structures

### `sdmmc_card_t`
Opaque handle returned by `esp_vfs_fat_sdmmc_mount()`:
- `card->cid.name`: Card name (e.g., "SA32G")
- Used by `sdmmc_card_print_info()` to display capacity, speed, type

### `sdmmc_host_t`
```c
sdmmc_host_t host = SDMMC_HOST_DEFAULT();
// - .max_freq_khz: Clock frequency (default 20 MHz)
// - .pwr_ctrl_handle: Power supply handle (if applicable)
```

### `sdmmc_slot_config_t`
```c
sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
// - .width: Bus width (1 or 4 lines)
// - .clk, .cmd, .d0, .d1, .d2, .d3: GPIO pins
// - .flags: SDMMC_SLOT_FLAG_INTERNAL_PULLUP (enable weak pullups)
```

### `esp_vfs_fat_sdmmc_mount_config_t`
```c
esp_vfs_fat_sdmmc_mount_config_t mount_config = {
    .format_if_mount_failed = true/false,  // Auto-format on fail
    .max_files = 5,                        // Max open files
    .allocation_unit_size = 16 * 1024      // FATFS cluster size
};
```

---

## Error Handling

### Common Errors

| Message | Cause | Solution |
|---------|-------|----------|
| "Failed to mount filesystem" | FAT not recognized / corrupted | Enable `CONFIG_EXAMPLE_FORMAT_IF_MOUNT_FAILED` or format card externally |
| "Failed to initialize the card" | Hardware issue | Check GPIO pin connections, pullup resistors, cable quality |
| "Make sure SD card lines have pull-up resistors" | Weak/missing pullups | Add 10k external pullups to all signal lines |
| "file still exists" (during format) | Formatting incomplete | Wait longer, increase timeout in test |
| GPIO2/12 issues | Conflicts with bootstrap/JTAG | Avoid using D0 (GPIO2) on ESP32 if possible, use GPIO12 for D2 carefully |

### Error Recovery
- Log messages use ESP_LOGE/ESP_LOGI macros (configurable via `idf.py menuconfig` under "Logging")
- Function returns `esp_err_t` (use `esp_err_to_name(ret)` to decode)
- Pin diagnostics run automatically if `CONFIG_EXAMPLE_DEBUG_PIN_CONNECTIONS` enabled

---

## Modification Guide for AI Agents

### To Add New File Operations
1. **Create helper function** in `main/sd_card_example_main.c`:
   ```c
   static esp_err_t s_example_new_operation(const char *path, void *data) {
       // Implementation using POSIX functions
       return ESP_OK;
   }
   ```
2. **Call from `app_main()`** after existing operations
3. **Add test case** in `pytest_sdmmc_card_example.py` using `dut.expect()` matchers

### To Change Pin Assignments
1. **For ESP32-S3/P4:** Edit `Kconfig.projbuild`, modify default GPIO numbers
2. **For ESP32:** Cannot change (fixed by hardware), but can disable pins if using 1-line mode
3. **Rebuild:** `idf.py set-target <chip> && idf.py menuconfig && idf.py build`

### To Modify Bus Mode
1. Edit `Kconfig.projbuild`: change `EXAMPLE_SDMMC_BUS_WIDTH_4` default
2. Or use `idf.py menuconfig` → Select bus width
3. Code automatically adapts (checks `CONFIG_EXAMPLE_SDMMC_BUS_WIDTH_4`)

### To Enable/Disable Formatting
1. `idf.py menuconfig` → Toggle `CONFIG_EXAMPLE_FORMAT_SD_CARD`
2. Code wraps format logic in `#ifdef CONFIG_EXAMPLE_FORMAT_SD_CARD`

### To Add Custom Component
1. Create `components/my_module/` directory
2. Add `CMakeLists.txt` with `idf_component_register(SRCS ... REQUIRES ...)`
3. Add `main/CMakeLists.txt` dependency: `REQUIRES my_module`
4. Rebuild: `idf.py build`

---

## Logging and Debugging

### Serial Output Example
```
I (437) example: Initializing SD card
I (437) example: Using SDMMC peripheral
I (437) example: Mounting filesystem
I (637) example: Filesystem mounted
I (637) example: Name: SA32G
I (637) example: Type: SDHC
I (637) example: Speed: 20 MHz
I (637) example: Size: 32 GB
...
I (800) example: Card unmounted
```

### Enable/Disable Logging
`idf.py menuconfig` → "Component config" → "Log output":
- **Level:** Error, Warning, Info, Debug, Verbose
- **Tags:** Filter by component (e.g., "example", "SD_TEST")

### ADC Voltage Measurement Output (if enabled)
```
**** PIN recovery time ****

 PIN  14 CLK      123 cycles
 PIN  15 CMD      145 cycles
 ...
**** PIN recovery time with weak pullup ****
 PIN  14 CLK       89 cycles
```

---

## Dependencies

### ESP-IDF Components (automatically linked)
- **fatfs:** FAT filesystem driver
- **vfs:** Virtual filesystem layer
- **sdmmc:** SDMMC peripheral driver
- **sdio:** SDIO protocol support
- **spi_flash:** SPI flash access (bootloader)
- **esp_driver_gpio:** GPIO control
- **esp_adc:** ADC for diagnostics (optional)

### No External Libraries Required
All functionality uses ESP-IDF built-in components.

---

## Performance Notes

### Clock Frequency
- **Default:** 20 MHz (safe, compatible with most cards)
- **Range:** 400 kHz (minimum) to 40 MHz (maximum for SDMMC)
- **Modify:** `sdmmc_host.max_freq_khz` in `app_main()`
- **Trade-off:** Higher frequency = faster but requires better signal integrity

### Throughput (Approximate)
- **Read/Write:** ~5-10 MB/s at 20 MHz (depends on card speed class)
- **4-line mode:** ~4x faster than 1-line (for compatible cards)

### Memory Usage
- **FATFS allocation_unit_size:** 16 KB (cluster size) - adjust in `mount_config`
- **Max open files:** 5 (configured in `mount_config`)

---

## Common Modifications Checklist

- [ ] Change target: `idf.py set-target esp32s3`
- [ ] Adjust GPIO pins: `idf.py menuconfig` → SD/MMC Example Configuration
- [ ] Enable 1-line mode: Uncheck `EXAMPLE_SDMMC_BUS_WIDTH_4` in menuconfig
- [ ] Enable auto-format: Check `EXAMPLE_FORMAT_IF_MOUNT_FAILED`
- [ ] Add logging: Edit `EXAMPLE_MAX_CHAR_SIZE` or log format strings
- [ ] Increase clock speed: Modify `host.max_freq_khz` (careful!)
- [ ] Change mount point: Search-replace `/sdcard` with new path
- [ ] Disable formatting test: Uncheck `EXAMPLE_FORMAT_SD_CARD`
- [ ] Enable pin diagnostics: Check `EXAMPLE_DEBUG_PIN_CONNECTIONS`
- [ ] Test with ADC: Check `EXAMPLE_ENABLE_ADC_FEATURE` (ESP32 only)

---

## References

- **ESP-IDF Documentation:** https://docs.espressif.com/projects/esp-idf/
- **SDMMC Driver:** `esp-idf/components/driver/sdmmc/`
- **FATFS Integration:** `esp-idf/components/fatfs/`
- **SD Card Standards:** Physical Layer Simplified Specification (PLSS)
- **Pin Layouts:** Respective SoC datasheets

---

## Version Information

- **Project:** incercare_sd (SD Card SDMMC Example)
- **Framework:** ESP-IDF v4.4+ (tested on v5.0+)
- **Supported Targets:** ESP32, ESP32-S3, ESP32-P4
- **Last Updated:** 2024

---

## Notes for AI Agents

**Important Behaviors to Remember:**

1. **GPIO Immutability on ESP32:** Pin assignments are hardware-fixed for ESP32. Only configurable for ESP32-S3/P4.
2. **Pullup Resistors:** Always recommend external 10k pullups even though code enables internal ones.
3. **Formatting Destructive:** Any format operation will erase all SD card data.
4. **VFS Integration:** `/sdcard` is virtual - actual data stored on physical card via FATFS.
5. **Power Management:** On-chip LDO must be enabled for ultra-high-speed pins on ESP32-P4.
6. **Test Robustness:** Formatting can take 60-180 seconds - tests use extended timeouts.
7. **Newline Stripping:** File reading code explicitly removes `\n` before logging.
8. **Buffer Limits:** `EXAMPLE_MAX_CHAR_SIZE` (64 bytes) limits file content size.
9. **Single Mount:** Only one mount point active (`/sdcard`) - mounting elsewhere requires changes.
10. **Error Propagation:** Functions return `ESP_OK`/`ESP_FAIL` to caller - always check return values.

---

## Quick Start Commands

```bash
# Clone/Enter project
cd incercare_sd

# Set target (if fresh)
idf.py set-target esp32s3

# Configure
idf.py fullclean
idf.py menuconfig      # Optional: adjust GPIO, enable formatting, etc.

# Build and Flash
idf.py build
idf.py flash           # Insert SD card before this step!

# Monitor
idf.py monitor         # Watch for "Card unmounted" message

# Run tests (with pytest-embedded)
pytest pytest_sdmmc_card_example.py -v

# Modify & rebuild
# ... edit sd_card_example_main.c ...
idf.py build flash monitor
```

---

*Generated for AI Agent Documentation - Complete Project Reference*
