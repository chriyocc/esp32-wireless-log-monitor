#include "freertos/FreeRTOS.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "nvs_flash.h"

#include "net_stream.h"
#include "uart_bridge.h"

static const char *TAG = "app_main";

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    uart_bridge_config_t bridge_config = uart_bridge_default_config();
    uart_bridge_handle_t bridge = NULL;
    ESP_ERROR_CHECK(uart_bridge_init(&bridge_config, &bridge));
    ESP_ERROR_CHECK(net_stream_start(bridge));

    ESP_LOGI(TAG, "STM32 wireless log monitor started");
}
