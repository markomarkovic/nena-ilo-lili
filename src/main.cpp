#include <Arduino.h>
#include <FlashStorage.h>
#include <HID-Project.h>
#include <math.h>
#include <string.h>

// ============================ Constants ============================
#define BUTTON_PIN D1
#define SEED_PIN A0

// All three onboard LEDs are active-low on the XIAO SAMD21.
#define LED_ON LOW
#define LED_OFF HIGH

// Onboard LEDs re-used as status indicators. The user LED is orange; both the
// TX and RX LEDs are blue. We use orange + the TX blue for status; RX is dark.
#define LED_ORANGE LED_BUILTIN // PA17, user LED (orange)
#define LED_BLUE PIN_LED_TXL   // PA19, TX LED (blue)
#define LED_BLUE2 PIN_LED_RXL  // PA18, RX LED (blue), unused — kept dark

static const uint16_t DEBOUNCE_MS = 20;
static const uint16_t HOLD_MOUSE_MS = 6000;   // [6s,10s) release -> toggle mouse
static const uint16_t HOLD_CONFIG_MS = 10000; // >=10s release    -> config wizard
static const uint16_t HOLD_CONFIRM_MS = 2000; // in-wizard: hold 2s to confirm
static const uint32_t IDLE_MS = 30000;        // in-wizard: idle exit

static const uint16_t SHORT_ON_MS = 120;
static const uint16_t SHORT_OFF_MS = 150;
static const uint16_t LONG_ON_MS = 500;
static const uint16_t LONG_OFF_MS = 250;
static const uint16_t PIP_ON_MS = 60;
static const uint16_t PIP_OFF_MS = 60;

static const uint16_t JIGGLE_MIN_MS = 3000;
static const uint16_t JIGGLE_MAX_MS = 5000;
static const uint8_t JIGGLE_MIN_PX = 3;
static const uint8_t JIGGLE_MAX_PX = 5;

// ============================ State ============================
// The selectable key is a tagged descriptor so any key can be stored, not just a
// fixed enum. ASCII covers letters/numbers/symbols (HID-Project's char write()
// applies Shift automatically); KEYCODE covers control/navigation keys; CONSUMER
// covers media keys.
enum KeyKind { KIND_ASCII = 0, KIND_KEYCODE = 1, KIND_CONSUMER = 2 };
static uint8_t keyKind = KIND_KEYCODE;
static uint16_t keyCode = KEY_ENTER; // default key = ENTER

// ---- Config-wizard catalog ----
enum Category { CAT_CONTROL = 0, CAT_MEDIA, CAT_LETTER, CAT_NUMBER, CAT_SYMBOL, CAT_COUNT };

struct KeyEntry {
  const char* name;
  uint8_t kind;
  uint16_t code;
};

// Control + Media are explicit tables; letter/number/symbol are derived from
// the ASCII strings below (the char is both the label and the code).
static const KeyEntry CONTROL_ENTRIES[] = {
    {"ENTER", KIND_KEYCODE, KEY_ENTER},
    {"ESC", KIND_KEYCODE, KEY_ESC},
    {"TAB", KIND_KEYCODE, KEY_TAB},
    {"SPACE", KIND_KEYCODE, KEY_SPACE},
    {"BACKSPACE", KIND_KEYCODE, KEY_BACKSPACE},
    {"DELETE", KIND_KEYCODE, KEY_DELETE},
    {"UP", KIND_KEYCODE, KEY_UP_ARROW},
    {"DOWN", KIND_KEYCODE, KEY_DOWN_ARROW},
    {"LEFT", KIND_KEYCODE, KEY_LEFT_ARROW},
    {"RIGHT", KIND_KEYCODE, KEY_RIGHT_ARROW},
    {"HOME", KIND_KEYCODE, KEY_HOME},
    {"END", KIND_KEYCODE, KEY_END},
    {"PAGE UP", KIND_KEYCODE, KEY_PAGE_UP},
    {"PAGE DOWN", KIND_KEYCODE, KEY_PAGE_DOWN},
};
static const KeyEntry MEDIA_ENTRIES[] = {
    {"MUTE", KIND_CONSUMER, MEDIA_VOLUME_MUTE},
    {"VOL UP", KIND_CONSUMER, MEDIA_VOLUME_UP},
    {"VOL DOWN", KIND_CONSUMER, MEDIA_VOLUME_DOWN},
    {"PLAY PAUSE", KIND_CONSUMER, MEDIA_PLAY_PAUSE},
    {"NEXT", KIND_CONSUMER, MEDIA_NEXT},
    {"PREV", KIND_CONSUMER, MEDIA_PREVIOUS},
};
static const char LETTER_CHARS[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char NUMBER_CHARS[] = "0123456789";
static const char SYMBOL_CHARS[] = "!@#$%^&*()-_=+[]{}\\|;:'\",.<>/?`~";

// A resolved entry has a printable name and a (kind, code) to store/send.
struct ResolvedEntry {
  char name[12];
  uint8_t kind;
  uint16_t code;
};

static bool mouseMode = false;
static uint32_t nextJiggleAt = 0;

// Persisted settings (SAMD21 has no EEPROM; FlashStorage emulates it in flash).
// MAGIC marks a written record; fresh/erased flash won't match, so we fall back
// to defaults on first boot after a firmware upload.
// Field order matters: `code` (u16) sits at offset 2 so it stays naturally
// aligned. Cortex-M0+ faults on unaligned access, so don't reorder it onto an
// odd offset (and don't pack this struct).
struct Settings {
  uint8_t magic;
  uint8_t kind;  // KeyKind
  uint16_t code; // ASCII char | KeyboardKeycode | ConsumerKeycode
  uint8_t mouseMode;
};
static const uint8_t SETTINGS_MAGIC = 0x4E; // 'N'
FlashStorage(settingsStore, Settings);

// LED blink engine (one sequence at a time, on a chosen color pin)
static uint8_t blinkPin = LED_ORANGE;
static uint8_t ledPulsesLeft = 0;
static bool ledPhaseOn = false;
static uint32_t ledPhaseUntil = 0;
static uint16_t ledOnMs = 0;
static uint16_t ledOffMs = 0;

// Button debounce / timing
static bool btnReading = HIGH;
static bool btnState = HIGH; // HIGH = released (INPUT_PULLUP)
static uint32_t btnChangedAt = 0;
static uint32_t pressStart = 0;
static bool pipped6s = false;
static bool pipped10s = false;

// Forward declarations (this is a .cpp, no auto-prototyping)
void toggleMouse();
void scheduleNextJiggle();
void sendCurrentKey();
static void runConfigWizard();
static void reboot();

// ============================ Persistence ============================
// Written on each mode change (human-paced, so flash wear is a non-issue).
void saveSettings() {
  Settings s = {SETTINGS_MAGIC, keyKind, keyCode, (uint8_t)mouseMode};
  settingsStore.write(s);
}

void loadSettings() {
  Settings s = settingsStore.read();
  if (s.magic != SETTINGS_MAGIC) return; // first boot / fresh flash -> defaults
  keyKind = s.kind;
  keyCode = s.code;
  mouseMode = s.mouseMode != 0;
  if (mouseMode) scheduleNextJiggle();
}

// ============================ LED engine ============================
void startBlink(uint8_t pin, uint8_t count, uint16_t onMs, uint16_t offMs) {
  blinkPin = pin;
  ledPulsesLeft = count;
  ledOnMs = onMs;
  ledOffMs = offMs;
  ledPhaseOn = true;
  ledPhaseUntil = millis() + onMs;
}

// Advance the blink phase, then re-assert every LED each loop. The Seeed core
// pulses the TX/RX LEDs LOW on any USB endpoint transfer (HID reports included);
// re-asserting here overrides those transient pulses so the LEDs stay under our
// control (the override wins within one ~microsecond loop, so it's invisible).
void updateLed() {
  if (ledPulsesLeft > 0 && (int32_t)(millis() - ledPhaseUntil) >= 0) {
    if (ledPhaseOn) {
      ledPhaseOn = false;
      ledPulsesLeft--;
      ledPhaseUntil = millis() + ledOffMs;
    } else if (ledPulsesLeft > 0) {
      ledPhaseOn = true;
      ledPhaseUntil = millis() + ledOnMs;
    }
  }

  digitalWrite(LED_ORANGE, LED_OFF);
  digitalWrite(LED_BLUE, LED_OFF);
  digitalWrite(LED_BLUE2, LED_OFF);
  if (ledPulsesLeft > 0 && ledPhaseOn) digitalWrite(blinkPin, LED_ON);
}

void blinkMouseOn() {
  startBlink(LED_BLUE, 5, SHORT_ON_MS, SHORT_OFF_MS);
}
void blinkMouseOff() {
  startBlink(LED_BLUE, 2, LONG_ON_MS, LONG_OFF_MS);
}
void pip() {
  startBlink(LED_ORANGE, 1, PIP_ON_MS, PIP_OFF_MS);
}

// ============================ HID send ============================
// If the host has suspended the USB bus (deep sleep / S3), issue an upstream
// resume so a button press can wake the computer, then wait briefly for the bus
// to recover before the HID report goes out. Requires the host to have enabled
// remote wakeup (the "allow this device to wake the computer" setting).
// SAMD21-specific: FSMSTATE 0x4 == SUSPEND.
static void wakeHostIfSuspended() {
  if (USB->DEVICE.FSMSTATUS.bit.FSMSTATE != USB_FSMSTATUS_FSMSTATE_SUSPEND_Val) return;
  USB->DEVICE.CTRLB.bit.UPRSM = 1; // upstream resume (remote wakeup)
  uint32_t t0 = millis();
  while (USB->DEVICE.FSMSTATUS.bit.FSMSTATE == USB_FSMSTATUS_FSMSTATE_SUSPEND_Val &&
         millis() - t0 < 25) {
  }
  delay(5);
}

// HID-Project's write() presses and releases in one call.
void sendCurrentKey() {
  wakeHostIfSuspended();
  switch (keyKind) {
  case KIND_ASCII:
    Keyboard.write((uint8_t)keyCode); // char path: Shift applied automatically
    break;
  case KIND_KEYCODE:
    Keyboard.write((KeyboardKeycode)keyCode);
    break;
  case KIND_CONSUMER:
    Consumer.write((ConsumerKeycode)keyCode);
    break;
  }
}

// ============================ Actions ============================
void scheduleNextJiggle() {
  nextJiggleAt = millis() + random(JIGGLE_MIN_MS, JIGGLE_MAX_MS + 1);
}

void toggleMouse() {
  mouseMode = !mouseMode;
  saveSettings();
  if (mouseMode) {
    scheduleNextJiggle();
    blinkMouseOn();
  } else {
    blinkMouseOff();
  }
}

// ============================ Reboot ============================
static void reboot() {
  delay(50); // let the final HID report flush before the bus drops
  NVIC_SystemReset();
}

// ============================ Catalog accessors ============================
static const char* categoryName(uint8_t cat) {
  switch (cat) {
  case CAT_CONTROL:
    return "Control";
  case CAT_MEDIA:
    return "Media";
  case CAT_LETTER:
    return "Letter";
  case CAT_NUMBER:
    return "Number";
  case CAT_SYMBOL:
    return "Symbol";
  default:
    return "?";
  }
}

static uint16_t categoryCount(uint8_t cat) {
  switch (cat) {
  case CAT_CONTROL:
    return sizeof(CONTROL_ENTRIES) / sizeof(CONTROL_ENTRIES[0]);
  case CAT_MEDIA:
    return sizeof(MEDIA_ENTRIES) / sizeof(MEDIA_ENTRIES[0]);
  case CAT_LETTER:
    return sizeof(LETTER_CHARS) - 1; // minus NUL
  case CAT_NUMBER:
    return sizeof(NUMBER_CHARS) - 1;
  case CAT_SYMBOL:
    return sizeof(SYMBOL_CHARS) - 1;
  default:
    return 0;
  }
}

// Fill `out` with the i-th entry of `cat`. For ASCII categories the char is both
// the label and the code.
static void resolveEntry(uint8_t cat, uint16_t i, ResolvedEntry* out) {
  const char* ascii = NULL;
  switch (cat) {
  case CAT_CONTROL:
    strncpy(out->name, CONTROL_ENTRIES[i].name, sizeof(out->name) - 1);
    out->name[sizeof(out->name) - 1] = '\0';
    out->kind = CONTROL_ENTRIES[i].kind;
    out->code = CONTROL_ENTRIES[i].code;
    return;
  case CAT_MEDIA:
    strncpy(out->name, MEDIA_ENTRIES[i].name, sizeof(out->name) - 1);
    out->name[sizeof(out->name) - 1] = '\0';
    out->kind = MEDIA_ENTRIES[i].kind;
    out->code = MEDIA_ENTRIES[i].code;
    return;
  case CAT_LETTER:
    ascii = LETTER_CHARS;
    break;
  case CAT_NUMBER:
    ascii = NUMBER_CHARS;
    break;
  case CAT_SYMBOL:
    ascii = SYMBOL_CHARS;
    break;
  default:
    out->name[0] = '?';
    out->name[1] = '\0';
    out->kind = KIND_ASCII;
    out->code = '?';
    return;
  }
  out->name[0] = ascii[i];
  out->name[1] = '\0';
  out->kind = KIND_ASCII;
  out->code = (uint8_t)ascii[i];
}

// ============================ Typing helpers ============================
// Small inter-character delay so the host ingests every report; rapid bursts
// (especially Return) were occasionally dropped without it.
static const uint8_t TYPE_CHAR_MS = 6;

// Type a string to the host, one char at a time. The host is awake (the user
// just held the button), but keep the suspend-wake guard for safety.
//
// NOTE: a HID keyboard sends key *positions*, not characters. Control/media
// keys are layout-independent, but letters/digits/symbols are mapped by the
// host's active keyboard layout. Prompt text below is kept to letters, digits,
// spaces and newlines so it stays legible on non-US layouts (avoiding `[]:'/`
// etc. which remap to accented glyphs).
static void typeStr(const char* s) {
  wakeHostIfSuspended();
  for (; *s; s++) {
    Keyboard.write((uint8_t)*s);
    delay(TYPE_CHAR_MS);
  }
}

// ============================ In-wizard gesture reader ============================
enum Gesture { GEST_ADVANCE, GEST_CONFIRM, GEST_TIMEOUT };

static Gesture waitGesture() {
  uint32_t idleStart = millis();
  while (digitalRead(BUTTON_PIN) == HIGH) { // wait for press
    if (millis() - idleStart >= IDLE_MS) return GEST_TIMEOUT;
  }
  uint32_t pressStartMs = millis();
  delay(DEBOUNCE_MS);
  bool cued = false;
  // Wait for a debounced release: the button must read HIGH continuously for
  // DEBOUNCE_MS, so release-edge bounce can't cut a hold short and misclassify a
  // 2s confirm as an advance. `held` is measured to the first HIGH edge.
  bool sawHigh = false;
  uint32_t highSince = 0;
  for (;;) {
    if (digitalRead(BUTTON_PIN) == HIGH) {
      if (!sawHigh) {
        sawHigh = true;
        highSince = millis();
      }
      if (millis() - highSince >= DEBOUNCE_MS) break;
    } else {
      sawHigh = false;
    }
    if (!cued && millis() - pressStartMs >= HOLD_CONFIRM_MS) {
      digitalWrite(LED_ORANGE, LED_OFF); // dip = confirm threshold crossed
      delay(60);
      digitalWrite(LED_ORANGE, LED_ON);
      cued = true;
    }
  }
  uint32_t held = highSince - pressStartMs;
  return (held >= HOLD_CONFIRM_MS) ? GEST_CONFIRM : GEST_ADVANCE;
}

// ============================ Welcome countdown ============================
// Returns true if confirmed (continuous 2s hold), false if the countdown expires.
static bool welcomeCountdown() {
  typeStr("Welcome to nena ilo lili config mode. Hold the button 2s to confirm, "
          "or we exit in ");
  bool holding = false;
  uint32_t holdStart = 0;
  for (int n = 10; n >= 1; n--) {
    char buf[8];
    itoa(n, buf, 10);
    typeStr(buf);
    typeStr(" ... ");
    uint32_t windowStart = millis();
    while (millis() - windowStart < 1000) {
      if (digitalRead(BUTTON_PIN) == LOW) {
        if (!holding) {
          holding = true;
          holdStart = millis();
        }
        if (millis() - holdStart >= HOLD_CONFIRM_MS) {
          typeStr("confirmed.");
          while (digitalRead(BUTTON_PIN) == LOW) {
          } // wait for release
          return true;
        }
      } else {
        holding = false; // released -> reset the hold accumulator
      }
    }
  }
  typeStr("tawa pona!");
  return false;
}

// ============================ Config wizard ============================
// Modal and blocking: normal operation is suspended for the duration. The orange
// LED is held solid as a "config active" indicator; every exit reboots.
static void runConfigWizard() {
  digitalWrite(LED_BLUE, LED_OFF);
  digitalWrite(LED_BLUE2, LED_OFF);
  digitalWrite(LED_ORANGE, LED_ON);

  if (!welcomeCountdown()) reboot(); // timed out -> "tawa pona!" already typed

  // ---- pick category ----
  uint8_t cat = 0;
  typeStr("\n\nPress to switch, hold 2s to confirm.\nCategory ");
  typeStr(categoryName(cat));
  for (;;) {
    Gesture g = waitGesture();
    if (g == GEST_TIMEOUT) {
      typeStr("\ntawa pona!");
      reboot();
    }
    if (g == GEST_CONFIRM) break;
    cat = (cat + 1) % CAT_COUNT;
    typeStr("\nCategory ");
    typeStr(categoryName(cat));
  }

  // ---- pick entry ----
  uint16_t idx = 0;
  uint16_t count = categoryCount(cat);
  ResolvedEntry e;
  resolveEntry(cat, idx, &e);
  typeStr("\nKey ");
  typeStr(e.name);
  for (;;) {
    Gesture g = waitGesture();
    if (g == GEST_TIMEOUT) {
      typeStr("\ntawa pona!");
      reboot();
    }
    if (g == GEST_CONFIRM) break;
    idx = (idx + 1) % count;
    resolveEntry(cat, idx, &e);
    typeStr("\nKey ");
    typeStr(e.name);
  }

  // ---- save + goodbye ----
  keyKind = e.kind;
  keyCode = e.code;
  saveSettings();
  typeStr("\nSaved ");
  typeStr(e.name);
  typeStr(". tawa pona!");
  reboot();
}

// ============================ Button FSM ============================
void updateButton() {
  bool raw = digitalRead(BUTTON_PIN);
  if (raw != btnReading) {
    btnReading = raw;
    btnChangedAt = millis();
  }

  if (millis() - btnChangedAt > DEBOUNCE_MS && raw != btnState) {
    btnState = raw;
    if (btnState == LOW) { // pressed
      pressStart = millis();
      pipped6s = false;
      pipped10s = false;
    } else { // released -> classify by hold duration
      uint32_t held = millis() - pressStart;
      if (held >= HOLD_CONFIG_MS)
        runConfigWizard(); // modal; never returns (reboots)
      else if (held >= HOLD_MOUSE_MS)
        toggleMouse();
      else
        sendCurrentKey();
    }
  }

  // threshold pips while still held
  if (btnState == LOW) {
    uint32_t held = millis() - pressStart;
    if (!pipped6s && held >= HOLD_MOUSE_MS) {
      pip();
      pipped6s = true;
    }
    if (!pipped10s && held >= HOLD_CONFIG_MS) {
      pip();
      pipped10s = true;
    }
  }
}

// ============================ Mouse jiggle ============================
void updateMouse() {
  if (!mouseMode) return;
  if ((int32_t)(millis() - nextJiggleAt) < 0) return;

  int8_t mag = random(JIGGLE_MIN_PX, JIGGLE_MAX_PX + 1);
  float ang = random(0, 360) * 0.0174533f; // deg -> rad
  int8_t dx = (int8_t)(cos(ang) * mag);
  int8_t dy = (int8_t)(sin(ang) * mag);
  Mouse.move(dx, dy);

  scheduleNextJiggle();
}

// ============================ setup / loop ============================
void setup() {
  pinMode(LED_ORANGE, OUTPUT);
  pinMode(LED_BLUE, OUTPUT);
  pinMode(LED_BLUE2, OUTPUT);
  digitalWrite(LED_ORANGE, LED_OFF);
  digitalWrite(LED_BLUE, LED_OFF);
  digitalWrite(LED_BLUE2, LED_OFF);

  pinMode(BUTTON_PIN, INPUT_PULLUP);

  randomSeed(analogRead(SEED_PIN) ^ micros());

  loadSettings();

  Keyboard.begin();
  Consumer.begin();
  Mouse.begin();
}

void loop() {
  updateButton();
  updateMouse();
  updateLed();
}
