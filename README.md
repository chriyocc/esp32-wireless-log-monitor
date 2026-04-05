# ESP32 Wireless STM32 Log Monitor

ESP32 firmware that receives STM32 UART logs and exposes them as a plain-text TCP stream over a local Wi-Fi access point. V1 is AP-only, receive-only, and tuned for simple field demos.

## Default Behavior

1. Power the STM32 and ESP32.
2. The ESP32 starts a Wi-Fi AP named `stm32-log-monitor`.
3. A phone or Mac joins that AP using password `stm32debug`.
4. The user opens any TCP terminal client and connects to `192.168.4.1:5000`.
5. STM32 UART logs stream live to the client.

## Firmware Features

- ESP32 SoftAP mode with static IP `192.168.4.1`
- Single active TCP client on port `5000`
- UART receive path fixed at `115200 8N1`
- Overflow-tolerant ring buffer that drops oldest bytes first
- Lightweight metadata lines like `[bridge] client connected`
- No return path to STM32

## Repository Layout

- `main/` app entrypoint and startup
- `components/app_config/` compile-time defaults
- `components/uart_bridge/` UART ingest and ring buffer logic
- `components/net_stream/` SoftAP setup and TCP streaming

## Hardware Wiring

- STM32 `UART_TX` -> ESP32 `GPIO16` (`UART2 RX`)
- STM32 `GND` -> ESP32 `GND`

Use 3.3 V UART logic levels. A dedicated STM32 logging UART is strongly recommended so programming and debug traffic stay separate from the wireless log bridge.

## Recommended STM32 Log Structure

Keep the ESP32 bridge on a dedicated STM32 UART and isolate logging behind a tiny module. A simple structure is:

```text
Core/
  Inc/
    log_uart.h
  Src/
    log_uart.c
    main.c
```

Recommended responsibilities:

- `log_uart.h`: public logging APIs
- `log_uart.c`: UART transmit wrapper and formatted log helpers
- `main.c`: app logic that calls the logger

## STM32 Sample Code

This example assumes STM32Cube HAL and a dedicated UART handle such as `huart2`.

```c
/* Core/Inc/log_uart.h */
#pragma once

#include <stdarg.h>

void log_uart_write(const char *text);
void log_uart_printf(const char *fmt, ...);
```

```c
/* Core/Src/log_uart.c */
#include "log_uart.h"

#include <stdio.h>
#include <string.h>

#include "usart.h"

extern UART_HandleTypeDef huart2;

void log_uart_write(const char *text)
{
    if (text == NULL) {
        return;
    }

    HAL_UART_Transmit(&huart2, (uint8_t *)text, strlen(text), HAL_MAX_DELAY);
}

void log_uart_printf(const char *fmt, ...)
{
    char buffer[128];
    va_list args;

    va_start(args, fmt);
    int len = vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);

    if (len <= 0) {
        return;
    }

    if (len > (int)sizeof(buffer)) {
        len = sizeof(buffer);
    }

    HAL_UART_Transmit(&huart2, (uint8_t *)buffer, (uint16_t)len, HAL_MAX_DELAY);
}
```

```c
/* Core/Src/main.c */
#include "log_uart.h"

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    MX_GPIO_Init();
    MX_USART2_UART_Init();

    log_uart_write("Booting STM32 application...\r\n");

    uint32_t counter = 0;
    while (1) {
        log_uart_printf("Heartbeat %lu\r\n", counter++);
        HAL_Delay(1000);
    }
}
```

Notes:

- Match the ESP32 side with `115200 8N1`
- Send `\r\n` line endings for cleaner terminal output
- Keep this UART separate from ST-Link VCP if possible
- For higher-rate logs later, move to interrupt or DMA TX instead of blocking `HAL_UART_Transmit()`

## Build And Flash

This repository is a top-level ESP-IDF project.

```bash
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

## Connect From A Mac

Join the `stm32-log-monitor` AP, then open the raw TCP stream:

```bash
nc 192.168.4.1 5000
```

To capture the same stream to a file:

```bash
nc 192.168.4.1 5000 | tee stm32.log
```

## Connect From A Phone

Join the ESP32 AP and open any generic TCP client or TCP terminal app. Connect to:

- Host: `192.168.4.1`
- Port: `5000`

The stream is plain text, so generic TCP terminal apps are enough for V1.

## Payload Notes

STM32 bytes are forwarded unchanged. The ESP32 may insert bridge status lines such as:

```text
[bridge] client connected
[bridge] bridge ready on 192.168.4.1:5000
[bridge] dropped 256 bytes due to buffer overflow
```

These lines are meant to help with demos and troubleshooting while keeping the stream easy to read in ordinary TCP terminal tools.

## Manual Test Checklist

- ESP32 boots and starts the `stm32-log-monitor` AP
- Mac connects with `nc 192.168.4.1 5000`
- Phone TCP terminal app displays the same logs
- STM32 burst logs stream at `115200`
- Client disconnect and reconnect works without rebooting
- No-client operation does not stop UART ingestion
- Overflow handling stays non-fatal and continues with the newest logs
