#include "can_obd.h"
#include "shared_types.h"
#include "dtc_lookup.h"
#include "esp_log.h"
#include "driver/twai.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include <string.h>

static const char *TAG = "CAN_OBD";

// OBD2 Mode 01 PIDs — reordonat cu prioritate pe PIDs critici (ca v2 working version)
// Primele PID-uri sunt cele mai importante: RPM, Speed, Throttle
static const uint8_t OBD_PIDS[] = {
    0x0C,   // Engine RPM              — RPM (PRIORITATE 1)
    0x0D,   // Vehicle Speed           — Speed (PRIORITATE 2)
    0x11,   // Throttle Position       — TPS% (PRIORITATE 3)
    0x04,   // Engine Load             — Load%
    0x43,   // Absolute Engine Load    — AbsLoad%
    0x05,   // Coolant Temperature     — Coolant
    0x0F,   // Intake Air Temperature  — IAT
    0x49,   // Accelerator Pedal D     — PedalD%
    0x4A,   // Accelerator Pedal E     — PedalE%
    0x4C,   // Commanded Throttle      — CmdThrot%
    0x10,   // MAF Air Flow Rate       — MAF
    0x0E,   // Timing Advance          — Timing
    0x14,   // O2 Sensor 1 Voltage     — O2V1
    0x15,   // O2 Sensor 2 Voltage     — O2V2
    0x06,   // Short Fuel Trim Bank 1  — STFT
    0x07,   // Long Fuel Trim Bank 1   — LTFT
    0x33,   // Barometric Pressure     — BARO
    0x3C,   // Catalyst Temperature    — CAT_TEMP
    0x30,   // Warmups since clear     — Warmups
    0x31,   // Distance since clear    — DistClear
    0x42,   // Control Module Voltage  — VBAT
};
#define NUM_PIDS (sizeof(OBD_PIDS) / sizeof(OBD_PIDS[0]))

void can_obd_init(void)
{
    // Configurare TWAI cu buffer-uri mari (nu default mic)
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
        (gpio_num_t)GPIO_CAN_TX, (gpio_num_t)GPIO_CAN_RX, TWAI_MODE_NORMAL);
    
    // Creste buffer-urile RX/TX pentru a nu pierde frame-uri
    g_config.rx_queue_len = 100;  // Default e mic, creste
    g_config.tx_queue_len = 100;
    
    twai_timing_config_t  t_config = TWAI_TIMING_CONFIG_500KBITS();
    twai_filter_config_t  f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    ESP_ERROR_CHECK(twai_driver_install(&g_config, &t_config, &f_config));
    ESP_ERROR_CHECK(twai_start());
    ESP_LOGI(TAG, "TWAI initialized — TX=GPIO%d RX=GPIO%d @500kbps, RX queue=%lu, TX queue=%lu",
             GPIO_CAN_TX, GPIO_CAN_RX, g_config.rx_queue_len, g_config.tx_queue_len);
}

// Try to get ANY available OBD response from buffer.
// Returns received PID (0 if none found); A/B/C/D are response bytes 3-6.
// Drains buffer continuously looking for valid OBD responses (like working version).
static uint32_t g_bad_frame_id_count = 0;  // Diagnostic counter
static uint32_t g_rx_frame_count = 0;      // ALL frames
static uint8_t obd_request(uint8_t *a, uint8_t *b, uint8_t *c, uint8_t *d)
{
    twai_message_t resp;
    
    // Drain buffer - check for ANY OBD response from ECU (exactly ID 0x7E8)
    while (twai_receive(&resp, 0) == ESP_OK) {
        g_rx_frame_count++;
        
        // Log first few frames
        if (g_rx_frame_count <= 5 || resp.identifier != 0x7E8) {
            ESP_LOGI(TAG, "[RX] ID=0x%03lX DLC=%d data=[%02X %02X %02X %02X %02X %02X %02X %02X]", 
                     (unsigned long)resp.identifier, resp.data_length_code,
                     resp.data[0], resp.data[1], resp.data[2], resp.data[3],
                     resp.data[4], resp.data[5], resp.data[6], resp.data[7]);
        }
        
        // Log unexpected frame IDs (diagnostic)
        if (resp.identifier != 0x7E8) {
            g_bad_frame_id_count++;
            continue;
        }
        
        // Working version uses exact ID 0x7E8, not range
        // Extract PID and data directly - no length check needed
        uint8_t resp_pid = resp.data[2];
        *a = resp.data[3];
        *b = resp.data[4];
        *c = resp.data[5];
        *d = resp.data[6];
        return resp_pid;
    }
    
    return 0;  // No response in buffer
}

// Send a PID request to ECU
static void obd_send_request(uint8_t pid)
{
    twai_message_t req = {};
    req.identifier       = 0x7DF;
    req.extd             = 0;
    req.data_length_code = 8;
    req.data[0] = 0x02;
    req.data[1] = 0x01;
    req.data[2] = pid;
    
    esp_err_t err = twai_transmit(&req, pdMS_TO_TICKS(10));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "TX FAIL PID 0x%02X: err=%d", pid, err);
    } else {
        // Log first few requests
        static uint32_t req_count = 0;
        if (req_count++ < 3) {
            ESP_LOGI(TAG, "[TX] ID=0x%03X PID=0x%02X", 0x7DF, pid);
        }
    }
}

// Citeste codurile DTC stocate via OBD2 Mode 03 (single-frame, max 2 DTC/frame).
static void read_dtcs(void)
{
    twai_message_t req = {};
    req.identifier       = 0x7DF;
    req.extd             = 0;
    req.data_length_code = 8;
    req.data[0] = 0x01;   // 1 byte de date urmeza
    req.data[1] = 0x03;   // Mode 03: request stored DTCs
    // bytes 2-7 padding zeros

    if (twai_transmit(&req, pdMS_TO_TICKS(10)) != ESP_OK) return;

    twai_message_t resp;
    for (int attempt = 0; attempt < 10; attempt++) {
        if (twai_receive(&resp, pdMS_TO_TICKS(50)) != ESP_OK) return;
        // Filtram raspunsul corect: ECU 0x7E8-0x7EF, mode byte 0x43
        if (resp.identifier < 0x7E8 || resp.identifier > 0x7EF) continue;
        if (resp.data[1] != 0x43) continue;

        uint8_t n = resp.data[2];  // numar DTC raportate de ECU
        if (n > MAX_DTCS) n = MAX_DTCS;

        dtc_data_t tmp = {};
        tmp.read_ok = true;

        // Single frame: bytes 3-7 = max 5 octeti = 2 DTC complete (4 octeti) + 1 rest
        for (uint8_t i = 0; i < n; i++) {
            int idx_a = 3 + i * 2;
            int idx_b = 4 + i * 2;
            if (idx_b >= 8) break;  // depaseste single frame
            uint16_t code = dtc_decode(resp.data[idx_a], resp.data[idx_b]);
            if (code != 0) tmp.codes[tmp.count++] = code;
        }

        if (xSemaphoreTake(g_dtc_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
            g_dtc = tmp;
            xSemaphoreGive(g_dtc_mutex);
        }
        ESP_LOGI("CAN_OBD", "DTC citite: %u coduri active", tmp.count);
        return;
    }
}

void can_obd_task(void *arg)
{
    uint8_t  a, b, c, d;
    uint32_t dtc_cycle = 0;
    uint32_t pid_index = 0;
    uint32_t last_request_ms = 0;
    uint32_t last_display_ms = 0;
    uint32_t responses_count = 0;
    uint32_t requests_sent = 0;
    uint32_t pid_count[20] = {};  // Track responses per PID
    uint32_t can_iteration = 0;

    ESP_LOGI(TAG, "=== PORNIT TASK CAN OBD ===");

    for (;;) {
        can_iteration++;
        uint32_t now_ms = esp_timer_get_time() / 1000;
        
        // Read DTCs once at startup, then every ~30 seconds
        if (dtc_cycle == 0) read_dtcs();
        dtc_cycle = (dtc_cycle + 1) % 1500;

        // AGGRESSIVE buffer draining - read ALL available frames
        // This prevents buffer overflow when ECU sends fast responses
        twai_message_t resp;
        uint32_t drain_count = 0;
        while (twai_receive(&resp, 0) == ESP_OK) {
            drain_count++;
            g_rx_frame_count++;
            
            // Log first few frames to diagnose
            if (g_rx_frame_count <= 5 || resp.identifier != 0x7E8) {
                ESP_LOGI(TAG, "[RX] ID=0x%03lX DLC=%d data=[%02X %02X %02X %02X %02X %02X %02X %02X]", 
                         (unsigned long)resp.identifier, resp.data_length_code,
                         resp.data[0], resp.data[1], resp.data[2], resp.data[3],
                         resp.data[4], resp.data[5], resp.data[6], resp.data[7]);
            }
            
            // Process OBD2 response (0x7E8)
            if (resp.identifier == 0x7E8) {
                uint8_t resp_pid = resp.data[2];
                a = resp.data[3];
                b = resp.data[4];
                c = resp.data[5];
                d = resp.data[6];
                
                responses_count++;
                
                // LOG RAW pentru diagnosticul - vedem exact ce PID-uri vine
                static uint32_t log_counter = 0;
                if (log_counter++ < 100) {  // Primele 100 răspunsuri doar
                    ESP_LOGI(TAG, "[RAW RX] PID=0x%02X A=0x%02X(%3d) B=0x%02X(%3d) C=0x%02X D=0x%02X", 
                             resp_pid, a, a, b, b, c, d);
                } else if (log_counter == 101) {
                    ESP_LOGI(TAG, "[RAW RX] ...logging disabled după 100 frames (spam prevention)");
                }
                
                // Track which PID's we're receiving
                for (int i = 0; i < NUM_PIDS; i++) {
                    if (OBD_PIDS[i] == resp_pid) {
                        pid_count[i]++;
                        break;
                    }
                }
                
                // Parse telemetry
                BaseType_t sem_result = xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(10));
                if (sem_result == pdTRUE) {
                    g_telem.timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000);
                    g_telem.valid        = true;

                    // Use resp_pid (actual received PID), not requested PID
                    switch (resp_pid) {
                        case 0x04: g_telem.engine_load_pct    = a / 2.55f; break;
                        case 0x05: g_telem.coolant_temp_c     = (float)a - 40.0f; break;
                        case 0x06: g_telem.short_fuel_trim_pct = (a - 128.0f) * 100.0f / 128.0f; break;
                        case 0x07: g_telem.long_fuel_trim_pct  = (a - 128.0f) * 100.0f / 128.0f; break;
                        case 0x0C: 
                            g_telem.rpm = ((uint16_t)a * 256u + b) / 4.0f;
                            ESP_LOGI(TAG, "RPM: %.0f (a=0x%02X b=0x%02X)", g_telem.rpm, a, b);
                            break;
                        case 0x0D: g_telem.speed_kmh          = (float)a; break;
                        case 0x0E: g_telem.timing_advance_deg = a / 2.0f - 64.0f; break;
                        case 0x0F: g_telem.intake_temp_c      = (float)a - 40.0f; break;
                        case 0x10: g_telem.maf_g_s            = ((uint16_t)a * 256u + b) / 100.0f; break;
                        case 0x11:
                            g_telem.throttle_pct = a / 2.55f;
                            g_telem.tps_v        = g_telem.throttle_pct * 5.0f / 100.0f;
                            break;
                        case 0x14: g_telem.o2_v1          = a / 200.0f; break;
                        case 0x15: g_telem.o2_v2          = a / 200.0f; break;
                        case 0x30: g_telem.warmups         = a; break;
                        case 0x31: g_telem.dist_clear_km   = (uint16_t)a * 256u + b; break;
                        case 0x42: g_telem.battery_voltage_v = ((uint16_t)a * 256u + b) / 1000.0f; break;
                        case 0x43: g_telem.abs_load_pct    = ((uint16_t)a * 256u + b) / 2.55f; break;
                        case 0x49: g_telem.pedal_d_pct     = a / 2.55f; break;
                        case 0x4A: g_telem.pedal_e_pct     = a / 2.55f; break;
                        case 0x4C: g_telem.cmd_throt_pct   = a / 2.55f; break;
                        default: break;
                    }

                    xSemaphoreGive(g_telem_mutex);
                }
            } else {
                g_bad_frame_id_count++;
            }
        }
        
        // DIAGNOSTIC: Log status every 100 iterations
        if (can_iteration % 100 == 0) {
            ESP_LOGI(TAG, "[CAN_STAT_%lu] Received %lu frames THIS iter. TOTAL RX=0x7E8:%lu BadID:%lu TX:%lu", 
                     can_iteration, drain_count, responses_count, g_bad_frame_id_count, requests_sent);
        }
        
        // Send OBD request every 20ms (optimized din v2 working version)
        if (now_ms - last_request_ms >= 20) {
            last_request_ms = now_ms;
            
            uint8_t pid = OBD_PIDS[pid_index];
            pid_index = (pid_index + 1) % NUM_PIDS;
            
            obd_send_request(pid);
            requests_sent++;
        }

        // Afișare interfață la 200ms (ca v2, mai vizibil/responsive)
        if (now_ms - last_display_ms >= 200) {
            last_display_ms = now_ms;
            
            // Citim snapshot actual
            telemetry_t snap = {};
            if (xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
                snap = g_telem;
                xSemaphoreGive(g_telem_mutex);
            }
            
            // Interfață frumoasă pe serial (1 sec update)
            ESP_LOGI(TAG, "");
            ESP_LOGI(TAG, "╔════════ LIVE TELEMETRY ════════╗");
            ESP_LOGI(TAG, "║ RPM: %6.0f rpm  Viteza: %3.0f km/h    ║", snap.rpm, snap.speed_kmh);
            ESP_LOGI(TAG, "║ T.Racire: %3.0f°C  T.Admis: %3.0f°C      ║", snap.coolant_temp_c, snap.intake_temp_c);
            ESP_LOGI(TAG, "║ Incarcare: %5.1f%%  Throttle: %5.1f%%     ║", snap.engine_load_pct, snap.throttle_pct);
            ESP_LOGI(TAG, "║ O2 Tensiune: %.3f V  MAF: %6.2f g/s     ║", snap.o2_v1, snap.maf_g_s);
            ESP_LOGI(TAG, "║ Baterie: %.2f V  Timing: %6.1f°         ║", snap.battery_voltage_v, snap.timing_advance_deg);
            ESP_LOGI(TAG, "╠════════════════════════════════╣");
            ESP_LOGI(TAG, "║ STATISTICI CAN:                ║");
            ESP_LOGI(TAG, "║  Cereri TX: %lu            ║", requests_sent);
            ESP_LOGI(TAG, "║  Raspunsuri RX (0x7E8): %lu   ║", responses_count);
            ESP_LOGI(TAG, "║  TOTAL Frame-uri RX: %lu      ║", g_rx_frame_count);
            ESP_LOGI(TAG, "║  Frame-uri neașteptate: %lu   ║", g_bad_frame_id_count);
            float success_rate = (requests_sent > 0) ? (responses_count * 100.0f / requests_sent) : 0;
            ESP_LOGI(TAG, "║  Success rate: %.1f%%         ║", success_rate);
            
            // Count recent responses (last second)
            uint32_t recent_rx = 0;
            for (int i = 0; i < NUM_PIDS; i++) {
                recent_rx += pid_count[i];
            }
            ESP_LOGI(TAG, "║  Raspunsuri/sec: %lu           ║", recent_rx);
            
            // Show which PID's we're getting responses for (THIS SECOND ONLY)
            ESP_LOGI(TAG, "╠════════════════════════════════╣");
            ESP_LOGI(TAG, "║ PID-uri primite (ACEASTA SEC): ║");
            uint32_t any_pids = 0;
            for (int i = 0; i < NUM_PIDS; i++) {
                if (pid_count[i] > 0) {
                    ESP_LOGI(TAG, "║  0x%02X: %lu times             ║", OBD_PIDS[i], pid_count[i]);
                    any_pids++;
                }
            }
            if (any_pids == 0) {
                ESP_LOGI(TAG, "║  NIMIC - reception oprит!    ║");
            }
            
            // Check for CAN errors
            twai_status_info_t status;
            twai_get_status_info(&status);
            if (status.state != TWAI_STATE_RUNNING) {
                ESP_LOGW(TAG, "║ ⚠ CAN STATE: %lu (not running) ║", (unsigned long)status.state);
            }
            if (status.tx_error_counter > 0 || status.rx_error_counter > 0) {
                ESP_LOGW(TAG, "║ ⚠ CAN ERRORS TX=%lu RX=%lu     ║", (unsigned long)status.tx_error_counter, (unsigned long)status.rx_error_counter);
            }
            
            // Stare ECU
            bool ecuOnline = (snap.valid && responses_count > 0);
            ESP_LOGI(TAG, "║ Status ECU: %s                 ║", ecuOnline ? "✓ CONECTAT" : "✗ ASTEPT");
            ESP_LOGI(TAG, "╚════════════════════════════════╝");
            ESP_LOGI(TAG, "");
            
            // RESET pid_count for next second
            for (int i = 0; i < NUM_PIDS; i++) {
                pid_count[i] = 0;
            }
        }

        // NO DELAY - loop runs continuously like v2 Arduino sketch!
        // This ensures we drain CAN buffer ASAP without missing responses
    }
}
