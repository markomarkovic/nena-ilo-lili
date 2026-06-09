#include <Arduino.h>
#include <HID-Project.h>
#include <math.h>

// ============================ Constants ============================
#define BUTTON_PIN D1
#define SEED_PIN A0

// LED is active-low on the XIAO SAMD21
#define LED_ON LOW
#define LED_OFF HIGH

static const uint16_t DEBOUNCE_MS = 20;
static const uint16_t HOLD_CYCLE_MS = 2000; // [2s,3s] release -> cycle key
static const uint16_t HOLD_MOUSE_MS = 3000; // >3s release     -> toggle mouse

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

// LED blink engine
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
static bool pipped3s = false;

// Forward declarations (this is a .cpp, no auto-prototyping)
void cycleKey();
void toggleMouse();
void scheduleNextJiggle();
void sendCurrentKey();

// ============================ LED engine ============================
void startBlink(uint8_t count, uint16_t onMs, uint16_t offMs) {
  ledPulsesLeft = count;
  ledOnMs = onMs;
  ledOffMs = offMs;
  ledPhaseOn = true;
  ledPhaseUntil = millis() + onMs;
  digitalWrite(LED_BUILTIN, LED_ON);
}

void updateLed() {
  if (ledPulsesLeft == 0) return;
  if ((int32_t)(millis() - ledPhaseUntil) < 0) return;

  if (ledPhaseOn) {
    digitalWrite(LED_BUILTIN, LED_OFF);
    ledPhaseOn = false;
    ledPulsesLeft--;
    ledPhaseUntil = millis() + ledOffMs;
  } else if (ledPulsesLeft > 0) {
    digitalWrite(LED_BUILTIN, LED_ON);
    ledPhaseOn = true;
    ledPhaseUntil = millis() + ledOnMs;
  }
}

void blinkKey() {
  startBlink(keyMode + 1, SHORT_ON_MS, SHORT_OFF_MS);
}
void blinkMouseOn() {
  startBlink(3, LONG_ON_MS, LONG_OFF_MS);
}
void blinkMouseOff() {
  startBlink(1, LONG_ON_MS, LONG_OFF_MS);
}
void pip() {
  startBlink(1, PIP_ON_MS, PIP_OFF_MS);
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
  blinkKey();
}

void scheduleNextJiggle() {
  nextJiggleAt = millis() + random(JIGGLE_MIN_MS, JIGGLE_MAX_MS + 1);
}

void toggleMouse() {
  mouseMode = !mouseMode;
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
      pipped3s = false;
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
    if (!pipped3s && held >= HOLD_MOUSE_MS) {
      pip();
      pipped3s = true;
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
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LED_OFF);
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  randomSeed(analogRead(SEED_PIN) ^ micros());

  Keyboard.begin();
  Consumer.begin();
  Mouse.begin();
}

void loop() {
  updateButton();
  updateMouse();
  updateLed();
}
