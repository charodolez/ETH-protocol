#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "pn532_esp32.h"
#include "config.h"

#define TAG "PN532_SPI"

static spi_device_handle_t s_spi;

static void cs_low(void)  { gpio_set_level(PN532_NSS_PIN, 0); }
static void cs_high(void) { gpio_set_level(PN532_NSS_PIN, 1); }

static void spi_rw(uint8_t *data, uint16_t count)
{
    spi_transaction_t t = {};
    t.length    = count * 8;
    t.tx_buffer = data;
    t.rx_buffer = data;
    cs_low();
    spi_device_transmit(s_spi, &t);
    cs_high();
}

int PN532_SPI_ReadData(uint8_t *data, uint16_t count)
{
    uint8_t frame[count + 1];
    frame[0] = PN532_SPI_DATAREAD;
    memset(frame + 1, 0, count);
    vTaskDelay(pdMS_TO_TICKS(5));
    spi_rw(frame, count + 1);
    for (uint16_t i = 0; i < count; i++)
        data[i] = frame[i + 1];
    return PN532_STATUS_OK;
}

int PN532_SPI_WriteData(uint8_t *data, uint16_t count)
{
    uint8_t frame[count + 1];
    frame[0] = PN532_SPI_DATAWRITE;
    memcpy(frame + 1, data, count);
    spi_rw(frame, count + 1);
    return PN532_STATUS_OK;
}

bool PN532_SPI_WaitReady(uint32_t timeout)
{
    uint32_t start = (uint32_t)(esp_timer_get_time() / 1000);
    ESP_LOGI(TAG, "WaitReady start, timeout=%lu", timeout);
    while ((uint32_t)(esp_timer_get_time() / 1000) - start < timeout) {
        vTaskDelay(pdMS_TO_TICKS(10));
        uint8_t s[2] = {PN532_SPI_STATREAD, 0x00};
        spi_rw(s, 2);
        ESP_LOGI(TAG, "Status byte: 0x%02X", s[1]);
        if (s[1] == PN532_SPI_READY)
            return true;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    ESP_LOGE(TAG, "WaitReady timeout");
    return false;
}

int PN532_SPI_Wakeup(void)
{
    uint8_t data = 0x00;
    vTaskDelay(pdMS_TO_TICKS(1000));
    cs_low();
    vTaskDelay(pdMS_TO_TICKS(2));
    spi_rw(&data, 1);
    vTaskDelay(pdMS_TO_TICKS(2));
    cs_high();
    vTaskDelay(pdMS_TO_TICKS(1000));
    return PN532_STATUS_OK;
}

void PN532_SPI_Init(PN532 *pn532)
{
    pn532->reset      = PN532_Reset;
    pn532->read_data  = PN532_SPI_ReadData;
    pn532->write_data = PN532_SPI_WriteData;
    pn532->wait_ready = PN532_SPI_WaitReady;
    pn532->wakeup     = PN532_SPI_Wakeup;
    pn532->log        = PN532_Log;

    gpio_set_direction(PN532_NSS_PIN, GPIO_MODE_OUTPUT);
    gpio_set_direction(PN532_RST_PIN, GPIO_MODE_OUTPUT);
    cs_high();

    spi_bus_config_t buscfg = {};
    buscfg.miso_io_num   = PN532_MISO_PIN;
    buscfg.mosi_io_num   = PN532_MOSI_PIN;
    buscfg.sclk_io_num   = PN532_SCK_PIN;
    buscfg.quadwp_io_num = -1;
    buscfg.quadhd_io_num = -1;
    ESP_ERROR_CHECK(spi_bus_initialize(PN532_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO));
    ESP_LOGI(TAG, "SPI bus initialized");

    spi_device_interface_config_t devcfg = {};
    devcfg.clock_speed_hz = PN532_SPI_CLK;
    devcfg.mode           = 0;
    devcfg.spics_io_num   = -1;
    devcfg.queue_size     = 1;
    devcfg.flags          = SPI_DEVICE_BIT_LSBFIRST;
    ESP_ERROR_CHECK(spi_bus_add_device(PN532_SPI_HOST, &devcfg, &s_spi));
    ESP_LOGI(TAG, "SPI device added");

    ESP_LOGI(TAG, "Resetting...");
    pn532->reset();
    ESP_LOGI(TAG, "Reset done, waking up...");
    pn532->wakeup();
    ESP_LOGI(TAG, "Wakeup done");
}
