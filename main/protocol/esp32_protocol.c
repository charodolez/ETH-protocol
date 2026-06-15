#include "esp32_protocol.h"
#include "esp_log.h"
#include "lwip/sockets.h"
#include <string.h>
#include <errno.h>

#define TAG "PROTO"

// Таблица для CRC8
static const uint8_t s_crc8_table[256] = {
    0x00,0x07,0x0E,0x09,0x1C,0x1B,0x12,0x15,0x38,0x3F,0x36,0x31,0x24,0x23,0x2A,0x2D,
    0x70,0x77,0x7E,0x79,0x6C,0x6B,0x62,0x65,0x48,0x4F,0x46,0x41,0x54,0x53,0x5A,0x5D,
    0xE0,0xE7,0xEE,0xE9,0xFC,0xFB,0xF2,0xF5,0xD8,0xDF,0xD6,0xD1,0xC4,0xC3,0xCA,0xCD,
    0x90,0x97,0x9E,0x99,0x8C,0x8B,0x82,0x85,0xA8,0xAF,0xA6,0xA1,0xB4,0xB3,0xBA,0xBD,
    0xC7,0xC0,0xC9,0xCE,0xDB,0xDC,0xD5,0xD2,0xFF,0xF8,0xF1,0xF6,0xE3,0xE4,0xED,0xEA,
    0xB7,0xB0,0xB9,0xBE,0xAB,0xAC,0xA5,0xA2,0x8F,0x88,0x81,0x86,0x93,0x94,0x9D,0x9A,
    0x27,0x20,0x29,0x2E,0x3B,0x3C,0x35,0x32,0x1F,0x18,0x11,0x16,0x03,0x04,0x0D,0x0A,
    0x57,0x50,0x59,0x5E,0x4B,0x4C,0x45,0x42,0x6F,0x68,0x61,0x66,0x73,0x74,0x7D,0x7A,
    0x89,0x8E,0x87,0x80,0x95,0x92,0x9B,0x9C,0xB1,0xB6,0xBF,0xB8,0xAD,0xAA,0xA3,0xA4,
    0xF9,0xFE,0xF7,0xF0,0xE5,0xE2,0xEB,0xEC,0xC1,0xC6,0xCF,0xC8,0xDD,0xDA,0xD3,0xD4,
    0x69,0x6E,0x67,0x60,0x75,0x72,0x7B,0x7C,0x51,0x56,0x5F,0x58,0x4D,0x4A,0x43,0x44,
    0x19,0x1E,0x17,0x10,0x05,0x02,0x0B,0x0C,0x21,0x26,0x2F,0x28,0x3D,0x3A,0x33,0x34,
    0x4E,0x49,0x40,0x47,0x52,0x55,0x5C,0x5B,0x76,0x71,0x78,0x7F,0x6A,0x6D,0x64,0x63,
    0x3E,0x39,0x30,0x37,0x22,0x25,0x2C,0x2B,0x06,0x01,0x08,0x0F,0x1A,0x1D,0x14,0x13,
    0xAE,0xA9,0xA0,0xA7,0xB2,0xB5,0xBC,0xBB,0x96,0x91,0x98,0x9F,0x8A,0x8D,0x84,0x83,
    0xDE,0xD9,0xD0,0xD7,0xC2,0xC5,0xCC,0xCB,0xE6,0xE1,0xE8,0xEF,0xFA,0xFD,0xF4,0xF3
};

// Вычисление CRC8
uint8_t compute_crc8(uint8_t init, const uint8_t *data, size_t len)
{
    uint8_t crc = init;
    for (size_t i = 0; i < len; i++)
        crc = s_crc8_table[crc ^ data[i]];
    return crc;
}

// Чтение 1 байта с декодированием и вычислением CRC8
proto_err_t proto_read_byte(int sock, uint8_t *out, uint8_t *crc)
{
    uint8_t b;
    if (recv(sock, &b, 1, MSG_WAITALL) != 1) return PROTO_ERR_IO;

    if (b == PROTO_ESC) {
        uint8_t mark;
        if (recv(sock, &mark, 1, MSG_WAITALL) != 1) return PROTO_ERR_IO;
        if (mark != PROTO_ESC_MARK) return PROTO_ERR_ESC;
        b = PROTO_ESC;
    }

    *out = b;
    *crc = s_crc8_table[*crc ^ b];
    return PROTO_OK;
}

// Кодирование 1 байта
static inline size_t encode_byte(uint8_t *buf, size_t pos, uint8_t b)
{
    if (b == PROTO_ESC) { 
        buf[pos++] = PROTO_ESC; 
        buf[pos++] = PROTO_ESC_MARK; 
    }
    else                  
        buf[pos++] = b;

    return pos;
}

// Кодирование массива байтов
static inline size_t encode_array(uint8_t *buf, size_t pos, 
                                   const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++)
        pos = encode_byte(buf, pos, data[i]);
    return pos;
}

// Построение пакета для отправки по ETH
proto_err_t build_packet(uint8_t seq, uint8_t cmd,
                          const uint8_t *payload, uint32_t payload_len,
                          uint8_t *out_buf, size_t *out_len)
{
    size_t pos = 0;
    out_buf[pos++] = PROTO_START_0;
    out_buf[pos++] = PROTO_START_1;

    uint8_t len_bytes[4] = {
        (uint8_t)(payload_len >> 24), (uint8_t)(payload_len >> 16),
        (uint8_t)(payload_len >>  8), (uint8_t)(payload_len),
    };

    uint8_t crc = compute_crc8(0x00, len_bytes, 4);
    crc = compute_crc8(crc, &seq, 1);
    crc = compute_crc8(crc, &cmd, 1);
    if (payload_len > 0 && payload)
        crc = compute_crc8(crc, payload, payload_len);

    pos = encode_array(out_buf, pos, len_bytes, 4);
    pos = encode_byte (out_buf, pos, seq);
    pos = encode_byte (out_buf, pos, cmd);
    if (payload_len > 0 && payload)
        pos = encode_array(out_buf, pos, payload, payload_len);
    pos = encode_byte (out_buf, pos, crc);

    out_buf[pos++] = PROTO_END_0;
    out_buf[pos++] = PROTO_END_1;

    *out_len = pos;
    return PROTO_OK;
}


// Чтение полезных данных из пакета, отправленного по TCP. Чтение происходит кусками по 1кб. 
// Для декодирования используется флаг, потому что FF 03 может быть разделено по разным кускам
proto_err_t proto_read_payload(int sock, uint32_t len, uint8_t *crc,
                               uint8_t *dst)
{
    uint8_t raw[1024];
    uint32_t decoded     = 0;
    bool     pending_esc = false;

    while (decoded < len) {
        uint32_t want = len - decoded;
        if (want > sizeof(raw)) 
            want = sizeof(raw);

        ssize_t n = recv(sock, raw, (size_t)want, MSG_WAITALL);
        if (n <= 0) 
            return PROTO_ERR_IO;

        for (ssize_t i = 0; i < n; i++) {
            uint8_t b = raw[i];

            if (pending_esc) {
                if (b != PROTO_ESC_MARK) return PROTO_ERR_ESC;
                b = PROTO_ESC;
                pending_esc = false;
            } else if (b == PROTO_ESC) {
                pending_esc = true;
                continue;
            }

            *crc = s_crc8_table[*crc ^ b];
            if (dst)
                dst[decoded] = b;
            decoded++;
        }
    }

    return PROTO_OK;
}

// Поиск и чтение начала пакета
proto_err_t proto_read_header(int sock, proto_header_t *hdr)
{
    uint8_t b0, b1;
    if (recv(sock, &b0, 1, MSG_WAITALL) != 1) return PROTO_ERR_IO;
    while (1) {
        if (recv(sock, &b1, 1, MSG_WAITALL) != 1) return PROTO_ERR_IO;
        if (b0 == PROTO_START_0 && b1 == PROTO_START_1) break;
        b0 = b1;
    }

    uint8_t crc = 0x00;
    uint8_t raw[6];
    for (int i = 0; i < 6; i++) {
        proto_err_t err = proto_read_byte(sock, &raw[i], &crc);
        if (err != PROTO_OK) return err;
    }

    hdr->payload_len = ((uint32_t)raw[0] << 24) | ((uint32_t)raw[1] << 16)
                     | ((uint32_t)raw[2] <<  8) |  (uint32_t)raw[3];
    hdr->seq = raw[4];
    hdr->cmd = raw[5];
    hdr->crc = crc;

    return PROTO_OK;
}

// Чтение конца пакета и проверка CRC
proto_err_t proto_read_tail(int sock, uint8_t crc)
{
    uint8_t recv_crc, dummy_crc = 0;
    proto_err_t err = proto_read_byte(sock, &recv_crc, &dummy_crc);
    if (err != PROTO_OK) return err;

    uint8_t end[2];
    if (recv(sock, &end[0], 1, MSG_WAITALL) != 1 ||
        recv(sock, &end[1], 1, MSG_WAITALL) != 1) return PROTO_ERR_IO;
    if (end[0] != PROTO_END_0 || end[1] != PROTO_END_1) return PROTO_ERR_END;

    if (recv_crc != crc) {
        ESP_LOGW(TAG, "CRC mismatch: recv=0x%02X calc=0x%02X", recv_crc, crc);
        return PROTO_ERR_CRC;
    }

    return PROTO_OK;
}