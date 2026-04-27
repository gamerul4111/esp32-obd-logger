# ESP32-P4 OBD

## Predictive Maintenance System

##### Documentatie ML — Date Reale predict_7.csv

```
Sesiune: 06.04.2026 | Durata: 28.2 min | 33.803 randuri
```
## 1. Filozofia Sistemului ML

Sistemul nu clasifice defecte cunoscute — nu ai nevoie de date cu probleme pentru antrenare. In
schimb, invata ce inseamna "normal" pentru masina ta specifica si detecteaza orice abatere de la
acest normal.

**Principiu: Next-Step Forecasting**

Dai modelului 5 secunde de date (100 randuri la 50ms), el prezice urmatoarea valoare. Daca
predictia difera mult de realitate → anomalie.

```
Abordare traditionala Abordarea noastra
Ai nevoie de date cu defecte Inveata doar din date normale
```
```
Clasificator fix (N clase) Detecteaza orice anomalie necunoscuta
```
```
Nu se adapteaza la masina ta Calibrare personalizata per masina
Recere reantrenare pentru defecte noi Functioneaza automat la orice deviatie
```
## 2. Analiza Datelor Reale — predict_7.csv

### 2.1 Metadata sesiune

```
Parametru Valoare
```
```
Fisier predict_7.csv
Total randuri 33.
```
```
Interval logare 50ms (20 randuri/secunda)
```

```
Durata sesiune ~28.2 minute
Start 2026 - 04 - 06 12:06:
```
```
End 2026 - 04 - 06 12:49:
Total coloane 23 (1 timestamp + 22 parametri)
```
### 2.2 Analiza completa a fiecarui parametru

```
Parametru Nonzero- Min Max Medie Status Note
```
###### RPM 33.770 0 3.470 1.660 ACTIV

```
Motor mers in gol la ralanti
~800rpm, max oras
~3500rpm
```
```
Speed 24.595 0 85 28 ACTIV Conducere urbana, max 85 km/h
```
###### TPS% 33.794 0 34.1 15.98 ACTIV

```
Clapeta mai putin de
jumatate — conducere
calma
```
###### TPS_V 33.794 0.00 1.71 0.80 ACTIV

```
Derivat din TPS, 0-5V liniar.
Util pentru detectia senzor
defect
```
```
Load% 33.794 0 100 28.65 ACTIV
```
```
Sarcina calculata ECU.
Medie 28% = conducere
normala oras
```
```
AbsLoad% 33.760 0 109 27.67 ACTIV
```
```
Poate depasi 100% la
motoare turbo. Max 109
normal
```
```
Coolant 33.802 0 98 79.6 ACTIV
```
```
Temperatura normala
racire. Max vazut 98°C — in
limite. Prag alerta: 105°C
```
```
IAT 33.801 0 45 30.8 ACTIV Temperatura aer admisie. 45°C max normal vara
```
###### MAF 33.765 0 36.58 7.93 ACTIV

```
Debit aer masic g/s. Corelat
cu RPM si TPS. Cheie
pentru detectia admisie
```
```
Timing 33.423 - 12.0 46.5 12.68 ACTIV
```
```
Avans aprindere grade.
Negativ = retard. Range - 12
la +46.5 normal
```
```
PedalD% 33.801 0 40.4 19.68 ACTIV
```
```
Senzor pedala acceleratie
D. Pereche cu PedalE —
ambii trebuie sa concorde
```
```
PedalE% 33.800 0 20.4 9.82 ACTIV
```
```
Senzor pedala acceleratie
E. Range diferit de D —
normal, scalare diferita ECU
```
```
CmdThrot% 0 0 0 0 NESUPORTAT- ECU0x4C. Exclus din model.-ul nu raspunde la PID
```
###### O2V1 29.216 0 0.90 0.454 ACTIV

```
Senzor O2 upstream.
Oscileaza 0.1-0.9V in bucla
inchisa — semn de
sanatate
```

###### O2V2 30.886 0 0.93 0.375 ACTIV

```
Senzor O2 downstream
(dupa catalizator). Mai stabil
decat upstream
```
###### STFT 12.884 - 16.4 10.9 - 0.25 ACTIV

```
Corectie combustibil termen
scurt %. Normal -10/+10.
Valori extreme indica
problema
```
###### LTFT 32.732 - 4.7 5.5 1.50 ACTIV

```
Corectie combustibil termen
lung %. +1.5% mediu =
usor lean. In limite
acceptabile
```
###### VBAT 0 0 0 0 NESUPORTAT-

```
PID 0x42 nu e returnat de
ECU. Modul Electric va
folosi regula directa (fara
ML)
```
```
Steer 33.803 643 1255 854 BRUT
```
```
Valoare raw CAN frame
0x120. NU este unghi real.
Necesita calibrare/offset
pentru interpretare
```
```
Brake 33.802 0 1 1.0 SUSPECT
```
```
99.99% din time = 1.
Posibil: sens inversat
(0=apasat), sau bit gresit in
frame 0x
```
```
Warmups 33.796 0 255 254.9 INFO
```
```
Numar porniri motor de la
ultima stergere DTC. 255 =
contador plin
```
```
DistClear 33.795 0 12.794 12.781 INFO
```
```
Km de la ultima stergere
DTC. ~12.800 km. Util
pentru context diagnostic
```
## 3. Features Finale pentru Model ML

Din analiza CSV-ului real, selectam 14 features active (elimina CmdThrot% si VBAT care sunt
permanent zero pe acest ECU):

```
# Feature Coloana CSV Range real Rol in detectia anomaliilor
```
```
1 RPM RPM 0 – 3470 Corelat cu Speed si Load. Spike fara corespondent = problema
```
```
2 Speed Speed 0 – 85 km/h Corelat cu RPM. Divergenta = probleme transmisie
```
```
3 TPS% TPS% 0 – 34.1% Corelat cu PedalD. Clapeta nu raspunde la pedala = defect ETC
```
```
4 TPS_V TPS_V 0 – 1.71V Duplicate check pentru TPS. Mismatch TPS/TPS_V = senzor defect
```
```
5 Load% Load% 0 – 100% Sarcina calculata. Deviere de la corelatie RPM/MAF = probleme admisie
```
```
6 AbsLoad% AbsLoad% 0 – 109% Sarcina absoluta. Comparatie cu Load detecteaza anomalii calcul ECU
```

```
7 Coolant Coolant 0 – 98°C Trend ascendent anormal sau lipsa incalzire = termostat defect
```
```
8 IAT IAT 0 – 45°C Corelat cu Coolant si viteza. IAT>Coolant la mers = senzor defect
```
9 **MAF** MAF (^0) g/s–36.58 Cel mai important. Corelat cu RPM+TPS+Load. Deviatie = MAF/admisie
10 **Timing** Timing - +46.5°12 la Retard sever (Anomalie critica-12) constant = bataie motor (knock).
11 **PedalD%** PedalD% 0 – 40.4% Corelat cu PedalE si TPS. Divergenta = senzor pedala defect
12 **PedalE%** PedalE% 0 – 20.4% Range diferit de D (normal). Corelatie trebuie mentinuta proportional
13 **O2V1** O2V1 0 – 0.90V Oscilatie normala 0.1sau catalizator - 0.9V. Blocat sus/jos = senzor mort
14 **O2V2** O2V2 0 – 0.93V Ar trebui mai stabil ca O2V1. Oscilatie mare = catalizator degradat
15 **STFT** STFT - +10.9%16.4 la Corectie scurta. Extreme constante indica scurgere vacuum sau injector
16 **LTFT** LTFT - +5.5%4.7 la Corectie lunga. Deriva lenta detectata de model pe fereastra 5 secunde
_Nota: Steer si Brake raman logate in CSV dar NU intra in model ML — Brake are valori suspecte
(99.99% = 1), Steer este raw CAN fara calibrare. Vor fi revazute cand avem mai multe sesiuni de
date._

## 4. Cele 5 Module ML

Fiecare modul are propriul model TinyTST antrenat pe subset-ul sau de features. Anomalia unui
modul nu o implica pe ceilalti — sistemul detecteaza corelat (2+ module simultan = problema
severa).

#### Modul 1 — ADMISIE

```
Features TPS%, TPS_V, MAF, PedalD%, PedalE%, Load% (6 features)
```
```
Ce detecteaza Clapeta nu raspunde la pedala, MAF discrepant fata de TPS, senzor pedala defect
```
```
Anomalii tipice Pierdere putere, acceleratie intarziata, motor tresare la accelerare
```
```
Prag implicit MSE > medie + 3 × std (calculat in calibrare)
```
#### Modul 2 — COMBUSTIBIL

```
Features O2V1, O2V2, STFT, LTFT, MAF (5 features)
```

```
Ce detecteaza Senzori O2 blocati/morti, corectii fuel extreme, scurgeri vacuum, injectoare defecte
```
```
Anomalii tipice Consum crescut, fum negru/alb, motor functioneaza in bucla deschisa
```
```
Nota CSV real STFT oscileaza usor lean, monitorizat-16.4/+10.9% —^ normal pentru aceasta masina. LTFT +1.5% =
```
#### Modul 3 — TERMIC

```
Features Coolant, IAT, RPM, Speed (4 features)
Ce detecteaza Supraincalzire, termostat blocat deschis/inchis, ventilator radiator defect
```
```
Anomalii tipice Coolant > 105°C, temperatura nu urca dupa pornire la rece (termostat deschis permanent)
```
```
Nota CSV real Max Coolant vazut: 98°C. Normal. Prag de alerta recomandat: 105°C
```
#### Modul 4 — CINEMATIC

```
Features RPM, Speed, Load%, AbsLoad%, TPS% (5 features)
```
```
Ce detecteaza Patinare ambreiaj, RPM spikes fara accelerare, inconsistenta sarcina/viteza
```
```
Anomalii tipice Motor accelereaza dar viteza nu creste (ambreiaj), fluctuatii RPM la viteza constanta
```
```
Nota CSV real Max Speed 85 km/h, Max RPM 3470 invata pattern oras —^ conducere complet urbana, model va
```
#### Modul 5 — ELECTRIC (rule-based, fara ML)

```
Features VBAT (cand disponibil — in prezent zero pe acest ECU)
```
```
Implementare Reguli directe: VBAT < 11.5V = baterie moarta, VBAT > 15V = alternator defect
```
```
Nota CSV real VBAT = 0 in toate cele 33.803 randuri. ECUramane in standby. - ul nu raspunde la PID 0x42. Modul
```
## 5. Pipeline Complet de Antrenare PC

### 5.1 Instalare dependente

```
pip install torch pandas numpy scikit-learn
```
### 5.2 Script train.py complet

Salveaza fisierul de mai jos ca train.py in acelasi folder cu CSV-urile:


##### Pas 1 — Import si configurare

```
import pandas as pd
import numpy as np
import torch
import torch.nn as nn
from sklearn.preprocessing import MinMaxScaler
from torch.utils.data import DataLoader, TensorDataset
from torch.optim import Adam
from torch.optim.lr_scheduler import CosineAnnealingLR
import pickle, glob, os
```
```
# Features active (CmdThrot% si VBAT excluse — zero pe acest ECU)
FEATURES = [
"RPM", "Speed", "TPS%", "TPS_V",
"Load%", "AbsLoad%", "Coolant", "IAT",
"MAF", "Timing", "PedalD%", "PedalE%",
"O2V1", "O2V2", "STFT", "LTFT"
]
N_FEAT = len(FEATURES) # 16
WINDOW = 100 # 5 secunde la 50ms
STRIDE = 1 # overlap maxim
BATCH = 64
EPOCHS = 500
```
##### Pas 2 — Citire si normalizare CSV

```
print("Citesc CSV-urile...")
files = glob.glob("predict_*.csv")
if not files:
raise FileNotFoundError("Nu am gasit fisiere predict_*.csv!")
```
```
dfs = []
for f in files:
df = pd.read_csv(f)
# Inlocuieste valorile lipsa cu 0
df[FEATURES] = df[FEATURES].fillna(0)
dfs.append(df)
print(f" {f}: {len(df)} randuri")
```
```
df_all = pd.concat(dfs, ignore_index=True)
print(f"Total: {len(df_all)} randuri")
```
```
# Normalizare MinMax [-1, 1]
scaler = MinMaxScaler(feature_range=(-1, 1))
data_norm = scaler.fit_transform(df_all[FEATURES].values)
```
```
# Salveaza scaler pentru export in C
with open("scaler.pkl", "wb") as f:
pickle.dump(scaler, f)
print("Scaler salvat.")
```
##### Pas 3 — Sliding window

```
print("Generez ferestre...")
windows = []
for i in range(0, len(data_norm) - WINDOW, STRIDE):
windows.append(data_norm[i : i + WINDOW])
```
```
X = np.array(windows, dtype=np.float32)
print(f"Windows generate: {len(X)}")
# Input = primele 99 timesteps
```

```
# Target = al 100-lea timestep (urmatoarea valoare)
X_in = torch.tensor(X[:, :99, :]) # (N, 99, 16)
X_out = torch.tensor(X[:, 99, :]) # (N, 16)
```
```
dataset = TensorDataset(X_in, X_out)
loader = DataLoader(dataset, batch_size=BATCH, shuffle=True)
```
##### Pas 4 — Arhitectura TinyTST

```
class TinyTST(nn.Module):
def __init__(self, n_feat=16, d_model=32, nhead=4, dim_ff=64, n_layers=2):
super().__init__()
self.proj = nn.Linear(n_feat, d_model)
enc = nn.TransformerEncoderLayer(
d_model=d_model, nhead=nhead,
dim_feedforward=dim_ff, dropout=0.1,
batch_first=True
)
self.trunk = nn.TransformerEncoder(enc, num_layers=n_layers)
self.head = nn.Linear(d_model, n_feat)
```
```
def forward(self, x):
x = self.proj(x) # (B, 99, 32)
x = self.trunk(x) # (B, 99, 32)
x = x[:, -1, :] # (B, 32) -- ultimul timestep
return self.head(x) # (B, 16)
```
```
model = TinyTST()
total = sum(p.numel() for p in model.parameters())
print(f"Parametri totali: {total:,}")
```
##### Pas 5 — Antrenare

```
optimizer = Adam(model.parameters(), lr=1e-3)
scheduler = CosineAnnealingLR(optimizer, T_max=200)
loss_fn = nn.MSELoss()
```
```
print("Antrenare...")
for epoch in range(EPOCHS):
total_loss = 0.
for xb, yb in loader:
pred = model(xb)
loss = loss_fn(pred, yb)
optimizer.zero_grad()
loss.backward()
optimizer.step()
total_loss += loss.item()
scheduler.step()
if epoch % 50 == 0:
avg = total_loss / len(loader)
print(f"Epoch {epoch:3d} | Loss: {avg:.6f}")
```
```
torch.save(model.state_dict(), "tinyTST.pt")
print("Model salvat: tinyTST.pt")
```
##### Pas 6 — Export model_weights.h pentru ESP32-P

```
def tensor_to_c(name, tensor):
flat = tensor.detach().numpy().flatten()
vals = ", ".join(f"{v:.8f}f" for v in flat)
shape_str = "x".join(str(d) for d in tensor.shape)
return f"// {name} shape={shape_str}\n" \
f"const float {name}[{len(flat)}] = {{\n {vals}\n}};\n\n"
```

```
# Incarca modelul antrenat
model.load_state_dict(torch.load("tinyTST.pt"))
model.eval()
```
```
sd = model.state_dict()
```
```
with open("model_weights.h", "w") as f:
f.write("#pragma once\n")
f.write("// Auto-generat de train.py\n\n")
f.write(f"#define MW_N_FEATURES {N_FEAT}\n")
f.write(f"#define MW_D_MODEL 32\n")
f.write(f"#define MW_WINDOW 99\n\n")
```
```
for key, tensor in sd.items():
cname = key.replace(".", "_")
f.write(tensor_to_c(cname, tensor))
```
```
# Scaler bounds pentru normalizare pe ESP
mins = scaler.data_min_
maxs = scaler.data_max_
m_s = ", ".join(f"{v:.8f}f" for v in mins)
mx_s = ", ".join(f"{v:.8f}f" for v in maxs)
f.write(f"const float SCALER_MIN[{N_FEAT}] = {{\n {m_s}\n}};\n")
f.write(f"const float SCALER_MAX[{N_FEAT}] = {{\n {mx_s}\n}};\n")
```
```
sz = os.path.getsize("model_weights.h") / 1024
print(f"model_weights.h generat: {sz:.1f} KB")
print("Copiaza model_weights.h in ESP32_P4_OBD/main/")
```
## 6. Calibrarea Pe Masina (5 Minute)

Dupa ce flashuiesti firmware-ul cu modelul integrat, calibrarea personalizeaza pragurile de anomalie
pentru masina ta specifica.

### 6.1 De ce e necesara calibrarea?

Modelul a invatat pattern-uri generale. Masina ta poate avea:

- MAF care oscileaza mai mult decat media — normal pentru motorul tau
- STFT care merge constant la -8% — caracteristic acestui ECU
- RPM la ralanti de 950 rpm in loc de 800 — normal pentru aceasta masina

Fara calibrare, aceste caracteristici individuale ar genera alarme false. Calibrarea invata "normal-ul"
specific masinii tale.

### 6.2 Procedura

```
Pas Actiune Ce se intampla
```
```
1 Porneste masina Asteapta conectarea WiFi (15-30s). Dashboard vizibil in browser.
```
```
2 Apasa BOOT pe placa Calibrarea porneste. Tab ML din browser arata bara de progres galbena.
```

```
3 Conduce normal 5 minute Sistemul inregistreaza distributia MSE pentru fiecare modul. Evita accelerari bruste sau frane dure.
```
```
4 Bara ajunge la 100% Pragurile se calculeaza: threshold[i] = mean_mse[i] + 3 x std_mse[i]
```
```
5 Salvare automata Pragurile se salveaza in NVS flash. Supravietuiesc rebootnecesara recalibrarea. - ului. Nu mai e
```
### 6.3 Matematica — Regula 3-Sigma

Dupa 5 minute (3000 samples la 100ms per modul), pentru fiecare modul i:

```
mean[i] = suma_mse[i] / n_samples
variance[i] = suma_mse_patrat[i] / n_samples - mean[i]^
std[i] = sqrt(variance[i])
threshold[i] = mean[i] + 3 * std[i]
```
```
// Statistic: 99.7% din valorile normale cad sub threshold
// Orice MSE > threshold = anomalie cu incredere 99.7%
```
### 6.4 Recalibrare

- Dupa reparatii majore (motor, catalizator, injectoare) — recalibrare obligatorie
- La schimbarea sezonului (vara/iarna) — optionala dar recomandata
- Daca apar alarme false frecvente — recalibrare
- Procedura identica: BOOT button + 5 minute conducere normala

## 7. Integrarea Modelului pe ESP32-P

### 7.1 Dupa antrenare — ce faci

Copiezi model_weights.h in folderul main/ al proiectului si inlocuiesti functiile infer_*() din
ml_stub.cpp cu forward pass real. Structura de date (calibrare, thresholds, alerte, broadcast
WebSocket) ramane identica.

### 7.2 Forward pass pe ESP32 — schita

```
// In ml_stub.cpp, inlocuiesti infer_intake() cu:
static float infer_intake(const GlobalTelemetry *t) {
// 1. Construieste fereastra din ring buffer (99 × 6 features)
// 2. Normalizeaza cu SCALER_MIN/SCALER_MAX din model_weights.h
// 3. input_proj: Linear(6 → 32) — matrix multiply
// 4. TransformerEncoder × 2 — self-attention
// 5. Ultimul timestep → Linear(32 → 6)
// 6. Denormalizeaza predictia
// 7. MSE(predictie, valoare_reala_normalizata)
// 8. Return MSE
}
```
```
// Implementarea completa ~300 linii C
// Va fi generata separat cand model_weights.h este gata
```

_Nota: Implementarea completa C a forward pass-ului (matrix multiply, layer norm, self-attention,
softmax) va fi generata de Claude dupa ce ai antrenat modelul si ai model_weights.h gata._

## 8. Timeline Recomandat

```
Etapa Activitate Detalii
```
```
Saptamana 1 Colectare date Mergi cu masina 2Variat: oras, autostrada, ralanti.-3 ore total. Colecteaza 3 - 5 fisiere CSV.
```
```
Saptamana 2 Antrenare PC Rulezi train.py pe toate CSVGPU. Rezultat: model_weights.h.-urile. ~3h pe CPU, 30min pe
```
```
Saptamana 3 Integrare P4 Copiezi model_weights.h in proiect. Claude genereaza codul C forward pass. Build + flash.
```
```
Prima iesire Calibrare BOOT button + 5 minute conducere normala. Praguri personalizate salvate in flash.
```
```
De atunci Productie Detectie anomalii live. Alerte in browser pe telefon. Download CSV pentru analiza periodica.
```
Date bazate pe sesiunea reala predict_7.csv — 33.803 randuri — 06.04.2026 | ESP32-P4-WIFI6 Waveshare | ESP-IDF v5.3.


