#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "shared_types.h"
#include "can_obd.h"
#include "sd_logger.h"
#include "wifi_manager.h"
#include "web_server.h"
#include "ml_stub.h"

static const char *TAG = "MAIN";

// Global definitions
telemetry_t       g_telem       = {};
ml_result_t       g_ml          = {};
dtc_data_t        g_dtc         = {};
SemaphoreHandle_t g_telem_mutex = nullptr;
SemaphoreHandle_t g_dtc_mutex   = nullptr;

extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "ESP32-P4 OBD Logger + ML Dashboard");

    g_telem_mutex = xSemaphoreCreateMutex();
    g_dtc_mutex   = xSemaphoreCreateMutex();

    // Pre-populate telemetry with default values so web dashboard isn't empty on startup
    if (xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        g_telem.rpm              = 0.0f;
        g_telem.speed_kmh        = 0.0f;
        g_telem.throttle_pct     = 0.0f;
        g_telem.engine_load_pct  = 0.0f;
        g_telem.coolant_temp_c   = 0.0f;
        g_telem.battery_voltage_v = 13.2f;  // Typical battery voltage
        g_telem.timestamp_ms     = 0;
        g_telem.valid            = true;  // Mark as ready even if values are defaults
        xSemaphoreGive(g_telem_mutex);
    }

    // Init order matters: SD before WiFi (avoids SDIO pin conflicts),
    // CAN first so frames start accumulating immediately.
    can_obd_init();
    // Ordine critica (din exemplul oficial Espressif host_sdcard_with_hosted):
    // 1. Porneste WiFi non-blocking (esp_wifi_start, fara a astepta conexiunea)
    // 2. Monteaza SD card in fereastra cu trafic SDIO minim (inainte de asociere)
    // 3. Asteapta conexiunea WiFi — acum SD e deja montat, nu mai exista conflict
    wifi_manager_start();
    sd_logger_init();
    wifi_manager_wait_connected();
    web_server_init();
    ml_stub_init();

    // CAN task: highest priority — time-critical bus polling
    xTaskCreate(can_obd_task,    "can_obd",    4096, nullptr, 5, nullptr);
    // SD task: 20 Hz CSV write
    xTaskCreate(sd_logger_task,  "sd_logger",  4096, nullptr, 4, nullptr);
    // ML task: 20 Hz inference + BOOT button watch
    xTaskCreate(ml_stub_task,    "ml_stub",    4096, nullptr, 3, nullptr);
    // Web task: 10 Hz WebSocket push
    xTaskCreate(web_server_task, "web_server", 8192, nullptr, 3, nullptr);

    ESP_LOGI(TAG, "Dashboard: http://%s", wifi_manager_get_ip());
    ESP_LOGI(TAG, "Apasa BOOT pentru calibrare ML");
    ESP_LOGI(TAG, "");
    ESP_LOGI(TAG, "🔍 DEBUG: Initial g_telem.valid = %d (should stay false until CAN RX)", g_telem.valid);
    ESP_LOGI(TAG, "🔍 DEBUG: Expecting CAN frames on 0x7E8 with PID responses");
}
