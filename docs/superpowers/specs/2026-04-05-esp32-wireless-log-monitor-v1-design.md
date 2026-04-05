# ESP32 Wireless STM32 Log Monitor V1 Design

## Summary

Build a new ESP32-based Wi-Fi log bridge that receives STM32 UART logs and exposes them as a raw TCP stream for laptops and mobile devices. V1 uses ESP-IDF, runs in Wi-Fi access point mode, and stays receive-only so the design remains simple, field-friendly, and safe for an FYP prototype.

## Goals

- Create a self-contained Wi-Fi AP for direct laptop and mobile connections.
- Stream STM32 UART logs to a single TCP client on a fixed port.
- Keep UART ingestion alive even when no client is connected.
- Prefer resilience and demo reliability over advanced features.
- Keep the TCP payload readable in generic TCP terminal apps.

## Non-Goals

- Bidirectional UART or TCP command support.
- Multiple simultaneous TCP clients.
- Browser UI, runtime configuration UI, or mobile app development.
- Timestamp insertion or binary packet framing for STM32-originated logs.
- Station mode or infrastructure Wi-Fi support in V1.

## Hardware Defaults

- Target board: ESP32 DevKit baseline.
- STM32 log input: UART2 RX on GPIO16.
- UART settings: 115200 8N1, no flow control.
- Wiring:
  - STM32 UART_TX -> ESP32 UART2 RX (GPIO16)
  - shared GND
- Recommendation: use a dedicated STM32 logging UART so flashing/debug UART stays separate.

## Network Defaults

- AP mode only.
- SSID: `stm32-log-monitor`
- Password: `stm32debug`
- ESP32 IP: `192.168.4.1`
- TCP port: `5000`
- One active TCP client at a time.

## Architecture

The repository will be restructured into a top-level ESP-IDF project instead of keeping the imported sample under `esp32/`. The application will be split into focused units so V1 remains easy to reason about and V2 features can be added without untangling unrelated code.

At runtime, `app_main` initializes NVS, networking, Wi-Fi AP mode, and UART, then starts two core tasks:

- `uart_rx_task` continuously reads bytes from the STM32-facing UART and pushes them into a ring buffer.
- `tcp_server_task` opens a listening TCP socket on `192.168.4.1:5000`, accepts one client, and forwards buffered bytes until the client disconnects.

UART ingestion must never block on client availability. If no client is connected, the ESP32 continues draining UART into the ring buffer. On overflow, the oldest buffered bytes are discarded so the newest logs continue to flow through the system.

## Repository Layout

- `main/`
  - App entrypoint and task startup.
- `components/app_config/`
  - Compile-time defaults for Wi-Fi, UART, TCP, and buffer sizing.
- `components/uart_bridge/`
  - UART driver setup, ring buffer implementation, overflow accounting, and buffered read APIs.
- `components/net_stream/`
  - SoftAP initialization and single-client TCP server logic.
- `README.md`
  - Wiring, build, flash, and client usage guidance.

## Component Responsibilities

### `main/`

Responsible for startup sequencing only:

- initialize NVS and the default event loop
- initialize networking and Wi-Fi AP mode
- initialize the UART bridge
- start the TCP streaming server
- keep application lifecycle simple and explicit

### `components/app_config/`

Expose fixed compile-time constants for:

- AP SSID and password
- AP IP address and netmask values
- TCP listening port
- UART port number and RX/TX pin defaults
- baud rate and UART framing defaults
- ring buffer size
- task stack sizes and priorities if needed

No runtime settings UI or NVS-backed configuration is included in V1.

### `components/uart_bridge/`

Own the STM32-facing receive path:

- configure the selected UART with `115200 8N1`
- create and manage the ring buffer
- run `uart_rx_task`
- drop oldest data on overflow
- track how many bytes were dropped
- expose thread-safe APIs for consumers to fetch buffered data

The bridge is receive-only. No UART TX path back to STM32 is provided in V1.

### `components/net_stream/`

Own the client-facing network path:

- start the ESP32 in SoftAP mode
- configure the AP IP as `192.168.4.1`
- open a TCP listening socket on port `5000`
- accept one client at a time
- stream pending and live bytes from the UART bridge to the client
- detect disconnects and return to listen mode automatically

## Payload Format

The main payload remains human-readable plain text over raw TCP so users can connect with a generic TCP terminal app. STM32-originated bytes are forwarded unchanged.

V1 may inject lightweight bridge-generated metadata lines to improve robustness and user visibility. These lines are ASCII text, terminal-friendly, and prefixed so they are visually distinct from STM32 logs. Expected examples:

- `[bridge] client connected`
- `[bridge] client disconnected`
- `[bridge] dropped 256 bytes due to buffer overflow`
- `[bridge] bridge ready on 192.168.4.1:5000`

This keeps terminal UX simple without committing to a heavier format like JSON.

## Data Flow

One-way data path:

`STM32 UART_TX -> ESP32 UART driver -> ring buffer -> TCP client socket`

Behavior details:

- If a client connects late, it receives whatever bytes are still buffered, then continues with live traffic.
- If no client is connected, buffering continues until the ring buffer wraps.
- If the producer outruns the consumer, oldest bytes are discarded and overflow is recorded.
- If the client disconnects, the AP and TCP server stay alive and a new client can connect without rebooting the ESP32.

## Error Handling

- Wi-Fi AP start failures are fatal and should be surfaced through ESP-IDF logs.
- TCP client disconnects are treated as normal events; the server returns to listening state.
- Ring buffer overflow is non-fatal; the bridge drops oldest data and emits a warning line when practical.
- Wrong Wi-Fi password or failed client connection attempts must not affect UART collection.
- UART driver read failures should be logged and retried without crashing the firmware where possible.

## Logging Strategy

Keep ESP32 serial logging lean but useful:

- AP startup details
- TCP listen startup
- client connect and disconnect events
- overflow warnings
- fatal initialization errors

No periodic `status_task` is included for V1. Health visibility comes from event logs and injected bridge metadata lines.

## README Scope

The root README should document:

- hardware wiring
- 3.3 V UART level requirement
- recommendation to use a dedicated STM32 logging UART
- ESP-IDF build and flash steps
- AP SSID/password defaults
- how to connect from a Mac using `nc 192.168.4.1 5000`
- how to capture logs with `nc 192.168.4.1 5000 | tee stm32.log`
- note that any generic TCP client / TCP terminal mobile app can connect after joining the AP

## Test Strategy

Validation should cover:

- ESP32 boots, starts AP, and listens on port `5000`
- Mac can connect with `nc` and receive streamed UART logs
- mobile TCP terminal app can connect and display logs
- normal burst traffic at `115200` appears intact
- disconnect and reconnect works without rebooting the ESP32
- no-client case does not block UART ingestion or crash firmware
- overflow behavior is non-fatal and resumes with newest logs
- wrong Wi-Fi password or failed client connection does not affect UART collection
- hardware smoke checks confirm common ground, 3.3 V UART levels, and dedicated logging UART usage

## Future Expansion

The next clean extensions after V1 are:

- bidirectional bridge mode
- station-mode networking
- browser viewer layered on top of the raw TCP transport
