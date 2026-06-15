#include "display.h"

#include "esp_log.h"
#include "esp_ldo_regulator.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_jd9365_10_1.h"
#include "esp_lvgl_port.h"
#include "esp_heap_caps.h"
#include "driver/jpeg_decode.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "lvgl.h"

#include <stdio.h>
#include <string.h>

#define TAG          "DISPLAY"
#define LCD_RST_GPIO  27
#define MAX_IMG_DIM   4096

#define JPEG_BUF_SIZE  (256 * 1024)

static esp_lcd_panel_handle_t     s_panel        = NULL;
static esp_lcd_panel_io_handle_t  s_dbi_io       = NULL;
static lv_display_t              *s_lv_disp      = NULL;
static lv_obj_t                  *s_label        = NULL;
static jpeg_decoder_handle_t      s_jpeg_decoder = NULL;
static SemaphoreHandle_t          s_flush_done   = NULL;

// ISR завершения передачи кадра — отдаёт семафор, разблокируя следующую отрисовку
static bool on_flush_done_cb(esp_lcd_panel_handle_t panel,
                              esp_lcd_dpi_panel_event_data_t *edata,
                              void *user_ctx)
{
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)user_ctx, &wake);
    return wake == pdTRUE;
}

// Инициализация: питание MIPI → DSI → панель JD9365 → JPEG-декодер → LVGL
esp_err_t display_init(void)
{
    ESP_LOGI(TAG, "Initializing display...");

    esp_ldo_channel_handle_t ldo_mipi = NULL;
    ESP_ERROR_CHECK(esp_ldo_acquire_channel(
        &(esp_ldo_channel_config_t){ .chan_id = 3, .voltage_mv = 2500 }, &ldo_mipi));
    ESP_LOGI(TAG, "MIPI LDO initialized");

    esp_lcd_dsi_bus_handle_t dsi_bus = NULL;
    esp_lcd_dsi_bus_config_t bus_cfg = JD9365_PANEL_BUS_DSI_2CH_CONFIG();
    ESP_ERROR_CHECK(esp_lcd_new_dsi_bus(&bus_cfg, &dsi_bus));
    ESP_LOGI(TAG, "DSI bus initialized");

    esp_lcd_dbi_io_config_t dbi_cfg = JD9365_PANEL_IO_DBI_CONFIG();
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_dbi(dsi_bus, &dbi_cfg, &s_dbi_io));
    ESP_LOGI(TAG, "Panel I/O initialized");

    esp_lcd_dpi_panel_config_t dpi =
        JD9365_800_1280_PANEL_60HZ_DPI_CONFIG(LCD_COLOR_PIXEL_FORMAT_RGB565);
    dpi.dpi_clock_freq_mhz             = 30;
    dpi.video_timing.hsync_front_porch = 120;
    dpi.video_timing.vsync_front_porch = 100;
    dpi.num_fbs                        = 1;
    dpi.flags.use_dma2d                = true;

    jd9365_vendor_config_t vendor = {
        .flags.use_mipi_interface = 1,
        .mipi_config = {
            .lane_num   = 2,
            .dsi_bus    = dsi_bus,
            .dpi_config = &dpi,
        },
    };

    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = LCD_RST_GPIO,
        .rgb_ele_order  = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config  = &vendor,
    };

    ESP_ERROR_CHECK(esp_lcd_new_panel_jd9365(s_dbi_io, &panel_cfg, &s_panel));
    ESP_LOGI(TAG, "Panel driver initialized");

    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
    ESP_LOGI(TAG, "Display enabled");

    s_flush_done = xSemaphoreCreateBinary();
    xSemaphoreGive(s_flush_done);

    esp_lcd_dpi_panel_event_callbacks_t dpi_cbs = {
        .on_color_trans_done = on_flush_done_cb,
    };
    ESP_ERROR_CHECK(
        esp_lcd_dpi_panel_register_event_callbacks(s_panel, &dpi_cbs, s_flush_done));

    jpeg_decode_engine_cfg_t jpeg_eng_cfg = { .timeout_ms = 5000 };
    if (jpeg_new_decoder_engine(&jpeg_eng_cfg, &s_jpeg_decoder) != ESP_OK) {
        ESP_LOGE(TAG, "jpeg_new_decoder_engine failed");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "HW JPEG decoder initialized");

    const lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_ERROR_CHECK(lvgl_port_init(&lvgl_cfg));

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle     = s_dbi_io,
        .panel_handle  = s_panel,
        .buffer_size   = DISPLAY_W * DISPLAY_H,
        .double_buffer = true,
        .hres          = DISPLAY_W,
        .vres          = DISPLAY_H,
        .monochrome    = false,
        .color_format  = LV_COLOR_FORMAT_RGB565,
        .rotation = {
            .swap_xy  = false,
            .mirror_x = false,
            .mirror_y = false,
        },
        .flags = {
            .buff_dma    = false,
            .buff_spiram = true,
            .swap_bytes  = false,
        },
    };

    const lvgl_port_display_dsi_cfg_t dsi_cfg = {
        .flags = {
            .avoid_tearing = false,
        },
    };

    s_lv_disp = lvgl_port_add_disp_dsi(&disp_cfg, &dsi_cfg);
    if (!s_lv_disp) {
        ESP_LOGE(TAG, "lvgl_port_add_disp_dsi failed");
        return ESP_FAIL;
    }

    if (lvgl_port_lock(0)) {
        lv_obj_t *scr = lv_display_get_screen_active(s_lv_disp);
        lv_obj_set_style_bg_color(scr, lv_color_black(), 0);

        s_label = lv_label_create(scr);
        lv_label_set_long_mode(s_label, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(s_label, DISPLAY_W - 40);
        lv_obj_align(s_label, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_text_color(s_label, lv_color_white(), 0);
        lv_obj_set_style_text_align(s_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(s_label, &lv_font_montserrat_14, 0);
        lv_label_set_text(s_label, "");

        lvgl_port_unlock();
    }

    ESP_LOGI(TAG, "LVGL ready");
    return ESP_OK;
}

void display_show_text(const char *text)
{
    if (!s_label) {
        ESP_LOGW(TAG, "display_show_text called before display_init");
        return;
    }

    if (lvgl_port_lock(0)) {
        lv_label_set_text(s_label, text ? text : "");
        lv_obj_align(s_label, LV_ALIGN_CENTER, 0, 0);
        lvgl_port_unlock();
    }
}

esp_lcd_panel_handle_t display_get_panel(void)
{
    return s_panel;
}

// Декодирует JPEG из памяти и выводит по центру экрана (поля заливает чёрным)
esp_err_t display_show_jpeg_buf(const uint8_t *jpeg_data, size_t jpeg_len)
{
    if (!s_panel || !s_jpeg_decoder || !s_flush_done)
        return ESP_ERR_INVALID_STATE;

    // Проверка сигнатуры JPEG (SOI = FF D8)
    if (!jpeg_data || jpeg_len < 2 || jpeg_data[0] != 0xFF || jpeg_data[1] != 0xD8) {
        ESP_LOGE(TAG, "show_jpeg_buf: not a JPEG");
        return ESP_ERR_INVALID_ARG;
    }

    jpeg_decode_picture_info_t pic_info = {0};
    esp_err_t ret = jpeg_decoder_get_info(jpeg_data, (uint32_t)jpeg_len, &pic_info);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "jpeg_decoder_get_info: %s", esp_err_to_name(ret));
        return ret;
    }

    uint32_t iw = pic_info.width;
    uint32_t ih = pic_info.height;

    if (iw == 0 || ih == 0 || iw > MAX_IMG_DIM || ih > MAX_IMG_DIM) {
        ESP_LOGE(TAG, "bad JPEG dims %"PRIu32"x%"PRIu32, iw, ih);
        return ESP_ERR_INVALID_ARG;
    }

    // Буфер вывода RGB565 (2 байта/пиксель), размер выровнен по 256 для DMA
    uint32_t out_sz = (iw * ih * 2 + 255) & ~255u;
    uint8_t *dbuf = heap_caps_aligned_alloc(256, out_sz,
                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!dbuf) {
        ESP_LOGE(TAG, "OOM dbuf %"PRIu32, out_sz);
        return ESP_ERR_NO_MEM;
    }

    jpeg_decode_cfg_t dcfg = {
        .output_format = JPEG_DECODE_OUT_FORMAT_RGB565,
        .rgb_order     = JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
    };
    uint32_t decoded_sz = 0;
    ret = jpeg_decoder_process(s_jpeg_decoder, &dcfg,
                               jpeg_data, (uint32_t)jpeg_len,
                               dbuf, out_sz, &decoded_sz);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "jpeg_decoder_process: %s", esp_err_to_name(ret));
        heap_caps_free(dbuf);
        return ret;
    }

    int x0 = ((int)DISPLAY_W  - (int)iw) / 2; if (x0 < 0) x0 = 0;
    int y0 = ((int)DISPLAY_H - (int)ih) / 2; if (y0 < 0) y0 = 0;

    // Если картинка меньше экрана — заранее заливаем фон чёрным полосами по 32 строки
    if (iw < DISPLAY_W || ih < DISPLAY_H) {
        const uint32_t FILL_LINES = 32;
        uint32_t block_sz = DISPLAY_W * FILL_LINES * 2;
        uint16_t *black = heap_caps_malloc(block_sz, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        if (black) {
            memset(black, 0, block_sz);
            for (int y = 0; y < DISPLAY_H; y += (int)FILL_LINES) {
                int rows = (y + (int)FILL_LINES > DISPLAY_H)
                           ? (DISPLAY_H - y) : (int)FILL_LINES;
                xSemaphoreTake(s_flush_done, portMAX_DELAY);
                esp_lcd_panel_draw_bitmap(s_panel, 0, y, DISPLAY_W, y + rows, black);
            }
            heap_caps_free(black);
        }
    }

    xSemaphoreTake(s_flush_done, portMAX_DELAY);
    esp_lcd_panel_draw_bitmap(s_panel, x0, y0,
                              x0 + (int)iw, y0 + (int)ih, (uint16_t *)dbuf);
    heap_caps_free(dbuf);
    ESP_LOGI(TAG, "show_jpeg_buf OK %"PRIu32"x%"PRIu32" @(%d,%d)", iw, ih, x0, y0);
    return ESP_OK;
}

// Читает JPEG-файл с SD целиком в PSRAM и выводит на экран
esp_err_t display_show_jpeg(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return ESP_ERR_NOT_FOUND;

    fseek(fp, 0, SEEK_END);
    size_t fsize = (size_t)ftell(fp);
    rewind(fp);

    if (fsize == 0 || fsize > JPEG_BUF_SIZE) {
        fclose(fp);
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t *jbuf = heap_caps_malloc(fsize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!jbuf) { fclose(fp); return ESP_ERR_NO_MEM; }

    size_t rd = fread(jbuf, 1, fsize, fp);
    fclose(fp);

    esp_err_t ret = (rd == fsize)
                    ? display_show_jpeg_buf(jbuf, fsize)
                    : ESP_FAIL;
    heap_caps_free(jbuf);
    return ret;
}

// Воспроизведение MJPEG с SD. Формат файла: [size:4BE][jpeg]… подряд до EOF.
// fps=0 — без задержек; stop_flag (если задан) прерывает цикл.
esp_err_t display_play_mjpeg(const char *path, uint8_t fps,
                              volatile bool *stop_flag)
{
    if (!s_panel || !s_jpeg_decoder || !s_flush_done)
        return ESP_ERR_INVALID_STATE;

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        ESP_LOGE(TAG, "play_mjpeg: cannot open %s", path);
        return ESP_ERR_NOT_FOUND;
    }

    uint8_t *frame_buf = heap_caps_malloc(JPEG_BUF_SIZE,
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!frame_buf) {
        fclose(fp);
        ESP_LOGE(TAG, "play_mjpeg: OOM frame_buf");
        return ESP_ERR_NO_MEM;
    }

    const TickType_t frame_ticks = (fps > 0)
        ? pdMS_TO_TICKS(1000u / fps)
        : 0;

    uint32_t frame_count = 0;
    esp_err_t ret = ESP_OK;

    while (1) {
        if (stop_flag && *stop_flag) {
            ESP_LOGI(TAG, "play_mjpeg: stopped by flag at frame %"PRIu32, frame_count);
            break;
        }

        // Размер очередного кадра; короткое чтение на границе кадра = конец файла
        uint8_t hdr[4];
        if (fread(hdr, 1, 4, fp) != 4) {
            if (!feof(fp)) {
                ESP_LOGE(TAG, "play_mjpeg: read error at frame %"PRIu32, frame_count);
                ret = ESP_FAIL;
            }
            break;
        }

        uint32_t frame_size = ((uint32_t)hdr[0] << 24) | ((uint32_t)hdr[1] << 16)
                            | ((uint32_t)hdr[2] <<  8) |  (uint32_t)hdr[3];

        if (frame_size == 0 || frame_size > JPEG_BUF_SIZE) {
            ESP_LOGE(TAG, "play_mjpeg: bad frame size %"PRIu32" at frame %"PRIu32,
                     frame_size, frame_count);
            ret = ESP_ERR_INVALID_SIZE;
            break;
        }

        TickType_t t0 = xTaskGetTickCount();

        if (fread(frame_buf, 1, frame_size, fp) != frame_size) {
            ESP_LOGE(TAG, "play_mjpeg: short read frame %"PRIu32, frame_count);
            ret = ESP_FAIL;
            break;
        }

        ret = display_show_jpeg_buf(frame_buf, frame_size);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "play_mjpeg: decode error at frame %"PRIu32": %s",
                     frame_count, esp_err_to_name(ret));
            ret = ESP_OK;  // битый кадр пропускаем, воспроизведение продолжаем
        }

        frame_count++;

        // Выдержка до целевого FPS с учётом времени декодирования кадра
        if (frame_ticks > 0) {
            TickType_t elapsed = xTaskGetTickCount() - t0;
            if (elapsed < frame_ticks)
                vTaskDelay(frame_ticks - elapsed);
        }
    }

    heap_caps_free(frame_buf);
    fclose(fp);

    ESP_LOGI(TAG, "play_mjpeg: done, %"PRIu32" frames", frame_count);
    return ret;
}
