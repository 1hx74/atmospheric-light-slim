[RU](description_RU.md) | <u>EN</u>

# Enclosure (ESP32-C3 SuperMini)

Two-part snap-fit enclosure, assembled without screws or glue.

- **`case_bottom.stl`** — base tray for the board with a USB-C cutout and cable exit.
- **`case_top.stl`** — snap-fit lid with a push tab for the onboard `BOOT` button.

## Printing

- Material: **PLA** / **PETG**
- Layer height: **0.28 mm**
- Supports: not required

## Assembly

- Parts: ESP32-C3 SuperMini, **470 Ω** resistor, 3 wires to the WS2812B strip, **heat-shrink tubing** (to insulate the resistor and solder joints).
- Solder the 470 Ω resistor on `GPIO5 → DIN` and the wires per `hardware/assembly_diagram.png`, insulate joints with heat-shrink tubing, seat the board in `case_bottom.stl`, and snap on `case_top.stl`.
