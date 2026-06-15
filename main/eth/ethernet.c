#include "ethernet.h"

#include <string.h>
#include "esp_log.h"
#include "esp_eth.h"
#include "esp_eth_mac.h"
#include "esp_eth_phy.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static const char *TAG = "ETH";

#define ETH_MDC_GPIO        31
#define ETH_MDIO_GPIO       52
#define ETH_PHY_ADDR        1
#define ETH_PHY_RESET_GPIO  51
#define ETH_RMII_CLK_GPIO   50

static EventGroupHandle_t s_eth_event_group;
#define ETH_CONNECTED_BIT       BIT0
#define ETH_CONNECT_TIMEOUT_MS  15000

static esp_netif_t *s_eth_netif = NULL;
static char s_ip_str[16] = "0.0.0.0";

static void eth_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data)
{
    if (base == ETH_EVENT) {
        switch (id) {
            case ETHERNET_EVENT_CONNECTED:
                ESP_LOGI(TAG, "Кабель подключён");
                xEventGroupSetBits(s_eth_event_group, ETH_CONNECTED_BIT);
                break;
            case ETHERNET_EVENT_DISCONNECTED:
                ESP_LOGI(TAG, "Кабель отключён");
                break;
            case ETHERNET_EVENT_START:
                ESP_LOGI(TAG, "Ethernet запущен");
                break;
            default:
                break;
        }
    }
}

// Поднимает Ethernet (RMII + PHY IP101) со статическим IP и ждёт линка
esp_err_t ethernet_init(void)
{
    s_eth_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_config_t cfg = ESP_NETIF_DEFAULT_ETH();
    s_eth_netif = esp_netif_new(&cfg);

    ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT,
                    ESP_EVENT_ANY_ID, &eth_event_handler, NULL));

    eth_esp32_emac_config_t emac_cfg = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac_cfg.smi_gpio.mdc_num  = ETH_MDC_GPIO;
    emac_cfg.smi_gpio.mdio_num = ETH_MDIO_GPIO;
    emac_cfg.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
    emac_cfg.clock_config.rmii.clock_gpio = ETH_RMII_CLK_GPIO;

    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac_cfg,
                             &(eth_mac_config_t)ETH_MAC_DEFAULT_CONFIG());

    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.phy_addr       = ETH_PHY_ADDR;
    phy_cfg.reset_gpio_num = ETH_PHY_RESET_GPIO;

    esp_eth_phy_t *phy = esp_eth_phy_new_ip101(&phy_cfg);

    esp_eth_config_t eth_cfg = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth_handle = NULL;
    ESP_ERROR_CHECK(esp_eth_driver_install(&eth_cfg, &eth_handle));

    esp_eth_netif_glue_handle_t glue = esp_eth_new_netif_glue(eth_handle);
    ESP_ERROR_CHECK(esp_netif_attach(s_eth_netif, glue));

    // Статический IP: выключаем DHCP-клиент и задаём адрес вручную
    esp_netif_ip_info_t ip_info = {
        .ip.addr      = ESP_IP4TOADDR(192, 168, 1, 2),
        .gw.addr      = ESP_IP4TOADDR(192, 168, 1, 1),
        .netmask.addr = ESP_IP4TOADDR(255, 255, 255, 0),
    };
    ESP_ERROR_CHECK(esp_netif_dhcpc_stop(s_eth_netif));
    ESP_ERROR_CHECK(esp_netif_set_ip_info(s_eth_netif, &ip_info));

    snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&ip_info.ip));

    ESP_ERROR_CHECK(esp_eth_start(eth_handle));

    ESP_LOGI(TAG, "Ожидание подключения кабеля (таймаут %d мс)...", ETH_CONNECT_TIMEOUT_MS);
    EventBits_t bits = xEventGroupWaitBits(
        s_eth_event_group, ETH_CONNECTED_BIT,
        pdFALSE, pdTRUE, pdMS_TO_TICKS(ETH_CONNECT_TIMEOUT_MS));

    if (!(bits & ETH_CONNECTED_BIT)) {
        ESP_LOGE(TAG, "Кабель не подключён!");
        return ESP_ERR_TIMEOUT;
    }

    ESP_LOGI(TAG, "IP: %s", s_ip_str);
    return ESP_OK;
}

void ethernet_get_ip(char *buf, size_t len)
{
    snprintf(buf, len, "%s", s_ip_str);
}
