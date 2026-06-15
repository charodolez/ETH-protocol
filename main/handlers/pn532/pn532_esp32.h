#ifndef PN532_ESP32_H
#define PN532_ESP32_H

#include "pn532.h"
#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

int  PN532_Reset(void);
void PN532_Log(const char* log);

void PN532_I2C_Init(PN532* dev);
int  PN532_I2C_ReadData(uint8_t* data, uint16_t count);
int  PN532_I2C_WriteData(uint8_t* data, uint16_t count);
bool PN532_I2C_WaitReady(uint32_t timeout);
int  PN532_I2C_Wakeup(void);

void PN532_SPI_Init(PN532* dev);
int  PN532_SPI_ReadData(uint8_t* data, uint16_t count);
int  PN532_SPI_WriteData(uint8_t* data, uint16_t count);
bool PN532_SPI_WaitReady(uint32_t timeout);
int  PN532_SPI_Wakeup(void);

#ifdef __cplusplus
}
#endif

#endif
