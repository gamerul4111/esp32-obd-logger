#include "sd_logger.h"
#include "shared_types.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#if SOC_SDMMC_IO_POWER_EXTERNAL
#include "esp_ldo_regulator.h"
#endif
#include <stdio.h>
#include <string.h>
#include <errno.h>

static const char *TAG = "SD_LOGGER";
static FILE       *s_predict_file = nullptr;
static bool        s_mounted  = false;
static uint32_t    s_predict_counter = 0;  // Counter for predict_1.csv, predict_2.csv, etc.
static bool        s_wifi_connected = false;  // Flag set by WiFi handler
static bool        s_predict_create_attempted = false;  // Prevent repeated fopen() attempts

void sd_logger_init(void)
{
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {};
    mount_config.format_if_mount_failed = false;
    mount_config.max_files              = 10;  // Increased from 5 to support obd_log.csv + predict_X.csv simultaneously
    mount_config.allocation_unit_size   = 16 * 1024;

    sdmmc_card_t *card;
    sdmmc_host_t  host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;  // slot 1 e ocupat de esp_hosted (C6 WiFi)

#if SOC_SDMMC_IO_POWER_EXTERNAL
    // LDO 4 alimenteaza pinii SDMMC slot 0 (SD card) pe Waveshare ESP32-P4-WIFI6.
    //
    // NU folosim sd_pwr_ctrl_new_on_chip_ldo() + pwr_ctrl_handle deoarece:
    //   sd_pwr_ctrl pune LDO-ul in mod "adjustable" si SDMMC driver-ul apeleaza
    //   set_io_voltage(0) in timpul power-cycle-ului de init, setand LDO la 0V.
    //   LDO 4 alimenteaza si GPIO 14-19 (C6 SDIO slot 1), deci 0V ucide WiFi.
    //
    // Solutie: achizitionam LDO 4 cu voltage_mv=3300 si adjustable=false.
    //   LDO ramane fix la 3.3V, SDMMC driver-ul nu mai poate schimba tensiunea,
    //   C6-ul ramane alimentat, SD cardul are curent.
    esp_ldo_channel_config_t ldo_cfg = {};
    ldo_cfg.chan_id    = 4;
    ldo_cfg.voltage_mv = 3300;
    // adjustable = false (implicit 0) — tensiunea e fixa, nu poate fi setata la 0V
    esp_ldo_channel_handle_t ldo_handle = nullptr;
    esp_err_t ldo_ret = esp_ldo_acquire_channel(&ldo_cfg, &ldo_handle);
    if (ldo_ret != ESP_OK) {
        ESP_LOGE(TAG, "LDO 4 init esuat (%s)", esp_err_to_name(ldo_ret));
        return;
    }
    // Nu setam host.pwr_ctrl_handle — SDMMC driver nu va mai face power cycling
#endif

    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.width = 4;
    slot_config.clk   = (gpio_num_t)SD_CLK_GPIO;
    slot_config.cmd   = (gpio_num_t)SD_CMD_GPIO;
    slot_config.d0    = (gpio_num_t)SD_D0_GPIO;
    slot_config.d1    = (gpio_num_t)SD_D1_GPIO;
    slot_config.d2    = (gpio_num_t)SD_D2_GPIO;
    slot_config.d3    = (gpio_num_t)SD_D3_GPIO;
    slot_config.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_err_t ret = esp_vfs_fat_sdmmc_mount(SD_MOUNT_POINT, &host,
                                             &slot_config, &mount_config, &card);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SD mount esuat (%s). Verificati cardul si pull-ups.",
                 esp_err_to_name(ret));
        return;
    }

    s_mounted = true;
    ESP_LOGI(TAG, "SD montat la %s (SDMMC 4-wire)", SD_MOUNT_POINT);
    sdmmc_card_print_info(stdout, card);

    // Scan existing predictN.csv files to continue numbering after reboot
    DIR *dir = opendir(SD_MOUNT_POINT);
    if (dir == nullptr) {
        ESP_LOGW(TAG, "⚠️ opendir(%s) failed, counter stays at 0", SD_MOUNT_POINT);
    } else {
        struct dirent *entry;
        while ((entry = readdir(dir)) != nullptr) {
            ESP_LOGI(TAG, "  found: %s", entry->d_name);
            unsigned long n = 0;
            if ((sscanf(entry->d_name, "predict%lu.csv", &n) == 1 ||
                 sscanf(entry->d_name, "PREDICT%lu.CSV", &n) == 1) && n > s_predict_counter) {
                s_predict_counter = (uint32_t)n;
                ESP_LOGI(TAG, "  → matched predict%lu.csv, counter=%lu", n, (unsigned long)s_predict_counter);
            }
        }
        closedir(dir);
    }
    ESP_LOGI(TAG, "✅ sd_logger_init complete. Next predict file will be predict%lu.csv", (unsigned long)(s_predict_counter + 1));
}

FILE *sd_logger_get_file(void)
{
    return s_predict_file;  // Return current predict file (or nullptr if not created)
}

void sd_logger_get_info(bool *mounted, uint64_t *total_mb, uint64_t *free_mb)
{
    *mounted  = s_mounted;
    *total_mb = 0;
    *free_mb  = 0;
    if (!s_mounted) return;
    uint64_t bytes_total = 0, bytes_free = 0;
    if (esp_vfs_fat_info(SD_MOUNT_POINT, &bytes_total, &bytes_free) == ESP_OK) {
        *total_mb = bytes_total / (1024ULL * 1024ULL);
        *free_mb  = bytes_free  / (1024ULL * 1024ULL);
    }
}

// Find max predict_*.csv iteration and create new one
void sd_logger_rotate_file(void)
{
    if (!s_mounted) {
        ESP_LOGE(TAG, "❌ SD NOT mounted, cannot create predict file");
        return;
    }

    // Increment counter for next predict file (predict_1.csv, predict_2.csv, etc.)
    s_predict_counter++;
    
    char predict_file[256];
    snprintf(predict_file, sizeof(predict_file), SD_MOUNT_POINT "/predict%lu.csv", (unsigned long)s_predict_counter);

    // Small delay to allow FATFS to stabilize after WiFi/other operations
    vTaskDelay(pdMS_TO_TICKS(100));
    
    // Create predict file with counter-based naming
    // (NTP sync is NOT required for file creation - timestamps will be added per-row when writing)
    ESP_LOGI(TAG, "📁 Creating predict file: %s", predict_file);
    
    s_predict_file = fopen(predict_file, "w");
    if (s_predict_file == nullptr) {
        ESP_LOGE(TAG, "❌ Failed to create predict file (errno=%d: %s)", errno, strerror(errno));
        s_predict_counter--;  // Decrement counter on failure
        return;
    }

    // Write CSV header (with Time column first for timestamp per row)
    fprintf(s_predict_file,
        "Time,RPM,Speed,TPS%%,TPS_V,Load%%,AbsLoad%%,Coolant,IAT,MAF,"
        "Timing,PedalD%%,PedalE%%,CmdThrot%%,O2V1,O2V2,STFT,LTFT,"
        "VBAT,Steer,Brake,Warmups,DistClear\n");
    fflush(s_predict_file);
    fsync(fileno(s_predict_file));

    ESP_LOGI(TAG, "🆕 Created predict file: %s (counter=%lu)", predict_file, (unsigned long)s_predict_counter);
}

// Called from WiFi event handler to signal that WiFi connected
void sd_logger_signal_wifi_connected(void)
{
    s_wifi_connected = true;
    ESP_LOGI(TAG, "📡 WiFi connected signal received by sd_logger");
}

void sd_logger_task(void *arg)
{
    const TickType_t interval  = pdMS_TO_TICKS(LOG_INTERVAL_MS);
    TickType_t       last_wake = xTaskGetTickCount();
    bool             first_log = true;
    uint32_t         log_count = 0;
    uint32_t         skip_count = 0;

    ESP_LOGI(TAG, "sd_logger_task started. Waiting for WiFi to create predict_N.csv");

    for (;;) {
        vTaskDelayUntil(&last_wake, interval);

        // Check if WiFi connected signal received and predict file not yet created or attempted
        if (s_wifi_connected && s_predict_file == nullptr && !s_predict_create_attempted) {
            ESP_LOGI(TAG, "✅ WiFi connected signal detected! Creating predict file...");
            s_predict_create_attempted = true;  // Mark that we've attempted creation
            sd_logger_rotate_file();
            if (s_predict_file != nullptr) {
                ESP_LOGI(TAG, "✓ Predict file created successfully!");
                first_log = true;  // Reset first_log flag for new file
            } else {
                ESP_LOGE(TAG, "❌ Failed to create predict file on first attempt (will not retry)");
            }
        }

        // Skip logging if predict file not yet created (waiting for WiFi)
        if (s_predict_file == nullptr) {
            skip_count++;
            if (skip_count % 50 == 0) {
                ESP_LOGI(TAG, "⏳ Waiting for WiFi to create predict file... (skipped %lu cycles)", (unsigned long)skip_count);
            }
            continue;
        }

        // Get telemetry snapshot from global buffer
        telemetry_t snap;
        if (xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(5)) != pdTRUE) {
            if (++skip_count % 50 == 0) {
                ESP_LOGW(TAG, "Semaphore timeout, skipped %lu", (unsigned long)skip_count);
            }
            continue;
        }
        snap = g_telem;
        xSemaphoreGive(g_telem_mutex);

        // DEBUG: Agresiv logging sa vedem ce e invalid
        static uint32_t iter_cnt = 0;
        iter_cnt++;
        if (iter_cnt <= 20 || iter_cnt % 50 == 0) {
            ESP_LOGI(TAG, "[SD_%lu] valid=%d RPM=%.0f Speed=%.0f Throttle=%.1f VBAT=%.2f", 
                     iter_cnt, snap.valid, snap.rpm, snap.speed_kmh, snap.throttle_pct, snap.battery_voltage_v);
        }

        if (!snap.valid) {
            if (iter_cnt <= 20) ESP_LOGW(TAG, "[SD_%lu] ⚠️  INVALID DATA: valid=false — nu se scrie. Asteapta CAN/OBD...", iter_cnt);
            continue;
        }

        // Log first write event
        if (first_log) {
            first_log = false;
            ESP_LOGI(TAG, "CSV LOGGING STARTED! RPM=%.0f Speed=%.0f", snap.rpm, snap.speed_kmh);
        }

        // Formatare timestamp ca "YYYY-MM-DD HH:MM:SS" (NTP sync necesar)
        char time_str[20];
        time_t now = time(nullptr);
        struct tm tm_info;
        localtime_r(&now, &tm_info);
        strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &tm_info);

        // Format CSV row in buffer
        char csv_row[512];
        int row_len = snprintf(csv_row, sizeof(csv_row),
            "%s,%.1f,%.1f,%.1f,%.2f,%.1f,%.1f,%.1f,%.1f,%.2f,"
            "%.1f,%.1f,%.1f,%.1f,%.3f,%.3f,%.1f,%.1f,%.2f,%.1f,%u,%u,%u\n",
            time_str,
            snap.rpm, snap.speed_kmh, snap.throttle_pct, snap.tps_v,
            snap.engine_load_pct, snap.abs_load_pct,
            snap.coolant_temp_c, snap.intake_temp_c, snap.maf_g_s,
            snap.timing_advance_deg,
            snap.pedal_d_pct, snap.pedal_e_pct, snap.cmd_throt_pct,
            snap.o2_v1, snap.o2_v2,
            snap.short_fuel_trim_pct, snap.long_fuel_trim_pct,
            snap.battery_voltage_v,
            snap.steer, (unsigned)snap.brake,
            (unsigned)snap.warmups, (unsigned)snap.dist_clear_km);

        if (row_len <= 0 || row_len >= (int)sizeof(csv_row)) {
            ESP_LOGW(TAG, "CSV row formatting failed! len=%d", row_len);
            continue;
        }

        // Write ONLY to predict_N.csv
        if (s_predict_file != nullptr) {
            int ret = fputs(csv_row, s_predict_file);
            if (ret == EOF) {
                ESP_LOGW(TAG, "fputs to predict%lu failed! errno=%d", (unsigned long)s_predict_counter, errno);
                continue;
            }

            // FLUSH IMEDIAT la disk
            int flush_ret = fflush(s_predict_file);
            if (flush_ret != 0) {
                ESP_LOGW(TAG, "fflush to predict%lu failed! ret=%d", (unsigned long)s_predict_counter, flush_ret);
            }

            // CRITICAL: fsync() forceaza scrierea FIZICA pe card
            int fd = fileno(s_predict_file);
            if (fd >= 0) {
                fsync(fd);
            }
            
            if (log_count <= 5 || log_count % 50 == 0) {
                ESP_LOGI(TAG, "💾 CSV row #%lu written+synced to predict%lu: RPM=%.0f Speed=%.0f",
                         log_count, (unsigned long)s_predict_counter, snap.rpm, snap.speed_kmh);
            }
        }
        
        log_count++;
    }
}
