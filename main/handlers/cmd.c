#include "cmd.h"
#include "file_transfer.h"
#include "nfc_handler.h"
#include "esp32_protocol.h"
#include "esp_log.h"
#include "lwip/sockets.h"

#define TAG "CMD"

// Отправка короткого ответа с одним байтом кода (ACK/NACK)
static void send_response(int sock, uint8_t seq, uint8_t cmd, uint8_t code)
{
    uint8_t buf[32]; size_t len = 0;
    if (build_packet(seq, cmd, &code, 1, buf, &len) == PROTO_OK)
        send(sock, buf, len, 0);
}

void send_ack(int sock, uint8_t seq, uint8_t code)
{
    send_response(sock, seq, CMD_ACK, code);
}

void send_nack(int sock, uint8_t seq, uint8_t code)
{
    send_response(sock, seq, CMD_NACK, code);
}

// Каждый обработчик сам дочитывает payload и хвост пакета из сокета
bool handle_command(int sock, uint8_t seq, uint8_t cmd,
                    uint32_t payload_len, uint8_t crc)
{
    switch (cmd) {
        case CMD_FT_FILE_WRITE:  handle_file_write (sock, seq, payload_len, crc); return true;
        case CMD_FT_SHOW_FILE:   handle_show_file  (sock, seq, payload_len, crc); return true;
        case CMD_FT_SHOW_IMAGE:  handle_show_image (sock, seq, payload_len, crc); return true;
        case CMD_FT_PLAY_MJPEG:  handle_play_mjpeg (sock, seq, payload_len, crc); return true;
        case CMD_NFC_READ:       handle_nfc_read   (sock, seq, payload_len, crc); return true;
        case CMD_NFC_WRITE:      handle_nfc_write  (sock, seq, payload_len, crc); return true;
        default:                                                                  return false;
    }
}
