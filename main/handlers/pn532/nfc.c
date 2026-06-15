#include "nfc_handler.h"
#include "cmd.h"
#include "esp32_protocol.h"
#include "pn532.h"
#include "pn532_esp32.h"
#include "esp_log.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#define TAG "NFC"

static PN532             s_pn532;
static bool              s_nfc_ready    = false;
static SemaphoreHandle_t s_pn532_mutex  = NULL;  

// Формирует и отправляет пакет [статус][UID]
static bool send_uid_packet(int sock, uint8_t seq, uint8_t cmd,
                            const uint8_t *uid, int32_t uid_len)
{
    uint8_t payload[8];
    payload[0] = FT_ERR_OK;
    memcpy(payload + 1, uid, uid_len);

    uint8_t out[32]; size_t out_len;
    if (build_packet(seq, cmd, payload, 1 + uid_len, out, &out_len) != PROTO_OK)
        return false;
    return send(sock, out, out_len, 0) >= 0;
}

// Инициализация PN532 по I2C
void nfc_init(void)
{
    s_pn532_mutex = xSemaphoreCreateMutex();

    PN532_I2C_Init(&s_pn532);
    uint8_t buf[32];
    if (PN532_GetFirmwareVersion(&s_pn532, buf) != PN532_STATUS_OK) {
        ESP_LOGE(TAG, "PN532 not found");
        return;
    }
    PN532_SamConfiguration(&s_pn532);
    s_nfc_ready = true;
    ESP_LOGI(TAG, "PN532 ready, fw %d.%d", buf[1], buf[2]);
}

// Задача порта 3334: опрашивает NFC и шлёт клиенту событие при обнаружении
void nfc_event_task(void *arg)
{
    int sock = (int)(intptr_t)arg;
    ESP_LOGI(TAG, "NFC event client connected, socket=%d", sock);

    while (1) {
        if (!s_nfc_ready) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        uint8_t uid[7];
        int32_t uid_len;

        xSemaphoreTake(s_pn532_mutex, portMAX_DELAY);
        uid_len = PN532_ReadPassiveTarget(&s_pn532, uid,
                      PN532_MIFARE_ISO14443A, 1000);
        xSemaphoreGive(s_pn532_mutex);

        if (uid_len <= 0)
            continue;  // карты нет — повторяем опрос

        ESP_LOGI(TAG, "NFC event: UID %d bytes", (int)uid_len);

        if (!send_uid_packet(sock, 0x00, CMD_NFC_EVENT, uid, uid_len)) {
            ESP_LOGI(TAG, "NFC event client disconnected, socket=%d", sock);
            break;
        }

        vTaskDelay(pdMS_TO_TICKS(500));  // пауза, чтобы не спамить при удержании карты
    }

    close(sock);
    vTaskDelete(NULL);
}

// Ждёт карту (до 10 с) и возвращает её UID
void handle_nfc_read(int sock, uint8_t seq, uint32_t payload_len, uint8_t crc)
{
    proto_read_payload(sock, payload_len, &crc, NULL);
    if (proto_read_tail(sock, crc) != PROTO_OK) return;

    if (!s_nfc_ready) { send_nack(sock, seq, FT_ERR_NFC_IO); return; }

    uint8_t uid[7];
    int32_t uid_len;

    xSemaphoreTake(s_pn532_mutex, portMAX_DELAY);
    uid_len = PN532_ReadPassiveTarget(&s_pn532, uid,
                  PN532_MIFARE_ISO14443A, 10000);
    xSemaphoreGive(s_pn532_mutex);

    if (uid_len <= 0) { send_nack(sock, seq, FT_ERR_NFC_TIMEOUT); return; }

    ESP_LOGI(TAG, "NFC_READ: UID %d bytes", (int)uid_len);
    send_uid_packet(sock, seq, CMD_ACK, uid, uid_len);
}

// Аутентификация ключом A и запись блока
void handle_nfc_write(int sock, uint8_t seq, uint32_t payload_len, uint8_t crc)
{
    if (payload_len != 17) {
        proto_read_payload(sock, payload_len, &crc, NULL);
        proto_read_tail(sock, crc);
        send_nack(sock, seq, FT_ERR_PATH);
        return;
    }

    uint8_t block_byte;
    if (proto_read_byte(sock, &block_byte, &crc) != PROTO_OK) return;

    uint8_t data[16];
    if (proto_read_payload(sock, 16, &crc, data) != PROTO_OK) return;

    if (proto_read_tail(sock, crc) != PROTO_OK) return;
    if (!s_nfc_ready) { send_nack(sock, seq, FT_ERR_NFC_IO); return; }

    uint8_t err_code = FT_ERR_OK;

    xSemaphoreTake(s_pn532_mutex, portMAX_DELAY);

    uint8_t uid[7];
    int32_t uid_len = PN532_ReadPassiveTarget(&s_pn532, uid,
                          PN532_MIFARE_ISO14443A, 1000);
    if (uid_len <= 0) { err_code = FT_ERR_NFC_TIMEOUT; goto unlock; }

    // Заводской ключ
    static const uint8_t key[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    uint8_t trailer = (block_byte / 4) * 4 + 3;
    if (PN532_MifareClassicAuthenticateBlock(&s_pn532, uid, (uint8_t)uid_len,
            trailer, MIFARE_CMD_AUTH_A, (uint8_t*)key) != PN532_ERROR_NONE) {
        err_code = FT_ERR_NFC_AUTH; goto unlock;
    }

    if (PN532_MifareClassicWriteBlock(&s_pn532, data, block_byte) != PN532_ERROR_NONE)
        err_code = FT_ERR_NFC_IO;

unlock:  // единая точка освобождения мьютекса PN532
    xSemaphoreGive(s_pn532_mutex);

    if (err_code == FT_ERR_OK) send_ack (sock, seq, FT_ERR_OK);
    else                       send_nack(sock, seq, err_code);
}
