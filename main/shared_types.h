#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

// ── GPIO Pin Assignments ───────────────────────────────────────────────────
#define GPIO_CAN_TX     20
#define GPIO_CAN_RX     21

#define SD_CLK_GPIO     43
#define SD_CMD_GPIO     44
#define SD_D0_GPIO      39
#define SD_D1_GPIO      40
#define SD_D2_GPIO      41
#define SD_D3_GPIO      42

#define GPIO_BOOT_BTN   35   // active-low, internal pull-up

// ── WiFi Credentials ─────────────────────────────────────────────────────
// Set via: idf.py menuconfig → OBD Logger Configuration
#define WIFI_SSID       CONFIG_EXAMPLE_WIFI_SSID
#define WIFI_PASSWORD   CONFIG_EXAMPLE_WIFI_PASSWORD

// ── SD Mount Point ────────────────────────────────────────────────────────
#define SD_MOUNT_POINT  "/sdcard"
// (predict_N.csv files created on WiFi connection, no permanent obd_log.csv)

// ── Logging Rate ──────────────────────────────────────────────────────────
#define LOG_RATE_HZ         20
#define LOG_INTERVAL_MS     (1000 / LOG_RATE_HZ)

// ── Telemetry Struct — coloane CSV: Time,RPM,Speed,TPS%,TPS_V,Load%,AbsLoad%,
//    Coolant,IAT,MAF,Timing,PedalD%,PedalE%,CmdThrot%,O2V1,O2V2,STFT,LTFT,
//    VBAT,Steer,Brake,Warmups,DistClear
typedef struct {
    float    rpm;                  // PID 0x0C  — RPM
    float    speed_kmh;            // PID 0x0D  — Speed
    float    throttle_pct;         // PID 0x11  — TPS%
    float    tps_v;                // derived   — TPS_V  (throttle_pct * 5 / 100)
    float    engine_load_pct;      // PID 0x04  — Load%
    float    abs_load_pct;         // PID 0x43  — AbsLoad%
    float    coolant_temp_c;       // PID 0x05  — Coolant
    float    intake_temp_c;        // PID 0x0F  — IAT
    float    maf_g_s;              // PID 0x10  — MAF
    float    timing_advance_deg;   // PID 0x0E  — Timing
    float    pedal_d_pct;          // PID 0x49  — PedalD%
    float    pedal_e_pct;          // PID 0x4A  — PedalE%
    float    cmd_throt_pct;        // PID 0x4C  — CmdThrot%
    float    o2_v1;                // PID 0x14  — O2V1
    float    o2_v2;                // PID 0x15  — O2V2
    float    short_fuel_trim_pct;  // PID 0x06  — STFT
    float    long_fuel_trim_pct;   // PID 0x07  — LTFT
    float    battery_voltage_v;    // PID 0x42  — VBAT
    float    steer;                // CAN bus   — Steer  (default 0)
    uint8_t  brake;                // CAN bus   — Brake  (default 0)
    uint8_t  warmups;              // PID 0x30  — Warmups
    uint16_t dist_clear_km;        // PID 0x31  — DistClear
    uint32_t timestamp_ms;
    bool     valid;
} telemetry_t;

// ── ML Result Struct ──────────────────────────────────────────────────────
typedef struct {
    float anomaly_score;        // 0.0 = normal, 1.0 = anomaly
    bool  is_anomaly;
    bool  calibrated;
    char  status_str[48];
    // Per-module scores (0.0 – 1.0)
    float score_rpm;
    float score_temp;
    float score_load;
    float score_fuel;
    float score_timing;
} ml_result_t;

// ── DTC Struct ────────────────────────────────────────────────────────────
#define MAX_DTCS 10

typedef struct {
    uint16_t codes[MAX_DTCS];  // coduri DTC brute (ex. P0335 = 0x0335)
    uint8_t  count;            // numar de coduri active
    bool     read_ok;          // true dupa primul citit Mode 03 cu succes
} dtc_data_t;

// ── Globals (defined in main.cpp) ─────────────────────────────────────────
extern telemetry_t       g_telem;
extern ml_result_t       g_ml;
extern dtc_data_t        g_dtc;
extern SemaphoreHandle_t g_telem_mutex;
extern SemaphoreHandle_t g_dtc_mutex;
