# Sistem OBD2 Logger + Dashboard — Documentație Funcționare

**Platformă:** ESP32-P4 (Waveshare ESP32-P4-WIFI6)  
**Framework:** ESP-IDF ≥ 5.3  
**Stare:** funcțional pre-ML (logging, dashboard, DTC)

---

## 1. Arhitectura generală

```
┌──────────────────────────────────────────────────────────────────┐
│                          ESP32-P4                                │
│                                                                  │
│  ┌─────────────┐   CAN/TWAI   ┌──────────────────────────────┐  │
│  │   can_obd   │◄────────────►│  ECU vehicul (OBD2 port)     │  │
│  │  (Task P5)  │              └──────────────────────────────┘  │
│  └──────┬──────┘                                                 │
│         │ g_telem / g_dtc (mutex)                                │
│  ┌──────▼──────┐  ┌─────────────┐  ┌──────────────────────────┐ │
│  │  sd_logger  │  │  ml_stub    │  │     web_server           │ │
│  │  (Task P4)  │  │  (Task P3)  │  │     (Task P3)            │ │
│  │  20 Hz CSV  │  │  20 Hz ML   │  │  10 Hz WebSocket JSON    │ │
│  └──────┬──────┘  └─────────────┘  └──────────────────────────┘ │
│         │                                      ▲                 │
│  ┌──────▼──────┐              ┌────────────────┘                 │
│  │   SD Card   │              │  WiFi STA + NTP (pool.ntp.org)   │
│  │  obd_log.csv│              └──────────────────────────────────┘
│  └─────────────┘                                                 │
└──────────────────────────────────────────────────────────────────┘
```

---

## 2. Hardware utilizat

| Componentă | Detalii |
|---|---|
| Microcontroller | ESP32-P4, dual-core 400 MHz |
| Modul WiFi | ESP32-C6 integrat (via esp_hosted, SDIO slot 1) |
| Transceiver CAN | Conectat pe GPIO 26 (TX) / GPIO 27 (RX), 500 kbps |
| Card SD | SDMMC 4-wire pe slot 0 (GPIO 39-44), LDO 4 @ 3.3V |
| Buton calibrare | GPIO 35 (BOOT, active-low) |

### Pinout SD Card (SDMMC slot 0)
| Semnal | GPIO |
|---|---|
| CLK | 43 |
| CMD | 44 |
| D0 | 39 |
| D1 | 40 |
| D2 | 41 |
| D3 | 42 |

---

## 3. Fișiere sursă și rolul lor

```
main/
├── main.cpp          — Entry point, inițializare și creare task-uri
├── shared_types.h    — Structuri de date globale și define-uri hardware
├── can_obd.cpp/.h    — Citire OBD2 via CAN (Mode 01 PIDs + Mode 03 DTC)
├── sd_logger.cpp/.h  — Montare SD, scriere CSV la 20 Hz
├── wifi_manager.cpp/.h — Conectare WiFi STA + sincronizare NTP
├── web_server.cpp/.h — Server HTTP + WebSocket dashboard
├── ml_stub.cpp/.h    — Modul ML rule-based (anomalie detecție)
├── dtc_lookup.cpp/.h — Dicționar DTC (~170 coduri) + decodare OBD2
└── CMakeLists.txt    — Configurare build IDF
```

---

## 4. Fluxul de date

### 4.1 Ordinea de inițializare (critică)

```
app_main()
  │
  ├─ can_obd_init()          — TWAI driver pornit (GPIO 26/27, 500kbps)
  ├─ wifi_manager_start()    — WiFi pornit non-blocking (fără a aștepta)
  ├─ sd_logger_init()        — SD montat în fereastra cu trafic SDIO minim
  ├─ wifi_manager_wait_connected() — Așteptare IP (timeout 30s)
  │     └─ [la IP_EVENT] esp_netif_sntp_init() → NTP pool.ntp.org
  ├─ web_server_init()       — HTTP server pe portul 80
  └─ ml_stub_init()          — Configurare GPIO buton + stare ML
```

> **De ce această ordine?** ESP32-P4 folosește același LDO 4 (3.3V) atât pentru SDMMC slot 0 (SD card) cât și pentru SDIO slot 1 (ESP32-C6 WiFi). Dacă SDMMC driver-ul ar face power-cycling în timpul negocierii WiFi, ar tăia alimentarea C6-ului. Soluția: LDO 4 achiziționat cu `voltage_mv=3300, adjustable=false` (tensiune fixă) și SD montat înainte ca WiFi să se asocieze.

### 4.2 Task-uri FreeRTOS

| Task | Prioritate | Stack | Frecvență | Rol |
|---|---|---|---|---|
| `can_obd_task` | 5 (cea mai mare) | 4096 | continuu | Polling OBD2 PIDs + DTC |
| `sd_logger_task` | 4 | 4096 | 20 Hz | Scriere rând CSV |
| `ml_stub_task` | 3 | 4096 | 20 Hz | Calcul scor anomalie |
| `web_server_task` | 3 | 8192 | 10 Hz | Push JSON WebSocket |

---

## 5. Modul CAN/OBD2 (`can_obd.cpp`)

### 5.1 PIDs citite (Mode 01)

| PID | Câmp struct | Coloană CSV | Formula decodare |
|---|---|---|---|
| 0x04 | `engine_load_pct` | Load% | A / 2.55 |
| 0x05 | `coolant_temp_c` | Coolant | A − 40 |
| 0x06 | `short_fuel_trim_pct` | STFT | (A−128)×100/128 |
| 0x07 | `long_fuel_trim_pct` | LTFT | (A−128)×100/128 |
| 0x0C | `rpm` | RPM | (A×256+B) / 4 |
| 0x0D | `speed_kmh` | Speed | A |
| 0x0E | `timing_advance_deg` | Timing | A/2 − 64 |
| 0x0F | `intake_temp_c` | IAT | A − 40 |
| 0x10 | `maf_g_s` | MAF | (A×256+B) / 100 |
| 0x11 | `throttle_pct` + `tps_v` | TPS% + TPS_V | A/2.55 ; ×5/100 |
| 0x14 | `o2_v1` | O2V1 | A / 200 |
| 0x15 | `o2_v2` | O2V2 | A / 200 |
| 0x30 | `warmups` | Warmups | A |
| 0x31 | `dist_clear_km` | DistClear | A×256+B |
| 0x42 | `battery_voltage_v` | VBAT | (A×256+B) / 1000 |
| 0x43 | `abs_load_pct` | AbsLoad% | (A×256+B) / 2.55 |
| 0x49 | `pedal_d_pct` | PedalD% | A / 2.55 |
| 0x4A | `pedal_e_pct` | PedalE% | A / 2.55 |
| 0x4C | `cmd_throt_pct` | CmdThrot% | A / 2.55 |

> `TPS_V` este derivat din `TPS%` cu formula `throttle_pct × 5.0 / 100.0` (nu e un PID separat).  
> `Steer` și `Brake` nu au PIDs OBD2 standard — rămân 0 implicit.

### 5.2 Citire DTC (Mode 03)

La fiecare ~30 de cicluri de PIDs (~30 secunde), task-ul trimite o cerere Mode 03:

```
Request  → CAN ID 0x7DF : [0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00]
Response ← CAN ID 0x7E8 : [N, 0x43, count, DTC1_A, DTC1_B, DTC2_A, DTC2_B, ...]
```

Fiecare DTC este 2 octeți. Decodare:
- Biți 15–14: sistem (`00`=P, `01`=C, `10`=B, `11`=U)
- Biți 13–12: tip (0=SAE standard, 1=manufacturer specific, etc.)
- Biți 11–0: cifre cod (ex. P0335 → `0x0335`)

Limitare: single-frame CAN = max **2 DTC complete** per răspuns. Vehiculele cu mai mult de 2 coduri simultane ar necesita implementare ISO-TP multi-frame.

---

## 6. Logging pe SD (`sd_logger.cpp`)

### 6.1 Fișier generat
- **Cale:** `/sdcard/obd_log.csv`
- **Mod deschidere:** append (`"a"`) — datele se acumulează între reporniri
- **Header scris:** o singură dată, dacă fișierul e gol la deschidere

### 6.2 Format CSV — 23 coloane

```
Time,RPM,Speed,TPS%,TPS_V,Load%,AbsLoad%,Coolant,IAT,MAF,Timing,PedalD%,PedalE%,CmdThrot%,O2V1,O2V2,STFT,LTFT,VBAT,Steer,Brake,Warmups,DistClear
```

Exemplu rând:
```
2026-04-09 14:32:01,850.0,0.0,0.0,0.00,12.5,11.8,85.0,22.0,0.00,8.5,0.0,0.0,0.0,0.435,0.000,1.2,-3.1,14.18,0.0,0,3,142
```

### 6.3 Coloana `Time`
Formatul `YYYY-MM-DD HH:MM:SS` este generat cu `strftime()` din `time()` POSIX. Ora reală devine disponibilă după sincronizarea NTP (câteva secunde după conectarea WiFi). Până atunci rândurile vor conține `1970-01-01 00:00:XX`.

### 6.4 Rate și flush
- **Scriere:** 20 Hz (un rând la fiecare 50 ms)
- **Flush la disk:** o dată pe secundă (la fiecare `LOG_RATE_HZ` = 20 rânduri)
- Datele sunt preluate din `g_telem` via mutex cu timeout de 5 ms; rândul este sărit dacă mutex-ul nu e disponibil sau dacă `valid == false`

---

## 7. WiFi și NTP (`wifi_manager.cpp`)

- Mod: **STA** (client), conectare la rețeaua definită în `shared_types.h` (`WIFI_SSID` / `WIFI_PASSWORD`)
- Max retry: 10 încercări, timeout total: 30 secunde
- La primirea IP-ului (`IP_EVENT_STA_GOT_IP`) se inițializează automat SNTP:
  ```c
  esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
  esp_netif_sntp_init(&cfg);
  ```
- Sistemul funcționează și offline (fără WiFi); SD logger-ul pornește indiferent

---

## 8. Dashboard Web (`web_server.cpp`)

Accesibil la `http://<IP_ESP32>/` după conectare WiFi. IP-ul este afișat și în serial monitor.

### 8.1 Endpoint-uri HTTP

| Endpoint | Metodă | Descriere |
|---|---|---|
| `/` | GET | Dashboard HTML embedded |
| `/data` | GET | Snapshot JSON curent (pentru polling manual) |
| `/download` | GET | Descarcă `obd_log.csv` de pe SD |
| `/ws` | GET/WS | WebSocket pentru push date la 10 Hz |

### 8.2 Structura JSON trimis via WebSocket

```json
{
  "rpm": 1200.0,
  "speed_kmh": 45.0,
  "coolant_temp_c": 87.5,
  "throttle_pct": 12.3,
  "engine_load_pct": 28.5,
  "maf_g_s": 8.42,
  "o2_voltage_v": 0.435,
  "o2_v2": 0.000,
  "intake_temp_c": 24.0,
  "timing_advance_deg": 14.5,
  "battery_voltage_v": 14.21,
  "timestamp_ms": 48231,
  "sd": { "mounted": true, "total_mb": 30520, "free_mb": 28100 },
  "ml": {
    "anomaly_score": 0.041,
    "is_anomaly": false,
    "calibrated": true,
    "status": "Normal",
    "score_rpm": 0.00, "score_temp": 0.00,
    "score_load": 0.12, "score_fuel": 0.05, "score_timing": 0.00
  },
  "dtc": [
    { "code": "P0335", "desc": "Senzor pozitie arbore cotit (CKP) - defectiune circuit" }
  ]
}
```

### 8.3 Secțiunea DTC în dashboard
- **Portocaliu / `dtc-err`:** coduri active cu descriere în română
- **Verde / `dtc-ok`:** mesaj „Niciun cod DTC activ"
- Se actualizează la fiecare push WebSocket (10 Hz), dar ECU-ul este interogat la fiecare ~30s

---

## 9. Dicționar DTC (`dtc_lookup.cpp`)

Conține ~170 coduri standard SAE/ISO grupate pe categorii:

| Categorie | Prefix | Domeniu | Exemple |
|---|---|---|---|
| Powertrain | P01xx | MAF, MAP, IAT, ECT, TPS, O2 | P0113, P0171, P0128 |
| Powertrain | P02xx | Injectoare, pompa combustibil | P0201–P0208 |
| Powertrain | P03xx | Aprindere, rateu, CKP, CMP, knock | P0300–P0308, P0335 |
| Powertrain | P04xx | EGR, catalizator, EVAP, ventilator | P0420, P0442, P0455 |
| Powertrain | P05xx | VSS, ralanti, presiune ulei, tensiune | P0505, P0562 |
| Powertrain | P06xx | ECM/PCM, memorie, alternator, relee | P0601, P0620 |
| Transmisie | P07xx | Senzori TR/TCM, supape schimbare | P0730–P0784 |
| Sasiu | C0xxx | ABS, senzori viteză roți, EPS | C0035, C0121 |
| Rețea | U0xxx | Comunicare CAN pierdută | U0100, U0121 |

**Căutare:** binară (O(log n)) pe array sortat după codul uint16_t.

**Encoding DTC → uint16_t:**
```
P0335 → 0x0335   (biți 15-14: 00=P, biți 13-12: 00=tip0, biți 11-0: 0x335)
C0035 → 0x4035   (biți 15-14: 01=C)
U0100 → 0xC100   (biți 15-14: 11=U)
```

---

## 10. Modulul ML Rule-Based (`ml_stub.cpp`)

> Acesta este un placeholder rule-based care urmează să fie înlocuit cu un model ML real — de unde și denumirea fișierului README.

### 10.1 Calibrare
- Declanșată de **butonul BOOT** (GPIO 35, falling edge)
- Durată: **30 secunde** de condus normal
- Colectează: RPM_max, Temp_max, Load_max, |STFT|_max, Timing_min/max
- La final adaugă **headroom** (10–15%) pentru a evita false pozitive

### 10.2 Inferență (5 module)

| Modul | Sursă | Logică |
|---|---|---|
| `score_rpm` | `rpm` | 0 dacă ≤ RPM_max, crește linear până la 1 la RPM_max×1.2 |
| `score_temp` | `coolant_temp_c` | Idem față de Temp_max |
| `score_load` | `engine_load_pct` | Idem față de Load_max |
| `score_fuel` | `short_fuel_trim_pct` | `|STFT| / fuel_trim_range` |
| `score_timing` | `timing_advance_deg` | 0 dacă în [timing_min, timing_max], crește în afara intervalului |

**Scor total:** media aritmetică a celor 5 module.  
**Prag anomalie:** `total > 0.3` → `is_anomaly = true`

---

## 11. Structura de date globală (`shared_types.h`)

### `telemetry_t` — date OBD2 curente
```c
float    rpm, speed_kmh, throttle_pct, tps_v;
float    engine_load_pct, abs_load_pct;
float    coolant_temp_c, intake_temp_c, maf_g_s, timing_advance_deg;
float    pedal_d_pct, pedal_e_pct, cmd_throt_pct;
float    o2_v1, o2_v2;
float    short_fuel_trim_pct, long_fuel_trim_pct;
float    battery_voltage_v;
float    steer;       // rezervat (0 implicit — nu există PID standard)
uint8_t  brake;       // rezervat (0 implicit)
uint8_t  warmups;
uint16_t dist_clear_km;
uint32_t timestamp_ms;
bool     valid;
```

### `dtc_data_t` — coduri de eroare active
```c
uint16_t codes[10];  // coduri DTC brute
uint8_t  count;      // câte coduri sunt active
bool     read_ok;    // true după primul Mode 03 reușit
```

### `ml_result_t` — rezultatul inferenței ML
```c
float anomaly_score;      // 0.0 = normal, 1.0 = anomalie
bool  is_anomaly;
bool  calibrated;
char  status_str[48];
float score_rpm, score_temp, score_load, score_fuel, score_timing;
```

### Mutex-uri
- `g_telem_mutex` — protejează `g_telem` și `g_ml`
- `g_dtc_mutex` — protejează `g_dtc`

---

## 12. Ce urmează (post-ML)

Sistemul actual constituie infrastructura completă de achiziție date. Pașii următori pentru integrarea unui model ML real:

1. **Colectare dataset** — rulare sistem, acumulare CSV-uri cu format `predict_7.csv`
2. **Antrenare model** — pe PC/server, pe datele colectate
3. **Conversie TFLite / ONNX** — pentru rulare on-device pe ESP32-P4
4. **Înlocuire `ml_stub`** — cu inferența reală din modelul exportat
5. **Steer/Brake** — integrare semnale proprietare CAN dacă vehiculul le expune

---

*Generat pentru proiect licență — ESP32-P4 OBD2 Logger*
