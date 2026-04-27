# ESP32-P4 OBD Logger + ML Dashboard

## Hardware: Waveshare ESP32-P4-WIFI6

| Functie       | GPIO        | Note                              |
|---------------|-------------|-----------------------------------|
| CAN TX        | 26          | → WCMCU-230 pin CTX               |
| CAN RX        | 27          | ← WCMCU-230 pin CRX               |
| SD CLK        | 43          | Slot onboard SDIO3.0 (intern)     |
| SD CMD        | 44          |                                   |
| SD D0-D3      | 39-42       |                                   |
| WiFi SDIO     | 14-19 + 54  | Gestionat de esp_hosted (nu atinge)|
| BOOT Button   | 35          | Calibrare ML (apasa in runtime)   |

---

## Setup (prima oara)

```bash
# 1. Set target
idf.py set-target esp32p4

# 2. Adauga componente WiFi
cd main
idf.py add-dependency "espressif/esp_hosted"
idf.py add-dependency "espressif/esp_wifi_remote"
cd ..

# 3. Seteaza WiFi credentials in shared_types.h:
#    #define WIFI_SSID     "reteaua_ta"
#    #define WIFI_PASSWORD "parola_ta"

# 4. Menuconfig (optional — PSRAM, partitii)
idf.py menuconfig

# 5. Build + flash + monitor
idf.py build
idf.py -p COMx flash monitor
```

---

## Structura proiect

```
obd_logger/
├── CMakeLists.txt
└── main/
    ├── CMakeLists.txt
    ├── idf_component.yml   ← dependente WiFi
    ├── shared_types.h      ← tipuri, pini, constante, g_telem, g_ml
    ├── main.cpp            ← init + spawn tasks (ordinea conteaza!)
    ├── can_obd.h / .cpp    ← TWAI 500kbps, polling 20 PIDs OBD2
    ├── sd_logger.h / .cpp  ← SDMMC onboard, CSV logging 20Hz
    ├── wifi_manager.h/.cpp ← WiFi via ESP32-C6, esp_hosted
    ├── web_server.h / .cpp ← HTTP server + WebSocket dashboard
    └── ml_stub.h / .cpp    ← 5 module rule-based + calibrare + BOOT btn
```

---

## Log output asteptat la boot

```
I MAIN: ESP32-P4 OBD Logger + ML Dashboard
I CAN_OBD: TWAI initialized — TX=GPIO26 RX=GPIO27 @500kbps
I SD_LOGGER: SD montat la /sdcard (SDMMC 4-wire)
I WIFI: Conectare la 'reteaua_ta'...
I WIFI: ✓ WiFi conectat! IP=192.168.1.100
I WEB: HTTP server pornit pe portul 80
I ML_STUB: ML init (rule-based, necalibrat)
I MAIN: Dashboard: http://192.168.1.100
I MAIN: Apasa BOOT pentru calibrare ML
```

---

## Utilizare

- **Dashboard**: deschide `http://IP` in browser → live RPM, viteza, temp, ML
- **Download CSV**: click butonul din dashboard sau `http://IP/download`
- **Calibrare ML**: apasa butonul BOOT fizic de pe placa → 30 secunde drive normal
- **JSON API**: `http://IP/data` → snapshot JSON

---

## Troubleshooting

| Simptom | Cauza probabila | Fix |
|---------|----------------|-----|
| SD mount fail | Card absent sau pini gresiti | Verifica card prezent, pull-ups |
| CAN 0 frames | ECU off sau GPIO gresit | Porneste masina, verifica WCMCU-230 |
| WiFi timeout | SSID/parola gresita sau 5GHz | C6 suporta DOAR 2.4GHz |
| ML fara anomalii | Necalibrat | Apasa BOOT si conduce 30 sec normal |
