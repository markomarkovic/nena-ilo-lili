# nena ilo lili

![assembled photo](./cad/nena-ilo-lili-assembled.webp)

A one-button USB HID device on a Seeeduino XIAO SAMD21. It enumerates as a HID
composite named **nena ilo lili** and turns a single momentary button into a
keystroke, a key selector, and a mouse jiggler.

## Hardware

- Seeeduino XIAO SAMD21
- Momentary button between **D1** and **GND** (firmware uses the internal pull-up)

### Wiring

No external resistor needed — `D1` is configured `INPUT_PULLUP`, so it idles
HIGH and reads LOW when the button is pressed (active-low).

```
  Seeeduino XIAO SAMD21
  ┌────────────────────┐
  │              [USB] │──── to host
  │                    │
  │ D1 ○───────────┐   │
  │ GND ○──────┐   │   │
  └────────────┼───┼───┘
               │   │
               │   │   momentary
               │   └───○  ○───┐   push button
               │              │
               └──────────────┘

  D1  ── button leg A
  GND ── button leg B
```

Either button orientation works; a 4-pin tactile switch just needs one leg on
`D1` and the diagonally-opposite leg on `GND`.

## Build & flash

```sh
make build     # compile (first run downloads the SAMD toolchain; needs network)
make upload    # flash over USB
make monitor   # serial monitor
make upmon     # upload, then open the serial monitor
```

PlatformIO runs ephemerally through `uv run --with "platformio>=6.1"` — there is
no `pyproject.toml` or lockfile. USB uses the classic Arduino stack with the
NicoHood **HID-Project** library (Adafruit TinyUSB does not enumerate on the
XIAO SAMD21).

If a flash ever leaves the board un-enumerated, double-tap RESET to enter the
UF2 bootloader (it mounts as a disk), then `make upload`.

## Usage

| Gesture | Action |
| ------- | ------ |
| Tap (<6s) | Send the current key |
| Hold 6–10s, release | Toggle mouse-jiggler mode |
| Hold ≥10s, release | Enter the config wizard |

While holding, the LED pips (orange) once at 6s and again at 10s so you know
which band you are in before releasing.

**Config wizard:** enter it with a ≥10s hold. Once active, the orange LED stays
solid and the device types its prompts into whatever text field is focused on
the host. Single-press to advance through options; hold 2s to confirm a
selection. The wizard lets you pick any key — first choose a category (Control,
Media, Letter, Number, Symbol), then a specific entry. Confirming saves the
choice to flash and reboots the device. The default key is ENTER. A countdown
abort and a 30s idle timeout also reboot without saving.

**Keyboard layout:** a USB HID keyboard sends key *positions*, which the host
maps to characters using its active layout. Control and Media keys (ENTER, ESC,
TAB, arrows, volume, etc.) are layout-independent and always send correctly. The
Letter / Number / Symbol keys — and the wizard's typed prompts — assume a **US
layout** on the host; on another layout (e.g. QWERTZ) some characters appear
remapped (`y`↔`z`, punctuation shifts). The prompts stay legible regardless, but
a character key only produces its intended glyph on a US-layout host.

A tap also issues a USB remote-wakeup, so it can wake a sleeping computer —
provided the host has "allow this device to wake the computer" enabled for it.

## LED feedback (onboard LEDs)

Two onboard colors: **blue** = TX LED (PA19), **orange** = user LED (PA17).
(The RX LED is also blue and is left dark.)

| Event | LED |
| ----- | --- |
| Mouse mode ON | blue, 5 short blinks |
| Mouse mode OFF | blue, 2 long blinks |
| Hold crossed 6s / 10s | orange pip |
| Config wizard active | orange, solid |

Mouse mode jiggles 3–5 px in a random direction every 3–5 seconds.

The current key and mouse mode are saved to flash and restored on power-up, so
the device comes back in the mode it was last in. (A fresh firmware upload wipes
the saved state, so the first boot after flashing defaults to ENTER / mouse off.)

## License

- **Firmware and other source** (`src/`, `Makefile`, `platformio.ini`,
  `.clang-format`): [MIT](LICENSE).
- **Hardware design files and documentation** (`cad/`, `docs/`):
  [CC-BY-4.0](LICENSE-CC-BY-4.0) — © 2026 Marko Marković, free to use, modify,
  and share with attribution.

Bundled software dependencies keep their own licenses: HID-Project (MIT),
FlashStorage and the Arduino SAMD core (LGPL-2.1).
