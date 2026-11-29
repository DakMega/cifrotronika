# cifrotronika

**Digital Twin Analog Tape Machine — VST3 & Standalone Audio Plugin**

[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)
[![JUCE 9.0.4](https://img.shields.io/badge/JUCE-9.0.4-orange.svg)](https://juce.com/)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)](https://isocpp.org/)
[![Formats](https://img.shields.io/badge/Formats-VST3%20%7C%20Standalone-informational.svg)](#building-from-source)
[![Platforms](https://img.shields.io/badge/Platforms-macOS%20Universal%202%20%7C%20Windows%20x64-lightgrey.svg)](#building-from-source)

**cifrotronika** is a real-time C++20 digital twin tape machine plugin (`VST3` & `Standalone`) by **DakMega**. Rather than relying on generic curve approximations, it reproduces the measured linear, nonlinear, magnetic, and transport behavior of real reel-to-reel and cassette tape machines from dedicated **Tape Profile Databases (`.tpdb`)**.

> **Free & Open-Source Plugin · Modular Tape Profile Databases**  
> The **cifrotronika** plugin source code and binaries are **100% free** under **GNU GPLv3** (see [`LICENSES.md`](LICENSES.md) for JUCE 9 AGPLv3 combined-work terms).  
> **Tape Profile Databases (`.tpdb`)** are distributed **separately** (both free packs and paid commercial machine/tape libraries via Telegram and future official channels) under [`EULA.md`](EULA.md).

---

## Key Features

### High-Precision `tapedb_dsp` Engine (`core_dsp/`)
- **Linear & Phase Modeling:**
  - `LinearMasterFir` & `PhaseResponseFir` — measured magnitude and phase response convolution
  - `WallaceLinearFilter` & `HeadBumpFilter` — tape-to-head spacing loss and low-frequency head-bump contours
  - `AzimuthAllpass` & `TapeDispersionFilter` — inter-channel azimuth delay/phase skew and high-frequency gap dispersion
- **Nonlinear Magnetic & Circuit Modeling:**
  - `HysteresisEngine` — directional magnetic hysteresis LUT modeling
  - `Saturation3dEngine` — 3D nonlinear saturation lookup tables
  - `VolterraEngine` — measured 2nd- and 3rd-order Volterra kernels (`H2` / `H3`)
  - `TapeSlewRateLimiter` — adaptive record-head eddy-current slew limiting
  - `ThdEstimator` — real-time Total Harmonic Distortion telemetry
- **Transport & Analog Floor:**
  - `WowFlutterEngine` — PSD-driven pitch/speed modulation with optional DAW host transport synchronization
  - `NoiseGenerator` — measured tape bias hiss and electronics noise floor PSDs

### Studio Workflow & UI (`plugin/`)
- **Bilingual Interface:** Built-in **Russian (RU)** and **English (EN)** vector/raster UI (`CifrotronikaAssets`).
- **Analog Metering:** Ballistic VU meters, MOL/CLIP LED indicators, and real-time THD readout.
- **Channel & Gain Controls:** Input/Output Gain, Gain Match, Dry/Wet mix, per-channel controls, Noise & Wow/Flutter depth, and Bypass.
- **Offline & Drag-and-Drop Profile Loading:** Drop `.tpdb` or `.cifrolic` files directly onto the plugin window, or place them in `~/Documents/cifrotronika/TapeProfiles/`.
- **100% Offline Privacy:** Zero network calls (`JUCE_USE_CURL=0`, `JUCE_WEB_BROWSER=0`). Protected `.tpdb` profiles are verified locally in RAM using **Monocypher 4.0.2** (`X25519`, `Ed25519`, `BLAKE2b-256`, `ChaCha20-Poly1305`).

---

## Tape Profile Databases (`.tpdb`)

**cifrotronika** loads external `.tpdb` profile packages at runtime from:
- **macOS / Linux:** `~/Documents/cifrotronika/TapeProfiles/`
- **Windows:** `%USERPROFILE%\Documents\cifrotronika\TapeProfiles\`

### Obtaining `.tpdb` Profiles
- Official free demo packs and commercial tape/machine profile databases are distributed separately via our official Telegram bot: **[@cifrotronika_bot](https://t.me/cifrotronika_bot)** (with additional distribution channels to be added in the future).
- For machine-bound commercial `.tpdb` packs, open **Machine Code / Activation...** in the plugin menu to copy your `CIFRO2-...` code, send it to **[@cifrotronika_bot](https://t.me/cifrotronika_bot)**, and import the delivered `.tpdb` / `.cifrolic` file by dragging it into the plugin window.

<p align="center">
  <a href="https://t.me/cifrotronika_bot">
    <img src="docs/assets/cifrotronika_bot_qr.jpg" alt="@cifrotronika_bot Telegram QR Code" width="220" />
  </a>
</p>

> **Legal Note:** `.tpdb` database files are independent data works, not part of this GPLv3 repository, and are governed by [`EULA.md`](EULA.md). See [`DISCLAIMER.md`](DISCLAIMER.md) for hardware/tape trademark non-affiliation notices.

---

## Building from Source

### Prerequisites
- **CMake** `>= 3.22`
- **C++20 Compiler** (Clang / AppleClang on macOS, MSVC 2022 on Windows, GCC/Clang on Linux)
- **JUCE 9.0.4** (external dependency — clone from [juce-framework/JUCE](https://github.com/juce-framework/JUCE))

### macOS (Native & Universal 2)
```bash
# Configure and build Release targets
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=/path/to/JUCE
cmake --build build -j

# Run all C++ test suites
ctest --test-dir build --output-on-failure
```

To build a **macOS Universal 2 (`arm64;x86_64`)** VST3 and install locally (see [`rebuild.sh`](rebuild.sh)):
```bash
cmake -B build_universal -S . -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DJUCE_DIR=/path/to/JUCE
cmake --build build_universal --target cifrotronika_VST3 --config Release -j
```

### Windows (x64, Visual Studio 2022)
Set `JUCE_DIR` (or place JUCE at `C:\JUCE`) and run [`build_on_windows.bat`](build_on_windows.bat), or configure manually:
```powershell
cmake -B build -S . -G "Visual Studio 17 2022" -A x64 -DJUCE_DIR="C:\JUCE"
cmake --build build --config Release --target cifrotronika_VST3 -j 8
```

### Repository Targets
| Target | Type | Description |
| :--- | :--- | :--- |
| `cifrotronika` | VST3 / Standalone | Main JUCE audio plugin (`DkMg` / `Cfr1`) |
| `tapedb_dsp` | Static Library | Pure C++20 DSP engine & `.tpdb` loader |
| `tapedb_process_wav` | CLI Executable | Offline WAV file processor (`tools/TapeDbProcessWav.cpp`) |
| `tapedb_tests` | CTest Suite | Core DSP, parser, linear/nonlinear, and twin validation tests |
| `tapedb_plugin_tests` | CTest Suite | Headless `AudioProcessor` tests |
| `tapedb_stress_tests` | CTest Suite | Adversarial stress tests |
| `tapedb_vst3_host_test` | CTest Suite | Automated VST3 host load & processing check |

---

## Repository Structure

```text
cifrotronika/
├── core_dsp/               # Pure C++20 DSP engine, .tpdb loader, LicenseManager & Monocypher
├── plugin/                 # JUCE AudioProcessor, localized Editor & asset wrappers
├── assets/cifrotronika/    # Vector (SVG) & raster (PNG) UI assets + CMake binary baking
├── tests/                  # C++ unit, plugin, stress, and loopback validation tests
├── tools/                  # Offline WAV CLI (TapeDbProcessWav), VST3 host test, packagers
├── CMakeLists.txt          # Top-level CMake configuration
├── LICENSE                 # GNU General Public License v3.0
├── LICENSES.md             # Full licensing breakdown (GPLv3, JUCE 9 AGPLv3, Monocypher, .tpdb)
├── EULA.md                 # End User License Agreement for official binaries & .tpdb packs
├── CLA.md                  # Individual Contributor License Agreement
├── CONTRIBUTING.md         # Contribution workflow, DCO sign-off, and real-time DSP rules
├── DISCLAIMER.md           # "AS-IS" warranty disclaimer, audio safety & trademark notices
└── SECURITY.md             # Private vulnerability reporting policy
```

---

## Legal, Licensing & Contributing

- **Software License:** [`LICENSE`](LICENSE) (GNU GPLv3) & [`LICENSES.md`](LICENSES.md) (JUCE 9 AGPLv3 / Commercial compatibility & Monocypher BSD-2-Clause / CC0)
- **End User License Agreement:** [`EULA.md`](EULA.md) (Official binaries & separately distributed `.tpdb` Tape Profile Databases)
- **Contributor Agreement:** [`CLA.md`](CLA.md) & [`CONTRIBUTING.md`](CONTRIBUTING.md)
- **Disclaimers & AS-IS Notice:** [`DISCLAIMER.md`](DISCLAIMER.md)
- **Security Policy:** [`SECURITY.md`](SECURITY.md)

**Author & Maintainer:** DakMega (`igoros7755@gmail.com`)

---

<a id="русская-версия"></a>

## Русская версия (краткое руководство)

**cifrotronika** — это цифровой двойник аналоговых магнитофонов в формате **VST3** и **Standalone** на базе C++20-движка `tapedb_dsp` (разработчик **DakMega**). Вместо усреднённых аппроксимаций плагин воспроизводит измеренное линейное, нелинейное, магнитное и транспортное поведение реальных катушечных и кассетных аппаратов из отдельных **баз профилей плёнки (`.tpdb`)**.

> **Бесплатный плагин с открытым кодом · Модульные базы профилей**  
> Исходный код и бинарные сборки плагина **cifrotronika** распространяются **полностью бесплатно** по лицензии **GNU GPLv3** (с учётом условий **AGPLv3** при сборке с открытым JUCE 9 — см. [`LICENSES.md`](LICENSES.md)).  
> **Базы профилей (`.tpdb`)** распространяются **отдельно** (бесплатные демо-паки и платные коммерческие библиотеки через Telegram-бота **[@cifrotronika_bot](https://t.me/cifrotronika_bot)** и будущие официальные каналы) на условиях [`EULA.md`](EULA.md).

### Основные возможности
- **Линейная и фазовая модель:** `LinearMasterFir`, `PhaseResponseFir`, `WallaceLinearFilter`, `HeadBumpFilter`, `AzimuthAllpass`, `TapeDispersionFilter`.
- **Нелинейная магнитная и схемотехническая модель:** `HysteresisEngine`, `Saturation3dEngine` (3D LUT), `VolterraEngine` (ядра H2/H3), `TapeSlewRateLimiter`, `ThdEstimator`.
- **Транспорт и аналоговые артефакты:** `WowFlutterEngine` (с синхронизацией с транспортом DAW) и `NoiseGenerator` (PSD шума плёнки и электроники).
- **Двуязычный интерфейс (EN / RU):** по умолчанию английский язык с мгновенным переключением на русский.
- **100% оффлайн-работа:** плагин не совершает сетевых запросов; защищённые `.tpdb` проверяются локально в RAM через Monocypher (`X25519`, `Ed25519`, `BLAKE2b-256`, `ChaCha20-Poly1305`).

### Папка профилей `.tpdb` и активация
- **macOS / Linux:** `~/Documents/cifrotronika/TapeProfiles/`
- **Windows:** `%USERPROFILE%\Documents\cifrotronika\TapeProfiles\`
- Для активации защищённых `.tpdb`-паков откройте в меню плагина **«Код машины / Активация...»**, скопируйте код `CIFRO2-...`, отправьте его боту **[@cifrotronika_bot](https://t.me/cifrotronika_bot)** и перетащите полученный файл `.tpdb` / `.cifrolic` прямо в окно плагина.

### Сборка из исходников
```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=/path/to/JUCE
cmake --build build -j
ctest --test-dir build -R "TapeDbPluginTests|TapeDbVst3HostTest" --output-on-failure
```

### Юридические документы
- [`LICENSE`](LICENSE) — GNU GPLv3
- [`LICENSES.md`](LICENSES.md) — лицензии плагина, JUCE 9 (AGPLv3), Monocypher (BSD-2-Clause/CC0) и `.tpdb`
- [`EULA.md`](EULA.md) — пользовательское соглашение для бинарников и `.tpdb`-баз
- [`CLA.md`](CLA.md) и [`CONTRIBUTING.md`](CONTRIBUTING.md) — соглашение контрибьютора и правила участия
- [`DISCLAIMER.md`](DISCLAIMER.md) — отказ от ответственности («AS-IS»), безопасность слуха и товарные знаки
- [`SECURITY.md`](SECURITY.md) — политика сообщения об уязвимостях
