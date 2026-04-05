#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

typedef struct uart_bridge *uart_bridge_handle_t;

typedef struct {
    int uart_port;
    int uart_rx_pin;
    int uart_tx_pin;
    int baud_rate;
    size_t driver_rx_buffer_size;
    size_t ring_buffer_size;
    size_t task_stack_size;
    UBaseType_t task_priority;
} uart_bridge_config_t;

uart_bridge_config_t uart_bridge_default_config(void);
esp_err_t uart_bridge_init(const uart_bridge_config_t *config, uart_bridge_handle_t *out_bridge);
size_t uart_bridge_read(uart_bridge_handle_t bridge, uint8_t *buffer, size_t buffer_len, TickType_t timeout_ticks);
size_t uart_bridge_get_and_clear_drop_count(uart_bridge_handle_t bridge);
