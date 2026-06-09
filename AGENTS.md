# Agents

Instructions for AI agents working on this codebase.

## Project overview

`nena ilo lili` is a one-button USB HID device on a Seeeduino XIAO SAMD21. It
registers as a HID composite (keyboard + mouse + consumer) and turns a single
momentary button into a configurable keystroke, a key-cycle selector, and a
mouse jiggler. All firmware lives in a single `src/main.cpp`.

See `docs/superpowers/specs/2026-06-09-nena-ilo-lili-design.md` for the full design.

## Behavior

- Tap (<2s): send the current key (ENTER / ESC / AUDIO MUTE).
- Hold 2–3s, release: advance the key cycle (ENTER → ESC → AUDIO MUTE → ENTER).
- Hold >3s, release: toggle fake-mouse (jiggler) mode.
- LED (onboard, blink-count only): key cycle = N short blinks (ENTER=1, ESC=2,
  MUTE=3); mouse ON = 3 long blinks; mouse OFF = 1 long blink; threshold pip at
  2s and 3s while holding.

## Conventions

- C++ / Arduino framework, single file `src/main.cpp`.
- Non-blocking `loop()`; no `delay()` in the main cadence (a tiny `delay(10)`
  inside HID send helpers for press/release separation is acceptable).
- LED is active-low on the XIAO (`LED_ON = LOW`).
- Conventional commits (`feat:`, `fix:`, `refactor:`, `chore:`, `style:`).
- No `Co-Authored-By` lines and no AI attribution in commits.

## Build & flash

```sh
make build     # uv run --with "platformio>=6.1" pio run
make upload    # ... pio run -t upload
make monitor   # ... pio device monitor
make clean     # ... pio run -t clean
make format    # clang-format src/*.cpp
```

PlatformIO runs ephemerally via `uv run --with "platformio>=6.1"` — no
`pyproject.toml` or lockfile. The first `make build` downloads the SAMD
toolchain (needs network). TinyUSB is the copy bundled with the Seeed SAMD core
(no separate `lib_deps`); `platformio.ini` adds its include paths.

## Key files

| File             | Purpose                                          |
| ---------------- | ------------------------------------------------ |
| `src/main.cpp`   | Entire firmware                                  |
| `platformio.ini` | Board/framework config, USE_TINYUSB + include paths |
| `Makefile`       | Command wrappers (`uv run --with platformio`)    |
