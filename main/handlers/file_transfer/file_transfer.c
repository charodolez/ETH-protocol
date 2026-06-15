#include "cmd.h"
#include "esp32_protocol.h"
#include "file_transfer.h"
#include "display.h"
#include "sdmmc.h"

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "lwip/sockets.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <errno.h>

#define TAG                 "FT"
#define SHOW_FILE_MAX_SIZE  (64 * 1024)

// Преобразует результат вывода на дисплей в ACK/NACK клиенту
static void send_display_result(int sock, uint8_t seq, esp_err_t ret)
{
    if      (ret == ESP_ERR_NOT_FOUND) send_nack(sock, seq, FT_ERR_NOT_FOUND);
    else if (ret != ESP_OK)            send_nack(sock, seq, FT_ERR_READ);
    else                               send_ack (sock, seq, FT_ERR_OK);
}

// Дочитывает остаток payload и хвост (чтобы не сбить поток), затем шлёт NACK
static void drain_and_nack(int sock, uint8_t seq, uint32_t remaining,
                           uint8_t *crc, uint8_t err_code)
{
    proto_read_payload(sock, remaining, crc, NULL);
    proto_read_tail(sock, *crc);
    send_nack(sock, seq, err_code);
}


// Создаёт все промежуточные каталоги пути
static esp_err_t mkdirs(const char *path)
{
    char tmp[FT_MAX_PATH];
    strlcpy(tmp, path, sizeof(tmp));
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0777) != 0 && errno != EEXIST) {
                ESP_LOGE(TAG, "mkdir(%s): %s", tmp, strerror(errno));
                return ESP_FAIL;
            }
            *p = '/';
        }
    }
    return ESP_OK;
}


// Читает путь из пакета
static proto_err_t read_path(int sock, uint32_t path_len, uint8_t *crc,
                              char *full_path, size_t full_path_size)
{
    int prefix_len = snprintf(full_path, full_path_size, "%s/", SDCARD_MOUNT_POINT);
    char    *dst   = full_path + prefix_len;
    uint32_t avail = (uint32_t)(full_path_size - (size_t)prefix_len - 1);

    uint32_t read_len = path_len < avail ? path_len : avail;

    proto_err_t err = proto_read_payload(sock, read_len, crc, (uint8_t *)dst);
    if (err != PROTO_OK) return err;

    dst[read_len] = '\0';

    if (path_len > read_len)
        err = proto_read_payload(sock, path_len - read_len, crc, NULL);

    return err;
}

// Пишет файл на SD потоком
void handle_file_write(int sock, uint8_t seq,
                               uint32_t payload_len, uint8_t crc)
{
    if (payload_len < 5) {
        drain_and_nack(sock, seq, payload_len, &crc, FT_ERR_PATH);
        return;
    }

    uint8_t sz[4];
    if (proto_read_payload(sock, 4, &crc, sz) != PROTO_OK) return;
    uint32_t file_size = ((uint32_t)sz[0] << 24) | ((uint32_t)sz[1] << 16)
                       | ((uint32_t)sz[2] <<  8) |  (uint32_t)sz[3];

    if (payload_len < 4 + file_size + 1) {
        drain_and_nack(sock, seq, payload_len - 4, &crc, FT_ERR_PATH);
        return;
    }
    uint32_t path_len = payload_len - 4 - file_size;

    char full_path[FT_MAX_PATH];
    if (read_path(sock, path_len, &crc, full_path, sizeof(full_path)) != PROTO_OK) return;

    ESP_LOGI(TAG, "FILE_WRITE: %s (%"PRIu32" bytes)", full_path, file_size);

    if (mkdirs(full_path) != ESP_OK) {
        drain_and_nack(sock, seq, file_size, &crc, FT_ERR_CREATE);
        return;
    }

    FILE *fp = fopen(full_path, "wb");
    if (!fp) {
        drain_and_nack(sock, seq, file_size, &crc, FT_ERR_CREATE);
        return;
    }

    // Принимаем данные блоками и сразу сбрасываем на SD
    uint8_t  buf[FT_RECV_BUF_SIZE];
    uint32_t remaining = file_size;
    bool     ok = true;

    while (remaining > 0 && ok) {
        uint32_t chunk = remaining < sizeof(buf) ? remaining : (uint32_t)sizeof(buf);
        if (proto_read_payload(sock, chunk, &crc, buf) != PROTO_OK) { ok = false; break; }
        if (fwrite(buf, 1, chunk, fp) != chunk)                      { ok = false; break; }
        remaining -= chunk;
    }

    fflush(fp);
    fclose(fp);

    // Обрыв связи или ошибка записи — удаляем недописанный файл
    if (!ok) {
        remove(full_path);
        return;
    }

    // Не сошёлся CRC/конец пакета — файл считаем повреждённым
    if (proto_read_tail(sock, crc) != PROTO_OK) {
        remove(full_path);
        return;
    }

    ESP_LOGI(TAG, "FILE_WRITE: OK %s", full_path);
    send_ack(sock, seq, FT_ERR_OK);
}

// Читает текстовый файл с SD и выводит на дисплей
void handle_show_file(int sock, uint8_t seq,
                              uint32_t payload_len, uint8_t crc)
{
    char full_path[FT_MAX_PATH];
    if (read_path(sock, payload_len, &crc, full_path, sizeof(full_path)) != PROTO_OK) return;
    if (proto_read_tail(sock, crc) != PROTO_OK) return;

    FILE *fp = fopen(full_path, "r");
    if (!fp) { send_nack(sock, seq, FT_ERR_NOT_FOUND); return; }

    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    rewind(fp);

    if (size <= 0 || size > SHOW_FILE_MAX_SIZE) {
        fclose(fp);
        send_nack(sock, seq, FT_ERR_READ);
        return;
    }

    char *text = heap_caps_malloc((size_t)size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!text) { fclose(fp); send_nack(sock, seq, FT_ERR_NO_MEM); return; }

    size_t rd = fread(text, 1, (size_t)size, fp);
    fclose(fp);

    if (rd != (size_t)size) { heap_caps_free(text); send_nack(sock, seq, FT_ERR_READ); return; }

    text[size] = '\0';
    display_show_text(text);
    heap_caps_free(text);
    send_ack(sock, seq, FT_ERR_OK);
}

// Выводит JPEG с SD на дисплей
void handle_show_image(int sock, uint8_t seq,
                               uint32_t payload_len, uint8_t crc)
{
    char full_path[FT_MAX_PATH];
    if (read_path(sock, payload_len, &crc, full_path, sizeof(full_path)) != PROTO_OK) return;
    if (proto_read_tail(sock, crc) != PROTO_OK) return;

    ESP_LOGI(TAG, "SHOW_IMAGE: %s", full_path);

    send_display_result(sock, seq, display_show_jpeg(full_path));
}

// Выводит MJPEG с SD на дисплей Первый ACK — старт, второй — завершение
void handle_play_mjpeg(int sock, uint8_t seq,
                               uint32_t payload_len, uint8_t crc)
{
    if (payload_len < 2) {
        drain_and_nack(sock, seq, payload_len, &crc, FT_ERR_PATH);
        return;
    }

    uint8_t fps = 0;
    if (proto_read_byte(sock, &fps, &crc) != PROTO_OK) return;

    char full_path[FT_MAX_PATH];
    if (read_path(sock, payload_len - 1, &crc, full_path, sizeof(full_path)) != PROTO_OK) return;
    if (proto_read_tail(sock, crc) != PROTO_OK) return;

    ESP_LOGI(TAG, "PLAY_MJPEG: %s fps=%u", full_path, fps);

    send_ack(sock, seq, FT_ERR_OK);  // воспроизведение началось

    // Блокирующее воспроизведение до конца файла, затем итоговый ACK/NACK
    send_display_result(sock, seq, display_play_mjpeg(full_path, fps, NULL));
}
