<p align="center">
  <a href="README.md">RU</a> &nbsp;·&nbsp; <b>EN</b>
</p>

<p align="center">
  <picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/title-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/title-light.svg">
  <img src="docs/title-light.svg" alt="Atmospheric Light Slim" width="680">
</picture>
</p>

<p align="center">
  <b>Compact smart addressable garland on ESP32-C3 SuperMini with Matter over Wi-Fi</b><br>
  <sub>Warm ambient evening light, 7 living effects, local Matter smart home control, and one-click browser flashing</sub>
</p>

<p align="center">
  <a href="https://1hx74.github.io/atmospheric-light-slim/"><b>Flasher Website</b></a>&nbsp;&nbsp;·&nbsp; 
  <a href="#controls">Controls</a>&nbsp;&nbsp;·&nbsp; 
  <a href="#hardware--wiring">Hardware&nbsp;&amp;&nbsp;Wiring</a>&nbsp;&nbsp;·&nbsp; 
  <a href="docs/user-guide-en-a4.pdf">User&nbsp;guide&nbsp;(PDF)</a>&nbsp;&nbsp;·&nbsp; 
  <a href="https://habr.com/ru/articles/1126480/">Habr&nbsp;article&nbsp;(RU)</a>
</p>

<p align="center">
  <img src="https://github.com/user-attachments/assets/a7ae17af-6315-49a1-a6ff-676ba4f53524" width="100%" alt="Atmospheric Light Slim — ambient shelf lighting">
</p>

<p align="center">
  <sub>A lighter, more compact evolution of <a href="https://github.com/1hx74/atmospheric-light">atmospheric-light</a>: migrated from Zigbee to <b>Matter over Wi-Fi</b>, single built-in <code>BOOT</code> button, and a 2-piece snap-fit 3D-printed case.</sub>
</p>

---

<img align="right" width="305" src="https://github.com/user-attachments/assets/4a37c060-52a7-4170-82c9-a768f22cc196" alt="Warm evening light on a bookshelf">

### Warm Ambient Light & 7 Living Effects

Designed as calm, cozy background lighting for a room, shelf, or desk — smooth, deep, and free of harsh brightness jumps.

**7 built-in effects:** `Firefly`, `Bulbs`, `Wave`, `Vintage`, `Neo`, `Aurora`, and `Garland`.

**Deep night-time minimum:** perceptual gamma `2.4` down to an absolute floor of `4.8/255` (~3.4% ceiling on 50 LEDs while preserving hue).

**Adaptive temporal dithering:** up to 9.6-bit per channel — silky-smooth gradients even at 1% brightness, automatically adapting to strip length and FPS.

**Organic effect switching:** floating pauses of `24–42 s` and a smart order with no back-to-back repeats in `Demo`, `Favorites`, `New Year`, and `Halloween` modes.

**Smooth transitions:** a gentle `200 ms` fade-out and fade-in when switching effects, powering on, and on commands from Alice.

**State memory:** power state, brightness, and active mode are restored after a power outage.<br clear="all">

---

<img align="left" width="305" src="https://github.com/user-attachments/assets/cfb9d71a-c1e1-47f2-b1c4-d1b62e930fdf" alt="Atmospheric Light Slim Web Flasher">

### Matter Smart Home & One-Click Web Flasher

Local control over **Matter over Wi-Fi** (Home with Alice and other Matter hubs) with zero cloud dependencies, plus instant browser setup (**Chrome / Edge**, no Arduino IDE) at **[1hx74.github.io/atmospheric-light-slim](https://1hx74.github.io/atmospheric-light-slim/)**.

**One-click USB-C flashing:** writes the partition table, mini-updater, and main firmware in one go.

**Configure without reflashing:** strip length (`10–300 LED`), dithering & auto-OTA toggles, and Matter barcode reader.

**Unique per-board Matter code:** generated on first boot and stored in NVS (survives reboots, OTA, and hub resets).

**Voice & automations:** on/off, `1–100%` brightness, **4 modes** via color temperature (Kelvin), and **18 adaptive color slots**.

**Fully standalone:** if no hub connects within 3 minutes, Wi-Fi and BLE turn off and the garland runs offline from the `BOOT` button.

**Automatic Wi-Fi OTA:** checks GitHub Releases every 24 hours (only while the strip is off) with automatic rollback on failure.<br clear="all">

---

### Browser-Based Presets Studio

Edit playlists (**Main**, **New Year**, **Halloween**, **Favorites**), build custom `Neo` and `Aurora` palettes, preview changes **live on the LED strip**, and bind presets to smart-home color slots.

<p><img src="https://github.com/user-attachments/assets/4f3d960b-d7f6-48b8-b198-4cc98c6bda0e" width="820" alt="Atmospheric Light Slim Presets Studio"></p>


## Effect Demos

<table>
<tr>
<td width="64%" valign="top">

**All 7 effects** (39 s)

https://github.com/user-attachments/assets/498411ea-c95e-4efa-a419-6b9f417d35fc

</td>
<td width="36%" valign="top">

**On a bookshelf** (38 s)

https://github.com/user-attachments/assets/aa216445-abdb-4407-a99b-fa81e72e4b14

</td>
</tr>
</table>

## Controls

| `BOOT` button (`GPIO9`) | Action |
| :--- | :--- |
| **1× click** | Power on / off |
| **2× / 3× click** | Next / previous effect |
| **4× click** | Favorites mode *(repeat 4× click to return to normal mode)* |
| **Hold 2 s** | Add or remove current effect from Favorites |
| **5× click** | Reset hub pairing and open a new Matter window *(3 min)* |
| **6× click** | Check and install firmware update over Wi-Fi (OTA) |

| Matter Color Temperature (Kelvin) | Mode |
| :--- | :--- |
| **2000–3124 K** | Favorites |
| **3125–4249 K** | Demo |
| **4250–5374 K** | New Year |
| **5375–6500 K** | Halloween |

> Plus on/off, `1–100%` brightness, and **18 adaptive color slots** (mapped to Favorites).


## Hardware & Wiring

<p><img src="hardware/assembly_diagram.png" width="560" alt="ESP32-C3 SuperMini and WS2812B wiring diagram"></p>

**Parts list:**
- **ESP32-C3 SuperMini** and **5 V / 2 A** USB-C power supply
- **WS2812B** LED strip (`10–300 LED`, default 50, `GRB`)
- **470 Ω** resistor (0.25 W), 3 wires, heat-shrink tubing
- 3D-printed case: [`case_bottom.stl`](hardware/3d%20case/case_bottom.stl) + [`case_top.stl`](hardware/3d%20case/case_top.stl)<br>([print guide](hardware/3d%20case/description_EN.md): PLA/PETG, `0.28 mm` layer height, no supports)

**Pinout:**
- `5V` → `+5V` &nbsp;·&nbsp; `GND` → `GND`
- `GPIO5` → **470 Ω** resistor → `DIN`

<sub>Insulate the resistor and solder joints with heat-shrink tubing, seat the board in <code>case_bottom.stl</code>, and snap on <code>case_top.stl</code>.</sub>


## Technical Details

<details>
<summary><b>Matter pairing & blue status LED (GPIO8)</b></summary>

<br>

- A unique Matter pairing code is generated on first boot and saved in NVS (survives reboots, OTA updates, and `5×` hub resets).
- View the numeric code, scan the barcode, or regenerate a new code in the [Web Flasher](https://1hx74.github.io/atmospheric-light-slim/) or in Serial Monitor at boot.
- **Blue LED (`GPIO8`) solid on** — pairing window open for **3 minutes**; if no hub connects, Wi-Fi and BLE turn off automatically.
- **Blue LED blinking at boot** — reconnecting to an already-paired hub.

</details>

<details>
<summary><b>Adaptive temporal dithering (9–9.6 bit per channel)</b></summary>

<br>

Enabled by default; can be toggled in the Web Flasher next to auto-OTA:

| Strip length | Dithering mode | Effective depth | Frame rate |
| :--- | :--- | :--- | :--- |
| **up to 120 LEDs** | 3-frame cycle (`0`, `1/3`, `2/3`, `1`) | ~9.6-bit | ~240–380 FPS |
| **121–220 LEDs** | 2-frame cycle (`1:1`) | 9-bit | ~140–240 FPS |
| **> 220 LEDs** | Off *(no flicker on long strips)* | 8-bit | ~100–140 FPS |

</details>

<details>
<summary><b>Wi-Fi OTA updates & automatic rollback</b></summary>

<br>

- With the mini-updater layout (`ota_0` + `ota_1`), the garland checks GitHub Releases every 24 hours (auto-check can be disabled in the Web Flasher).
- Checks and installs run only while the strip is **off** (≥ 3 s); the blue LED (`GPIO8`) blinks during the process. Wi-Fi, Matter pairing, and all NVS settings are preserved.
- Manual trigger anytime: **6× click** on `BOOT`. If a new release fails to boot reliably, the mini-updater automatically rolls back to the last working version and skips the broken release.

</details>

<details>
<summary><b>Building from source in Arduino IDE</b></summary>

<br>

Requires **esp32 core 4.0.0** and **FastLED**. Both `updater/` and `firmware/` include a custom `partitions.csv`:

- **Board:** `ESP32C3 Dev Module` · **Flash Size:** `4MB (32Mb)` · **Partition Scheme:** `Custom`
- **USB CDC On Boot:** `Enabled` · **Erase All Flash:** `Enabled` *(first flash only)*

*(Flashing only `firmware/firmware.ino` with `Huge APP` also works, without Wi-Fi OTA.)*

</details>

---

<p align="center">
  · &nbsp; <a href="LICENSE">MIT License</a> &nbsp; ·
</p>
