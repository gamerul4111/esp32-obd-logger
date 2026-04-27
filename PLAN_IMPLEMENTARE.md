# Plan de Implementare — ESP32-P4 OBD Dashboard

**Data discutie**: 2026-04-27
**Status proiect la momentul discutiei**: CSV logging functional, ML rule-based (stub), interfata web functionala dar vizual depasita.

---

## Starea curenta

| Componenta | Status |
|-----------|--------|
| CAN bus / OBD parser | Functional |
| SD card logging (predictN.csv) | Functional |
| WiFi + SNTP | Functional |
| HTTP server + WebSocket 20Hz | Functional |
| Dashboard web | Functional, vizual vechi |
| ML | Rule-based stub — NU e model antrenat |
| Date colectate | ~6 ore, 26 fisiere CSV, drum variat, mers sportiv |

---

## Directia 1 — Redesign Interfata Web

### Ce s-a decis

**Paleta de culori:**
- Background pagina: `#f0f7ff` (baby blue deschis)
- Carduri: `#ffffff` cu shadow albastru subtil `0 2px 12px rgba(37,99,235,0.08)`
- Text valori (mare): `#0f172a` (navy charcoal, contrast maxim)
- Text label: `#64748b` (slate gri)
- Accent primar: `#2563eb` (albastru electric)
- OK / Normal: `#16a34a` (verde)
- Atentie: `#d97706` (portocaliu)
- Anomalie: `#dc2626` (rosu)

**Layout:**
- Font: `system-ui` (fara download extern, compatibil toate browserele)
- Border-radius carduri: `12px`
- Grid responsive `auto-fit, minmax(170px, 1fr)`
- Top bar persistent (ora, WiFi status, SD status, Download CSV)
- **3 tab-uri**: Live Data | ML | DTC

**Tranzitii fluide:**
- CSS `transition: color 0.3s ease` pe elementele cu valori numerice
- Culoarea valorii se schimba lin cand depaseste praguri (normal → atentie → critic)
- Gauge SVG cu CSS transition 200ms — arata fluid la 20Hz WebSocket

**Tab Live Data — metrici afisate:**
- Gauge circular SVG: RPM
- Gauge circular SVG: Coolant (°C)
- Carduri: Speed (km/h), Throttle (%), Load (%), MAF (g/s), O2V1 (V), IAT (°C), Timing (°), VBAT (V)
- STFT si LTFT **nu** se afiseaza in UI (raman doar in CSV)

**Tab ML:**
- Bara animata anomaly score (0.0 → 1.0)
- Status text (Necalibrat / Calibrare... / Normal / ANOMALIE)
- 5 scoruri per modul afisate ca mini-bare sau valori colorate
- Labeluri module: RPM / Temp / Load / Fuel / Timing (provizoriu pana la integrarea ML real)
- Nota calibrare: BOOT button + 5 min conducere normala

**Tab DTC:**
- Badge-uri rosii pentru coduri active
- Descriere cod sub badge
- Mesaj verde "Niciun cod DTC activ" cand lista e goala

### Plan de actiune — Interfata Web

**Step 1** — Scrie noul `INDEX_HTML` in `web_server.cpp`
- Inlocuieste complet string-ul `INDEX_HTML` existent
- Structura HTML: top bar + nav tabs + 3 sectiuni (Live/ML/DTC) + script JS
- Pastreaza aceleasi `id` pentru elementele pe care JS-ul le updateaza (compatibilitate cu `build_json`)

**Step 2** — Implementeaza gauge SVG pentru RPM
- SVG simplu cu arc `stroke-dashoffset` controlat din JS
- Range: 0–6000 RPM (sau 0–4000 daca vrei mai precis pe datele reale)
- Culoare arc: verde → portocaliu la >3000, rosu la >4500
- CSS `transition: stroke-dashoffset 200ms ease`

**Step 3** — Implementeaza gauge SVG pentru Coolant
- Range: 0–120°C
- Culoare arc: albastru (rece) → verde (normal 80-95°C) → rosu (>100°C)
- Acelasi mecanism SVG ca RPM

**Step 4** — Tab switching JS
- Click pe tab → ascunde celelalte sectiuni (`display:none`)
- Tab activ primeste clasa CSS `active` (border-bottom albastru)
- State-ul tab-ului persista cat timp pagina e deschisa

**Step 5** — Tranzitii valori numerice
- Functia JS de update foloseste CSS transition deja definita in stylesheet
- Adauga logica de prag: daca valoare > prag_atentie → `el.style.color = '#d97706'`
- Praguri initiale: Coolant>95 atentie, >105 critic | Timing<-5 atentie

**Step 6** — Test complet
- Verifica dimensiunea `INDEX_HTML` (nu depaseste limitele de RAM stack la `httpd_resp_send`)
- Test pe telefon (layout responsive)
- Verifica ca WebSocket continua sa functioneze dupa redesign

---

## Directia 2 — Integrare ML Real (TinyTST)

### Arhitectura decisa

**Tip model**: Next-Step Forecaster (NU autoencoder)
- Primeste 99 timesteps, prezice al 100-lea
- Anomalie = MSE(predictie, valoarea reala) > threshold
- Alternativa autoencoder ar face reconstruct → detectie prin reconstructie slaba
- Forecaster ales pentru ca semnalele OBD au corelatie temporala puternica

**Model**: TinyTST — un singur model pe toate features (NU 5 modele separate)
- Un singur forward pass → MSE calculat per grup de features dupa
- 5 modele separate ar fi mai lente (bottleneck e lungimea secventei n=99, nu numarul de features) si ar folosi mai multa RAM total
- Input: fereastra 99 timesteps × 16 features
- Output: prezice al 100-lea timestep (16 valori)
- RAM weights: ~72KB — incape in SRAM intern al P4, fara PSRAM

**16 features active** (CmdThrot% si VBAT excluse — zero pe acest ECU):
`RPM, Speed, TPS%, TPS_V, Load%, AbsLoad%, Coolant, IAT, MAF, Timing, PedalD%, PedalE%, O2V1, O2V2, STFT, LTFT`

**Nota LTFT**: se schimba in minute/ore, nu in 5 secunde — MSE-ul sau va fi mereu mic in fereastra noastra. Ramane in model pentru consistenta CSV, dar nu contribuie semnificativ la detectie. Monitorizat separat printr-o regula simpla pe termen lung daca e necesar.

**MSE per modul** (calculat dupa un singur forward pass):
| Modul | Features incluse | Fit forecaster |
|-------|-----------------|---------------|
| Admisie | TPS%, TPS_V, MAF, PedalD%, PedalE%, Load% | Foarte bun |
| Combustibil | O2V1, O2V2, STFT, MAF | Bun (O2 oscileaza dar learnable) |
| Termic | Coolant, IAT | Bun (detecteaza trend anormal) |
| Cinematic | RPM, Speed, AbsLoad% | Foarte bun |
| Electric | VBAT | Rule-based, fara ML (VBAT=0 pe acest ECU) |

**Date disponibile**: ~6 ore, 26 fisiere CSV, drum variat urban + mers sportiv.
**Risc identificat**: fara sesiuni de autostrada — model poate genera fals-pozitive la viteze >100km/h.
**Recomandare**: dupa integrare, recalibreaza dupa prima sesiune de autostrada.

**Ghid detaliat antrenare**: vezi `GHID_ANTRENARE_ML.md`

### Faza 1 — Antrenare pe PC (GTX 960)

**Step 1** — Pregatire mediu (detalii complete in GHID_ANTRENARE_ML.md)
```
pip install torch torchvision torchaudio --index-url https://download.pytorch.org/whl/cu118
pip install pandas numpy scikit-learn
```
GTX 960 = Maxwell CC 5.2 — compatibil cu PyTorch + CUDA 11.8.
Pune toate cele 26 CSV-uri intr-un folder impreuna cu `train.py`.

**Step 2** — Scrie `train.py` conform GHID_ANTRENARE_ML.md
Parametri cheie:
- `STRIDE=5` (nu 1) → ~86K windows, antrenare 20-40 min pe GTX 960
- `BATCH=128` pentru GPU
- Export Q/K/V separat din `in_proj_weight` (PyTorch le stocheaza combinate)

**Step 3** — Ruleaza `train.py`
- Durata estimata GTX 960: **20-40 minute** cu STRIDE=5
- Target loss final: MSE < 0.010 (sub 0.003 = excelent)
- Salveaza `tinyTST_best.pt` (cel mai mic loss) si `tinyTST.pt` (ultimul epoch)

**Step 4** — Verifica output-urile generate
- `tinyTST_best.pt` — ponderile PyTorch best (pastreaza pentru reantrenare)
- `scaler.pkl` — scalarul MinMax (pastreaza pentru referinta)
- `model_weights.h` — array-uri float C, **60-120 KB**, acesta merge pe ESP32-P4

**Step 5** — Verifica `model_weights.h`
- Dimensiune intre 60-120 KB — normal
- `SCALER_MAX[0]` (RPM max) trebuie sa fie in jur de 3000-4500
- Contine arrays: SCALER_MIN/MAX, PROJ_W/B, L0/L1_ATTN_Q/K/V, L0/L1_FF1/FF2, L0/L1_NORM, HEAD_W/B

**Step 6** — Copiaza `model_weights.h` in `main/`

### Faza 2 — Integrare pe ESP32-P4

**Step 7** — Ring buffer circular in `ml_stub.cpp`
```c
#define ML_WINDOW 100
static telemetry_t s_ring[ML_WINDOW];
static int s_ring_head = 0;  // index urmatoarea scriere
static int s_ring_count = 0; // cate sunt valide (0..100)
```
- `sd_logger_task` (sau `ml_stub_task`) scrie in ring la fiecare sample
- Inferenta ruleaza doar cand `s_ring_count == ML_WINDOW` (primele 5 secunde = warm-up)

**Step 8** — Normalizare pe ESP32
- `model_weights.h` contine `SCALER_MIN[16]` si `SCALER_MAX[16]`
- Functie `normalize(float val, int feat_idx)` → `2*(val-min)/(max-min) - 1`

**Step 9** — Forward pass C — Linear layer
```c
// y[out] = sum(x[in] * W[out*in_size + in]) + b[out]
static void linear(const float *x, const float *W, const float *b,
                   float *y, int in_size, int out_size);
```

**Step 10** — Forward pass C — Layer Normalization
```c
// mean, variance pe ultimul dim, apoi scale + shift
static void layer_norm(float *x, const float *gamma, const float *beta,
                       int size, float eps);
```

**Step 11** — Forward pass C — Self-Attention (simplificat)
- Q, K, V proiectii (3 × Linear)
- Scores = QK^T / sqrt(d_head), Softmax, output = scores × V
- Multi-head: d_model=32, nhead=4 → d_head=8
- Aceasta e cea mai complexa parte — ~150 linii C

**Step 12** — Asamblare forward pass complet + MSE per modul
```c
// ml_infer(fereastra 99×16 normalizata) → predictie 16 valori
// MSE per grup de features → 4 scoruri modul (Electric e rule-based)
// Un singur forward pass, MSE calculat dupa pe subseturi de features
```

**Step 13** — Inlocuire calibrare — 3-sigma in NVS
- Calibrare 5 minute (3000 samples la 100ms per modul)
- `threshold[i] = mean_mse[i] + 3 * std_mse[i]`
- Salvare in NVS: `nvs_set_blob("ml_thresholds", ...)`
- La boot: citeste din NVS daca exista, altfel `calibrated = false`

**Step 14** — Update `ml_result_t` in `shared_types.h`
- Redenumeste scorurile din `score_rpm/temp/load/fuel/timing` in `score_admisie/combustibil/termic/cinematic/electric`
- Actualizeaza `build_json()` in `web_server.cpp` cu noile chei JSON
- Actualizeaza JS-ul din dashboard cu noile label-uri

**Step 15** — Test pe hardware
- Verifica ca ring buffer-ul se umple corect (log primele 5 secunde)
- Verifica MSE in range rezonabil dupa calibrare (< threshold cu 90% din timp la mers normal)
- Verifica NVS persistence: reboot → thresholds supravietuiesc

---

## Ordine recomandata de abordare

```
Acum (fara hardware necesar):
  [1] Antrenare PC — train.py pe cele 26 CSV-uri → model_weights.h
  [2] Redesign interfata web — nou INDEX_HTML in web_server.cpp

Dupa ce ai model_weights.h:
  [3] Ring buffer + normalizare (Step 7-8)
  [4] Forward pass C — Linear + LayerNorm (Step 9-10)
  [5] Self-Attention C (Step 11)
  [6] Asamblare + test MSE (Step 12)
  [7] Calibrare 3-sigma + NVS (Step 13)
  [8] Update shared_types + JSON + UI labels (Step 14)
  [9] Test final pe hardware (Step 15)
```

**Interfata web si ML sunt independente** — pot fi facute in paralel sau in orice ordine.
Redesign-ul web nu blocheaza si nu afecteaza ML-ul.

---

## Note tehnice importante de retinut

- **FATFS fara LFN**: `readdir` returneaza uppercase (`PREDICT1.CSV`). `fopen` cu lowercase functioneaza (FATFS normalizeaza intern). sscanf trebuie sa incerce ambele variante.
- **fsync() dupa fiecare rand**: obligatoriu pentru supravietuire la power-off brusc.
- **s_predict_create_attempted**: flag care previne retry dupa primul fopen esuat. Reset doar la boot.
- **WebSocket 20Hz**: `build_json` ruleaza la 50ms. Buffer JSON 1600 bytes — nu depasi.
- **TinyTST pe P4**: un singur model, un singur forward pass. Bottleneck self-attention e O(n²) in lungimea secventei (n=99), nu in numarul de features — de aceea 5 modele mici nu sunt mai rapide decat unul mare. Forward pass estimat <5ms. Ruleaza pe core 1, separat de CAN si SD logger.
- **RAM model**: ~72KB weights + ~12KB activari = ~84KB total — incape in SRAM intern, fara PSRAM.
- **Warm-up ML**: primele 5 secunde dupa boot ring buffer-ul nu e plin → inferenta nu porneste. Normal.
- **LTFT limitare**: LTFT se schimba in minute/ore, nu in 5 secunde → MSE-ul sau e aproape 0 mereu. Nu detecteaza derive lente de LTFT. Acceptat ca limitare a abordarii cu fereastra 5s.
- **Mers sportiv fara autostrada**: dupa prima sesiune autostrada, recalibrare obligatorie (BOOT + 5 min).
- **GTX 960 antrenare**: Maxwell CC 5.2, compatibil PyTorch + CUDA 11.8. STRIDE=5 → 20-40 min antrenare.

## Documente conexe

| Document | Continut |
|---------|---------|
| `GHID_ANTRENARE_ML.md` | Setup CUDA, train.py complet, verificare output, copiere pe proiect |
| `SESSION_SUMMARY_27_04.md` | Buguri rezolvate (errno=22, fputs, numerotare CSV) |
| `FUNCTIONARE_PRELIMINAR_ML.md` | Analiza datelor reale predict_7.csv, filozofia sistemului ML |
