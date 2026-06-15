#include "esp32_protocol.h"
#include "cmd.h"
#include "ethernet.h"
#include "display.h"
#include "sdmmc.h"
#include "nfc_handler.h"

#include "esp_log.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <errno.h>
#include <string.h>

#define TAG              "MAIN"
#define CMD_PORT          3333
#define NFC_EVENT_PORT    3334

// Обслуживание одного клиента команд (порт 3333)
static void client_task(void *arg)
{
    int sock = (int)(intptr_t)arg;
    ESP_LOGI(TAG, "Client connected, socket=%d", sock);

    while (1) {
        proto_header_t hdr;
        proto_err_t err = proto_read_header(sock, &hdr);

        if (err == PROTO_ERR_IO) {
            ESP_LOGI(TAG, "Client disconnected, socket=%d", sock);
            break;
        }
        if (err != PROTO_OK) {
            ESP_LOGW(TAG, "proto_read_header error: %d, resync...", err);
            continue;  // битый заголовок — пробуем заново синхронизироваться
        }

        // Неизвестную команду вычитываем сами, чтобы не сбить границы потока
        if (!handle_command(sock, hdr.seq, hdr.cmd,
                            hdr.payload_len, hdr.crc)) {
            ESP_LOGW(TAG, "Unknown CMD=0x%02X, skipping payload", hdr.cmd);
            if (proto_read_payload(sock, hdr.payload_len, &hdr.crc, NULL) != PROTO_OK)
                break;
            proto_read_tail(sock, hdr.crc);
        }
    }

    close(sock);
    vTaskDelete(NULL);
}

// Описание TCP-сервера: общий код, разные порты и обработчики клиента
typedef struct {
    uint16_t        port;
    int             backlog;
    TaskFunction_t  client_fn;
    const char     *client_name;
    uint32_t        client_stack;
} tcp_server_cfg_t;

// listen на порту; на каждое подключение поднимает отдельную задачу клиента
static void tcp_server_task(void *arg)
{
    const tcp_server_cfg_t *cfg = (const tcp_server_cfg_t *)arg;

    int srv = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (srv < 0) { ESP_LOGE(TAG, "socket(%d): %d", cfg->port, errno); vTaskDelete(NULL); return; }

    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {
        .sin_family      = AF_INET,
        .sin_port        = htons(cfg->port),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };

    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        listen(srv, cfg->backlog) < 0) {
        ESP_LOGE(TAG, "bind/listen(%d): %d", cfg->port, errno);
        close(srv);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Server listening on port %d", cfg->port);

    while (1) {
        struct sockaddr_in ca; socklen_t cl = sizeof(ca);
        int client = accept(srv, (struct sockaddr *)&ca, &cl);
        if (client < 0) { ESP_LOGW(TAG, "accept(%d): %d", cfg->port, errno); continue; }
        xTaskCreate(cfg->client_fn, cfg->client_name, cfg->client_stack,
                    (void *)(intptr_t)client, 5, NULL);
    }
}

static const tcp_server_cfg_t s_cmd_server = {
    .port         = CMD_PORT,
    .backlog      = 4,
    .client_fn    = client_task,
    .client_name  = "client",
    .client_stack = 4096,
};

static const tcp_server_cfg_t s_nfc_server = {
    .port         = NFC_EVENT_PORT,
    .backlog      = 1,
    .client_fn    = nfc_event_task,
    .client_name  = "nfc_ev",
    .client_stack = 4096,
};

void app_main(void)
{
    ESP_ERROR_CHECK(display_init());
    ESP_ERROR_CHECK(sdmmc_init());
    ESP_ERROR_CHECK(ethernet_init());
    nfc_init();

    char ip[16];
    ethernet_get_ip(ip, sizeof(ip));
    ESP_LOGI(TAG, "IP: %s", ip);

    xTaskCreate(tcp_server_task, "cmd_srv", 4096,
                (void *)&s_cmd_server, 5, NULL);
    xTaskCreate(tcp_server_task, "nfc_srv", 4096,
                (void *)&s_nfc_server, 5, NULL);
}
