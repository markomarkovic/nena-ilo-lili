#include <Arduino.h>
#include <Adafruit_TinyUSB.h>
#include <math.h>

// ============================ Constants ============================
#define BUTTON_PIN D1
#define SEED_PIN A0

// LED is active-low on the XIAO SAMD21
#define LED_ON LOW
#define LED_OFF HIGH

static const uint16_t DEBOUNCE_MS = 20;
static const uint16_t HOLD_CYCLE_MS = 2000; // [2s,3s) release -> cycle key
static const uint16_t HOLD_MOUSE_MS = 3000; // >=3s release    -> toggle mouse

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

// ============================ HID ============================
enum { RID_KEYBOARD = 1, RID_MOUSE, RID_CONSUMER };

uint8_t const desc_hid_report[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(RID_KEYBOARD)),
    TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(RID_MOUSE)),
    TUD_HID_REPORT_DESC_CONSUMER(HID_REPORT_ID(RID_CONSUMER)),
};

Adafruit_USBD_HID usb_hid;

// ============================ State ============================
enum KeyMode { KEY_ENTER = 0, KEY_ESC = 1, KEY_MUTE = 2, KEY_COUNT = 3 };
static uint8_t keyMode = KEY_ENTER;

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
void sendKeyboard(uint8_t keycode) {
  if (!usb_hid.ready()) return;
  uint8_t keys[6] = {keycode, 0, 0, 0, 0, 0};
  usb_hid.keyboardReport(RID_KEYBOARD, 0, keys);
  delay(10);
  usb_hid.keyboardRelease(RID_KEYBOARD);
}

void sendConsumer(uint16_t usage) {
  if (!usb_hid.ready()) return;
  usb_hid.sendReport16(RID_CONSUMER, usage);
  delay(10);
  usb_hid.sendReport16(RID_CONSUMER, 0);
}

void sendCurrentKey() {
  switch (keyMode) {
  case KEY_ENTER:
    sendKeyboard(HID_KEY_ENTER);
    break;
  case KEY_ESC:
    sendKeyboard(HID_KEY_ESCAPE);
    break;
  case KEY_MUTE:
    sendConsumer(HID_USAGE_CONSUMER_MUTE);
    break;
  }
}

// ============================ Actions ============================
void cycleKey() {
  keyMode = (keyMode + 1) % KEY_COUNT;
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

  if (usb_hid.ready()) {
    int8_t mag = random(JIGGLE_MIN_PX, JIGGLE_MAX_PX + 1);
    float ang = random(0, 360) * 0.0174533f; // deg -> rad
    int8_t dx = (int8_t)(cos(ang) * mag);
    int8_t dy = (int8_t)(sin(ang) * mag);
    usb_hid.mouseMove(RID_MOUSE, dx, dy);
  }
  scheduleNextJiggle();
}

// ============================ setup / loop ============================
void setup() {
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LED_OFF);
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  randomSeed(analogRead(SEED_PIN) ^ micros());

  TinyUSBDevice.setManufacturerDescriptor("nena");
  TinyUSBDevice.setProductDescriptor("nena ilo lili");

  usb_hid.setReportDescriptor(desc_hid_report, sizeof(desc_hid_report));
  usb_hid.begin();

  // If already enumerated, re-attach so the descriptors take effect.
  if (TinyUSBDevice.mounted()) {
    TinyUSBDevice.detach();
    delay(10);
    TinyUSBDevice.attach();
  }
}

void loop() {
#ifdef TINYUSB_NEED_POLLING_TASK
  TinyUSBDevice.task();
#endif
  if (!TinyUSBDevice.mounted()) return;

  updateButton();
  updateMouse();
  updateLed();
}
