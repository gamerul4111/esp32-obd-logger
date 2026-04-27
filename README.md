# ESP32-P4 OBD Logger — Licenta

> **Sistem embedded de monitorizare auto in timp real** cu logging pe SD card, dashboard web si detectie de anomalii bazata pe reguli.

Proiect de licenta — Facultatea de Inginerie, sectia Electronica/Automatizare.

---

## Prezentare generala

Sistemul se conecteaza la magistrala CAN a unui automobil prin protocolul OBD-II, colecteaza date de telemetrie in timp real si le face accesibile prin doua canale:

- **SD card** — fisiere CSV la 20 Hz, stocate local pentru analiza ulterioara (antrenare ML)
- **Dashboard web** — interfata HTML servita direct de microcontroller, cu actualizare live prin WebSocket la 20 Hz

In plus, un modul de analiza (in prezent bazat pe reguli, urmand sa fie inlocuit cu un model antrenat pe datele colectate) calculeaza un scor de anomalie si detecteaza coduri de eroare DTC.

---

## Arhitectura hardware

| Componenta | Detalii |
|---|---|
| Microcontroller | **Waveshare ESP32-P4-WIFI6** (ESP32-P4 + ESP32-C6 coprocessor WiFi 6) |
| Interfata CAN | Transceiver CAN conectat la GPIO20 (TX) / GPIO21 (RX), 500 kbps |
| Stocare | SD card prin SDMMC 4-line (GPIO39–44) |
| Retea | WiFi 802.11 ax (Wi-Fi 6) prin ESP32-C6 via SDIO |
| Alimentare | 12V OBD → 3.3V (regulatoare pe placa) |

### Pinout

| Semnal | GPIO |
|--------|------|
| CAN TX | 20 |
| CAN RX | 21 |
| SD CLK | 43 |
| SD CMD | 44 |
| SD D0  | 39 |
| SD D1  | 40 |
| SD D2  | 41 |
| SD D3  | 42 |
| BOOT btn (calibrare ML) | 35 |

---

## Arhitectura software

```
app_main()
├── can_obd_init()          — initializare driver TWAI (CAN)
├── wifi_manager_start()    — porneste WiFi non-blocking (evita conflict SDIO)
├── sd_logger_init()        — monteaza SD card (FATFS / SDMMC)
├── wifi_manager_wait_connected()
├── web_server_init()       — server HTTP + WebSocket
└── ml_stub_init()          — initializare modul analiza

Tasks FreeRTOS (ruleaza in paralel):
├── can_obd_task    [P5] — polling OBD-II @20 Hz, scrie in g_telem
├── sd_logger_task  [P4] — scrie CSV pe SD @20 Hz
├── ml_stub_task    [P3] — calculeaza scor anomalie @20 Hz + monitorizeaza BOOT
└── web_server_task [P3] — push WebSocket JSON @10 Hz
```

### Module principale

| Fisier | Rol |
|--------|-----|
| `main/main.cpp` | Entry point, creare task-uri |
| `main/shared_types.h` | Tipuri globale (telemetry_t, ml_result_t, dtc_data_t), pinout, constante |
| `main/can_obd.cpp` | Driver TWAI, polling OBD-II (21 PID-uri), decodare raspunsuri, citire DTC |
| `main/sd_logger.cpp` | Montare SD card, creare fisiere predict_N.csv, scriere date |
| `main/wifi_manager.cpp` | Conectare WiFi, retry logic, SNTP (sincronizare ora) |
| `main/web_server.cpp` | Server HTTP, pagina HTML embedded, WebSocket push JSON |
| `main/ml_stub.cpp` | Modul analiza: calibrare automata + scoring pe 5 dimensiuni |
| `main/dtc_lookup.cpp` | Tabel de traducere coduri DTC → descrieri text |

---

## Date colectate (coloane CSV)

```
Time, RPM, Speed, TPS%, TPS_V, Load%, AbsLoad%, Coolant, IAT, MAF,
Timing, PedalD%, PedalE%, CmdThrot%, O2V1, O2V2, STFT, LTFT,
VBAT, Steer, Brake, Warmups, DistClear
```

Frecventa de esantionare: **20 Hz**. Un fisier nou (`predict_N.csv`) este creat la fiecare conectare WiFi.

---

## Dashboard web

Interfata este servita direct de ESP32-P4 prin HTTP, fara dependente externe. Actualizare prin WebSocket la 10–20 Hz.

**Tab Live Data**: RPM (gauge circular SVG), Viteza, Temp Racire, Throttle, Incarcare Motor, MAF, O2, IAT, Timing, Tensiune Baterie.

**Tab ML**: scor de anomalie (bara animata), status calibrare, scoruri per modul (RPM / Temp / Load / Fuel / Timing).

**Tab DTC**: coduri de eroare active cu descriere text, sau mesaj "Niciun cod DTC activ".

**Download CSV**: link direct pentru descarcarea fisierului curent de pe SD card.

---

## Modulul ML (analiza anomalii)

Modulul actual este bazat pe reguli cu calibrare dinamica:

1. **Calibrare** — se activeaza prin butonul BOOT. Timp de 5 minute de condus normal, sistemul colecteaza valorile maxime/minime pentru RPM, temperatura, incarcare motor, fuel trim si timing.
2. **Detectie** — dupa calibrare, fiecare valoare este normalizata fata de pragurile calibrate si se calculeaza un scor de anomalie compus (0.0 = normal, 1.0 = anomalie severa).
3. **Urmatorul pas** — inlocuirea regulilor cu un model antrenat (Isolation Forest / Autoencoder) pe datele CSV colectate.

---

## Build si flash

### Cerinte

- ESP-IDF v5.3 sau mai nou
- Target: `esp32p4`

### Configurare WiFi

```bash
idf.py menuconfig
# OBD Logger Configuration → WiFi SSID / WiFi Password
```

### Build

```bash
idf.py -p PORT -b 921600 flash monitor
```

Dupa flash, ESP32-P4 va afisa in monitor IP-ul sau:

```
I (xxx) MAIN: Dashboard: http://192.168.x.x
```

Deschide adresa in browser pentru a accesa dashboard-ul.

---

## Structura fisiere

```
.
├── main/
│   ├── main.cpp            — entry point
│   ├── shared_types.h      — tipuri globale, pinout, constante
│   ├── can_obd.cpp / .h    — OBD-II / CAN bus
│   ├── sd_logger.cpp / .h  — SD card logging
│   ├── wifi_manager.cpp/.h — WiFi + SNTP
│   ├── web_server.cpp / .h — HTTP + WebSocket dashboard
│   ├── ml_stub.cpp / .h    — modul analiza anomalii
│   ├── dtc_lookup.cpp / .h — tabel coduri DTC
│   ├── CMakeLists.txt
│   └── Kconfig.projbuild   — configuratie menuconfig
├── components/
│   └── sd_card/            — componenta ESP-IDF pentru SD card
├── CMakeLists.txt
├── partitions.csv          — tabela de partitii custom (3MB app + FAT)
├── sdkconfig.defaults      — configuratie implicita (fara credentiale)
└── dependencies.lock
```

---

## Securitate

Credentialele WiFi **nu sunt hardcodate** in cod. Se seteaza prin `idf.py menuconfig` si sunt stocate in `sdkconfig` (fisier ignorat de git).

---

## Licentiere

Proiect academic — licenta de uz educational.
