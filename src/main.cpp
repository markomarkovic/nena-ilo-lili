#include <Arduino.h>
#include <FlashStorage.h>
#include <HID-Project.h>
#include <math.h>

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
static const uint16_t HOLD_CYCLE_MS = 2000; // [2s,6s] release -> cycle key
static const uint16_t HOLD_MOUSE_MS = 6000; // >6s release      -> toggle mouse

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
// MODE_* (not KEY_*) to avoid colliding with HID-Project's KeyboardKeycode enum.
enum KeyMode { MODE_ENTER = 0, MODE_ESC = 1, MODE_MUTE = 2, MODE_COUNT = 3 };
static uint8_t keyMode = MODE_ENTER;

static bool mouseMode = false;
static uint32_t nextJiggleAt = 0;

// Persisted settings (SAMD21 has no EEPROM; FlashStorage emulates it in flash).
// MAGIC marks a written record; fresh/erased flash won't match, so we fall back
// to defaults on first boot after a firmware upload.
struct Settings {
  uint8_t magic;
  uint8_t keyMode;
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
static bool pipped2s = false;
static bool pipped6s = false;

// Forward declarations (this is a .cpp, no auto-prototyping)
void cycleKey();
void toggleMouse();
void scheduleNextJiggle();
void sendCurrentKey();

// ============================ Persistence ============================
// Written on each mode change (human-paced, so flash wear is a non-issue).
void saveSettings() {
  Settings s = {SETTINGS_MAGIC, keyMode, (uint8_t)mouseMode};
  settingsStore.write(s);
}

void loadSettings() {
  Settings s = settingsStore.read();
  if (s.magic != SETTINGS_MAGIC) return; // first boot / fresh flash -> defaults
  if (s.keyMode < MODE_COUNT) keyMode = s.keyMode;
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

void blinkKey() {
  startBlink(LED_BLUE, keyMode + 1, SHORT_ON_MS, SHORT_OFF_MS);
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
  switch (keyMode) {
  case MODE_ENTER:
    Keyboard.write(KEY_ENTER);
    break;
  case MODE_ESC:
    Keyboard.write(KEY_ESC);
    break;
  case MODE_MUTE:
    Consumer.write(MEDIA_VOLUME_MUTE);
    break;
  }
}

// ============================ Actions ============================
void cycleKey() {
  keyMode = (keyMode + 1) % MODE_COUNT;
  saveSettings();
  blinkKey();
}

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
      pipped2s = false;
      pipped6s = false;
    } else { // released -> classify by hold duration
      uint32_t held = millis() - pressStart;
      if (held > HOLD_MOUSE_MS)
        toggleMouse();
      else if (held >= HOLD_CYCLE_MS)
        cycleKey();
      else
        sendCurrentKey();
    }
  }

  // threshold pips while still held
  if (btnState == LOW) {
    uint32_t held = millis() - pressStart;
    if (!pipped2s && held >= HOLD_CYCLE_MS) {
      pip();
      pipped2s = true;
    }
    if (!pipped6s && held >= HOLD_MOUSE_MS) {
      pip();
      pipped6s = true;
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
