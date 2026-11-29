<a id="top"></a>

<div align="center">

# cifrotronika

**Digital Twin Analog Tape Machine — VST3 & Standalone Audio Plugin**

[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)
[![JUCE 9.x](https://img.shields.io/badge/JUCE-9.x%20(AGPLv3%20%2F%20Commercial)-orange.svg)](https://juce.com/)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg)](https://isocpp.org/)
[![Formats](https://img.shields.io/badge/Formats-VST3%20%7C%20Standalone-informational.svg)](#en-build)
[![Platforms](https://img.shields.io/badge/Platforms-macOS%20Universal%20%7C%20Windows%20x64%2FARM64%20%7C%20Linux%20x64%2FARM64-lightgrey.svg)](#en-installers)

<br />

[![English Documentation](https://img.shields.io/badge/🇬🇧_DOCUMENTATION-ENGLISH-1f6feb?style=for-the-badge)](#en-doc)
&nbsp;
[![Русская документация](https://img.shields.io/badge/🇷🇺_ДОКУМЕНТАЦИЯ-РУССКИЙ-2ea44f?style=for-the-badge)](#ru-doc)

</div>

---

<a id="en-doc"></a>

## Documentation

<p align="center">
  <img src="docs/assets/ui_en.jpg" alt="cifrotronika (Цифротроника) — Magnetic Tape Profiler VST3 UI" width="820" />
</p>

### Navigation
- [Overview & Distribution Model](#en-overview)
- [Key Features & DSP Architecture](#en-features)
- [Tape Profile Databases (`.tpdb`) & Activation](#en-profiles)
- [Pre-Built Installers (CI/CD)](#en-installers)
- [Building from Source](#en-build)
- [User Manual](#en-manual)
- [FAQ](#en-faq)
- [Repository Structure](#en-structure)
- [Legal, Licensing & Contributing](#en-legal)

---

<a id="en-overview"></a>

### Overview & Distribution Model

**cifrotronika** is a real-time C++20 digital twin tape machine plugin (`VST3` & `Standalone`) developed by **DakMega**. Rather than relying on generic curve approximations, it reproduces the measured linear, nonlinear, magnetic, and transport behavior of real reel-to-reel and cassette tape machines from dedicated **Tape Profile Databases (`.tpdb`)**.

> **Free & Open-Source Plugin · Modular Tape Profile Databases**  
> - The **cifrotronika** plugin source code and compiled binaries are **100% free** under **GNU GPLv3** (combined binaries built with open-source JUCE 9 are governed by **AGPLv3** — see [`LICENSES.md`](LICENSES.md)).  
> - **Tape Profile Databases (`.tpdb`)** are distributed **separately** (both free demo packs and paid commercial machine/tape libraries via **[@cifrotronika_bot](https://t.me/cifrotronika_bot)** and future official channels) under [`EULA.md`](EULA.md).

[⬆️ Top](#top)

---

<a id="en-features"></a>

### Key Features & DSP Architecture

#### High-Precision `tapedb_dsp` Engine (`core_dsp/`)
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

#### Studio Workflow & UI (`plugin/`)
- **Bilingual Interface:** Built-in **English (default)** and **Russian** vector/raster UI (`CifrotronikaAssets`).
- **Analog Metering:** Ballistic VU meters, MOL/CLIP LED indicators, and real-time THD readout.
- **Channel & Gain Controls:** Input/Output Gain, Gain Match, Dry/Wet mix, per-channel controls, Noise & Wow/Flutter depth, and Bypass.
- **Offline Drag-and-Drop Profile Loading:** Drop `.tpdb` or `.cifrolic` files directly onto the plugin window, or place them in your `TapeProfiles` folder.
- **100% Offline Privacy:** Zero network calls (`JUCE_USE_CURL=0`, `JUCE_WEB_BROWSER=0`). Protected `.tpdb` profiles are verified locally in RAM using **Monocypher 4.0.2** (`X25519`, `Ed25519`, `BLAKE2b-256`, `ChaCha20-Poly1305`).

[⬆️ Top](#top)

---

<a id="en-profiles"></a>

### Tape Profile Databases (`.tpdb`) & Activation

**cifrotronika** scans external `.tpdb` profile packages at runtime from:
- **macOS / Linux:** `~/Documents/cifrotronika/TapeProfiles/`
- **Windows:** `%USERPROFILE%\Documents\cifrotronika\TapeProfiles\`

#### Obtaining & Activating `.tpdb` Profiles
1. Official free demo packs and commercial tape/machine profile databases are distributed separately via our official Telegram bot: **[@cifrotronika_bot](https://t.me/cifrotronika_bot)** (additional channels will be added in the future).
2. For machine-bound commercial `.tpdb` packs, open **Machine Code / Activation...** in the plugin menu to copy your `CIFRO2-...` machine code.
3. Send your `CIFRO2-...` code to **[@cifrotronika_bot](https://t.me/cifrotronika_bot)**.
4. Drag and drop the delivered `.tpdb` / `.cifrolic` file directly onto the **cifrotronika** plugin window (or copy it into `TapeProfiles/`).

<p align="center">
  <a href="https://t.me/cifrotronika_bot">
    <img src="docs/assets/cifrotronika_bot_qr.jpg" alt="@cifrotronika_bot Telegram QR Code" width="210" />
  </a>
</p>

> **Legal Note:** `.tpdb` database files are independent data works, not part of this GPLv3 repository, and are governed by [`EULA.md`](EULA.md). See [`DISCLAIMER.md`](DISCLAIMER.md) for hardware/tape trademark non-affiliation notices.

[⬆️ Top](#top)

---

<a id="en-installers"></a>

### Pre-Built Installers (CI/CD)

Automated multi-platform builds and installers are generated via [GitHub Actions](.github/workflows/build-and-release.yml) and published on the **Releases** page for tagged versions (`v*`):

| Platform | Architecture | Installer / Archive |
| :--- | :--- | :--- |
| **macOS** | Universal 2 (`arm64` + `x86_64`) | `.dmg` installer + `.zip` |
| **Windows** | `x64` | Inno Setup `.exe` installer + `.zip` |
| **Windows** | `ARM64` | Inno Setup `.exe` installer + `.zip` |
| **Linux** | `x64` (`amd64`) | `.deb` package + `.tar.gz` |
| **Linux** | `ARM64` (`aarch64`) | `.deb` package + `.tar.gz` |

[⬆️ Top](#top)

---

<a id="en-build"></a>

### Building from Source

#### Prerequisites
- **CMake** `>= 3.22`
- **C++20 Compiler** (Clang / AppleClang on macOS, MSVC 2022 on Windows, GCC/Clang on Linux)
- **JUCE 9.x** (external dependency — clone from [juce-framework/JUCE](https://github.com/juce-framework/JUCE))

#### macOS (Native & Universal 2)
```bash
# Configure and build Release targets
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=/path/to/JUCE
cmake --build build -j

# Run self-contained C++ plugin & VST3 host tests
ctest --test-dir build -R "TapeDbPluginTests|TapeDbVst3HostTest" --output-on-failure
```

To build a **macOS Universal 2 (`arm64;x86_64`)** VST3 & Standalone:
```bash
cmake -B build_universal -S . -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DJUCE_DIR=/path/to/JUCE
cmake --build build_universal --config Release -j
```

#### Windows (`x64` / `ARM64`, Visual Studio 2022)
Set `JUCE_DIR` (or place JUCE at `C:\JUCE`) and run [`build_on_windows.bat`](build_on_windows.bat), or configure manually:
```powershell
# For x64 (use -A ARM64 for Windows ARM64)
cmake -B build -S . -G "Visual Studio 17 2022" -A x64 -DJUCE_DIR="C:\JUCE"
cmake --build build --config Release -j 8
```

#### Linux (`x64` / `ARM64`)
Install JUCE dependencies (`libasound2-dev`, `libfreetype6-dev`, `libfontconfig1-dev`, `libx11-dev`, `libxrandr-dev`, `libxinerama-dev`, `libxcursor-dev`, `libgl1-mesa-dev`), then:
```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=/path/to/JUCE
cmake --build build -j "$(nproc)"
```

#### Repository Targets
| Target | Type | Description |
| :--- | :--- | :--- |
| `cifrotronika` | VST3 / Standalone | Main JUCE audio plugin (`DkMg` / `Cfr1`) |
| `tapedb_dsp` | Static Library | Pure C++20 DSP engine & `.tpdb` loader |
| `tapedb_process_wav` | CLI Executable | Offline WAV file processor (`tools/TapeDbProcessWav.cpp`) |
| `tapedb_plugin_tests` | CTest Suite | Headless `AudioProcessor` tests |
| `tapedb_vst3_host_test` | CTest Suite | Automated VST3 host load & processing check |
| `tapedb_tests` | CTest Suite | Core DSP & twin validation tests (requires local `.tapedb` fixtures) |
| `tapedb_stress_tests` | CTest Suite | Adversarial stress tests (requires local `.tapedb` fixtures) |

[⬆️ Top](#top)

---

<a id="en-structure"></a>

### Repository Structure

```text
cifrotronika/
├── .github/workflows/      # Multi-platform CI/CD & release automation
├── assets/cifrotronika/    # Vector (SVG) & raster (PNG) UI assets + CMake binary baking
├── core_dsp/               # Pure C++20 DSP engine, .tpdb loader, LicenseManager & Monocypher
├── docs/assets/            # Documentation media (Telegram bot QR code)
├── packaging/windows/      # Inno Setup (.iss) Windows installer script
├── plugin/                 # JUCE AudioProcessor, localized Editor & asset wrappers
├── tests/                  # C++ unit, plugin, stress, and validation tests
├── tools/                  # Offline WAV CLI (TapeDbProcessWav), VST3 host test, packagers
├── CMakeLists.txt          # Top-level CMake configuration
├── LICENSE                 # GNU General Public License v3.0
├── LICENSES.md             # Licensing breakdown (GPLv3, JUCE 9 AGPLv3, Monocypher, .tpdb)
├── EULA.md                 # End User License Agreement for official binaries & .tpdb packs
├── CLA.md                  # Individual Contributor License Agreement
├── CONTRIBUTING.md         # Contribution workflow, DCO sign-off, and real-time DSP rules
├── DISCLAIMER.md           # "AS-IS" warranty disclaimer, audio safety & trademark notices
└── SECURITY.md             # Private vulnerability reporting policy
```

[⬆️ Top](#top)

---

<a id="en-manual"></a>

### User Manual

1. **Tape Profile & Calibration (`0 VU`):** Select a `.tpdb` profile using the dropdown or `<` / `>` buttons. The info line below displays the tape speed (cm/s & ips), equalization standard (NAB / IEC), and calibrated `0 VU` reference level in dBFS.
2. **Engine Mode:** Switch between **Precise Simulation** (full nonlinear Volterra/hysteresis & head-loss model) and lightweight mode.
3. **Record Level & Metering:**
   - **DRIVE / IN:** Controls input drive into the record amplifier and magnetic tape.
   - **MATCH:** Automatically compensates output gain when adjusting `DRIVE / IN` so you can audition saturation at matched loudness.
   - **OUTPUT & DRY/WET:** Final output trim and parallel wet/dry blend.
   - **VU (ANSI C16.5) & THD / MOL:** Real-time ballistic VU metering and total harmonic distortion readout with the `3% MOL` (Maximum Output Level) threshold indicator.
4. **Reproduce Path:** Independent switches and depth knobs for **Wow & Flutter** (transport speed modulation) and **Tape Noise** (bias/tape hiss floor).
5. **Advanced DSP Panel (Gear Icon):**
   - **Head Azimuth Skew:** Inter-channel high-frequency phase drift.
   - **Phase Dispersion:** All-pass head bump and phase smear modeling.
   - **Slew Rate Limiter:** High-frequency self-erasure transient cap.
   - **DAW Transport Sync:** Locks wow & flutter phase to host playback position.
   - **Fixed Latency (PDC):** Constant oversampling delay for seamless DAW plugin delay compensation.
   - **Flattest Linear:** Symmetric mastering curve mode.

[⬆️ Top](#top)

---

<a id="en-faq"></a>

### FAQ

- **How does `cifrotronika` differ from standard tape saturators?**  
  Instead of a single static waveshaper (`tanh`), `cifrotronika` builds a **Digital Twin** from hardware measurements of real reel-to-reel and cassette decks — combining multi-level nonlinear kernels (Volterra/hysteresis), frequency-dependent self-erasure, and head phase dispersion.
- **Why is the plugin free (GPLv3) while `.tpdb` packs are distributed separately?**  
  All plugin source code and binaries are 100% free and open-source under GNU GPLv3. `.tpdb` profiles are hardware measurement datasets (two free demo profiles are bundled out of the box; additional studio packs are distributed separately).
- **Which formats and operating systems are supported?**  
  VST3 and Standalone for **macOS** (Universal `arm64` + `x86_64`), **Windows** (`x64` & `ARM64`), and **Linux** (`x64` & `ARM64`).

[⬆️ Top](#top)

---

<a id="en-legal"></a>

### Legal, Licensing & Contributing

- **Software License:** [`LICENSE`](LICENSE) (GNU GPLv3) & [`LICENSES.md`](LICENSES.md) (JUCE 9 AGPLv3 / Commercial compatibility & Monocypher BSD-2-Clause / CC0)
- **End User License Agreement:** [`EULA.md`](EULA.md) (Official binaries & separately distributed `.tpdb` Tape Profile Databases)
- **Contributor Agreement:** [`CLA.md`](CLA.md) & [`CONTRIBUTING.md`](CONTRIBUTING.md)
- **Disclaimers & AS-IS Notice:** [`DISCLAIMER.md`](DISCLAIMER.md)
- **Security Policy:** [`SECURITY.md`](SECURITY.md)

**Author & Maintainer:** DakMega (`igoros7755@gmail.com`)

---
---

<a id="ru-doc"></a>

## Документация

<p align="center">
  <img src="docs/assets/ui_ru.jpg" alt="cifrotronika (Цифротроника-004) — интерфейс VST3-плагина" width="820" />
</p>

### Навигация
- [Обзор и модель распространения](#ru-overview)
- [Ключевые возможности и DSP-архитектура](#ru-features)
- [Базы профилей плёнки (`.tpdb`) и активация](#ru-profiles)
- [Готовые установщики (CI/CD)](#ru-installers)
- [Сборка из исходников](#ru-build)
- [Руководство пользователя](#ru-manual)
- [Частые вопросы (FAQ)](#ru-faq)
- [Структура репозитория](#ru-structure)
- [Правовая информация, лицензии и участие](#ru-legal)

---

<a id="ru-overview"></a>

### Обзор и модель распространения

**cifrotronika** — это цифровой двойник аналоговых магнитофонов в формате **VST3** и **Standalone** на базе C++20-движка `tapedb_dsp` (разработчик **DakMega**). Вместо обобщённых аппроксимаций плагин воспроизводит измеренное линейное, нелинейное, магнитное и транспортное поведение реальных катушечных и кассетных аппаратов из отдельных **баз профилей плёнки (`.tpdb`)**.

> **Бесплатный плагин с открытым кодом · Модульные базы профилей**  
> - Исходный код и скомпилированные бинарники плагина **cifrotronika** распространяются **полностью бесплатно** под лицензией **GNU GPLv3** (при сборке с открытым JUCE 9 итоговый бинарник подчиняется условиям **AGPLv3** — см. [`LICENSES.md`](LICENSES.md)).  
> - **Базы профилей плёнки (`.tpdb`)** поставляются **отдельно** (бесплатные демо-паки и платные коммерческие библиотеки через **[@cifrotronika_bot](https://t.me/cifrotronika_bot)** и будущие официальные каналы) на условиях [`EULA.md`](EULA.md).

[⬆️ Наверх](#top)

---

<a id="ru-features"></a>

### Ключевые возможности и DSP-архитектура

#### Высокоточный движок `tapedb_dsp` (`core_dsp/`)
- **Линейная и фазовая модель:**
  - `LinearMasterFir` и `PhaseResponseFir` — свёртка измеренной АЧХ и ФЧХ
  - `WallaceLinearFilter` и `HeadBumpFilter` — потери зазора/контакта (Уоллеса) и низкочастотный контур «head bump»
  - `AzimuthAllpass` и `TapeDispersionFilter` — межканальная задержка/фазовый сдвиг азимута и высокочастотная дисперсия
- **Нелинейная магнитная и схемотехническая модель:**
  - `HysteresisEngine` — направленная модель магнитного гистерезиса по LUT-таблицам
  - `Saturation3dEngine` — 3D-таблицы нелинейного насыщения
  - `VolterraEngine` — измеренные ядра Вольтерры 2-го и 3-го порядков (`H2` / `H3`)
  - `TapeSlewRateLimiter` — адаптивное ограничение скорости нарастания (вихревые токи головки записи)
  - `ThdEstimator` — расчёт коэффициента нелинейных искажений (THD) в реальном времени
- **Транспорт и аналоговый шум:**
  - `WowFlutterEngine` — моделирование детонации и плавания скорости по PSD с опциональной синхронизацией с транспортом DAW
  - `NoiseGenerator` — генерация измеренного шума плёнки и электроники по PSD

#### Студийный интерфейс и рабочий процесс (`plugin/`)
- **Двуязычный интерфейс:** встроенный **английский (по умолчанию)** и **русский** векторно-растровый интерфейс (`CifrotronikaAssets`).
- **Аналоговая индикация:** баллистические VU-индикаторы, светодиоды MOL/CLIP и отображение THD в реальном времени.
- **Управление каналами и усилением:** Input/Output Gain, Gain Match, Dry/Wet, поканальное управление, уровень шума и детонации (Wow/Flutter), Bypass.
- **Drag & Drop загрузка профилей:** перетащите `.tpdb` или `.cifrolic` прямо в окно плагина либо поместите их в папку `TapeProfiles`.
- **100% оффлайн-приватность:** никаких сетевых запросов (`JUCE_USE_CURL=0`, `JUCE_WEB_BROWSER=0`). Защищённые `.tpdb` проверяются локально в RAM через **Monocypher 4.0.2** (`X25519`, `Ed25519`, `BLAKE2b-256`, `ChaCha20-Poly1305`).

[⬆️ Наверх](#top)

---

<a id="ru-profiles"></a>

### Базы профилей плёнки (`.tpdb`) и активация

**cifrotronika** автоматически ищет внешние пакеты профилей `.tpdb` в папке:
- **macOS / Linux:** `~/Documents/cifrotronika/TapeProfiles/`
- **Windows:** `%USERPROFILE%\Documents\cifrotronika\TapeProfiles\`

#### Получение и активация `.tpdb`-профилей
1. Официальные бесплатные демо-паки и платные базы профилей магнитофонов/лент распространяются отдельно через официального Telegram-бота: **[@cifrotronika_bot](https://t.me/cifrotronika_bot)** (в будущем будут добавлены и другие каналы).
2. Для коммерческих `.tpdb`-паков с привязкой к устройству откройте в меню плагина **«Код машины / Активация...»** и скопируйте код вида `CIFRO2-...`.
3. Отправьте ваш код `CIFRO2-...` боту **[@cifrotronika_bot](https://t.me/cifrotronika_bot)**.
4. Перетащите полученный файл `.tpdb` / `.cifrolic` прямо в окно плагина **cifrotronika** (или скопируйте в папку `TapeProfiles/`).

<p align="center">
  <a href="https://t.me/cifrotronika_bot">
    <img src="docs/assets/cifrotronika_bot_qr.jpg" alt="QR-код Telegram-бота @cifrotronika_bot" width="210" />
  </a>
</p>

> **Юридическое примечание:** файлы баз данных `.tpdb` являются самостоятельными объектами данных, не входят в состав GPLv3-репозитория и регулируются [`EULA.md`](EULA.md). Информацию об отсутствии аффилированности с производителями оборудования и лент см. в [`DISCLAIMER.md`](DISCLAIMER.md).

[⬆️ Наверх](#top)

---

<a id="ru-installers"></a>

### Готовые установщики (CI/CD)

Автоматическая сборка установщиков и архивов настроена через [GitHub Actions](.github/workflows/build-and-release.yml) и публикуется на странице **Releases** при создании тега версии (`v*`):

| Платформа | Архитектура | Формат установщика / архива |
| :--- | :--- | :--- |
| **macOS** | Universal 2 (`arm64` + `x86_64`) | Установщик `.dmg` + `.zip` |
| **Windows** | `x64` | Установщик Inno Setup `.exe` + `.zip` |
| **Windows** | `ARM64` | Установщик Inno Setup `.exe` + `.zip` |
| **Linux** | `x64` (`amd64`) | Пакет `.deb` + `.tar.gz` |
| **Linux** | `ARM64` (`aarch64`) | Пакет `.deb` + `.tar.gz` |

[⬆️ Наверх](#top)

---

<a id="ru-build"></a>

### Сборка из исходников

#### Зависимости
- **CMake** `>= 3.22`
- **Компилятор C++20** (Clang / AppleClang на macOS, MSVC 2022 на Windows, GCC/Clang на Linux)
- **JUCE 9.x** (внешняя зависимость — клонируется из [juce-framework/JUCE](https://github.com/juce-framework/JUCE))

#### macOS (нативная и Universal 2)
```bash
# Конфигурация и сборка Release
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=/path/to/JUCE
cmake --build build -j

# Запуск автономных C++-тестов плагина и VST3-хоста
ctest --test-dir build -R "TapeDbPluginTests|TapeDbVst3HostTest" --output-on-failure
```

Сборка **macOS Universal 2 (`arm64;x86_64`)** VST3 и Standalone:
```bash
cmake -B build_universal -S . -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DJUCE_DIR=/path/to/JUCE
cmake --build build_universal --config Release -j
```

#### Windows (`x64` / `ARM64`, Visual Studio 2022)
Укажите `JUCE_DIR` (или разместите JUCE в `C:\JUCE`) и запустите [`build_on_windows.bat`](build_on_windows.bat), либо выполните вручную:
```powershell
# Для x64 (для Windows ARM64 используйте -A ARM64)
cmake -B build -S . -G "Visual Studio 17 2022" -A x64 -DJUCE_DIR="C:\JUCE"
cmake --build build --config Release -j 8
```

#### Linux (`x64` / `ARM64`)
Установите зависимости JUCE (`libasound2-dev`, `libfreetype6-dev`, `libfontconfig1-dev`, `libx11-dev`, `libxrandr-dev`, `libxinerama-dev`, `libxcursor-dev`, `libgl1-mesa-dev`), затем:
```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=/path/to/JUCE
cmake --build build -j "$(nproc)"
```

#### Цели (Targets) в CMake
| Цель | Тип | Назначение |
| :--- | :--- | :--- |
| `cifrotronika` | VST3 / Standalone | Основной аудиоплагин JUCE (`DkMg` / `Cfr1`) |
| `tapedb_dsp` | Static Library | Чистый C++20 DSP-движок и загрузчик `.tpdb` |
| `tapedb_process_wav` | CLI-утилита | Оффлайн-обработка WAV-файлов (`tools/TapeDbProcessWav.cpp`) |
| `tapedb_plugin_tests` | CTest | Headless-тесты `AudioProcessor` |
| `tapedb_vst3_host_test` | CTest | Автоматическая проверка загрузки и обработки VST3-хостом |
| `tapedb_tests` | CTest | Тесты DSP и валидации двойников (требуют локальных `.tapedb`) |
| `tapedb_stress_tests` | CTest | Стресс-тесты (требуют локальных `.tapedb`) |

[⬆️ Наверх](#top)

---

<a id="ru-structure"></a>

### Структура репозитория

```text
cifrotronika/
├── .github/workflows/      # Мультиплатформенный CI/CD и автосборка релизов
├── assets/cifrotronika/    # Векторные (SVG) и растровые (PNG) ассеты интерфейса
├── core_dsp/               # Чистый C++20 DSP-движок, загрузчик .tpdb, LicenseManager и Monocypher
├── docs/assets/            # Медиа для документации (QR-код Telegram-бота)
├── packaging/windows/      # Скрипт установщика Inno Setup (.iss) для Windows
├── plugin/                 # JUCE AudioProcessor, локализованный Editor и обёртки ассетов
├── tests/                  # Юнит-, плагин-, стресс- и валидационные C++-тесты
├── tools/                  # CLI для WAV (TapeDbProcessWav), тест VST3-хоста, скрипты упаковки
├── CMakeLists.txt          # Корневая конфигурация CMake
├── LICENSE                 # Полный текст GNU General Public License v3.0
├── LICENSES.md             # Сводка лицензий (GPLv3, JUCE 9 AGPLv3, Monocypher, .tpdb)
├── EULA.md                 # Пользовательское соглашение для бинарников и баз .tpdb
├── CLA.md                  # Соглашение контрибьютора (Individual CLA)
├── CONTRIBUTING.md         # Правила участия, DCO-подпись и требования к real-time DSP
├── DISCLAIMER.md           # Уведомление «AS-IS», безопасность слуха и товарные знаки
└── SECURITY.md             # Политика приватного сообщения об уязвимостях
```

[⬆️ Наверх](#top)

---

<a id="ru-manual"></a>

### Руководство пользователя

1. **Профиль ленты и калибровка (`0 VU`):** Выберите `.tpdb` профиль из списка или кнопками `<` / `>`. В строке ниже отображаются скорость ленты (см/с и ips), стандарт коррекции (NAB / IEC) и калибровочный уровень `0 VU` в dBFS.
2. **Режим тракта:** Переключение между **Точной моделью** (полная нелинейная модель на базе ядер Вольтерры/гистерезиса и потерь головки) и облегчённым режимом.
3. **Уровень записи и индикация:**
   - **ВХОД (DRIVE / IN):** Уровень раскачки входного усилителя записи и магнитной ленты.
   - **СВЯЗЬ (MATCH):** Автоматическая компенсация выходной громкости при изменении `ВХОД` для честного сравнения без скачков уровня.
   - **ВЫХОД и МИКС (OUTPUT / DRY/WET):** Выходной уровень и параллельное подмешивание чистого сигнала.
   - **VU (ANSI C16.5) и КНИ / MOL:** Баллистический VU-метр и индикатор коэффициента нелинейных искажений с порогом `3% MOL` (Maximum Output Level).
4. **Тракт воспроизведения:** Независимое включение и глубина **Детонации (Wow & Flutter)** и **Шума ленты**.
5. **Панель Advanced DSP (кнопка шестерёнки):**
   - **Head Azimuth Skew:** Межканальный фазовый сдвиг на высоких частотах.
   - **Phase Dispersion:** Фазовая дисперсия и head bump.
   - **Slew Rate Limiter:** Ограничение скорости нарастания (ВЧ-саморазмагничивание ленты).
   - **DAW Transport Sync:** Привязка фазы детонации к транспорту DAW.
   - **Fixed Latency (PDC):** Фиксированная задержка передискретизации для корректной компенсации задержки (PDC) в DAW.
   - **Flattest Linear:** Симметричная мастеринг-кривая.

[⬆️ Наверх](#top)

---

<a id="ru-faq"></a>

### Частые вопросы (FAQ)

- **Чем `cifrotronika` (Цифротроника) отличается от обычных сатураторов?**  
  В основе лежит не одна статическая кривая (`tanh`), а **цифровой двойник (Digital Twin)** реальных катушечных и кассетных дек на базе аппаратных замеров: многоуровневая нелинейность (ядра Вольтерры / гистерезис), частотно-зависимое саморазмагничивание и фазовая дисперсия магнитных головок.
- **Почему плагин бесплатный (GPLv3), а базы `.tpdb` распространяются отдельно?**  
  Весь исходный код и бинарники плагина полностью открыты под лицензией GNU GPLv3. Профили `.tpdb` — это датасеты реальных аппаратных замеров (две демонстрационные базы уже вшиты в установщик бесплатно, остальные можно получить отдельно).
- **Какие форматы и ОС поддерживаются?**  
  VST3 и Standalone для **macOS** (Universal `arm64` + `x86_64`), **Windows** (`x64` и `ARM64`) и **Linux** (`x64` и `ARM64`).

[⬆️ Наверх](#top)

---

<a id="ru-legal"></a>

### Правовая информация, лицензии и участие

- **Лицензия ПО:** [`LICENSE`](LICENSE) (GNU GPLv3) и [`LICENSES.md`](LICENSES.md) (совместимость с JUCE 9 AGPLv3 / коммерческой лицензией и Monocypher BSD-2-Clause / CC0)
- **Пользовательское соглашение (EULA):** [`EULA.md`](EULA.md) (официальные сборки и отдельно распространяемые базы `.tpdb`)
- **Соглашение контрибьютора:** [`CLA.md`](CLA.md) и [`CONTRIBUTING.md`](CONTRIBUTING.md)
- **Отказ от ответственности и «AS-IS»:** [`DISCLAIMER.md`](DISCLAIMER.md)
- **Политика безопасности:** [`SECURITY.md`](SECURITY.md)

**Автор и сопровождающий:** DakMega (`igoros7755@gmail.com`)
