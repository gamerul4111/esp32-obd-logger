#include "ml_stub.h"
#include "shared_types.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include <math.h>
#include <string.h>

static const char *TAG = "ML_STUB";

// ── Calibration thresholds ────────────────────────────────────────────────
typedef struct {
    float rpm_max;
    float temp_max;
    float load_max;
    float fuel_trim_range;   // max |short_fuel_trim| considered normal
    float timing_min;
    float timing_max;
} calibration_t;

// Conservative defaults (uncalibrated fallback)
static calibration_t s_calib = {
    .rpm_max         = 3500.0f,
    .temp_max        = 95.0f,
    .load_max        = 70.0f,
    .fuel_trim_range = 10.0f,
    .timing_min      = 5.0f,
    .timing_max      = 35.0f,
};

static bool s_calibrating = false;

static struct {
    float rpm_max;
    float temp_max;
    float load_max;
    float fuel_abs_max;
    float timing_min;
    float timing_max;
    int   samples;
} s_accum;

static void accum_reset(void)
{
    s_accum.rpm_max    = 0.0f;
    s_accum.temp_max   = 0.0f;
    s_accum.load_max   = 0.0f;
    s_accum.fuel_abs_max = 0.0f;
    s_accum.timing_min = 999.0f;
    s_accum.timing_max = -999.0f;
    s_accum.samples    = 0;
}

// ── Scoring helpers ───────────────────────────────────────────────────────

static inline float clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

// Score 0 when value <= threshold; ramps linearly to 1 at threshold*1.2
static float score_high(float value, float threshold)
{
    if (value <= threshold) return 0.0f;
    return clamp01((value - threshold) / (threshold * 0.2f + 0.1f));
}

// Score 0 when value is within [vmin, vmax]; ramps up outside with 15% margin
static float score_range(float value, float vmin, float vmax)
{
    float margin = (vmax - vmin) * 0.15f + 1.0f;
    if (value >= vmin && value <= vmax) return 0.0f;
    if (value < vmin) return clamp01((vmin - value) / margin);
    return clamp01((value - vmax) / margin);
}

// ── Init ──────────────────────────────────────────────────────────────────

void ml_stub_init(void)
{
    gpio_config_t io = {};
    io.pin_bit_mask = (1ULL << GPIO_BOOT_BTN);
    io.mode         = GPIO_MODE_INPUT;
    io.pull_up_en   = GPIO_PULLUP_ENABLE;
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io.intr_type    = GPIO_INTR_DISABLE;
    gpio_config(&io);

    if (xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        g_ml.calibrated = false;
        snprintf(g_ml.status_str, sizeof(g_ml.status_str), "Necalibrat");
        xSemaphoreGive(g_telem_mutex);
    }

    ESP_LOGI(TAG, "ML init (rule-based, necalibrat)");
}

// ── Task ──────────────────────────────────────────────────────────────────

void ml_stub_task(void *arg)
{
    int64_t calib_start_us = 0;
    bool    btn_prev       = true;   // high = released (active-low button)

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));  // 20 Hz

        // ── BOOT button: falling edge starts calibration ─────────────────
        bool btn_now = (bool)gpio_get_level((gpio_num_t)GPIO_BOOT_BTN);
        if (btn_prev && !btn_now && !s_calibrating) {
            ESP_LOGI(TAG, "Calibrare ML inceput — 30 secunde drive normal");
            s_calibrating  = true;
            calib_start_us = esp_timer_get_time();
            accum_reset();
            if (xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
                snprintf(g_ml.status_str, sizeof(g_ml.status_str), "Calibrare...");
                xSemaphoreGive(g_telem_mutex);
            }
        }
        btn_prev = btn_now;

        // ── Calibration data collection (30 s) ───────────────────────────
        if (s_calibrating) {
            telemetry_t snap;
            if (xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
                snap = g_telem;
                xSemaphoreGive(g_telem_mutex);
            }

            if (snap.valid) {
                if (snap.rpm             > s_accum.rpm_max)    s_accum.rpm_max    = snap.rpm;
                if (snap.coolant_temp_c  > s_accum.temp_max)   s_accum.temp_max   = snap.coolant_temp_c;
                if (snap.engine_load_pct > s_accum.load_max)   s_accum.load_max   = snap.engine_load_pct;
                float fa = fabsf(snap.short_fuel_trim_pct);
                if (fa > s_accum.fuel_abs_max) s_accum.fuel_abs_max = fa;
                if (snap.timing_advance_deg < s_accum.timing_min) s_accum.timing_min = snap.timing_advance_deg;
                if (snap.timing_advance_deg > s_accum.timing_max) s_accum.timing_max = snap.timing_advance_deg;
                s_accum.samples++;
            }

            int64_t elapsed_ms = (esp_timer_get_time() - calib_start_us) / 1000;
            if (elapsed_ms >= 30000) {
                s_calibrating = false;
                if (s_accum.samples > 10) {
                    // Add headroom so normal driving stays inside the envelope
                    s_calib.rpm_max         = s_accum.rpm_max    * 1.10f;
                    s_calib.temp_max        = s_accum.temp_max   + 5.0f;
                    s_calib.load_max        = s_accum.load_max   * 1.15f;
                    s_calib.fuel_trim_range = s_accum.fuel_abs_max * 1.50f;
                    s_calib.timing_min      = s_accum.timing_min - 5.0f;
                    s_calib.timing_max      = s_accum.timing_max + 5.0f;
                    ESP_LOGI(TAG, "Calibrare completa: RPM_max=%.0f Temp_max=%.1f Load_max=%.1f",
                             s_calib.rpm_max, s_calib.temp_max, s_calib.load_max);
                    if (xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
                        g_ml.calibrated = true;
                        snprintf(g_ml.status_str, sizeof(g_ml.status_str), "Calibrat OK");
                        xSemaphoreGive(g_telem_mutex);
                    }
                } else {
                    ESP_LOGW(TAG, "Calibrare esuata — date insuficiente (%d esantioane)", s_accum.samples);
                }
            }
            continue;
        }

        // ── Inference — 5 rule-based modules ─────────────────────────────
        telemetry_t snap;
        if (xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(10)) != pdTRUE) continue;
        snap = g_telem;
        xSemaphoreGive(g_telem_mutex);

        if (!snap.valid) continue;

        float s_rpm    = score_high(snap.rpm,              s_calib.rpm_max);
        float s_temp   = score_high(snap.coolant_temp_c,   s_calib.temp_max);
        float s_load   = score_high(snap.engine_load_pct,  s_calib.load_max);
        float s_fuel   = clamp01(fabsf(snap.short_fuel_trim_pct) /
                                  (s_calib.fuel_trim_range + 0.1f));
        float s_timing = score_range(snap.timing_advance_deg,
                                     s_calib.timing_min, s_calib.timing_max);

        float total   = (s_rpm + s_temp + s_load + s_fuel + s_timing) / 5.0f;
        bool  anomaly = total > 0.3f;

        if (xSemaphoreTake(g_telem_mutex, pdMS_TO_TICKS(10)) != pdTRUE) continue;
        g_ml.anomaly_score = total;
        g_ml.is_anomaly    = anomaly;
        g_ml.score_rpm     = s_rpm;
        g_ml.score_temp    = s_temp;
        g_ml.score_load    = s_load;
        g_ml.score_fuel    = s_fuel;
        g_ml.score_timing  = s_timing;

        if (!g_ml.calibrated) {
            snprintf(g_ml.status_str, sizeof(g_ml.status_str), "Necalibrat");
        } else if (anomaly) {
            snprintf(g_ml.status_str, sizeof(g_ml.status_str), "ANOMALIE DETECTATA!");
        } else {
            snprintf(g_ml.status_str, sizeof(g_ml.status_str), "Normal");
        }
        xSemaphoreGive(g_telem_mutex);
    }
}
