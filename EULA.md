# End User License Agreement (EULA)

**Effective Date:** November 29, 2026  
**Licensor:** DakMega (`igoros7755@gmail.com`)  
**Product:** **cifrotronika** (Official Binary Releases) & **cifrotronika Tape Profile Databases (`.tpdb` / `.cifrolic`)**

---

## 1. Scope & Relationship to GNU GPLv3 / AGPLv3

This End User License Agreement ("EULA") governs:
1. **Official Compiled Binary Releases** of the **cifrotronika** VST3 / Standalone plugin distributed by DakMega; and
2. **Tape Profile Databases (`.tpdb`, `.cifrolic`, and associated calibration/measurement files)** distributed separately (for free or for a fee via Telegram or other authorized channels).

**Open-Source Software Rights:**  
The source code of **cifrotronika** is licensed under the **GNU General Public License v3.0 (GPLv3)** (and **AGPLv3** when combined with open-source JUCE 9 — see [`LICENSES.md`](LICENSES.md)). Nothing in this EULA restricts any rights granted to you under GPLv3 or AGPLv3 with respect to the **cifrotronika** source code or compiled plugin binaries. In the event of any conflict between this EULA and GPLv3/AGPLv3 regarding the **software**, GPLv3/AGPLv3 shall prevail.

**Separate Data Works:**  
Tape Profile Databases (`.tpdb` / `.cifrolic`) are **proprietary data packages**, not open-source software, and are governed exclusively by **Sections 2 through 8** of this EULA unless a specific profile package explicitly states otherwise.

---

## 2. Grant of License for Tape Profile Databases (`.tpdb`)

Subject to your compliance with this EULA and payment of any applicable fees:

- **Personal & Commercial Audio Production:** DakMega grants you a non-exclusive, non-transferable, non-sublicensable, revocable license to install and use the licensed `.tpdb` Tape Profile Databases with **cifrotronika** for personal, educational, or commercial audio mixing, mastering, and music production.
- **Machine-Bound Activation:** Paid or invite-protected `.tpdb` packages may be cryptographically bound to your machine(s) via a machine activation code (`CIFRO2-...`) and Ed25519/X25519 license envelope, subject to the device slot limits specified at the time of purchase or distribution.
- **No Ownership Transfer:** `.tpdb` files are licensed, not sold. All intellectual property rights in the measurement data, lookup tables (LUTs), hysteresis models, Volterra kernels, impulse responses, and noise/flutter PSDs remain the exclusive property of DakMega.

---

## 3. Restrictions on Tape Profile Databases

You may **NOT**:
1. **Redistribute, Share, or Resell:** Upload, share, rent, lease, sublicense, or redistribute `.tpdb` or `.cifrolic` files (in whole or in part) on file-sharing networks, forums, torrent sites, or third-party marketplaces.
2. **Extract or Repackage Data:** Extract, dump, decompile, or convert the underlying LUTs, Volterra kernels, impulse responses, or noise/flutter datasets from `.tpdb` packages for use in other plugins, products, or competing datasets.
3. **Bypass Protection or Remove Watermarks:** Circumvent cryptographic license verification, tamper with `CLIC` license envelopes, spoof hardware identifiers, or remove/alter embedded forensic slot watermarks.
4. **Misrepresent Affiliation:** Use DakMega or **cifrotronika** trademarks to imply endorsement of third-party products or services.

*(Note: These restrictions apply strictly to proprietary `.tpdb` data packages and do not restrict studying, modifying, or debugging the GPLv3 plugin source code itself.)*

---

## 4. Distribution Channels, Pricing & Digital Delivery

- **Plugin Software:** The **cifrotronika** VST3/Standalone plugin is provided **100% free of charge**.
- **Tape Profile Databases:** Official `.tpdb` packs may be offered free of charge (demo/community packs) or for a fee via our official Telegram bot **[@cifrotronika_bot](https://t.me/cifrotronika_bot)** or other authorized platforms added in the future.
- **Digital Delivery & Refunds:** Because `.tpdb` files are custom-wrapped digital goods delivered immediately upon activation, all sales are final once a personalized `.tpdb` package has been generated and delivered, except where required by applicable mandatory consumer protection law or in the event of a verifiable, unresolvable technical defect.

---

## 5. Privacy & Local Licensing Telemetry

- **Offline Operation:** **cifrotronika** operates **100% offline**. The plugin does not contain telemetry trackers, analytics, or background network calls (`JUCE_USE_CURL=0`, `JUCE_WEB_BROWSER=0`).
- **Local Machine Identifier:** To bind paid `.tpdb` files to your computer, the plugin derives a one-way cryptographic hash (`BLAKE2b-256`) of your OS hardware identifier (`IOPlatformUUID` on macOS, `MachineGuid` on Windows, `machine-id` on Linux) and generates a local X25519 keypair (`machine.key`). Only the opaque `CIFRO2-...` activation code is shared by you manually when requesting a `.tpdb` profile from the distribution bot/channel.

---

## 6. "AS-IS" Disclaimer of Warranties

TO THE MAXIMUM EXTENT PERMITTED BY APPLICABLE LAW, THE SOFTWARE AND ALL TAPE PROFILE DATABASES (`.tpdb`) ARE PROVIDED **"AS IS"** AND **"AS AVAILABLE"**, WITH ALL FAULTS AND WITHOUT WARRANTY OF ANY KIND, EXPRESS, IMPLIED, OR STATUTORY, INCLUDING BUT NOT LIMITED TO IMPLIED WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE, ACCURACY OF ANALOG MODELING, NON-INFRINGEMENT, OR UNINTERRUPTED / ERROR-FREE OPERATION.

---

## 7. Limitation of Liability

TO THE MAXIMUM EXTENT PERMITTED BY APPLICABLE LAW, IN NO EVENT SHALL DAKMEGA OR CONTRIBUTORS BE LIABLE FOR ANY INDIRECT, INCIDENTAL, SPECIAL, CONSEQUENTIAL, EXEMPLARY, OR PUNITIVE DAMAGES (INCLUDING LOSS OF AUDIO PROJECTS, STUDIO DOWNTIME, DATA LOSS, HEARING DAMAGE, OR EQUIPMENT DAMAGE) ARISING OUT OF OR IN CONNECTION WITH THE USE OR INABILITY TO USE THE SOFTWARE OR `.tpdb` FILES, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGES.  
WHERE LIABILITY CANNOT BE EXCLUDED BY LAW, DAKMEGA'S TOTAL AGGREGATE LIABILITY FOR ANY CLAIM RELATING TO A PAID `.tpdb` PACKAGE SHALL NOT EXCEED THE AMOUNT YOU ACTUALLY PAID FOR THAT SPECIFIC `.tpdb` PACKAGE.

---

## 8. Termination & Governing Law

This EULA for proprietary `.tpdb` packages terminates automatically if you materially breach Section 3. Upon termination, you must cease using and delete all copies of the affected `.tpdb` files.  
If any provision of this EULA is held unenforceable, the remaining provisions remain in full force and effect.

For licensing inquiries, support, or official `.tpdb` distribution, contact: **igoros7755@gmail.com**.

---

## Русская версия (краткое изложение)

1. **Соотношение с GPLv3 / AGPLv3:** Права на исходный код и открытые сборки плагина **cifrotronika** определяются лицензиями **GNU GPLv3 / AGPLv3** (при расхождении в части ПО приоритет имеют GPLv3/AGPLv3). Настоящее EULA регулирует официальные бинарные релизы и отдельно распространяемые проприетарные **базы профилей `.tpdb` / `.cifrolic`**.
2. **Лицензия на `.tpdb`:** При соблюдении EULA и оплате (для платных паков) вам предоставляется неисключительная непередаваемая лицензия на использование `.tpdb` в личных и коммерческих аудиопроектах с привязкой к устройству (`CIFRO2-...`) в пределах выделенных слотов.
3. **Ограничения для `.tpdb`:** Запрещено распространять, перепродавать и публиковать `.tpdb`/`.cifrolic`, извлекать из них LUT, импульсы, ядра Вольтерры или шумовые профили для сторонних продуктов, а также обходить криптографическую проверку и удалять водяные знаки.
4. **Доставка и возврат:** Плагин бесплатен; `.tpdb`-паки поставляются через **[@cifrotronika_bot](https://t.me/cifrotronika_bot)** и будущие каналы. После генерации и доставки персонализированного `.tpdb`-файла возврат средств не производится (за исключением случаев, предусмотренных обязательным законодательством или неустранимого технического дефекта).
5. **Приватность:** Плагин работает полностью оффлайн; для привязки используется односторонний криптографический хэш идентификатора устройства (`BLAKE2b-256`).
6. **«AS-IS» и ограничение ответственности:** ПО и `.tpdb` предоставляются **«КАК ЕСТЬ»** без каких-либо гарантий. Совокупная ответственность по платному `.tpdb`-паку ограничена фактически уплаченной за него суммой.
