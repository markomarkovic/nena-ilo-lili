# nena ilo lili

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
| Tap (<2s) | Send the current key |
| Hold 2–6s, release | Cycle key: ENTER → ESC → AUDIO MUTE → ENTER |
| Hold >6s, release | Toggle mouse-jiggler mode |

While holding, the LED pips (orange) once at 2s and again at 6s so you know
which band you are in before releasing.

A tap also issues a USB remote-wakeup, so it can wake a sleeping computer —
provided the host has "allow this device to wake the computer" enabled for it.

## LED feedback (onboard LEDs)

Two onboard colors: **blue** = TX LED (PA19), **orange** = user LED (PA17).
(The RX LED is also blue and is left dark.)

| Event | LED |
| ----- | --- |
| Now ENTER | blue, 1 short blink |
| Now ESC | blue, 2 short blinks |
| Now AUDIO MUTE | blue, 3 short blinks |
| Mouse mode ON | blue, 5 short blinks |
| Mouse mode OFF | blue, 2 long blinks |
| Hold crossed 2 s / 6 s | orange pip |

Mouse mode jiggles 3–5 px in a random direction every 3–5 seconds.

The current key and mouse mode are saved to flash and restored on power-up, so
the device comes back in the mode it was last in. (A fresh firmware upload wipes
the saved state, so the first boot after flashing defaults to ENTER / mouse off.)
