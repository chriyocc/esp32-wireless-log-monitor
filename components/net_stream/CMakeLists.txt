idf_component_register(SRCS "net_stream.c"
                       INCLUDE_DIRS "include"
                       REQUIRES app_config uart_bridge esp_wifi esp_event esp_netif lwip)
