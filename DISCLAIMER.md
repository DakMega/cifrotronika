# Disclaimer & Legal Notices ("AS-IS")

## 1. "AS-IS" Software & Data Disclaimer

**cifrotronika** (including its source code, compiled VST3/Standalone binaries, CLI tools, and any associated `.tpdb` Tape Profile Databases) is provided **"AS IS"** without warranty of any kind, either expressed or implied, including, but not limited to, the implied warranties of merchantability and fitness for a particular purpose.

The entire risk as to the quality, stability, and performance of the software and data lies with the user. Should the software or any profile prove defective, you assume the cost of all necessary servicing, repair, or correction.

In no event, unless required by applicable law or agreed to in writing, will DakMega (`igoros7755@gmail.com`) or any copyright holder or contributor be liable to you for damages, including any general, special, incidental, or consequential damages arising out of the use or inability to use the software or `.tpdb` profiles (including but not limited to loss of DAW sessions, corrupted audio renders, data loss, or business interruption).

*(See GNU GPLv3 Sections 15–17 in [`LICENSE`](LICENSE) and [`EULA.md`](EULA.md) Sections 6–7 for full legal text.)*

---

## 2. Audio Level, Hearing & Equipment Safety Warning

**cifrotronika** is a nonlinear analog-modeling audio processor capable of generating high-gain saturation, harmonic distortion, self-oscillation, and loud transient peaks—especially when loading custom `.tpdb` profiles or adjusting Input/Output Gain, Wow/Flutter, or Noise parameters.

- Always monitor at safe listening levels.
- Place a brickwall limiter on your DAW master bus when testing unfamiliar `.tpdb` profiles or extreme gain settings.
- DakMega assumes **no responsibility** for hearing damage, speaker/headphone damage, or hearing fatigue resulting from misuse or excessive signal levels.

---

## 3. Trademark & Hardware Non-Affiliation Notice

Tape profile names, machine references, and tape formulation names (such as *Elektronika-004*, *Fostex*, *Technics*, *Ampex*, *BASF*, *TDK*, *Svema*, *Sony*, or any other vintage hardware or magnetic tape brand) are trademarks or registered trademarks of their respective owners.

Any such names are used **strictly for descriptive, historical, and acoustic-modeling identification purposes** to indicate the reference hardware or magnetic tape formulation measured. **cifrotronika** and **DakMega** are **not affiliated with, endorsed by, sponsored by, or officially connected to** any of those manufacturers or trademark holders.

---

## 4. Cryptographic & Anti-Tamper Notice

To protect the integrity and commercial licensing of separately distributed `.tpdb` Tape Profile Databases, **cifrotronika** includes cryptographic verification (`Monocypher` X25519 / Ed25519 / ChaCha20-Poly1305 / BLAKE2b-256) and basic runtime integrity checks (`isDebuggerOrInjectionActive()`). If a debugger or library-injection environment is detected while loading a protected `.tpdb` package, the plugin gracefully declines decryption of the protected `.tpdb` file without crashing the host DAW.

---

## 5. No Legal Advice

The legal documents in this repository (`LICENSE`, `LICENSES.md`, `EULA.md`, `CLA.md`, `DISCLAIMER.md`) are provided for open-source governance and licensing clarity and do not constitute formal legal advice.

---

## Русская версия (краткое изложение)

1. **Отказ от гарантий («AS-IS»):** Плагин **cifrotronika** и все базы `.tpdb` предоставляются **«КАК ЕСТЬ»** без каких-либо прямых или подразумеваемых гарантий. Весь риск использования лежит на пользователе; автор (**DakMega**) и контрибьюторы не несут ответственности за любые прямые или косвенные убытки, потерю проектов DAW или данных.
2. **Безопасность слуха и оборудования:** Нелинейная обработка, сатурация и кастомные `.tpdb`-профили могут вызывать высокий уровень сигнала и пики. Всегда контролируйте громкость и используйте лимитер на мастер-шине.
3. **Товарные знаки:** Названия магнитофонов и плёнок (*Elektronika-004, Fostex, Technics, Ampex, BASF, TDK, Svema, Sony* и др.) принадлежат их правообладателям и используются исключительно для описания моделируемого оборудования без какой-либо аффилированности.
4. **Криптографическая проверка:** Для защиты коммерческих `.tpdb` используется `Monocypher` и базовая проверка целостности среды выполнения (при обнаружении отладчика/инъекции расшифровка защищённого `.tpdb` отклоняется без падения DAW).
