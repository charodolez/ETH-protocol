#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void nfc_init        (void);
void nfc_event_task  (void *arg);
void handle_nfc_read (int sock, uint8_t seq, uint32_t payload_len, uint8_t crc);
void handle_nfc_write(int sock, uint8_t seq, uint32_t payload_len, uint8_t crc);

#ifdef __cplusplus
}
#endif
