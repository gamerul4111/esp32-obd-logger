#include "wifi_manager.h"
#include "shared_types.h"
#include "sd_logger.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include <string.h>

static const char *TAG = "WIFI";

#define WIFI_CONNECTED_BIT  BIT0
#define WIFI_FAIL_BIT       BIT1
#define WIFI_MAX_RETRY      10
#define WIFI_TIMEOUT_MS     30000

static EventGroupHandle_t s_wifi_event_group;
static char               s_ip_str[16] = "0.0.0.0";
static int                s_retry_num  = 0;

static void event_handler(void *arg, esp_event_base_t event_base,
                           int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_num < WIFI_MAX_RETRY) {
            esp_wifi_connect();
            s_retry_num++;
            ESP_LOGW(TAG, "Retry WiFi (%d/%d)...", s_retry_num, WIFI_MAX_RETRY);
        } else {
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGI(TAG, "✅ WiFi conectat! IP=%s", s_ip_str);
        s_retry_num = 0;

        // Porneste SNTP pentru a obtine ora reala (necesara pentru coloana Time din CSV)
        esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        esp_netif_sntp_init(&sntp_cfg);
        ESP_LOGI(TAG, "SNTP pornit — sincronizare ora cu pool.ntp.org");

        // Signal sd_logger_task that WiFi is connected (predict file creation will happen in task)
        sd_logger_signal_wifi_connected();

        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

// Faza 1: initializeaza stack-ul si porneste WiFi (non-blocking).
// SD card trebuie montat DUPA aceasta functie si INAINTE de wifi_manager_wait_connected().
void wifi_manager_start(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    s_wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, nullptr, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, nullptr, nullptr));

    wifi_config_t wifi_config = {};
    strncpy((char *)wifi_config.sta.ssid,     WIFI_SSID,
            sizeof(wifi_config.sta.ssid) - 1);
    strncpy((char *)wifi_config.sta.password,  WIFI_PASSWORD,
            sizeof(wifi_config.sta.password) - 1);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA_PSK;  // accept WPA/WPA2/WPA3
    wifi_config.sta.pmf_cfg.capable  = true;
    wifi_config.sta.pmf_cfg.required = false;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));

    ESP_LOGI(TAG, "Pornire WiFi (non-blocking), conectare la '%s'...", WIFI_SSID);
    ESP_ERROR_CHECK(esp_wifi_start());
    // Returneaza imediat — conexiunea se face in background
}

// Faza 2: asteapta conexiunea (cu timeout). Apeleaza DUPA sd_logger_init().
void wifi_manager_wait_connected(void)
{
    ESP_LOGI(TAG, "Asteptare conexiune WiFi (timeout %d ms)...", WIFI_TIMEOUT_MS);
    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
                                            WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                            pdFALSE, pdFALSE,
                                            pdMS_TO_TICKS(WIFI_TIMEOUT_MS));
    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "WiFi gata. IP=%s", s_ip_str);
    } else if (bits & WIFI_FAIL_BIT) {
        ESP_LOGW(TAG, "WiFi: conexiune esuata, continuand offline");
    } else {
        ESP_LOGW(TAG, "WiFi: timeout, continuand offline");
    }
}

// Varianta completa (pentru compatibilitate) — apeleaza ambele faze secvential
void wifi_manager_init(void)
{
    wifi_manager_start();
    wifi_manager_wait_connected();
}

const char *wifi_manager_get_ip(void)
{
    return s_ip_str;
}
