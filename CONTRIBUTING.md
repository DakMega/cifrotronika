# Contributing to cifrotronika

We welcome bug reports, DSP optimizations, UI improvements, build fixes, and documentation updates!

---

## 1. Licensing & Contributor License Agreement (CLA)

- The **cifrotronika** codebase is licensed under **GNU GPLv3** (combined binaries with open-source JUCE 9 are subject to **AGPLv3** — see [`LICENSES.md`](LICENSES.md)).
- All contributions require acceptance of the [`CLA.md`](CLA.md) and a **Developer Certificate of Origin (DCO)** sign-off in every commit:

```bash
git commit -s -m "Your concise commit message"
```

This adds `Signed-off-by: Your Name <your.email@example.com>` to your commit.

---

## 2. Development Setup & Testing

Before submitting a Pull Request:

1. **Build & Run All C++ Tests:**
   ```bash
   cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=/path/to/JUCE
   cmake --build build -j
   ctest --test-dir build --output-on-failure
   ```
   All test suites (`TapeDbTests`, `TapeDbPluginTests`, `TapeDbStressTests`, `TapeDbVst3HostTest`) must pass without regressions.

2. **Real-Time Audio Safety Rules (`core_dsp/`):**
   - **Zero allocations** on the audio thread (`processBlock` / `TapeEngine::process`).
   - **Zero locks/mutexes** or blocking I/O in DSP processing.
   - Keep `-fno-math-errno -fno-finite-math-only -fno-trapping-math` safety intact (ADAA / `std::isnan` / `std::isinf` checks rely on finite-math being off).
   - Keep `core_dsp` free of GUI dependencies.

3. **Security & Licensing Hygiene:**
   - Do **not** commit `.tpdb` / `.tapedb` profile files, private keys, or internal deployment scripts/credentials.
   - Do **not** weaken or bypass `LicenseManager` cryptographic checks.

---

## 3. Pull Request Checklist

- [ ] Code compiles cleanly with `-Wall -Wextra` (macOS / Linux / Windows).
- [ ] `ctest --test-dir build --output-on-failure` passes.
- [ ] Commits include `Signed-off-by:` (DCO).
- [ ] You have read and agree to [`CLA.md`](CLA.md).

---

## Русская версия (краткое изложение)

1. **Лицензия и CLA:** Код распространяется под **GNU GPLv3** (бинарники с открытым JUCE 9 — под **AGPLv3**). Каждый коммит должен содержать подпись DCO (`git commit -s`) и подтверждать согласие с [`CLA.md`](CLA.md).
2. **Тестирование перед PR:** Соберите проект и убедитесь, что тесты `ctest --test-dir build --output-on-failure` проходят без ошибок.
3. **Правила real-time DSP (`core_dsp/`):** Никаких аллокаций памяти, блокировок/мьютексов и файлового/сетевого ввода-вывода в аудиопотоке; сохраняйте `-fno-math-errno -fno-finite-math-only -fno-trapping-math`.
4. **Гигиена безопасности:** Не добавляйте в PR файлы `.tpdb`/`.tapedb`, приватные ключи и не ослабляйте криптографические проверки `LicenseManager`.
