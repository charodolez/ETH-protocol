#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FT_MAX_PATH         256
#define FT_RECV_BUF_SIZE    1024
#define FT_MAX_IMAGE_SIZE   (1024 * 1024)

void handle_file_write(int sock, uint8_t seq, uint32_t payload_len, uint8_t crc);
void handle_show_file (int sock, uint8_t seq, uint32_t payload_len, uint8_t crc);
void handle_show_image(int sock, uint8_t seq, uint32_t payload_len, uint8_t crc);
void handle_play_mjpeg(int sock, uint8_t seq, uint32_t payload_len, uint8_t crc);

#ifdef __cplusplus
}
#endif
