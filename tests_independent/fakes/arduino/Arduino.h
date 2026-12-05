// Arduino.h (host fake) - the few Arduino core calls used by src/Alerts.cpp and
// src/main_xiao.cpp. Pin writes and the millisecond clock are controlled and recorded
// by arduino_fake.h. Signatures follow the Arduino "mbed" core closely enough for
// the project's calls (pin numbers and levels as plain ints).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define HIGH 0x1
#define LOW 0x0
#define INPUT 0x0
#define OUTPUT 0x1
// Any pin number works; the XIAO's user LED is active LOW (Seeed's variant files).
#define LED_BUILTIN 11

void pinMode(int pin, int mode);
void digitalWrite(int pin, int value);
unsigned long millis(void);

// Serial is only used by the C smoke-test build; provided so that build compiles too.
struct FakeSerial {
    int available();
    int read();
};
extern FakeSerial Serial;
