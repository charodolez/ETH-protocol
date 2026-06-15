#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "pn532_esp32.h"
#include "config.h"

static i2c_master_bus_handle_t pn532_bus_handle;
static i2c_master_dev_handle_t pn532_dev_handle;

#define PN532_I2C_READY      (0x01)
#define PN532_I2C_ADDRESS    (0x48 >> 1)
#define PN532_FRAME_BUF_SIZE  264

int PN532_Reset(void) {
    gpio_set_level(PN532_RST_PIN, 1);
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(PN532_RST_PIN, 0);
    vTaskDelay(pdMS_TO_TICKS(500));
    gpio_set_level(PN532_RST_PIN, 1);
    vTaskDelay(pdMS_TO_TICKS(100));
    return PN532_STATUS_OK;
}

void PN532_Log(const char* log) {
    ESP_LOGI("PN532", "%s", log);
}

static esp_err_t i2c_read(uint8_t* data, uint16_t count) {
    return i2c_master_receive(pn532_dev_handle, data, count, 1000);
}

static esp_err_t i2c_write(uint8_t* data, uint16_t count) {
    return i2c_master_transmit(pn532_dev_handle, data, count, 1000);
}

int PN532_I2C_ReadData(uint8_t* data, uint16_t count) {
    uint8_t status = 0x00;
    uint8_t frame[PN532_FRAME_BUF_SIZE];
    if (count + 1 > PN532_FRAME_BUF_SIZE)
        return PN532_STATUS_ERROR;
    if (i2c_read(&status, 1) != ESP_OK)
        return PN532_STATUS_ERROR;
    if (status != PN532_I2C_READY)
        return PN532_STATUS_ERROR;
    if (i2c_read(frame, count + 1) != ESP_OK)
        return PN532_STATUS_ERROR;
    for (uint16_t i = 0; i < count; i++)
        data[i] = frame[i + 1];
    return PN532_STATUS_OK;
}

int PN532_I2C_WriteData(uint8_t* data, uint16_t count) {
    if (i2c_write(data, count) != ESP_OK)
        return PN532_STATUS_ERROR;
    return PN532_STATUS_OK;
}

bool PN532_I2C_WaitReady(uint32_t timeout) {
    uint8_t status = 0x00;
    uint32_t tickstart = (uint32_t)(esp_timer_get_time() / 1000);
    while ((uint32_t)(esp_timer_get_time() / 1000) - tickstart < timeout) {
        if (gpio_get_level(PN532_REQ_PIN) == 0) {
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        if (i2c_read(&status, 1) == ESP_OK && status == PN532_I2C_READY)
            return true;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return false;
}

int PN532_I2C_Wakeup(void) {
    uint8_t dummy = 0x00;
    i2c_write(&dummy, 1);
    vTaskDelay(pdMS_TO_TICKS(500));
    return PN532_STATUS_OK;
}

void PN532_I2C_Init(PN532* pn532) {
    pn532->reset      = PN532_Reset;
    pn532->read_data  = PN532_I2C_ReadData;
    pn532->write_data = PN532_I2C_WriteData;
    pn532->wait_ready = PN532_I2C_WaitReady;
    pn532->wakeup     = PN532_I2C_Wakeup;
    pn532->log        = PN532_Log;

    gpio_set_direction(PN532_REQ_PIN, GPIO_MODE_INPUT);
    gpio_set_direction(PN532_RST_PIN, GPIO_MODE_OUTPUT);

    i2c_master_bus_config_t bus_config = {};
    bus_config.i2c_port          = PN532_I2C_PORT;
    bus_config.sda_io_num        = PN532_SDA_PIN;
    bus_config.scl_io_num        = PN532_SCL_PIN;
    bus_config.clk_source        = I2C_CLK_SRC_DEFAULT;
    bus_config.glitch_ignore_cnt = 7;
    bus_config.flags.enable_internal_pullup = true;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &pn532_bus_handle));

    i2c_device_config_t dev_config = {};
    dev_config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_config.device_address  = PN532_I2C_ADDRESS;
    dev_config.scl_speed_hz    = PN532_I2C_FREQ_HZ;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(pn532_bus_handle, &dev_config, &pn532_dev_handle));

    vTaskDelay(pdMS_TO_TICKS(10));
    pn532->reset();
    pn532->wakeup();
}
