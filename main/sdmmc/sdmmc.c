#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "driver/sdspi_host.h"
#include "sdmmc.h"
#include <stdio.h>
#include "sd_pwr_ctrl_by_on_chip_ldo.h"

#define TAG  "SDMMC"

static sdmmc_card_t *s_card = NULL;

// Монтирует SD-карту (4-битный SDMMC) с FAT в SDCARD_MOUNT_POINT
esp_err_t sdmmc_init(void)
{
    ESP_LOGI(TAG, "Initializing SD card...");

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = 20000;
    ESP_LOGI(TAG, "Host configured, freq=%d kHz", host.max_freq_khz);

#if CONFIG_EXAMPLE_SD_PWR_CTRL_LDO_INTERNAL_IO
    sd_pwr_ctrl_ldo_config_t ldo_config = {
        .ldo_chan_id = CONFIG_EXAMPLE_SD_PWR_CTRL_LDO_IO_ID,
    };
    sd_pwr_ctrl_handle_t pwr_ctrl = NULL;
    ESP_ERROR_CHECK(sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr_ctrl));
    host.pwr_ctrl_handle = pwr_ctrl;
    ESP_LOGI(TAG, "Power control initialized");
#endif

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    ESP_LOGI(TAG, "Slot configured, width=%d bits", slot.width);

#if defined(CONFIG_SOC_SDMMC_USE_GPIO_MATRIX) && defined(CONFIG_EXAMPLE_PIN_CLK) && defined(CONFIG_EXAMPLE_PIN_CMD) && defined(CONFIG_EXAMPLE_PIN_D0)
    slot.clk = CONFIG_EXAMPLE_PIN_CLK;
    slot.cmd = CONFIG_EXAMPLE_PIN_CMD;
    slot.d0 = CONFIG_EXAMPLE_PIN_D0;
#if defined(CONFIG_EXAMPLE_SDMMC_BUS_WIDTH_4) && defined(CONFIG_EXAMPLE_PIN_D1) && defined(CONFIG_EXAMPLE_PIN_D2) && defined(CONFIG_EXAMPLE_PIN_D3)
    slot.d1 = CONFIG_EXAMPLE_PIN_D1;
    slot.d2 = CONFIG_EXAMPLE_PIN_D2;
    slot.d3 = CONFIG_EXAMPLE_PIN_D3;
#endif
    ESP_LOGI(TAG, "GPIO matrix configured");
#endif

    esp_vfs_fat_sdmmc_mount_config_t mnt = {
        .format_if_mount_failed = false,
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };
    ESP_LOGI(TAG, "Mount config: max_files=%d, alloc_unit=%d KB",
             mnt.max_files, mnt.allocation_unit_size / 1024);

    esp_err_t ret = esp_vfs_fat_sdmmc_mount(SDCARD_MOUNT_POINT, &host, &slot, &mnt, &s_card);

    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to mount SD card: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "SD card mounted successfully at %s", SDCARD_MOUNT_POINT);
    sdmmc_card_print_info(stdout, s_card);

    return ESP_OK;
}
