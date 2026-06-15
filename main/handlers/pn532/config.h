#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"

#define PN532_RST_PIN   GPIO_NUM_4
#define PN532_REQ_PIN   GPIO_NUM_5

#define PN532_MISO_PIN  GPIO_NUM_48
#define PN532_MOSI_PIN  GPIO_NUM_53
#define PN532_SCK_PIN   GPIO_NUM_47
#define PN532_NSS_PIN   GPIO_NUM_26
#define PN532_SPI_HOST  SPI3_HOST
#define PN532_SPI_CLK   1000000

#define PN532_SDA_PIN       GPIO_NUM_7
#define PN532_SCL_PIN       GPIO_NUM_8
#define PN532_I2C_PORT      I2C_NUM_0
#define PN532_I2C_FREQ_HZ   100000
