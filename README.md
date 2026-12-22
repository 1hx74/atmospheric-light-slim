<u>EN</u> | [RU](README_RU.md)

# Atmospheric Light Slim

A lighter, smaller, and simpler evolution of [atmospheric-light](https://github.com/1hx74/atmospheric-light): a smart addressable LED garland on **ESP32-C3 SuperMini** moving from Zigbee to **Matter over Wi-Fi** (a working proof of concept for Yandex Alice and other Matter hubs).

No encoder or external button — everything runs from the onboard `BOOT` button, inside a two-part snap-fit 3D-printed case.

## Parts

- **ESP32-C3 SuperMini**
- **WS2812B** LED strip (50 LEDs, `GRB`)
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

## Flashing (Arduino IDE)

Core **esp32 3.3.10**, library **FastLED**. Settings for `firmware/firmware.ino`:

- **Board:** `ESP32C3 Dev Module`
- **Flash Size:** `4MB (32Mb)`
- **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)`
- **USB CDC On Boot:** `Enabled`
- **Erase All Flash Before Sketch Upload:** `Enabled` on first flash only

## Matter Pairing

When powered on without a hub, the onboard blue LED (`GPIO8`) lights up and the pairing window stays open for **3 minutes**. Manual pairing code: **`3497-011-2332`**. If no hub connects within 3 minutes, Wi-Fi/BLE turn off and the garland runs standalone.

## Controls

**Onboard `BOOT` button (`GPIO9`):**
- **1× click** — power on / off
- **2× click** — next effect
- **3× click** — previous effect
- **2 s hold** — toggle favorite
- **5× click** — reset hub pairing and start a new 3-minute search

**Matter / Yandex Alice:** power, brightness (1–100% mapped to 15–100% on the strip), 4 color-temperature modes (Favorites, Demo, New Year, Halloween), and 18 color slots. Power state, brightness, mode, and effect persist across power loss.
