# nena ilo lili — config-mode wizard

Design spec. Date: 2026-06-15.

## Summary

Replace the fixed three-key quick-cycle with an interactive, on-screen
**configuration wizard**. Holding the button for ≥10s enters a modal wizard that
*types* its instructions into whatever text field has focus on the host, walks
the user through picking any key (control, media, letter, number, or symbol) via
single presses and 2s-hold confirmations, persists the choice, and reboots.

The selectable key is generalized from a 3-value enum to an arbitrary HID key
descriptor (ASCII char, keyboard keycode, or consumer keycode).

Builds on `2026-06-09-nena-ilo-lili-design.md`; this document supersedes the
"Button behavior → Key cycle" section of that spec.

## Motivation

The old model could only ever send ENTER / ESC / AUDIO MUTE, cycled blindly by
counting LED blinks. The wizard removes that ceiling: any single key becomes
selectable, and feedback is human-readable text on the host screen instead of
blink-counting.

## Precondition

The wizard communicates by typing as a USB HID keyboard. The user must have a
text field focused on the host (text editor, note, search box) to see the
prompts. This is inherent to a keyboard-only device and is not separately
detectable by the firmware.

## Button thresholds (revised)

The quick-cycle (old 2–6s band) is removed. The action is still decided **on
release**, by hold duration:

| Hold on release | Action |
| --------------- | ------ |
| `< 6s`          | Send the current key |
| `6s – 10s`      | Toggle fake-mouse (jiggler) mode |
| `≥ 10s`         | Enter the config wizard |

**Threshold pips (orange LED):** one pip when the hold crosses **6s**, another
when it crosses **10s**. The old 2s pip is removed.

When the wizard is entered, the button has already been released (release ≥10s
is what triggers entry), so the wizard always starts from a released button.

## Wizard flow

The wizard is **modal and blocking**: while it runs, normal operation
(tap-to-send, mouse jiggle) is suspended and the device is fully dedicated to
the dialogue. It is implemented as a self-contained `runConfigWizard()` that uses
`millis()`-based polling loops and types directly, then reboots. This bends the
"no `delay()` in `loop()`" convention, but only inside this modal block where
nothing else must run.

Every exit path ends in a reboot (`NVIC_SystemReset()`); settings are written
before the reset when a key was confirmed.

### Step 1 — Welcome + countdown

Types:

```
Welcome to nena ilo lili configuration mode. Hold the key for 2s to confirm, otherwise we'll exit in
```

then counts down `10 ... 9 ... 8 ...` typing one number per second.

- During the countdown the button is polled. A **continuous 2s hold** → types
  `confirmed.` and proceeds to Step 2.
- The countdown reaching **0** → types `tawa pona!` and **reboots** (no change).

A 2s hold spans ~2 countdown numbers, so the ~1s window per number is sufficient
to detect it.

### Step 2 — Pick category

Types:

```

Press to switch, hold 2s to confirm.
Category: [Control]
```

Each short press advances the category, retyping the new label:

```
[Control] → [Media] → [Letter] → [Number] → [Symbol] → (wrap)
```

A 2s hold confirms the current category and proceeds to Step 3.

### Step 3 — Pick entry

Types `\nKey: [<first entry of category>]`. Each short press advances through the
entries of the chosen category, retyping `[<name>]`. A 2s hold confirms.

### Step 4 — Save + goodbye

Persists the chosen descriptor to flash, types:

```
Saved [<name>]. tawa pona!
```

then **reboots**.

### Idle timeout

At the category and entry steps, if there is no press for **30s**, the wizard
types `\ntawa pona!` and reboots (no save). The intro countdown has its own
10s timeout and is not subject to the idle timeout.

## In-wizard gesture model

Within Steps 1–3 the button has exactly two gestures:

- **Short press (`< 2s`)** — advance to the next item.
- **Hold (`≥ 2s`)** — confirm the current item. An orange pip fires when the
  2s threshold is crossed; the confirm commits on release.

Press classification reuses the existing debounce timing (~20ms).

## Category contents

| Category | Kind | Entries |
| -------- | ---- | ------- |
| Control  | keyboard keycode | `ENTER, ESC, TAB, SPACE, BACKSPACE, DELETE, UP, DOWN, LEFT, RIGHT, HOME, END, PAGE UP, PAGE DOWN` |
| Media    | consumer | `MUTE, VOL UP, VOL DOWN, PLAY/PAUSE, NEXT, PREV` |
| Letter   | ASCII | `a`–`z` then `A`–`Z` |
| Number   | ASCII | `0`–`9` |
| Symbol   | ASCII | `! @ # $ % ^ & * ( ) - _ = + [ ] { } \| \ ; : ' " , . < > / ? ` ~` |

**Decision — bare modifiers excluded.** The original sketch listed `CTRL` among
the control codes. A lone modifier keypress (Ctrl/Alt/Shift/GUI by itself) has
no useful effect when sent on a tap, so it is excluded. Modifier *combos*
(e.g. Ctrl+C) are a larger feature (they need a separate modifier dimension in
the data model and UI) and are out of scope for this spec. Control = the
navigation/editing keys listed above.

Each entry carries a display name (the bracketed label) and a `(kind, code)`
pair used both to send the key in normal operation and to persist the choice.

## Data model & key sending

The 3-value `KeyMode` enum, `cycleKey()`, and `blinkKey()` are removed. The
selectable key becomes a tagged descriptor:

```c
enum KeyKind { KIND_ASCII = 0, KIND_KEYCODE = 1, KIND_CONSUMER = 2 };

struct Settings {
  uint8_t  magic;     // SETTINGS_MAGIC gate (unchanged mechanism)
  uint8_t  kind;      // KeyKind
  uint16_t code;      // ASCII char | KeyboardKeycode | ConsumerKeycode
  uint8_t  mouseMode; // unchanged
};
```

`sendCurrentKey()` switches on `kind`:

- `KIND_ASCII` → `Keyboard.write((uint8_t)code)` — HID-Project maps ASCII to the
  correct keystroke and auto-applies Shift for uppercase letters and shifted
  symbols.
- `KIND_KEYCODE` → `Keyboard.write((KeyboardKeycode)code)`.
- `KIND_CONSUMER` → `Consumer.write((ConsumerKeycode)code)`.

`wakeHostIfSuspended()` is still called before sending, unchanged.

**Defaults / first boot.** On fresh or erased flash (magic mismatch) the default
remains **ENTER**: `kind = KIND_KEYCODE`, `code = KEY_ENTER`, `mouseMode = 0`.
Persistence is still gated by `SETTINGS_MAGIC`; the magic byte is unchanged, but
because the struct layout changed, a one-time fall-back to defaults occurs after
flashing this firmware over the old layout (acceptable — same as any first
boot).

## LED feedback

- **Wizard active:** orange LED held **on** for the entire wizard as a modal
  indicator (driven inline within `runConfigWizard()` since the non-blocking LED
  engine is not running during the modal block).
- **2s-confirm pip:** orange pip on each confirm, consistent with the hold pips.
- **Mouse on/off blinks:** unchanged (blue TX LED, 5 short / 2 long).
- **Normal key send:** no blink (unchanged from current behavior).

## Reboot

All exits call `NVIC_SystemReset()` (SAMD21 core reset). Settings are written to
flash *before* the reset on the confirmed-save path. Reboot causes a brief USB
re-enumeration; the device returns to normal operation with the new key active.

## Out of scope

- Modifier combinations (Ctrl+C, etc.).
- Mouse-mode configuration inside the wizard (mouse stays on the 6–10s hold).
- Host-side configuration tooling; all interaction is via typed text + button.
- Detecting whether a text field is focused.

## Testing

Consistent with the existing project, there is no host-side test harness or
simulator. Verification is manual on hardware:

1. Hold ≥10s with a text editor focused → welcome text + countdown appear.
2. Let countdown reach 0 → `tawa pona!`, reboot, key unchanged.
3. Re-enter, hold 2s during countdown → `confirmed.`, category prompt appears.
4. Cycle each category and a sample entry per category; confirm a non-default
   key (e.g. Letter → `k`).
5. After reboot, tap → the chosen key is sent into a focused field.
6. Power-cycle → choice persists.
7. Idle 30s mid-selection → `tawa pona!`, reboot, no change.
8. Confirm 6–10s hold still toggles mouse; `<6s` tap still sends.
