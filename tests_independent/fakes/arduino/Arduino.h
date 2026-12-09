// Host fake of the Arduino core calls used by src/Alerts.cpp and src/main_xiao.cpp (see arduino_fake.h).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define HIGH 0x1
#define LOW 0x0
#define INPUT 0x0
#define OUTPUT 0x1
// The XIAO's RGB LED is active LOW (LEDR is LED_BUILTIN).
#define LED_BUILTIN 11
#define LEDG 12
#define LEDB 13

void pinMode(int pin, int mode);
void digitalWrite(int pin, int value);
unsigned long millis(void);

// Serial is only used by the C smoke-test build; provided so that build compiles too.
struct FakeSerial {
    int available();
    int read();
};
extern FakeSerial Serial;
