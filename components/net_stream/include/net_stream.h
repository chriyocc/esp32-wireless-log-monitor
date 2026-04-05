#pragma once

#include "esp_err.h"
#include "uart_bridge.h"

esp_err_t net_stream_start(uart_bridge_handle_t bridge);
