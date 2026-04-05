# ESP32 Wireless STM32 Log Monitor V1 Implementation Plan

> **For agentic workers:** REQUIRED: Use superpowers:subagent-driven-development (if subagents available) or superpowers:executing-plans to implement this plan. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build a top-level ESP-IDF firmware project that receives STM32 UART logs and exposes them to one TCP client over an ESP32-hosted Wi-Fi access point, with lightweight bridge metadata and non-fatal overflow handling.

**Architecture:** Replace the imported sample layout with a clean top-level ESP-IDF app composed of `main`, `components/app_config`, `components/uart_bridge`, and `components/net_stream`. `uart_bridge` continuously drains UART bytes into a ring buffer while `net_stream` runs an AP-only TCP server that streams buffered and live bytes to one client, injecting a few bridge-generated status lines for visibility.

**Tech Stack:** ESP-IDF, FreeRTOS tasks, ESP32 Wi-Fi SoftAP, lwIP sockets, ESP-IDF UART driver, CMake component layout

---

## File Structure

- Create: `CMakeLists.txt`
- Create: `sdkconfig.defaults`
- Create: `main/CMakeLists.txt`
- Create: `main/idf_component.yml`
- Create: `main/app_main.c`
- Create: `components/app_config/CMakeLists.txt`
- Create: `components/app_config/include/app_config.h`
- Create: `components/uart_bridge/CMakeLists.txt`
- Create: `components/uart_bridge/include/uart_bridge.h`
- Create: `components/uart_bridge/uart_bridge.c`
- Create: `components/net_stream/CMakeLists.txt`
- Create: `components/net_stream/include/net_stream.h`
- Create: `components/net_stream/net_stream.c`
- Modify: `README.md`
- Delete or archive from active build path after migration: `esp32/`

## Chunk 1: Project Restructure And Static Configuration

### Task 1: Create the top-level ESP-IDF build skeleton

**Files:**
- Create: `CMakeLists.txt`
- Create: `sdkconfig.defaults`
- Create: `main/CMakeLists.txt`
- Create: `main/idf_component.yml`

- [ ] **Step 1: Write the failing build expectation**

Document the expected top-level commands in the README draft notes and confirm the current repository does not build as a top-level ESP-IDF app.

- [ ] **Step 2: Run the top-level configure command to verify it fails before scaffolding**

Run: `idf.py reconfigure`
Expected: FAIL because the top-level ESP-IDF project files do not exist yet.

- [ ] **Step 3: Add the minimal ESP-IDF project skeleton**

Create:

```cmake
# CMakeLists.txt
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32_wireless_log_monitor)
```

```cmake
# main/CMakeLists.txt
idf_component_register(SRCS "app_main.c"
                       REQUIRES app_config uart_bridge net_stream)
```

Keep `main/idf_component.yml` minimal unless the toolchain requires it for metadata.

- [ ] **Step 4: Add fixed defaults for Wi-Fi and project behavior**

Populate `sdkconfig.defaults` with AP-friendly defaults needed by the firmware, such as log verbosity and target-safe Wi-Fi settings, without introducing menuconfig-driven runtime complexity.

- [ ] **Step 5: Run configure again**

Run: `idf.py reconfigure`
Expected: PASS or progress to the next missing source-file error, proving the project root is now recognized.

- [ ] **Step 6: Commit**

```bash
git add CMakeLists.txt sdkconfig.defaults main/CMakeLists.txt main/idf_component.yml
git commit -m "build: scaffold top-level esp-idf project"
```

### Task 2: Add compile-time configuration surface

**Files:**
- Create: `components/app_config/CMakeLists.txt`
- Create: `components/app_config/include/app_config.h`
- Test: build of `main/app_main.c` against config constants

- [ ] **Step 1: Write the failing compile target**

Create a temporary `main/app_main.c` stub that includes `app_config.h` and references the constants that do not exist yet.

```c
#include "app_config.h"

void app_main(void)
{
    (void)APP_CONFIG_WIFI_SSID;
}
```

- [ ] **Step 2: Run configure/build to verify the header is missing**

Run: `idf.py build`
Expected: FAIL with missing `app_config.h` or undefined config symbols.

- [ ] **Step 3: Implement `app_config` with explicit fixed defaults**

Add `app_config.h` constants for:

```c
#define APP_CONFIG_WIFI_SSID "stm32-log-monitor"
#define APP_CONFIG_WIFI_PASSWORD "stm32debug"
#define APP_CONFIG_WIFI_IP "192.168.4.1"
#define APP_CONFIG_TCP_PORT 5000
#define APP_CONFIG_UART_PORT UART_NUM_2
#define APP_CONFIG_UART_RX_PIN GPIO_NUM_16
#define APP_CONFIG_UART_TX_PIN UART_PIN_NO_CHANGE
#define APP_CONFIG_UART_BAUD_RATE 115200
#define APP_CONFIG_RING_BUFFER_SIZE 4096
```

Also define task stack sizes, priorities, listen backlog, and metadata prefix constants in the same header if they are used by multiple components.

- [ ] **Step 4: Run build to verify the constants compile**

Run: `idf.py build`
Expected: PASS for config references, or fail later on still-missing bridge/network components.

- [ ] **Step 5: Commit**

```bash
git add components/app_config main/app_main.c
git commit -m "feat: add compile-time app configuration"
```

## Chunk 2: UART Bridge With Overflow-Tolerant Buffering

### Task 3: Define the `uart_bridge` API and failing consumer expectations

**Files:**
- Create: `components/uart_bridge/CMakeLists.txt`
- Create: `components/uart_bridge/include/uart_bridge.h`
- Modify: `main/app_main.c`

- [ ] **Step 1: Write the consumer-facing API usage first**

Update `main/app_main.c` to call the intended bridge API:

```c
#include "uart_bridge.h"

void app_main(void)
{
    uart_bridge_config_t config = uart_bridge_default_config();
    uart_bridge_handle_t bridge = NULL;
    ESP_ERROR_CHECK(uart_bridge_init(&config, &bridge));
}
```

- [ ] **Step 2: Run build to verify the bridge API is missing**

Run: `idf.py build`
Expected: FAIL with missing `uart_bridge.h` or unresolved symbols.

- [ ] **Step 3: Add the public bridge interface**

Define:

- `uart_bridge_handle_t`
- `uart_bridge_config_t`
- `uart_bridge_default_config(void)`
- `uart_bridge_init(...)`
- `uart_bridge_read(...)`
- `uart_bridge_get_and_clear_drop_count(...)`

The API should make it possible for `net_stream` to read buffered bytes and observe overflow warnings without knowing the ring internals.

- [ ] **Step 4: Run build again**

Run: `idf.py build`
Expected: FAIL later on missing `uart_bridge.c` implementation, proving the public API shape is accepted.

- [ ] **Step 5: Commit**

```bash
git add components/uart_bridge/include/uart_bridge.h components/uart_bridge/CMakeLists.txt main/app_main.c
git commit -m "feat: define uart bridge interface"
```

### Task 4: Implement the ring buffer and UART RX task

**Files:**
- Create: `components/uart_bridge/uart_bridge.c`
- Test: `idf.py build`

- [ ] **Step 1: Write a minimal implementation that should fail to link if incomplete**

Stub each declared bridge function and keep `uart_bridge_read()` returning zero until the UART path exists.

- [ ] **Step 2: Run build to verify link-time or behavior gaps**

Run: `idf.py build`
Expected: FAIL until every declared symbol is implemented.

- [ ] **Step 3: Implement the UART bridge internals**

Include:

- UART driver installation and parameter configuration
- internal ring buffer with head/tail indices
- overflow behavior that discards oldest bytes
- `uart_rx_task` that continuously reads from the UART driver
- thread-safe producer/consumer access using a mutex or critical section
- drop counter accumulation for metadata emission

Prefer small helper functions such as:

```c
static size_t ring_buffer_write_overwrite(...);
static size_t ring_buffer_read(...);
static void uart_rx_task(void *arg);
```

- [ ] **Step 4: Run build to verify the bridge compiles cleanly**

Run: `idf.py build`
Expected: PASS for `uart_bridge`, with remaining failures limited to network-side missing pieces.

- [ ] **Step 5: Commit**

```bash
git add components/uart_bridge/uart_bridge.c
git commit -m "feat: implement uart bridge buffering"
```

## Chunk 3: AP Networking And Single-Client TCP Streaming

### Task 5: Define the network streaming interface

**Files:**
- Create: `components/net_stream/CMakeLists.txt`
- Create: `components/net_stream/include/net_stream.h`
- Modify: `main/app_main.c`

- [ ] **Step 1: Write the intended startup code in `main/app_main.c`**

Add calls such as:

```c
#include "net_stream.h"

void app_main(void)
{
    // after bridge init
    ESP_ERROR_CHECK(net_stream_start(bridge));
}
```

- [ ] **Step 2: Run build to verify the network API is missing**

Run: `idf.py build`
Expected: FAIL with missing `net_stream.h` or undefined `net_stream_start`.

- [ ] **Step 3: Add the public network interface**

Expose a small API:

- `esp_err_t net_stream_start(uart_bridge_handle_t bridge);`

Keep server lifetime internal to the component so `main` does not manage sockets directly.

- [ ] **Step 4: Run build again**

Run: `idf.py build`
Expected: FAIL later on missing `net_stream.c` implementation.

- [ ] **Step 5: Commit**

```bash
git add components/net_stream/include/net_stream.h components/net_stream/CMakeLists.txt main/app_main.c
git commit -m "feat: define tcp streaming interface"
```

### Task 6: Implement SoftAP bring-up and the TCP server task

**Files:**
- Create: `components/net_stream/net_stream.c`
- Test: `idf.py build`

- [ ] **Step 1: Add a skeletal implementation**

Stub `net_stream_start()` and any internal helpers required to satisfy linkage.

- [ ] **Step 2: Run build to verify all symbols are wired**

Run: `idf.py build`
Expected: PASS or fail only on incomplete implementation details.

- [ ] **Step 3: Implement AP-only networking**

Add helper functions to:

- initialize `esp_netif`, Wi-Fi, and event loop requirements if not already centralized
- create a default Wi-Fi AP interface
- set SSID/password/auth mode
- configure the AP IP info as `192.168.4.1`
- start Wi-Fi in `WIFI_MODE_AP`
- log AP startup details

- [ ] **Step 4: Implement the single-client TCP server**

Add:

- `tcp_server_task`
- listening socket creation on port `5000`
- accept loop allowing one active client
- send of `[bridge] client connected` and readiness metadata lines
- buffered streaming loop using `uart_bridge_read()`
- detection of client disconnect or send error
- automatic return to listen mode after disconnect

- [ ] **Step 5: Add overflow metadata injection**

When `uart_bridge_get_and_clear_drop_count()` reports dropped bytes, send a metadata line like:

```text
[bridge] dropped 256 bytes due to buffer overflow
```

Do this without altering STM32-originated payload bytes.

- [ ] **Step 6: Run build to verify the full firmware compiles**

Run: `idf.py build`
Expected: PASS

- [ ] **Step 7: Commit**

```bash
git add components/net_stream/net_stream.c
git commit -m "feat: implement softap tcp log streaming"
```

## Chunk 4: App Wiring, Documentation, And Manual Verification

### Task 7: Finalize `app_main` startup behavior

**Files:**
- Modify: `main/app_main.c`

- [ ] **Step 1: Write the final startup sequence**

Ensure `app_main`:

- initializes NVS safely
- creates required event loop/network prerequisites exactly once
- initializes the UART bridge
- starts the network streaming component
- logs fatal init errors through `ESP_ERROR_CHECK`

- [ ] **Step 2: Run build to confirm startup wiring**

Run: `idf.py build`
Expected: PASS

- [ ] **Step 3: Commit**

```bash
git add main/app_main.c
git commit -m "feat: wire application startup"
```

### Task 8: Replace the root README with usage documentation

**Files:**
- Modify: `README.md`

- [ ] **Step 1: Write the documentation before deleting old guidance**

Draft sections for:

- project overview
- wiring
- ESP-IDF build/flash commands
- AP credentials and TCP endpoint
- Mac usage with `nc`
- optional log capture with `tee`
- mobile TCP terminal usage
- expected metadata lines
- test checklist

- [ ] **Step 2: Update the README**

Include concrete examples:

```bash
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
nc 192.168.4.1 5000
nc 192.168.4.1 5000 | tee stm32.log
```

- [ ] **Step 3: Run a quick doc sanity check**

Run: `sed -n '1,240p' README.md`
Expected: Clear top-level instructions with no leftover sample text.

- [ ] **Step 4: Commit**

```bash
git add README.md
git commit -m "docs: add firmware setup and usage guide"
```

### Task 9: Remove the imported sample from the active layout and verify behavior

**Files:**
- Delete or archive: `esp32/`

- [ ] **Step 1: Confirm the top-level project is the only build path**

Run: `rg --files`
Expected: top-level ESP-IDF project files exist and the old sample is either removed or clearly inactive.

- [ ] **Step 2: Remove the sample directory from the active repo layout**

Delete `esp32/` after ensuring any needed values were migrated.

- [ ] **Step 3: Run final verification commands**

Run:

```bash
idf.py build
```

Expected: PASS

Manual hardware verification checklist:

- Flash firmware to the ESP32 DevKit.
- Confirm AP `stm32-log-monitor` appears.
- Join the AP and connect with `nc 192.168.4.1 5000`.
- Confirm STM32 logs stream through.
- Disconnect and reconnect without rebooting the ESP32.
- Confirm overflow or no-client operation does not crash the firmware.

- [ ] **Step 4: Commit**

```bash
git add -A
git commit -m "chore: replace sample with esp32 log monitor firmware"
```
