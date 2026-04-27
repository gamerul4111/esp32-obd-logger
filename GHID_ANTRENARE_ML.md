# Ghid Antrenare ML — TinyTST pe GTX 960

**Hardware target antrenare**: PC cu NVIDIA GTX 960 (4GB VRAM, Maxwell CC 5.2)
**Hardware target inferenta**: ESP32-P4 (400MHz, 768KB SRAM, 8MB PSRAM)
**Date disponibile**: ~6 ore, 26 fisiere CSV, drum variat urban, mers sportiv

---

## Pasul 1 — Verifica CUDA pe PC

Deschide Command Prompt si ruleaza:

```
nvcc --version
nvidia-smi
```

**Daca `nvcc` nu e gasit**: CUDA nu e instalat.
Du-te la https://developer.nvidia.com/cuda-11-8-0-download-archive si instaleaza **CUDA 11.8**.
GTX 960 (Maxwell CC 5.2) functioneaza cu CUDA 11.8 si 12.x — 11.8 e mai stabil pe Maxwell.

**Daca `nvcc` e gasit**: verifica versiunea. Orice versiune >= 11.6 e buna.

---

## Pasul 2 — Instaleaza Python si dependentele

Daca nu ai Python 3.9+:
```
winget install Python.Python.3.11
```

Creeaza un folder de lucru (ex. `C:\ML_OBD\`) si pune acolo toate CSV-urile.

Instaleaza PyTorch cu suport CUDA 11.8:
```
pip install torch torchvision torchaudio --index-url https://download.pytorch.org/whl/cu118
pip install pandas numpy scikit-learn
```

Verifica ca GPU-ul e detectat:
```
python -c "import torch; print('CUDA:', torch.cuda.is_available()); print('GPU:', torch.cuda.get_device_name(0) if torch.cuda.is_available() else 'N/A')"
```

Output asteptat:
```
CUDA: True
GPU: NVIDIA GeForce GTX 960
```

Daca apare `CUDA: False` — reinstaleaza PyTorch cu comanda de mai sus sau verifica driverul NVIDIA.

---

## Pasul 3 — Scrie train.py

Creeaza fisierul `train.py` in acelasi folder cu CSV-urile. Continut complet:

```python
import pandas as pd
import numpy as np
import torch
import torch.nn as nn
from sklearn.preprocessing import MinMaxScaler
from torch.utils.data import DataLoader, TensorDataset
from torch.optim import Adam
from torch.optim.lr_scheduler import CosineAnnealingLR
import pickle, glob, os, time

# ── Configurare ───────────────────────────────────────────────────────────────

FEATURES = [
    "RPM", "Speed", "TPS%", "TPS_V",
    "Load%", "AbsLoad%", "Coolant", "IAT",
    "MAF", "Timing", "PedalD%", "PedalE%",
    "O2V1", "O2V2", "STFT", "LTFT"
]
# LTFT ramane in model pentru consistenta cu CSV-ul
# Contributia lui la MSE va fi mica (se schimba lent) — nu afecteaza detectia

N_FEAT   = len(FEATURES)   # 16
WINDOW   = 100             # 5 secunde la 20Hz
STRIDE   = 5               # pas fereastra — echilibru intre diversitate si timp antrenare
BATCH    = 128             # batch mare pentru GPU
EPOCHS   = 500
D_MODEL  = 32
NHEAD    = 4
DIM_FF   = 64
N_LAYERS = 2

device = torch.device('cuda' if torch.cuda.is_available() else 'cpu')
print(f"Device: {device}")
if device.type == 'cuda':
    print(f"GPU: {torch.cuda.get_device_name(0)}")
    print(f"VRAM: {torch.cuda.get_device_properties(0).total_memory / 1024**3:.1f} GB")

# ── Citire CSV ────────────────────────────────────────────────────────────────

# IMPORTANT: fisierele se numesc predict1.csv, predict2.csv etc. (fara underscore)
files = sorted(glob.glob("predict*.csv"))
if not files:
    raise FileNotFoundError("Nu am gasit fisiere predict*.csv in folderul curent!")

print(f"\nFisiere gasite: {len(files)}")
dfs = []
for f in files:
    df = pd.read_csv(f)
    # Verifica ca toate coloanele necesare exista
    missing = [c for c in FEATURES if c not in df.columns]
    if missing:
        print(f"  ATENTIE {f}: coloane lipsa {missing} — sarit")
        continue
    df[FEATURES] = df[FEATURES].fillna(0)
    dfs.append(df)
    print(f"  {f}: {len(df)} randuri")

if not dfs:
    raise RuntimeError("Niciun fisier valid!")

df_all = pd.concat(dfs, ignore_index=True)
print(f"\nTotal randuri: {len(df_all):,}")

# ── Normalizare MinMax [-1, 1] ────────────────────────────────────────────────

scaler = MinMaxScaler(feature_range=(-1, 1))
data_norm = scaler.fit_transform(df_all[FEATURES].values).astype(np.float32)

with open("scaler.pkl", "wb") as f:
    pickle.dump(scaler, f)
print("Scaler salvat: scaler.pkl")

# Afiseaza range-urile reale din date
print("\nRange-uri din datele reale:")
for i, feat in enumerate(FEATURES):
    print(f"  {feat:12s}: {scaler.data_min_[i]:.3f} – {scaler.data_max_[i]:.3f}")

# ── Sliding windows ───────────────────────────────────────────────────────────

print(f"\nGenerez ferestre (WINDOW={WINDOW}, STRIDE={STRIDE})...")
windows = []
for i in range(0, len(data_norm) - WINDOW, STRIDE):
    windows.append(data_norm[i : i + WINDOW])

X = np.array(windows, dtype=np.float32)
print(f"Windows generate: {len(X):,}")
print(f"Shape dataset: {X.shape}")  # (N_windows, 100, 16)

# Input = primele 99 timesteps, Target = al 100-lea
X_in  = torch.tensor(X[:, :99, :])   # (N, 99, 16)
X_out = torch.tensor(X[:, 99,  :])   # (N, 16)

dataset = TensorDataset(X_in, X_out)
loader  = DataLoader(
    dataset,
    batch_size=BATCH,
    shuffle=True,
    num_workers=2,
    pin_memory=(device.type == 'cuda')
)
print(f"Batches per epoch: {len(loader):,}")

# ── Arhitectura TinyTST ───────────────────────────────────────────────────────

class TinyTST(nn.Module):
    def __init__(self, n_feat=N_FEAT, d_model=D_MODEL, nhead=NHEAD,
                 dim_ff=DIM_FF, n_layers=N_LAYERS):
        super().__init__()
        self.proj  = nn.Linear(n_feat, d_model)
        enc_layer  = nn.TransformerEncoderLayer(
            d_model=d_model, nhead=nhead,
            dim_feedforward=dim_ff, dropout=0.1,
            batch_first=True
        )
        self.trunk = nn.TransformerEncoder(enc_layer, num_layers=n_layers)
        self.head  = nn.Linear(d_model, n_feat)

    def forward(self, x):
        x = self.proj(x)        # (B, 99, 32)
        x = self.trunk(x)       # (B, 99, 32)
        x = x[:, -1, :]         # (B, 32) — ultimul timestep
        return self.head(x)     # (B, 16)

model = TinyTST().to(device)
total_params = sum(p.numel() for p in model.parameters())
print(f"\nParametri model: {total_params:,}")
print(f"RAM weights: ~{total_params * 4 / 1024:.0f} KB")

# ── Antrenare ─────────────────────────────────────────────────────────────────

optimizer = Adam(model.parameters(), lr=1e-3, weight_decay=1e-5)
scheduler = CosineAnnealingLR(optimizer, T_max=EPOCHS)
loss_fn   = nn.MSELoss()

print(f"\nIncepe antrenarea pe {device}...")
print("-" * 50)

t_start = time.time()
best_loss = float('inf')

for epoch in range(EPOCHS):
    model.train()
    total_loss = 0.0

    for xb, yb in loader:
        xb, yb = xb.to(device), yb.to(device)
        pred = model(xb)
        loss = loss_fn(pred, yb)
        optimizer.zero_grad()
        loss.backward()
        optimizer.step()
        total_loss += loss.item()

    scheduler.step()
    avg_loss = total_loss / len(loader)

    if avg_loss < best_loss:
        best_loss = avg_loss
        torch.save(model.state_dict(), "tinyTST_best.pt")

    if epoch % 50 == 0 or epoch == EPOCHS - 1:
        elapsed = time.time() - t_start
        eta = elapsed / (epoch + 1) * (EPOCHS - epoch - 1)
        print(f"Epoch {epoch:3d}/{EPOCHS} | Loss: {avg_loss:.6f} | "
              f"Best: {best_loss:.6f} | Elapsed: {elapsed:.0f}s | ETA: {eta:.0f}s")

torch.save(model.state_dict(), "tinyTST.pt")
print(f"\nAntrenare finalizata! Best loss: {best_loss:.6f}")
print("Salvat: tinyTST.pt (final), tinyTST_best.pt (best)")

# ── Export model_weights.h pentru ESP32-P4 ────────────────────────────────────

print("\nGenerez model_weights.h...")

# Incarca cel mai bun model
model.load_state_dict(torch.load("tinyTST_best.pt", map_location='cpu'))
model.eval()

sd = model.state_dict()

def arr_to_c(name, tensor):
    """Converteste tensor PyTorch la array C float."""
    flat = tensor.detach().cpu().numpy().flatten()
    vals = ", ".join(f"{v:.8f}f" for v in flat)
    dims = "x".join(str(d) for d in tensor.shape)
    return (f"// {name}  shape=({dims})\n"
            f"static const float {name}[{len(flat)}] = {{\n"
            f"    {vals}\n"
            f"}};\n\n")

with open("model_weights.h", "w") as f:
    f.write("#pragma once\n")
    f.write("// Auto-generat de train.py — NU edita manual\n\n")

    # Constante arhitectura
    f.write(f"#define MW_N_FEATURES  {N_FEAT}\n")
    f.write(f"#define MW_D_MODEL     {D_MODEL}\n")
    f.write(f"#define MW_NHEAD       {NHEAD}\n")
    f.write(f"#define MW_DIM_FF      {DIM_FF}\n")
    f.write(f"#define MW_N_LAYERS    {N_LAYERS}\n")
    f.write(f"#define MW_WINDOW      99\n\n")

    # Scaler bounds (pentru normalizare pe ESP32)
    mins = scaler.data_min_
    maxs = scaler.data_max_
    f.write(f"// Scaler MinMax — range-uri din datele reale de antrenare\n")
    f.write(f"static const float SCALER_MIN[{N_FEAT}] = {{\n    ")
    f.write(", ".join(f"{v:.8f}f" for v in mins))
    f.write(f"\n}};\n")
    f.write(f"static const float SCALER_MAX[{N_FEAT}] = {{\n    ")
    f.write(", ".join(f"{v:.8f}f" for v in maxs))
    f.write(f"\n}};\n\n")

    # Proj layer (input projection: 16 → 32)
    f.write(arr_to_c("PROJ_W", sd["proj.weight"]))      # (32, 16)
    f.write(arr_to_c("PROJ_B", sd["proj.bias"]))        # (32)

    # Transformer layers
    for l in range(N_LAYERS):
        prefix = f"trunk.layers.{l}"
        lp = f"L{l}"

        # Self-attention — in_proj_weight e Q,K,V concatenate (96, 32)
        # Le separam in Q, K, V fiecare (32, 32)
        ipw = sd[f"{prefix}.self_attn.in_proj_weight"]   # (96, 32)
        ipb = sd[f"{prefix}.self_attn.in_proj_bias"]     # (96)

        f.write(arr_to_c(f"{lp}_ATTN_Q_W", ipw[:D_MODEL, :]))           # (32, 32)
        f.write(arr_to_c(f"{lp}_ATTN_Q_B", ipb[:D_MODEL]))               # (32)
        f.write(arr_to_c(f"{lp}_ATTN_K_W", ipw[D_MODEL:2*D_MODEL, :]))  # (32, 32)
        f.write(arr_to_c(f"{lp}_ATTN_K_B", ipb[D_MODEL:2*D_MODEL]))      # (32)
        f.write(arr_to_c(f"{lp}_ATTN_V_W", ipw[2*D_MODEL:, :]))         # (32, 32)
        f.write(arr_to_c(f"{lp}_ATTN_V_B", ipb[2*D_MODEL:]))             # (32)

        # Output projection
        f.write(arr_to_c(f"{lp}_ATTN_OUT_W", sd[f"{prefix}.self_attn.out_proj.weight"]))  # (32, 32)
        f.write(arr_to_c(f"{lp}_ATTN_OUT_B", sd[f"{prefix}.self_attn.out_proj.bias"]))    # (32)

        # Feed-forward
        f.write(arr_to_c(f"{lp}_FF1_W", sd[f"{prefix}.linear1.weight"]))  # (64, 32)
        f.write(arr_to_c(f"{lp}_FF1_B", sd[f"{prefix}.linear1.bias"]))    # (64)
        f.write(arr_to_c(f"{lp}_FF2_W", sd[f"{prefix}.linear2.weight"]))  # (32, 64)
        f.write(arr_to_c(f"{lp}_FF2_B", sd[f"{prefix}.linear2.bias"]))    # (32)

        # Layer norms
        f.write(arr_to_c(f"{lp}_NORM1_G", sd[f"{prefix}.norm1.weight"]))  # (32) gamma
        f.write(arr_to_c(f"{lp}_NORM1_B", sd[f"{prefix}.norm1.bias"]))    # (32) beta
        f.write(arr_to_c(f"{lp}_NORM2_G", sd[f"{prefix}.norm2.weight"]))  # (32)
        f.write(arr_to_c(f"{lp}_NORM2_B", sd[f"{prefix}.norm2.bias"]))    # (32)

    # Head (output: 32 → 16)
    f.write(arr_to_c("HEAD_W", sd["head.weight"]))   # (16, 32)
    f.write(arr_to_c("HEAD_B", sd["head.bias"]))     # (16)

sz_kb = os.path.getsize("model_weights.h") / 1024
print(f"model_weights.h generat: {sz_kb:.1f} KB")
print("\nFisiere generate:")
print("  tinyTST_best.pt   — ponderile PyTorch (pastreaza pentru reantrenare)")
print("  tinyTST.pt        — ponderile finale (ultimul epoch)")
print("  scaler.pkl        — scaler MinMax (pastreaza pentru referinta)")
print("  model_weights.h   — array-uri C pentru ESP32-P4")
print("\nPas urmator: copiaza model_weights.h in ESP32_P4_OBD/main/")
```

---

## Pasul 4 — Ruleaza antrenarea

```
cd C:\ML_OBD
python train.py
```

### Output asteptat la inceput
```
Device: cuda
GPU: NVIDIA GeForce GTX 960
VRAM: 4.0 GB

Fisiere gasite: 26
  predict1.csv: 33803 randuri
  predict2.csv: 28450 randuri
  ...
Total randuri: ~430,000

Parametri model: ~18,500
RAM weights: ~72 KB

Incepe antrenarea pe cuda...
Epoch   0/500 | Loss: 0.180000 | Best: 0.180000 | Elapsed: 3s | ETA: 1500s
Epoch  50/500 | Loss: 0.012000 | Best: 0.011000 | Elapsed: 90s | ETA: 810s
```

### Durata estimata pe GTX 960
- Cu STRIDE=5: **~86.000 windows** → **20-40 minute**
- Cu STRIDE=1: **~430.000 windows** → **1.5-2 ore**

Incepe cu STRIDE=5. Daca loss-ul final e > 0.010 dupa 500 epoch, poti incerca STRIDE=2.

### Criterii de succes la final
| Loss final | Interpretare |
|-----------|-------------|
| < 0.003   | Excelent — model a invatat bine |
| 0.003–0.010 | Bun — suficient pentru detectie |
| 0.010–0.030 | Acceptabil — mai multe date sau mai multi epoci |
| > 0.030   | Problematic — verifica CSV-urile sau mareste modelul |

### Daca antrenarea se opreste cu eroare CUDA out of memory
Micsoreaza batch-ul:
```python
BATCH = 64   # in loc de 128
```

---

## Pasul 5 — Verifica model_weights.h

Dupa rulare, deschide `model_weights.h` si verifica:

1. **Dimensiune**: intre 60 KB si 120 KB — normal. Daca e > 200 KB ceva e gresit.
2. **Primele linii** trebuie sa arate asa:
```c
#pragma once
// Auto-generat de train.py — NU edita manual

#define MW_N_FEATURES  16
#define MW_D_MODEL     32
...
static const float SCALER_MIN[16] = {
    0.00000000f, 0.00000000f, ...   // RPM min, Speed min, ...
};
static const float SCALER_MAX[16] = {
    3470.00000000f, 85.00000000f, ...  // RPM max, Speed max, ...
};
```
3. **SCALER_MAX[0]** (RPM max) trebuie sa fie in jur de 3000-4500 — valoarea maxima din datele tale.

---

## Pasul 6 — Copiaza pe proiect

```
copy model_weights.h C:\Users\copacu\Desktop\MERGE_P4\incercare_sd_merge_wifi_sd_net_coduri\main\
```

Dupa aceasta copiere, proiectul ESP32-P4 are tot ce ii trebuie pentru implementarea forward pass-ului C.

---

## Ce contine model_weights.h — rezumat

| Array C | Shape | Rol |
|---------|-------|-----|
| `SCALER_MIN[16]`, `SCALER_MAX[16]` | (16) | Normalizare feature pe ESP32 |
| `PROJ_W[512]`, `PROJ_B[32]` | (32×16), (32) | Input projection: 16 → 32 |
| `L0_ATTN_Q_W`, `L0_ATTN_K_W`, `L0_ATTN_V_W` | (32×32) fiecare | Self-attention Q, K, V layer 0 |
| `L0_ATTN_OUT_W`, `L0_ATTN_OUT_B` | (32×32), (32) | Output projection attention layer 0 |
| `L0_FF1_W`, `L0_FF1_B` | (64×32), (64) | Feed-forward expand layer 0 |
| `L0_FF2_W`, `L0_FF2_B` | (32×64), (32) | Feed-forward contract layer 0 |
| `L0_NORM1_*`, `L0_NORM2_*` | (32) fiecare | Layer normalization layer 0 |
| `L1_*` | identic cu L0 | Layer 1 transformer |
| `HEAD_W[512]`, `HEAD_B[16]` | (16×32), (16) | Output projection: 32 → 16 |

---

## Dupa model_weights.h — ce urmeaza pe ESP32-P4

Acesta e subiectul unui alt ghid (GHID_FORWARD_PASS_C.md) care va fi scris dupa ce ai fisierul generat.
Pe scurt, in `ml_stub.cpp` se vor implementa:

1. Ring buffer circular 100 × telemetry_t
2. Normalizare cu SCALER_MIN/SCALER_MAX
3. Forward pass C: Linear → TransformerLayer × 2 → Linear
4. MSE per grup de features (5 module)
5. Calibrare 3-sigma + NVS persistence

**Nu incepe implementarea C pana nu ai model_weights.h generat si verificat.**
Ponderile concrete din fisier vor dicta exact cum se scrie forward pass-ul.
