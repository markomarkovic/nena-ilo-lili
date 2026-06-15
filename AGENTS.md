# Agents

Instructions for AI agents working on this codebase.

## Project overview

`nena ilo lili` is a one-button USB HID device on a Seeeduino XIAO SAMD21. It
registers as a USB HID (keyboard + mouse + consumer) and turns a single
momentary button into a configurable keystroke, a key-cycle selector, and a
mouse jiggler. All firmware lives in a single `src/main.cpp`.

USB uses the **classic Arduino USB stack + NicoHood HID-Project**, NOT TinyUSB.
Adafruit TinyUSB ≥1.0 (the version bundled with the PlatformIO Seeed core) does
not enumerate on the XIAO SAMD21 (see the Seeed TinyUSB wiki), so this project
avoids it entirely.

See `docs/superpowers/specs/2026-06-09-nena-ilo-lili-design.md` for the full design.

## Behavior

- Tap (<2s): send the current key (ENTER / ESC / AUDIO MUTE).
- Hold 2–6s, release: advance the key cycle (ENTER → ESC → AUDIO MUTE → ENTER).
- Hold >6s, release: toggle fake-mouse (jiggler) mode.
- Persistence: key mode + mouse mode are saved to flash on each change and
  restored on boot via `cmaglie/FlashStorage` (SAMD21 has no EEPROM). A magic
  byte gates validity; fresh flash after an upload falls back to defaults.
- LEDs (onboard): blue (TX) = key cycle (ENTER=1, ESC=2, MUTE=3 short blinks)
  and mouse ON 5 short / OFF 2 long blinks; orange (user) = 2s/6s hold pips. The
  RX LED is also blue and kept dark. The core pulses TX/RX on USB transfers, so
  `updateLed()` re-asserts all three pins every loop to keep them under our
  control.

## Conventions

- C++ / Arduino framework, single file `src/main.cpp`.
- Non-blocking `loop()`; no `delay()` in the main cadence. HID-Project's
  `Keyboard.write`/`Consumer.write` press+release in one call (no manual delay).
- Keys: `KEY_ENTER`, `KEY_ESC` (HID-Project `KeyboardKeycode`), audio mute via
  `Consumer.write(MEDIA_VOLUME_MUTE)`. Internal cycle enum is `MODE_*` to avoid
  colliding with HID-Project's `KEY_*` constants.
- LED is active-low on the XIAO (`LED_ON = LOW`).
- Conventional commits (`feat:`, `fix:`, `refactor:`, `chore:`, `style:`).
- No `Co-Authored-By` lines and no AI attribution in commits.

## Build & flash

```sh
make build     # uv run --with "platformio>=6.1" pio run
make upload    # ... pio run -t upload
make monitor   # ... pio device monitor
make upmon     # ... pio run -t upload -t monitor
make clean     # ... pio run -t clean
make format    # clang-format src/*.cpp
```

PlatformIO runs ephemerally via `uv run --with "platformio>=6.1"` — no
`pyproject.toml` or lockfile. The first `make build` downloads the SAMD
toolchain and HID-Project (needs network). The USB product name is set via
`board_build.usb_product` in `platformio.ini`.

If the firmware ever stops enumerating after a flash, double-tap RESET to enter
the UF2 bootloader (mounts as a disk + serial port), then `make upload`.

## Key files

| File             | Purpose                                          |
| ---------------- | ------------------------------------------------ |
| `src/main.cpp`   | Entire firmware                                  |
| `platformio.ini` | Board/framework config, HID-Project, USB product name |
| `Makefile`       | Command wrappers (`uv run --with platformio`)    |
