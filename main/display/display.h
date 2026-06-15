#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include <stdbool.h>

#define DISPLAY_W  800
#define DISPLAY_H  1280

esp_err_t display_init(void);
void      display_show_text(const char *text);
esp_err_t display_show_jpeg(const char *path);
esp_err_t display_show_jpeg_buf(const uint8_t *jpeg_data, size_t jpeg_len);

esp_err_t display_play_mjpeg(const char *path, uint8_t fps,
                              volatile bool *stop_flag);

esp_lcd_panel_handle_t display_get_panel(void);

#ifdef __cplusplus
}
#endif
