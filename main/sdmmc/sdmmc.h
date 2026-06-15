#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include "esp_err.h"

#define SDCARD_MOUNT_POINT  "/sdcard"

esp_err_t sdmmc_init(void);

#ifdef __cplusplus
}
#endif
