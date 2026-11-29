# Licensing & Third-Party Notices

This document defines the licensing structure for **cifrotronika** (`tapedb_dsp`, VST3, Standalone, CLI tools, and bundled UI assets), its third-party dependencies, and the separate **Tape Profile Databases (`.tpdb`)**.

---

## 1. Primary Software License — GNU GPLv3

All original source code, build scripts, tests, and bundled UI/graphic assets in this repository (excluding third-party directories and external tape profile databases) are copyright:

> **Copyright © 2026 DakMega (`igoros7755@gmail.com`)**

and are licensed under the **GNU General Public License v3.0 (GPLv3)** — see [`LICENSE`](LICENSE).

### What GPLv3 Covers
- `core_dsp/` — The C++20 `tapedb_dsp` DSP engine (`TapeEngine`, `HysteresisEngine`, `Saturation3dEngine`, `VolterraEngine`, `WowFlutterEngine`, `NoiseGenerator`, `TapeDbPackage`, `LicenseManager`, etc.)
- `plugin/` — The JUCE-based VST3 & Standalone audio plugin and localized RU/EN GUI (`TapeDbAudioProcessor`, `TapeDbAudioProcessorEditor`, `CifrotronikaAssets`)
- `assets/cifrotronika/` — Vector and raster UI artwork created by DakMega
- `tests/` & `tools/` — C++ unit/stress/host tests and offline WAV processing CLI (`tapedb_process_wav`)

### Trademarks
In accordance with **GPLv3 Section 7(e)**, this license does **not** grant permission to use the trade names, trademarks, service marks, or product names of the author (**"cifrotronika"**, **"DakMega"**, and associated logos) to endorse or promote derived products without prior written permission.

---

## 2. Combined Work & JUCE 9 Framework Compatibility (Important)

This project builds against **JUCE 9.0.4** (external dependency, not vendored in this repository).

- **JUCE 9 Open-Source License:** JUCE 9 modules are dual-licensed under the **GNU Affero General Public License v3.0 (AGPLv3)** and the **Commercial JUCE 9 License** (`https://juce.com/legal/juce-9-licence/`).
- **GPLv3 + AGPLv3 Interaction (GPLv3 § 13):** Under Section 13 of the GNU GPLv3, you are permitted to link or combine GPLv3-licensed code with AGPLv3-licensed code (such as open-source JUCE 9). When you distribute a compiled binary built against the open-source AGPLv3 version of JUCE 9, **the combined work as a whole is subject to the terms of AGPLv3** (including providing complete corresponding source code to recipients and, if ever operated over a network, to network users).
- **Commercial Builds:** Official or third-party builds linked against a valid **Commercial JUCE 9 License** may be distributed under GPLv3 (or commercial terms by the copyright holder/CLA beneficiaries) without AGPLv3 obligations.
- **Steinberg VST3 SDK:** VST3 hosting/plugin interfaces are used via JUCE under the Steinberg VST3 SDK dual-license (GPLv3-compatible open-source / Steinberg VST3 License).

---

## 3. Vendored Third-Party Libraries

### Monocypher (v4.0.2)
- **Location:** [`core_dsp/third_party/monocypher/`](core_dsp/third_party/monocypher/)
- **Authors:** Copyright © 2017–2023 Loup Vaillant, Michael Savage, Fabio Scotoni
- **License:** Dual-licensed under **2-Clause BSD (`BSD-2-Clause`)** or **Creative Commons Zero (`CC0-1.0`)** — see [`core_dsp/third_party/monocypher/LICENCE.md`](core_dsp/third_party/monocypher/LICENCE.md).
- **Compatibility:** Both BSD-2-Clause and CC0-1.0 are fully compatible with GPLv3 and AGPLv3.
- **Usage in cifrotronika:** Provides X25519 key exchange, Ed25519 signature verification, BLAKE2b-256 hashing, ChaCha20-Poly1305 AEAD decryption, and secure memory wiping (`crypto_wipe`) for `.tpdb` profile package verification.

---

## 4. Separate Works: Tape Profile Databases (`.tpdb` / `.tapedb`)

> **IMPORTANT:** Tape Profile Databases (`.tpdb`, `.tapedb`, `.cifrolic`, and any associated impulse responses, LUTs, Volterra kernels, noise PSDs, or measurement datasets) are **NOT** part of this repository and are **NOT** licensed under GPLv3 or AGPLv3.

- **Independent Data Works:** `.tpdb` files are standalone digital measurement datasets loaded by the user at runtime from local storage (`~/Documents/cifrotronika/TapeProfiles/`). Like audio samples, presets, or media files loaded by an open-source player, they constitute separate, independent works ("mere aggregation") rather than derivative works of the plugin's source code.
- **Free & Paid Distribution:** While the **cifrotronika** plugin itself is distributed **100% free of charge** under GPLv3/AGPLv3, official `.tpdb` tape profile packages are distributed separately (as free demo packs or paid commercial packs via Telegram and future official channels) under the terms of [`EULA.md`](EULA.md).
- **No Warranty & Disclaimer:** See [`DISCLAIMER.md`](DISCLAIMER.md) for the full "AS-IS" notice, limitation of liability, and third-party hardware/tape trademark non-affiliation notice.

---

## Русская версия (краткое изложение)

1. **Основная лицензия ПО (GNU GPLv3):** Весь оригинальный исходный код (`core_dsp/`, `plugin/`, `tests/`, `tools/`) и UI-ассеты (`assets/cifrotronika/`) принадлежат **DakMega** (`igoros7755@gmail.com`) и лицензированы под **GNU GPLv3** ([`LICENSE`](LICENSE)). По **GPLv3 § 7(e)** права на товарные знаки *«cifrotronika»* и *«DakMega»* не передаются.
2. **Совместимость с JUCE 9 (AGPLv3 / коммерческая лицензия):** При сборке с открытым фреймворком **JUCE 9** (лицензия **AGPLv3**) объединённый скомпилированный бинарный файл подчиняется условиям **AGPLv3** согласно **GPLv3 § 13**, если не используется коммерческая лицензия JUCE 9.
3. **Сторонние библиотеки:** Встроенный **Monocypher 4.0.2** (`core_dsp/third_party/monocypher/`) распространяется под двойной лицензией **BSD-2-Clause / CC0-1.0** (полностью совместима с GPLv3/AGPLv3).
4. **Отдельные произведения — базы профилей `.tpdb`:** Файлы баз данных `.tpdb` / `.tapedb` / `.cifrolic` **не входят** в этот репозиторий, **не** лицензируются под GPLv3/AGPLv3 и распространяются отдельно (бесплатно или платно через `@cifrotronika_bot` и иные каналы) по [`EULA.md`](EULA.md).
