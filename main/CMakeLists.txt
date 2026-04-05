idf_component_register(SRCS "app_main.c"
                       REQUIRES app_config uart_bridge net_stream nvs_flash esp_event esp_netif)
