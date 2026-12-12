# AGENTS.md

This file provides guidance to AI coding agents working with code in this repository.

## Git workflow

**Never auto-commit or auto-push.** Only run `git commit` when the user explicitly asks for it ("commit this", "commit and push", etc.), and only run `git push` when the user explicitly asks to push. Finishing a task is *not* a request to commit; finishing a commit is *not* a request to push. When in doubt, stop and ask. This applies even when the same prompt earlier asked for a commit — every commit and every push needs its own request.

## Project Overview

ConeZ is an ESP32-S3 embedded system that powers networked LED light displays on traffic cones for fun and interesting playa events. It combines GPS positioning, LoRa radio communication, IMU sensors, and RGB LED control via user scripts (BASIC or WebAssembly) running on dedicated FreeRTOS threads.

## Build Commands

All commands run from the `firmware/` directory. The build system is PlatformIO
with pure ESP-IDF framework (`framework = espidf`). ESP-IDF is built from source
with `sdkconfig.defaults` for menuconfig overrides (LWIP_STATS, FreeRTOS tick rate,
partition table, etc.). No Arduino dependency — all hardware access uses ESP-IDF
APIs directly.

If `pio` is not on `PATH`, use the local PlatformIO virtualenv binary:

```bash
/home/ryan/.platformio/penv/bin/pio run -e conez-v0-1
```

or export it for the current shell session:

```bash
export PATH="$HOME/.platformio/penv/bin:$PATH"
```

```bash
# Build for ConeZ custom PCB (default)
pio run -e conez-v0-1

# Build for Heltec LoRa32 v3 dev board
pio run -e heltec_wifi_lora_32_V3

# Upload via USB
pio run -e conez-v0-1 --target upload

# Serial monitor
pio run -e conez-v0-1 --target monitor --monitor-speed 115200

# Upload LittleFS filesystem (scripts and data in firmware/data/)
pio run -e conez-v0-1 --target uploadfs
```

**Windows hosts** need two one-time fixes before the first build:

1. **A real `python3` on `PATH`.** `platformio.ini` evaluates a build flag via
   `!python3 -c "..."`. Windows ships a `python3.exe` App-Execution-Alias stub that
   prints *"Python was not found"* and exits `9009`, failing the build before it
   compiles anything. Copy the real interpreter alongside itself
   (`copy C:\Python\Python39\python.exe C:\Python\Python39\python3.exe`) — that
   directory already precedes `WindowsApps` on `PATH`, so `python3` then resolves
   correctly. (Disabling the alias in *Settings → App execution aliases* also works.)
2. **`intelhex` for esptool.** The bundled esptool 4.9.0 imports `intelhex` at module
   scope but the package isn't pulled into the IDF venv, so `bootloader.bin` fails with
   `ModuleNotFoundError: No module named 'intelhex'`. Install it into the interpreter
   that runs esptool: `%USERPROFILE%\.platformio\penv\.espidf-5.5.0\Scripts\python.exe -m pip install intelhex`.

Do **not** run `pio device monitor` as a background/non-interactive process. It wraps
pyserial's `miniterm`, which reads stdin to forward keystrokes to the board; backgrounded,
it swallows the terminal's input. Use a plain pyserial reader to capture serial output
non-interactively.

### Source Layout

All source files are under `firmware/src/`, organized into subdirectories:

```
src/
├── main.cpp, main.h         Entry point, setup/loop
├── board.h                   Pin definitions per board
├── config.cpp, config.h      INI config system
├── basic/                    BASIC interpreter + extensions
├── wasm/                     WASM runtime (wasm3)
├── console/                  CLI commands + printManager
├── http/                     Web server + OTA updates
├── lora/                     LoRa radio
├── sensors/                  GPS, IMU, temperature
├── led/                      LED color types + driver (CRGB/CHSV)
├── effects/                  Direct LED effects
├── cue/                      Cue timeline engine
├── psram/                    External SPI PSRAM driver
└── util/                     Utilities, shell, sun calc, LUT, load avg, DFS/PM
```

PlatformIO's `-I src/<dir>` flags in `platformio.ini` make all headers includable by basename (e.g. `#include "gps.h"`).

### ESP-IDF Build System

The project uses `framework = espidf` in `platformio.ini`, which builds ESP-IDF
from source. This gives full control over ESP-IDF configuration via `sdkconfig.defaults`.

**Key files:**
- `platformio.ini` — pinned to `espressif32@6.12.0`, `lib_compat_mode = off` (libraries declare Arduino compat but are pure C/C++)
- `sdkconfig.defaults` — ESP-IDF config overrides applied at build time
- `components/esp_littlefs/` — LittleFS filesystem component (vendored joltwallet/esp_littlefs)
- `main.cpp` — provides `app_main()` entry point (creates loopTask pinned to core 1)

**sdkconfig.defaults** currently sets:
- `CONFIG_COMPILER_OPTIMIZATION_SIZE=y` — `-Os` (IDF defaults to `-Og`)
- `CONFIG_COMPILER_STACK_CHECK_MODE_NORM=y` — stack canary overflow detection
- `CONFIG_LOG_DEFAULT_LEVEL_NONE=y` — compile out all IDF log strings from flash
- `CONFIG_BT_ENABLED=n` — Bluetooth explicitly disabled
- `CONFIG_FREERTOS_PLACE_FUNCTIONS_INTO_FLASH=y` — saves ~8KB IRAM
- `CONFIG_FREERTOS_HZ=1000` — 1ms tick for responsive preemption
- `CONFIG_ESP_INT_WDT_TIMEOUT_MS=800` — longer interrupt WDT for PSRAM SPI transfers
- `CONFIG_ESP_TASK_WDT_TIMEOUT_S=10` — longer task WDT for on-device compilation
- `CONFIG_ESP32_WIFI_DYNAMIC_RX_BUFFER_NUM=16` — halved from 32 (light MQTT/HTTP traffic)
- `CONFIG_ESP32_WIFI_DYNAMIC_TX_BUFFER_NUM=16` — halved from 32
- `CONFIG_LWIP_STATS=y` — LWIP protocol statistics (IP/TCP/UDP packet counters)
- `CONFIG_LWIP_TCP_SND_BUF_DEFAULT=2920` — halved TCP send buffer (2x MSS vs 4x)
- `CONFIG_LWIP_TCP_WND_DEFAULT=2920` — halved TCP receive window
- `CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS=y` — per-task CPU time via `ulRunTimeCounter`
- `CONFIG_FREERTOS_RUN_TIME_STATS_USING_ESP_TIMER=y` — uses esp_timer (1 MHz) as counter source
- `CONFIG_PM_ENABLE=y` — power management / DFS (dynamic frequency scaling between `cpu_min` and `cpu_max`)
- `CONFIG_PARTITION_TABLE_CUSTOM=y` — uses our `partitions.csv`
- `CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y` — **must be set explicitly.** IDF defaults to 2 MB when the flash size is unspecified (the board JSON's `8MB` does *not* propagate into `sdkconfig`). `partitions.csv` spans the full 8 MB — LittleFS at `0x410000`, `coredump` ending at `0x800000` — so a 2 MB image header leaves the filesystem and OTA slot `app1` unmapped: LittleFS fails to mount and OTA cannot write. Symptom during upload: `Warning! Flash memory size mismatch detected. Expected 8MB, found 2MB!`. (The pre-stub ROM loader can also misreport 2 MB; once esptool's stub runs it correctly reports `Embedded Flash 8MB`.)

**IMPORTANT: Kconfig changes must go in the per-environment sdkconfig files.**
PlatformIO uses `sdkconfig.<env-name>` (e.g. `sdkconfig.conez-v0-1`,
`sdkconfig.heltec_wifi_lora_32_V3`) as the primary ESP-IDF config for each build
target. `sdkconfig.defaults` only seeds a **new** config when no per-env file
exists — it does NOT override existing per-env files. When adding or changing a
Kconfig option, you must update **both** `sdkconfig.defaults` (for future fresh
builds) **and** the per-env sdkconfig files (for current builds). After editing
any sdkconfig file, run `pio run -t clean` before rebuilding — the cached config
in `.pio/build/` won't pick up changes otherwise.

Additional build flag: `-DMIB2_STATS=1` (in `platformio.ini` **and** `CMakeLists.txt`
via `target_compile_definitions(__idf_lwip PRIVATE MIB2_STATS=1)`) enables MIB2
fields in LWIP's `struct netif`. Both defines are needed — `platformio.ini` reaches
project sources while the CMake target reaches the LWIP component. Note: ESP-IDF's
`wlanif.c` never increments these counters, so actual byte counting is done via
netif function pointer wrappers in `conez_wifi.cpp` (see WiFi subsystem).

See `documentation/sdkconfig-options.txt` for a full review of available options
including items considered but deferred (IPv6, SoftAP, WPA3, CPU freq, flash mode).

**ESP-IDF component: esp_littlefs.** Provided via `components/esp_littlefs/`
(vendored from joltwallet/esp_littlefs). The CMakeLists.txt was modified to use
explicit source file lists instead of `file(GLOB)` which PlatformIO's builder
doesn't process correctly.

**Entry point:** We provide our own `extern "C" void app_main()` in `main.cpp`.
This gives us direct control over loopTask stack size, priority, and core affinity.
`app_main()` creates loopTask pinned to core 1. `setup()` initializes NVS, LittleFS,
config, PSRAM, I2C, ADC, LoRa, GPS, WiFi, and starts the shell and LED tasks.

**Name collisions to watch for:**
- `mqtt_client.h` — ESP-IDF has its own; ours is named `conez_mqtt.h`
- `task.h` — use `#include "freertos/task.h"`, never bare `#include "task.h"`
- Stricter warnings: ESP-IDF enables `-Werror=format-truncation`,
  `-Werror=misleading-indentation`, `-Werror=class-memaccess`. Use `snprintf`
  with adequately sized buffers, put statements on separate lines after `if`,
  and avoid `memset` on C++ classes.

**First build** compiles the entire ESP-IDF from source (~3-5 minutes).
Subsequent incremental builds are fast (~5-20 seconds).

**For contributors:** The build is still `pio run` — no extra setup. PlatformIO
handles the ESP-IDF toolchain installation automatically. The `sdkconfig.defaults`
file is picked up without any manual `menuconfig` step.

There are standalone test projects under `tests/` (psram_test, thread_test) — each is a separate PlatformIO project built/flashed independently from its own directory.

### Library Dependencies

External libraries in `platformio.ini` `lib_deps`:

| Library | Version | Notes |
|---------|---------|-------|
| RadioLib | ^7.6.0 | Uses `RadioLibHal` abstraction. Custom `EspHal` class in `lora/lora_hal.h` — raw GPSPI3 register access for SPI, ESP-IDF `driver/gpio.h` for GPIO, `esp_timer` for timing. |
| sunset | ^1.1.7 | Pure C++ math (`<cmath>`, `<ctime>`). Zero platform dependency. |
| Wasm3 | 0.5.0-conez | Pure C interpreter. **Local fork** in `firmware/lib/wasm3/` (overrides `lib_deps`). Fork adds `d_m3UsePsramMemory` compile-time flag to route WASM linear memory through SPI PSRAM instead of DRAM. See WASM Runtime section. |

**FastLED removed.** LED color types (`CRGB`, `CHSV`, `hsv2rgb_rainbow`, `rgb2hsv_approximate`) are now custom implementations in `led/crgb.h`/`crgb.cpp`. Hardware LED output uses a custom WS2812B RMT driver in `led/led.cpp` — 4 RMT TX channels at 10 MHz, one per strip GPIO, with a custom encoder (bytes + reset pulse) following the standard ESP-IDF 5.x encoder pattern.

**Custom base classes replacing Arduino:**
- `ConezStream` (`console/conez_stream.h/cpp`) — replaces Arduino `Stream`/`Print`. Base class for `ConezShell`, `DualStream`, `TelnetServer`.
- `compat.h` (`util/compat.h`) — `constrain()`, `map()`, `random()`, `min()`, `max()`, `PI`
- ADC wrapper (`sensors/adc.h/cpp`) — ESP-IDF oneshot ADC (`esp_adc/adc_oneshot.h` + `esp_adc/adc_cali.h`) replacing Arduino `analogRead()`/`analogReadMilliVolts()`. **WARNING: Only GPIO 1-3 (ADC1 channels 0-2) are safe for ADC reads.** GPIO 4-7 are PSRAM SPI pins and GPIO 8-10 are LoRa SPI pins — configuring these as ADC calls `gpio_config_as_analog()` which disables GPIO input/output, silently breaking SPI communication until power cycle.

### Arduino Migration — Complete

The Arduino framework was removed in v0.02.0150. `framework = espidf` only — zero
`#include <Arduino.h>` references, zero Arduino API call sites. All hardware access
uses ESP-IDF APIs directly. Key replacements:

| Arduino API | ESP-IDF Replacement |
|-------------|---------------------|
| Serial (HWCDC) | `usb_serial_jtag` driver (`conez_usb.h/cpp`) — ring buffer TX/RX, ISR-only FIFO access, cross-core safe |
| HardwareSerial (GPS) | `driver/uart.h` — `uart_param_config()`, `uart_driver_install()`, `uart_read_bytes()` |
| WiFi / MQTT / NTP | `esp_wifi` + `esp_netif` + `esp_event`, `esp_mqtt_client`, `esp_sntp` (`conez_wifi.h/cpp`) |
| WebServer | `esp_http_server` — URI handlers, own FreeRTOS task, raw binary OTA via JS `fetch()` |
| LittleFS / File | POSIX `fopen`/`fread`/`fwrite`/`stat`/`opendir` via `esp_vfs_littlefs` VFS mount |
| SPI (SPIClass) | Raw GPSPI2/GPSPI3 register access (`soc/spi_struct.h`), hardware cmd/addr phases |
| GPIO / I2C / OTA | `driver/gpio.h`, `driver/i2c_master.h`, `esp_ota_ops.h` — direct ESP-IDF drivers |
| String class | `snprintf()` + static `char` buffers |
| millis / delay | `uptime_ms()` / `uptime_us()` in `main.h`, `vTaskDelay(pdMS_TO_TICKS())` |
| Stream / Print | `ConezStream` base class (`console/conez_stream.h/cpp`) |
| FastLED (CRGB/CHSV) | Custom `crgb.h/cpp` + RMT driver in `led/led.cpp` — color types, HSV conversion, WS2812B output via 4 RMT TX channels |
| analogRead | ESP-IDF oneshot ADC + curve-fitting calibration (`sensors/adc.h/cpp`) |
| constrain / map | `compat.h` templates (`util/compat.h`) |

## Architecture

### Dual-Core Threading Model

FreeRTOS on ESP32-S3 uses **preemptive scheduling with time slicing** (`configUSE_PREEMPTION=1`, `configUSE_TIME_SLICING=1`, 1000 Hz tick). Equal-priority tasks on the same core are time-sliced at 1ms intervals. Higher-priority tasks preempt immediately.

| Task | Core | Priority | Stack | Source | Lifecycle |
|------|------|----------|-------|--------|-----------|
| loopTask | 1 | 1 | 4096 | `loop()` in `main.cpp` | Always running |
| lora | any | 1 | 6144 | `lora_task_fn` in `lora/lora.cpp` | Always running |
| ShellTask | any | 1 | 8192 | `shell_task_fun` in `main.cpp` | Always running |
| httpd | 1 | 6 | 4096 | `esp_http_server` in `http/http.cpp` | Always running |
| mqtt_task | 1 | 5 | 4096 | ESP-IDF `esp_mqtt_client` in `mqtt/conez_mqtt.cpp` | Created when MQTT connects; on a `conez/{id}/cmd/#` message it **enqueues** the command (never executes it here — ShellTask runs it via `run_commands()`→`shell.executeExternal()`) |
| mqtt_pub | 1 | 4 | 4096 | `mqtt_publisher_task` in `mqtt/conez_mqtt.cpp` | Created in `mqtt_setup()`; **the only caller of the blocking `esp_mqtt_client_publish()`** |
| ArtNet | any | 5 | 4096 | `artnet_task_fun` in `led/artnet.cpp` | Created by `artnet_start()` when enabled |
| led_render | 1 | 2 | 2048 | `led_task_fun` in `led/led.cpp` | Always running |
| BasicTask | any | 1 | 16384 | `basic_task_fun` in `basic/basic_wrapper.cpp` | Created on first script |
| WasmTask | any | 1 | 8192 | `wasm_task_fun` in `wasm/wasm_wrapper.cpp` | Always running (holds pre-allocated linear memory) |

**Core 1 tasks (pinned):**
- **loopTask** — Hardware polling: GPS parsing, sensor polling, WiFi, NTP, cue engine, load average sampling, LED heartbeat blink. All non-blocking polling, yields via `vTaskDelay(1)` each iteration. (`http_loop()` is called but is a no-op — HTTP is handled by the httpd task. LoRa RX/scan moved to the dedicated LoRa task — see below.)
- **httpd** — ESP-IDF `esp_http_server` task. Handles all HTTP requests autonomously (no polling needed). Pinned to core 1. Stack 4096 for HTML generation and OTA streaming.
- **led_render** — Pushes LED data to hardware via RMT at ~30 FPS when dirty, at least 2/sec unconditionally. Priority 2 preempts both loopTask and ShellTask.

**Floating tasks (`tskNO_AFFINITY` — scheduler places on whichever core has bandwidth):**
- **lora** — `lora_rx()` (packet RX + dispatch to beacon/dist/etc.) and `lora_scan_tick()` (scanlist channel acquisition / lock). 2 ms poll loop (RX is IRQ-flagged via `lora_rxdone`). Moved off loopTask so heavy `lora_reinit()` channel hops during scanning can't saturate core 1 and starve its idle task — that was a Task-WDT (`TG1WDT_SYS_RST`) trigger on `config set` flash-writes during fast scans. A **recursive mutex** `lora_mutex` (`lora_radio_lock()`/`lora_radio_unlock()` in `lora.h`) serializes ALL radio access — RX read+re-arm, `lora_reinit`, `lora_tx`, `lora_set_*` — and the scan state it drives (`scan.cpp`), so CLI radio/scan commands on ShellTask can't race it. This is the radio-access mutex the registration/polling phase needs; it replaced the old `lora_tx_active` flag stopgap.
- **ShellTask** — CLI input processing (`prepInput`), command execution, interactive apps (editor, game). Yields via `vTaskDelay(1)` each iteration. Blocking commands (editor, game) run here without blocking loopTask.
- **BasicTask** — BASIC interpreter. Created on first script, not at boot.
- **WasmTask** — WASM interpreter. Created at boot; persists between runs to hold pre-allocated linear memory in place. **DRAM path** (Heltec): 64KB pre-allocated at boot to prevent heap fragmentation. **PSRAM path** (ConeZ): lazy-allocated on first `.wasm` run — only a small DRAM header + 64KB in PSRAM, no boot-time cost if WASM is never used.

**Critical rules:**
- After `setup()`, only `led_render` calls `led_show_now()`. All other code writes to `leds1`-`leds4` and calls `led_show()` to set the dirty flag. During `setup()` only, `led_show_now()` may be used.
- `vTaskDelay()` calls in task loops are for CPU efficiency (avoid busy spin), not for yielding — FreeRTOS preempts at 1ms ticks regardless. Do NOT add yields inside `editor_draw()` or similar atomic screen-update functions; it would cause visible screen tearing.

### USB Serial (`usb_serial_jtag`)

**Both boards use the ESP32-S3's native USB Serial/JTAG peripheral** for console I/O via the ESP-IDF `usb_serial_jtag` driver (`conez_usb.h/cpp`). This replaced Arduino's HWCDC driver, which had a cross-core FIFO race condition.

**Architecture:** Task code writes to a FreeRTOS ring buffer (spinlock-protected, cross-core safe). **Only the ISR** reads from the ring buffer and writes to the hardware FIFO. Hardware register access is confined to a single context — any task on any core can safely write to Serial.

**API:** `usb_init()` (in `setup()`), `usb_printf()` (boot output), `usb_write()`/`usb_read()`/`usb_available()`/`usb_peek()` (used by DualStream). Ring buffer: 2048 TX, 256 RX.

**Constraints:**
1. **All output after `setup()` must go through `printfnl()`** which holds `print_mutex`. Direct writes bypass the mutex and corrupt output ordering.
2. **DualStream and TelnetServer both override `write(const uint8_t*, size_t)`** for efficient bulk writes.
3. **ESP-IDF component logging is suppressed** via `esp_log_level_set("*", ESP_LOG_NONE)` — shares the USB CDC.
4. **Interactive apps** (editor, game, top, winamp) use `setInteractive(true)` which makes `printfnl()` return immediately. The app writes directly under `getLock()`/`releaseLock()`. This includes the editor's non-ANSI line-editor fallback: anything it prints with `printfnl()` is silently dropped, so it uses its own `le_printf()`.
5. **Lock order: `print_mutex` before the PSRAM mutex, never the reverse.** `printfnl()` holds `print_mutex` while it writes the debug log ring through `psram_write()`. Code that holds the PSRAM lock must therefore not call `printfnl()` — snapshot what it needs, release the lock, then print (see `psram_print_cache_detail()`). Printing under the PSRAM lock deadlocks the console and every PSRAM user.

**Historical note:** The core-1 pinning constraint from the Arduino HWCDC era is no longer required. ShellTask, BasicTask, and WasmTask now use `tskNO_AFFINITY` — the scheduler places them on whichever core has bandwidth. Only loopTask and led_render remain pinned to core 1.

### Thread Communication

- **printManager** (`console/printManager.cpp/h`): Mutex-protected logging. All text output outside of `setup()` must go through `printfnl()`. Each message has a `source_e` tag (SOURCE_BASIC, SOURCE_WASM, SOURCE_GPS, SOURCE_LORA, etc.) for filtering. The mutex also protects shell suspend/resume (erasing and redrawing the input line around background output). Tagged debug messages are sent to three sinks (payload built once, ANSI stripped once): (1) **PSRAM ring buffer** — always active, 64 entries × 256 bytes on ConeZ PCB / 16 entries on Heltec, viewable with `log` command; (2) **file sink** — optional, opened with `log to <path>`, appends to LittleFS file; (3) **MQTT** — published to `conez/{id}/debug` when connected. The ring buffer and file sinks include SOURCE_MQTT messages (useful for debugging MQTT); the MQTT sink excludes SOURCE_MQTT to prevent feedback loops. **Two hard rules around the MQTT sink, both learned the hard way:** (1) the publish happens *after* `print_mutex` is released — `mqtt_publish()` used to be called while holding it, and since `getLock()` is that same mutex, one slow publish deadlocked the shell, every `printfnl()`, and the whole console while lwIP kept answering ping; (2) `mqtt_publish()` must stay non-blocking (it enqueues; see `documentation/mqtt.txt`) — calling the blocking `esp_mqtt_client_publish()` from a sink stalls whichever task happened to log. `SOURCE_COMMANDS_PROMPT` is a sink-only source (no console output) used to log CLI command prompts without echoing. Timestamps use decimal seconds format (`[100.123]`). `log_init()` is called in `setup()` after `psram_setup()` to allocate the ring buffer.
- **Shell** (`util/shell.cpp/h`): Command-line processor with cursor editing, history, and tab completion. Quote-aware tokenizer handles `"..."` grouping and `\"` / `\\` escapes. Commands are registered via `addCommand(name, func, fileSpec, subcommands, tabCompleteFunc, valArgs)`. See "Adding CLI Commands" section below for the complete guide.
- **Params** (`set_basic_param` / `get_basic_param`): 16-slot integer array for passing values between main loop and scripting runtimes. Accessed via `GETPARAM(id)` in BASIC or `get_param(id)`/`set_param(id,val)` in WASM.
- **Script loading** (`set_script_program`): Auto-detects `.bas` vs `.wasm` by extension, routes to the appropriate runtime's mutex-protected queue. Creates the interpreter task on first use (lazy initialization).

### Adding CLI Commands

All CLI commands live in `firmware/src/console/commands.cpp`. The shell is in `firmware/src/util/shell.h` / `shell.cpp`.

#### Step 1: Write the command function

```cpp
// Signature: int func(int argc, char **argv)
// Return 0 for success, non-zero for error.
// argv[0] is the command name, argv[1..] are arguments.
// Use printfnl(SOURCE_COMMANDS, "...", ...) for output.
int cmd_example(int argc, char **argv)
{
    if (argc < 2) {
        printfnl(SOURCE_COMMANDS, "Usage: example <arg>\n");
        return 1;
    }
    printfnl(SOURCE_COMMANDS, "Got: %s\n", argv[1]);
    return 0;
}
```

#### Step 2: Register with addCommand()

In `init_commands()` at the bottom of `commands.cpp`, call `shell.addCommand()`. Commands are inserted in alphabetical order automatically.

```cpp
void addCommand(const char *name, CommandFunction f,
                const char *fileSpec = NULL,
                const char * const *subcommands = NULL,
                TabCompleteFunc tabCompleteFunc = NULL,
                bool valArgs = false);
```

**Parameters:**

| # | Parameter | Type | Purpose | Default |
|---|---|---|---|---|
| 1 | `name` | `const char *` | Command name + optional help text after a space. The part before the first space is the command name. | required |
| 2 | `f` | function ptr | `int func(int argc, char **argv)` | required |
| 3 | `fileSpec` | `const char *` | Filename completion pattern. `NULL` = no files, `"*"` = all files, `"*.bas;*.c"` = extension filter (semicolon-separated), `"/"` = directories only. A leading `/` is auto-inserted for the user. | `NULL` |
| 4 | `subcommands` | `const char * const *` | NULL-terminated static array for first-argument completion. Ignored when `tabCompleteFunc` is set. | `NULL` |
| 5 | `tabCompleteFunc` | `TabCompleteFunc` | Callback for multi-level completion (see below). When set, handles all argument positions (subcommands param is ignored). | `NULL` |
| 6 | `valArgs` | `bool` | If true, show `<val>` indicator at word positions 2+ for commands where subcommands universally take typed values. Only used when there's no callback. | `false` |

**Registration examples:**

```cpp
// No completion — just shows <cr> after the command
shell.addCommand("reboot", cmd_reboot);

// File completion — all files
shell.addCommand("cat", listFile, "*");

// File completion — filtered by extension
shell.addCommand("compile", cmd_compile, "*.bas;*.c");

// File completion — directories only
shell.addCommand("dir", listDir, "/");

// Static subcommands — completes first arg from list
shell.addCommand("color", cmd_color, NULL, subs_color);

// Callback — multi-level typed completion
shell.addCommand("config", cmd_config, NULL, NULL, tc_config);

// Alias — same function, same completion
shell.addCommand("radio", cmd_lora, NULL, NULL, tc_lora);
```

#### Step 3: Add tab completion (if needed)

**Option A: No completion needed.** Commands with no arguments (e.g. `reboot`, `ps`, `sensors`) just register with the function pointer. TAB shows `<cr>`.

**Option B: File completion.** Set `fileSpec` (3rd arg). Use `"*"` for all files, `"*.ext1;*.ext2"` for filtered, `"/"` for directories only.

**Option C: Static subcommands.** Define a NULL-terminated `const char * const[]` array and pass as 4th arg. This only completes the first argument position.

```cpp
static const char * const subs_color[] = { "on", "off", NULL };
shell.addCommand("color"), cmd_color, NULL, subs_color);
```

**Option D: TabCompleteFunc callback.** For multi-level completion with type-specific hints. This is the most powerful option and should be used for any command with subcommands that take typed arguments.

```cpp
// Callback signature:
typedef const char * const * (*TabCompleteFunc)(
    int wordIndex,        // word being completed (1 = first arg, 2 = second, ...)
    const char **words,   // words[0..nWords-1], words[0] = command name
    int nWords            // number of complete words before cursor
);

// Return values:
//   Static array (NULL-terminated) — complete from this list
//   TAB_COMPLETE_FILES             — complete filenames from LittleFS
//   TAB_COMPLETE_VALUE             — show <val> (generic value expected)
//   TAB_COMPLETE_VALUE_STR         — show <string>
//   TAB_COMPLETE_VALUE_INT         — show <int>
//   TAB_COMPLETE_VALUE_FLOAT       — show <float>
//   TAB_COMPLETE_VALUE_HEX         — show <hex>
//   NULL                           — no completion (shows <cr>)
```

**Callback pattern** — dispatch on `wordIndex` and previously typed words:

```cpp
static const char * const * tc_example(int wordIndex, const char **words, int nWords) {
    if (wordIndex == 1) return subs_example;           // first arg: subcommand list
    if (wordIndex == 2 && nWords >= 2) {
        if (strcasecmp(words[1], "name") == 0) return TAB_COMPLETE_VALUE_STR;
        if (strcasecmp(words[1], "count") == 0) return TAB_COMPLETE_VALUE_INT;
        if (strcasecmp(words[1], "freq") == 0) return TAB_COMPLETE_VALUE_FLOAT;
        if (strcasecmp(words[1], "color") == 0) return TAB_COMPLETE_VALUE_HEX;
        if (strcasecmp(words[1], "mode") == 0) return subs_modes;  // enum-like
        if (strcasecmp(words[1], "load") == 0) return TAB_COMPLETE_FILES;
        // "status" takes no further args → return NULL → shows <cr>
    }
    return NULL;
}
```

**Existing callbacks** (in `commands.cpp`, use as reference):

| Callback | Command | Levels |
|---|---|---|
| `tc_debug` | `debug` | word 1: sources, word 2: on/off |
| `tc_config` | `config` | word 1: set/unset/reset, word 2: sections then keys, word 3: type-specific value hint (or on/off for bools) |
| `tc_cue` | `cue` | word 1: load/start/stop/status, word 2: files (load) or `<int>` (start) |
| `tc_wifi` | `wifi` | word 1: enable/disable/ssid/password, word 2: `<string>` for ssid/password |
| `tc_gpio` | `gpio` | word 1: set/out/in/read, word 2: `<int>` (pin), word 3: `<int>` (value) or up/down/none (pull) |
| `tc_lora` | `lora`/`radio` | word 1: freq/power/bw/sf/cr/mode/save/restart/send, word 2: typed hint or lora/fsk enum |
| `tc_mqtt` | `mqtt` | word 1: broker/port/enable/.../pub, word 2-3: typed hints |
| `tc_gps` | `gps` | word 1: info/set/save/restart/send, word 2: set→baud/rate/mode/nmea, restart→hot/warm/cold/factory, word 3: typed hints or constellation enum |
| `tc_led` | `led` | word 1: set/clear/count, word 2-4: typed hints per subcommand |
| `tc_psram` | `psram` | word 1: test/freq/cache, word 2: forever (test) or `<int>` (freq) |
| `tc_param` | `param` | word 1: `<int>` (index), word 2: `<int>` (value) |

#### Step 4: Add subcommand arrays

Subcommand arrays are static `const char * const[]` in `commands.cpp`, stored in `.rodata`. Define them near other `subs_*` arrays (around line 2862). They must be NULL-terminated.

```cpp
static const char * const subs_example[] = { "start", "stop", "status", NULL };
```

**Ordering rule:** Callback functions must be defined after the subcommand arrays they reference. The existing code groups all `subs_*` arrays first, then all `tc_*` callbacks, then `init_commands()`.

#### Step 5: Update help and documentation

1. **`cmd_help()` in `commands.cpp`** — add a line to the hand-maintained help display (alphabetical order)
2. **`documentation/cli-commands.txt`** — add a quick reference line and a detailed description section
3. **`AGENTS.md`** — if the command interacts with a subsystem already documented, update that section

#### Step 6: Add aliases (optional)

Aliases are just additional `addCommand` calls pointing to the same function with the same completion:

```cpp
shell.addCommand("lora", cmd_lora, NULL, NULL, tc_lora);
shell.addCommand("radio", cmd_lora, NULL, NULL, tc_lora);
```

#### Conventions and rules

- **Output:** Use `printfnl(SOURCE_COMMANDS, "...\n", ...)` for all output. Always end format strings with `\n`.
- **Paths:** Call `normalize_path(buf, sizeof(buf), argv[1])` for any filename argument — prepends `/` if missing.
- **Subcommand dispatch:** Use `strcasecmp()` for case-insensitive matching. Check `argc` before accessing `argv[N]`.
- **Integer arguments:** Use `parse_int(str)` (alias for `strtol(s, NULL, 0)`) instead of `atoi()`. This handles `0x` hex, `0` octal, and plain decimal. Defined at the top of `commands.cpp`.
- **String arguments with spaces:** The shell tokenizer handles `"..."` quoting and `\"` / `\\` escapes automatically. Commands receive clean, unquoted strings in `argv[]` — no manual reassembly needed. Don't rejoin `argv[3..]` with spaces; instead, require users to quote strings with spaces (e.g. `wifi ssid "My Network"`).
- **Config values:** Commands that change settings usually hot-apply but don't save to config. Tell users to use `config set` to persist. Exception: `config set` itself saves immediately.
- **Board guards:** Wrap hardware-specific code in `#ifdef BOARD_HAS_*` with a fallback message.
- **Stack budget:** ShellTask is 8KB. Avoid large stack arrays (>1KB). Heap-allocate instead.
- **Error return:** Return 0 for success, non-zero for errors. The shell stores the last return code.
- **Print mutex:** `printfnl()` handles locking. For direct stream writes, use `getLock()`/`releaseLock()` around the output block.
- **Help consistency:** Format subcommands in the help string to match existing commands.

### BASIC Interpreter Extensions

The BASIC interpreter (third-party, by Jerry Williams Jr, in `basic/basic.h`) is extended via callback-based hooks in `basic/basic_extensions.h`. Hardware access is abstracted through registered callback functions:

- `register_location_callback` — GPS data (origin lat/lon, current position, speed, direction)
- `register_imu_callback` — MPU6500 roll/pitch/yaw/acceleration
- `register_datetime_callback` — Date/time from GPS
- `register_sync_callback` — Event waiting (GPS PPS, timers, params)
- `register_env_callback` — Temperature, humidity, brightness

New BASIC functions are added by: (1) defining the C function that manipulates the stack (`*sp`), (2) adding a token `#define`, (3) registering it in `funhook_()` with argument count validation.

### WASM Runtime

WebAssembly interpreter via wasm3 in `wasm/`. Guarded by `INCLUDE_WASM` build flag. Loads `.wasm` binaries from LittleFS and runs them on WasmTask (`tskNO_AFFINITY`). Entry point conventions: `setup()` + `loop()` (loop runs until stopped), or `_start()` / `main()` (single-shot).

**PSRAM linear memory (`d_m3UsePsramMemory`):** On the ConeZ PCB, WASM linear memory (64KB per page) is allocated in SPI PSRAM instead of DRAM, freeing ~64KB of heap. Controlled by compile-time flag `d_m3UsePsramMemory=1` (set in `platformio.ini` for conez-v0-1 only; Heltec defaults to 0 = stock DRAM behavior). The wasm3 fork in `firmware/lib/wasm3/` intercepts all load/store operations via abstract macros (`m3MemRead`/`m3MemWrite`/`m3MemMove`/`m3MemSet` in `m3_exec.h`) that route through `m3_psram_glue.h` → `wasm_psram_glue.cpp` → `psram_read()`/`psram_write()`. The `M3MemoryHeader` stays in DRAM (small, frequently accessed); `psram_addr` field points to the PSRAM data block. Host imports use `wasm_mem_*` helpers (`wasm_mem_read`, `wasm_mem_write`, `wasm_mem_check`, `wasm_mem_read_str`, `wasm_mem_read8`, `wasm_mem_write8`, `wasm_mem_copy`, `wasm_mem_set`) declared in `wasm_internal.h` and implemented in `wasm_psram_glue.cpp` — these abstract both DRAM and PSRAM paths. When the flag is 0, all helpers compile to thin `memcpy` wrappers with zero overhead. `m3_GetMemory()` returns NULL when PSRAM is active to prevent accidental direct pointer access in host imports.

**Source files:** `wasm_wrapper.cpp/h` (state, m3_Yield, `wasm_run()`, FreeRTOS task, public API) dispatches to per-category import files via `wasm_internal.h`:

| File | Contents |
|---|---|
| `wasm_imports_led.cpp` | LED, HSV, gamma, bulk buffer, shift/rotate/reverse |
| `wasm_imports_sensors.cpp` | GPS, IMU, environment, battery/solar, sun, origin/geometry |
| `wasm_imports_datetime.cpp` | Epoch time, millis, delay, date/time accessors |
| `wasm_imports_gpio.cpp` | pin_set, pin_clear, pin_read, analog_read |
| `wasm_imports_system.cpp` | Params, should_stop, cue, event sync (wait_pps, wait_param) |
| `wasm_imports_file.cpp` | File I/O (open/close/read/write/seek/tell/exists/delete/rename) |
| `wasm_imports_io.cpp` | Print (i32/f32/i64/f64/str), LUT |
| `wasm_imports_math.cpp` | 12 float + 12 double transcendental wrappers + 3 curve functions (lerp, larp, larpf). Host imports can't be interrupted by `stop`, so any loop driven by guest values must be bounded: `larp`/`larpf` (`util/curve.cpp`) use an integer sample index capped at `LARP_MAX_SAMPLES`. |
| `wasm_format.cpp` | wasm_vformat(), wasm_vsscanf(), host_printf/snprintf/sscanf |
| `wasm_imports_string.cpp` | Low-heap allocator (DIM arrays, user malloc) + string pool (0x8000+) + 19 string host imports (`basic_str_*`). Both allocators share `alloc_take()`/`alloc_spare_slot()` (first-fit with block splitting; dead size-0 records are reused). Pointer 0 is an empty string (`str_len0()`), not memory at offset 0. Clamp counts as `n > len - start`, never `start + n > len` (overflows). |
| `wasm_imports_compression.cpp` | inflate_file, inflate_file_to_mem, inflate_mem (gzip/zlib/raw deflate) |
| `wasm_imports_deflate.cpp` | deflate_file, deflate_mem_to_file, deflate_mem (gzip compression) |
| `wasm_psram_glue.cpp` | `m3_psram_*` glue (extern C), `wasm_mem_*` host import helpers — abstracts DRAM vs PSRAM linear memory access |

Each file contains its wrapper functions and a `link_*_imports()` function that registers them. Adding a new host import is a single-file edit: add the `m3ApiRawFunction` wrapper and a `m3_LinkRawFunction` call in the same file's link function.

**Naming convention:** Host imports that are useful to C modules use short names matching libc conventions (e.g. `sinf`, `get_temp`, `led_fill`). Imports that exist only to support the BASIC-to-WASM compiler and aren't useful for C modules use a `basic_` prefix (e.g. `basic_str_alloc`, `basic_str_concat`, `basic_str_hex`).

**Host imports** (module `"env"`): LED (`led_set_pixel`, `led_fill`, `led_show`, `led_count`, `led_set_pixel_hsv`, `led_fill_hsv`, `hsv_to_rgb`, `rgb_to_hsv`, `led_gamma8`, `led_set_gamma`, `led_set_buffer`, `led_shift`, `led_rotate`, `led_reverse`), GPIO (`pin_set`, `pin_clear`, `pin_read`, `analog_read`), GPS (`get_lat`, `get_lon`, `get_alt`, `get_speed`, `get_dir`, `gps_valid`), GPS origin/geometry (`get_origin_lat`, `get_origin_lon`, `has_origin`, `origin_dist`, `origin_bearing`), IMU (`get_roll`, `get_pitch`, `get_yaw`, `get_acc_x/y/z`, `imu_valid`), environment (`get_temp`, `get_humidity`, `get_brightness`, `get_bat_voltage`, `get_solar_voltage`), sun position (`get_sunrise`, `get_sunset`, `sun_valid`, `is_daylight`), cue engine (`cue_playing`, `cue_elapsed`), date/time (`get_year`, `get_month`, `get_day`, `get_hour`, `get_minute`, `get_second`, `get_day_of_week`, `get_day_of_year`, `get_is_leap_year`, `time_valid`, `get_epoch_ms`, `millis`, `millis64`, `delay_ms`), event sync (`wait_pps`, `wait_param`), params (`get_param`, `set_param`, `should_stop`), output (`print_i32`, `print_f32`, `print_i64`, `print_f64`, `print_str`), math float (`sinf`, `cosf`, `tanf`, `asinf`, `acosf`, `atanf`, `atan2f`, `powf`, `expf`, `logf`, `log2f`, `fmodf`), math double (`sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `pow`, `exp`, `log`, `log2`, `fmod`), curve (`lerp`, `larp`, `larpf`), printf/scanf (`host_printf`, `host_snprintf`, `host_sscanf`), LUT (`lut_load`, `lut_get`, `lut_size`, `lut_set`, `lut_save`, `lut_check`), file I/O (`file_open`, `file_close`, `file_read`, `file_write`, `file_size`, `file_seek`, `file_tell`, `file_exists`, `file_delete`, `file_rename`), compression (`inflate_file`, `inflate_file_to_mem`, `inflate_mem`, `deflate_file`, `deflate_mem_to_file`, `deflate_mem`). Full reference in `documentation/wasm-api.txt`.

**Standard C library support:** The `conez_api.h` header provides `printf`/`sprintf`/`snprintf`/`sscanf` (host-imported by default, or define `CONEZ_PRINTF_INLINE` for a self-contained ~1KB inline printf), `puts`/`putchar`, memory functions (`memcpy`/`memset`/`memmove` via WASM bulk-memory instructions, `memcmp`), string functions (`strlen`, `strcmp`, `strncmp`, `strchr`), parsing (`atoi`, `atof`, `strtol`, `strtof`), `va_list` macros, `size_t`, `NULL`, `bool`/`true`/`false`, and `M_PI`. WASM-native math in both float and double (`sqrtf`/`sqrt`, `fabsf`/`fabs`, `floorf`/`floor`, `ceilf`/`ceil`, `truncf`/`trunc`, `fminf`/`fmin`, `fmaxf`/`fmax`) compile to single instructions (`fmin`/`fmax` are the WASM instructions: a NaN argument gives NaN, unlike C). Utility helpers: `clamp`, `clamp255`, `abs_i`, `abs`, `map_range`, `sin256`.

**LUT access:** WASM modules share the same LUT globals (`pLUT`, `lutSize`, `currentLUTIndex`) as BASIC. LUT functions are protected by a FreeRTOS mutex (initialized via `lutMutexInit()` in `setup()`) so they are safe to call from any task. LUT core functions are in `util/lut.h`/`lut.cpp`.

**File I/O:** WASM modules can open up to 4 files simultaneously on LittleFS. Paths must start with `/`, `..` traversal is blocked, and `/config.ini` is protected. All open file handles are automatically closed when the WASM module exits.

**Automatic yield:** The `m3_Yield()` hook fires every ~10K WASM Call opcodes, yielding to FreeRTOS and checking the stop flag. This prevents runaway modules from starving the watchdog even if they never call `delay_ms()`. Explicit `delay_ms()` calls are still recommended in loops for predictable timing.

**Authoring modules (C):** Header at `tools/wasm/conez_api.h` declares all imports and provides libc-equivalent functions. Two compilation options:

Option 1 — **c2wasm** (self-contained, no external dependencies):
```bash
cd tools/c2wasm && make          # build the compiler once
./c2wasm ../wasm/examples/rgb_cycle.c -o rgb_cycle.wasm
```
c2wasm compiles a C subset (int/float/double/void/char/short/long long and their unsigned forms, int8_t..uint64_t/size_t — 8- and 16-bit types are really 1 and 2 bytes and wrap at their width — signed/_Bool/bool, const enforcement, `inline`/`register`/`volatile`/`restrict` accepted and ignored, if/else/for/while/do/switch, full operator precedence, comma operator, ternary, multidimensional arrays with chained subscripts and compound assignment, nested/designated array initializers, fully typed pointers (pointer-to-pointer, arrays of pointers, pointer casts, comparison, arithmetic/increment with element-size scaling), address-of (a scalar whose address is taken anywhere in its file lives in linear memory, any other scalar in a WASM local/global), `static` locals, array parameters, per-call frames for local arrays/structs (recursion-safe), tag-based structs with `.`/`->` member access and initializer lists (struct-by-value locals/globals, pointer-to-struct, arrays of struct, struct fields that are arrays or nested structs — no anonymous structs, unions, typedef/enum, function pointers, struct assignment, or pass-by-value), `#include <conez_api.h>` (angle brackets = compiler-internal, no file is read; it makes the API functions and the header's constants known, `<stdbool.h>`/`<stddef.h>`/`<math.h>` give `true`/`false`, `NULL`, `M_PI`) plus `#include "user_header.h"` for real files spliced relative to the source (`#pragma once` honoured), object-like `#define`/`#undef` (a function-like macro is an error; backslash-newline works anywhere; CR LF sources are fine), `#ifdef`/`#ifndef`/`#elif`/`#else`/`#endif`/`#if` with C's 64-bit constant expressions including `?:`, `#error`/`#warning`, printf, sscanf, host_snprintf, file I/O, malloc/free/calloc/realloc imports, WASM-native sqrtf/fabsf/floorf/ceilf/truncf/fminf/fmaxf + f64 equivalents, f64 math sin/cos/tan/etc.) directly to WASM. No clang, LLVM, or SDK needed. Performs constant folding during codegen (binary arith/bitwise/shift/compare on i32/i64/f32/f64, unary minus, with 3-slot adjacency tracking so nested literal subexpressions collapse fully). Test suite: `make test` (currently 251 checks: compile + wasm-validate, each `reject_*` test's `// ERROR:` lines — the message and line it must produce — and the command line), `make test-runtime` (runs every positive test as the device does, setup() then one loop(), on JavaScript imports that reproduce the firmware's, and compares with its `// EXPECTED:` block; a test without one fails — currently 148), `make test-host` / `make test-sim` (the same tests on the firmware's own host code via `tools/fwhost` and on the simulator's `conez-wasm-run`; the EXPECTED blocks are fwhost's output, and a test that depends on the host says so in a `// HOSTS:` line), `make diff` (compiles every test with clang too and compares the output — run it after any codegen change; a snapshot taken from a wrong compiler agrees with that compiler, clang does not) and `make test-emb` (the firmware configuration of the compiler built for the desktop with ASan/UBSan: every test must give the same bytes as the standalone build, each device limit has a program at and one past it, and programs at the edge of the device's wasm3 limit are run on `tools/fwhost/fwhost-dev`). See `documentation/c2wasm.txt` for the full reference, including "Memory Layout", "Limits" and "Compiling on the device".

Option 2 — **clang** (full C, optimized output):
```bash
cd tools/wasm
clang --target=wasm32 -mbulk-memory -O2 -fno-builtin -nostdlib \
  -Wl,--no-entry -Wl,--export=setup -Wl,--export=loop \
  -Wl,--allow-undefined -Wl,-z,stack-size=256 \
  -I . -o module.wasm module.c
llvm-strip module.wasm
```
`-fno-builtin` is required: without it clang rewrites `printf("text\n")` as `puts()` (and `printf("\n")` as `putchar()`) and emits them as `env.puts`/`env.putchar` imports that no host provides, so the module fails to load.

See `tools/wasm/examples/` for sample C modules. Use `make -C tools/wasm` to build all examples and `make -C tools/wasm install` to copy them to `firmware/data/` for LittleFS upload.

**Offline compiler tools:** `tools/bas2wasm/` (BASIC→WASM, currently 174 tests + 107 runtime tests via `make test-runtime`; `make test-host` runs those on the firmware's real WASM host code built for the host by `tools/fwhost`, `make test-sim` on the simulator's via `conez-wasm-run`; `make test` in `tools/fwhost` runs clang-built C modules (printf/snprintf/sscanf, and every inline helper in `conez_api.h`) on all three hosts; supports QuickBASIC `'$INCLUDE: 'file.bi'` / `REM $INCLUDE:` file splicing) and `tools/c2wasm/` (C→WASM, currently 251 tests + 148 runtime tests via `make test-runtime`, `make test-host` / `make test-sim` like bas2wasm's, plus `make diff` against clang and `make test-emb` for the firmware configuration; `#include <conez_api.h>` is internal, `#include "file.h"` splices a real file) are self-contained compilers with no external dependencies beyond libc. Each has its own `buildnum.txt` for independent version tracking. Build each with `make` from its directory, or `make` from `tools/` to build all. Each has a `make test` target (compile-each + wasm-validate, with `reject_*` files expected to fail), a `make test-runtime` target (node-based harness that executes tests with an EXPECTED comment block and diffs the printed output — catches semantic regressions wasm-validate can't), and a `make verify` target for byte-exact baseline comparison. c2wasm itself runs clean under ASan/UBSan on all its tests and examples; for the standalone build there is no make target for that check — the steps are under "Sanitizer check" in `documentation/c2wasm.txt`, and `make test` cannot stand in for it — while the firmware configuration is always checked that way by `make test-emb`. `documentation/c2wasm-review.txt` lists the defects found by the December 2026 review (R1..R132, each with a reproduction and an OPEN / FIXED status): all are fixed: the critical and high ones, R1–R54 (known-bugs #187–#195), the medium ones, R55–R108 (#196–#201), and the low ones, R109–R132 (#202–#206). The file:line references describe the sources as reviewed, before the rewrites. Both compilers also work as embedded libraries — the simulator and firmware link them directly (no subprocess spawning) via platform abstraction headers (`bas2wasm_platform.h`, `c2wasm_platform.h`). In embedded mode, `malloc`/`fprintf`/`exit` redirect to host-provided callbacks, and shared global names are macro-prefixed (`bw_`/`cw_`) via the `#define` blocks in `bas2wasm_platform.h`/`c2wasm_platform.h` to avoid link-time collisions when both compilers coexist in the same binary. Every external name of either embedded compiler must carry its prefix (`cw_`/`c2wasm_`, `bw_`/`bas2wasm_`) — c2wasm's `make test-emb` and bas2wasm's `make test` check the embedded object with nm and fail otherwise; an unprefixed `accept` in the simulator was imported by libcrypto/libgio/libdbus in place of libc's. Both compilers include every system header in their main header (`bas2wasm.h`, `c2wasm.h`) above the platform header, and no source file includes one after it (c2wasm's `main.c` `<sys/stat.h>` is standalone-only): the wrappers compile all files as one, so the prefix macros (plain words like `need`, `stmt`, `source`, `accept`) would apply inside any header read later. **Any new non-static global added to one compiler whose name also exists in the other MUST be added to both prefix blocks** — the standalone CLIs and the firmware tolerate a missing prefix (the xtensa toolchain merges duplicate tentative definitions) but the Qt simulator links both embed libs into one binary under a strict `-fno-common` host linker and fails with `multiple definition of '<name>'`. **Build the simulator (not just firmware) after touching compiler globals** — it's the only build that catches this class of regression. Both perform codegen-time constant folding (3-slot tracking; see the compilers' docs for details). See `documentation/bas2wasm.txt` and `documentation/c2wasm.txt` for full references. **bas2wasm internals to respect:** (1) scratch WASM locals are recycled per statement — `alloc_local*()` is valid only until the current statement ends; anything that must survive across statements (FOR limit/step, SELECT selector, saved params/LOCALs) uses `alloc_local_keep()`/`free_local()`, and a recycled local is not zero; (2) string values on the compile-time type stack carry ownership in `vown[]` (`STR_STATIC` literal / `STR_TEMP` owned by the expression / `STR_VAR` borrowed from a variable) — a consumer frees temporaries with `bw_str_hold()`/`bw_str_release()`, and storing a borrowed string copies it first (`bw_str_own()`); (3) coerce a value BEFORE `vpop()` (the `coerce_*` helpers no-op on an empty type stack); (4) block closers check the control stack before popping; (5) address 0 of a module is reserved (`DATA_NULL_PAD`). `test/run_runtime.js` models the firmware's allocators (real frees, poisoning, 128/32 block records), so leaks and use-after-free fail tests — but its host imports are still separate code from the real hosts', so **run `make test-host` and `make test-sim` too after touching the compiler, the harness, or any `wasm_imports_*`/`sim_wasm_imports_*` file**: `tools/fwhost` compiles the firmware's own wasm3 fork, `wasm_wrapper.cpp`, `wasm_psram_glue.cpp` and string/FORMAT/print/file/math/system imports unchanged (ASan/UBSan, plain-RAM and PSRAM-split builds; shims in `tools/fwhost/shim/` — a new `#include` in one of those firmware files needs a shim there).

### Desktop Simulator

Qt6-based simulator in `simulator/conez/` that runs WASM programs on a Linux desktop without hardware. Provides an LED visualizer (4 channels, 30 FPS), interactive sensor sliders, and a console. Uses the same vendored wasm3 interpreter and the same 172 host imports as the firmware, so programs that work in the simulator work on hardware.

```bash
# Build (requires Qt6 Widgets, CMake >= 3.16, C++17)
cd simulator/conez && mkdir build && cd build
cmake -DCMAKE_PREFIX_PATH=/usr/lib/x86_64-linux-gnu/cmake ..
make -j$(nproc)

# Run
./conez-simulator
./conez-simulator --leds 100 --bas2wasm /path/to/bas2wasm
./conez-simulator test.bas               # run a script on startup
```

**Data directory:** `simulator/conez/data/` ships example scripts copied from `firmware/data/`. Auto-detected at startup relative to the binary; overridable with `--sandbox`. CLI commands (`dir`, `cat`, `del`, `ren`, `cp`, `mkdir`, `rmdir`, `grep`, `hexdump`, `df`) and WASM file I/O operate in this directory. Bare filenames in `run` resolve here.

**Console commands:** `?`/`help`, `artnet`, `run`, `stop`, `open`, `dir`/`ls`, `del`/`rm`, `cat`/`list`, `ren`/`mv`, `cp`, `mkdir`, `rmdir`, `grep`, `hexdump`, `df`, `clear`/`cls`, `param`, `led`, `sensors`, `time`/`date`, `uptime`, `ver`/`version`, `wasm`, `cue`, `mqtt`, `inflate`/`gunzip`, `deflate`/`gzip`. These mirror the firmware CLI; hardware-only commands (art, color, config, debug, edit, game, gpio, gps, history, load, lora, mem, ps, psram, radio, reboot, tc, top, wifi, winamp) are not available.

**Source layout:** `src/gui/` (LED strip, console, sensor panel widgets), `src/state/` (LED buffers, sensor mock, config, cue engine, MQTT client, ArtNet TX sender, ArtNet RX receiver), `src/wasm/` (runtime + 12 import files mirroring firmware), `src/worker/` (QThread for WASM, embedded compilation), `src/compiler/` (single-TU wrappers for embedded bas2wasm and c2wasm). Vendored wasm3 in `thirdparty/wasm3/source/`. Example data in `data/`.

**Threading:** Main thread runs Qt event loop and all widgets. WasmWorker QThread runs the wasm3 interpreter. Communication via Qt signals/slots with queued connections. Shared state (LedState, SensorState) is mutex-protected.

**Differences from firmware:** Sensors come from GUI sliders (not real hardware). GPIO stubs log to console. No LoRa, WiFi, or PSRAM. Cue engine plays back .cue files with full timeline support; when not playing, cue_playing/cue_elapsed fall back to sensor panel sliders. File I/O uses the data directory. DateTime uses host system clock. ArtNet TX available (opt-in via `--artnet-tx`/`--artnet` or `artnet tx enable`) — sends LED data as Art-Net UDP packets to drive real fixtures or visualizers. ArtNet RX available (opt-in via `--artnet-rx` or `artnet enable`) — receives Art-Net OpOutput packets and maps DMX data onto the simulated LED channels, matching the firmware ArtNet receiver. TX CLI under `artnet tx ...`; RX CLI at top-level `artnet ...` (matching firmware).

See `documentation/simulator.txt` for full reference.

**Keeping firmware and simulator in sync:** The simulator mirrors the firmware's WASM host imports and must be updated whenever the firmware API changes. **Exception — shared, not mirrored:** the string imports (`wasm_imports_string.cpp`) and the FORMAT/printf/snprintf/sscanf imports (`wasm_format.cpp`), plus the `wasm_mem_*` helpers they use (`wasm_psram_glue.cpp`), are the firmware's own files compiled into the simulator (`fw-wasm-shared` in `simulator/conez/CMakeLists.txt`); there is no simulator copy to update, but those three files must stay free of ESP-IDF/FreeRTOS headers and the simulator must be rebuilt after changing them. For every other import file, apply the corresponding change to the simulator:

| Firmware change | Simulator counterpart |
|---|---|
| Add/modify host import in `firmware/src/wasm/wasm_imports_*.cpp` | Update matching `simulator/conez/src/wasm/sim_wasm_imports_*.cpp` (none for string/format: shared source, just rebuild the simulator) |
| Add new import category file | Create new `sim_wasm_imports_*.cpp`, add to `CMakeLists.txt`, add `link_*_imports()` call in `sim_wasm_runtime.cpp` |
| Change `m3_LinkRawFunction` signature (type string) | Change the same signature in the simulator's link function |
| Add/change sensor field in firmware | Add field to `SensorMock` in `sensor_state.h`, add slider in `sensor_panel.cpp` |
| Update `conez_api.h` | No simulator change needed (header is for module authors, not the runtime) |
| Change wasm3 version | Re-vendor: copy `firmware/lib/wasm3/src/*.{c,h}` to `simulator/conez/thirdparty/wasm3/source/` (firmware uses a local fork, not lib_deps) |
| Add/change CLI command | Add/change in `mainwindow.cpp` `onCommand()` dispatch and corresponding `cmd*()` method |
| Add/change data files in `firmware/data/` | Copy updated files to `simulator/conez/data/` |

The general rule: if a WASM program's behavior would differ between firmware and simulator after a change, both must be updated together.

**WASM API versioning:** When adding or changing host imports, bump `CONEZ_API_VERSION` in three places: `tools/wasm/conez_api.h`, `tools/bas2wasm/bas2wasm.h`, and `tools/c2wasm/c2wasm.h`. The compilers and runtimes display this version via `*_version_string()` functions (shown by the `ver` command in firmware and simulator). This lets users verify their compiler matches the firmware's API.

### Mayhem (Cue-List Editor)

Avalonia/C# desktop application in `c_sharp/mayhem/` for authoring timeline-based lighting choreography. Users arrange effects (color gradients, FX presets, BASIC/WASM scripts, audio/video media) on a multi-channel timeline, set timing cues, and export bundled cue-lists for deployment to hardware. Projects save as `.clf` (JSON).

```bash
# Linux (Debian/Ubuntu)
sudo apt install dotnet-sdk-10.0 ffmpeg libavcodec-dev libavformat-dev \
    libswscale-dev libswresample-dev libavutil-dev
cd c_sharp/mayhem
dotnet run --project Mayhem/Mayhem.csproj

# macOS (Homebrew)
brew install dotnet ffmpeg
cd c_sharp/mayhem
dotnet run --project Mayhem/Mayhem.csproj
```

**Dependencies:** .NET 10.0 SDK, Avalonia 11.3, FFmpeg libraries (audio/video decoding via FFmpeg.AutoGen bindings). FFmpeg library paths are auto-detected from standard system locations and from the `ffmpeg` binary on PATH. Set `FFMPEG_PATH` to override if auto-detection fails.

**Source layout:** `Models/` (Project, Channel, Effect types, Cue), `ViewModels/` (MVVM), `Services/` (FFmpeg decoding, audio playback, project file I/O), `Converters/` (XAML value converters). Sample scripts in `Scripts/`.

See `c_sharp/mayhem/readme.md` for quick-start instructions.

### Build Flags

`INCLUDE_BASIC` and `INCLUDE_WASM` in `platformio.ini` build_flags control which scripting runtimes are compiled in. **Only `INCLUDE_WASM` is set by default** (both envs), together with `INCLUDE_BASIC_COMPILER` / `INCLUDE_C_COMPILER` (the embedded bas2wasm / c2wasm) — so `.bas` files normally run by being compiled to WASM, and the tiny-BASIC *interpreter* (`basic/basic.h`, `basic_extensions.h`, most of `basic_wrapper.cpp`) is not built. It bit-rots as a result (it did not compile until #144); after touching it, at least syntax-check `basic_wrapper.cpp` with `-DINCLUDE_BASIC`. Remove either flag to exclude that runtime and save flash space (~67KB for wasm3).

`INCLUDE_BASIC_COMPILER` and `INCLUDE_C_COMPILER` control the embedded bas2wasm and c2wasm compilers (on-device .bas/.c → .wasm compilation). Both are enabled by default. The `compile` CLI command compiles `.bas` files to `.wasm` on the device; optionally auto-runs the result with `compile file.bas run`.

`d_m3UsePsramMemory=1` (conez-v0-1 only) routes WASM linear memory through SPI PSRAM instead of DRAM. The wasm3 fork in `firmware/lib/wasm3/` gates all changes behind this flag. When set to 0 (default, Heltec), behavior is identical to upstream wasm3. See the WASM Runtime section for details.

**Build size (conez-v0-1, ESP32-S3, 327,680 RAM / 2,097,152 flash, both compilers):**

| Version | RAM | RAM % | Flash | Flash % |
|---------|-----|-------|-------|---------|
| v0.01.x (Arduino framework) | 225,572 | 68.8% | 1,224,281 | 58.4% |
| v0.02.x (ESP-IDF + Arduino, `-Os`) | 127,260 | 38.8% | 1,105,237 | 52.7% |
| v0.02.x (pure ESP-IDF, `-Os`) | 102,424 | 31.3% | 1,178,459 | 56.2% |

Both compilers use dynamic allocation — large arrays are heap-allocated during compilation and freed afterward, so their permanent RAM cost is minimal (bas2wasm ~4.6KB, c2wasm ~5.3KB; c2wasm's transient heap is ~54KB of tables plus source, names and code). Import tables are `const` (flash-mapped). On boards with PSRAM, bas2wasm's `data_buf` (4KB) and `data_items` (4KB) are allocated via `psram_malloc()` instead of the DRAM heap, reducing transient DRAM usage from ~26KB to ~18KB during compilation. Access goes through `bw_psram_read()`/`bw_psram_write()` (page-cache-friendly sequential patterns). Controlled by `BAS2WASM_USE_PSRAM`, auto-set in the firmware embed wrapper when `BOARD_HAS_IMPROVISED_PSRAM` or `BOARD_HAS_NATIVE_PSRAM` is defined. On boards without PSRAM (Heltec), `psram_malloc()` falls back to the system heap transparently.

**c2wasm runs on the shell's stack.** `compile x.c` calls the embedded compiler on ShellTask's 8192-byte stack (~7 KB free at entry), and a recursive-descent parser uses stack in proportion to source nesting. Three things keep it inside: small parser frames (one `CW_NOINLINE` function per statement kind, 16-byte `TypeInfo`, no token or message buffers on the stack — embedded diagnostics are queued on the heap and printed between top-level declarations), lower nesting limits in the embedded build (`CW_MAX_EXPR_DEPTH`/`CW_MAX_STMT_DEPTH`/`CW_MAX_PP_DEPTH` in `c2wasm.h`), and a real check: `cmd_compile()` sets `cw_stack_floor = pxTaskGetStackStart(NULL)` and every recursion point calls `cw_stack_tight(CW_STACK_RESERVE)`, ending the compile with an error instead of overflowing. When changing the parser: do not add large locals (arrays, `TypeInfo[]`, format buffers) to anything reachable from `parse_stmt`/`unary_lv`/`init_list`/`pp_unary`, add a `cw_stack_tight()` check to any new recursion, and re-read the frame sizes from the built ELF (`xtensa-esp32s3-elf-objdump -d firmware.elf`, the `entry a1, N` of each function) — see "Compiling on the device" in `documentation/c2wasm.txt`. The numbers there come from the ELF and a desktop model, not from a measurement on a cone.

**c2wasm module memory.** A c2wasm module's fixed memory is: 8 reserved bytes (nothing has address 0), the data section (global arrays/structs, address-taken globals, static locals, strings), one fixed frame per non-recursive function (its local arrays, structs and address-taken locals), a frame stack only if a recursive function has a frame (traps on overflow), then `_heap_ptr`. All of it must end below `CW_MEM_LIMIT` (0x7000). File-scope scalars whose address is never taken are WASM globals (indices after `_heap_ptr` and `__line`), local scalars are WASM locals. Hosts must keep finding `_heap_ptr` and `__line` by export name, not by index.

**c2wasm and wasm3's per-function limit.** wasm3 compiles each function with fixed tables: `d_m3MaxFunctionStackHeight` entries and twice as many value slots; a function that needs more fails on first call with "compiling function overran its stack height limit". The firmware sets the height to 128 with a `-D` in `platformio.ini` (wasm3's own header would give an ESP32 128 too, but only where `ESP32` is defined, which ESP-IDF builds do not — without the flag it is 64). c2wasm computes an upper bound of what each function needs (`m3_check()` in `assemble.c`) and refuses a function above `CW_M3_STACK_HEIGHT` (`c2wasm.h`), in every build, so a program that compiles also loads on a cone. **The two numbers must be equal**: `firmware/src/wasm/c2wasm_embed.c` has a `_Static_assert`, `make test-emb` compares them, and `tools/fwhost/fwhost-dev` (the desktop runner with the device's wasm3 limits) reads the flag from `platformio.ini`. If c2wasm learns to emit a new opcode, teach `m3_check()` its stack effect (an unknown opcode is an internal error, not a guess). bas2wasm has no such check; clang-built modules are not checked by anyone — run them on `fwhost-dev`.

**c2wasm `#include "file"` from an embedder.** The compiler opens `cw_include_root` + (directory of the file name it was given + the name in the directive). `cmd_compile()` passes the shell path (`/demo.c`) and sets the root to the LittleFS mount point; the simulator's `CompilerWorker` passes the bare file name and sets the root to the script's directory. Reset it to NULL after the compile.

**wasm3 function size on the device.** The firmware builds wasm3 with `d_m3MaxFunctionStackHeight` 64 (128 value slots per function; desktop builds, including `tools/fwhost` and the simulator, use 2000). A function that needs more is refused at load time — `wasm: cannot compile setup(): compiling function overran its stack height limit` — since #194; before that it overran `M3Compilation.m3Slots`. Roughly 60 int or 30 double/long long locals per function. Only a build with the device's limits shows this; the normal host tools do not.

### Board Abstraction

`board.h` defines board-specific hardware via compile-time `#ifdef`:
- `BOARD_CONEZ_V0_1` — Custom PCB, SX1268 LoRa, GPS, buzzer, 8MB aux SPI PSRAM (LY68L6400SLIT). No USB-to-UART chip; console uses ESP32-S3 native USB Serial/JTAG. UART0 used for GPS.
- `BOARD_HELTEC_LORA32_V3` — Heltec dev board, SX1262 LoRa, no GPS, no PSRAM. Has CP2102 USB-to-UART on UART0 (GPIO 43/44), but firmware uses native USB Serial/JTAG (`usb_serial_jtag` driver), not the CP2102.

Pin assignments for the ConeZ PCB are in `board.h`. LED buffer pointers and setup are in `led/led.h`/`led.cpp`; per-channel LED counts are runtime-configurable via the `[led]` config section. The board is selected via build flags in `platformio.ini`.

### Key Hardware Interfaces

- **LoRa:** RadioLib, SX1262/SX1268 via SPI (custom `EspHal` HAL in `lora/lora_hal.h` — raw GPSPI3 registers, ESP-IDF GPIO/timers, no Arduino dependency). Two modes selectable via `lora.mode` config key. **LoRa mode** (default): configurable frequency/BW/SF/CR (defaults: 431.250 MHz, SF9, 500 kHz BW). **FSK mode**: a `[fsk]` config section (`bitrate`, `freqdev`, `rxbw`, `shaping`, `whitening`, `sync` hex string, `crc`); validated end-to-end — a full 1.2 MB firmware dist OTA over GFSK at +0 dBm with **~0% loss** (1 lost chunk / ~6200, FEC-recovered). Shared params (frequency, TX power, preamble) work in both modes. CLI `lora` subcommands (`freq`, `power`, `bw`, `sf`, `cr`, `mode`) hot-apply changes without saving to config; `config set lora.*`/`fsk.*` persists but requires reboot.
  - **Cone TCXO gotcha (FSK):** `radio.beginFSK(...)` runs `modSetup`→`findChip`→`reset()`, which **wipes any prior `setTCXO()`**, and RadioLib only re-applies the TCXO when `tcxoVoltage > 0`. So `beginFSK(..., tcxoVoltage=0, ...)` leaves the TCXO **off** → no reference clock → the FSK demod is dead (preamble never detected, IRQ status stuck `0x0000`). `radio.begin()` (LoRa) dodges this via its 1.6 V default. **Always pass the real TCXO voltage (1.8) to `beginFSK`** — `lora_setup()` and `lora_reinit_phy()` both do. The tuned channel is tracked in `live_phy` (`lora_get_phy()`, and what the `lora_get_*` getters / `lora` status report) — not `config.lora_*`, which is only the configured channel. (`lora_reinit()` is `lora_phy_from_config()` + `lora_reinit_phy()`; the scanner calls `lora_reinit_phy()` with its scanlist entry as an explicit `lora_phy_t` and must never write a scanned channel into `config.*`, or a concurrent `config_save()` persists it.)
  - **FSK RX-BW default = 29.3 kHz is the lossless lever (deviation is secondary):** the narrow **19.5 kHz RX BW** was the problem — it lost ~4.6% of dist chunks at 5 kHz dev *and* still lost ~0.8 chunks/block at 4800 Hz dev, while **29.3 kHz RX BW is ~lossless at BOTH 4800 Hz and 10 kHz dev** (full 1.2 MB OTA at +0 dBm: 4 and 1 lost chunks respectively / ~6200; vs ~285 at 5 kHz/19.5). So the **RX bandwidth is the lever, not the deviation** — 19.5 kHz clips the GFSK signal + skirts + ~±2 kHz TCXO offset; 29.3 kHz passes it. The default 9.6 kHz deviation (h=4.0, a clean integer modulation index; bench-validated at the RF-equivalent 10 kHz) is kept only as a *secondary* offset-margin factor (bigger deviation → the offset is a smaller fraction → more per-cone TCXO tolerance; a sweep showed ±3 kHz ≈ 4× errors). The SX126x has no usable RX AFC (`getFrequencyError()` is LoRa-only) and none is needed; TX power +0→+15 dBm barely moved loss (not margin-limited). Master GFSK TX is clean (SDR-verified: every burst maps to a logged TX size, flat envelope — no FIFO underrun).
  - **v1 beacon format (`lora_proto.h`/`.py`, protocol doc §10):** the beacon `mode` byte is a **flags** field (bit0 = mode, bit1 = FSK whitening); the 8-byte PHY region is a **mode-keyed union** — LoRa `bw(u32)/sf/cr/sync` or FSK `bitrate/freqdev/rxbw/sync` as **u16 ÷100** (multiples of 100, so no cap → 6.5 Mbps/MHz). The cone's beacon line is **mode-aware**: FSK shows `bitrate/dev/rxbw/sync/whiten` and **omits SNR** (the SX126x has no FSK SNR — it's a stale LoRa value). FSK sync default = **0xDEAD** (matches the LoRa sync). **Whitening is default-on** (scanlist `FW` flag → `config.fsk_whitening` → `setWhitening(true, 0x01FF)`; master `setFskWhitening(0x01FF)` — seeds must match, fixed at RadioLib's `0x01FF`). Scanlist flags loop-parse after the mode char: `X`=receive-only, `W`=FSK whitening (`FW`/`FWX`). **Reconfiguration handoff:** the beacon also doubles as the master's channel-change announcement — before retuning, the master sends the new params on the OLD PHY 10× so locked cones FOLLOW (`scan_notify_beacon`→`scan_phy_eq`/`scan_apply` in `scan.cpp`; excludes `tx_power`/CR) instead of rescanning. The cone also keeps the **last-connected channel** (`last_conn`) and probes it **1-in-`LAST_CONN_EVERY`** (=3) scan steps during a rescan, so it re-finds a master that moved to a non-scanlist channel; it's **persisted to `/scanlast.txt`** (one scanlist-format line, compare-before-write, re-seeded at boot via `scan_load_last_conn`), so the re-find survives a power cycle. See protocol doc §15. **Network id filter:** the 4-byte header's network byte (`LP_HDR_NET`) is enforced — `lora_rx()` drops any packet whose id != `config.lora_network` (`[lora] network`, 0-255, default 0) before dispatch, and the master stamps its `[lora] network` into every header (`make_header`/`make_beacon`/dist chunks). Lets two ConeZ networks share one sync word without cross-talk. (The old unused `lora_ssid` config field was removed.)
- **GPS:** ATGM336H (AT6558 chipset) via UART0 (9600 baud, ESP-IDF `driver/uart.h`), parsed by inline NMEA parser (`sensors/nmea.h`/`nmea.cpp` — pure C, no Arduino dependency), with PPS pin for interrupt-driven timing (see Time System below). TX pin wired for PCAS configuration commands (`gps_send_nmea()` in `sensors/gps.cpp`). Parser handles RMC, GGA, and GSA sentences from any GNSS talker ID. Dead reckoning detection: GGA quality 6-8 rejected as non-fix; RMC mode indicator field 12 rejects E (estimated), N (not valid), S (simulator).
- **LEDs:** WS2812B on 4 GPIO pins (38/37/36/35), GRB color order. Custom `CRGB`/`CHSV` color types in `led/crgb.h/cpp` (replaced FastLED). Hardware output via ESP-IDF RMT driver — 4 TX channels at 10 MHz with a custom WS2812B encoder (bytes encoder for pixel data + copy encoder for reset pulse). Per-channel LED counts are configurable via `[led]` config section (default: 50 each). Buffers are dynamically allocated at boot. Default boot color per channel configurable via `led.color1`–`color4` (hex 0xRRGGBB, default 0x000000/off). CLI `led count <ch> <n>` hot-resizes a channel (0 to disable) without saving to config; `config set led.countN` persists but requires reboot. Because the config value can therefore exceed the allocated buffer until that reboot, runtime code must bound LED access with `led_live_count(ch)` (config count clamped to the boot allocation), never `config.led_countN` directly. Resize is mutex-protected against the render task. The render task converts RGB→GRB and transmits channels sequentially using a shared conversion buffer. All LED logic is in `led/led.cpp`/`led.h`.
- **IMU:** MPU6500 on I2C 0x68 (custom driver in `sensors/mpu6500.cpp`/`.h` using `driver/i2c_master.h` handle-based API)
- **Temp:** TMP102 on I2C 0x48 (inline driver in `sensors/sensors.cpp` — reads register 0x00 via `driver/i2c_master.h`)
- **PSRAM:** 8MB external SPI PSRAM on ConeZ PCB. See PSRAM Subsystem section below.
- **WiFi:** STA mode via `conez_wifi.h/cpp` wrapping ESP-IDF `esp_wifi`/`esp_netif`/`esp_event`. SSID/password from config system. Event-driven state tracking (`wifi_state_e`), IP acquisition via `IP_EVENT_STA_GOT_IP`. ESP-IDF does not retry a dropped STA link itself, so `wifi_loop()` (called from `loop()`) re-issues `esp_wifi_connect()` with a 2 s→30 s backoff while WiFi is wanted and the state is `WIFI_ST_DISCONNECTED`; `wifi_stop()` turns that off. CLI `wifi ssid`/`wifi psk` hot-apply (disconnect + reconnect) without saving to config; `config set wifi.*` persists but requires reboot. Byte counting via LWIP netif function pointer wrappers (`counted_linkoutput`/`counted_input` in `conez_wifi.cpp`) — installed on IP acquisition, since ESP-IDF's `wlanif.c` doesn't increment MIB2 counters. `wifi_get_byte_counts()` provides the totals.
- **HTTP/OTA:** ESP-IDF `esp_http_server` on port 80 (`http/http.cpp`). Runs in its own FreeRTOS task (pinned to core 1, stack 4096) — no polling needed. Root page shows GPS, partition info, and links to `/config`, `/dir`, `/nvs`, `/update`, `/reboot`. Config form submits URL-encoded POST body, parsed with `httpd_query_key_value()` + `url_decode()`. OTA firmware/filesystem upload at `/update` — HTML form uses JavaScript `fetch()` for raw binary POST (no multipart parsing), `type` passed as query param. Body-receive loops (`/update`, `/config` POST) must cap consecutive `HTTPD_SOCK_ERR_TIMEOUT`s (`HTTP_RECV_MAX_TIMEOUTS`, ~30 s) and fail the request — retrying forever hangs the single httpd task, with the OTA lock held, on a client that vanished mid-upload. CLI-friendly via curl:
  ```
  curl -X POST --data-binary @firmware.bin http://<ip>/update?type=firmware
  curl -X POST --data-binary @littlefs.bin http://<ip>/update?type=filesystem
  ```
  Uses ESP-IDF `esp_ota_ops.h` + `esp_partition.h`; serialized against the LoRa dist OTA via `ota_lock` (same inactive slot). **Firmware** path: `esp_ota_begin(OTA_WITH_SEQUENTIAL_WRITES)` → write → `esp_ota_end` (verifies) → `set_boot_partition`. **Filesystem** path is hardened so a bad upload can't brick the FS: (1) **length check first** — a LittleFS image must be *exactly* the partition size (block count derives from it), rejected up front while the FS is still mounted/intact; (2) `esp_vfs_littlefs_unregister()` (clears `littlefs_mounted` so config/cue/dist skip the gone FS); (3) **lazy per-sector erase** — each 4 KB sector erased just before its write, never one big up-front `esp_partition_erase_range(0, size)` that would block the httpd task for seconds → WDT; (4) **read-back MD5 verify** — re-reads the partition and compares to the streamed hash before rebooting; on mismatch it does *not* reboot (FS left unmounted, operator re-uploads). On any failure after the unmount: if no sector was erased yet the old FS is intact and is remounted (`littlefs_remount()`, never formats); otherwise it stays unmounted and the log warns to re-upload *before* rebooting, because `init_LittleFS()` mounts with `format_if_mount_failed` and would wipe `config.ini`. The handler keeps its 1 KB bounce buffer + MD5 state in a heap-`malloc`'d scratch (DRAM — passed to `httpd_req_recv`/`esp_ota_write`/`esp_partition_read+write` by address, and PSRAM here isn't memory-mapped) freed on every exit, so the httpd stack stays 4 KB. Auto-reboots on success. Progress logged via `printfnl(SOURCE_SYSTEM, ...)`.
- **MQTT:** ESP-IDF `esp_mqtt_client` in `mqtt/conez_mqtt.cpp/h`. Connects to the sewerpipe broker over WiFi with auto-reconnect (built into esp_mqtt). Publishes JSON heartbeats every 30s to `conez/{id}/status` with uptime, heap, temp, RSSI. Debug messages are forwarded to `conez/{id}/debug` by printManager (SOURCE_MQTT excluded to prevent loops). Subscribes to `conez/{id}/cmd/#` for per-cone commands. The esp_mqtt task runs on core 1 (`CONFIG_MQTT_USE_CORE_1` in sdkconfig.defaults). Config section `[mqtt]` with `broker` (default: `sewerpipe.local`), `port` (default: 1883), and `enabled` (default: on) keys. CLI: `mqtt` (status), `mqtt enable`/`disable`, `mqtt connect`/`disconnect`, `mqtt broker <host>` (hot-apply), `mqtt pub <topic> <payload>`. Debug output via `SOURCE_MQTT` (`[debug] mqtt` / `DEFAULT_DBG_MQTT`, default **off** — the broker is often absent on the bench and would spam connect-error lines). `mqtt_publish()` is thread-safe (esp_mqtt uses a recursive mutex). See `documentation/mqtt.txt` for topic hierarchy and protocol details.
- **ArtNet (receiver):** LWIP UDP socket in `led/artnet.cpp/h`. Receives Art-Net OpOutput (opcode `0x5000`) packets on UDP port 6454 and writes DMX data directly into `leds1..4`, then calls `led_show()`. Each LED channel is independently mapped to a configurable (universe, DMX start address) pair — channels mapped to the same universe are all updated from a single received packet. DMX addresses are 1-indexed (standard convention); setting `dmxN = 0` disables that channel. The task opens its socket after WiFi connects and reopens it automatically after a reconnect. Config section `[artnet]` keys: `enabled` (bool, default off), `uni1`–`uni4` (ArtNet universe per LED channel, default 0), `dmx1`–`dmx4` (DMX start address 1-512 per channel; default dmx1=1, dmx2-4=0/disabled). `artnet_setup()` is called in `main.cpp` after `mqtt_setup()` and `printManagerInit()`. CLI: `artnet` (status + channel mapping), `artnet enable`/`disable` (toggle + save config), `artnet start`/`stop` (transient), `artnet universe <ch> <n>` / `artnet dmx <ch> <addr>` (hot-apply mapping, not saved). Use `config set artnet.*` to persist mapping across reboots.
- **CLI:** ConezShell (`util/shell.cpp/h`) on DualStream — both USB Serial and Telnet (port 23) active simultaneously, all output to both. TelnetServer (`console/telnet.cpp/h`) uses BSD sockets (`lwip/sockets.h`) with non-blocking I/O, supports up to `TELNET_MAX_CLIENTS` (8) simultaneous clients with per-slot IAC state and a 30-minute idle reap, bare `\n` → `\r\n` translation on output, prompt delivery on connect, and Ctrl+D per-session disconnect. **Never use `ioctl(fd, FIONREAD, …)` on these sockets** — lwIP compiles the `FIONREAD` case out unless `LWIP_SO_RCVBUF` or `LWIP_FIONREAD_LINUXMODE` is set, and `CONFIG_LWIP_SO_RCVBUF` defaults to `n`. The call fails every time; `available()` then returns 0, `DualStream::read()` never reaches the telnet branch, and **typed input is silently discarded while output keeps working perfectly** (output uses `send()`, which never touches `ioctl`). Input readiness is determined with a non-blocking `recv(..., MSG_PEEK | MSG_DONTWAIT)` instead (`slot_pending()`), and `read()` lets the `O_NONBLOCK` `recv()` itself report "nothing pending" via `EAGAIN`. Arrow keys, Home/End/Delete, Ctrl-A/E/U, 32-entry command history (PSRAM-backed ring buffer on ConeZ PCB, single-entry DRAM fallback on Heltec). ANSI color output on by default, toggleable at runtime via `color on`/`color off` CLI command (`setAnsiEnabled()`/`getAnsiEnabled()` in `printManager.h`). Commands requiring ANSI (art, clear, game, winamp) error out when color is off; editor falls back to a line-based mode. File commands auto-normalize paths (prepend `/` if missing) via `normalize_path()` in `main.h`. Full-screen text editor (`console/editor.cpp/h`) for on-device script editing, with line-editor fallback when ANSI is disabled. Limits: 512 lines × 255 chars; a file exceeding either opens read-only (`load_truncated` / `load_longline`) so a save can't drop the tail or split a line. Any editing op must call `ed_sync_cursor()` first (input arrives in batches, so `cy`/`cx` can be stale), and anything that loops over matches must be bounded — `editor_find_next()` wraps, so "repeat until no match" never ends when the replacement contains the search text (`editor_replace_all()` does one pass). See `documentation/cli-commands.txt` for the full command reference.

### Time System

Unified time API in `sensors/gps.h`/`gps.cpp` provides millisecond-precision epoch time across all board types. Consumers call `get_epoch_ms()` regardless of source.

**Tiered sources (higher priority wins):**
- **GPS + PPS** (time_source=2, ~1us accuracy) — ConeZ PCB only. PPS rising edge triggers `IRAM_ATTR` ISR that captures `millis()`. NMEA sentence (arriving ~100-200ms later) provides absolute time for the preceding edge. Epoch stored under `portMUX_TYPE` spinlock (64-bit not atomic on 32-bit Xtensa).
- **NTP** (time_source=1, ~10-50ms accuracy) — Any board with WiFi. Uses ESP-IDF `esp_sntp` directly (`esp_sntp_setoperatingmode`/`esp_sntp_setservername`/`esp_sntp_init`). Auto-initializes in `ntp_loop()` when WiFi connects (no need to call `ntp_setup()` from WiFi commands). Re-syncs periodically (`config.ntp_interval`, default 3600s). NTP server configurable via `[system] ntp_server` config key. Only `ntp_sync_cb()` promotes `time_source` to 1 — `ntp_loop()` updates epoch from `gettimeofday()` but does not change `time_source` (the RTC survives soft resets and would falsely indicate NTP).
- **Compile-time** (time_source=0) — Fallback seeded from `BUILD_EPOCH_S` (UTC epoch at build time, computed by PlatformIO) at boot via `time_seed_compile()`. Provides approximate time (~seconds drift per day) when no GPS or NTP is available. `get_time_valid()` returns true, `get_epoch_ms()` returns a reasonable value. Automatically overridden when NTP or GPS connects.

**GPS staleness fallback:** If PPS stops arriving for >10 seconds (GPS loss), `ntp_loop()` downgrades `time_source` to 0, allowing NTP to take over if WiFi is available. Compile-time seed remains valid as a last resort.

**API:** `get_epoch_ms()` (ms since Unix epoch), `get_time_valid()` (any source active), `get_time_source()` (0/1/2), `get_pps_flag()` (ISR edge flag, clear-on-read), `time_seed_compile()`, `ntp_setup()`, `ntp_loop()`.

**Thread safety:** `epoch_at_pps` + `millis_at_pps` protected by `portMUX_TYPE` spinlock. `pps_edge_flag` also uses spinlock for atomic read-then-clear. 32-bit `pps_millis`/`pps_count` use `volatile` only (aligned 32-bit atomic on Xtensa).

### PSRAM Subsystem

Unified memory API in `psram/psram.h`/`psram.cpp` that works across all board configurations. Callers use `psram_malloc()`/`psram_free()`/`psram_read()`/`psram_write()` without `#ifdefs` — the implementation adapts to the hardware at compile time.

**Board configurations (compile-time, via `board.h` defines):**

| Define | Board | Behavior |
|---|---|---|
| `BOARD_HAS_IMPROVISED_PSRAM` | ConeZ PCB v0.1 | External LY68L6400SLIT 8MB SPI PSRAM on GPIO 5/4/6/7 (CE/MISO/SCK/MOSI, FSPI bus). Accessed via SPI commands, not memory-mapped. |
| `BOARD_HAS_NATIVE_PSRAM` | Future boards | ESP-IDF memory-mapped PSRAM. Wraps `ps_malloc()`/`free()`. Addresses are real pointers. |
| Neither | Heltec LoRa32 V3 | All allocations silently fall back to the system heap (`malloc`/`free`). |

**Address types — `IS_ADDRESS_MAPPED(addr)`:** Returns true if the address is CPU-dereferenceable (>= `0x3C000000` — internal SRAM, native PSRAM, flash cache, heap). Returns false for improvised SPI-PSRAM virtual addresses (`0x10000000`–`0x107FFFFF`) which must go through `psram_read()`/`psram_write()`. All `psram_*` functions accept either address type and pick the fast path (direct memcpy) vs SPI path automatically.

**Allocator:** `psram_malloc(size)` returns a `uint32_t` address (not a pointer), or 0 on failure (like standard `malloc` returning NULL). All allocations are 4-byte aligned. The allocator uses a **fixed-size block table** in internal SRAM — `PSRAM_ALLOC_ENTRIES` slots (default 128), each 12 bytes. Each allocation or free-space region consumes one slot. When the table is full or PSRAM is unavailable, `psram_malloc()` transparently falls back to the system heap. Fallback allocations are tracked in a separate table (same size) so `psram_free()` and `psram_free_all()` can release them; if that table is full too the allocation **fails** rather than returning an untracked pointer. Consequently every address handed out is tracked, and `psram_free()` of an address in neither table is a no-op (it was already freed) — it must never be passed to `free()` directly, in any of the three builds (improvised / native / stub). `psram_free(0)` is a safe no-op. `psram_free_all()` releases everything — PSRAM allocations, cache contents, and fallback heap allocations.

**Read/write:** Typed accessors (`psram_read8`/`16`/`32`/`64`, `psram_write8`/`16`/`32`/`64`) and bulk (`psram_read`, `psram_write`). On improvised PSRAM, bulk transfers are chunked to respect the chip's 8µs tCEM limit and routed through the DRAM page cache. Bounds-checked against `BOARD_PSRAM_SIZE`. Memory operations (`psram_memset`, `psram_memcpy`, `psram_memcmp`) accept mixed address types.

**DRAM page cache:** Write-back LRU cache for improvised SPI PSRAM (no-op on native/stubs). Default 64 pages × 512 bytes = ~32KB DRAM. Configurable at compile time via `PSRAM_CACHE_PAGES` and `PSRAM_CACHE_PAGE_SIZE`. Set `PSRAM_CACHE_PAGES` to 0 to disable.

**Bus recovery:** `psram_bus_recovery()` handles the case where a soft reset (reflash) interrupts a SPI transaction mid-flight, leaving the PSRAM state machine stuck. It de-asserts CE#, then clocks out 8 dummy bytes to flush any partial command the chip was waiting on. `psram_setup()` retries init up to 3 times with bus recovery + reset between attempts. If the chip remains stuck (MF=0x00), a full power cycle (unplug USB) is required.

**Thread safety:** All public functions are protected by a recursive FreeRTOS mutex. Safe to call from any task. The memory test (`psram_test`) runs without the mutex and requires exclusive access — refuses to run if any allocations exist.

**CLI:** `psram` shows status (size, used/free, contiguous, alloc slots used/max, cache hit rate, SPI clock) plus a 64-character allocation map (`-` free, `+` partial, `*` full) and a cache page map (`-` empty, `C` clean, `D` dirty), both ANSI colored. `psram cache` shows detailed per-page metadata (address, dirty status, LRU age) and hit/miss stats. `psram test` runs a full memory test with throughput benchmark. It needs the whole chip: `cmd_psram` frees the log ring, shell history and the WASM linear-memory prealloc (`wasm_prealloc_release()`, refused while a script runs) and re-creates them after; `psram_test()` refuses if anything is still allocated and sets `psram_test_active`, which routes new `psram_malloc()` calls to the system heap until it finishes. `psram test forever` loops until error or keypress. `psram freq <MHz>` changes SPI clock at runtime (5–80 MHz) for benchmarking. `mem` also includes a PSRAM summary.

**WARNING — ADC/SPI pin conflict:** PSRAM uses GPIO 4-7 for SPI (CE/MISO/SCK/MOSI). LoRa uses GPIO 8-10. The ESP-IDF ADC driver's `adc_oneshot_config_channel()` calls `gpio_config_as_analog()` which permanently disables GPIO input/output on the pin, silently breaking SPI communication. **Never configure ADC on GPIO 4-10.** Only GPIO 1-3 (ADC1 channels 0-2) are safe for ADC reads. The `adc_setup()` function in `sensors/adc.cpp` only initializes these safe channels.

**Hardware details (ConeZ PCB):** LY68L6400SLIT (Lyontek), 64Mbit/8MB, 23-bit address, SPI-only wiring (no quad), FSPI bus (SPI2) on GPIO 5/4/6/7 (CE/MISO/SCK/MOSI). These are **GPIO matrix** routed (not IOMUX), so the documented reliable max is 26 MHz; IOMUX pins (GPIO 10–13) would allow 80 MHz. Default boot clock: 40 MHz (APB/2). Read command auto-selects: slow read `0x03` (no wait, max 33 MHz) vs fast read `0x0B` (8 wait cycles, max 133 MHz). 8µs tCEM max per CE# assertion — driver chunks transfers to stay within budget. 1KB page size. Datasheet: `hardware/datasheets/LY68L6400SLIT.pdf`.

**SPI driver architecture:** The PSRAM driver uses **raw GPSPI2 (SPI2/FSPI) register access** — no ESP-IDF SPI master driver. All SPI operations go through `soc/spi_struct.h` register writes. Key components in `psram.cpp`:

- `spi2_init()` — enables SPI2 peripheral clock gate, configures mode 0 / MSB-first, routes pins via GPIO matrix (`esp_rom_gpio_connect_out_signal/in_signal`)
- `spi_freq_to_clkdiv()` — computes ESP32-S3 clock divider register value (4-bit `clkdiv_pre` × 6-bit `clkcnt_n`)
- `spi2_transfer()` — single-byte SPI with `spi2_set_bitlen` caching and `spi2_phases_dirty` cleanup
- **Hardware command/address/dummy phases** — the SPI peripheral sends cmd+addr+dummy from dedicated registers (`user.usr_command`, `addr`, `user1.usr_dummy_cyclelen`), keeping the 64-byte FIFO exclusively for data. Data is copied directly between the caller's buffer and `data_buf[]` via `uint32_t*` word access (memcpy fallback for unaligned buffers). This eliminates all intermediate buffer copies.

**tCEM chunking:** The LY68L6400 has an 8µs max CE# assertion time. The driver computes `psram_read_chunk` and `psram_write_chunk` based on frequency, accounting for command/address overhead, and caps at 64 bytes (FIFO capacity). At 80 MHz, the data chunk is capped at 64 bytes even though tCEM would allow 76, because cmd/addr are handled outside the FIFO. This is actually more tCEM-safe than the previous approach, which split 80-byte combined buffers across two FIFO loads with a CPU gap between them.

**Runtime SPI clock changes (`psram freq`):** `psram_change_freq()` writes the SPI2 clock register directly via `GPSPI2.clock.val`, computes the divider with `spi_freq_to_clkdiv()`, invalidates the bitlen cache, and is safe under `psram_mutex`.

**SPI migration performance analysis.** Four strategies were benchmarked during the Arduino SPI → raw register migration. All numbers from `psram test` on ConeZ PCB v0.1 (8MB LY68L6400SLIT):

| Strategy | 40 MHz Write | 40 MHz Read | 80 MHz Write | 80 MHz Read | Notes |
|---|---|---|---|---|---|
| Arduino `SPIClass` (baseline) | 2,800 | 2,216 | 4,534 | 3,327 | Arduino NL (no-lock) variant with `_inTransaction=true` |
| 1. Raw registers + combined buffer | 2,150 | 1,608 | 3,252 | 2,254 | cmd+addr+data in one tx[] array, byte-by-byte FIFO packing |
| 2. + memcpy packing + bitlen cache | 2,334 | 1,828 | 3,670 | 2,662 | `memcpy` to `uint32_t buf[16]` for FIFO pack/unpack; skip `cmd.update` when `ms_dlen` unchanged |
| 3. + direct `uint32_t*` FIFO access | 2,395 | 1,922 | 3,837 | 2,852 | Aligned buffers bypass intermediate buf[16]; `__attribute__((aligned(4)))` on stack arrays |
| **4. Hardware cmd/addr phases (final)** | **2,407** | **1,999** | **4,214** | **3,338** | SPI peripheral handles cmd+addr+dummy from registers; FIFO is data-only; zero intermediate buffers |

Key lessons: (a) ESP32-S3 requires `cmd.update` before `cmd.usr` whenever `ms_dlen` changes — removing it causes PSRAM to return MF=0x00 KGD=0x00 even on fresh power-up. (b) `clk_gate.clk_en/mst_clk_active/mst_clk_sel` must be enabled before any SPI operation — ESP32-S3 specific, not needed on ESP32. (c) The biggest win came from eliminating intermediate buffer copies via hardware phases, not from micro-optimizing the FIFO packing loop. (d) At 80 MHz, hardware phases actually fix a tCEM compliance issue — the old two-FIFO-load approach pushed CE# time slightly past 8µs.

**Throughput benchmarks (ConeZ PCB v0.1, 8MB, `psram test`, hardware SPI phases):**

| Actual SPI Clock | Read KB/s | Write KB/s | Notes |
|---|---|---|---|
| 40.00 MHz | 1,999 | 2,407 | Default boot clock (APB/2) |
| 80.00 MHz | 3,338 | 4,214 | APB/1 — requires IOMUX pins for reliability |

### Configuration

INI-style config file (`/config.ini`) on LittleFS, loaded at boot. Descriptor-table-driven: `cfg_table[]` in `config.cpp` maps `{section, key, type, offset}` to `conez_config_t` struct fields. Covers WiFi, GPS origin, LoRa radio params (both LoRa and FSK modes), MQTT broker, NTP server, timezone, LED counts and default colors, ArtNet receiver mapping, debug defaults, callsign, and startup script. CLI commands: `config`, `config get`, `config set`, `config unset`, `config reset`. **Saved vs. running:** `config` is the RUNNING struct, which hot-apply commands (`wifi ssid`, `mqtt broker`, `led count`, `lora freq`, `cpu`…) write to directly; `config_save()` serializes a separate `config_saved` copy that only `config_set_field`/`config_set_default_field` (INI load, `config set`/`unset`, web form), `config_reset` and `config_persist()` update — so a temporary value is never persisted by an unrelated save. Code that sets `config.X` itself and wants it saved must call `config_persist(&config.X, sizeof(config.X))` before `config_save()`. `config`/`config get` and the web form show the saved copy (the CLI flags a differing running value). See `documentation/config.txt` for full reference.

### Filesystem

LittleFS on 4MB flash partition. Stores BASIC scripts (`.bas`), WASM modules (`.wasm`), C source (`.c`), LUT data files (`LUT_N.csv`), binary cue files (`.cue`), and optionally `/config.ini`. At boot, `script_autoexec()` searches for `/startup.bas`, `/startup.c`, `/startup.wasm` in order (only candidates whose runtime/compiler is compiled in). A `.c` file is compiled to `.wasm` then run. Setting `system.startup_script` in config overrides auto-detection.

### Versioning

All components use the format **`MAJOR.MINOR.BUILD`** with 2-digit minor and 4-digit build number: `0.02.0001`. The format string is `"%d.%02d.%04d"`. Each component has its own `buildnum.txt` that auto-increments on build.

**Firmware version history:**
- **v0.01.x** — Arduino framework (pre-compiled SDK)
- **v0.02.0001–v0.02.0149** — ESP-IDF + Arduino component (SDK built from source, `sdkconfig.defaults`)
- **v0.02.0150+** — Pure ESP-IDF, no Arduino component. All hardware access via ESP-IDF APIs.


| Component | Version defines | buildnum.txt location |
|---|---|---|
| Firmware | `custom_prog_version` in `platformio.ini` | `firmware/buildnum.txt` |
| Simulator | `VERSION_MAJOR`/`VERSION_MINOR` in `CMakeLists.txt` | `simulator/conez/buildnum.txt` |
| bas2wasm | `BAS2WASM_VERSION_MAJOR`/`_MINOR` in `bas2wasm.h` | `tools/bas2wasm/buildnum.txt` |
| c2wasm | `C2WASM_VERSION_MAJOR`/`_MINOR` in `c2wasm.h` | `tools/c2wasm/buildnum.txt` |
| sewerpipe | `SEWERPIPE_VERSION_MAJOR`/`_MINOR` in `sewerpipe.h` | `tools/sewerpipe/buildnum.txt` |

Firmware versioning uses `patch_firmware_ver.py` post-build to embed version/timestamp into the firmware binary. Configured via `custom_prog_*` fields in `platformio.ini`.

### Cue System

Epoch-time-synced LED cueing engine for music-synchronized light shows across geographically distributed cones. Uses `get_epoch_ms()` for timing — works with GPS+PPS (sub-ms sync between cones) or NTP fallback (adequate for single-cone or loose-sync shows). Binary `.cue` files on LittleFS contain a sorted timeline of cue entries (fill, blackout, stop, effect) that the engine walks during playback. Each cue supports group targeting (per-cone, per-group, bitmask) and spatial delay modes (radial ripple, directional waves) computed from GPS position.

**Firmware files:** `cue/cue.h`, `cue/cue.cpp`. Initialized via `cue_setup()` in `setup()`, ticked via `cue_loop()` in the main loop.

**Binary format:** 64-byte header (magic `0x43554530`, version, num_cues, record_size) followed by 64-byte cue entries sorted by start_ms. See `cue_header` and `cue_entry` structs in `cue/cue.h`.

**CLI commands:** `cue load <path>`, `cue start [ms]`, `cue stop`, `cue status`.

**Authoring tool:** `tools/cuetool.py` compiles human-editable YAML show descriptions into binary `.cue` files. Also supports dumping `.cue` files back to readable text. Requires PyYAML. See `tools/example_show.yaml` for the input format.

```bash
python3 tools/cuetool.py build tools/example_show.yaml -o firmware/data/show.cue
python3 tools/cuetool.py dump firmware/data/show.cue
```

### Sewerpipe (MQTT Broker)

Lightweight MQTT 3.1.1 broker in `tools/sewerpipe/` for coordinating cues and commands across cones over local WiFi. Runs on a laptop or Pi as the show coordinator — cones connect as MQTT clients. Single-threaded `poll()` event loop, POSIX only (Linux/macOS).

**Capabilities:** QoS 0 + QoS 1, retained messages, topic wildcards (`+` single-level, `#` multi-level), `$`-prefix topic filtering, duplicate client ID takeover, keep-alive timeout enforcement. **Not supported:** TLS, auth, will messages, persistent sessions, QoS 2, `$SYS` topics.

**The master node does not run sewerpipe — it runs Mosquitto.** Cones only require *a* MQTT 3.1.1 broker reachable at `sewerpipe.local:1883`; sewerpipe and Mosquitto are interchangeable from their point of view. Mosquitto 2.x needs three non-default settings, all documented in `documentation/mqtt.txt`: a `listener 1883 0.0.0.0` (it otherwise binds localhost-only), `allow_anonymous true` (the firmware connects anonymously by default; it *can* do username/password auth via `mqtt.username`/`mqtt.password`, but no cone sets them out of the box, so an auth-requiring broker rejects the fleet until each cone is provisioned), and a second `listener 9001` with `protocol websockets` for browser dashboards. **Every cone also needs a unique `system.cone_id`** — client id *and* topics derive from it, `DEFAULT_CONE_ID` is 0, and a colliding fleet evicts itself from the broker in a reconnect storm (which is what exposed the blocking-publish hang that froze `loopTask` on every cone). A `sewerpipe-alias.service` systemd unit publishes the `sewerpipe.local` mDNS name, since the Pi's hostname is `raspberrypi` and the firmware hardcodes `DEFAULT_MQTT_BROKER "sewerpipe.local"`. Net effect: **the broker ships open (anonymous, no TLS); `cmd/#` topics are the full device CLI, so on anything but a controlled show LAN, enable auth — provision every cone first, then require it broker-side (order + steps in `documentation/mqtt.txt`).**

```bash
# Build
cd tools/sewerpipe && make

# Run
./sewerpipe -v -p 1883

# Run tests (requires Python 3)
make test
```

**CLI:** `sewerpipe [-p port] [-d] [-v] [-h]`. Default port 1883. `-d` forks to background (binds first so errors are visible). `-v` enables verbose per-packet logging.

**Source files:** `sewerpipe.h` (types, constants), `mqtt.c` (packet parsing/serialization), `broker.c` (client lifecycle, subscriptions, routing, retained store, QoS 1 inflight), `main.c` (event loop, CLI, signal handling). Tests in `test/` — 5 integration tests using raw MQTT packets via Python.

**Limits:** 128 clients, 32 subscriptions/client, 256 retained messages, 16 inflight QoS 1 messages/client, 64KB receive buffer/client. See `documentation/sewerpipe.txt` for broker protocol details and `documentation/mqtt.txt` for the ConeZ topic hierarchy.

### LoRa Master Node (`lora-master/`)

Python LoRa master node that runs on a Raspberry Pi (SX1262/SX1268 via the bundled `LoRaRF` driver). It is the downstream broadcaster for over-the-air distribution of time beacons, manifests, scripts/data files, and firmware images to ConeZ cones in the field. The **v1 protocol** (`documentation/lora-protocol.txt`) is being built in phases (`documentation/lora-v1-implementation-plan.txt`): v1 framing + beacon (Phase 1), scanlist + channel lock (Phase 2 — tiered round-robin with an exhaustive fallback sweep, streamed open-per-step from LittleFS, RX-only-channel aware, plus `lora on/off`, `firmware/src/lora/scan.cpp`), and `dist` file distribution (Phase 3 core — eventual-consistency carousel, `firmware/src/lora/dist.cpp`; Phase 4 — per-block deflate; Phase 5 — per-block systematic Reed-Solomon FEC, `firmware/src/lora/rs.c` ↔ `lora-master/reed_solomon.py`; Phase 6 — firmware OTA: firmware is a dist entry streamed to the inactive OTA partition, product/version-matched, downgrade-protected, `esp_ota_set_boot_partition`+reboot — **requires `CONFIG_SPI_FLASH_AUTO_SUSPEND`**, see below) are implemented; cues and the registration/polling control plane are still to come.

**Components:**
- `conez-master.py` — emits the **v1 BEACON** every 10 s; **broadcasts the manifest on its own timer** (`[dist] manifest_interval`, default 60 s — a freshly-built/reloaded manifest is sent promptly regardless), and runs a **WEIGHTED dist carousel** (spec §13.7; `build_dist_chunks()`/`send_manifest()`/`send_next_payload_chunk()`) that between manifests holds a data-file:firmware chunk ratio of `[dist] file_per_fw`:1 — a **float** (default **1** = even; >1 favours files so small files stay responsive while a big image trickles, <1 favours firmware to push an image faster): each data file AND firmware image (`parse_manifest_firmware`, `firmware/<product>/<version>.bin`) as per-block chunks — N DATA chunks (deflated per block when it shrinks the file, `proto.encode_file`) + R Reed-Solomon PARITY chunks (`reed_solomon.encode`). The beacon carries version, master epoch, channel descriptor, manifest serial, and callsign. Auto-selects the highest-numbered manifest at startup via `latest_manifest()` and **hot-reloads** a newer `manifest_<N>.txt` live — checked once per beacon (`reload_manifest_if_changed()`), it rebuilds the chunk set first and only swaps on success, so a freshly-run `build_manifest.py` is picked up within ~10 s with no restart (and a half-written manifest can't crash the master). Downstream defaults: 431.250 MHz, 500 kHz BW, SF7, CR 4/5, sync word 0xDEAD, +0 dBm (bench default — raise for field range). **Bench knobs (env):** `DIST_TEST_DROP_DATA=K` drops the last K data chunks/block (parity still sent) to force RS-recovery; `DEADTIME=<s>` shrinks the inter-packet gap to speed bench transfers. **Config + control:** at startup it loads an optional `conez-master.ini` (`load_config()`, see `conez-master.ini.example`) that overrides the hard-coded defaults — radio params, beacon period, deadtime, callsign, dist dirs, `manifest_interval` (60 s) + carousel `file_per_fw` weight, control-socket path — and serves a **Unix control socket** (`[control] socket`, default `/tmp/conez-master.sock`) in a daemon thread. **`reload` is deterministic**: every setting is recomputed as `_CFG_DEFAULTS` (hard-coded defaults snapshotted once at import) ← file ← env, so *deleting* a key from the file reverts it to the default rather than carrying over the last reloaded value. Radio setup is wrapped in `apply_radio_config()` so a live `reload` can re-apply it (standby → set → RX). When a `reload` changes the **PHY** (any radio param except `tx_power`/LoRa CR), `do_full_reload()` first **announces** the new params — 10 beacons on the OLD PHY, 0.25 s apart, each rebuilt with a live timestamp (`_announce_radio_change`) — then retunes, so locked cones **follow** to the new channel without dropping lock (cone: `scan_notify_beacon` follow path in `scan.cpp`; bench-validated 431.250↔431.500, ~38 ms to follow, **0 rescans** vs the old ~40-90 s loss→rescan). `tx_power`/CR changes apply silently (no announce burst). Control commands set flags the **main loop** acts on, so config/manifest/radio reloads never race a transmit.
- `lora_proto.py` — shared v1 wire format (header + packet layouts), kept byte-for-byte in sync with `firmware/src/lora/lora_proto.h`. Also the per-block compression helpers (`DIST_BLOCK_SIZE`, `split_blocks`, `encode_file` → zlib) and FEC knobs (`DIST_PARITY_FRAC`/`DIST_PARITY_MIN`) used by both `build_manifest.py` and the carousel, so they agree without sharing state. **To bench multi-block transfer with the tiny test files, lower `DIST_BLOCK_SIZE`** (e.g. 256) and rebuild the manifest — the cone follows the per-file `block_size` recorded in the manifest.
- `reed_solomon.py` — systematic RS over GF(2^8) (Cauchy generator), the byte-for-byte mirror of `firmware/src/lora/rs.c`. `encode()` builds the per-block parity for the carousel; `decode()`/`parity_count()` round out the API. Change one side → change the other.
- `build_manifest.py` — generates the distribution manifest. Walks `firmware/` for `*.bin` and `dist/` for files, MD5-hashes each, assigns content-stable file IDs (reused while content is unchanged), records per-file `algo`/`block_size`/`total_blocks` (via `lora_proto.encode_file`), and writes a new `dist-state/manifest_<serial>.txt` only when contents change. Counter state in `dist-state/serial.txt`. The manifest/serial live in `dist-state/` (not `dist/`) so `dist/` contains only what gets distributed to the herd. `[files]` line: `id⇥name⇥size⇥md5⇥algo⇥block_size⇥total_blocks` (algo 0=store, 1=deflate).
- `LoRaRF/` — bundled SX126x/SX127x Python driver library. **Locally patched — do not blindly re-vendor upstream.** `SX126x.py` used to swap the DIO1 interrupt handler on every mode change (`remove_event_detect()` + `add_event_detect()` in `endPacket()`, `request()`, and `listen()`). On Debian Bookworm, `RPi.GPIO` is the **`rpi-lgpio` shim**, whose `remove_event_detect()` cancels the Python callbacks but *does not release the underlying lgpio alert claim* (see its own `_unset_alert()` docstring). The paired `add_event_detect()` therefore re-claimed an already-claimed line on every transmit; lgpio tolerated a few hundred of those and then rejected the claim with `lgpio.error: 'bad event request'`, killing the master mid-run (observed at ~1900 transmits, ~8 min). Fixed by arming the IRQ **once** (`_armIrq()`) with a permanent handler (`_interruptDispatch()`) that routes to the TX/RX/RX-continuous handler based on `_statusWait` — which every caller already sets *before* arming, so handler selection is unchanged. `_irqArmed` is reset in `end()` (after `gpio.cleanup()`) and in `setPins()` when the IRQ line changes. Upstream LoRaRF still has the churn; it is latent on real `RPi.GPIO` and fatal on `rpi-lgpio`.

  **`wait()` is bounded — and must stay that way.** Arming once removed the crash but exposed a hang: in interrupt mode `wait()` spun on `_statusIrq`, a flag only the DIO1 callback sets, and with its default `timeout=0` the timeout check could never fire. It never read the radio. A single missed edge therefore blocked the caller forever — the master fell silent mid-transmit (log ends after `TX Len`/`ASCII` with no `TX start`) while the process stayed alive and still answered `masterctl status`, which reported `tx=enabled`. Observed after ~4 h / ~57k transmits. The per-transmit `remove`/`add` churn had been accidentally re-arming a lost alert, masking this. Now `wait()` bounds the wait (`IRQ_WAIT_TIMEOUT_S`), then reads the IRQ status register — authoritative whether or not the edge arrived — and completes normally if the radio finished. If it genuinely hasn't, `_rearmIrq()` reinstalls the handler and `wait()` returns `False` so the caller resynchronises. `_rearmIrq()` calls `remove_event_detect()` **before** `add_event_detect()`, or the shim appends a second callback to the existing alert and every edge fires the dispatcher twice; it is a recovery path only and must never move back onto the per-transmit path, which would resurrect the `bad event request` crash. `conez-master.py` logs `WARN: TX wait timed out` when this fires — a rising rate means DIO1 edges are being lost. Note `wait(timeout=0)` now means "up to `IRQ_WAIT_TIMEOUT_S`", not "forever".
- `dist/` — distribution payload only (test `.bas` scripts, `scanlist.txt` channel plan in the v1 `L`/`F` per-line format, or `LX`/`FX` for receive-only channels — see spec §15, ...). `dist-state/` holds the generated manifest + serial counter, kept out of `dist/`.
- `firmware/<product>/<version>.bin` — firmware images to distribute. **Gitignored** (`lora-master/.gitignore` excludes `firmware/**/*.bin`) — copy a build artifact in (e.g. `firmware/.pio/build/conez-v0-1/firmware.bin`) rather than committing the binary.
- `conez-masterctl.py` — CLI to control a **running** master over its Unix socket. Commands: `status` (TX state + current manifest + radio params), `reload` (re-read `conez-master.ini`, re-apply the radio, reload the latest manifest — runs in the main-loop thread, no transmit race), `enable`/`on` & `disable`/`off` (LoRa TX on/off; the master stays up and keeps serving RX while disabled), `stop` (graceful shutdown), `help`. Socket path via `$CONEZ_MASTER_SOCKET` (default `/tmp/conez-master.sock`).
- `conez-master.ini.example` — documents every overridable setting; copy to `conez-master.ini` (gitignored) per deployment.

**Workflow to publish a new firmware/file set:** drop the file(s) into `lora-master/firmware/<product>/` or `lora-master/dist/`, run `python3 build_manifest.py` to regenerate the manifest (written to `dist-state/`). If `conez-master.py` isn't running, start it (it picks up the newest manifest automatically); if it's **already running, it hot-reloads** the new manifest within a beacon — no restart needed (or force a config+manifest reload with `conez-masterctl reload`).

**Runbook — pushing a firmware image to the fleet over LoRa** (as done on the Pi at `/root/conez/`):

1. **Bump the version.** The cone installs the image only if the manifest version is *strictly newer* than what it runs (`version_cmp` in `dist.cpp`; unless `lora.ota_downgrade` is set). A rebuild auto-increments `firmware/buildnum.txt`, so `0.02.0549` → `0.02.0550`. Deploying the *same* version the fleet already runs is a no-op — the cone marks it satisfied and skips — so it only burns airtime. (Genuinely useful when field cones are behind; pointless against an already-current fleet.)
2. **Name it right.** Copy the build to `firmware/<product>/<version>.bin` where `<product>` is the cone's `custom_prog_name` (**`ConeZ-v0`** for `conez-v0-1`) and `<version>` is the exact embedded version string (the filename stem *becomes* the advertised version). e.g. `scp firmware.bin root@pi:/root/conez/firmware/ConeZ-v0/0.02.0550.bin`.
3. **Keep exactly one `.bin` per product.** The cone takes only the first `[firmware]` entry, so **remove the old `<version>.bin`** or the manifest becomes ambiguous.
4. `python3 build_manifest.py`, then wait ~10 s for the hot-reload (or `conez-masterctl reload`). `conez-masterctl status` then shows a non-zero `fw` chunk count.
5. **Optional — go faster.** A 1.2 MB image over LoRa (SF7/500 kHz) is ~15–30 min for the fleet. Favour firmware in the carousel with `[dist] file_per_fw = 0.25` (1 file : 4 fw) in `conez-master.ini` + `conez-masterctl reload`. Reset to `1` (or pull the `.bin`) once the fleet is current, or it keeps spending airtime on an image nobody wants.

**Verify from the cone side** with the `dist` CLI command: each entry shows `ok` (have it / not newer), `WANTED` (newer — downloading), or `done`. A firmware entry flipping `ok`→`WANTED` after a version bump is the signal it will flash; `ok` means downgrade-protection correctly skipped it. The cone RS-recovers missing chunks, writes the inactive OTA slot, and reboots into the new image (rollback-confirmed on second boot).

**Running it on the Pi:** the deployment lives in `/root/conez/` — hand-copied files, not a checkout, so it drifts from this repo unless someone syncs it. It is started in a detached `screen` session (`screen -L -Logfile conez-master.log -dmS conez ...`) and **has no systemd unit, so it does not survive a reboot.** Mosquitto and `sewerpipe-alias.service` do. After a power cycle you therefore get a working broker and healthy cones with no LoRa beacon at all — which presents as a radio fault rather than a missing process. Check `pgrep -f conez-master.py` before suspecting the radio.

**A hung master still answers `status`.** The control socket is serviced independently of the TX loop, so `conez-masterctl status` can cheerfully report `tx=enabled` while nothing has been transmitted for an hour, and `stop` will be accepted and never acted on. Don't trust `status` alone — compare `grep -c 'TX start:' conez-master.log` across a few seconds, or check that the log's last packet has a `TX start` line following its `TX Len`/`ASCII` lines. (The specific hang that did this is fixed; the diagnostic property remains.)

**Controlling a running master:** `conez-masterctl status|reload|enable|disable|stop` over the Unix control socket — no restart. Edit `conez-master.ini` then `conez-masterctl reload` to apply config (incl. radio param) changes live; `disable`/`enable` toggle LoRa TX while keeping the process up. (Note: changing radio params via `reload` will desync already-locked cones until they re-scan — that's expected; managed channel/mode switching is Phase 9.)

**Regulatory:** operates under US FCC Part 97 amateur radio rules (default 431.250 MHz is in the 70 cm amateur band). The callsign in the ConeZ header is the control operator's FCC amateur callsign and serves as Part 97 station identification; the 10 s beacon satisfies the 10-minute ID requirement. Implication for the protocol: **no encryption** (Part 97.113 prohibits obscuring message meaning) — compression is fine, ciphering is not.

**Radio bring-up gotchas (Waveshare SX1262 hat):** the first working downstream link (2026-06-20) required: RF switch via DIO2 (`setDio2RfSwitch`, txen/rxen=-1, do *not* drive TXEN); **no** DIO3 TCXO control (enabling it hangs TX); TX power set from a per-power PA table (`set_tx_power()` — LoRaRF's `setTxPower()` no-ops for SX1262 below +14 dBm → no RF); and **LDRO computed from symbol time** (`(2**SF/BW)>0.016`), not hard-coded — a mismatch with the cone's auto-LDRO makes every packet fail CRC at SF7/BW500. See `documentation/lora-protocol.txt` §16 for the full writeup.

See `documentation/lora-protocol.txt` for the **v1 protocol design** (clean-slate): master-scheduled superframe, 1-byte addressing + groups, lean 4-byte header, beacon/registration/polling/cue packet types, the `dist` eventual-consistency file/firmware distribution (per-block deflate + systematic Reed-Solomon FEC, weighted carousel, firmware-OTA-aware), scanlist-based channel discovery, and LoRa+FSK modes. Appendix A has the hard-won RF bring-up notes; Appendix B tracks built-vs-designed (Phases 1-6 plus the Phase 9 FSK PHY built so far — master GFSK TX, cone GFSK RX, and firmware dist OTA over FSK all validated on the bench; the phase map is in `documentation/lora-v1-implementation-plan.txt`).

**dist firmware OTA gotcha (Phase 6):** a cone flashing its inactive OTA partition over LoRa does `esp_partition` erase/write while the radio + system run; those disable the flash cache and cross-core-stall the other core, and on the ConeZ board that stall intermittently failed to park the other core — stretching the cache-off window to seconds → `TG1WDT_SYS_RST` or a Core-1 "cache disabled but cached memory accessed" panic, killing the multi-hour transfer. Fix = **`CONFIG_SPI_FLASH_AUTO_SUSPEND=y`** (Winbond W25Q64 `0xEF4017` supports erase-suspend), which makes flash ops take a mutex instead of disabling the cache. Set in all three sdkconfigs; flash the bootloader too when first enabling (`pio run -t upload` writes 0x0/0x8000/0x10000). It was NOT DFS, light-sleep, WiFi, PSRAM, or app-task concurrency (all ruled out on the bench). **Why only OTA surfaced it** (LittleFS/config/log writes use the same cache-disable path but almost never hang): the stall is a rare *per-erase* event and OTA is the worst case on both axes — ~300 back-to-back sector erases (vs a few for a config save) fired while the radio/inflate/RS/log-ring keep the other core hot (vs LittleFS writes at idle from the CLI). OTA samples the rare event hundreds of times under peak load; sparse low-load writes essentially never do. AUTO_SUSPEND changes the lock strategy for **all** flash ops, so it hardens LittleFS writes too — the general lesson: any sustained flash-write burst under load risks the cache-disable cross-core stall.

**dist OTA concurrency/lifecycle safeguards** (`src/util/ota_lock.*`): the HTTP firmware/filesystem upload (`http.cpp`) and the LoRa dist firmware OTA (`dist.cpp`) target the same inactive slot, so both take a single non-owning `ota_lock` (test-and-set; either may release) — whoever loses fails fast ("OTA busy") rather than interleaving erase/write into a corrupt/unbootable image. An HTTP filesystem upload clears `littlefs_mounted` so other subsystems (config/cue/dist file writes) skip the unmounted FS. In-progress dist buffers (16 KB fw + ~16 KB staged block, or up to 256 KB for a file) are freed via `dist_abort()` on `lora off` and via `dist_tick()`'s stall timeout (no dist traffic for 5 min ⇒ master gone) instead of being orphaned until reboot; brief gaps keep the buffers and resume. A `dist_mtx` serializes the chunk handler against cross-task aborts. Manifest `block_size`/chunk counts are clamped (unauthenticated link). **Compare-before-write:** each firmware sector is read and skipped if the flash already holds those exact bytes (logs `already matches` instead of `committed`), so a re-fetch after a reset/abort re-commits as cheap reads — no flash wear, no cache-off window. **Atomic file write:** dist *files* are written to `/dist/.incoming` then `rename()`d over the target (atomic on LittleFS), so a power loss mid-write never truncates the existing copy. **Debug category:** all dist chatter logs under `SOURCE_LORA_DIST` (tag `[LORA_DIST]`, `debug lora_dist on|off`, default on) — separate from general `[LORA]` beacon traffic. (The dead `SOURCE_FSYNC` category — the pre-`dist` name, never emitted — was removed.)
