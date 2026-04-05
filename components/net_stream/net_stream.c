#include "net_stream.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "app_config.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"

static const char *TAG = "net_stream";

typedef struct {
    uart_bridge_handle_t bridge;
    esp_netif_t *ap_netif;
} net_stream_context_t;

static net_stream_context_t s_net_stream;

static esp_err_t send_all(int socket_fd, const uint8_t *data, size_t length)
{
    size_t sent_total = 0;

    while (sent_total < length) {
        int sent = send(socket_fd, data + sent_total, length - sent_total, 0);
        if (sent <= 0) {
            return ESP_FAIL;
        }
        sent_total += (size_t)sent;
    }

    return ESP_OK;
}

static esp_err_t send_metadata_line(int socket_fd, const char *format, ...)
{
    char line[160];
    va_list args;

    va_start(args, format);
    int body_len = vsnprintf(line, sizeof(line), format, args);
    va_end(args);

    if (body_len < 0) {
        return ESP_FAIL;
    }

    char framed_line[192];
    int final_len = snprintf(framed_line,
                             sizeof(framed_line),
                             "%s%s\r\n",
                             APP_CONFIG_BRIDGE_METADATA_PREFIX,
                             line);
    if (final_len < 0 || final_len >= (int)sizeof(framed_line)) {
        return ESP_FAIL;
    }

    return send_all(socket_fd, (const uint8_t *)framed_line, (size_t)final_len);
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_data;

    if (event_base != WIFI_EVENT) {
        return;
    }

    if (event_id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *event = (wifi_event_ap_staconnected_t *)event_data;
        ESP_LOGI(TAG, "Wi-Fi station joined: " MACSTR ", aid=%d", MAC2STR(event->mac), event->aid);
    } else if (event_id == WIFI_EVENT_AP_STADISCONNECTED) {
        wifi_event_ap_stadisconnected_t *event = (wifi_event_ap_stadisconnected_t *)event_data;
        ESP_LOGI(TAG, "Wi-Fi station left: " MACSTR ", aid=%d, reason=%d",
                 MAC2STR(event->mac),
                 event->aid,
                 event->reason);
    }
}

static esp_err_t configure_softap_ip(esp_netif_t *ap_netif)
{
    esp_netif_ip_info_t ip_info = {0};

    ip_info.ip.addr = ipaddr_addr(APP_CONFIG_WIFI_IP_ADDR);
    ip_info.gw.addr = ipaddr_addr(APP_CONFIG_WIFI_GATEWAY);
    ip_info.netmask.addr = ipaddr_addr(APP_CONFIG_WIFI_NETMASK);

    ESP_RETURN_ON_ERROR(esp_netif_dhcps_stop(ap_netif), TAG, "failed to stop dhcp server");
    ESP_RETURN_ON_ERROR(esp_netif_set_ip_info(ap_netif, &ip_info), TAG, "failed to set ap ip info");
    ESP_RETURN_ON_ERROR(esp_netif_dhcps_start(ap_netif), TAG, "failed to restart dhcp server");
    return ESP_OK;
}

static esp_err_t start_softap(net_stream_context_t *ctx)
{
    ctx->ap_netif = esp_netif_create_default_wifi_ap();
    ESP_RETURN_ON_FALSE(ctx->ap_netif != NULL, ESP_ERR_NO_MEM, TAG, "failed to create ap netif");

    wifi_init_config_t wifi_init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&wifi_init_config), TAG, "failed to init wifi");

    ESP_RETURN_ON_ERROR(configure_softap_ip(ctx->ap_netif), TAG, "failed to configure static ap ip");

    wifi_config_t ap_config = {
        .ap = {
            .ssid = APP_CONFIG_WIFI_SSID,
            .ssid_len = strlen(APP_CONFIG_WIFI_SSID),
            .channel = APP_CONFIG_WIFI_CHANNEL,
            .password = APP_CONFIG_WIFI_PASSWORD,
            .max_connection = APP_CONFIG_WIFI_MAX_CONNECTIONS,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {
                .required = false,
            },
        },
    };

    if (strlen(APP_CONFIG_WIFI_PASSWORD) == 0) {
        ap_config.ap.authmode = WIFI_AUTH_OPEN;
    }

    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL),
                        TAG,
                        "failed to register wifi event handler");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "failed to set wifi mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap_config), TAG, "failed to apply ap config");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "failed to start softap");

    ESP_LOGI(TAG, "SoftAP ready. SSID=%s IP=%s port=%d",
             APP_CONFIG_WIFI_SSID,
             APP_CONFIG_WIFI_IP_ADDR,
             APP_CONFIG_TCP_PORT);
    return ESP_OK;
}

static int create_listen_socket(void)
{
    int listen_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (listen_fd < 0) {
        ESP_LOGE(TAG, "Failed to create socket: errno=%d", errno);
        return -1;
    }

    int reuse_addr = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &reuse_addr, sizeof(reuse_addr));

    struct sockaddr_in listen_addr = {
        .sin_family = AF_INET,
        .sin_port = htons(APP_CONFIG_TCP_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };

    if (bind(listen_fd, (struct sockaddr *)&listen_addr, sizeof(listen_addr)) < 0) {
        ESP_LOGE(TAG, "Failed to bind socket: errno=%d", errno);
        close(listen_fd);
        return -1;
    }

    if (listen(listen_fd, APP_CONFIG_TCP_LISTEN_BACKLOG) < 0) {
        ESP_LOGE(TAG, "Failed to listen on socket: errno=%d", errno);
        close(listen_fd);
        return -1;
    }

    return listen_fd;
}

static void handle_client(int client_fd, net_stream_context_t *ctx)
{
    uint8_t stream_buffer[256];

    ESP_LOGI(TAG, "TCP client connected");
    if (send_metadata_line(client_fd, "client connected") != ESP_OK ||
        send_metadata_line(client_fd, "bridge ready on %s:%d", APP_CONFIG_WIFI_IP_ADDR, APP_CONFIG_TCP_PORT) != ESP_OK) {
        ESP_LOGW(TAG, "Failed to send client greeting metadata");
        return;
    }

    while (true) {
        size_t dropped = uart_bridge_get_and_clear_drop_count(ctx->bridge);
        if (dropped > 0) {
            if (send_metadata_line(client_fd, "dropped %u bytes due to buffer overflow", (unsigned)dropped) != ESP_OK) {
                ESP_LOGW(TAG, "Client disconnected while sending overflow metadata");
                break;
            }
        }

        size_t bytes_read = uart_bridge_read(ctx->bridge,
                                             stream_buffer,
                                             sizeof(stream_buffer),
                                             pdMS_TO_TICKS(APP_CONFIG_TCP_RX_POLL_TIMEOUT_MS));
        if (bytes_read == 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        if (send_all(client_fd, stream_buffer, bytes_read) != ESP_OK) {
            ESP_LOGI(TAG, "TCP client disconnected during payload stream");
            break;
        }
    }
}

static void tcp_server_task(void *arg)
{
    net_stream_context_t *ctx = (net_stream_context_t *)arg;
    int listen_fd = create_listen_socket();

    if (listen_fd < 0) {
        ESP_LOGE(TAG, "TCP server failed to start");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Listening for TCP clients on 0.0.0.0:%d", APP_CONFIG_TCP_PORT);

    while (true) {
        struct sockaddr_in client_addr = {0};
        socklen_t client_addr_len = sizeof(client_addr);
        int client_fd = accept(listen_fd, (struct sockaddr *)&client_addr, &client_addr_len);
        if (client_fd < 0) {
            ESP_LOGW(TAG, "Accept failed: errno=%d", errno);
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }

        handle_client(client_fd, ctx);
        shutdown(client_fd, 0);
        close(client_fd);
        ESP_LOGI(TAG, "TCP client session ended");
    }
}

esp_err_t net_stream_start(uart_bridge_handle_t bridge)
{
    ESP_RETURN_ON_FALSE(bridge != NULL, ESP_ERR_INVALID_ARG, TAG, "bridge is required");

    s_net_stream.bridge = bridge;

    ESP_RETURN_ON_ERROR(start_softap(&s_net_stream), TAG, "failed to start softap");

    BaseType_t task_ok = xTaskCreate(tcp_server_task,
                                     "tcp_server_task",
                                     APP_CONFIG_TCP_TASK_STACK_SIZE,
                                     &s_net_stream,
                                     APP_CONFIG_TCP_TASK_PRIORITY,
                                     NULL);
    ESP_RETURN_ON_FALSE(task_ok == pdPASS, ESP_ERR_NO_MEM, TAG, "failed to create tcp server task");

    return ESP_OK;
}
