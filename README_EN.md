[RU](README.md) | <u>EN</u>

# Atmospheric Light Slim

A lighter, smaller, and simpler evolution of [atmospheric-light](https://github.com/1hx74/atmospheric-light): a smart addressable LED garland on **ESP32-C3 SuperMini** moving from Zigbee to **Matter over Wi-Fi** for Yandex Alice and other Matter hubs.

No encoder or external button — everything runs from the onboard `BOOT` button, inside a two-part snap-fit 3D-printed case.

## Parts

- **ESP32-C3 SuperMini**
- **WS2812B** LED strip (10–300 LEDs, default 50, `GRB`)
- **470 Ω** resistor (0.25 W)
- 3 wires and **heat-shrink tubing**
- **5 V** power supply with **USB-C** cable (2 A)
- Case: [`case_bottom.stl`](hardware/3d%20case/case_bottom.stl) and [`case_top.stl`](hardware/3d%20case/case_top.stl) ([assembly guide](hardware/3d%20case/description_EN.md))

## Wiring

![Wiring diagram](hardware/assembly_diagram.png)

- `5V` → strip `+5V`
- `GND` → strip `GND`
- `GPIO5` → **470 Ω** resistor → strip `DIN`

Insulate the resistor and solder joints with heat-shrink tubing, seat the board in `case_bottom.stl`, and snap on `case_top.stl`.

## Flashing

### Option 1 — One-click from your browser (recommended)

Open **[1hx74.github.io/atmospheric-light-slim](https://1hx74.github.io/atmospheric-light-slim/)** in desktop Chrome or Edge, connect ESP32-C3 via USB-C, and click **Flash**. This writes the custom 4 MB partition table, mini-updater, and main firmware in one go — no Arduino IDE required. On the same page you can also set the LED count (10–300), toggle auto-OTA and color dithering, read the board's unique Matter pairing code and barcode, and open the presets studio to customize playlists, effect colors, and Alice color slots.

### Option 2 — Arduino IDE

Core **esp32 4.0.0**, library **FastLED**. Both `updater/updater.ino` and `firmware/firmware.ino` include the custom `partitions.csv`:

- **Board:** `ESP32C3 Dev Module`
- **Flash Size:** `4MB (32Mb)`
- **Partition Scheme:** `Custom` (uses sketch-local `partitions.csv`)
- **USB CDC On Boot:** `Enabled`
- **Erase All Flash Before Sketch Upload:** `Enabled` on first flash only

*(Flashing only `firmware/firmware.ino` with `Huge APP` still works standalone, without Wi-Fi OTA.)*

## Wi-Fi OTA Updates

When flashed with the custom two-stage partition table (`ota_0` mini-updater + `ota_1` main firmware), the garland checks GitHub Releases automatically once every 24 hours through the `ota_0` mini-updater (can be toggled off on the web flasher page). The check and any update run only while the strip is **OFF**, and the onboard blue LED (`GPIO8`) blinks while this happens — keeping Matter pairing, Wi-Fi, unique Matter code, and settings intact in NVS. You can also trigger an update manually anytime with a **6× click** on `BOOT`. If a bad release fails to boot cleanly, the mini-updater automatically reinstalls the previous working release and skips the broken one until a newer fix is published.

## Matter Pairing

On first boot each board generates its own **unique Matter pairing code** and stores it in NVS (survives reboots, OTA updates, and 5× hub resets). You can read the pairing code, open a scannable barcode, or generate a new code on the [web flasher](https://1hx74.github.io/atmospheric-light-slim/) page (or in the Serial Monitor on boot).

When powered on without a hub, the onboard blue LED (`GPIO8`) stays solid and the pairing window stays open for **3 minutes**; if no hub connects, Wi-Fi/BLE turn off and the garland runs standalone. When already paired, `GPIO8` blinks after boot until the hub reconnects.

## Controls

**Onboard `BOOT` button (`GPIO9`):**
- **1× click** — power on / off
- **2× click** — next effect
- **3× click** — previous effect
- **4× click** — favorites mode (another 4× click returns to normal mode)
- **2 s hold** — toggle favorite
- **5× click** — reset hub pairing and start a new 3-minute search
- **6× click** — check and install Wi-Fi OTA update

**Matter / Yandex Alice:** power, brightness (1–100% follows a perceptual gamma of 2.4 down to an absolute floor of 4.8/255: on 50 LEDs this is ~3.4% of the ceiling, about 4× dimmer than the old minimum, while color accuracy is kept), 4 color-temperature modes (Favorites, Demo, New Year, Halloween), and 18 color slots. Power state, brightness, mode, and effect persist across power loss.

Temporal dithering is enabled by default, stays on across the whole brightness range, and picks its mode from the LED count and refresh rate. It can be turned off in the web configurator, next to the auto-update checkbox:
- **up to 120 LEDs** — 3-frame cycle (`0`, `1/3`, `2/3`, `1`), about 9.6-bit effective depth per channel, ~240–380 FPS;
- **121–220 LEDs** — 2-frame `1:1` cycle, 9-bit effective depth per channel, ~140–240 FPS;
- **more than 220 LEDs** — temporal dithering turns off (standard rounding, ~100–140 FPS) so long strips do not flicker.
