#include "uart_bridge.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "app_config.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

struct uart_bridge {
    uart_bridge_config_t config;
    uint8_t *ring_buffer;
    size_t ring_capacity;
    size_t head;
    size_t tail;
    size_t count;
    size_t dropped_bytes;
    SemaphoreHandle_t mutex;
    SemaphoreHandle_t data_ready;
    TaskHandle_t task_handle;
};

static const char *TAG = "uart_bridge";

static size_t ring_buffer_write_overwrite(struct uart_bridge *bridge, const uint8_t *data, size_t length)
{
    size_t dropped = 0;

    for (size_t i = 0; i < length; ++i) {
        if (bridge->count == bridge->ring_capacity) {
            bridge->tail = (bridge->tail + 1U) % bridge->ring_capacity;
            bridge->count--;
            dropped++;
        }

        bridge->ring_buffer[bridge->head] = data[i];
        bridge->head = (bridge->head + 1U) % bridge->ring_capacity;
        bridge->count++;
    }

    bridge->dropped_bytes += dropped;
    return dropped;
}

static size_t ring_buffer_read_locked(struct uart_bridge *bridge, uint8_t *buffer, size_t buffer_len)
{
    size_t copied = 0;

    while (copied < buffer_len && bridge->count > 0) {
        buffer[copied++] = bridge->ring_buffer[bridge->tail];
        bridge->tail = (bridge->tail + 1U) % bridge->ring_capacity;
        bridge->count--;
    }

    return copied;
}

static void uart_rx_task(void *arg)
{
    struct uart_bridge *bridge = (struct uart_bridge *)arg;
    uint8_t read_buffer[256];

    while (true) {
        int bytes_read = uart_read_bytes(bridge->config.uart_port,
                                         read_buffer,
                                         sizeof(read_buffer),
                                         pdMS_TO_TICKS(100));
        if (bytes_read < 0) {
            ESP_LOGW(TAG, "UART read returned %d", bytes_read);
            continue;
        }

        if (bytes_read == 0) {
            continue;
        }

        if (xSemaphoreTake(bridge->mutex, portMAX_DELAY) == pdTRUE) {
            size_t dropped = ring_buffer_write_overwrite(bridge, read_buffer, (size_t)bytes_read);
            xSemaphoreGive(bridge->mutex);

            if (dropped > 0) {
                ESP_LOGW(TAG, "Dropped %u bytes due to ring buffer overflow", (unsigned)dropped);
            }
        }

        xSemaphoreGive(bridge->data_ready);
    }
}

uart_bridge_config_t uart_bridge_default_config(void)
{
    uart_bridge_config_t config = {
        .uart_port = APP_CONFIG_UART_PORT,
        .uart_rx_pin = APP_CONFIG_UART_RX_PIN,
        .uart_tx_pin = APP_CONFIG_UART_TX_PIN,
        .baud_rate = APP_CONFIG_UART_BAUD_RATE,
        .driver_rx_buffer_size = APP_CONFIG_UART_DRIVER_RX_BUFFER_SIZE,
        .ring_buffer_size = APP_CONFIG_RING_BUFFER_SIZE,
        .task_stack_size = APP_CONFIG_UART_TASK_STACK_SIZE,
        .task_priority = APP_CONFIG_UART_TASK_PRIORITY,
    };

    return config;
}

esp_err_t uart_bridge_init(const uart_bridge_config_t *config, uart_bridge_handle_t *out_bridge)
{
    esp_err_t ret;
    ESP_RETURN_ON_FALSE(config != NULL, ESP_ERR_INVALID_ARG, TAG, "config is required");
    ESP_RETURN_ON_FALSE(out_bridge != NULL, ESP_ERR_INVALID_ARG, TAG, "out_bridge is required");
    ESP_RETURN_ON_FALSE(config->ring_buffer_size > 0, ESP_ERR_INVALID_ARG, TAG, "ring buffer must be non-zero");

    struct uart_bridge *bridge = calloc(1, sizeof(*bridge));
    ESP_RETURN_ON_FALSE(bridge != NULL, ESP_ERR_NO_MEM, TAG, "failed to allocate bridge");

    bridge->config = *config;
    bridge->ring_capacity = config->ring_buffer_size;
    bridge->ring_buffer = malloc(config->ring_buffer_size);
    bridge->mutex = xSemaphoreCreateMutex();
    bridge->data_ready = xSemaphoreCreateBinary();

    if (bridge->ring_buffer == NULL || bridge->mutex == NULL || bridge->data_ready == NULL) {
        free(bridge->ring_buffer);
        if (bridge->mutex != NULL) {
            vSemaphoreDelete(bridge->mutex);
        }
        if (bridge->data_ready != NULL) {
            vSemaphoreDelete(bridge->data_ready);
        }
        free(bridge);
        return ESP_ERR_NO_MEM;
    }

    const uart_config_t uart_config = {
        .baud_rate = config->baud_rate,
        .data_bits = APP_CONFIG_UART_DATA_BITS,
        .parity = APP_CONFIG_UART_PARITY,
        .stop_bits = APP_CONFIG_UART_STOP_BITS,
        .flow_ctrl = APP_CONFIG_UART_FLOW_CTRL,
        .source_clk = UART_SCLK_DEFAULT,
    };

    ret = uart_driver_install(config->uart_port,
                              config->driver_rx_buffer_size,
                              0,
                              0,
                              NULL,
                              0);
    if (ret != ESP_OK) {
        goto error;
    }

    ret = uart_param_config(config->uart_port, &uart_config);
    if (ret != ESP_OK) {
        uart_driver_delete(config->uart_port);
        goto error;
    }

    ret = uart_set_pin(config->uart_port,
                       config->uart_tx_pin,
                       config->uart_rx_pin,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (ret != ESP_OK) {
        uart_driver_delete(config->uart_port);
        goto error;
    }

    BaseType_t task_ok = xTaskCreate(uart_rx_task,
                                     "uart_rx_task",
                                     config->task_stack_size,
                                     bridge,
                                     config->task_priority,
                                     &bridge->task_handle);
    if (task_ok != pdPASS) {
        uart_driver_delete(config->uart_port);
        vSemaphoreDelete(bridge->data_ready);
        vSemaphoreDelete(bridge->mutex);
        free(bridge->ring_buffer);
        free(bridge);
        return ESP_ERR_NO_MEM;
    }

    *out_bridge = bridge;
    ESP_LOGI(TAG, "UART bridge started on UART%d RX pin %d at %d baud",
             config->uart_port,
             config->uart_rx_pin,
             config->baud_rate);
    return ESP_OK;

error:
    vSemaphoreDelete(bridge->data_ready);
    vSemaphoreDelete(bridge->mutex);
    free(bridge->ring_buffer);
    free(bridge);
    return ret;
}

size_t uart_bridge_read(uart_bridge_handle_t bridge, uint8_t *buffer, size_t buffer_len, TickType_t timeout_ticks)
{
    if (bridge == NULL || buffer == NULL || buffer_len == 0) {
        return 0;
    }

    size_t copied = 0;

    if (xSemaphoreTake(bridge->mutex, portMAX_DELAY) == pdTRUE) {
        copied = ring_buffer_read_locked(bridge, buffer, buffer_len);
        xSemaphoreGive(bridge->mutex);
    }

    if (copied > 0 || timeout_ticks == 0) {
        return copied;
    }

    if (xSemaphoreTake(bridge->data_ready, timeout_ticks) != pdTRUE) {
        return 0;
    }

    if (xSemaphoreTake(bridge->mutex, portMAX_DELAY) == pdTRUE) {
        copied = ring_buffer_read_locked(bridge, buffer, buffer_len);
        xSemaphoreGive(bridge->mutex);
    }

    return copied;
}

size_t uart_bridge_get_and_clear_drop_count(uart_bridge_handle_t bridge)
{
    if (bridge == NULL) {
        return 0;
    }

    size_t dropped = 0;

    if (xSemaphoreTake(bridge->mutex, portMAX_DELAY) == pdTRUE) {
        dropped = bridge->dropped_bytes;
        bridge->dropped_bytes = 0;
        xSemaphoreGive(bridge->mutex);
    }

    return dropped;
}
