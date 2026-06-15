# nena ilo lili — one-button HID keyboard

Design spec. Date: 2026-06-09.

> **Superseded in part (2026-06-15):** the fixed key cycle and 2–6s hold band are
> replaced by the config-mode wizard. See
> `2026-06-15-config-mode-wizard-design.md`.

## Summary

A single-button USB HID device built on a Seeeduino XIAO SAMD21. It registers
as a HID composite (keyboard + mouse + consumer control) named **"nena ilo
lili"**. One momentary button sends a configurable key event on tap, cycles the
key on a medium hold, and toggles a fake-mouse "jiggler" mode on a long hold.
The onboard LED reports state through blink count and pattern.

Firmware is a single `src/main.cpp`. The toolchain is PlatformIO managed through
`uv`, wrapped by a thin Makefile. No host-side tests or simulator — kept
deliberately simple.

## Hardware

- **MCU:** Seeeduino XIAO SAMD21 (`seeed_xiao`), Arduino framework.
- **USB:** keyboard + mouse + consumer HID via the **classic Arduino USB stack +
  NicoHood HID-Project**. USB product string = `nena ilo lili`. (Adafruit
  TinyUSB ≥1.0 — bundled with the PlatformIO Seeed core — does not enumerate on
  the XIAO SAMD21, so it is not used.)
- **Button:** momentary switch on GPIO **D1**, configured `INPUT_PULLUP`,
  active-low (pressed = LOW, to GND). Debounce ≈ 20 ms.
- **LEDs:** onboard LEDs (all active-low) re-used as status indicators. The user
  LED (PA17) is orange; both the TX (PA19) and RX (PA18) LEDs are blue. The
  firmware uses orange + the TX blue; the RX blue is kept dark. The Seeed core
  pulses TX/RX on USB transfers, so the firmware re-asserts all three every loop
  to keep them under its control.

## Button behavior

The action is decided **on release**, based on how long the button was held.
This avoids double-firing when a single continuous press crosses both
thresholds.

| Hold duration on release | Action |
| ------------------------ | ------ |
| `< 2s` (tap)             | Send the current key event |
| `2s – 6s`                | Advance the key cycle (then blink new key) |
| `> 6s`                   | Toggle fake-mouse mode on/off |

**Threshold cues while holding:** a short orange LED pip when the hold crosses
2s, and another when it crosses 6s, so the user knows which band they are in
before releasing.

### Key cycle

```
ENTER → ESC → AUDIO MUTE → ENTER  (wraps)
```

- `ENTER` — keyboard Return.
- `ESC` — keyboard Escape.
- `AUDIO MUTE` — consumer control "Mute" usage.

Mic mute is intentionally **excluded** (no reliable cross-OS HID usage).

## LED feedback

Colored, using the three onboard LEDs.

| Event | LED |
| ----- | --- |
| Key cycle → ENTER       | blue, 1 short blink |
| Key cycle → ESC         | blue, 2 short blinks |
| Key cycle → AUDIO MUTE  | blue, 3 short blinks |
| Mouse mode ON           | blue, 5 short blinks |
| Mouse mode OFF          | blue, 2 long blinks |
| Hold crossed 2s         | orange pip (threshold cue) |
| Hold crossed 6s         | orange pip (threshold cue) |

## Fake-mouse mode (jiggler)

When ON:

- Every **3–5 s** (random interval) send one HID mouse move.
- Movement magnitude **3–5 px** (random), random axis and random sign.
- Non-blocking timer; independent of the button. Taps and holds still work
  while jiggling runs.
- RNG seeded from a floating analog pin at startup.

When toggled OFF, jiggling stops immediately.

## Architecture (single `src/main.cpp`)

Non-blocking cooperative `loop()` — no `delay()`. Sections, top to bottom:

1. **Constants** — pin assignments, debounce/hold thresholds, blink timings,
   jiggle interval/magnitude bounds.
2. **HID setup** — HID-Project `Keyboard`, `Mouse`, `Consumer` begun in
   `setup()`; product name via `board_build.usb_product`.
3. **Button FSM** — debounce, record press start, classify on release by
   duration; emit threshold pips during hold.
4. **Key dispatch** — send the current key (keyboard or consumer) per cycle
   position.
5. **LED blink queue** — non-blocking; enqueue a pattern (count + short/long),
   serviced each loop by a millis timer.
6. **Mouse jiggle timer** — non-blocking; when mode ON, fire random moves on the
   random interval.
7. `setup()` / `loop()`.

State held in module-level variables: current key-cycle index, mouse-mode flag,
button timing, LED queue state, next-jiggle timestamp.

## Build & tooling

- **PlatformIO via `uv`** — run ephemerally with `uv run --with "platformio>=6.1"`.
  No `pyproject.toml` or lockfile.
- **USB stack** — classic Arduino USB + **NicoHood HID-Project**
  (`lib_deps = nicohood/HID-Project`). Adafruit TinyUSB was tried first and
  rejected: the version bundled with the PlatformIO Seeed core (1.18.3) compiles
  and links but never enumerates on the XIAO SAMD21, and the Seeed wiki confirms
  TinyUSB ≥1.0 is unusable on this board (it recommends 0.10.5, which the current
  core's glue cannot use). HID-Project on the classic stack works reliably.
- **`platformio.ini`** — `[env:xiao]`, `board = seeed_xiao`,
  `framework = arduino`, `lib_deps = nicohood/HID-Project`, and
  `board_build.usb_product = nena ilo lili` (sets the USB product string cleanly,
  overriding the board default).
- **`Makefile`** (thin wrappers over `PIO = uv run --with "platformio>=6.1" pio`):
  - `make build`  → `$(PIO) run`
  - `make upload` → `$(PIO) run -t upload`
  - `make monitor`→ `$(PIO) device monitor`
  - `make upmon`  → `$(PIO) run -t upload -t monitor`
  - `make clean`  → `$(PIO) run -t clean`
  - `make format` → `clang-format -i src/*.cpp`
- **`.gitignore`** — `.pio/`, build artifacts, `compile_commands.json`.
- **`.clang-format`**, **`AGENTS.md`**.
- **No** host tests or simulator.

## Persistence

Key mode and mouse mode are saved to flash on every change and restored on boot,
so the device comes up in the mode it was last in. SAMD21 has no EEPROM, so this
uses the `cmaglie/FlashStorage` library (flash-emulated EEPROM). A magic byte
marks a valid record; a fresh flash (e.g. just after a firmware upload) fails the
check and the device falls back to defaults (ENTER, mouse off). Writes happen
only on a mode change (human-paced), so flash wear is a non-issue.

## Out of scope

- Mic mute key.
- Host-side simulator and unit tests.
