# Session Summary - April 27, 2026 (updated end-of-day)

## Status Final: CSV Logging FUNCTIONAL

Toate blockerele de la sesiunea anterioară au fost rezolvate. Sistemul scrie CSV pe SD card și numerotează corect fișierele după repornire.

---

## Buguri Rezolvate Azi

### Bug #1: errno=22 pe fopen() — REZOLVAT
**Cauza reală**: Numele `predict_1.csv` are baza `predict_1` = 9 caractere.
FAT fără LFN (Long File Name) permite maxim 8 caractere în baza numelui (format 8.3).
FATFS returnează `FR_INVALID_NAME` → errno=22 (EINVAL).

**Detaliu important**: `sdkconfig.defaults` conținea deja `CONFIG_FATFS_LFN_HEAP=y` corect,
dar `sdkconfig` fusese generat înainte de această linie → setarea nu s-a propagat niciodată.

**Fix aplicat**: Redenumit fișierele din `predict_1.csv` → `predict1.csv` (baza = 7 chars, valid 8.3).
- `sd_logger.cpp:117` — format string: `"/predict_%lu.csv"` → `"/predict%lu.csv"`
- `web_server.cpp:260` — sscanf pattern: `"predict_%lu.csv"` → `"predict%lu.csv"`

---

### Bug #2: fputs() raporta eșec la fiecare rând deși scria corect — REZOLVAT
**Cauza**: `fputs()` returnează un număr non-negativ la succes (inclusiv 0), și EOF (-1) la eroare.
Condiția de verificare era `if (ret <= 0)` — trata 0 (succes) ca eșec, deci `continue` la fiecare rând.

**Fix aplicat** (`sd_logger.cpp`):
```c
// Greșit:
if (ret <= 0) { ... }
// Corect:
if (ret == EOF) { ... }
```

---

### Bug #3: La repornire crea mereu predict1.csv în loc de predict2, predict3... — REZOLVAT
**Cauza**: `s_predict_counter` e variabilă RAM, pornește de la 0 la fiecare boot.
Nu știa ce fișiere există deja pe SD card.

**Fix aplicat**: Scan SD la `sd_logger_init()` — găsește maximul N din fișierele `predictN.csv` existente
și setează `s_predict_counter = N`. La WiFi connect, `rotate_file()` face `counter++` și creează `predict(N+1).csv`.

```c
DIR *dir = opendir(SD_MOUNT_POINT);
// ... readdir loop ...
unsigned long n = 0;
if ((sscanf(entry->d_name, "predict%lu.csv", &n) == 1 ||
     sscanf(entry->d_name, "PREDICT%lu.CSV", &n) == 1) && n > s_predict_counter) {
    s_predict_counter = (uint32_t)n;
}
```

---

### Bug #4: Scan nu găsea fișierele existente (counter tot 0) — REZOLVAT
**Cauza**: FATFS fără LFN stochează toate numele **uppercase** pe disk.
`readdir` returnează `"PREDICT1.CSV"`, dar sscanf căuta `"predict%lu.csv"` (lowercase) → no match.

**Fix aplicat**: sscanf încearcă ambele variante (lowercase și uppercase) atât în `sd_logger.cpp` cât și în `web_server.cpp`.

---

## Arhitectura Curentă (funcțională)

```
Boot
    └─> sd_logger_init()
        └─> Montează SD card (SDMMC slot 0, 4-wire, LDO4 fix 3.3V)
        └─> Scanează /sdcard/ pentru PREDICT*.CSV
        └─> Setează s_predict_counter = max N găsit (0 dacă card gol)

WiFi Handler (IP_EVENT_STA_GOT_IP)
    └─> Pornește SNTP (pool.ntp.org)
    └─> sd_logger_signal_wifi_connected() → s_wifi_connected = true

sd_logger_task (50ms loop, prioritate 4)
    └─> Detectează s_wifi_connected && s_predict_file == nullptr
    └─> Apelează sd_logger_rotate_file()
        └─> s_predict_counter++ → predict(N+1).csv
        └─> fopen("w") → scrie header CSV
        └─> fflush() + fsync()
    └─> Loop: citește g_telem (mutex), scrie rând CSV
        └─> fputs() → verifică ret == EOF
        └─> fflush() + fsync() după fiecare rând
```

---

## Stare Componente

### Funcționale ✅
- CAN bus: 112-134 frames la boot, parsare PID corectă
- OBD: RPM, Speed, Coolant, Load, MAF, O2, VBAT, Timing — toate corect
- WiFi: conectare + IP + SNTP pornit
- SD card: montare, creare fișier, scriere CSV cu fsync
- Numerotare automată: predict1 → predict2 → predict3 după fiecare repornire
- HTTP server port 80 + WebSocket + dashboard web
- `/download` endpoint — găsește ultimul predictN.CSV (case-insensitive)

### Note Tehnice Importante
- **FATFS fără LFN**: Toate numele pe disk sunt UPPERCASE (PREDICT1.CSV).
  `fopen("predict1.csv")` funcționează (FATFS normalizează intern), dar `readdir` returnează uppercase.
- **fsync() după fiecare rând**: Obligatoriu pentru supraviețuire la power-off brusc.
  Fără fclose() explicit, datele sunt safe dacă fsync() a reușit.
- **s_predict_create_attempted**: Flag care previne retry după primul fopen eșuat.
  Dacă fopen eșuează, nu se mai încearcă până la următorul boot.

### Avertismente Cunoscute (non-critice)
- ⚠️ `obd_request()` în can_obd.cpp — unused function warning (ignorabil)
- ⚠️ Timestamps NTP: rândurile scrise înainte de sync SNTP au ora epoch (1970) — acceptabil v1

---

## Structura Fișiere pe SD

```
/sdcard/
  PREDICT1.CSV  (stocat uppercase de FATFS; WiFi session #1)
  PREDICT2.CSV  (WiFi session #2 / repornire #2)
  PREDICT3.CSV  ...
```

Format fiecare CSV:
```
Time,RPM,Speed,TPS%,TPS_V,Load%,AbsLoad%,Coolant,IAT,MAF,Timing,PedalD%,PedalE%,CmdThrot%,O2V1,O2V2,STFT,LTFT,VBAT,Steer,Brake,Warmups,DistClear
2026-04-27 12:34:56,2486,46,0.0,0.00,12.5,0.0,89.0,27.0,5.12,-38.5,0.0,0.0,0.0,0.670,0.000,0.0,0.0,13.20,0.0,0,0,0
```

---

## Fișiere Modificate (această sesiune)

| Fișier | Modificare |
|--------|-----------|
| `sd_logger.cpp` | Rename predict_N → predictN în format string |
| `sd_logger.cpp` | Fix fputs check: `ret <= 0` → `ret == EOF` |
| `sd_logger.cpp` | Adăugat scan SD la init pentru continuare numerotare |
| `sd_logger.cpp` | sscanf case-insensitive (lowercase + UPPERCASE) |
| `web_server.cpp` | sscanf pattern: predict_%lu → predict%lu |
| `web_server.cpp` | sscanf case-insensitive (lowercase + UPPERCASE) |

---

## Următorii Pași (sesiunea viitoare)

1. **Timestamps NTP**: Verifică că rândurile au ora reală după SNTP sync (nu epoch 1970)
2. **Test download web**: Accesează `/download` și verifică că returnează ultimul CSV complet
3. **Test multiple reporniri**: predict1 → predict2 → predict3 — confirmat că numerotarea e corectă
4. **ML Buffer Integration** (viitor):
   - Buffer circular pentru ultimele N sample-uri din g_telem
   - Trigger mecanism pentru inferență
   - Extragere fereastră din buffer pentru model ML
5. **LFN opțional**: Dacă se doresc nume mai lungi (ex. cu timestamp în nume),
   activează `CONFIG_FATFS_LFN_HEAP=y` rulând `idf.py reconfigure` (șterge sdkconfig întâi)

---

## Durată Sesiune
- Data: 2026-04-27
- Focus: Rezolvare errno=22 + fputs bug + numerotare corectă la repornire
- Fișiere modificate: 2 surse, ~15 linii
