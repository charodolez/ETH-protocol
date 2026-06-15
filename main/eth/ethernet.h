#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include "esp_err.h"


esp_err_t ethernet_init(void);

void ethernet_get_ip(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
