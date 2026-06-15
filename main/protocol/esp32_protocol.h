#pragma once
#include <stdint.h>
#include <stddef.h>

// Маркеры кадра. Внутри payload байт 0xFF экранируется парой PROTO_ESC + PROTO_ESC_MARK,
// чтобы не спутать его со стартом/концом пакета.
#define PROTO_START_0   0xFF
#define PROTO_START_1   0x01
#define PROTO_END_0     0xFF
#define PROTO_END_1     0x02
#define PROTO_ESC       0xFF
#define PROTO_ESC_MARK  0x03

// Коды результата операций протокола
typedef enum {
    PROTO_OK            =  0,
    PROTO_ERR_OVERFLOW  = -1,
    PROTO_ERR_CRC       = -2,
    PROTO_ERR_ESC       = -3,
    PROTO_ERR_END       = -4,
    PROTO_ERR_IO        = -5,
} proto_err_t;

// Разобранный заголовок пакета (crc — накопленное значение по заголовку)
typedef struct {
    uint8_t  seq;
    uint8_t  cmd;
    uint32_t payload_len;
    uint8_t  crc;
} proto_header_t;

uint8_t compute_crc8(uint8_t init, const uint8_t *data, size_t len);

// Собирает готовый кадр в out_buf (со стартом, экранированием, CRC и концом)
proto_err_t build_packet(uint8_t seq, uint8_t cmd,
                         const uint8_t *payload, uint32_t payload_len,
                         uint8_t *out_buf, size_t *out_len);

// Приём кадра разбит на этапы: header → payload (читает вызывающий) → tail
proto_err_t proto_read_header(int sock, proto_header_t *hdr);

proto_err_t proto_read_byte(int sock, uint8_t *out, uint8_t *crc);

proto_err_t proto_read_payload(int sock, uint32_t len, uint8_t *crc,
                               uint8_t *dst);

proto_err_t proto_read_tail(int sock, uint8_t crc);
