#pragma once

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Команды файлов/дисплея
#define CMD_FT_SHOW_FILE    0x10
#define CMD_FT_SHOW_IMAGE   0x11
#define CMD_FT_FILE_WRITE   0x12
#define CMD_FT_PLAY_MJPEG   0x13

// Команды NFC (CMD_NFC_EVENT — асинхронное событие ESP→клиент)
#define CMD_NFC_READ        0x30
#define CMD_NFC_WRITE       0x31
#define CMD_NFC_EVENT       0x32

// Ответы
#define CMD_ACK             0x20
#define CMD_NACK            0x21

// Коды ошибок в payload ответа

#define FT_ERR_OK           0x00
#define FT_ERR_NO_SESSION   0x01
#define FT_ERR_CREATE       0x02
#define FT_ERR_WRITE        0x03
#define FT_ERR_PATH         0x05
#define FT_ERR_NOT_FOUND    0x06
#define FT_ERR_READ         0x07
#define FT_ERR_NO_MEM       0x08
#define FT_ERR_DECODE       0x09
#define FT_ERR_NFC_TIMEOUT  0x10
#define FT_ERR_NFC_AUTH     0x11
#define FT_ERR_NFC_IO       0x12

void send_ack (int sock, uint8_t seq, uint8_t code);
void send_nack(int sock, uint8_t seq, uint8_t code);

// Диспетчер команд. false — команда неизвестна (payload не вычитан вызывающим)
bool handle_command(int sock, uint8_t seq, uint8_t cmd,
                    uint32_t payload_len, uint8_t crc);

#ifdef __cplusplus
}
#endif
